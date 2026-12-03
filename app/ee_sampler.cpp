// PS2X_EE_SAMPLE=<report path>: a statistical profiler of the game's host thread ("GameThread").
//
// Why (team meeting 21, 2026-11-30): PCSX2 holds 30 game fps in the Ru Nan battle, our port 12-20; the one host
// thread is ~86% busy and two thirds of it is "rest" (recompiled game code, HLE, runtime helpers). This finds where.
//
// How: a thread wakes every ~1 ms, suspends the game thread, reads its registers, walks up to kMaxFrames native
// frames with the x64 unwind data (RtlLookupFunctionEntry/RtlVirtualUnwind), resumes it, and stores the frames in a
// preallocated buffer (nothing is allocated while the game thread is suspended: it may hold the heap lock). At the
// end the addresses are named through DbgHelp and the exe's PDB (public symbols cover the generated code too), and a
// report ranks functions by self samples (leaf) and inclusive samples (anywhere on the stack).
// Options: PS2X_EE_SAMPLE_FROM=<VBlank> (start, default 9000: the Ru Nan battle in runan-play4.rec),
// PS2X_EE_SAMPLE_SECONDS=<s> (default 120), PS2X_EE_SAMPLE_US=<period in microseconds> (default 1000).
// PS2X_EE_SAMPLE_RAW=1 also writes <report>.raw: "N id name" lines, then "S frame ms guestPc ids(leaf first)" per
// sample. frame is the number on that frame's [perf:slow] line (needs PS2X_PERF_LOG), 0 between frames.
#include "ee_sampler.h"
#include "frame_stats.h"

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_memory.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "dbghelp.lib")

namespace kessen2
{
    namespace
    {
        constexpr int kMaxFrames = 24;

        struct Sample
        {
            uint64_t frames[kMaxFrames];
            uint32_t depth;
            uint32_t guestPc;
            uint32_t frame;
            uint32_t ms; // since sampling started
        };

        std::thread g_thread;
        std::atomic<bool> g_stop{false};
        std::vector<Sample> g_samples;
        size_t g_count = 0;
        std::string g_out;
        uint64_t g_fromVsync = 9000, g_seconds = 120, g_periodUs = 1000;
        double g_overheadUs = 0.0;
        uint64_t g_vsyncStart = 0, g_vsyncEnd = 0;
        double g_wallSeconds = 0.0;

        HANDLE findGameThread()
        {
            HANDLE found = nullptr;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return nullptr;
            THREADENTRY32 te{};
            te.dwSize = sizeof(te);
            const DWORD pid = GetCurrentProcessId();
            for (BOOL ok = Thread32First(snap, &te); ok && !found; ok = Thread32Next(snap, &te))
            {
                if (te.th32OwnerProcessID != pid)
                    continue;
                HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE,
                                      te.th32ThreadID);
                if (!h)
                    continue;
                PWSTR name = nullptr;
                if (SUCCEEDED(GetThreadDescription(h, &name)) && name && std::wcscmp(name, L"GameThread") == 0)
                    found = h;
                if (name)
                    LocalFree(name);
                if (found != h)
                    CloseHandle(h);
            }
            CloseHandle(snap);
            return found;
        }

