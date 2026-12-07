// EXPERIMENTAL (K2_FIG_ENGINE2=1, off by default; docs/second-engine-plan.md): the in-between is drawn by a second VU1
// engine (k2_engine2.dll) on its own thread, beside the live VU1 worker instead of after it. With the switch off nothing
// here runs and the DLL is not loaded. Any fallback to the worker's replay is logged with when and why.
#pragma once

#include "fig_helper.h"
#include "fig_present.h"
#include "fig_replay.h"

#include <cstdint>
#include <string>

namespace kessen2::figengine2
{
    struct Hooks
    {
        uint64_t (*hash)(uint64_t h, const uint8_t *p, size_t n) = nullptr; // the live kick hash (for the output check)
        uint64_t hashBasis = 0;
        uint64_t (*vsync)() = nullptr;                                      // for the log lines
    };

    // Loads the DLL and starts its thread. False (and a fallback line) = the worker's replay stays in use.
    bool start(fighelper::Helper *helper, const Hooks &hooks);
    // The switch was set but the engine cannot be used: logged, and repeated in the exit summary.
    void refuse(const std::string &why);
    bool requested(); // start() or refuse() was called
    // True until a fallback. The worker hands candidates over only then.
    bool active();
    // VU1 worker: frame N's candidate (state before its send, its bytes). `pre` is swapped with a spare snapshot. Never
    // waits for the engine. A still-running older job is told to stop.
    // False: not taken (a watchdog tripped), the caller keeps the candidate and `pre` is untouched.
    bool submit(uint64_t frame, uint64_t seq, uint32_t fbrst, figreplay::Snapshot &pre, const fighelper::Buf &bytes,
                bool hashed, uint64_t liveHash, uint64_t liveKicks);
    // Prints the summary and ends the thread (a stuck thread is left behind and reported). Before the helper stops.
    void stop();
}
