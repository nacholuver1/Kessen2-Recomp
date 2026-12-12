// The player-side game-code build (docs/first-start-build.md, step 3). One process, no Python: it does what the
// developer tools do, in the same order and with the same flags, so the player's DLLs equal the developer's:
//   tools/py/bns_overlays.py + make_combined_elf.py   -> overlays from LINKDATA.BNS, combined ELFs
//   tools/py/make_recomp_config.py                    -> the resident config (from ps2_analyzer's output)
//   tools/py/make_overlay_sets.py (template, registry) -> the overlay configs and overlay_registry.cpp
//   tools/build_game_clang.py --mode dll              -> unity batches, clang, lld-link, the PE check
// Keep each part in step with its tool. Inputs come from compiler\ next to the exe (the packager assembles it): the
// recompiler, analyzer, clang, lld-link, clang's resource headers, the runtime include tree, the guest sources, the
// committed function rows and the resident overrides. Output: game\code\kessen2_game.dll, kessen2_overlays.dll,
// kessen2_audit.dll and built.txt (written last).
#include "first_start_build.h"

#include "game_code.h"
#include "settings.h"
#include "ps2_guest_context.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#ifndef K2_VERSION
#define K2_VERSION "0.0.0"
#endif

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        constexpr int kBuiltFormat = 2; // 2: three DLLs (the audit set)
        constexpr int kGuestAbi = 2; // PS2_GUEST_ABI_VERSION of the guest headers in compiler\include
        static_assert(kGuestAbi == PS2_GUEST_ABI_VERSION, "the player build's ABI line must follow the guest header");
        constexpr uint64_t kSector = 2048;
        constexpr size_t kBatch = 64;
        constexpr uint32_t kOvlHeader = 0x80;

        // ---------------------------------------------------------------- small helpers
        struct Fail
        {
            int code;
            std::string message;
        };

        uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
        uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
        void put32(std::vector<uint8_t> &d, size_t at, uint32_t v)
        {
            d[at] = uint8_t(v);
            d[at + 1] = uint8_t(v >> 8);
            d[at + 2] = uint8_t(v >> 16);
            d[at + 3] = uint8_t(v >> 24);
        }

        std::string hex(const uint8_t *d, size_t n)
        {
            static const char *h = "0123456789abcdef";
            std::string s;
            for (size_t i = 0; i < n; ++i)
            {
                s += h[d[i] >> 4];
                s += h[d[i] & 15];
            }
            return s;
        }

        struct Sha256
        {
            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_HASH_HANDLE h = nullptr;
            bool bad = false;
            Sha256()
            {
                if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
                    BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0);
            }
            ~Sha256()
            {
                if (h)
                    BCryptDestroyHash(h);
                if (alg)
                    BCryptCloseAlgorithmProvider(alg, 0);
            }
            void add(const void *p, size_t n)
            {
                if (h && n && BCryptHashData(h, PUCHAR(p), ULONG(n), 0) != 0)
                    bad = true;
            }
            std::string done()
            {
                UCHAR d[32];
                if (!h || bad || BCryptFinishHash(h, d, sizeof d, 0) != 0)
                    return {};
                return hex(d, 32);
            }
        };

        std::string sha256(const std::vector<uint8_t> &d)
        {
            Sha256 s;
            s.add(d.data(), d.size());
            return s.done();
        }

        std::string sha256File(const fs::path &p)
        {
            // stdio, not a stream: MSVC's streams report a read error as end of file, so a short read would hash part
            // of the file.
            FILE *f = nullptr;
            if (_wfopen_s(&f, p.c_str(), L"rb") != 0 || !f)
                return {};
            Sha256 s;
            std::vector<char> buf(1 << 20);
            size_t n;
            while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0)
                s.add(buf.data(), n);
            const bool bad = std::ferror(f) != 0;
            std::fclose(f);
            if (bad)
                return {};
            return s.done();
        }

        bool readAll(const fs::path &p, std::string &out)
        {
            std::ifstream f(p, std::ios::binary);
            if (!f)
                return false;
            out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            return true;
        }

        bool readBytes(const fs::path &p, std::vector<uint8_t> &out)
        {
            std::ifstream f(p, std::ios::binary);
            if (!f)
                return false;
            out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            return true;
        }

        bool writeAll(const fs::path &p, const void *data, size_t n)
        {
            std::ofstream o(p, std::ios::binary | std::ios::trunc);
            o.write(static_cast<const char *>(data), std::streamsize(n));
            o.close();
            return bool(o);
        }
        bool writeAll(const fs::path &p, const std::string &s) { return writeAll(p, s.data(), s.size()); }

        // Paths as UTF-8 (never the ANSI code page: an install folder may have any name).
        std::string u8(const fs::path &p)
        {
            const std::u8string s = p.u8string();
            return std::string(s.begin(), s.end());
        }

        // Forward slashes, UTF-8, as the Python tools write paths into #include lines.
        std::string fwd(const fs::path &p)
        {
            const std::u8string s = p.generic_u8string();
            return std::string(s.begin(), s.end());
        }

        std::wstring wide(const std::string &utf8)
        {
            if (utf8.empty())
                return {};
            const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
            std::wstring w(size_t(std::max(n, 0)), L'\0');
            if (n > 0)
                MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
            return w;
        }

        std::string hex8(uint32_t v, bool upper)
        {
            char b[16];
            std::snprintf(b, sizeof b, upper ? "%08X" : "%08x", v);
            return b;
        }

        // ---------------------------------------------------------------- minimal JSON (our own two files)
        struct Json
        {
            enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
            bool b = false;
            double n = 0;
            std::string s;
            std::vector<Json> a;
            std::vector<std::pair<std::string, Json>> o;
            const Json *get(const std::string &k) const
            {
                for (auto &p : o)
                    if (p.first == k)
                        return &p.second;
                return nullptr;
            }
        };

        struct JsonParser
        {
            const std::string &t;
            size_t i = 0;
            bool ok = true;
            void ws()
            {
                while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i])))
                    ++i;
            }
            bool str(std::string &out)
            {
                if (i >= t.size() || t[i] != '"')
                    return false;
                ++i;
                while (i < t.size() && t[i] != '"')
                {
                    char c = t[i++];
                    if (c == '\\')
                    {
                        if (i >= t.size())
                            return false;
                        char e = t[i++];
                        switch (e)
                        {
                        case 'n': out += '\n'; break;
                        case 't': out += '\t'; break;
                        case 'r': out += '\r'; break;
                        case 'b': out += '\b'; break;
                        case 'f': out += '\f'; break;
                        case 'u':
                        {
                            if (i + 4 > t.size())
                                return false;
                            const unsigned v = std::stoul(t.substr(i, 4), nullptr, 16);
                            i += 4;
                            if (v < 0x80)
                                out += char(v);
                            else if (v < 0x800)
                            {
                                out += char(0xC0 | (v >> 6));
                                out += char(0x80 | (v & 0x3F));
                            }
                            else
                            {
                                out += char(0xE0 | (v >> 12));
                                out += char(0x80 | ((v >> 6) & 0x3F));
                                out += char(0x80 | (v & 0x3F));
                            }
                            break;
                        }
                        default: out += e;
                        }
                    }
                    else
                        out += c;
                }
                if (i >= t.size())
                    return false;
                ++i;
                return true;
            }
            Json value()
            {
                Json v;
                ws();
                if (i >= t.size())
                {
                    ok = false;
                    return v;
                }
                const char c = t[i];
                if (c == '{')
                {
                    v.kind = Json::Obj;
                    ++i;
                    ws();
                    if (i < t.size() && t[i] == '}')
                    {
                        ++i;
                        return v;
                    }
                    while (ok)
                    {
                        ws();
                        std::string k;
                        if (!str(k))
                        {
                            ok = false;
                            break;
                        }
                        ws();
                        if (i >= t.size() || t[i] != ':')
                        {
                            ok = false;
                            break;
                        }
                        ++i;
                        v.o.emplace_back(k, value());
                        ws();
                        if (i < t.size() && t[i] == ',')
                        {
                            ++i;
                            continue;
                        }
                        if (i < t.size() && t[i] == '}')
                        {
                            ++i;
                            break;
                        }
                        ok = false;
                    }
                }
                else if (c == '[')
                {
                    v.kind = Json::Arr;
                    ++i;
                    ws();
                    if (i < t.size() && t[i] == ']')
                    {
                        ++i;
                        return v;
                    }
                    while (ok)
                    {
                        v.a.push_back(value());
                        ws();
                        if (i < t.size() && t[i] == ',')
                        {
                            ++i;
                            continue;
                        }
                        if (i < t.size() && t[i] == ']')
                        {
                            ++i;
                            break;
                        }
                        ok = false;
                    }
                }
                else if (c == '"')
                {
                    v.kind = Json::Str;
                    ok = ok && str(v.s);
                }
                else if (t.compare(i, 4, "true") == 0)
                {
                    v.kind = Json::Bool;
                    v.b = true;
                    i += 4;
                }
                else if (t.compare(i, 5, "false") == 0)
                {
                    v.kind = Json::Bool;
                    i += 5;
                }
                else if (t.compare(i, 4, "null") == 0)
                    i += 4;
                else
                {
                    v.kind = Json::Num;
                    size_t used = 0;
                    try
                    {
                        v.n = std::stod(t.substr(i, 32), &used);
                    }
                    catch (...)
                    {
                        ok = false;
                    }
                    i += used;
                    if (!used)
                        ok = false;
                }
                return v;
            }
        };

        bool parseJson(const fs::path &p, Json &out)
        {
            std::string t;
            if (!readAll(p, t))
                return false;
            JsonParser jp{t};
            out = jp.value();
            jp.ws();
            return jp.ok && jp.i == t.size() && out.kind == Json::Obj;
        }

        // ---------------------------------------------------------------- the build's log and progress
        struct Reporter
        {
            std::function<void(double, const std::string &)> progress;
            std::ofstream log;
            std::mutex mu;
            void line(const std::string &s)
            {
                std::lock_guard<std::mutex> lock(mu);
                if (log)
                    log << s << '\n' << std::flush;
            }
            void step(double f, const std::string &text)
            {
                line("[progress " + std::to_string(f) + "] " + text);
                if (progress)
                    progress(std::clamp(f, 0.0, 1.0), text);
            }
        };

        // ---------------------------------------------------------------- child processes
        // Every child runs in one job object: Cancel, a failure or the end of this process ends them all.
        struct Job
        {
            HANDLE h = nullptr;
            bool ok = false; // a job that kills its processes when this one ends; no build without it
            Job()
            {
                h = CreateJobObjectW(nullptr, nullptr);
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
                li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                ok = h && SetInformationJobObject(h, JobObjectExtendedLimitInformation, &li, sizeof li);
            }
            ~Job()
            {
                if (h)
                    CloseHandle(h);
            }
        };

        std::wstring quoteArg(const std::wstring &a)
        {
            if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos)
                return a;
            std::wstring q = L"\"";
            size_t slashes = 0;
            for (wchar_t c : a)
            {
                if (c == L'\\')
                {
                    ++slashes;
                    continue;
                }
                if (c == L'"')
                    q.append(slashes * 2 + 1, L'\\');
                else
                    q.append(slashes, L'\\');
                slashes = 0;
                q += c;
            }
            q.append(slashes * 2, L'\\');
            q += L'"';
            return q;
        }

        // The environment for clang: without the variables that add include folders behind the flags' back
        // (build_game_clang.py CLANG_ENV).
        std::wstring clangEnvironment()
        {
            static const wchar_t *drop[] = {L"CPATH", L"C_INCLUDE_PATH", L"CPLUS_INCLUDE_PATH", L"OBJC_INCLUDE_PATH",
                                            L"INCLUDE", L"EXTERNAL_INCLUDE", L"CCC_OVERRIDE_OPTIONS", L"LINK", L"_LINK_"};
            std::wstring env;
            wchar_t *block = GetEnvironmentStringsW();
            for (const wchar_t *p = block; p && *p; p += wcslen(p) + 1)
            {
                std::wstring kv = p, key = kv.substr(0, kv.find(L'=', 1));
                for (wchar_t &c : key)
                    c = wchar_t(towupper(c));
                bool skip = false;
                for (const wchar_t *d : drop)
                    skip = skip || key == d;
                if (!skip)
                {
                    env += kv;
                    env += L'\0';
                }
            }
            if (block)
                FreeEnvironmentStringsW(block);
            env += L'\0';
            return env;
        }

        // Runs one program, its output into `log`, at below-normal priority, without a window. Returns its exit code,
        // or -1 when it could not start or was stopped.
        int run(Job &job, const std::vector<std::wstring> &args, const fs::path &cwd, const fs::path &log,
                const std::wstring *env, const std::atomic<bool> &stop)
        {
            std::wstring cmd;
            for (const auto &a : args)
                cmd += (cmd.empty() ? L"" : L" ") + quoteArg(a);
            SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
            HANDLE out = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
            if (out == INVALID_HANDLE_VALUE)
                return -1;
            HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0,
                                     nullptr);
            // Only these two handles go to the child (several threads start children at once).
            HANDLE inherit[2] = {out, nul};
            // The child is in the job from its creation (Windows 10+), so it can never outlive this process.
            SIZE_T size = 0;
            InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
            std::vector<uint8_t> attrBuf(size);
            auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
            HANDLE jobs[1] = {job.h};
            if (!InitializeProcThreadAttributeList(attrs, 2, 0, &size) ||
                !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                           nul != INVALID_HANDLE_VALUE ? sizeof inherit : sizeof(HANDLE), nullptr,
                                           nullptr) ||
                !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs, sizeof jobs, nullptr, nullptr))
            {
                CloseHandle(out);
                if (nul != INVALID_HANDLE_VALUE)
                    CloseHandle(nul);
                return -1;
            }
            STARTUPINFOEXW si{};
            si.StartupInfo.cb = sizeof si;
            si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            si.StartupInfo.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : nullptr;
            si.StartupInfo.hStdOutput = out;
            si.StartupInfo.hStdError = out;
            si.lpAttributeList = attrs;
            PROCESS_INFORMATION pi{};
            std::vector<wchar_t> line(cmd.begin(), cmd.end());
            line.push_back(0);
            const DWORD flags = CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT |
                                CREATE_UNICODE_ENVIRONMENT;
            const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, flags,
                                                env ? const_cast<wchar_t *>(env->c_str()) : nullptr,
                                                cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi);
            DeleteProcThreadAttributeList(attrs);
            CloseHandle(out);
            if (nul != INVALID_HANDLE_VALUE)
                CloseHandle(nul);
            if (!started)
                return -1;
            CloseHandle(pi.hThread);
            DWORD code = DWORD(-1);
            for (;;)
            {
                if (WaitForSingleObject(pi.hProcess, 200) == WAIT_OBJECT_0)
                {
                    GetExitCodeProcess(pi.hProcess, &code);
                    break;
                }
                if (stop)
                {
                    TerminateProcess(pi.hProcess, 1);
                    WaitForSingleObject(pi.hProcess, 5000);
                    code = DWORD(-1);
                    break;
                }
            }
            CloseHandle(pi.hProcess);
            return int(code);
        }

        // Runs `count` tasks on `jobs` threads; stops handing out work once `stop` is set. An exception in a task
        // stops the rest and is thrown again here, after every thread has been joined.
        void parallel(size_t count, unsigned jobs, std::atomic<bool> &stop, const std::function<void(size_t)> &task)
        {
            std::atomic<size_t> next{0};
            std::mutex mu;
            std::exception_ptr first;
            auto worker = [&]() {
                try
                {
                    for (size_t i; !stop && (i = next++) < count;)
                        task(i);
                }
                catch (...)
                {
                    std::lock_guard<std::mutex> lock(mu);
                    if (!first)
                        first = std::current_exception();
                    stop = true;
                }
            };
            std::vector<std::jthread> pool;
            try
            {
                for (unsigned t = 0; t < std::max(1u, jobs); ++t)
                    pool.emplace_back(worker);
            }
            catch (...)
            {
                stop = true; // the threads already started finish their task and are joined below
                pool.clear();
                throw;
            }
            pool.clear(); // joins
            if (first)
                std::rethrow_exception(first);
        }

        // ---------------------------------------------------------------- the disc
        struct IsoEntry
        {
            std::string name;
            bool dir = false;
            uint32_t lba = 0, size = 0, flags = 0;
        };

        bool isoRoot(std::ifstream &f, uint64_t &imageSize, std::vector<IsoEntry> &out)
        {
            uint8_t pvd[kSector];
            f.seekg(16 * kSector);
            if (!f.read(reinterpret_cast<char *>(pvd), sizeof pvd) || std::memcmp(pvd + 1, "CD001", 5) != 0)
                return false;
            f.seekg(0, std::ios::end);
            imageSize = uint64_t(f.tellg());
            const uint32_t lba = le32(pvd + 158), size = le32(pvd + 166);
            if (!lba || !size || size > (1u << 20) || uint64_t(lba) * kSector + size > imageSize)
                return false;
            std::vector<uint8_t> d(size);
            f.clear();
            f.seekg(uint64_t(lba) * kSector);
            if (!f.read(reinterpret_cast<char *>(d.data()), std::streamsize(size)))
                return false;
            for (size_t pos = 0; pos + 34 <= d.size();)
            {
                const uint8_t len = d[pos];
                if (!len)
                {
                    pos = (pos / kSector + 1) * kSector;
                    continue;
                }
                const uint8_t nameLen = d[pos + 32];
                if (len < 34 || pos + len > d.size() || 33u + nameLen > len)
                    return false;
                IsoEntry e;
                e.name.assign(reinterpret_cast<const char *>(&d[pos + 33]), nameLen);
                if (const size_t semi = e.name.find(';'); semi != std::string::npos)
                    e.name.erase(semi);
                e.lba = le32(&d[pos + 2]);
                e.size = le32(&d[pos + 10]);
                e.flags = d[pos + 25];
                e.dir = (e.flags & 2) != 0;
                if (uint64_t(e.lba) * kSector + e.size <= imageSize)
                    out.push_back(e);
                pos += len;
            }
            return true;
        }

        struct Overlay
        {
            uint32_t index = 0, load = 0, image = 0, extra = 0;
            std::string name, file; // "evs.bin", "002_evs.bin"
            std::vector<uint8_t> data;
        };

        // tools/py/bns_overlays.py: every 'MWo3' header on a sector boundary of LINKDATA.BNS. Each overlay is named,
        // checked against the manifest (`want`: file name -> SHA-256) and kept only if it is the expected one, so a
        // changed file can never make this hold more than the real overlays.
        bool scanOverlays(std::ifstream &f, const IsoEntry &bns, const Json &want, const std::atomic<bool> &stop,
                          std::vector<Overlay> &out, std::string &err)
        {
            std::set<std::string> seen;
            if (bns.flags & 0x80)
                return err = "LINKDATA.BNS is a multi-extent file", false;
            for (uint32_t sec = 0; sec < bns.size / kSector; ++sec)
            {
                if ((sec & 4095) == 0 && stop)
                    return err = "stopped", false;
                uint8_t head[kOvlHeader];
                f.clear();
                f.seekg((uint64_t(bns.lba) + sec) * kSector);
                if (!f.read(reinterpret_cast<char *>(head), sizeof head))
                    return err = "LINKDATA.BNS could not be read", false;
                if (std::memcmp(head, "MWo3", 4) != 0)
                    continue;
                if (stop)
                    return err = "stopped", false;
                Overlay o;
                o.index = le32(head + 4);
                o.load = le32(head + 8);
                o.image = le32(head + 0xC);
                o.extra = le32(head + 0x10);
                const uint32_t a18 = le32(head + 0x18), a1c = le32(head + 0x1C);
                const char *nm = reinterpret_cast<const char *>(head + 0x20);
                o.name.assign(nm, strnlen(nm, 0x20));
                const uint64_t total = uint64_t(o.image) + o.extra;
                if (uint64_t(sec) * kSector + total > bns.size || total < kOvlHeader || total > (16u << 20))
                    return err = "overlay " + std::to_string(o.index) + " runs past the end of LINKDATA.BNS", false;
                if (a18 != a1c || a18 != ((o.load + o.image + o.extra + 0x7f) & ~0x7fu))
                    return err = "overlay " + std::to_string(o.index) + ": unexpected header layout", false;
                if (o.name.empty() || !std::all_of(o.name.begin(), o.name.end(), [](char c) {
                        return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_';
                    }))
                    return err = "overlay " + std::to_string(o.index) + ": odd file name", false;
                char fn[64];
                std::snprintf(fn, sizeof fn, "%03u_%s", o.index, o.name.c_str());
                o.file = fn;
                const Json *w = want.get(o.file);
                if (!w || w->kind != Json::Str || !seen.insert(o.file).second)
                    return err = o.file + " is not one of this game's overlays", false;
                o.data.resize(size_t(total));
                f.clear();
                f.seekg((uint64_t(bns.lba) + sec) * kSector);
                if (!f.read(reinterpret_cast<char *>(o.data.data()), std::streamsize(total)))
                    return err = "overlay " + std::to_string(o.index) + ": short read", false;
                if (sha256(o.data) != w->s)
                    return err = o.file + " differs", false;
                out.push_back(std::move(o));
            }
            if (seen.size() != want.o.size())
                return err = "overlays missing", false;
            return true;
        }

        // tools/py/make_combined_elf.py: each payload into the first unused empty segment and section at its address.
        bool combineElf(const std::vector<uint8_t> &boot, const std::vector<const Overlay *> &parts,
                        std::vector<uint8_t> &d, std::string &err)
        {
            d = boot;
            if (d.size() < 52 || std::memcmp(d.data(), "\x7f" "ELF", 4) != 0 || d[4] != 1 || d[5] != 1)
                return err = "the boot program is not a 32-bit little-endian ELF", false;
            const uint32_t phoff = le32(&d[28]), shoff = le32(&d[32]);
            const uint16_t phnum = le16(&d[44]), shentsize = le16(&d[46]), shnum = le16(&d[48]);
            if (le16(&d[42]) != 32 || shentsize != 40 || phoff + phnum * 32u > d.size() ||
                shoff + uint64_t(shnum) * shentsize > d.size())
                return err = "unexpected ELF header sizes", false;
            std::set<int> usedPh, usedSh;
            for (const Overlay *o : parts)
            {
                const uint32_t len = uint32_t(o->data.size());
                int ph = -1, sh = -1;
                for (int i = 0; i < phnum && ph < 0; ++i)
                {
                    const size_t b = phoff + i * 32;
                    if (!usedPh.count(i) && le32(&d[b + 8]) == o->load && le32(&d[b + 16]) == 0 && le32(&d[b + 20]) >= len)
                        ph = i;
                }
                for (int i = 0; i < shnum && sh < 0; ++i)
                {
                    const size_t b = shoff + i * size_t(shentsize);
                    if (!usedSh.count(i) && le32(&d[b + 12]) == o->load && le32(&d[b + 20]) == 0)
                        sh = i;
                }
                if (ph < 0 || sh < 0)
                    return err = o->file + ": no empty segment at its load address is large enough", false;
                usedPh.insert(ph);
                usedSh.insert(sh);
                const size_t base = phoff + ph * 32, sbase = shoff + sh * size_t(shentsize);
                const uint32_t align = std::max({16u, le32(&d[base + 28]), le32(&d[sbase + 32])});
                if (!align || (align & (align - 1)) || align > (1u << 20))
                    return err = o->file + ": odd alignment", false;
                while (d.size() % align != o->load % align)
                    d.push_back(0);
                const uint32_t off = uint32_t(d.size());
                d.insert(d.end(), o->data.begin(), o->data.end());
                put32(d, base + 4, off);
                put32(d, base + 16, len);
                put32(d, base + 24, 5);
                put32(d, sbase + 4, 1);
                put32(d, sbase + 8, 6);
                put32(d, sbase + 16, off);
                put32(d, sbase + 20, len);
            }
            return true;
        }

        bool elfWord(const std::vector<uint8_t> &d, uint32_t address, uint32_t &word)
        {
            const uint32_t phoff = le32(&d[0x1C]);
            const uint16_t phentsize = le16(&d[0x2A]), phnum = le16(&d[0x2C]);
            for (uint32_t i = 0; i < phnum; ++i)
            {
                const size_t b = phoff + size_t(i) * phentsize;
                if (b + 20 > d.size())
                    return false;
                const uint32_t type = le32(&d[b]), off = le32(&d[b + 4]), vaddr = le32(&d[b + 8]),
                               filesz = le32(&d[b + 16]);
                if (type == 1 && vaddr <= address && address < vaddr + filesz)
                {
                    if (size_t(off) + (address - vaddr) + 4 > d.size())
                        return false;
                    word = le32(&d[off + address - vaddr]);
                    return true;
                }
            }
            return false;
        }

        // ---------------------------------------------------------------- the resident config
        // tools/py/make_recomp_config.py, step by step on lines (the analyzer writes one entry per line).
        struct Overrides
        {
            std::vector<std::pair<std::string, std::string>> skip, extraStubs, unbind;
            struct Patch
            {
                uint32_t address, original, value;
                std::string why;
            };
            std::vector<Patch> patches;
        };

        bool loadOverrides(const fs::path &p, Overrides &ov, std::string &err)
        {
            Json j;
            if (!parseJson(p, j))
                return err = "unreadable " + u8(p.filename()), false;
            const Json *fmt = j.get("format");
            if (!fmt || fmt->kind != Json::Num || fmt->n != 1)
                return err = "unknown overrides format", false;
            auto pairs = [&](const char *key, std::vector<std::pair<std::string, std::string>> &out) {
                const Json *a = j.get(key);
                if (!a || a->kind != Json::Arr)
                    return false;
                for (const Json &e : a->a)
                {
                    const Json *en = e.get("entry"), *why = e.get("why");
                    if (!en || !why || en->kind != Json::Str || why->kind != Json::Str)
                        return false;
                    out.emplace_back(en->s, why->s);
                }
                return true;
            };
            if (!pairs("skip", ov.skip) || !pairs("extra_stubs", ov.extraStubs) || !pairs("unbind", ov.unbind))
                return err = "overrides: bad list", false;
            const Json *pa = j.get("patches");
            if (!pa || pa->kind != Json::Arr)
                return err = "overrides: no patches", false;
            for (const Json &e : pa->a)
            {
                const Json *a = e.get("address"), *o = e.get("original"), *v = e.get("value"), *w = e.get("why");
                if (!a || !o || !v || !w || a->kind != Json::Str || o->kind != Json::Str || v->kind != Json::Str ||
                    w->kind != Json::Str)
                    return err = "overrides: bad patch", false;
                ov.patches.push_back({uint32_t(std::stoul(a->s, nullptr, 16)), uint32_t(std::stoul(o->s, nullptr, 16)),
                                      uint32_t(std::stoul(v->s, nullptr, 16)), w->s});
            }
            return true;
        }

        std::vector<std::string> splitLines(const std::string &t)
        {
            std::vector<std::string> v;
            std::string cur;
            for (size_t i = 0; i < t.size(); ++i)
            {
                if (t[i] == '\r')
                {
                    if (i + 1 < t.size() && t[i + 1] == '\n')
                        ++i;
                    v.push_back(cur);
                    cur.clear();
                }
                else if (t[i] == '\n')
                {
                    v.push_back(cur);
                    cur.clear();
                }
                else
                    cur += t[i];
            }
            if (!cur.empty())
                v.push_back(cur);
            return v;
        }

        bool startsWith(const std::string &s, const char *p) { return s.rfind(p, 0) == 0; }

        // The quoted entries of a top-level array ("name = [" ... "]"), one per line.
        std::vector<std::string> arrayEntries(const std::vector<std::string> &lines, const std::string &name, bool &found)
        {
            std::vector<std::string> out;
            found = false;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                if (lines[i] != name + " = [")
                    continue;
                found = true;
                for (size_t k = i + 1; k < lines.size() && lines[k] != "]"; ++k)
                {
                    const std::string &l = lines[k];
                    const size_t q = l.find('"'), e = q == std::string::npos ? q : l.find('"', q + 1);
                    if (q != std::string::npos && e != std::string::npos && l.find_first_not_of(' ') == q)
                        out.push_back(l.substr(q + 1, e - q - 1));
                }
                break;
            }
            return out;
        }

        int64_t addrOf(const std::string &entry)
        {
            const size_t at = entry.rfind('@');
            if (at == std::string::npos)
                return -1;
            return int64_t(std::stoull(entry.substr(at + 1), nullptr, 16));
        }

        bool residentConfig(const std::string &analyzer, const fs::path &elf, const fs::path &csv, const fs::path &out,
                            const std::vector<uint8_t> &elfBytes, const Overrides &ov, const std::set<uint32_t> &starts,
                            std::string &config, std::string &err)
        {
            std::vector<std::string> L = splitLines(analyzer);
            auto quoteOk = [](const std::string &s) { return s.find('"') == std::string::npos; };
            const std::string elfS = fwd(elf), csvS = fwd(csv), outS = fwd(out) + "/";
            if (!quoteOk(elfS) || !quoteOk(csvS) || !quoteOk(outS))
                return err = "a folder name contains a double quote", false;
            auto replaceOnce = [&](const char *prefix, const std::string &with, const char *what) {
                for (auto &l : L)
                    if (startsWith(l, prefix) && l.size() > strlen(prefix) && l.back() == '"')
                    {
                        l = with;
                        return true;
                    }
                err = std::string("override \"") + what + "\" did not apply";
                return false;
            };
            if (!replaceOnce("input = \"", "input = \"" + elfS + "\"", "input") ||
                !replaceOnce("ghidra_output = \"", "ghidra_output = \"" + csvS + "\"", "ghidra_output") ||
                !replaceOnce("output = \"", "output = \"" + outS + "\"", "output"))
                return false;
            // [general]: guest ABI lines right after the header.
            {
                auto it = std::find(L.begin(), L.end(), "[general]");
                if (it == L.end())
                    return err = "override \"guest_abi\" did not apply", false;
                L.insert(it + 1, {"guest_abi = true", "guest_set_id = \"resident\"",
                                  "table_register_function = \"k2RegisterResident\""});
            }
            for (const auto &p : ov.patches)
            {
                uint32_t w = 0;
                if (!elfWord(elfBytes, p.address, w))
                    return err = "patch address 0x" + hex8(p.address, false) + " is not in the ELF", false;
                if (w != p.original)
                    return err = "patch site 0x" + hex8(p.address, false) + " holds " + hex8(w, true) + ", not " +
                                 hex8(p.original, true), false;
            }
            {
                auto a = std::find(L.begin(), L.end(), "[patches]");
                auto b = std::find(a, L.end(), "[performance]");
                if (a == L.end() || b == L.end())
                    return err = "override \"drop analyzer patches\" did not apply", false;
                std::vector<std::string> mine = {"[patches]",
                                                 "# analyzer NOP patches removed: false positives (stores to data, not code)",
                                                 "# ours: tools/py/make_recomp_config.py PATCHES", "instructions = ["};
                for (const auto &p : ov.patches)
                    mine.push_back("  { address = \"0x" + hex8(p.address, true) + "\", value = \"0x" + hex8(p.value, true) +
                                   "\" },  # " + p.why);
                mine.push_back("]");
                mine.push_back("");
                const size_t ai = size_t(a - L.begin()), bi = size_t(b - L.begin());
                L.erase(L.begin() + ai, L.begin() + bi);
                L.insert(L.begin() + ai, mine.begin(), mine.end());
            }
            for (const auto &s : ov.skip)
                if (!startsWith(s.first, "@0x") || !starts.count(uint32_t(addrOf(s.first))))
                    return err = "skip entry " + s.first + " is not a function start", false;
            for (const auto &s : ov.extraStubs)
                if (addrOf(s.first) < 0 || !starts.count(uint32_t(addrOf(s.first))))
                    return err = "hand binding " + s.first + " is not a function start", false;
            if (!ov.skip.empty())
            {
                auto it = std::find(L.begin(), L.end(), "skip = []");
                if (it == L.end())
                    return err = "override \"skip list\" did not apply", false;
                std::vector<std::string> sk = {"skip = ["};
                for (const auto &s : ov.skip)
                    sk.push_back("  \"" + s.first + "\",  # " + s.second);
                sk.push_back("]");
                const size_t at = size_t(it - L.begin());
                L.erase(L.begin() + at);
                L.insert(L.begin() + at, sk.begin(), sk.end());
            }
            for (const auto &s : ov.unbind)
            {
                if (addrOf(s.first) < 0 || !starts.count(uint32_t(addrOf(s.first))))
                    return err = "unbind entry " + s.first + " is not a function start", false;
                auto it = std::find(L.begin(), L.end(), "  \"" + s.first + "\",");
                if (it == L.end())
                    return err = "override \"unbind " + s.first + "\" did not apply", false;
                L.erase(it);
            }
            {
                auto it = std::find(L.begin(), L.end(), "stubs = [");
                if (it == L.end())
                    return err = "override \"extra stubs\" did not apply", false;
                std::vector<std::string> ex;
                for (const auto &s : ov.extraStubs)
                    ex.push_back("  \"" + s.first + "\",  # hand binding: " + s.second);
                L.insert(it + 1, ex.begin(), ex.end());
            }
            // End-state checks (the Python script checks the parsed TOML; here: the lines the recompiler reads).
            auto count = [&](const std::string &l) { return std::count(L.begin(), L.end(), l); };
            if (count("input = \"" + elfS + "\"") != 1 || count("ghidra_output = \"" + csvS + "\"") != 1 ||
                count("output = \"" + outS + "\"") != 1 || count("guest_abi = true") != 1 ||
                count("guest_set_id = \"resident\"") != 1 || count("table_register_function = \"k2RegisterResident\"") != 1)
                return err = "resident config end-state check failed (paths or guest ABI)", false;
            bool f1 = false, f2 = false, f3 = false;
            const auto stubs = arrayEntries(L, "stubs", f1), untracked = arrayEntries(L, "untracked_stubs", f2),
                       entries = arrayEntries(L, "entry_points", f3);
            if (!f1)
                return err = "resident config has no stubs list", false;
            for (const auto &s : ov.extraStubs)
            {
                if (std::count(stubs.begin(), stubs.end(), s.first) != 1)
                    return err = "hand binding " + s.first + " missing or duplicated", false;
                for (const auto *list : {&stubs, &untracked, &entries})
                    for (const auto &x : *list)
                        if (x != s.first && addrOf(x) == addrOf(s.first))
                            return err = "hand binding " + s.first + " is already named by the analyzer", false;
            }
            for (const auto &s : ov.unbind)
                for (const auto *list : {&stubs, &untracked})
                    for (const auto &x : *list)
                        if (addrOf(x) == addrOf(s.first))
                            return err = s.first + " is still bound to a runtime handler", false;
            if (stubs.size() + untracked.size() < 200)
                return err = "too few stub names: the analyzer's symbol database did not load", false;
            config.clear();
            for (const auto &l : L)
                config += l + "\r\n"; // Python's text-mode write on Windows
            return true;
        }

        // tools/py/make_overlay_sets.py make_set(): the overlay set's config.
        std::string overlayConfig(const Overlay &o, const std::string &tag, const fs::path &elf, const fs::path &csv,
                                  const fs::path &out)
        {
            const std::string name = o.name.substr(0, o.name.size() - 4);
            std::string t;
            t += "# Kessen II overlay " + std::to_string(o.index) + " (" + name + "): generated by tools/py/make_overlay_sets.py\n";
            t += "[general]\n";
            t += "input = \"" + fwd(elf) + "\"\n";
            t += "ghidra_output = \"" + fwd(csv) + "\"\n";
            t += "output = \"" + fwd(out) + "/\"\n";
            t += "single_file_output = false\npatch_syscalls = false\npatch_cop0 = true\npatch_cache = true\n";
            t += "symbol_prefix = \"ovl" + tag + "_\"\n";
            t += "table_register_function = \"k2RegisterOvl" + tag + "\"\n";
            t += "guest_abi = true\n";
            t += "guest_set_id = \"ovl" + tag + "\"\n";
            t += "stubs = []\nskip = []\n\n[patches]\ninstructions = []\n";
            return t;
        }

        // tools/py/make_overlay_sets.py registry_text(): keep the two identical.
        std::string registryText(const std::vector<const Overlay *> &sets)
        {
            std::string t = "// Generated by tools/py/make_overlay_sets.py (or app/first_start_build.cpp): the overlay sets "
                            "of this build.\n#include \"overlay_registry.h\"\n\n";
            char b[256];
            for (const Overlay *o : sets)
            {
                std::snprintf(b, sizeof b,
                              "extern \"C\" int32_t k2RegisterOvl%03u(const Ps2HostApi *api, Ps2GuestTable *table);\n",
                              o->index);
                t += b;
            }
            t += "\nK2_OVERLAY_REGISTRY_EXPORT const K2OverlaySet k2OverlaySets[] = {\n";
            for (const Overlay *o : sets)
            {
                std::snprintf(b, sizeof b, "    {%uu, \"%s\", 0x%xu, \"%03u\", &k2RegisterOvl%03u},\n", o->index,
                              o->name.substr(0, o->name.size() - 4).c_str(), o->load, o->index, o->index);
                t += b;
            }
            t += "    {0u, nullptr, 0u, nullptr, nullptr}, // terminator\n};\n";
            return t;
        }

        // The audit set: the game's own copies of bound library functions (rows: compiler\rows\audit.csv), which
        // app/vu0_ps2.cpp runs for the sceVu0 functions (PS2 float rules) and --selftest compares with the host handlers.
        std::string auditConfig()
        {
            return "# Kessen II audit set: generated by tools/py/make_audit_set.py\n"
                   "[general]\n"
                   "input = \"../../ana/SLUS_202.75.app.elf\"\n"
                   "ghidra_output = \"../../ana/audit.csv\"\n"
                   "output = \"./\"\n"
                   "single_file_output = false\n"
                   "patch_syscalls = false\n"
                   "patch_cop0 = true\n"
                   "patch_cache = true\n"
                   "symbol_prefix = \"audit_\"\n"
                   "table_register_function = \"k2RegisterAudit\"\n"
                   "guest_abi = true\n"
                   "guest_set_id = \"audit\"\n"
                   "stubs = []\n"
                   "skip = []\n"
                   "\n"
                   "[patches]\n"
                   "instructions = []\n";
        }

        bool recompOk(const fs::path &log, const fs::path &out, std::string &why)
        {
            std::string l;
            readAll(log, l);
            if (l.find("Unhandled instructions: 0") == std::string::npos ||
                l.find("skipped: 0, decode failures: 0") == std::string::npos)
                return why = "the recompiler reported unhandled instructions or skipped functions", false;
            if (!fs::exists(out / "register_functions.cpp"))
                return why = "no register_functions.cpp", false;
            std::error_code ec;
            for (const auto &e : fs::directory_iterator(out, ec))
                if (e.path().extension() == ".cpp")
                {
                    std::string c;
                    readAll(e.path(), c);
                    if (c.find("// ERROR") != std::string::npos)
                        return why = "// ERROR in " + u8(e.path().filename()), false;
                }
            return true;
        }

        std::vector<fs::path> sortedCpp(const fs::path &dir)
        {
            std::vector<fs::path> v;
            std::error_code ec;
            for (const auto &e : fs::directory_iterator(dir, ec))
                if (e.is_regular_file() && e.path().extension() == ".cpp")
                    v.push_back(e.path());
            // Python's sorted(glob(...)): by file name, code point order (ASCII names).
            std::sort(v.begin(), v.end(), [](const fs::path &a, const fs::path &b) {
                return a.filename().wstring() < b.filename().wstring();
            });
            return v;
        }

        // ---------------------------------------------------------------- the PE check (build_game_clang.py check_dll)
        std::string checkDll(const fs::path &path, const std::map<std::string, bool> &exports)
        {
            std::vector<uint8_t> d;
            if (!readBytes(path, d) || d.size() < 0x40)
                return "unreadable";
            struct Sec
            {
                uint32_t va, vsize, rawsize, rawptr, chars;
            };
            std::vector<Sec> secs;
            uint32_t entry = 0, exportRva = 0, exportSize = 0;
            uint32_t dirs[16][2] = {};
            try
            {
                const uint32_t pe = le32(&d[0x3C]);
                if (d[0] != 'M' || d[1] != 'Z' || size_t(pe) + 24 > d.size() || std::memcmp(&d[pe], "PE\0\0", 4) != 0)
                    return "not a PE file";
                const uint16_t machine = le16(&d[pe + 4]), nsec = le16(&d[pe + 6]), optsize = le16(&d[pe + 20]);
                const size_t opt = pe + 24;
                if (opt + 112 + 128 > d.size() || machine != 0x8664 || le16(&d[opt]) != 0x20B)
                    return "not x64 PE32+";
                entry = le32(&d[opt + 16]);
                const uint32_t ndirs = std::min<uint32_t>(le32(&d[opt + 108]), 16);
                for (uint32_t i = 0; i < ndirs; ++i)
                {
                    dirs[i][0] = le32(&d[opt + 112 + 8 * i]);
                    dirs[i][1] = le32(&d[opt + 116 + 8 * i]);
                }
                for (uint32_t i = 0; i < nsec; ++i)
                {
                    const size_t o = opt + optsize + 40 * size_t(i);
                    if (o + 40 > d.size())
                        return "truncated PE headers";
                    secs.push_back({le32(&d[o + 12]), le32(&d[o + 8]), le32(&d[o + 16]), le32(&d[o + 20]), le32(&d[o + 36])});
                }
            }
            catch (...)
            {
                return "truncated PE headers";
            }
            auto section = [&](uint32_t rva) -> const Sec * {
                for (const Sec &s : secs)
                    if (s.va <= rva && rva < s.va + std::max(s.vsize, s.rawsize))
                        return &s;
                return nullptr;
            };
            auto off = [&](uint32_t rva, uint32_t size, size_t &out) {
                const Sec *s = section(rva);
                if (!s || uint64_t(rva) + size > uint64_t(s->va) + std::min(s->vsize, s->rawsize) ||
                    uint64_t(s->rawptr) + (rva - s->va) + size > d.size())
                    return false;
                out = s->rawptr + (rva - s->va);
                return true;
            };
            if (entry)
                return "has an entry point (DllMain)";
            const std::pair<int, const char *> banned[] = {
                {1, "imports"}, {13, "delay imports"}, {9, "TLS (callbacks run at load)"}, {12, "an import table"}};
            for (const auto &b : banned)
                if (dirs[b.first][0] || dirs[b.first][1])
                    return std::string("has ") + b.second;
            exportRva = dirs[0][0];
            exportSize = dirs[0][1];
            if (!exportRva || !exportSize)
                return "exports nothing";
            if (!dirs[3][0] || !dirs[3][1])
                return "has no exception directory (.pdata)";
            std::map<std::string, uint32_t> have;
            size_t e = 0;
            if (!off(exportRva, 40, e))
                return "bad export directory";
            const uint32_t nfuncs = le32(&d[e + 20]), nnames = le32(&d[e + 24]), funcs = le32(&d[e + 28]),
                           names = le32(&d[e + 32]), ords = le32(&d[e + 36]);
            for (uint32_t i = 0; i < nnames; ++i)
            {
                size_t a = 0, n = 0, oo = 0, fo = 0;
                if (!off(names + 4 * i, 4, a) || !off(le32(&d[a]), 1, n) || !off(ords + 2 * i, 2, oo))
                    return "bad export directory";
                const uint16_t ordinal = le16(&d[oo]);
                if (ordinal >= nfuncs || !off(funcs + 4 * ordinal, 4, fo))
                    return "export ordinal out of range";
                const char *nm = reinterpret_cast<const char *>(&d[n]);
                have[std::string(nm, strnlen(nm, d.size() - n))] = le32(&d[fo]);
            }
            if (nfuncs != exports.size() || have.size() != exports.size())
                return "unexpected exports";
            for (const auto &x : exports)
            {
                auto it = have.find(x.first);
                if (it == have.end())
                    return "does not export " + x.first;
                const uint32_t rva = it->second;
                if (exportRva <= rva && rva < exportRva + exportSize)
                    return x.first + " is a forwarder";
                size_t o = 0;
                if (!off(rva, 1, o))
                    return x.first + " points outside the file";
                if (bool(section(rva)->chars & 0x20000000) != x.second)
                    return x.first + " does not point at " + (x.second ? "code" : "data");
            }
            return {};
        }

        // ---------------------------------------------------------------- inputs
        struct Paths
        {
            fs::path compiler, code, tmp;
            fs::path recomp() const { return compiler / "ps2_recomp.exe"; }
            fs::path analyzer() const { return compiler / "ps2_analyzer.exe"; }
            fs::path clang() const { return compiler / "clang.exe"; }
            fs::path lld() const { return compiler / "lld-link.exe"; }
            fs::path resource() const { return compiler / "lib" / "clang" / "23"; }
            fs::path include() const { return compiler / "include"; }
            fs::path guest() const { return compiler / "guest"; }
            fs::path rows() const { return compiler / "rows"; }
        };

        Paths paths()
        {
            Paths p;
            p.compiler = exeDir() / "compiler";
            p.code = gameCodeDir();
            p.tmp = p.code / "build.tmp";
            return p;
        }

        // compiler\manifest.txt: "<sha256> <relative path>" per shipped file (the packager writes it).
        bool checkCompiler(const Paths &p, std::string &why, bool full)
        {
            std::string m;
            if (!readAll(p.compiler / "manifest.txt", m))
                return why = "compiler\\manifest.txt is missing", false;
            if (!full)
                return true;
            std::set<std::string> listed;
            for (const std::string &l : splitLines(m))
            {
                if (l.empty() || l[0] == '#')
                    continue;
                const std::string rel = l.size() > 65 ? l.substr(65) : std::string();
                // A plain relative path, each file once.
                if (l.size() < 66 || l[64] != ' ' || rel.find("..") != std::string::npos ||
                    rel.find('\\') != std::string::npos || rel[0] == '/' || rel.find(':') != std::string::npos ||
                    !listed.insert(rel).second)
                    return why = "compiler\\manifest.txt is damaged", false;
                if (sha256File(p.compiler / fs::u8path(rel)) != l.substr(0, 64))
                    return why = "compiler\\" + rel + " is missing or changed", false;
            }
            // Everything the build runs or reads by name must be listed (and so checked).
            for (const char *need : {"ps2_recomp.exe", "ps2_analyzer.exe", "clang.exe", "lld-link.exe",
                                     "recomp_overrides.json", "rows/manifest.json", "rows/resident.csv", "rows/audit.csv",
                                     "guest/ps2_guest_dll_support.cpp", "guest/ps2_guest_probe.cpp",
                                     "include/ps2_guest_abi.h", "include/ps2_guest_context.h", "include/overlay_registry.h"})
                if (!listed.count(need))
                    return why = std::string("compiler\\manifest.txt does not list ") + need, false;
            return true;
        }

        std::vector<std::string> compileFlags(const Paths &p)
        {
            return {"--no-default-config", "--target=x86_64-pc-windows-msvc", "-resource-dir", u8(p.resource()),
                    "-ffreestanding", "-nostdlibinc", "-fno-math-errno", "-fexceptions", "-fcxx-exceptions",
                    "-std=c++20", "-O2", "-march=x86-64-v2", "-ffp-contract=off", "-fno-strict-aliasing", "-w",
                    "-DNDEBUG", "-DWIN32", "-D_WINDOWS", "-DPS2_RUNTIME_LOGS=1", "-DPS2X_ENABLE_IOP_RPC_TRACE=1",
                    "-DPLATFORM_DESKTOP", "-DGRAPHICS_API_OPENGL_33", "-DPS2_GUEST_DLL"};
        }

        // The identity of a build, as built.txt records it (the DLL lines are added after linking).
        std::string identity(const Paths &p, const std::string &bootSha)
        {
            std::string flags;
            for (const auto &f : compileFlags(p))
                if (f != u8(p.resource())) // the folder moves with the install
                    flags += (flags.empty() ? "" : " ") + f;
            return "format=" + std::to_string(kBuiltFormat) + "\nabi=" + std::to_string(kGuestAbi) +
                   "\nboot_elf=" + bootSha + "\ncompiler=" + sha256File(p.compiler / "manifest.txt") +
                   "\nflags=" + flags + "\n";
        }

        std::string bootShaWanted(const Paths &p)
        {
            Json m;
            if (!parseJson(p.rows() / "manifest.json", m))
                return {};
            const Json *b = m.get("boot_elf_sha256");
            return b && b->kind == Json::Str ? b->s : std::string();
        }

        const char *kDllNames[] = {"kessen2_game.dll", "kessen2_overlays.dll", "kessen2_audit.dll"};

        // ---------------------------------------------------------------- the build
        struct Builder
        {
            Paths p;
            Reporter &rep;
            std::atomic<bool> &stop;
            Job job;
            bool tmpMine = false;

            [[noreturn]] void fail(int code, const std::string &msg)
            {
                throw Fail{code, msg};
            }

            void checkStop()
            {
                if (stop)
                    fail(kBuildCancelled, "Stopped.");
            }

            void build(const fs::path &iso)
            {
                std::error_code ec;
                const auto t0 = GetTickCount64();
                rep.step(0.0, "Checking the build tools");
                if (!job.ok)
                    fail(kBuildFailed, "Could not set up the build's process group (Windows job object)");
                // Every tool runs without the variables that add include folders or linker options behind the flags'
                // back (clang's CPATH & co., lld-link's LINK and _LINK_).
                const std::wstring env = clangEnvironment();
                std::string why;
                if (!checkCompiler(p, why, true))
                    fail(kBuildMissingTools, why);
                Overrides ov;
                if (!loadOverrides(p.compiler / "recomp_overrides.json", ov, why))
                    fail(kBuildMissingTools, "compiler\\" + why);
                Json manifest;
                if (!parseJson(p.rows() / "manifest.json", manifest))
                    fail(kBuildMissingTools, "compiler\\rows\\manifest.json is unreadable");
                const Json *bootWant = manifest.get("boot_elf_sha256"), *ovlWant = manifest.get("overlay_files_sha256"),
                           *rowsWant = manifest.get("rows_sha256");
                if (!bootWant || !ovlWant || !rowsWant || ovlWant->kind != Json::Obj || rowsWant->kind != Json::Obj)
                    fail(kBuildMissingTools, "compiler\\rows\\manifest.json is incomplete");
                for (const auto &r : rowsWant->o)
                    if (r.second.kind != Json::Str || sha256File(p.rows() / fs::u8path(r.first)) != r.second.s)
                        fail(kBuildMissingTools, "compiler\\rows\\" + r.first + " is missing or changed");

                // (1) the disc
                rep.step(0.01, "Reading the disc image");
                std::ifstream f(iso, std::ios::binary);
                if (!f)
                    fail(kBuildWrongDisc, "The disc image could not be opened: " + u8(iso));
                uint64_t imageSize = 0;
                std::vector<IsoEntry> root;
                if (!isoRoot(f, imageSize, root))
                    fail(kBuildWrongDisc, "This file is not a PlayStation 2 disc image (.iso): " + u8(iso));
                const IsoEntry *elfE = nullptr, *bnsE = nullptr;
                for (const auto &e : root)
                {
                    if (!e.dir && _stricmp(e.name.c_str(), "SLUS_202.75") == 0)
                        elfE = &e;
                    if (!e.dir && _stricmp(e.name.c_str(), "LINKDATA.BNS") == 0)
                        bnsE = &e;
                }
                const std::string wrongDisc = "This is not the US Kessen II disc (SLUS-20275). Kessen II PC needs a "
                                              "disc image of the US release.";
                if (!elfE || !bnsE || elfE->size > (64u << 20))
                    fail(kBuildWrongDisc, wrongDisc);
                std::vector<uint8_t> boot(elfE->size);
                f.clear();
                f.seekg(uint64_t(elfE->lba) * kSector);
                if (!f.read(reinterpret_cast<char *>(boot.data()), std::streamsize(boot.size())))
                    fail(kBuildWrongDisc, "The disc image could not be read (SLUS_202.75).");
                const std::string bootSha = sha256(boot);
                if (bootSha != bootWant->s)
                    fail(kBuildWrongDisc, wrongDisc + " (its boot program differs from the US release's)");
                std::vector<Overlay> overlays;
                if (!scanOverlays(f, *bnsE, *ovlWant, stop, overlays, why))
                {
                    checkStop();
                    fail(kBuildWrongDisc, wrongDisc + " (" + why + ")");
                }
                const Overlay *app = nullptr;
                for (const Overlay &o : overlays)
                    if (o.file == "001_app.bin")
                        app = &o;
                if (!app)
                    fail(kBuildWrongDisc, wrongDisc);
                // The overlay sets: the committed row files ovl/NNN.csv, in tag order.
                std::vector<std::pair<std::string, const Overlay *>> sets;
                for (const auto &r : rowsWant->o)
                {
                    if (r.first.size() != 11 || r.first.rfind("ovl/", 0) != 0)
                        continue;
                    const std::string tag = r.first.substr(4, 3);
                    const Overlay *ov2 = nullptr;
                    for (const Overlay &o : overlays)
                        if (o.index == uint32_t(std::stoul(tag)))
                            ov2 = &o;
                    if (!ov2)
                        fail(kBuildMissingTools, "rows for overlay " + tag + " but no such overlay on the disc");
                    sets.emplace_back(tag, ov2);
                }
                std::sort(sets.begin(), sets.end(), [](auto &a, auto &b) { return a.first < b.first; });
                checkStop();

                // A tree left by a killed build must not count against the free space (the lock is ours here).
                fs::remove_all(p.tmp, ec);
                // Disk space: the sources (~0.5 GB), objects and DLLs; ask for 2 GB.
                ULARGE_INTEGER freeBytes{};
                if (GetDiskFreeSpaceExW(exeDir().c_str(), &freeBytes, nullptr, nullptr) &&
                    freeBytes.QuadPart < (2ull << 30))
                    fail(kBuildNoSpace, "Not enough disk space: building the game code needs about 2 GB free in " +
                                            u8(exeDir()) + ".");

                // From here on the old code is replaced: no built.txt while the folder is half built, so a stopped
                // build is redone at the next start. (A wrong disc above changes nothing.)
                fs::create_directories(p.code, ec);
                fs::remove(p.code / "built.txt", ec);
                if (fs::exists(p.code / "built.txt"))
                    fail(kBuildFailed, "Could not replace " + u8(p.code / "built.txt") + " (is the game still running?)");
                // (2) combined ELFs
                rep.step(0.02, "Preparing the game's code");
                tmpMine = true; // from here on the temporary folder is this build's (cleaned up on failure)
                fs::remove_all(p.tmp, ec);
                if (fs::exists(p.tmp))
                    fail(kBuildFailed, "Could not clear " + u8(p.tmp) + " (is another program using it?)");
                const fs::path gen = p.tmp / "gen", ana = p.tmp / "ana", elfs = p.tmp / "elf", logs = p.tmp / "logs";
                for (const fs::path &d : {gen, ana, elfs, logs, p.tmp / "obj"})
                    fs::create_directories(d, ec);
                if (!fs::is_directory(logs))
                    fail(kBuildFailed, "Could not write to " + u8(p.tmp));
                std::vector<uint8_t> resElf;
                if (!combineElf(boot, {app}, resElf, why))
                    fail(kBuildFailed, why);
                const fs::path resElfPath = ana / "SLUS_202.75.app.elf";
                if (!writeAll(resElfPath, resElf.data(), resElf.size()))
                    fail(kBuildFailed, "Could not write " + u8(resElfPath));

                // (3) analyzer, resident config
                rep.step(0.03, "Analysing the game's code");
                if (run(job, {p.analyzer().wstring(), L"SLUS_202.75.app.elf", L"kessen2_analyzer.toml"}, ana,
                        logs / "analyzer.log", &env, stop) != 0)
                {
                    checkStop();
                    fail(kBuildFailed, "The analyzer failed: see logs\\build-game-code.log");
                }
                std::string analyzerToml, config, rowsText;
                if (!readAll(ana / "kessen2_analyzer.toml", analyzerToml))
                    fail(kBuildFailed, "The analyzer wrote no config");
                std::set<uint32_t> starts;
                if (!readAll(p.rows() / "resident.csv", rowsText))
                    fail(kBuildMissingTools, "compiler\\rows\\resident.csv is missing");
                {
                    const auto lines = splitLines(rowsText);
                    if (lines.empty() || lines[0] != "Name,Start,End,Size")
                        fail(kBuildMissingTools, "compiler\\rows\\resident.csv: unexpected header");
                    for (size_t i = 1; i < lines.size(); ++i)
                    {
                        const size_t c1 = lines[i].find(','), c2 = c1 == std::string::npos ? c1 : lines[i].find(',', c1 + 1);
                        if (c2 != std::string::npos)
                            starts.insert(uint32_t(std::stoul(lines[i].substr(c1 + 1, c2 - c1 - 1), nullptr, 16)));
                    }
                }
                // The recompiler reads paths through the ANSI code page: give it only relative ASCII paths (from its
                // working folder, gen), with the rows copied next to the ELF. The paths do not reach the generated code.
                fs::copy_file(p.rows() / "resident.csv", ana / "resident.csv", fs::copy_options::overwrite_existing, ec);
                if (ec)
                    fail(kBuildFailed, "Could not copy the function rows");
                if (!residentConfig(analyzerToml, "../ana/SLUS_202.75.app.elf", "../ana/resident.csv", ".", resElf, ov,
                                    starts, config, why))
                    fail(kBuildFailed, "The resident config could not be made: " + why);
                if (!writeAll(ana / "kessen2.toml", config))
                    fail(kBuildFailed, "Could not write the resident config");
                checkStop();

                // (3b) recompile: the resident set and every overlay set, in parallel
                const unsigned cores = std::max(2u, std::thread::hardware_concurrency());
                MEMORYSTATUSEX mem{sizeof mem};
                GlobalMemoryStatusEx(&mem);
                // clang -O2 peaks near 400 MB on the largest batches: one job per 600 MB available, cores - 1 at most.
                const unsigned jobs = std::max(1u, std::min(cores - 1, unsigned(mem.ullAvailPhys / (600ull << 20))));
                rep.line("[build] cores " + std::to_string(cores) + ", available memory " +
                         std::to_string(mem.ullAvailPhys >> 20) + " MB, jobs " + std::to_string(jobs));
                // The audit set's rows and config, beside the resident ELF it reads.
                size_t auditRows = 0;
                {
                    std::string rows;
                    if (!readAll(p.rows() / "audit.csv", rows))
                        fail(kBuildMissingTools, "compiler\\rows\\audit.csv is missing");
                    for (const std::string &l : splitLines(rows))
                        auditRows += !l.empty() && l != "Name,Start,End,Size";
                    fs::copy_file(p.rows() / "audit.csv", ana / "audit.csv", fs::copy_options::overwrite_existing, ec);
                    if (ec || !writeAll(ana / "audit.toml", auditConfig()))
                        fail(kBuildFailed, "Could not write the audit set's config");
                    fs::create_directories(gen / "audit", ec);
                }
                const size_t nRecomp = sets.size() + 2;
                std::atomic<size_t> recompDone{0};
                std::mutex failMu;
                std::string firstFail;
                parallel(nRecomp, jobs, stop, [&](size_t i) {
                    std::string w;
                    bool ok = false;
                    if (i == 0)
                    {
                        const int rc = run(job, {p.recomp().wstring(), L"../ana/kessen2.toml"}, gen,
                                           logs / "recomp-resident.log", &env, stop);
                        ok = rc == 0 && recompOk(logs / "recomp-resident.log", gen, w);
                        if (rc != 0)
                            w = "exit code " + std::to_string(rc);
                    }
                    else if (i == 1)
                    {
                        const fs::path out = gen / "audit", log = logs / "recomp-audit.log";
                        const int rc = run(job, {p.recomp().wstring(), L"../../ana/audit.toml"}, out, log, &env, stop);
                        ok = rc == 0 && recompOk(log, out, w);
                        if (rc != 0)
                            w = "exit code " + std::to_string(rc);
                        std::string text;
                        readAll(log, text);
                        if (ok && text.find("recompiled: " + std::to_string(auditRows) + ", stubs: 0") == std::string::npos)
                            ok = false, w = "not every audited function was recompiled";
                    }
                    else
                    {
                        const auto &[tag, o] = sets[i - 2];
                        std::vector<uint8_t> e;
                        const fs::path elfDir = elfs / tag, out = gen / "ovl" / tag;
                        std::error_code ec2;
                        fs::create_directories(elfDir, ec2);
                        fs::create_directories(out, ec2);
                        const fs::path elfPath = elfDir / ("SLUS_202.75.ovl" + tag + ".elf");
                        if (!combineElf(boot, {app, o}, e, w) || !writeAll(elfPath, e.data(), e.size()))
                            w = "combined ELF: " + w;
                        else
                        {
                            // Relative ASCII paths from the set's output folder (gen/ovl/NNN), as for the resident set.
                            const std::string up = "../../../elf/" + tag + "/";
                            const fs::path cfg = elfDir / "overlay.toml";
                            std::error_code ec3;
                            fs::copy_file(p.rows() / "ovl" / (tag + ".csv"), elfDir / "overlay.csv",
                                          fs::copy_options::overwrite_existing, ec3);
                            if (ec3 || !writeAll(cfg, overlayConfig(*o, tag, up + "SLUS_202.75.ovl" + tag + ".elf",
                                                                    up + "overlay.csv", ".")))
                                w = "could not write its config";
                            else
                            {
                                const fs::path log = logs / ("recomp-ovl" + tag + ".log");
                                const int rc = run(job, {p.recomp().wstring(), fs::u8path(up + "overlay.toml").wstring()},
                                                   out, log, &env, stop);
                                ok = rc == 0 && recompOk(log, out, w);
                                if (rc != 0)
                                    w = "exit code " + std::to_string(rc);
                            }
                        }
                        fs::remove(elfPath, ec2);
                    }
                    if (!ok && !stop)
                    {
                        std::lock_guard<std::mutex> lock(failMu);
                        if (firstFail.empty())
                            firstFail = (i == 0   ? std::string("resident set")
                                         : i == 1 ? std::string("audit set")
                                                  : "overlay set " + sets[i - 2].first) +
                                        ": " + w;
                        stop = true; // ends the others
                    }
                    const size_t d = ++recompDone;
                    rep.step(0.04 + 0.11 * double(d) / double(nRecomp),
                             "Translating the game's code (" + std::to_string(d) + " of " + std::to_string(nRecomp) + ")");
                });
                if (!firstFail.empty())
                {
                    rep.line("[build] " + firstFail);
                    fail(kBuildFailed, "The game code could not be built (" + firstFail +
                                           "): see logs\\build-game-code.log");
                }
                checkStop();
                // (4) the overlay registry
                {
                    std::vector<const Overlay *> regSets;
                    for (const auto &s : sets)
                        regSets.push_back(s.second);
                    if (!writeAll(gen / "ovl" / "overlay_registry.cpp", registryText(regSets)))
                        fail(kBuildFailed, "Could not write the overlay registry");
                }

                // (5) unity batches and clang (build_game_clang.py sets() and build(), dll mode)
                struct Set
                {
                    std::string name, dll;
                    std::vector<fs::path> files;
                    std::vector<fs::path> extra;
                };
                std::vector<Set> all;
                {
                    Set r{"resident", "kessen2_game", sortedCpp(gen), {gen}};
                    r.files.push_back(p.guest() / "ps2_guest_probe.cpp");
                    all.push_back(r);
                    for (const auto &s : sets)
                        all.push_back({s.first, "kessen2_overlays", sortedCpp(gen / "ovl" / s.first), {gen / "ovl" / s.first}});
                    all.push_back({"registry", "kessen2_overlays", {gen / "ovl" / "overlay_registry.cpp"}, {p.include()}});
                    all.push_back({"audit", "kessen2_audit", sortedCpp(gen / "audit"), {gen / "audit"}});
                }
                const std::vector<std::string> flags = compileFlags(p);
                const fs::path objroot = p.tmp / "obj";
                struct CJob
                {
                    std::vector<std::wstring> cmd;
                    fs::path obj;
                };
                std::vector<CJob> cjobs;
                std::map<std::string, std::vector<fs::path>> dllObjs;
                std::vector<std::string> dllOrder;
                for (const Set &s : all)
                {
                    const fs::path od = objroot / s.name;
                    fs::create_directories(od, ec);
                    if (std::find(dllOrder.begin(), dllOrder.end(), s.dll) == dllOrder.end())
                        dllOrder.push_back(s.dll);
                    for (size_t b = 0; b < s.files.size(); b += kBatch)
                    {
                        char nm[32];
                        std::snprintf(nm, sizeof nm, "batch%04zu", b / kBatch);
                        const fs::path src = od / (std::string(nm) + ".cpp"), obj = od / (std::string(nm) + ".obj");
                        std::string text;
                        for (size_t k = b; k < std::min(s.files.size(), b + kBatch); ++k)
                            text += "#include \"" + fwd(s.files[k]) + "\"\n";
                        if (!writeAll(src, text))
                            fail(kBuildFailed, "Could not write " + u8(src));
                        CJob j;
                        j.cmd.push_back(p.clang().wstring());
                        for (const auto &fl : flags)
                            j.cmd.push_back(fs::u8path(fl).wstring());
                        j.cmd.insert(j.cmd.end(), {L"-c", src.wstring(), L"-o", obj.wstring()});
                        for (const fs::path &x : s.extra)
                            j.cmd.push_back(L"-I" + x.wstring());
                        j.cmd.push_back(L"-I" + gen.wstring());
                        j.cmd.push_back(L"-I" + p.include().wstring());
                        j.obj = obj;
                        cjobs.push_back(std::move(j));
                        dllObjs[s.dll].push_back(obj);
                    }
                }
                std::atomic<size_t> cdone{0};
                rep.line("[build] " + std::to_string(cjobs.size()) + " batches");
                parallel(cjobs.size(), jobs, stop, [&](size_t i) {
                    fs::path log = cjobs[i].obj;
                    log += ".log";
                    const int rc = run(job, cjobs[i].cmd, p.tmp, log, &env, stop);
                    if (rc != 0 && !stop)
                    {
                        std::string text;
                        readAll(log, text);
                        std::lock_guard<std::mutex> lock(failMu);
                        if (firstFail.empty())
                        {
                            firstFail = "compiling " + u8(cjobs[i].obj.parent_path().filename()) + "/" +
                                        u8(cjobs[i].obj.filename()) + " failed (exit " + std::to_string(rc) + ")";
                            rep.line(text.substr(0, 4000));
                        }
                        stop = true;
                    }
                    const size_t d = ++cdone;
                    rep.step(0.15 + 0.80 * double(d) / double(cjobs.size()),
                             "Compiling the game's code (" + std::to_string(d) + " of " + std::to_string(cjobs.size()) +
                                 ")");
                });
                if (!firstFail.empty())
                {
                    rep.line("[build] " + firstFail);
                    fail(kBuildFailed, "The game code could not be built (" + firstFail + "): see logs\\build-game-code.log");
                }
                checkStop();

                // (6) support object and the links
                rep.step(0.95, "Linking the game's code");
                const fs::path support = objroot / "ps2_guest_dll_support.obj";
                {
                    std::vector<std::wstring> cmd = {p.clang().wstring()};
                    for (const auto &fl : flags)
                        cmd.push_back(fs::u8path(fl).wstring());
                    cmd.insert(cmd.end(), {L"-funwind-tables", L"-fasynchronous-unwind-tables", L"-c",
                                           (p.guest() / "ps2_guest_dll_support.cpp").wstring(), L"-o", support.wstring()});
                    if (run(job, cmd, p.tmp, logs / "support.log", &env, stop) != 0)
                    {
                        checkStop();
                        fail(kBuildFailed, "The game code could not be built (support object): see logs\\build-game-code.log");
                    }
                }
                for (const std::string &dll : dllOrder)
                {
                    for (const fs::path &o : dllObjs[dll])
                    {
                        std::string text;
                        readAll(o, text);
                        if (text.find(".CRT$XC") != std::string::npos)
                            fail(kBuildFailed, u8(o.filename()) + " has a static initialiser");
                    }
                    const fs::path linked = objroot / (dll + ".dll"), rsp = objroot / (dll + ".rsp");
                    std::string r;
                    for (size_t k = 0; k < dllObjs[dll].size(); ++k)
                        r += (k ? "\n" : "") + std::string("\"") + u8(dllObjs[dll][k]) + "\"";
                    if (!writeAll(rsp, r))
                        fail(kBuildFailed, "Could not write " + u8(rsp));
                    const int rc = run(job,
                                       {p.lld().wstring(), L"-dll", L"-noentry", L"-nodefaultlib", L"-machine:x64",
                                        L"-Brepro", L"-out:" + linked.wstring(),
                                        L"-implib:" + (objroot / (dll + ".lib")).wstring(), support.wstring(),
                                        L"@" + rsp.wstring()},
                                       p.tmp, logs / ("link-" + dll + ".log"), &env, stop);
                    checkStop();
                    if (rc != 0)
                        fail(kBuildFailed, "The game code could not be linked (" + dll + "): see logs\\build-game-code.log");
                    std::map<std::string, bool> exports;
                    if (dll == "kessen2_game")
                        exports = {{"k2RegisterResident", true}, {"k2_guest_probe", true}};
                    else if (dll == "kessen2_audit")
                        exports = {{"k2RegisterAudit", true}};
                    else
                    {
                        exports["k2OverlaySets"] = false;
                        for (const auto &s : sets)
                            exports["k2RegisterOvl" + s.first] = true;
                    }
                    const std::string problem = checkDll(linked, exports);
                    if (!problem.empty())
                        fail(kBuildFailed, dll + ".dll: " + problem);
                }

                // (7) into place, built.txt last
                std::string built = identity(p, bootSha);
                for (const char *name : kDllNames)
                {
                    const fs::path from = objroot / name, to = p.code / name;
                    fs::remove(to, ec);
                    fs::rename(from, to, ec);
                    if (ec)
                        fail(kBuildFailed, "Could not place " + std::string(name) + " in " + u8(p.code) +
                                               " (is the game still running?)");
                    const std::string h = sha256File(to);
                    if (h.size() != 64)
                        fail(kBuildFailed, "Could not read back " + std::string(name) + " in " + u8(p.code));
                    built += std::string("dll=") + name + " " + h + "\n";
                }
                // The developer build's DLL hashes (compiler\expected_dlls.txt): the same bytes prove this PC built
                // exactly the tested code. A difference is reported, not refused (the code came from the same checked
                // inputs; only the bytes are untested).
                {
                    std::string expected, line;
                    int matched = 0, listed = 0;
                    std::set<std::string> seen;
                    if (readAll(p.compiler / "expected_dlls.txt", expected))
                        for (const std::string &l : splitLines(expected))
                        {
                            const size_t sp = l.find(' ');
                            if (sp != 64 || !seen.insert(l.substr(65)).second)
                                continue;
                            ++listed;
                            const std::string want = "dll=" + l.substr(65) + " " + l.substr(0, 64) + "\n";
                            matched += built.find(want) != std::string::npos;
                        }
                    if (listed == int(std::size(kDllNames)) && matched == listed)
                        rep.line("[build] the game DLLs are byte-identical to the developer build (tested code)");
                    else
                        rep.line("[build] WARNING: the game DLLs differ from the developer build (" +
                                 std::to_string(matched) + " of " + std::to_string(listed) +
                                 " identical): please include this log in a bug report");
                }
                char secs[64];
                std::snprintf(secs, sizeof secs, "%.0f", double(GetTickCount64() - t0) / 1000.0);
                rep.line(std::string("[build] built in ") + secs + " s with " + std::to_string(jobs) + " jobs");
                if (!writeAll(p.code / "built.txt.tmp", built))
                    fail(kBuildFailed, "Could not write built.txt");
                fs::rename(p.code / "built.txt.tmp", p.code / "built.txt", ec);
                if (ec)
                    fail(kBuildFailed, "Could not write built.txt");
                // (8) the temporary folder (K2_BUILD_KEEP=1 keeps it: the equivalence check compares its sources)
                if (!GetEnvironmentVariableW(L"K2_BUILD_KEEP", nullptr, 0))
                    fs::remove_all(p.tmp, ec);
                rep.step(1.0, std::string("Built in ") + secs + " s");
            }
        };

        // One build per install: a lock file nobody else can open while this process holds it.
        struct Lock
        {
            HANDLE h = INVALID_HANDLE_VALUE;
            explicit Lock(const fs::path &p)
            {
                h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            }
            ~Lock()
            {
                if (h != INVALID_HANDLE_VALUE)
                    CloseHandle(h);
            }
            bool held() const { return h != INVALID_HANDLE_VALUE; }
        };

        int buildGameCode(const fs::path &iso, const std::function<void(double, const std::string &)> &progress,
                          std::atomic<bool> &stop, std::string &message)
        {
            Paths p = paths();
            std::error_code ec;
            // The lock sits beside game\code, so a refused disc leaves game\code as it was.
            fs::create_directories(p.code.parent_path(), ec);
            fs::create_directories(exeDir() / "logs", ec);
            Lock lock(p.code.parent_path() / "build-game-code.lock");
            if (!lock.held())
            {
                message = "The game code is already being built (or " + u8(p.code.parent_path()) + " cannot be written).";
                return kBuildBusy;
            }
            {
                // Another start may have finished a build while this one waited for the lock: check again under it.
                std::string why;
                if (gameCodeCurrent(why))
                {
                    if (progress)
                        progress(1.0, "Already built");
                    message = "Already built";
                    return kBuildOk;
                }
            }
            Reporter rep;
            rep.progress = progress;
            rep.log.open(exeDir() / "logs" / "build-game-code.log", std::ios::trunc);
            rep.line("[build] Kessen II PC " K2_VERSION ": building the game code from " + u8(iso));
            Builder b{p, rep, stop};
            int code = kBuildOk;
            try
            {
                b.build(iso);
            }
            catch (const Fail &f)
            {
                code = f.code;
                message = f.message;
            }
            catch (const std::exception &e)
            {
                code = kBuildFailed;
                message = std::string("The game code could not be built (") + e.what() + "): see logs\\build-game-code.log";
            }
            catch (...)
            {
                code = kBuildFailed;
                message = "The game code could not be built: see logs\\build-game-code.log";
            }
            if (code != kBuildOk)
            {
                stop = true;
                rep.line("[build] FAILED (" + std::to_string(code) + "): " + message);
                // Keep the folder's logs in the log file, then remove the half-built tree (unless kept). Only a tree
                // this attempt made: a refused disc never touches what an earlier build left.
                if (b.tmpMine && fs::is_directory(p.tmp / "logs"))
                    for (const auto &e : fs::directory_iterator(p.tmp / "logs", ec))
                    {
                        std::string t;
                        if (readAll(e.path(), t) && !t.empty())
                            rep.line("---- " + u8(e.path().filename()) + " (last 3000 bytes)\n" +
                                     t.substr(t.size() > 3000 ? t.size() - 3000 : 0));
                    }
                if (b.tmpMine && !GetEnvironmentVariableW(L"K2_BUILD_KEEP", nullptr, 0))
                    fs::remove_all(p.tmp, ec);
            }
            return code;
        }
    }

    bool gameCodeCurrent(std::string &why)
    {
        const Paths p = paths();
        std::string built;
        if (!readAll(p.code / "built.txt", built))
            return why = "the game code has not been built yet", false;
        if (!checkCompiler(p, why, false))
            return false;
        const std::string want = identity(p, bootShaWanted(p));
        if (built.compare(0, want.size(), want) != 0)
            return why = "the game code was built by another version", false;
        // Exactly one line per game DLL, in order, each with the SHA-256 of the file as it is now.
        const std::vector<std::string> rest = splitLines(built.substr(want.size()));
        if (rest.size() != std::size(kDllNames))
            return why = "built.txt is incomplete", false;
        for (size_t i = 0; i < rest.size(); ++i)
        {
            const std::string head = std::string("dll=") + kDllNames[i] + " ";
            const std::string &l = rest[i];
            if (l.size() != head.size() + 64 || l.compare(0, head.size(), head) != 0)
                return why = "built.txt is incomplete", false;
            const std::string have = sha256File(p.code / kDllNames[i]);
            if (have.size() != 64 || have != l.substr(head.size()))
                return why = "a game code file is missing or changed", false;
        }
        return true;
    }

    std::string buildGameCodeMessage(int code)
    {
        switch (code)
        {
        case kBuildOk: return {};
        case kBuildWrongDisc: return "This is not the US Kessen II disc (SLUS-20275).";
        case kBuildNoSpace: return "Not enough disk space to build the game code (about 2 GB needed).";
        case kBuildCancelled: return "Building the game code was stopped. It starts again the next time you play.";
        case kBuildBusy: return "The game code is already being built.";
        case kBuildMissingTools: return "The compiler folder is missing or damaged: unpack the release again.";
        default: return "The game code could not be built: see logs\\build-game-code.log.";
        }
    }

    int buildGameCodeConsole(const fs::path &iso)
    {
        std::string why;
        if (gameCodeCurrent(why))
        {
            std::printf("progress 1 Already built\n");
            std::fflush(stdout);
            return kBuildOk;
        }
        std::atomic<bool> stop{false};
        std::string message;
        std::mutex mu;
        double last = -1;
        std::string lastText;
        const int rc = buildGameCode(iso,
                                     [&](double f, const std::string &t) {
                                         std::lock_guard<std::mutex> lock(mu);
                                         if (f - last < 0.002 && t == lastText)
                                             return;
                                         // Step texts with counts change often: print at most every 0.2%.
                                         if (f - last < 0.002 && f < 1.0)
                                             return;
                                         last = f;
                                         lastText = t;
                                         std::printf("progress %.4f %s\n", f, t.c_str());
                                         std::fflush(stdout);
                                     },
                                     stop, message);
        if (rc != kBuildOk)
            std::printf("%s\n", message.c_str());
        std::fflush(stdout);
        return rc;
    }

    // ---------------------------------------------------------------- the window
    namespace
    {
        struct WinState
        {
            std::atomic<double> progress{0};
            std::mutex mu;
            std::string text = "Starting";
            std::atomic<bool> stop{false}, finished{false};
            HWND wnd = nullptr, button = nullptr;
        };
        WinState *g_win = nullptr;

        LRESULT CALLBACK buildWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
        {
            WinState *s = g_win;
            switch (msg)
            {
            case WM_COMMAND:
                if (LOWORD(wp) == 1 && s)
                {
                    s->stop = true;
                    EnableWindow(s->button, FALSE);
                    std::lock_guard<std::mutex> lock(s->mu);
                    s->text = "Stopping...";
                }
                return 0;
            case WM_CLOSE:
                if (s && !s->finished)
                {
                    SendMessageW(h, WM_COMMAND, 1, 0);
                    return 0;
                }
                DestroyWindow(h);
                return 0;
            case WM_APP:
                DestroyWindow(h);
                return 0;
            case WM_TIMER:
                InvalidateRect(h, nullptr, FALSE);
                if (s && s->finished)
                    DestroyWindow(h);
                return 0;
            case WM_PAINT:
            {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(h, &ps);
                RECT rc;
                GetClientRect(h, &rc);
                HBRUSH bg = CreateSolidBrush(RGB(32, 28, 24));
                FillRect(dc, &rc, bg);
                DeleteObject(bg);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(236, 224, 196));
                HFONT font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                         L"Segoe UI");
                HGDIOBJ old = SelectObject(dc, font);
                RECT t1{16, 12, rc.right - 16, 34};
                DrawTextW(dc, L"Building the game code from your disc (first start only)", -1, &t1, DT_LEFT | DT_SINGLELINE);
                std::string text;
                if (s)
                {
                    std::lock_guard<std::mutex> lock(s->mu);
                    text = s->text;
                }
                const std::wstring wt = wide(text);
                RECT t2{16, 72, rc.right - 16, 94};
                DrawTextW(dc, wt.c_str(), -1, &t2, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(dc, old);
                DeleteObject(font);
                RECT bar{16, 42, rc.right - 16, 62};
                HBRUSH frame = CreateSolidBrush(RGB(90, 78, 60)), fill = CreateSolidBrush(RGB(190, 150, 70));
                FrameRect(dc, &bar, frame);
                RECT in = bar;
                InflateRect(&in, -2, -2);
                in.right = in.left + LONG(double(in.right - in.left) * (s ? s->progress.load() : 0.0));
                FillRect(dc, &in, fill);
                DeleteObject(frame);
                DeleteObject(fill);
                EndPaint(h, &ps);
                return 0;
            }
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(h, msg, wp, lp);
        }
    }

    int buildGameCodeWindow(const fs::path &iso)
    {
        std::string why;
        if (gameCodeCurrent(why))
            return kBuildOk;
        WinState state;
        g_win = &state;
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = buildWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)) /* IDC_ARROW */;
        wc.lpszClassName = L"K2BuildGameCode";
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        RegisterClassW(&wc);
        const int w = 520, h = 170;
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        state.wnd = CreateWindowExW(0, wc.lpszClassName, L"Kessen II PC", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                                    (work.left + work.right - w) / 2, (work.top + work.bottom - h) / 2, w, h, nullptr,
                                    nullptr, inst, nullptr);
        if (!state.wnd)
        {
            g_win = nullptr;
            return buildGameCodeConsole(iso); // no window: build anyway
        }
        RECT rc;
        GetClientRect(state.wnd, &rc);
        state.button = CreateWindowW(L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, rc.right - 106,
                                     rc.bottom - 38, 90, 28, state.wnd, HMENU(1), inst, nullptr);
        ShowWindow(state.wnd, SW_SHOW);
        SetTimer(state.wnd, 1, 100, nullptr);
        int rc2 = kBuildFailed;
        std::string message;
        std::thread worker([&]() {
            rc2 = buildGameCode(iso,
                                [&](double f, const std::string &t) {
                                    state.progress = f;
                                    std::lock_guard<std::mutex> lock(state.mu);
                                    state.text = t;
                                },
                                state.stop, message);
            state.finished = true;
            PostMessageW(state.wnd, WM_APP, 0, 0); // closes the window (the timer only repaints)
        });
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        worker.join();
        g_win = nullptr;
        if (rc2 != kBuildOk && rc2 != kBuildCancelled)
        {
            const std::string text = message.empty() ? buildGameCodeMessage(rc2) : message;
            MessageBoxW(nullptr, wide(text).c_str(), L"Kessen II PC", MB_OK | MB_ICONERROR);
        }
        std::cout << "[kessen2] game code build: " << (rc2 == kBuildOk ? "done" : message) << std::endl;
        return rc2;
    }

    bool cpuHasRequiredFeatures(); // app/cpu_check.cpp (also run before main, before any AVX2 initialiser)
    const wchar_t *cpuTooOldText();

    // main's check: the same test (the early one has already passed on a real start), plus K2_CPU_CHECK_TEST=fail to
    // see the message path.
    bool cpuSupported()
    {
        bool ok = cpuHasRequiredFeatures();
        wchar_t test[16] = {};
        if (GetEnvironmentVariableW(L"K2_CPU_CHECK_TEST", test, 16) && wcscmp(test, L"fail") == 0)
            ok = false;
        if (!ok)
        {
            std::wcerr << L"[kessen2] " << cpuTooOldText() << std::endl;
            if (!GetEnvironmentVariableW(L"K2_NO_MESSAGE_BOX", nullptr, 0))
                MessageBoxW(nullptr, cpuTooOldText(), L"Kessen II PC", MB_OK | MB_ICONERROR);
        }
        return ok;
    }
}
