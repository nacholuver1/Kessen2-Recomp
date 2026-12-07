// K2_TIMELINE=<file> (stage 4 plan C, adaptive 2b: off by default): a per-event log of the frame pipeline, so the
// slack for a same-worker replay can be computed per flip offline (work/stage4/timeline/). Binary records of 32 bytes,
// host steady-clock nanoseconds:
//   E send queued for the VU1 worker (game thread)   a = bytes, b = frame number at enqueue, c = queue depth after push
//   S worker starts a send                            a = bytes, b = frame stamp of the send
//   F worker ends a send                              a = bytes, b = frame stamp, c = XGKICK ns inside the send
//   W vu1Sync call (game thread)                      kind, a = 1 if it waited, c = wait ns
//   R frame release seen by the main loop poll        a = guest vsync tick, b = frame number after the release
//   Y frame ready (first busy poll after a release)   a = guest vsync tick, b = frame number
//   V vsync at the GS hook (game thread)              a = hook vsync count, b = DISPFB1, c = DISPFB2, kind = PMODE & 0xFF
// Kept in memory and written by the game thread at frame releases (in 4096-event blocks) and at exit, never by the
// worker. Measures time only; the picture and the game are unchanged.
#pragma once

#include <cstdint>

namespace kessen2::tlog
{
    bool on();
    void add(char type, uint32_t kind, uint32_t a, uint64_t b, uint64_t c, uint64_t tNs = 0); // tNs 0 = now
    uint64_t now();
    void release(uint32_t vsyncTick); // logs R and starts the next frame number (game thread)
    void ready(uint32_t vsyncTick);   // logs Y
    uint64_t frame();                 // the frame number of the last release (0 before the first)
    void flushIfBig(); // game thread only
}
