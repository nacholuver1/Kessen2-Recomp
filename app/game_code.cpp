// Where the recompiled game code lives: linked in (static developer build) or loaded from game DLLs (K2_GAME_DLL).
// docs/first-start-build.md step 2.
#include "game_code.h"

#include "ps2_guest_host.h"

#include <cstdio>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

// The function table the runtime branches through (ps2_runtime.h). The resident set fills it at start.
uint32_t g_ps2RecompiledFunctionTableBase = 0u;
uint32_t g_ps2RecompiledFunctionTableEnd = 0u;
uint32_t g_ps2RecompiledFunctionTableSlotCount = 0u;
PS2Runtime::RecompiledFunction *g_ps2RecompiledFunctionTable = nullptr;

#if defined(K2_GAME_DLL)
// Declared here rather than through <windows.h>, whose macros clash with the runtime's headers.
extern "C" __declspec(dllimport) void *__stdcall LoadLibraryExW(const wchar_t *name, void *file, unsigned long flags);
extern "C" __declspec(dllimport) void *__stdcall GetProcAddress(void *module, const char *name);
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameW(void *module, wchar_t *name, unsigned long size);
extern "C" __declspec(dllimport) unsigned long __stdcall GetLastError();
#else
extern "C" int32_t k2RegisterResident(const Ps2HostApi *api, Ps2GuestTable *table);
extern "C" int32_t k2_guest_probe(void (*hostCallback)(void *), void *arg, int32_t value);
#if defined(K2_AUDIT_SET)
extern "C" int32_t k2RegisterAudit(const Ps2HostApi *api, Ps2GuestTable *table);
#endif
#endif

namespace
{
#if defined(K2_GAME_DLL)
    constexpr unsigned long kLoadWithAlteredSearchPath = 0x00000008u;

    std::wstring exeFolder()
    {
        // Never a relative name: a failed or truncated lookup is an error, not "the current folder".
        static wchar_t path[32768];
        const unsigned long n = GetModuleFileNameW(nullptr, path, 32768u);
        const std::wstring s(path, n < 32768u ? n : 0u);
        const size_t slash = s.find_last_of(L"\\/");
        if (n == 0u || n >= 32768u || slash == std::wstring::npos)
            throw std::runtime_error("cannot find the exe's folder to load the game DLLs");
        return s.substr(0, slash + 1);
    }

    // A loaded game DLL stays loaded for the life of the process: the function table points into it.
    void *loadDll(const std::string &name)
    {
        const std::wstring path = exeFolder() + std::wstring(name.begin(), name.end());
        return LoadLibraryExW(path.c_str(), nullptr, kLoadWithAlteredSearchPath);
    }

    template <typename Fn>
    Fn symbol(void *module, const char *name)
    {
        return module ? reinterpret_cast<Fn>(GetProcAddress(module, name)) : nullptr;
    }

    std::map<std::string, Ps2GuestRegisterFn> g_overlays; // tag -> k2_register, loaded on first use
    void *g_residentDll = nullptr;
#endif
}

namespace kessen2
{
    bool loadGameCode(std::string &error)
    {
#if defined(K2_GAME_DLL)
        g_residentDll = loadDll("kessen2_game.dll");
        const auto reg = symbol<Ps2GuestRegisterFn>(g_residentDll, "k2_register");
        if (!reg)
        {
            error = g_residentDll ? "kessen2_game.dll has no k2_register" :
                                    "kessen2_game.dll not found next to the exe (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
#else
        const Ps2GuestRegisterFn reg = &k2RegisterResident;
#endif
        const int32_t r = ps2GuestRegisterResident(reg);
        if (r != PS2_GUEST_OK)
        {
            error = std::string("the game code ") + ps2GuestErrorText(r);
            return false;
        }
        std::cout << "[kessen2] game code: " << gameCodeKind() << ", " << g_ps2RecompiledFunctionTableSlotCount
                  << " slots from 0x" << std::hex << g_ps2RecompiledFunctionTableBase << std::dec << std::endl;
        return true;
    }

    Ps2GuestRegisterFn overlayRegisterFn(const char *tag)
    {
#if defined(K2_GAME_DLL)
        const auto it = g_overlays.find(tag);
        if (it != g_overlays.end())
            return it->second;
        const Ps2GuestRegisterFn fn = symbol<Ps2GuestRegisterFn>(loadDll(std::string("kessen2_ovl_") + tag + ".dll"), "k2_register");
        g_overlays.emplace(tag, fn);
        return fn;
#else
        (void)tag;
        return nullptr; // the registry table holds the linked-in functions
#endif
    }

    Ps2GuestRegisterFn auditRegisterFn()
    {
#if defined(K2_GAME_DLL)
        static const Ps2GuestRegisterFn fn = symbol<Ps2GuestRegisterFn>(loadDll("kessen2_audit.dll"), "k2_register");
        return fn;
#elif defined(K2_AUDIT_SET)
        return &k2RegisterAudit;
#else
        return nullptr;
#endif
    }

    GuestProbeFn guestProbeFn()
    {
#if defined(K2_GAME_DLL)
        return symbol<GuestProbeFn>(g_residentDll, "k2_guest_probe");
#else
        return &k2_guest_probe;
#endif
    }

    const char *gameCodeKind()
    {
#if defined(K2_GAME_DLL)
        return "game DLLs";
#else
        return "linked in";
#endif
    }
}
