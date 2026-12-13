// Tests for app/card_import.cpp (no game, no raylib):
//   test-card-import selftest <scratch folder>      builds synthetic cards/PSUs itself and checks parsing and the import
//   test-card-import import <file> <mc root> [backup root] [--overwrite]   the real operation, for tools/test-card-import.py
// The synthetic card builder here is written independently of the parser (it only shares the published layout);
// tools/test-card-import.py also checks against cards made by mymcplus.
#include "../app/card_import.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace kessen2;

namespace
{
    int g_fail = 0, g_ok = 0;
#define CHECK(c) do { if (c) ++g_ok; else { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

    void put16(std::string &s, size_t o, uint16_t v) { std::memcpy(&s[o], &v, 2); }
    void put32(std::string &s, size_t o, uint32_t v) { std::memcpy(&s[o], &v, 4); }

    struct F { std::string name; std::string data; bool deleted = false; };
    struct D { std::string name; std::vector<F> files; };

    std::string entry(uint16_t mode, uint32_t length, uint32_t cluster, const std::string &name, int year = 2026)
    {
        std::string e(512, '\0');
        put16(e, 0, mode);
        put32(e, 4, length);
        const unsigned char t[8] = {0, 30, 20, 10, 5, 12, uint8_t(year & 255), uint8_t(year >> 8)};   // 2026-12-05 10:20:30
        std::memcpy(&e[8], t, 8);
        put32(e, 16, cluster);
        std::memcpy(&e[24], t, 8);
        std::memcpy(&e[64], name.data(), name.size());
        return e;
    }

    struct Options { bool ecc = false; uint32_t startRel = 1; uint32_t gap = 0; int cycle = 0; bool freeLast = false; };

