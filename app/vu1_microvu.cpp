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
#include "fig_frame_group.h"
#include "fig_engine2.h"
#include "fig_helper.h"
#include "fig_interp.h"
#include "fig_present.h"
#include "fig_replay.h"
#include "fig_worker_sync.h"
#include "timeline_log.h"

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
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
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

        // K2_FIG_INTERP=replay-shadow (stage 5; worker only): while a replay runs, its kicks go to the replay engine,
        // never to the GIF (design step 5: the arbiter, the CPU GS, kzgs and the guest never see them). While a sampled
        // live send runs, its kicks are hashed for the replay's t=0 comparison. Both nullptr/false otherwise.
        figreplay::Engine *g_kickDivert = nullptr;
        bool g_kickHashOn = false;
        uint64_t g_kickHash = 0, g_kickCount = 0;
        uint64_t g_replayHash = 0, g_replayKickCount = 0; // the replay's kicks, hashed as they arrive (Fable r4-1)
        bool g_hashThis = true;     // worker: the live captured send is one whose kicks are hashed
        bool g_replayHashOn = true; // worker: the send being replayed is one whose kicks are hashed

        // Shadow-mode content hash, 8 bytes per step (a byte-wise FNV over several MB of kicks per send took
        // milliseconds on the worker, live and in the replay's exit path: run C, 2026-12-06). Not cryptographic.
        uint64_t fnv(uint64_t h, const uint8_t *p, size_t n)
        {
            while (n >= 8u)
            {
                uint64_t w;
                std::memcpy(&w, p, 8);
                h = (h ^ w) * 0x9E3779B97F4A7C15ull;
                h ^= h >> 29;
                p += 8;
                n -= 8u;
            }
            while (n-- != 0u)
                h = (h ^ *p++) * 1099511628211ull;
            return h;
        }
        constexpr uint64_t kFnvBasis = 1469598103934665603ull;

        // K2_WAIT_SPLIT=1 (stage 5, diagnostic, off by default; needs PS2X_PERF_LOG for the exec/GS split): where the
        // game thread's wait for the worker goes, with the feature on or off, so a shadow run and a feature-off run of
        // the same build can be compared (review round 8). Definitions: work/stage5/review/wsplit_definitions.md.
        namespace wsplit
        {
            bool g_on = false; // set in prepareVu1, before the worker starts
            // Live sends by cell: [captured][position since the last replay: 0 none yet, 1, 2, 3, 4 = 4-7, 5 = 8+].
            struct Cell
            {
                uint64_t jobs = 0, bytes = 0, programs = 0, kicks = 0, jobNs = 0, execNs = 0, gifNs = 0, captureNs = 0,
                         hashBytes = 0, created = 0, codeBytes = 0, blockedNs = 0, blockedJobs = 0, snapNs = 0;
            };
            Cell g_cell[2][6];                       // worker only; read after the join
            // Critical path (Fable r9-1): the worker's sends since it was last idle form a busy period; extra time in
            // any of them delays the end of the period, so every send of a period that ends with a wait open is on that
            // wait's critical path. g_bp holds the current period's sends by cell; when a send ends with a wait open they
            // move to g_crit. A period ends at a gap > kGapNs between sends or at a replay (live work was idle).
            Cell g_bp[2][6], g_crit[2][6];
            constexpr uint64_t kGapNs = 50000;
            uint64_t g_lastEndNs = 0, g_periods = 0, g_critBanks = 0, g_codeResets = 0;
            void addCell(Cell &a, const Cell &d)
            {
                a.jobs += d.jobs; a.bytes += d.bytes; a.programs += d.programs; a.kicks += d.kicks; a.jobNs += d.jobNs;
                a.execNs += d.execNs; a.gifNs += d.gifNs; a.captureNs += d.captureNs; a.hashBytes += d.hashBytes;
                a.created += d.created; a.codeBytes += d.codeBytes; a.blockedNs += d.blockedNs;
                a.blockedJobs += d.blockedJobs; a.snapNs += d.snapNs;
            }
            uint64_t g_liveKicks = 0;                 // worker: live kicks handed to the GIF (not diverted)
            uint64_t g_lastSnapNs = 0;                // worker: takeSnap(g_pre) of the send being captured (shipping part)
            uint64_t g_liveHashBytes = 0;             // worker: bytes the live kick hash read (captured sends)
            uint32_t g_pos = 0;                       // worker: live sends since the last replay, this one included
            bool g_posReset = false;                  // worker: a replay touched kzvu since the last live send
            std::atomic<uint64_t> g_waitingSince{0};  // game thread: perfNow() at the start of a wait, 0 = none
            std::atomic<uint64_t> g_overlapAcc{0};    // worker: blocked-overlap ns of every live send, summed
            // Game thread, by the state at the wait's entry (under the sync lock): 0 = no replay active, 1 = active.
            uint64_t g_waitN[2] = {}, g_waitNs[2] = {}, g_waitOverlapNs[2] = {}, g_waitCandidate[2] = {};
            // Worker, replay side (replays that touched kzvu: the captured state was loaded or tried).
            uint64_t g_replaysTouched = 0, g_replayKickBytes = 0, g_replayHashBytes = 0, g_replayCreated = 0,
                     g_replayCodeBytes = 0, g_replayPreNs = 0, g_replaySendNs = 0, g_replayExitNs = 0;
        }

        void onXgkick(void *user, const uint8_t *packet, uint32_t bytes, uint32_t startQw)
        {
            if (g_kickDivert != nullptr)
            {
                figreplay::onKick(g_kickDivert, packet, bytes, startQw);
                if (g_replayHashOn) // K2_FIG_SHADOW_HASH_EVERY: only every Nth captured send is hashed (live and replay)
                {
                    g_replayHash = fnv(g_replayHash, reinterpret_cast<const uint8_t *>(&bytes), sizeof bytes);
                    g_replayHash = fnv(g_replayHash, packet, bytes);
                    ++g_replayKickCount;
                    if (wsplit::g_on)
                        wsplit::g_replayHashBytes += bytes + sizeof bytes;
                }
                return;
            }
            if (g_kickHashOn)
            {
                g_kickHash = fnv(g_kickHash, reinterpret_cast<const uint8_t *>(&bytes), sizeof bytes);
                g_kickHash = fnv(g_kickHash, packet, bytes);
                ++g_kickCount;
                if (wsplit::g_on)
                    wsplit::g_liveHashBytes += bytes + sizeof bytes;
            }
            if (wsplit::g_on)
                ++wsplit::g_liveKicks;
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
        uint64_t frame = 0; // K2_TIMELINE: the frame number when the send was queued
        uint64_t pushNs = 0; // K2_FIG_SHADOW_FRAMELOG: perfNow() when the game thread queued it
        uint64_t flipFrame = 0; // K2_FIG_SHADOW_DELAY: flips seen when the send was queued (its frame index)
    };

    std::thread g_worker;
    std::thread::id g_workerId;
    // Queues, mutex, condition variable, the worker's flags and the live-only idle atomic (stage 5: one class, shared
    // with the R0 threaded test work/stage5/r0/test_worker.cpp). Replay disabled = the worker as before stage 5.
    figworker::WorkerSync<StreamJob> g_sync;
    uint32_t g_streamFbrst = 0; // the worker's: FBRST of the send being processed
    std::atomic<uint64_t> g_streamSends{0}, g_streamBytes{0}, g_streamBackpressure{0};
    std::atomic<bool> g_vpuStatDirty{false};
    std::atomic<uint32_t> g_vpuStatResult{0};
    // Wait counters by kind: 0 MSCAL/MSCNT, 1 MPG, 2 FLUSH, 3 DIRECT/PATH2, 4 VIF1 reg read, 5 VIF1 reg write,
    // 6 VU1 memory, 7 PATH3, 8 UNPACK (mode 2). waited = had to block; ns = time blocked.
    std::atomic<uint64_t> g_syncCalls[9] = {};
    std::atomic<uint64_t> g_syncWaited[9] = {};
    std::atomic<uint64_t> g_syncWaitNs{0};
    std::atomic<uint64_t> g_syncWaitMaxNs{0}; // longest single wait since the last vu1SyncWaitMaxTake
    std::atomic<uint64_t> g_syncDuringReplay{0}; // other-kind syncs that blocked and returned while a replay ran
    std::atomic<uint64_t> g_workerPrograms{0};

    void runProgramCore(uint32_t startPcOrContinue, uint32_t top, uint32_t itop, uint32_t fbrst, uint64_t generation);

    // Logical processor the worker ran its last job on, at the start and at the end (PS2X_PERF_LOG only;
    // 2026-12-01: are the game thread and the worker on SMT siblings during the slow frames?).
    std::atomic<uint32_t> g_workerCpuStart{~0u}, g_workerCpuEnd{~0u};

    // ---- K2_FIG_INTERP=replay-shadow (stage 5 R2 preparation; off by default) ----------------------------------------
    // Every K2_FIG_SHADOW_EVERY-th live send (default 8) is captured on the worker: the VU1 state before it (kzvu blob,
    // data and micro memory, the fork's VIF1 registers), its bytes, its FBRST and the hash of the kicks it sent live.
    // When the worker is idle it replays that send from the captured state (figreplay::Engine, kicks diverted, nothing
    // sent anywhere), compares the kicks with the live ones (a t=0 identity per send) and restores the live state; the
    // state hash after the restore must equal the one before the save. K2_FIG_SHADOW_STOP=<percent> injects stops at a
    // random execution unit. Replays are stopped by new sends, kind-6 syncs, runOnWorker and the shutdown (WorkerSync).
    // All of it runs on the worker; the counters are read at shutdown, after the join.
    namespace shadow
    {
        bool g_on = false;      // set before the worker runs its first job
        bool g_off = false;     // worker: turned off after a state-hash mismatch or a refused load
        // K2_FIG_SHADOW_DELAY=1 (R2-2, off by default; forces every send captured): the replay of frame N's single send runs
        // after frame N+1's send exists (the planned one-frame-delay timeline), from N's own snapshot kept in g_cand.
        // Frames with more than one send, a gap, or a refused capture are held and counted (app/fig_frame_group.h).
        bool g_delay = false;
        std::atomic<uint64_t> g_flipIdx{0};   // flips seen by vu1OnVsync (GS/vsync thread writes)
        figgroup::FlipTracker g_flipTracker;  // vsync thread only
        figgroup::FrameGrouper g_grouper;     // worker only
        struct Cand
        {
            figreplay::Snapshot pre;
            fighelper::Buf bytes;
            uint64_t seq = 0; // the helper's send number of this candidate
            uint32_t fbrst = 0;
            uint64_t liveHash = 0, liveKicks = 0;
            bool hashed = false;
            uint64_t frame = 0;
        } g_cand;
        bool g_candReady = false;      // worker: a candidate waits for its (delayed) replay
        bool g_candThisSend = false;   // worker: the send now running published it (endSend notifies the sync class)
        uint32_t g_every = 8, g_stopPercent = 0, g_hashEvery = 1; // K2_FIG_SHADOW_HASH_EVERY: hash every Nth captured send
        uint64_t g_capIndex = 0;
        // K2_FIG_SHADOW_FRAMELOG=<file> (diagnostic, off by default): one record per captured send (worker), one stamp per
        // vsync and a per-1000-vsync wait histogram (game thread); written at shutdown after the join. Joined offline
        // with the [flip] records by work/stage5/framefit.py (frames are found there, not here).
        struct SendRec
        {
            uint64_t pushNs, liveStartNs, liveEndNs, replayStartNs, replayEndNs;
            uint32_t bytes;
            uint64_t seq; // the helper's send number (K2_FIG_HELPER), last field of the R line
            uint8_t status; // 0 = not replayed (overwritten or worker busy), 1 = completed, 2 = stopped, 3 = refused
            // 8 = handed to the second engine (its outcome is in the [engine2] counters, not in this log)
            uint8_t hashed;
        };
        bool g_frameLog = false;
        std::string g_frameLogPath;
        std::vector<SendRec> g_sendRecs;
        SendRec g_cur{}, g_candRec{};
        bool g_curOpen = false; // g_cur is a captured send whose record is not pushed yet
        bool g_candOpen = false; // g_candRec is the candidate's record, not pushed yet (delay mode)
        std::vector<uint64_t> g_vsNs;          // game thread: perfNow() at vsync i (index 1-based)
        struct WaitBlock
        {
            uint64_t calls = 0;
            std::vector<uint32_t> ns; // blocked waits only (ns, clamped to 4 s)
        };
        std::vector<WaitBlock> g_waitBlocks;   // game thread, by (vsync count / 1000)
        void closeCur(uint8_t status)
        {
            if (!g_frameLog || !g_curOpen)
                return;
            g_cur.status = status;
            g_sendRecs.push_back(g_cur);
            g_curOpen = false;
        }
        void closeCand(uint8_t status)
        {
            if (!g_frameLog || !g_candOpen)
                return;
            g_candRec.status = status;
            g_sendRecs.push_back(g_candRec);
            g_candOpen = false;
        }
        bool g_replayOn = true; // K2_FIG_SHADOW_REPLAY=0: capture and hash only, no candidate published, no replay
        figreplay::Engine g_eng;
        figreplay::Snapshot g_pre, g_live, g_check;
        fighelper::Buf g_bytes;     // the capture buffer (shared with the helper, recycled through g_capPool)
        // Worker is the only consumer. Heap-allocated and never deleted: buffers (the worker's candidates, results still in the
        // helper's mailbox) hold deleters that point at the pool, and static destruction order must not free it first.
        fighelper::BufPool *g_capPool = new fighelper::BufPool;
        // K2_FIG_HELPER=1 (R2-3, needs K2_FIG_SHADOW_DELAY=1, off by default): the staged helper thread scans each captured
        // send from the real micro memory it started with, pairs it with the previous one and patches a private copy of the
        // previous send's bytes (app/fig_helper.h). The worker only submits and, at a replay, claims; it never waits.
        fighelper::Helper *g_helper = nullptr; // never deleted (its pools outlive the buffers still referenced at exit)
        uint64_t g_helperSeq = 0, g_capSeq = 0;
        uint64_t g_hClaimed = 0, g_hLate = 0, g_hStale = 0, g_hMarginNsSum = 0, g_hMarginNsMin = ~0ull;
        // K2_FIG_HELPER_REPLAY=1 (R2-4, needs K2_FIG_HELPER=1): on a captured send whose kicks are hashed (every Nth) and
        // whose claimed result has a patch (not a camera cut), the worker replays the PATCHED bytes once more from the same
        // captured state and checks: it completes, makes the same number of kicks and DIRECT blocks with the same sizes as
        // the original replay, and the state restore afterwards is unchanged (the usual state-hash check). The patched
        // picture itself is not looked at here; nothing is sent anywhere.
        bool g_patchReplay = false;
        struct PatchCtl { uint64_t runs = 0, done = 0, stopped = 0, countBad = 0, sizeBad = 0; } g_pCtl; // arm 0: t = 1 control
        uint64_t g_pRuns = 0, g_pDone = 0, g_pStopped = 0, g_pKickCountBad = 0, g_pSizeBad = 0, g_pSkipCut = 0, g_pNs = 0, g_pMaxNs = 0;
        // K2_FIG_NULLSINK=1 (R3 run set, diagnostic): the t = 0.5 patch is the frame's ONLY replay, its kicks go no further
        // than the engine; K2_FIG_NULLSINK_WAIT_MS busy-waits after it (GS cost stand-in, ended by a stop).
        // Record status: 5 = nothing to blend, 6 = helper late or stale, 7 = kick-dump frame (excluded).
        bool g_nullSink = false;
        uint64_t g_nullWaitNs = 0, g_nPatched = 0, g_nNoBlend = 0, g_nMiss = 0;
        std::atomic<uint64_t> g_e2Vsync{0}; // vsyncs, for the [engine2] log lines
        std::string g_dumpPath; // K2_FIG_KICKDUMP=<file>: written at shutdown (game data, local only)
        // K2_FIG_SENDDUMP=<file> (needs delay mode and K2_FIG_SHADOW_HASH_EVERY=1): big candidates (VU1 state before the
        // send, its bytes, the live kick hash) for the offline second-engine test; written at shutdown, local only.
        std::string g_sendDumpPath;
        // K2_FIG_SENDDUMP_TRIGGER=<file>: record only while that file exists, to pick the scene during play.
        std::string g_sendDumpTrigger;
        std::error_code g_sendDumpTriggerError; // a lookup that fails records nothing
        std::vector<uint8_t> g_sendDump;
        uint32_t g_sendDumpCount = 0;
        size_t g_sendDumpMin = 10000000u;
        std::vector<uint8_t> g_dump;
        uint32_t g_dumped = 0;
        uint32_t g_fbrst = 0;
        uint64_t g_liveHash = 0, g_liveKicks = 0;
        bool g_have = false;    // a captured send waits for its replay
        uint64_t g_sendIndex = 0;
        uint64_t g_rng = 0x9E3779B97F4A7C15ull;
        struct Counters
        {
            uint64_t captured = 0, refusedImage = 0, refusedPath3 = 0, refusedRunning = 0, replays = 0, noCandidate = 0,
                     liveRunning = 0, done = 0, stopped = 0, injected = 0, identityOk = 0, identityBad = 0, hashOk = 0,
                     hashBad = 0, loadRefused = 0, replayNs = 0, replayMaxNs = 0, identitySkipped = 0,
                     candPublished = 0, heldMulti = 0, heldGap = 0, heldRefused = 0, candLost = 0;
            // Stop latency split (replays ended by a real stop, not an injected one): ask -> processSend returned, and
            // the exit function (abort + restore incl. JIT re-validation, then the debug hash) for every replay.
            uint64_t retN[3] = {}, retMaxNs[3] = {}; // before / in / after the send
            uint64_t injectDrawn = 0;
            uint64_t noticeN = 0, noticeSumNs = 0, noticeMaxNs = 0, restoreSumNs = 0, restoreMaxNs = 0, hashSumNs = 0,
                     hashMaxNs = 0;
        } g_n;
        // VU cycles the replays ran (kzvu's cycle total is not in the save blob): subtracted from vu1Stats' vu_cycles.
        std::atomic<uint64_t> g_replayCycles{0};
        // Diverted kicks, reported on their own. kzvu's packet count is in the save blob, so the restore already takes
        // them out of `xgkicks` (Fable r5-1).
        std::atomic<uint64_t> g_replayKicksTotal{0};
        uint64_t g_maxUnits = 0; // most execution units any completed replay needed (injected-stop range)

        uint64_t stateHash(const figreplay::Snapshot &s)
        {
            uint64_t h = kFnvBasis;
            h = fnv(h, s.mem.data(), s.mem.size());
            h = fnv(h, s.code.data(), s.code.size());
            h = fnv(h, s.vu1.data(), s.vu1.size());
            const figreplay::Vif &v = s.vif;
            const uint32_t w[] = {v.cycle, v.mode, v.mask, v.row[0], v.row[1], v.row[2], v.row[3], v.col[0], v.col[1],
                                  v.col[2], v.col[3], v.ofst, v.base, v.tops, v.itops, v.dbf ? 1u : 0u, v.pendingImageQwc};
            return fnv(h, reinterpret_cast<const uint8_t *>(w), sizeof w);
        }

        uint64_t nextRandom()
        {
            g_rng ^= g_rng << 13;
            g_rng ^= g_rng >> 7;
            g_rng ^= g_rng << 17;
            return g_rng;
        }

        // One K2_FIG_SENDDUMP record (read by work/stage5/e2/e2test.cpp).
        void recordCandidate()
        {
            auto put = [](const void *p, size_t n)
            {
                const uint8_t *b = static_cast<const uint8_t *>(p);
                g_sendDump.insert(g_sendDump.end(), b, b + n);
            };
            const figreplay::Snapshot &p = g_cand.pre;
            const uint32_t head[5] = {0x32444E53u, static_cast<uint32_t>(g_cand.bytes->size()),
                                      static_cast<uint32_t>(p.vu1.size()), g_cand.fbrst, static_cast<uint32_t>(sizeof p.vif)};
            put(head, sizeof head);
            const uint64_t ids[3] = {g_cand.seq, g_cand.liveHash, g_cand.liveKicks};
            put(ids, sizeof ids);
            put(&p.vif, sizeof p.vif);
            put(p.mem.data(), p.mem.size());
            put(p.code.data(), p.code.size());
            put(p.vu1.data(), p.vu1.size());
            put(g_cand.bytes->data(), g_cand.bytes->size());
            ++g_sendDumpCount;
            if (g_sendDumpCount == 1u || g_sendDumpCount == 60u)
                std::cerr << "[fighelper] send dump: candidate " << g_sendDumpCount << " recorded (send " << g_cand.seq
                          << ", frame " << g_cand.frame << ")" << std::endl;
        }

        // Worker, delay mode: a send of frame `frame` arrives (captured or refused). Decides about the group that just
        // closed; on Publish its single send (still in g_pre / g_bytes / g_live*) becomes the candidate by swapping into
        // g_cand, and a candidate that never got its replay is counted as lost.
        void delayStep(uint64_t frame, bool captured)
        {
            const figgroup::Decision d = g_grouper.onSend(frame, captured);
            switch (d)
            {
            case figgroup::Decision::None:
                return;
            case figgroup::Decision::HeldMulti:
                ++g_n.heldMulti;
                closeCur(4u);
                return;
            case figgroup::Decision::HeldGap:
                ++g_n.heldGap;
                closeCur(4u);
                return;
            case figgroup::Decision::HeldRefused:
                ++g_n.heldRefused;
                closeCur(4u);
                return;
            case figgroup::Decision::Publish:
                break;
            }
            if (!g_have)
            {
                ++g_n.heldRefused; // the closed group's send never finished live (was reachable before the delay-mode g_have fix, 2026-12-06)
                closeCur(4u);
                return;
            }
            if (g_candReady)
            {
                ++g_n.candLost; // the previous candidate was never replayed (the worker was never idle)
                closeCand(0u);
            }
            std::swap(g_cand.pre, g_pre);
            std::swap(g_cand.bytes, g_bytes);
            g_cand.seq = g_capSeq;
            g_cand.fbrst = g_fbrst;
            g_cand.liveHash = g_liveHash;
            g_cand.liveKicks = g_liveKicks;
            g_cand.hashed = g_hashThis;
            g_cand.frame = frame - 1u;
            g_candRec = g_cur;
            g_candOpen = g_curOpen;
            g_curOpen = false;
            g_have = false;
            g_candReady = true;
            ++g_n.candPublished;
            if (!g_sendDumpPath.empty() && g_cand.hashed && g_sendDumpCount < 60u && g_cand.bytes->size() >= g_sendDumpMin &&
                (g_sendDumpTrigger.empty() || std::filesystem::exists(g_sendDumpTrigger, g_sendDumpTriggerError)))
                recordCandidate();
            if (figengine2::active() &&
                figengine2::submit(g_cand.frame, g_cand.seq, g_cand.fbrst, g_cand.pre, g_cand.bytes, g_cand.hashed,
                                   g_cand.liveHash, g_cand.liveKicks))
            {
                // K2_FIG_ENGINE2: the second engine draws this candidate; the worker's own replay does not run.
                g_candReady = false;
                closeCand(8u); // frame log: handed to the second engine
            }
        }

        // A refused send can close a publishable group; its candidate is announced here because endSend will not run.
        void delayStepRefused(uint64_t frame)
        {
            delayStep(frame, false);
            if (g_replayOn && g_candReady)
                g_sync.publishCandidate();
        }

        // Worker, before processVIF1Data of a live send. True = this send is captured (its kicks are being hashed).
        bool beginSend(const StreamJob &job)
        {
            if (!g_on || g_off || (g_sendIndex++ % g_every) != 0u)
                return false;
            ++g_helperSeq; // every send counts, refused ones too: a gap must be visible to the helper
            // Refused captures count against their frame group (a hold) in delay mode.
            PS2Memory &memory = g_runtime->memory();
            // Refused, as the design's snapshot rule says: a pending DIRECT IMAGE remainder or masked PATH3 state (the
            // replay does not model them), or a VU1 program still running.
            if (memory.m_vif1PendingPath2ImageQwc != 0u)
            {
                ++g_n.refusedImage;
                if (g_delay)
                    delayStepRefused(job.flipFrame);
                return false;
            }
            if (memory.m_path3Masked || !memory.m_path3MaskedFifo.empty())
            {
                ++g_n.refusedPath3;
                if (g_delay)
                    delayStepRefused(job.flipFrame);
                return false;
            }
            if (kzvuRunning())
            {
                ++g_n.refusedRunning;
                if (g_delay)
                    delayStepRefused(job.flipFrame);
                return false;
            }
            if (g_delay)
                delayStep(job.flipFrame, true); // before g_hashThis / g_pre change: they still describe the previous send
            closeCur(g_delay ? 4u : 0u); // an earlier captured send that never got its replay (delay mode: held)
            g_hashThis = (g_capIndex++ % g_hashEvery) == 0u;
            if (g_frameLog)
            {
                g_cur = SendRec{};
                g_cur.pushNs = job.pushNs;
                g_cur.liveStartNs = perfNow();
                g_cur.bytes = static_cast<uint32_t>(job.bytes.size());
                g_cur.hashed = g_hashThis ? 1u : 0u;
                g_cur.seq = g_helperSeq;
                g_curOpen = true;
            }
            const uint64_t wsS0 = wsplit::g_on ? perfNow() : 0u;
            g_eng.takeSnap(g_pre);
            const VIFRegisters &r = memory.vif1_regs;
            figreplay::Vif &v = g_pre.vif;
            v.cycle = r.cycle;
            v.mode = r.mode;
            v.mask = r.mask;
            std::memcpy(v.row, r.row, sizeof v.row);
            std::memcpy(v.col, r.col, sizeof v.col);
            v.ofst = r.ofst;
            v.base = r.base;
            v.tops = r.tops;
            v.itops = r.itops;
            v.dbf = (r.stat & (1u << 7)) != 0u;
            v.pendingImageQwc = 0;
            if (wsplit::g_on)
                wsplit::g_lastSnapNs = perfNow() - wsS0; // takeSnap + the VIF register copy (Codex r14-4)
            g_bytes = g_capPool->acquire();
            g_bytes->assign(job.bytes.begin(), job.bytes.end());
            g_capSeq = g_helperSeq;
            if (g_helper)
            {
                fighelper::Job *hj = g_helper->acquireJob();
                hj->seq = g_helperSeq;
                hj->bytes = g_bytes;
                std::memcpy(hj->code.data(), kzvuCodeMem(), hj->code.size()); // micro memory at the start of this send
                hj->submitNs = fighelper::nowNs();
                g_helper->submit(hj);
            }
            g_fbrst = job.fbrst;
            g_have = false; // until the send has run live
            g_kickHash = kFnvBasis;
            g_kickCount = 0;
            g_kickHashOn = g_hashThis;
            return true;
        }

        // Worker, after processVIF1Data of a captured send: the candidate is complete.
        void endSend()
        {
            g_kickHashOn = false;
            g_liveHash = g_kickHash;
            g_liveKicks = g_kickCount;
            g_have = true;
            if (g_frameLog)
                g_cur.liveEndNs = perfNow();
            ++g_n.captured;
            if (g_replayOn && (!g_delay || g_candReady))
                g_sync.publishCandidate();
        }

        // Kick dump (worker; stops ignored, the caller restores the live state): N's own kicks, the t = 0.5 patch, the t = 0
        // patch (partner's pose) and N+1's own kicks. Record: 'KDMP' seq arm nkicks bytes, then nkicks sizes, then bytes.
        void dumpFrame(const fighelper::Buf &mid)
        {
            auto scanOf = [](const std::vector<uint8_t> &b, const figreplay::Snapshot &s)
            {
                figinterp::SendScan sc = figinterp::scanSend(b.data(), b.size(), s.code.data());
                for (auto &p : sc.parts)
                    figinterp::computeWorld(p);
                return sc;
            };
            const figinterp::SendScan b = scanOf(*g_cand.bytes, g_cand.pre), a = scanOf(*g_bytes, g_pre);
            figinterp::PairStats ps;
            const auto pairs = figinterp::pairParts(a.parts, b.parts, 100.0f, 2.0f, ps);
            std::vector<uint8_t> t0 = *g_cand.bytes;
            figinterp::PatchStats pt;
            figinterp::patchSend(t0, b, a, pairs, 0.0f, pt);
            const std::vector<uint8_t> *send[4] = {g_cand.bytes.get(), mid.get(), &t0, g_bytes.get()};
            for (uint32_t arm = 0; arm < 4u; ++arm)
            {
                if (!g_eng.putSnap(arm == 3u ? g_pre : g_cand.pre))
                {
                    ++g_n.loadRefused;
                    g_off = true;
                    return;
                }
                g_eng.clearOutput();
                g_eng.fbrst = arm == 3u ? g_fbrst : g_cand.fbrst;
                g_eng.stopRequest = nullptr;
                g_eng.stopAtUnit = 0;
                g_kickDivert = &g_eng;
                g_eng.processSend(send[arm]->data(), static_cast<uint32_t>(send[arm]->size()));
                g_kickDivert = nullptr;
                auto put = [](uint32_t v) { const uint8_t *p = reinterpret_cast<const uint8_t *>(&v); g_dump.insert(g_dump.end(), p, p + 4); };
                put(0x504D444Bu);
                put(static_cast<uint32_t>(g_cand.seq));
                put(arm);
                put(static_cast<uint32_t>(g_eng.kicks.size()));
                put(static_cast<uint32_t>(g_eng.kickBytes.size()));
                for (const auto &k : g_eng.kicks)
                    put(k.second);
                g_dump.insert(g_dump.end(), g_eng.kickBytes.begin(), g_eng.kickBytes.end());
            }
            ++g_dumped;
        }

        // K2_FIG_PRESENT (experimental): hand the finished in-between's packets to the game thread (fig_present.h).
        void publishMid()
        {
            auto mid = std::make_unique<figpresent::Mid>();
            mid->frame = g_cand.frame;
            mid->bytes.reserve(g_eng.kickBytes.size() + g_eng.directBytes.size());
            mid->packets.reserve(g_eng.order.size());
            for (const auto &e : g_eng.order)
            {
                const bool kick = e.first == 1;
                const auto &where = kick ? g_eng.kicks[e.second] : g_eng.directs[e.second];
                const uint8_t *src = (kick ? g_eng.kickBytes.data() : g_eng.directBytes.data()) + where.first;
                mid->packets.push_back({static_cast<uint8_t>(kick ? 1 : 2), static_cast<uint32_t>(mid->bytes.size()), where.second});
                mid->bytes.insert(mid->bytes.end(), src, src + where.second);
            }
            figpresent::publish(std::move(mid));
        }

        // The replay (worker, REPLAY state, unlocked). Exit function: abort, restore, then WorkerSync acknowledges.
        bool replay(const std::atomic<bool> &stop)
        {
            ++g_n.replays;
            if (!(g_delay ? g_candReady : g_have) || g_off)
            {
                ++g_n.noCandidate;
                return false;
            }
            // Delay mode: g_have describes the NEWER captured send (the next candidate), not the one being replayed.
            if (!g_delay)
                g_have = false;
            g_candReady = false;
            // The candidate: this send's own snapshot, bytes and live kick hash (delay mode: frame N's, kept a frame).
            figreplay::Snapshot &pre = g_delay ? g_cand.pre : g_pre;
            const std::vector<uint8_t> &bytes = *(g_delay ? g_cand.bytes : g_bytes);
            const uint32_t candFbrst = g_delay ? g_cand.fbrst : g_fbrst;
            const uint64_t candHash = g_delay ? g_cand.liveHash : g_liveHash;
            const uint64_t candKicks = g_delay ? g_cand.liveKicks : g_liveKicks;
            g_replayHashOn = g_delay ? g_cand.hashed : g_hashThis;
            SendRec &rr = g_delay ? g_candRec : g_cur;
            const bool rrOpen = g_delay ? g_candOpen : g_curOpen;
            if (kzvuRunning())
            {
                ++g_n.liveRunning; // a live program left running by its budget: never replay over it
                closeCand(3u);     // delay mode: the consumed candidate's record (status refused)
                return false;
            }
            const uint64_t t0 = perfNow();
            std::unique_ptr<fighelper::Result> patchedResult; // R2-4: the claimed result, when it has a patch
            bool hr_claimedNoBlend = false;                   // null sink: claimed, but a cut or nothing written
            bool claimedCut = false;
            if (g_helper && g_delay)
            {
                // R2-3: claim the helper's patched copy for this candidate. None ready = late.
                // K2_FIG_PRESENT: the worker is idle here, so it waits for this pair (at most 12 ms) and gives way as
                // soon as live work asks it to stop.
                std::unique_ptr<fighelper::Result> hr = g_helper->take();
                if (figpresent::on())
                {
                    const uint64_t until = fighelper::nowNs() + 12000000u;
                    while ((!hr || hr->seq < g_cand.seq) && !stop.load(std::memory_order_acquire) && fighelper::nowNs() < until)
                    {
                        std::this_thread::yield();
                        if (auto next = g_helper->take())
                            hr = std::move(next);
                    }
                }
                if (!hr)
                    ++g_hLate;
                else if (hr->seq < g_cand.seq)
                    ++g_hLate; // the helper has not finished this candidate's pair yet (an older result was waiting)
                else if (hr->seq != g_cand.seq || hr->source != g_cand.bytes || !hr->patched || hr->patched == hr->source)
                    ++g_hStale;
                else
                {
                    ++g_hClaimed;
                    const uint64_t readyNs = hr->readyNs;
                    if (g_nullSink)
                    {
                        claimedCut = hr->patch.cut;
                        hr_claimedNoBlend = hr->patch.cut || hr->written == 0u;
                        if (!hr->patch.cut && hr->written != 0u)
                            patchedResult = std::move(hr);
                    }
                    else if (g_patchReplay && g_replayHashOn)
                    {
                        if (hr->patch.cut || hr->written == 0u)
                            ++g_pSkipCut;
                        else
                            patchedResult = std::move(hr);
                    }
                    const uint64_t now = fighelper::nowNs();
                    const uint64_t margin = now > readyNs ? now - readyNs : 0u;
                    g_hMarginNsSum += margin;
                    g_hMarginNsMin = std::min(g_hMarginNsMin, margin);
                }
            }
            const std::vector<uint8_t> *sendBytes = &bytes;
            bool dumpThis = false;
            if (g_nullSink)
            {
                if (!patchedResult)
                {
                    const bool noBlend = hr_claimedNoBlend;
                    ++(noBlend ? g_nNoBlend : g_nMiss);
                    if (figpresent::on())
                        figpresent::note(g_cand.frame, noBlend ? (claimedCut ? 'c' : 'w') : 'h');
                    closeCand(noBlend ? 5u : 6u);
                    return false;
                }
                sendBytes = patchedResult->patched.get();
                g_replayHashOn = false;
                ++g_nPatched;
                dumpThis = !g_dumpPath.empty() && g_dumped < 12u && g_nPatched % 700u == 350u && g_have &&
                           g_capSeq == g_cand.seq + 1u;
            }
            if (g_frameLog && rrOpen)
                rr.replayStartNs = t0;
            const uint64_t cycles0 = kzvuCycles();
            uint64_t wsCode0 = 0;
            uint32_t wsCreated0 = 0;
            if (wsplit::g_on)
            {
                wsplit::g_posReset = true;
                ++wsplit::g_replaysTouched;
                kzvuVu1CodeCounters(&wsCode0, &wsCreated0);
            }
            g_eng.takeSnap(g_live);
            const uint64_t h0 = stateHash(g_live);
            bool stopped = false;
            uint64_t sendStartNs = 0, sendEndNs = 0; // around processSend (0: it did not run)
            if (dumpThis)
                dumpFrame(patchedResult->patched);
            else if (!g_eng.putSnap(pre))
            {
                ++g_n.loadRefused;
                g_off = true;
            }
            else
            {
                g_eng.clearOutput();
                g_eng.fbrst = candFbrst;
                g_eng.stopRequest = &stop;
                g_eng.stopAtUnit = 0;
                const uint64_t units0 = g_eng.unitsRun;
                if (g_stopPercent != 0u && nextRandom() % 100u < g_stopPercent)
                {
                    // Anywhere in a send: drawn over the most units a completed replay needed (Fable r4-4, r5-2).
                    // Counted as injected only when the stop is taken (a draw past a short send's end is not).
                    g_eng.stopAtUnit = units0 + 1u + nextRandom() % (g_maxUnits != 0u ? g_maxUnits : 400u);
                    ++g_n.injectDrawn;
                }
                g_replayHash = kFnvBasis;
                g_replayKickCount = 0;
                sendStartNs = figworker::WorkerSync<StreamJob>::nowNs();
                g_kickDivert = &g_eng;
                bool done = g_eng.processSend(sendBytes->data(), static_cast<uint32_t>(sendBytes->size()));
                g_kickDivert = nullptr;
                if (done && g_nullSink && g_nullWaitNs != 0u)
                {
                    const uint64_t until = perfNow() + g_nullWaitNs;
                    while (done && perfNow() < until)
                        done = !stop.load(std::memory_order_acquire);
                }
                sendEndNs = figworker::WorkerSync<StreamJob>::nowNs();
                if (done && g_nullSink && figpresent::on())
                    publishMid();
                if (!done && figpresent::on())
                    figpresent::note(g_cand.frame, 'x');
                if (!done && stop.load(std::memory_order_acquire))
                {
                    const uint64_t asked = g_sync.stopAskedNs();
                    const uint64_t ns = sendEndNs > asked ? sendEndNs - asked : 0u;
                    ++g_n.noticeN;
                    g_n.noticeSumNs += ns;
                    g_n.noticeMaxNs = std::max(g_n.noticeMaxNs, ns);
                }
                // Injected only when the injector ended it: a real stop seen by then counts as real (Codex r6-1).
                if (!done && g_eng.stopAtUnit != 0u && g_eng.unitsRun >= g_eng.stopAtUnit &&
                    !stop.load(std::memory_order_acquire))
                    ++g_n.injected;
                g_eng.stopRequest = nullptr;
                g_eng.stopAtUnit = 0;
                g_replayKicksTotal.fetch_add(g_eng.kicks.size(), std::memory_order_relaxed);
                if (wsplit::g_on)
                    wsplit::g_replayKickBytes += g_eng.kickBytes.size(); // copied by Engine::kick in this replay
                stopped = !done;
                if (done)
                {
                    ++g_n.done;
                    g_maxUnits = std::max(g_maxUnits, g_eng.unitsRun - units0);
                    // t=0 comparison: O(1), the replay's kicks were hashed as they arrived.
                    if (!g_replayHashOn)
                        ++g_n.identitySkipped; // not a sampled send: no kick hash was made
                    else if (g_replayHash == candHash && g_replayKickCount == candKicks && g_eng.kicks.size() == candKicks)
                        ++g_n.identityOk;
                    else if (++g_n.identityBad <= 5u)
                        std::cerr << "[figshadow] t=0 kick mismatch: replay " << g_eng.kicks.size() << " kicks, live "
                                  << candKicks << std::endl;
                    if (patchedResult && !g_nullSink)
                    {
                        // R2-4: replays of patched bytes from the same captured state. Arm 0 = the patch at t = 1 (control = the frame's own pose: it must
                        // reproduce the original's kicks and DIRECT blocks in count and size, so a plumbing fault shows);
                        // arm 1 = the patch at t = 0.5 (it must complete and restore; its kick count and sizes may legitimately
                        // differ from the original because the blended matrices change clipping and culling: drift is reported).
                        std::vector<uint32_t> kickSizes, directSizes;
                        for (const auto &k : g_eng.kicks)
                            kickSizes.push_back(k.second);
                        for (const auto &d : g_eng.directs)
                            directSizes.push_back(d.second);
                        const bool savedHashOn = g_replayHashOn;
                        g_replayHashOn = false; // the patched kicks are not hashed
                        for (int arm = 0; arm < 2; ++arm)
                        {
                            const fighelper::Buf &buf = arm == 0 ? patchedResult->patched0 : patchedResult->patched;
                            if (!buf || stop.load(std::memory_order_acquire))
                                break; // a stop request: no more arms, go to the restore
                            const uint64_t pt0 = perfNow();
                            uint64_t &runs = arm == 0 ? g_pCtl.runs : g_pRuns;
                            ++runs;
                            if (g_eng.putSnap(pre))
                            {
                                g_eng.clearOutput();
                                g_eng.fbrst = candFbrst;
                                g_eng.stopRequest = &stop;
                                g_eng.stopAtUnit = 0;
                                g_kickDivert = &g_eng;
                                const bool pdone = g_eng.processSend(buf->data(), static_cast<uint32_t>(buf->size()));
                                g_kickDivert = nullptr;
                                g_eng.stopRequest = nullptr;
                                if (!pdone)
                                {
                                    ++(arm == 0 ? g_pCtl.stopped : g_pStopped);
                                    break; // stopped: the other arm would only delay the restore
                                }
                                else
                                {
                                    ++(arm == 0 ? g_pCtl.done : g_pDone);
                                    bool countBad = g_eng.kicks.size() != kickSizes.size() || g_eng.directs.size() != directSizes.size();
                                    bool sizeBad = false;
                                    if (!countBad)
                                    {
                                        for (size_t i = 0; i < kickSizes.size() && !sizeBad; ++i)
                                            sizeBad = g_eng.kicks[i].second != kickSizes[i];
                                        for (size_t i = 0; i < directSizes.size() && !sizeBad; ++i)
                                            sizeBad = g_eng.directs[i].second != directSizes[i];
                                    }
                                    if (countBad)
                                        ++(arm == 0 ? g_pCtl.countBad : g_pKickCountBad);
                                    else if (sizeBad)
                                        ++(arm == 0 ? g_pCtl.sizeBad : g_pSizeBad);
                                }
                            }
                            else
                            {
                                ++g_n.loadRefused;
                                g_off = true;
                                break;
                            }
                            const uint64_t pns = perfNow() - pt0;
                            g_pNs += pns;
                            g_pMaxNs = std::max(g_pMaxNs, pns);
                        }
                        g_replayHashOn = savedHashOn;
                    }
                }
                else
                    ++g_n.stopped;
            }
            // Exit function: abort any program the stop left running and restore the live state; putSnap lets the JIT
            // re-validate when micro memory differed, before the registers go back (design step 5, per-program setup).
            const uint64_t tr0 = perfNow();
            if (!g_eng.putSnap(g_live))
            {
                ++g_n.loadRefused;
                g_off = true;
            }
            const uint64_t tr1 = perfNow();
            g_n.restoreSumNs += tr1 - tr0;
            g_n.restoreMaxNs = std::max(g_n.restoreMaxNs, tr1 - tr0);
            g_eng.takeSnap(g_check);
            if (stateHash(g_check) == h0)
                ++g_n.hashOk;
            else
            {
                ++g_n.hashBad;
                g_off = true; // design: a state-hash mismatch turns the feature off for the session
                std::cerr << "[figshadow] kzvu state hash differs after the restore: replay-shadow off" << std::endl;
            }
            const uint64_t th = perfNow() - tr1;
            g_n.hashSumNs += th;
            g_n.hashMaxNs = std::max(g_n.hashMaxNs, th);
            g_replayCycles.fetch_add(kzvuCycles() - cycles0, std::memory_order_relaxed);
            // Stop latency to this return, by the phase the stop arrived in (Codex r4-2, Fable r4-3, r5-3): before the
            // send (live save, hash, load of the captured state), during it (seen between units or commands), or after
            // it (restore, debug hash). A stop asked after this check and before the worker relocks is acknowledged
            // but in no phase, so the phase counts can sum to less than the acknowledged stops.
            // A replay whose captured state did not load ran no send: in no phase (Codex r6-2).
            if (sendStartNs != 0u && stop.load(std::memory_order_acquire))
            {
                const uint64_t now = figworker::WorkerSync<StreamJob>::nowNs(), asked = g_sync.stopAskedNs();
                const uint64_t rns = now > asked ? now - asked : 0u;
                const int phase = asked < sendStartNs ? 0 : (asked < sendEndNs ? 1 : 2);
                ++g_n.retN[phase];
                g_n.retMaxNs[phase] = std::max(g_n.retMaxNs[phase], rns);
            }
            const uint64_t ns = perfNow() - t0;
            if (wsplit::g_on)
            {
                uint64_t code1 = 0;
                uint32_t created1 = 0;
                kzvuVu1CodeCounters(&code1, &created1);
                wsplit::g_replayCreated += created1 - wsCreated0;
                wsplit::g_replayCodeBytes += code1 - wsCode0;
                // pre = live save, its hash, load of the captured state; send = processSend; exit = the rest.
                const uint64_t tS = sendStartNs != 0u ? sendStartNs : tr0, tE = sendEndNs != 0u ? sendEndNs : tr0;
                const uint64_t tEnd = t0 + ns;
                wsplit::g_replayPreNs += tS > t0 ? tS - t0 : 0u;
                wsplit::g_replaySendNs += tE > tS ? tE - tS : 0u;
                wsplit::g_replayExitNs += tEnd > tE ? tEnd - tE : 0u;
            }
            g_n.replayNs += ns;
            g_n.replayMaxNs = std::max(g_n.replayMaxNs, ns);
            if (g_frameLog && rrOpen)
            {
                rr.replayEndNs = t0 + ns;
                if (g_delay)
                    closeCand(dumpThis ? 7u : sendStartNs == 0u ? 3u : (stopped ? 2u : 1u));
                else
                    closeCur(sendStartNs == 0u ? 3u : (stopped ? 2u : 1u));
            }
            return stopped;
        }
    }

    // One live job (worker, unlocked): the send through the fork's VIF1, with the perf and timeline logging.
    void runStreamJob(StreamJob &job)
    {
        g_streamFbrst = job.fbrst;
        const uint32_t jobBytes = static_cast<uint32_t>(job.bytes.size());
        const uint64_t tlKick0 = g_xgkickNs.load(std::memory_order_relaxed);
        if (tlog::on())
            tlog::add('S', 0, jobBytes, job.frame, 0);
        const uint64_t t0 = g_perfLogFn() ? perfNow() : 0u;
        const uint64_t kick0 = g_perfLogFn() ? g_xgkickNs.load(std::memory_order_relaxed) : 0u;
        if (g_perfLogFn())
        {
            g_jobKickMaxNs = 0;
            timelineAdd('S', t0, 0, 0, 0, 0);
            g_workerCpuStart.store(GetCurrentProcessorNumber(), std::memory_order_relaxed);
        }
        // K2_FIG_INTERP=scan (off by default): stage 4 measurement of the figure parts in this send, with VU1
        // micro memory as it is before the send (app/fig_interp.cpp). Reads only; the picture is unchanged.
        if (figinterp::mode() == 1)
            figinterp::onWorkerSend(job.bytes.data(), job.bytes.size(), kzvuCodeMem());
        // K2_WAIT_SPLIT: the send's position since the last replay and its starting counters.
        uint64_t wsT0 = 0, wsPerf0 = 0, wsKick0 = 0, wsProg0 = 0, wsKicks0 = 0, wsHash0 = 0, wsCode0 = 0, wsCapNs = 0;
        uint32_t wsCreated0 = 0;
        if (wsplit::g_on)
        {
            // A new busy period after a replay or an idle gap: the previous period's unbanked sends were not waited on.
            const uint64_t tStart = perfNow();
            if (wsplit::g_posReset || tStart - wsplit::g_lastEndNs > wsplit::kGapNs)
            {
                for (auto &row : wsplit::g_bp)
                    for (auto &cell : row)
                        cell = wsplit::Cell{};
                ++wsplit::g_periods;
            }
            if (wsplit::g_posReset)
            {
                wsplit::g_pos = 1;
                wsplit::g_posReset = false;
            }
            else if (wsplit::g_pos != 0u)
                ++wsplit::g_pos;
            kzvuVu1CodeCounters(&wsCode0, &wsCreated0);
            wsPerf0 = g_perfNs.load(std::memory_order_relaxed);
            wsKick0 = g_xgkickNs.load(std::memory_order_relaxed);
            wsProg0 = g_workerPrograms.load(std::memory_order_relaxed);
            wsKicks0 = wsplit::g_liveKicks;
            wsHash0 = wsplit::g_liveHashBytes;
            wsT0 = perfNow();
        }
        const bool captured = shadow::g_on && shadow::beginSend(job);
        if (captured && wsplit::g_on)
            wsCapNs = perfNow() - wsT0; // beginSend: snapshot and byte copy (refusal checks of uncaptured sends excluded)
        g_runtime->memory().processVIF1Data(job.bytes.data(), static_cast<uint32_t>(job.bytes.size()));
        if (captured)
        {
            const uint64_t tc = wsplit::g_on ? perfNow() : 0u;
            shadow::endSend();
            if (wsplit::g_on)
                wsCapNs += perfNow() - tc;
        }
        if (wsplit::g_on)
        {
            const uint64_t t1 = perfNow();
            uint64_t code1 = 0;
            uint32_t created1 = 0;
            kzvuVu1CodeCounters(&code1, &created1);
            const uint32_t pos = wsplit::g_pos;
            const int b = pos == 0u ? 0 : (pos <= 3u ? static_cast<int>(pos) : (pos <= 7u ? 4 : 5));
            const int cap = captured ? 1 : 0;
            const uint64_t perf = g_perfNs.load(std::memory_order_relaxed) - wsPerf0;
            const uint64_t gif = g_xgkickNs.load(std::memory_order_relaxed) - wsKick0;
            wsplit::Cell d;
            d.jobs = 1;
            d.bytes = jobBytes;
            d.programs = g_workerPrograms.load(std::memory_order_relaxed) - wsProg0;
            d.kicks = wsplit::g_liveKicks - wsKicks0;
            d.jobNs = t1 - wsT0;
            d.execNs = perf > gif ? perf - gif : 0u; // runProgram time includes the XGKICK hand-offs
            d.gifNs = gif;
            d.captureNs = wsCapNs;
            d.snapNs = captured ? wsplit::g_lastSnapNs : 0u; // part of captureNs (Codex r11-1)
            d.hashBytes = wsplit::g_liveHashBytes - wsHash0;
            if (code1 >= wsCode0 && created1 >= wsCreated0)
            {
                d.created = created1 - wsCreated0;
                d.codeBytes = code1 - wsCode0;
            }
            else
                ++wsplit::g_codeResets; // the JIT cache was reset in this send (Fable r9-6)
            // Blocked overlap: the part of this send during which the game thread was waiting. A wait (kinds other
            // than 6) ends only once the worker is idle, after this point, so a wait still open here covers the send
            // from max(its start, the send's start) to now.
            const uint64_t ws = wsplit::g_waitingSince.load(std::memory_order_acquire);
            const bool waitOpen = ws != 0u && ws < t1;
            if (waitOpen)
            {
                d.blockedNs = t1 - std::max(ws, wsT0);
                d.blockedJobs = 1;
                wsplit::g_overlapAcc.fetch_add(d.blockedNs, std::memory_order_release);
            }
            wsplit::addCell(wsplit::g_cell[cap][b], d);
            wsplit::addCell(wsplit::g_bp[cap][b], d);
            if (waitOpen)
            {
                for (int i = 0; i < 2; ++i)
                    for (int j = 0; j < 6; ++j)
                    {
                        wsplit::addCell(wsplit::g_crit[i][j], wsplit::g_bp[i][j]);
                        wsplit::g_bp[i][j] = wsplit::Cell{};
                    }
                ++wsplit::g_critBanks;
            }
            wsplit::g_lastEndNs = t1;
        }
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
        if (tlog::on())
            tlog::add('F', 0, jobBytes, job.frame, g_xgkickNs.load(std::memory_order_relaxed) - tlKick0);
        ps2xRecycleChainBuffer(std::move(job.bytes));
    }

    void workerMain()
    {
        kzvuBindVu1Thread();
        g_sync.workerLoop([](StreamJob &job)
                          { runStreamJob(job); },
                          [](const std::atomic<bool> &stop)
                          { return shadow::replay(stop); });
    }

    // Runs `call` on the worker and waits for it (init and config: kzvu's VU1 functions belong to the worker).
    void runOnWorker(std::function<void()> call)
    {
        g_sync.runOnWorker(std::move(call));
    }

    void applyVpuStat()
    {
        if (!g_vpuStatDirty.exchange(false, std::memory_order_acq_rel) || g_runtime == nullptr)
            return;
        if (R5900Context *context = g_runtime->eeScheduler().currentContext())
            context->vu0_vpu_stat = (context->vu0_vpu_stat & ~0x0600u) | (g_vpuStatResult.load() & 0x0600u);
    }

    // The fork's ps2xVu1Sync hook (game thread): wait until the worker is idle, then apply its results. With
    // replay-shadow on, a kind-6 sync (EE access to VU1 memory) also stops and waits out a replay (WorkerSync).
    void vu1Sync(int kind)
    {
        if (kind < 0 || kind > 8 || (kind == 8 && vu1ThreadMode() != 2))
            return;
        if (std::this_thread::get_id() == g_workerId)
            return; // a GIF packet the worker itself submitted
        g_syncCalls[kind].fetch_add(1, std::memory_order_relaxed);
        shadow::WaitBlock *frameBlock = nullptr; // K2_FIG_SHADOW_FRAMELOG: this call's 1000-vsync block (game thread)
        if (shadow::g_frameLog)
        {
            const size_t bi = shadow::g_vsNs.size() / 1000u;
            if (bi < shadow::g_waitBlocks.size())
            {
                frameBlock = &shadow::g_waitBlocks[bi];
                ++frameBlock->calls;
            }
        }
        const uint64_t tlT0 = tlog::on() ? tlog::now() : 0u;
        bool tlWaits = !g_sync.fastIdle(kind);
        if (tlWaits)
        {
            // K2_WAIT_SPLIT: read the overlap sum first; waitIdle then marks the wait open, under its mutex, only if it
            // blocks (g_waitingSince, Codex r14-1), so a send ending before that adds nothing to this wait.
            uint64_t wsAcc0 = 0, wsStart = 0;
            if (wsplit::g_on)
            {
                wsAcc0 = wsplit::g_overlapAcc.load(std::memory_order_acquire);
                wsStart = perfNow();
            }
            const auto t0 = std::chrono::steady_clock::now();
            const figworker::WaitResult r = g_sync.waitIdle(kind);
            if (frameBlock != nullptr && r.blocked)
            {
                const uint64_t w = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                             std::chrono::steady_clock::now() - t0)
                                                             .count());
                frameBlock->ns.push_back(static_cast<uint32_t>(std::min<uint64_t>(w, 4000000000ull)));
            }
            if (wsplit::g_on)
            {
                const uint64_t wsEnd = perfNow();
                if (r.blocked)
                {
                    const int e = r.entryReplayActive ? 1 : 0;
                    ++wsplit::g_waitN[e];
                    wsplit::g_waitNs[e] += wsEnd - wsStart;
                    wsplit::g_waitOverlapNs[e] += wsplit::g_overlapAcc.load(std::memory_order_acquire) - wsAcc0;
                    if (r.entryCandidateReady)
                        ++wsplit::g_waitCandidate[e];
                }
            }
            if (r.replayWasActive)
                g_syncDuringReplay.fetch_add(1, std::memory_order_relaxed);
            // Kind 6 with replay on has no fast path: count it as a wait only if it blocked (otherwise as before).
            if (kind == 6 && g_sync.replayEnabled() && !r.blocked)
                tlWaits = false;
            if (tlWaits)
            {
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
                while (perfLog && waited > prev &&
                       !g_syncWaitMaxNs.compare_exchange_weak(prev, waited, std::memory_order_relaxed))
                {
                }
            }
        }
        if (tlog::on())
            tlog::add('W', static_cast<uint32_t>(kind), tlWaits ? 1u : 0u, 0, tlWaits ? tlog::now() - tlT0 : 0u, tlT0);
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
        job.frame = tlog::frame();
        if (shadow::g_frameLog)
            job.pushNs = perfNow();
        if (shadow::g_delay)
            job.flipFrame = shadow::g_flipIdx.load(std::memory_order_acquire);
        if (shadow::g_delay && figpresent::on())
            figpresent::sendQueued(job.flipFrame);
        const bool waited = g_sync.pushJob(std::move(job), [context](const StreamJob &queued, size_t queueSize)
                                           {
            if (tlog::on()) // under the worker mutex: queue order = log order (the timeline mutex is a leaf lock)
                tlog::add('E', 0, static_cast<uint32_t>(queued.bytes.size()), queued.frame, queueSize);
            if (g_perfLogFn()) // E = queued (after any backpressure wait); the timeline mutex is a leaf lock
                timelineAdd('E', perfNow(), 0, static_cast<uint32_t>(queued.bytes.size() / 1024u),
                            context ? getRegU32(context, 31) : 0u, context ? context->pc : 0u);
            if (g_perfLogFn() && queueSize > g_queueMax.load(std::memory_order_relaxed))
                g_queueMax.store(queueSize, std::memory_order_relaxed); // writers hold the worker mutex
                                           });
        if (waited)
            g_streamBackpressure.fetch_add(1, std::memory_order_relaxed);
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
        if (const char *v = std::getenv("K2_WAIT_SPLIT"); v && *v == '1' && initOk && vu1ThreadMode() != 0 &&
                                                           engine == Vu1Engine::MicroVU)
        {
            wsplit::g_on = true;
            g_sync.setWaitStamp(&wsplit::g_waitingSince); // before startWorker below
            std::cout << "[waitsplit] on" << (g_perfLogFn() ? "" : " (PS2X_PERF_LOG off: no exec/GS split)") << std::endl;
        }
        // K2_FIG_INTERP=replay-shadow (stage 5): only with microVU on the worker thread (Fable r5-4); set before the
        // worker starts and never changed afterwards.
        if (figinterp::mode() == 2)
        {
            if (initOk && vu1ThreadMode() != 0 && engine == Vu1Engine::MicroVU)
            {
                shadow::g_on = true;
                shadow::g_eng.mem = kzvuDataMem();
                shadow::g_eng.code = kzvuCodeMem();
                shadow::g_eng.kickTimer = false;
                if (const char *v = std::getenv("K2_FIG_SHADOW_EVERY"); v && std::atoi(v) > 0)
                    shadow::g_every = static_cast<uint32_t>(std::atoi(v));
                if (const char *v = std::getenv("K2_FIG_SHADOW_STOP"); v && std::atoi(v) > 0)
                    shadow::g_stopPercent = static_cast<uint32_t>(std::min(100, std::atoi(v)));
                // Execution unit in VU cycles: the replay checks its stop between units (design step 5, cycle budget).
                // 0 = one unit per program (the engine's default).
                shadow::g_eng.unitCycles = 2048u;
                if (const char *v = std::getenv("K2_FIG_SHADOW_UNIT"); v && *v)
                    shadow::g_eng.unitCycles = std::atoi(v) > 0 ? static_cast<uint32_t>(std::atoi(v)) : (1u << 24);
                if (const char *v = std::getenv("K2_FIG_SHADOW_REPLAY"); v && *v == '0')
                    shadow::g_replayOn = false;
                if (const char *v = std::getenv("K2_FIG_SHADOW_DELAY"); v && *v == '1')
                {
                    shadow::g_delay = true;
                    shadow::g_every = 1u; // every send captured: the candidate is the single send of its frame
                }
                if (const char *v = std::getenv("K2_FIG_HELPER"); v && *v == '1')
                {
                    if (shadow::g_delay)
                    {
                        shadow::g_helper = new fighelper::Helper;
                        if (const char *fl = std::getenv("K2_FIG_SHADOW_FRAMELOG"); fl && *fl) // g_frameLog is set further down
                            shadow::g_helper->enableLog();
                        if (const char *r = std::getenv("K2_FIG_HELPER_REPLAY"); r && *r == '1')
                        {
                            shadow::g_patchReplay = true;
                            shadow::g_helper->setControlT0(true); // before start()
                        }
                        if (const char *n = std::getenv("K2_FIG_NULLSINK"); (n && *n == '1') || figpresent::on())
                        {
                            shadow::g_nullSink = true;
                            if (const char *w = std::getenv("K2_FIG_NULLSINK_WAIT_MS"); w && std::atoi(w) > 0)
                                shadow::g_nullWaitNs = static_cast<uint64_t>(std::atoi(w)) * 1000000ull;
                            if (const char *d = std::getenv("K2_FIG_KICKDUMP"); d && *d)
                                shadow::g_dumpPath = d;
                            if (const char *d = std::getenv("K2_FIG_SENDDUMP"); d && *d)
                            {
                                shadow::g_sendDumpPath = d;
                                shadow::g_sendDump.reserve(60u * 13000000u);
                                if (const char *t = std::getenv("K2_FIG_SENDDUMP_TRIGGER"); t && *t)
                                    shadow::g_sendDumpTrigger = t;
                                if (const char *m = std::getenv("K2_FIG_SENDDUMP_MIN"); m && std::atoll(m) > 0)
                                    shadow::g_sendDumpMin = static_cast<size_t>(std::atoll(m));
                                std::cerr << "[fighelper] send dump armed: up to 60 candidates of " << shadow::g_sendDumpMin
                                          << " bytes or more" << std::endl;
                            }
                            std::cout << "[fighelper] NULL SINK: patched replay is the only replay, wait ms "
                                      << shadow::g_nullWaitNs / 1000000ull << std::endl;
                        }
                        shadow::g_helper->start();
                    }
                    else
                        std::cerr << "[fighelper] K2_FIG_HELPER=1 needs K2_FIG_SHADOW_DELAY=1: off" << std::endl;
                }
                if (const char *v = std::getenv("K2_FIG_SHADOW_HASH_EVERY"); v && std::atoi(v) > 0)
                    shadow::g_hashEvery = static_cast<uint32_t>(std::atoi(v));
                if (const char *v = std::getenv("K2_FIG_SHADOW_FRAMELOG"); v && *v)
                {
                    shadow::g_frameLogPath = v;
                    shadow::g_sendRecs.reserve(100000);
                    shadow::g_vsNs.reserve(60000);
                    shadow::g_waitBlocks.resize(60);
                    shadow::g_frameLog = true; // before the worker starts
                }
                g_sync.setReplayEnabled(true);
                std::cout << "[figshadow] replay-shadow on: every " << shadow::g_every << "th send "
                          << (shadow::g_replayOn ? "replayed" : "captured (K2_FIG_SHADOW_REPLAY=0: no replay)")
                          << ", kick hash every " << shadow::g_hashEvery << "th captured send"
                          << (shadow::g_delay ? ", DELAYED candidate (frame N replayed after N+1's send exists)" : "")
                          << (shadow::g_frameLog ? ", frame log " + shadow::g_frameLogPath : std::string())
                          << ", injected stops " << shadow::g_stopPercent << "%, unit " << shadow::g_eng.unitCycles
                          << " cycles" << std::endl;
                if (const char *e2 = std::getenv("K2_FIG_ENGINE2"); e2 && *e2 == '1')
                {
                    if (shadow::g_delay && shadow::g_helper && figpresent::on())
                    {
                        figengine2::Hooks hooks;
                        hooks.hash = &fnv;
                        hooks.hashBasis = kFnvBasis;
                        hooks.vsync = [] { return shadow::g_e2Vsync.load(); };
                        figengine2::start(shadow::g_helper, hooks);
                    }
                    else
                        figengine2::refuse("K2_FIG_ENGINE2 needs K2_FIG_PRESENT=1, delay mode and the helper");
                }
                if (std::getenv("K2_FIG_SENDDUMP") != nullptr && (shadow::g_sendDumpPath.empty() || shadow::g_hashEvery != 1u))
                    std::cerr << "[fighelper] send dump NOT recording: needs delay mode, the helper, null sink or present, "
                                 "and K2_FIG_SHADOW_HASH_EVERY=1" << std::endl;
            }
            else
                std::cerr << "[figshadow] K2_FIG_INTERP=replay-shadow needs VU1 = microVU on the worker thread "
                             "(PS2X_VU1_THREAD=1): off" << std::endl;
        }
        // K2_FIG_SHADOW_FRAMELOG without replay-shadow: the wait histogram and vsync stamps only (the feature-off baseline
        // for the shadow's wait comparison); no send records. Set before the worker starts.
        if (!shadow::g_frameLog && initOk && vu1ThreadMode() != 0 && engine == Vu1Engine::MicroVU)
            if (const char *v = std::getenv("K2_FIG_SHADOW_FRAMELOG"); v && *v)
            {
                shadow::g_frameLogPath = v;
                shadow::g_vsNs.reserve(60000);
                shadow::g_waitBlocks.resize(60);
                shadow::g_frameLog = true;
                std::cout << "[figshadow] frame log " << v << " (feature off: waits and vsync stamps only)" << std::endl;
            }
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
        // Before the early returns: an asked-for second engine that was not started is always reported.
        if (const char *e2 = std::getenv("K2_FIG_ENGINE2"); e2 && *e2 == '1' && !figengine2::requested())
            figengine2::refuse("K2_FIG_ENGINE2 needs K2_FIG_INTERP=replay-shadow and the VU1 worker thread");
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
        {
            figengine2::stop(); // a refused start still prints its exit line
            return;
        }
        ps2xSetVif1StreamHook(nullptr);
        vu1Sync(0);
        ps2xSetVu1SyncHook(nullptr);
        KzvuVu1CodeStats wsMemo{};
        if (wsplit::g_on)
            runOnWorker([&wsMemo]
                        { kzvuVu1CodeStats(&wsMemo); });
        g_sync.requestShutdown(); // a running replay stops and restores first, then the worker leaves its loop
        g_worker.join();
        figengine2::stop(); // before the helper it reads from; does nothing when never asked for
        if (shadow::g_helper)
            shadow::g_helper->stop(); // after the worker: nothing submits any more
        if (wsplit::g_on)
        {
            // Hash speed on this PC, for live/replay hash time = bytes x ns/byte (no clock read per kick: review r8).
            // Chunks of the run's mean live kick size (captured sends), as onXgkick hashes them: size word + packet.
            // Median and maximum of 9 passes over a 64 MB buffer (larger than the caches); the script uses the median
            // and reports the maximum as the upper estimate (Codex r9-5).
            uint64_t capHash = 0, capKicks = 0;
            for (int b = 0; b < 6; ++b)
            {
                capHash += wsplit::g_cell[1][b].hashBytes;
                capKicks += wsplit::g_cell[1][b].kicks;
            }
            // hash_bytes counts the size word too: the packet part is the mean minus 4 (Codex r10-1).
            // Few hashed sends (large K2_FIG_SHADOW_HASH_EVERY) make the mean under 4: "- 4" wrapped round and the division
            // by hashed (0) below killed the process before the frame log was written (run N0, 2026-12-07).
            const size_t meanBytes = capKicks ? static_cast<size_t>(capHash / capKicks) : 0u;
            const size_t chunk = meanBytes >= 20u ? meanBytes - 4u : 4096u;
            std::vector<uint8_t> buf(64u << 20);
            for (size_t i = 0; i < buf.size(); ++i)
                buf[i] = static_cast<uint8_t>(i * 131u);
            std::vector<uint64_t> passes;
            uint64_t sink = 0;
            for (int i = 0; i < 9; ++i)
            {
                const uint64_t a = perfNow();
                uint64_t h = kFnvBasis;
                for (size_t off = 0; off + chunk <= buf.size(); off += chunk)
                {
                    const uint32_t sz = static_cast<uint32_t>(chunk);
                    h = fnv(h, reinterpret_cast<const uint8_t *>(&sz), sizeof sz);
                    h = fnv(h, buf.data() + off, chunk);
                }
                sink ^= h;
                passes.push_back(perfNow() - a);
            }
            std::sort(passes.begin(), passes.end());
            const uint64_t hashed = (buf.size() / chunk) * (chunk + 4u);
            std::cerr << "[waitsplit] fnv chunk " << chunk << " ps/byte median " << passes[4] * 1000u / hashed << " max "
                      << passes.back() * 1000u / hashed << " (check " << (sink & 0xFu) << ")" << std::endl;
            for (int cap = 0; cap < 2; ++cap)
                for (int b = 0; b < 6; ++b)
                {
                    const wsplit::Cell &c = wsplit::g_cell[cap][b];
                    if (c.jobs == 0u)
                        continue;
                    static const char *kPos[6] = {"none", "1", "2", "3", "4-7", "8+"};
                    std::cerr << "[waitsplit] cell captured " << cap << " pos " << kPos[b] << ": jobs " << c.jobs
                              << " bytes " << c.bytes << " programs " << c.programs << " kicks " << c.kicks << " job_ns "
                              << c.jobNs << " exec_ns " << c.execNs << " gif_ns " << c.gifNs << " capture_ns "
                              << c.captureNs << " hash_bytes " << c.hashBytes << " created " << c.created
                              << " code_bytes " << c.codeBytes << " blocked_ns " << c.blockedNs << " blocked_jobs "
                              << c.blockedJobs << " snap_ns " << c.snapNs << std::endl;
                }
            for (int cap = 0; cap < 2; ++cap)
                for (int b = 0; b < 6; ++b)
                {
                    const wsplit::Cell &c = wsplit::g_crit[cap][b];
                    if (c.jobs == 0u)
                        continue;
                    static const char *kPos[6] = {"none", "1", "2", "3", "4-7", "8+"};
                    std::cerr << "[waitsplit] crit captured " << cap << " pos " << kPos[b] << ": jobs " << c.jobs
                              << " bytes " << c.bytes << " programs " << c.programs << " kicks " << c.kicks << " job_ns "
                              << c.jobNs << " exec_ns " << c.execNs << " gif_ns " << c.gifNs << " capture_ns "
                              << c.captureNs << " hash_bytes " << c.hashBytes << " snap_ns " << c.snapNs << std::endl;
                }
            std::cerr << "[waitsplit] periods " << wsplit::g_periods << " crit_banks " << wsplit::g_critBanks
                      << " code_resets " << wsplit::g_codeResets << std::endl;
            for (int e = 0; e < 2; ++e)
                std::cerr << "[waitsplit] waits entry_replay " << e << ": n " << wsplit::g_waitN[e] << " wait_ns "
                          << wsplit::g_waitNs[e] << " overlap_ns " << wsplit::g_waitOverlapNs[e] << " candidate_ready "
                          << wsplit::g_waitCandidate[e] << std::endl;
            const figworker::SyncStats wsSt = g_sync.stats();
            std::cerr << "[waitsplit] stops acknowledged " << wsSt.stopsAcked << " latency_sum_ns " << wsSt.stopLatencySumNs
                      << std::endl;
            std::cerr << "[waitsplit] replay side: touched " << wsplit::g_replaysTouched << " kick_bytes_copied "
                      << wsplit::g_replayKickBytes << " hash_bytes " << wsplit::g_replayHashBytes << " created "
                      << wsplit::g_replayCreated << " code_bytes " << wsplit::g_replayCodeBytes << " pre_ns "
                      << wsplit::g_replayPreNs << " send_ns " << wsplit::g_replaySendNs << " exit_ns "
                      << wsplit::g_replayExitNs << std::endl;
            std::cerr << "[waitsplit] jit memo: switches " << wsMemo.memoSwitches << " hits " << wsMemo.memoHits
                      << " stale " << wsMemo.memoStale << " new " << wsMemo.memoNew << " restored " << wsMemo.memoRestored
                      << " cycles " << wsMemo.memoCycles << "; programs created " << wsMemo.programsCreated
                      << " cache bytes " << wsMemo.cacheBytes << std::endl;
        }
        std::cerr << "[vu1] worker stream: sends " << g_streamSends.load() << ", MB " << g_streamBytes.load() / 1000000ull
                  << ", backpressure waits " << g_streamBackpressure.load() << std::endl;
        static const char *kKinds[9] = {"shutdown", "mpg", "flush", "direct", "reg_read", "reg_write", "vu1_mem", "path3",
                                        "unpack"};
        std::cerr << "[vu1] worker stats: mode " << vu1ThreadMode() << ", programs " << g_workerPrograms.load()
                  << ", wait time " << g_syncWaitNs.load() / 1000000ull << " ms; waits (blocked/calls):";
        for (int k = 0; k < 9; ++k)
            std::cerr << " " << kKinds[k] << "=" << g_syncWaited[k].load() << "/" << g_syncCalls[k].load();
        std::cerr << std::endl;
        if (shadow::g_frameLog)
        {
            shadow::closeCur(0u);
            shadow::closeCand(0u);
            if (FILE *f = std::fopen(shadow::g_frameLogPath.c_str(), "w"))
            {
                std::fprintf(f, "# K2_FIG_SHADOW_FRAMELOG: V i ns | R push liveStart liveEnd replayStart replayEnd bytes status hashed | B block calls blocked p50 p99 max (ns)\n");
                for (size_t i = 0; i < shadow::g_vsNs.size(); ++i)
                    std::fprintf(f, "V %zu %llu\n", i + 1u, static_cast<unsigned long long>(shadow::g_vsNs[i]));
                for (const shadow::SendRec &r : shadow::g_sendRecs)
                    std::fprintf(f, "R %llu %llu %llu %llu %llu %u %u %u %llu\n", static_cast<unsigned long long>(r.pushNs),
                                 static_cast<unsigned long long>(r.liveStartNs), static_cast<unsigned long long>(r.liveEndNs),
                                 static_cast<unsigned long long>(r.replayStartNs), static_cast<unsigned long long>(r.replayEndNs),
                                 r.bytes, r.status, r.hashed, static_cast<unsigned long long>(r.seq));
                if (shadow::g_helper)
                    for (const fighelper::ResultRec &h : shadow::g_helper->log())
                        std::fprintf(f, "H %llu %llu %llu %.3f %.3f %.3f %u\n", static_cast<unsigned long long>(h.seq),
                                     static_cast<unsigned long long>(h.submitNs), static_cast<unsigned long long>(h.readyNs),
                                     h.scanMs, h.pairMs, h.patchMs, h.cut);
                std::vector<uint32_t> all;
                uint64_t allCalls = 0;
                for (size_t b = 0; b < shadow::g_waitBlocks.size(); ++b)
                {
                    shadow::WaitBlock &wb = shadow::g_waitBlocks[b];
                    if (wb.calls == 0u)
                        continue;
                    all.insert(all.end(), wb.ns.begin(), wb.ns.end());
                    allCalls += wb.calls;
                    std::sort(wb.ns.begin(), wb.ns.end());
                    // Percentiles over all sync calls: calls that did not block count as 0 ns.
                    const uint64_t zeros = wb.calls - std::min<uint64_t>(wb.calls, wb.ns.size());
                    auto pct = [&](double q) -> uint64_t
                    {
                        const uint64_t rank = static_cast<uint64_t>(q * static_cast<double>(wb.calls - 1u));
                        return rank < zeros ? 0u : wb.ns[std::min<size_t>(wb.ns.size() - 1u, rank - zeros)];
                    };
                    std::fprintf(f, "B %zu %llu %zu %llu %llu %llu\n", b, static_cast<unsigned long long>(wb.calls),
                                 wb.ns.size(), static_cast<unsigned long long>(wb.ns.empty() ? 0u : pct(0.5)),
                                 static_cast<unsigned long long>(wb.ns.empty() ? 0u : pct(0.99)),
                                 static_cast<unsigned long long>(wb.ns.empty() ? 0u : wb.ns.back()));
                }
                std::sort(all.begin(), all.end());
                if (allCalls != 0u)
                {
                    const uint64_t zeros = allCalls - std::min<uint64_t>(allCalls, all.size());
                    auto pct = [&](double q) -> uint64_t
                    {
                        const uint64_t rank = static_cast<uint64_t>(q * static_cast<double>(allCalls - 1u));
                        return rank < zeros || all.empty() ? 0u : all[std::min<size_t>(all.size() - 1u, rank - zeros)];
                    };
                    std::fprintf(f, "B all %llu %zu %llu %llu %llu\n", static_cast<unsigned long long>(allCalls), all.size(),
                                 static_cast<unsigned long long>(pct(0.5)), static_cast<unsigned long long>(pct(0.99)),
                                 static_cast<unsigned long long>(all.empty() ? 0u : all.back()));
                    std::cerr << "[figshadow] sync calls " << allCalls << ", blocked " << all.size() << ", wait p50 ns "
                              << pct(0.5) << " p99 ns " << pct(0.99) << " max ns " << (all.empty() ? 0u : all.back())
                              << " (calls that did not block count as 0)" << std::endl;
                }
                std::fclose(f);
            }
            else
                std::cerr << "[figshadow] cannot write the frame log " << shadow::g_frameLogPath << std::endl;
        }
        if (shadow::g_on)
        {
            const figworker::SyncStats st = g_sync.stats();
            const shadow::Counters &n = shadow::g_n;
            std::cerr << "[figshadow] captured " << n.captured << " (refused: image " << n.refusedImage << ", path3 "
                      << n.refusedPath3 << ", running " << n.refusedRunning << "); replays " << st.replays << " (worker "
                      << n.replays << ", no candidate " << n.noCandidate << ", live running " << n.liveRunning << "), done "
                      << n.done << ", stopped " << n.stopped << " (injected " << n.injected << "); t=0 kicks equal "
                      << n.identityOk << ", differ " << n.identityBad << ", not sampled " << n.identitySkipped << " (delay: candidates published " << n.candPublished << ", held multi-send " << n.heldMulti
                      << ", gap " << n.heldGap << ", refused " << n.heldRefused << ", lost " << n.candLost << ")" << "; replay budget stops " << shadow::g_eng.budgetStops << "; state hash after restore equal " << n.hashOk
                      << ", differ " << n.hashBad << "; loads refused " << n.loadRefused << "; JIT re-validations "
                      << shadow::g_eng.codeRevalidations << "; replay ms total " << n.replayNs / 1000000ull << ", max us "
                      << n.replayMaxNs / 1000u << "; stops acknowledged " << st.stopsAcked << ", stop latency max us "
                      << st.stopLatencyMaxNs / 1000u << ", mean us "
                      << (st.stopsAcked ? st.stopLatencySumNs / st.stopsAcked / 1000u : 0u) << " (to the replay's return: mean us "
                      << (st.stopsAcked ? st.returnLatencySumNs / st.stopsAcked / 1000u : 0u) << ", max us "
                      << st.returnLatencyMaxNs / 1000u << "), over 1 ms " << st.stopsOver1ms << "; to the return by phase: before the send n "
                      << n.retN[0] << " max us " << n.retMaxNs[0] / 1000u << ", in it n " << n.retN[1] << " max us "
                      << n.retMaxNs[1] / 1000u << ", after it n " << n.retN[2] << " max us " << n.retMaxNs[2] / 1000u
                      << "; replay kicks " << shadow::g_replayKicksTotal.load() << ", injected stops drawn " << n.injectDrawn
                      << "; other-kind syncs returned during a replay " << g_syncDuringReplay.load()
                      << "; split: stop seen after ask n " << n.noticeN << " mean us "
                      << (n.noticeN ? n.noticeSumNs / n.noticeN / 1000u : 0u) << " max us " << n.noticeMaxNs / 1000u
                      << ", restore mean us " << (st.replays ? n.restoreSumNs / st.replays / 1000u : 0u) << " max us "
                      << n.restoreMaxNs / 1000u << ", hash mean us " << (st.replays ? n.hashSumNs / st.replays / 1000u : 0u)
                      << " max us " << n.hashMaxNs / 1000u << "; units run " << shadow::g_eng.unitsRun
                      << (shadow::g_off ? "; TURNED OFF during the run" : "") << std::endl;
            if (shadow::g_helper)
            {
                const fighelper::Counters c = shadow::g_helper->counters();
                const double pk = c.published ? 1.0 / double(c.published) : 0.0;
                std::cerr << "[fighelper] jobs " << c.jobs << ", displaced " << c.displaced << ", gaps " << c.gaps
                          << ", pairs " << c.pairs << ", published " << c.published << ", dropped unclaimed "
                          << c.resultsDropped << ", cuts " << c.cuts << ", scan truncated " << c.scanTruncated
                          << ", patch copy missed " << c.precopyMissed << "; claimed " << shadow::g_hClaimed << ", late "
                          << shadow::g_hLate << ", stale " << shadow::g_hStale << "; claimed margin ms mean "
                          << (shadow::g_hClaimed ? double(shadow::g_hMarginNsSum) / double(shadow::g_hClaimed) / 1e6 : 0.0)
                          << " min " << (shadow::g_hClaimed ? double(shadow::g_hMarginNsMin) / 1e6 : 0.0)
                          << "; per pair ms (mean/max): scan " << c.scanMsSum / std::max<uint64_t>(1, c.jobs) << "/"
                          << c.scanMsMax << ", pair " << c.pairMsSum * pk << "/" << c.pairMsMax << ", patch "
                          << c.patchMsSum * pk << "/" << c.patchMsMax << ", job-to-result " << c.chainMsSum * pk << "/"
                          << c.chainMsMax << std::endl;
                if (shadow::g_nullSink)
                {
                    std::cerr << "[fighelper] NULL SINK patched replays " << shadow::g_nPatched << ", no blend "
                              << shadow::g_nNoBlend << ", helper late/stale " << shadow::g_nMiss << ", kick-dump frames "
                              << shadow::g_dumped << std::endl;
                    if (!shadow::g_sendDumpPath.empty())
                    {
                        std::cerr << "[fighelper] send dump: " << shadow::g_sendDumpCount << " candidates, "
                                  << shadow::g_sendDump.size() << " bytes" << std::endl;
                        if (FILE *sf = std::fopen(shadow::g_sendDumpPath.c_str(), "wb"))
                        {
                            const bool wrote = std::fwrite(shadow::g_sendDump.data(), 1, shadow::g_sendDump.size(), sf) ==
                                               shadow::g_sendDump.size();
                            if (std::fclose(sf) != 0 || !wrote)
                                std::cerr << "[fighelper] send dump: WRITE FAILED" << std::endl;
                        }
                        else
                            std::cerr << "[fighelper] send dump: could not open the file" << std::endl;
                    }
                    if (!shadow::g_dumpPath.empty())
                        if (FILE *df = std::fopen(shadow::g_dumpPath.c_str(), "wb"))
                        {
                            std::fwrite(shadow::g_dump.data(), 1, shadow::g_dump.size(), df);
                            std::fclose(df);
                        }
                }
                if (shadow::g_patchReplay)
                    std::cerr << "[fighelper] CONTROL t=1 replays " << shadow::g_pCtl.runs << " (done " << shadow::g_pCtl.done
                              << ", stopped " << shadow::g_pCtl.stopped << ", COUNT differs " << shadow::g_pCtl.countBad
                              << ", SIZE differs " << shadow::g_pCtl.sizeBad << "); t=0.5 replays " << shadow::g_pRuns << " (done " << shadow::g_pDone
                              << ", stopped " << shadow::g_pStopped << ", count drift " << shadow::g_pKickCountBad
                              << ", size drift " << shadow::g_pSizeBad << ", skipped: cut/no write " << shadow::g_pSkipCut
                              << "); extra replay ms total " << shadow::g_pNs / 1000000ull << ", max us "
                              << shadow::g_pMaxNs / 1000u << std::endl;
            }
        }
    }

    bool vu1LiveIdle()
    {
        return g_sync.fastIdle(0);
    }

    void vu1OnVsync(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2)
    {
        shadow::g_e2Vsync.fetch_add(1u, std::memory_order_relaxed);
        g_sync.onVsync(); // no-op unless replay-shadow is on
        if (shadow::g_delay && shadow::g_flipTracker.onVsync(pmode, dispfb1, dispfb2))
            shadow::g_flipIdx.store(shadow::g_flipTracker.flips(), std::memory_order_release);
        if (shadow::g_frameLog && shadow::g_vsNs.size() < shadow::g_vsNs.capacity())
            shadow::g_vsNs.push_back(perfNow());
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
        o << "[vu1] programs=" << g_programs.load() << " vu_cycles=" << kzvuCycles() - shadow::g_replayCycles.load(std::memory_order_relaxed)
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
