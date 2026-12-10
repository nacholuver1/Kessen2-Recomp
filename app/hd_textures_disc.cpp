// See hd_textures_disc.h. Two layouts hold the textures (worked out from the US disc, all 16-byte aligned):
//
//  A, a 16-byte header: ff ff <3: 8-bit, 4: 4-bit> <ff: 16-bit palette> ?? ?? u16 width, u16 height, u16 ?,
//     u16 colours, u16 palette size in qwords. Then the palette and the pixel indices. When byte 3 is 0 the
//     palette is 32-bit and the two are wrapped in ready-made upload packets: palette at +0x30, indices 0x40
//     bytes after the palette ends.
//  B, a ready-made upload packet: a TEX0 register write (format and size), a GIF IMAGE tag, the indices, and
//     within 0x100 bytes another IMAGE tag followed by the palette.
//
// The name is PCSX2's (GSTextureCache::HashCacheKey): XXH3 over the texture as it sits in the chip's memory (whole
// blocks, row by row, each in the chip's own texel order; textures smaller than a block as plain indices, one byte a
// texel), XXH3 over the palette as the 32-bit colours the chip would load, and PSM | TW << 6 | TH << 10.
#include "hd_textures_disc.h"
#include "gs_column_tables.h"

#define XXH_INLINE_ALL
#include "xxhash.h"

#include <cstdio>
#include <cstring>
#include <set>

