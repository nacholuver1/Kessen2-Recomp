// kzgs - public API and the GS thread.
// SPDX-License-Identifier: GPL-3.0+

#include "kzgs.h"
#include "kzgs_internal.h"
#include "kz_button_icons.h"
#include "kz_menu_font.h"
#include "kz_hud.h"
#include "kz_maps.h"

#include "GS/GS.h"
#include "GS/GSRegs.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "Config.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/RedtapeWindows.h"
#include "common/StringUtil.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <emmintrin.h>
#include <functional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace
{
	// ---------------------------------------------------------------------------------------------------------------
	// Ring buffer: single consumer (GS thread), producers serialized by s_produce_lock.
	// Positions are monotonically increasing byte counters; the slot is pos % RING_SIZE.
	// ---------------------------------------------------------------------------------------------------------------
	enum class Cmd : u32
	{
		Wrap,
		Transfer,
		Vsync,
		WriteCSR,
		SoftReset,
		Reset,
		Resize,
		UpdateConfig,
		Sync,
		Readback,
		Call,
		Quit,
	};

	struct alignas(16) CmdHeader
	{
		Cmd cmd;
		u32 size; // payload bytes following the header, multiple of 16
		u32 a;
		u32 b;
	};
	static_assert(sizeof(CmdHeader) == 16);

	struct VsyncPayload
	{
		u8 regset1[0xF0];
		u32 csr;
		u32 imr;
		u64 siglblid;
	};
	static_assert(sizeof(VsyncPayload) == 0x100);

	struct SyncPoint
	{
		std::atomic<u32> done{0};
		void Signal()
		{
			done.store(1, std::memory_order_release);
			done.notify_all();
		}
		void Wait()
		{
			while (done.load(std::memory_order_acquire) == 0)
				done.wait(0, std::memory_order_acquire);
		}
	};

	struct ReadbackRequest
	{
		SyncPoint sync;
		std::vector<uint8_t>* rgba;
		int* width;
		int* height;
		int present_w = 0, present_h = 0; // >0: the image as presented in a window of this size (aspect-corrected, scaled)
		int scale_w = 0, scale_h = 0; // >0: the whole frame scaled to at most this size (kzgsReadbackScaled)
		bool ok = false;
		long long push_ns = 0; // K2_FRAME_TIMING
		long long ring_seq = -1; // >= 0: read the picture-ring slot of this vsync number instead of the current frame
		int ring_status = 0; // kzgsRingReadback result: 1 ok, 0 not captured (yet), -1 evicted, -2 unavailable
	};

	struct CallRequest
	{
		SyncPoint sync;
		std::function<void()> fn;
	};

	static constexpr size_t RING_SIZE = 32u * 1024u * 1024u;
	static constexpr u32 TRANSFER_END_OF_PACKET = 0x100;
	static constexpr u32 MAX_TRANSFER_CHUNK = 1024u * 1024u; // bytes per Transfer command

	alignas(64) static u8* s_ring = nullptr;
	alignas(64) static std::atomic<u64> s_write_pos{0};
	alignas(64) static std::atomic<u64> s_read_pos{0};
	alignas(64) static std::atomic<s32> s_queued_frames{0};
	// Wake-up hand-shake (patch 0022): atomic notify is a WakeByAddress call even when nobody sleeps, and the producer
	// (VIF1 worker) did it once per GIF packet, the consumer once per command. The sleeper announces itself first, the
	// waker checks the flag after its (seq_cst) store, so a wake-up is never lost (a sleeper that sees the new value
	// does not wait, and wait() returns at once when the value already changed). KZGS_NOTIFY_ALWAYS=1 = the old behaviour.
	alignas(64) static std::atomic<u32> s_consumer_sleeping{0};
	alignas(64) static std::atomic<u32> s_producer_waiting{0};
	static const bool s_notify_always = []() {
		const char* v = std::getenv("KZGS_NOTIFY_ALWAYS");
		return v && *v && *v != '0';
	}();
	static std::mutex s_produce_lock;
	static u64 s_local_write = 0; // producer-side copy, guarded by s_produce_lock

	static std::thread s_gs_thread;
	static std::atomic<bool> s_open{false};
	static std::atomic<bool> s_thread_failed{false};
	static uint8_t* s_caller_regs = nullptr;
	alignas(16) static u8 s_gs_regs[0x2000]; // the GS thread's copy of the privileged registers
	static int s_max_queued_frames = 2;
	static bool s_self_contained_packets = true;
	static KzgsLogFn s_log_fn = nullptr;
	static KzgsTraceFn s_trace_fn = nullptr;
	static s64 s_trace_idle_ns = 0; // GS thread only
	static inline void Trace(int id, u32 a = 0)
	{
		if (KzgsTraceFn fn = s_trace_fn)
			fn(id, a);
	}

	static constexpr u32 Align16(u32 v) { return (v + 15u) & ~15u; }

	// Reserves header+payload space, waiting for the consumer if needed. Returns a pointer to the header slot.
	// Must hold s_produce_lock.
	static u8* Reserve(u32 payload_bytes)
	{
		const u64 need = sizeof(CmdHeader) + Align16(payload_bytes);
		for (;;)
		{
			const u64 pos = s_local_write % RING_SIZE;
			const u64 to_end = RING_SIZE - pos;
			const u64 required = (need <= to_end) ? need : (to_end + need);
			u64 r = s_read_pos.load(std::memory_order_acquire);
			bool ring_waited = false;
			while ((RING_SIZE - (s_local_write - r)) < required)
			{
				if (!ring_waited)
				{
					ring_waited = true;
					Trace(7);
				}
				s_producer_waiting.store(1, std::memory_order_seq_cst);
				r = s_read_pos.load(std::memory_order_seq_cst);
				if ((RING_SIZE - (s_local_write - r)) >= required)
					break;
				s_read_pos.wait(r, std::memory_order_acquire);
				r = s_read_pos.load(std::memory_order_acquire);
			}
			s_producer_waiting.store(0, std::memory_order_relaxed);
			if (ring_waited)
				Trace(8);

			if (need > to_end)
			{
				// Not enough contiguous space: emit a wrap marker and restart at 0.
				CmdHeader* wrap = reinterpret_cast<CmdHeader*>(s_ring + pos);
				wrap->cmd = Cmd::Wrap;
				wrap->size = static_cast<u32>(to_end - sizeof(CmdHeader));
				wrap->a = wrap->b = 0;
				s_local_write += to_end;
				continue;
			}
			return s_ring + pos;
		}
	}

	static void Publish(u8* slot, Cmd cmd, u32 payload_bytes, u32 a, u32 b)
	{
		CmdHeader* hdr = reinterpret_cast<CmdHeader*>(slot);
		hdr->cmd = cmd;
		hdr->size = Align16(payload_bytes);
		hdr->a = a;
		hdr->b = b;
		s_local_write += sizeof(CmdHeader) + hdr->size;
		s_write_pos.store(s_local_write, std::memory_order_seq_cst);
		if (s_notify_always || s_consumer_sleeping.load(std::memory_order_seq_cst))
			s_write_pos.notify_one();
	}

	static void Push(Cmd cmd, u32 a = 0, u32 b = 0, const void* payload = nullptr, u32 payload_bytes = 0)
	{
		std::lock_guard lock(s_produce_lock);
		u8* slot = Reserve(payload_bytes);
		if (payload_bytes)
			std::memcpy(slot + sizeof(CmdHeader), payload, payload_bytes);
		Publish(slot, cmd, payload_bytes, a, b);
	}

	template <typename T>
	static void PushPtr(Cmd cmd, T* ptr)
	{
		const u64 p = reinterpret_cast<u64>(ptr);
		Push(cmd, 0, 0, &p, sizeof(p));
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Config translation
	// ---------------------------------------------------------------------------------------------------------------
	static std::string ExeDir()
	{
		wchar_t buf[MAX_PATH * 2];
		const DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
		std::string path = StringUtil::WideStringToUTF8String(std::wstring_view(buf, len));
		return std::string(Path::GetDirectory(path));
	}

	static GSRendererType ToRendererType(KzgsRenderer r)
	{
		switch (r)
		{
			case KzgsRenderer::D3D12: return GSRendererType::DX12;
			case KzgsRenderer::Vulkan: return GSRendererType::VK;
			case KzgsRenderer::Software: return GSRendererType::SW;
			case KzgsRenderer::D3D11:
			default: return GSRendererType::DX11;
		}
	}

	static AspectRatioType ToAspect(KzgsAspect a)
	{
		switch (a)
		{
			case KzgsAspect::Ratio16_9: return AspectRatioType::R16_9;
			case KzgsAspect::Stretch: return AspectRatioType::Stretch;
			case KzgsAspect::Ratio4_3:
			default: return AspectRatioType::R4_3;
		}
	}

	static Pcsx2Config::GSOptions MakeOptions(const KzgsConfig& cfg)
	{
		Pcsx2Config::GSOptions o;
		o.Renderer = ToRendererType(cfg.renderer);
		o.UpscaleMultiplier = static_cast<float>(std::clamp(cfg.upscale, 1, 8));
		o.TextureFiltering = static_cast<BiFiltering>(std::clamp(static_cast<int>(cfg.textureFiltering), 0, 3));
		o.MaxAnisotropy = static_cast<u8>(std::clamp(cfg.anisotropy, 0, 16));
		o.FXAA = cfg.fxaa || (cfg.smaa && cfg.renderer == KzgsRenderer::D3D11); // SMAA rides on the FXAA slot of the post chain (kz_smaa11.cpp)
		o.LoadTextureReplacements = cfg.loadTextureReplacements;
		o.DumpReplaceableTextures = cfg.dumpTextures;
		o.DumpDirectTextures = cfg.dumpTextures;
		o.DumpPaletteTextures = cfg.dumpTextures;
		o.DumpTexturesWithFMVActive = cfg.dumpTextures;
		o.HWAA1 = cfg.edgeAA;
		o.AspectRatio = ToAspect(cfg.aspect);
		o.VsyncEnable = cfg.vsync;
		o.LinearPresent = !cfg.bilinearPresent ? GSPostBilinearMode::Off
		                : cfg.sharpPresent ? GSPostBilinearMode::BilinearSharp : GSPostBilinearMode::BilinearSmooth;
		// With casReadback the present path (surfaceless: never seen) stays unsharpened; Sharpened() does the work.
		o.CASMode = (cfg.casSharpness > 0 && !cfg.casReadback) ? GSCASMode::SharpenOnly : GSCASMode::Disabled;
		o.CAS_Sharpness = static_cast<u8>(std::clamp(cfg.casSharpness, 0, 100));
		o.UserHacks_HalfPixelOffset = static_cast<GSHalfPixelOffset>(
			std::clamp(cfg.halfPixelOffset, 0, static_cast<int>(GSHalfPixelOffset::MaxCount) - 1));
		o.UserHacks_NativeScaling = static_cast<GSNativeScaling>(
			std::clamp(cfg.nativeScaling, 0, static_cast<int>(GSNativeScaling::MaxCount) - 1));
		o.UserHacks_RoundSprite = static_cast<s8>(std::clamp(cfg.roundSprite, 0, 2));
		o.DisableVertexShaderExpand = !cfg.vertexShaderExpand;
		o.PCRTCAntiBlur = cfg.pcrtcAntiBlur;
		o.InterlaceMode = static_cast<GSInterlaceMode>(std::clamp(cfg.interlaceMode, 0, static_cast<int>(GSInterlaceMode::Count) - 1));
		for (int i = 0; i < 4; i++)
			o.Crop[i] = std::max(cfg.crop[i], 0);
		o.Adapter = cfg.useWarp ? std::string("Microsoft Basic Render Driver") : cfg.adapter;
		o.DisableShaderCache = cfg.disableShaderCache;
		o.UseDebugDevice = cfg.debugDevice;

		// Debug aid: KZGS_GS_OPTS="Name=0|1,..." flips PCSX2 GSOptions flags without a rebuild (used to bisect renderer bugs).
		if (const char* dbg = std::getenv("KZGS_GS_OPTS"))
		{
			const std::string list(dbg);
			size_t pos = 0;
			while (pos < list.size())
			{
				size_t comma = list.find(',', pos);
				if (comma == std::string::npos)
					comma = list.size();
				const std::string item = list.substr(pos, comma - pos);
				pos = comma + 1;
				const size_t eq = item.find('=');
				if (eq == std::string::npos)
					continue;
				const std::string name = item.substr(0, eq);
				const bool v = std::atoi(item.c_str() + eq + 1) != 0;
#define KZGS_OPT(n) if (name == #n) o.n = v;
				KZGS_OPT(DisableVertexShaderExpand) KZGS_OPT(DisableFramebufferFetch) KZGS_OPT(UserHacks_DisablePartialInvalidation)
				KZGS_OPT(UserHacks_DisableSafeFeatures) KZGS_OPT(UserHacks_DisableRenderFixes) KZGS_OPT(UserHacks_DisableDepthSupport)
				KZGS_OPT(UserHacks_NativePaletteDraw) KZGS_OPT(UserHacks_EstimateTextureRegion) KZGS_OPT(UserHacks_AlignSpriteX)
				KZGS_OPT(UserHacks_MergePPSprite) KZGS_OPT(UserHacks_DrawBuffering) KZGS_OPT(UserHacks_CPUFBConversion) KZGS_OPT(PCRTCAntiBlur)
				KZGS_OPT(DisableInterlaceOffset) KZGS_OPT(SkipDuplicateFrames) KZGS_OPT(UserHacks_ReadTCOnClose)
#undef KZGS_OPT
				// Integer upscaling hacks (Kessen II PC): round sprite and texture offsets, the PCSX2 fixes for sprite seams.
				const int iv = std::atoi(item.c_str() + eq + 1);
				if (name == "UserHacks_RoundSprite") o.UserHacks_RoundSprite = static_cast<s8>(std::clamp(iv, 0, 2));
				if (name == "UserHacks_TCOffsetX") o.UserHacks_TCOffsetX = iv;
				if (name == "UserHacks_TCOffsetY") o.UserHacks_TCOffsetY = iv;
			}
		}

		// No OSD: kzgs does not render PCSX2's overlays.
		o.OsdMessagesPos = OsdOverlayPos::None;
		o.OsdPerformancePos = OsdOverlayPos::None;
		return o;
	}

	static std::atomic<bool> s_cas_readback{false};

	static void ApplyGlobals(const KzgsConfig& cfg, const Pcsx2Config::GSOptions& opts)
	{
		EmuConfig.GS = opts;
		EmuConfig.CurrentAspectRatio = opts.AspectRatio;
		s_max_queued_frames = std::max(1, cfg.maxQueuedFrames);
		s_self_contained_packets = cfg.selfContainedGifPackets;
		kzgs::SmaaSetEnabled(cfg.smaa);
		s_cas_readback = cfg.casReadback && cfg.casSharpness > 0;
	}

	static void SetupFolders(const KzgsConfig& cfg)
	{
		const std::string exe_dir = ExeDir();
		EmuFolders::AppRoot = exe_dir;
		EmuFolders::DataRoot = exe_dir;
		EmuFolders::Resources = cfg.resourcesDir.empty() ? Path::Combine(exe_dir, "resources") : cfg.resourcesDir;
		EmuFolders::UserResources = EmuFolders::Resources;
		EmuFolders::Cache = cfg.cacheDir.empty() ? Path::Combine(exe_dir, "cache") : cfg.cacheDir;
		EmuFolders::Logs = EmuFolders::Cache;
		EmuFolders::Snapshots = Path::Combine(exe_dir, "snaps");
		EmuFolders::Videos = Path::Combine(exe_dir, "videos");
		EmuFolders::Textures = Path::Combine(exe_dir, "textures");
		// Kessen II: the sharp maps go with the texture replacements (app/hd_textures.cpp makes both).
		KzSetMapDir(cfg.loadTextureReplacements ? Path::Combine(EmuFolders::Textures, "SCUS-97402" FS_OSPATH_SEPARATOR_STR "maps").c_str() : "");
		// PCSX2 creates <Textures>/<serial>/dumps non-recursively, so the folder itself must exist.
		FileSystem::EnsureDirectoryExists(EmuFolders::Textures.c_str(), false);
		if (!cfg.disableShaderCache)
			FileSystem::CreateDirectoryPath(EmuFolders::Cache.c_str(), false);
	}

	static void LogCallback(LOGLEVEL level, ConsoleColors color, std::string_view message)
	{
		const int lvl = (level <= LOGLEVEL_ERROR) ? 0 : (level == LOGLEVEL_WARNING) ? 1 : 2;
		std::string msg(message);
		if (s_log_fn)
		{
			s_log_fn(lvl, msg.c_str());
		}
		else
		{
			msg += '\n';
			OutputDebugStringA(msg.c_str());
		}
	}

	// ---------------------------------------------------------------------------------------------------------------
	// GS thread
	// ---------------------------------------------------------------------------------------------------------------
	// Ultrawide: frames the caller flags as wide (the 3D world was drawn with a widened camera) are presented stretched to the
	// custom aspect ratio s_wide_ratio (PCSX2's RAuto4_3_3_2 with CurrentCustomAspectRatio); all other frames (menus, movies) use the
	// configured aspect, so they are pillarboxed in a wider window.
	static std::atomic<float> s_wide_ratio{0.0f};
	static void ApplyFrameAspect(bool wide)
	{
		const float ratio = s_wide_ratio.load(std::memory_order_relaxed);
		static int s_dbg_n = 0, s_dbg_w = 0;
		static const bool s_dbg_on = std::getenv("KZGS_ASPECT_LOG") != nullptr;
		if (s_dbg_on && (++s_dbg_n, s_dbg_w += wide ? 1 : 0, s_dbg_n % 120 == 0))
			std::fprintf(stderr, "[kzgs] aspect: %d of last 120 vsyncs wide, ratio %.4f\n", s_dbg_w, ratio), s_dbg_w = 0;
		if (ratio <= 0.0f)
			return;
		if (wide)
		{
			EmuConfig.CurrentAspectRatio = AspectRatioType::RAuto4_3_3_2;
			EmuConfig.CurrentCustomAspectRatio = ratio;
		}
		else
		{
			EmuConfig.CurrentAspectRatio = EmuConfig.GS.AspectRatio;
			EmuConfig.CurrentCustomAspectRatio = 0.0f;
		}
	}

	// Test only (handheld imitation): KZGS_FRAME_DELAY_MS=<n> holds the GS thread that long after each
	// frame, KZGS_FRAME_JITTER_MS=<j> varies it by up to +-j. Unset: no delay.
	static void TestFrameDelay()
	{
		static const int delay_ms = [] { const char* v = std::getenv("KZGS_FRAME_DELAY_MS"); return v ? std::atoi(v) : 0; }();
		static const int jitter_ms = [] { const char* v = std::getenv("KZGS_FRAME_JITTER_MS"); return v ? std::atoi(v) : 0; }();
		if (delay_ms <= 0)
			return;
		static const bool announced = [] {
			std::fprintf(stderr, "[kzgs] TEST frame delay %d ms +-%d ms\n", delay_ms, jitter_ms);
			return true;
		}();
		static unsigned seed = 1; // fixed seed: every run gets the same sequence
		seed = seed * 1103515245u + 12345u;
		const int jitter = jitter_ms > 0 ? static_cast<int>((seed >> 16) % static_cast<unsigned>(2 * jitter_ms + 1)) - jitter_ms : 0;
		std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms + jitter > 0 ? delay_ms + jitter : 0));
	}

	static void ApplyVsyncRegs(const VsyncPayload& p)
	{
		std::memcpy(s_gs_regs, p.regset1, sizeof(p.regset1));
		std::memcpy(s_gs_regs + 0x1000, &p.csr, sizeof(p.csr));
		std::memcpy(s_gs_regs + 0x1010, &p.imr, sizeof(p.imr));
		std::memcpy(s_gs_regs + 0x1080, &p.siglblid, sizeof(p.siglblid));
	}



	static void DoTransfer(u32 path_and_flags, const u8* data, u32 qwords)
	{
		const u32 path = path_and_flags & 0xFF;
		const u32 index = (path == 1) ? 0 : (path == 2) ? 1 : 2;
		switch (index)
		{
			case 0: g_gs_renderer->Transfer<0>(data, qwords); break;
			case 1: g_gs_renderer->Transfer<1>(data, qwords); break;
			default: g_gs_renderer->Transfer<2>(data, qwords); break;
		}

		// Self-contained packet mode: every kzgsGifTransfer() call starts with a GIFtag. A tag left open at the end of
		// a packet (e.g. the IMAGE tag that ends a VIF DIRECT whose data comes in a later chunk, which PS2Recomp's
		// VIF1 re-wraps in a synthesized IMAGE tag) is dropped instead of swallowing the next packet's tag as data.
		// The TRXDIR image transfer itself (m_tr) keeps its progress, so the re-wrapped data continues it.
		if (s_self_contained_packets && (path_and_flags & TRANSFER_END_OF_PACKET))
		{
			GIFPath& gp = g_gs_renderer->m_path[index];
			if (gp.nloop != 0)
				gp.nloop = 0;
		}
	}

	// Copies the current output texture 1:1 through a CPU download texture. Unlike GSSaveSnapshotToMemory it neither
	// creates nor recycles a render target, so taking a capture does not change the texture pool (and with it what later
	// frames render when a pass reuses a pooled texture that was not fully overwritten).
	// K2_FRAME_TIMING=1: where a frame readback spends its time, averaged over 5 s (GS thread only).
	static const bool s_rb_timing = std::getenv("K2_FRAME_TIMING") != nullptr;
	static long long RbNowNs()
	{
		return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
	static long long s_rb_queue, s_rb_create, s_rb_map, s_rb_copy, s_rb_n, s_rb_since;

	// KzgsConfig::casReadback: the picture sharpened (PCSX2 CAS, same size), or the picture itself when off, not
	// supported or failed. The result is the device's CAS texture, valid until the next call (GS thread only).
	static GSTexture* Sharpened(GSTexture* tex)
	{
		if (!s_cas_readback || !g_gs_device->Features().cas_sharpening)
			return tex;
		GSVector4i src(0, 0, tex->GetWidth(), tex->GetHeight());
		GSVector4 uv(0.0f, 0.0f, 1.0f, 1.0f);
		g_gs_device->CAS(tex, src, uv, GSVector4(src), true);
		return tex;
	}

	static bool ReadbackCurrent(std::vector<u32>& pixels, u32& w, u32& h)
	{
		GSTexture* current = g_gs_device ? g_gs_device->GetCurrent() : nullptr;
		if (!current || current->GetFormat() != GSTexture::Format::Color)
			return false;
		w = static_cast<u32>(current->GetWidth());
		h = static_cast<u32>(current->GetHeight());
		const long long t0 = s_rb_timing ? RbNowNs() : 0;
		std::unique_ptr<GSDownloadTexture> dl(g_gs_device->CreateDownloadTexture(w, h, GSTexture::Format::Color));
		if (!dl)
			return false;
		const GSVector4i rc(0, 0, static_cast<int>(w), static_cast<int>(h));
		const long long t1 = s_rb_timing ? RbNowNs() : 0;
		current = Sharpened(current);
		dl->CopyFromTexture(rc, current, rc, 0);
		dl->Flush();
		if (!dl->Map(rc))
			return false;
		const long long t2 = s_rb_timing ? RbNowNs() : 0;
		pixels.resize(static_cast<size_t>(w) * h);
		StringUtil::StrideMemCpy(pixels.data(), w * sizeof(u32), dl->GetMapPointer(), dl->GetMapPitch(), w * sizeof(u32), h);
		dl->Unmap();
		if (s_rb_timing)
		{
			s_rb_create += t1 - t0;
			s_rb_map += t2 - t1;
			s_rb_copy += RbNowNs() - t2;
		}
		return true;
	}

	// Render target and download texture of kzgsReadbackScaled, kept so that a readback every frame does not take
	// from or add to PCSX2's texture pool (GS thread only).
	static std::unique_ptr<GSTexture> s_scale_rt;
	static std::unique_ptr<GSDownloadTexture> s_scale_dl;
	static unsigned s_scale_generation;

	static void ReleaseScaled()
	{
		// After a device change (a lost device), the old textures are let go without deleting them: their destructors
		// would hand their resources to the new device. A few textures leak, once per reset.
		if (s_scale_generation != kzgs::WindowGeneration())
		{
			(void)s_scale_dl.release();
			(void)s_scale_rt.release();
		}
		s_scale_dl.reset();
		s_scale_rt.reset();
	}

	static bool ReadbackScaled(std::vector<u32>& pixels, u32& w, u32& h, u32 max_w, u32 max_h)
	{
		GSTexture* const current = g_gs_device ? g_gs_device->GetCurrent() : nullptr;
		if (!current)
			return false;
		w = std::min(max_w, static_cast<u32>(current->GetWidth()));
		h = std::min(max_h, static_cast<u32>(current->GetHeight()));
		const long long t0 = s_rb_timing ? RbNowNs() : 0;
		const unsigned generation = kzgs::WindowGeneration();
		if (!s_scale_rt || !s_scale_dl || s_scale_generation != generation ||
			static_cast<u32>(s_scale_rt->GetWidth()) != w || static_cast<u32>(s_scale_rt->GetHeight()) != h)
		{
			ReleaseScaled();
			s_scale_rt.reset(g_gs_device->CreateRenderTarget(w, h, GSTexture::Format::Color, false));
			s_scale_dl = g_gs_device->CreateDownloadTexture(w, h, GSTexture::Format::Color);
			s_scale_generation = generation;
			if (!s_scale_rt || !s_scale_dl)
			{
				ReleaseScaled();
				return false;
			}
		}
		const GSVector4i rc(0, 0, static_cast<int>(w), static_cast<int>(h));
		const long long t1 = s_rb_timing ? RbNowNs() : 0;
		g_gs_device->StretchRect(current, GSVector4(0.0f, 0.0f, 1.0f, 1.0f), s_scale_rt.get(), GSVector4(rc),
			ShaderConvert::TRANSPARENCY_FILTER, Biln);
		s_scale_dl->CopyFromTexture(rc, Sharpened(s_scale_rt.get()), rc, 0); // sharpened at the size shown
		s_scale_dl->Flush();
		if (!s_scale_dl->Map(rc))
			return false;
		const long long t2 = s_rb_timing ? RbNowNs() : 0;
		pixels.resize(static_cast<size_t>(w) * h);
		StringUtil::StrideMemCpy(pixels.data(), w * sizeof(u32), s_scale_dl->GetMapPointer(), s_scale_dl->GetMapPitch(), w * sizeof(u32), h);
		s_scale_dl->Unmap();
		if (s_rb_timing)
		{
			s_rb_create += t1 - t0;
			s_rb_map += t2 - t1;
			s_rb_copy += RbNowNs() - t2;
		}
		return true;
	}

	// Picture ring (Kessen II picture queue, 2026-12-09). Each Vsync command, right after GSvsync, GPU-copies the current output
	// frame (scaled to the configured box) into ring[seq % slots]; kzgsRingReadback reads a slot later. All of this runs on the GS
	// thread (the readback is a queued command, so it is ordered after the captures pushed before it). Configured through three
	// atomics that the GS thread picks up at the next capture.
	static std::atomic<unsigned long long> s_ring_cfg{0}; // slots << 40 | width << 20 | height (one word: no mixed configurations)
	static std::vector<std::unique_ptr<GSTexture>> s_ring_rt;
	static std::vector<long long> s_ring_seq; // vsync number + 1 held by each slot, 0 = empty
	static std::unique_ptr<GSDownloadTexture> s_ring_dl;
	static u32 s_ring_w, s_ring_h;
	static unsigned s_ring_generation;
	static std::atomic<unsigned long long> s_ring_captures{0}, s_ring_overwrites{0};
	static std::atomic<unsigned long long> s_ring_newest{0}; // vsync number + 1 of the newest picture captured (0 = none)
	static std::atomic<unsigned long long> s_ring_first{~0ull}; // vsync number of the first picture of the current ring build (~0 = none)
	static std::atomic<unsigned> s_ring_epoch{0}, s_ring_built_epoch{0}; // bumped by every kzgsRingConfigure: a reconfigure always rebuilds

	static void ReleaseRing()
	{
		if (s_ring_generation != kzgs::WindowGeneration())
		{
			// as ReleaseScaled: after a device change the old textures are let go without deleting them
			for (auto& t : s_ring_rt)
				(void)t.release();
			(void)s_ring_dl.release();
		}
		s_ring_rt.clear();
		s_ring_seq.clear();
		s_ring_dl.reset();
		s_ring_w = s_ring_h = 0;
	}

	static void RingCapture(u64 seq)
	{
		const unsigned epoch = s_ring_epoch.load(std::memory_order_acquire);
		const unsigned long long cfg = s_ring_cfg.load(std::memory_order_acquire);
		const int slots = static_cast<int>(cfg >> 40);
		if (slots <= 0)
		{
			if (!s_ring_rt.empty())
				ReleaseRing();
			s_ring_first.store(~0ull, std::memory_order_release);
			s_ring_built_epoch.store(epoch, std::memory_order_relaxed);
			return;
		}
		GSTexture* const current = g_gs_device ? g_gs_device->GetCurrent() : nullptr; // null: a blank frame (display off), captured as black
		// The configured box exactly (a source size change must not rebuild the ring and drop pictures that are still due).
		const u32 w = static_cast<u32>(std::max(1ull, (cfg >> 20) & 0xFFFFFull));
		const u32 h = static_cast<u32>(std::max(1ull, cfg & 0xFFFFFull));
		const unsigned generation = kzgs::WindowGeneration();
		if (s_ring_rt.size() != static_cast<size_t>(slots) || s_ring_w != w || s_ring_h != h || s_ring_generation != generation ||
			s_ring_built_epoch.load(std::memory_order_relaxed) != epoch)
		{
			ReleaseRing();
			s_ring_first.store(~0ull, std::memory_order_release); // nothing readable until this build's first capture
			s_ring_generation = generation; // before the first allocation: a partial failure then deletes what it made
			for (int i = 0; i < slots; ++i)
			{
				std::unique_ptr<GSTexture> t(g_gs_device->CreateRenderTarget(w, h, GSTexture::Format::Color, false));
				if (!t)
				{
					ReleaseRing();
					{ unsigned long long expected = cfg; if (s_ring_epoch.load(std::memory_order_acquire) == epoch) s_ring_cfg.compare_exchange_strong(expected, 0ull, std::memory_order_acq_rel); } // allocation failed: off, unless a newer request was posted meanwhile
					return;
				}
				s_ring_rt.push_back(std::move(t));
			}
			s_ring_dl = g_gs_device->CreateDownloadTexture(w, h, GSTexture::Format::Color);
			if (!s_ring_dl)
			{
				ReleaseRing();
				{ unsigned long long expected = cfg; if (s_ring_epoch.load(std::memory_order_acquire) == epoch) s_ring_cfg.compare_exchange_strong(expected, 0ull, std::memory_order_acq_rel); }
				return;
			}
			s_ring_seq.assign(static_cast<size_t>(slots), 0);
			s_ring_built_epoch.store(epoch, std::memory_order_relaxed);
			s_ring_first.store(seq, std::memory_order_release);
			s_ring_w = w;
			s_ring_h = h;
			s_ring_generation = generation;
		}
		const size_t slot = static_cast<size_t>(seq % static_cast<u64>(slots));
		const GSVector4i rc(0, 0, static_cast<int>(w), static_cast<int>(h));
		if (current)
			g_gs_device->StretchRect(current, GSVector4(0.0f, 0.0f, 1.0f, 1.0f), s_ring_rt[slot].get(), GSVector4(rc),
				ShaderConvert::TRANSPARENCY_FILTER, Biln);
		else
			g_gs_device->ClearRenderTarget(s_ring_rt[slot].get(), 0xFF000000u);
		if (current)
		{
			GSTexture* const sharp = Sharpened(s_ring_rt[slot].get());
			if (sharp != s_ring_rt[slot].get())
				g_gs_device->CopyRect(sharp, s_ring_rt[slot].get(), rc, 0, 0);
		}
		s_ring_seq[slot] = static_cast<long long>(seq) + 1;
		s_ring_newest.store(seq + 1u, std::memory_order_release);
		s_ring_captures.fetch_add(1, std::memory_order_relaxed);
	}

	static bool ReadbackRing(long long seq, std::vector<u32>& pixels, u32& w, u32& h, int& status)
	{
		if ((s_ring_cfg.load(std::memory_order_acquire) >> 40) == 0)
		{
			status = -2; // off, or the allocation failed
			return false;
		}
		status = 0; // configured: not built yet (first capture pending) or rebuilt after a device change
		if (s_ring_rt.empty() || !s_ring_dl || s_ring_generation != kzgs::WindowGeneration() ||
			s_ring_built_epoch.load(std::memory_order_acquire) != s_ring_epoch.load(std::memory_order_acquire))
			return false;
		const size_t slots = s_ring_rt.size();
		const size_t slot = static_cast<size_t>(static_cast<unsigned long long>(seq) % slots);
		const long long held = s_ring_seq[slot];
		if (held != seq + 1)
		{
			status = held > seq + 1 ? -1 : 0; // a newer picture took the slot (evicted) / not captured yet
			if (status == -1)
				s_ring_overwrites.fetch_add(1, std::memory_order_relaxed);
			return false;
		}
		w = s_ring_w;
		h = s_ring_h;
		const GSVector4i rc(0, 0, static_cast<int>(w), static_cast<int>(h));
		s_ring_dl->CopyFromTexture(rc, s_ring_rt[slot].get(), rc, 0);
		s_ring_dl->Flush();
		if (!s_ring_dl->Map(rc))
			return false;
		pixels.resize(static_cast<size_t>(w) * h);
		StringUtil::StrideMemCpy(pixels.data(), w * sizeof(u32), s_ring_dl->GetMapPointer(), s_ring_dl->GetMapPitch(), w * sizeof(u32), h);
		s_ring_dl->Unmap();
		status = 1;
		return true;
	}

	static void DoReadback(ReadbackRequest* req)
	{
		u32 w = 0, h = 0;
		std::vector<u32> pixels;
		if (s_rb_timing && req->push_ns)
			s_rb_queue += RbNowNs() - req->push_ns;
		if (req->ring_seq >= 0)
			req->ok = ReadbackRing(req->ring_seq, pixels, w, h, req->ring_status) && w > 0 && h > 0;
		else if (req->present_w > 0 && req->present_h > 0)
			req->ok = GSSaveSnapshotToMemory(static_cast<u32>(req->present_w), static_cast<u32>(req->present_h), true, false, &w, &h, &pixels) && w > 0 && h > 0;
		else if (req->scale_w > 0 && req->scale_h > 0)
			req->ok = ReadbackScaled(pixels, w, h, static_cast<u32>(req->scale_w), static_cast<u32>(req->scale_h)) && w > 0 && h > 0;
		else
			req->ok = ReadbackCurrent(pixels, w, h) && w > 0 && h > 0;
		if (req->ok)
		{
			const long long t3 = s_rb_timing ? RbNowNs() : 0;
			req->rgba->resize(static_cast<size_t>(w) * h * 4);
			std::memcpy(req->rgba->data(), pixels.data(), req->rgba->size());
			if (s_rb_timing && req->push_ns)
			{
				const long long now = RbNowNs();
				s_rb_copy += now - t3;
				++s_rb_n;
				if (!s_rb_since)
					s_rb_since = now;
				if (now - s_rb_since >= 5000000000ll)
				{
					const double d = 1e6 * static_cast<double>(s_rb_n);
					std::fprintf(stderr, "[timing:gs] readbacks=%lld size=%ux%u queue_ms=%.2f create_ms=%.2f gpu_wait_ms=%.2f copy_ms=%.2f\n",
						s_rb_n, w, h, s_rb_queue / d, s_rb_create / d, s_rb_map / d, s_rb_copy / d);
					s_rb_queue = s_rb_create = s_rb_map = s_rb_copy = s_rb_n = 0;
					s_rb_since = now;
				}
			}
			*req->width = static_cast<int>(w);
			*req->height = static_cast<int>(h);
		}
		else
		{
			req->rgba->clear();
			*req->width = *req->height = 0;
		}
	}

	// kzgsBurstArm: frames captured on the GS thread right after each vsync merge.
	static std::atomic<int> s_burst_left{0};
	static int s_burst_pw = 0, s_burst_ph = 0;
	static std::vector<KzgsBurstFrame> s_burst_frames;
	static std::mutex s_burst_mutex;
	static u64 s_vsync_seq = 0;
	static int s_cur_field = 0;
	static u32 s_icon_changes = 0, s_font_changes = 0, s_hud_changes = 0; // GS thread: icon style, menu font and HUD changes the texture cache has caught up with
	// KZGS_STATS=1: frame-queue statistics on stderr every 600 frames (queue depth after each push, time the producer was held
	// back by the frame throttle, push -> GS-thread-done latency of each frame). Costs a clock read per frame when on.
	static const bool s_stats_on = []() {
		const char* v = std::getenv("KZGS_STATS");
		return v && *v && *v != '0';
	}();
	static std::atomic<s64> s_stat_push_ns[64];
	static std::atomic<u64> s_stat_push_count{0};
	static std::atomic<u64> s_stat_hist[8];
	static std::atomic<s64> s_stat_throttle_ns{0};
	static s64 s_stat_lat_sum = 0, s_stat_lat_max = 0, s_stat_frames = 0;
	static inline s64 StatNowNs()
	{
		return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
	// KZGS_PRESENT_LOG=<file>: one line per frame that reached the GS thread: time the GS vsync finished (QPC ns), field, GS vsync duration (us).
	static std::vector<std::array<long long, 3>> s_present_log;
	static const char* const s_present_log_path = std::getenv("KZGS_PRESENT_LOG");

	static void FillBurstInspect(KzgsBurstFrame& f)
	{
		f.scanmask = kzgs::ScanmaskUsed();
		f.tcInfo = kzgs::DescribeTargets();
		if (g_gs_renderer)
		{
			const auto& pc = g_gs_renderer->PCRTCDisplays.PCRTCDisplays;
			f.rc[0] = pc[0].framebufferRect.y; f.rc[1] = pc[0].framebufferRect.w; f.rc[2] = pc[1].framebufferRect.y; f.rc[3] = pc[1].framebufferRect.w;
			f.rc[4] = pc[0].displayRect.y; f.rc[5] = pc[0].displayRect.w; f.rc[6] = pc[1].displayRect.y; f.rc[7] = pc[1].displayRect.w;
			f.gameDeint = ((pc[0].prevFramebufferOffsets.y != pc[0].framebufferOffsets.y) != (pc[1].prevFramebufferOffsets.y != pc[1].framebufferOffsets.y)) ? 1 : 0;
		}
	}

	// Present-time capture (kzgsBurstArm with presentWidth < 0): called from the swap chain's Present hook on the GS thread.
	static void BurstPresentSink(const uint8_t* rgba, int w, int h)
	{
		if (s_burst_left.load(std::memory_order_acquire) <= 0)
			return;
		KzgsBurstFrame f;
		f.field = s_cur_field;
		f.seq = s_vsync_seq + 1;
		FillBurstInspect(f);
		f.width = w;
		f.height = h;
		f.rgba.assign(rgba, rgba + static_cast<size_t>(w) * h * 4);
		std::lock_guard<std::mutex> lock(s_burst_mutex);
		s_burst_frames.push_back(std::move(f));
		s_burst_left.fetch_sub(1, std::memory_order_release);
	}

	static void BurstCaptureAfterVsync(int field)
	{
		KzgsBurstFrame f;
		f.field = field;
		f.seq = s_vsync_seq;
		FillBurstInspect(f);
		ReadbackRequest req;
		req.rgba = &f.rgba;
		req.width = &f.width;
		req.height = &f.height;
		req.present_w = s_burst_pw;
		req.present_h = s_burst_ph;
		DoReadback(&req);
		std::lock_guard<std::mutex> lock(s_burst_mutex);
		if (req.ok)
			s_burst_frames.push_back(std::move(f));
		s_burst_left.fetch_sub(1, std::memory_order_release);
	}

	// KZGS_FAKE_FIFO_HZ=<hz>: measurement aid for hidden/headless windows, where Present(1) does not block. After each
	// presented frame the GS thread waits for the next free display slot (one frame per 1/hz s, grid fixed at the first
	// present), the way a blocking FIFO present behaves with one frame queued behind the front buffer.
	static void FakeFifoPresent()
	{
		static const double hz = []() {
			const char* v = std::getenv("KZGS_FAKE_FIFO_HZ");
			return v ? std::atof(v) : 0.0;
		}();
		if (hz <= 0.0)
			return;
		using clock = std::chrono::steady_clock;
		static const clock::time_point t0 = clock::now();
		static s64 last_slot = -1;
		const double period = 1.0 / hz;
		const double now = std::chrono::duration<double>(clock::now() - t0).count();
		s64 slot = static_cast<s64>(std::ceil(now / period));
		if (slot <= last_slot)
			slot = last_slot + 1;
		last_slot = slot;
		const auto until = t0 + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(slot * period));
		// Windows sleeps in 1-15 ms steps: sleep to 2 ms before the slot, spin the rest.
		std::this_thread::sleep_until(until - std::chrono::milliseconds(2));
		while (clock::now() < until)
			_mm_pause();
	}

	// Test aid emulating an external frame limiter (RivaTuner/RTSS, the driver's limiter): those cap by blocking inside the
	// game's Present call. KZ_TEST_PRESENT_FPS=<fps>: successive presents are at least 1/fps apart (sleep, then spin the last
	// 2 ms, like RTSS). KZ_TEST_PRESENT_SLEEP_US=<us>: a plain sleep of that length per present. KZ_TEST_PRESENT_STALL=<n>,<ms>:
	// every n-th present additionally blocks for <ms> (a hitch). Called on the GS thread after each presented frame.
	static void ExternalCapPresent()
	{
		struct Cfg
		{
			double fps = 0.0;
			long sleep_us = 0;
			long stall_every = 0;
			long stall_ms = 0;
		};
		static const Cfg cfg = []() {
			Cfg c;
			if (const char* v = std::getenv("KZ_TEST_PRESENT_FPS"))
				c.fps = std::atof(v);
			if (const char* v = std::getenv("KZ_TEST_PRESENT_SLEEP_US"))
				c.sleep_us = std::atol(v);
			if (const char* v = std::getenv("KZ_TEST_PRESENT_STALL"))
				std::sscanf(v, "%ld,%ld", &c.stall_every, &c.stall_ms);
			return c;
		}();
		if (cfg.fps <= 0.0 && cfg.sleep_us <= 0 && cfg.stall_every <= 0)
			return;
		using clock = std::chrono::steady_clock;
		static clock::time_point next = clock::now();
		static long count = 0;
		if (cfg.fps > 0.0)
		{
			next += std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / cfg.fps));
			if (clock::now() > next + std::chrono::milliseconds(50)) // far behind: don't try to catch up with a burst
				next = clock::now();
			std::this_thread::sleep_until(next - std::chrono::milliseconds(2));
			while (clock::now() < next)
				_mm_pause();
		}
		if (cfg.sleep_us > 0)
			std::this_thread::sleep_for(std::chrono::microseconds(cfg.sleep_us));
		if (cfg.stall_every > 0 && ++count % cfg.stall_every == 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(cfg.stall_ms));
	}

	static void GSThreadLoop()
	{
		u64 r = s_read_pos.load(std::memory_order_relaxed);
		for (;;)
		{
			u64 w = s_write_pos.load(std::memory_order_acquire);
			const bool was_idle = (w == r);
			const auto idle_t0 = was_idle && s_trace_fn ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
			while (w == r)
			{
				s_consumer_sleeping.store(1, std::memory_order_seq_cst);
				w = s_write_pos.load(std::memory_order_seq_cst);
				if (w != r)
					break;
				s_write_pos.wait(w, std::memory_order_acquire);
				w = s_write_pos.load(std::memory_order_acquire);
			}
			s_consumer_sleeping.store(0, std::memory_order_relaxed);
			if (was_idle && s_trace_fn)
				s_trace_idle_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - idle_t0).count();

			const CmdHeader hdr = *reinterpret_cast<const CmdHeader*>(s_ring + (r % RING_SIZE));
			const u8* payload = s_ring + (r % RING_SIZE) + sizeof(CmdHeader);
			bool quit = false;

			switch (hdr.cmd)
			{
				case Cmd::Wrap:
					break;

				case Cmd::Transfer:
					DoTransfer(hdr.a, payload, hdr.b);
					break;

				case Cmd::Vsync:
				{
					ApplyVsyncRegs(*reinterpret_cast<const VsyncPayload*>(payload));
					Trace(2, static_cast<u32>(s_trace_idle_ns / 1000)); // idle time (us) since the previous frame
					s_trace_idle_ns = 0;
					Trace(3);
					LARGE_INTEGER t0, t1, fq;
					if (s_present_log_path) QueryPerformanceCounter(&t0);
					s_cur_field = static_cast<int>(hdr.a);
					ApplyFrameAspect((hdr.b & 2u) != 0);
					GSvsync(hdr.a, (hdr.b & 1u) != 0);
					// A new button-icon style: the cached textures hold the old pictures (a prompt drawn every
					// frame would keep them for good), so drop them between frames.
					if (const u32 changes = KzButtonIconChanges(); changes != s_icon_changes && g_gs_renderer)
					{
						g_gs_renderer->PurgeTextureCache(true, false, true);
						std::fprintf(stderr, "[icons] style %d, texture cache purged\n", KzButtonIconStyle());
						s_icon_changes = changes;
					}
					if (const u32 changes = KzMenuFontChanges(); changes != s_font_changes && g_gs_renderer)
					{
						g_gs_renderer->PurgeTextureCache(true, false, true);
						std::fprintf(stderr, "[font] sharp %d, texture cache purged\n", KzMenuFontSharp() ? 1 : 0);
						s_font_changes = changes;
					}
					if (const u32 changes = KzHudChanges(); changes != s_hud_changes && g_gs_renderer)
					{
						g_gs_renderer->PurgeTextureCache(true, false, true);
						std::fprintf(stderr, "[hud] mode %d, texture cache purged\n", KzHudMode());
						s_hud_changes = changes;
					}
					TestFrameDelay();
					if (s_present_log_path)
					{
						QueryPerformanceCounter(&t1);
						QueryPerformanceFrequency(&fq);
						s_present_log.push_back({static_cast<long long>(t1.QuadPart * 1000000000ll / fq.QuadPart), static_cast<long long>(hdr.a), static_cast<long long>((t1.QuadPart - t0.QuadPart) * 1000000ll / fq.QuadPart)});
					}
					FakeFifoPresent();
					ExternalCapPresent();
					if (s_stats_on)
					{
						const s64 lat = StatNowNs() - s_stat_push_ns[s_vsync_seq % 64].load(std::memory_order_acquire);
						s_stat_lat_sum += lat;
						s_stat_lat_max = std::max(s_stat_lat_max, lat);
						if (++s_stat_frames % 600 == 0)
						{
							std::fprintf(stderr, "[kzgs] frames %lld: push->done mean %.2f ms max %.2f ms; queued after push (1=none waiting) %llu %llu %llu %llu %llu+; producer held back %.1f ms\n",
							             static_cast<long long>(s_stat_frames), s_stat_lat_sum / 600 / 1e6, s_stat_lat_max / 1e6,
							             static_cast<unsigned long long>(s_stat_hist[1].exchange(0)), static_cast<unsigned long long>(s_stat_hist[2].exchange(0)),
							             static_cast<unsigned long long>(s_stat_hist[3].exchange(0)), static_cast<unsigned long long>(s_stat_hist[4].exchange(0)),
							             static_cast<unsigned long long>(s_stat_hist[5].exchange(0) + s_stat_hist[6].exchange(0) + s_stat_hist[7].exchange(0)),
							             s_stat_throttle_ns.exchange(0) / 1e6);
							s_stat_lat_sum = 0;
							s_stat_lat_max = 0;
						}
					}
					RingCapture(s_vsync_seq); // picture ring: vsync number = index of this Vsync command
					++s_vsync_seq;
					if (s_burst_pw >= 0 && s_burst_left.load(std::memory_order_acquire) > 0)
						BurstCaptureAfterVsync(static_cast<int>(hdr.a));
					Trace(4);
					s_queued_frames.fetch_sub(1, std::memory_order_acq_rel);
					s_queued_frames.notify_all();
				}
				break;

				case Cmd::WriteCSR:
					GSwriteCSR(hdr.a);
					break;

				case Cmd::SoftReset:
					GSgifSoftReset(hdr.a);
					break;

				case Cmd::Reset:
					GSreset(true);
					break;

				case Cmd::Resize:
					if (GSHasDisplayWindow())
						GSResizeDisplayWindow(hdr.a, hdr.b, g_gs_device->GetWindowScale());
					break;

				case Cmd::UpdateConfig:
				{
					u64 p;
					std::memcpy(&p, payload, sizeof(p));
					std::unique_ptr<KzgsConfig> cfg(reinterpret_cast<KzgsConfig*>(p));
					const Pcsx2Config::GSOptions opts = MakeOptions(*cfg);
					const bool vsync_changed = (opts.VsyncEnable != GSConfig.VsyncEnable);
					ApplyGlobals(*cfg, opts);
					GSUpdateConfig(opts);
					kzgs::SmaaInstall();
					if (vsync_changed)
						GSSetVSyncMode(opts.VsyncEnable ? GSVSyncMode::FIFO : GSVSyncMode::Disabled, false);
				}
				break;

				case Cmd::Sync:
				{
					u64 p;
					std::memcpy(&p, payload, sizeof(p));
					reinterpret_cast<SyncPoint*>(p)->Signal();
				}
				break;

				case Cmd::Readback:
				{
					u64 p;
					std::memcpy(&p, payload, sizeof(p));
					ReadbackRequest* req = reinterpret_cast<ReadbackRequest*>(p);
					DoReadback(req);
					req->sync.Signal();
				}
				break;

				case Cmd::Call:
				{
					u64 p;
					std::memcpy(&p, payload, sizeof(p));
					CallRequest* req = reinterpret_cast<CallRequest*>(p);
					req->fn();
					req->sync.Signal();
				}
				break;

				case Cmd::Quit:
					quit = true;
					break;
			}

			r += sizeof(CmdHeader) + hdr.size;
			s_read_pos.store(r, std::memory_order_seq_cst);
			if (s_notify_always || s_producer_waiting.load(std::memory_order_seq_cst))
				s_read_pos.notify_all();
			if (quit)
				break;
		}
	}

	struct OpenResult
	{
		SyncPoint sync;
		bool ok = false;
		std::string error;
	};

	static void GSThreadMain(KzgsConfig cfg, OpenResult* result)
	{
		SetThreadDescription(GetCurrentThread(), L"kzgs GS thread");

		SetupFolders(cfg);
		const Pcsx2Config::GSOptions opts = MakeOptions(cfg);
		ApplyGlobals(cfg, opts);

		const std::string shader_probe = Path::Combine(EmuFolders::Resources, "shaders/dx11/tfx.fx");
		if (!FileSystem::FileExists(shader_probe.c_str()))
		{
			result->error = "GS shaders not found (expected " + shader_probe +
							"). Call kzgs_stage_resources() on the exe target or set KzgsConfig::resourcesDir.";
			result->sync.Signal();
			return;
		}

		kzgs::ClearLastError();
		const bool ok = GSopen(opts, opts.Renderer, s_gs_regs, opts.VsyncEnable ? GSVSyncMode::FIFO : GSVSyncMode::Disabled, false);
		if (!ok)
		{
			result->error = kzgs::GetLastError();
			if (result->error.empty())
				result->error = "GSopen failed";
			result->sync.Signal();
			return;
		}

		kzgs::SmaaInstall();
		result->ok = true;
		result->sync.Signal();
		result = nullptr; // owned by the opener, which has returned

		GSThreadLoop();

		ReleaseScaled();
		ReleaseRing(); // on the GS thread, before the device goes
		GSclose();
	}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------------------------------------------------

