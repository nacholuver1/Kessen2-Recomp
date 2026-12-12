// --selftest: call a few recompiled game library functions directly, before the game starts, and
// check their answers on the host. Exit code 0 when all pass. Diagnostics only.
//
// pow and fabs: the game's copies are double versions, software floating point with each double in
// one 64-bit GPR (a0, a1 -> v0). They are recompiled game code since make_recomp_config.py UNBIND;
// the toolkit's handlers read floats from $f12/$f14 and gave the game's number formatter garbage.
#include "selftest.h"
#include "game_code.h"
#include "hle_audit.h"
#include "mouse_pad.h"
#include "sysinfo.h"

#include "ps2_runtime.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>

namespace ps2_stubs
{
    void sceVu0MulMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
}

namespace
{
    constexpr uint32_t kStackTop = 0x01FF0000u; // free while the game has not started
    constexpr uint32_t kReturnMark = 0x0000FFF0u;

    uint64_t bits(double d)
    {
        uint64_t u;
        std::memcpy(&u, &d, sizeof(u));
        return u;
    }

    double fromBits(uint64_t u)
    {
        double d;
        std::memcpy(&d, &u, sizeof(d));
        return d;
    }

    // Calls the recompiled function at `address` with a0/a1 as 64-bit values; returns v0 (64 bits).
    bool call(PS2Runtime &rt, uint32_t address, uint64_t a0, uint64_t a1, uint64_t &v0)
    {
        if (!rt.hasFunction(address))
            return false;
        auto ctx = std::make_unique<R5900Context>();
        ctx->r[4] = _mm_set_epi64x(0, static_cast<long long>(a0));
        ctx->r[5] = _mm_set_epi64x(0, static_cast<long long>(a1));
        ctx->r[29] = _mm_set_epi64x(0, kStackTop);
        ctx->r[31] = _mm_set_epi64x(0, kReturnMark);
        ctx->pc = address;
        rt.lookupFunction(address)(rt.memory().getRDRAM(), ctx.get(), &rt);
        if (ctx->pc != kReturnMark)
            return false;
        v0 = static_cast<uint64_t>(_mm_extract_epi64(ctx->r[2], 0));
        return true;
    }
}

