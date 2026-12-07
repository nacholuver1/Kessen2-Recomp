// Interpolated 60 fps pictures, stage 5: the VU1 worker's IDLE/LIVE/REPLAY state machine (design step 5, v5 wait-site
// table in docs/interpolation-progress.md, "Stage 5 runtime design"). Pure functions over the flags the worker keeps
// under g_workerMutex, so app/vu1_microvu.cpp and the R0 threaded test (work/stage5/r0/test_worker.cpp) use the same
// predicates. App-side header, not a runtime ABI header. Not wired into the exe yet (R0 is offline only).
#pragma once

#include <cstddef>

namespace kessen2::figworker
{
    // Read and written under g_workerMutex only.
    struct Flags
    {
        size_t calls = 0, jobs = 0;   // queued worker calls, queued stream jobs (live)
        bool busy = false;            // running a live job or a call (not a replay)
        bool workerStop = false;      // shutdown asked
        bool candidateReady = false;  // the helper published an in-between candidate (snapshot, patched sends, record)
        bool replayActive = false;    // REPLAY: the worker owns kzvu for a replay
        bool replayStop = false;      // a stopping path asked the replay to end (set only while replayActive)
        bool eeOwnsVu1 = false;       // a kind-6 sync handed the guest a VU1 memory pointer; cleared at streamHook/onVsync
        size_t eeWaiters = 0;         // kind-6 syncs waiting (no replay may start meanwhile: Fable integration review 1)
    };

    enum class Next
    {
        Call,   // run the front worker call (LIVE)
        Job,    // run the front stream job (LIVE)
        Exit,   // leave the worker loop (shutdown; never while a replay is active: its exit function ran first)
        Replay, // enter REPLAY with the published candidate
        Sleep,  // wait on the condition variable
    };

    // No kind-6 sync is waiting (Fable integration review 1). Test mutant 4 (fig_worker_sync.h) ignores the waiters.
    inline bool noEeWaiter(const Flags &f)
    {
#if defined(K2_FIGWORKER_MUT) && K2_FIGWORKER_MUT == 4
        (void)f;
        return true;
#else
        return f.eeWaiters == 0;
#endif
    }

    // workerMain's wait predicate: calls, jobs or stop as today, or a candidate it may start (Fable r2-8, r5-3).
    inline bool workerWakes(const Flags &f)
    {
        return f.calls != 0 || f.jobs != 0 || f.workerStop || (f.candidateReady && !f.eeOwnsVu1 && noEeWaiter(f));
    }

    // A replay may start: a candidate, the guest neither owns VU1 memory nor waits for it, the worker not busy.
    inline bool replayMayStart(const Flags &f)
    {
        return f.candidateReady && !f.eeOwnsVu1 && noEeWaiter(f) && !f.busy;
    }

    // What the worker does next. Priority: calls, jobs, stop, replay (a replay never starts while a queue is non-empty
    // or a stop is asked: Codex r5, shutdown during REPLAY leaves the loop without starting another).
    inline Next workerNext(const Flags &f)
    {
        if (f.replayActive)
            return Next::Sleep; // only the worker runs a replay, and it is in it: callers never see this
        if (f.calls != 0)
            return Next::Call;
        if (f.jobs != 0)
            return Next::Job;
        if (f.workerStop)
            return Next::Exit;
        if (replayMayStart(f))
            return Next::Replay;
        return Next::Sleep;
    }

    // Kinds other than 6 (and the live-only fast path flag): live work only; a replay neither stops nor delays them.
    inline bool liveIdle(const Flags &f)
    {
        return f.calls == 0 && f.jobs == 0 && !f.busy;
    }

    // Kind 6 and runOnWorker: live idle and no replay.
    inline bool fullIdle(const Flags &f)
    {
        return liveIdle(f) && !f.replayActive;
    }

    // Each stopping path (streamHook after queueing, kind-6 sync, runOnWorker, shutdown) calls this under the mutex,
    // then notifies all.
    inline void requestStop(Flags &f)
    {
        if (f.replayActive)
            f.replayStop = true;
    }

    // Entering REPLAY (worker, under the mutex, after workerNext returned Replay): takes the candidate.
    inline void enterReplay(Flags &f)
    {
        f.replayActive = true;
        f.replayStop = false;
        f.candidateReady = false;
    }

    // The one exit from REPLAY (stop, done, error), under the mutex after the kzvu state was restored: the stop is
    // acknowledged only now (Codex 4, r2-2). Returns true when the worker is idle (set g_workerIdle), and the caller
    // notifies all.
    inline bool exitReplay(Flags &f)
    {
        f.replayActive = false;
        f.replayStop = false;
        return f.calls == 0 && f.jobs == 0;
    }

    // Kind-6 sync after its wait: the guest owns VU1 memory until the next streamHook or onVsync.
    inline void takeEeOwnership(Flags &f)
    {
        f.eeOwnsVu1 = true;
    }
    // streamHook / onVsync: returns true when the caller must notify (a ready candidate may now start; Fable r5-3).
    inline bool dropEeOwnership(Flags &f)
    {
        const bool was = f.eeOwnsVu1;
        f.eeOwnsVu1 = false;
        return was && f.candidateReady;
    }
}
