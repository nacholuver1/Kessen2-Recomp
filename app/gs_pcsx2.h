// The GS renderer: the toolkit's CPU rasteriser (default) or PCSX2's hardware GS (the kzgs library).
#pragma once

#include <cstdint>
#include <string>

class PS2Runtime;

namespace kessen2
{
    enum class GsRenderer
    {
        Cpu,    // PS2Recomp's CPU GS backend (default until the other one is proven)
        Pcsx2,  // PCSX2's hardware GS through kzgs (Direct3D 11), drawn into the same window
    };

    bool parseGsRenderer(const std::string &name, GsRenderer &out); // "cpu", "pcsx2"

    // After loadELF(), before run(): opens kzgs and installs the runtime's host-GS hook. Returns
    // false (with a message on stderr) when kzgs cannot open; the CPU renderer then stays.
    bool installGs(PS2Runtime &runtime, GsRenderer renderer);

    // While the game runs (any thread): PCSX2 GS internal resolution, 1..8. Returns the value applied, 0 when the
    // PCSX2 GS is not in use.
    int setGsUpscale(int upscale);

    // Any thread: the button pictures the PCSX2 GS draws: 0 the game's own, 1 redrawn PlayStation, 2 redrawn Xbox.
    void setGsButtonIcons(int style);

    // Any thread: the dialog font the PCSX2 GS draws: redrawn smooth, or the game's own.
    void setGsMenuFont(bool sharp);

    // Any thread: the battle HUD the PCSX2 GS draws: 0 the game's own, 1 lettering redrawn, 2 also upscaled frames.
    // The frames' picture goes in and out here (app/ai_hud.cpp): 512x128 RGBA reference, 2048x512 brightness.
    void setGsBattleHud(int mode);
    bool takeGsHudSource(uint32_t *rgba);
    void setGsHudFrames(const uint8_t *gray, const uint32_t *reference);

    // F9 bug capture: EE RAM, scratchpad and a short GS packet trace into <prefix>.ram/.spr/.gstrace.
    bool gsBugCapture(const std::string &prefix);
    // The last 8 pictures presented, oldest first: R real, I in-between. The screen may lag these by a picture or two.
    std::string gsRecentPictures();

    // After run(): closes kzgs (no-op for the CPU renderer).
    void shutdownGs();

    // One line for the exit statistics.
    std::string gsStats();

    // PS2X_PERF_LOG: packets handed to kzgs and host nanoseconds spent doing so, by PATH (1-3).
    void gsPerfCounters(uint64_t packets[4], uint64_t hostNs[4]);
}