bool kzgsOpen(void* hwnd, const KzgsConfig& cfg, uint8_t* privRegs, std::string* err)
{
	if (s_open.load())
	{
		if (err)
			*err = "kzgs is already open";
		return false;
	}
	if (!privRegs)
	{
		if (err)
			*err = "privRegs must point to a 0x2000-byte register block";
		return false;
	}

	Log::SetHostOutputLevel(LOGLEVEL_INFO, LogCallback);

	if (!s_ring)
		s_ring = static_cast<u8*>(_aligned_malloc(RING_SIZE, 64));
	s_write_pos.store(0);
	s_read_pos.store(0);
	s_local_write = 0;
	s_queued_frames.store(0);

	s_caller_regs = privRegs;
	std::memcpy(s_gs_regs, privRegs, sizeof(s_gs_regs));
	kzgs::SetRenderWindow(hwnd);

	OpenResult result;
	s_gs_thread = std::thread(GSThreadMain, cfg, &result);
	result.sync.Wait();
	if (!result.ok)
	{
		s_gs_thread.join();
		if (err)
			*err = result.error;
		return false;
	}

	s_open.store(true);
	return true;
}

void kzgsClose()
{
	if (!s_open.load())
		return;
	Push(Cmd::Quit);
	s_gs_thread.join();
	if (s_present_log_path)
	{
		if (FILE* f = std::fopen(s_present_log_path, "w"))
		{
			std::fprintf(f, "ns,field,vsync_us\n");
			for (const auto& l : s_present_log)
				std::fprintf(f, "%lld,%lld,%lld\n", l[0], l[1], l[2]);
			std::fclose(f);
		}
	}
	s_open.store(false);
	s_caller_regs = nullptr;
}

