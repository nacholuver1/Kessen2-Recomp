#pragma once
// Distance from the camera at which battle soldiers turn from 3D models into flat pictures.
// The recompiled code reads it from a guest word (tools/py/make_recomp_config.py PATCHES; below the ELF, an area
// the game does not use). The word must be written before the game runs: with 0 there, nearly every soldier
// would be a picture.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace kessen2
{
    constexpr uint32_t kSoldierDistanceAddress = 0x000F0000u;
    constexpr float kSoldierDistanceDefault = 6000.0f; // the game's own value

    constexpr float kSoldierDistanceFar = 9000.0f;     // setting far_soldiers = on

    // K2_SOLDIER_DISTANCE=6000..9000 overrides the setting (tests). 9000 is the farthest value tried; the game's
    // drawing buffers have not been measured beyond it.
    inline void writeSoldierDistance(uint8_t *rdram, bool farSoldiers)
    {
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
        std::cout << "[kessen2] soldier 3D distance " << distance << std::endl;
    }
}
