#include "updater.h"

#include "settings.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifndef K2_VERSION
#define K2_VERSION "0.0.0"
#endif

namespace fs = std::filesystem;

namespace kessen2
{
    const char *versionString() { return K2_VERSION; }

    namespace
    {
        const char *kDefaultApi = "https://api.github.com/repos/nacholuver1/Kessen2-Recomp/releases/latest";
        const char *kAssetSuffix = "-Windows-x64.zip";

        std::wstring q(const fs::path &p) { return L"\"" + p.wstring() + L"\""; }

        fs::path systemTool(const wchar_t *name)
        {
            wchar_t dir[MAX_PATH];
            const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
            return fs::path(std::wstring(dir, n)) / name;
        }

        // Runs a program hidden, waits (at most `ms`) and returns whether it exited with 0.
        bool runTool(const fs::path &exe, const std::wstring &args, DWORD ms)
        {
            std::wstring cmd = q(exe) + L" " + args;
            STARTUPINFOW si{};
            si.cb = sizeof si;
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
                return false;
            const DWORD w = WaitForSingleObject(pi.hProcess, ms);
            DWORD code = 1;
            if (w == WAIT_TIMEOUT)
                TerminateProcess(pi.hProcess, 1);
            else
                GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            return w == WAIT_OBJECT_0 && code == 0;
        }

        std::string sha256File(const fs::path &p)
        {
            std::ifstream f(p, std::ios::binary);
            std::string out;
            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_HASH_HANDLE h = nullptr;
            if (!f || BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
                return out;
            if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0)
            {
                std::vector<char> buf(1 << 20);
                while (f)
                {
                    f.read(buf.data(), std::streamsize(buf.size()));
                    if (f.gcount() > 0)
                        BCryptHashData(h, reinterpret_cast<PUCHAR>(buf.data()), ULONG(f.gcount()), 0);
                }
                UCHAR d[32];
                if (BCryptFinishHash(h, d, sizeof d, 0) == 0)
                {
                    static const char *hex = "0123456789abcdef";
                    for (UCHAR c : d)
                    {
                        out += hex[c >> 4];
                        out += hex[c & 15];
                    }
                }
                BCryptDestroyHash(h);
            }
            BCryptCloseAlgorithmProvider(alg, 0);
            return out;
        }

        // The value of the first  "key":"..."  at or after `from` (no escapes needed for what we read).
        std::string jsonString(const std::string &t, const std::string &key, size_t from, size_t *at = nullptr)
        {
            const std::string pat = "\"" + key + "\"";
            size_t p = t.find(pat, from);
            if (p == std::string::npos)
                return {};
            p = t.find('"', t.find(':', p + pat.size()) + 1);
            if (p == std::string::npos)
                return {};
            const size_t e = t.find('"', p + 1);
            if (e == std::string::npos)
                return {};
            if (at)
                *at = p;
            return t.substr(p + 1, e - p - 1);
        }

        // Production: https only (also after redirects), no curl config file. The K2_UPDATE_URL test override may use file://.
        std::wstring protoArgs(bool testOverride)
        {
            return testOverride ? L"--proto =https,file --proto-redir =https" : L"--proto =https --proto-redir =https";
        }

        // Stable releases only: "v1.2.3" or "1.2.3"; "1.0.1-rc.1" and anything else is ignored.
        bool stableTag(const std::string &t)
        {
            size_t i = (!t.empty() && (t[0] == 'v' || t[0] == 'V')) ? 1 : 0;
            int dots = 0;
            if (i >= t.size())
                return false;
            for (; i < t.size(); ++i)
            {
                if (t[i] == '.')
                    ++dots;
                else if (t[i] < '0' || t[i] > '9')
                    return false;
            }
            return dots == 2 && t.back() != '.' && t.find("..") == std::string::npos;
        }

        std::vector<int> parseVersion(std::string v)
        {
            if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
                v.erase(0, 1);
            std::vector<int> out;
            std::stringstream ss(v);
            std::string part;
            while (std::getline(ss, part, '.'))
                out.push_back(std::atoi(part.c_str()));
            return out;
        }

        bool newer(const std::string &remote, const std::string &local)
        {
            return parseVersion(remote) > parseVersion(local); // lexicographic on ints; shorter prefix is older
        }

        struct Release
        {
            std::string tag, url, sha256;
        };

