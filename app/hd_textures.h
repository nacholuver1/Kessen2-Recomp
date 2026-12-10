// HD textures (opt-in): the player's own PC makes 4x copies of the game's textures from their disc with Real-ESRGAN,
// and the renderer draws them in place of the originals. Nothing made is shipped or committed (derived game data).
//   Making them: `kessen2 --make-hd-textures --iso <disc>`, or the launcher's HD Textures row, which runs that as a
//   child process. They go to textures\SCUS-97402\replacements, the folder and names PCSX2's texture replacement
//   reads (the serial is the one external/kzgs reports).
//   Left as they are: the 512x128 lettering and HUD sheets (the game draws its own sharp versions), anything
//   under 16 texels a side, single-colour textures, and pictures the game builds while it runs.
//   The maps (China and the provinces) are bigger than a texture and the game draws a window of one, so each is made
//   whole, 2x, into textures\SCUS-97402\maps; the renderer finds the window in it (external/kzgs/src/kz_maps.cpp).
//   The map's building sprites and place names come on shared 16-colour sheets drawn under changing palettes: each
//   is kept as palette blends at 4x, in the same folder.
//   Where upscaling would wipe a texture's fine grain (grass, earth), the pack holds the original instead.
//   A texture file lost or damaged later is simply drawn as the original; --make-hd-textures makes it again.
#pragma once

#include <filesystem>
#include <string>

namespace kessen2
{
    std::filesystem::path hdTexturesDir();                    // exeDir()/textures/SCUS-97402
    int hdTexturesMake(const std::filesystem::path &iso);     // the step itself; "progress <0-1> <text>" lines; exit code
    bool hdTexturesMade();                                    // every texture made with the current recipe

    // The launcher runs the step as a child process of this exe.
    void hdTexturesSetIso(const std::filesystem::path &iso);
    void hdTexturesJobStart();
    void hdTexturesJobStop();
    bool hdTexturesJobRunning();
    bool hdTexturesJobFailed();
    double hdTexturesJobProgress();
    std::string hdTexturesJobMessage();
}
