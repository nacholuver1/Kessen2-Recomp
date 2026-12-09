// Per-frame timing (PS2X_PERF_LOG only; team meeting 23, 2026-11-30): how long each game frame's work takes, from the
// frame release (the VBlank handler cleared the frame-busy word) to frame ready (the main loop's first poll that
// finds the word set again), split into what the game thread did during it. Answers whether 30 fps misses are many
// near-misses or a few long frames, and what fills the long ones:
//   blocked = the game thread asleep inside the frame (waiting on a semaphore, an I/O completion, a lock): a stall;
//   vu1wait = waiting for the VU1 worker at sync points; iop = the inline IOP interpreter; dma = DMA sends.
// One "[perf:frame]" line per 5 s, printed by the perf reporter thread.
#include "frame_stats.h"
#include "probes.h"

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <sstream>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>

void ps2xIopPerfCounters(uint64_t out[4]) noexcept;     // fork: ps2xIOP iop_emulator.cpp (out[0] host ns)
uint64_t ps2xDmaPerfNs() noexcept;                      // fork: ps2_memory.cpp
void ps2xEeCheckpointCounts(uint64_t &dispatches, uint64_t &others) noexcept; // fork: EeScheduler.cpp (diagnostics)
uint64_t ps2xEeExecutedCycles() noexcept;          // fork: EeScheduler.cpp (cycles run, no catch-up)
void ps2xEeSchedPerfCounters(uint64_t out[3]) noexcept; // fork: EeScheduler.cpp (out[2] idle ns)
void ps2xCdPerfCounters(uint64_t out[5]) noexcept;      // fork: Stubs/CD.cpp (reads, sectors, stream reads/waits/VBlanks)

namespace kessen2
{
    uint64_t vu1SyncWaitTotalNs();   // vu1_microvu.cpp: time the game thread waited for the VU1 worker
    uint64_t vu1SyncWaitMaxTake();   // vu1_microvu.cpp: the longest single wait since the last call
    void vu1WorkerCounters(uint64_t out[5]); // vu1_microvu.cpp: worker stream/program/XGKICK ns, sends, bytes
    uint64_t vu1WorkerQueueMaxTake();        // vu1_microvu.cpp: longest worker queue since the last call
    uint64_t vu1WorkerCpuCycles();           // vu1_microvu.cpp: worker thread's QueryThreadCycleTime (0: none)
    uint32_t vu1WorkerLastCpus();            // vu1_microvu.cpp: worker's last job, logical CPU at start<<16 | end
    std::string vu1TimelineSince(uint64_t from, uint64_t origin, uint64_t to); // vu1_microvu.cpp: events in [from, to]

    namespace
    {
        bool g_onFn()
        {
            static const bool on = std::getenv("PS2X_PERF_LOG") != nullptr;
            return on;
        }

        uint64_t nowNs()
        {
            return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
        }

        PS2Runtime *g_runtime = nullptr;

        struct Snap
        {
            uint64_t t = 0, blocked = 0, vu1 = 0, iop = 0, dma = 0;
            uint64_t cd[5] = {};
            uint64_t wk[5] = {}; // VU1 worker: stream ns, program ns, XGKICK ns, sends, bytes
            // 2026-12-01 (slow frames beside 6-9 MB sends): is the game thread computing, stalled or off the CPU?
            uint64_t cpuCyc = 0;  // QueryThreadCycleTime of the calling (game) thread, TSC ticks
            uint64_t guest = 0;   // guest EE cycles run (checkpoint-accounted, no host-time catch-up)
            uint32_t cpu = 0;     // logical processor the game thread is on
            uint64_t wkCyc = 0;   // the VU1 worker thread's QueryThreadCycleTime (0: no worker)
        };

