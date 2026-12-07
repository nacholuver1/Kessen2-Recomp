// See flip_counter.h. The logic is fed by the GS hook (app/gs_pcsx2.cpp) in the game and by
// work/stage4/counter/flip_driver.cpp offline (from a K2_GS_TRACE file), so both use the same code.
#include "flip_counter.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kessen2
{
    namespace
    {
        constexpr int64_t kOff = -1;
        constexpr int64_t kSplit = -2;

        // The FBP shown by the enabled circuits (as s6_t2.py's display()).
        int64_t displayOf(uint64_t pmode, uint64_t fb1, uint64_t fb2)
        {
            const bool en1 = (pmode & 1u) != 0u, en2 = (pmode & 2u) != 0u;
            const int64_t f1 = static_cast<int64_t>(fb1 & 0x1FFu), f2 = static_cast<int64_t>(fb2 & 0x1FFu);
            if (en1 && en2)
                return f1 == f2 ? f1 : kSplit;
            if (en1)
                return f1;
            if (en2)
                return f2;
            return kOff;
        }
    }

    void FlipCounter::onPacket(int path)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_interval;
        ++m_totals[path & 3];
    }

    void FlipCounter::emitLocked(uint64_t gap)
    {
        const uint64_t first = m_firstPackets;
        m_pending.push_back(Record{m_lastFlip, gap, first, m_dropFlip, m_dropMid});
        ++m_flips;
        if (first == 0u)
            ++m_qfiAll;
        m_hist[first == 0u ? 0 : first < 100u ? 1 : first < 10000u ? 2 : 3]++;
        if (gap == 0u)
            ++m_open;
        else if (gap == 1u)
            ++m_gap1;
        else if (gap == 2u)
        {
            ++m_gap2;
            if (first == 0u)
                ++m_qfiGap2;
        }
        else
            ++m_gap3p;
    }

    void FlipCounter::onVsync(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint64_t n = m_interval;
        m_interval = 0;
        const uint64_t vs = ++m_vsyncs;
        const int64_t disp = displayOf(pmode, dispfb1, dispfb2);
        if (disp == kOff || disp == kSplit)
        {
            (disp == kOff ? m_off : m_split)++;
            if (m_notes.size() < 200u)
            {
                char line[96];
                std::snprintf(line, sizeof(line), "[flipdisp] v=%llu disp=%s", static_cast<unsigned long long>(vs),
                              disp == kOff ? "off" : "split");
                m_notes.emplace_back(line);
            }
        }
        if (m_lastFlip != 0u && vs == m_lastFlip + 1u)
        {
            m_firstClosed = true;
            m_firstPackets = n;
        }
        if (m_havePrev && disp != m_prevDisp)
        {
            if (m_lastFlip != 0u && m_firstClosed)
                emitLocked(vs - m_lastFlip);
            m_lastFlip = vs;
            m_firstClosed = false;
            m_firstPackets = 0;
            m_dropFlip = 0;
            m_dropMid = 0;
        }
        m_prevDisp = disp;
        m_havePrev = true;
    }

    void FlipCounter::onPresentDropped()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_lastFlip == 0u)
            ++m_dropsBefore;
        else if (m_lastFlip == m_vsyncs)
        {
            m_dropFlip = 1;
            ++m_dropsAtFlip;
        }
        else
        {
            ++m_dropMid;
            ++m_dropsMid;
        }
    }

    std::string FlipCounter::summaryLocked() const
    {
        char line[640];
        std::snprintf(line, sizeof(line),
                      "flips=%llu gap1=%llu gap2=%llu qfi_gap2=%llu gap3p=%llu open=%llu qfi_all=%llu "
                      "first_hist=%llu/%llu/%llu/%llu vsyncs=%llu path1=%llu path2=%llu path3=%llu "
                      "drop_flip=%llu drop_mid=%llu drop_before=%llu disp_off=%llu disp_split=%llu",
                      (unsigned long long)m_flips, (unsigned long long)m_gap1, (unsigned long long)m_gap2,
                      (unsigned long long)m_qfiGap2, (unsigned long long)m_gap3p, (unsigned long long)m_open,
                      (unsigned long long)m_qfiAll, (unsigned long long)m_hist[0], (unsigned long long)m_hist[1],
                      (unsigned long long)m_hist[2], (unsigned long long)m_hist[3], (unsigned long long)m_vsyncs,
                      (unsigned long long)m_totals[1], (unsigned long long)m_totals[2], (unsigned long long)m_totals[3],
                      (unsigned long long)m_dropsAtFlip, (unsigned long long)m_dropsMid,
                      (unsigned long long)m_dropsBefore, (unsigned long long)m_off, (unsigned long long)m_split);
        return line;
    }

    std::string FlipCounter::flush(uint64_t vsyncForLine)
    {
        std::vector<Record> records;
        std::vector<std::string> notes;
        std::string summary;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            records.swap(m_pending);
            notes.swap(m_notes);
            summary = summaryLocked();
        }
        std::string out;
        out.reserve(records.size() * 64u + 512u);
        char line[160];
        for (const std::string &s : notes)
            out += s + "\n";
        for (const Record &r : records)
        {
            if (r.gap)
                std::snprintf(line, sizeof(line), "[flip] v=%llu gap=%llu first=%llu drop_flip=%d drop_mid=%llu\n",
                              (unsigned long long)r.vsync, (unsigned long long)r.gap, (unsigned long long)r.first,
                              r.dropFlip, (unsigned long long)r.dropMid);
            else
                std::snprintf(line, sizeof(line), "[flip] v=%llu gap=open first=%llu drop_flip=%d drop_mid=%llu\n",
                              (unsigned long long)r.vsync, (unsigned long long)r.first, r.dropFlip,
                              (unsigned long long)r.dropMid);
            out += line;
        }
        std::snprintf(line, sizeof(line), "[flipcount] vsync=%llu ", (unsigned long long)vsyncForLine);
        out += line + summary + "\n";
        return out;
    }

    std::string FlipCounter::finish(uint64_t hookVsyncs, const uint64_t hookPackets[4], uint64_t skippedBusy)
    {
        std::string excluded;
        uint64_t after = 0, vsyncs = 0, totals[4] = {};
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_finished)
                return std::string();
            m_finished = true;
            if (m_lastFlip != 0u && m_firstClosed)
                emitLocked(0u); // open: the first interval is complete, the gap is not known
            else if (m_lastFlip != 0u)
            {
                char line[160];
                std::snprintf(line, sizeof(line),
                              "[flipcount] last flip at vsync %llu excluded: no vsync after it, its first interval is "
                              "not complete\n",
                              (unsigned long long)m_lastFlip);
                excluded = line;
            }
            after = m_interval;
            vsyncs = m_vsyncs;
            std::memcpy(totals, m_totals, sizeof(totals));
        }
        std::string out = flush(vsyncs);
        out += excluded;
        const bool match = vsyncs == hookVsyncs && totals[1] == hookPackets[1] && totals[2] == hookPackets[2] &&
                           totals[3] == hookPackets[3];
        char line[512];
        std::snprintf(line, sizeof(line),
                      "[flipcount] final counter vsyncs=%llu path1=%llu path2=%llu path3=%llu | hook vsyncs=%llu "
                      "path1=%llu path2=%llu path3=%llu | %s | packets after the last vsync (not judged)=%llu "
                      "skipped_busy=%llu",
                      (unsigned long long)vsyncs, (unsigned long long)totals[1], (unsigned long long)totals[2],
                      (unsigned long long)totals[3], (unsigned long long)hookVsyncs, (unsigned long long)hookPackets[1],
                      (unsigned long long)hookPackets[2], (unsigned long long)hookPackets[3],
                      match ? "match" : "MISMATCH", (unsigned long long)after, (unsigned long long)skippedBusy);
        out += line;
        return out;
    }

    namespace flipcount
    {
        namespace
        {
            FlipCounter g_counter;
        }

        bool enabled()
        {
            static const bool on = []
            {
                const char *v = std::getenv("K2_FLIP_COUNT");
                return v && v[0] == '1';
            }();
            return on;
        }

        void onPacket(int path)
        {
            g_counter.onPacket(path);
        }

        void onVsync(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2)
        {
            g_counter.onVsync(pmode, dispfb1, dispfb2);
            // Game thread only: the batch is written every 5 s, never one log write per flip.
            static auto last = std::chrono::steady_clock::now();
            static uint64_t calls = 0;
            ++calls;
            const auto now = std::chrono::steady_clock::now();
            if (now - last < std::chrono::seconds(5))
                return;
            last = now;
            const std::string text = g_counter.flush(calls);
            std::fwrite(text.data(), 1, text.size(), stderr);
            std::fflush(stderr);
        }

        void onPresentDropped()
        {
            g_counter.onPresentDropped();
        }

        std::string finish(uint64_t hookVsyncs, const uint64_t hookPackets[4], uint64_t skippedBusy)
        {
            return g_counter.finish(hookVsyncs, hookPackets, skippedBusy);
        }
    }
}
