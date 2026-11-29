// PS2X_PERF_LOG=1: where the EE host thread's time goes, every 5 s, beside the runtime's "[perf]" line.
//
// Why: the game ran at two thirds speed (slow motion, skipping sound) with one host thread busy and
// the rest of the PC idle. Everything guest-side runs on that one thread: the recompiled game code,
// DMA sends (VIF1 unpacking, the VU1 programs it starts, GIF packets to the GS) and the IOP
// interpreter with the sound driver. This line splits its wall time between them, and shows how
// much of the EE clock was real cycle accounting against host-time catch-up jumps.
//
// Shares are percent of wall time: iop + dma + rest = 100. vu1 is part of dma, and gs_path1 (the
// XGKICK packets) is part of vu1. "rest" is game code, HLE calls and the thread's idle waits.
#include "perf_split.h"

#include "gs_pcsx2.h"
#include "kessen2_overrides.h"
#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_memory.h"
#include "vu1_microvu.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

void ps2xIopPerfCounters(uint64_t out[4]) noexcept; // fork: ps2xIOP iop_emulator.cpp (diagnostics)
uint64_t ps2xDmaPerfNs() noexcept;                  // fork: ps2_memory.cpp (diagnostics)

namespace kessen2
{
    namespace
    {
        std::thread g_thread;
        std::atomic<bool> g_stop{false};

        struct Sample
        {
            std::chrono::steady_clock::time_point time;
            uint64_t eeCycles = 0, caughtUp = 0, vsync = 0, frames = 0;
            uint64_t iop[4] = {};
            uint64_t dmaNs = 0;
            uint64_t vu1Programs = 0, vu1Ns = 0;
            uint64_t gsPackets[4] = {}, gsNs[4] = {};
        };

        Sample take(PS2Runtime &runtime)
        {
            Sample s;
            s.time = std::chrono::steady_clock::now();
            s.eeCycles = runtime.eeScheduler().snapshot().eeCycle;
            s.caughtUp = runtime.eeScheduler().hostTimeCatchUpCycles();
            // The GS registers carry an atomic copy of the VBlank count (the scheduler's own member is
            // a plain integer, written by the EE thread).
            s.vsync = runtime.memory().gs().vsyncTick.load(std::memory_order_acquire);
            s.frames = stats().framesReleased;
            ps2xIopPerfCounters(s.iop);
            s.dmaNs = ps2xDmaPerfNs();
            vu1PerfCounters(s.vu1Programs, s.vu1Ns);
            gsPerfCounters(s.gsPackets, s.gsNs);
            return s;
        }
    }

    void startPerfSplit(PS2Runtime &runtime)
    {
        if (std::getenv("PS2X_PERF_LOG") == nullptr || g_thread.joinable())
            return;
        g_stop.store(false);
        g_thread = std::thread([&runtime]()
                               {
            Sample last = take(runtime);
            while (!g_stop.load())
            {
                for (int i = 0; i < 50 && !g_stop.load(); ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (g_stop.load())
                    break;
                const Sample now = take(runtime);
                const double seconds = std::chrono::duration<double>(now.time - last.time).count();
                if (seconds <= 0.0)
                    continue;
                const auto share = [seconds](uint64_t a, uint64_t b)
                { return 100.0 * static_cast<double>(a - b) / (seconds * 1e9); };
                const auto rate = [seconds](uint64_t a, uint64_t b)
                { return static_cast<double>(a - b) / seconds; };
                const uint64_t eeCycles = now.eeCycles - last.eeCycles;
                const double iop = share(now.iop[0], last.iop[0]);
                const double dma = share(now.dmaNs, last.dmaNs);
                std::fprintf(stderr,
                             "[perf:ee] vsync=%llu guest_vps=%.1f game_fps=%.1f ee_mhz=%.1f caught_up=%.0f%% | iop=%.1f%% "
                             "dma=%.1f%% (vu1=%.1f%% gs_path1=%.1f%% gs_path2=%.1f%% gs_path3=%.1f%%) rest=%.1f%% | "
                             "vu1_programs/s=%.0f gs_packets/s=%.0f iop_mhz=%.2f iop_busy=%.0f%%\n",
                             static_cast<unsigned long long>(now.vsync), rate(now.vsync, last.vsync),
                             rate(now.frames, last.frames), static_cast<double>(eeCycles) / seconds / 1e6,
                             eeCycles ? 100.0 * static_cast<double>(now.caughtUp - last.caughtUp) / static_cast<double>(eeCycles) : 0.0,
                             iop, dma, share(now.vu1Ns, last.vu1Ns), share(now.gsNs[1], last.gsNs[1]),
                             share(now.gsNs[2], last.gsNs[2]), share(now.gsNs[3], last.gsNs[3]), 100.0 - iop - dma,
                             rate(now.vu1Programs, last.vu1Programs),
                             rate(now.gsPackets[1] + now.gsPackets[2] + now.gsPackets[3],
                                  last.gsPackets[1] + last.gsPackets[2] + last.gsPackets[3]),
                             rate(now.iop[1], last.iop[1]) / 1e6,
                             now.iop[1] != last.iop[1]
                                 ? 100.0 * static_cast<double>(now.iop[2] - last.iop[2]) / static_cast<double>(now.iop[1] - last.iop[1])
                                 : 0.0);
                last = now;
            } });
    }

    void stopPerfSplit()
    {
        g_stop.store(true);
        if (g_thread.joinable())
            g_thread.join();
    }
}
