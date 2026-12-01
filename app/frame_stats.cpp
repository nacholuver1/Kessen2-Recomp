// Per-frame timing (PS2X_PERF_LOG only; team meeting 23, 2026-11-30): how long each game frame's work takes, from the
// frame release (the VBlank handler cleared the frame-busy word) to frame ready (the main loop's first poll that
// finds the word set again), split into what the game thread did during it. Answers whether 30 fps misses are many
// near-misses or a few long frames, and what fills the long ones:
//   blocked = the game thread asleep inside the frame (waiting on a semaphore, an I/O completion, a lock): a stall;
//   vu1wait = waiting for the VU1 worker at sync points; iop = the inline IOP interpreter; dma = DMA sends.
// One "[perf:frame]" line per 5 s, printed by the perf reporter thread.
#include "frame_stats.h"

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

void ps2xIopPerfCounters(uint64_t out[4]) noexcept;     // fork: ps2xIOP iop_emulator.cpp (out[0] host ns)
uint64_t ps2xDmaPerfNs() noexcept;                      // fork: ps2_memory.cpp
void ps2xEeSchedPerfCounters(uint64_t out[3]) noexcept; // fork: EeScheduler.cpp (out[2] idle ns)
void ps2xCdPerfCounters(uint64_t out[5]) noexcept;      // fork: Stubs/CD.cpp (reads, sectors, stream reads/waits/VBlanks)

namespace kessen2
{
    uint64_t vu1SyncWaitTotalNs();   // vu1_microvu.cpp: time the game thread waited for the VU1 worker
    uint64_t vu1SyncWaitMaxTake();   // vu1_microvu.cpp: the longest single wait since the last call
    void vu1WorkerCounters(uint64_t out[5]); // vu1_microvu.cpp: worker stream/program/XGKICK ns, sends, bytes
    uint64_t vu1WorkerQueueMaxTake();        // vu1_microvu.cpp: longest worker queue since the last call
    std::string vu1TimelineSince(uint64_t from, uint64_t origin, uint64_t to); // vu1_microvu.cpp: events in [from, to]

    namespace
    {
        const bool g_on = std::getenv("PS2X_PERF_LOG") != nullptr;

        uint64_t nowNs()
        {
            return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
        }

        struct Snap
        {
            uint64_t t = 0, blocked = 0, vu1 = 0, iop = 0, dma = 0;
            uint64_t cd[5] = {};
            uint64_t wk[5] = {}; // VU1 worker: stream ns, program ns, XGKICK ns, sends, bytes
        };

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
        };

        std::mutex g_mutex;
        Acc g_acc;
        bool g_inFrame = false;
        Snap g_start;

        // ---- stall trace (team meeting 23b): what the guest threads wait on while a frame runs long ----
        // The game thread publishes the current frame's start; a watcher thread looks every 5 ms and, at 40 ms and
        // 80 ms into a frame, writes the guest threads' states (status, wait reason:id, pc, ra) and the CD counters
        // since the frame started. Frames over 40 ms also get an end line with their split.
        std::atomic<uint64_t> g_frameStartNs{0}; // 0: no frame running
        std::atomic<uint64_t> g_frameNo{0};
        std::atomic<uint64_t> g_startBlocked{0};
        std::atomic<uint64_t> g_startCd[5] = {};
        PS2Runtime *g_runtime = nullptr;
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
        if (!g_on || g_watcher.joinable())
            return;
        g_runtime = &runtime;
        g_watcherStop.store(false);
        g_watcher = std::thread(watch);
    }

    void frameStatsStop()
    {
        g_watcherStop.store(true);
        if (g_watcher.joinable())
            g_watcher.join();
    }

    void frameStatsRelease()
    {
        if (!g_on)
            return;
        g_start = snap();
        vu1WorkerQueueMaxTake();
        g_inFrame = true;
        g_startBlocked.store(g_start.blocked, std::memory_order_relaxed);
        for (int i = 0; i < 5; ++i)
            g_startCd[i].store(g_start.cd[i], std::memory_order_relaxed);
        g_frameNo.fetch_add(1u, std::memory_order_relaxed);
        g_frameStartNs.store(g_start.t, std::memory_order_release);
    }

    void frameStatsReady()
    {
        if (!g_on || !g_inFrame)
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
        if (ms > 33.3)
        {
            // The slow frame's VU1 worker split (2026-11-30): what the worker did while the game thread waited on it.
            // unpack = processVIF1Data time outside VU1 programs; vu1 = programs without XGKICK; xgkick = GIF hand-off.
            const double stream = double(e.wk[0] - g_start.wk[0]) / 1e6, prog = double(e.wk[1] - g_start.wk[1]) / 1e6,
                         kick = double(e.wk[2] - g_start.wk[2]) / 1e6;
            std::fprintf(stderr,
                         "[perf:slow] frame=%llu wall_ms=%.1f vu1wait=%.1f | worker stream=%.1f unpack=%.1f vu1=%.1f"
                         " xgkick=%.1f | sends=%llu MB=%.2f queue_max=%llu | tl(ms from release):%s\n",
                         (unsigned long long)g_frameNo.load(std::memory_order_relaxed), ms, d.vu1 / 1e6, stream,
                         stream - prog, prog - kick, kick, (unsigned long long)(e.wk[3] - g_start.wk[3]),
                         double(e.wk[4] - g_start.wk[4]) / 1e6, (unsigned long long)vu1WorkerQueueMaxTake(),
                         // from 40 ms before the release, so the previous frame's send and job show too
                         vu1TimelineSince(g_start.t > 40000000u ? g_start.t - 40000000u : 0u, g_start.t, e.t).c_str());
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
        }
        if (d.t > g_acc.worst.t)
            g_acc.worst = d;
        g_acc.longestBlocked = std::max(g_acc.longestBlocked, d.blocked);
    }

    std::string frameStatsLine()
    {
        if (!g_on)
            return {};
        Acc a;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            a = g_acc;
            g_acc = Acc{};
        }
        const uint64_t vmax = vu1SyncWaitMaxTake();
        char buf[640];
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
        return std::string(buf, std::min<size_t>(size_t(n), sizeof(buf) - 1));
    }
}
