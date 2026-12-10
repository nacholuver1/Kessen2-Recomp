// The game's paletted textures as they lie on the player's disc, and the names the renderer (PCSX2's texture
// replacement) gives them. Plain C++ with no platform or renderer dependencies, so it can be tested alone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kessen2
{
    struct DiscTexture
    {
        std::string name;           // "<texture hash>-<palette hash>-<format and size>", as the renderer names it
        int width = 0, height = 0;
        int colours = 0;            // 16 or 256
        size_t offset = 0;          // of the pixel indices in the image
        std::vector<uint8_t> rgba;  // width * height * 4, alpha as the disc has it and the renderer dumps it (0x80 is opaque)
    };

    // Every distinct power-of-two paletted texture in the image (data, size), once each. Returns the number reported.
    size_t scanDiscTextures(const uint8_t *data, size_t size, const std::function<void(DiscTexture &&)> &found);
}
