// --selftest part 2: the bound-HLE audit (docs/plan.md, phase 1).
//
// The recompiler config binds some of the game's library functions to host handlers. pow/fabs
// showed that a handler can disagree with the game's own copy. tools/py/make_audit_set.py
// recompiles the game's copies as the "audit" set (k2RegisterAudit), which this file registers into
// a private table only: the runtime's function table keeps the host handlers. Each case puts the
// same inputs in registers and memory, runs the host handler, puts everything back, runs the
// game's copy, and compares return registers and all of EE RAM except the stack.
//
// Diagnostics only: runs before the game starts and restores RAM afterwards.
#include "hle_audit.h"

#include "ps2_runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "game_code.h"
#include "ps2_guest_host.h"

namespace
{
    constexpr uint32_t kRamSize = 32u * 1024u * 1024u;
    constexpr uint32_t kStackTop = 0x01FF0000u;
    constexpr uint32_t kStackLow = 0x01FE0000u;   // scratch stack: differences here are not compared
    constexpr uint32_t kReturnMark = 0x0000FFF0u;
    constexpr uint32_t A = 0x01F00000u, B = 0x01F01000u, C = 0x01F02000u, D = 0x01F03000u;
    constexpr uint32_t kTableBase = 0x00100000u;

    enum Reg { V0 = 2, V1 = 3, A0 = 4, A1 = 5, A2 = 6, A3 = 7, T0 = 8, T1 = 9, T2 = 10, T3 = 11 };

    struct State
    {
        std::unique_ptr<R5900Context> ctx;
        std::vector<uint8_t> ram;
    };