    // A 8192-cluster card: indirect FAT cluster 8, FAT clusters 9..40, allocatable area from cluster 41 (the layout
    // real cards use), root directory at alloc cluster 0.
    std::string buildCard(const std::vector<D> &dirs, const Options &o)
    {
        const uint32_t clusters = 8192, allocOff = 41, allocEnd = 8135, cs = 1024;
        std::vector<std::string> cl(clusters, std::string(cs, '\0'));
        std::vector<uint32_t> fat(allocEnd, 0x7FFFFFFFu);
        uint32_t next = o.startRel;
        auto alloc = [&](size_t n) {
            std::vector<uint32_t> ch;
            while (ch.size() < n)
            {
                ch.push_back(next);
                next += 1 + o.gap;
            }
            for (size_t i = 0; i < ch.size(); ++i)
                fat[ch[i]] = i + 1 < ch.size() ? (0x80000000u | ch[i + 1]) : 0xFFFFFFFFu;
            return ch;
        };
        auto write = [&](const std::vector<uint32_t> &ch, const std::string &data) {
            for (size_t i = 0; i < ch.size(); ++i)
                cl[allocOff + ch[i]].replace(0, std::min<size_t>(cs, data.size() - std::min(data.size(), i * cs)),
                                             data.substr(std::min(data.size(), i * cs), cs));
        };
        auto place = [&](const std::string &data) {          // returns first cluster, or 0xFFFFFFFF for an empty file
            if (data.empty())
                return 0xFFFFFFFFu;
            auto ch = alloc((data.size() + cs - 1) / cs);
            write(ch, data);
            return ch[0];
        };
        // root: "." ".." and one entry per directory (rel 0)
        fat[0] = 0xFFFFFFFFu;
        std::string rootData;
        std::vector<std::string> rootEntries = {entry(0x8427, uint32_t(dirs.size() + 2), 0, "."), entry(0x8427, 0, 0, "..")};
        next = std::max<uint32_t>(next, 1);
        for (const D &d : dirs)
        {
            std::vector<std::string> ents = {entry(0x8427, 0, 0, "."), entry(0x8427, 0, 0, "..")};   // a subdirectory's own "." holds no count (mymc)
            std::vector<F> files = d.files;
            for (const F &f : files)
                ents.push_back(entry(uint16_t(0x8497 & (f.deleted ? ~0x8000 : ~0)), uint32_t(f.data.size()), place(f.data), f.name));
            std::string dd;
            for (auto &e : ents)
                dd += e;
            auto ch = alloc((dd.size() + cs - 1) / cs);
            // the directory's "." entry must point to its own first cluster
            put32(dd, 16, ch[0]);
            write(ch, dd);
            if (o.cycle == 1 && !files.empty())   // make the first file's chain loop onto itself
            {
                uint32_t first = 0;
                if (dd.size() >= 3 * 512)
                    std::memcpy(&first, &dd[2 * 512 + 16], 4);
                if (first != 0xFFFFFFFFu)
                    fat[first] = 0x80000000u | first;
            }
            if (o.freeLast && !files.empty())     // the last cluster of the first file is marked free in the FAT
            {
                uint32_t first = 0, len = 0;
                std::memcpy(&first, &dd[2 * 512 + 16], 4);
                std::memcpy(&len, &dd[2 * 512 + 4], 4);
                uint32_t c2 = first;
                for (uint32_t k = 1; k < (len + cs - 1) / cs; ++k)
                    c2 = fat[c2] & 0x7FFFFFFFu;
                fat[c2] = 0x7FFFFFFFu;
            }
            rootEntries.push_back(entry(0x8427, uint32_t(ents.size()), ch[0], d.name));
        }
        for (auto &e : rootEntries)
            rootData += e;
        put32(rootData, 4, uint32_t(rootEntries.size()));
        std::vector<uint32_t> rch = {0};
        for (size_t i = 1; i < (rootData.size() + cs - 1) / cs; ++i)
        {
            fat[rch.back()] = 0x80000000u | next;
            rch.push_back(next);
            fat[next] = 0xFFFFFFFFu;
            next += 1 + o.gap;
        }
        write(rch, rootData);
        // FAT clusters and the indirect cluster
        for (uint32_t i = 0; i < 32; ++i)
        {
            put32(cl[8], i * 4, 9 + i);
            for (uint32_t j = 0; j < 256 && i * 256 + j < allocEnd; ++j)
                put32(cl[9 + i], j * 4, fat[i * 256 + j]);
        }
        std::string sb(512, '\0');
        std::memcpy(&sb[0], "Sony PS2 Memory Card Format 1.2.0.0", 35);
        put16(sb, 0x28, 512);
        put16(sb, 0x2A, 2);
        put16(sb, 0x2C, 16);
        put32(sb, 0x30, clusters);
        put32(sb, 0x34, allocOff);
        put32(sb, 0x38, allocEnd);
        put32(sb, 0x3C, 0);
        for (int i = 0; i < 32; ++i)
            put32(sb, 0x50 + i * 4, i == 0 ? 8u : 0xFFFFFFFFu);
        cl[0].replace(0, 512, sb);
        std::string img;
        for (uint32_t c = 0; c < clusters; ++c)
            for (int p = 0; p < 2; ++p)
            {
                img.append(cl[c], p * 512, 512);
                if (o.ecc)
                    img.append(16, char(0xAB));
            }
        return img;
    }

    std::string buildPsu(const std::string &dir, const std::vector<F> &files, bool nested = false)
    {
        std::string s = entry(0x8427, uint32_t(files.size() + 2 + (nested ? 1 : 0)), 0, dir) + entry(0x8427, 0, 0, ".") + entry(0x8427, 0, 0, "..");
        if (nested)
            s += entry(0x8427, 0, 0, "sub");
        for (const F &f : files)
        {
            s += entry(0x8497, uint32_t(f.data.size()), 0, f.name);
            s += f.data;
            s += std::string((1024 - f.data.size() % 1024) % 1024, '\0');
        }
        return s;
    }

    std::string blob(size_t n, unsigned seed)
    {
        std::string s(n, '\0');
        for (size_t i = 0; i < n; ++i)
            s[i] = char((i * 131u + seed * 17u + (i >> 8)) & 255);
        return s;
    }

    std::string slurp(const fs::path &p)
    {
        std::ifstream i(p, std::ios::binary);
        std::stringstream ss;
        ss << i.rdbuf();
        return ss.str();
    }
    void spit(const fs::path &p, const std::string &d)
    {
        fs::create_directories(p.parent_path());
        std::ofstream o(p, std::ios::binary);
        o.write(d.data(), std::streamsize(d.size()));
    }

    const std::string kSave = "BASLUS-20275DATA";

    std::vector<D> sampleDirs()
    {
        return {{"BASLUS-20275DATA", {{"BASLUS-20275DATA", blob(53248, 1)}, {"icon.sys", blob(964, 2)}, {"saveicon.ico", blob(75592, 3)}}},
                {"BESLES-99999", {{"other", blob(100, 9)}}}};
    }

