#include "win_platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <iostream>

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
        if (!_wfreopen(file.wstring().c_str(), L"w", stdout))
            return;
        _wfreopen(file.wstring().c_str(), L"a", stderr);
        std::setvbuf(stdout, nullptr, _IOLBF, 4096);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
        std::ios::sync_with_stdio(true);
        if (ownConsole)
            FreeConsole();
    }
}
