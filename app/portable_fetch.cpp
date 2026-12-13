#include "portable_fetch.h"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <new>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        // ---------------------------------------------------------------- SHA-256 (Windows CNG)
        class Sha256
        {
        public:
            Sha256()
            {
                ok_ = BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
                      BCryptCreateHash(alg_, &h_, nullptr, 0, nullptr, 0, 0) == 0;
            }
            ~Sha256()
            {
                if (h_)
                    BCryptDestroyHash(h_);
                if (alg_)
                    BCryptCloseAlgorithmProvider(alg_, 0);
            }
            Sha256(const Sha256 &) = delete;
            Sha256 &operator=(const Sha256 &) = delete;
            void add(const void *data, size_t n)
            {
                if (ok_ && n)
                    BCryptHashData(h_, static_cast<PUCHAR>(const_cast<void *>(data)), ULONG(n), 0);
            }
            std::string hex()
            {
                UCHAR d[32];
                if (!ok_ || BCryptFinishHash(h_, d, sizeof d, 0) != 0)
                    return {};
                std::string out;
                for (UCHAR b : d)
                {
                    char x[3];
                    std::snprintf(x, sizeof x, "%02x", b);
                    out += x;
                }
                return out;
            }

        private:
            BCRYPT_ALG_HANDLE alg_ = nullptr;
            BCRYPT_HASH_HANDLE h_ = nullptr;
            bool ok_ = false;
        };

        std::string pathU8(const fs::path &p)
        {
            const auto u = p.u8string();
            return std::string(u.begin(), u.end());
        }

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

        struct Internet
        {
            HINTERNET h = nullptr;
            Internet() = default;
            explicit Internet(HINTERNET x) : h(x) {}
            ~Internet()
            {
                if (h)
                    WinHttpCloseHandle(h);
            }
            Internet(const Internet &) = delete;
            Internet &operator=(const Internet &) = delete;
        };

        // The reason in words, naming the step that failed: the old "no internet connection?" hid the real cause.
        std::string winhttpReason(DWORD e, const std::string &step, const std::string &host)
        {
            std::string why;
            switch (e)
            {
            case ERROR_WINHTTP_NAME_NOT_RESOLVED: why = "the name " + host + " could not be looked up (no internet, or DNS is blocked)"; break;
            case ERROR_WINHTTP_CANNOT_CONNECT: why = "could not connect to " + host; break;
            case ERROR_WINHTTP_CONNECTION_ERROR: why = "the connection to " + host + " broke"; break;
            case ERROR_WINHTTP_TIMEOUT: why = "timed out talking to " + host; break;
            case ERROR_WINHTTP_SECURE_FAILURE:
            case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
            case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
            case ERROR_WINHTTP_SECURE_CERT_REV_FAILED:
            case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE:
            case ERROR_WINHTTP_SECURE_INVALID_CA:
            case ERROR_WINHTTP_SECURE_INVALID_CERT:
                why = "the secure (TLS) check of " + host +
                      " failed: this PC does not trust its certificate (or its clock is wrong). Nothing was bypassed";
                break;
            default: why = "Windows error " + std::to_string(e);
            }
            return step + ": " + why;
        }

        struct Url
        {
            bool secure = true, file = false;
            std::wstring host, path;
            INTERNET_PORT port = 443;
            std::string hostUtf8;
        };

        bool parseUrl(const std::string &url, const FetchOptions &opt, Url &u, std::string &error)
        {
            if (url.rfind("file://", 0) == 0)
            {
                if (!opt.allowTestUrls)
                    return error = "only https:// addresses are allowed", false;
                u.file = true;
                return true;
            }
            URL_COMPONENTS c{};
            c.dwStructSize = sizeof c;
            c.dwSchemeLength = c.dwHostNameLength = c.dwUrlPathLength = c.dwExtraInfoLength = DWORD(-1);
            const std::wstring w = widen(url);
            if (!WinHttpCrackUrl(w.c_str(), DWORD(w.size()), 0, &c))
                return error = "the address is not valid: " + url, false;
            u.secure = c.nScheme == INTERNET_SCHEME_HTTPS;
            if (!u.secure && !(opt.allowTestUrls && c.nScheme == INTERNET_SCHEME_HTTP))
                return error = "only https:// addresses are allowed", false;
            u.host.assign(c.lpszHostName, c.dwHostNameLength);
            u.path.assign(c.lpszUrlPath, c.dwUrlPathLength);
            if (c.dwExtraInfoLength)
                u.path.append(c.lpszExtraInfo, c.dwExtraInfoLength);
            if (u.path.empty())
                u.path = L"/";
            u.port = c.nPort;
            for (const wchar_t c : u.host) // host names are ASCII (punycode)
                u.hostUtf8 += c < 128 ? char(c) : '?';
            return true;
        }

        // Streams the body of GET `url` to `sink` (false = stop). The one implementation behind httpGet and httpDownload.
        bool fetch(const std::string &url, const FetchOptions &opt, const std::function<bool(const uint8_t *, size_t)> &sink,
                   std::string &error)
        {
            Url u;
            if (!parseUrl(url, opt, u, error))
                return false;
            const ULONGLONG started = GetTickCount64();
            if (u.file) // tests only: file:///D:/dir/name
            {
                std::string p = url.substr(7);
                if (p.size() > 2 && p[0] == '/' && p[2] == ':')
                    p.erase(0, 1);
                std::string dec;
                for (size_t i = 0; i < p.size(); ++i)
                {
                    if (p[i] == '%' && i + 2 < p.size())
                    {
                        dec += char(std::strtol(p.substr(i + 1, 2).c_str(), nullptr, 16));
                        i += 2;
                    }
                    else
                        dec += p[i];
                }
                std::ifstream f(fs::path(widen(dec)), std::ios::binary);
                if (!f)
                    return error = "the file could not be opened", false;
                std::vector<char> buf(1 << 16);
                while (f.read(buf.data(), std::streamsize(buf.size())) || f.gcount() > 0)
                    if (!sink(reinterpret_cast<const uint8_t *>(buf.data()), size_t(f.gcount())))
                        return error = "stopped", false;
                return true;
            }
            Internet session(WinHttpOpen(widen(opt.userAgent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                         WINHTTP_NO_PROXY_BYPASS, 0));
            if (!session.h)
                return error = winhttpReason(GetLastError(), "starting the network", u.hostUtf8), false;
            // Each step (look up, connect, send, receive) may take up to half the overall limit (the deadline is checked between steps);
            // a cancellable job (opt.stop) waits at most 8 s in any one step, so quitting is never held up for long.
            const int cap = opt.totalTimeoutMs ? int(opt.totalTimeoutMs / 2) : 1 << 30;
            const int step = opt.stop ? 8000 : 15000;
            if (!WinHttpSetTimeouts(session.h, (std::min)(step, cap), (std::min)(step, cap), (std::min)(step * 2, cap), (std::min)(step, cap)))
                return error = winhttpReason(GetLastError(), "preparing the request", u.hostUtf8), false;
            DWORD redirects = 3; // GitHub needs one or two; the default of 10 only lengthens a bad answer
            WinHttpSetOption(session.h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &redirects, sizeof redirects);
            // Only https may redirect to https: a redirect to plain http is refused (the default, set for clarity).
            DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
            if (!WinHttpSetOption(session.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy))
                return error = winhttpReason(GetLastError(), "preparing the request", u.hostUtf8), false;
            Internet conn(WinHttpConnect(session.h, u.host.c_str(), u.port, 0));
            if (!conn.h)
                return error = winhttpReason(GetLastError(), "connecting", u.hostUtf8), false;
            Internet req(WinHttpOpenRequest(conn.h, L"GET", u.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            u.secure ? WINHTTP_FLAG_SECURE : 0));
            if (!req.h)
                return error = winhttpReason(GetLastError(), "preparing the request", u.hostUtf8), false;
            std::wstring headers;
            if (!opt.accept.empty())
                headers = L"Accept: " + widen(opt.accept) + L"\r\n";
            if (!WinHttpSendRequest(req.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                    headers.empty() ? 0 : DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                !WinHttpReceiveResponse(req.h, nullptr))
                return error = winhttpReason(GetLastError(), "asking " + u.hostUtf8, u.hostUtf8), false;
            DWORD status = 0, sz = sizeof status;
            WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                                WINHTTP_NO_HEADER_INDEX);
            if (status != 200)
                return error = u.hostUtf8 + " answered HTTP " + std::to_string(status), false;
            uint64_t total = 0, got = 0;
            DWORD len = 0;
            sz = sizeof len;
            if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &len, &sz,
                                    WINHTTP_NO_HEADER_INDEX))
                total = len;
            std::vector<uint8_t> buf(1 << 16);
            for (;;)
            {
                if (opt.stop && opt.stop->load())
                    return error = "stopped", false;
                if (opt.totalTimeoutMs && GetTickCount64() - started > opt.totalTimeoutMs)
                    return error = "the download took too long", false;
                DWORD n = 0;
                if (!WinHttpReadData(req.h, buf.data(), DWORD(buf.size()), &n))
                    return error = winhttpReason(GetLastError(), "downloading", u.hostUtf8), false;
                if (n == 0)
                    break;
                got += n;
                if (opt.maxBytes && got > opt.maxBytes)
                    return error = "the download is larger than expected: refused", false;
                if (!sink(buf.data(), n))
                    return error = "the download was refused (too large) or could not be stored", false;
                if (opt.progress)
                    opt.progress(got, total);
            }
            if (opt.totalTimeoutMs && GetTickCount64() - started > opt.totalTimeoutMs)
                return error = "the download took too long", false;
            if (total && got != total)
                return error = "downloading: the connection ended early (" + std::to_string(got) + " of " + std::to_string(total) + " bytes)",
                       false;
            return true;
        }

        // ---------------------------------------------------------------- CRC-32
        uint32_t crc32(const uint8_t *p, size_t n)
        {
            struct Table
            {
                uint32_t t[256];
                Table()
                {
                    for (uint32_t i = 0; i < 256; ++i)
                    {
                        uint32_t c = i;
                        for (int k = 0; k < 8; ++k)
                            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                        t[i] = c;
                    }
                }
            };
            static const Table kTable; // built once, thread-safely
            const uint32_t *table = kTable.t;
            uint32_t c = 0xFFFFFFFFu;
            for (size_t i = 0; i < n; ++i)
                c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
            return c ^ 0xFFFFFFFFu;
        }

        // ---------------------------------------------------------------- inflate (after Mark Adler's public-domain puff.c)
        struct Inflater
        {
            const uint8_t *in;
            size_t inLen, inPos = 0;
            uint8_t *out;
            size_t outLen, outPos = 0;
            uint32_t bitBuf = 0;
            int bitCnt = 0;

            struct Huff
            {
                uint16_t count[16];
                uint16_t symbol[288];
            };

            int bits(int need, bool &err)
            {
                uint32_t val = bitBuf;
                while (bitCnt < need)
                {
                    if (inPos >= inLen)
                        return err = true, 0;
                    val |= uint32_t(in[inPos++]) << bitCnt;
                    bitCnt += 8;
                }
                bitBuf = val >> need;
                bitCnt -= need;
                return int(val & ((1u << need) - 1));
            }

            static int construct(Huff &h, const uint8_t *length, int n)
            {
                for (int len = 0; len <= 15; ++len)
                    h.count[len] = 0;
                for (int s = 0; s < n; ++s)
                    ++h.count[length[s]];
                if (h.count[0] == n)
                    return 0;
                int left = 1;
                for (int len = 1; len <= 15; ++len)
                {
                    left <<= 1;
                    left -= h.count[len];
                    if (left < 0)
                        return left; // over-subscribed
                }
                uint16_t offs[16];
                offs[1] = 0;
                for (int len = 1; len < 15; ++len)
                    offs[len + 1] = uint16_t(offs[len] + h.count[len]);
                for (int s = 0; s < n; ++s)
                    if (length[s])
                        h.symbol[offs[length[s]]++] = uint16_t(s);
                return left; // > 0: incomplete
            }

            int decode(const Huff &h, bool &err)
            {
                int code = 0, first = 0, index = 0;
                for (int len = 1; len <= 15; ++len)
                {
                    code |= bits(1, err);
                    if (err)
                        return -1;
                    const int count = h.count[len];
                    if (code - count < first)
                        return h.symbol[index + (code - first)];
                    index += count;
                    first += count;
                    first <<= 1;
                    code <<= 1;
                }
                return err = true, -1;
            }

            bool codes(const Huff &lencode, const Huff &distcode)
            {
                static const uint16_t lens[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
                static const uint16_t lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
                static const uint16_t dists[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
                static const uint16_t dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
                bool err = false;
                for (;;)
                {
                    int sym = decode(lencode, err);
                    if (err)
                        return false;
                    if (sym < 256)
                    {
                        if (outPos >= outLen)
                            return false;
                        out[outPos++] = uint8_t(sym);
                    }
                    else if (sym == 256)
                        return true;
                    else
                    {
                        sym -= 257;
                        if (sym >= 29)
                            return false;
                        const int len = lens[sym] + bits(lext[sym], err);
                        const int ds = decode(distcode, err);
                        if (err || ds < 0 || ds >= 30)
                            return false;
                        const size_t dist = size_t(dists[ds]) + size_t(bits(dext[ds], err));
                        if (err || dist > outPos || outPos + size_t(len) > outLen)
                            return false;
                        for (int i = 0; i < len; ++i, ++outPos)
                            out[outPos] = out[outPos - dist];
                    }
                }
            }

            bool stored()
            {
                bitBuf = 0;
                bitCnt = 0;
                if (inPos + 4 > inLen)
                    return false;
                const unsigned len = in[inPos] | (in[inPos + 1] << 8);
                const unsigned nlen = in[inPos + 2] | (in[inPos + 3] << 8);
                inPos += 4;
                if (len != (~nlen & 0xFFFF) || inPos + len > inLen || outPos + len > outLen)
                    return false;
                std::memcpy(out + outPos, in + inPos, len);
                inPos += len;
                outPos += len;
                return true;
            }

            bool fixed()
            {
                struct Fixed
                {
                    Huff lencode, distcode;
                    Fixed()
                    {
                        uint8_t lengths[288];
                        int s = 0;
                        for (; s < 144; ++s) lengths[s] = 8;
                        for (; s < 256; ++s) lengths[s] = 9;
                        for (; s < 280; ++s) lengths[s] = 7;
                        for (; s < 288; ++s) lengths[s] = 8;
                        construct(lencode, lengths, 288);
                        for (s = 0; s < 30; ++s) lengths[s] = 5;
                        construct(distcode, lengths, 30);
                    }
                };
                static const Fixed kFixed; // built once, thread-safely
                return codes(kFixed.lencode, kFixed.distcode);
            }

            bool dynamic()
            {
                static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                bool err = false;
                const int nlen = bits(5, err) + 257, ndist = bits(5, err) + 1, ncode = bits(4, err) + 4;
                if (err || nlen > 286 || ndist > 30)
                    return false;
                uint8_t lengths[320] = {};
                for (int i = 0; i < ncode; ++i)
                    lengths[order[i]] = uint8_t(bits(3, err));
                if (err)
                    return false;
                Huff lencode, distcode;
                if (construct(lencode, lengths, 19) != 0)
                    return false;
                int index = 0;
                std::memset(lengths, 0, sizeof lengths);
                while (index < nlen + ndist)
                {
                    int sym = decode(lencode, err);
                    if (err)
                        return false;
                    if (sym < 16)
                        lengths[index++] = uint8_t(sym);
                    else
                    {
                        int len = 0, rep;
                        if (sym == 16)
                        {
                            if (index == 0)
                                return false;
                            len = lengths[index - 1];
                            rep = 3 + bits(2, err);
                        }
                        else if (sym == 17)
                            rep = 3 + bits(3, err);
                        else
                            rep = 11 + bits(7, err);
                        if (err || index + rep > nlen + ndist)
                            return false;
                        while (rep--)
                            lengths[index++] = uint8_t(len);
                    }
                }
                if (lengths[256] == 0)
                    return false;
                int e = construct(lencode, lengths, nlen);
                if (e < 0 || (e > 0 && nlen - lencode.count[0] != 1))
                    return false;
                e = construct(distcode, lengths + nlen, ndist);
                if (e < 0 || (e > 0 && ndist - distcode.count[0] != 1))
                    return false;
                return codes(lencode, distcode);
            }

            bool run()
            {
                bool err = false;
                int last;
                do
                {
                    last = bits(1, err);
                    const int type = bits(2, err);
                    if (err)
                        return false;
                    const bool ok = type == 0 ? stored() : type == 1 ? fixed() : type == 2 ? dynamic() : false;
                    if (!ok)
                        return false;
                } while (!last);
                return outPos == outLen; // the zip says how long the result is: exactly that
            }
        };

        uint16_t rd16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
        uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

        // A relative path made only of safe parts; "a/b/c.txt" with '/' separators. False for anything that could leave
        // the folder or name a Windows device or stream.
        bool safeRelative(std::string &name)
        {
            std::replace(name.begin(), name.end(), '\\', '/');
            if (name.empty() || name[0] == '/' || name.find(':') != std::string::npos || name.find('\0') != std::string::npos)
                return false;
            size_t start = 0;
            while (start <= name.size())
            {
                size_t end = name.find('/', start);
                if (end == std::string::npos)
                    end = name.size();
                const std::string part = name.substr(start, end - start);
                const bool lastPart = end == name.size();
                if (part == ".." || part == "." || (part.empty() && !lastPart))
                    return false;
                if (!part.empty())
                {
                    if (part.back() == '.' || part.back() == ' ')
                        return false;
                    std::string stem = part.substr(0, part.find('.'));
                    for (char &c : stem)
                        c = char(std::toupper(static_cast<unsigned char>(c)));
                    static const char *reserved[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
                                                     "COM8", "COM9", "CONIN$", "CONOUT$", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
                    for (const char *r : reserved)
                        if (stem == r)
                            return false;
                    for (unsigned char c : part)
                        if (c < 32 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*')
                            return false;
                }
                start = end + 1;
            }
            return true;
        }
    }

    std::string fileSha256(const fs::path &file)
    {
        std::ifstream f(file, std::ios::binary);
        if (!f)
            return {};
        Sha256 h;
        std::vector<char> buf(1 << 20);
        while (f.read(buf.data(), std::streamsize(buf.size())) || f.gcount() > 0)
            h.add(buf.data(), size_t(f.gcount()));
        return h.hex();
    }

    bool httpGet(const std::string &url, std::string &body, std::string &error, const FetchOptions &opt, size_t maxBytes)
    {
        body.clear();
        return fetch(
            url, opt,
            [&](const uint8_t *p, size_t n)
            {
                if (body.size() + n > maxBytes)
                    return false;
                body.append(reinterpret_cast<const char *>(p), n);
                return true;
            },
            error);
    }

    bool httpDownload(const std::string &url, const fs::path &dest, const std::string &sha256, std::string &error, const FetchOptions &opt)
    {
        if (sha256.size() != 64 && !opt.allowTestUrls)
            return error = "internal error: a SHA-256 pin is required for this download", false;
        std::error_code ec;
        fs::create_directories(dest.parent_path(), ec);
        fs::path part = dest;
        part += L".part";
        fs::remove(part, ec); // never reuse an older file of that name
        if (fs::exists(part, ec))
            return error = "an old partial download cannot be removed: " + pathU8(part), false;
        Sha256 hash;
        bool wrote = true;
        bool ok;
        {
            std::ofstream out(part, std::ios::binary | std::ios::trunc);
            if (!out)
                return error = "cannot write " + pathU8(dest), false;
            ok = fetch(
                url, opt,
                [&](const uint8_t *p, size_t n)
                {
                    hash.add(p, n);
                    out.write(reinterpret_cast<const char *>(p), std::streamsize(n));
                    return wrote = bool(out);
                },
                error);
            out.close();
            if (ok && (!wrote || !out))
                ok = false, error = "the download could not be written to disk (is it full?)";
        }
        if (!ok)
        {
            fs::remove(part, ec);
            return false;
        }
        const std::string got = hash.hex();
        if (!sha256.empty() && got != sha256)
        {
            fs::remove(part, ec);
            return error = "the download does not match its SHA-256 checksum (got " + got.substr(0, 12) + "..., wanted " +
                           sha256.substr(0, 12) + "...): not used",
                   false;
        }
        fs::remove(dest, ec);
        fs::rename(part, dest, ec);
        if (ec)
        {
            fs::remove(part, ec);
            return error = "could not move the download into place", false;
        }
        return true;
    }

    namespace
    {
        bool isReparsePoint(const fs::path &p)
        {
            const DWORD a = GetFileAttributesW(p.c_str());
            return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        }

        // Makes `dir` (below `root`) one folder at a time; every existing folder is checked before anything is made inside
        // it, so a junction or symbolic link is never followed.
        bool makeDirsBelow(const fs::path &root, const fs::path &dir)
        {
            std::error_code ec;
            const fs::path rel = dir.lexically_relative(root);
            if (rel.empty() || *rel.begin() == fs::path(".."))
                return false;
            fs::path cur = root;
            if (isReparsePoint(cur))
                return false;
            for (const fs::path &part : rel)
            {
                if (part == fs::path("."))
                    continue;
                cur /= part;
                if (fs::exists(cur, ec))
                {
                    if (isReparsePoint(cur) || !fs::is_directory(cur, ec))
                        return false;
                }
                else if (!fs::create_directory(cur, ec) || ec)
                    return false;
            }
            return true;
        }

        bool unzipImpl(const fs::path &zip, const fs::path &destDir, std::string &error, uint64_t maxTotalBytes,
                       const std::atomic<bool> *stop, unsigned timeoutMs)
        {
            const ULONGLONG started = GetTickCount64();
            constexpr uint64_t kMaxEntry = 1ull << 30; // one file; models and DLLs are far smaller
            std::ifstream f(zip, std::ios::binary);
            if (!f)
                return error = "cannot open the zip file", false;
            f.seekg(0, std::ios::end);
            const uint64_t size = uint64_t(f.tellg());
            if (size < 22 || size > (3ull << 30))
                return error = "not a usable zip file", false;
            // End of central directory: in the last 64 KB + 22 bytes.
            const size_t tail = size_t((std::min<uint64_t>)(size, 22 + 65535));
            std::vector<uint8_t> t(tail);
            f.seekg(std::streamoff(size - tail));
            if (!f.read(reinterpret_cast<char *>(t.data()), std::streamsize(tail)))
                return error = "cannot read the zip file", false;
            size_t eocd = std::string::npos;
            for (size_t i = tail - 22 + 1; i-- > 0;)
                // the end record's comment must run exactly to the end of the file (a signature inside a comment is not it)
                if (rd32(&t[i]) == 0x06054b50 && i + 22 + rd16(&t[i + 20]) == tail)
                {
                    eocd = i;
                    break;
                }
            if (eocd == std::string::npos)
                return error = "not a zip file (no end record)", false;
            const unsigned entries = rd16(&t[eocd + 10]);
            const uint32_t cdSize = rd32(&t[eocd + 12]), cdOff = rd32(&t[eocd + 16]);
            if (entries == 0xFFFF || cdSize == 0xFFFFFFFFu || cdOff == 0xFFFFFFFFu)
                return error = "zip64 archives are not supported", false;
            if (uint64_t(cdOff) + cdSize > size || cdSize > (32u << 20))
                return error = "damaged zip file (directory out of range)", false;
            std::vector<uint8_t> cd(cdSize);
            f.seekg(cdOff);
            if (!f.read(reinterpret_cast<char *>(cd.data()), std::streamsize(cdSize)))
                return error = "cannot read the zip directory", false;
            // The target is a new, empty folder of ours: nothing in it can be a link or an older file to overwrite.
            std::error_code ec;
            if (fs::exists(destDir, ec))
            {
                if (!fs::is_directory(destDir, ec) || !fs::is_empty(destDir, ec))
                    return error = "the unpack folder must be new and empty", false;
            }
            else if (!fs::create_directories(destDir, ec) || ec)
                return error = "cannot create the unpack folder", false;
            if (isReparsePoint(destDir))
                return error = "the unpack folder is a link", false;
            uint64_t total = 0;
            size_t pos = 0;
            for (unsigned i = 0; i < entries; ++i)
            {
                if ((stop && stop->load()) || (timeoutMs && GetTickCount64() - started > timeoutMs))
                    return error = "stopped or out of time while unpacking", false;
                if (pos + 46 > cd.size() || rd32(&cd[pos]) != 0x02014b50)
                    return error = "damaged zip directory", false;
                const uint8_t *e = &cd[pos];
                const unsigned madeBy = rd16(e + 4), flags = rd16(e + 8), method = rd16(e + 10);
                const uint32_t crc = rd32(e + 16), csize = rd32(e + 20), usize = rd32(e + 24);
                const unsigned nlen = rd16(e + 28), xlen = rd16(e + 30), clen = rd16(e + 32);
                const uint32_t attr = rd32(e + 38), lho = rd32(e + 42);
                if (pos + 46 + nlen + xlen + clen > cd.size())
                    return error = "damaged zip directory", false;
                std::string name(reinterpret_cast<const char *>(e + 46), nlen);
                pos += 46 + nlen + xlen + clen;
                if (csize == 0xFFFFFFFFu || usize == 0xFFFFFFFFu || lho == 0xFFFFFFFFu)
                    return error = "zip64 entries are not supported: " + name, false;
                if ((flags & 1) != 0)
                    return error = "encrypted zip entries are not supported: " + name, false;
                if ((madeBy >> 8) == 3 && ((attr >> 16) & 0xF000) == 0xA000)
                    return error = "the zip holds a link, which is never followed: " + name, false;
                const bool isDir = !name.empty() && (name.back() == '/' || name.back() == '\\');
                if (!safeRelative(name))
                    return error = "the zip holds an unsafe path: " + name, false;
                const fs::path target = destDir / fs::u8path(name);
                if (isDir)
                {
                    if (!makeDirsBelow(destDir, target))
                        return error = "cannot create folder (or it is a link): " + name, false;
                    continue;
                }
                if (method != 0 && method != 8)
                    return error = "unsupported zip compression (method " + std::to_string(method) + "): " + name, false;
                if (usize > kMaxEntry || csize > kMaxEntry + (1u << 20) || (method == 0 && csize != usize) || uint64_t(usize) > uint64_t(csize) * 1040 + 1024)
                    return error = "damaged or oversized zip entry (sizes): " + name, false;
                total += usize;
                if (total > maxTotalBytes)
                    return error = "the zip unpacks to more than the allowed size", false;
                uint8_t lh[30];
                f.seekg(lho);
                if (!f.read(reinterpret_cast<char *>(lh), sizeof lh) || rd32(lh) != 0x04034b50)
                    return error = "damaged zip entry: " + name, false;
                const uint64_t dataAt = uint64_t(lho) + 30 + rd16(lh + 26) + rd16(lh + 28);
                if (dataAt + csize > size)
                    return error = "damaged zip entry (out of range): " + name, false;
                std::vector<uint8_t> comp(csize), data(usize);
                f.seekg(std::streamoff(dataAt));
                if (csize && !f.read(reinterpret_cast<char *>(comp.data()), std::streamsize(csize)))
                    return error = "cannot read zip entry: " + name, false;
                if (method == 0)
                    data = std::move(comp);
                else
                {
                    Inflater inf{comp.data(), comp.size(), 0, data.data(), data.size()};
                    if (!inf.run())
                        return error = "damaged zip entry (cannot unpack): " + name, false;
                }
                if (crc32(data.data(), data.size()) != crc)
                    return error = "damaged zip entry (checksum): " + name, false;
                if (!makeDirsBelow(destDir, target.parent_path()))
                    return error = "cannot create folder (or it is a link) for: " + name, false;
                if (fs::exists(target, ec))
                    return error = "the zip lists a file twice: " + name, false;
                std::ofstream out(target, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
                out.close();
                if (!out)
                    return error = "cannot write " + name + " (is the disk full?)", false;
            }
            if ((stop && stop->load()) || (timeoutMs && GetTickCount64() - started > timeoutMs)) // the last entry counts too
                return error = "stopped or out of time while unpacking", false;
            return true;
        }
    }

    bool unzipTo(const fs::path &zip, const fs::path &destDir, std::string &error, uint64_t maxTotalBytes,
                 const std::atomic<bool> *stop, unsigned timeoutMs)
    {
        try
        {
            return unzipImpl(zip, destDir, error, maxTotalBytes, stop, timeoutMs);
        }
        catch (const std::bad_alloc &)
        {
            return error = "not enough memory to unpack", false;
        }
        catch (const std::exception &e)
        {
            return error = std::string("unpacking failed: ") + e.what(), false;
        }
    }
}