    void parseTests()
    {
        for (bool ecc : {false, true})
        {
            Options o;
            o.ecc = ecc;
            std::vector<SaveDir> dirs;
            std::string err;
            CHECK(parseCardImage(buildCard(sampleDirs(), o), dirs, err));
            CHECK(dirs.size() == 2);
            const auto sel = selectGameSaves(dirs);
            CHECK(sel.size() == 1 && dirs[sel[0]].name == kSave);
            if (!sel.empty())
            {
                const SaveDir &d = dirs[sel[0]];
                CHECK(d.files.size() == 3);
                CHECK(d.files.size() == 3 && d.files[0].data == blob(53248, 1) && d.files[1].data == blob(964, 2) && d.files[2].data == blob(75592, 3));
                CHECK(d.files.size() == 3 && d.files[1].mtime == 1796466030);   // 2026-12-05 10:20:30 UTC
            }
            CHECK(dirs.size() == 2 && dirs[1].files.empty());   // another game's save is listed by name, not read
        }
        {   // fragmented, and crossing the first FAT cluster boundary (256 entries)
            Options o;
            o.startRel = 250;
            o.gap = 2;
            std::vector<SaveDir> dirs;
            std::string err;
            CHECK(parseCardImage(buildCard(sampleDirs(), o), dirs, err));
            const auto sel = selectGameSaves(dirs);
            CHECK(sel.size() == 1 && dirs[sel[0]].files.size() == 3 && dirs[sel[0]].files[2].data == blob(75592, 3));
        }
        {   // a deleted entry is skipped; an empty file has no cluster
            std::vector<D> d = sampleDirs();
            d[0].files.push_back({"gone", blob(2000, 4), true});
            d[0].files.push_back({"empty", "", false});
            std::vector<SaveDir> dirs;
            std::string err;
            CHECK(parseCardImage(buildCard(d, Options{}), dirs, err));
            const auto sel = selectGameSaves(dirs);
            CHECK(sel.size() == 1 && dirs[sel[0]].files.size() == 4);
            bool gone = false, empty = false;
            if (!sel.empty())
                for (const SaveFile &f : dirs[sel[0]].files)
                {
                    gone = gone || f.name == "gone";
                    empty = empty || (f.name == "empty" && f.data.empty());
                }
            CHECK(!gone && empty);
        }
        {   // a looping chain, a truncated image, a wrong magic, a wrong size
            Options o;
            o.cycle = 1;
            std::vector<SaveDir> dirs;
            std::string err;
            CHECK(!parseCardImage(buildCard(sampleDirs(), o), dirs, err) && !err.empty());
            std::string img = buildCard(sampleDirs(), Options{});
            CHECK(!parseCardImage(img.substr(0, img.size() - 1024), dirs, err));
            std::string bad = img;
            bad[0] = 'X';
            CHECK(!parseCardImage(bad, dirs, err));
            CHECK(!parseCardImage(std::string(100, 'x'), dirs, err));
            Options fl;
            fl.freeLast = true;
            CHECK(!parseCardImage(buildCard(sampleDirs(), fl), dirs, err));   // a chain whose end is not marked
            std::string geo = img;
            put32(geo, 0x38, 99999999);   // alloc_end beyond the card
            CHECK(!parseCardImage(geo, dirs, err));
        }
        {   // PSU: padding at the edges
            for (size_t n : {size_t(0), size_t(1), size_t(1023), size_t(1024), size_t(1025), size_t(3000)})
            {
                std::vector<SaveDir> dirs;
                std::string err;
                std::vector<F> f = {{"a", blob(n, 5)}, {"b", blob(77, 6)}};
                CHECK(parsePsu(buildPsu(kSave, f), dirs, err));
                CHECK(dirs.size() == 1 && dirs[0].files.size() == 2 && dirs[0].files[0].data == f[0].data && dirs[0].files[1].data == f[1].data);
            }
            std::vector<SaveDir> dirs;
            std::string err;
            CHECK(!parsePsu(buildPsu(kSave, {{"a", blob(10, 1)}}, true), dirs, err));          // nested directory
            std::string p = buildPsu(kSave, {{"a", blob(5000, 1)}});
            CHECK(!parsePsu(p.substr(0, p.size() - 3000), dirs, err));                          // truncated
            CHECK(!parsePsu(std::string(2000, 'x'), dirs, err));
            std::string dots = buildPsu(kSave, {{"a", blob(10, 1)}});
            std::memcpy(&dots[512 * 2 + 64], "x", 2);                                          // ".." renamed
            CHECK(!parsePsu(dots, dirs, err));
            CHECK(parsePsu(buildPsu(kSave, {{"a", blob(10, 1)}}).substr(0, 512 * 4 + 10), dirs, err));   // last pad missing: accepted
        }
        CHECK(safeHostName("icon.sys") && safeHostName(kSave));
        for (const char *bad : {"", ".", "..", "a/b", "a\\b", "C:x", "a:b", "CON", "con.txt", "NUL", "COM1", "lpt9.x", "a.", "a ", "x*y", "q?", "n\"m", "<a"})
            CHECK(!safeHostName(bad));
        CHECK(!safeHostName(std::string("a\x01") + "b") && !safeHostName("caf\xC3\xA9"));
    }

