#include "boot_elf.h"

#include <windows.h>
#include <bcrypt.h>

#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace kessen2
{
    namespace
    {
        constexpr uint64_t kSector = 2048;
        const char *kKnownSha256 = "8eb60179b67e4abc74724db092959d345c7a0eed25126c19fac3236028d5b4d1"; // US SLUS-20275

        uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

        std::string sha256(const std::vector<uint8_t> &data)
        {
            std::string out;
            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_HASH_HANDLE h = nullptr;
            if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
                return out;
            if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0)
            {
                BCryptHashData(h, const_cast<PUCHAR>(data.data()), ULONG(data.size()), 0);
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
    }

    namespace
    {
        struct Entry
        {
            std::string name; // without ";1"
            bool dir = false;
            uint32_t lba = 0, size = 0;
        };

        bool readDir(std::ifstream &f, uint64_t imageSize, uint32_t lba, uint32_t size, std::vector<Entry> &out)
        {
            if (!lba || size == 0 || size > (1u << 20) || uint64_t(lba) * kSector + size > imageSize)
                return false;
            std::vector<uint8_t> dir(size);
            f.clear();
            f.seekg(uint64_t(lba) * kSector);
            if (!f.read(reinterpret_cast<char *>(dir.data()), std::streamsize(dir.size())))
                return false;
            for (size_t pos = 0; pos + 34 <= dir.size();)
            {
                const uint8_t len = dir[pos];
                if (len == 0)
                {
                    pos = (pos / kSector + 1) * kSector;
                    continue;
                }
                const uint8_t nameLen = dir[pos + 32];
                // the whole record (name included) must lie inside its own length and inside the directory
                if (len >= 34 && pos + len <= dir.size() && 33u + nameLen <= len && nameLen > 0 && dir[pos + 33] > 1 &&
                    uint64_t(le32(&dir[pos + 2])) * kSector + le32(&dir[pos + 10]) <= imageSize)
                {
                    Entry e;
                    e.name.assign(reinterpret_cast<const char *>(&dir[pos + 33]), nameLen);
                    if (const size_t semi = e.name.find(';'); semi != std::string::npos)
                        e.name.erase(semi);
                    e.lba = le32(&dir[pos + 2]);
                    e.size = le32(&dir[pos + 10]);
                    e.dir = (dir[pos + 25] & 2) != 0;
                    out.push_back(e);
                }
                pos += len;
            }
            return true;
        }

        // A name from the disc becomes a file name: letters, digits, '_', '-' and '.', no path parts.
        bool safeName(const std::string &n)
        {
            if (n.empty() || n.size() > 64 || n == "." || n == ".." || n.find("..") != std::string::npos)
                return false;
            for (char c : n)
                if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'))
                    return false;
            return true;
        }

        bool readFile(std::ifstream &f, const Entry &e, std::vector<uint8_t> &data)
        {
            if (e.size > (64u << 20))
                return false;
            data.assign(e.size, 0);
            f.clear();
            f.seekg(uint64_t(e.lba) * kSector);
            return bool(f.read(reinterpret_cast<char *>(data.data()), std::streamsize(data.size())));
        }

        bool writeWhole(const fs::path &dest, const std::vector<uint8_t> &data)
        {
            std::error_code ec;
            fs::create_directories(dest.parent_path(), ec);
            const fs::path part = fs::path(dest.wstring() + L".part");
            {
                std::ofstream o(part, std::ios::binary | std::ios::trunc);
                o.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
                o.close();
                if (!o)
                {
                    fs::remove(part, ec);
                    return false;
                }
            }
            fs::rename(part, dest, ec); // whole or not at all
            if (ec)
            {
                fs::remove(part, ec);
                return false;
            }
            return true;
        }
    }

    // dest = <folder>/SLUS_202.75: also writes SYSTEM.CNF and the MODULES folder (the sound and memory-card drivers the
    // console loads from the disc) beside it.
    bool extractBootElf(const fs::path &iso, const fs::path &dest, std::string &error, std::string &warning)
    {
        std::ifstream f(iso, std::ios::binary);
        if (!f)
            return error = "cannot open the disc image " + iso.string(), false;
        uint8_t pvd[kSector];
        f.seekg(16 * kSector);
        if (!f.read(reinterpret_cast<char *>(pvd), sizeof pvd) || std::memcmp(pvd + 1, "CD001", 5) != 0)
            return error = "not an ISO 9660 disc image: " + iso.string(), false;
        f.seekg(0, std::ios::end);
        const uint64_t imageSize = uint64_t(f.tellg());
        std::vector<Entry> root;
        if (!readDir(f, imageSize, le32(pvd + 156 + 2), le32(pvd + 156 + 10), root))
            return error = "unreadable disc directory", false;
        const fs::path folder = dest.parent_path();
        bool haveElf = false, haveCnf = false;
        int modules = 0;
        std::vector<uint8_t> data;
        for (const Entry &e : root)
        {
            if (!e.dir && _stricmp(e.name.c_str(), "SLUS_202.75") == 0)
            {
                if (!readFile(f, e, data))
                    return error = "could not read SLUS_202.75 from the disc image", false;
                if (sha256(data) != kKnownSha256)
                    warning = "the boot program is not the one this build was made for (another release, or a changed "
                              "copy): expect problems";
                if (!writeWhole(dest, data))
                    return error = "could not write " + dest.string(), false;
                haveElf = true;
            }
            else if (!e.dir && _stricmp(e.name.c_str(), "SYSTEM.CNF") == 0)
            {
                if (!readFile(f, e, data) || !writeWhole(folder / "SYSTEM.CNF", data))
                    return error = "could not extract SYSTEM.CNF", false;
                haveCnf = true;
            }
            else if (e.dir && _stricmp(e.name.c_str(), "MODULES") == 0)
            {
                std::vector<Entry> mods;
                if (!readDir(f, imageSize, e.lba, e.size, mods))
                    return error = "unreadable MODULES folder on the disc", false;
                for (const Entry &m : mods)
                {
                    if (m.dir || !safeName(m.name))
                        continue; // never a path from the disc
                    if (!readFile(f, m, data) || !writeWhole(folder / "MODULES" / m.name, data))
                        return error = "could not extract MODULES\\" + m.name, false;
                    ++modules;
                }
            }
        }
        if (!haveElf)
            return error = "SLUS_202.75 not found on this disc: it is not the US release of Kessen II (SLUS-20275)", false;
        if (!haveCnf || modules == 0)
            return error = "SYSTEM.CNF or the MODULES folder is missing on this disc", false;
        // Completion marker, written last and tied to this image: an interrupted or older extraction is redone.
        const std::string marker = "image_size=" + std::to_string(imageSize) + "\n";
        if (!writeWhole(folder / "extracted.ok", std::vector<uint8_t>(marker.begin(), marker.end())))
            return error = "could not write the extraction marker", false;
        return true;
    }

    bool checkUsDisc(const fs::path &iso, std::string &why)
    {
        std::error_code ec;
        if (!fs::is_regular_file(iso, ec))
            return why = "the file does not exist", false;
        std::ifstream f(iso, std::ios::binary);
        if (!f)
            return why = "the file could not be opened", false;
        uint8_t pvd[kSector];
        f.seekg(16 * kSector);
        if (!f.read(reinterpret_cast<char *>(pvd), sizeof pvd) || std::memcmp(pvd + 1, "CD001", 5) != 0)
            return why = "it is not a disc image in .iso form (ISO 9660)", false;
        f.seekg(0, std::ios::end);
        const uint64_t imageSize = uint64_t(f.tellg());
        // The volume descriptor states how many sectors the whole disc has: a copy cut short (an interrupted copy or
        // download) is refused here, not later when the game needs the missing files.
        if (uint64_t(le32(pvd + 80)) * kSector > imageSize)
            return why = "the file is incomplete (shorter than the disc it describes)", false;
        std::vector<Entry> root;
        if (!readDir(f, imageSize, le32(pvd + 156 + 2), le32(pvd + 156 + 10), root))
            return why = "the disc's directory cannot be read", false;
        for (const Entry &e : root)
            if (!e.dir && _stricmp(e.name.c_str(), "SLUS_202.75") == 0)
            {
                std::vector<uint8_t> data;
                if (!readFile(f, e, data))
                    return why = "the boot program SLUS_202.75 cannot be read", false;
                if (sha256(data) != kKnownSha256)
                    return why = "its boot program differs from the US release's (another release or a changed copy)", false;
                return true;
            }
        return why = "it is not the US release of Kessen II (SLUS_202.75 is missing)", false;
    }
}