        // TSC ticks per ns, from the run so far (thread cycle times count TSC ticks on current Windows).
        uint64_t g_tsc0 = 0, g_ns0 = 0;
        int g_calState = 0; // [perf:cpucal]: 0 none yet, 1 ok, 2 bad (game thread only)
        double tscPerNs()
        {
            const uint64_t t = __rdtsc();
            const uint64_t ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                             std::chrono::steady_clock::now().time_since_epoch())
                                             .count());
            return ns > g_ns0 ? double(t - g_tsc0) / double(ns - g_ns0) : 1.0;
        }

        Snap snap()
        {
            Snap s;
            s.t = nowNs();
            uint64_t sched[3] = {}, iop[4] = {};
            ps2xEeSchedPerfCounters(sched);
            ps2xIopPerfCounters(iop);
            s.vu1 = vu1SyncWaitTotalNs();
            s.blocked = sched[2];
            s.iop = iop[0];
            s.dma = ps2xDmaPerfNs();
            ps2xCdPerfCounters(s.cd);
            vu1WorkerCounters(s.wk);
            ULONG64 cyc = 0;
            QueryThreadCycleTime(GetCurrentThread(), &cyc);
            s.cpuCyc = cyc;
            s.guest = ps2xEeExecutedCycles();
            s.cpu = GetCurrentProcessorNumber();
            s.wkCyc = vu1WorkerCpuCycles();
            return s;
        }

        // Bucket upper bounds in ms; the last bucket is everything above.
        constexpr double kEdges[] = {20.0, 25.0, 30.0, 33.3, 36.0, 40.0, 50.0, 66.7, 100.0};
        constexpr int kBuckets = int(sizeof(kEdges) / sizeof(kEdges[0])) + 1;

        struct Acc
        {
            uint64_t frames = 0, buckets[kBuckets] = {};
            // sums over frames longer than 33.3 ms (ns)
            uint64_t late = 0, lateWall = 0, lateBlocked = 0, lateVu1 = 0, lateIop = 0, lateDma = 0;
            Snap worst{}; // the longest frame's own split (t = its wall time)
            uint64_t longestBlocked = 0;
            // all frames and the busy ones (25-33.3 ms) as the baseline for the slow frames' cpu and ns per guest cycle
            uint64_t busy = 0, busyWall = 0, busyCpuNs = 0, busyGuest = 0, busyWaits = 0;
            uint64_t lateCpuNs = 0, lateGuest = 0;
        };

        std::mutex g_mutex;
        Acc g_acc;
        bool g_inFrame = false;
        Snap g_start;
        uint64_t g_startDisp = 0, g_startOther = 0, g_startProbe[16] = {};

        // ---- stall trace (team meeting 23b): what the guest threads wait on while a frame runs long ----
        // The game thread publishes the current frame's start; a watcher thread looks every 5 ms and, at 40 ms and
        // 80 ms into a frame, writes the guest threads' states (status, wait reason:id, pc, ra) and the CD counters
        // since the frame started. Frames over 40 ms also get an end line with their split.
        std::atomic<uint64_t> g_frameStartNs{0}; // 0: no frame running
        std::atomic<uint64_t> g_frameNo{0};
        std::atomic<uint64_t> g_startBlocked{0};
        std::atomic<uint64_t> g_startCd[5] = {};
        std::thread g_watcher;
        std::atomic<bool> g_watcherStop{false};

        std::string cdDelta(const uint64_t now[5], const uint64_t start[5])
        {
            char b[160];
            std::snprintf(b, sizeof(b), "cd_reads=%llu sectors=%llu st_reads=%llu st_waits=%llu st_wait_vblanks=%llu",
                          (unsigned long long)(now[0] - start[0]), (unsigned long long)(now[1] - start[1]),
                          (unsigned long long)(now[2] - start[2]), (unsigned long long)(now[3] - start[3]),
                          (unsigned long long)(now[4] - start[4]));
            return b;
        }

        void watch()
        {
            uint64_t loggedFrame = ~0ull;
            int loggedLevel = 0;
            while (!g_watcherStop.load(std::memory_order_relaxed))
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                const uint64_t start = g_frameStartNs.load(std::memory_order_acquire);
                if (start == 0 || g_runtime == nullptr)
                    continue;
                const uint64_t frame = g_frameNo.load(std::memory_order_acquire);
                if (frame != loggedFrame)
                {
                    loggedFrame = frame;
                    loggedLevel = 0;
                }
                const double ms = double(nowNs() - start) / 1e6;
                const int level = ms >= 80.0 ? 2 : ms >= 40.0 ? 1 : 0;
                if (level <= loggedLevel)
                    continue;
                loggedLevel = level;
                uint64_t sched[3] = {}, cd[5] = {}, cdStart[5] = {};
                ps2xEeSchedPerfCounters(sched);
                ps2xCdPerfCounters(cd);
                for (int i = 0; i < 5; ++i)
                    cdStart[i] = g_startCd[i].load(std::memory_order_relaxed);
                const EeKernelSnapshot s = g_runtime->eeScheduler().snapshot();
                std::ostringstream o;
                o << "[stall] frame=" << frame << " at_ms=" << int(ms) << " vsync=" << g_runtime->eeScheduler().currentVSyncTick()
                  << " blocked_ms=" << double(sched[2] - g_startBlocked.load(std::memory_order_relaxed)) / 1e6 << " "
                  << cdDelta(cd, cdStart) << " running=" << s.runningThreadId << " |";
                for (const EeThreadSnapshot &t : s.threads)
                    o << " t" << t.id << " st=" << int(t.status) << " wait=" << int(t.waitReason) << ":" << t.waitId << std::hex
                      << " pc=0x" << t.pc << " ra=0x" << t.ra << std::dec << " prio=" << t.currentPriority << ";";
                std::fprintf(stderr, "%s\n", o.str().c_str());
            }
        }
    }

    void frameStatsStart(PS2Runtime &runtime)
    {
        if (!g_onFn() || g_watcher.joinable())
            return;
        g_runtime = &runtime;
        g_tsc0 = __rdtsc();
        g_ns0 = nowNs();
        // Which logical processors share a physical core (SMT siblings), for the slow lines' cpu numbers.
        {
            DWORD len = 0;
            GetLogicalProcessorInformation(nullptr, &len);
            std::string map;
            std::string raw(len, '\0');
            auto *p = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION *>(raw.data());
            if (len && GetLogicalProcessorInformation(p, &len))
                for (DWORD i = 0; i < len / sizeof(*p); ++i)
                    if (p[i].Relationship == RelationProcessorCore)
                    {
                        map += " {";
                        for (int b = 0, first = 1; b < 64; ++b)
                            if (p[i].ProcessorMask & (ULONG_PTR(1) << b))
                            {
                                map += (first ? "" : ",") + std::to_string(b);
                                first = 0;
                            }
                        map += "}";
                    }
            std::fprintf(stderr, "[perf:cores] physical cores (logical cpus):%s\n", map.c_str());
        }
        g_watcherStop.store(false);
        g_watcher = std::thread(watch);
    }

    void frameStatsStop()
    {
        g_watcherStop.store(true);
        if (g_watcher.joinable())
            g_watcher.join();
    }

    uint64_t frameStatsCurrentFrame()
    {
        return g_frameStartNs.load(std::memory_order_acquire) != 0 ? g_frameNo.load(std::memory_order_acquire) : 0;
    }

    void frameStatsRelease()
    {
        if (!g_onFn())
            return;
        g_start = snap();
        vu1WorkerQueueMaxTake();
        ps2xEeCheckpointCounts(g_startDisp, g_startOther);
        kessen2::probeSnapshot(g_startProbe, nullptr);
        g_inFrame = true;
        g_startBlocked.store(g_start.blocked, std::memory_order_relaxed);
        for (int i = 0; i < 5; ++i)
            g_startCd[i].store(g_start.cd[i], std::memory_order_relaxed);
        g_frameNo.fetch_add(1u, std::memory_order_relaxed);
        g_frameStartNs.store(g_start.t, std::memory_order_release);
    }

    void frameStatsReady()
    {
        if (!g_onFn() || !g_inFrame)
            return;
        g_inFrame = false;
        g_frameStartNs.store(0, std::memory_order_release);
        const Snap e = snap();
        Snap d;
        d.t = e.t - g_start.t;
        d.blocked = e.blocked - g_start.blocked;
        d.vu1 = e.vu1 - g_start.vu1;
        d.iop = e.iop - g_start.iop;
        d.dma = e.dma - g_start.dma;
        const double ms = double(d.t) / 1e6;
        const double tpn = tscPerNs();
        const uint64_t cpuNs = uint64_t(double(e.cpuCyc - g_start.cpuCyc) / tpn);
        const uint64_t wkNs = e.wkCyc >= g_start.wkCyc ? uint64_t(double(e.wkCyc - g_start.wkCyc) / tpn) : 0u;
        const uint64_t guest = e.guest - g_start.guest;
        // Waits this file already times: the scheduler's idle sleep and VU1 syncs. Wall minus CPU minus these is
        // time off the CPU for another reason (another host wait, or the OS running something else): not proof
        // of preemption by itself.
        const int64_t unacc = int64_t(d.t) - int64_t(cpuNs) - int64_t(d.blocked) - int64_t(d.vu1);
        // Check the cycle-to-ns conversion (Codex review 2026-12-01): every 300 frames, the game thread's cycles since
        // the first frame, converted with tscPerNs(), against GetThreadTimes over the same span. GetThreadTimes is
        // charged by clock-tick sampling (per-10-s windows ranged 0.94-1.13 while the whole run read 0.998), so the
        // check is cumulative and judged only once it has seen 10 s of CPU.
        {
            // g_calState: 0 = no check yet, 1 = cumulative ratio within 5%, 2 = outside (cpu fields not trusted)
            static uint64_t calCyc = 0, calTimes = 0, calFrames = 0;
            static bool calSet = false;
            FILETIME c, x, k, u;
            if (GetThreadTimes(GetCurrentThread(), &c, &x, &k, &u))
            {
                const uint64_t times = ((uint64_t(k.dwHighDateTime) << 32 | k.dwLowDateTime) +
                                        (uint64_t(u.dwHighDateTime) << 32 | u.dwLowDateTime)) * 100u;
                if (!calSet)
                {
                    calCyc = e.cpuCyc;
                    calTimes = times;
                    calSet = true;
                }
                else if (++calFrames >= 300)
                {
                    calFrames = 0;
                    const double viaCyc = double(e.cpuCyc - calCyc) / tpn / 1e6, viaTimes = double(times - calTimes) / 1e6;
                    std::fprintf(stderr, "[perf:cpucal] game thread cpu since the first frame: cycles %.1f ms, GetThreadTimes"
                                         " %.1f ms (ratio %.3f), tsc_per_ns=%.4f\n",
                                 viaCyc, viaTimes, viaTimes > 0 ? viaCyc / viaTimes : 0.0, tpn);
                    if (viaTimes >= 10000.0)
                        g_calState = (viaCyc / viaTimes > 0.95 && viaCyc / viaTimes < 1.05) ? 1 : 2;
                }
            }
        }
        if (ms > 33.3)
        {
            // The slow frame's VU1 worker split (2026-11-30): what the worker did while the game thread waited on it.
            // unpack = processVIF1Data time outside VU1 programs; vu1 = programs without XGKICK; xgkick = GIF hand-off.
            const double stream = double(e.wk[0] - g_start.wk[0]) / 1e6, prog = double(e.wk[1] - g_start.wk[1]) / 1e6,
                         kick = double(e.wk[2] - g_start.wk[2]) / 1e6;
            std::fprintf(stderr,
                         "[perf:slow] frame=%llu wall_ms=%.1f vu1wait=%.1f | worker stream=%.1f unpack=%.1f vu1=%.1f"
                         " xgkick=%.1f | sends=%llu MB=%.2f queue_max=%llu | cpu cal=%s game_ms=%.1f worker_ms=%.1f"
                         " unaccounted_ms=%.1f guest_mcyc=%.2f ns_per_cyc=%.2f game_cpu=%u->%u worker_lastjob_cpu=%u->%u"
                         " | tl(ms from release):%s\n",
                         (unsigned long long)g_frameNo.load(std::memory_order_relaxed), ms, d.vu1 / 1e6, stream,
                         stream - prog, prog - kick, kick, (unsigned long long)(e.wk[3] - g_start.wk[3]),
                         double(e.wk[4] - g_start.wk[4]) / 1e6, (unsigned long long)vu1WorkerQueueMaxTake(),
                         g_calState == 1 ? "ok" : g_calState == 2 ? "BAD" : "none", cpuNs / 1e6, wkNs / 1e6, double(unacc) / 1e6, guest / 1e6,
                         guest ? double(cpuNs) / double(guest) : 0.0, g_start.cpu, e.cpu,
                         vu1WorkerLastCpus() >> 16, vu1WorkerLastCpus() & 0xFFFFu,
                         // from 40 ms before the release, so the previous frame's send and job show too
                         vu1TimelineSince(g_start.t > 40000000u ? g_start.t - 40000000u : 0u, g_start.t, e.t).c_str());
        }
        {
            // Every game frame, for the run-ahead model (2026-12-09): K2_FRAME_LOG=<file> writes "frame wall_ms game_ms guest_mcyc".
            static std::FILE *s_frameLog = []() -> std::FILE *
            {
                const char *path = std::getenv("K2_FRAME_LOG");
                return path != nullptr && *path != 0 ? std::fopen(path, "w") : nullptr;
            }();
            if (s_frameLog != nullptr)
            {
                std::fprintf(s_frameLog, "%llu %.2f %.2f %.2f\n", (unsigned long long)g_frameNo.load(std::memory_order_relaxed), ms,
                             cpuNs / 1e6, guest / 1e6);
                std::fflush(s_frameLog);
            }
        }
        if (ms >= 60.0)
        {
            // Hitch frames (2026-12-09): checkpoints charged per call dispatch (8 cycles) and per backward branch etc. (32),
            // and the --probe functions' calls in this frame, to tell call-dominated frames from loop-dominated ones.
            uint64_t disp = 0, other = 0, pc[16] = {};
            uint32_t pa[16] = {};
            ps2xEeCheckpointCounts(disp, other);
            const int np = kessen2::probeSnapshot(pc, pa);
            std::string pr;
            for (int i = 0; i < np; ++i)
            {
                char t[48];
                std::snprintf(t, sizeof t, " 0x%X=%llu", pa[i], (unsigned long long)(pc[i] - g_startProbe[i]));
                pr += t;
            }
            std::fprintf(stderr,
                         "[perf:hitch] frame=%llu wall_ms=%.1f game_ms=%.1f guest_mcyc=%.2f dispatches=%llu other_checkpoints=%llu"
                         " ns_per_dispatch=%.1f probes:%s\n",
                         (unsigned long long)g_frameNo.load(std::memory_order_relaxed), ms, cpuNs / 1e6, guest / 1e6,
                         (unsigned long long)(disp - g_startDisp), (unsigned long long)(other - g_startOther),
                         disp > g_startDisp ? double(cpuNs) / double(disp - g_startDisp) : 0.0, pr.c_str());
        }
        if (ms >= 40.0)
            std::fprintf(stderr, "[stall:end] frame=%llu wall_ms=%.1f blocked=%.1f vu1wait=%.1f iop=%.1f dma=%.1f %s\n",
                         (unsigned long long)g_frameNo.load(std::memory_order_relaxed), ms, d.blocked / 1e6, d.vu1 / 1e6,
                         d.iop / 1e6, d.dma / 1e6, cdDelta(e.cd, g_start.cd).c_str());
        int b = 0;
        while (b < kBuckets - 1 && ms > kEdges[b])
            ++b;
        std::lock_guard<std::mutex> lock(g_mutex);
        ++g_acc.frames;
        ++g_acc.buckets[b];
        if (ms > 33.3)
        {
            ++g_acc.late;
            g_acc.lateWall += d.t;
            g_acc.lateBlocked += d.blocked;
            g_acc.lateVu1 += d.vu1;
            g_acc.lateIop += d.iop;
            g_acc.lateDma += d.dma;
            g_acc.lateCpuNs += cpuNs;
            g_acc.lateGuest += guest;
        }
        else if (ms > 25.0)
        {
            ++g_acc.busy;
            g_acc.busyWall += d.t;
            g_acc.busyCpuNs += cpuNs;
            g_acc.busyGuest += guest;
            g_acc.busyWaits += d.blocked + d.vu1;
        }
        if (d.t > g_acc.worst.t)
            g_acc.worst = d;
        g_acc.longestBlocked = std::max(g_acc.longestBlocked, d.blocked);
    }

    std::string frameStatsLine()
    {
        if (!g_onFn())
            return {};
        Acc a;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            a = g_acc;
            g_acc = Acc{};
        }
        const uint64_t vmax = vu1SyncWaitMaxTake();
        char buf[900];
        int n = std::snprintf(buf, sizeof(buf), "[perf:frame] frames=%llu ms<=20/25/30/33.3/36/40/50/66.7/100/more=",
                              (unsigned long long)a.frames);
        for (int i = 0; i < kBuckets; ++i)
            n += std::snprintf(buf + n, sizeof(buf) - n, "%s%llu", i ? "/" : "", (unsigned long long)a.buckets[i]);
        const auto avg = [&](uint64_t v) { return a.late ? double(v) / double(a.late) / 1e6 : 0.0; };
        n += std::snprintf(buf + n, sizeof(buf) - n,
                           " | late=%llu avg_ms wall=%.1f blocked=%.1f vu1wait=%.1f iop=%.1f dma=%.1f"
                           " | worst wall=%.1f blocked=%.1f vu1wait=%.1f iop=%.1f dma=%.1f | longest_blocked=%.1f"
                           " max_vu1_wait=%.2f",
                           (unsigned long long)a.late, avg(a.lateWall), avg(a.lateBlocked), avg(a.lateVu1),
                           avg(a.lateIop), avg(a.lateDma), a.worst.t / 1e6, a.worst.blocked / 1e6,
                           a.worst.vu1 / 1e6, a.worst.iop / 1e6, a.worst.dma / 1e6, a.longestBlocked / 1e6,
                           vmax / 1e6);
        // Baseline for the slow lines: frames of 25-33.3 ms (busy but on time) against the late ones.
        n += std::snprintf(buf + n, sizeof(buf) - n,
                           " | busy25=%llu cpu/wall=%.0f%% waits_ms=%.1f ns_per_cyc=%.2f | late ns_per_cyc=%.2f",
                           (unsigned long long)a.busy, a.busyWall ? 100.0 * double(a.busyCpuNs) / double(a.busyWall) : 0.0,
                           a.busy ? double(a.busyWaits) / double(a.busy) / 1e6 : 0.0,
                           a.busyGuest ? double(a.busyCpuNs) / double(a.busyGuest) : 0.0,
                           a.lateGuest ? double(a.lateCpuNs) / double(a.lateGuest) : 0.0);
        return std::string(buf, std::min<size_t>(size_t(n), sizeof(buf) - 1));
    }
}
