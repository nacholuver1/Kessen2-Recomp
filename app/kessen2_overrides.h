// Kessen II runtime overrides: switches and counters used by main.cpp.
#pragma once

#include <cstdint>

namespace kessen2
{
    // Sleep until the next VBlank instead of spinning in the main loop's frame wait (default on).
    void setIdleSkip(bool enabled);

    struct Stats
    {
        uint64_t polls = 0;          // frame-busy polls from the main loop
        uint64_t waits = 0;          // polls that slept until the next VBlank
        uint64_t framesReleased = 0; // polls that found the flag clear (one per game frame)
        uint64_t slowFrames = 0;     // game frames that took 3 or more VBlanks (missed the 30 fps pace)
    };
    Stats stats();
}
