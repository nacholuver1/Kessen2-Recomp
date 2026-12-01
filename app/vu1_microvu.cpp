// VU1 through PCSX2's microVU (kzvu, GPL-3.0+; see external/kzvu/VENDORED.txt).
//
// Why: the toolkit's VU1Interpreter models the VU pipeline cycle by cycle. In this game every 3D
// object goes through VU1 microprograms, and the interpreter took about two thirds of the game
// thread (everything outside movies ran at a third of full speed). microVU is PCSX2's recompiler
// for the same microcode; kzvu wraps it, unmodified, as a library.
//
// How it fits the runtime (the hook kzvu's README sketches):
// - kzvu owns VU1 micro and data memory (its JIT encodes their addresses). The runtime is told to
//   use those buffers (PS2Memory::setExternalVu1Memory, our fork), so VIF1 UNPACK and MPG and the
//   EE's mapped access write straight into them.
// - VIF1 MSCAL/MSCALF/MSCNT call the two callbacks below instead of the interpreter.
// - XGKICK packets go to the GIF arbiter as PATH1, as the interpreter's did.
#include "vu1_microvu.h"

extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentProcessorNumber(void); // kernel32
extern "C" __declspec(dllimport) int __stdcall QueryThreadCycleTime(void *thread, unsigned long long *cycles); // kernel32

#include "kzvu.h"
#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/gs/ps2_gif_arbiter.h"
#include "runtime/ps2_memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// Fork hooks (ps2_memory.cpp, ps2_runtime.cpp), declared where they are used.
void ps2xSetExternalVu0Memory(uint8_t *code, uint8_t *data) noexcept;
void ps2xSetVu0MicroprogramHandler(bool (*handler)(PS2Runtime &, R5900Context *, uint32_t)) noexcept;
void ps2xSetVu1SyncHook(void (*hook)(int kind)) noexcept;
void ps2xSetVif1StreamHook(bool (*hook)(PS2Memory &memory, std::vector<uint8_t> &&bytes)) noexcept;
void ps2xRecycleChainBuffer(std::vector<uint8_t> &&buf) noexcept;

namespace kessen2
{
    namespace
    {
        // A guard against a program that never ends, as in the runtime (kVu1ProgramCycleBudget):
        // the hardware runs a program to its E bit.
        constexpr uint32_t kProgramCycleBudget = 1u << 24;

        Vu1Engine g_engine = Vu1Engine::ToolkitInterp;
        bool g_ready = false;
        PS2Runtime *g_runtime = nullptr;
        uint64_t g_lastCodeGeneration = ~0ull;
        std::atomic<uint64_t> g_programs{0};
        std::atomic<uint64_t> g_budgetStops{0};
        // PS2X_PERF_LOG: host time inside runProgram (the program and the XGKICK packets it sends).
        bool g_perfLogFn()
        {
            static const bool on = std::getenv("PS2X_PERF_LOG") != nullptr;
            return on;
        }
        std::atomic<uint64_t> g_perfNs{0};
        // PS2X_PERF_LOG, per-frame worker split (2026-11-30, the 10 slow battle frames): time in processVIF1Data on
        // the worker (whole send), in XGKICK hand-offs to the GIF (submitGifPacket, inside the program time), and the
        // longest worker queue seen. Read by frame_stats.cpp through vu1WorkerCounters / vu1WorkerQueueMaxTake.
        std::atomic<uint64_t> g_workerStreamNs{0};
        std::atomic<uint64_t> g_xgkickNs{0};
        std::atomic<uint64_t> g_queueMax{0};
        uint64_t g_jobKickMaxNs = 0; // worker only: longest single XGKICK hand-off in the current job

        // PS2X_PERF_LOG timeline (2026-12-01, team meeting 24): where the slow frames wait. Events, newest last:
        // E = VIF1 send queued (a = KB, ra/pc of the game thread), S = worker starts a job, F = worker ends it
        // (len = XGKICK ns in the job, a = longest single XGKICK in us), W = a blocking sync (len = wait, a = kind,
        // ra/pc of the game thread). frame_stats.cpp prints the events of a slow frame through vu1TimelineSince.
        struct TimelineEvent
        {
            uint64_t t = 0, len = 0;
            uint32_t a = 0, ra = 0, pc = 0;
            char type = 0;
        };
        std::mutex g_timelineMutex;
        std::array<TimelineEvent, 256> g_timeline{};
        size_t g_timelineNext = 0;

        void timelineAdd(char type, uint64_t t, uint64_t len, uint32_t a, uint32_t ra, uint32_t pc)
        {
            std::lock_guard<std::mutex> lock(g_timelineMutex);
            g_timeline[g_timelineNext++ % g_timeline.size()] = TimelineEvent{t, len, a, ra, pc, type};
        }

