// Player settings file (kessen2.ini): plain "name = value" lines, written whole each time.
#include "settings.h"

#include "raylib.h"

#include "win_platform.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

namespace kessen2
{
    namespace
    {
        const char *const kInputNames[kInCount] = {
            "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Cross", "Circle", "Square", "Triangle",
            "L1", "R1", "L2", "R2", "Start", "Select", "L3", "R3",
            "Left stick up", "Left stick down", "Left stick left", "Left stick right",
            "Right stick up", "Right stick down", "Right stick left", "Right stick right"};
        // ini keys of the inputs
        const char *const kInputIds[kInCount] = {
            "up", "down", "left", "right", "cross", "circle", "square", "triangle",
            "l1", "r1", "l2", "r2", "start", "select", "l3", "r3",
            "stick_up", "stick_down", "stick_left", "stick_right",
            "rstick_up", "rstick_down", "rstick_left", "rstick_right"};

        const char *const kMouseNames[kMouseSourceCount] = {
            "Left button", "Right button", "Middle button", "Side back", "Side forward", "Wheel up", "Wheel down"};
        const char *const kMouseIds[kMouseSourceCount] = {
            "left", "right", "middle", "back", "forward", "wheel_up", "wheel_down"};

        std::string mouseActionId(int action)
        {
            if (action == kMouseOtherStick)
                return "other_stick";
            return action >= 0 && action < kPadButtonInputs ? kInputIds[action] : "none";
        }

        std::string trim(const std::string &s)
        {
            const size_t b = s.find_first_not_of(" \t\r\n");
            if (b == std::string::npos)
                return {};
            const size_t e = s.find_last_not_of(" \t\r\n");
            return s.substr(b, e - b + 1);
        }

        bool parseBool(const std::string &v, bool &out)
        {
            if (v == "on" || v == "true" || v == "1" || v == "yes")
                return (out = true), true;
            if (v == "off" || v == "false" || v == "0" || v == "no")
                return (out = false), true;
            return false;
        }

        const std::map<int, std::string> &keyNames()
        {
            static const std::map<int, std::string> names = []
            {
                std::map<int, std::string> m;
                for (int c = KEY_A; c <= KEY_Z; ++c)
                    m[c] = std::string(1, char(c));
                for (int c = KEY_ZERO; c <= KEY_NINE; ++c)
                    m[c] = std::string(1, char(c));
                for (int i = 0; i < 12; ++i)
                    m[KEY_F1 + i] = "F" + std::to_string(i + 1);
                for (int i = 0; i < 10; ++i)
                    m[KEY_KP_0 + i] = "Num " + std::to_string(i);
                m[KEY_SPACE] = "Space"; m[KEY_ENTER] = "Enter"; m[KEY_TAB] = "Tab"; m[KEY_ESCAPE] = "Esc";
                m[KEY_BACKSPACE] = "Backspace"; m[KEY_UP] = "Up"; m[KEY_DOWN] = "Down"; m[KEY_LEFT] = "Left";
                m[KEY_RIGHT] = "Right"; m[KEY_LEFT_SHIFT] = "Left Shift"; m[KEY_RIGHT_SHIFT] = "Right Shift";
                m[KEY_LEFT_CONTROL] = "Left Ctrl"; m[KEY_RIGHT_CONTROL] = "Right Ctrl"; m[KEY_LEFT_ALT] = "Left Alt";
                m[KEY_RIGHT_ALT] = "Right Alt"; m[KEY_INSERT] = "Insert"; m[KEY_DELETE] = "Delete";
                m[KEY_HOME] = "Home"; m[KEY_END] = "End"; m[KEY_PAGE_UP] = "Page Up"; m[KEY_PAGE_DOWN] = "Page Down";
                m[KEY_COMMA] = ","; m[KEY_PERIOD] = "."; m[KEY_SLASH] = "/"; m[KEY_SEMICOLON] = ";";
                m[KEY_APOSTROPHE] = "'"; m[KEY_LEFT_BRACKET] = "["; m[KEY_RIGHT_BRACKET] = "]";
                m[KEY_BACKSLASH] = "\\"; m[KEY_MINUS] = "-"; m[KEY_EQUAL] = "="; m[KEY_GRAVE] = "`";
                m[KEY_KP_ENTER] = "Num Enter"; m[KEY_KP_ADD] = "Num +"; m[KEY_KP_SUBTRACT] = "Num -";
                m[KEY_KP_MULTIPLY] = "Num *"; m[KEY_KP_DIVIDE] = "Num /"; m[KEY_KP_DECIMAL] = "Num .";
                return m;
            }();
            return names;
        }

