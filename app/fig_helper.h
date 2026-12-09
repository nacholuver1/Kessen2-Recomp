// Interpolated 60 fps pictures, stage 5 R2-3: the staged helper thread (design: docs/r2-3-precompute-proposal.md,
// "Implementation decision"). App-side header (not a runtime ABI header); plain C++ so the offline test links it too.
//
// The VU1 worker submits every captured send with the 16 KB micro memory it had when the send started. The helper scans
// it, pairs it with the previous send when the two are consecutive, and patches a private pre-made copy of the previous
// send's bytes (stage-4 functions of fig_interp.h, unchanged). The worker never waits for the helper: all hand-overs are
// one-element atomic mailboxes (exchange), and a missing or stale result is counted and skipped.
#pragma once

#include "fig_interp.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace kessen2::fighelper
{
    using Bytes = std::vector<uint8_t>;
    uint64_t nowNs(); // steady clock, ns (Job.submitNs, Result.readyNs)
    // This thread's CPU time in ns (QueryThreadCycleTime at the frequency measured by a 20 ms spin on the first call), 0 off Windows.
    // Diagnostic for K2_FIG_E2_TIMING only: wall minus this = time the thread was not running.
    uint64_t threadCpuNs();
    // K2_FIG_E2_TIMING probes (diagnostic): which logical CPU a thread runs on, how busy each CPU was between two samples
    // (NtQuerySystemInformation class 8), the SMT sibling of a CPU, and a fixed L1-resident spin kernel timed in ns
    // (slows with an SMT sibling or lower clock, not with memory traffic).
    struct CpuLoad { uint64_t idle[64] = {}, total[64] = {}; uint32_t n = 0; };
    int currentCpu();
    bool sampleCpuLoad(CpuLoad &out);
    int siblingOf(int cpu); // -1 when none or unknown
    double cpuBusy(const CpuLoad &a, const CpuLoad &b, int cpu); // 0..1, -1 unknown
    uint32_t l1KernelNs();
    double threadCycleRate(); // cycles per ns measured by that spin (logged once)
    using Buf = std::shared_ptr<Bytes>;

    // A return stack for recycled buffers: any thread pushes (Treiber push), one consumer takes the whole list.
    // Buffers keep their capacity, so a captured send is a memcpy and not an allocation.
    // A pool must outlive every buffer it handed out (their deleters point back at it): allocate it with new and never
    // delete it, or release all buffers first.
    class BufPool
    {
    public:
        ~BufPool();
        // A buffer whose last reference returns it here. Consumer (one thread) only.
        Buf acquire();
        uint64_t created() const { return created_.load(std::memory_order_relaxed); }

    private:
        struct Node
        {
            Bytes data;
            Node *next = nullptr;
        };
        void giveBack(Node *n);
        std::atomic<Node *> returned_{nullptr};
        std::vector<Node *> local_; // consumer's own free list
        std::atomic<uint64_t> created_{0};
    };

    struct Job
    {
        uint64_t seq = 0;        // consecutive over every send the worker saw (refused ones count), so a gap is visible
        Buf bytes;               // the capture buffer of this send (immutable while shared)
        std::array<uint8_t, 0x4000> code; // VU1 micro memory at the start of the send (uninitialised: the worker copies over it)
        Job *nextFree = nullptr;          // Helper's job pool link
        uint64_t submitNs = 0;   // perf clock when submitted
    };

    struct Result
    {
        uint64_t seq = 0;        // seq of N (the send that gets replayed); the partner is N+1
        Buf source;              // the capture buffer the patch copy was made from (N's)
        Buf patched;             // N's bytes with the t = 0.5 matrices and camera written
        Buf patched0;            // control arm (setControlT0): the same patch at t = 1 = N own pose (blendMatrix(a = partner, b = N, t): t = 0 is the partner), which must reproduce N packets
        figinterp::PairStats pairs;
        figinterp::PatchStats patch;
        size_t written = 0;
        uint64_t submitNs = 0;   // submit time of the partner job (N+1): the window starts here
        uint64_t readyNs = 0;    // when the result was published
        int cpuA = -1, cpuB = -1, sibCpu = -1; float sibBusy = -1, selfBusy = -1; uint32_t kernNs = 0; // probes (see CpuLoad)
        uint64_t startNs = 0, cpuNs = 0; // K2_FIG_E2_TIMING: when the helper began this pair, and its thread CPU time for it
        double scanMs = 0, pairMs = 0, patchMs = 0; // stage times for this pair
    };

    // K2_FIG_SHADOW_FRAMELOG: one record per published result (helper thread, read after stop()).
    struct ResultRec
    {
        uint64_t seq = 0, submitNs = 0, readyNs = 0; // seq of N; submit time of N+1; publish time (steady clock, same as perfNow)
        float scanMs = 0, pairMs = 0, patchMs = 0;
        uint8_t cut = 0;
    };

    struct Counters
    {
        uint64_t jobs = 0, displaced = 0, gaps = 0, pairs = 0, published = 0, resultsDropped = 0, scanTruncated = 0,
                 cuts = 0, precopyMissed = 0;
        double scanMsSum = 0, scanMsMax = 0, pairMsSum = 0, pairMsMax = 0, patchMsSum = 0, patchMsMax = 0,
               chainMsSum = 0, chainMsMax = 0; // chain = job submitted -> result published
    };

    class Helper
    {
    public:
        Helper();
        ~Helper();
        void enableLog() { logOn_ = true; log_.reserve(40000); } // before start()
        const std::vector<ResultRec> &log() const { return log_; } // after stop()
        void setControlT0(bool on) { controlT0_ = on; } // before start(): also patch a second copy at t = 1 (the control)
        void start();              // spawns the thread
        void stop();               // joins; drops what is queued
        // Worker side (never blocks): a recycled Job (the worker is the only caller), and the hand-over. submit() takes the
        // job; a job the mailbox displaces is counted and recycled.
        Job *acquireJob();
        void submit(Job *job);
        // Worker side: take the newest result. Null when none is waiting. The caller owns it. A result for another candidate
        // is discarded by the caller (counted stale); that is intended: only the newest pair is of any use.
        std::unique_ptr<Result> take();
        Counters counters() const;                        // read after stop()
        // Test hook: block until the queue is empty and the helper idle (never used by the runtime).
        void drainForTest();

    private:
        void run();
        void process(Job *job);
        std::thread th_;
        std::atomic<Job *> in_{nullptr};
        std::atomic<Result *> out_{nullptr};
        std::atomic<uint32_t> wake_{0};
        std::atomic<bool> stop_{false};
        std::atomic<uint64_t> busy_{0}; // jobs submitted but not finished (test hook)
        BufPool patch_;
        void releaseJob(Job *j); // any thread: push on the return stack
        std::atomic<Job *> jobsReturned_{nullptr};
        std::vector<Job *> jobsLocal_; // acquireJob's list (worker only)
        // Helper-thread state: the previous send's scan and its patch copy, made while idle.
        figinterp::SendScan prevScan_, spareScan_; // spare: storage recycled into the next scan
        Buf prevBytes_, prevCopy_, prevCopy0_;
        bool controlT0_ = false, logOn_ = false;
        const bool timingOn_ = [] { const char *e = std::getenv("K2_FIG_E2_TIMING"); return e && std::strtoull(e, nullptr, 10) != 0u; }(); // thread CPU times in each Result
        std::vector<ResultRec> log_;
        uint64_t prevSeq_ = 0;
        bool havePrev_ = false;
        Counters n_;
        std::atomic<uint64_t> displaced_{0};
    };
}
