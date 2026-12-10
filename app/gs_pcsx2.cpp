// PCSX2's hardware GS renderer (kzgs, GPL-3.0+; see external/kzgs/VENDORED.txt) as a second GS
// renderer, chosen with --gs pcsx2. The toolkit's CPU rasteriser stays the default.
//
// Why: in the first battle the CPU GS backend was the limit (the game thread waited about 40% of
// the time in its Submit, the GS thread was 70% busy on about 480,000 small textured triangles a
// second, and more raster threads changed nothing). Three other PS2Recomp projects (KillzoneRecomp,
// battlestadium-don, urban-reign-recomp) moved to PCSX2's GS as a library.
//
// How it fits (the host-GS hook in our PS2Recomp fork, runtime/ps2_host_gs.h):
// - Every GIF packet the GIF arbiter drains, and every register write the HLE GS library stubs
//   make, goes to kzgsGifTransfer with its PATH. In exclusive mode the CPU GS sees only packets
//   that write SIGNAL/FINISH/LABEL, so the CSR bits the game polls still come from it.
// - At each guest VBlank the privileged registers (PS2Memory::gs()) are copied into the PCSX2
//   GSPrivRegSet layout and kzgsVsyncTry presents a frame, unless nothing changed since the last.
// - kzgs runs surfaceless (no window of its own). The runtime's raylib window asks for the latest
//   frame (kzgsReadback) and shows it like the CPU GS's frame, so movies, --shots-dir screenshots
//   and the debug UI keep working.
// The register layout, the NTSC SMODE1/SYNCV fallbacks and the skip-unchanged-frames rule follow
// KillzoneRecomp's src/kz_gs.cpp (drakolordx7, MIT), written again for this runtime.
#include "gs_pcsx2.h"
#include "wide2d.h"
#include "fig_present.h"
#include "flip_counter.h"
#include "timeline_log.h"
#include "vu1_microvu.h"

#include "kzgs.h"
#include "ps2_runtime.h"
#include "runtime/ps2_host_gs.h"
#include "runtime/ps2_memory.h"

#include "raylib.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Defined in the fork's ps2_runtime.cpp (declared here: runtime headers are an ABI).
void ps2SetPresentSeqSource(uint64_t (*source)());
bool ps2PresentedFrame(const uint8_t **rgba, uint32_t *w, uint32_t *h, float *src4, float *dst4);

int64_t ps2xLastVblankDeadlineNs() noexcept; // fork: EeScheduler.cpp (picture-queue P0; INT64_MIN = run-ahead off)

namespace kessen2
{
    namespace
    {
        KzgsConfig g_config; // kept for live changes (setGsUpscale)
        GsRenderer g_renderer = GsRenderer::Cpu;
        bool g_open = false;
        PS2Runtime *g_runtime = nullptr;

        // The block kzgs reads at every kzgsVsync (PCSX2 GSPrivRegSet layout, 0x2000 bytes). Only
        // the thread that calls kzgsVsync writes it.
        alignas(16) uint8_t g_privRegs[0x2000] = {};
        uint8_t g_lastDisplayRegs[0xF0] = {};
        bool g_presentedOnce = false;
        uint64_t g_realVsync = 0; // vsync of the last real present (game thread)

        std::atomic<uint64_t> g_packetsSinceVsync{0};
        std::atomic<uint64_t> g_pathPackets[4]{};
        std::atomic<uint64_t> g_pathQwords[4]{};
        std::atomic<uint64_t> g_vsyncs{0};
        std::atomic<uint64_t> g_presented{0};
        std::atomic<uint64_t> g_skippedBusy{0};
        std::atomic<uint64_t> g_presentedSeq{0};
        // PS2X_PERF_LOG: host time the EE thread spends handing packets to kzgs, by PATH.
        bool g_perfLogFn()
        {
            static const bool on = std::getenv("PS2X_PERF_LOG") != nullptr;
            return on;
        }
        std::atomic<uint64_t> g_pathNs[4]{};

        // Window side: the frame last read back, reused until a newer one was presented.
        std::mutex g_frameMutex;
        std::vector<uint8_t> g_frame;
        uint32_t g_frameWidth = 0u;
        uint32_t g_frameHeight = 0u;
        uint64_t g_frameSeq = ~0ull;
        int g_picqW = 0, g_picqH = 0;
        std::pair<int, int> g_frameTarget{0, 0}; // scaled readback size of g_frame, {0, 0} = full
        uint64_t g_readbacks = 0u;

        // Picture queue (PS2X_PICTURE_QUEUE=1, needs PS2X_RUN_AHEAD_MS > 0; 2026-12-09, prototype, off by default).
        // The guest thread stamps every vsync it queues with the VBlank's nominal host deadline; the host window thread shows the
        // newest ring picture whose deadline (minus a presenter budget) has passed, so a host hitch shorter than the lead is
        // not seen. kzgs's vsync numbering = the order of successful kzgsVsyncTry calls here.
        constexpr uint64_t kStampN = 128u;
        std::atomic<int64_t> g_stampDeadline[kStampN];
        std::atomic<uint64_t> g_stampSeq[kStampN]; // vsync number + 1
        std::atomic<uint64_t> g_pushed{0u};        // vsyncs queued to kzgs so far
        long long picqRunAheadMs()
        {
            static const long long v = []
            {
                const char *e = std::getenv("PS2X_RUN_AHEAD_MS");
                return e && *e ? std::clamp<long long>(std::strtoll(e, nullptr, 10), 0ll, 2000ll) : 0ll;
            }();
            return v;
        }
        bool picqOn()
        {
            static const bool on = [] { const char *e = std::getenv("PS2X_PICTURE_QUEUE"); return e && std::string(e) == "1" && picqRunAheadMs() > 0; }();
            return on;
        }
        void notePush() // guest thread only, after a successful kzgsVsyncTry
        {
            const uint64_t n = g_pushed.load(std::memory_order_relaxed);
            int64_t deadline = ps2xLastVblankDeadlineNs();
            if (deadline == std::numeric_limits<int64_t>::min())
                deadline = std::chrono::steady_clock::now().time_since_epoch().count();
            g_stampSeq[n % kStampN].store(0u, std::memory_order_relaxed); // slot being rewritten: readers skip it
            std::atomic_thread_fence(std::memory_order_release);
            g_stampDeadline[n % kStampN].store(deadline, std::memory_order_relaxed);
            g_stampSeq[n % kStampN].store(n + 1u, std::memory_order_release);
            g_pushed.store(n + 1u, std::memory_order_release);
        }
        double g_readbackSeconds = 0.0;

