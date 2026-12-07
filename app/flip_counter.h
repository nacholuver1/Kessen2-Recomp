// K2_FLIP_COUNT=1 (stage 4, work/stage4/counter_run_plan.md): counts, at the GS hook, the GIF packets that arrive in the
// first vsync interval after each display flip ("quiet first interval"), without a GS trace. A packet-arrival count
// only: it says nothing about which frame a packet belongs to, the VU1 worker queue or GS execution time.
// Same rules as work/interp/battle/figs/s6_t2.py: display = FBP of every PMODE-enabled circuit ('off' / 'split' are
// values of their own), flip = the display at a vsync differs from the one at the previous vsync, first interval = the
// packets between the flip's vsync and the next vsync, in hook arrival order.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace kessen2
{
    class FlipCounter
    {
    public:
        void onPacket(int path);
        void onVsync(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2);
        void onPresentDropped(); // the present of the vsync last counted was dropped (kzgsVsyncTry failed)
        // The pending [flip] records and the cumulative [flipcount] line, one per text line.
        std::string flush(uint64_t vsyncForLine);
        // At the end: the open last flip, the pending records, and the final line. hookVsyncs / hookPackets are the
        // GS hook's own totals (g_vsyncs, g_pathPackets), read at the same point, so the two can be compared.
        std::string finish(uint64_t hookVsyncs, const uint64_t hookPackets[4], uint64_t skippedBusy);

    private:
        struct Record
        {
            uint64_t vsync;
            uint64_t gap; // 0 = open (last flip, gap unknown)
            uint64_t first;
            int dropFlip;
            uint64_t dropMid;
        };
        void emitLocked(uint64_t gap);
        std::string summaryLocked() const;

        std::mutex m_mutex;
        uint64_t m_interval = 0; // packets since the last vsync
        uint64_t m_totals[4] = {};
        uint64_t m_vsyncs = 0;
        bool m_havePrev = false;
        int64_t m_prevDisp = 0;
        uint64_t m_lastFlip = 0; // vsync of the last flip, 0 = none yet
        bool m_firstClosed = false;
        uint64_t m_firstPackets = 0;
        int m_dropFlip = 0;
        uint64_t m_dropMid = 0;
        std::vector<Record> m_pending;
        std::vector<std::string> m_notes;
        // cumulative
        uint64_t m_flips = 0, m_gap1 = 0, m_gap2 = 0, m_qfiGap2 = 0, m_gap3p = 0, m_qfiAll = 0, m_open = 0;
        uint64_t m_hist[4] = {}; // first-interval packets: 0, 1-99, 100-9999, 10000+
        uint64_t m_dropsAtFlip = 0, m_dropsMid = 0, m_dropsBefore = 0;
        uint64_t m_off = 0, m_split = 0;
        bool m_finished = false;
    };

    namespace flipcount
    {
        bool enabled(); // K2_FLIP_COUNT=1
        void onPacket(int path);
        void onVsync(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2); // also writes the 5 s batch to stderr
        void onPresentDropped();
        std::string finish(uint64_t hookVsyncs, const uint64_t hookPackets[4], uint64_t skippedBusy);
    }
}
