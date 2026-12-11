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
        std::vector<uint8_t> indices;  // maps and sprite sheets only: width * height palette indices
        std::vector<uint32_t> palette; // maps only: 256 colours, as the chip looks them up
    };

    // Every distinct power-of-two paletted texture in the image (data, size), once each. Returns the number reported.
    size_t scanDiscTextures(const uint8_t *data, size_t size, const std::function<void(DiscTexture &&)> &found);

    // The map pictures (the China overview and the provinces): 8-bit, 640 to 1024 by 512 to 1024, which the game
    // draws as a 640x512 window cut into two textures. No texture name fits them (the window scrolls), so the
    // renderer finds the window in the picture instead (external/kzgs/src/kz_maps.cpp). Each distinct one once,
    // with `indices` and `palette` filled and `name` "<pixel hash>-<palette hash>". Returns the number reported.
    size_t scanDiscMaps(const uint8_t *data, size_t size, const std::function<void(DiscTexture &&)> &found);

    // The sheets with the map's buildings, place names and the battle's ability names and icons (US disc): 512x128, 16 colours, which the game draws under
    // changing palettes. Each once, with `indices` filled, `palette` empty, `name` the renderer's hash of the pixels
    // and `rgba` the reference picture the upscaler sees (index as brightness, index 0 blue). Returns the number.
    size_t scanDiscSheets(const uint8_t *data, size_t size, const std::function<void(DiscTexture &&)> &found);
}
