#include "win_platform.h"
#include "sysinfo.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <io.h>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

namespace kessen2
{
    std::filesystem::path winExePath()
    {
        wchar_t buf[MAX_PATH * 4];
        const DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(sizeof(buf) / sizeof(buf[0])));
        return std::filesystem::path(std::wstring(buf, n));
    }

    void winOpenFolder(const std::filesystem::path &dir)
    {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    bool winReplaceFile(const std::filesystem::path &from, const std::filesystem::path &to)
    {
        return MoveFileExW(from.wstring().c_str(), to.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    }

    namespace
    {
        // XInput loaded at run time: no import library, and a PC without it simply has no rumble.
        struct XInputVibration
        {
            WORD left, right;
        };
        using SetStateFn = DWORD(WINAPI *)(DWORD, XInputVibration *);
        SetStateFn xinputSetState()
        {
            static SetStateFn fn = []() -> SetStateFn
            {
                for (const wchar_t *dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"})
                    if (HMODULE m = LoadLibraryW(dll))
                        return reinterpret_cast<SetStateFn>(GetProcAddress(m, "XInputSetState"));
                return nullptr;
            }();
            return fn;
        }
    }

    void winRumble(int pad, float smallMotor, float largeMotor)
    {
        if (SetStateFn set = xinputSetState())
        {
            auto level = [](float v) { return WORD(v <= 0.0f ? 0 : v >= 1.0f ? 65535 : v * 65535.0f); };
            XInputVibration v{level(largeMotor), level(smallMotor)}; // left = the large low-frequency motor
            set(DWORD(pad), &v);
        }
    }

    void winDesktopSize(int &width, int &height)
    {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth && dm.dmPelsHeight)
        {
            width = int(dm.dmPelsWidth);
            height = int(dm.dmPelsHeight);
            return;
        }
        width = 1920;
        height = 1080;
    }

    std::vector<std::pair<int, int>> winDisplayModes()
    {
        std::vector<std::pair<int, int>> modes;
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); ++i)
        {
            const std::pair<int, int> m{int(dm.dmPelsWidth), int(dm.dmPelsHeight)};
            if (m.first >= 1280 && m.second >= 720 && std::find(modes.begin(), modes.end(), m) == modes.end())
                modes.push_back(m);
        }
        std::sort(modes.begin(), modes.end());
        return modes;
    }

    bool winStdoutIsConsole()
    {
        const HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        return h == nullptr || h == INVALID_HANDLE_VALUE || GetFileType(h) == FILE_TYPE_CHAR ||
               GetFileType(h) == FILE_TYPE_UNKNOWN;
    }

    namespace
    {
        // Masks user names in every line that reaches the log through the C++ streams: whole lines are held until
        // the newline, masked (maskUserNames), then written on.
        class MaskBuf : public std::streambuf
        {
        public:
            explicit MaskBuf(std::streambuf *sink) : sink_(sink) {}

        protected:
            int_type overflow(int_type c) override
            {
                if (c == traits_type::eof())
                    return traits_type::not_eof(c);
                std::lock_guard<std::mutex> lock(m_);
                line_ += char(c);
                if (c == '\n')
                    flushLine();
                return c;
            }
            std::streamsize xsputn(const char *s, std::streamsize n) override
            {
                std::lock_guard<std::mutex> lock(m_);
                for (std::streamsize i = 0; i < n; ++i)
                {
                    line_ += s[i];
                    if (s[i] == '\n')
                        flushLine();
                }
                return n;
            }
            int sync() override
            {
                std::lock_guard<std::mutex> lock(m_);
                return sink_->pubsync();
            }

        private:
            void flushLine()
            {
                const std::string out = maskUserNames(line_);
                sink_->sputn(out.data(), std::streamsize(out.size()));
                sink_->pubsync();
                line_.clear();
            }
            std::streambuf *sink_;
            std::mutex m_;
            std::string line_;
        };
    }

    void winRedirectLog(const std::filesystem::path &file)
    {
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        // Keep the last three logs: kessen2.log -> .1 -> .2 -> .3
        for (int i = 3; i >= 1; --i)
        {
            const std::filesystem::path from = i == 1 ? file : std::filesystem::path(file.string() + "." + std::to_string(i - 1));
            const std::filesystem::path to = file.string() + "." + std::to_string(i);
            if (std::filesystem::exists(from, ec))
            {
                std::filesystem::remove(to, ec);
                std::filesystem::rename(from, to, ec);
            }
        }
        // Our own console window (double-click start): close it. A console we were started from stays.
        DWORD pids[2];
        const bool ownConsole = GetConsoleProcessList(pids, 2) == 1;
        // One handle for both streams (two handles on one file overwrite each other's bytes), also made the process's
        // standard handles so code writing straight to them lands in the log. A flush thread writes the stdio buffer
        // out twice a second: an Alt+F4 or a crash must not lose the log (2026-12-01: a played session left 0 bytes).
        if (!_wfreopen(file.wstring().c_str(), L"w", stdout))
            return;
        _dup2(_fileno(stdout), _fileno(stderr));
        if (const intptr_t h = _get_osfhandle(_fileno(stdout)); h != -1)
        {
            SetStdHandle(STD_OUTPUT_HANDLE, reinterpret_cast<HANDLE>(h));
            SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(h));
        }
        std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
        std::ios::sync_with_stdio(true);
        // 2026-12-01: after the redirect only cerr reached the file (cout lines were lost); cout now writes through
        // cerr's buffer, which is the stream that is known to arrive.
        static MaskBuf mask(std::cerr.rdbuf());
        std::cerr.rdbuf(&mask);
        std::cout.rdbuf(&mask);
        std::fputs("[kessen2] log opened\n", stdout);
        std::fflush(stdout);
        std::thread([]
                    {
                        for (;;)
                        {
                            Sleep(500);
                            std::fflush(stdout);
                        }
                    })
            .detach();
        if (ownConsole)
            FreeConsole();
    }
}
