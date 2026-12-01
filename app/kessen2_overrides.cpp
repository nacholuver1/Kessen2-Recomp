// Kessen II (SLUS-20275) runtime overrides: host-side replacements for specific guest functions,
// keyed by address and applied only when the boot ELF matches (name, entry, CRC32).
//
// Rule: an override must behave like the guest code it replaces. Addresses, no game code.
#include "kessen2_overrides.h"
#include "frame_stats.h"

#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/ps2_memory.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>

void ps2SetDisplayAspect(float aspect); // PS2Recomp fork, ps2_runtime.cpp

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
            if (busy != 0u)
                kessen2::frameStatsReady(); // the frame's work is done (first such poll after a release)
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
                kessen2::frameStatsRelease();
                const uint64_t vsync = runtime->memory().gs().vsyncTick.load(std::memory_order_relaxed);
                if (g_lastReleaseVsync != 0u && vsync - g_lastReleaseVsync >= 3u)
                    g_slowFrames.fetch_add(1, std::memory_order_relaxed);
                g_lastReleaseVsync = vsync;
            }
        }
        setReturnU32(ctx, busy);
        ctx->pc = returnAddress;
    }

    // Frame-rate test (2026-11-30, off by default): 0x0014D8A0 is the game's frame-interval setter. Its argument is
    // the number of VBlanks the VBlank handler skips after each frame (the game passes 1 once at graphics init:
    // 2 VBlanks a frame, 30 fps), and from it the setter also derives the game's frames-per-second and
    // seconds-per-frame values. PS2X_FRAME_INTERVAL=N replaces the argument (0 = 60 fps) and then runs the game's
    // own setter, so every value it derives stays consistent. Which game systems read those values is the test.
    constexpr uint32_t kFrameIntervalSetter = 0x0014D8A0u;
    PS2Runtime::RecompiledFunction g_frameIntervalOriginal = nullptr;
    int32_t g_frameIntervalOverride = -1;

    void frameIntervalSetter(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::cout << "[kessen2] frame interval: game asks " << getRegU32(ctx, 4) << ", using " << g_frameIntervalOverride
                  << std::endl;
        ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(g_frameIntervalOverride)); // $a0, sign-extended
        g_frameIntervalOriginal(rdram, ctx, runtime);
    }

    // Widescreen (Hor+). 0x00156F10 builds the 3D projection matrix into the matrix at $a0; its X scale
    // matrix[0][0] is 1.0 / (a float argument), and nothing after it in the function touches that element.
    // PCSX2's 16:9 patch for this game (patches.zip, SLUS-20275_53A803AF.pnach) changes the 1.0 at 0x156F84
    // to 0.75. Here the game's own function runs unchanged and the X scale is multiplied afterwards by
    // (4/3) / aspect: 0.75 for 16:9, the same value, and it can be switched without regenerating code.
    constexpr uint32_t kProjectionBuilder = 0x00156F10u;
    PS2Runtime::RecompiledFunction g_projectionOriginal = nullptr;
    float g_aspect = 4.0f / 3.0f;
    float g_xScale = 1.0f;

    void projectionBuilder(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t matrix = getRegU32(ctx, 4);
        g_projectionOriginal(rdram, ctx, runtime);
        if (uint8_t *p = getMemPtr(rdram, matrix))
        {
            float x;
            std::memcpy(&x, p, sizeof(x));
            x *= g_xScale;
            std::memcpy(p, &x, sizeof(x));
        }
    }

    void applyKessen2(PS2Runtime &runtime)
    {
        if (g_xScale != 1.0f)
        {
            g_projectionOriginal = runtime.hasFunction(kProjectionBuilder) ? runtime.lookupFunction(kProjectionBuilder) : nullptr;
            const bool ws = g_projectionOriginal && runtime.replaceFunction(kProjectionBuilder, projectionBuilder);
            std::cout << "[kessen2] widescreen: aspect " << g_aspect << ", projection X scale " << g_xScale
                      << " at 0x156F10: " << (ws ? "installed" : "FAILED") << std::endl;
        }
        const bool ok = runtime.replaceFunction(kFrameBusyGetter, frameBusyGetter);
        std::cout << "[kessen2] override frame-busy getter 0x14D960: " << (ok ? "installed" : "FAILED")
                  << (g_idleSkip.load() ? "" : " (idle skip off)") << std::endl;
        if (const char *v = std::getenv("PS2X_FRAME_INTERVAL"); v && *v)
        {
            g_frameIntervalOverride = std::atoi(v);
            g_frameIntervalOriginal = runtime.hasFunction(kFrameIntervalSetter) ? runtime.lookupFunction(kFrameIntervalSetter) : nullptr;
            const bool fi = g_frameIntervalOriginal && g_frameIntervalOverride >= 0 &&
                            runtime.replaceFunction(kFrameIntervalSetter, frameIntervalSetter);
            std::cout << "[kessen2] override frame-interval setter 0x14D8A0 = " << g_frameIntervalOverride << ": "
                      << (fi ? "installed" : "FAILED") << std::endl;
        }
    }
}

PS2_REGISTER_GAME_OVERRIDE("Kessen II (SLUS-20275)", "SLUS_202.75", 0x00100008u, 0xBAFBDE3Fu, applyKessen2)

namespace kessen2
{
    void setIdleSkip(bool enabled)
    {
        g_idleSkip.store(enabled);
    }

    void setAspect(float aspect)
    {
        g_aspect = aspect;
        g_xScale = (4.0f / 3.0f) / aspect;
        ps2SetDisplayAspect(aspect);
    }

    Stats stats()
    {
        return Stats{g_polls.load(), g_waits.load(), g_framesReleased.load(), g_slowFrames.load()};
    }
}
