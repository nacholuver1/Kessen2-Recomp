// Swappable code overlays: see overlay_manager.cpp.
#pragma once

#include "ps2_runtime.h"

#include <cstdint>

namespace kessen2
{
    void installOverlays();   // before the game runs
    void printOverlayStats(); // at exit
    // Replace one function of overlay set `index` (MWo3 index) at `address`; returns the original, or nullptr if the
    // set or function does not exist (nothing replaced). Call after installOverlays() and before the game runs.
    PS2Runtime::RecompiledFunction replaceOverlayFunction(uint32_t index, uint32_t address,
                                                          PS2Runtime::RecompiledFunction fn);
}
