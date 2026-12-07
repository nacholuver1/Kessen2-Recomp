// Interpolated 60 fps pictures, stage 5: the VU1 worker's synchronisation as one class (queues, mutex, condition
// variable, the flags of fig_worker.h, the live-only idle atomic and the replay's stop atomic). app/vu1_microvu.cpp runs
// its worker loop and wait sites through it, and the R0 threaded test (work/stage5/r0/test_worker.cpp) drives the same
// class with a fake kzvu (Codex r5: test the real code, not a model). Design: docs/interpolation-progress.md, "Stage 5
// runtime design", step 5 (v5 wait-site table). App-side header, not a runtime ABI header.
//
// With replay disabled (the default) the behaviour equals the worker before stage 5: no candidate is ever published,
// workerWakes/workerNext reduce to "calls, jobs, stop", every sync kind (6 included) has the lock-free fast path, and
// every wait uses the live predicate (calls and jobs empty, not busy).
#pragma once

#include "fig_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

// Test-only mutants (work/stage5/r0/test_worker.cpp builds each and expects failures): 1 kind 6 waits for live work
// only, 2 the guest's VU1 pointer is not recorded, 3 the replay's stop is acknowledged before the restore, 4 a waiting
// kind-6 sync does not block a replay from starting (fig_worker.h replayMayStart). 0 in the exe.
#ifndef K2_FIGWORKER_MUT
#define K2_FIGWORKER_MUT 0
#endif

namespace kessen2::figworker
{
    struct SyncStats
    {
        uint64_t replays = 0, replaysStopped = 0, stopsAcked = 0, stopLatencyMaxNs = 0, stopLatencySumNs = 0;
        uint64_t replaysWithEeWaiter = 0; // replays started while a kind-6 sync waited (must stay 0)
        uint64_t returnLatencyMaxNs = 0, returnLatencySumNs = 0; // of the acknowledged stops: ask -> runReplay returned
        uint64_t stopsOver1ms = 0;                                 // acknowledged more than 1 ms after the ask
    };

    struct WaitResult
    {
        bool blocked = false;         // the predicate was false when the wait began
        bool replayWasActive = false; // a replay ran when the wait returned (kinds other than 6 only)
        // State at the wait's entry, under the mutex after refresh() (K2_WAIT_SPLIT; Codex review r8-4).
        bool entryReplayActive = false, entryCandidateReady = false;
    };

    template <class Job>
    class WorkerSync
    {
    public:
        using Clock = std::chrono::steady_clock;
        static constexpr size_t kQueueFull = 256u, kQueueResume = 64u;

        // Before the worker starts; never changed while it runs.
        void setReplayEnabled(bool on) { replayOn_ = on; }
        bool replayEnabled() const { return replayOn_; }

        // ---- worker thread -------------------------------------------------------------------------------------------
        // runJob(Job &) runs a live job, unlocked. runReplay(const std::atomic<bool> &stop) runs one replay, unlocked; it
        // checks `stop` between bounded units, must have restored the live VU1 state before it returns, and returns true
        // when it ended because of a stop. The stop is acknowledged (exitReplay, notify) only after it returned.
        template <class RunJob, class RunReplay>
        void workerLoop(RunJob &&runJob, RunReplay &&runReplay)
        {
            std::unique_lock<std::mutex> lock(m_);
            for (;;)
            {
                cv_.wait(lock, [this]
                         { refresh(); return workerWakes(f_); });
                switch (workerNext(f_))
                {
                case Next::Call:
                {
                    std::function<void()> call = std::move(calls_.front());
                    calls_.pop_front();
                    f_.busy = true;
                    lock.unlock();
                    call();
                    lock.lock();
                    f_.busy = false;
                    cv_.notify_all();
                    break;
                }
                case Next::Job:
                {
                    Job job = std::move(jobs_.front());
                    jobs_.pop_front();
                    f_.busy = true;
                    lock.unlock();
                    runJob(job);
                    lock.lock();
                    f_.busy = false;
                    if (calls_.empty() && jobs_.empty())
                        idle_.store(true, std::memory_order_release);
                    cv_.notify_all();
                    break;
                }
                case Next::Exit:
                    return;
                case Next::Replay:
                {
                    if (f_.eeWaiters != 0)
                        ++stats_.replaysWithEeWaiter;
                    enterReplay(f_);
                    stop_.store(false, std::memory_order_relaxed);
                    ++stats_.replays;
#if K2_FIGWORKER_MUT == 3
                    exitReplay(f_); // mutant: acknowledged before the replay ran and restored
                    cv_.notify_all();
#endif
                    lock.unlock();
                    const bool stopped = runReplay(static_cast<const std::atomic<bool> &>(stop_));
                    const uint64_t returnedNs = nowNs();
                    lock.lock();
                    if (stopped)
                        ++stats_.replaysStopped;
                    const bool wasAsked = stop_.load(std::memory_order_relaxed);
                    stop_.store(false, std::memory_order_relaxed);
                    refresh();
                    if (exitReplay(f_))
                        idle_.store(true, std::memory_order_release); // live-only: no live work queued (not busy here)
                    cv_.notify_all();
                    // The acknowledgement is the state change and the wake-up above (Codex r4-1); waiters run once
                    // the mutex is released right after.
                    if (wasAsked)
                    {
                        const uint64_t now = nowNs(), asked = stopAskedNs_.load(std::memory_order_relaxed);
                        const uint64_t ns = now > asked ? now - asked : 0u;
                        const uint64_t rns = returnedNs > asked ? returnedNs - asked : 0u;
                        stats_.returnLatencySumNs += rns;
                        stats_.returnLatencyMaxNs = std::max(stats_.returnLatencyMaxNs, rns);
                        ++stats_.stopsAcked;
                        stats_.stopsOver1ms += ns > 1000000u ? 1u : 0u;
                        stats_.stopLatencySumNs += ns;
                        stats_.stopLatencyMaxNs = std::max(stats_.stopLatencyMaxNs, ns);
                    }
                    break;
                }
                case Next::Sleep:
                    break;
                }
            }
        }