    void setReg(R5900Context &c, int r, uint64_t v) { c.r[r] = _mm_set_epi64x(0, static_cast<long long>(v)); }
    uint64_t reg(const R5900Context &c, int r) { return static_cast<uint64_t>(_mm_extract_epi64(c.r[r], 0)); }
    uint32_t fbits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
    float bitsf(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
    uint64_t dbits(double d) { uint64_t u; std::memcpy(&u, &d, 8); return u; }

    void putStr(uint8_t *ram, uint32_t at, const std::string &s) { std::memcpy(ram + at, s.c_str(), s.size() + 1); }

    // Deterministic fill of the four scratch blocks, so writes past the intended end show up.
    void fillPattern(uint8_t *ram, uint32_t seed)
    {
        uint32_t x = seed * 2654435761u + 1u;
        for (uint32_t a = A; a < D + 0x1000u; ++a)
        {
            x = x * 1103515245u + 12345u;
            ram[a] = static_cast<uint8_t>(x >> 16);
        }
    }

    // Plausible floats (matrices, vectors with w = 1) in the four blocks, for the VU0 functions.
    void fillFloats(uint8_t *ram, uint32_t seed)
    {
        uint32_t x = seed * 2246822519u + 7u;
        for (uint32_t a = A; a < D + 0x1000u; a += 4)
        {
            x = x * 1664525u + 1013904223u;
            float f = ((x >> 8) % 4001u) / 1000.0f - 2.0f;
            if (((a - A) & 0xFu) == 0xCu)
                f = 1.0f;
            std::memcpy(ram + a, &f, 4);
        }
    }

    struct Case
    {
        std::string label;
        std::function<void(R5900Context &, uint8_t *)> setup;
        bool floatTolerant = false;
    };

    struct Outcome
    {
        int cases = 0, mismatches = 0, close = 0, noReturn = 0;
        bool unbound = false;
        std::vector<std::string> notes;
    };

    // What a caller reads back. v1 and the FPU are scratch otherwise, and on the EE a 64-bit
    // result comes back whole in v0.
    enum class Ret { V0, Sign, F0, None };
    Ret returnOf(const std::string &name)
    {
        if (name == "memclr" || name.rfind("sceVu0", 0) == 0)
            return name == "sceVu0InnerProduct" ? Ret::F0
                 : (name == "sceVu0ClipScreen" || name == "sceVu0ClipScreen3") ? Ret::V0 : Ret::None;
        if (name == "memcmp" || name == "strcmp")
            return Ret::Sign;
        if (name == "__kernel_cosf" || name == "__kernel_sinf")
            return Ret::F0;
        return Ret::V0;
    }

    bool closeFloat(uint32_t a, uint32_t b)
    {
        const float fa = bitsf(a), fb = bitsf(b);
        if (!std::isfinite(fa) || !std::isfinite(fb))
            return false;
        return std::fabs(fa - fb) <= 1e-5f * std::max({1.0f, std::fabs(fa), std::fabs(fb)});
    }
}

namespace kessen2
{
    int runHleAudit(PS2Runtime &rt)
    {
        const Ps2GuestRegisterFn registerAudit = kessen2::auditRegisterFn();
        uint32_t auditBegin = 0u, auditEnd = 0u;
        if (!registerAudit || ps2GuestQuery(registerAudit, "audit", auditBegin, auditEnd) != PS2_GUEST_OK || auditEnd < kTableBase)
        {
            std::printf("[audit] not built with the audit set (tools/py/make_audit_set.py, then reconfigure)\n");
            return -1;
        }
        uint8_t *ram = rt.memory().getRDRAM();
        const uint32_t slots = ((auditEnd - kTableBase) >> 2) + 1u;
        std::vector<PS2Runtime::RecompiledFunction> table(slots);
        if (ps2GuestFill(registerAudit, "audit", kTableBase, table) != PS2_GUEST_OK)
        {
            std::printf("[audit] the audit set did not register\n");
            return -1;
        }
        auto gameCopy = [&](uint32_t addr) -> PS2Runtime::RecompiledFunction
        {
            return addr >= kTableBase && ((addr - kTableBase) >> 2) < slots ? table[(addr - kTableBase) >> 2] : nullptr;
        };

        std::vector<std::pair<uint32_t, PS2Runtime::RecompiledFunction>> gameEntries, hostEntries;
        for (uint32_t i = 0; i < slots; ++i)
            if (table[i])
            {
                const uint32_t a = kTableBase + i * 4u;
                gameEntries.emplace_back(a, table[i]);
                hostEntries.emplace_back(a, rt.lookupFunction(a));
            }

        std::vector<uint8_t> original(ram, ram + kRamSize), input(kRamSize);

        // Like the runtime's own loop: a tail jump (or a scheduler checkpoint) leaves pc at the next
        // address to run and returns, so keep dispatching until the function returns to the mark.
        auto call = [&](PS2Runtime::RecompiledFunction fn, R5900Context &c) -> bool
        {
            c.pc = 0;
            fn(ram, &c, &rt);
            for (int hops = 0; c.pc != kReturnMark && hops < 10000; ++hops)
            {
                PS2Runtime::RecompiledFunction next = rt.hasFunction(c.pc) ? rt.lookupFunction(c.pc) : nullptr;
                if (!next)
                    break;
                next(ram, &c, &rt);
            }
            return c.pc == kReturnMark;
        };

        auto runCase = [&](const char *name, uint32_t addr, const Case &k, Outcome &out)
        {
            PS2Runtime::RecompiledFunction host = rt.lookupFunction(addr), game = gameCopy(addr);
            if (!game)                  // unbound since (make_recomp_config.py UNBIND): game code runs
            {
                out.unbound = true;
                return;
            }
            if (!host)
            {
                out.notes.push_back("no host handler");
                ++out.mismatches;
                return;
            }
            std::memcpy(ram, original.data(), kRamSize);
            auto base = std::make_unique<R5900Context>();
            base->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);   // vf0 = (0, 0, 0, 1)
            setReg(*base, 29, kStackTop);
            setReg(*base, 31, kReturnMark);
            k.setup(*base, ram);
            std::memcpy(input.data(), ram, kRamSize);

            auto h = std::make_unique<R5900Context>(*base);
            const bool hRet = call(host, *h);
            std::vector<uint8_t> hostRam(ram, ram + kRamSize);
            std::memcpy(ram, input.data(), kRamSize);
            auto g = std::make_unique<R5900Context>(*base);
            // The game's copy calls other bound functions (RotMatrix -> _sceVu0ecossin) through the
            // runtime table: give it the game's copies of those too, then put the handlers back.
            for (const auto &[a, fn] : gameEntries)
                rt.registerFunction(a, fn);
            const bool gRet = call(game, *g);
            for (const auto &[a, fn] : hostEntries)
                rt.registerFunction(a, fn);

            ++out.cases;
            std::string why;
            bool nearly = false;
            if (!hRet || !gRet)
            {
                ++out.noReturn;
                why += std::string(" did-not-return(") + (hRet ? "" : "host ") + (gRet ? "" : "game") + ")";
            }
            const Ret ret = returnOf(name);
            const int64_t hv = static_cast<int64_t>(reg(*h, V0)), gv = static_cast<int64_t>(reg(*g, V0));
            const bool v0Differs = ret == Ret::V0 ? hv != gv
                                 : ret == Ret::Sign ? ((hv > 0) - (hv < 0)) != ((gv > 0) - (gv < 0)) : false;
            if (v0Differs)
            {
                const bool low32Same = static_cast<uint32_t>(hv) == static_cast<uint32_t>(gv);
                char buf[96];
                std::snprintf(buf, sizeof(buf), " v0 host=0x%llx game=0x%llx%s", static_cast<unsigned long long>(hv),
                              static_cast<unsigned long long>(gv), low32Same ? "(upper half only)" : "");
                why += buf;
            }
            if (ret == Ret::F0 && fbits(h->f[0]) != fbits(g->f[0]))
            {
                if (k.floatTolerant && closeFloat(fbits(h->f[0]), fbits(g->f[0])))
                    nearly = true;
                else
                {
                    char buf[80];
                    std::snprintf(buf, sizeof(buf), " f0 host=%g game=%g", h->f[0], g->f[0]);
                    why += buf;
                }
            }
            int ranges = 0;
            // The game's printf family keeps newlib's per-thread state (a reent struct near
            // 0x1CB1C8) that the host version has no copy of: compare only the caller's buffers.
            const bool scratchOnly = std::strcmp(name, "sprintf") == 0 || std::strcmp(name, "_mbtowc_r") == 0;
            for (uint32_t a = 0; a < kRamSize; a += 4)
            {
                if (scratchOnly && (a < A || a >= D + 0x1000u))
                    continue;
                if (a == kStackLow)
                {
                    a = kStackTop - 4;
                    continue;
                }
                uint32_t hw, gw;
                std::memcpy(&hw, hostRam.data() + a, 4);
                std::memcpy(&gw, ram + a, 4);
                if (hw == gw)
                    continue;
                if (k.floatTolerant && closeFloat(hw, gw))
                {
                    nearly = true;
                    continue;
                }
                if (ranges++ < 3)
                {
                    char buf[80];
                    std::snprintf(buf, sizeof(buf), " mem[0x%08X] host=%08X game=%08X", a, hw, gw);
                    why += buf;
                }
            }
            if (ranges > 3)
                why += " (+" + std::to_string(ranges - 3) + " more words)";
            if (!why.empty())
            {
                ++out.mismatches;
                if (out.notes.size() < 4)
                    out.notes.push_back(k.label + ":" + why);
            }
            else if (nearly)
                ++out.close;
        };