bool kzgsIsOpen()
{
	return s_open.load();
}

void kzgsGifTransfer(int path, const uint8_t* data, uint32_t qwords)
{
	if (!s_open.load(std::memory_order_relaxed) || !data || qwords == 0)
		return;
	const u32 p = static_cast<u32>(std::clamp(path, 1, 3));
	const u32 chunk_qw = MAX_TRANSFER_CHUNK / 16;
	while (qwords > 0)
	{
		const u32 n = std::min(qwords, chunk_qw);
		Push(Cmd::Transfer, p | ((n == qwords) ? TRANSFER_END_OF_PACKET : 0u), n, data, n * 16);
		data += static_cast<size_t>(n) * 16;
		qwords -= n;
	}
}

void kzgsSetWideRatio(float ratio)
{
	s_wide_ratio.store(ratio > 0.0f ? ratio : 0.0f, std::memory_order_relaxed);
}

extern std::atomic<bool> g_kzgs_show_fps; // shim/ImGuiShim.cpp

void kzgsSetButtonIcons(int style)
{
	KzSetButtonIconStyle(style);
}

void kzgsSetMenuFont(bool sharp)
{
	KzSetMenuFontSharp(sharp);
}

void kzgsSetBattleHud(int mode)
{
	KzSetHudMode(mode);
}

