#include "disc_finder.h"

#include "boot_elf.h"
#include "settings.h"

#include <windows.h>
#include <commdlg.h>

#include <algorithm>

#pragma comment(lib, "comdlg32.lib")

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        std::wstring widen(const std::string &utf8)
        {
            if (utf8.empty())
                return {};
            const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
            std::wstring w(size_t(n > 0 ? n : 0), L'\0');
            if (n > 0)
                MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
            return w;
        }

        std::string shorten(const fs::path &p)
        {
            const auto s = p.u8string();
            return std::string(s.begin(), s.end());
        }

        // *.iso files directly inside `dir`, sorted by name (a stable order for the log and for ties).
        std::vector<fs::path> isoFilesIn(const fs::path &dir)
        {
            std::vector<fs::path> out;
            std::error_code ec;
            for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
                 it.increment(ec))
            {
                std::error_code e2;
                if (!it->is_regular_file(e2))
                    continue;
                std::wstring ext = it->path().extension().wstring();
                std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(::towlower(c)); });
                if (ext == L".iso")
                    out.push_back(it->path());
            }
            std::sort(out.begin(), out.end());
            return out;
        }

        bool tryDisc(const fs::path &p, const char *how, fs::path &found, std::string &howOut, std::vector<std::string> &notes)
        {
            std::string why;
            if (checkUsDisc(p, why))
            {
                found = p;
                howOut = how;
                return true;
            }
            notes.push_back(std::string("disc candidate rejected (") + how + "): " + shorten(p) + ": " + why);
            return false;
        }

        fs::path pickFile(const fs::path &startDir)
        {
            std::vector<wchar_t> buf(32768, L'\0');
            const std::wstring dir = startDir.wstring();
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof ofn;
            ofn.lpstrFilter = L"Disc images (*.iso)\0*.iso\0All files (*.*)\0*.*\0\0";
            ofn.lpstrFile = buf.data();
            ofn.nMaxFile = DWORD(buf.size());
            ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
            ofn.lpstrTitle = L"Choose your Kessen II (USA) disc image";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER | OFN_HIDEREADONLY;
            if (!GetOpenFileNameW(&ofn))
                return {};
            return fs::path(std::wstring(buf.data()));
        }
    }

    bool pickSaveFile(fs::path &chosen)
    {
        std::vector<wchar_t> buf(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.lpstrFilter = L"PS2 memory card or save (*.ps2;*.mc2;*.mcd;*.bin;*.psu)\0*.ps2;*.mc2;*.mcd;*.bin;*.psu\0All files (*.*)\0*.*\0\0";
        ofn.lpstrFile = buf.data();
        ofn.nMaxFile = DWORD(buf.size());
        ofn.lpstrTitle = L"Choose a PS2 memory card image (PCSX2 .ps2) or a PSU save";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER | OFN_HIDEREADONLY;
        if (!GetOpenFileNameW(&ofn))
            return false;
        chosen = fs::path(std::wstring(buf.data()));
        return true;
    }

    bool askYesNo(const std::string &text)
    {
        if (GetEnvironmentVariableW(L"K2_NO_MESSAGE_BOX", nullptr, 0))
            return false;
        return MessageBoxW(nullptr, widen(text).c_str(), L"Kessen II PC", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    }

    void showMessage(const std::string &text, bool error)
    {
        if (GetEnvironmentVariableW(L"K2_NO_MESSAGE_BOX", nullptr, 0))
            return;
        MessageBoxW(nullptr, widen(text).c_str(), L"Kessen II PC", MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
    }

    bool findDisc(const std::string &remembered, fs::path &found, std::string &how, std::vector<std::string> &notes)
    {
        const fs::path exe = exeDir();
        const char *kName = "Kessen II (USA).iso";
        std::error_code ec;
        if (!remembered.empty())
        {
            fs::path p;
            try
            {
                p = fs::u8path(remembered);
            }
            catch (const std::exception &)
            {
                notes.push_back("the remembered disc image path is not valid text: " + remembered);
            }
            if (!p.empty() && p.is_relative())
                p = exe / p; // relative to the program, as the settings file lives there: never to the working folder
            if (p.empty())
            {
            }
            else if (fs::is_regular_file(p, ec))
            {
                if (tryDisc(p, "remembered", found, how, notes))
                    return true;
            }
            else
                notes.push_back("remembered disc image has moved or was deleted: " + remembered);
        }
        // The usual name in both places first, then any other .iso in them (renamed copies).
        const std::pair<fs::path, const char *> places[] = {{exe, "beside the program"}, {exe / "game", "game folder"}};
        for (const auto &[dir, label] : places)
            if (fs::is_regular_file(dir / kName, ec) && tryDisc(dir / kName, label, found, how, notes))
                return true;
        for (const auto &[dir, label] : places)
            for (const fs::path &p : isoFilesIn(dir))
                if (p.filename() != kName && tryDisc(p, label, found, how, notes))
                    return true;
        // The developer layout: game/ under the working folder.
        const fs::path dev = fs::path("game") / kName;
        if (fs::is_regular_file(dev, ec) && tryDisc(fs::absolute(dev, ec), "working folder", found, how, notes))
            return true;
        return false;
    }

    bool askForDisc(fs::path &chosen, std::string &message)
    {
        // Test hook for the regression script (tools/test-disc-discovery.ps1): the "pick" without a dialog. The file
        // goes through the same validation as a real pick.
        if (wchar_t t[32768]; GetEnvironmentVariableW(L"K2_TEST_PICK", t, 32768) > 0)
        {
            std::string why;
            if (std::wstring(t) == L"cancel")
                return message = "cancelled: no disc image was chosen", false;
            if (!checkUsDisc(fs::path(t), why))
                return message = "That file is not usable: " + why + ".", false;
            chosen = fs::path(t);
            return true;
        }
        if (GetEnvironmentVariableW(L"K2_NO_MESSAGE_BOX", nullptr, 0))
            return message = "no disc image found, and no picker in an unattended run (--iso <file.iso> names it)", false;
        if (MessageBoxW(nullptr,
                        L"Kessen II PC needs a disc image (.iso) of your own US Kessen II disc (SLUS-20275).\n\n"
                        L"Choose it in the next window. The program remembers it, so this is asked once.",
                        L"Kessen II PC", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK)
            return message = "cancelled: no disc image was chosen", false;
        std::string why;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const fs::path p = pickFile(exeDir());
            if (p.empty())
                return message = "cancelled: no disc image was chosen", false;
            if (checkUsDisc(p, why))
            {
                chosen = p;
                return true;
            }
            message = "That file is not usable: " + why + ".";
            if (attempt == 2)
                break;
            const std::wstring text = widen(message + "\n\nChoose the .iso of the US Kessen II disc (SLUS-20275).");
            if (MessageBoxW(nullptr, text.c_str(), L"Kessen II PC", MB_OKCANCEL | MB_ICONWARNING) != IDOK)
                return message = "cancelled: no disc image was chosen", false;
        }
        return false;
    }
}