        // ---- cases --------------------------------------------------------------------------
        std::map<std::string, std::pair<uint32_t, std::vector<Case>>> suite;
        auto add = [&](const char *name, uint32_t addr, Case k) { suite[name].first = addr; suite[name].second.push_back(std::move(k)); };

        const uint32_t sizes[] = {0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 33, 64, 100, 255};
        int seed = 1;
        const std::pair<uint32_t, uint32_t> offsets[] = {{0u, 0u}, {1u, 0u}, {0u, 3u}, {2u, 1u}};
        for (uint32_t n : sizes)
            for (auto [d, s] : offsets)
            {
                const int sd = seed++;
                add("memcpy", 0x1202B8u, {"n=" + std::to_string(n) + " d+" + std::to_string(d) + " s+" + std::to_string(s),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, sd); setReg(c, A0, B + d); setReg(c, A1, A + s); setReg(c, A2, n); }});
                add("memset", 0x120470u, {"n=" + std::to_string(n) + " d+" + std::to_string(d) + " c=" + std::to_string(s * 0x5A),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, sd); setReg(c, A0, B + d); setReg(c, A1, s == 3 ? 0x1A5u : s * 0x5Au); setReg(c, A2, n); }});
                add("memclr", 0x1015E8u, {"n=" + std::to_string(n) + " d+" + std::to_string(d),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, sd); setReg(c, A0, B + d); setReg(c, A1, n); }});
            }
        for (uint32_t n : {7u, 32u, 100u})
            for (uint32_t k : {1u, 3u, 4u, 16u})
            {
                const int sd = seed++;
                add("memmove", 0x120368u, {"up n=" + std::to_string(n) + " k=" + std::to_string(k),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, sd); setReg(c, A0, A + k); setReg(c, A1, A); setReg(c, A2, n); }});
                add("memmove", 0x120368u, {"down n=" + std::to_string(n) + " k=" + std::to_string(k),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, sd); setReg(c, A0, A); setReg(c, A1, A + k); setReg(c, A2, n); }});
            }
        const std::string hay = std::string("hello world") + '\0' + "abc\x81\x40z";
        for (int ch : {int('o'), int('z'), 0, 0x81, 0x181, -1})
            for (uint32_t n : {0u, 5u, 18u})
                add("memchr", 0x120140u, {"c=" + std::to_string(ch) + " n=" + std::to_string(n),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, 7); std::memcpy(m + A, hay.data(), hay.size()); setReg(c, A0, A); setReg(c, A1, static_cast<uint32_t>(ch)); setReg(c, A2, n); }});
        const std::pair<std::string, std::string> pairs[] = {
            {"abcdef", "abcxef"}, {"abc", "abc"}, {"", ""}, {"a", ""}, {"", "a"}, {"\x80" "a", "\x01" "a"},
            {"Liu Bei", "Liu Bei's"}, {"\x81\x40", "\x81\x41"}, {"zzz", "aaa"}};
        for (const auto &[l, r] : pairs)
        {
            for (uint32_t n : {0u, 1u, 3u, 4u, 8u})
                add("memcmp", 0x120220u, {"'" + l + "' '" + r + "' n=" + std::to_string(n),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, 9); putStr(m, A, l); putStr(m, B, r); setReg(c, A0, A); setReg(c, A1, B); setReg(c, A2, n); }});
            add("strcmp", 0x122490u, {"'" + l + "' '" + r + "'",
                [=](R5900Context &c, uint8_t *m) { fillPattern(m, 10); putStr(m, A, l); putStr(m, B, r); setReg(c, A0, A); setReg(c, A1, B); }});
            add("strcat", 0x122360u, {"'" + l + "' + '" + r + "'",
                [=](R5900Context &c, uint8_t *m) { fillPattern(m, 11); putStr(m, B, l); putStr(m, A, r); setReg(c, A0, B); setReg(c, A1, A); }});
        }
        for (const std::string s : {std::string(""), std::string("a"), std::string("hello"), std::string(300, 'x'), std::string("\x81\x40\x82\xa0")})
        {
            add("strlen", 0x1226F0u, {"len " + std::to_string(s.size()),
                [=](R5900Context &c, uint8_t *m) { fillPattern(m, 12); putStr(m, A, s); setReg(c, A0, A); }});
            add("strcpy", 0x1225D8u, {"len " + std::to_string(s.size()),
                [=](R5900Context &c, uint8_t *m) { fillPattern(m, 13); putStr(m, A, s); setReg(c, A0, B + 1); setReg(c, A1, A); }});
            for (uint32_t n : {0u, 3u, 10u, 20u})
                add("strncpy", 0x122828u, {"len " + std::to_string(s.size()) + " n=" + std::to_string(n),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, 14); putStr(m, A, s); setReg(c, A0, B); setReg(c, A1, A); setReg(c, A2, n); }});
        }
        const std::pair<int64_t, int64_t> divs[] = {{100, 7}, {-100, 7}, {100, -7}, {-100, -7}, {1ll << 40, 3}, {0, 5}, {7, 100},
                                                    {-(1ll << 50) + 3, 1ll << 20}, {0x7FFFFFFFFFFFFFFFll, 2}, {123456789012345ll, -98765}};
        for (auto [n, d] : divs)
            add("__divdi3", 0x124498u, {std::to_string(n) + "/" + std::to_string(d),
                [=](R5900Context &c, uint8_t *) { setReg(c, A0, static_cast<uint64_t>(n)); setReg(c, A1, static_cast<uint64_t>(d)); }});
        add("rand", 0x122028u, {"first call", [](R5900Context &, uint8_t *) {}});

        struct Fmt { const char *fmt; uint64_t a2, a3, t0; };
        const Fmt fmts[] = {
            {"%d", 0, 0, 0}, {"%d", static_cast<uint64_t>(-42), 0, 0}, {"%5d|", 42, 0, 0}, {"%-5d|", 42, 0, 0},
            {"%05d", static_cast<uint64_t>(-42), 0, 0}, {"%x", 0xBEEF, 0, 0}, {"%08X", 0xBEEF, 0, 0},
            {"%u", 0xFFFFFFFFu, 0, 0}, {"%c", 'K', 0, 0}, {"%s", C, 0, 0}, {"%10s|", C, 0, 0}, {"%-10s|", C, 0, 0},
            {"100%%", 0, 0, 0}, {"%d/%d", 7, 9, 0}, {"%ld", 123456789, 0, 0}, {"%hd", 70000, 0, 0},
            {"%.2f", dbits(3.14159), 0, 0}, {"%f", dbits(-0.5), 0, 0}, {"%e", dbits(12345.678), 0, 0},
            {"%3d%%", 85, 0, 0}, {"%s from %d to %d.", C, 7, 9}, {"%2d:%02d", 5, 7, 0}};
        for (const auto &f : fmts)
            add("sprintf", 0x122180u, {f.fmt,
                [=](R5900Context &c, uint8_t *m) { fillPattern(m, 15); putStr(m, A, f.fmt); putStr(m, C, "Liu Bei");
                    setReg(c, A0, B); setReg(c, A1, A); setReg(c, A2, f.a2); setReg(c, A3, f.a3); setReg(c, T0, f.t0); setReg(c, T1, 0); }});
        add("sprintf", 0x122180u, {"%s Shift-JIS",
            [](R5900Context &c, uint8_t *m) { fillPattern(m, 16); putStr(m, A, "[%s]"); putStr(m, C, "\x81\x40\x8a\xd6\x89\x48");
                setReg(c, A0, B); setReg(c, A1, A); setReg(c, A2, C); }});
        for (const std::string s : {std::string("A"), std::string("\x82\xa0"), std::string(""), std::string("\x81")})
            for (uint32_t n : {0u, 1u, 2u})
                add("_mbtowc_r", 0x120100u, {"'" + s + "' n=" + std::to_string(n),
                    [=](R5900Context &c, uint8_t *m) { fillPattern(m, 17); std::memset(m + D, 0, 0x400); putStr(m, A, s);
                        setReg(c, A0, D); setReg(c, A1, B); setReg(c, A2, A); setReg(c, A3, n); }});

        // Float helpers: the second float argument goes in both f13 and f14, so either ABI reading
        // (consecutive f12/f13, or o32-style f12/f14) sees the same value.
        for (float x : {0.0f, 0.1f, 0.5f, 0.785f, -0.3f})
            for (float y : {0.0f, 1e-8f})
            {
                add("__kernel_cosf", 0x11A308u, {std::to_string(x) + "," + std::to_string(y),
                    [=](R5900Context &c, uint8_t *) { c.f[12] = x; c.f[13] = y; c.f[14] = y; }, true});
                add("__kernel_sinf", 0x11ADB0u, {std::to_string(x) + "," + std::to_string(y) + ",0",
                    [=](R5900Context &c, uint8_t *) { c.f[12] = x; c.f[13] = y; c.f[14] = y; setReg(c, A0, 0); }, true});
                add("__kernel_sinf", 0x11ADB0u, {std::to_string(x) + "," + std::to_string(y) + ",1",
                    [=](R5900Context &c, uint8_t *) { c.f[12] = x; c.f[13] = y; c.f[14] = y; setReg(c, A0, 1); }, true});
            }
        for (float x : {0.5f, 2.0f, -4.0f, 100.0f, 12345.0f, -1e6f})
            add("__ieee754_rem_pio2f", 0x119DF0u, {std::to_string(x),
                [=](R5900Context &c, uint8_t *m) { fillPattern(m, 18); c.f[12] = x; setReg(c, A0, B); setReg(c, A1, B); }, true});

        // VU0 library: every function gets four 16-byte-aligned blocks of plausible floats as its
        // pointer arguments and a spread of float arguments; each uses the subset it takes.
        const std::pair<const char *, uint32_t> vu0[] = {
            {"sceVu0ApplyMatrix", 0x1278F8u}, {"sceVu0CameraMatrix", 0x127F28u}, {"sceVu0ClampVector", 0x127F00u},
            {"sceVu0ClipScreen3", 0x1284E8u}, {"sceVu0ClipScreen", 0x1284A0u}, {"sceVu0CopyMatrix", 0x127BB0u},
            {"sceVu0DivVectorXYZ", 0x127AC8u}, {"sceVu0DivVector", 0x127AA8u}, {"sceVu0DropShadowMatrix", 0x128208u},
            {"sceVu0InnerProduct", 0x127990u}, {"sceVu0InterVectorXYZ", 0x128458u}, {"sceVu0InterVector", 0x127AE8u},
            {"sceVu0InversMatrix", 0x127A38u}, {"sceVu0LightColorMatrix", 0x128098u}, {"sceVu0MulMatrix", 0x127928u},
            {"sceVu0NormalLightMatrix", 0x127FD8u}, {"sceVu0Normalize", 0x1279B8u}, {"sceVu0RotMatrixX", 0x127D60u},
            {"sceVu0RotMatrixY", 0x127E08u}, {"sceVu0RotMatrixZ", 0x127CB8u}, {"sceVu0RotMatrix", 0x127EB0u},
            {"sceVu0RotTransPersN", 0x128398u}, {"sceVu0RotTransPers", 0x1283F0u}, {"sceVu0TransMatrix", 0x127B70u},
            {"sceVu0TransposeMatrix", 0x1279F0u}, {"sceVu0UnitMatrix", 0x127C18u}, {"sceVu0ViewScreenMatrix", 0x128100u}};
        for (const auto &[name, addr] : vu0)
            for (uint32_t v = 0; v < 3; ++v)
            {
                const bool countArg = std::strcmp(name, "sceVu0RotTransPersN") == 0;
                add(name, addr, {"variant " + std::to_string(v),
                    [=](R5900Context &c, uint8_t *m) {
                        fillFloats(m, 100 + v);
                        setReg(c, A0, A); setReg(c, A1, B); setReg(c, A2, C);
                        setReg(c, A3, countArg ? 4u : D); setReg(c, T0, v & 1u);
                        const float fs[] = {0.5f, 1.25f, -0.75f, 0.3f, 2.0f, -1.5f, 0.125f, 3.0f};
                        for (int i = 0; i < 8; ++i)
                            c.f[12 + i] = fs[(i + v) % 8];
                    }, true});
            }

        // ---- run ----------------------------------------------------------------------------
        int totalMismatch = 0, totalCases = 0;
        for (const auto &[name, entry] : suite)
        {
            Outcome out;
            for (const Case &k : entry.second)
                runCase(name.c_str(), entry.first, k, out);
            if (out.unbound)
            {
                std::printf("[audit] %-24s 0x%06X unbound (the game's own code runs)\n", name.c_str(), entry.first);
                continue;
            }
            totalMismatch += out.mismatches;
            totalCases += out.cases;
            std::printf("[audit] %-24s 0x%06X cases=%-3d %s", name.c_str(), entry.first, out.cases,
                        out.mismatches ? "MISMATCH" : "same");
            if (out.mismatches)
                std::printf(" (%d)", out.mismatches);
            if (out.close)
                std::printf(" close-floats=%d", out.close);
            if (out.noReturn)
                std::printf(" no-return=%d", out.noReturn);
            std::printf("\n");
            for (const auto &n : out.notes)
                std::printf("[audit]     %s\n", n.c_str());
        }
        std::memcpy(ram, original.data(), kRamSize);
        std::printf("[audit] %d functions, %d cases, %d mismatching\n", static_cast<int>(suite.size()), totalCases, totalMismatch);
        std::fflush(stdout);
        return totalMismatch;
    }
}