        const char *const kPadNames[] = {"-", "D-pad up", "D-pad right", "D-pad down", "D-pad left", "Y / Triangle",
                                         "B / Circle", "A / Cross", "X / Square", "LB / L1", "LT / L2", "RB / R1",
                                         "RT / R2", "Back / Select", "Guide", "Start", "Left stick press",
                                         "Right stick press"};
        const char *const kPadIds[] = {"none", "dpad_up", "dpad_right", "dpad_down", "dpad_left", "y", "b", "a", "x",
                                       "lb", "lt", "rb", "rt", "back", "guide", "start", "ls", "rs"};
        constexpr int kPadButtonCount = int(sizeof(kPadIds) / sizeof(kPadIds[0]));

        std::string keyId(int key)
        {
            if (key == 0)
                return "none";
            const auto &m = keyNames();
            const auto it = m.find(key);
            return it != m.end() ? it->second : "key" + std::to_string(key);
        }

        int parseKey(const std::string &v)
        {
            if (v == "none" || v.empty())
                return 0;
            for (const auto &[k, n] : keyNames())
                if (_stricmp(n.c_str(), v.c_str()) == 0)
                    return k;
            if (v.rfind("key", 0) == 0)
                return std::atoi(v.c_str() + 3);
            return -1;
        }

        int parsePad(const std::string &v)
        {
            for (int i = 0; i < kPadButtonCount; ++i)
                if (v == kPadIds[i])
                    return i;
            return -1;
        }
    }

    Settings defaultSettings()
    {
        Settings s;
        s.keys = {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_X, KEY_C, KEY_Z, KEY_V,
                  KEY_Q, KEY_E, KEY_LEFT_SHIFT, KEY_RIGHT_SHIFT, KEY_ENTER, KEY_TAB, KEY_R, KEY_F,
                  KEY_I, KEY_K, KEY_J, KEY_L, KEY_KP_8, KEY_KP_2, KEY_KP_4, KEY_KP_6};
        s.pad = {GAMEPAD_BUTTON_LEFT_FACE_UP, GAMEPAD_BUTTON_LEFT_FACE_DOWN, GAMEPAD_BUTTON_LEFT_FACE_LEFT,
                 GAMEPAD_BUTTON_LEFT_FACE_RIGHT, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT,
                 GAMEPAD_BUTTON_RIGHT_FACE_LEFT, GAMEPAD_BUTTON_RIGHT_FACE_UP, GAMEPAD_BUTTON_LEFT_TRIGGER_1,
                 GAMEPAD_BUTTON_RIGHT_TRIGGER_1, GAMEPAD_BUTTON_LEFT_TRIGGER_2, GAMEPAD_BUTTON_RIGHT_TRIGGER_2,
                 GAMEPAD_BUTTON_MIDDLE_RIGHT, GAMEPAD_BUTTON_MIDDLE_LEFT, GAMEPAD_BUTTON_LEFT_THUMB,
                 GAMEPAD_BUTTON_RIGHT_THUMB};
        return s;
    }

