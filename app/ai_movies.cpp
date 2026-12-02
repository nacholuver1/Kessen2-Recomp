// AI-upscaled movies: the making step and the launcher's child-process job (see ai_movies.h). Windows only: it runs
// tools as processes. After Crimson Skies PC's src/common/ai_movies.cpp (our own MIT code, same author team).
#include "ai_movies.h"
#include "settings.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        // Real-ESRGAN ncnn Vulkan v0.2.5.0 (program MIT; ncnn BSD-3-Clause). The hash is our own pin of the
        // release asset (GitHub shows none for it), the same file Crimson Skies PC pins.
        constexpr const char *kEsrganUrl =
            "https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip";
        constexpr const char *kEsrganSha256 = "abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d";
        constexpr const char *kRecipe = "1: realesr-animevideov3 x2, h264_mf 8M";
        constexpr uint32_t kChunk = 300; // frames upscaled at a time: bounds the disk the step needs
        constexpr uint32_t kSector = 2048;

        struct Movie
        {
            uint32_t lbn = 0;     // first sector on the disc: what the game's sceCdStStart names
            uint32_t sectors = 0;
        };

        fs::path workDir() { return exeDir() / "movies" / "work"; }
        fs::path toolsDir() { return exeDir() / "tools" / "realesrgan"; }

        void say(const char *fmt, ...)
        {
            char b[512];
            va_list a;
            va_start(a, fmt);
            std::vsnprintf(b, sizeof b, fmt, a);
            va_end(a);
            std::printf("%s\n", b);
            std::fflush(stdout);
        }

        void progress(double f, const char *fmt, ...)
        {
            char b[400];
            va_list a;
            va_start(a, fmt);
            std::vsnprintf(b, sizeof b, fmt, a);
            va_end(a);
            std::printf("progress %.4f %s\n", std::clamp(f, 0.0, 1.0), b);
            std::fflush(stdout);
        }

        // Every MPEG program stream on the disc: a 2048-byte sector that opens with a pack header followed by a
        // system header starts one; it runs while packs keep coming (the game's are 16 KB apart) and stops at the
        // next start. 85 on the US disc, all in LINKDATA.ANS and LINKDATA.CNS.
        std::vector<Movie> findMovies(const fs::path &iso, std::string &error)
        {
            std::vector<Movie> movies;
            std::ifstream f(iso, std::ios::binary);
            if (!f)
            {
                error = "Could not open the disc image.";
                return movies;
            }
            std::vector<uint32_t> packs, starts;
            std::vector<char> buf(kSector * 512);
            for (uint32_t lba = 0;;)
            {
                f.read(buf.data(), std::streamsize(buf.size()));
                const size_t got = size_t(f.gcount()) / kSector;
                if (!got)
                    break;
                for (size_t i = 0; i < got; ++i)
                {
                    const auto *s = reinterpret_cast<const uint8_t *>(buf.data() + i * kSector);
                    if (s[0] != 0 || s[1] != 0 || s[2] != 1 || s[3] != 0xBA || (s[4] & 0xC0) != 0x40)
                        continue; // MPEG-2 pack headers only
                    packs.push_back(lba + uint32_t(i));
                    const size_t sys = 14 + (s[13] & 7);
                    if (s[sys] == 0 && s[sys + 1] == 0 && s[sys + 2] == 1 && s[sys + 3] == 0xBB)
                        starts.push_back(lba + uint32_t(i));
                }
                lba += uint32_t(got);
                if (got < 512)
                    break;
            }
            size_t p = 0;
            for (size_t i = 0; i < starts.size(); ++i)
            {
                const uint32_t next = i + 1 < starts.size() ? starts[i + 1] : UINT32_MAX;
                while (p < packs.size() && packs[p] < starts[i])
                    ++p;
                uint32_t last = starts[i];
                for (; p + 1 < packs.size() && packs[p + 1] < next && packs[p + 1] - packs[p] <= 64; ++p)
                    last = packs[p + 1];
                const uint32_t end = std::min<uint64_t>(next, uint64_t(last) + 8);
                movies.push_back({starts[i], end - starts[i]});
            }
            if (movies.empty())
                error = "No movies found on the disc image.";
            return movies;
        }

        std::wstring wide(const std::string &s)
        {
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
            std::wstring w(size_t(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
            return w;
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
            static HANDLE job = []
            {
                HANDLE j = CreateJobObjectW(nullptr, nullptr);
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
                li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                if (j)
                    SetInformationJobObject(j, JobObjectExtendedLimitInformation, &li, sizeof li);
                return j;
            }();
            std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
            STARTUPINFOW si{sizeof si};
            si.dwFlags = STARTF_USESTDHANDLES;
            SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
            HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
            si.hStdInput = nullptr;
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
            if (job)
                AssignProcessToJobObject(job, pi.hProcess);
            ResumeThread(pi.hThread);
            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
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
        fs::path getUpscaler()
        {
            const fs::path exe = toolsDir() / "realesrgan-ncnn-vulkan.exe";
            std::error_code ec;
            if (fs::exists(exe, ec))
                return exe;
            fs::create_directories(toolsDir(), ec);
            const fs::path zip = toolsDir().parent_path() / "realesrgan.zip";
            progress(0.0, "Downloading Real-ESRGAN (45 MB)");
            if (!runTool(systemTool(L"curl.exe"), L"-L --fail --silent -o " + q(zip) + L" " + wide(kEsrganUrl), exeDir()))
            {
                say("Could not download Real-ESRGAN (no internet connection?).");
                fs::remove(zip, ec);
                return {};
            }
            if (sha256File(zip) != kEsrganSha256)
            {
                say("The Real-ESRGAN download did not match its checksum: not used.");
                fs::remove(zip, ec);
                return {};
            }
            const bool ok = runTool(systemTool(L"tar.exe"), L"-xf " + q(zip) + L" -C " + q(toolsDir()), exeDir());
            fs::remove(zip, ec);
            if (!ok || !fs::exists(exe, ec))
            {
                say("Could not unpack Real-ESRGAN.");
                return {};
            }
            return exe;
        }

        size_t countFiles(const fs::path &dir)
        {
            std::error_code ec;
            size_t n = 0;
            for (auto &e : fs::directory_iterator(dir, ec))
                n += e.is_regular_file();
            return n;
        }

        bool copyMovie(const fs::path &iso, const Movie &m, const fs::path &out)
        {
            std::ifstream in(iso, std::ios::binary);
            std::ofstream o(out, std::ios::binary | std::ios::trunc);
            in.seekg(std::streamoff(m.lbn) * kSector);
            std::vector<char> buf(kSector * 512);
            for (uint64_t left = uint64_t(m.sectors) * kSector; left && in;)
            {
                const size_t n = size_t(std::min<uint64_t>(left, buf.size()));
                in.read(buf.data(), std::streamsize(n));
                o.write(buf.data(), in.gcount());
                left -= uint64_t(in.gcount());
                if (size_t(in.gcount()) != n)
                    return false;
            }
            return bool(o);
        }

        // One movie: frames out of the disc's stream, upscaled a chunk at a time into H.264 parts, the parts joined,
        // renamed into movies\ai only when whole.
        bool makeMovie(const fs::path &iso, const Movie &m, const fs::path &ffmpeg, const fs::path &upscaler,
                       const std::function<void(double)> &part)
        {
            std::error_code ec;
            fs::remove_all(workDir(), ec);
            const fs::path in = workDir() / "in", chunk = workDir() / "chunk", up = workDir() / "up";
            for (const fs::path &d : {in, chunk, up})
                fs::create_directories(d, ec);
            const fs::path pss = workDir() / "movie.pss";
            if (!copyMovie(iso, m, pss))
            {
                say("Could not read movie %u from the disc image.", m.lbn);
                return false;
            }
            if (!runTool(ffmpeg, L"-v error -i " + q(pss) + L" -an -fps_mode passthrough " + q(in / "%06d.png"), workDir()))
            {
                say("FFmpeg could not decode movie %u.", m.lbn);
                return false;
            }
            fs::remove(pss, ec);
            const uint32_t frames = uint32_t(countFiles(in));
            if (!frames)
            {
                say("Movie %u gave no frames.", m.lbn);
                return false;
            }
            part(0.05);
            std::ofstream list(workDir() / "parts.txt", std::ios::trunc);
            for (uint32_t first = 1, n = 0; first <= frames; first += kChunk, ++n)
            {
                const uint32_t last = std::min(frames, first + kChunk - 1);
                fs::remove_all(chunk, ec);
                fs::remove_all(up, ec);
                fs::create_directories(chunk, ec);
                fs::create_directories(up, ec);
                for (uint32_t i = first; i <= last; ++i)
                {
                    wchar_t name[16];
                    std::swprintf(name, 16, L"%06u.png", i);
                    fs::rename(in / name, chunk / name, ec);
                    if (ec)
                        return false;
                }
                if (!runTool(upscaler, L"-i " + q(chunk) + L" -o " + q(up) + L" -n realesr-animevideov3 -s 2 -f png",
                             upscaler.parent_path()) ||
                    countFiles(up) != last - first + 1)
                {
                    say("Real-ESRGAN failed on movie %u (it needs a Vulkan graphics driver).", m.lbn);
                    return false;
                }
                wchar_t name[32];
                std::swprintf(name, 32, L"part%04u.mp4", n);
                if (!runTool(ffmpeg, L"-v error -y -framerate 30 -start_number " + std::to_wstring(first) + L" -i " +
                                         q(up / "%06d.png") +
                                         L" -c:v h264_mf -b:v 8M -rate_control quality -quality 80 -pix_fmt nv12 " +
                                         q(workDir() / name),
                             workDir()))
                {
                    say("FFmpeg could not encode movie %u (Windows' H.264 encoder, Media Foundation, is needed).", m.lbn);
                    return false;
                }
                list << "file '" << fs::path(name).string() << "'\n";
                part(0.05 + 0.95 * double(last) / frames);
            }
            list.close();
            const fs::path joined = workDir() / "joined.mp4";
            if (!runTool(ffmpeg, L"-v error -y -f concat -safe 0 -i parts.txt -c copy " + q(joined), workDir()))
            {
                say("FFmpeg could not join the parts of movie %u.", m.lbn);
                return false;
            }
            fs::create_directories(aiMoviesDir(), ec);
            fs::rename(joined, aiMoviesDir() / (std::to_string(m.lbn) + ".mp4"), ec);
            if (ec)
            {
                say("Could not write movie %u into movies\\ai.", m.lbn);
                return false;
            }
            fs::remove_all(workDir(), ec);
            return true;
        }

        std::string readLine(const fs::path &p)
        {
            std::ifstream f(p);
            std::string line;
            std::getline(f, line);
            return line;
        }

        // ---- launcher job ----
        std::mutex g_mu;
        HANDLE g_child = nullptr;
        std::atomic<bool> g_running{false}, g_failed{false};
        std::atomic<double> g_progress{0.0};
        std::string g_message;
        fs::path g_iso;

        void setMessage(const std::string &m)
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_message = m;
        }

        // The child's lines: "progress <f> <text>" moves the bar, any other line is a message to show.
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
                    else if (!line.empty() && line[0] != '[')
                        setMessage(line);
                }
            }
        }
    }

    fs::path aiMoviesDir() { return exeDir() / "movies" / "ai"; }

    bool aiMoviesMade() { return readLine(aiMoviesDir() / "done.txt") == kRecipe; }

    int aiMoviesMake(const fs::path &iso)
    {
        std::error_code ec;
        const fs::path ffmpeg = exeDir() / "ffmpeg.exe";
        if (!fs::exists(ffmpeg, ec))
        {
            say("ffmpeg.exe is missing next to kessen2.exe: unpack the release again.");
            return 1;
        }
        if (aiMoviesMade())
        {
            progress(1.0, "Already made");
            return 0;
        }
        progress(0.0, "Finding the movies on the disc");
        std::string error;
        const std::vector<Movie> movies = findMovies(iso, error);
        if (movies.empty())
        {
            say("%s", error.c_str());
            return 1;
        }
        // A different recipe makes them all again; made movies are kept, so a stopped run carries on.
        if (readLine(aiMoviesDir() / "recipe.txt") != kRecipe)
        {
            fs::remove_all(aiMoviesDir(), ec);
            fs::create_directories(aiMoviesDir(), ec);
            std::ofstream(aiMoviesDir() / "recipe.txt") << kRecipe << "\n";
        }
        uint64_t total = 0, done = 0;
        for (const Movie &m : movies)
            total += m.sectors;
        const fs::path upscaler = getUpscaler();
        if (upscaler.empty())
            return 1;
        int failed = 0, index = 0;
        for (const Movie &m : movies)
        {
            ++index;
            if (fs::exists(aiMoviesDir() / (std::to_string(m.lbn) + ".mp4"), ec))
            {
                done += m.sectors;
                continue;
            }
            const bool ok = makeMovie(iso, m, ffmpeg, upscaler, [&](double f)
                                      { progress(double(done + uint64_t(f * m.sectors)) / double(total),
                                                 "Upscaling movie %d of %zu", index, movies.size()); });
            failed += !ok;
            done += m.sectors;
        }
        fs::remove_all(workDir(), ec);
        if (failed)
        {
            say("%d of %zu movies could not be made; run Make again to retry them.", failed, movies.size());
            return 1;
        }
        std::ofstream(aiMoviesDir() / "done.txt") << kRecipe << "\n";
        progress(1.0, "Done: %zu movies", movies.size());
        return 0;
    }

    void aiMoviesSetIso(const fs::path &iso) { g_iso = fs::absolute(iso); }

    void aiMoviesJobStart()
    {
        if (g_running)
            return;
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" --make-ai-movies --iso " + q(g_iso);
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE read = nullptr, write = nullptr;
        if (!CreatePipe(&read, &write, &sa, 0))
            return;
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{sizeof si};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = write;
        si.hStdError = write;
        PROCESS_INFORMATION pi{};
        const bool ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                       exeDir().wstring().c_str(), &si, &pi);
        CloseHandle(write);
        if (!ok)
        {
            CloseHandle(read);
            g_failed = true;
            setMessage("Could not start the AI step.");
            return;
        }
        CloseHandle(pi.hThread);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_child = pi.hProcess;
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
                g_child = nullptr;
            }
            g_failed = code != 0;
            g_running = false; })
            .detach();
    }

    void aiMoviesJobStop()
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_child)
            TerminateProcess(g_child, 1); // its tools go with it (job object)
    }

    bool aiMoviesJobRunning() { return g_running; }
    bool aiMoviesJobFailed() { return g_failed; }
    double aiMoviesJobProgress() { return g_progress; }
    std::string aiMoviesJobMessage()
    {
        std::lock_guard<std::mutex> lock(g_mu);
        return g_message;
    }
}
