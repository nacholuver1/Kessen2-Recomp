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
        constexpr const char *kRecipe = "2: realesrgan-x4plus x4, wrap pad 8, alpha bilinear, originals where grain is lost";
        constexpr int kPad = 8, kScale = 4, kBatch = 32;
        constexpr size_t kMaxTexels = size_t(128) << 20; // all wanted textures together; the US disc has about a quarter

        fs::path replacementsDir() { return hdTexturesDir() / "replacements"; }
        fs::path workDir() { return hdTexturesDir() / "work"; }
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

        // What the upscaler gets: the colours alone, transparent texels filled from their neighbours (else a dark
        // fringe), with a wrapped border so textures that repeat keep matching edges.
        bool writeInput(const DiscTexture &t, const fs::path &out)
        {
            const int w = t.width, h = t.height;
            std::vector<uint8_t> rgb(size_t(w) * h * 3), known(size_t(w) * h);
            for (int i = 0; i < w * h; ++i)
            {
                std::memcpy(&rgb[size_t(i) * 3], &t.rgba[size_t(i) * 4], 3);
                known[i] = t.rgba[size_t(i) * 4 + 3] != 0;
            }
            for (int pass = 0; pass < 6; ++pass)
            {
                std::vector<uint8_t> next = known;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                    {
                        const int i = y * w + x;
                        if (known[i])
                            continue;
                        int sum[3] = {}, n = 0;
                        for (const int j : {y * w + (x + w - 1) % w, y * w + (x + 1) % w, ((y + h - 1) % h) * w + x, ((y + 1) % h) * w + x})
                            if (known[j])
                            {
                                for (int c = 0; c < 3; ++c)
                                    sum[c] += rgb[size_t(j) * 3 + c];
                                ++n;
                            }
                        if (!n)
                            continue;
                        for (int c = 0; c < 3; ++c)
                            rgb[size_t(i) * 3 + c] = uint8_t(sum[c] / n);
                        next[i] = 1;
                    }
                known = std::move(next);
            }
            const int pw = w + 2 * kPad, ph = h + 2 * kPad;
            std::vector<uint8_t> padded(size_t(pw) * ph * 3);
            for (int y = 0; y < ph; ++y)
                for (int x = 0; x < pw; ++x)
                    std::memcpy(&padded[(size_t(y) * pw + x) * 3],
                                &rgb[(size_t((y - kPad + 4 * h) % h) * w + size_t((x - kPad + 4 * w) % w)) * 3], 3);
            return writePng(out, padded, pw, ph, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
        }

        // Fine grain (grass, earth, sand) looks like noise to the upscaler, which wipes it flat. Compared: how far the
        // visible texels stand out from their 3x3 neighbourhood, in the original and in the 4x picture shrunk back.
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
            const auto grain = [&](const std::vector<float> &v, int x, int y)
            {
                float sum = 0.0f;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const size_t j = size_t((y + dy + h) % h) * w + size_t((x + dx + w) % w);
                        if (t.rgba[j * 4 + 3] != 0) // hidden colours are not part of the picture
                            sum += v[j], ++n;
                    }
                return v[size_t(y) * w + x] - sum / float(n); // n >= 1: the centre is visible
            };
            double a = 0.0, b = 0.0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (t.rgba[(size_t(y) * w + x) * 4 + 3] != 0)
                    {
                        const double ga = grain(before, x, y), gb = grain(after, x, y);
                        a += ga * ga;
                        b += gb * gb;
                    }
            return b < 0.25 * a; // squares: under half the grain
        }

        // The upscaled colours with the border cut off, and the original transparency enlarged smoothly; or the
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
            const auto alpha = [&](int x, int y)
            {
                return float(t.rgba[(size_t(std::clamp(y, 0, t.height - 1)) * t.width + std::clamp(x, 0, t.width - 1)) * 4 + 3]);
            };
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const size_t i = (size_t(y) * w + x) * 4;
                    std::memcpy(&px[i], src + (size_t(y + kPad * kScale) * up.width + x + kPad * kScale) * 4, 3);
                    const float u = (x + 0.5f) / kScale - 0.5f, v = (y + 0.5f) / kScale - 0.5f;
                    const int x0 = int(u + 1.0f) - 1, y0 = int(v + 1.0f) - 1; // floor: u, v are above -1
                    const float fx = u - x0, fy = v - y0;
                    const float a = (alpha(x0, y0) * (1 - fx) + alpha(x0 + 1, y0) * fx) * (1 - fy) +
                                    (alpha(x0, y0 + 1) * (1 - fx) + alpha(x0 + 1, y0 + 1) * fx) * fy;
                    px[i + 3] = uint8_t(a + 0.5f);
                }
            UnloadImage(up);
            if (grainLost(t, px))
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
            if (ec)
                return fail("Could not replace the old HD textures: close the game and try again.");
        }
        fs::create_directories(replacementsDir(), ec);
        if (!(std::ofstream(hdTexturesDir() / "recipe.txt") << kRecipe << std::endl))
            return fail("Could not write into the textures folder.");

        std::vector<const DiscTexture *> todo;
        for (const DiscTexture &t : textures)
        {
            const uintmax_t bytes = fs::file_size(replacementsDir() / (t.name + ".png"), ec); // an error if missing or a folder
            if (ec || bytes == 0)
                todo.push_back(&t);
        }
        if (!todo.empty())
        {
            fs::remove(hdTexturesDir() / "done.txt", ec); // not complete: the game leaves the pack alone meanwhile
            if (ec)
                return fail("Could not write into the textures folder: close the game and try again.");
            progress(0.015, "Getting the AI upscaler");
            if (!aiUpscalerGet())
                return fail("Could not get the AI upscaler (no internet connection?).");
        }
        const size_t total = textures.size();
        size_t done = total - todo.size(), failed = 0;
        const fs::path in = workDir() / "in", out = workDir() / "out";
        for (size_t first = 0; first < todo.size(); first += kBatch)
        {
            const size_t end = std::min(first + kBatch, todo.size());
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
            if (!aiUpscalerRun(L"-i " + q(in) + L" -o " + q(out) + L" -n realesrgan-x4plus -s 4 -f png") && first == 0 && fs::is_empty(out, ec)) // nothing at all came out
                return fail("Real-ESRGAN failed (it needs a Vulkan graphics driver).");
            for (size_t i = first; i < end; ++i, ++done)
                failed += !writeResult(*todo[i], out / (todo[i]->name + ".png"), replacementsDir() / (todo[i]->name + ".png"));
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