    float aspectValue(const std::string &aspect)
    {
        if (aspect == "4:3")
            return 4.0f / 3.0f;
        if (aspect == "16:9")
            return 16.0f / 9.0f;
        if (aspect == "21:9")
            return 64.0f / 27.0f;
        if (aspect == "16:10")
            return 16.0f / 10.0f;
        if (aspect == "32:9")
            return 32.0f / 9.0f;
        return 0.0f;
    }

    bool validAspect(const std::string &aspect) { return aspect == "auto" || aspectValue(aspect) > 0.0f; }

    float effectiveAspect(const Settings &s)
    {
        if (const float a = aspectValue(s.aspect); a > 0.0f)
            return a;
        int w = s.resWidth, h = s.resHeight;
        if (s.display == DisplayMode::Borderless || w <= 0 || h <= 0)
            winDesktopSize(w, h);
        return std::clamp(float(w) / float(h), 1.0f, 4.0f);
    }

    std::string aspectLabel(float aspect)
    {
        struct Named { float v; const char *name; };
        for (const Named n : {Named{4.0f / 3.0f, "4:3"}, Named{1.6f, "16:10"}, Named{16.0f / 9.0f, "16:9"},
                              Named{64.0f / 27.0f, "21:9"}, Named{32.0f / 9.0f, "32:9"}})
            if (std::fabs(aspect - n.v) < 0.01f)
                return n.name;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.2f:1", aspect);
        return buf;
    }

    const std::filesystem::path &exeDir()
    {
        static const std::filesystem::path dir = winExePath().parent_path();
        return dir;
    }

    std::filesystem::path settingsPath() { return exeDir() / "kessen2.ini"; }

    std::string readRememberedIso()
    {
        std::ifstream in(settingsPath());
        std::string line;
        bool first = true;
        while (std::getline(in, line))
        {
            if (first && line.compare(0, 3, "\xEF\xBB\xBF") == 0) // a byte-order mark (Notepad adds one)
                line.erase(0, 3);
            first = false;
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            auto trim = [](std::string t)
            {
                const size_t a = t.find_first_not_of(" \t\r\n"), b = t.find_last_not_of(" \t\r\n");
                return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
            };
            if (trim(line.substr(0, eq)) == "iso")
            {
                std::string v = line.substr(eq + 1);
                if (const std::string t = trim(v); t.size() >= 2 && t[0] == '"' && t.rfind('"') > 0)
                    return t.substr(1, t.rfind('"') - 1); // written in quotes: " #" inside is part of the name
                // The same rule as loadSettings: a comment starts at a '#' after a space or tab, so "Games#1" is a name.
                for (size_t h = 1; h < v.size(); ++h)
                    if (v[h] == '#' && (v[h - 1] == ' ' || v[h - 1] == 9))
                    {
                        v.resize(h);
                        break;
                    }
                return trim(v);
            }
        }
        return {};
    }

