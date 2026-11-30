// Kessen II (SLUS-20275) runtime overrides: host-side replacements for specific guest functions,
// keyed by address and applied only when the boot ELF matches (name, entry, CRC32).
//
// Rule: an override must behave like the guest code it replaces. Addresses, no game code.
#include "kessen2_overrides.h"

#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/ps2_memory.h"

#include <atomic>
#include <cstring>
#include <iostream>

namespace
{
    // 0x0014D960 is a two-instruction getter: it returns the "frame busy" word at gp-0x6B60.
    // The main loop at 0x0014D754 calls it in a tight loop until the VBlank handler clears the
    // word. Spinning there costs host time but few accounted EE cycles, so guest time (and with
    // it the VBlank that ends the wait) crawled: about 14 transfers/s instead of a full frame rate.
    // When the poll comes from that loop and the word is still set, the guest thread sleeps until
    // the next VBlank and then polls again: the same result the spin would reach, without the spin.
    constexpr uint32_t kFrameBusyGetter = 0x0014D960u;
    constexpr uint32_t kMainLoopPollReturn = 0x0014D75Cu; // return address of the jal at 0x14D754
    constexpr int32_t kFrameBusyGpOffset = -0x6B60;

    std::atomic<bool> g_idleSkip{true};
    std::atomic<uint64_t> g_polls{0};
    std::atomic<uint64_t> g_waits{0};
    std::atomic<uint64_t> g_framesReleased{0};
    // Frame pacing without PS2X_PERF_LOG (2026-11-30): the VBlank of the last frame release, and the frames whose
    // interval was 3 VBlanks or more (the game paces at 30 fps = 2 VBlanks a frame).
    uint64_t g_lastReleaseVsync = 0;
    std::atomic<uint64_t> g_slowFrames{0};

    uint32_t readGuestU32(const uint8_t *rdram, uint32_t address)
    {
        uint32_t value = 0;
        const uint32_t physical = address & (PS2_RAM_SIZE - 1u);
        if (physical <= PS2_RAM_SIZE - sizeof(value))
        {
            std::memcpy(&value, rdram + physical, sizeof(value));
        }
        return value;
    }

    void frameBusyGetter(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t returnAddress = getRegU32(ctx, 31);
        const uint32_t busy = readGuestU32(rdram, getRegU32(ctx, 28) + static_cast<uint32_t>(kFrameBusyGpOffset));
        if (returnAddress == kMainLoopPollReturn)
        {
            g_polls.fetch_add(1, std::memory_order_relaxed);
            if (busy != 0u && g_idleSkip.load(std::memory_order_relaxed))
            {
                g_waits.fetch_add(1, std::memory_order_relaxed);
                // Does not return: the thread blocks, and on wake-up re-enters this function
                // (pc = the getter, ra untouched) to read the word again.
                runtime->eeWaitVSyncTicks(1u, kFrameBusyGetter);
            }
            if (busy == 0u)
            {
                g_framesReleased.fetch_add(1, std::memory_order_relaxed);
                const uint64_t vsync = runtime->memory().gs().vsyncTick.load(std::memory_order_relaxed);
                if (g_lastReleaseVsync != 0u && vsync - g_lastReleaseVsync >= 3u)
                    g_slowFrames.fetch_add(1, std::memory_order_relaxed);
                g_lastReleaseVsync = vsync;
            }
        }
        setReturnU32(ctx, busy);
        ctx->pc = returnAddress;
    }

    void applyKessen2(PS2Runtime &runtime)
    {
        const bool ok = runtime.replaceFunction(kFrameBusyGetter, frameBusyGetter);
        std::cout << "[kessen2] override frame-busy getter 0x14D960: " << (ok ? "installed" : "FAILED")
                  << (g_idleSkip.load() ? "" : " (idle skip off)") << std::endl;
    }
}

PS2_REGISTER_GAME_OVERRIDE("Kessen II (SLUS-20275)", "SLUS_202.75", 0x00100008u, 0xBAFBDE3Fu, applyKessen2)

namespace kessen2
{
    void setIdleSkip(bool enabled)
    {
        g_idleSkip.store(enabled);
    }

    Stats stats()
    {
        return Stats{g_polls.load(), g_waits.load(), g_framesReleased.load(), g_slowFrames.load()};
    }
}
