// See hd_textures.h. Windows only: it maps the disc image and runs the upscaler as a process.
#include "hd_textures.h"
#include "ai_hud.h"
#include "hd_textures_disc.h"
#include "settings.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI  // raylib's Rectangle
#define NOUSER // raylib's CloseWindow, ShowCursor, LoadImage
#include <windows.h>

#include "raylib.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        // Change with anything that changes the pictures: they are then all made again.
        constexpr const char *kRecipe = "5: realesrgan-x4plus x4, pad 8 (wrap where it repeats), hidden colours kept, colour level of the original, originals where grain is lost; maps whole, 2x; sprite sheets as palette blends, 4x, 3; full-colour pictures: realesr-animevideov3, matched to the original";
        constexpr int kPad = 8, kScale = 4, kBatch = 32;
        constexpr int kBlur = 8; // radius, in pack pixels, of what counts as "colour level"; finer detail stays the upscaler's
        constexpr size_t kMaxTexels = size_t(128) << 20; // all wanted textures together; the US disc has about a quarter

        fs::path replacementsDir() { return hdTexturesDir() / "replacements"; }
        fs::path mapsDir() { return hdTexturesDir() / "maps"; } // read by external/kzgs/src/kz_maps.cpp
        fs::path workDir() { return hdTexturesDir() / "work"; }
        fs::path madeFile(const DiscTexture &t)
        {
            if (t.indices.empty())
                return replacementsDir() / (t.name + ".png");
            return mapsDir() / (t.name + (t.palette.empty() ? ".kzs" : ".kzm"));
        }
        std::wstring q(const fs::path &p) { return L"\"" + p.wstring() + L"\""; }

        void progress(double f, const std::string &text)
        {
            std::printf("progress %.4f %s\n", std::clamp(f, 0.0, 1.0), text.c_str());
            std::fflush(stdout);
        }

        int fail(const char *why)
        {
            std::printf("%s\n", why);
            std::fflush(stdout);
            return 1;
        }

        std::string readLine(const fs::path &p)
        {
            std::ifstream f(p);
            std::string line;
            std::getline(f, line);
            return line;
        }

        bool wanted(const DiscTexture &t)
        {
            if ((t.width == 512 && t.height == 128) || t.width < 16 || t.height < 16)
                return false;
            for (size_t i = 4; i < t.rgba.size(); i += 4)
                if (std::memcmp(&t.rgba[i], &t.rgba[0], 4) != 0)
                    return true;
            return false; // one colour
        }

        bool findTextures(const fs::path &iso, std::vector<DiscTexture> &out)
        {
            const HANDLE file = CreateFileW(iso.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return false;
            LARGE_INTEGER size{};
            GetFileSizeEx(file, &size);
            const HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
            const void *view = map ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
            size_t texels = 0;
            if (view)
            {
                scanDiscMaps(static_cast<const uint8_t *>(view), size_t(size.QuadPart),
                             [&](DiscTexture &&t)
                             {
                                 if ((texels += size_t(t.width) * t.height) <= kMaxTexels)
                                     out.push_back(std::move(t));
                             });
                scanDiscSheets(static_cast<const uint8_t *>(view), size_t(size.QuadPart),
                               [&](DiscTexture &&t)
                               {
                                   texels += size_t(t.width) * t.height;
                                   out.push_back(std::move(t));
                               });
                scanDiscTextures(static_cast<const uint8_t *>(view), size_t(size.QuadPart),
                                 [&](DiscTexture &&t)
                                 {
                                     if (wanted(t) && (texels += size_t(t.width) * t.height) <= kMaxTexels)
                                         out.push_back(std::move(t));
                                 });
                UnmapViewOfFile(view);
            }
            if (map)
                CloseHandle(map);
            CloseHandle(file);
            return view != nullptr && texels <= kMaxTexels;
        }

        // Whole or not at all: written beside the file, then renamed over it.
        bool writePng(const fs::path &out, std::vector<uint8_t> &pixels, int w, int h, int format)
        {
            const Image picture{pixels.data(), w, h, 1, format};
            int bytes = 0;
            unsigned char *png = ExportImageToMemory(picture, ".png", &bytes);
            if (!png)
                return false;
            fs::path tmp = out;
            tmp += L".tmp";
            std::error_code ec;
            bool ok = false;
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                f.write(reinterpret_cast<const char *>(png), bytes);
                f.flush();
                ok = bool(f);
            }
            MemFree(png);
            if (ok)
                fs::rename(tmp, out, ec);
            const bool kept = ok && !ec;
            if (!kept)
                fs::remove(tmp, ec);
            return kept;
        }

        // Whether a texture repeats across one axis: its two opposite edges differ no more than neighbouring lines
        // inside it do. Atlases and the pieces of a large picture do not.
        bool repeats(const DiscTexture &t, bool across)
        {
            const int lines = across ? t.width : t.height, length = across ? t.height : t.width;
            const auto diff = [&](int a, int b)
            {
                double sum = 0.0;
                for (int i = 0; i < length; ++i)
                {
                    const uint8_t *p = &t.rgba[(across ? size_t(i) * t.width + a : size_t(a) * t.width + i) * 4];
                    const uint8_t *q = &t.rgba[(across ? size_t(i) * t.width + b : size_t(b) * t.width + i) * 4];
                    for (int c = 0; c < 3; ++c)
                        sum += std::abs(int(p[c]) - int(q[c]));
                }
                return sum / length;
            };
            double inside = 0.0;
            for (int i = 0; i + 1 < lines; ++i)
                inside += diff(i, i + 1);
            return diff(0, lines - 1) <= 1.5 * inside / (lines - 1);
        }

        int edge(int i, int n, bool wrap) { return wrap ? ((i % n) + n) % n : std::clamp(i, 0, n - 1); }

        // What the upscaler gets: every texel's colours, the "transparent" ones too (the game draws many of them
        // as part of the picture), with a border that carries on the way the texture is used.
        bool writeInput(const DiscTexture &t, const fs::path &out)
        {
            const int w = t.width, h = t.height;
            const bool picture = !t.indices.empty(); // a map: one picture, it never wraps
            const bool wrapX = !picture && repeats(t, true), wrapY = !picture && repeats(t, false);
            const int pw = w + 2 * kPad, ph = h + 2 * kPad;
            std::vector<uint8_t> padded(size_t(pw) * ph * 3);
            for (int y = 0; y < ph; ++y)
                for (int x = 0; x < pw; ++x)
                    std::memcpy(&padded[(size_t(y) * pw + x) * 3],
                                &t.rgba[(size_t(edge(y - kPad, h, wrapY)) * w + edge(x - kPad, w, wrapX)) * 4], 3);
            return writePng(out, padded, pw, ph, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
        }

        // Fine grain (grass, earth, sand) looks like noise to the upscaler, which wipes it flat. Compared: how far the
        // texels stand out from their 3x3 neighbourhood, in the original and in the 4x picture shrunk back.
        // Under half left (the battlefield grass keeps about a fifth, stone and cloth most of it): grain lost.
        bool grainLost(const DiscTexture &t, const std::vector<uint8_t> &big)
        {
            const int w = t.width, h = t.height;
            std::vector<float> before(size_t(w) * h), after(size_t(w) * h);
            const auto luma = [](const uint8_t *c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const size_t i = size_t(y) * w + x;
                    before[i] = luma(&t.rgba[i * 4]);
                    float sum = 0.0f;
                    for (int dy = 0; dy < kScale; ++dy)
                        for (int dx = 0; dx < kScale; ++dx)
                            sum += luma(&big[((size_t(y) * kScale + dy) * w * kScale + size_t(x) * kScale + dx) * 4]);
                    after[i] = sum / (kScale * kScale);
                }
            const bool wrapX = repeats(t, true), wrapY = repeats(t, false);
            const auto grain = [&](const std::vector<float> &v, int x, int y)
            {
                float sum = 0.0f;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        sum += v[size_t(edge(y + dy, h, wrapY)) * w + edge(x + dx, w, wrapX)];
                return v[size_t(y) * w + x] - sum / 9.0f;
            };
            double a = 0.0, b = 0.0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const double ga = grain(before, x, y), gb = grain(after, x, y);
                    a += ga * ga;
                    b += gb * gb;
                }
            return b < 0.25 * a; // squares: under half the grain
        }

        // A map as the renderer reads it: "KZM1", width, height, the palette, the indices (to find the game's window
        // in it), then the picture at twice the size, RGBA. Whole or not at all, like the textures.
        bool writeMap(const DiscTexture &t, const std::vector<uint8_t> &big, const fs::path &out)
        {
            static_assert(kScale == 4);
            const size_t w = size_t(t.width), h = size_t(t.height), bw = w * kScale;
            std::vector<uint8_t> half(w * h * 4 * 4);
            for (size_t y = 0; y < h * 2; ++y)
                for (size_t x = 0; x < w * 2; ++x)
                    for (size_t c = 0; c < 4; ++c)
                    {
                        const uint8_t *p = &big[(y * 2 * bw + x * 2) * 4 + c];
                        half[(y * w * 2 + x) * 4 + c] = uint8_t((p[0] + p[4] + p[bw * 4] + p[bw * 4 + 4] + 2) / 4);
                    }
            fs::path tmp = out;
            tmp += L".tmp";
            std::error_code ec;
            bool ok = false;
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                const uint32_t size[2] = {uint32_t(w), uint32_t(h)};
                f.write("KZM1", 4);
                f.write(reinterpret_cast<const char *>(size), sizeof size);
                f.write(reinterpret_cast<const char *>(t.palette.data()), 1024);
                f.write(reinterpret_cast<const char *>(t.indices.data()), std::streamsize(t.indices.size()));
                f.write(reinterpret_cast<const char *>(half.data()), std::streamsize(half.size()));
                f.flush();
                ok = bool(f);
            }
            if (ok)
                fs::rename(tmp, out, ec);
            const bool kept = ok && !ec;
            if (!kept)
                fs::remove(tmp, ec);
            return kept;
        }

        // A sprite sheet as the renderer reads it: "KZS1", width, height, then for every pixel of the 4x sheet two
        // palette indices (4 bits each) and a weight, so that whatever palette the game uses can be applied. The two
        // are the pair among the texels around that comes closest to the upscaled colour of the reference picture.
        bool writeSheet(const DiscTexture &t, const std::vector<uint8_t> &big, const fs::path &out)
        {
            const int w = t.width, h = t.height, bw = w * kScale, bh = h * kScale;
            std::vector<uint8_t> blends(size_t(bw) * bh * 2);
            float ref[16][3] = {}; // each index's colour in the reference picture
            for (size_t i = 0; i < t.indices.size(); ++i)
                for (int c = 0; c < 3; ++c)
                    ref[t.indices[i]][c] = float(t.rgba[i * 4 + c]);
            const auto colour = [&](int index, int c) { return ref[index][c]; };
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x)
                {
                    bool around[16] = {};
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            around[t.indices[size_t(std::clamp(y / kScale + dy, 0, h - 1)) * w + std::clamp(x / kScale + dx, 0, w - 1)]] = true;
                    const uint8_t *want = &big[(size_t(y) * bw + x) * 4];
                    const int own = t.indices[size_t(y / kScale) * w + x / kScale];
                    // The texel's own colour wins unless another blend is clearly closer.
                    float best = -8.0f, weight = 0.0f;
                    int first = own, second = own;
                    for (int c = 0; c < 3; ++c)
                        best += (want[c] - colour(own, c)) * (want[c] - colour(own, c));
                    for (int a = 0; a < 16; ++a)
                        for (int b = a + 1; around[a] && b < 16; ++b)
                        {
                            if (!around[b])
                                continue;
                            float dot = 0.0f, length = 0.0f;
                            for (int c = 0; c < 3; ++c)
                            {
                                const float d = colour(b, c) - colour(a, c);
                                dot += (want[c] - colour(a, c)) * d;
                                length += d * d;
                            }
                            const float s = length > 0.0f ? std::clamp(dot / length, 0.0f, 1.0f) : 0.0f;
                            float error = 0.0f;
                            for (int c = 0; c < 3; ++c)
                            {
                                const float d = want[c] - (colour(a, c) + s * (colour(b, c) - colour(a, c)));
                                error += d * d;
                            }
                            if (error < best)
                                best = error, weight = s, first = a, second = b;
                        }
                    blends[(size_t(y) * bw + x) * 2] = uint8_t(first | (second << 4));
                    blends[(size_t(y) * bw + x) * 2 + 1] = uint8_t(weight * 255.0f + 0.5f);
                }
            fs::path tmp = out;
            tmp += L".tmp";
            std::error_code ec;
            bool ok = false;
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                const uint32_t size[2] = {uint32_t(w), uint32_t(h)};
                f.write("KZS1", 4);
                f.write(reinterpret_cast<const char *>(size), sizeof size);
                f.write(reinterpret_cast<const char *>(blends.data()), std::streamsize(blends.size()));
                f.flush();
                ok = bool(f);
            }
            if (ok)
                fs::rename(tmp, out, ec);
            const bool kept = ok && !ec;
            if (!kept)
                fs::remove(tmp, ec);
            return kept;
        }

        // The upscaler redraws what is only a few texels across, and a face comes out as another face (eyes moved). The
        // 4x picture is therefore made to give the original again when shrunk back: what it differs by is enlarged
        // smoothly and added, a few times over. The upscaler's sharp edges stay.
        void matchOriginal(const DiscTexture &t, std::vector<uint8_t> &big)
        {
            constexpr int kRounds = 8;
            const int w = t.width, h = t.height, bw = w * kScale, bh = h * kScale;
            // The four neighbours a 4x pixel lies between, and their weights (Catmull-Rom), per position in a texel.
            int first[kScale];
            float weight[kScale][4];
            for (int p = 0; p < kScale; ++p)
            {
                const float u = (p + 0.5f) / kScale - 0.5f, f = u < 0 ? u + 1 : u;
                first[p] = u < 0 ? -2 : -1;
                weight[p][0] = ((-0.5f * f + 1.0f) * f - 0.5f) * f;
                weight[p][1] = (1.5f * f - 2.5f) * f * f + 1.0f;
                weight[p][2] = ((-1.5f * f + 2.0f) * f + 0.5f) * f;
                weight[p][3] = (0.5f * f - 0.5f) * f * f;
            }
            std::vector<float> x(size_t(bw) * bh), error(size_t(w) * h), wide(size_t(bw) * h);
            for (int c = 0; c < 3; ++c)
            {
                for (size_t i = 0; i < x.size(); ++i)
                    x[i] = big[i * 4 + c];
                for (int round = 0; round < kRounds; ++round)
                {
                    for (int y = 0; y < h; ++y)
                        for (int tx = 0; tx < w; ++tx)
                        {
                            float sum = 0.0f;
                            for (int dy = 0; dy < kScale; ++dy)
                                for (int dx = 0; dx < kScale; ++dx)
                                    sum += std::clamp(x[size_t(y * kScale + dy) * bw + tx * kScale + dx], 0.0f, 255.0f);
                            error[size_t(y) * w + tx] = float(t.rgba[(size_t(y) * w + tx) * 4 + c]) - sum / (kScale * kScale);
                        }
                    for (int y = 0; y < h; ++y)
                        for (int bx = 0; bx < bw; ++bx)
                        {
                            const int p = bx % kScale, from = bx / kScale + first[p];
                            float v = 0.0f;
                            for (int k = 0; k < 4; ++k)
                                v += weight[p][k] * error[size_t(y) * w + std::clamp(from + k, 0, w - 1)];
                            wide[size_t(y) * bw + bx] = v;
                        }
                    for (int by = 0; by < bh; ++by)
                    {
                        const int p = by % kScale, from = by / kScale + first[p];
                        for (int k = 0; k < 4; ++k)
                        {
                            const float *row = &wide[size_t(std::clamp(from + k, 0, h - 1)) * bw];
                            for (int bx = 0; bx < bw; ++bx)
                                x[size_t(by) * bw + bx] += weight[p][k] * row[bx];
                        }
                    }
                }
                for (size_t i = 0; i < x.size(); ++i)
                    big[i * 4 + c] = uint8_t(std::clamp(x[i] + 0.5f, 0.0f, 255.0f));
            }
        }

        // The upscaled colours with the border cut off, with the original's colour level and transparency; or the
        // original picture at its own size where the upscaler lost its grain.
        bool writeResult(const DiscTexture &t, const fs::path &upscaled, const fs::path &out)
        {
            std::vector<unsigned char> file;
            {
                std::ifstream f(upscaled, std::ios::binary);
                file.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            }
            Image up = file.empty() ? Image{} : LoadImageFromMemory(".png", file.data(), int(file.size()));
            const int w = t.width * kScale, h = t.height * kScale;
            if (!up.data || up.width != w + 2 * kPad * kScale || up.height != h + 2 * kPad * kScale)
            {
                UnloadImage(up);
                return false;
            }
            ImageFormat(&up, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            const uint8_t *src = static_cast<const uint8_t *>(up.data);
            std::vector<uint8_t> px(size_t(w) * h * 4);
            const bool picture = !t.indices.empty();
            const bool wrapX = !picture && repeats(t, true), wrapY = !picture && repeats(t, false);
            const auto aiAt = [&](int x, int y)
            { return src + (size_t(y + kPad * kScale) * up.width + x + kPad * kScale) * 4; };
            // gap: how far the upscaled colours are from the original enlarged smoothly (as the console draws it).
            std::vector<float> gap(size_t(w) * h * 3);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const size_t i = size_t(y) * w + x;
                    const float u = (x + 0.5f) / kScale - 0.5f, v = (y + 0.5f) / kScale - 0.5f;
                    const int x0 = int(u + 1.0f) - 1, y0 = int(v + 1.0f) - 1; // floor: u, v are above -1
                    const float fx = u - x0, fy = v - y0;
                    const auto smooth = [&](int c)
                    {
                        // Alpha never wraps: one cut-out edge would bleed into the opposite one.
                        const bool wx = wrapX && c < 3, wy = wrapY && c < 3;
                        const auto at = [&](int tx, int ty)
                        { return float(t.rgba[(size_t(edge(ty, t.height, wy)) * t.width + edge(tx, t.width, wx)) * 4 + c]); };
                        return (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) +
                               (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
                    };
                    for (int c = 0; c < 3; ++c)
                        gap[i * 3 + c] = smooth(c) - float(aiAt(x, y)[c]);
                    px[i * 4 + 3] = uint8_t(smooth(3) + 0.5f); // the transparency is the original's
                }
            // The upscaler shifts colours a little, and not alike on two pieces of one picture. Its colour level
            // (the gap blurred, along the rows and then down the columns) is put back to the original's, so
            // neighbouring pieces and mirrored halves still meet; its fine detail stays.
            std::vector<float> level(gap.size());
            const auto blur = [](const float *in, float *out, int n, size_t step, bool wrap)
            {
                float sum = 0.0f;
                for (int d = -kBlur; d <= kBlur; ++d)
                    sum += in[size_t(edge(d, n, wrap)) * step];
                for (int i = 0; i < n; ++i)
                {
                    out[size_t(i) * step] = sum / (2 * kBlur + 1);
                    sum += in[size_t(edge(i + kBlur + 1, n, wrap)) * step] - in[size_t(edge(i - kBlur, n, wrap)) * step];
                }
            };
            for (int y = 0; y < h; ++y)
                for (int c = 0; c < 3; ++c)
                    blur(&gap[size_t(y) * w * 3 + c], &level[size_t(y) * w * 3 + c], w, 3, wrapX);
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c)
                    blur(&level[size_t(x) * 3 + c], &gap[size_t(x) * 3 + c], h, size_t(w) * 3, wrapY);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const size_t i = size_t(y) * w + x;
                    for (int c = 0; c < 3; ++c)
                        px[i * 4 + c] = uint8_t(std::clamp(float(aiAt(x, y)[c]) + gap[i * 3 + c] + 0.5f, 0.0f, 255.0f));
                }
            UnloadImage(up);
            if (picture)
                return t.palette.empty() ? writeSheet(t, px, out) : writeMap(t, px, out);
            if (t.colours == 0) // a character's picture: faces
                matchOriginal(t, px);
            else if (grainLost(t, px))
            {
                std::vector<uint8_t> original = t.rgba;
                return writePng(out, original, t.width, t.height, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            }
            return writePng(out, px, w, h, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        }

        // ---- launcher job ----
        std::mutex g_mu;
        HANDLE g_childJob = nullptr; // the running step and everything it starts
        std::atomic<bool> g_running{false}, g_failed{false};
        std::atomic<double> g_progress{0.0};
        std::string g_message;
        fs::path g_iso;

        void setMessage(const std::string &m)
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_message = m;
        }

        // The child's lines: "progress <f> <text>" moves the bar; other lines that are not log lines are shown.
        void readLines(HANDLE pipe)
        {
            std::string pending;
            char buf[512];
            DWORD n = 0;
            while (ReadFile(pipe, buf, sizeof buf, &n, nullptr) && n)
            {
                pending.append(buf, n);
                for (size_t nl; (nl = pending.find('\n')) != std::string::npos;)
                {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    double f = 0.0;
                    int used = 0;
                    if (std::sscanf(line.c_str(), "progress %lf %n", &f, &used) == 1 && used > 0)
                    {
                        g_progress = f;
                        setMessage(line.substr(size_t(used)));
                    }
                    else if (!line.empty() && line[0] != '[' && line.rfind("INFO", 0) != 0)
                        setMessage(line);
                }
            }
        }
    }

    fs::path hdTexturesDir() { return exeDir() / "textures" / "SCUS-97402"; }

    bool hdTexturesMade() { return readLine(hdTexturesDir() / "done.txt") == kRecipe; }

    int hdTexturesMake(const fs::path &iso)
    {
        std::error_code ec;
        SetTraceLogLevel(LOG_WARNING); // raylib narrates every picture otherwise
        fs::create_directories(hdTexturesDir(), ec);
        // One maker at a time per install (the launcher and --make-hd-textures can overlap).
        if (CreateFileW((hdTexturesDir() / "make.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                        FILE_FLAG_DELETE_ON_CLOSE, nullptr) == INVALID_HANDLE_VALUE)
            return fail("The HD textures are already being made (or the textures folder cannot be written).");
        progress(0.01, "Finding the textures on the disc");
        std::vector<DiscTexture> textures;
        if (!findTextures(iso, textures))
            return fail("Could not read the textures from the disc image (is it the right disc?).");
        if (textures.empty())
            return fail("No textures found on the disc image.");
        // A different recipe makes them all again; made ones are kept, so a stopped run carries on.
        if (readLine(hdTexturesDir() / "recipe.txt") != kRecipe)
        {
            fs::remove(hdTexturesDir() / "done.txt", ec);
            if (!ec) // never delete textures the done mark still vouches for
                fs::remove_all(replacementsDir(), ec);
            if (!ec)
                fs::remove_all(mapsDir(), ec);
            if (ec)
                return fail("Could not replace the old HD textures: close the game and try again.");
        }
        fs::create_directories(replacementsDir(), ec);
        fs::create_directories(mapsDir(), ec);
        if (!(std::ofstream(hdTexturesDir() / "recipe.txt") << kRecipe << std::endl))
            return fail("Could not write into the textures folder.");

        std::vector<const DiscTexture *> todo;
        for (const DiscTexture &t : textures)
        {
            const uintmax_t bytes = fs::file_size(madeFile(t), ec); // an error if missing or a folder
            // A map's or sheet's size is known (writeMap, writeSheet), so a cut-short one is made again.
            const size_t whole = t.palette.empty() ? 12 + t.indices.size() * kScale * kScale * 2
                                                   : 12 + 1024 + t.indices.size() + t.indices.size() * 16;
            bool bad = ec || bytes == 0 || (!t.indices.empty() && bytes != whole);
            if (!bad && !t.indices.empty())
            {
                char head[12] = {};
                std::ifstream(madeFile(t), std::ios::binary).read(head, sizeof head);
                const uint32_t dimensions[2] = {uint32_t(t.width), uint32_t(t.height)};
                bad = std::memcmp(head, t.palette.empty() ? "KZS1" : "KZM1", 4) != 0 ||
                      std::memcmp(head + 4, dimensions, sizeof dimensions) != 0;
            }
            if (bad)
                todo.push_back(&t);
        }
        if (!todo.empty())
        {
            fs::remove(hdTexturesDir() / "done.txt", ec); // not complete: the game leaves the pack alone meanwhile
            if (ec)
                return fail("Could not write into the textures folder: close the game and try again.");
            progress(0.015, "Getting the AI upscaler");
            if (std::string why; !aiUpscalerGet(&why))
                return fail(("Could not get the AI upscaler. " + (why.empty() ? std::string("(no reason given)") : why)).c_str());
        }
        const size_t total = textures.size();
        size_t done = total - todo.size(), failed = 0;
        const fs::path in = workDir() / "in", out = workDir() / "out";
        // The characters' pictures (no palette) take the light model, which keeps faces as they are; the rest the
        // detailed one. A batch is one run of the upscaler, so it holds one kind.
        const auto person = [](const DiscTexture *t) { return t->colours == 0; };
        std::stable_partition(todo.begin(), todo.end(), person);
        for (size_t first = 0, end = 0; first < todo.size(); first = end)
        {
            const bool people = person(todo[first]);
            for (end = first + 1; end < todo.size() && end < first + kBatch && person(todo[end]) == people; ++end)
            {
            }
            progress(0.02 + 0.98 * double(done) / double(total),
                     "Upscaling textures: " + std::to_string(done) + " of " + std::to_string(total));
            fs::remove_all(workDir(), ec);
            if (ec) // an old picture left in it could pass for this run's
                return fail("Could not clear the textures work folder: close anything using it and try again.");
            fs::create_directories(in, ec);
            fs::create_directories(out, ec);
            for (size_t i = first; i < end; ++i)
                if (!writeInput(*todo[i], in / (todo[i]->name + ".png")))
                    return fail("Could not write into the textures folder (is the disk full?).");
            const wchar_t *const model = people ? L"realesr-animevideov3" : L"realesrgan-x4plus";
            if (!aiUpscalerRun(L"-i " + q(in) + L" -o " + q(out) + L" -n " + model + L" -s 4 -f png") && first == 0 && fs::is_empty(out, ec)) // nothing at all came out
                return fail("Real-ESRGAN failed (it needs a Vulkan graphics driver).");
            for (size_t i = first; i < end; ++i, ++done)
                failed += !writeResult(*todo[i], out / (todo[i]->name + ".png"), madeFile(*todo[i]));
        }
        fs::remove_all(workDir(), ec);
        if (failed)
        {
            std::printf("%zu of %zu textures could not be made; run Make again to retry them.\n", failed, total);
            return 1;
        }
        std::ofstream marker(hdTexturesDir() / "done.txt");
        marker << kRecipe << "\n";
        marker.close();
        if (!marker)
            return fail("Could not write the textures' done mark: run Make again.");
        progress(1.0, "Done: " + std::to_string(total) + " textures");
        return 0;
    }

    void hdTexturesSetIso(const fs::path &iso) { g_iso = fs::absolute(iso); }

    void hdTexturesJobStart()
    {
        if (g_running)
            return;
        std::wstring self(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = GetModuleFileNameW(nullptr, self.data(), DWORD(self.size()));
            if (n && n < self.size())
            {
                self.resize(n);
                break;
            }
            if (!n || self.size() >= 32768)
            {
                g_failed = true;
                setMessage("Could not start the HD texture step.");
                return;
            }
            self.resize(self.size() * 2);
        }
        std::wstring cmd = L"\"" + self + L"\" --make-hd-textures --iso " + q(g_iso);
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE read = nullptr, write = nullptr;
        const auto failed = [](const char *why)
        {
            g_failed = true;
            setMessage(why);
        };
        if (!CreatePipe(&read, &write, &sa, 0))
            return failed("Could not start the HD texture step.");
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = write;
        si.hStdError = write;
        PROCESS_INFORMATION pi{};
        bool ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                                 exeDir().wstring().c_str(), &si, &pi);
        CloseHandle(write);
        // In a job before it runs: whatever it starts is in the job from birth, so Stop cannot miss a helper.
        HANDLE job = ok ? CreateJobObjectW(nullptr, nullptr) : nullptr;
        if (ok)
        {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            ok = job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li) &&
                 AssignProcessToJobObject(job, pi.hProcess);
            ok = ok && ResumeThread(pi.hThread) != DWORD(-1);
            if (!ok)
            {
                TerminateProcess(pi.hProcess, 1); // still suspended: it never ran
                CloseHandle(pi.hProcess);
            }
            CloseHandle(pi.hThread);
        }
        if (!ok)
        {
            if (job)
                CloseHandle(job);
            CloseHandle(read);
            return failed("Could not start the HD texture step.");
        }
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_childJob = job;
        }
        g_progress = 0.0;
        g_failed = false;
        g_running = true;
        setMessage("Starting");
        std::thread([read, proc = pi.hProcess]
                    {
            readLines(read);
            CloseHandle(read);
            WaitForSingleObject(proc, INFINITE);
            DWORD code = 1;
            GetExitCodeProcess(proc, &code);
            {
                std::lock_guard<std::mutex> lock(g_mu);
                CloseHandle(proc);
                CloseHandle(g_childJob);
                g_childJob = nullptr;
            }
            g_failed = code != 0;
            g_running = false; })
            .detach();
    }

    void hdTexturesJobStop()
    {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_childJob)
                TerminateJobObject(g_childJob, 1); // the step and its helpers
        }
        while (g_running) // the reader ends once both have closed the pipe
            Sleep(10);
    }

    bool hdTexturesJobRunning() { return g_running; }
    bool hdTexturesJobFailed() { return g_failed; }
    double hdTexturesJobProgress() { return g_progress; }
    std::string hdTexturesJobMessage()
    {
        std::lock_guard<std::mutex> lock(g_mu);
        return g_message;
    }
}