    Settings loadSettings()
    {
        Settings s = defaultSettings();
        std::ifstream in(settingsPath());
        if (!in)
        {
            // First start on a Steam Deck (Steam sets SteamDeck=1): lighter picture settings, written to the new ini so
            // the player can change them. CPU imitation 2026-12-12 (docs/testing-notes.md): on a Deck-like CPU these save
            // about 3 ms per frame at the median and 7 ms at p95 against the desktop defaults. Battle HUD "sharp"
            // (no AI step) stays in the preset until the new downloader (no curl.exe) is confirmed under Proton. Never applied
            // once an ini exists.
            if (const char *deck = std::getenv("SteamDeck"); deck && *deck && *deck != '0')
            {
                s.upscale = 2;
                s.smooth60 = false;
                s.farSoldiers = false;
                s.battleHud = "sharp";
                std::cout << "[kessen2] Steam Deck: first-start preset applied (internal resolution 2x, Smooth 60 off, "
                             "far soldiers off, battle HUD sharp); change them in the launcher or kessen2.ini"
                          << std::endl;
            }
            saveSettings(s);
            return s;
        }
        std::string line;
        bool firstLine = true;
        while (std::getline(in, line))
        {
            if (firstLine && line.compare(0, 3, "\xEF\xBB\xBF") == 0) // a byte-order mark (Notepad adds one)
                line.erase(0, 3);
            firstLine = false;
            line = trim(line);
            if (line.empty() || line[0] == '#' || line[0] == ';')
                continue;
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            std::string rest = line.substr(eq + 1);
            // The disc path is written in quotes, so a " #" inside a folder name is not taken for a comment.
            std::string quotedIso;
            bool isoQuoted = false;
            if (trim(line.substr(0, eq)) == "iso")
            {
                const std::string t = trim(rest);
                if (t.size() >= 2 && t[0] == '"' && t.rfind('"') > 0)
                    quotedIso = t.substr(1, t.rfind('"') - 1), isoQuoted = true;
            }
            // An inline comment starts at " #" (a value never contains a space before '#').
            for (size_t h = rest.find('#'); h != std::string::npos; h = rest.find('#', h + 1))
                if (h > 0 && (rest[h - 1] == ' ' || rest[h - 1] == 9))
                {
                    rest.resize(h);
                    break;
                }
            const std::string k = trim(line.substr(0, eq)), v = trim(rest);
            bool b = false;
            int n = 0;
            if (k == "aspect" && validAspect(v))
                s.aspect = v;
            else if (k == "display")
            {
                if (v == "borderless") s.display = DisplayMode::Borderless;
                else if (v == "fullscreen") s.display = DisplayMode::Fullscreen;
                else if (v == "windowed") s.display = DisplayMode::Windowed;
            }
            else if (k == "resolution")
            {
                int w = 0, h = 0;
                if (v == "desktop")
                    s.resWidth = s.resHeight = 0;
                else if (std::sscanf(v.c_str(), "%dx%d", &w, &h) == 2 && w >= 640 && h >= 360 && w <= 15360 && h <= 8640)
                    s.resWidth = w, s.resHeight = h;
            }
            else if (k == "window_height" && (n = std::atoi(v.c_str())) >= 360 && n <= 4320 &&
                     s.display == DisplayMode::Windowed && s.resWidth == 0)
                s.resWidth = (n * 16 / 9 + 1) & ~1, s.resHeight = n; // older files: it sized windowed mode only
            else if (k == "internal_resolution" && (n = std::atoi(v.c_str())) >= 1 && n <= 8)
                s.upscale = n;
            else if (k == "renderer" && (v == "d3d11" || v == "d3d12" || v == "vulkan"))
                s.renderer = v;
            else if (k == "anti_aliasing" && (v == "off" || v == "fxaa" || v == "smaa"))
                s.antiAliasing = v;
            else if (k == "texture_filtering" && (v == "ps2" || v == "forced" || v == "forced_sprites" || v == "nearest"))
                s.textureFilter = v;
            else if (k == "anisotropic_filtering" && (v == "0" || v == "2" || v == "4" || v == "8" || v == "16"))
                s.anisotropy = std::atoi(v.c_str());
            else if (k == "edge_aa" && parseBool(v, b)) s.edgeAA = b;
            else if (k == "fine_depth" && parseBool(v, b)) s.fineDepth = b;
            else if (k == "far_soldiers" && parseBool(v, b)) s.farSoldiers = b;
            else if (k == "sharpening" && parseBool(v, b)) s.sharpening = b;
            else if (k == "volume" && !v.empty() && v.size() <= 3 && v.find_first_not_of("0123456789") == std::string::npos && (n = std::atoi(v.c_str())) <= 100)
                s.volume = n;
            else if (k == "sound_engine" && (v == "standard" || v == "pcsx2"))
                s.soundEngine = v;
            else if (k == "ee_loop_cycles" && !v.empty() && v.size() <= 2 && v.find_first_not_of("0123456789") == std::string::npos &&
                     (n = std::atoi(v.c_str())) >= 1 && n <= 64)
                s.eeLoopCycles = n;
            else if (k == "movies" && (v == "4:3" || v == "zoom" || v == "stretch"))
                s.movies = v == "zoom" ? "zoom" : "4:3"; // stretch is gone (players dislike stretched video): 4:3
            else if (k == "wide_2d" && parseBool(v, b)) s.wide2d = b;
            else if (k == "ai_movies" && parseBool(v, b)) s.aiMovies = b;
            else if (k == "hd_textures" && parseBool(v, b)) s.hdTextures = b;
            else if (k == "voice" && (v == "english" || v == "japanese"))
                s.voice = v;
            else if (k == "japanese_disc")
                s.japaneseDisc = v;
            else if (k == "iso")
                s.iso = isoQuoted ? quotedIso : v;
            else if (k == "ui_scale" && (n = std::atoi(v.c_str())) >= 100 && n <= 200)
                s.uiScale = n;
            else if (k == "fps_counter" && parseBool(v, b)) s.fpsCounter = b;
            else if (k == "smooth_60" && parseBool(v, b)) s.smooth60 = b;
            else if (k == "present_new_only" && parseBool(v, b)) s.presentNewOnly = b;
            else if (k == "vsync" && parseBool(v, b)) s.vsync = b;
            else if (k == "diagnostics" && parseBool(v, b)) s.diagnostics = b;
            else if (k == "rumble" && parseBool(v, b)) s.rumble = b;
            else if (k == "button_icons" && (v == "auto" || v == "playstation" || v == "xbox" || v == "original"))
                s.buttonIcons = v;
            else if (k == "menu_font" && (v == "sharp" || v == "original"))
                s.menuFont = v;
            else if (k == "battle_hud" && (v == "ai" || v == "sharp" || v == "original"))
                s.battleHud = v;
            else if (k == "card_backup" && parseBool(v, b)) s.cardBackup = b;
            else if (k == "check_updates" && parseBool(v, b)) s.checkUpdates = b;
            else if (k == "launcher" && parseBool(v, b)) s.launcher = b;
            else if (k == "mouse" && parseBool(v, b)) s.mouse = b;
            else if (k == "mouse_moves" && (v == "right_stick" || v == "left_stick")) s.mouseRightStick = v == "right_stick";
            else if (k == "mouse_sensitivity" && !v.empty() && v.size() <= 2 && v.find_first_not_of("0123456789") == std::string::npos &&
                     (n = std::atoi(v.c_str())) >= 1 && n <= 10)
                s.mouseSensitivity = n;
            else if (k.rfind("mouse_", 0) == 0)
            {
                for (int i = 0; i < kMouseSourceCount; ++i)
                    if (k.substr(6) == kMouseIds[i])
                        for (int a = kMouseOtherStick; a < kPadButtonInputs; ++a)
                            if (v == mouseActionId(a)) // a wheel notch cannot be held: no other stick there
                                s.mouseButtons[i] = a == kMouseOtherStick && i >= kMouseWheelUp ? kMouseNone : a;
            }
            else if (k.rfind("key_", 0) == 0 || k.rfind("pad_", 0) == 0)
            {
                const std::string id = k.substr(4);
                for (int i = 0; i < kInCount; ++i)
                {
                    if (id != kInputIds[i])
                        continue;
                    if (k[0] == 'k' && (n = parseKey(v)) >= 0)
                        s.keys[i] = n;
                    else if (k[0] == 'p' && i < kPadButtonInputs && (n = parsePad(v)) >= 0)
                        s.pad[i] = n;
                }
            }
        }
        return s;
    }