namespace kessen2
{
    namespace
    {
        uint16_t u16(const uint8_t *p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
        uint32_t u32(const uint8_t *p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
        uint64_t u64(const uint8_t *p) { uint64_t v; std::memcpy(&v, p, 8); return v; }

        int log2Exact(int v)
        {
            for (int i = 3; i <= 10; ++i)
                if (v == 1 << i)
                    return i;
            return -1;
        }

        // A 16-byte GIF tag in IMAGE mode: its length in bytes, else 0. Only the length, the end bit and the mode mean
        // anything in such a tag; the disc's tags often carry leftovers in the other bits.
        size_t imageTag(const uint8_t *p)
        {
            return p[7] == 0x08 ? size_t(u16(p) & 0x7fff) * 16 : 0;
        }

        // The pixels as the chip stores them: 256-byte blocks (16x16 at 8 bits, 32x16 at 4), left to right, top down.
        void asStored(const uint8_t *indices, int w, int h, bool four, std::vector<uint8_t> &out)
        {
            const int bw = four ? 32 : 16, bh = 16;
            out.assign(size_t(w) * size_t(h) / (four ? 2 : 1), 0);
            size_t block = 0;
            for (int by = 0; by < h; by += bh)
                for (int bx = 0; bx < w; bx += bw, block += 256)
                    for (int y = 0; y < bh; ++y)
                        for (int x = 0; x < bw; ++x)
                        {
                            const uint8_t v = indices[size_t(by + y) * size_t(w) + size_t(bx + x)];
                            if (four)
                            {
                                const int n = gs::columnTable4[y][x];
                                out[block + size_t(n / 2)] |= uint8_t(v << (4 * (n & 1)));
                            }
                            else
                                out[block + gs::columnTable8[y][x]] = v;
                        }
        }

        // The palette in the order the chip looks it up, as 32-bit colours.
        void palette(const uint8_t *src, int colours, bool is16, uint32_t *out)
        {
            for (int i = 0; i < colours; ++i)
            {
                const int j = colours == 256 ? (i & 0xe7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1) : i;
                if (is16)
                {
                    const uint16_t c = u16(src + j * 2);
                    out[i] = uint32_t((c & 0x1f) << 3) | uint32_t((c & 0x3e0) << 6) | uint32_t((c & 0x7c00) << 9) |
                             ((c & 0x8000) ? 0x80000000u : (c ? 0x80000000u : 0u));
                }
                else
                    out[i] = u32(src + j * 4);
            }
        }
    }

    size_t scanDiscTextures(const uint8_t *data, size_t size, const std::function<void(DiscTexture &&)> &found)
    {
        std::set<std::string> seen;
        std::vector<uint8_t> indices, stored;
        size_t count = 0;

        auto emit = [&](int w, int h, bool four, const uint8_t *pixels, const uint8_t *clut, bool clut16)
        {
            const int tw = log2Exact(w), th = log2Exact(h);
            if (tw < 0 || th < 0)
                return;
            const size_t texels = size_t(w) * size_t(h);
            indices.resize(texels);
            if (four)
                for (size_t i = 0; i < texels; ++i)
                    indices[i] = (pixels[i / 2] >> (4 * (i & 1))) & 15;
            else
                std::memcpy(indices.data(), pixels, texels);

            const int colours = four ? 16 : 256;
            uint32_t pal[256];
            palette(clut, colours, clut16, pal);

            const bool small = w < (four ? 32 : 16) || h < 16;
            if (!small)
                asStored(indices.data(), w, h, four, stored);
            const std::vector<uint8_t> &hashed = small ? indices : stored;

            char name[64];
            std::snprintf(name, sizeof name, "%llx-%llx-%08x",
                          static_cast<unsigned long long>(XXH3_64bits(hashed.data(), hashed.size())),
                          static_cast<unsigned long long>(XXH3_64bits(pal, size_t(colours) * 4)),
                          unsigned((four ? 0x14 : 0x13) | (tw << 6) | (th << 10)));
            if (!seen.insert(name).second)
                return;

            DiscTexture t;
            t.name = name;
            t.width = w;
            t.height = h;
            t.colours = colours;
            t.offset = size_t(pixels - data);
            t.rgba.resize(texels * 4);
            for (size_t i = 0; i < texels; ++i)
            {
                const uint32_t c = pal[indices[i]];
                const uint32_t a = c >> 24;
                t.rgba[i * 4] = uint8_t(c);
                t.rgba[i * 4 + 1] = uint8_t(c >> 8);
                t.rgba[i * 4 + 2] = uint8_t(c >> 16);
                t.rgba[i * 4 + 3] = uint8_t(a);
            }
            ++count;
            found(std::move(t));
        };

        for (size_t o = 0; o + 16 <= size; o += 16)
        {
            const uint8_t *p = data + o;
            if (p[0] == 0xff && p[1] == 0xff && (p[2] == 3 || p[2] == 4)) // layout A
            {
                const int w = u16(p + 6), h = u16(p + 8), colours = u16(p + 12), qwords = u16(p + 14);
                const bool four = p[2] == 4;
                const size_t clutBytes = size_t(qwords) * 16;
                if (colours != (four ? 16 : 256) || (clutBytes != size_t(colours) * 2 && clutBytes != size_t(colours) * 4) ||
                    w < 8 || w > 1024 || h < 8 || h > 1024)
                    continue;
                const size_t pixelBytes = size_t(w) * size_t(h) / (four ? 2 : 1);
                const bool wrapped = clutBytes == size_t(colours) * 4 && o + 0x30 <= size && imageTag(p + 0x20) >= clutBytes;
                const size_t clutAt = o + (wrapped ? 0x30 : 0x10);
                const size_t pixelsAt = clutAt + clutBytes + (wrapped ? 0x40 : 0);
                if (pixelsAt + pixelBytes > size)
                    continue;
                if (wrapped && imageTag(data + pixelsAt - 16) < pixelBytes)
                    continue;
                emit(w, h, four, data + pixelsAt, data + clutAt, clutBytes == size_t(colours) * 2);
                continue;
            }

            const size_t bytes = imageTag(p); // layout B
            if (!bytes || o < 0x90 || o + 16 + bytes > size)
                continue;
            uint64_t tex0 = 0;
            bool have = false;
            for (size_t back = 16; back < 0x90 && !have; back += 16)
                if (u64(p - back + 8) == 0x06)
                    tex0 = u64(p - back), have = true;
            if (!have)
                continue;
            const int psm = int((tex0 >> 20) & 0x3f), w = 1 << ((tex0 >> 26) & 15), h = 1 << ((tex0 >> 30) & 15);
            const int cpsm = int((tex0 >> 51) & 15);
            if ((psm != 0x13 && psm != 0x14) || w > 1024 || h > 1024)
                continue;
            const bool four = psm == 0x14, clut16 = cpsm != 0;
            const size_t pixelBytes = size_t(w) * size_t(h) / (four ? 2 : 1);
            if (bytes < pixelBytes)
                continue;
            const size_t clutBytes = size_t(four ? 16 : 256) * (clut16 ? 2 : 4);
            const size_t end = o + 16 + pixelBytes;
            for (size_t c = end & ~size_t(15); c < end + 0x100 && c + 16 + clutBytes <= size; c += 16)
            {
                const size_t n = c >= end ? imageTag(data + c) : 0;
                if (n >= clutBytes && n <= (clutBytes > 64 ? clutBytes : size_t(64)))
                {
                    emit(w, h, four, p + 16, data + c + 16, clut16);
                    break;
                }
            }
        }
        return count;
    }

    size_t scanDiscMaps(const uint8_t *data, size_t size, const std::function<void(DiscTexture &&)> &found)
    {
        std::set<std::string> seen;
        size_t count = 0;
        for (size_t o = 0; o + 16 <= size; o += 16)
        {
            // Layout A with byte 3 set: a plain palette, then the pixels (the maps; verified on the US disc).
            const uint8_t *p = data + o;
            if (p[0] != 0xff || p[1] != 0xff || p[2] != 3 || p[3] != 0xff)
                continue;
            const int w = u16(p + 6), h = u16(p + 8);
            if (w < 640 || w > 1024 || h < 512 || h > 1024 || u16(p + 12) != 256 || u16(p + 14) != 64)
                continue;
            const size_t pixels = size_t(w) * size_t(h);
            if (o + 16 + 1024 + pixels > size)
                continue;
            DiscTexture t;
            t.width = w;
            t.height = h;
            t.colours = 256;
            t.offset = o + 16 + 1024;
            t.palette.resize(256);
            palette(p + 16, 256, false, t.palette.data());
            t.indices.assign(data + t.offset, data + t.offset + pixels);
            char name[48];
            std::snprintf(name, sizeof name, "%llx-%llx",
                          static_cast<unsigned long long>(XXH3_64bits(t.indices.data(), pixels)),
                          static_cast<unsigned long long>(XXH3_64bits(t.palette.data(), 1024)));
            if (!seen.insert(name).second)
                continue;
            t.name = name;
            t.rgba.resize(pixels * 4);
            for (size_t i = 0; i < pixels; ++i)
                std::memcpy(&t.rgba[i * 4], &t.palette[t.indices[i]], 4);
            ++count;
            found(std::move(t));
        }
        return count;
    }
}
