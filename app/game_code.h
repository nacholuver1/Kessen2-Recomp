// Where the recompiled game code lives (docs/first-start-build.md step 2). In the static developer build it is linked
// into the exe; with K2_GAME_DLL it comes from kessen2_game.dll, kessen2_ovl_NNN.dll and kessen2_audit.dll next to the
// exe. Either way each set registers its functions through one k2_register-shaped function (ps2_guest_context.h).
#pragma once

#include "ps2_runtime.h"

#include <cstdint>
#include <string>

namespace kessen2
{
    // Registers the resident set into the runtime's function table. Call once, before the runtime is created.
    // False (with a message for the player) when the game code is missing or was built for another ABI.
    bool loadGameCode(std::string &error);

    // The overlay set with this tag ("002"...), or nullptr when it is not there.
    Ps2GuestRegisterFn overlayRegisterFn(const char *tag);

    // The audit set (the game's own copies of bound library functions), or nullptr when it was not built.
    Ps2GuestRegisterFn auditRegisterFn();

    // The selftest probe: a guest-compiled function that calls back into the host (ps2xRuntime/guest).
    using GuestProbeFn = int32_t (*)(void (*hostCallback)(void *), void *arg, int32_t value);
    GuestProbeFn guestProbeFn();

    // "static" or "dll", for the log.
    const char *gameCodeKind();
}
