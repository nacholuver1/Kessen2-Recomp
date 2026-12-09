// Call probes: --probe 0xADDR[,0xADDR...] wraps recompiled functions to count and log their
// calls (arguments on entry, v0 on return). Diagnostics only: nothing is installed unless
// --probe is given, and a probe never changes guest state.
#include "probes.h"

#include "frame_stats.h"

#include "ps2_runtime.h"

#include <array>
#include <atomic>
#include <iostream>
#include <cstdlib>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr int kMaxProbes = 16;
    // Calls logged in full before thinning to powers of two; PS2X_PROBE_LOG_FIRST=N raises it
    // (for rare calls whose exact order matters, e.g. the CD library in a file loader).
    uint64_t logFirst()
    {
        static const uint64_t value = []
        {
            const char *v = std::getenv("PS2X_PROBE_LOG_FIRST");
            return v != nullptr ? std::strtoull(v, nullptr, 10) : 12ull;
        }();
        return value;
    }

    struct Probe
    {
        uint32_t address = 0;
        PS2Runtime::RecompiledFunction original = nullptr;
        std::atomic<uint64_t> calls{0};
        std::atomic<uint64_t> returns{0};
        std::atomic<uint32_t> lastV0{0};
    };
    std::array<Probe, kMaxProbes> g_probes;
    int g_probeCount = 0;
    std::vector<uint32_t> g_requested;

    // Upper 32 bits of a 64-bit GPR: soft-float doubles travel in one 64-bit register.
    uint32_t hiWord(const R5900Context *ctx, int reg)
    {
        return reg == 0 ? 0u : static_cast<uint32_t>(_mm_extract_epi32(ctx->r[reg], 1));
    }

    bool shouldLog(uint64_t n)
    {
        return n <= logFirst() || (n & (n - 1u)) == 0u;
    }

    template <int Slot>
    void trampoline(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        Probe &p = g_probes[Slot];
        const uint64_t n = p.calls.fetch_add(1, std::memory_order_relaxed) + 1u;
        const uint32_t ra = getRegU32(ctx, 31);
        if (shouldLog(n))
        {
            std::ostringstream o;
            o << "[probe] 0x" << std::hex << p.address << " call#" << std::dec << n << " frame=" << kessen2::frameStatsCurrentFrame() << std::hex
              << " a0=0x" << getRegU32(ctx, 4) << " a1=0x" << getRegU32(ctx, 5)
              << " a0hi=0x" << hiWord(ctx, 4) << " a1hi=0x" << hiWord(ctx, 5)
              << " a2=0x" << getRegU32(ctx, 6) << " a3=0x" << getRegU32(ctx, 7) << " ra=0x" << ra << "\n";
            std::cout << o.str() << std::flush;
        }
        p.original(rdram, ctx, runtime); // may not return here if the guest thread blocks
        // Only a plain return (pc back at the caller) carries a result in v0.
        if (ctx->pc == ra)
        {
            const uint32_t v0 = getRegU32(ctx, 2);
            p.returns.fetch_add(1, std::memory_order_relaxed);
            p.lastV0.store(v0, std::memory_order_relaxed);
            if (shouldLog(n))
            {
                std::ostringstream o;
                o << "[probe] 0x" << std::hex << p.address << " ret#" << std::dec << n << std::hex << " v0=0x" << v0
                  << " v0hi=0x" << hiWord(ctx, 2) << "\n";
                std::cout << o.str() << std::flush;
            }
        }
    }

    template <int... S>
    constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(S)> makeTable(std::integer_sequence<int, S...>)
    {
        return {&trampoline<S>...};
    }
    constexpr auto kTrampolines = makeTable(std::make_integer_sequence<int, kMaxProbes>{});
}

namespace kessen2
{
    bool requestProbes(const std::string &list)
    {
        size_t pos = 0;
        while (pos < list.size())
        {
            const size_t comma = list.find(',', pos);
            const std::string item = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            char *end = nullptr;
            const unsigned long value = std::strtoul(item.c_str(), &end, 16);
            if (item.empty() || end == item.c_str() || *end != '\0' || value > 0xFFFFFFFFul ||
                g_requested.size() >= static_cast<size_t>(kMaxProbes))
            {
                return false;
            }
            g_requested.push_back(static_cast<uint32_t>(value));
            if (comma == std::string::npos)
            {
                break;
            }
            pos = comma + 1;
        }
        return !g_requested.empty();
    }

    void installProbes(PS2Runtime &runtime)
    {
        for (const uint32_t address : g_requested)
        {
            Probe &p = g_probes[g_probeCount];
            p.address = address;
            p.original = runtime.hasFunction(address) ? runtime.lookupFunction(address) : nullptr;
            if (!p.original || !runtime.replaceFunction(address, kTrampolines[g_probeCount]))
            {
                std::cout << "[probe] 0x" << std::hex << address << std::dec << " has no recompiled function: not installed" << std::endl;
                continue;
            }
            std::cout << "[probe] 0x" << std::hex << address << std::dec << " installed" << std::endl;
            ++g_probeCount;
        }
    }

    int probeSnapshot(uint64_t *calls, uint32_t *addresses)
    {
        for (int i = 0; i < g_probeCount; ++i)
        {
            calls[i] = g_probes[i].calls.load(std::memory_order_relaxed);
            if (addresses)
                addresses[i] = g_probes[i].address;
        }
        return g_probeCount;
    }

    void printProbeTotals()
    {
        for (int i = 0; i < g_probeCount; ++i)
        {
            const Probe &p = g_probes[i];
            std::cout << "[probe] 0x" << std::hex << p.address << std::dec << " total calls=" << p.calls.load()
                      << " returns=" << p.returns.load() << std::hex << " last_v0=0x" << p.lastV0.load() << std::dec << std::endl;
        }
    }
}