        uint64_t perfNow()
        {
            return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                             std::chrono::steady_clock::now().time_since_epoch())
                                             .count());
        }

        void onXgkick(void *user, const uint8_t *packet, uint32_t bytes, uint32_t /*startQw*/)
        {
            if (g_perfLogFn())
            {
                const uint64_t t0 = perfNow();
                static_cast<PS2Memory *>(user)->submitGifPacket(GifPathId::Path1, packet, bytes);
                const uint64_t took = perfNow() - t0;
                g_xgkickNs.fetch_add(took, std::memory_order_relaxed);
                if (took > g_jobKickMaxNs)
                    g_jobKickMaxNs = took;
                return;
            }
            static_cast<PS2Memory *>(user)->submitGifPacket(GifPathId::Path1, packet, bytes);
        }

    // ---- VIF1 + VU1 on a worker thread (PS2X_VU1_THREAD=1; 2026-11-30 prototype, second design) ------------------
    // First design (one queued VU1 program at a time) measured slower: ~220,000 programs/s of ~4.5 us each, and every
    // MSCAL waited for the previous program. Now, as PCSX2's MTVU, the whole VIF1 stream moves: the fork hands every
    // VIF1 send (DMA channel 1, VIF1 FIFO) to streamHook as one byte block; the worker runs processVIF1Data on it,
    // in order, and MSCAL runs the program right there. The game thread waits only at the sync points below.
    // Why: in big battles the game thread spends 10-17 ms of a 33 ms frame in DMA sends, most of it VU1 programs and
    // their XGKICK hand-off; PCSX2 runs VU1 on its own core (MTVU) and holds 30 fps there. Here every VU1 program runs
    // on one worker thread: MSCAL/MSCNT wait for the previous program (as VIF1 stalls on hardware), queue the new one
    // and return, so the game thread goes on with the next VIF1 commands and game code while VU1 runs. The fork calls
    // vu1Sync (ps2xVu1Sync) before anything that could see a running program: MPG, FLUSH*, DIRECT, VIF1 register
    // access, EE access to VU1 memory, PATH3 sends; mode 2 also before every UNPACK (safe mode for diagnosis).
    // kzvu rule: all VU1 calls (init, config, execute, MicroWritten, XGKICK) on the worker, which binds itself first.
    // Mode 0 (default): none of this runs.
    // Read at first use, not at program load: player mode sets PS2X_VU1_THREAD=1 in main(), after static
    // initialization (2026-12-01: read at load, every player-mode start ran VU1 inline on the game thread).
    int vu1ThreadMode()
    {
        static const int mode = []
        {
            const char *v = std::getenv("PS2X_VU1_THREAD");
            return (v && *v) ? std::atoi(v) : 0;
        }();
        return mode;
    }

    struct StreamJob
    {
        std::vector<uint8_t> bytes;
        uint32_t fbrst = 0;
    };

    std::thread g_worker;
    std::thread::id g_workerId;
    std::mutex g_workerMutex;
    std::condition_variable g_workerCv;
    std::deque<std::function<void()>> g_workerCalls;
    std::deque<StreamJob> g_streamJobs;
    uint32_t g_streamFbrst = 0; // the worker's: FBRST of the send being processed
    std::atomic<uint64_t> g_streamSends{0}, g_streamBytes{0}, g_streamBackpressure{0};
    bool g_workerBusy = false;
    bool g_workerStop = false;
    std::atomic<bool> g_workerIdle{true};
    std::atomic<bool> g_vpuStatDirty{false};
    std::atomic<uint32_t> g_vpuStatResult{0};
    // Wait counters by kind: 0 MSCAL/MSCNT, 1 MPG, 2 FLUSH, 3 DIRECT/PATH2, 4 VIF1 reg read, 5 VIF1 reg write,
    // 6 VU1 memory, 7 PATH3, 8 UNPACK (mode 2). waited = had to block; ns = time blocked.
    std::atomic<uint64_t> g_syncCalls[9] = {};
    std::atomic<uint64_t> g_syncWaited[9] = {};
    std::atomic<uint64_t> g_syncWaitNs{0};
    std::atomic<uint64_t> g_syncWaitMaxNs{0}; // longest single wait since the last vu1SyncWaitMaxTake
    std::atomic<uint64_t> g_workerPrograms{0};

    void runProgramCore(uint32_t startPcOrContinue, uint32_t top, uint32_t itop, uint32_t fbrst, uint64_t generation);

    // Logical processor the worker ran its last job on, at the start and at the end (PS2X_PERF_LOG only;
    // 2026-12-01: are the game thread and the worker on SMT siblings during the slow frames?).
    std::atomic<uint32_t> g_workerCpuStart{~0u}, g_workerCpuEnd{~0u};

    void workerMain()
    {
        kzvuBindVu1Thread();
        std::unique_lock<std::mutex> lock(g_workerMutex);
        for (;;)
        {
            g_workerCv.wait(lock, []
                            { return !g_workerCalls.empty() || !g_streamJobs.empty() || g_workerStop; });
            if (!g_workerCalls.empty())
            {
                std::function<void()> call = std::move(g_workerCalls.front());
                g_workerCalls.pop_front();
                g_workerBusy = true;
                lock.unlock();
                call();
                lock.lock();
                g_workerBusy = false;
                g_workerCv.notify_all();
                continue;
            }
            if (!g_streamJobs.empty())
            {
                StreamJob job = std::move(g_streamJobs.front());
                g_streamJobs.pop_front();
                g_workerBusy = true;
                lock.unlock();
                g_streamFbrst = job.fbrst;
                const uint64_t t0 = g_perfLogFn() ? perfNow() : 0u;
                const uint64_t kick0 = g_perfLogFn() ? g_xgkickNs.load(std::memory_order_relaxed) : 0u;
                if (g_perfLogFn())
                {
                    g_jobKickMaxNs = 0;
                    timelineAdd('S', t0, 0, 0, 0, 0);
                    g_workerCpuStart.store(GetCurrentProcessorNumber(), std::memory_order_relaxed);
                }
                g_runtime->memory().processVIF1Data(job.bytes.data(), static_cast<uint32_t>(job.bytes.size()));
                if (g_perfLogFn())
                {
                    const uint64_t t1 = perfNow();
                    g_workerStreamNs.fetch_add(t1 - t0, std::memory_order_relaxed);
                    timelineAdd('F', t1, g_xgkickNs.load(std::memory_order_relaxed) - kick0,
                                static_cast<uint32_t>(g_jobKickMaxNs / 1000u), 0, 0);
                    g_workerCpuEnd.store(GetCurrentProcessorNumber(), std::memory_order_relaxed);
                }
                // Give the buffer back for the next send (2026-11-30 clash profile: regrowing ~4 MB per send was
                // a third of the game thread's busy time).
                ps2xRecycleChainBuffer(std::move(job.bytes));
                lock.lock();
                g_workerBusy = false;
                if (g_workerCalls.empty() && g_streamJobs.empty())
                    g_workerIdle.store(true, std::memory_order_release);
                g_workerCv.notify_all();
                continue;
            }
            if (g_workerStop)
                break;
        }
    }

    // Runs `call` on the worker and waits for it (init and config: kzvu's VU1 functions belong to the worker).
    void runOnWorker(std::function<void()> call)
    {
        std::unique_lock<std::mutex> lock(g_workerMutex);
        g_workerIdle.store(false, std::memory_order_release);
        g_workerCalls.push_back(std::move(call));
        g_workerCv.notify_all();
        g_workerCv.wait(lock, []
                        { return g_workerCalls.empty() && g_streamJobs.empty() && !g_workerBusy; });
        g_workerIdle.store(true, std::memory_order_release);
    }

    void applyVpuStat()
    {
        if (!g_vpuStatDirty.exchange(false, std::memory_order_acq_rel) || g_runtime == nullptr)
            return;
        if (R5900Context *context = g_runtime->eeScheduler().currentContext())
            context->vu0_vpu_stat = (context->vu0_vpu_stat & ~0x0600u) | (g_vpuStatResult.load() & 0x0600u);
    }

    // The fork's ps2xVu1Sync hook (game thread): wait until the worker is idle, then apply its results.
    void vu1Sync(int kind)
    {
        if (kind < 0 || kind > 8 || (kind == 8 && vu1ThreadMode() != 2))
            return;
        if (std::this_thread::get_id() == g_workerId)
            return; // a GIF packet the worker itself submitted
        g_syncCalls[kind].fetch_add(1, std::memory_order_relaxed);
        if (!g_workerIdle.load(std::memory_order_acquire))
        {
            const auto t0 = std::chrono::steady_clock::now();
            std::unique_lock<std::mutex> lock(g_workerMutex);
            g_workerCv.wait(lock, []
                            { return g_workerCalls.empty() && g_streamJobs.empty() && !g_workerBusy; });
            g_workerIdle.store(true, std::memory_order_release);
            lock.unlock();
            g_syncWaited[kind].fetch_add(1, std::memory_order_relaxed);
            const uint64_t waited = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            g_syncWaitNs.fetch_add(waited, std::memory_order_relaxed);
            static const bool perfLog = std::getenv("PS2X_PERF_LOG") != nullptr; // the maximum only for the perf log
            if (perfLog)
            {
                const R5900Context *context = g_runtime ? g_runtime->eeScheduler().currentContext() : nullptr;
                const uint64_t tStart = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(t0.time_since_epoch()).count());
                timelineAdd('W', tStart, waited, static_cast<uint32_t>(kind), context ? getRegU32(context, 31) : 0u,
                            context ? context->pc : 0u);
            }
            uint64_t prev = g_syncWaitMaxNs.load(std::memory_order_relaxed);
            while (perfLog && waited > prev && !g_syncWaitMaxNs.compare_exchange_weak(prev, waited, std::memory_order_relaxed))
            {
            }
        }
        applyVpuStat();
    }

    // The fork's VIF1 stream hook (game thread): queue the send for the worker and return at once. A bounded queue:
    // when the worker is far behind, the game thread waits (counted as backpressure).
    bool streamHook(PS2Memory &, std::vector<uint8_t> &&bytes)
    {
        R5900Context *context = g_runtime->eeScheduler().currentContext();
        StreamJob job;
        job.fbrst = context ? context->vu0_fbrst : 0u;
        g_streamSends.fetch_add(1, std::memory_order_relaxed);
        g_streamBytes.fetch_add(bytes.size(), std::memory_order_relaxed);
        job.bytes = std::move(bytes);
        {
            std::unique_lock<std::mutex> lock(g_workerMutex);
            if (g_streamJobs.size() >= 256u)
            {
                g_streamBackpressure.fetch_add(1, std::memory_order_relaxed);
                g_workerCv.wait(lock, []
                                { return g_streamJobs.size() < 64u; });
            }
            g_streamJobs.push_back(std::move(job));
            if (g_perfLogFn()) // E = queued (after any backpressure wait); the timeline mutex is a leaf lock
                timelineAdd('E', perfNow(), 0, static_cast<uint32_t>(g_streamJobs.back().bytes.size() / 1024u),
                            context ? getRegU32(context, 31) : 0u, context ? context->pc : 0u);
            if (g_perfLogFn() && g_streamJobs.size() > g_queueMax.load(std::memory_order_relaxed))
                g_queueMax.store(g_streamJobs.size(), std::memory_order_relaxed); // writers hold g_workerMutex
            g_workerIdle.store(false, std::memory_order_release);
        }
        g_workerCv.notify_all();
        return true;
    }

    void startWorker()
    {
        if (g_worker.joinable())
            return;
        g_worker = std::thread([]
                               { workerMain(); });
        g_workerId = g_worker.get_id();
    }

        // One VU1 program (on the game thread, or on the worker in thread mode).
        void runProgramCore(uint32_t startPcOrContinue, uint32_t top, uint32_t itop, uint32_t fbrst, uint64_t generation)
        {
            // MPG wrote micro memory since the last program: let the JIT re-validate its cache.
            if (generation != g_lastCodeGeneration)
            {
                kzvuMicroWritten(0u, PS2_VU1_CODE_SIZE);
                g_lastCodeGeneration = generation;
            }
            kzvuSetFBRST(fbrst);
            kzvuSetTop(top, itop);

            if (g_perfLogFn())
            {
                const auto t0 = std::chrono::steady_clock::now();
                kzvuExecute(startPcOrContinue, kProgramCycleBudget);
                g_perfNs.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                             std::chrono::steady_clock::now() - t0)
                                                             .count()),
                                   std::memory_order_relaxed);
            }
            else
                kzvuExecute(startPcOrContinue, kProgramCycleBudget);
            if (kzvuRunning())
            {
                // Out of budget without reaching the E bit. Say so (the first few times): the rest
                // of the program's vertices are not kicked until the next call finishes it.
                const uint64_t n = g_budgetStops.fetch_add(1, std::memory_order_relaxed) + 1u;
                if (n <= 5u)
                {
                    std::cerr << "[vu1] program still running after " << kProgramCycleBudget
                              << " cycles (occurrence " << n << ")" << std::endl;
                }
            }
            g_programs.fetch_add(1, std::memory_order_relaxed);
            if (g_worker.joinable())
            {
                g_workerPrograms.fetch_add(1, std::memory_order_relaxed);
                g_vpuStatResult.store(kzvuVpuStat(), std::memory_order_relaxed);
                g_vpuStatDirty.store(true, std::memory_order_release);
            }
        }

        void runProgram(uint32_t startPcOrContinue, uint32_t top, uint32_t itop)
        {
            if (g_worker.joinable())
            {
                // Thread mode: MSCAL/MSCNT come from processVIF1Data on the worker; the program runs here, in order.
                if (std::this_thread::get_id() == g_workerId)
                {
                    runProgramCore(startPcOrContinue, top, itop, g_streamFbrst, g_runtime->memory().getVU1CodeGeneration());
                    return;
                }
                static std::atomic<int> warned{0};
                if (warned.fetch_add(1) < 5)
                    std::cerr << "[vu1] MSCAL on the game thread in thread mode (not routed through the worker)" << std::endl;
                return;
            }
            PS2Runtime &runtime = *g_runtime;
            R5900Context *context = runtime.eeScheduler().currentContext();
            runProgramCore(startPcOrContinue, top, itop, context ? context->vu0_fbrst : 0u,
                           runtime.memory().getVU1CodeGeneration());
            if (context)
            {
                context->vu0_vpu_stat = (context->vu0_vpu_stat & ~0x0600u) | (kzvuVpuStat() & 0x0600u);
            }
        }
    }

    // ---- VU0 micro mode through PCSX2's microVU0 (kzvu0Call) -------------------------------------------------------
    // Why (2026-11-30 battle profile): VCALLMS ran the toolkit's cycle-by-cycle VU interpreter, 18.6% of the game
    // thread. PS2X_VU0_JIT=0 keeps the interpreter. PS2X_VU0_VERIFY=<n>: the first n calls run on both and are
    // compared (VF, VI, ACC, Q, flags, VU0 data memory); mismatches are logged and the JIT result is kept.
    const bool g_vu0Jit = []
    {
        const char *v = std::getenv("PS2X_VU0_JIT");
        return v == nullptr || *v != '0';
    }();
    bool g_vu0Ready = false;
    uint64_t g_vu0LastGeneration = ~0ull;
    std::atomic<uint64_t> g_vu0Calls{0};
    uint64_t g_vu0VerifyLeft = []
    {
        const char *v = std::getenv("PS2X_VU0_VERIFY");
        return (v && *v) ? std::strtoull(v, nullptr, 10) : 0ull;
    }();
    uint64_t g_vu0VerifyDone = 0, g_vu0VerifyMismatch = 0;
    bool g_vu0Bypass = false; // set while the verify mode runs the interpreter

    Kzvu0CallOut callVu0Jit(R5900Context *ctx, uint32_t startPc)
    {
        Kzvu0Host host;
        host.vf = reinterpret_cast<uint32_t(*)[4]>(ctx->vu0_vf);
        host.vi = ctx->vi;
        host.acc = reinterpret_cast<uint32_t *>(&ctx->vu0_acc);
        host.status = &ctx->vu0_status;
        host.mac = &ctx->vu0_mac_flags;
        host.clip = &ctx->vu0_clip_flags;
        host.clip2 = &ctx->vu0_clip_flags2;
        host.r = reinterpret_cast<uint32_t *>(&ctx->vu0_r);
        host.i = reinterpret_cast<uint32_t *>(&ctx->vu0_i);
        host.q = reinterpret_cast<uint32_t *>(&ctx->vu0_q);
        const Kzvu0CallOut out = kzvu0Call(host, startPc, kProgramCycleBudget, ctx->vu0_fbrst);
        ctx->vu0_pc = out.tpc;
        ctx->vu0_tpc = out.tpc;
        ctx->vu0_vpu_stat = (ctx->vu0_vpu_stat & 0xFF00u) | (out.vpuStat & 0x6u);
        ctx->vu0_vpu_stat2 = 0;
        return out;
    }

    bool runVu0(PS2Runtime &runtime, R5900Context *ctx, uint32_t startPc)
    {
        if (g_vu0Bypass || !g_vu0Ready)
            return false;
        const uint64_t generation = runtime.memory().getVU0CodeGeneration();
        if (generation != g_vu0LastGeneration)
        {
            kzvu0MicroWritten(0u, kKzvu0CodeSize);
            g_vu0LastGeneration = generation;
        }
        g_vu0Calls.fetch_add(1, std::memory_order_relaxed);
        if (g_vu0VerifyLeft == 0u)
        {
            callVu0Jit(ctx, startPc);
            return true;
        }

        // Verify: the interpreter first, then the JIT from the same input; compare.
        --g_vu0VerifyLeft;
        static std::array<uint8_t, kKzvu0DataSize> dataIn, dataInterp;
        uint8_t *data = kzvu0DataMem();
        std::memcpy(dataIn.data(), data, kKzvu0DataSize);
        const R5900Context in = *ctx;
        g_vu0Bypass = true;
        runtime.executeVU0Microprogram(nullptr, ctx, startPc);
        g_vu0Bypass = false;
        const R5900Context interp = *ctx;
        std::memcpy(dataInterp.data(), data, kKzvu0DataSize);
        *ctx = in;
        std::memcpy(data, dataIn.data(), kKzvu0DataSize);
        callVu0Jit(ctx, startPc);
        ++g_vu0VerifyDone;
        const bool vfSame = std::memcmp(ctx->vu0_vf, interp.vu0_vf, sizeof(ctx->vu0_vf)) == 0;
        const bool viSame = std::memcmp(ctx->vi, interp.vi, sizeof(ctx->vi)) == 0;
        const bool accSame = std::memcmp(&ctx->vu0_acc, &interp.vu0_acc, sizeof(ctx->vu0_acc)) == 0;
        const bool qSame = std::memcmp(&ctx->vu0_q, &interp.vu0_q, sizeof(float)) == 0;
        const bool dataSame = std::memcmp(data, dataInterp.data(), kKzvu0DataSize) == 0;
        // R and I too; P is not compared: the EE cannot read it (only VU0 micro code, MFP), and microVU keeps its own.
        const bool flagsSame = ctx->vu0_mac_flags == interp.vu0_mac_flags && ctx->vu0_status == interp.vu0_status &&
                               ctx->vu0_clip_flags == interp.vu0_clip_flags &&
                               std::memcmp(&ctx->vu0_i, &interp.vu0_i, sizeof(float)) == 0 &&
                               (_mm_cvtsi128_si32(_mm_castps_si128(ctx->vu0_r)) & 0x7FFFFF) ==
                                   (_mm_cvtsi128_si32(_mm_castps_si128(interp.vu0_r)) & 0x7FFFFF);
        if (!(vfSame && viSame && accSame && qSame && dataSame && flagsSame))
        {
            const uint64_t n = ++g_vu0VerifyMismatch;
            if (n <= 20u)
            {
                int vfDiff = 0;
                for (int r = 0; r < 32; ++r)
                    if (std::memcmp(&ctx->vu0_vf[r], &interp.vu0_vf[r], 16) != 0)
                        ++vfDiff;
                int dataDiff = 0;
                for (uint32_t q = 0; q < kKzvu0DataSize / 16u; ++q)
                    if (std::memcmp(data + q * 16u, dataInterp.data() + q * 16u, 16) != 0)
                        ++dataDiff;
                std::cerr << "[vu0:verify] mismatch #" << n << " start=0x" << std::hex << startPc << std::dec
                          << " vf_regs=" << vfDiff << " vi=" << !viSame << " acc=" << !accSame << " q=" << !qSame
                          << std::hex << " mac=0x" << interp.vu0_mac_flags << "/0x" << ctx->vu0_mac_flags << " status=0x"
                          << interp.vu0_status << "/0x" << ctx->vu0_status << " clip=0x" << interp.vu0_clip_flags << "/0x"
                          << ctx->vu0_clip_flags << std::dec << " data_qwords=" << dataDiff << " (interp/jit)" << std::endl;
            }
        }
        if (g_vu0VerifyLeft == 0u)
            std::cerr << "[vu0:verify] done: " << g_vu0VerifyDone << " calls, " << g_vu0VerifyMismatch << " mismatches"
                      << std::endl;
        return true;
    }


    bool parseVu1Engine(const std::string &name, Vu1Engine &out)
    {
        if (name == "microvu")
            out = Vu1Engine::MicroVU;
        else if (name == "pcsx2interp")
            out = Vu1Engine::Pcsx2Interp;
        else if (name == "interp")
            out = Vu1Engine::ToolkitInterp;
        else
            return false;
        return true;
    }

    bool prepareVu1(Vu1Engine engine)
    {
        g_engine = engine;
        g_ready = false;
        if (engine == Vu1Engine::ToolkitInterp)
            return true;

        // PCSX2's defaults: its game database entry for this game (SLUS-20275) sets no VU clamp
        // mode and no VU game fix, so clamp mode 1 ("normal"), no IbitHack, no XgKickHack, and the
        // mVU flag hack on as in PCSX2's default speed hacks.
        KzvuConfig config;
        config.useJit = engine == Vu1Engine::MicroVU;
        config.clampMode = 1;
        config.iBitHack = false;
        config.flagHack = true;
        config.xgkickHack = false;
        config.xgkick = nullptr; // set in installVu1, once the runtime's memory exists
        config.vu0UseJit = true;
        config.vu0ClampMode = -1; // as VU1: PCSX2's default for this game
        std::string error;
        // kzvuInit and kzvuSetConfig stay on this (unbound) thread even in thread mode: kzvuBindVu1Thread switches the
        // binding thread's VU0 register pointer to a private copy, so an init on the worker set up that copy instead of
        // the real VU0 state and the game thread's first VU0 compile crashed (2026-11-30). The worker starts after init
        // and only runs programs.
        const bool initOk = kzvuInit(config, &error);
        if (initOk && vu1ThreadMode() != 0 && engine == Vu1Engine::MicroVU)
            startWorker();
        if (!initOk)
        {
            std::cerr << "[vu1] microVU could not start (" << error << "): using the toolkit's interpreter" << std::endl;
            g_engine = Vu1Engine::ToolkitInterp;
            return false;
        }
        PS2Memory::setExternalVu1Memory(kzvuCodeMem(), kzvuDataMem());
        if (g_vu0Jit && engine == Vu1Engine::MicroVU)
            ps2xSetExternalVu0Memory(kzvu0CodeMem(), kzvu0DataMem());
        g_ready = true;
        return true;
    }

    void installVu1(PS2Runtime &runtime)
    {
        if (!g_ready)
        {
            std::cout << "[vu1] engine: toolkit interpreter" << std::endl;
            return;
        }
        g_runtime = &runtime;
        PS2Memory &memory = runtime.memory();
        if (memory.getVU1Code() != kzvuCodeMem() || memory.getVU1Data() != kzvuDataMem())
        {
            // The runtime did not take the engine's buffers: the JIT would run on memory the game
            // never writes. Leave the interpreter in place rather than draw nothing.
            std::cerr << "[vu1] the runtime is not using the engine's VU1 memory: keeping the toolkit's interpreter" << std::endl;
            g_ready = false;
            return;
        }

        KzvuConfig config;
        config.useJit = g_engine == Vu1Engine::MicroVU;
        config.clampMode = 1;
        config.iBitHack = false;
        config.flagHack = true;
        config.xgkickHack = false;
        config.xgkick = &onXgkick;
        config.xgkickUser = &memory;
        config.vu0UseJit = true;
        config.vu0ClampMode = -1;
        kzvuSetConfig(config); // on this thread, before any program runs (see prepareVu1)
        if (g_vu0Jit && g_engine == Vu1Engine::MicroVU)
        {
            if (memory.getVU0Code() == kzvu0CodeMem() && memory.getVU0Data() == kzvu0DataMem())
            {
                g_vu0Ready = true;
                ps2xSetVu0MicroprogramHandler(&runVu0);
                std::cout << "[vu0] engine: PCSX2 microVU0 (kzvu)" << (g_vu0VerifyLeft ? " with verify" : "") << std::endl;
            }
            else
                std::cerr << "[vu0] the runtime is not using kzvu's VU0 memory: keeping the toolkit's interpreter" << std::endl;
        }

        memory.setVu1MscalCallback([](uint32_t startPC, uint32_t top, uint32_t itop)
                                   { runProgram(startPC, top, itop); });
        memory.setVu1MscntCallback([](uint32_t top, uint32_t itop)
                                   { runProgram(0xFFFFFFFFu, top, itop); });
        if (g_worker.joinable())
        {
            ps2xSetVu1SyncHook(&vu1Sync);
            ps2xSetVif1StreamHook(&streamHook);
            std::cout << "[vu1] worker thread: mode " << vu1ThreadMode()
                      << (vu1ThreadMode() == 2 ? " (safe: waits before every UNPACK)" : "") << std::endl;
        }
        std::cout << "[vu1] engine: " << (g_engine == Vu1Engine::MicroVU ? "PCSX2 microVU" : "PCSX2 VU interpreter")
                  << " (kzvu)" << std::endl;
    }

    void shutdownVu1()
    {
        if (!g_worker.joinable())
            return;
        ps2xSetVif1StreamHook(nullptr);
        vu1Sync(0);
        ps2xSetVu1SyncHook(nullptr);
        {
            std::lock_guard<std::mutex> lock(g_workerMutex);
            g_workerStop = true;
        }
        g_workerCv.notify_all();
        g_worker.join();
        std::cerr << "[vu1] worker stream: sends " << g_streamSends.load() << ", MB " << g_streamBytes.load() / 1000000ull
                  << ", backpressure waits " << g_streamBackpressure.load() << std::endl;
        static const char *kKinds[9] = {"shutdown", "mpg", "flush", "direct", "reg_read", "reg_write", "vu1_mem", "path3",
                                        "unpack"};
        std::cerr << "[vu1] worker stats: mode " << vu1ThreadMode() << ", programs " << g_workerPrograms.load()
                  << ", wait time " << g_syncWaitNs.load() / 1000000ull << " ms; waits (blocked/calls):";
        for (int k = 0; k < 9; ++k)
            std::cerr << " " << kKinds[k] << "=" << g_syncWaited[k].load() << "/" << g_syncCalls[k].load();
        std::cerr << std::endl;
    }

    void vu1PerfCounters(uint64_t &programs, uint64_t &hostNs)
    {
        programs = g_programs.load(std::memory_order_relaxed);
        hostNs = g_perfNs.load(std::memory_order_relaxed);
    }

    std::string vu1Stats()
    {
        std::ostringstream o;
        if (!g_ready)
        {
            o << "[vu1] toolkit interpreter";
            return o.str();
        }
        o << "[vu1] programs=" << g_programs.load() << " vu_cycles=" << kzvuCycles()
          << " xgkicks=" << kzvuXgkickCount() << " budget_stops=" << g_budgetStops.load()
          << " jit_cache_resets=" << kzvuCacheResets(1);
        return o.str();
    }
}
namespace kessen2
{
    uint64_t vu1SyncWaitTotalNs() { return g_syncWaitNs.load(std::memory_order_relaxed); }
    uint64_t vu1SyncWaitMaxTake() { return g_syncWaitMaxNs.exchange(0, std::memory_order_relaxed); }
    // out: [0] worker ns in processVIF1Data, [1] ns in VU1 programs (incl. XGKICK), [2] ns in XGKICK hand-offs,
    // [3] VIF1 sends queued, [4] bytes queued (all running totals; PS2X_PERF_LOG only).
    void vu1WorkerCounters(uint64_t out[5])
    {
        out[0] = g_workerStreamNs.load(std::memory_order_relaxed);
        out[1] = g_perfNs.load(std::memory_order_relaxed);
        out[2] = g_xgkickNs.load(std::memory_order_relaxed);
        out[3] = g_streamSends.load(std::memory_order_relaxed);
        out[4] = g_streamBytes.load(std::memory_order_relaxed);
    }
    // The worker thread's CPU time in TSC ticks (QueryThreadCycleTime on its handle; 0 when there is no worker).
    uint64_t vu1WorkerCpuCycles()
    {
        if (!g_worker.joinable())
            return 0;
        unsigned long long c = 0;
        QueryThreadCycleTime(reinterpret_cast<void *>(g_worker.native_handle()), &c);
        return c;
    }
    // Logical processor of the worker's last job: start in the high 16 bits, end in the low (0xFFFF: none yet).
    uint32_t vu1WorkerLastCpus()
    {
        return ((g_workerCpuStart.load(std::memory_order_relaxed) & 0xFFFFu) << 16) |
               (g_workerCpuEnd.load(std::memory_order_relaxed) & 0xFFFFu);
    }
    uint64_t vu1WorkerQueueMaxTake() { return g_queueMax.exchange(0, std::memory_order_relaxed); }
    // The timeline events overlapping [from, to] (steady_clock ns), times in ms from `origin` (negative = before it),
    // e.g. " E@0.4:6912K/ra14d848/pc... S@0.4 F@14.6:kick3.6/max120us W@0.6:k4/14.0ms/ra14d734/pc...".
    std::string vu1TimelineSince(uint64_t from, uint64_t origin, uint64_t to)
    {
        const uint64_t t0 = from;
        std::vector<TimelineEvent> events;
        {
            std::lock_guard<std::mutex> lock(g_timelineMutex);
            const size_t n = std::min(g_timelineNext, g_timeline.size());
            for (size_t i = g_timelineNext - n; i < g_timelineNext; ++i)
                if (const TimelineEvent &ev = g_timeline[i % g_timeline.size()]; ev.t + ev.len >= t0 && ev.t <= to) // overlaps [from, to]
                    events.push_back(g_timeline[i % g_timeline.size()]);
        }
        // W is recorded when its wait ends, with its start time: order by time
        std::stable_sort(events.begin(), events.end(), [](const TimelineEvent &x, const TimelineEvent &y)
                         { return x.t < y.t; });
        std::ostringstream out;
        out.setf(std::ios::fixed);
        out.precision(1);
        for (const TimelineEvent &e : events)
        {
            out << ' ' << e.type << '@' << (double(e.t) - double(origin)) / 1e6;
            if (e.type == 'E')
                out << ':' << e.a << "K/ra" << std::hex << e.ra << "/pc" << e.pc << std::dec;
            else if (e.type == 'F')
                out << ":kick" << double(e.len) / 1e6 << "/max" << e.a << "us";
            else if (e.type == 'W')
                out << ":k" << e.a << '/' << double(e.len) / 1e6 << "ms/ra" << std::hex << e.ra << "/pc" << e.pc
                    << std::dec;
        }
        return out.str();
    }
}
