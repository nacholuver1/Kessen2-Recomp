// Japanese voices (docs/plan.md item 17). Nothing in guest code or on the discs changes: only what a disc read
// returns, through the fork's ps2x/iop/iop_host_disc.h hook, and only with the option on. LINKDATA.ANS / .CNS are
// laid out the same way on both discs, so everything is matched by number.
//
// 1. Short clips. ANS+0xD000: u16 count (3016), u16 rate (16000), then u16 start sector in CNS, u16 length in
//    16-byte blocks. Reads of the table get the Japanese entries; the sound driver's (IOP) reads of the clip area at
//    the start of CNS come from the Japanese disc at the same offset.
// 2. Speeches (narration, war councils, battle speeches). Seven tables in ANS+0x9800..0xA800, entries u32 start
//    sector, u32 length in bytes; the starts count from their group's base, and the groups end at the end of ANS
//    (group ends: 7 u32 at ANS+0x98F0). The Japanese lines have other lengths, so each entry gets the Japanese
//    length and a start that points into the movie area of CNS, which the IOP never reads (movies are the EE's);
//    the IOP's reads there come from the Japanese disc.
// 3. Story movies with the same picture on both discs (81 of 85): the EE's reads of the US movie come from the
//    Japanese one, same sector for sector.
#include "jp_voice.h"

