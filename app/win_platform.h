// Windows calls kept out of the files that include raylib.h (windows.h and raylib.h clash: CloseWindow,
// Rectangle, DrawText, ShowCursor).
#pragma once

#include <filesystem>
#include <utility>
#include <vector>

namespace kessen2
{
    std::filesystem::path winExePath();
    void winOpenFolder(const std::filesystem::path &dir);   // in Explorer; created first if missing
    // Moves `from` over `to` in one step (MoveFileExW, replace existing): on failure `to` is left as it was.
    bool winReplaceFile(const std::filesystem::path &from, const std::filesystem::path &to);
    void winRumble(int pad, float smallMotor, float largeMotor);      // XInput pad 0-3, motors 0..1 (no-op without XInput)
    // The primary display's current mode in real pixels (not DPI-scaled), and every mode it supports (unique
    // width x height, 1280x720 and up, sorted by width then height).
    void winDesktopSize(int &width, int &height);
    std::vector<std::pair<int, int>> winDisplayModes();
    bool winStdoutIsConsole();                              // started from a console or by double-click, not redirected
    // Sends stdout and stderr to the log file (after rotating .1-.3) and, when the exe has its own console
    // window (double-click), closes that window.
    void winRedirectLog(const std::filesystem::path &file);
}
