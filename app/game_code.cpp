// Where the recompiled game code lives: linked in (static developer build) or loaded from game DLLs (K2_GAME_DLL).
// docs/first-start-build.md steps 2 and 3.
#include "game_code.h"

#include "ps2_guest_host.h"
#include "settings.h"

#include <iostream>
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
    // LOAD_WITH_ALTERED_SEARCH_PATH: the DLL is named by its full path; it imports nothing, so no search happens.
    constexpr unsigned long kLoadWithAlteredSearchPath = 0x00000008u;

    // A loaded game DLL stays loaded for the life of the process: the function table points into it.
    void *loadDll(const char *name, std::string *error)
    {
        const std::filesystem::path path = kessen2::gameCodeDir() / name;
        if (path.is_relative())
            throw std::runtime_error("cannot find the exe's folder to load the game code");
        void *module = LoadLibraryExW(path.c_str(), nullptr, kLoadWithAlteredSearchPath);
        if (!module && error)
        {
            const unsigned long code = GetLastError();
            const std::u8string folder = path.parent_path().u8string(); // any folder name (never the ANSI code page)
            *error = std::string(name) + " could not be loaded from " + std::string(folder.begin(), folder.end()) +
                     " (error " + std::to_string(code) + "; security software may have removed or blocked it)";
        }
        return module;
    }

    template <typename T>
    T symbol(void *module, const char *name)
    {
        return module ? reinterpret_cast<T>(GetProcAddress(module, name)) : nullptr;
    }

    void *g_residentDll = nullptr;
#endif
}

namespace kessen2
{
    std::filesystem::path gameCodeDir() { return exeDir() / "game" / "code"; }

    bool loadGameCode(std::string &error)
    {
#if defined(K2_GAME_DLL)
        g_residentDll = loadDll("kessen2_game.dll", &error);
        const auto reg = symbol<Ps2GuestRegisterFn>(g_residentDll, "k2RegisterResident");
        if (!reg)
        {
            if (g_residentDll)
                error = "kessen2_game.dll has no k2RegisterResident";
            return false;
        }
#else
        const Ps2GuestRegisterFn reg = &k2RegisterResident;
#endif
#if defined(K2_PLAYER_BUILD)
        // The player's build always makes the audit set: app/vu0_ps2.cpp runs the game's own sceVu0 functions from it
        // (PS2 float rules), so the game must not start without it.
        if (!auditRegisterFn())
        {
            std::string why;
            void *m = loadDll("kessen2_audit.dll", &why);
            error = m ? std::string("kessen2_audit.dll has no k2RegisterAudit") : why;
            return false;
        }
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

    const K2OverlaySet *overlaySets(std::string &error)
    {
#if defined(K2_GAME_DLL)
        static void *module = loadDll("kessen2_overlays.dll", &error);
        const K2OverlaySet *sets = symbol<const K2OverlaySet *>(module, "k2OverlaySets");
        if (module && !sets)
            error = "kessen2_overlays.dll has no k2OverlaySets";
        return sets;
#else
        (void)error;
        return k2OverlaySets;
#endif
    }

    Ps2GuestRegisterFn auditRegisterFn()
    {
#if defined(K2_GAME_DLL)
        // A developer DLL build may lack it (then the host handlers run); a player build requires it (loadGameCode).
        static const Ps2GuestRegisterFn fn = symbol<Ps2GuestRegisterFn>(loadDll("kessen2_audit.dll", nullptr), "k2RegisterAudit");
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
