// Sharper movies: the making step and the launcher's child-process job (see ai_movies.h). Windows only: it runs
// FFmpeg as a process. After Crimson Skies PC's src/common/ai_movies.cpp (our own MIT code, same author team).
// The names say "AI" because the first recipe was an AI upscaler (2026-12-01); the settings key, the option and the
// folder keep them.
#include "ai_movies.h"
#include "settings.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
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
        // Faithful to the disc (user, 2026-12-09: sharper, not modern): MPEG block edges softened a little, a clean resize
        // to twice the size and moderate contrast-adaptive sharpening. No model, no denoising: grain and texture stay.
        // The source is progressive (checked on the opening movie). Change kRecipe with the filter.
        constexpr const char *kRecipe = "2: deblock weak, lanczos x2, cas 0.6, h264_mf 8M";
        constexpr const wchar_t *kFilter = L"deblock=filter=weak:block=8,scale=iw*2:ih*2:flags=lanczos,cas=0.6";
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

        std::wstring q(const fs::path &p) { return L"\"" + p.wstring() + L"\""; }

        // A program run hidden at low priority, its output thrown away; killed with this process (job object).
        bool runTool(const fs::path &exe, const std::wstring &args, const fs::path &cwd)
        {
            static HANDLE job = []
            {
                HANDLE j = CreateJobObjectW(nullptr, nullptr);
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
                li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                if (j && !SetInformationJobObject(j, JobObjectExtendedLimitInformation, &li, sizeof li))
                {
                    CloseHandle(j);
                    j = nullptr;
                }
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
            // Only run it if it dies with us: otherwise it could write movies\work after the lock is released.
            if (!job || !AssignProcessToJobObject(job, pi.hProcess))
            {
                TerminateProcess(pi.hProcess, 1); // still suspended: it never runs
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return false;
            }
            ResumeThread(pi.hThread);
            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return code == 0;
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

        // One movie: out of the disc's stream, filtered and encoded in one pass (every frame kept: the player counts
        // them), renamed into movies\ai only when whole.
        bool makeMovie(const fs::path &iso, const Movie &m, const fs::path &ffmpeg)
        {
            std::error_code ec;
            fs::remove_all(workDir(), ec);
            fs::create_directories(workDir(), ec);
            const fs::path pss = workDir() / "movie.pss", out = workDir() / "movie.mp4";
            if (!copyMovie(iso, m, pss))
            {
                say("Could not read movie %u from the disc image.", m.lbn);
                return false;
            }
            if (!runTool(ffmpeg, L"-v error -xerror -abort_on empty_output -y -i " + q(pss) + L" -an -fps_mode passthrough -vf " + kFilter +
                                     L" -c:v h264_mf -b:v 8M -rate_control quality -quality 80 -pix_fmt nv12 " + q(out),
                         workDir()))
            {
                say("FFmpeg could not make movie %u (Windows' H.264 encoder, Media Foundation, is needed).", m.lbn);
                return false;
            }
            fs::create_directories(aiMoviesDir(), ec);
            fs::rename(out, aiMoviesDir() / (std::to_string(m.lbn) + ".mp4"), ec);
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

    bool aiMoviesCurrent() { return readLine(aiMoviesDir() / "recipe.txt") == kRecipe; }

    int aiMoviesMake(const fs::path &iso)
    {
        std::error_code ec;
        const fs::path ffmpeg = exeDir() / "ffmpeg.exe";
        if (!fs::exists(ffmpeg, ec))
        {
            say("ffmpeg.exe is missing next to kessen2.exe: unpack the release again.");
            return 1;
        }
        // One maker at a time per install (the launcher and --make-ai-movies can overlap): both would use movies\work.
        // A file nobody else can open while this process holds it; gone when the process ends.
        fs::create_directories(exeDir() / "movies", ec);
        if (CreateFileW((exeDir() / "movies" / "make.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                        FILE_FLAG_DELETE_ON_CLOSE, nullptr) == INVALID_HANDLE_VALUE)
        {
            say("The movies are already being made (or the movies folder cannot be written).");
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
            // An old movie left behind (open elsewhere) would be skipped below as made: stop instead.
            fs::remove_all(aiMoviesDir(), ec);
            const bool purged = !ec;
            fs::create_directories(aiMoviesDir(), ec);
            if (!purged || !(std::ofstream(aiMoviesDir() / "recipe.txt") << kRecipe << std::endl))
            {
                say("Could not replace the old movies in movies\\ai: close anything using them and try again.");
                return 1;
            }
        }
        uint64_t total = 0, done = 0;
        for (const Movie &m : movies)
            total += m.sectors;
        int failed = 0, index = 0;
        for (const Movie &m : movies)
        {
            ++index;
            if (fs::exists(aiMoviesDir() / (std::to_string(m.lbn) + ".mp4"), ec))
            {
                done += m.sectors;
                continue;
            }
            progress(double(done) / double(total), "Sharpening movie %d of %zu", index, movies.size());
            const bool ok = makeMovie(iso, m, ffmpeg);
            failed += !ok;
            done += m.sectors;
        }
        fs::remove_all(workDir(), ec);
        if (failed)
        {
            say("%d of %zu movies could not be made; run Make again to retry them.", failed, movies.size());
            return 1;
        }
        std::ofstream marker(aiMoviesDir() / "done.txt");
        marker << kRecipe << "\n";
        marker.close();
        if (!marker)
        {
            say("Could not write movies\\ai\\done.txt: run Make again.");
            return 1;
        }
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
            setMessage("Could not start the movie step.");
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