bool kzgsTakeHudSource(uint32_t* rgba)
{
	return KzTakeHudSource(rgba);
}

void kzgsSetHudFrames(const uint8_t* gray, const uint32_t* reference)
{
	KzSetHudFrames(gray, reference);
}

void kzgsSetShowFps(bool show)
{
	g_kzgs_show_fps.store(show, std::memory_order_relaxed);
}

void kzgsVsync(int field, bool regsWritten, bool wide)
{
	if (!s_open.load(std::memory_order_relaxed))
		return;

	VsyncPayload p;
	std::memcpy(p.regset1, s_caller_regs, sizeof(p.regset1));
	std::memcpy(&p.csr, s_caller_regs + 0x1000, sizeof(p.csr));
	std::memcpy(&p.imr, s_caller_regs + 0x1010, sizeof(p.imr));
	std::memcpy(&p.siglblid, s_caller_regs + 0x1080, sizeof(p.siglblid));

	// Frame pacing: don't let the game run more than N frames ahead of the GPU.
	s32 queued = s_queued_frames.fetch_add(1, std::memory_order_acq_rel) + 1;
	if (s_stats_on)
	{
		s_stat_push_ns[s_stat_push_count.fetch_add(1) % 64].store(StatNowNs(), std::memory_order_release);
		s_stat_hist[std::min<s32>(queued, 7)].fetch_add(1);
	}
	Push(Cmd::Vsync, static_cast<u32>(field & 1), (regsWritten ? 1u : 0u) | (wide ? 2u : 0u), &p, sizeof(p));
	Trace(9, static_cast<u32>(queued));
	const bool throttled = queued > s_max_queued_frames;
	if (throttled)
		Trace(5);
	const s64 throttle_t0 = (s_stats_on && queued > s_max_queued_frames) ? StatNowNs() : 0;
	while (queued > s_max_queued_frames)
	{
		s_queued_frames.wait(queued, std::memory_order_acquire);
		queued = s_queued_frames.load(std::memory_order_acquire);
	}
	if (throttle_t0)
		s_stat_throttle_ns.fetch_add(StatNowNs() - throttle_t0);
	if (throttled)
		Trace(6);
}