    void importTests(const fs::path &scratchParent)
    {
        fs::create_directories(scratchParent);
        // A fresh child this run creates itself (create_directory fails when the name exists): only it is ever deleted.
        const fs::path scratch = scratchParent / ("k2-card-import-selftest-" + std::to_string(std::time(nullptr)));
        std::error_code mk;
        if (!fs::create_directory(scratch, mk)) { std::printf("scratch folder exists or cannot be made: %s\n", scratch.string().c_str()); ++g_fail; return; }
        const fs::path mc = scratch / "mc0", bk = scratch / "backups", card = scratch / "card.ps2", psu = scratch / "save.psu";
        spit(card, buildCard(sampleDirs(), Options{}));
        std::string msg, err;
        ImportOptions io;
        io.backupRoot = bk;
        // a first import into an empty card folder
        CHECK(importCard(card, mc, io, msg, err));
        CHECK(slurp(mc / kSave / "icon.sys") == blob(964, 2) && slurp(mc / kSave / kSave) == blob(53248, 1));
        CHECK(!fs::exists(scratch / "mc0.import-tmp") && !fs::exists(scratch / "mc0.import-old"));
        {   // the recorded modification time came across
            const auto t = fs::last_write_time(mc / kSave / "icon.sys");
            const auto secs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch()).count();
            CHECK(secs == 1796466030);
        }
        // a second import refuses without overwrite and changes nothing
        spit(mc / kSave / "icon.sys", "mine");
        CHECK(!importCard(card, mc, io, msg, err) && err.find("--overwrite") != std::string::npos);
        CHECK(slurp(mc / kSave / "icon.sys") == "mine" && !fs::exists(bk));
        // with overwrite: backup first, then the card's data
        io.overwrite = true;
        CHECK(importCard(card, mc, io, msg, err));
        CHECK(slurp(mc / kSave / "icon.sys") == blob(964, 2));
        bool backedUp = false;
        for (const auto &e : fs::directory_iterator(bk))
            backedUp = backedUp || slurp(e.path() / kSave / "icon.sys") == "mine";
        CHECK(backedUp);
        // a crash left the old save in ".import-old" and mc0 without it: the next import puts it back first
        io.overwrite = false;
        fs::remove_all(mc / kSave);
        spit(scratch / "mc0.import-old" / "BASLUS-20275DATA" / "x", "old");
        spit(scratch / "mc0.import-old" / ".k2-import-old", "kessen2 import folder; safe to delete when empty of saves");
        spit(scratch / "mc0.import-tmp" / ".k2-import-staging", "kessen2 import folder; safe to delete when empty of saves");   // our own leftover
        CHECK(importCard(psu, mc, io, msg, err) == false);   // psu does not exist yet: nothing is touched
        CHECK(fs::exists(scratch / "mc0.import-old"));
        spit(psu, buildPsu(kSave, {{kSave, blob(1500, 7)}, {"icon.sys", blob(964, 8)}}));
        CHECK(!importCard(psu, mc, io, msg, err));            // restored save exists now: refuses, does not overwrite
        CHECK(slurp(mc / kSave / "x") == "old" && !fs::exists(scratch / "mc0.import-old") && !fs::exists(scratch / "mc0.import-tmp"));
        io.overwrite = true;
        CHECK(importCard(psu, mc, io, msg, err) || (std::printf("err: %s\n", err.c_str()), false));
        CHECK(slurp(mc / kSave / "icon.sys") == blob(964, 8) && !fs::exists(mc / kSave / "x"));
        // a leftover ".import-old" while the card also has the save again: kept in the backups folder, not deleted
        spit(scratch / "mc0.import-old" / "BASLUS-20275DATA" / "leftover", "L");
        spit(scratch / "mc0.import-old" / ".k2-import-old", "kessen2 import folder; safe to delete when empty of saves");
        io.overwrite = true;
        CHECK(importCard(psu, mc, io, msg, err));
        bool recovered = false;
        for (const auto &e : fs::directory_iterator(bk))
            recovered = recovered || slurp(e.path() / "BASLUS-20275DATA" / "leftover") == "L";
        CHECK(recovered && !fs::exists(scratch / "mc0.import-old"));
        // two Kessen II save directories in one file: refused
        {
            std::string two = buildCard({{"BASLUS-20275DATA", {{"BASLUS-20275DATA", "a"}}}, {"BASLUS-20275DATA2", {{"BASLUS-20275DATA2", "b"}}}}, Options{});
            spit(scratch / "two.ps2", two);
            CHECK(!importCard(scratch / "two.ps2", scratch / "mc3", io, msg, err) && err.find("more than one") != std::string::npos);
        }
        {   // a second BASLUS-20275* directory without a payload still counts as "more than one"
            std::string two = buildCard({{"BASLUS-20275DATA", {{"BASLUS-20275DATA", "a"}}}, {"BASLUS-20275X", {{"other", "b"}}}}, Options{});
            spit(scratch / "two2.ps2", two);
            CHECK(!importCard(scratch / "two2.ps2", scratch / "mc4", io, msg, err) && err.find("more than one") != std::string::npos);
        }
        // a staging-named folder that is not ours is never deleted
        spit(scratch / "mc6.import-tmp" / "precious", "p");
        CHECK(!importCard(psu, scratch / "mc6", io, msg, err) && slurp(scratch / "mc6.import-tmp" / "precious") == "p");
        // a lock file of that name already there (not ours): refused, and not deleted
        spit(scratch / "mc5.import-lock", "mine");
        CHECK(!importCard(psu, scratch / "mc5", io, msg, err) && fs::exists(scratch / "mc5.import-lock"));
        // no Kessen II save in the file: says what it holds
        spit(scratch / "other.psu", buildPsu("BESLES-12345", {{"data", blob(10, 1)}}));
        CHECK(!importCard(scratch / "other.psu", mc, io, msg, err) && err.find("BESLES-12345") != std::string::npos);
        // hostile and duplicate names write nothing
        const fs::path mc2 = scratch / "mc2";
        io.overwrite = false;
        for (const char *bad : {"..\\evil", "CON", "a:b", "Icon.sys"})
        {
            spit(scratch / "bad.psu", buildPsu(kSave, {{kSave, "x"}, {"icon.sys", "y"}, {bad, "z"}}));
            CHECK(!importCard(scratch / "bad.psu", mc2, io, msg, err));
            CHECK(!fs::exists(mc2 / kSave));
        }
        // a game save directory without its payload file is not a save
        spit(scratch / "nopayload.psu", buildPsu(kSave, {{"icon.sys", "y"}}));
        CHECK(!importCard(scratch / "nopayload.psu", mc2, io, msg, err));
        // not a card, not a PSU
        spit(scratch / "junk.bin", std::string(5000, 'q'));
        CHECK(!importCard(scratch / "junk.bin", mc2, io, msg, err) && err.find("PSU") != std::string::npos);
        fs::remove_all(scratch, mk);
        CHECK(!fs::exists(scratch));
    }
}

int main(int argc, char **argv)
{
    if (argc >= 3 && std::string(argv[1]) == "selftest")
    {
        parseTests();
        importTests(argv[2]);
        std::printf("%d checks passed, %d failed\n", g_ok, g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "import")
    {
        ImportOptions io;
        for (int i = 4; i < argc; ++i)
        {
            if (std::string(argv[i]) == "--overwrite")
                io.overwrite = true;
            else
                io.backupRoot = argv[i];
        }
        std::string msg, err;
        if (importCard(argv[2], argv[3], io, msg, err))
        {
            std::printf("%s\n", msg.c_str());
            return 0;
        }
        std::printf("Import failed: %s\n", err.c_str());
        return 1;
    }
    std::fprintf(stderr, "usage: test-card-import selftest <scratch> | import <file> <mc root> [backup root] [--overwrite]\n");
    return 2;
}
