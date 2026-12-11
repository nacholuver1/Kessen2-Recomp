// MSVC-built side of app/clang_abi_shim.h (only linked with K2_CLANG_GAME_DIR): calls PS2Runtime::Load128 with MSVC's
// return convention and hands the result back through a pointer.
#include "ps2_runtime.h"
extern "C" void k2_clang_load128(PS2Runtime *rt, uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, void *out)
{
    const __m128i v = rt->Load128(rdram, ctx, vaddr);
    _mm_storeu_si128(static_cast<__m128i *>(out), v);
}