        void put64(uint32_t offset, uint64_t value)
        {
            std::memcpy(g_privRegs + offset, &value, sizeof(value));
        }

        // Runtime GSRegisters -> PCSX2 GSPrivRegSet.
        void snapshotPrivRegs()
        {
            const GSRegisters &r = g_runtime->memory().gs();
            // sceGsResetGraph is an HLE stub and never programs the CRTC sync registers. PCSX2 takes
            // the video mode from SMODE1.CMOD/LC (0 = VESA) and field flipping from SYNCV.VFP, so
            // use the NTSC values libgraph writes when they are unset (values as in KillzoneRecomp).
            constexpr uint64_t kNtscSmode1 = 0x0000000740834504ull; // CMOD=2 (NTSC), LC=32
            constexpr uint64_t kNtscSyncv = 0x00C7800601A01801ull;  // VFP=1
            put64(0x000, r.pmode);
            put64(0x010, r.smode1 ? r.smode1 : kNtscSmode1);
            put64(0x020, r.smode2);
            put64(0x030, r.srfsh);
            put64(0x040, r.synch1);
            put64(0x050, r.synch2);
            put64(0x060, r.syncv ? r.syncv : kNtscSyncv);
            put64(0x070, r.dispfb1);
            put64(0x080, r.display1);
            put64(0x090, r.dispfb2);
            put64(0x0A0, r.display2);
            put64(0x0B0, r.extbuf);
            put64(0x0C0, r.extdata);
            put64(0x0D0, r.extwrite);
            put64(0x0E0, r.bgcolor);
            put64(0x1000, r.csr.load(std::memory_order_acquire));
            put64(0x1010, r.imr);
            put64(0x1040, r.busdir);
            put64(0x1080, r.siglblid);
        }

        // K2_GS_TRACE=<file> (debugging): records every GIF packet and VBlank in kzgs_replay's KZ_GS_TRACE format
        // ({type 1 GIF | 2 vsync, path | field, size} + data), so renderer settings can be compared offline.
        std::mutex g_traceMutex;
        FILE *g_trace = nullptr;

        // K2_GS_TRACE_MARKS=1 (with K2_GS_TRACE; stage 4 timing check, docs/interpolation-progress.md "Stage 4 plan"):
        // a type-3 record {PMODE, DISPFB1, DISPFB2} (3 x u64, arg 0) whenever one of them changed, written before the
        // next record, so the trace says on which side of each packet the game moved the display. kzgs_replay stops at
        // type 3: such traces are for the offline scripts (work/interp/battle/figs/s6_*.py), not for kzgs_replay.
        // The registers are sampled only on the game thread, which is the thread that writes them (the HLE GS stubs):
        // at its own packets (PATH2/3) and at every vsync. A change is therefore placed exactly against game-thread
        // packets, and only bounded (by the next game-thread packet or vsync) against PATH1 packets from the VU1 worker.
        // Without K2_GS_TRACE_MARKS the trace is as before: type 1 and 2 only, same bytes.
        std::atomic<std::thread::id> g_gameThread{};
        std::atomic<int> g_captureVsyncs{0}; // F9 bug capture: vsyncs left to record
        std::atomic<uint32_t> g_presentKinds{0}; // one bit per picture presented, newest in bit 0; 1 = in-between

        void traceMarkLocked() // g_traceMutex held, g_trace open
        {
            static const bool marks = []
            {
                const char *v = std::getenv("K2_GS_TRACE_MARKS");
                return v && v[0] == '1';
            }();
            if (!marks || !g_runtime || std::this_thread::get_id() != g_gameThread.load(std::memory_order_relaxed))
                return;
            const GSRegisters &r = g_runtime->memory().gs();
            const uint64_t now[3] = {r.pmode, r.dispfb1, r.dispfb2};
            static uint64_t last[3] = {~0ull, ~0ull, ~0ull};
            if (std::memcmp(now, last, sizeof(now)) == 0)
                return;
            std::memcpy(last, now, sizeof(now));
            const uint32_t mh[3] = {3u, 0u, static_cast<uint32_t>(sizeof(now))};
            std::fwrite(mh, sizeof(mh), 1, g_trace);
            std::fwrite(now, sizeof(now), 1, g_trace);
        }

        // The mark and its record are written under one lock hold, so a record from the other thread cannot fall
        // between them.
        void traceVsyncWithMark(int field)
        {
            std::lock_guard<std::mutex> lock(g_traceMutex);
            if (!g_trace)
                return;
            traceMarkLocked();
            const uint32_t hdr[3] = {2u, static_cast<uint32_t>(field), static_cast<uint32_t>(sizeof(g_privRegs))};
            std::fwrite(hdr, sizeof(hdr), 1, g_trace);
            std::fwrite(g_privRegs, sizeof(g_privRegs), 1, g_trace);
        }

