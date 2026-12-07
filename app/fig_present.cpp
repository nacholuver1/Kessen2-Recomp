// EXPERIMENTAL live in-between pictures: see fig_present.h.
#include "fig_present.h"
#include "fig_frame_group.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace kessen2::figpresent
{
    namespace
    {
        std::atomic<Mid *> g_box{nullptr};

        constexpr size_t kSetupMax = 4096;    // the battle set-up is 22 packets / 704 bytes

        // The PATH3 packets since the last flip, and the last complete set-up per colour buffer (FBP 0 or other).
        struct Setup
        {
            std::vector<uint8_t> bytes;
            std::vector<uint32_t> sizes;
            uint32_t fbp = ~0u;
            bool tooBig = false;
            void clear()
            {
                bytes.clear();
                sizes.clear();
                fbp = ~0u;
                tooBig = false;
            }
        };
        // Game thread only from here on, except g_cur and g_livePackets (the VU1 worker sends through the same hook).
        Setup g_cur, g_set[2];
        std::mutex g_setupLock; // g_cur: the VU1 worker can flush PATH3 too (MSKPATH3 unmask)
        std::atomic<uint32_t> g_livePackets{0}; // live GIF packets since the last flip vsync

        figgroup::FlipTracker g_tracker; // the same count the VU1 worker stamps sends with
        uint32_t g_sinceFlip = 0, g_goodGaps = 0;

        struct Counts
        {
            uint64_t vsyncs = 0, flips = 0, mids = 0, dropped = 0, noMid = 0, stale = 0, notQuiet = 0, busy = 0,
                     noSetup = 0, realPending = 0;
            double injectMsMax = 0;
        } g_n;

        int64_t displayed(const uint8_t *regs)
        {
            uint64_t pmode, fb1, fb2;
            std::memcpy(&pmode, regs + 0x000, 8);
            std::memcpy(&fb1, regs + 0x070, 8);
            std::memcpy(&fb2, regs + 0x090, 8);
            if (pmode & 2u)
                return static_cast<int64_t>(fb2 & 0x1FFu);
            if (pmode & 1u)
                return static_cast<int64_t>(fb1 & 0x1FFu);
            return -1;
        }

        // FRAME_1 (register 0x4C) written by an A+D packet: the colour buffer the set-up draws into.
        void findFrame(const uint8_t *p, uint32_t bytes)
        {
            if (bytes < 32u)
                return;
            uint64_t lo, regs;
            std::memcpy(&lo, p, 8);
            std::memcpy(&regs, p + 8, 8);
            if (((lo >> 58) & 3u) != 0u || (lo >> 60) != 1u || (regs & 15u) != 14u)
                return;
            const uint32_t n = static_cast<uint32_t>(lo & 0x7FFFu);
            for (uint32_t i = 0; i < n && 32u + i * 16u <= bytes; ++i)
                if (p[16u + i * 16u + 8u] == 0x4Cu)
                    g_cur.fbp = static_cast<uint32_t>(p[16u + i * 16u] | ((p[17u + i * 16u] & 1u) << 8));
        }

        void keepSetup()
        {
            if (g_cur.fbp != ~0u && !g_cur.tooBig)
                g_set[g_cur.fbp == 0u ? 0 : 1] = g_cur;
        }

        void report()
        {
            if (g_n.vsyncs % 300u != 0u)
                return;
            std::fprintf(stderr,
                         "[figpresent] vsync=%llu flips=%llu shown in-between=%llu dropped=%llu | held: no "
                         "in-between=%llu wrong frame=%llu next frame already started=%llu worker busy=%llu no set-up=%llu real frame not presented=%llu | "
                         "inject_ms_max=%.2f\n",
                         (unsigned long long)g_n.vsyncs, (unsigned long long)g_n.flips,
                         (unsigned long long)g_n.mids, (unsigned long long)g_n.dropped, (unsigned long long)g_n.noMid,
                         (unsigned long long)g_n.stale, (unsigned long long)g_n.notQuiet, (unsigned long long)g_n.busy,
                         (unsigned long long)g_n.noSetup, (unsigned long long)g_n.realPending, g_n.injectMsMax);
            g_n.injectMsMax = 0;
        }

        // At the middle vsync of the displayed frame N: draw the in-between of N toward N+1 into N's own buffer (N+1 is
        // already in the other one; N+2 clears this one before drawing) and present it. True = presented.
        bool inject(const Host &host, const uint8_t *regs, int field)
        {
            std::unique_ptr<Mid> mid(g_box.exchange(nullptr, std::memory_order_acq_rel));
            const int64_t fbp = displayed(regs);
            const Setup &set = g_set[fbp == 0 ? 0 : 1];
            // At the flip that showed N (count F), N's send was queued at F-2 and N+1's at F-1.
            bool shown = false;
            if (!mid)
                ++g_n.noMid;
            else if (mid->frame + 2u != g_tracker.flips())
                ++g_n.stale;
            else if (!host.workerIdle()) // before the counter: a job ending between the two reads is then counted
                ++g_n.busy;
            else if (g_livePackets.load(std::memory_order_acquire) != 0u)
                ++g_n.notQuiet;
            else if (host.realPending())
                ++g_n.realPending; // the normal path retries the real frame instead
            else if (fbp < 0 || set.fbp != static_cast<uint32_t>(fbp))
                ++g_n.noSetup;
            else
            {
                const auto t0 = std::chrono::steady_clock::now();
                uint32_t off = 0;
                for (uint32_t size : set.sizes)
                {
                    host.transfer(3, set.bytes.data() + off, size);
                    off += size;
                }
                for (const Mid::Packet &p : mid->packets)
                    host.transfer(p.path, mid->bytes.data() + p.offset, p.size);
                shown = host.present(field);
                if (shown)
                    ++g_n.mids;
                else
                    ++g_n.dropped;
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (ms > g_n.injectMsMax)
                    g_n.injectMsMax = ms;
            }
            return shown;
        }
    }

    bool on()
    {
        static const bool v = []
        {
            const char *e = std::getenv("K2_FIG_PRESENT");
            return e && *e == '1';
        }();
        return v;
    }

    void publish(std::unique_ptr<Mid> mid)
    {
        delete g_box.exchange(mid.release(), std::memory_order_acq_rel);
    }

    void onPacket(int path, const uint8_t *data, uint32_t bytes)
    {
        g_livePackets.fetch_add(1u, std::memory_order_release);
        if (path != 3)
            return;
        std::lock_guard<std::mutex> lock(g_setupLock);
        if (g_cur.bytes.size() + bytes > kSetupMax)
        {
            g_cur.tooBig = true;
            return;
        }
        findFrame(data, bytes);
        g_cur.bytes.insert(g_cur.bytes.end(), data, data + bytes);
        g_cur.sizes.push_back(bytes);
    }

    bool onVsync(const Host &host, const uint8_t *privRegs, int field)
    {
        ++g_n.vsyncs;
        report();
        uint64_t pmode, fb1, fb2;
        std::memcpy(&pmode, privRegs + 0x000, 8);
        std::memcpy(&fb1, privRegs + 0x070, 8);
        std::memcpy(&fb2, privRegs + 0x090, 8);
        ++g_sinceFlip;
        if (g_tracker.onVsync(pmode, fb1, fb2))
        {
            ++g_n.flips;
            g_goodGaps = g_sinceFlip == 2u ? g_goodGaps + 1u : 0u;
            g_sinceFlip = 0;
            {
                std::lock_guard<std::mutex> lock(g_setupLock);
                keepSetup();
                g_cur.clear();
            }
            g_livePackets.store(0u, std::memory_order_release);
            return false; // the normal path presents the real frame, undelayed
        }
        // Only after two 2-vsync frames in a row (not in menus, movies, loading or slow frames).
        return g_sinceFlip == 1u && g_goodGaps >= 2u && inject(host, privRegs, field);
    }
}