        bool fetchLatest(Release &r)
        {
            const char *override_ = std::getenv("K2_UPDATE_URL");
            const std::string api = override_ && *override_ ? override_ : kDefaultApi;
            const fs::path json = exeDir() / "update" / "latest.json";
            std::error_code ec;
            fs::create_directories(json.parent_path(), ec);
            std::wstring url = L"\"" + std::wstring(api.begin(), api.end()) + L"\"";
            if (!runTool(systemTool(L"curl.exe"),
                         L"-q " + protoArgs(override_ && *override_) +
                             L" -L --globoff --fail --silent --max-time 6 -H \"Accept: application/vnd.github+json\" -A Kessen2PC -o " +
                             q(json) + L" " + url, 10000))
                return false;
            std::ifstream f(json, std::ios::binary);
            const std::string t((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            f.close();
            fs::remove(json, ec);
            r.tag = jsonString(t, "tag_name", 0);
            if (r.tag.empty() || !stableTag(r.tag))
                return false;
            // Each asset lists "digest" before "browser_download_url": look back from the URL, within its own asset.
            size_t pos = 0, prev = 0;
            while (true)
            {
                size_t at = 0;
                const std::string u = jsonString(t, "browser_download_url", pos, &at);
                if (u.empty())
                    break;
                pos = at + u.size();
                if (u.size() > std::strlen(kAssetSuffix) &&
                    u.compare(u.size() - std::strlen(kAssetSuffix), std::string::npos, kAssetSuffix) == 0)
                {
                    size_t d = t.rfind("\"digest\"", at);
                    if (d == std::string::npos || d < prev)
                    {
                        const size_t next = t.find("\"browser_download_url\"", at + 1);
                        const size_t f = t.find("\"digest\"", at);
                        d = (f != std::string::npos && (next == std::string::npos || f < next)) ? f : std::string::npos;
                    }
                    if (d != std::string::npos)
                    {
                        std::string dg = jsonString(t, "digest", d);
                        if (dg.rfind("sha256:", 0) == 0 && dg.size() == 7 + 64)
                        {
                            r.url = u;
                            r.sha256 = dg.substr(7);
                            return true;
                        }
                    }
                    return false; // no digest: refuse
                }
                prev = at;
            }
            return false;
        }

        bool skipped(const fs::path &rel)
        {
            auto lower = [](std::string t) {
                for (char &c : t)
                    c = char(std::tolower(static_cast<unsigned char>(c)));
                return t;
            };
            const std::string first = lower(rel.begin()->string());
            const std::string name = lower(rel.filename().string());
            return name == "kessen2.ini" || first == "logs" || first == "mc0" || first == "mc1" || first == "backups" ||
                   first == "game" || first == "update" || first == "movies" || first == "textures" || first == "maps";
        }

        void say(const char *m) { std::cout << "[kessen2] update: " << m << std::endl; }

        bool apply(const Release &r)
        {
            const fs::path root = exeDir(), work = root / "update";
            const std::string tag = std::to_string(GetTickCount64());
            const fs::path zip = work / ("release-" + tag + ".zip"), stage = work / ("stage-" + tag);
            std::error_code ec;
            fs::remove_all(stage, ec);
            fs::create_directories(stage, ec);
            const auto bail = [&](const char *why) {
                fs::remove(zip, ec);
                fs::remove_all(stage, ec);
                say(why);
                MessageBoxW(nullptr, L"The update could not be installed. The game was not changed.", L"Kessen II PC",
                            MB_OK | MB_ICONWARNING);
                return false;
            };
            std::wstring url = L"\"" + std::wstring(r.url.begin(), r.url.end()) + L"\"";
            if (!fs::exists(systemTool(L"curl.exe"), ec) || !fs::exists(systemTool(L"tar.exe"), ec))
                return bail("this PC has no curl.exe or tar.exe (Wine/Proton does not ship them): update by hand");
            if (!runTool(systemTool(L"curl.exe"),
                         L"-q " + protoArgs(std::getenv("K2_UPDATE_URL") != nullptr) +
                             L" -L --globoff --fail --silent -A Kessen2PC -o " + q(zip) + L" " + url, 20 * 60 * 1000))
                return bail("download failed");
            if (sha256File(zip) != r.sha256)
                return bail("the download did not match GitHub's SHA-256: not installed");
            if (!runTool(systemTool(L"tar.exe"), L"-xf " + q(zip) + L" -C " + q(stage), 5 * 60 * 1000))
                return bail("could not unpack the download");
            // A release may keep the files in one top folder.
            fs::path src = stage;
            if (!fs::exists(stage / "kessen2.exe"))
                for (const auto &e : fs::directory_iterator(stage, ec))
                    if (e.is_directory() && fs::exists(e.path() / "kessen2.exe"))
                        src = e.path();
            if (!fs::exists(src / "kessen2.exe"))
                return bail("the download has no kessen2.exe");

            std::vector<fs::path> moved; // relative paths now replaced
            std::vector<fs::path> hadOld;
            bool ok = true;
            for (const auto &e : fs::recursive_directory_iterator(src, ec))
            {
                if (e.is_symlink() || !e.is_regular_file())
                    continue; // links in an archive are never followed
                const fs::path rel = e.path().lexically_relative(src);
                bool bad = rel.empty() || rel.is_absolute() || rel.has_root_name();
                for (const auto &part : rel)
                    if (part == ".." || part == ".")
                        bad = true;
                if (bad)
                {
                    ok = false;
                    break;
                }
                if (skipped(rel))
                    continue;
                const fs::path dst = root / rel, old = fs::path(dst.wstring() + L".old");
                if (fs::is_symlink(dst, ec) || fs::is_symlink(dst.parent_path(), ec))
                {
                    ok = false; // an existing link at the target could point anywhere
                    break;
                }
                fs::create_directories(dst.parent_path(), ec);
                bool existed = fs::exists(dst);
                if (existed)
                {
                    fs::remove(old, ec);
                    fs::rename(dst, old, ec);
                    if (ec) { ok = false; break; }
                }
                fs::copy_file(e.path(), dst, fs::copy_options::overwrite_existing, ec);
                if (ec)
                {
                    fs::remove(dst, ec); // a partial copy is never left behind
                    if (existed)
                        fs::rename(old, dst, ec);
                    ok = false;
                    break;
                }
                moved.push_back(rel);
                hadOld.push_back(existed ? old : fs::path());
            }
            if (!ok)
            {
                for (size_t i = moved.size(); i-- > 0;) // roll back
                {
                    const fs::path dst = root / moved[i];
                    fs::remove(dst, ec);
                    if (!hadOld[i].empty())
                        fs::rename(hadOld[i], dst, ec);
                }
                return bail("could not replace the files; rolled back");
            }
            std::ofstream list(root / "update" / "old-files.txt", std::ios::trunc);
            for (const auto &o : hadOld)
                if (!o.empty())
                    list << o.string() << "\n";
            list.close();
            fs::remove(zip, ec);
            fs::remove_all(stage, ec);
            return true;
        }
    }

    void updaterCleanup()
    {
        std::error_code ec;
        const fs::path list = exeDir() / "update" / "old-files.txt";
        std::ifstream f(list);
        if (!f)
            return;
        std::string line;
        bool all = true;
        const fs::path root = fs::weakly_canonical(exeDir(), ec);
        while (std::getline(f, line))
        {
            // Only "<program folder>\...\*.old" files are ours to delete; any other line is ignored.
            const fs::path p = fs::weakly_canonical(fs::path(line), ec);
            const auto rel = p.lexically_relative(root);
            const bool inside = !rel.empty() && *rel.begin() != ".." && !rel.is_absolute() && p.extension() == ".old";
            if (inside && !fs::remove(p, ec) && fs::exists(p))
                all = false;
        }
        f.close();
        if (all)
            fs::remove(list, ec);
    }

    bool updaterCheckAndApply(bool enabled)
    {
        const char *managed = std::getenv("RECOMPLAUNCHER");
        if (!enabled || (managed && *managed && std::string(managed) != "0"))
            return false;
        const HANDLE once = CreateMutexW(nullptr, TRUE, L"Local\\KessenIIUpdater");
        if (once && GetLastError() == ERROR_ALREADY_EXISTS)
            return false; // another copy is already checking or installing
        Release r;
        if (!fetchLatest(r))
        {
            say("no release information (offline, or the newest release has no checked download)");
            return false;
        }
        if (!newer(r.tag, K2_VERSION))
        {
            say("up to date");
            return false;
        }
        const std::wstring msg = L"Kessen II PC " + std::wstring(r.tag.begin(), r.tag.end()) +
                                 L" is available (you have " + std::wstring(K2_VERSION, K2_VERSION + std::strlen(K2_VERSION)) +
                                 L").\n\nUpdate now? Your settings, saves and game files are not changed.";
        if (MessageBoxW(nullptr, msg.c_str(), L"Kessen II PC update", MB_YESNO | MB_DEFBUTTON2 | MB_ICONINFORMATION) != IDYES)
            return false;
        if (!apply(r))
            return false;
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        std::wstring cmd = GetCommandLineW();
        wchar_t cwd[MAX_PATH] = {};
        GetCurrentDirectoryW(MAX_PATH, cwd); // relative paths in the arguments keep their meaning
        if (!CreateProcessW((exeDir() / "kessen2.exe").c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                            cwd, &si, &pi))
        {
            MessageBoxW(nullptr, L"Updated. Please start the game again.", L"Kessen II PC", MB_OK);
            return true;
        }
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return true;
    }
}