        void tracePacketWithMark(int path, const uint8_t *data, uint32_t sizeBytes)
        {
            std::lock_guard<std::mutex> lock(g_traceMutex);
            if (!g_trace)
                return;
            traceMarkLocked();
            const uint32_t size = sizeBytes & ~15u;
            const uint32_t hdr[3] = {1u, static_cast<uint32_t>(path), size};
            std::fwrite(hdr, sizeof(hdr), 1, g_trace);
            std::fwrite(data, size, 1, g_trace);
        }

        void onGifPacket(void *, int path, const uint8_t *data, uint32_t sizeBytes)
        {
            if (path < 1 || path > 3 || sizeBytes < 16u)
                return;
            if (g_trace)
                tracePacketWithMark(path, data, sizeBytes);
            data = wide2d::rewrite(path, data, sizeBytes); // widescreen 2D; the trace keeps the game's packet
            if (figpresent::on()) // experimental in-between pictures (fig_present.h)
                figpresent::onPacket(path, data, sizeBytes);
            if (flipcount::enabled()) // K2_FLIP_COUNT=1: at the trace's record point, before the transfer
                flipcount::onPacket(path);
            g_pathPackets[path].fetch_add(1u, std::memory_order_relaxed);
            g_pathQwords[path].fetch_add(sizeBytes / 16u, std::memory_order_relaxed);
            if (g_perfLogFn())
            {
                const auto t0 = std::chrono::steady_clock::now();
                kzgsGifTransfer(path, data, sizeBytes / 16u);
                g_pathNs[path].fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                                   std::chrono::steady_clock::now() - t0)
                                                                   .count()),
                                         std::memory_order_relaxed);
            }
            else
                kzgsGifTransfer(path, data, sizeBytes / 16u);
            g_packetsSinceVsync.fetch_add(1u, std::memory_order_relaxed);
        }

        // K2_FIG_PRESENT (experimental): the presenter's way into the GS. Game thread only.
        void figTransfer(int path, const uint8_t *data, uint32_t bytes)
        {
            // The in-between's PATH2 packets are the game's own, recorded in front of onGifPacket: place their 2D as
            // the real frame's, or it jumps between the two positions at 60 Hz.
            data = wide2d::rewrite(path, data, bytes);
            kzgsGifTransfer(path, data, bytes / 16u);
        }
        bool figPresent(int field)
        {
            const bool ok = kzgsVsyncTry(field, true);
            if (ok)
            {
                if (picqOn() && kzgsIsOpen())
                    notePush();
                g_presentedOnce = true;
                g_presented.fetch_add(1u, std::memory_order_relaxed);
                g_presentedSeq.fetch_add(1u, std::memory_order_release);
            }
            return ok;
        }

        bool figRealPending()
        {
            return g_packetsSinceVsync.load(std::memory_order_relaxed) != 0u;
        }

        bool figRealShown()
        {
            return g_realVsync + 1u == g_vsyncs.load(std::memory_order_relaxed);
        }

        // Picture-queue P0 (2026-12-09, diagnostics, PS2X_RUN_AHEAD_MS > 0 and PS2X_PERF_LOG): the lead of each real present
        // (time its nominal moment is still ahead of the host clock = how long a queue could have held it), per 300 VBlanks.
        void presentLeadStat(bool presented)
        {
            static int64_t minUs = std::numeric_limits<int64_t>::max(), sumUs = 0;
            static uint32_t vblanks = 0, presents = 0, neg = 0, skipped = 0;
            static const bool perf = std::getenv("PS2X_PERF_LOG") != nullptr;
            if (!perf)
                return;
            const int64_t deadline = ps2xLastVblankDeadlineNs();
            if (deadline == std::numeric_limits<int64_t>::min())
                return;
            const int64_t lead = (deadline - std::chrono::steady_clock::now().time_since_epoch().count()) / 1000; // us, at submission
            ++vblanks;
            if (presented)
            {
                ++presents;
                minUs = std::min(minUs, lead);
                sumUs += lead;
                if (lead < 0)
                    ++neg;
            }
            else
                ++skipped;
            if (vblanks >= 300)
            {
                std::fprintf(stderr, "[picq] pres+busyskip=%u presents=%u skipped_busy=%u lead_at_present_ms min=%.1f avg=%.1f late(lead<0)=%u\n",
                             vblanks, presents, skipped, presents ? minUs / 1000.0 : 0.0, presents ? sumUs / 1000.0 / presents : 0.0, neg);
                minUs = std::numeric_limits<int64_t>::max();
                sumUs = 0;
                vblanks = presents = neg = skipped = 0;
            }
        }

        void onVsync(void *, uint64_t, int field)
        {
            wide2d::vsync();
            g_vsyncs.fetch_add(1u, std::memory_order_relaxed);
            g_gameThread.store(std::this_thread::get_id(), std::memory_order_relaxed); // the guest thread (trace marks)
            snapshotPrivRegs();
            {
                uint64_t vpm, vf1, vf2; // K2_FIG_INTERP=replay-shadow: the guest's kind-6 VU1 pointer ends here, and flips are counted
                std::memcpy(&vpm, g_privRegs + 0x000, 8);
                std::memcpy(&vf1, g_privRegs + 0x070, 8);
                std::memcpy(&vf2, g_privRegs + 0x090, 8);
                vu1OnVsync(vpm, vf1, vf2);
            }
            if (tlog::on()) // K2_TIMELINE: every vsync with the display registers (flips are found offline)
            {
                uint64_t pm, f1, f2;
                std::memcpy(&pm, g_privRegs + 0x000, 8);
                std::memcpy(&f1, g_privRegs + 0x070, 8);
                std::memcpy(&f2, g_privRegs + 0x090, 8);
                tlog::add('V', static_cast<uint32_t>(pm & 0xFFu), static_cast<uint32_t>(g_vsyncs.load(std::memory_order_relaxed)), f1, f2);
            }
            if (flipcount::enabled()) // before the early returns: every vsync is counted
            {
                uint64_t pm, f1, f2;
                std::memcpy(&pm, g_privRegs + 0x000, 8);
                std::memcpy(&f1, g_privRegs + 0x070, 8);
                std::memcpy(&f2, g_privRegs + 0x090, 8);
                flipcount::onVsync(pm, f1, f2);
            }
            if (g_trace)
                traceVsyncWithMark(field);
            if (g_captureVsyncs > 0 && --g_captureVsyncs == 0) // F9 bug capture: close its trace
            {
                std::lock_guard<std::mutex> lock(g_traceMutex);
                if (g_trace)
                    std::fclose(g_trace);
                g_trace = nullptr;
            }
            if (figpresent::on())
            {
                const figpresent::Host host{&figTransfer, &figPresent, &vu1LiveIdle, &figRealPending, &figRealShown};
                const uint64_t shownBefore = figpresent::shownCount();
                if (figpresent::onVsync(host, g_privRegs, field))
                {
                    if (figpresent::shownCount() != shownBefore)
                        g_presentKinds = (g_presentKinds.load() << 1) | 1u;
                    return; // the in-between was presented at this vsync
                }
            }
            // Most VBlanks while the game waits show the frame already presented: no new packets and
            // the same display registers. Presenting it again would cost a full GS vsync.
            const bool newPackets = g_packetsSinceVsync.load(std::memory_order_relaxed) != 0u;
            const bool regsChanged = std::memcmp(g_lastDisplayRegs, g_privRegs, sizeof(g_lastDisplayRegs)) != 0;
            if (g_presentedOnce && !newPackets && !regsChanged)
                return;
            // Non-blocking: when the GS thread is behind, this VBlank's present is dropped and the
            // next one shows the newest frame (the packets stay queued). A blocking kzgsVsync stalled
            // the whole EE in KillzoneRecomp (its issue #9).
            if (!kzgsVsyncTry(field, regsChanged || !g_presentedOnce))
            {
                g_skippedBusy.fetch_add(1u, std::memory_order_relaxed);
                presentLeadStat(false);
                if (flipcount::enabled())
                    flipcount::onPresentDropped();
                return;
            }
            if (picqOn() && kzgsIsOpen())
                notePush();
            g_packetsSinceVsync.store(0u, std::memory_order_relaxed);
            g_presentKinds = g_presentKinds.load() << 1;
            g_realVsync = g_vsyncs.load(std::memory_order_relaxed);
            std::memcpy(g_lastDisplayRegs, g_privRegs, sizeof(g_lastDisplayRegs));
            g_presentedOnce = true;
            g_presented.fetch_add(1u, std::memory_order_relaxed);
            g_presentedSeq.fetch_add(1u, std::memory_order_release);
            presentLeadStat(true);
        }

        // K2_FRAME_TIMING=1: host-side cost of a frame, averaged over 5 s (window thread only).
        void frameTiming(int part, std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to)
        {
            static const bool on = std::getenv("K2_FRAME_TIMING") != nullptr;
            if (!on)
                return;
            static double ms[3] = {};
            static uint64_t n[3] = {};
            static auto since = to;
            ms[part] += std::chrono::duration<double, std::milli>(to - from).count();
            ++n[part];
            if (to - since < std::chrono::seconds(5))
                return;
            const auto avg = [&](int i) { return n[i] ? ms[i] / static_cast<double>(n[i]) : 0.0; };
            std::fprintf(stderr, "[timing:app] readback_ms=%.2f alpha_ms=%.2f copy_out_ms=%.2f calls=%llu\n", avg(0), avg(1), avg(2),
                         static_cast<unsigned long long>(n[2]));
            for (int i = 0; i < 3; ++i)
                ms[i] = 0.0, n[i] = 0;
            since = to;
        }

        // The GPU scales the frame to the size of the picture box in the window (before a zoom crop) before it is read
        // back: reading 6x frames at full size cost weak GPUs a third of the frame rate. K2_READBACK_SIZE=off reads
        // the frame at internal resolution; "WxH" scales as if the box had that size (tests); unset or "auto" = the box.
        // {0, 0}: the frame at internal resolution. Window thread only.
        std::pair<int, int> readbackSize()
        {
            static const char *const setting = std::getenv("K2_READBACK_SIZE");
            static std::pair<int, int> logged{0, 0};
            std::pair<int, int> size{0, 0};
            if (setting && std::strcmp(setting, "off") == 0)
                return size;
            if (!setting || std::strcmp(setting, "auto") == 0)
            {
                const uint8_t *rgba = nullptr;
                uint32_t fw = 0, fh = 0;
                float src[4] = {}, dst[4] = {};
                if (ps2PresentedFrame(&rgba, &fw, &fh, src, dst) && src[3] > 0.0f && GetScreenWidth() > 0 && GetScreenHeight() > 0)
                {
                    const float sx = static_cast<float>(GetRenderWidth()) / static_cast<float>(GetScreenWidth());
                    const float sy = static_cast<float>(GetRenderHeight()) / static_cast<float>(GetScreenHeight());
                    size = {static_cast<int>(dst[2] * sx + 0.5f), static_cast<int>(dst[3] * sy * fh / src[3] + 0.5f)};
                }
            }
            else if (std::sscanf(setting, "%dx%d", &size.first, &size.second) != 2)
                size = {0, 0};
            if (size.first <= 0 || size.second <= 0)
                return {0, 0};
            if (size != logged)
            {
                logged = size;
                std::fprintf(stderr, "[kessen2] readback scaled to at most %dx%d\n", size.first, size.second);
            }
            return size;
        }

        // Picture queue, host window thread, g_frameMutex held. false = not usable (the caller shows the current frame as before).
        bool picqCopyFrame(std::vector<uint8_t> &rgba, uint32_t &width, uint32_t &height)
        {
            using clock = std::chrono::steady_clock;
            static const int64_t budgetNs = []
            {
                const char *e = std::getenv("PS2X_PICQ_BUDGET_MS");
                const double ms = e && *e ? std::atof(e) : 12.0;
                return static_cast<int64_t>((std::isfinite(ms) ? std::clamp(ms, 0.0, 100.0) : 12.0) * 1e6);
            }();
            static std::pair<int, int> cfgTarget{-1, -1};
            static bool picqDisabled = false;
            static int64_t shownSeq = -1;
            static bool everShown = false; // g_frame holds a queue picture (kept across a resize: hold, not black)
            static std::vector<uint8_t> readbackBuf;
            static clock::time_point lastNew{}, statSince = clock::now();
            static uint64_t watchdogs = 0, calls = 0, shown = 0, repeats = 0, skippedSlots = 0, missing = 0, evicted = 0, noneDue = 0, over25 = 0, over50 = 0;
            static double rbSum = 0, rbMax = 0, ageAfterMax = -1e9, ageMin = 1e9, ageSum = 0, ageMax = -1e9, occSum = 0, occMin = 1e9, intervalMax = 0;
            const std::pair<int, int> target = readbackSize();
            if (picqDisabled)
                return false;
            if (target.first <= 0)
            {
                shownSeq = -1; // the legacy path will overwrite g_frame
                everShown = false;
                if (cfgTarget.first > 0)
                    kzgsRingConfigure(0, 0, 0); // stop capturing while the legacy path is in use
                cfgTarget = {-1, -1};
                return false;
            }
            if (target != cfgTarget)
            {
                const long long slots = (picqRunAheadMs() * 1000 + 16666) / 16667 + 8;
                if (slots > 64)
                {
                    picqDisabled = true;
                    kzgsRingConfigure(0, 0, 0);
                    std::fprintf(stderr, "[picq1] run-ahead %lld ms needs %lld slots (> 64): picture queue off\n", picqRunAheadMs(), slots);
                    return false;
                }
                kzgsRingConfigure(static_cast<int>(slots), target.first, target.second);
                cfgTarget = target;
                shownSeq = -1; // the ring was rebuilt: its old pictures are gone
                std::fprintf(stderr, "[picq1] ring %lld slots, box %dx%d, run-ahead %lld ms, budget %.1f ms\n", slots, target.first, target.second,
                             picqRunAheadMs(), budgetNs / 1e6);
            }
            const uint64_t pushed = g_pushed.load(std::memory_order_acquire);
            if (pushed == 0u)
                return false;
            ++calls;
            const int64_t nowNs = clock::now().time_since_epoch().count();
            int64_t chosen = -1;
            int64_t chosenDeadline = 0;
            unsigned long long ringFirst = ~0ull, captured = 0; // readable range of the current ring build (vsync numbers)
            kzgsRingRange(&ringFirst, &captured);
            for (uint64_t back = 1; back <= kStampN && back <= pushed; ++back)
            {
                const uint64_t k = pushed - back;
                if (ringFirst == ~0ull || k < ringFirst || k + 1u > captured || g_stampSeq[k % kStampN].load(std::memory_order_acquire) != k + 1u)
                    continue;
                const int64_t d = g_stampDeadline[k % kStampN].load(std::memory_order_relaxed);
                std::atomic_thread_fence(std::memory_order_acquire);
                if (g_stampSeq[k % kStampN].load(std::memory_order_relaxed) != k + 1u) // rewritten while read
                    continue;
                if (d - budgetNs <= nowNs)
                {
                    chosen = static_cast<int64_t>(k);
                    chosenDeadline = d;
                    break;
                }
            }
            if (chosen < 0)
            {
                ++noneDue;
                // Nothing readable although the guest keeps queuing (ring rebuilt and never captured, allocation failed): after 1 s
                // overdue let the legacy path show the current frame rather than hold forever.
                const uint64_t lastK = pushed - 1u;
                if (g_stampSeq[lastK % kStampN].load(std::memory_order_acquire) == lastK + 1u &&
                    nowNs - g_stampDeadline[lastK % kStampN].load(std::memory_order_relaxed) > 1000000000ll && captured <= lastK)
                {
                    shownSeq = -1;
                    everShown = false;
                    return false;
                }
            }
            else if (chosen <= shownSeq)
                ++repeats; // also never steps back to an older picture
            else
            {
                const auto rb0 = clock::now();
                const int rc = kzgsRingReadback(static_cast<unsigned long long>(chosen), readbackBuf, g_picqW, g_picqH);
                if (rc == 1)
                {
                    const auto t = clock::now();
                    const double rbMs = std::chrono::duration<double, std::milli>(t - rb0).count();
                    rbSum += rbMs;
                    rbMax = std::max(rbMax, rbMs);
                    ageAfterMax = std::max(ageAfterMax, static_cast<double>(t.time_since_epoch().count() - chosenDeadline) / 1e6);
                    if (lastNew.time_since_epoch().count() != 0)
                    {
                        const double ms = std::chrono::duration<double, std::milli>(t - lastNew).count();
                        intervalMax = std::max(intervalMax, ms);
                        over25 += ms > 25.0;
                        over50 += ms > 50.0;
                    }
                    lastNew = t;
                    if (shownSeq >= 0 && chosen > shownSeq + 1)
                        skippedSlots += static_cast<uint64_t>(chosen - shownSeq - 1);
                    shownSeq = chosen;
                    everShown = true;
                    g_frame.swap(readbackBuf);
                    ++shown;
                    const double ageMs = static_cast<double>(nowNs - chosenDeadline) / 1e6;
                    ageMin = std::min(ageMin, ageMs);
                    ageMax = std::max(ageMax, ageMs);
                    ageSum += ageMs;
                    const double occ = static_cast<double>(pushed - 1u - static_cast<uint64_t>(chosen));
                    occSum += occ;
                    occMin = std::min(occMin, occ);
                    g_frameWidth = static_cast<uint32_t>(g_picqW);
                    g_frameHeight = static_cast<uint32_t>(g_picqH);
                    g_frameSeq = ~0ull; // the old path must read again if it is used later
                }
                else if (rc == -2)
                {
                    picqDisabled = true; // ring unavailable: the legacy path from now on
                    kzgsRingConfigure(0, 0, 0);
                    std::fprintf(stderr, "[picq1] ring unavailable: picture queue off, showing the current frame\n");
                    shownSeq = -1;
                    everShown = false;
                    return false;
                }
                else
                {
                    (rc == 0 ? missing : evicted)++;
                    // The first pictures can predate the ring (captured before it was configured) and a still screen sends no more:
                    // after 300 ms overdue with nothing shown yet, fall back to the current frame instead of black.
                    if (!everShown && nowNs - chosenDeadline > 300000000ll)
                        return false;
                }
            }
            // Watchdog: the guest keeps queuing (> 1.5 s of vsyncs beyond the shown picture) but no new picture came for 1.5 s (ring
            // rebuilt and silent, repeated map failures): leave the queue path for this tick and show the current frame.
            if (everShown && shownSeq >= 0 && static_cast<int64_t>(pushed) - 1 - shownSeq > 90 && lastNew.time_since_epoch().count() != 0 &&
                clock::now() - lastNew > std::chrono::milliseconds(1500))
            {
                ++watchdogs;
                shownSeq = -1;
                everShown = false;
                return false;
            }
            if (clock::now() - statSince >= std::chrono::seconds(5))
            {
                unsigned long long caps = 0, over = 0;
                kzgsRingStats(&caps, &over);
                std::fprintf(stderr,
                             "[picq1] calls=%llu new=%llu repeat=%llu none_due=%llu skipped_slots=%llu missing=%llu evicted=%llu interval_max_ms=%.1f >25ms=%llu >50ms=%llu "
                             "age_before_readback_ms min=%.1f avg=%.1f max=%.1f age_after_max_ms=%.1f readback_ms avg=%.1f max=%.1f watchdog=%llu queue_frames min=%.1f avg=%.1f ring_captures=%llu ring_read_evicted=%llu\n",
                             static_cast<unsigned long long>(calls), static_cast<unsigned long long>(shown), static_cast<unsigned long long>(repeats),
                             static_cast<unsigned long long>(noneDue), static_cast<unsigned long long>(skippedSlots), static_cast<unsigned long long>(missing),
                             static_cast<unsigned long long>(evicted), intervalMax, static_cast<unsigned long long>(over25), static_cast<unsigned long long>(over50),
                             shown ? ageMin : 0.0, shown ? ageSum / static_cast<double>(shown) : 0.0, shown ? ageMax : 0.0, shown ? ageAfterMax : 0.0, shown ? rbSum / static_cast<double>(shown) : 0.0, rbMax, static_cast<unsigned long long>(watchdogs), shown ? occMin : 0.0,
                             shown ? occSum / static_cast<double>(shown) : 0.0, caps, over);
                calls = shown = repeats = skippedSlots = missing = evicted = noneDue = over25 = over50 = 0;
                rbSum = rbMax = 0, ageAfterMax = -1e9;
                ageMin = 1e9, ageSum = 0, ageMax = -1e9, occSum = 0, occMin = 1e9, intervalMax = 0;
                statSince = clock::now();
            }
            if (g_frame.empty() || !everShown)
            {
                // warm-up: nothing due yet. Black, not the current frame (that is up to the lead early and would step back).
                width = static_cast<uint32_t>(std::min(target.first, 8192));
                height = static_cast<uint32_t>(std::min(target.second, 8192));
                rgba.assign(static_cast<size_t>(width) * height * 4u, 0u);
                return true;
            }
            rgba = g_frame;
            width = g_frameWidth;
            height = g_frameHeight;
            return true;
        }

        bool onCopyFrame(void *, std::vector<uint8_t> &rgba, uint32_t &width, uint32_t &height)
        {
            std::lock_guard<std::mutex> lock(g_frameMutex);
            if (picqOn() && picqCopyFrame(rgba, width, height))
                return true;
            const uint64_t seq = g_presentedSeq.load(std::memory_order_acquire);
            if (seq == 0u)
            {
                // Nothing presented yet: black, not the CPU GS's (empty) frame.
                width = 640u;
                height = 448u;
                rgba.assign(static_cast<size_t>(width) * height * 4u, 0u);
                return true;
            }
            // A new window size reads the same frame again, so a still picture is not left at the old size.
            const std::pair<int, int> target = readbackSize();
            if (seq != g_frameSeq || target != g_frameTarget)
            {
                const auto t0 = std::chrono::steady_clock::now();
                int w = 0;
                int h = 0;
                const bool scaled = target.first > 0;
                if ((scaled ? kzgsReadbackScaled(g_frame, w, h, target.first, target.second) : kzgsReadback(g_frame, w, h)) &&
                    w > 0 && h > 0)
                {
                    const auto t1 = std::chrono::steady_clock::now();
                    // PS2 alpha is not display alpha (the scaled readback already writes 255).
                    for (size_t i = 3; !scaled && i < g_frame.size(); i += 4)
                        g_frame[i] = 0xFF;
                    frameTiming(0, t0, t1);
                    frameTiming(1, t1, std::chrono::steady_clock::now());
                    g_frameWidth = static_cast<uint32_t>(w);
                    g_frameHeight = static_cast<uint32_t>(h);
                    g_frameSeq = seq;
                    g_frameTarget = target;
                    ++g_readbacks;
                    g_readbackSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                }
            }
            if (g_frame.empty())
                return false;
            const auto t2 = std::chrono::steady_clock::now();
            rgba = g_frame;
            frameTiming(2, t2, std::chrono::steady_clock::now());
            width = g_frameWidth;
            height = g_frameHeight;
            return true;
        }

        void onKzgsLog(int level, const char *msg)
        {
            static std::atomic<int> s_lines{0};
            if (level > 1 && s_lines.fetch_add(1, std::memory_order_relaxed) >= 200)
                return;
            std::cerr << "[kzgs] " << (level == 0 ? "error: " : level == 1 ? "warning: " : "") << msg << std::endl;
        }
    }

    bool parseGsRenderer(const std::string &name, GsRenderer &out)
    {
        if (name == "cpu")
            out = GsRenderer::Cpu;
        else if (name == "pcsx2")
            out = GsRenderer::Pcsx2;
        else
            return false;
        return true;
    }

    bool installGs(PS2Runtime &runtime, GsRenderer renderer)
    {
        g_renderer = renderer;
        if (renderer == GsRenderer::Cpu)
        {
            std::cout << "[gs] renderer: toolkit CPU backend" << std::endl;
            return true;
        }
        g_runtime = &runtime;
        snapshotPrivRegs();
        ps2SetPresentSeqSource([]() -> uint64_t { return g_presentedSeq.load(std::memory_order_acquire); });

        // Settings from PCSX2's defaults: its game database entry for this game (SLUS-20275) has
        // no gsHWFixes, so half-pixel offset and native scaling stay off (kzgs's own defaults are
        // Killzone's fixes). Direct3D 11 with the vertex-shader sprite expansion off: with it on,
        // KillzoneRecomp measured corrupted frames on NVIDIA under D3D11. Self-contained GIF
        // packets (each call starts with a GIFtag) match what the arbiter forwards.
        KzgsConfig &config = g_config;
        config.renderer = KzgsRenderer::D3D11;
        config.upscale = 1;
        config.halfPixelOffset = 0;
        config.nativeScaling = 0;
        // Round Sprite (Half): at internal resolutions above 1x the title screen's background tiles left seams
        // (a grey bottom row at 3x, tile-edge columns at 2x/4x/6x). A kzgs_replay A/B of a title-screen trace removed
        // them all with Half or Full and changed nothing but sprite edges; half-pixel offset 1-3/5 and native scaling
        // did nothing, Native (4) only part. K2_GS_ROUND_SPRITE 0|1|2 overrides it.
        config.roundSprite = 1;
        config.vertexShaderExpand = false;
        config.selfContainedGifPackets = true;
        config.vsync = false;          // surfaceless: the raylib window paces presentation
        config.maxQueuedFrames = 2;
        if (const char *v = std::getenv("K2_GS_UPSCALE"))
            config.upscale = std::max(1, std::min(8, std::atoi(v)));
        // Test switches for upscaling seams: K2_GS_HPO 0..5 (GSHalfPixelOffset), K2_GS_NATIVE 0..2 (GSNativeScaling).
        if (const char *v = std::getenv("K2_GS_HPO"))
            config.halfPixelOffset = std::max(0, std::min(5, std::atoi(v)));
        if (const char *v = std::getenv("K2_GS_NATIVE"))
            config.nativeScaling = std::max(0, std::min(2, std::atoi(v)));
        if (const char *v = std::getenv("K2_GS_ROUND_SPRITE"))
            config.roundSprite = std::max(0, std::min(2, std::atoi(v)));
        if (const char *v = std::getenv("K2_GS_TRACE"))
        {
            g_trace = std::fopen(v, "wb");
            std::cout << "[gs] trace " << (g_trace ? "recording to " : "could not open ") << v << std::endl;
        }
        // Player settings (main.cpp sets these from kessen2.ini): K2_GS_FILTER ps2|forced|forced_sprites|nearest,
        // K2_GS_ANISO 0|2|4|8|16, K2_GS_AA off|fxaa|smaa, K2_GS_EDGEAA 0|1, K2_GS_SHARPEN 0..100.
        if (const char *v = std::getenv("K2_GS_FILTER"))
        {
            const std::string f = v;
            config.textureFiltering = f == "forced" ? KzgsTextureFilter::Forced
                                      : f == "forced_sprites" ? KzgsTextureFilter::ForcedExceptSprites
                                      : f == "nearest" ? KzgsTextureFilter::Nearest : KzgsTextureFilter::PS2;
        }
        if (const char *v = std::getenv("K2_GS_ANISO"))
        {
            const int a = std::atoi(v);
            config.anisotropy = (a == 2 || a == 4 || a == 8 || a == 16) ? a : 0;
        }
        if (const char *v = std::getenv("K2_GS_AA"))
        {
            config.fxaa = std::string(v) == "fxaa";
            config.smaa = std::string(v) == "smaa";
        }
        if (const char *v = std::getenv("K2_GS_SHARPEN"))
        {
            config.casSharpness = std::max(0, std::min(100, std::atoi(v)));
            config.casReadback = true; // this window shows read-back frames, never the GS's own present
        }
        if (const char *v = std::getenv("K2_GS_HD_TEXTURES")) // textures\\SCUS-97402\\replacements (hd_textures.cpp)
            config.loadTextureReplacements = std::atoi(v) != 0;
        if (const char *v = std::getenv("K2_GS_EDGEAA"))
            config.edgeAA = std::atoi(v) != 0;
        if (const char *v = std::getenv("K2_GS_RENDERER"))
        {
            const std::string r = v;
            if (r == "d3d12")
                config.renderer = KzgsRenderer::D3D12;
            else if (r == "vulkan")
                config.renderer = KzgsRenderer::Vulkan;
            else if (r == "sw")
                config.renderer = KzgsRenderer::Software;
        }

        kzgsSetLogCallback(&onKzgsLog);
        std::string error;
        if (!kzgsOpen(nullptr, config, g_privRegs, &error))
        {
            std::cerr << "[gs] PCSX2 GS could not open (" << error << "): keeping the CPU backend" << std::endl;
            g_renderer = GsRenderer::Cpu;
            return false;
        }
        g_open = true;

        PS2HostGs hooks;
        hooks.gifPacket = &onGifPacket;
        hooks.vsync = &onVsync;
        hooks.copyFrame = &onCopyFrame;
        // K2_GS_KEEP_CPU=1: the CPU GS keeps drawing too (debugging only; costs its full time).
        const char *keep = std::getenv("K2_GS_KEEP_CPU");
        hooks.exclusive = !(keep && keep[0] == '1');
        ps2SetHostGs(hooks);
        std::cout << "[gs] renderer: PCSX2 hardware GS (kzgs, "
                  << (config.renderer == KzgsRenderer::D3D12 ? "D3D12" : config.renderer == KzgsRenderer::Vulkan ? "Vulkan"
                      : config.renderer == KzgsRenderer::Software ? "software" : "D3D11")
                  << ", upscale " << config.upscale << ", filter " << int(config.textureFiltering) << ", aniso "
                  << config.anisotropy << ", aa " << (config.smaa ? "smaa" : config.fxaa ? "fxaa" : "off") << ", sharpen " << config.casSharpness << ", edge_aa "
                  << (config.edgeAA ? 1 : 0) << ", "
                  << (hooks.exclusive ? "exclusive" : "CPU GS kept") << ")" << std::endl;
        return true;
    }

    void setGsButtonIcons(int style)
    {
        kzgsSetButtonIcons(style); // only remembered; the GS thread reads it when the game loads its icon sheet
    }

    void setGsMenuFont(bool sharp)
    {
        kzgsSetMenuFont(sharp); // only remembered, like the icons
    }

    void setGsBattleHud(int mode) { kzgsSetBattleHud(mode); }
    bool takeGsHudSource(uint32_t *rgba) { return kzgsTakeHudSource(rgba); }
    void setGsHudFrames(const uint8_t *gray, const uint32_t *reference) { kzgsSetHudFrames(gray, reference); }

    int setGsUpscale(int upscale)
    {
        if (g_renderer != GsRenderer::Pcsx2 || !kzgsIsOpen())
            return 0;
        g_config.upscale = std::max(1, std::min(8, upscale));
        kzgsUpdateConfig(g_config); // queued to the GS thread, which applies it between frames
        std::cout << "[gs] internal resolution changed in game: " << g_config.upscale << "x" << std::endl;
        return g_config.upscale;
    }

    std::string gsRecentPictures()
    {
        const uint32_t kinds = g_presentKinds.load();
        std::string s;
        for (int i = 7; i >= 0; --i)
            s += (kinds >> i) & 1u ? 'I' : 'R';
        return s;
    }

    // F9: the GIF packets of the next 12 vsyncs plus EE RAM and scratchpad as they are now (game data: local only).
    bool gsBugCapture(const std::string &prefix)
    {
        if (!g_runtime || g_captureVsyncs.load() > 0)
            return false;
        auto save = [&](const char *ext, const uint8_t *data, size_t size)
        {
            if (FILE *f = std::fopen((prefix + ext).c_str(), "wb"))
            {
                std::fwrite(data, 1, size, f);
                std::fclose(f);
            }
        };
        save(".ram", g_runtime->memory().getRDRAM(), PS2_RAM_SIZE);
        save(".spr", g_runtime->memory().getScratchpad(), PS2_SCRATCHPAD_SIZE);
        std::lock_guard<std::mutex> lock(g_traceMutex);
        if (g_trace) // K2_GS_TRACE already records everything
            return true;
        g_trace = std::fopen((prefix + ".gstrace").c_str(), "wb");
        if (!g_trace)
            return false;
        g_captureVsyncs = 12;
        return true;
    }

    void shutdownGs()
    {
        if (!g_open)
            return;
        ps2SetHostGs(PS2HostGs{});
        kzgsClose();
        g_open = false;
        std::lock_guard<std::mutex> lock(g_traceMutex);
        if (g_trace)
            std::fclose(g_trace);
        g_trace = nullptr;
    }

    void gsPerfCounters(uint64_t packets[4], uint64_t hostNs[4])
    {
        for (int p = 0; p < 4; ++p)
        {
            packets[p] = g_pathPackets[p].load(std::memory_order_relaxed);
            hostNs[p] = g_pathNs[p].load(std::memory_order_relaxed);
        }
    }

    std::string gsStats()
    {
        std::ostringstream o;
        if (g_renderer == GsRenderer::Cpu)
        {
            o << "[gs] CPU backend";
            return o.str();
        }
        const uint64_t vsyncs = g_vsyncs.load(), skipped = g_skippedBusy.load();
        uint64_t packets[4] = {};
        for (int p = 1; p <= 3; ++p)
            packets[p] = g_pathPackets[p].load();
        o << "[gs] pcsx2 vsyncs=" << vsyncs << " presented=" << g_presented.load() << " skipped_busy=" << skipped;
        for (int p = 1; p <= 3; ++p)
            o << " path" << p << "=" << packets[p] << "/" << g_pathQwords[p].load() << "qw";
        {
            std::lock_guard<std::mutex> lock(g_frameMutex);
            o << " readbacks=" << g_readbacks << " readback_ms_avg="
              << (g_readbacks ? 1000.0 * g_readbackSeconds / static_cast<double>(g_readbacks) : 0.0);
        }
        // K2_FLIP_COUNT=1: the counter's final line, with the hook totals read above (after the VU1 worker's join).
        if (flipcount::enabled())
            o << '\n' << flipcount::finish(vsyncs, packets, skipped);
        return o.str();
    }
}