bool kzgsVsyncTry(int field, bool regsWritten, bool wide)
{
	if (!s_open.load(std::memory_order_relaxed))
		return true;
	if (s_queued_frames.load(std::memory_order_acquire) > s_max_queued_frames)
		return false;
	VsyncPayload p;
	std::memcpy(p.regset1, s_caller_regs, sizeof(p.regset1));
	std::memcpy(&p.csr, s_caller_regs + 0x1000, sizeof(p.csr));
	std::memcpy(&p.imr, s_caller_regs + 0x1010, sizeof(p.imr));
	std::memcpy(&p.siglblid, s_caller_regs + 0x1080, sizeof(p.siglblid));
	const s32 queued = s_queued_frames.fetch_add(1, std::memory_order_acq_rel) + 1;
	if (s_stats_on)
	{
		s_stat_push_ns[s_stat_push_count.fetch_add(1) % 64].store(StatNowNs(), std::memory_order_release);
		s_stat_hist[std::min<s32>(queued, 7)].fetch_add(1);
	}
	Push(Cmd::Vsync, static_cast<u32>(field & 1), (regsWritten ? 1u : 0u) | (wide ? 2u : 0u), &p, sizeof(p));
	Trace(9, static_cast<u32>(queued));
	return true;
}

void kzgsWriteCSR(uint32_t csr)
{
	if (s_open.load(std::memory_order_relaxed))
		Push(Cmd::WriteCSR, csr);
}

