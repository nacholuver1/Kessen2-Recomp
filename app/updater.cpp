#include "updater.h"
#include "portable_fetch.h"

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
            // Our own WinHTTP client (portable_fetch): Wine and Proton ship no curl.exe. https only (also after redirects),
            // the certificate check on; the K2_UPDATE_URL test override may use http:// and file://.
            FetchOptions fo;
            fo.accept = "application/vnd.github+json";
            fo.totalTimeoutMs = 10000; // curl had 6 s overall; slow handheld Wi-Fi needs more
            fo.allowTestUrls = override_ && *override_;
            std::string t, err;
            if (!httpGet(api, t, err, fo))
            {
                std::cout << "[kessen2] update: check failed: " << err << std::endl;
                return false;
            }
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
            if (!fs::is_directory(stage, ec) || !fs::is_empty(stage, ec))
                return bail("cannot make a fresh folder for the update");
            FetchOptions fo;
            fo.totalTimeoutMs = 20 * 60 * 1000;
            const char *testUrl = std::getenv("K2_UPDATE_URL");
            fo.allowTestUrls = testUrl && *testUrl; // the same rule as the metadata request
            fo.maxBytes = 1ull << 30;
            if (r.sha256.size() != 64) // fetchLatest only sets 64-character digests; refuse anything else outright
                return bail("the release has no usable SHA-256: not installed");
            std::string err;
            if (!httpDownload(r.url, zip, r.sha256, err, fo)) // the pin is GitHub's SHA-256 of the asset
            {
                std::cout << "[kessen2] update: " << err << std::endl;
                return bail(err.find("checksum") != std::string::npos ? "the download did not match GitHub's SHA-256: not installed"
                                                                      : "download failed");
            }
            if (!unzipTo(zip, stage, err, 2ull << 30, nullptr, 5 * 60 * 1000))
            {
                std::cout << "[kessen2] update: " << err << std::endl;
                return bail("could not unpack the download");
            }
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