    bool saveSettings(const Settings &s)
    {
        std::ostringstream o;
        o << "# Kessen II PC settings. The launcher writes this file; values can also be edited here.\n"
          << "aspect = " << s.aspect << "               # auto, 4:3, 16:10, 16:9, 21:9, 32:9\n"
          << "display = " << (s.display == DisplayMode::Borderless ? "borderless" : s.display == DisplayMode::Fullscreen ? "fullscreen" : "windowed")
          << "          # borderless, fullscreen, windowed\n"
          << "resolution = " << (s.resWidth > 0 ? std::to_string(s.resWidth) + "x" + std::to_string(s.resHeight) : std::string("desktop"))
          << "       # desktop or WIDTHxHEIGHT: Fullscreen's display mode, Windowed's window size\n"
          << "internal_resolution = " << s.upscale << "     # 1 (original 640x448) to 8 (7 and 8 are for 4K screens)\n"
          << "renderer = " << s.renderer << "            # d3d11, d3d12, vulkan\n"
          << "anti_aliasing = " << s.antiAliasing << "         # off, fxaa, smaa\n"
          << "texture_filtering = " << s.textureFilter << "     # ps2, forced, forced_sprites, nearest\n"
          << "anisotropic_filtering = " << s.anisotropy << "   # 0, 2, 4, 8, 16\n"
          << "edge_aa = " << (s.edgeAA ? "on" : "off") << "              # PS2 edge anti-aliasing (AA1)\n"
          << "sharpening = " << (s.sharpening ? "on" : "off") << "          # gentle sharpening of the game picture\n"
          << "fine_depth = " << (s.fineDepth ? "on" : "off") << "           # finer 3D depth: stops armour and clothing flicker (off = as the PS2)\n"
          << "far_soldiers = " << (s.farSoldiers ? "on" : "off") << "         # more battle soldiers in 3D, farther away and up to 70 (off = as the PS2)\n"
          << "volume = " << s.volume << "              # 0 to 100\n"
          << "sound_engine = " << s.soundEngine << "     # pcsx2 (the PS2's reverb and noise effects), standard (older engine)\n"
          << "movies = " << s.movies << "              # 4:3 (black bars) or zoom (fills the width, top and bottom cut)\n"
          << "wide_2d = " << (s.wide2d ? "on" : "off") << "          # wider than 4:3: menus and portraits keep their shape, the battle HUD sits in the corners\n"
          << "hd_textures = " << (s.hdTextures ? "on" : "off") << "      # AI-upscaled textures (made in the launcher or with --make-hd-textures)\n"
          << "ai_movies = " << (s.aiMovies ? "on" : "off") << "          # sharpened movies (made in the launcher or with --make-ai-movies)\n"
          << "voice = " << s.voice << "          # english or japanese (needs your own Japanese disc; story scenes then have no English)\n"
          << "# iso: your US disc image, remembered from the file picker; empty = look beside the program (no comment after it: a path may hold a #)\n"
          << "iso = " << (s.iso.empty() ? std::string() : "\"" + s.iso + "\"") << "\n"
          << "japanese_disc = " << s.japaneseDisc << "          # its disc image; empty = \"Kessen II (Japan).iso\" beside the US one\n"
          << "fps_counter = " << (s.fpsCounter ? "on" : "off") << "          # F1 in game\n"
          << "smooth_60 = " << (s.smooth60 ? "on" : "off") << "          # extra in-between pictures for smoother motion; the game itself still runs at 30\n"
          << "present_new_only = " << (s.presentNewOnly ? "on" : "off") << "   # for Lossless Scaling: each new picture is shown once (use borderless or windowed)\n"
          << "vsync = " << (s.vsync ? "on" : "off") << "            # waits for the monitor's refresh (against tearing); off: less input delay\n"
          << "diagnostics = " << (s.diagnostics ? "on" : "off") << "      # frame timing lines in logs\\kessen2.log (for finding dips)\n"
          << "rumble = " << (s.rumble ? "on" : "off") << "\n"
          << "button_icons = " << s.buttonIcons << "      # auto (matches the controller), playstation, xbox (sharp redrawn), original\n"
          << "menu_font = " << s.menuFont << "          # dialog and prompt text: sharp (redrawn smooth), original\n"
          << "battle_hud = " << s.battleHud << "          # battle HUD: ai (redrawn lettering, frames upscaled on this PC), sharp (lettering only), original\n"
          << "check_updates = " << (s.checkUpdates ? "on" : "off") << "      # at start, ask GitHub whether a newer release exists (you are asked before anything is installed)\n"
          << "card_backup = " << (s.cardBackup ? "on" : "off") << "          # copy the memory card to backups\\ at each start\n"
          << "ui_scale = " << s.uiScale << "              # launcher text size in percent: 100, 125, 150, 175 or 200 (the rows scroll when they do not fit)\n"
          << "launcher = " << (s.launcher ? "on" : "off") << "              # show the launcher at start (--launcher shows it anyway)\n"
          << "ee_loop_cycles = " << s.eeLoopCycles << "         # advanced: guest cycles per loop step, 1 to 64 (32 = old timing)\n"
          << "\n# Keyboard (key names as the launcher shows them, or none)\n";
        for (int i = 0; i < kInCount; ++i)
            o << "key_" << kInputIds[i] << " = " << keyId(s.keys[i]) << "\n";
        o << "\n# Controller: a, b, x, y, lb, rb, lt, rt, back, start, ls, rs, dpad_up/down/left/right, none\n";
        for (int i = 0; i < kPadButtonInputs; ++i)
            o << "pad_" << kInputIds[i] << " = " << kPadIds[std::clamp(s.pad[i], 0, kPadButtonCount - 1)] << "\n";
        o << "\n# Mouse as a controller: click in the game to use it, F2 gives it back\n"
          << "mouse = " << (s.mouse ? "on" : "off") << "\n"
          << "mouse_moves = " << (s.mouseRightStick ? "right_stick" : "left_stick") << "   # right_stick, left_stick\n"
          << "mouse_sensitivity = " << s.mouseSensitivity << "       # 1 to 10\n"
          << "# Buttons: a PS2 button name as in the keyboard list above, other_stick (held), or none\n";
        for (int i = 0; i < kMouseSourceCount; ++i)
            o << "mouse_" << kMouseIds[i] << " = " << mouseActionId(s.mouseButtons[i]) << "\n";
        // Written whole: to a temporary file, then renamed over the old one.
        const std::filesystem::path p = settingsPath();
        std::filesystem::path tmp = p;
        tmp += L".tmp"; // never through a narrow string: the install folder's name may not fit the code page
        {
            std::ofstream out(tmp, std::ios::trunc);
            if (!(out << o.str()))
                return false;
        }
        // One replace step: if it fails, the old file stays as it was.
        if (winReplaceFile(tmp, p))
            return true;
        {
            const auto t = p.u8string(); // UTF-8: a path outside the ANSI code page must not throw here
            std::cerr << "[settings] could not write " << std::string(t.begin(), t.end()) << std::endl;
        }
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        return false;
    }

    const char *inputName(int input) { return input >= 0 && input < kInCount ? kInputNames[input] : "?"; }

    std::string keyName(int key)
    {
        if (key == 0)
            return "-";
        const auto &m = keyNames();
        const auto it = m.find(key);
        return it != m.end() ? it->second : "Key " + std::to_string(key);
    }

    std::string padButtonName(int button)
    {
        return button > 0 && button < kPadButtonCount ? kPadNames[button] : "-";
    }

    const char *mouseSourceName(int source) { return source >= 0 && source < kMouseSourceCount ? kMouseNames[source] : "?"; }

    std::string mouseActionName(int action)
    {
        if (action == kMouseOtherStick)
            return "Other stick";
        return action >= 0 && action < kPadButtonInputs ? kInputNames[action] : "-";
    }

    Settings &activeSettings()
    {
        static Settings s = defaultSettings();
        return s;
    }
}