void kzgsSoftReset(uint32_t mask)
{
	if (s_open.load(std::memory_order_relaxed))
		Push(Cmd::SoftReset, mask);
}

void kzgsReset()
{
	if (s_open.load(std::memory_order_relaxed))
		Push(Cmd::Reset);
}

void kzgsResize(int width, int height)
{
	if (s_open.load(std::memory_order_relaxed) && width > 0 && height > 0)
		Push(Cmd::Resize, static_cast<u32>(width), static_cast<u32>(height));
}

void kzgsUpdateConfig(const KzgsConfig& cfg)
{
	if (s_open.load(std::memory_order_relaxed))
		PushPtr(Cmd::UpdateConfig, new KzgsConfig(cfg));
}

void kzgsSync()
{
	if (!s_open.load(std::memory_order_relaxed))
		return;
	SyncPoint sp;
	PushPtr(Cmd::Sync, &sp);
	sp.Wait();
}

bool kzgsReadback(std::vector<uint8_t>& rgba, int& width, int& height, int presentWidth, int presentHeight)
{
	if (!s_open.load(std::memory_order_relaxed))
		return false;
	ReadbackRequest req;
	req.rgba = &rgba;
	req.width = &width;
	req.height = &height;
	req.present_w = presentWidth;
	req.present_h = presentHeight;
	if (s_rb_timing)
		req.push_ns = RbNowNs();
	PushPtr(Cmd::Readback, &req);
	req.sync.Wait();
	return req.ok;
}

