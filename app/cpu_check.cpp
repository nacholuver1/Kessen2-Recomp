// The processor check, run before main and before the exe's ordinary static initialisers (only the compiler segment, used
// by app/early_env.cpp, which has no AVX2 code, runs earlier): PCSX2's GS, SPU2 and VU
// code (kzgs, kzspu2, kzvu) is compiled with /arch:AVX2 and some of it runs while the exe starts, so on an older CPU
// the exe would crash before main could say why. This file is compiled for the baseline x64 (no /arch flag) and its
// one object is placed in the "lib" initialiser segment, which the C runtime runs before the user segment.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>

namespace kessen2
{
    // Everything /arch:AVX2 lets MSVC emit, plus x86-64-v2 for the clang-built game code.
    bool cpuHasRequiredFeatures()
    {
        int r[4];
        __cpuid(r, 0);
        const int maxLeaf = r[0];
        if (maxLeaf < 7)
            return false;
        __cpuid(r, 1);
        const int ecx1 = r[2];
        const int need1 = (1 << 0) | (1 << 9) | (1 << 12) | (1 << 13) | (1 << 19) | (1 << 20) | (1 << 22) | (1 << 23) |
                          (1 << 27) | (1 << 28) | (1 << 29); // SSE3 SSSE3 FMA CX16 SSE4.1 SSE4.2 MOVBE POPCNT OSXSAVE AVX F16C
        if ((ecx1 & need1) != need1)
            return false;
        if ((_xgetbv(0) & 6) != 6) // the OS saves the AVX registers
            return false;
        __cpuidex(r, 7, 0);
        const int need7 = (1 << 3) | (1 << 5) | (1 << 8); // BMI1 AVX2 BMI2
        if ((r[1] & need7) != need7)
            return false;
        __cpuid(r, int(0x80000001));
        return (r[2] & 1) && (r[2] & (1 << 5)); // LAHF/SAHF, LZCNT
    }

    const wchar_t *cpuTooOldText()
    {
        return L"This PC's processor is too old for Kessen II PC.\n\nIt needs AVX2 (Intel Core 4th generation "
               L"\"Haswell\", 2013, or AMD \"Excavator\" / Ryzen, 2015, or newer).";
    }
}

namespace
{
#pragma warning(push)
#pragma warning(disable : 4073) // initialisers put in library initialisation area: on purpose
#pragma init_seg(lib)
#pragma warning(pop)
    struct EarlyCpuCheck
    {
        EarlyCpuCheck()
        {
            if (kessen2::cpuHasRequiredFeatures())
                return;
            // No C++ streams yet: the message box (unless a script asked for none), then exit code 26.
            if (!GetEnvironmentVariableW(L"K2_NO_MESSAGE_BOX", nullptr, 0))
                MessageBoxW(nullptr, kessen2::cpuTooOldText(), L"Kessen II PC", MB_OK | MB_ICONERROR);
            ExitProcess(26);
        }
    } g_earlyCpuCheck;
}
