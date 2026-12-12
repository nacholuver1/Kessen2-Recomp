// The overlay sets of this build. The table is generated (tools/py/make_overlay_sets.py on our PC,
// app/first_start_build.cpp on the player's): generated/ovl/overlay_registry.cpp, linked into the exe in a static build,
// or compiled into kessen2_overlays.dll, which exports it as k2OverlaySets (guest ABI v2, docs/first-start-build.md
// step 3). Freestanding: it is compiled with the game code, so it includes only the guest context header.
#pragma once

#include "ps2_guest_context.h"

struct K2OverlaySet
{
    uint32_t index;          // MWo3 header index (1-based); 0 ends the table
    const char *name;        // file name without ".bin"
    uint32_t loadAddress;    // where the overlay image (header included) is loaded
    const char *tag;         // "NNN": the set's folder; its guest set id is "ovl" + tag
    Ps2GuestRegisterFn registerFn; // the set's register function (k2RegisterOvlNNN)
};

#if defined(PS2_GUEST_DLL)
#define K2_OVERLAY_REGISTRY_EXPORT extern "C" __declspec(dllexport)
#else
#define K2_OVERLAY_REGISTRY_EXPORT extern "C"
#endif

#if !defined(PS2_GUEST_DLL)
// The registry of a static build (linked in). A DLL build reads it from kessen2_overlays.dll instead
// (kessen2::overlaySets(), app/game_code.h).
extern "C" const K2OverlaySet k2OverlaySets[];
#endif