namespace kessen2
{
    int runSelfTest(PS2Runtime &rt)
    {
        int failures = 0;
        auto check = [&](const char *what, bool ok, double got, double want)
        {
            std::cout << "[selftest] " << what << ": " << (ok ? "" : "FAIL ") << "got " << got << ", want " << want << std::endl;
            if (!ok)
                ++failures;
        };
        constexpr uint32_t kPow = 0x0011C038u, kFabs = 0x0011B198u;
        for (int n = 0; n <= 5; ++n)
        {
            uint64_t v0 = 0;
            const bool called = call(rt, kPow, bits(10.0), bits(static_cast<double>(n)), v0);
            const double want = std::pow(10.0, n), got = fromBits(v0);
            char what[32];
            std::snprintf(what, sizeof(what), "pow(10, %d)", n);
            check(what, called && got == want, got, want);
        }
        {
            // The mouse as a controller (pure logic; docs/plan.md "Mouse support"), at 60 host frames a second.
            const Settings s = defaultSettings();
            constexpr double dt = 1.0 / 60.0;
            {
                // log masking: Windows, Wine drive-letter, drive-less Linux and SD card paths; nothing else touched
                const struct { const char *in, *out; } masks[] = {
                    {"C:\\Users\\Anna\\x.log", "C:\\Users\\<user>\\x.log"},
                    {"Z:\\home\\deck\\k2\\a", "Z:\\home\\<user>\\k2\\a"},
                    {"Z:/run/media/deck/k2/a", "Z:/run/media/<user>/k2/a"},
                    {"/home/deck/.steam/x", "/home/<user>/.steam/x"},
                    {"/run/media/mmcblk0p1/k2", "/run/media/<user>/k2"},
                    {"opened /home/deck", "opened /home/<user>"},
                    {"D:\\games\\home\\x", "D:\\games\\home\\x"},
                    {"/home/<user>/x", "/home/<user>/x"},
                };
                int bad = 0;
                for (const auto &m : masks)
                    if (kessen2::maskUserNames(m.in) != m.out)
                    {
                        std::cout << "[selftest] mask: " << m.in << " -> " << kessen2::maskUserNames(m.in) << std::endl;
                        ++bad;
                    }
                check("log masking: user names in Windows and Linux paths", bad == 0, bad, 0);
            }
            MousePad pad;
            MouseFrame still;
            still.dt = dt;
            MouseFrame f = still;
            MouseState m;
            f.dx = 10.0f; // 600 px/s, half of full speed
            for (int i = 0; i < 30; ++i)
                m = pad.step(f, s);
            check("mouse: steady speed", m.stickActive && m.rightStick && std::abs(int(m.x) - 211) <= 2 && m.y == 128, m.x, 211);
            pad.reset();
            f.dx = 5000.0f;
            pad.step(f, s);
            int frames = 1;
            while (frames < 120 && pad.step(still, s).stickActive)
                ++frames;
            check("mouse: a flick ends (frames)", frames >= 6 && frames <= 21, frames, 12);
            pad.reset();
            f = still;
            f.down[kMouseLeft] = true;
            int held = pad.step(f, s).inputs ? 1 : 0;
            while (held < 60 && (pad.step(still, s).inputs & (1u << kInCross)))
                ++held;
            check("mouse: a one-frame click (frames held)", held >= 4 && held <= 6, held, 5);
            pad.reset();
            f = still;
            f.wheel = 2;
            int presses = 0;
            bool was = false;
            for (int i = 0; i < 60; ++i)
            {
                const bool now = (pad.step(i == 0 ? f : still, s).inputs & (1u << kInL1)) != 0;
                presses += now && !was;
                was = now;
            }
            check("mouse: two wheel notches", presses == 2, presses, 2);
            Settings wheelOther = s;
            wheelOther.mouseButtons[kMouseWheelUp] = kMouseOtherStick;
            pad.reset();
            pad.step(f, wheelOther);
            MouseFrame moving = still;
            moving.dx = 10.0f;
            m = pad.step(moving, wheelOther);
            check("mouse: a wheel notch never switches sticks", m.stickActive && m.rightStick, m.rightStick, 1);
            pad.reset();
            f = still;
            f.dx = 10.0f;
            f.down[kMouseMiddle] = true;
            m = pad.step(f, s);
            check("mouse: middle held moves the left stick", m.stickActive && !m.rightStick && m.inputs == 0, m.rightStick, 0);
            f.down[kMouseMiddle] = false;
            m = pad.step(f, s);
            check("mouse: middle released moves the right stick", m.stickActive && m.rightStick, m.rightStick, 1);
        }
        uint64_t v0 = 0;
        bool called = call(rt, kFabs, bits(-2.5), 0, v0);
        check("fabs(-2.5)", called && fromBits(v0) == 2.5, fromBits(v0), 2.5);

        // sceVu0MulMatrix with the inputs logged from Zhuge Liang's bad pose: m0's fourth row is leftover
        // stack data with an exponent-255 word, which the PS2 multiplies by 0 to 0. The output aliases m1,
        // as in the game. Rows 0-2 are checked; the toolkit's handler is run too, to print the old answer (3 wrong words in 2026-12).
        {
            constexpr uint32_t kMul = 0x00127928u, kM0 = 0x01FE0000u, kM1 = 0x01FE0040u;
            const uint32_t m0[16] = {0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0,
                                     0x70003db0u, 0, 0x42bc261eu, 0x7fdb7045u};
            const uint32_t m1[16] = {0x3f900000u, 0, 0, 0, 0, 0x3f900000u, 0, 0, 0, 0, 0x3f900000u, 0,
                                     0x4820c3d0u, 0xc44ff01au, 0x47eeda5au, 0x3f800000u};
            uint8_t *rdram = rt.memory().getRDRAM();
            auto wrongWords = [&](PS2Runtime::RecompiledFunction fn)
            {
                std::memcpy(rdram + kM0, m0, sizeof(m0));
                std::memcpy(rdram + kM1, m1, sizeof(m1));
                auto ctx = std::make_unique<R5900Context>();
                ctx->r[4] = _mm_set_epi64x(0, kM1);
                ctx->r[5] = _mm_set_epi64x(0, kM0);
                ctx->r[6] = _mm_set_epi64x(0, kM1);
                ctx->r[29] = _mm_set_epi64x(0, kStackTop);
                ctx->r[31] = _mm_set_epi64x(0, kReturnMark);
                ctx->pc = kMul;
                fn(rdram, ctx.get(), &rt);
                int wrong = 0;
                for (int i = 0; i < 12; ++i)
                {
                    uint32_t word;
                    std::memcpy(&word, rdram + kM1 + i * 4, sizeof(word));
                    wrong += word != m1[i]; // identity times m1: rows 0-2 come out unchanged
                }
                return wrong;
            };
            const int now = rt.hasFunction(kMul) ? wrongWords(rt.lookupFunction(kMul)) : -1;
            check("sceVu0MulMatrix (robe input), wrong words", now == 0, now, 0);
            const int old = wrongWords(ps2_stubs::sceVu0MulMatrix);
            std::cout << "[selftest] (info) toolkit handler on the same input, wrong words: " << old << std::endl;
        }
        // The same garbage through the other functions that now run the game's own code (vu0_ps2.cpp).
        {
            constexpr uint32_t kApply = 0x001278F8u, kInter = 0x00127AE8u, kOut = 0x01FE0100u, kA = 0x01FE0140u, kB = 0x01FE0180u;
            const uint32_t matrix[16] = {0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0,
                                         0x70003db0u, 0, 0x42bc261eu, 0x7fdb7045u};
            const uint32_t vec[4] = {0x3f800000u, 0x40000000u, 0x40400000u, 0}; // (1, 2, 3, 0)
            const uint32_t garbage[4] = {0x7fdb7045u, 0x7fdb7045u, 0x7fdb7045u, 0x7fdb7045u};
            uint8_t *rdram = rt.memory().getRDRAM();
            auto run = [&](const char *what, uint32_t address, uint32_t a1, uint32_t a2)
            {
                std::memcpy(rdram + kA, address == kApply ? matrix : garbage, address == kApply ? 64 : 16);
                std::memcpy(rdram + kB, vec, sizeof(vec));
                auto ctx = std::make_unique<R5900Context>();
                ctx->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
                ctx->r[4] = _mm_set_epi64x(0, kOut);
                ctx->r[5] = _mm_set_epi64x(0, a1);
                ctx->r[6] = _mm_set_epi64x(0, a2);
                ctx->r[29] = _mm_set_epi64x(0, kStackTop);
                ctx->r[31] = _mm_set_epi64x(0, kReturnMark);
                ctx->f[12] = 0.0f; // InterVector: all of b, none of the garbage a
                ctx->pc = address;
                rt.lookupFunction(address)(rdram, ctx.get(), &rt);
                const int wrong = std::memcmp(rdram + kOut, vec, 12) != 0;
                check(what, ctx->pc == kReturnMark && !wrong, wrong, 0);
            };
            run("sceVu0ApplyMatrix (garbage row, w 0)", kApply, kA, kB);
            run("sceVu0InterVector (garbage at weight 0)", kInter, kA, kB);
        }
        // Normalize, divide and dot product where the toolkit's handlers differed (vu0_ps2.cpp).
        {
            constexpr uint32_t kDot = 0x00127990u, kNorm = 0x001279B8u, kDiv = 0x00127AA8u, kDivXyz = 0x00127AC8u;
            constexpr uint32_t kOut = 0x01FE0200u, kA = 0x01FE0240u, kB = 0x01FE0280u;
            uint8_t *rdram = rt.memory().getRDRAM();
            auto run = [&](uint32_t address, const float (&a)[4], const uint32_t (&b)[4], float divisor)
            {
                std::memcpy(rdram + kA, a, 16);
                std::memcpy(rdram + kB, b, 16);
                std::memset(rdram + kOut, 0, 16);
                auto ctx = std::make_unique<R5900Context>();
                ctx->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
                ctx->r[4] = _mm_set_epi64x(0, address == kDot ? kA : kOut);
                ctx->r[5] = _mm_set_epi64x(0, address == kDot ? kB : kA);
                ctx->r[29] = _mm_set_epi64x(0, kStackTop);
                ctx->r[31] = _mm_set_epi64x(0, kReturnMark);
                ctx->f[12] = divisor;
                ctx->pc = address;
                rt.lookupFunction(address)(rdram, ctx.get(), &rt);
                float out = 0.0f;
                if (address == kDot)
                    std::memcpy(&out, &ctx->f[0], 4);
                else
                    std::memcpy(&out, rdram + kOut, 4);
                return ctx->pc == kReturnMark ? out : -1.0f;
            };
            const float tiny[4] = {1.0e-7f, 0.0f, 0.0f, 0.0f}, one[4] = {1.0f, 2.0f, 3.0f, 0.0f}, lead0[4] = {0.0f, 1.0f, 2.0f, 0.0f};
            const uint32_t dot[4] = {0x7fdb7045u, 0x40400000u, 0x40800000u, 0}; // (exponent 255, 3, 4)
            float got = run(kNorm, tiny, dot, 0.0f);
            check("sceVu0Normalize (length 1e-7), x", std::fabs(got - 1.0f) < 0.001f, got, 1.0);
            got = run(kDot, lead0, dot, 0.0f);
            check("sceVu0InnerProduct (garbage times 0)", got == 11.0f, got, 11.0);
            got = run(kDiv, one, dot, 0.0f);
            check("sceVu0DivVector (by 0), x is the PS2 maximum", got > 3.0e38f, got, 3.40282e38);
            got = run(kDivXyz, one, dot, 0.0f);
            check("sceVu0DivVectorXYZ (by 0), x is the PS2 maximum", got > 3.0e38f, got, 3.40282e38);
        }
        {
            // A C++ exception the host throws while a guest-compiled frame (clang, maybe in a game DLL) is on the stack
            // must unwind through that frame into this catch (docs/first-start-build.md step 2). volatile: the
            // compiler must not see that the pointer is an extern "C" function and drop the catch (/EHsc).
            struct Thrown
            {
                int32_t value;
            };
            kessen2::GuestProbeFn volatile probe = kessen2::guestProbeFn();
            int32_t normal = -1, thrownValue = -1, payload = 1234;
            if (probe)
            {
                normal = probe([](void *) {}, nullptr, 41);
                try
                {
                    (void)probe([](void *arg) { throw Thrown{*static_cast<int32_t *>(arg)}; }, &payload, 7);
                }
                catch (const Thrown &t)
                {
                    thrownValue = t.value;
                }
            }
            std::cout << "[selftest] game code: " << kessen2::gameCodeKind() << std::endl;
            check("guest frame: call and return", normal == 42, normal, 42);
            check("guest frame: host throw reaches the host catch", thrownValue == 1234, thrownValue, 1234);
        }
        std::cout << "[selftest] " << (failures ? "FAILED" : "passed") << " (" << failures << " failures)" << std::endl;
        // Part 2: bound host handlers against the game's own copies. A mismatch is a finding to
        // read, not necessarily a bug (rand keeps its own state), so it does not fail the exit code.
        const int audit = runHleAudit(rt);
        std::cout << "[selftest] HLE audit: " << (audit < 0 ? "not built" : std::to_string(audit) + " mismatching cases") << std::endl;
        return failures ? 1 : 0;
    }
}
