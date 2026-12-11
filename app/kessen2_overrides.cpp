// Kessen II (SLUS-20275) runtime overrides: host-side replacements for specific guest functions,
// keyed by address and applied only when the boot ELF matches (name, entry, CRC32).
//
// Rule: an override must behave like the guest code it replaces. Addresses, no game code.
#include "kessen2_overrides.h"
#include "wide2d.h"
#include "overlay_manager.h"
#include "frame_stats.h"
#include "timeline_log.h"
#include "vu0_ps2.h"

#include "game_overrides.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "ps2_stubs.h"
#include "runtime/ps2_memory.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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

    void writeGuestU32(uint8_t *rdram, uint32_t address, uint32_t value)
    {
        const uint32_t physical = address & (PS2_RAM_SIZE - 1u);
        if (physical <= PS2_RAM_SIZE - sizeof(value))
            std::memcpy(rdram + physical, &value, sizeof(value));
    }

    uint32_t floatBits(float f)
    {
        uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        return u;
    }

    // Mid-run frame-rate switch (2026-12-01, frame-rate notes in docs/plan.md, off by default):
    // PS2X_FRAME_INTERVAL_AT=<vsync>[:N] writes frame interval N (default 0 = 60 fps) once, at the first frame release
    // at or after that absolute VBlank count, on the game thread between frames. It writes what the game's setter
    // 0x14D8A0 writes, with the setter's formulas: interval (gp-0x7FAC), fps = 60/(N+1) (gp-0x7FA4), seconds per
    // frame = 1/fps (gp-0x7FA0), fps^2 (gp-0x7F9C), seconds per frame^2 (gp-0x7F98). The main loop re-arms the skip
    // counter from the interval right after the release, so the frame that follows already runs at the new rate.
    // Logged: old and new values (read back), the next release VBlanks, and the values again ~60 VBlanks later.
    uint64_t g_switchAt = 0;       // 0 = off
    int32_t g_switchTo = 0;
    bool g_switchDone = false;
    int g_switchCadenceLeft = 0;   // releases still to log after the switch
    uint64_t g_switchVsync = 0;    // VBlank of the release where it fired
    bool g_switchRechecked = false;

    void logTimingWords(const char *what, const uint8_t *rdram, uint32_t gp, uint64_t vsync)
    {
        float fps = 0.0f, spf = 0.0f, fps2 = 0.0f, spf2 = 0.0f;
        const uint32_t w[5] = {readGuestU32(rdram, gp - 0x7FACu), readGuestU32(rdram, gp - 0x7FA4u),
                               readGuestU32(rdram, gp - 0x7FA0u), readGuestU32(rdram, gp - 0x7F9Cu),
                               readGuestU32(rdram, gp - 0x7F98u)};
        std::memcpy(&fps, &w[1], 4);
        std::memcpy(&spf, &w[2], 4);
        std::memcpy(&fps2, &w[3], 4);
        std::memcpy(&spf2, &w[4], 4);
        std::cout << "[kessen2] frame switch " << what << " vsync=" << vsync << " interval=" << static_cast<int32_t>(w[0])
                  << " fps=" << fps << " seconds_per_frame=" << spf << " fps^2=" << fps2 << " spf^2=" << spf2 << std::hex
                  << " (hex " << w[1] << " " << w[2] << " " << w[3] << " " << w[4] << ")" << std::dec << std::endl;
    }

    // The setter's five words for interval N (same formulas as the mid-run switch).
    void writeTimingGlobals(uint8_t *rdram, uint32_t gp, int32_t n)
    {
        const float fps = 60.0f / static_cast<float>(n + 1);
        const float spf = 1.0f / fps;
        writeGuestU32(rdram, gp - 0x7FACu, static_cast<uint32_t>(n));
        writeGuestU32(rdram, gp - 0x7FA4u, floatBits(fps));
        writeGuestU32(rdram, gp - 0x7FA0u, floatBits(spf));
        writeGuestU32(rdram, gp - 0x7F9Cu, floatBits(fps * fps));
        writeGuestU32(rdram, gp - 0x7F98u, floatBits(spf * spf));
    }

    void frameSwitchAtRelease(uint8_t *rdram, uint32_t gp, uint64_t vsync)
    {
        if (g_switchAt == 0u)
            return;
        if (!g_switchDone && vsync >= g_switchAt)
        {
            logTimingWords("old", rdram, gp, vsync);
            const float fps = 60.0f / static_cast<float>(g_switchTo + 1);
            const float spf = 1.0f / fps;
            writeGuestU32(rdram, gp - 0x7FACu, static_cast<uint32_t>(g_switchTo));
            writeGuestU32(rdram, gp - 0x7FA4u, floatBits(fps));
            writeGuestU32(rdram, gp - 0x7FA0u, floatBits(spf));
            writeGuestU32(rdram, gp - 0x7F9Cu, floatBits(fps * fps));
            writeGuestU32(rdram, gp - 0x7F98u, floatBits(spf * spf));
            std::cout << "[kessen2] frame switch fired: target vsync=" << g_switchAt << " actual vsync=" << vsync
                      << " interval -> " << g_switchTo << std::endl;
            logTimingWords("new", rdram, gp, vsync);
            g_switchDone = true;
            g_switchVsync = vsync;
            g_switchCadenceLeft = 8;
            return;
        }
        if (g_switchCadenceLeft > 0)
        {
            --g_switchCadenceLeft;
            std::cout << "[kessen2] frame switch cadence: release at vsync=" << vsync << " (+" << (vsync - g_switchVsync)
                      << ")" << std::endl;
        }
        if (g_switchDone && !g_switchRechecked && vsync >= g_switchVsync + 60u)
        {
            g_switchRechecked = true;
            logTimingWords("recheck", rdram, gp, vsync);
        }
    }

    // RAM snapshots for the frame-rate notes (2026-12-01, off by default, game data: local reading only):
    // PS2X_RAM_DUMP_AT=<dir>|<first vsync>:<step>:<count> copies the 32 MB of EE RAM at the first frame release at or
    // after each target VBlank (first, first+step, ...), on the game thread between frames, and a background thread
    // writes it to <dir>/v<actual vsync>.bin. <dir>/index.txt: target, actual vsync, frames released, host ms.
    struct RamSnapshots
    {
        std::string dir;
        uint64_t next = 0, step = 0;
        int left = 0;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        std::mutex mutex;
        std::condition_variable cv;
        std::deque<std::pair<std::string, std::vector<uint8_t>>> queue;
        std::thread writer;
        bool stop = false;
    };
    RamSnapshots *g_snaps = nullptr;

    void snapshotWriter()
    {
        for (;;)
        {
            std::pair<std::string, std::vector<uint8_t>> job;
            {
                std::unique_lock lock(g_snaps->mutex);
                g_snaps->cv.wait(lock, [] { return g_snaps->stop || !g_snaps->queue.empty(); });
                if (g_snaps->queue.empty())
                    return;
                job = std::move(g_snaps->queue.front());
                g_snaps->queue.pop_front();
            }
            if (FILE *f = std::fopen(job.first.c_str(), "wb"))
            {
                std::fwrite(job.second.data(), 1, job.second.size(), f);
                std::fclose(f);
            }
        }
    }

    void snapshotAtRelease(const uint8_t *rdram, uint64_t vsync)
    {
        if (!g_snaps || g_snaps->left <= 0 || vsync < g_snaps->next)
            return;
        std::vector<uint8_t> copy(rdram, rdram + PS2_RAM_SIZE);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_snaps->start).count();
        const std::string path = g_snaps->dir + "/v" + std::to_string(vsync) + ".bin";
        if (FILE *f = std::fopen((g_snaps->dir + "/index.txt").c_str(), "a"))
        {
            std::fprintf(f, "target=%llu vsync=%llu frames=%llu host_ms=%.1f\n", static_cast<unsigned long long>(g_snaps->next),
                         static_cast<unsigned long long>(vsync), static_cast<unsigned long long>(g_framesReleased.load()), ms);
            std::fclose(f);
        }
        {
            std::lock_guard lock(g_snaps->mutex);
            g_snaps->queue.emplace_back(path, std::move(copy));
        }
        g_snaps->cv.notify_one();
        g_snaps->next += g_snaps->step;
        if (--g_snaps->left == 0)
            std::cout << "[kessen2] ram snapshots: last one taken at vsync " << vsync << std::endl;
    }

    // Animation speed at frame rates above 30 (2026-12-01, PS2X_ANIM_SCALE=1, off by default; notes in docs/plan.md).
    // 0x13FDD0 is the object update: once per frame it adds the object's animation speed (float at obj+0xF8, about
    // 1.0) to its animation time (obj+0xB8) without the game's fps, so at 60 fps animations run double. The wrapper
    // scales obj+0xF8 by 30/fps (fps = the game's own value at gp-0x7FA4) around the original call and puts the value
    // back afterwards, so nothing else ever sees the scaled value. At 30 fps the factor is 1 and nothing changes.
    constexpr uint32_t kObjectUpdate = 0x0013FDD0u;
    PS2Runtime::RecompiledFunction g_objectUpdateOriginal = nullptr;
    std::atomic<uint64_t> g_animScaled{0}, g_animNotReturned{0};

    // The same field is also a scale: the update passes it to the VU0 vector-times-scalar helper 0x127B58 for the rows
    // of two matrices (8 call sites; negated at two). The helper has ~470 other callers, so the hook changes its
    // scalar only when all three hold: (1) the real return address in $ra is one of the 8 call sites, (2) the update
    // wrapper is active now (it scaled the field this call), (3) the scalar is exactly the scaled value or its
    // negative. Then it puts back the original value (same sign), so the matrices are bit-exact as the game had them.
    constexpr uint32_t kVecScale = 0x00127B58u;
    constexpr uint32_t kVecScaleSites[8] = {0x13FF08u, 0x13FF20u, 0x13FF30u, 0x13FF40u,
                                            0x140040u, 0x140058u, 0x140068u, 0x140078u};
    PS2Runtime::RecompiledFunction g_vecScaleOriginal = nullptr;
    struct ActiveScale
    {
        bool active = false;  // inside the update wrapper
        bool changed = false; // and it scaled the field (false at 30 fps: then nothing to put back)
        uint32_t obj = 0, original = 0, scaled = 0;
    };
    ActiveScale g_activeScale; // game thread only
    std::atomic<uint64_t> g_vecFixed[8] = {};
    std::atomic<uint64_t> g_vecSiteNotActive{0}, g_vecSiteValueMismatch{0};

    void vecScale(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ra = getRegU32(ctx, 31);
        int site = -1;
        for (int i = 0; i < 8; ++i)
            if (kVecScaleSites[i] == ra)
                site = i;
        if (site >= 0)
        {
            uint32_t scalar = 0;
            std::memcpy(&scalar, &ctx->f[12], sizeof(scalar));
            if (!g_activeScale.active)
            {
                if (g_vecSiteNotActive.fetch_add(1) < 5)
                    std::cout << "[kessen2] anim scale: helper call from 0x" << std::hex << ra
                              << " while the update wrapper is not active: left alone" << std::dec << std::endl;
            }
            else if (!g_activeScale.changed)
            {
                // At 30 fps (factor 1) the wrapper changed nothing: nothing to put back.
            }
            else if (scalar == g_activeScale.scaled || scalar == (g_activeScale.scaled ^ 0x80000000u))
            {
                const uint32_t restored = (scalar == g_activeScale.scaled) ? g_activeScale.original
                                                                           : (g_activeScale.original ^ 0x80000000u);
                std::memcpy(&ctx->f[12], &restored, sizeof(restored));
                g_vecFixed[site].fetch_add(1, std::memory_order_relaxed);
            }
            else if (g_vecSiteValueMismatch.fetch_add(1) < 5)
            {
                std::cout << "[kessen2] anim scale: helper call from 0x" << std::hex << ra << " scalar 0x" << scalar
                          << " is not the scaled value 0x" << g_activeScale.scaled << " (object 0x" << g_activeScale.obj
                          << "): left alone" << std::dec << std::endl;
            }
        }
        g_vecScaleOriginal(rdram, ctx, runtime);
    }

    // Elapsed-time step (2026-12-01, with PS2X_ANIM_SCALE=1): VBlanks the previous frame took, measured at each frame
    // release (game thread). Used only while the game runs unlocked (its fps global above 30): the game's fps and
    // seconds-per-frame globals stay at 60 / 1/60 (the event timeline divides by fps, so they must not change per
    // frame); instead each per-frame step is scaled by E/2. Animation uses E capped at kMaxAnimE (a loading stall
    // must not make characters jump; the capped-off VBlanks are counted); the event timeline uses E uncapped up to
    // kMaxTimelineE so it keeps real time with the sound.
    constexpr uint32_t kMaxAnimE = 4u, kMaxTimelineE = 30u;
    bool g_animScaleOn = false;
    uint32_t g_frameE = 2u;                          // VBlanks of the previous frame (2 = the game's own 30 fps pace)
    std::atomic<uint64_t> g_frameEHist[6] = {};      // E = 1, 2, 3, 4, 5-8, >8 (unlocked frames only)
    std::atomic<uint64_t> g_animCappedVblanks{0};    // VBlanks not given to animation because of the cap

    bool gameUnlocked(const uint8_t *rdram, uint32_t gp)
    {
        const uint32_t fpsWord = readGuestU32(rdram, gp - 0x7FA4u);
        float fps = 30.0f;
        std::memcpy(&fps, &fpsWord, sizeof(fps));
        return fps > 30.5f && fps < 1000.0f;
    }

    void objectUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t obj = getRegU32(ctx, 4);
        const uint32_t ra = getRegU32(ctx, 31);
        const uint32_t speedWord = readGuestU32(rdram, obj + 0xF8u);
        bool scaled = false;
        uint32_t scaledWord = speedWord;
        const uint32_t e = g_frameE < kMaxAnimE ? g_frameE : kMaxAnimE;
        if (gameUnlocked(rdram, getRegU32(ctx, 28)) && obj != 0u && e != 2u)
        {
            float speed = 0.0f;
            std::memcpy(&speed, &speedWord, sizeof(speed));
            scaledWord = floatBits(speed * (static_cast<float>(e) * 0.5f));
            writeGuestU32(rdram, obj + 0xF8u, scaledWord);
            scaled = true;
            g_animScaled.fetch_add(1, std::memory_order_relaxed);
        }
        const ActiveScale outer = g_activeScale; // the update is not expected to nest, but keep it correct if it does
        g_activeScale = ActiveScale{true, scaled, obj, speedWord, scaledWord};
        g_objectUpdateOriginal(rdram, ctx, runtime);
        g_activeScale = outer;
        if (scaled)
        {
            if (ctx->pc != ra && g_animNotReturned.fetch_add(1) == 0)
                std::cout << "[kessen2] anim scale: object update 0x" << std::hex << obj << std::dec
                          << " did not return straight to its caller; speed put back anyway" << std::endl;
            // Put the original back unless the update itself changed the field meanwhile.
            if (readGuestU32(rdram, obj + 0xF8u) == scaledWord)
                writeGuestU32(rdram, obj + 0xF8u, speedWord);
        }
    }

    // Event timeline (event overlay #2 evs.bin, function 0x7F5260; same switch). Per call it may add a literal 30.0 to
    // two timers that its readers divide by the fps global:
    //  - T1 (0x803094): read for the pose BEFORE the add (then only for the end check), so the add is corrected
    //    after the call: if T1 went up by exactly 30, it becomes before + 30 x E (the next pose uses it).
    //  - T2 (0x803064, while 0x803060 is set): added first and read after the add in the same call, so it is
    //    adjusted BEFORE the call by 30 x E - 30; if the call then did not add 30, the adjustment is taken back.
    constexpr uint32_t kTimelineOverlay = 2u, kTimelineFn = 0x007F5260u;
    constexpr uint32_t kTimelineT1 = 0x00803094u, kTimelineT2 = 0x00803064u;
    PS2Runtime::RecompiledFunction g_timelineOriginal = nullptr;
    std::atomic<uint64_t> g_t1Fixed{0}, g_t1NoAdd{0}, g_t2Fixed{0}, g_t2Undone{0}, g_t2Other{0};

    float readGuestF32(const uint8_t *rdram, uint32_t address)
    {
        const uint32_t w = readGuestU32(rdram, address);
        float f = 0.0f;
        std::memcpy(&f, &w, sizeof(f));
        return f;
    }

    void timelineStep(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t e = g_frameE < kMaxTimelineE ? g_frameE : kMaxTimelineE;
        // The readers divide by the fps global, which stays 60 while unlocked: the game's own +30 is right for a frame
        // of one VBlank, so a frame of E VBlanks needs 30 x E (2026-12-01: 15 x E ran the timeline at half speed).
        if (!gameUnlocked(rdram, getRegU32(ctx, 28)) || e == 1u)
        {
            g_timelineOriginal(rdram, ctx, runtime);
            return;
        }
        const float step = 30.0f * static_cast<float>(e);
        const float t1Before = readGuestF32(rdram, kTimelineT1);
        const float t2Before = readGuestF32(rdram, kTimelineT2);
        const float t2Adjusted = t2Before + (step - 30.0f);
        writeGuestU32(rdram, kTimelineT2, floatBits(t2Adjusted));
        g_timelineOriginal(rdram, ctx, runtime);
        const float t1After = readGuestF32(rdram, kTimelineT1);
        if (t1After == t1Before + 30.0f)
        {
            writeGuestU32(rdram, kTimelineT1, floatBits(t1Before + step));
            g_t1Fixed.fetch_add(1, std::memory_order_relaxed);
        }
        else
        {
            g_t1NoAdd.fetch_add(1, std::memory_order_relaxed);
        }
        const float t2After = readGuestF32(rdram, kTimelineT2);
        if (t2After == t2Adjusted + 30.0f)
            g_t2Fixed.fetch_add(1, std::memory_order_relaxed);
        else if (t2After == t2Adjusted)
        {
            writeGuestU32(rdram, kTimelineT2, floatBits(t2Before)); // no add this call: take the adjustment back
            g_t2Undone.fetch_add(1, std::memory_order_relaxed);
        }
        else
        {
            g_t2Other.fetch_add(1, std::memory_order_relaxed); // reset or other write by the game: leave it
        }
    }

    // Cloth (capes; same switch, 2026-12-01). 0x16CA40 is the cloth update (a0 = cloth object; result unused; called
    // once per cloth piece by 0x171600 from inside the object update). Its springs (0x166F10, under the step 0x16A920)
    // apply a fixed impulse per step that does not use the time step, so the cape's speed follows the number of steps:
    // scaling the step obj+0x120 by E/2 only took the cape from 2.10x to 1.87x (run fpswar2). So the cloth keeps the
    // game's 30 steps a second: each frame gets a budget of steps from the VBlanks it covers (E/2, remainder carried,
    // at most 2), decided once per frame at the frame release; a frame with budget 0 skips the update (the cape keeps
    // its last pose for that frame), a frame with 2 runs it twice. At the game's own 30 fps nothing changes.
    constexpr uint32_t kClothUpdate = 0x0016CA40u;
    PS2Runtime::RecompiledFunction g_clothOriginal = nullptr;
    uint32_t g_clothAccum = 0;       // VBlanks not yet turned into cloth steps (game thread)
    uint32_t g_clothRunsThisFrame = 1;
    std::atomic<uint64_t> g_clothRun{0}, g_clothSkipped{0}, g_clothTwice{0};

    void clothBudgetAtRelease(uint32_t e)
    {
        g_clothAccum += (e < kMaxAnimE ? e : kMaxAnimE);
        g_clothRunsThisFrame = g_clothAccum / 2u;
        if (g_clothRunsThisFrame > 2u)
            g_clothRunsThisFrame = 2u;
        g_clothAccum -= 2u * g_clothRunsThisFrame;
        if (g_clothAccum > 1u)
            g_clothAccum = 1u; // a long stall is not made up
    }

    void clothUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (!gameUnlocked(rdram, getRegU32(ctx, 28)))
        {
            g_clothOriginal(rdram, ctx, runtime);
            return;
        }
        const uint32_t obj = getRegU32(ctx, 4);
        const uint32_t ra = getRegU32(ctx, 31);
        if (g_clothRunsThisFrame == 0u)
        {
            g_clothSkipped.fetch_add(1, std::memory_order_relaxed);
            ctx->pc = ra; // return to the caller without a step
            return;
        }
        g_clothOriginal(rdram, ctx, runtime);
        g_clothRun.fetch_add(1, std::memory_order_relaxed);
        if (g_clothRunsThisFrame == 2u && ctx->pc == ra)
        {
            ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(obj))); // $a0 again for step 2
            ctx->r[31] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(ra)));
            g_clothOriginal(rdram, ctx, runtime);
            g_clothTwice.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // 30 lock (2026-12-01, PS2X_FPS60_LOCK30=1, with PS2X_FRAME_INTERVAL=0 + PS2X_ANIM_SCALE=1; off by default).
    // In 60 fps mode a frame whose work runs past one VBlank (battle: 20-30 ms against 16.7) waits for the next one
    // and plays at 30-45 fps judder. The lock measures each frame's work time (release to the first poll that finds
    // the frame done) and, while frames overrun, writes the game's frame interval word (gp-0x7FAC, re-armed into the
    // VBlank skip counter right after each release) to 1: an even 30 fps. The fps and seconds-per-frame globals stay
    // at 60 / 1/60, so every step stays E-based (E = 2 each frame while locked = the game's own 30 fps steps).
    // Lock: >= kLockSlow of the last 16 frames had work > kLockWorkMs. Unlock: kUnlockFast frames in a row with work
    // <= kLockWorkMs; the stretch doubles (to 8x) each time the lock returns within 20 s of an unlock.
    // PS2X_LOCK30_FAKE_WORK_MS=<ms> adds that to every measured work time (tests: forces the lock on light scenes).
    constexpr double kLockWorkMs = 15.0;
    constexpr int kLockSlow = 5, kUnlockFast = 150;
    bool g_lock30On = false;
    // PS2X_FORCE30_OVERLAYS=<index>[,<index>...]: overlay numbers (slot 0x860000) during which the interval is held at 1
    // (30 fps) in 60 fps mode. 2026-12-01: at 60 fps the politact scene (#5) goes black after the cutscene.
    uint64_t g_force30Mask = 0;
    bool g_forceActive = false;
    // PS2X_FORCE30_GLOBALS=1: while forced, also write the 30 fps values of the game's fps / seconds-per-frame globals
    // (the hooks then see a native 30 fps game). Without it only the interval word changes (globals stay 60).
    bool g_force30Globals = false, g_globals30 = false;
    int g_intervalWritten = 0;
    bool g_lockActive = false;
    double g_lockFakeMs = 0.0;
    uint16_t g_lockHistory = 0;             // last 16 frames, bit set = slow
    int g_lockFastRun = 0, g_lockBackoff = 1;
    bool g_workPending = false;             // a frame released, its ready poll not seen yet
    std::chrono::steady_clock::time_point g_workStart;
    std::chrono::steady_clock::time_point g_lastUnlock;
    std::atomic<uint64_t> g_lockEngaged{0}, g_lockReleased{0}, g_lockFramesLocked{0}, g_lockFramesFree{0};

    int popcount16(uint16_t v)
    {
        int n = 0;
        for (; v; v = static_cast<uint16_t>(v & (v - 1u)))
            ++n;
        return n;
    }

    void lockWorkDone()
    {
        if (!g_lock30On || !g_workPending)
            return;
        g_workPending = false;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_workStart).count() +
                          g_lockFakeMs;
        const bool slow = ms > kLockWorkMs;
        g_lockHistory = static_cast<uint16_t>((g_lockHistory << 1) | (slow ? 1u : 0u));
        g_lockFastRun = slow ? 0 : g_lockFastRun + 1;
    }

    // At a frame release (game thread), after lockWorkDone for the previous frame. Returns the interval to write
    // (-1 = leave alone).
    int lockDecideAtRelease()
    {
        if (!g_lock30On)
            return -1;
        g_workPending = true;
        g_workStart = std::chrono::steady_clock::now();
        if (!g_lockActive)
        {
            g_lockFramesFree.fetch_add(1, std::memory_order_relaxed);
            if (popcount16(g_lockHistory) >= kLockSlow)
            {
                const auto now = std::chrono::steady_clock::now();
                if (g_lastUnlock.time_since_epoch().count() != 0 && now - g_lastUnlock < std::chrono::seconds(20) &&
                    g_lockBackoff < 8)
                    g_lockBackoff *= 2;
                g_lockActive = true;
                g_lockFastRun = 0;
                g_lockEngaged.fetch_add(1, std::memory_order_relaxed);
                std::cout << "[kessen2] 30 lock: engaged (backoff x" << g_lockBackoff << ")" << std::endl;
                return 1;
            }
        }
        else
        {
            g_lockFramesLocked.fetch_add(1, std::memory_order_relaxed);
            if (g_lockFastRun >= kUnlockFast * g_lockBackoff)
            {
                g_lockActive = false;
                g_lockHistory = 0;
                g_lastUnlock = std::chrono::steady_clock::now();
                g_lockReleased.fetch_add(1, std::memory_order_relaxed);
                std::cout << "[kessen2] 30 lock: released" << std::endl;
                return 0;
            }
        }
        return -1;
    }

    void frameBusyGetter(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t returnAddress = getRegU32(ctx, 31);
        const uint32_t busy = readGuestU32(rdram, getRegU32(ctx, 28) + static_cast<uint32_t>(kFrameBusyGpOffset));
        if (returnAddress == kMainLoopPollReturn)
        {
            g_polls.fetch_add(1, std::memory_order_relaxed);
            if (busy != 0u)
            {
                kessen2::frameStatsReady(); // the frame's work is done (first such poll after a release)
                kessen2::tlog::ready(static_cast<uint32_t>(runtime->memory().gs().vsyncTick.load(std::memory_order_relaxed)));
                lockWorkDone();
            }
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
                kessen2::tlog::release(static_cast<uint32_t>(vsync));
                if (g_lastReleaseVsync != 0u && vsync - g_lastReleaseVsync >= 3u)
                    g_slowFrames.fetch_add(1, std::memory_order_relaxed);
                if (g_lastReleaseVsync != 0u && vsync > g_lastReleaseVsync)
                {
                    const uint64_t e = vsync - g_lastReleaseVsync;
                    g_frameE = static_cast<uint32_t>(e < 1000u ? e : 1000u);
                    if (gameUnlocked(rdram, getRegU32(ctx, 28)))
                    {
                        g_frameEHist[e <= 4u ? e - 1u : (e <= 8u ? 4u : 5u)].fetch_add(1, std::memory_order_relaxed);
                        clothBudgetAtRelease(g_frameE);
                        if (e > kMaxAnimE)
                            g_animCappedVblanks.fetch_add(e - kMaxAnimE, std::memory_order_relaxed);
                    }
                }
                g_lastReleaseVsync = vsync;
                if ((g_lock30On || g_force30Mask != 0u) && (gameUnlocked(rdram, getRegU32(ctx, 28)) || g_globals30))
                {
                    if (g_lock30On && !g_globals30)
                        lockDecideAtRelease();
                    const uint32_t ov = kessen2::overlayIndexInSlot(0x00860000u);
                    const bool forced = ov < 64u && ((g_force30Mask >> ov) & 1u) != 0u;
                    if (forced != g_forceActive)
                    {
                        g_forceActive = forced;
                        std::cout << "[kessen2] 30 lock: overlay #" << ov << (forced ? " forces 30 fps" : " left, back to normal")
                                  << std::endl;
                    }
                    const int want = (g_lockActive || g_forceActive) ? 1 : 0;
                    const uint32_t gp = getRegU32(ctx, 28);
                    const bool wantGlobals30 = g_force30Globals && g_forceActive;
                    if (wantGlobals30 != g_globals30)
                    {
                        // The setter's values (it also writes the interval word): 30 fps while forced, else back to 60.
                        writeTimingGlobals(rdram, gp, wantGlobals30 ? 1 : 0);
                        g_globals30 = wantGlobals30;
                        g_intervalWritten = wantGlobals30 ? 1 : 0;
                    }
                    if (!g_globals30 && want != g_intervalWritten)
                    {
                        g_intervalWritten = want;
                        writeGuestU32(rdram, gp - 0x7FACu, static_cast<uint32_t>(want));
                    }
                }
                frameSwitchAtRelease(rdram, getRegU32(ctx, 28), vsync);
                snapshotAtRelease(rdram, vsync);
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
        const uint32_t asked = getRegU32(ctx, 4);
        const uint32_t gp = getRegU32(ctx, 28);
        ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(g_frameIntervalOverride)); // $a0, sign-extended
        g_frameIntervalOriginal(rdram, ctx, runtime);
        // The values the setter derived (gp-0x7FA4 fps, gp-0x7FA0 seconds per frame), for the frame-rate notes.
        float fps = 0.0f, spf = 0.0f;
        const uint32_t fpsWord = readGuestU32(rdram, gp - 0x7FA4u), spfWord = readGuestU32(rdram, gp - 0x7FA0u);
        std::memcpy(&fps, &fpsWord, sizeof(fps));
        std::memcpy(&spf, &spfWord, sizeof(spf));
        std::cout << "[kessen2] frame interval: game asks " << asked << ", using " << g_frameIntervalOverride << std::hex
                  << " (gp=0x" << gp << " interval at 0x" << (gp - 0x7FACu) << ")" << std::dec << " fps=" << fps
                  << " seconds_per_frame=" << spf << std::endl;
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

    // sceVu0MulMatrix 0x127928 (a0 = out, a1 = m0, a2 = m1) with PS2 float rules. The toolkit's handler uses host
    // floats. The game passes a matrix whose fourth row is leftover stack data (0x157070 writes only three rows) and
    // multiplies it by 0; when that data reads as exponent 255, the PS2 gives 0 and the host gives it back unchanged.
    // That put garbage into Zhuge Liang's bone matrices (stretched robe, flicker, beige screen).
    void mulMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t dst = getRegU32(ctx, 4), src0 = getRegU32(ctx, 5), src1 = getRegU32(ctx, 6);
        float m0[16], m1[16], out[16];
        uint8_t *to = getMemPtr(rdram, dst);
        const uint8_t *from0 = getMemPtr(rdram, src0), *from1 = getMemPtr(rdram, src1);
        if (to && from0 && from1)
        {
            std::memcpy(m0, from0, sizeof(m0));
            std::memcpy(m1, from1, sizeof(m1));
            for (int row = 0; row < 4; ++row)
                for (int lane = 0; lane < 4; ++lane)
                {
                    float sum = FPU_MUL_S(m0[lane], m1[row * 4]);
                    for (int k = 1; k < 4; ++k)
                        sum = FPU_ADD_S(sum, FPU_MUL_S(m0[k * 4 + lane], m1[row * 4 + k]));
                    out[row * 4 + lane] = sum;
                }
            std::memcpy(to, out, sizeof(out));
        }
        ctx->r[2] = _mm_setzero_si128();
        ctx->pc = getRegU32(ctx, 31);
    }

    void applyKessen2(PS2Runtime &runtime)
    {
        std::cout << "[kessen2] override sceVu0MulMatrix 0x127928 (PS2 floats): "
                  << (runtime.replaceFunction(0x00127928u, mulMatrix) ? "installed" : "FAILED") << std::endl;
        kessen2::installVu0Ps2(runtime);
        // The IOP heap's init and allocate calls are the toolkit's host stand-ins, but its free (0x111618, also behind
        // sceSifFreeIopHeap 0x111690) was left to the game's own code, which sees the heap as never started and frees
        // nothing. Each movie then leaked a buffer until the sound driver's music buffer no longer fit (no battle music).
        std::cout << "[kessen2] override sceSifFreeSysMemory 0x111618 (host IOP heap): "
                  << (runtime.replaceFunction(0x00111618u, ps2_stubs::sceSifFreeSysMemory) ? "installed" : "FAILED")
                  << std::endl;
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
        // Host address of guest RAM (guest address A lives at this + A), for debugger watchpoints on guest words.
        std::cout << "[kessen2] rdram host base 0x" << std::hex
                  << reinterpret_cast<uintptr_t>(runtime.memory().getRDRAM()) << std::dec << std::endl;
        if (const char *v = std::getenv("PS2X_RAM_DUMP_AT"); v && *v)
        {
            const std::string text(v);
            const size_t bar = text.rfind('|');
            unsigned long long first = 0, step = 0;
            int count = 0;
            if (bar != std::string::npos &&
                std::sscanf(text.c_str() + bar + 1, "%llu:%llu:%d", &first, &step, &count) == 3 && step > 0 && count > 0)
            {
                g_snaps = new RamSnapshots();
                g_snaps->dir = text.substr(0, bar);
                g_snaps->next = first;
                g_snaps->step = step;
                g_snaps->left = count;
                g_snaps->writer = std::thread(snapshotWriter);
                g_snaps->writer.detach(); // queued writes finish while the game runs; the last ones may be cut at exit
                std::cout << "[kessen2] ram snapshots armed: " << count << " from vsync " << first << " every " << step
                          << " into " << g_snaps->dir << std::endl;
            }
            else
            {
                std::cout << "[kessen2] PS2X_RAM_DUMP_AT takes <dir>|<first>:<step>:<count>: ignored" << std::endl;
            }
        }
        if (const char *v = std::getenv("PS2X_ANIM_SCALE"); v && *v == '1')
        {
            g_objectUpdateOriginal = runtime.hasFunction(kObjectUpdate) ? runtime.lookupFunction(kObjectUpdate) : nullptr;
            g_vecScaleOriginal = runtime.hasFunction(kVecScale) ? runtime.lookupFunction(kVecScale) : nullptr;
            g_clothOriginal = runtime.hasFunction(kClothUpdate) ? runtime.lookupFunction(kClothUpdate) : nullptr;
            // PS2X_CLOTH_FIX=0 leaves the cloth update alone (test: black screen after the politact cutscene at 60 fps).
            const char *cf = std::getenv("PS2X_CLOTH_FIX");
            const bool clothHook = !(cf && *cf == '0');
            const bool ok = g_objectUpdateOriginal && g_vecScaleOriginal && (g_clothOriginal || !clothHook) &&
                            runtime.replaceFunction(kObjectUpdate, objectUpdate) &&
                            runtime.replaceFunction(kVecScale, vecScale) &&
                            (!clothHook || runtime.replaceFunction(kClothUpdate, clothUpdate));
            if (!clothHook)
                std::cout << "[kessen2] cloth hook OFF (PS2X_CLOTH_FIX=0)" << std::endl;
            std::cout << "[kessen2] anim scale (object update 0x13FDD0, speed x E/2 when unlocked; scale helper "
                         "0x127B58 at its 8 call sites gets the original; cloth update 0x16CA40 at 30 steps a second): "
                      << (ok ? "installed" : "FAILED") << std::endl;
            g_animScaleOn = ok;
            if (const char *fo = std::getenv("PS2X_FORCE30_OVERLAYS"); ok && fo && *fo)
            {
                for (const char *p = fo; *p;)
                {
                    char *end = nullptr;
                    const unsigned long n = std::strtoul(p, &end, 10);
                    if (end == p)
                        break;
                    if (n < 64u)
                        g_force30Mask |= 1ull << n;
                    p = (*end == ',') ? end + 1 : end;
                }
 g_force30Globals = std::getenv("PS2X_FORCE30_GLOBALS") && *std::getenv("PS2X_FORCE30_GLOBALS") == '1';
                std::cout << "[kessen2] 30 fps forced in overlays (globals " << (g_force30Globals ? "30" : "60") << "), mask 0x" << std::hex << g_force30Mask << std::dec << std::endl;
            }
            if (const char *l = std::getenv("PS2X_FPS60_LOCK30"); ok && l && *l == '1')
            {
                g_lock30On = true;
                if (const char *f = std::getenv("PS2X_LOCK30_FAKE_WORK_MS"); f && *f)
                    g_lockFakeMs = std::atof(f);
                std::cout << "[kessen2] 30 lock armed (work > " << kLockWorkMs << " ms in " << kLockSlow
                          << " of 16 frames locks, " << kUnlockFast << " fast frames release)"
                          << (g_lockFakeMs > 0.0 ? " FAKE WORK ADDED" : "") << std::endl;
            }
        }
        if (const char *v = std::getenv("PS2X_FRAME_INTERVAL_AT"); v && *v)
        {
            char *end = nullptr;
            g_switchAt = std::strtoull(v, &end, 10);
            if (end && *end == ':')
                g_switchTo = std::atoi(end + 1);
            std::cout << "[kessen2] frame switch armed: at vsync " << g_switchAt << " to interval " << g_switchTo
                      << std::endl;
        }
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
    void installFrameRateOverlayHooks()
    {
        if (!g_animScaleOn)
            return;
        g_timelineOriginal = replaceOverlayFunction(kTimelineOverlay, kTimelineFn, timelineStep);
        std::cout << "[kessen2] anim scale: event timeline 0x7F5260 (overlay #2) "
                  << (g_timelineOriginal ? "hooked" : "NOT FOUND, not hooked") << std::endl;
    }

    void printFrameRateStats()
    {
        if (!g_animScaleOn)
            return;
        if (g_lock30On)
            std::cout << "[kessen2] 30 lock stats: engaged=" << g_lockEngaged.load() << " released=" << g_lockReleased.load()
                      << " frames_locked=" << g_lockFramesLocked.load() << " frames_free=" << g_lockFramesFree.load()
                      << std::endl;
        std::cout << "[kessen2] anim scale stats: updates scaled=" << g_animScaled.load()
                  << " not_returned=" << g_animNotReturned.load() << " helper fixed per site:";
        for (int i = 0; i < 8; ++i)
            std::cout << " 0x" << std::hex << kVecScaleSites[i] << std::dec << "=" << g_vecFixed[i].load();
        std::cout << " site_but_wrapper_inactive=" << g_vecSiteNotActive.load()
                  << " site_but_value_mismatch=" << g_vecSiteValueMismatch.load() << "\n[kessen2] elapsed step stats:"
                  << " frames by VBlanks (unlocked) 1=" << g_frameEHist[0].load() << " 2=" << g_frameEHist[1].load()
                  << " 3=" << g_frameEHist[2].load() << " 4=" << g_frameEHist[3].load()
                  << " 5-8=" << g_frameEHist[4].load() << " >8=" << g_frameEHist[5].load()
                  << " anim_capped_vblanks=" << g_animCappedVblanks.load() << " timeline T1 fixed=" << g_t1Fixed.load()
                  << " no_add=" << g_t1NoAdd.load() << " T2 fixed=" << g_t2Fixed.load()
                  << " undone=" << g_t2Undone.load() << " other=" << g_t2Other.load()
                  << " cloth steps run=" << g_clothRun.load() << " skipped=" << g_clothSkipped.load()
                  << " twice=" << g_clothTwice.load()
                  << std::endl;
    }
}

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
        wide2d::setShownAspect(aspect);
    }

    Stats stats()
    {
        return Stats{g_polls.load(), g_waits.load(), g_framesReleased.load(), g_slowFrames.load()};
    }
}