bool kzgsReadbackScaled(std::vector<uint8_t>& rgba, int& width, int& height, int maxWidth, int maxHeight)
{
	if (!s_open.load(std::memory_order_relaxed) || maxWidth <= 0 || maxHeight <= 0)
		return false;
	ReadbackRequest req;
	req.rgba = &rgba;
	req.width = &width;
	req.height = &height;
	req.scale_w = maxWidth;
	req.scale_h = maxHeight;
	if (s_rb_timing)
		req.push_ns = RbNowNs();
	PushPtr(Cmd::Readback, &req);
	req.sync.Wait();
	return req.ok;
}

void kzgsRingConfigure(int slots, int width, int height)
{
	const unsigned long long sl = static_cast<unsigned long long>(std::clamp(slots, 0, 255));
	const unsigned long long cfg = sl == 0 ? 0ull : (sl << 40) | (static_cast<unsigned long long>(std::clamp(width, 1, 0xFFFFF)) << 20) | static_cast<unsigned long long>(std::clamp(height, 1, 0xFFFFF));
	s_ring_cfg.store(cfg, std::memory_order_release);
	s_ring_epoch.fetch_add(1u, std::memory_order_acq_rel); // after the cfg: the GS thread rebuilds (and forgets old pictures) at its next capture
}

