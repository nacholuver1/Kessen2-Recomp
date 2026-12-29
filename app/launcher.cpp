// Pre-game launcher, drawn with raylib in a window of its own that closes before the game's opens.
//
// Layout and controls follow our Crimson Skies launcher (src/common/launcher.cpp, MIT, itself after the Blitz
// recomps' launcher and darkuni's recomp menus, https://github.com/darkuni/outrun-arcade-recomp, MIT): a centred
// panel of "Label  < value >" rows, a note line for the selected row, Up/Down to pick, Left/Right/Enter or a click to
// change; keyboard, mouse or controller. The look follows Kessen II's own screens (dark lacquer, gold serif titles
// with a soft glow, parchment tones, the ringed astrolabe of the battle title cards), all drawn: no game art.
#include "launcher.h"
#include "ai_hud.h"
#include "ai_movies.h"
#include "card_import.h"
#include "disc_finder.h"
#include "hd_textures.h"

#include "settings.h"
#include "win_platform.h"

#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace kessen2
{
    namespace
    {
        // palette, from the game's title cards and campaign map
        const Color kGold{226, 184, 104, 255};      // titles, borders, arrows
        const Color kGoldDim{150, 112, 58, 255};
        const Color kCream{244, 230, 198, 255};     // the selected row
        const Color kTan{186, 164, 128, 255};       // the other rows
        const Color kFaded{112, 98, 80, 255};       // rows that do not apply
        const Color kLacquer{142, 28, 20, 255};     // the selection bar, warnings
        const Color kInk{14, 10, 8, 255};

        Font g_font{}, g_title{}, g_italic{};

        Font loadFont(const char *file, int px)
        {
            const std::string path = std::string("C:/Windows/Fonts/") + file;
            if (FileExists(path.c_str()))
            {
                Font f = LoadFontEx(path.c_str(), px, nullptr, 0);
                if (f.texture.id != 0)
                {
                    GenTextureMipmaps(&f.texture);
                    SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
                    return f;
                }
            }
            return GetFontDefault();
        }

        void loadFonts()
        {
            // Palatino Linotype ships with every Windows since XP; Georgia, then raylib's own font, if it is missing.
            g_font = loadFont(FileExists("C:/Windows/Fonts/pala.ttf") ? "pala.ttf" : "georgia.ttf", 48);
            g_title = loadFont(FileExists("C:/Windows/Fonts/palab.ttf") ? "palab.ttf" : "georgiab.ttf", 128);
            g_italic = loadFont(FileExists("C:/Windows/Fonts/palai.ttf") ? "palai.ttf" : "georgiai.ttf", 48);
        }

        void unloadFonts()
        {
            const Font def = GetFontDefault();
            for (Font *f : {&g_font, &g_title, &g_italic})
                if (f->texture.id != def.texture.id)
                    UnloadFont(*f);
        }

        float textWidth(const Font &f, const std::string &s, float size, float spacing = 0.0f)
        {
            return MeasureTextEx(f, s.c_str(), size, spacing).x;
        }

        void text(const Font &f, const std::string &s, float x, float y, float size, Color c, float spacing = 0.0f)
        {
            DrawTextEx(f, s.c_str(), {x, y}, size, spacing, c);
        }

        void textCentred(const Font &f, const std::string &s, float cx, float y, float size, Color c, float spacing = 0.0f)
        {
            text(f, s, cx - textWidth(f, s, size, spacing) * 0.5f, y, size, c, spacing);
        }

        // Gold title with the soft halo of the game's title cards.
        void glowTitle(const std::string &s, float cx, float y, float size)
        {
            const float spacing = size * 0.12f;
            const float w = textWidth(g_title, s, size, spacing);
            for (int r = 3; r >= 1; --r)
                for (int k = 0; k < 8; ++k)
                {
                    const float a = k * PI / 4.0f, d = r * size * 0.018f;
                    text(g_title, s, cx - w * 0.5f + std::cos(a) * d, y + std::sin(a) * d, size,
                         Color{255, 214, 150, (unsigned char)(26 / r)}, spacing);
                }
            text(g_title, s, cx - w * 0.5f + size * 0.03f, y + size * 0.04f, size, Color{0, 0, 0, 190}, spacing);
            text(g_title, s, cx - w * 0.5f, y, size, kGold, spacing);
        }

        // Ink-wash hills: layered ridges from a fixed sum of sines, darker toward the front.
        void hills(float w, float h, float base, float amp, float seed, Color c)
        {
            const int n = 96;
            float px = 0.0f, py = 0.0f;
            for (int i = 0; i <= n; ++i)
            {
                const float x = w * i / n;
                const float t = x / w * 6.2831f;
                const float y = base - amp * (0.55f * std::sin(t * 1.3f + seed) + 0.3f * std::sin(t * 3.1f + seed * 2.0f) +
                                              0.15f * std::sin(t * 7.7f + seed * 3.0f) + 0.6f);
                if (i > 0)
                {
                    DrawTriangle({px, py}, {px, h}, {x, y}, c);
                    DrawTriangle({x, y}, {px, h}, {x, h}, c);
                }
                px = x;
                py = y;
            }
        }

        void backdrop(float w, float h, float t)
        {
            DrawRectangleGradientV(0, 0, int(w), int(h * 0.6f), Color{40, 26, 18, 255}, Color{22, 15, 11, 255});
            DrawRectangleGradientV(0, int(h * 0.6f), int(w), int(h * 0.4f) + 1, Color{22, 15, 11, 255}, kInk);
            // the astrolabe: concentric rings with tick marks, turning slowly
            const Vector2 c{w * 0.5f, h * 0.58f};
            const float R = std::max(w, h) * 0.62f;
            const Color ring{200, 160, 96, 22};
            for (int i = 1; i <= 7; ++i)
                DrawRing(c, R * i / 7.0f - 1.0f, R * i / 7.0f + 0.6f, 0.0f, 360.0f, 180, ring);
            for (int i = 2; i <= 7; i += 2)
            {
                const float r0 = R * (i - 1) / 7.0f, r1 = R * i / 7.0f;
                const float turn = t * (i % 4 == 0 ? 1.5f : -1.0f);
                const int ticks = 24 * i;
                for (int k = 0; k < ticks; ++k)
                {
                    const float a = (k * 360.0f / ticks + turn) * DEG2RAD;
                    const float len = (k % 4 == 0) ? 0.45f : 0.2f;
                    DrawLineEx({c.x + std::cos(a) * r1, c.y + std::sin(a) * r1},
                               {c.x + std::cos(a) * (r1 - (r1 - r0) * len), c.y + std::sin(a) * (r1 - (r1 - r0) * len)},
                               1.0f, Color{200, 160, 96, 18});
                }
            }
            hills(w, h, h * 0.80f, h * 0.16f, 0.7f, Color{30, 22, 17, 200});
            hills(w, h, h * 0.88f, h * 0.12f, 2.3f, Color{20, 15, 12, 230});
            hills(w, h, h * 0.95f, h * 0.08f, 4.1f, Color{12, 9, 7, 255});
            // vignette
            const float e = w * 0.2f;
            DrawRectangleGradientH(0, 0, int(e), int(h), Color{0, 0, 0, 160}, Color{0, 0, 0, 0});
            DrawRectangleGradientH(int(w - e), 0, int(e) + 1, int(h), Color{0, 0, 0, 0}, Color{0, 0, 0, 160});
        }

        void diamond(float x, float y, float r, Color c)
        {
            DrawTriangle({x, y - r}, {x - r, y}, {x + r, y}, c);
            DrawTriangle({x - r, y}, {x, y + r}, {x + r, y}, c);
        }

        void panelFrame(Rectangle p)
        {
            DrawRectangleRec(p, Color{8, 6, 5, 190});
            DrawRectangleLinesEx(p, 2.0f, kGoldDim);
            const Rectangle in{p.x + 6, p.y + 6, p.width - 12, p.height - 12};
            DrawRectangleLinesEx(in, 1.0f, Color{kGoldDim.r, kGoldDim.g, kGoldDim.b, 120});
            for (const Vector2 v : {Vector2{p.x, p.y}, Vector2{p.x + p.width, p.y}, Vector2{p.x, p.y + p.height},
                                    Vector2{p.x + p.width, p.y + p.height}})
                diamond(v.x, v.y, 7.0f, kGold);
        }

        // ---- rows ----
        enum Page { kMain, kKeys, kPad, kGfx, kMouse };
        // The memory card folder the game will open, set by main (mc0 beside the boot ELF).
        std::filesystem::path g_cardFolder;
        std::filesystem::path cardFolder() { return g_cardFolder.empty() ? exeDir() / "game" / "disc" / "mc0" : g_cardFolder; }

        enum MainRow { kStart, kAspect, kWide2d, kDisplay, kResolution, kGraphics, kMovies, kAiMovies, kHdTextures, kVoice, kFps, kSmooth60, kVsync, kFrameGen, kDiag, kVolume, kSoundEngine, kKeyboard, kController, kMouseRow,
                       kButtonIcons, kMenuFont, kBattleHud, kRumble, kCardBackup, kImportSave, kLauncherRow, kUiScale, kLogs, kShots, kReset, kQuit, kMainRows };
        enum GfxRow { gUpscale, gRenderer, gAntiAliasing, gFilter, gAniso, gEdgeAA, gSharpen, gFineDepth, gFarSoldiers, gBack, kGfxRows };

        // The mouse page: three settings, one row per mouse button or wheel direction, Back.
        enum MouseRows { mOn, mStick, mSens, mFirstButton, mBack = mFirstButton + kMouseSourceCount, kMouseRowCount };

        std::string mouseLabel(int r)
        {
            if (r == mOn) return "Mouse";
            if (r == mStick) return "Movement Drives";
            if (r == mSens) return "Sensitivity";
            return r < mBack ? mouseSourceName(r - mFirstButton) : "Back";
        }

        std::string mouseValue(const Settings &s, int r)
        {
            if (r == mOn) return s.mouse ? "On" : "Off";
            if (r == mStick) return s.mouseRightStick ? "Right stick" : "Left stick";
            if (r == mSens) return std::to_string(s.mouseSensitivity);
            return r < mBack ? mouseActionName(s.mouseButtons[r - mFirstButton]) : "";
        }

        const char *mouseNote(int r)
        {
            if (r == mOn) return "Click in the game to use the mouse; F2 gives it back. The keyboard and a controller keep working.";
            if (r == mStick) return "The stick the movement pushes. A button set to Other stick switches while held.";
            if (r == mSens) return "Higher: the stick reaches full push with slower movement.";
            return r < mBack ? "The PS2 button this presses." : "Back to the main page.";
        }

        void changeMouse(Settings &s, int r, int dir)
        {
            if (r == mOn) s.mouse = !s.mouse;
            else if (r == mStick) s.mouseRightStick = !s.mouseRightStick;
            else if (r == mSens) s.mouseSensitivity = std::clamp(s.mouseSensitivity + dir, 1, 10);
            else if (r < mBack)
            {
                const int source = r - mFirstButton;
                int &a = s.mouseButtons[source];
                // Other stick (buttons only: a wheel notch cannot be held), none, then the PS2 buttons.
                const int lowest = source < kMouseWheelUp ? kMouseOtherStick : kMouseNone;
                const int n = kPadButtonInputs - lowest;
                a = (std::max(a, lowest) - lowest + dir + n) % n + lowest;
            }
            else
                return;
            saveSettings(s);
        }

        const char *const kRenderers[] = {"d3d11", "d3d12", "vulkan"};
        const char *const kAAs[] = {"off", "fxaa", "smaa"};
        const char *const kFilters[] = {"ps2", "forced", "forced_sprites", "nearest"};
        const int kAnisos[] = {0, 2, 4, 8, 16};

        template <typename T, size_t N>
        int indexIn(const T (&arr)[N], const T &v)
        {
            for (size_t i = 0; i < N; ++i)
                if (arr[i] == v)
                    return int(i);
            return 0;
        }
        int indexIn(const char *const (&arr)[3], const std::string &v) { for (int i = 0; i < 3; ++i) if (v == arr[i]) return i; return 0; }
        int indexIn(const char *const (&arr)[4], const std::string &v) { for (int i = 0; i < 4; ++i) if (v == arr[i]) return i; return 0; }

        std::string gfxLabel(int r)
        {
            switch (r)
            {
            case gUpscale: return "Internal Resolution";
            case gRenderer: return "Renderer";
            case gAntiAliasing: return "Anti-Aliasing";
            case gFilter: return "Texture Filtering";
            case gAniso: return "Anisotropic Filtering";
            case gEdgeAA: return "Edge Anti-Aliasing";
            case gSharpen: return "Sharpening";
            case gFineDepth: return "Fine Depth";
            case gFarSoldiers: return "Far Soldiers";
            default: return "Back";
            }
        }

        std::string gfxValue(const Settings &s, int r)
        {
            switch (r)
            {
            case gUpscale: return std::to_string(s.upscale) + "x  (" + std::to_string(640 * s.upscale) + " x " + std::to_string(448 * s.upscale) + ")";
            case gRenderer: return s.renderer == "d3d12" ? "Direct3D 12" : s.renderer == "vulkan" ? "Vulkan" : "Direct3D 11";
            case gAntiAliasing: return s.antiAliasing == "fxaa" ? "FXAA" : s.antiAliasing == "smaa" ? "SMAA" : "Off";
            case gFilter:
                return s.textureFilter == "forced" ? "Bilinear (forced)" : s.textureFilter == "forced_sprites" ? "Bilinear (except sprites)"
                       : s.textureFilter == "nearest" ? "Nearest" : "As the PS2 (default)";
            case gAniso: return s.anisotropy ? std::to_string(s.anisotropy) + "x" : "Off";
            case gEdgeAA: return s.edgeAA ? "On" : "Off";
            case gSharpen: return s.sharpening ? "On" : "Off";
            case gFineDepth: return s.fineDepth ? "On" : "Off";
            case gFarSoldiers: return s.farSoldiers ? "On" : "Off";
            default: return "";
            }
        }

        const char *gfxNote(const Settings &s, int r)
        {
            switch (r)
            {
            case gUpscale: return "Draws the game at a higher resolution. Sharper, costs graphics card time. F3 / F4 in game.";
            case gRenderer: return "Direct3D 11 is tested most. Try 12 or Vulkan if your graphics driver has trouble.";
            case gAntiAliasing:
                return s.antiAliasing == "smaa" && s.renderer != "d3d11" ? "SMAA works with Direct3D 11 only."
                                                                          : "Smooths jagged edges. SMAA is sharper, FXAA is cheaper.";
            case gFilter: return "Smoothing of textures. As the PS2 is accurate; Forced smooths everything; Nearest is crisp.";
            case gAniso: return "Keeps the battlefield ground sharp at low viewing angles.";
            case gEdgeAA: return "The PS2's own edge smoothing (AA1), where the game asks for it.";
            case gSharpen: return "A little extra crispness for the game picture. Off draws it as before.";
            case gFineDepth: return "Stops armour and clothing flickering. Off draws depth as the PS2 did.";
            case gFarSoldiers: return "More battle soldiers drawn in 3D, near and far. Off draws them as the PS2 did.";
            default: return "Back to the main page.";
            }
        }

        void changeGfx(Settings &s, int r, int dir)
        {
            auto cycle = [dir](int v, int n) { return (v + dir + n) % n; };
            switch (r)
            {
            case gUpscale: s.upscale = std::clamp(s.upscale + dir, 1, 8); break;
            case gRenderer: s.renderer = kRenderers[cycle(indexIn(kRenderers, s.renderer), 3)]; break;
            case gAntiAliasing: s.antiAliasing = kAAs[cycle(indexIn(kAAs, s.antiAliasing), 3)]; break;
            case gFilter: s.textureFilter = kFilters[cycle(indexIn(kFilters, s.textureFilter), 4)]; break;
            case gAniso: s.anisotropy = kAnisos[cycle(indexIn(kAnisos, s.anisotropy), 5)]; break;
            case gEdgeAA: s.edgeAA = !s.edgeAA; break;
            case gSharpen: s.sharpening = !s.sharpening; break;
            case gFineDepth: s.fineDepth = !s.fineDepth; break;
            case gFarSoldiers: s.farSoldiers = !s.farSoldiers; break;
            default: return;
            }
            saveSettings(s);
        }

        const char *const kAspects[] = {"auto", "4:3", "16:10", "16:9", "21:9", "32:9"};
        constexpr int kAspectCount = 6;
        // "Desktop" (0 x 0) and the display's own modes, read once when the launcher opens.
        std::vector<std::pair<int, int>> g_modes;

        std::string modeText(int w, int h)
        {
            return std::to_string(w) + " x " + std::to_string(h) + "  (" + aspectLabel(float(w) / float(h)) + ")";
        }

        struct State
        {
            Page page = kMain;
            int sel = 0;
            int capture = -1;      // binding row waiting for a key or button
            double captureStart = 0.0;
            bool resetArmed = false;
            std::string flash;      // a short message under the panel
            double flashUntil = 0.0;
            int scroll = 0;        // first row shown when the rows do not all fit
        };

        std::string mainLabel(int r)
        {
            switch (r)
            {
            case kStart: return "Start Game";
            case kAspect: return "Aspect Ratio";
            case kWide2d: return "Widescreen HUD & Menus";
            case kDisplay: return "Display Mode";
            case kResolution: return "Resolution";
            case kGraphics: return "Graphics";
            case kVolume: return "Volume";
            case kSoundEngine: return "Sound Engine";
            case kMovies: return "Movies";
            case kAiMovies: return "Sharper Movies";
            case kHdTextures: return "HD Textures";
            case kVoice: return "Voices";
            case kFps: return "FPS Counter";
            case kSmooth60: return "Smooth 60 Pictures";
            case kDiag: return "Diagnostics";
            case kVsync: return "VSync";
            case kFrameGen: return "Lossless Scaling Mode";
            case kKeyboard: return "Keyboard Bindings";
            case kController: return "Controller Bindings";
            case kMouseRow: return "Mouse";
            case kButtonIcons: return "Button Icons";
            case kMenuFont: return "Menu Text";
            case kBattleHud: return "Battle HUD";
            case kRumble: return "Rumble";
            case kCardBackup: return "Memory Card Backup";
            case kImportSave: return "Import Save";
            case kLauncherRow: return "Show Launcher at Start";
            case kUiScale: return "Launcher Text Size";
            case kLogs: return "Open Logs Folder";
            case kShots: return "Open Screenshots Folder";
            case kReset: return "Reset Settings";
            default: return "Quit";
            }
        }

        std::string mainValue(const Settings &s, int r)
        {
            switch (r)
            {
            case kAspect:
                return s.aspect == "auto" ? "Auto  (" + aspectLabel(effectiveAspect(s)) + ")"
                       : s.aspect == "4:3" ? "4:3 (original)" : s.aspect;
            case kDisplay: return s.display == DisplayMode::Borderless ? "Borderless" : s.display == DisplayMode::Fullscreen ? "Fullscreen" : "Windowed";
            case kResolution:
            {
                if (s.resWidth > 0 && s.resHeight > 0)
                    return modeText(s.resWidth, s.resHeight);
                int w = 0, h = 0;
                winDesktopSize(w, h);
                return "Desktop  (" + std::to_string(w) + " x " + std::to_string(h) + ")";
            }
            case kVolume: return std::to_string(s.volume) + "%";
            case kSoundEngine: return s.soundEngine == "pcsx2" ? "PCSX2" : "Standard";
            case kMovies: return s.movies == "zoom" ? "Zoom to fill" : "4:3 with black bars";
            case kHdTextures:
                if (hdTexturesJobRunning())
                    return "Making " + std::to_string(int(hdTexturesJobProgress() * 100.0)) + "%";
                if (!hdTexturesMade())
                    return "Not made";
                return s.hdTextures ? "On" : "Off";
            case kAiMovies:
                if (aiMoviesJobRunning())
                    return "Making " + std::to_string(int(aiMoviesJobProgress() * 100.0)) + "%";
                if (!aiMoviesMade())
                    return "Not made";
                return s.aiMovies ? "On" : "Off";
            case kVoice: return s.voice == "japanese" ? "Japanese" : "English";
            case kWide2d: return s.wide2d ? "On" : "Off";
            case kFps: return s.fpsCounter ? "On" : "Off";
            case kSmooth60: return s.smooth60 ? "On" : "Off";
            case kDiag: return s.diagnostics ? "On" : "Off";
            case kVsync: return s.vsync ? "On" : "Off";
            case kFrameGen: return s.presentNewOnly ? "On" : "Off";
            case kRumble: return s.rumble ? "On" : "Off";
            case kButtonIcons:
                return s.buttonIcons == "xbox" ? "Xbox" : s.buttonIcons == "playstation" ? "PlayStation"
                       : s.buttonIcons == "original" ? "Original" : "Auto";
            case kMenuFont: return s.menuFont == "original" ? "Original" : "Sharp";
            case kBattleHud:
                if (aiHudDownloading())
                    return "Downloading";
                return s.battleHud == "original" ? "Original" : s.battleHud == "sharp" ? "Sharp" : "Sharp + AI";
            case kCardBackup: return s.cardBackup ? "On" : "Off";
            case kLauncherRow: return s.launcher ? "On" : "Off";
            case kUiScale: return std::to_string(s.uiScale) + "%";
            case kKeyboard: case kController: case kGraphics: case kImportSave: return ">";
            case kMouseRow: return ">";
            default: return "";
            }
        }

        const char *mainNote(const Settings &s, int r, const State &st)
        {
            switch (r)
            {
            case kStart: return "Begin the campaign with these settings.";
            case kAspect: return "Auto matches the screen. Wider than 4:3 widens the battlefield (Hor+).";
            case kWide2d: return "Wider than 4:3: menus and portraits keep their shape instead of stretching; the battle HUD sits in the corners.";
            case kDisplay: return "Borderless fills the screen as a window; Fullscreen takes the display. Alt+Enter switches in game.";
            case kResolution:
                return s.display == DisplayMode::Fullscreen ? "The display mode Fullscreen switches to."
                       : s.display == DisplayMode::Windowed ? "The window's size. Desktop: as large as fits."
                                                            : "Borderless always uses the desktop resolution.";
            case kGraphics: return "Internal resolution, renderer, anti-aliasing and texture filtering.";
            case kVolume: return "The game's sound and music.";
            case kSoundEngine: return "PCSX2 has the PS2's reverb and noise effects. Standard lacks them: try it if sound misbehaves.";
            case kMovies: return "4:3 shows the story movies whole with black bars; Zoom fills the screen's width (the movies' own letterbox bars are cut).";
            case kAiMovies:
                if (aiMoviesJobRunning())
                    { static std::string m; m = aiMoviesJobMessage() + ". Enter stops (made movies are kept)."; return m.c_str(); }
                if (aiMoviesJobFailed() && !aiMoviesJobMessage().empty())
                { static std::string m; m = aiMoviesJobMessage(); return m.c_str(); }
                if (!aiMoviesMade())
                    return "Enter makes them on this PC from your disc: about 15 minutes and 6 GB of disk.";
                return "Sharpened copies of the movies, made on this PC. Off shows the originals.";
            case kHdTextures:
                if (hdTexturesJobRunning())
                    { static std::string m; m = hdTexturesJobMessage() + ". Enter stops (made textures are kept)."; return m.c_str(); }
                if (hdTexturesJobFailed() && !hdTexturesJobMessage().empty())
                { static std::string m; m = hdTexturesJobMessage(); return m.c_str(); }
                if (!hdTexturesMade())
                    return "Enter makes them on this PC from your disc with AI (a few minutes).";
                return "Characters, armour and scenery at 4x, made on this PC. Off shows the originals.";
            case kVoice: return "Japanese voices (movies have no English subtitles) need your own Japanese disc, \"Kessen II (Japan).iso\", beside the US one.";
            case kFps: return "Frames per second in the corner. F1 switches it in game; F12 saves a screenshot.";
            case kSmooth60: return "Adds an in-between picture for smoother motion. The game still runs at 30. Direct3D 11 only.";
            case kVsync: return "Waits for the monitor's refresh, against tearing. Off can cut a little input delay.";
            case kDiag: return "Writes frame timing lines (slow frames, VBlanks per second, stalls) to the log, to find dips. Off for normal play. Takes effect at the next start.";
            case kFrameGen: return "For Lossless Scaling (a separate app): each new picture is shown once. Smooth 60 already does this. Needs Borderless or Windowed, not Fullscreen.";
            case kKeyboard: return "Choose the keys for each PS2 button and both sticks.";
            case kController: return "Choose the controller button for each PS2 button.";
            case kMouseRow: return "Use the mouse as a stick and buttons, beside the keyboard.";
            case kRumble: return "Controller vibration (Xbox-style controllers).";
            case kButtonIcons: return "Sharp button pictures in game. Auto matches your controller; Original keeps the game's own.";
            case kMenuFont: return "Smooth redrawn letters in dialog boxes and prompts. Original keeps the game's own.";
            case kBattleHud:
                if (aiHudDownloading())
                    return "Getting the AI upscaler (45 MB).";
                if (s.battleHud == "original")
                    return "The battle screen's gauges and name banners as the game has them.";
                if (s.battleHud == "sharp")
                    return "Redrawn names and numbers in battle. The frames stay as they are.";
                if (!aiHudToolPresent())
                {
                    static std::string m;
                    m = aiHudMessage();
                    return m.empty() ? "Redrawn names and numbers. Enter gets the AI upscaler (45 MB) to sharpen the frames too." : m.c_str();
                }
                return "Redrawn names and numbers; the frames are upscaled by AI on this PC.";
            case kCardBackup: return "Copies the memory card to the backups folder at each start; the newest five are kept.";
            case kImportSave: return "Brings your save over from a PS2 memory card image (PCSX2 .ps2) or a PSU file. US release only.";
            case kLauncherRow: return "Off: the game starts at once. Start with --launcher to see this screen again.";
            case kUiScale: return "Bigger text for small or far screens; the list then scrolls. Only this screen changes.";
            case kLogs: return "The game's log files, for bug reports.";
            case kShots: return "Where F12 screenshots are saved.";
            case kReset: return st.resetArmed ? "Press again to put every setting back to its default." : "Put every setting back to its default.";
            default: return "Close without starting the game.";
            }
        }

        bool mainApplies(const Settings &s, int r) { return r != kResolution || s.display != DisplayMode::Borderless; }

        // Left (-1) or right / Enter (+1) on a main row. Returns 1 to start, -1 to quit, 0 otherwise.
        int changeMain(Settings &s, State &st, int r, int dir, bool enter)
        {
            auto cycle = [dir](int v, int n) { return (v + dir + n) % n; };
            if (r != kReset)
                st.resetArmed = false;
            switch (r)
            {
            case kStart: return enter ? 1 : 0;
            case kQuit: return enter ? -1 : 0;
            case kAspect:
            {
                int i = 0;
                for (int k = 0; k < kAspectCount; ++k)
                    if (s.aspect == kAspects[k])
                        i = k;
                s.aspect = kAspects[cycle(i, kAspectCount)];
                break;
            }
            case kDisplay: s.display = DisplayMode(cycle(int(s.display), 3)); break;
            case kResolution:
            {
                const int n = int(g_modes.size());
                int i = 0;
                for (int k = 0; k < n; ++k)
                    if (g_modes[k].first == s.resWidth && g_modes[k].second == s.resHeight)
                        i = k;
                const std::pair<int, int> m = g_modes[cycle(i, n)];
                s.resWidth = m.first;
                s.resHeight = m.second;
                break;
            }
            case kVolume: s.volume = std::clamp(s.volume + 10 * dir, 0, 100); break;
            case kSoundEngine: s.soundEngine = s.soundEngine == "pcsx2" ? "standard" : "pcsx2"; break;
            case kGraphics: if (enter || dir > 0) { st.page = kGfx; st.sel = 0; } return 0;
            case kMovies: s.movies = s.movies == "zoom" ? "4:3" : "zoom"; break;
            case kVoice: s.voice = s.voice == "japanese" ? "english" : "japanese"; break;
            case kHdTextures:
                if (hdTexturesJobRunning())
                {
                    if (enter)
                        hdTexturesJobStop();
                    return 0;
                }
                if (!hdTexturesMade())
                {
                    if (enter)
                        hdTexturesJobStart();
                    return 0;
                }
                s.hdTextures = !s.hdTextures;
                break;
            case kAiMovies:
                if (aiMoviesJobRunning())
                {
                    if (enter)
                        aiMoviesJobStop();
                    return 0;
                }
                if (!aiMoviesMade())
                {
                    if (enter)
                        aiMoviesJobStart();
                    return 0;
                }
                s.aiMovies = !s.aiMovies;
                break;
            case kWide2d: s.wide2d = !s.wide2d; break;
            case kFps: s.fpsCounter = !s.fpsCounter; break;
            case kSmooth60: s.smooth60 = !s.smooth60; break;
            case kDiag: s.diagnostics = !s.diagnostics; break;
            case kVsync: s.vsync = !s.vsync; break;
            case kFrameGen: s.presentNewOnly = !s.presentNewOnly; break;
            case kRumble: s.rumble = !s.rumble; break;
            case kButtonIcons:
            {
                const char *const kStyles[] = {"auto", "playstation", "xbox", "original"};
                s.buttonIcons = kStyles[cycle(indexIn(kStyles, s.buttonIcons), 4)];
                break;
            }
            case kMenuFont: s.menuFont = s.menuFont == "original" ? "sharp" : "original"; break;
            case kBattleHud:
            {
                if (enter && s.battleHud == "ai" && !aiHudToolPresent())
                {
                    aiHudDownloadStart();
                    return 0;
                }
                const char *const kStyles[] = {"ai", "sharp", "original"};
                s.battleHud = kStyles[cycle(indexIn(kStyles, s.battleHud), 3)];
                break;
            }
            case kCardBackup: s.cardBackup = !s.cardBackup; break;
            case kLauncherRow: s.launcher = !s.launcher; break;
            case kUiScale:
            {
                const int kSteps[] = {100, 125, 150, 175, 200};
                int i = 0;
                for (int k = 0; k < 5; ++k)
                    if (kSteps[k] <= s.uiScale)
                        i = k;
                s.uiScale = kSteps[(i + (dir < 0 ? 4 : 1)) % 5];
                break;
            }
            case kKeyboard: if (enter || dir > 0) { st.page = kKeys; st.sel = 0; } return 0;
            case kController: if (enter || dir > 0) { st.page = kPad; st.sel = 0; } return 0;
            case kMouseRow: if (enter || dir > 0) { st.page = kMouse; st.sel = 0; } return 0;
            case kImportSave:
                if (enter)
                {
                    std::filesystem::path f;
                    if (!pickSaveFile(f))
                        return 0;
                    ImportOptions io;
                    io.backupRoot = exeDir() / "backups";
                    std::string msg, err;
                    if (!importCard(f, cardFolder(), io, msg, err) && err.rfind(kImportExists, 0) == 0 &&
                        askYesNo("Your memory card already holds this save. Replace it with the one from the file?\n\nThe memory card is backed up to the backups folder first."))
                    {
                        io.overwrite = true;
                        err.clear();
                        importCard(f, cardFolder(), io, msg, err);
                    }
                    showMessage(err.empty() ? msg : "The save was not imported: " + err, !err.empty());
                }
                return 0;
            case kLogs: if (enter) winOpenFolder(exeDir() / "logs"); return 0;
            case kShots: if (enter) winOpenFolder(exeDir() / "Screenshots"); return 0;
            case kReset:
                if (!enter)
                    return 0;
                if (!st.resetArmed)
                {
                    st.resetArmed = true;
                    return 0;
                }
                {
                    const std::string disc = s.iso; // the remembered disc image is not a setting to reset
                    s = defaultSettings();
                    s.iso = disc;
                }
                st.resetArmed = false;
                st.flash = "Settings reset";
                st.flashUntil = GetTime() + 2.0;
                break;
            }
            saveSettings(s);
            return 0;
        }

        int rowCount(const State &st)
        {
            return st.page == kMain ? kMainRows : st.page == kGfx ? kGfxRows : st.page == kMouse ? kMouseRowCount : st.page == kKeys ? kInCount + 2 : kPadButtonInputs + 2;
        }

        // The key pressed this frame for a binding capture; 0 none. The whole queue is read: Escape wins, then
        // Backspace or Delete, then the first other key.
        int capturedKey()
        {
            int first = 0;
            // IsKeyPressed too: raylib drops presses past its 16-slot queue.
            bool escape = IsKeyPressed(KEY_ESCAPE), clear = IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_DELETE);
            for (int k = GetKeyPressed(); k != 0; k = GetKeyPressed())
            {
                if (k == KEY_ESCAPE)
                    escape = true;
                else if (k == KEY_BACKSPACE || k == KEY_DELETE)
                    clear = true;
                else if (first == 0)
                    first = k;
            }
            return escape ? KEY_ESCAPE : clear ? KEY_BACKSPACE : first;
        }

        int capturedPadButton()
        {
            if (!IsGamepadAvailable(0))
                return 0;
            for (int b = GAMEPAD_BUTTON_LEFT_FACE_UP; b <= GAMEPAD_BUTTON_RIGHT_THUMB; ++b)
                if (b != GAMEPAD_BUTTON_MIDDLE && IsGamepadButtonPressed(0, b))
                    return b;
            return 0;
        }

        bool pressedAny(int key, int padButton) { return IsKeyPressed(key) || (IsGamepadAvailable(0) && IsGamepadButtonPressed(0, padButton)); }
        bool repeatAny(int key, int padButton)
        {
            return IsKeyPressed(key) || IsKeyPressedRepeat(key) || (IsGamepadAvailable(0) && IsGamepadButtonPressed(0, padButton));
        }
    }

    namespace
    {
        int g_uiScaleOverride = 0;
    }

    void setLauncherUiScaleOverride(int percent) { g_uiScaleOverride = percent; }
    void setLauncherCardFolder(const std::filesystem::path &mc0) { g_cardFolder = mc0; }

    bool runLauncher(Settings &s)
    {
        const int savedUiScale = s.uiScale;
        SetTraceLogLevel(LOG_WARNING);
        g_modes = {{0, 0}};
        for (const auto &m : winDisplayModes())
            g_modes.push_back(m);
        if (s.resWidth > 0 && std::find(g_modes.begin(), g_modes.end(), std::make_pair(s.resWidth, s.resHeight)) == g_modes.end())
        {
            g_modes.push_back({s.resWidth, s.resHeight}); // a size from the file or an older version stays choosable
            std::sort(g_modes.begin() + 1, g_modes.end()); // "Desktop" stays first
        }
        SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
        // K2_LAUNCHER_SIZE=WxH and K2_LAUNCHER_SEL=row: for the screenshot checks (docs and tests) only.
        int winW = 1280, winH = 800;
        if (const char *size = std::getenv("K2_LAUNCHER_SIZE"); size && std::sscanf(size, "%dx%d", &winW, &winH) != 2)
            winW = 1280, winH = 800;
        InitWindow(std::clamp(winW, 800, 7680), std::clamp(winH, 560, 4320), "Kessen II PC");
        SetWindowMinSize(800, 560);
        SetExitKey(KEY_NULL);
        SetTargetFPS(60);
        loadFonts();

        State st;
        bool fixedSel = false;
        if (const char *sel = std::getenv("K2_LAUNCHER_SEL"); sel && *sel)
            st.sel = std::clamp(std::atoi(sel), 0, kMainRows - 1), fixedSel = true;
        int result = 0;
        // K2_LAUNCHER_SHOT=<file.png>: save a picture of the launcher after 30 frames and close (docs and checks).
        const char *shotFile = std::getenv("K2_LAUNCHER_SHOT");
        int frame = 0;
        while (result == 0)
        {
            if (shotFile && *shotFile && ++frame == 31)
            {
                TakeScreenshot(shotFile);
                result = -1;
                break;
            }
            if (WindowShouldClose())
            {
                result = -1;
                break;
            }
            const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
            const float u = std::min(W / 1280.0f, H / 800.0f); // layout scale
            const int rows = rowCount(st);
            const auto pageAtStart = st.page;
            // Row layout. A row is as tall as before (40 px at 1280x800, squeezed so all rows fit) times the text-size
            // setting; when the scaled rows no longer fit, the list shows a window of them and scrolls with the selection.
            // `u` already follows the window, so the setting is the only extra factor (never applied twice).
            // An override for this run (--ui-scale) shows without touching the saved value; once the player changes the row
            // the override is dropped and the setting rules.
            if (g_uiScaleOverride >= 100 && s.uiScale != savedUiScale)
                g_uiScaleOverride = 0;
            const float uiMul = float(std::clamp(g_uiScaleOverride >= 100 ? g_uiScaleOverride : s.uiScale, 100, 200)) / 100.0f;
            const float titleH = 190.0f * u, noteH = 70.0f * u;
            const float panelW = std::min(760.0f * u * uiMul, W - 24.0f);
            const float availH = H - titleH - noteH - 40.0f * u;
            const float rowH = std::min(40.0f * u, availH / rows) * uiMul;
            // At 100% every row is shown (a small tolerance: float rounding hid the last row at some window heights).
            const int vis = rowH * rows <= availH + 1.0f ? rows : std::clamp(int(availH / rowH), std::min(4, rows), rows);
            const float px = (W - panelW) * 0.5f, py = titleH;
            const auto fitScroll = [&]
            {
                if (st.sel < st.scroll)
                    st.scroll = st.sel;
                if (st.sel >= st.scroll + vis)
                    st.scroll = st.sel - vis + 1;
                st.scroll = std::clamp(st.scroll, 0, rows - vis);
            };
            // The mouse wheel moves through a list that scrolls (hover then picks among the visible rows).
            if (const float wheel = GetMouseWheelMove(); wheel != 0.0f && vis < rows && st.capture < 0)
            {
                st.scroll = std::clamp(st.scroll - int(wheel * 3.0f), 0, rows - vis);
                st.sel = std::clamp(st.sel, st.scroll, st.scroll + vis - 1);
            }
            fitScroll();

            // ---- input ----
            const bool capturing = st.capture >= 0;
            if (capturing)
            {
                const bool keys = st.page == kKeys;
                int &slot = keys ? s.keys[st.capture] : s.pad[st.capture];
                // The press queue, not IsKeyPressed: a tap that is already released when polled is only in the queue,
                // and Escape was then saved as the binding (issue 5).
                const int k = capturedKey();
                if (k == KEY_ESCAPE || GetTime() - st.captureStart > 8.0)
                    st.capture = -1;
                else if (k == KEY_BACKSPACE) // Delete too (capturedKey)
                {
                    slot = 0;
                    st.capture = -1;
                    saveSettings(s);
                }
                else if (keys)
                {
                    if (k != 0)
                    {
                        slot = k;
                        st.capture = -1;
                        saveSettings(s);
                    }
                }
                else if (const int b = capturedPadButton(); b != 0)
                {
                    slot = b;
                    st.capture = -1;
                    saveSettings(s);
                }
            }
            else
            {
                if (repeatAny(KEY_UP, GAMEPAD_BUTTON_LEFT_FACE_UP))
                    st.sel = (st.sel + rows - 1) % rows;
                if (repeatAny(KEY_DOWN, GAMEPAD_BUTTON_LEFT_FACE_DOWN))
                    st.sel = (st.sel + 1) % rows;
                int dir = 0;
                bool enter = false;
                if (repeatAny(KEY_LEFT, GAMEPAD_BUTTON_LEFT_FACE_LEFT)) dir = -1;
                if (repeatAny(KEY_RIGHT, GAMEPAD_BUTTON_LEFT_FACE_RIGHT)) dir = 1;
                if (pressedAny(KEY_ENTER, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE))
                    enter = true, dir = 1;
                const bool back = pressedAny(KEY_ESCAPE, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);

                // mouse: hover picks a row, a click changes it (right click: the other way)
                const Vector2 m = GetMousePosition();
                static Vector2 lastMouse{-1, -1};
                const bool moved = m.x != lastMouse.x || m.y != lastMouse.y;
                lastMouse = m;
                if (m.x >= px && m.x < px + panelW && m.y >= py + 14.0f * u && m.y < py + 14.0f * u + rowH * vis)
                {
                    const int r = st.scroll + int((m.y - py - 14.0f * u) / rowH);
                    if (moved && !fixedSel)
                        st.sel = r;
                    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                        st.sel = r, enter = true, dir = 1;
                    else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
                        st.sel = r, dir = -1;
                }

                if (st.page == kMain)
                {
                    if (back)
                        st.sel = kQuit;
                    else if ((dir != 0 || enter) && mainApplies(s, st.sel))
                        result = changeMain(s, st, st.sel, dir, enter);
                }
                else if (st.page == kGfx)
                {
                    if (back || (enter && st.sel == gBack))
                    {
                        st.page = kMain;
                        st.sel = kGraphics;
                    }
                    else if (dir != 0)
                        changeGfx(s, st.sel, dir);
                }
                else if (st.page == kMouse)
                {
                    if (back || (enter && st.sel == mBack))
                    {
                        st.page = kMain;
                        st.sel = kMouseRow;
                    }
                    else if (dir != 0)
                        changeMouse(s, st.sel, dir);
                }
                else
                {
                    const int n = st.page == kKeys ? kInCount : kPadButtonInputs;
                    if (back || (enter && st.sel == n + 1))
                    {
                        st.sel = st.page == kKeys ? kKeyboard : kController;
                        st.page = kMain;
                    }
                    else if (enter && st.sel == n)
                    {
                        const Settings d = defaultSettings();
                        if (st.page == kKeys) s.keys = d.keys; else s.pad = d.pad;
                        saveSettings(s);
                        st.flash = "Default bindings restored";
                        st.flashUntil = GetTime() + 2.0;
                    }
                    else if (enter && st.sel < n)
                    {
                        st.capture = st.sel;
                        st.captureStart = GetTime();
                        while (GetKeyPressed() != 0) {} // drop the Enter that opened the capture
                    }
                }
            }

            // The HD texture step finished: they are used from now on.
            {
                static bool s_texturesWere = false;
                const bool running = hdTexturesJobRunning();
                if (s_texturesWere && !running && !hdTexturesJobFailed() && hdTexturesMade())
                {
                    s.hdTextures = true;
                    saveSettings(s);
                }
                s_texturesWere = running;
            }

            // The AI movie step finished: its movies are shown from now on.
            {
                static bool s_jobWasRunning = false;
                const bool running = aiMoviesJobRunning();
                if (s_jobWasRunning && !running && !aiMoviesJobFailed() && aiMoviesMade())
                {
                    s.aiMovies = true;
                    saveSettings(s);
                }
                s_jobWasRunning = running;
            }

            // ---- draw ----
            if (st.page != pageAtStart) // a page change this frame: lay the new page out first, draw next frame
            {
                PollInputEvents(); // EndDrawing normally does this; without it the next pass sees the same press again (issue 5)
                continue;
            }
            BeginDrawing();
            ClearBackground(kInk);
            backdrop(W, H, float(GetTime()));

            const float cx = W * 0.5f;
            glowTitle("KESSEN II", cx, 34.0f * u, 92.0f * u);
            const float subY = 132.0f * u;
            const std::string sub = st.page == kMain ? "P C" : st.page == kGfx ? "G R A P H I C S"
                                    : st.page == kKeys ? "K E Y B O A R D" : st.page == kMouse ? "M O U S E" : "C O N T R O L L E R";
            const float subW = textWidth(g_font, sub, 24.0f * u, 2.0f * u);
            text(g_font, sub, cx - subW * 0.5f, subY, 24.0f * u, kCream, 2.0f * u);
            DrawLineEx({cx - subW * 0.5f - 150.0f * u, subY + 13.0f * u}, {cx - subW * 0.5f - 18.0f * u, subY + 13.0f * u}, 1.5f, kGoldDim);
            DrawLineEx({cx + subW * 0.5f + 18.0f * u, subY + 13.0f * u}, {cx + subW * 0.5f + 150.0f * u, subY + 13.0f * u}, 1.5f, kGoldDim);
            diamond(cx - subW * 0.5f - 155.0f * u, subY + 13.0f * u, 4.0f * u, kGold);
            diamond(cx + subW * 0.5f + 155.0f * u, subY + 13.0f * u, 4.0f * u, kGold);

            fitScroll(); // the selection may have moved this frame
            const Rectangle panel{px, py, panelW, rowH * vis + 28.0f * u};
            panelFrame(panel);
            const float fs = std::min(rowH * 0.62f, 26.0f * u * uiMul);
            if (st.scroll > 0) // more rows above / below
                DrawTriangle({cx, py + 3.0f * u}, {cx - 7.0f * u, py + 11.0f * u}, {cx + 7.0f * u, py + 11.0f * u}, kGoldDim);
            if (st.scroll + vis < rows)
                DrawTriangle({cx - 7.0f * u, py + panel.height - 11.0f * u}, {cx, py + panel.height - 3.0f * u},
                             {cx + 7.0f * u, py + panel.height - 11.0f * u}, kGoldDim);
            for (int r = st.scroll; r < st.scroll + vis; ++r)
            {
                const float y = py + 14.0f * u + rowH * (r - st.scroll);
                const bool selected = r == st.sel;
                std::string label, value;
                bool applies = true, arrows = false;
                if (st.page == kMain)
                {
                    label = mainLabel(r);
                    value = mainValue(s, r);
                    applies = mainApplies(s, r);
                    arrows = !value.empty() && value != ">";
                }
                else if (st.page == kGfx)
                {
                    label = gfxLabel(r);
                    value = gfxValue(s, r);
                    arrows = !value.empty();
                }
                else if (st.page == kMouse)
                {
                    label = mouseLabel(r);
                    value = mouseValue(s, r);
                    arrows = !value.empty();
                }
                else
                {
                    const int n = st.page == kKeys ? kInCount : kPadButtonInputs;
                    if (r < n)
                    {
                        label = inputName(r);
                        value = (st.capture == r) ? (st.page == kKeys ? "press a key..." : "press a button...")
                                : st.page == kKeys ? keyName(s.keys[r]) : padButtonName(s.pad[r]);
                    }
                    else
                        label = r == n ? "Restore Defaults" : "Back";
                }
                if (selected)
                {
                    DrawRectangleGradientH(int(px + 10.0f * u), int(y), int(panelW - 20.0f * u), int(rowH),
                                           Color{kLacquer.r, kLacquer.g, kLacquer.b, 200}, Color{60, 12, 10, 60});
                    diamond(px + 24.0f * u, y + rowH * 0.5f, 5.0f * u, kGold);
                }
                const Color lc = !applies ? kFaded : selected ? kCream : kTan;
                const bool action = (st.page == kMain && (r == kStart || r == kQuit));
                const float lx = px + 42.0f * u, ty = y + (rowH - fs) * 0.5f;
                text(action ? g_title : g_font, label, lx, ty, fs, action && selected ? kGold : lc, 0.5f);
                if (!value.empty())
                {
                    const float vx = px + panelW - 40.0f * u;
                    const float vw = textWidth(g_font, value, fs, 0.5f);
                    const Color vc = !applies ? kFaded : st.capture == r ? kLacquer : selected ? kCream : kTan;
                    if (value == ">")
                        text(g_font, ">", vx - textWidth(g_font, ">", fs), ty, fs, selected ? kGold : kGoldDim);
                    else if (arrows)
                    {
                        const float aw = textWidth(g_font, "<", fs);
                        text(g_font, ">", vx - aw, ty, fs, selected && applies ? kGold : kGoldDim);
                        text(g_font, value, vx - aw - 14.0f * u - vw, ty, fs, vc, 0.5f);
                        text(g_font, "<", vx - aw - 28.0f * u - vw - aw, ty, fs, selected && applies ? kGold : kGoldDim);
                    }
                    else
                        text(g_font, value, vx - vw, ty, fs, vc, 0.5f);
                }
            }

            // note line, then the controls hint
            std::string note;
            if (st.page == kMain)
                note = mainNote(s, st.sel, st);
            else if (st.page == kGfx)
                note = gfxNote(s, st.sel);
            else if (st.page == kMouse)
                note = mouseNote(st.sel);
            else if (st.capture >= 0)
                note = "Esc cancels, Backspace clears this binding.";
            else
                note = st.page == kKeys ? "Enter, then press the new key. Stick keys push the stick fully."
                                        : "Enter, then press the new button on the controller.";
            if (GetTime() < st.flashUntil)
                note = st.flash;
            const float ny = panel.y + panel.height + 16.0f * u;
            textCentred(g_italic, note, cx, ny, 21.0f * u, kTan, 0.3f);
            textCentred(g_font, "Up / Down  select      Left / Right  change      Enter  confirm      Esc  back", cx,
                        H - 30.0f * u, 16.0f * u, kGoldDim, 1.0f);
            EndDrawing();
        }

        hdTexturesJobStop();
        aiMoviesJobStop(); // the step needs the graphics card the game is about to use
        if (result <= 0)
            aiHudShutdown(); // quitting; a download carries on into the game otherwise
        unloadFonts();
        CloseWindow();
        return result > 0;
    }
}
