// Per-frame timing for PS2X_PERF_LOG (see frame_stats.cpp). Game thread: release and ready; reporter: the line.
#pragma once

#include <string>

class PS2Runtime;

namespace kessen2
{
    void frameStatsStart(PS2Runtime &runtime); // the stall watcher thread (perf log only)
    void frameStatsStop();
    void frameStatsRelease();       // the frame-busy word was found clear: a frame's work starts
    void frameStatsReady();         // the first poll that finds it set again: the frame's work is done
    std::string frameStatsLine();   // the 5-s summary (and resets it); empty when the perf log is off
}