int kzgsRingReadback(unsigned long long vsyncNumber, std::vector<uint8_t>& rgba, int& width, int& height)
{
	if (!s_open.load(std::memory_order_relaxed))
		return -2;
	ReadbackRequest req;
	req.rgba = &rgba;
	req.width = &width;
	req.height = &height;
	req.ring_seq = static_cast<long long>(vsyncNumber);
	if (s_rb_timing)
		req.push_ns = RbNowNs();
	PushPtr(Cmd::Readback, &req);
	req.sync.Wait();
	return req.ok ? 1 : req.ring_status; // 1 ok, 0 not captured yet, -1 evicted, -2 unavailable
}

void kzgsRingRange(unsigned long long* firstValid, unsigned long long* newestPlusOne)
{
	*newestPlusOne = s_ring_newest.load(std::memory_order_acquire);
	*firstValid = s_ring_first.load(std::memory_order_acquire);
	if (s_ring_built_epoch.load(std::memory_order_acquire) != s_ring_epoch.load(std::memory_order_acquire))
		*firstValid = ~0ull; // a reconfigure is pending: the old build is not readable
}

void kzgsRingStats(unsigned long long* captures, unsigned long long* overwrites)
{
	*captures = s_ring_captures.load(std::memory_order_relaxed);
	*overwrites = s_ring_overwrites.load(std::memory_order_relaxed);
}

void kzgs::RunOnGSThread(std::function<void()> fn)
{
	if (!s_open.load(std::memory_order_relaxed))
		return;
	CallRequest req;
	req.fn = std::move(fn);
	PushPtr(Cmd::Call, &req);
	req.sync.Wait();
}

void kzgsSetLogCallback(KzgsLogFn fn)
{
	s_log_fn = fn;
}

void kzgsSetTraceHook(KzgsTraceFn fn)
{
	s_trace_fn = fn;
}

void kzgsBurstArm(int count, int presentWidth, int presentHeight)
{
	std::lock_guard<std::mutex> lock(s_burst_mutex);
	s_burst_frames.clear();
	s_burst_pw = presentWidth;
	s_burst_ph = presentHeight;
	s_burst_left.store(std::max(count, 0), std::memory_order_release);
	if (presentWidth < 0 && count > 0)
		kzgs::RunOnGSThread([] { kzgs::PresentCapture(&BurstPresentSink); });
}

bool kzgsBurstTake(std::vector<KzgsBurstFrame>& out)
{
	if (s_burst_left.load(std::memory_order_acquire) > 0)
		return false;
	if (s_burst_pw < 0)
		kzgs::RunOnGSThread([] { kzgs::PresentCapture(nullptr); });
	std::lock_guard<std::mutex> lock(s_burst_mutex);
	out = std::move(s_burst_frames);
	s_burst_frames.clear();
	return true;
}