        // ---- game thread -----------------------------------------------------------------------------------------------
        // streamHook: queue a send (bounded: at kQueueFull it waits until the worker is down to kQueueResume, counted by
        // the return value). onQueued(const Job &, size_t queueSize) runs under the mutex right after the push, so queue
        // order equals its log order. Then: the guest's VU1 pointer is dropped and a running replay is asked to stop.
        template <class OnQueued>
        bool pushJob(Job &&job, OnQueued &&onQueued)
        {
            bool waited = false;
            {
                std::unique_lock<std::mutex> lock(m_);
                if (jobs_.size() >= kQueueFull)
                {
                    waited = true;
                    cv_.wait(lock, [this]
                             { return jobs_.size() < kQueueResume; });
                }
                jobs_.push_back(std::move(job));
                onQueued(jobs_.back(), jobs_.size());
                idle_.store(false, std::memory_order_release);
                eeOwnedIdle_.store(false, std::memory_order_release);
                refresh();
                dropEeOwnership(f_); // notified below in any case
                askStopLocked();
            }
            cv_.notify_all();
            return waited;
        }

        // The lock-free fast path of vu1Sync: true = no wait needed. Kind 6 with replay enabled takes it only while the
        // guest already owns VU1 memory from an earlier kind-6 sync and nothing was queued since (no replay can start
        // then, and no live work runs); otherwise it must see a replay the worker started by itself (Fable r5-2).
        bool fastIdle(int kind) const
        {
            if (kind == 6 && replayOn_)
                return eeOwnedIdle_.load(std::memory_order_acquire);
            return idle_.load(std::memory_order_acquire);
        }

        // vu1Sync's wait. Kind 6 with replay enabled: stop a running replay, wait for live idle and no replay, then the
        // guest owns VU1 memory until the next pushJob/onVsync. Other kinds (and kind 6 with replay disabled): live work
        // only; a replay neither stops nor delays them (Fable r5-1).
        WaitResult waitIdle(int kind)
        {
            std::unique_lock<std::mutex> lock(m_);
            const bool full = kind == 6 && replayOn_;
            if (full)
            {
                ++f_.eeWaiters; // no replay may start while this waits (a stop asked once could miss it otherwise)
                if (askStopLocked())
                    cv_.notify_all();
            }
#if K2_FIGWORKER_MUT == 1
            const bool fullPred = false; // mutant: kind 6 waits for live work only
#else
            const bool fullPred = full;
#endif
            refresh();
            WaitResult r;
            r.entryReplayActive = f_.replayActive;
            r.entryCandidateReady = f_.candidateReady;
            r.blocked = !(fullPred ? fullIdle(f_) : liveIdle(f_));
            // K2_WAIT_SPLIT: the wait is open for the worker's critical-path banking only once it is known to block,
            // stamped under the mutex (Codex r14-1); cleared, still under it, once the wait ends.
            if (r.blocked && waitStamp_ != nullptr)
                waitStamp_->store(nowNs(), std::memory_order_release);
            cv_.wait(lock, [this, fullPred]
                     { refresh(); return fullPred ? fullIdle(f_) : liveIdle(f_); });
            if (r.blocked && waitStamp_ != nullptr)
                waitStamp_->store(0, std::memory_order_release);
            idle_.store(true, std::memory_order_release);
            if (full)
                --f_.eeWaiters;
#if K2_FIGWORKER_MUT != 2
            if (full)
            {
                takeEeOwnership(f_);
                eeOwnedIdle_.store(true, std::memory_order_release);
            }
#endif
            r.replayWasActive = !full && f_.replayActive;
            return r;
        }

