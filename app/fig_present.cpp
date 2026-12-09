// EXPERIMENTAL live in-between pictures: see fig_present.h.
#include "fig_present.h"
#include "fig_frame_group.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace kessen2::figpresent
{
    namespace
    {
        std::atomic<Mid *> g_box{nullptr};
        std::atomic<uint64_t> g_shownTotal{0};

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
        std::atomic<uint32_t> g_livePath3{0};   // of those, PATH3: the game sends it only as a frame's set-up
        std::atomic<uint64_t> g_sendStamp{0};   // flip count of the newest queued VIF1 send
        // The colour buffer live packets draw into: the last PATH3 FRAME write (PATH1/2 never write FRAME in the traces).
        std::atomic<uint32_t> g_liveFbp{~0u};
        // Safety counters: live PATH1/2 packets after an in-between with no new set-up first would draw into the
        // displayed buffer (must stay 0); kept set-ups that are not the 22 register packets.
        std::atomic<bool> g_injectedOpen{false};
        std::atomic<uint64_t> g_stray{0};
        uint64_t g_oddSetup = 0, g_margin[6] = {}; // margin: shown pictures by ms ready before use <1 <2 <4 <8 <16 more

        // K2_FIG_EVENTS=<file>: one line per attempt and per resolved frame, to match defects seen on video.
        FILE *events()
        {
            static FILE *f = []() -> FILE *
            {
                const char *p = std::getenv("K2_FIG_EVENTS");
                FILE *h = p && *p ? std::fopen(p, "w") : nullptr;
                if (h)
                    std::fprintf(h, "# I unix_ms vsync frame outcome tail ready_ms_before | R frame reason\n");
                else if (p && *p)
                    std::fprintf(stderr, "[figpresent] cannot write K2_FIG_EVENTS file\n");
                return h;
            }();
            return f;
        }

        // K2_FIG_TAIL_OK=1 (experimental, off by default): packets after a flip are the tail of the frame sent before it
        // (other buffer) if no send was queued since the flip and no set-up (PATH3) arrived; then they do not refuse.
        bool tailOk()
        {
            static const bool v = []
            {
                const char *e = std::getenv("K2_FIG_TAIL_OK");
                const bool on = e && *e == '1';
                if (on)
                    std::fprintf(stderr, "[figtail] on: the tail of the previous frame no longer refuses an in-between\n");
                return on;
            }();
            return v;
        }

        figgroup::FlipTracker g_tracker; // the same count the VU1 worker stamps sends with
        uint32_t g_sinceFlip = 0, g_goodGaps = 0;

        struct Counts
        {
            uint64_t vsyncs = 0, flips = 0, mids = 0, dropped = 0, noMid = 0, stale = 0, notQuiet = 0, busy = 0,
                     noSetup = 0, realPending = 0,
                     tailOnly = 0, tailShown = 0; // frames the old rule refuses and the new one does not; of those, shown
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
                {
                    g_cur.fbp = static_cast<uint32_t>(p[16u + i * 16u] | ((p[17u + i * 16u] & 1u) << 8));
                    g_liveFbp.store(g_cur.fbp, std::memory_order_release);
                    g_injectedOpen.store(false, std::memory_order_release);
                }
        }

        void keepSetup()
        {
            if (g_cur.fbp != ~0u && (g_cur.tooBig || g_cur.sizes.size() != 22u || g_cur.bytes.size() != 704u))
                ++g_oddSetup;
            if (g_cur.fbp != ~0u && !g_cur.tooBig)
                g_set[g_cur.fbp == 0u ? 0 : 1] = g_cur;
        }

        // How late is a missed in-between? For a frame with none at its middle vsync: was it ready before the next live
        // packet (the next frame starting to draw into that buffer), after it, or not at all by the next middle vsync?
        uint64_t nowNs()
        {
            return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                             std::chrono::steady_clock::now().time_since_epoch())
                                             .count());
        }
        struct Ready
        {
            std::atomic<uint64_t> frame{~0ull}, ns{0};
        } g_ready[64];
        std::atomic<bool> g_armed{false};
        std::atomic<uint64_t> g_firstNs{0}; // first live packet after the missed middle vsync
        uint64_t g_missFrame = ~0ull, g_missNs = 0;
        struct Late
        {
            uint64_t inTime = 0, after = 0, never = 0, bucket[5] = {}; // bucket: in-time ones by ms late <2 <4 <8 <16 more
            double startMsSum = 0;
            uint64_t starts = 0;
        } g_late;

        void resolveMiss()
        {
            if (g_missFrame == ~0ull)
                return;
            g_armed.store(false);
            const uint64_t first = g_firstNs.load();
            if (first != 0u)
            {
                g_late.startMsSum += (first - g_missNs) / 1e6;
                ++g_late.starts;
            }
            const Ready &r = g_ready[g_missFrame % 64u];
            if (r.frame.load(std::memory_order_acquire) != g_missFrame)
                ++g_late.never;
            else if (const uint64_t t = r.ns.load(); first != 0u && t >= first)
                ++g_late.after;
            else
            {
                ++g_late.inTime;
                const double ms = t > g_missNs ? (t - g_missNs) / 1e6 : 0.0;
                ++g_late.bucket[ms < 2 ? 0 : ms < 4 ? 1 : ms < 8 ? 2 : ms < 16 ? 3 : 4];
            }
            g_missFrame = ~0ull;
        }

        // One character per game frame, printed with the report: M shown, b worker busy,
        // q next frame already drawing, t live target is the buffer on screen, r real frame not presented, u no set-up, d present dropped, . not attempted.
        // A miss (n or s) is replaced by that frame's reason: c w h x from the worker, L finished too late, ? no
        // candidate. Written 5 flips later, so a late reason is in.
        std::string g_seq;
        std::atomic<uint64_t> g_why[64]; // frame << 8 | reason
        char g_out[64];                  // outcome by frame, game thread
        char g_outcome = '.';
        uint64_t g_midNs[64];  // when frame's middle vsync ran
        struct MidAt
        {
            std::atomic<uint64_t> frame{~0ull}, ns{0};
        } g_midAt[64]; // the same, for other threads (middleVsyncNs)
        std::string g_lateList; // ms past it, one value per L in g_seq, same order
        void setWhy(uint64_t frame, char why)
        {
            g_why[frame % 64u].store(frame << 8 | static_cast<unsigned char>(why), std::memory_order_release);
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
            std::fprintf(stderr,
                         "[figlate] ready before the next frame drew=%llu (ms late <2:%llu <4:%llu <8:%llu <16:%llu more:%llu) "
                         "ready after=%llu not ready=%llu | next frame starts %.2f ms after the middle vsync (n=%llu)\n",
                         (unsigned long long)g_late.inTime, (unsigned long long)g_late.bucket[0],
                         (unsigned long long)g_late.bucket[1], (unsigned long long)g_late.bucket[2],
                         (unsigned long long)g_late.bucket[3], (unsigned long long)g_late.bucket[4],
                         (unsigned long long)g_late.after, (unsigned long long)g_late.never,
                         g_late.starts ? g_late.startMsSum / g_late.starts : 0.0, (unsigned long long)g_late.starts);
            std::fprintf(stderr, "[figtail] rule=%s tail-only frames=%llu shown=%llu\n", tailOk() ? "new" : "old",
                         (unsigned long long)g_n.tailOnly, (unsigned long long)g_n.tailShown);
            std::fprintf(stderr,
                         "[figsafe] packets after an in-between without a set-up=%llu odd set-ups=%llu | shown ready ms before use <1:%llu "
                         "<2:%llu <4:%llu <8:%llu <16:%llu more:%llu\n",
                         (unsigned long long)g_stray.load(), (unsigned long long)g_oddSetup, (unsigned long long)g_margin[0],
                         (unsigned long long)g_margin[1], (unsigned long long)g_margin[2], (unsigned long long)g_margin[3],
                         (unsigned long long)g_margin[4], (unsigned long long)g_margin[5]);
            if (events())
                std::fflush(events());
            std::fprintf(stderr, "[figseq] %s\n", g_seq.c_str());
            std::fprintf(stderr, "[figms]%s\n", g_lateList.c_str());
            g_lateList.clear();
            g_seq.clear();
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
            double margin = -1.0;
            resolveMiss();
            g_midNs[(g_tracker.flips() - 2u) % 64u] = nowNs();
            if (!mid || mid->frame + 2u != g_tracker.flips())
            {
                g_missFrame = g_tracker.flips() - 2u;
                g_missNs = nowNs();
                g_firstNs.store(0u);
                g_armed.store(true);
            }
            g_outcome = !mid ? 'n' : 's'; // overwritten below when the checks get further
            bool tail = false; // packets since the flip, all from the frame sent before it
            if (!mid)
                ++g_n.noMid;
            else if (mid->frame + 2u != g_tracker.flips())
                ++g_n.stale;
            else if (!host.workerIdle()) // before the counter: a job ending between the two reads is then counted
                ++g_n.busy, g_outcome = 'b';
            else if (g_livePackets.load(std::memory_order_acquire) != 0u &&
                     !(tail = g_livePath3.load(std::memory_order_acquire) == 0u &&
                              g_sendStamp.load(std::memory_order_acquire) < g_tracker.flips()))
                ++g_n.notQuiet, g_outcome = 'q'; // something newer than the flip: refused under both rules
            else if (tail && fbp == static_cast<int64_t>(g_liveFbp.load(std::memory_order_acquire)))
                ++g_n.notQuiet, g_outcome = 't'; // the live drawing target is the buffer on screen
            else if (tail && (++g_n.tailOnly, !tailOk()))
                ++g_n.notQuiet, g_outcome = 'q';
            else if (tail ? !host.realShown() : host.realPending()) // a tail leaves packets pending by itself
                ++g_n.realPending, g_outcome = 'r'; // the normal path retries the real frame instead
            else if (fbp < 0 || set.fbp != static_cast<uint32_t>(fbp))
                ++g_n.noSetup, g_outcome = 'u';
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
                g_injectedOpen.store(true, std::memory_order_release); // GS now points at the displayed buffer
                if (const Ready &r = g_ready[mid->frame % 64u]; shown && r.frame.load(std::memory_order_acquire) == mid->frame)
                {
                    margin = (static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t0.time_since_epoch()).count()) -
                              static_cast<double>(r.ns.load())) / 1e6;
                    ++g_margin[margin < 1 ? 0 : margin < 2 ? 1 : margin < 4 ? 2 : margin < 8 ? 3 : margin < 16 ? 4 : 5];
                }
                g_outcome = shown ? 'M' : 'd';
                if (shown)
                    ++g_n.mids, g_n.tailShown += tail, g_shownTotal.fetch_add(1u, std::memory_order_relaxed);
                else
                    ++g_n.dropped;
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (ms > g_n.injectMsMax)
                    g_n.injectMsMax = ms;
            }
            if (FILE *h = events())
                std::fprintf(h, "I %lld %llu %llu %c %d %.2f\n",
                             static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                        std::chrono::system_clock::now().time_since_epoch())
                                                        .count()),
                             (unsigned long long)g_n.vsyncs, (unsigned long long)(g_tracker.flips() - 2u), g_outcome, tail ? 1 : 0, margin);
            return shown;
        }
    }

    uint64_t shownCount()
    {
        return g_shownTotal.load(std::memory_order_relaxed);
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

    uint64_t middleVsyncNs(uint64_t frame)
    {
        const MidAt &m = g_midAt[frame % 64u];
        if (m.frame.load(std::memory_order_acquire) != frame)
            return 0u;
        const uint64_t ns = m.ns.load(std::memory_order_acquire);
        return m.frame.load(std::memory_order_acquire) == frame ? ns : 0u;
    }

    void note(uint64_t frame, char why)
    {
        setWhy(frame, why);
    }

    void publish(std::unique_ptr<Mid> mid)
    {
        setWhy(mid->frame, 'L');
        Ready &r = g_ready[mid->frame % 64u];
        r.ns.store(nowNs());
        r.frame.store(mid->frame, std::memory_order_release);
        delete g_box.exchange(mid.release(), std::memory_order_acq_rel);
    }

    void sendQueued(uint64_t stamp)
    {
        g_sendStamp.store(stamp, std::memory_order_release);
    }

    void onPacket(int path, const uint8_t *data, uint32_t bytes)
    {
        // After an in-between the GS points at the displayed buffer until a FRAME write: PATH1/2 packets until then,
        // and PATH3 packets other than single register writes, would draw there. findFrame closes the window.
        if (g_injectedOpen.load(std::memory_order_acquire) && (path != 3 || bytes != 32u))
            g_stray.fetch_add(1u, std::memory_order_relaxed);
        if (path == 3)
            g_livePath3.fetch_add(1u, std::memory_order_release); // before the total: a seen packet is classed
        g_livePackets.fetch_add(1u, std::memory_order_release);
        if (g_armed.load(std::memory_order_relaxed) && g_armed.exchange(false))
            g_firstNs.store(nowNs());
        if (path != 3)
            return;
        std::lock_guard<std::mutex> lock(g_setupLock);
        findFrame(data, bytes); // before the size limit: the live target must never go stale
        if (g_cur.bytes.size() + bytes > kSetupMax)
        {
            g_cur.tooBig = true;
            return;
        }
        g_cur.bytes.insert(g_cur.bytes.end(), data, data + bytes);
        g_cur.sizes.push_back(bytes);
    }

    bool onVsync(const Host &host, const uint8_t *privRegs, int field)
    {
        ++g_n.vsyncs;
        report();
        static uint64_t strayPrinted = 0;
        if (const uint64_t s = g_stray.load(std::memory_order_relaxed); s != strayPrinted)
        {
            strayPrinted = s;
            std::fprintf(stderr, "[figsafe] STRAY: vsync %llu, packets after an in-between without a set-up=%llu\n",
                         (unsigned long long)g_n.vsyncs, (unsigned long long)s);
        }
        uint64_t pmode, fb1, fb2;
        std::memcpy(&pmode, privRegs + 0x000, 8);
        std::memcpy(&fb1, privRegs + 0x070, 8);
        std::memcpy(&fb2, privRegs + 0x090, 8);
        ++g_sinceFlip;
        if (g_tracker.onVsync(pmode, fb1, fb2))
        {
            ++g_n.flips;
            if (const uint64_t f = g_tracker.flips(); f >= 8u)
            {
                g_out[(f - 3u) % 64u] = g_outcome; // the last middle vsync ran at flip count f - 1, for frame f - 3
                const uint64_t old = f - 7u;
                char c = g_out[old % 64u];
                if (c == 'n' || c == 's')
                {
                    const uint64_t why = g_why[old % 64u].load(std::memory_order_acquire);
                    c = (why >> 8) == old ? static_cast<char>(why & 0xFFu) : '?';
                }
                if (c == 'L')
                {
                    const Ready &r = g_ready[old % 64u];
                    char ms[24];
                    std::snprintf(ms, sizeof ms, " %.2f",
                                  r.frame.load(std::memory_order_acquire) == old ? (static_cast<double>(r.ns.load()) - static_cast<double>(g_midNs[old % 64u])) / 1e6 : -999.0);
                    g_lateList += ms;
                }
                g_seq += c;
                if (FILE *h = events())
                    std::fprintf(h, "R %llu %c\n", (unsigned long long)old, c ? c : '-');
            }
            g_outcome = '.';
            g_goodGaps = g_sinceFlip == 2u ? g_goodGaps + 1u : 0u;
            g_sinceFlip = 0;
            {
                std::lock_guard<std::mutex> lock(g_setupLock);
                keepSetup();
                g_cur.clear();
            }
            g_livePath3.store(0u, std::memory_order_release); // first: a packet between the two is lost, not misclassed
            g_livePackets.store(0u, std::memory_order_release);
            return false; // the normal path presents the real frame, undelayed
        }
        // Recorded for every middle vsync, attempted or not: slow frames are the ones the timing is for.
        if (g_sinceFlip == 1u && g_tracker.flips() >= 2u)
        {
            const uint64_t frame = g_tracker.flips() - 2u;
            MidAt &m = g_midAt[frame % 64u];
            m.frame.store(~0ull, std::memory_order_release);
            m.ns.store(nowNs(), std::memory_order_release);
            m.frame.store(frame, std::memory_order_release);
        }
        // Only after two 2-vsync frames in a row (not in menus, movies, loading or slow frames).
        return g_sinceFlip == 1u && g_goodGaps >= 2u && inject(host, privRegs, field);
    }
}
