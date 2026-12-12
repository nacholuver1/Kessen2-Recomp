// Sharper battle HUD frames (see ai_hud.h). Windows only: it runs tools as processes. The download and process code
// is the movie step's first recipe (2026-12-01), after Crimson Skies PC's src/common/ai_movies.cpp (our own MIT code,
// same author team).
#include "ai_hud.h"
#include "gs_pcsx2.h"
#include "settings.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI  // raylib's Rectangle
#define NOUSER // raylib's CloseWindow, ShowCursor, LoadImage
#include <windows.h>
#include <bcrypt.h>

#include "raylib.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        // Real-ESRGAN ncnn Vulkan v0.2.5.0 (program MIT; ncnn BSD-3-Clause; models BSD-3-Clause). The hash is our own
        // pin of the release asset (GitHub shows none for it), the same file Crimson Skies PC pins.
        constexpr const wchar_t *kEsrganUrl =
            L"https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip";
        constexpr const char *kEsrganSha256 = "abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d";
        constexpr int W = 512, H = 128, S = 4; // the HUD sheet and its upscale (kz_hud.h)
        constexpr size_t kSourceBytes = size_t(W) * H * 4, kGrayBytes = size_t(W) * S * H * S;
        constexpr char kMagic[8] = {'K', '2', 'H', 'U', 'D', '0', '0', '1'}; // change with the recipe

        fs::path hudDir() { return exeDir() / "hud"; }
        fs::path toolsDir() { return exeDir() / "tools" / "realesrgan"; }
        fs::path upscalerExe() { return toolsDir() / "realesrgan-ncnn-vulkan.exe"; }
        // The game, the launcher and --get-ai-hud can run at once: each keeps its scratch files to itself.
        std::wstring own() { return L"." + std::to_wstring(GetCurrentProcessId()); }

        bool complete(const fs::path &dir)
        {
            std::error_code ec;
            for (const char *f : {"realesrgan-ncnn-vulkan.exe", "models/realesrgan-x4plus-anime.param", "models/realesrgan-x4plus-anime.bin",
                                  "models/realesrgan-x4plus.param", "models/realesrgan-x4plus.bin",
                                  "models/realesr-animevideov3-x4.param", "models/realesr-animevideov3-x4.bin"}) // after the first pair: hd_textures
            {
                const uintmax_t bytes = fs::file_size(dir / f, ec); // an error for a folder or a missing file
                if (ec || bytes == 0)
                    return false;
            }
            return true;
        }

        std::atomic<bool> g_busy{false}, g_downloading{false}, g_stop{false};
        std::atomic<bool> g_haveFrames{false};
        std::mutex g_mutex; // g_message and g_job
        std::string g_message;
        HANDLE g_job = nullptr;

        void say(const std::string &m)
        {
            if (!m.empty())
                std::printf("[hud] %s\n", m.c_str());
            std::fflush(stdout);
            std::lock_guard<std::mutex> lock(g_mutex);
            g_message = m;
        }

        std::wstring q(const fs::path &p) { return L"\"" + p.wstring() + L"\""; }

        fs::path systemTool(const wchar_t *name)
        {
            wchar_t dir[MAX_PATH];
            const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
            return n ? fs::path(std::wstring(dir, n)) / name : fs::path(name);
        }

        // A program run hidden at low priority, its output thrown away; killed with this process (job object).
        bool runTool(const fs::path &exe, const std::wstring &args, const fs::path &cwd)
        {
            std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
            STARTUPINFOW si{};
            si.cb = sizeof si;
            si.dwFlags = STARTF_USESTDHANDLES;
            SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
            HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
            si.hStdOutput = nul;
            si.hStdError = nul;
            PROCESS_INFORMATION pi{};
            const bool ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                           CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED, nullptr,
                                           cwd.wstring().c_str(), &si, &pi);
            if (nul != INVALID_HANDLE_VALUE)
                CloseHandle(nul);
            if (!ok)
                return false;
            bool inJob = false;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_job)
                {
                    g_job = CreateJobObjectW(nullptr, nullptr);
                    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
                    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                    if (g_job && !SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof li))
                    {
                        CloseHandle(g_job);
                        g_job = nullptr;
                    }
                }
                // under the lock: aiHudShutdown sets g_stop, then ends the job's processes
                inJob = !g_stop && g_job && AssignProcessToJobObject(g_job, pi.hProcess);
            }
            DWORD code = 1;
            if (inJob)
            {
                if (ResumeThread(pi.hThread) == DWORD(-1))
                    TerminateProcess(pi.hProcess, 1); // never started: do not wait on a suspended one
                WaitForSingleObject(pi.hProcess, INFINITE);
                GetExitCodeProcess(pi.hProcess, &code);
            }
            else
                TerminateProcess(pi.hProcess, 1); // still suspended: it never runs
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return code == 0;
        }

        std::string sha256File(const fs::path &p)
        {
            std::ifstream f(p, std::ios::binary);
            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_HASH_HANDLE h = nullptr;
            if (!f || BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
                return {};
            std::string hex;
            if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0)
            {
                std::vector<char> buf(1 << 20);
                while (f.read(buf.data(), std::streamsize(buf.size())) || f.gcount() > 0)
                    BCryptHashData(h, reinterpret_cast<PUCHAR>(buf.data()), ULONG(f.gcount()), 0);
                uint8_t d[32];
                if (BCryptFinishHash(h, d, sizeof d, 0) == 0)
                    for (uint8_t b : d)
                    {
                        char x[3];
                        std::snprintf(x, sizeof x, "%02x", b);
                        hex += x;
                    }
                BCryptDestroyHash(h);
            }
            BCryptCloseAlgorithmProvider(alg, 0);
            return hex;
        }

        // Real-ESRGAN's program, downloaded (Windows' own curl) and unpacked (Windows' own tar) when missing.
        bool getUpscaler()
        {
            std::error_code ec;
            if (complete(toolsDir()))
                return true;
            // Unpacked beside the real folder and renamed into place whole: a stopped run leaves nothing that looks installed.
            const fs::path tools = toolsDir().parent_path();
            const fs::path zip = tools / (L"realesrgan" + own() + L".zip");
            const fs::path part = tools / (L"realesrgan" + own() + L".part");
            fs::create_directories(part, ec);
            const auto fail = [&](const char *why) {
                fs::remove(zip, ec);
                fs::remove_all(part, ec);
                say(why);
                return false;
            };
            say("Downloading Real-ESRGAN (45 MB)");
            std::error_code toolEc;
            if (!fs::exists(systemTool(L"curl.exe"), toolEc) || !fs::exists(systemTool(L"tar.exe"), toolEc))
                return fail("This PC has no curl.exe or tar.exe (Wine/Proton does not ship them): "
                            "download the Battle HUD frames on a Windows PC, or switch the Battle HUD row to off.");
            if (!runTool(systemTool(L"curl.exe"), L"-L --fail --silent -o " + q(zip) + L" " + kEsrganUrl, exeDir()))
                return fail("Could not download Real-ESRGAN (no internet connection?).");
            if (sha256File(zip) != kEsrganSha256)
                return fail("The Real-ESRGAN download did not match its checksum: not used.");
            if (!runTool(systemTool(L"tar.exe"), L"-xf " + q(zip) + L" -C " + q(part), exeDir()) || !complete(part))
                return fail("Could not unpack Real-ESRGAN.");
            // One run publishes at a time, so none removes what another has just put there.
            const HANDLE publish = CreateMutexW(nullptr, FALSE, L"Local\\KessenIIHudUpscaler");
            DWORD waited = publish ? WAIT_TIMEOUT : WAIT_FAILED;
            for (int i = 0; i < 600 && waited == WAIT_TIMEOUT && !g_stop; ++i) // in short steps: shutdown waits for this thread
                waited = WaitForSingleObject(publish, 100);
            const bool mine = waited == WAIT_OBJECT_0 || waited == WAIT_ABANDONED;
            if (mine && !g_stop && !complete(toolsDir())) // another run may have finished first
            {
                fs::remove_all(toolsDir(), ec);
                fs::rename(part, toolsDir(), ec);
            }
            if (mine)
                ReleaseMutex(publish);
            if (publish)
                CloseHandle(publish);
            fs::remove(zip, ec);
            fs::remove_all(part, ec);
            if (!complete(toolsDir()))
            {
                say("Could not put Real-ESRGAN into the tools folder.");
                return false;
            }
            say("");
            return true;
        }

        bool readFile(const fs::path &p, void *out, size_t bytes, const char *magic = nullptr)
        {
            std::ifstream f(p, std::ios::binary);
            char head[sizeof kMagic];
            if (magic && (!f.read(head, sizeof head) || std::memcmp(head, magic, sizeof head) != 0))
                return false;
            return bool(f.read(static_cast<char *>(out), std::streamsize(bytes))) && f.peek() == EOF;
        }

        // Whole or not at all: written beside the file, then renamed over it.
        bool writeFile(const fs::path &p, const std::vector<std::pair<const void *, size_t>> &parts)
        {
            fs::path tmp = p; // never through a narrow string: the folder's name may not fit the code page
            tmp += own() + L".tmp";
            std::error_code ec;
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                for (const auto &[data, bytes] : parts)
                    f.write(static_cast<const char *>(data), std::streamsize(bytes));
                f.flush();
                if (!f)
                    ec = std::make_error_code(std::errc::io_error);
            }
            if (!ec)
                fs::rename(tmp, p, ec);
            if (!ec)
                return true;
            fs::remove(tmp, ec);
            return false;
        }

        // The reference (RGBA, 512x128) through the upscaler; its brightness (2048x512) saved and handed over.
        bool makeFrames(const std::vector<uint32_t> &source, bool *saved = nullptr)
        {
            std::error_code ec;
            fs::create_directories(hudDir(), ec);
            // Transparent texels take their neighbours' colour first, so the upscaler sees no black fringe.
            std::vector<uint8_t> rgb(size_t(W) * H * 3), known(size_t(W) * H);
            for (int i = 0; i < W * H; ++i)
            {
                for (int c = 0; c < 3; ++c)
                    rgb[size_t(i) * 3 + c] = uint8_t(source[i] >> (8 * c));
                known[i] = (source[i] >> 24) != 0;
            }
            for (int pass = 0; pass < 6; ++pass)
            {
                std::vector<uint8_t> next = known;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                    {
                        const int i = y * W + x;
                        if (known[i])
                            continue;
                        int sum[3] = {}, n = 0;
                        for (const int j : {y * W + (x + W - 1) % W, y * W + (x + 1) % W, ((y + H - 1) % H) * W + x, ((y + 1) % H) * W + x})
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
            const fs::path in = hudDir() / (L"in" + own() + L".png"), out = hudDir() / (L"out" + own() + L".png");
            const Image picture{rgb.data(), W, H, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8};
            int bytes = 0;
            unsigned char *png = ExportImageToMemory(picture, ".png", &bytes);
            const bool written = png && writeFile(in, {{png, size_t(bytes)}});
            MemFree(png);
            if (!written)
            {
                say("Could not write into the hud folder.");
                return false;
            }
            fs::remove(out, ec);
            if (!runTool(upscalerExe(), L"-i " + q(in) + L" -o " + q(out) + L" -n realesrgan-x4plus-anime -s 4", toolsDir()))
            {
                fs::remove(in, ec);
                fs::remove(out, ec);
                say("Real-ESRGAN failed (it needs a Vulkan graphics driver).");
                return false;
            }
            std::vector<unsigned char> file;
            {
                std::ifstream f(out, std::ios::binary);
                file.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            }
            Image up = file.empty() ? Image{} : LoadImageFromMemory(".png", file.data(), int(file.size()));
            fs::remove(in, ec);
            fs::remove(out, ec);
            if (!up.data || up.width != W * S || up.height != H * S)
            {
                UnloadImage(up);
                say("Real-ESRGAN gave no picture of the expected size.");
                return false;
            }
            ImageFormat(&up, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            const uint8_t *px = static_cast<const uint8_t *>(up.data);
            std::vector<uint8_t> gray(kGrayBytes);
            for (size_t i = 0; i < kGrayBytes; ++i)
                gray[i] = uint8_t((px[i * 4] * 3 + px[i * 4 + 1] * 6 + px[i * 4 + 2]) / 10);
            UnloadImage(up);
            const bool kept = writeFile(hudDir() / "frames.bin", {{kMagic, sizeof kMagic}, {source.data(), kSourceBytes}, {gray.data(), gray.size()}});
            if (saved)
                *saved = kept;
            say(kept ? "" : "Could not save hud\\frames.bin: the frames are made again next time.");
            setGsHudFrames(gray.data(), source.data());
            g_haveFrames = true;
            return true;
        }
    }

    bool aiUpscalerGet() { return getUpscaler(); }

    bool aiUpscalerRun(const std::wstring &args) { return runTool(upscalerExe(), args, toolsDir()); }

    bool aiHudToolPresent()
    {
        return complete(toolsDir());
    }

    void aiHudLoad()
    {
        std::vector<uint8_t> all(kSourceBytes + kGrayBytes);
        if (!readFile(hudDir() / "frames.bin", all.data(), all.size(), kMagic))
            return;
        std::vector<uint32_t> source(size_t(W) * H);
        std::memcpy(source.data(), all.data(), kSourceBytes);
        setGsHudFrames(all.data() + kSourceBytes, source.data());
        g_haveFrames = true;
        std::printf("[hud] upscaled frames loaded\n");
    }

    void aiHudFrame()
    {
        // The reference is taken only with the upscaler here: without it the frames stay the game's own, enlarged.
        if (g_busy || g_haveFrames)
            return;
        // Looked again now and then: the launcher's download can finish after the game has started.
        static bool tool = false;
        static int wait = 0;
        if (!tool && --wait < 0)
            tool = aiHudToolPresent(), wait = 300;
        if (!tool)
            return;
        static std::vector<uint32_t> source(size_t(W) * H); // main thread only
        if (!takeGsHudSource(source.data()))
            return;
        g_busy = true;
        std::thread([source = source] {
            std::error_code ec;
            fs::create_directories(hudDir(), ec);
            writeFile(hudDir() / "source.bin", {{source.data(), kSourceBytes}});
            // One more try after a moment (a busy graphics card); after that the next start asks again.
            bool made = makeFrames(source);
            for (int i = 0; !made && i < 500 && !g_stop; ++i)
                Sleep(10);
            if (!made && !g_stop)
                made = makeFrames(source);
            if (made)
                std::printf("[hud] upscaled frames made\n");
            g_busy = false;
        }).detach();
    }

    int aiHudGet()
    {
        std::printf("progress 0.1 Getting the HUD upscaler\n");
        std::fflush(stdout);
        if (!getUpscaler())
            return 1;
        std::vector<uint32_t> source(size_t(W) * H);
        if (!readFile(hudDir() / "source.bin", source.data(), kSourceBytes))
        {
            std::printf("[hud] upscaler ready: the frames are made the first time a battle shows them.\n");
            return 0;
        }
        bool saved = false; // this process ends: frames that were not saved are lost
        if (!makeFrames(source, &saved) || !saved)
            return 1;
        std::printf("[hud] upscaled frames made\n");
        return 0;
    }

    void aiHudDownloadStart()
    {
        if (g_busy)
            return;
        g_busy = true;
        g_downloading = true;
        std::thread([] {
            getUpscaler();
            g_downloading = false;
            g_busy = false;
        }).detach();
    }

    bool aiHudDownloading() { return g_downloading; }

    std::string aiHudMessage()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_message;
    }

    void aiHudShutdown()
    {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_stop = true;
            if (g_job)
                TerminateJobObject(g_job, 1);
        }
        while (g_busy) // its tool is gone, so this is short
            Sleep(10);
    }
}