#include "ps2x/iop/iop_host_disc.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace kessen2
{
    namespace
    {
        constexpr uint64_t kSector = 2048;

        constexpr uint64_t kClipTableOffset = 0xD000; // inside LINKDATA.ANS
        constexpr uint32_t kClips = 3016;
        constexpr uint32_t kRate = 16000;
        constexpr size_t kClipTableBytes = 4 + 4 * kClips;

        constexpr uint64_t kSpeechOffset = 0x9800;    // inside LINKDATA.ANS
        constexpr size_t kSpeechBytes = 0x1000;
        constexpr size_t kGroupEnds = 0x98F0 - 0x9800;
        constexpr size_t kGroupMax = 0x98A4 - 0x9800;  // 7 x u32: each group's longest speech, bytes
        constexpr size_t kGroupMaxBytes = 0x98DC - 0x98A4; // with the 7 x u32 after it (meaning unknown, per disc)
        constexpr int kGroups = 7;
        constexpr struct { uint32_t offset, count; } kSpeechTables[kGroups] = { // offsets inside the 4 KB at 0x9800
            {0x170, 51}, {0x32C, 17}, {0x3D0, 14}, {0x4B4, 57}, {0x6B4, 28}, {0x820, 69}, {0xB18, 104}};
        constexpr uint32_t kSpeeches = 340;
        constexpr uint32_t kVirtualSector = 100000;   // where speeches are "read" from, counted from US CNS

        struct Movie { uint32_t file, usStart, jpStart, usSectors, jpSectors; };
        constexpr Movie kMovies[] = {
#include "jp_voice_movies.inc"
        };
        constexpr uint32_t kMovieTail = 8; // one 16 KB pack: kept when a Japanese movie is longer than the US slot

        uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
        uint32_t le32(const uint8_t *p) { return uint32_t(le16(p)) | (uint32_t(le16(p + 2)) << 16); }
        void put32(uint8_t *p, uint32_t v)
        {
            for (int i = 0; i < 4; ++i)
                p[i] = uint8_t(v >> (8 * i));
        }
        uint32_t sectorsFor(uint64_t bytes) { return uint32_t((bytes + kSector - 1) / kSector); }

        bool readAt(std::ifstream &f, uint64_t offset, void *out, size_t bytes)
        {
            f.clear();
            f.seekg(static_cast<std::streamoff>(offset));
            f.read(static_cast<char *>(out), static_cast<std::streamsize>(bytes));
            return f.gcount() == static_cast<std::streamsize>(bytes);
        }

        struct Speech { uint32_t start, bytes; }; // start: sectors from LINKDATA.ANS

        struct Disc
        {
            std::ifstream file;
            uint32_t ans = 0, cns = 0;      // first sector of LINKDATA.ANS / .CNS
            uint32_t ansSectors = 0;
            bool japaneseElf = false;
            std::vector<uint8_t> clips;     // the clip table, header and entries
            uint32_t clipSectors = 0;       // CNS sectors the clips cover
            std::vector<uint8_t> speech;    // the 4 KB with the speech tables
            uint32_t speechBase = 0;        // first speech group, sectors from ANS
            uint32_t speechSectors = 0;     // all groups
            uint32_t groupStart[kGroups] = {}; // from speechBase
            std::vector<Speech> speeches;
        };

        bool openDisc(const std::filesystem::path &path, Disc &d, std::string &error)
        {
            d.file.open(path, std::ios::binary);
            if (!d.file)
                return error = "cannot open " + path.string(), false;
            uint8_t pvd[kSector];
            if (!readAt(d.file, 16 * kSector, pvd, sizeof pvd) || std::memcmp(pvd + 1, "CD001", 5) != 0)
                return error = path.string() + " is not a disc image", false;
            const uint32_t rootLba = le32(pvd + 158), rootSize = le32(pvd + 166);
            if (rootSize == 0 || rootSize > 1u << 20)
                return error = "bad root directory in " + path.string(), false;
            std::vector<uint8_t> dir(rootSize);
            if (!readAt(d.file, rootLba * kSector, dir.data(), dir.size()))
                return error = "cannot read " + path.string(), false;
            for (size_t pos = 0; pos < dir.size();)
            {
                const size_t length = dir[pos];
                if (length == 0)
                {
                    pos = (pos / kSector + 1) * kSector;
                    continue;
                }
                if (length < 34 || pos + length > dir.size() || 33u + dir[pos + 32] > length)
                    break;
                const std::string name(reinterpret_cast<const char *>(&dir[pos + 33]), dir[pos + 32]);
                const uint32_t lba = le32(&dir[pos + 2]);
                if (name.rfind("LINKDATA.ANS", 0) == 0)
                    d.ans = lba, d.ansSectors = sectorsFor(le32(&dir[pos + 10]));
                else if (name.rfind("LINKDATA.CNS", 0) == 0)
                    d.cns = lba;
                else if (name.rfind("SLPM_650.15", 0) == 0)
                    d.japaneseElf = true;
                pos += length;
            }
            if (!d.ans || !d.cns)
                return error = "no LINKDATA files in " + path.string(), false;

            d.clips.resize(kClipTableBytes);
            if (!readAt(d.file, d.ans * kSector + kClipTableOffset, d.clips.data(), d.clips.size()) ||
                le16(&d.clips[0]) != kClips || le16(&d.clips[2]) != kRate)
                return error = "no voice clip table in " + path.string(), false;
            for (uint32_t i = 0; i < kClips; ++i)
            {
                const uint32_t start = le16(&d.clips[4 + 4 * i]), blocks = le16(&d.clips[6 + 4 * i]);
                d.clipSectors = std::max(d.clipSectors, start + sectorsFor(blocks * 16u));
            }

            d.speech.resize(kSpeechBytes);
            if (!readAt(d.file, d.ans * kSector + kSpeechOffset, d.speech.data(), d.speech.size()))
                return error = "no speech tables in " + path.string(), false;
            for (int g = 1; g < kGroups; ++g)
                d.groupStart[g] = le32(&d.speech[kGroupEnds + 4 * (g - 1)]);
            uint32_t lastGroup = 0; // the last group's length: its table says, the header does not
            for (uint32_t k = 0; k < kSpeechTables[kGroups - 1].count; ++k)
            {
                const uint8_t *e = &d.speech[kSpeechTables[kGroups - 1].offset + 8 * k];
                lastGroup = std::max(lastGroup, le32(e) + sectorsFor(le32(e + 4)));
            }
            d.speechSectors = d.groupStart[kGroups - 1] + lastGroup;
            if (d.speechSectors == 0 || d.speechSectors >= d.ansSectors)
                return error = "unexpected speech tables in " + path.string(), false;
            d.speechBase = d.ansSectors - d.speechSectors;
            for (int g = 0; g < kGroups; ++g)
                for (uint32_t k = 0; k < kSpeechTables[g].count; ++k)
                {
                    const uint8_t *e = &d.speech[kSpeechTables[g].offset + 8 * k];
                    const Speech s{d.speechBase + d.groupStart[g] + le32(e), le32(e + 4)};
                    // Every recording starts with a silent block: proof that the table was read right.
                    uint8_t head[16], zero[16] = {};
                    if (s.bytes == 0 || s.bytes > 2u << 20 || s.start + sectorsFor(s.bytes) > d.ansSectors ||
                        !readAt(d.file, (uint64_t(d.ans) + s.start) * kSector, head, sizeof head) || std::memcmp(head, zero, 16) != 0)
                        return error = "unexpected speech tables in " + path.string(), false;
                    d.speeches.push_back(s);
                }
            for (size_t g = 0, n = 0; g < kGroups; ++g)
            {
                uint32_t longest = 0;
                for (uint32_t k = 0; k < kSpeechTables[g].count; ++k, ++n)
                    longest = std::max(longest, d.speeches[n].bytes);
                if (longest != le32(&d.speech[kGroupMax + 4 * g]))
                    return error = "unexpected speech tables in " + path.string(), false;
            }

            for (const Movie &m : kMovies)
            {
                const bool japanese = d.japaneseElf;
                const uint32_t first = (m.file ? d.cns : d.ans) + (japanese ? m.jpStart : m.usStart);
                uint8_t head[4];
                if (!readAt(d.file, first * kSector, head, 4) || le32(head) != 0xBA010000u)
                    return error = "a story movie is not where expected in " + path.string(), false;
            }
            return true;
        }

        struct State
        {
            Disc us, jp;
            std::vector<uint32_t> clipStarts; // each Japanese clip's start sector, ascending
            std::vector<uint8_t> speech;      // the 4 KB of speech tables as the game gets them
            std::vector<uint32_t> speechStarts; // the sectors those entries point at
            std::mutex mutex;                 // the EE and the IOP both read the Japanese disc
        };
        State *g_state = nullptr; // set once before the game starts, never freed

        // Copies the part of a table that lies inside this read.
        bool overlay(uint64_t begin, uint8_t *data, size_t bytes, uint64_t at, const std::vector<uint8_t> &table)
        {
            const uint64_t from = std::max(begin, at), to = std::min<uint64_t>(begin + bytes, at + table.size());
            if (from >= to)
                return false;
            std::memcpy(data + (from - begin), table.data() + (from - at), size_t(to - from));
            return true;
        }

        // From the Japanese disc; silence if it cannot be read.
        void readJapanese(State &s, uint64_t offset, uint8_t *data, size_t bytes)
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            if (!readAt(s.jp.file, offset, data, bytes))
            {
                std::memset(data, 0, bytes);
                std::cerr << "[voice] could not read the Japanese disc at sector " << offset / kSector << std::endl;
            }
        }

        const Movie *movieAt(const State &s, uint32_t lsn, uint32_t &first)
        {
            for (const Movie &m : kMovies)
            {
                first = (m.file ? s.us.cns : s.us.ans) + m.usStart;
                if (lsn >= first && lsn - first < m.usSectors)
                    return &m;
            }
            return nullptr;
        }

        void patch(uint32_t lsn, uint8_t *data, size_t bytes, bool fromIop)
        {
            State &s = *g_state;
            const uint64_t begin = lsn * kSector;

            if (overlay(begin, data, bytes, s.us.ans * kSector + kClipTableOffset, s.jp.clips))
            {
                static std::atomic<bool> logged{false};
                if (!logged.exchange(true))
                    std::cout << "[voice] Japanese clip table handed to the " << (fromIop ? "sound module" : "game") << std::endl;
            }
            if (overlay(begin, data, bytes, s.us.ans * kSector + kSpeechOffset, s.speech))
            {
                static std::atomic<bool> logged{false};
                if (!logged.exchange(true))
                    std::cout << "[voice] Japanese speech tables handed to the " << (fromIop ? "sound module" : "game") << std::endl;
            }

            if (!fromIop) // the EE: movies
            {
                // The EE should never read a speech itself: say so if it does (it would get movie data).
                if (std::find(s.speechStarts.begin(), s.speechStarts.end(), lsn) != s.speechStarts.end())
                {
                    static std::atomic<int> logged{0};
                    if (logged++ < 20)
                        std::cout << "[voice] possible speech read by the EE at sector " << lsn - s.us.cns << std::endl;
                }
                uint32_t movieSwaps = 0;
                for (size_t done = 0; done < bytes; done += kSector)
                {
                    const uint32_t sector = lsn + uint32_t(done / kSector);
                    uint32_t first = 0;
                    const Movie *m = movieAt(s, sector, first);
                    if (!m)
                        continue;
                    uint32_t at = sector - first;
                    if (m->jpSectors > m->usSectors && at + kMovieTail >= m->usSectors)
                        at += m->jpSectors - m->usSectors; // keep the movie's end
                    const size_t take = std::min<size_t>(kSector, bytes - done);
                    if (at < m->jpSectors)
                        readJapanese(s, (uint64_t(m->file ? s.jp.cns : s.jp.ans) + m->jpStart + at) * kSector, data + done, take);
                    else
                        std::memset(data + done, 0, take);
                    if (sector == first)
                        movieSwaps = first;
                }
                if (movieSwaps)
                {
                    static std::atomic<int> logged{0};
                    if (logged++ < 100)
                        std::cout << "[voice] movie at sector " << movieSwaps << " from the Japanese disc" << std::endl;
                }
                if (lsn >= s.us.cns && lsn < s.us.cns + s.us.clipSectors)
                {
                    static std::atomic<int> logged{0};
                    if (logged++ < 20)
                        std::cout << "[voice] clip area read by the EE at sector " << lsn - s.us.cns << std::endl;
                }
                return;
            }

            const uint32_t speechAt = s.us.cns + kVirtualSector;
            if (lsn >= speechAt && lsn < speechAt + s.jp.speechSectors)
            {
                const uint32_t at = lsn - speechAt;
                const size_t take = std::min<uint64_t>(bytes, (uint64_t(s.jp.speechSectors) - at) * kSector);
                readJapanese(s, (uint64_t(s.jp.ans) + s.jp.speechBase + at) * kSector, data, take);
                std::memset(data + take, 0, bytes - take);
                static std::atomic<int> logged{0};
                if (logged++ < 100)
                    std::cout << "[voice] speech at " << at << ", " << bytes << " bytes" << std::endl;
                return;
            }
            if (lsn >= s.us.ans + s.us.speechBase && lsn < s.us.ans + s.us.ansSectors)
            {
                static std::atomic<int> logged{0};
                if (logged++ < 20)
                    std::cout << "[voice] a speech was read at its US position, sector " << lsn - s.us.ans << std::endl;
                return;
            }

            const uint32_t clips = s.us.cns;
            if (lsn >= clips && lsn - clips < s.jp.clipSectors)
            {
                const uint32_t sector = lsn - clips;
                const size_t take = std::min<uint64_t>(bytes, (uint64_t(s.jp.clipSectors) - sector) * kSector);
                readJapanese(s, (uint64_t(s.jp.cns) + sector) * kSector, data, take);
                static std::atomic<int> logged{0};
                const auto next = std::upper_bound(s.clipStarts.begin(), s.clipStarts.end(), sector);
                const uint32_t clip = uint32_t(next - s.clipStarts.begin()) - 1;
                if (logged++ < 200)
                    std::cout << "[voice] clip " << clip << " (+" << sector - s.clipStarts[clip] << " sectors), " << bytes << " bytes" << std::endl;
            }
        }

        State *load(const std::filesystem::path &usIso, const std::filesystem::path &jpIso)
        {
            auto *s = new State;
            std::string error;
            if (!openDisc(usIso, s->us, error) || !openDisc(jpIso, s->jp, error))
                std::cerr << "[voice] " << error << std::endl;
            else if (s->us.japaneseElf || !s->jp.japaneseElf)
                std::cerr << "[voice] " << jpIso.string() << " is not the Japanese disc (SLPM-65015)" << std::endl;
            else
            {
                for (uint32_t i = 0; i < kClips; ++i)
                    s->clipStarts.push_back(le16(&s->jp.clips[4 + 4 * i]));
                // The game's speech tables: US bytes with each entry's length and start replaced.
                s->speech = s->us.speech;
                // Buffer sizes the game may take from these: the Japanese disc's.
                std::memcpy(&s->speech[kGroupMax], &s->jp.speech[kGroupMax], kGroupMaxBytes);
                size_t n = 0;
                for (int g = 0; g < kGroups; ++g)
                    for (uint32_t k = 0; k < kSpeechTables[g].count; ++k, ++n)
                    {
                        uint8_t *e = &s->speech[kSpeechTables[g].offset + 8 * k];
                        const uint32_t groupBase = s->us.ans + s->us.speechBase + s->us.groupStart[g];
                        const uint32_t target = s->us.cns + kVirtualSector + (s->jp.speeches[n].start - s->jp.speechBase);
                        put32(e, target - groupBase);
                        put32(e + 4, s->jp.speeches[n].bytes);
                        s->speechStarts.push_back(target);
                    }
                return s;
            }
            delete s;
            return nullptr;
        }
    }

    bool jpVoiceInstall(const std::filesystem::path &usIso, const std::filesystem::path &jpIso)
    {
        State *s = load(usIso, jpIso);
        if (!s)
        {
            std::cerr << "[voice] Japanese voices not available: English voices stay" << std::endl;
            return false;
        }
        g_state = s;
        ps2x::iop::setHostDiscPatch(&patch);
        std::cout << "[voice] Japanese voices from " << jpIso.string() << std::endl;
        return true;
    }

    int jpVoiceCheck(const std::filesystem::path &usIso, const std::filesystem::path &jpIso)
    {
        if (!jpVoiceInstall(usIso, jpIso))
            return 1;
        State &s = *g_state;
        std::ifstream us(usIso, std::ios::binary), jp(jpIso, std::ios::binary);
        // A read of the US image as the game makes it, patched; and the Japanese bytes to compare with.
        auto game = [&](uint32_t lsn, std::vector<uint8_t> &out, size_t bytes, bool fromIop)
        {
            out.resize(bytes);
            const bool ok = readAt(us, lsn * kSector, out.data(), bytes);
            ps2x::iop::applyHostDiscPatch(lsn, out.data(), bytes, fromIop);
            return ok;
        };
        std::vector<uint8_t> got, want(0x20000);
        // The sound driver's way: 32 KB pieces, 16 sectors apart.
        auto driver = [&](uint32_t lsn, uint64_t jpSector, uint32_t left)
        {
            while (left)
            {
                const uint32_t chunk = std::min<uint32_t>(left, 0x8000);
                const size_t bytes = size_t(sectorsFor(chunk)) * kSector;
                if (!game(lsn, got, bytes, true) || !readAt(jp, jpSector * kSector, want.data(), bytes) ||
                    std::memcmp(got.data(), want.data(), chunk) != 0)
                    return false;
                left -= chunk;
                lsn += 16;
                jpSector += 16;
            }
            return true;
        };

        std::vector<uint8_t> clips;
        bool tableOk = game(s.us.ans + uint32_t(kClipTableOffset / kSector), clips, sectorsFor(kClipTableBytes) * kSector, false) &&
                       std::memcmp(clips.data(), s.jp.clips.data(), kClipTableBytes) == 0;
        uint32_t goodClips = 0;
        for (uint32_t i = 0; tableOk && i < kClips; ++i)
        {
            const uint32_t start = le16(&clips[4 + 4 * i]);
            goodClips += driver(s.us.cns + start, uint64_t(s.jp.cns) + start, le16(&clips[6 + 4 * i]) * 16u);
        }

        std::vector<uint8_t> tables;
        uint32_t goodSpeeches = 0;
        bool maximaOk = false;
        if (game(s.us.ans + uint32_t(kSpeechOffset / kSector), tables, kSpeechBytes, false))
        {
            maximaOk = std::memcmp(&tables[kGroupMax], &s.jp.speech[kGroupMax], kGroupMaxBytes) == 0;
            size_t n = 0;
            for (int g = 0; g < kGroups; ++g)
                for (uint32_t k = 0; k < kSpeechTables[g].count; ++k, ++n)
                {
                    const uint8_t *e = &tables[kSpeechTables[g].offset + 8 * k];
                    const uint32_t lsn = s.us.ans + s.us.speechBase + s.us.groupStart[g] + le32(e); // 32-bit, as the game adds
                    const Speech &t = s.jp.speeches[n];
                    goodSpeeches += le32(e + 4) == t.bytes && driver(lsn, uint64_t(s.jp.ans) + t.start, t.bytes);
                }
        }

        // Movies, as the EE streams them: 16 sectors at a time over the US movie's sectors.
        uint32_t goodMovies = 0;
        for (const Movie &m : kMovies)
        {
            const uint32_t first = (m.file ? s.us.cns : s.us.ans) + m.usStart;
            const uint64_t japanese = uint64_t(m.file ? s.jp.cns : s.jp.ans) + m.jpStart;
            bool ok = true;
            for (uint32_t at = 0; ok && at < m.usSectors; at += 16)
            {
                const uint32_t n = std::min<uint32_t>(16, m.usSectors - at);
                ok = game(first + at, got, n * kSector, false);
                for (uint32_t i = 0; ok && i < n; ++i)
                {
                    uint32_t j = at + i;
                    if (m.jpSectors > m.usSectors && j + kMovieTail >= m.usSectors)
                        j += m.jpSectors - m.usSectors;
                    if (j < m.jpSectors)
                        ok = readAt(jp, (japanese + j) * kSector, want.data(), kSector) &&
                             std::memcmp(&got[i * kSector], want.data(), kSector) == 0;
                }
            }
            goodMovies += ok;
        }

        // Left alone: the IOP's reads of other sound, and the EE's reads past the last movie it swaps.
        std::vector<uint8_t> raw(kSector);
        const uint32_t music = s.us.ans + s.us.speechBase - 4096;
        const bool otherOk = game(music, got, kSector, true) && readAt(us, music * kSector, raw.data(), kSector) && got == raw;

        const uint32_t movies = uint32_t(std::size(kMovies));
        std::cout << "[voice] check: clip table " << (tableOk ? "ok" : "WRONG") << ", clips " << goodClips << " of " << kClips
                  << ", speeches " << goodSpeeches << " of " << kSpeeches << " (group maxima " << (maximaOk ? "ok" : "WRONG") << ")" << ", movies " << goodMovies << " of " << movies
                  << ", other sound " << (otherOk ? "unchanged" : "CHANGED") << std::endl;
        return tableOk && maximaOk && otherOk && goodClips == kClips && goodSpeeches == kSpeeches && goodMovies == movies ? 0 : 1;
    }
}