        // Runs `call` on the worker and waits until it ran and no live work is left (the R0 deviation: not for
        // !replayActive; calls are taken only outside REPLAY and the caller touches no kzvu state afterwards).
        void runOnWorker(std::function<void()> call)
        {
            std::unique_lock<std::mutex> lock(m_);
            askStopLocked();
            idle_.store(false, std::memory_order_release);
            eeOwnedIdle_.store(false, std::memory_order_release); // the call runs on kzvu: kind 6 must wait for it
            calls_.push_back(std::move(call));
            cv_.notify_all();
            cv_.wait(lock, [this]
                     { refresh(); return liveIdle(f_); });
            idle_.store(true, std::memory_order_release);
        }

        // Game thread, every vsync: the guest's VU1 pointer is dropped; wakes the worker if a candidate was waiting.
        void onVsync()
        {
            if (!replayOn_)
                return;
            std::lock_guard<std::mutex> lock(m_);
            eeOwnedIdle_.store(false, std::memory_order_release);
            if (dropEeOwnership(f_))
                cv_.notify_all();
        }

        // Shutdown: stop a running replay and let the worker leave its loop (after the replay's restore; Codex r5).
        void requestShutdown()
        {
            {
                std::lock_guard<std::mutex> lock(m_);
                requestShutdownLocked();
            }
            cv_.notify_all();
        }

        // ---- helper / candidate ----------------------------------------------------------------------------------------
        // A candidate is ready (snapshot, sends, record). Ignored with replay disabled.
        void publishCandidate()
        {
            if (!replayOn_)
                return;
            {
                std::lock_guard<std::mutex> lock(m_);
                f_.candidateReady = true;
            }
            cv_.notify_all();
        }

        // ---- tests and diagnostics -------------------------------------------------------------------------------------
        // K2_WAIT_SPLIT: where waitIdle stamps the start of a blocked wait (set before the worker starts).
        void setWaitStamp(std::atomic<uint64_t> *stamp) { waitStamp_ = stamp; }
        // fn(Flags &) under the mutex, with the queue counts current. The caller notifies if it changed anything.
        template <class F>
        auto withLock(F &&fn)
        {
            std::lock_guard<std::mutex> lock(m_);
            refresh();
            return fn(f_);
        }
        // Inside withLock: what requestShutdown does under the mutex (the caller notifies all afterwards).
        void requestShutdownLocked()
        {
            f_.workerStop = true;
            askStopLocked();
        }
        void notifyAll() { cv_.notify_all(); }
        // Worker, during a replay after it saw `stop`: when the stop was asked (steady_clock ns), for latency splits.
        uint64_t stopAskedNs() const { return stopAskedNs_.load(std::memory_order_acquire); }
        static uint64_t nowNs()
        {
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
        }
        SyncStats stats()
        {
            std::lock_guard<std::mutex> lock(m_);
            return stats_;
        }

    private:
        void refresh()
        {
            f_.calls = calls_.size();
            f_.jobs = jobs_.size();
        }
        // True when this call newly asked a running replay to stop.
        bool askStopLocked()
        {
            requestStop(f_);
            if (f_.replayStop && !stop_.load(std::memory_order_relaxed))
            {
                stopAskedNs_.store(nowNs(), std::memory_order_relaxed);
                stop_.store(true, std::memory_order_release);
                return true;
            }
            return false;
        }

        std::mutex m_;
        std::atomic<uint64_t> *waitStamp_ = nullptr; // K2_WAIT_SPLIT only
        std::condition_variable cv_;
        std::deque<std::function<void()>> calls_;
        std::deque<Job> jobs_;
        Flags f_;
        std::atomic<bool> idle_{true};  // live-only idle (the fast path): false for queued live jobs and calls only
        std::atomic<bool> stop_{false}; // the running replay's stop request (mirrors f_.replayStop)
        // Replay enabled: the guest owns VU1 memory from a kind-6 sync, set when that sync returned (live idle, no
        // replay); cleared by pushJob, runOnWorker and onVsync. While set no replay can start and no live work runs.
        std::atomic<bool> eeOwnedIdle_{false};
        std::atomic<uint64_t> stopAskedNs_{0}; // written before stop_ (release), read after it (acquire)
        SyncStats stats_;
        bool replayOn_ = false;
    };
}
