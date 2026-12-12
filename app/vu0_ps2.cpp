// The toolkit's sceVu0 handlers use host floats: an exponent-255 word (an ordinary number on the PS2) is NaN here, so
// garbage that the PS2 multiplies by 0 survives. For the vertex blend, matrix apply, rotation, normalize, divide and dot product functions the game's
// own copies run instead (recompiled with PS2 float rules; the audit set, tools/py/make_audit_set.py).
// With diagnostics on (PS2X_PERF_LOG) the old handler runs too (first million calls), until a line is logged for that function saying it
// would have made a NaN, or zero where the game's code gives a value.
#include "vu0_ps2.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>

#include "game_code.h"
#include "ps2_guest_host.h"

#if defined(K2_AUDIT_SET)

namespace ps2_stubs
{
    void sceVu0ApplyMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0InterVector(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0InterVectorXYZ(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0RotMatrixX(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0RotMatrixY(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0RotMatrixZ(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0RotMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0InnerProduct(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0Normalize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0DivVector(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    void sceVu0DivVectorXYZ(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
}

namespace
{
    struct Function
    {
        const char *name;
        uint32_t start, end;                      // guest range: the entry and any resume points inside it
        PS2Runtime::RecompiledFunction old;       // the toolkit's handler, nullptr: nothing to compare
        uint32_t words;                           // size of the result at $a0; 0: the result is $f0
    };
    constexpr Function kFunctions[] = {
        {"sceVu0InnerProduct", 0x00127990u, 0x001279B8u, ps2_stubs::sceVu0InnerProduct, 0},
        {"sceVu0Normalize", 0x001279B8u, 0x001279ECu, ps2_stubs::sceVu0Normalize, 4},
        {"sceVu0DivVector", 0x00127AA8u, 0x00127AC8u, ps2_stubs::sceVu0DivVector, 4},
        {"sceVu0DivVectorXYZ", 0x00127AC8u, 0x00127AE8u, ps2_stubs::sceVu0DivVectorXYZ, 4},
        {"sceVu0ApplyMatrix", 0x001278F8u, 0x00127924u, ps2_stubs::sceVu0ApplyMatrix, 4},
        {"sceVu0InterVector", 0x00127AE8u, 0x00127B10u, ps2_stubs::sceVu0InterVector, 4},
        {"sceVu0InterVectorXYZ", 0x00128458u, 0x00128484u, ps2_stubs::sceVu0InterVectorXYZ, 4},
        {"_sceVu0ecossin", 0x00127C40u, 0x00127CB8u, nullptr, 0},
        {"sceVu0RotMatrixZ", 0x00127CB8u, 0x00127D5Cu, ps2_stubs::sceVu0RotMatrixZ, 16},
        {"sceVu0RotMatrixX", 0x00127D60u, 0x00127E08u, ps2_stubs::sceVu0RotMatrixX, 16},
        {"sceVu0RotMatrixY", 0x00127E08u, 0x00127EB0u, ps2_stubs::sceVu0RotMatrixY, 16},
        {"sceVu0RotMatrix", 0x00127EB0u, 0x00127F00u, ps2_stubs::sceVu0RotMatrix, 16},
    };
    constexpr size_t kCount = sizeof(kFunctions) / sizeof(kFunctions[0]);
    PS2Runtime::RecompiledFunction g_game[kCount] = {};
    bool g_reported[kCount] = {}; // game thread only
    bool g_compare = false;
    uint32_t g_compared[kCount] = {};              // game thread only
    constexpr uint32_t kCompareCalls = 1000000u;   // per function: the comparison costs time on hot ones

    template <size_t I>
    void checked(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const Function &f = kFunctions[I];
        const uint32_t dst = getRegU32(ctx, 4), ra = getRegU32(ctx, 31);
        uint8_t *to = !g_compare || g_reported[I] || g_compared[I] >= kCompareCalls ? nullptr : getMemPtr(rdram, dst); // $a0: the output, or an input when words is 0
        if (!to)
        {
            g_game[I](rdram, ctx, runtime);
            return;
        }
        ++g_compared[I];
        uint32_t before[16], old[16], now[16];
        std::memcpy(before, to, f.words * 4);
        static const auto copy = std::make_unique<R5900Context>(); // reused: no allocation per call
        *copy = *ctx;
        f.old(rdram, copy.get(), runtime);
        std::memcpy(old, to, f.words * 4);
        std::memcpy(to, before, f.words * 4); // the inputs may alias the output
        g_game[I](rdram, ctx, runtime);
        if (ctx->pc != ra)
            return;
        std::memcpy(now, to, f.words * 4);
        if (!f.words)
        {
            std::memcpy(&old[0], &copy->f[0], 4);
            std::memcpy(&now[0], &ctx->f[0], 4);
        }
        for (uint32_t i = 0; i < (f.words ? f.words : 1u); ++i)
        {
            float was, is;
            std::memcpy(&was, &old[i], 4);
            std::memcpy(&is, &now[i], 4);
            if (old[i] != now[i] && (std::isnan(was) || (was == 0.0f && std::fabs(is) > 0.001f)))
            {
                g_reported[I] = true;
                std::cout << "[vu0ps2] " << f.name << " from 0x" << std::hex << ra << ": the old handler gave " << old[i]
                          << " where the game's own code gives " << now[i] << std::dec << std::endl;
                break;
            }
        }
    }

    template <size_t... I>
    int install(PS2Runtime &runtime, const std::vector<PS2Runtime::RecompiledFunction> &table, uint32_t base,
                std::index_sequence<I...>)
    {
        int failed = 0;
        auto one = [&](size_t i, PS2Runtime::RecompiledFunction wrapper)
        {
            const Function &f = kFunctions[i];
            // The table covers the audit set's own range: a set without this function (other rows) is a failure here,
            // never an index past the table.
            if (f.start < base || f.end <= f.start || ((f.end - 4u - base) >> 2) >= table.size())
            {
                ++failed;
                return;
            }
            g_game[i] = table[(f.start - base) >> 2];
            if (!g_game[i] || !runtime.replaceFunction(f.start, f.old ? wrapper : g_game[i]))
            {
                ++failed;
                return;
            }
            for (uint32_t a = f.start + 4; a < f.end; a += 4) // resume points after a call inside the function
                if (table[(a - base) >> 2])
                    runtime.registerFunction(a, table[(a - base) >> 2]);
        };
        (one(I, &checked<I>), ...);
        return failed;
    }
}
#endif

namespace kessen2
{
    void installVu0Ps2(PS2Runtime &runtime)
    {
#if defined(K2_AUDIT_SET)
        constexpr uint32_t base = 0x00100000u;
        const Ps2GuestRegisterFn registerAudit = kessen2::auditRegisterFn();
        uint32_t auditBegin = 0u, auditEnd = 0u;
        if (!registerAudit || ps2GuestQuery(registerAudit, "audit", auditBegin, auditEnd) != PS2_GUEST_OK || auditEnd < base)
        {
            std::cout << "[kessen2] sceVu0 functions on the game's own code: audit set not loaded" << std::endl;
            return;
        }
        std::vector<PS2Runtime::RecompiledFunction> table(((auditEnd - base) >> 2) + 1u);
        if (ps2GuestFill(registerAudit, "audit", base, table) != PS2_GUEST_OK)
        {
            std::cout << "[kessen2] sceVu0 functions on the game's own code: audit set did not register" << std::endl;
            return;
        }
        g_compare = std::getenv("PS2X_PERF_LOG") != nullptr;
        const int failed = install(runtime, table, base, std::make_index_sequence<kCount>{});
        std::cout << "[kessen2] sceVu0 functions on the game's own code (PS2 floats): " << kCount - failed << " of "
                  << kCount << std::endl;
#else
        (void)runtime;
        std::cout << "[kessen2] sceVu0 functions on the game's own code: NOT BUILT (no audit set)" << std::endl;
#endif
    }
}
