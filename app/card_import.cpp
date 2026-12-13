// See card_import.h. Format references: Ross Ridge's mymc (public domain) and PCSX2's PS2-MemoryCardFileSystem
// notes; the layout below was written from those descriptions, no code taken.
#include "card_import.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        constexpr char kMagic[] = "Sony PS2 Memory Card Format ";   // 28 bytes
        constexpr uint16_t kModeFile = 0x0010, kModeDir = 0x0020, kModeExists = 0x8000;
        constexpr uint32_t kEntrySize = 512, kPsuBlock = 1024;
        constexpr uint32_t kChainEnd = 0xFFFFFFFFu;
        constexpr size_t kMaxInput = 64u << 20;             // an 8 MB card is the normal size
        constexpr uint32_t kMaxDirsOnCard = 512, kMaxFilesPerDir = 256;
        constexpr uint64_t kMaxFileBytes = 8u << 20;
        const char kGamePrefix[] = "BASLUS-20275";
        const char kStageMarker[] = ".k2-import-staging";   // only a staging folder holding this is ever cleared away
        const char kOldMarker[] = ".k2-import-old";         // likewise for the folder that holds a replaced save
        const char kMarkerText[] = "kessen2 import folder; safe to delete when empty of saves";

        uint32_t rd32(const std::string &b, size_t o) { uint32_t v; std::memcpy(&v, b.data() + o, 4); return v; }   // little-endian host
        uint16_t rd16(const std::string &b, size_t o) { uint16_t v; std::memcpy(&v, b.data() + o, 2); return v; }

        // Days since 1970-01-01 of a civil date (Howard Hinnant's algorithm).
        int64_t daysFromCivil(int64_t y, unsigned m, unsigned d)
        {
            y -= m <= 2;
            const int64_t era = (y >= 0 ? y : y - 399) / 400;
            const unsigned yoe = unsigned(y - era * 400);
            const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
            const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
            return era * 146097 + int64_t(doe) - 719468;
        }

        // A card time: pad, second, minute, hour, day, month, year (16 bit). 0 when it is not a plausible date.
        int64_t cardTime(const std::string &b, size_t o)
        {
            const unsigned sec = uint8_t(b[o + 1]), min = uint8_t(b[o + 2]), hour = uint8_t(b[o + 3]), day = uint8_t(b[o + 4]),
                           month = uint8_t(b[o + 5]);
            const unsigned year = rd16(b, o + 6);
            if (year < 1990 || year > 2100 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || min > 59 || sec > 59)
                return 0;
            return daysFromCivil(year, month, day) * 86400 + hour * 3600 + min * 60 + sec;
        }

        std::string entryName(const std::string &b, size_t o)   // 32 bytes at +64, NUL-terminated
        {
            size_t n = 0;
            while (n < 32 && b[o + 64 + n])
                ++n;
            return std::string(b, o + 64, n);
        }

        bool isGameDirName(const std::string &n) { return n.rfind(kGamePrefix, 0) == 0; }

        // ---- the raw card image ----
        struct Card
        {
            const std::string &b;
            uint32_t pageLen = 512, ppc = 2, clusters = 0, allocOff = 0, allocEnd = 0, rootDir = 0;
            size_t stride = 512, clusterSize = 1024;
            std::vector<uint32_t> ifc;
            std::vector<bool> used;                         // alloc clusters claimed by a chain (cross-link check)
            explicit Card(const std::string &bytes) : b(bytes) {}

            bool cluster(uint32_t abs, std::string &out, std::string &err) const
            {
                if (abs >= clusters) { err = "a cluster number is outside the card"; return false; }
                out.clear();
                out.reserve(clusterSize);
                for (uint32_t i = 0; i < ppc; ++i)
                    out.append(b, (size_t(abs) * ppc + i) * stride, pageLen);
                return true;
            }
            bool fat(uint32_t rel, uint32_t &entry, std::string &err) const
            {
                const uint32_t per = uint32_t(clusterSize / 4);
                const uint32_t k = rel / per, ifcIdx = k / per;
                if (ifcIdx >= ifc.size() || ifc[ifcIdx] == kChainEnd || ifc[ifcIdx] == 0) { err = "the FAT is incomplete"; return false; }
                std::string ind, fc;
                if (!cluster(ifc[ifcIdx], ind, err))
                    return false;
                const uint32_t fatAbs = rd32(ind, (k % per) * 4);
                if (fatAbs == 0 || fatAbs == kChainEnd) { err = "the FAT is incomplete"; return false; }
                if (!cluster(fatAbs, fc, err))
                    return false;
                entry = rd32(fc, (rel % per) * 4);
                return true;
            }
            // The first `need` clusters of the chain that starts at `rel` (alloc-relative), claiming them.
            bool chain(uint32_t rel, size_t need, std::vector<uint32_t> &out, std::string &err)
            {
                out.clear();
                while (out.size() < need)
                {
                    if (rel >= allocEnd) { err = "a chain leaves the allocatable area"; return false; }
                    if (used[rel]) { err = "a chain loops or is shared with another file"; return false; }
                    used[rel] = true;
                    out.push_back(rel);
                    uint32_t e;
                    if (!fat(rel, e, err))
                        return false;
                    if (out.size() == need)
                    {
                        if (e != kChainEnd) { err = "a chain does not end where its file or directory does"; return false; }
                        break;
                    }
                    if (e == kChainEnd) { err = "a chain ends early"; return false; }
                    if (!(e & 0x80000000u)) { err = "a chain runs into a free cluster"; return false; }
                    rel = e & 0x7FFFFFFFu;
                }
                return true;
            }
            bool read(uint32_t rel, uint64_t length, std::string &out, std::string &err)
            {
                out.clear();
                if (length == 0)
                    return true;
                const size_t need = size_t((length + clusterSize - 1) / clusterSize);
                std::vector<uint32_t> ch;
                if (!chain(rel, need, ch, err))
                    return false;
                std::string c;
                for (uint32_t r : ch)
                {
                    if (!cluster(allocOff + r, c, err))
                        return false;
                    out += c;
                }
                out.resize(size_t(length));
                return true;
            }
        };

        struct RawEntry { uint16_t mode; uint32_t length, cluster; int64_t mtime; std::string name; };

        // The entries of a directory whose first cluster is `rel`. The count is the length its parent's entry gives; the root
        // has no parent entry (pass 0) and its "." entry carries the count. (mymc-made subdirectories hold 0 in their own ".".)
        bool readDir(Card &c, uint32_t rel, uint32_t count, bool isRoot, std::vector<RawEntry> &out, std::string &err)
        {
            out.clear();
            std::string first;
            if (rel >= c.allocEnd) { err = "a directory starts outside the allocatable area"; return false; }
            if (!c.cluster(c.allocOff + rel, first, err))
                return false;
            const uint16_t mode0 = rd16(first, 0);
            if (isRoot)
                count = rd32(first, 4);
            if (!(mode0 & kModeDir) || !(mode0 & kModeExists)) { err = "a directory has no \".\" entry"; return false; }
            if (count < 2 || count > 4096) { err = "a directory entry count is not plausible"; return false; }
            std::string data;
            if (!c.read(rel, uint64_t(count) * kEntrySize, data, err))
                return false;
            for (uint32_t i = 0; i < 2; ++i)    // "." and ".." come first, both directories that exist
                if (!(rd16(data, size_t(i) * kEntrySize) & kModeDir) || !(rd16(data, size_t(i) * kEntrySize) & kModeExists) ||
                    entryName(data, size_t(i) * kEntrySize) != (i == 0 ? "." : ".."))
                { err = "a directory lacks its \".\" and \"..\" entries"; return false; }
            for (uint32_t i = 0; i < count; ++i)
            {
                const size_t o = size_t(i) * kEntrySize;
                RawEntry e;
                e.mode = rd16(data, o);
                e.length = rd32(data, o + 4);
                e.cluster = rd32(data, o + 16);
                e.mtime = cardTime(data, o + 24);
                e.name = entryName(data, o);
                out.push_back(std::move(e));
            }
            return true;
        }
    }

    bool safeHostName(const std::string &name)
    {
        if (name.empty() || name.size() > 31 || name == "." || name == ".." || name.back() == '.' || name.back() == ' ')
            return false;
        for (unsigned char ch : name)
            if (ch < 0x20 || ch >= 0x7F || std::strchr("<>:\"/\\|?*", ch))
                return false;
        std::string stem = name.substr(0, name.find('.'));
        while (!stem.empty() && stem.back() == ' ')
            stem.pop_back();
        for (char &ch : stem)
            ch = char(std::toupper((unsigned char)ch));
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" || stem == "CONOUT$")
            return false;
        if (stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) && stem[3] >= '0' && stem[3] <= '9')
            return false;
        return true;
    }

    bool parseCardImage(const std::string &bytes, std::vector<SaveDir> &dirs, std::string &error)
    {
        dirs.clear();
        if (bytes.size() < 512 || std::memcmp(bytes.data(), kMagic, 28) != 0) { error = "not a PS2 memory card image"; return false; }
        Card c(bytes);
        c.pageLen = rd16(bytes, 0x28);
        c.ppc = rd16(bytes, 0x2A);
        c.clusters = rd32(bytes, 0x30);
        c.allocOff = rd32(bytes, 0x34);
        c.allocEnd = rd32(bytes, 0x38);
        c.rootDir = rd32(bytes, 0x3C);
        if (c.pageLen != 512 || c.ppc != 2) { error = "this card's page layout is not supported (only 512-byte pages, 2 per cluster)"; return false; }
        c.clusterSize = size_t(c.pageLen) * c.ppc;
        if (c.clusters < 64 || c.clusters > 262144 || c.allocOff >= c.clusters || c.allocEnd == 0 || c.allocOff + uint64_t(c.allocEnd) > c.clusters ||
            c.rootDir >= c.allocEnd)
        {
            error = "the card's geometry is not plausible";
            return false;
        }
        const uint64_t pages = uint64_t(c.clusters) * c.ppc;
        if (bytes.size() == pages * 512)
            c.stride = 512;
        else if (bytes.size() == pages * 528)
            c.stride = 528;    // 16 spare (ECC) bytes after each page: skipped
        else { error = "the file size does not match the card's geometry (truncated or an unsupported dump)"; return false; }
        for (int i = 0; i < 32; ++i)
            c.ifc.push_back(rd32(bytes, 0x50 + size_t(i) * 4));
        c.used.assign(c.allocEnd, false);

        std::string err;
        std::vector<RawEntry> root;
        if (!readDir(c, c.rootDir, 0, true, root, err)) { error = "root directory: " + err; return false; }
        uint32_t seen = 0;
        for (const RawEntry &e : root)
        {
            if (!(e.mode & kModeExists) || !(e.mode & kModeDir) || e.name == "." || e.name == "..")
                continue;
            if (++seen > kMaxDirsOnCard) { error = "too many save directories on the card"; return false; }
            SaveDir d;
            d.name = e.name;
            d.mtime = e.mtime;
            if (isGameDirName(e.name))          // only this game's saves are read; other games' are listed by name
            {
                std::vector<RawEntry> ents;
                std::string derr;
                if (!readDir(c, e.cluster, e.length, false, ents, derr)) { error = "save directory " + e.name + ": " + derr; return false; }
                uint32_t files = 0;
                for (const RawEntry &f : ents)
                {
                    if (!(f.mode & kModeExists) || f.name == "." || f.name == "..")
                        continue;
                    if (!(f.mode & kModeFile)) { error = "save directory " + e.name + " holds a sub-directory (" + f.name + "), which this importer does not read"; return false; }
                    if (++files > kMaxFilesPerDir || f.length > kMaxFileBytes) { error = "save directory " + e.name + " is too large"; return false; }
                    SaveFile sf;
                    sf.name = f.name;
                    sf.mtime = f.mtime;
                    if (!c.read(f.cluster, f.length, sf.data, derr)) { error = "save file " + e.name + "/" + f.name + ": " + derr; return false; }
                    d.files.push_back(std::move(sf));
                }
            }
            dirs.push_back(std::move(d));
        }
        return true;
    }

    bool parsePsu(const std::string &bytes, std::vector<SaveDir> &dirs, std::string &error)
    {
        dirs.clear();
        if (bytes.size() < kEntrySize * 3) { error = "the PSU is too short"; return false; }
        const uint16_t mode0 = rd16(bytes, 0);
        const uint32_t count = rd32(bytes, 4);
        if (!(mode0 & kModeDir) || (mode0 & kModeFile) || count < 2 || count > kMaxFilesPerDir + 2u) { error = "not a PSU save"; return false; }
        SaveDir d;
        d.name = entryName(bytes, 0);
        d.mtime = cardTime(bytes, 24);
        size_t pos = kEntrySize;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (pos + kEntrySize > bytes.size()) { error = "the PSU ends inside its entry list"; return false; }
            const uint16_t mode = rd16(bytes, pos);
            const uint32_t len = rd32(bytes, pos + 4);
            const std::string name = entryName(bytes, pos);
            const int64_t mt = cardTime(bytes, pos + 24);
            pos += kEntrySize;
            if (i < 2)      // the first two entries are "." and ".." (mymc, uLaunchELF), directories
            {
                if (name != (i == 0 ? "." : "..") || !(mode & kModeDir)) { error = "the PSU lacks its \".\" and \"..\" entries"; return false; }
                continue;
            }
            if (!(mode & kModeFile)) { error = "the PSU holds a sub-directory (" + name + "), which this importer does not read"; return false; }
            if (len > kMaxFileBytes || pos + len > bytes.size()) { error = "the PSU is truncated or a file length is wrong (" + name + ")"; return false; }
            SaveFile f;
            f.name = name;
            f.mtime = mt;
            f.data.assign(bytes, pos, len);
            d.files.push_back(std::move(f));
            pos += len;
            pos += (kPsuBlock - len % kPsuBlock) % kPsuBlock;   // a missing pad after the last file is tolerated
        }
        dirs.push_back(std::move(d));
        return true;
    }

    std::vector<size_t> selectGameSaves(const std::vector<SaveDir> &dirs)
    {
        std::vector<size_t> out;
        for (size_t i = 0; i < dirs.size(); ++i)
        {
            if (!isGameDirName(dirs[i].name))
                continue;
            for (const SaveFile &f : dirs[i].files)
                if (f.name == dirs[i].name)
                {
                    out.push_back(i);
                    break;
                }
        }
        return out;
    }

    namespace
    {
        bool isReparse(const fs::path &p)
        {
#ifdef _WIN32
            const DWORD a = GetFileAttributesW(p.c_str());
            return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
            std::error_code ec;
            return fs::is_symlink(p, ec);
#endif
        }

        // Creates a new file; fails when anything of that name exists, so two names that the file system maps to one
        // file (case, 8.3 short names) are caught instead of one silently overwriting the other.
        bool writeNew(const fs::path &p, const std::string &data)
        {
#ifdef _WIN32
            HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return false;
            size_t done = 0;
            bool ok = true;
            while (ok && done < data.size())
            {
                DWORD n = 0;
                ok = WriteFile(h, data.data() + done, DWORD(std::min<size_t>(data.size() - done, 1u << 20)), &n, nullptr) && n > 0;
                done += n;
            }
            ok = ok && FlushFileBuffers(h);
            return CloseHandle(h) && ok;
#else
            std::error_code ec;
            if (fs::exists(fs::symlink_status(p, ec)))
                return false;
            std::ofstream o(p, std::ios::binary);
            o.write(data.data(), std::streamsize(data.size()));
            o.flush();
            return bool(o);
#endif
        }

        // This importer is part of the Windows exe (Wine and Proton run that code path); the non-Windows branches below
        // only keep the file compiling elsewhere and are not hardened.
        void setMtime(const fs::path &p, int64_t t)
        {
            if (t <= 0)
                return;
            std::error_code ec;
            fs::last_write_time(p, std::chrono::clock_cast<fs::file_time_type::clock>(std::chrono::sys_seconds(std::chrono::seconds(t))), ec);
        }

        bool readAll(const fs::path &p, std::string &out)
        {
            std::ifstream in(p, std::ios::binary);
            if (!in)
                return false;
            in.seekg(0, std::ios::end);
            const auto n = in.tellg();
            if (n < 0 || size_t(n) > kMaxInput)
                return false;
            in.seekg(0);
            out.resize(size_t(n));
            in.read(out.data(), std::streamsize(n));
            return bool(in);
        }

        // Relative path -> size (directories: -1), every error propagated.
        bool listTree(const fs::path &dir, std::map<std::string, int64_t> &out, std::string &err)
        {
            std::error_code ec;
            for (fs::recursive_directory_iterator it(dir, ec), end; it != end; it.increment(ec))
            {
                if (ec) { err = "could not read " + dir.string() + ": " + ec.message(); return false; }
                const std::string rel = it->path().lexically_relative(dir).generic_string();   // no symlink resolution
                const fs::file_status st = it->symlink_status(ec);
                if (ec) { err = "could not read " + dir.string() + ": " + ec.message(); return false; }
                if (st.type() == fs::file_type::directory && !isReparse(it->path()))
                    out[rel] = -1;
                else if (st.type() == fs::file_type::regular && !isReparse(it->path()))
                    out[rel] = int64_t(it->file_size(ec));
                else { err = "unexpected object in " + dir.string() + ": " + rel; return false; }
                if (ec) { err = "could not read " + dir.string() + ": " + ec.message(); return false; }
            }
            if (ec) { err = "could not read " + dir.string() + ": " + ec.message(); return false; }
            return true;
        }

        // Equal contents, read in blocks (no size cap: the card folder may hold other, larger files).
        bool sameFile(const fs::path &a, const fs::path &b)
        {
            std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
            if (!x || !y)
                return false;
            std::vector<char> bx(1 << 16), by(1 << 16);
            for (;;)
            {
                x.read(bx.data(), std::streamsize(bx.size()));
                y.read(by.data(), std::streamsize(by.size()));
                if (x.gcount() != y.gcount() || std::memcmp(bx.data(), by.data(), size_t(x.gcount())) != 0)
                    return false;
                if (x.gcount() == 0)
                    return !x.bad() && !y.bad();
            }
        }

        // The folder holds a regular, non-link file of that name written by this importer.
        bool hasMarker(const fs::path &dir, const char *name)
        {
            std::error_code ec;
            const fs::path m = dir / name;
            std::string content;
            return fs::is_regular_file(fs::symlink_status(m, ec)) && !isReparse(m) && readAll(m, content) && content == kMarkerText;
        }

        std::string stampNow()
        {
            const std::time_t t = std::time(nullptr);
            std::tm tm{};
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            char stamp[32];
            std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
            return stamp;
        }

        // A fresh folder under `root` named base-<stamp>[-n].
        fs::path freshDir(const fs::path &root, const std::string &base)
        {
            std::error_code ec;
            fs::create_directories(root, ec);
            for (int i = 1; i < 100; ++i)
            {
                const fs::path d = root / (base + "-" + stampNow() + (i > 1 ? "-" + std::to_string(i) : ""));
                if (fs::create_directory(d, ec))
                    return d;
            }
            return {};
        }

        // Copies `mc` into a new folder under backupRoot and compares the two trees (paths, sizes, bytes) before the
        // copy gets its final name. Named "import-<leaf>-<stamp>" so the start-up backup's pruning never touches it.
        bool backup(const fs::path &mc, const fs::path &backupRoot, std::string &where, std::string &err)
        {
            std::error_code ec;
            if (backupRoot.empty()) { err = "no backup folder was given"; return false; }
            const fs::path part = freshDir(backupRoot, "import-" + mc.filename().string() + ".partial");
            if (part.empty()) { err = "could not create the backup folder"; return false; }
            auto gone = [&]() { fs::remove_all(part, ec); };
            std::map<std::string, int64_t> a, b;
            std::string lerr;
            if (!listTree(mc, a, lerr)) { gone(); err = "the memory card folder holds something unexpected (" + lerr + "); nothing was changed"; return false; }
            fs::copy(mc, part, fs::copy_options::recursive, ec);
            if (ec) { gone(); err = "the backup of the memory card failed (" + ec.message() + "); nothing was changed"; return false; }
            if (!listTree(part, b, lerr) || a != b) { gone(); err = "the backup of the memory card could not be verified; nothing was changed"; return false; }
            for (const auto &e : a)
            {
                if (e.second < 0)
                    continue;
                if (!sameFile(mc / e.first, part / e.first)) { gone(); err = "the backup of the memory card could not be verified; nothing was changed"; return false; }
            }
            std::string finalName = part.filename().string();
            finalName.erase(finalName.find(".partial"), 8);
            for (int i = 1; i < 100; ++i)      // never onto an existing folder (a second backup in the same second)
            {
                const fs::path dest = part.parent_path() / (finalName + (i > 1 ? "-" + std::to_string(i) : ""));
                if (fs::exists(fs::symlink_status(dest, ec)))
                    continue;
                fs::rename(part, dest, ec);
                if (!ec)
                {
                    where = dest.string();
                    return true;
                }
            }
            gone();
            err = "could not finish the backup of the memory card; nothing was changed";
            return false;
        }
    }

    bool importCard(const fs::path &source, const fs::path &mcRoot, const ImportOptions &opt, std::string &message, std::string &error)
    {
        std::error_code ec;
        std::string bytes;
        if (!fs::is_regular_file(source, ec)) { error = "the file was not found: " + source.string(); return false; }
        if (!readAll(source, bytes)) { error = "the file could not be read, or is larger than " + std::to_string(kMaxInput >> 20) + " MB"; return false; }

        std::vector<SaveDir> dirs;
        std::string perr;
        const bool image = bytes.size() >= 28 && std::memcmp(bytes.data(), kMagic, 28) == 0;
        if (!(image ? parseCardImage(bytes, dirs, perr) : parsePsu(bytes, dirs, perr)))
        {
            error = image ? perr : perr + " (a card image, or a PSU export; convert .max, .cbs and .xps files to PSU first)";
            return false;
        }
        std::vector<size_t> named;      // by name alone: a second BASLUS-20275* directory counts even without its payload
        for (size_t i = 0; i < dirs.size(); ++i)
            if (isGameDirName(dirs[i].name))
                named.push_back(i);
        const std::vector<size_t> sel = selectGameSaves(dirs);
        if (named.size() > 1)
        {
            error = "this file holds more than one Kessen II save directory (";
            for (size_t i : named)
                error += " " + dirs[i].name;
            error += " ); import them one at a time from separate PSU exports";
            return false;
        }
        if (sel.empty() && !named.empty()) { error = "the save directory " + dirs[named[0]].name + " has no save file of that name inside; it is not a complete save"; return false; }
        if (sel.empty())
        {
            error = "no Kessen II save (US release, BASLUS-20275) was found in this file";
            if (!dirs.empty())
            {
                error += "; it holds:";
                for (const SaveDir &d : dirs)
                    error += " " + d.name;
            }
            return false;
        }
        const SaveDir &save = dirs[sel[0]];
        // Every name that will touch the disk is checked first: nothing is written when one is unsafe.
        {
            std::set<std::string> lower;
            if (!safeHostName(save.name)) { error = "unsafe save directory name"; return false; }
            for (const SaveFile &f : save.files)
            {
                std::string l = f.name;
                for (char &ch : l)
                    ch = char(std::tolower((unsigned char)ch));
                if (!safeHostName(f.name) || !lower.insert(l).second) { error = "unsafe or duplicate file name in " + save.name; return false; }
            }
        }

        fs::create_directories(mcRoot, ec);
        if (!fs::is_directory(mcRoot, ec) || isReparse(mcRoot)) { error = "the memory card folder is missing or is a link: " + mcRoot.string(); return false; }
        const fs::path parent = mcRoot.parent_path();
        const std::string leaf = mcRoot.filename().string();
        const fs::path stage = parent / (leaf + ".import-tmp"), old = parent / (leaf + ".import-old");
        const fs::path dest = mcRoot / save.name;

#ifdef _WIN32
        // One import at a time; the lock goes away when the handle closes (also after a crash).
        struct Lock
        {
            HANDLE h = INVALID_HANDLE_VALUE;
            ~Lock() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
        } lock;
        const fs::path lockPath = parent / (leaf + ".import-lock");
        if (isReparse(lockPath)) { error = "the import lock is a link"; return false; }
        // CREATE_NEW: only a lock this import created is ever deleted on close (a crash closes the handle, which deletes it).
        lock.h = CreateFileW(lockPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (lock.h == INVALID_HANDLE_VALUE)
        {
            error = GetLastError() == ERROR_SHARING_VIOLATION ? "another import is running" : "could not take the import lock " + lockPath.string() + " (a file of that name is in the way)";
            return false;
        }
#endif
        // A crash left the previous save in ".import-old". Put it back when the card lacks it; when the card has a save
        // again (the new one went in), keep the old one in the backups folder. Nothing is deleted that could not be kept.
        if (fs::exists(fs::symlink_status(old, ec)))
        {
            if (isReparse(old) || !fs::is_directory(old, ec) || !hasMarker(old, kOldMarker)) { error = "an earlier import left an unexpected object at " + old.string() + "; move it away and try again"; return false; }
            std::vector<fs::path> leftovers;
            for (fs::directory_iterator it(old, ec), end; !ec && it != end; it.increment(ec))
                if (it->path().filename() != kOldMarker)
                    leftovers.push_back(it->path());
            if (ec) { error = "could not read " + old.string() + " (" + ec.message() + "); an earlier import left a saved game there"; return false; }
            for (const fs::path &leftover : leftovers)
            {
                const fs::path target = mcRoot / leftover.filename();
                if (!fs::exists(fs::symlink_status(target, ec)))
                {
                    fs::rename(leftover, target, ec);
                    if (ec) { error = "an earlier import was interrupted and the saved game could not be put back (" + ec.message() + "); it is kept in " + old.string(); return false; }
                }
                else
                {
                    const fs::path keep = freshDir(opt.backupRoot, "import-recovered");
                    if (keep.empty()) { error = "an earlier import left a saved game in " + old.string() + " and no backup folder could be made; move it away and try again"; return false; }
                    fs::rename(leftover, keep / leftover.filename(), ec);
                    if (ec) { error = "an earlier import left a saved game in " + old.string() + " that could not be moved to " + keep.string(); return false; }
                }
            }
            fs::remove(old / kOldMarker, ec);
            fs::remove(old, ec);        // only succeeds when empty
            if (fs::exists(fs::symlink_status(old, ec))) { error = "could not clear " + old.string(); return false; }
        }
        if (fs::exists(fs::symlink_status(stage, ec)))
        {
            if (isReparse(stage)) { error = "an earlier import left a link at " + stage.string() + "; move it away and try again"; return false; }
            if (!hasMarker(stage, kStageMarker)) { error = stage.string() + " exists and was not made by this program; move it away and try again"; return false; }
            fs::remove_all(stage, ec);
            if (fs::exists(fs::symlink_status(stage, ec))) { error = "could not clear " + stage.string(); return false; }
        }

        const bool replacing = fs::exists(fs::symlink_status(dest, ec));
        if (replacing)
        {
            if (!opt.overwrite)
            {
                error = std::string(kImportExists) + save.name + ". Nothing was changed; --overwrite replaces it (a backup is taken first)";
                return false;
            }
            if (isReparse(dest)) { error = save.name + " in the memory card folder is a link"; return false; }
        }

        // Build and verify the new save in the staging folder.
        if (!fs::create_directory(stage, ec) || isReparse(stage)) { error = "could not create the staging folder " + stage.string(); return false; }
        auto fail = [&](const std::string &why) { fs::remove_all(stage, ec); error = why; return false; };
        if (!writeNew(stage / kStageMarker, kMarkerText)) { fs::remove_all(stage, ec); error = "could not write in " + stage.string(); return false; }
        const fs::path dd = stage / save.name;
        if (!fs::create_directory(dd, ec))
            return fail("could not create the staging folder");
        uint64_t totalBytes = 0;
        for (const SaveFile &f : save.files)
        {
            if (!writeNew(dd / f.name, f.data))
                return fail("could not write " + f.name + " (disk full, no permission, or a name clash); nothing was changed");
            setMtime(dd / f.name, f.mtime);
            std::string back;
            if (!readAll(dd / f.name, back) || back != f.data)
                return fail("a written file did not read back the same (" + f.name + "); nothing was changed");
            totalBytes += f.data.size();
        }
        setMtime(dd, save.mtime);

        std::string backedUp;
        if (replacing && !backup(mcRoot, opt.backupRoot, backedUp, error))
        {
            fs::remove_all(stage, ec);
            return false;
        }

        // Commit: the old save moves aside, the new one moves in. When the second step fails the first is undone; when
        // that cannot be undone either, the old save stays where it is and its place is reported.
        if (replacing)
        {
            if (!fs::create_directory(old, ec))
                return fail("could not create " + old.string() + "; nothing was changed");     // not ours: left alone
            if (!writeNew(old / kOldMarker, kMarkerText))
            {
                fs::remove(old, ec);
                return fail("could not create " + old.string() + "; nothing was changed");
            }
            fs::rename(dest, old / save.name, ec);
            if (ec)
            {
                fs::remove(old / kOldMarker, ec);
                fs::remove(old, ec);
                return fail("could not move the old save aside (" + ec.message() + "); nothing was changed");
            }
        }
        fs::rename(dd, dest, ec);
        if (ec)
        {
            const std::string why = ec.message();
            if (replacing)
            {
                fs::rename(old / save.name, dest, ec);   // never deletes what may have appeared at `dest` meanwhile
                if (ec)
                {
                    fs::remove_all(stage, ec);
                    error = "could not put the imported save in place (" + why + ") and could not put the old one back; the old save is in " + (old / save.name).string() +
                            (backedUp.empty() ? std::string() : " and a backup is in " + backedUp);
                    return false;
                }
                fs::remove(old / kOldMarker, ec);
                fs::remove(old, ec);
            }
            return fail("could not move the imported save into place (" + why + "); the memory card is as it was");
        }
        if (replacing)
            fs::remove_all(old, ec);   // the old save is in the backup; a failed removal is cleaned up by the next import
        fs::remove_all(stage, ec);

        message = "Imported " + save.name + " (" + std::to_string(save.files.size()) + " files, " + std::to_string(totalBytes) + " bytes) into " + mcRoot.string();
        if (!backedUp.empty())
            message += ". The old memory card was backed up to " + backedUp;
        return true;
    }
}
