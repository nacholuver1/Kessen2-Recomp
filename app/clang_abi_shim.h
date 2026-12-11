// Force-included (-include) into every clang-compiled generated-code unit (tools/build_game_clang.py; docs/first-start-build.md
// step 1). MSVC returns `union __m128i` from a member function through a hidden pointer, clang returns its vector __m128i in
// xmm0, so a direct call to PS2Runtime::Load128 across the MSVC/clang boundary reads garbage (found 2026-12-11: access
// violation in the first guest 128-bit load). The calls go through MSVC-built thunks (app/clang_abi_thunks.cpp) that pass the
// value by pointer. No runtime header changes.
#pragma once
#include "ps2_runtime_macros.h"
#include "ps2_runtime.h"
extern "C" void k2_clang_load128(PS2Runtime *rt, uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, void *out);
#undef READ128
#define READ128(addr) ([&]() -> __m128i {                          \
    uint32_t _addr = (uint32_t)(addr);                             \
    if (PS2Runtime::isSpecialAddress(_addr))                       \
    {                                                              \
        __m128i _v;                                                \
        k2_clang_load128(runtime, rdram, ctx, _addr, &_v);         \
        return _v;                                                 \
    }                                                              \
    return FAST_READ128(_addr); }())
