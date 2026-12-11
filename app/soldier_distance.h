#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace kessen2
{
    // Guest words below the ELF, unused by the game and the runtime; the recompiled game reads them
    // (PATCHES in tools/py/make_recomp_config.py).
    constexpr uint32_t kSoldierDistanceAddress = 0x000F0000u;
    constexpr uint32_t kSoldierCostAddress = 0x000F0004u; // three floats
    constexpr float kSoldierDistanceDefault = 6000.0f;    // the game's own value
    constexpr float kSoldierDistanceFar = 9000.0f;        // setting far_soldiers = on

    // far_soldiers = on: soldiers stay 3D out to 9000, and cost nothing against the game's 3D budget, so only its
    // own cap of 70 models (plus each unit's first soldier) is left. Off writes the game's own numbers.
    // K2_FAR_SOLDIERS=1 turns it on: player mode sets it from the setting, so test mode stays as the game
    // unless asked. K2_SOLDIER_DISTANCE=6000..9000 overrides the distance (tests). 9000 is the farthest value tried.
    inline void writeSoldierDetail(uint8_t *rdram)
    {
        const char *far = std::getenv("K2_FAR_SOLDIERS");
        const bool farSoldiers = far && std::strcmp(far, "1") == 0;
        float distance = farSoldiers ? kSoldierDistanceFar : kSoldierDistanceDefault;
        if (const char *v = std::getenv("K2_SOLDIER_DISTANCE"))
        {
            char *end = nullptr;
            const float asked = std::strtof(v, &end);
            if (end != v && *end == '\0' && asked >= kSoldierDistanceDefault && asked <= kSoldierDistanceFar)
                distance = asked;
            else
                std::cout << "[kessen2] K2_SOLDIER_DISTANCE ignored (6000 to 9000): " << v << std::endl;
        }
        std::memcpy(rdram + kSoldierDistanceAddress, &distance, sizeof(distance));
        // The game's constants, bit for bit: 1.2f, 1.6f, 0.8f.
        const uint32_t game[3] = {0x3F99999Au, 0x3FCCCCCDu, 0x3F4CCCCDu};
        const uint32_t none[3] = {0u, 0u, 0u};
        std::memcpy(rdram + kSoldierCostAddress, farSoldiers ? none : game, sizeof(game));
        std::cout << "[kessen2] soldier 3D distance " << distance << ", 3D budget "
                  << (farSoldiers ? "lifted (70 models)" : "as the game") << std::endl;
    }
}