        // Walks the suspended thread's stack. No allocation, no locks taken by us; RtlLookupFunctionEntry reads the
        // module's unwind tables (code without them, such as the VU1 JIT, ends the walk).
        uint32_t walk(CONTEXT ctx, uint64_t *frames)
        {
            uint32_t depth = 0;
            while (depth < static_cast<uint32_t>(kMaxFrames) && ctx.Rip != 0)
            {
                frames[depth++] = ctx.Rip;
                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
                if (fn == nullptr)
                {
                    // Leaf without unwind data or JIT code: try the return address at RSP once, then stop.
                    if (depth == 1 && ctx.Rsp != 0)
                    {
                        ctx.Rip = *reinterpret_cast<const DWORD64 *>(ctx.Rsp);
                        ctx.Rsp += 8;
                        if (RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr) == nullptr)
                        {
                            frames[depth++] = ctx.Rip;
                            break;
                        }
                        continue;
                    }
                    break;
                }
                PVOID handlerData = nullptr;
                DWORD64 establisher = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
            }
            return depth;
        }

        std::string symbolName(HANDLE process, uint64_t address)
        {
            alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
            auto *sym = reinterpret_cast<SYMBOL_INFO *>(buffer);
            std::memset(buffer, 0, sizeof(buffer));
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 511;
            DWORD64 displacement = 0;
            if (SymFromAddr(process, address, &displacement, sym))
                return sym->Name;
            IMAGEHLP_MODULE64 mod{};
            mod.SizeOfStruct = sizeof(mod);
            if (SymGetModuleInfo64(process, address, &mod))
                return std::string("?") + mod.ModuleName;
            return "?jit-or-unknown";
        }

        // Every sample with its frame number, names interned, for splitting slow frames from ordinary ones offline.
        template <typename NameOf>
        void writeRaw(NameOf &nameOf)
        {
            FILE *f = std::fopen((g_out + ".raw").c_str(), "w");
            if (!f)
                return;
            std::unordered_map<std::string, size_t> ids;
            std::vector<size_t> line;
            for (size_t i = 0; i < g_count; ++i)
            {
                const Sample &s = g_samples[i];
                line.clear();
                for (uint32_t d = 0; d < s.depth; ++d)
                {
                    const std::string &n = nameOf(s.frames[d]);
                    const auto it = ids.emplace(n, ids.size());
                    if (it.second)
                        std::fprintf(f, "N %zu %s\n", it.first->second, n.c_str());
                    line.push_back(it.first->second);
                }
                std::fprintf(f, "S %u %u %08X ", s.frame, s.ms, s.guestPc);
                for (size_t d = 0; d < line.size(); ++d)
                    std::fprintf(f, d ? ",%zu" : "%zu", line[d]);
                std::fputc('\n', f);
            }
            std::fclose(f);
        }

        void writeReport()
        {
            FILE *f = std::fopen(g_out.c_str(), "w");
            if (!f)
                return;
            HANDLE process = GetCurrentProcess();
            SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
            SymInitialize(process, nullptr, TRUE);

            std::unordered_map<uint64_t, std::string> names;
            auto nameOf = [&](uint64_t a) -> const std::string &
            {
                auto it = names.find(a);
                if (it == names.end())
                    it = names.emplace(a, symbolName(process, a)).first;
                return it->second;
            };

            std::map<std::string, uint64_t> self, incl, guest;
            std::map<std::string, uint64_t> callerOfTop; // "leaf <- caller" pairs
            for (size_t i = 0; i < g_count; ++i)
            {
                const Sample &s = g_samples[i];
                if (s.depth == 0)
                    continue;
                ++self[nameOf(s.frames[0])];
                std::vector<const std::string *> seen;
                for (uint32_t d = 0; d < s.depth; ++d)
                {
                    const std::string &n = nameOf(s.frames[d]);
                    if (std::find(seen.begin(), seen.end(), &n) == seen.end())
                    {
                        seen.push_back(&n);
                        ++incl[n];
                    }
                }
                if (s.depth > 1)
                    ++callerOfTop[nameOf(s.frames[0]) + "  <-  " + nameOf(s.frames[1])];
                char pc[16];
                std::snprintf(pc, sizeof(pc), "0x%08X", s.guestPc);
                ++guest[pc];
            }
            if (std::getenv("PS2X_EE_SAMPLE_RAW"))
                writeRaw(nameOf);
            SymCleanup(process);

            auto top = [&](const char *title, const std::map<std::string, uint64_t> &m, size_t n)
            {
                std::vector<std::pair<uint64_t, std::string>> v;
                for (const auto &kv : m)
                    v.emplace_back(kv.second, kv.first);
                std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
                std::fprintf(f, "\n== %s (top %zu of %zu)\n", title, std::min(n, v.size()), v.size());
                for (size_t i = 0; i < v.size() && i < n; ++i)
                    std::fprintf(f, "%6.2f%% %8llu  %s\n", 100.0 * static_cast<double>(v[i].first) / static_cast<double>(g_count),
                                 static_cast<unsigned long long>(v[i].first), v[i].second.c_str());
            };
            std::fprintf(f, "EE host thread samples: %zu over %.1f s (VBlank %llu-%llu, %.1f VBlank/s), period %llu us, "
                            "mean cost of one sample %.1f us\n",
                         g_count, g_wallSeconds, static_cast<unsigned long long>(g_vsyncStart),
                         static_cast<unsigned long long>(g_vsyncEnd),
                         g_wallSeconds > 0 ? static_cast<double>(g_vsyncEnd - g_vsyncStart) / g_wallSeconds : 0.0,
                         static_cast<unsigned long long>(g_periodUs), g_overheadUs);
            top("self (leaf function)", self, 60);
            top("inclusive (anywhere on the stack)", incl, 80);
            top("leaf <- caller", callerOfTop, 60);
            top("guest PC at the sample (approximate: the context's pc is set at calls and branches)", guest, 30);
            std::fclose(f);
        }

        void run(PS2Runtime *runtime)
        {
            auto vsync = [runtime]()
            { return runtime->memory().gs().vsyncTick.load(std::memory_order_acquire); };
            while (!g_stop.load() && vsync() < g_fromVsync)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            // PS2X_EE_SAMPLE_TRIGGER=<file>: for a play session, start only once that file exists (made by hand
            // when the scene to measure is on screen); the window is then PS2X_EE_SAMPLE_SECONDS long.
            if (const char *trig = std::getenv("PS2X_EE_SAMPLE_TRIGGER"); trig && *trig)
                while (!g_stop.load() && GetFileAttributesA(trig) == INVALID_FILE_ATTRIBUTES)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (g_stop.load())
                return;
            HANDLE thread = findGameThread();
            if (!thread)
            {
                std::fprintf(stderr, "[sampler] GameThread not found\n");
                return;
            }
            g_samples.assign(static_cast<size_t>(g_seconds * 1000000ull / g_periodUs + 16), Sample{});
            std::fprintf(stderr, "[sampler] sampling GameThread from VBlank %llu for %llu s\n",
                         static_cast<unsigned long long>(vsync()), static_cast<unsigned long long>(g_seconds));
            g_vsyncStart = vsync();
            const auto t0 = std::chrono::steady_clock::now();
            const auto end = t0 + std::chrono::seconds(g_seconds);
            double costNs = 0.0;
            while (!g_stop.load() && g_count < g_samples.size() && std::chrono::steady_clock::now() < end)
            {
                std::this_thread::sleep_for(std::chrono::microseconds(g_periodUs));
                const auto c0 = std::chrono::steady_clock::now();
                if (SuspendThread(thread) == static_cast<DWORD>(-1))
                    break;
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                Sample &s = g_samples[g_count];
                if (GetThreadContext(thread, &ctx))
                {
                    s.depth = walk(ctx, s.frames);
                    s.frame = static_cast<uint32_t>(frameStatsCurrentFrame()); // two atomic loads: safe while suspended
                    s.ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(c0 - t0).count());
                    ++g_count;
                }
                ResumeThread(thread);
                // The guest pc is read after resuming (a plain read of the context; approximate).
                if (R5900Context *gc = runtime->eeScheduler().currentContext())
                    s.guestPc = gc->pc;
                costNs += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                  std::chrono::steady_clock::now() - c0)
                                                  .count());
            }
            g_wallSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            g_vsyncEnd = vsync();
            g_overheadUs = g_count ? costNs / static_cast<double>(g_count) / 1000.0 : 0.0;
            CloseHandle(thread);
            std::fprintf(stderr, "[sampler] %zu samples, writing %s\n", g_count, g_out.c_str());
            writeReport();
            std::fprintf(stderr, "[sampler] report written\n");
        }

        uint64_t envU64(const char *name, uint64_t fallback)
        {
            const char *v = std::getenv(name);
            return (v && *v) ? std::strtoull(v, nullptr, 10) : fallback;
        }
    }

    void startEeSampler(PS2Runtime &runtime)
    {
        const char *out = std::getenv("PS2X_EE_SAMPLE");
        if (out == nullptr || *out == 0 || g_thread.joinable())
            return;
        g_out = out;
        g_fromVsync = envU64("PS2X_EE_SAMPLE_FROM", 9000);
        g_seconds = envU64("PS2X_EE_SAMPLE_SECONDS", 120);
        g_periodUs = std::max<uint64_t>(100, envU64("PS2X_EE_SAMPLE_US", 1000));
        g_stop.store(false);
        g_thread = std::thread(run, &runtime);
    }

    void stopEeSampler()
    {
        g_stop.store(true);
        if (g_thread.joinable())
            g_thread.join();
    }
}
