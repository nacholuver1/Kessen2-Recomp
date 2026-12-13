// Sharper battle HUD frames: the player's own PC upscales the game's HUD sheet with Real-ESRGAN, once. Nothing made
// is shipped or committed (derived game data). The renderer (external/kzgs, kz_hud) draws the lettering itself and
// takes only the picture's brightness for the frames.
//   The reference picture comes from the running game the first time a battle shows it, and is kept in
//   exeDir()/hud/source.bin; the upscaled brightness goes beside it in frames.bin.
//   Getting the upscaler (45 MB, SHA-256 pinned): the launcher's Battle HUD row, or `kessen2 --get-ai-hud`.
#pragma once

#include <string>

namespace kessen2
{
    // The same Real-ESRGAN for the HD texture pack (hd_textures.cpp): download if missing; one run, waited for.
    bool aiUpscalerGet(std::string *why = nullptr); // false: `why` says which step failed and the cause
    bool aiUpscalerRun(const std::wstring &args);
    bool aiHudToolPresent();    // the upscaler is unpacked next to the exe
    void aiHudLoad();           // before the game starts: hands frames made earlier to the renderer
    void aiHudFrame();          // each presented frame: makes the frames, in the background, when the game shows the sheet
    int aiHudGet();             // --get-ai-hud: downloads the upscaler, makes the frames if the reference is there
    void aiHudDownloadStart();  // the same download for the launcher, in the background
    bool aiHudDownloading();
    std::string aiHudMessage(); // what went wrong, or empty
    void aiHudShutdown();       // before the program ends: stops a running tool and waits for the background work
}
