// Where the recompiled game code lives (docs/first-start-build.md steps 2 and 3). In the static developer build it is
// linked into the exe; with K2_GAME_DLL it comes from <exe folder>\game\code\: kessen2_game.dll (resident set),
// kessen2_overlays.dll (the 113 overlay sets and their registry) and, in developer builds, kessen2_audit.dll. On a
// player's PC those are built on first start (app/first_start_build.cpp). Each set registers through its own register
// function (guest ABI v2, ps2_guest_context.h), asked for by set id.
#pragma once

#include "ps2_runtime.h"
#include "overlay_registry.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace kessen2
{
    // <exe folder>\game\code: the game DLLs and built.txt.
    std::filesystem::path gameCodeDir();

    // Registers the resident set into the runtime's function table. Call once, before the runtime is created.
    // False (with a message for the player) when the game code is missing or was built for another ABI.
    bool loadGameCode(std::string &error);

    // The overlay registry (terminated by index 0), or nullptr when the overlay DLL cannot be loaded (error says why).
    const K2OverlaySet *overlaySets(std::string &error);

    // The audit set (the game's own copies of bound library functions), or nullptr when it was not built.
    Ps2GuestRegisterFn auditRegisterFn();

    // The selftest probe: a guest-compiled function that calls back into the host (ps2xRuntime/guest).
    using GuestProbeFn = int32_t (*)(void (*hostCallback)(void *), void *arg, int32_t value);
    GuestProbeFn guestProbeFn();

    // "linked in" or "game DLLs", for the log.
    const char *gameCodeKind();
}
