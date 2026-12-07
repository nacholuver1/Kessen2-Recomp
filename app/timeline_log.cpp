// K2_TIMELINE event log (stage 4 plan C); see timeline_log.h.
#include "timeline_log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace kessen2::tlog
{
    namespace
    {
        struct Rec
        {
            uint64_t t;
            uint8_t type, pad0;
            uint16_t kind;
            uint32_t a;
            uint64_t b, c;
        };
        static_assert(sizeof(Rec) == 32, "32-byte records");

        struct Log
        {
            FILE *file = nullptr;
            std::mutex mutex; // leaf lock: held only to append or swap
            std::vector<Rec> pending;
            Log()
            {
                const char *p = std::getenv("K2_TIMELINE");
                if (p == nullptr || *p == '\0')
                    return;
                file = std::fopen(p, "wb");
                std::fprintf(stderr, "[timeline] %s %s\n", file ? "recording to" : "could not open", p);
                pending.reserve(8192);
            }
            ~Log()
            {
                write();
                if (file)
                    std::fclose(file);
            }
            void write()
            {
                if (!file)
                    return;
                std::vector<Rec> out;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    out.swap(pending);
                    pending.reserve(8192);
                }
                if (!out.empty())
                {
                    std::fwrite(out.data(), sizeof(Rec), out.size(), file);
                    std::fflush(file);
                }
            }
        };
        Log &log()
        {
            static Log l;
            return l;
        }
    }

    bool on()
    {
        static const bool enabled = log().file != nullptr;
        return enabled;
    }

    uint64_t now()
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    void add(char type, uint32_t kind, uint32_t a, uint64_t b, uint64_t c, uint64_t tNs)
    {
        if (!on())
            return;
        Rec r{tNs ? tNs : now(), static_cast<uint8_t>(type), 0, static_cast<uint16_t>(kind), a, b, c};
        Log &l = log();
        std::lock_guard<std::mutex> lock(l.mutex);
        l.pending.push_back(r);
    }

    namespace
    {
        std::atomic<uint64_t> g_frame{0};
    }

    void release(uint32_t vsyncTick)
    {
        if (!on())
            return;
        const uint64_t f = g_frame.fetch_add(1u, std::memory_order_relaxed) + 1u;
        add('R', 0, vsyncTick, f, 0);
        flushIfBig();
    }

    void ready(uint32_t vsyncTick)
    {
        static uint64_t lastReady = ~0ull; // game thread only: the first busy poll after a release
        const uint64_t f = g_frame.load(std::memory_order_relaxed);
        if (on() && f != lastReady)
        {
            lastReady = f;
            add('Y', 0, vsyncTick, f, 0);
        }
    }

    uint64_t frame()
    {
        return g_frame.load(std::memory_order_relaxed);
    }

    void flushIfBig()
    {
        if (!on())
            return;
        Log &l = log();
        {
            std::lock_guard<std::mutex> lock(l.mutex);
            if (l.pending.size() < 4096u)
                return;
        }
        l.write();
    }
}
