// Kessen II PC: entry point. Loads the player's boot ELF, points the runtime at their disc image
// and runs the recompiled game.
//
//   kessen2 [--iso <disc.iso>] [--elf <SLUS_202.75>] [--seconds N] [--no-idle-skip]
//           [--shots-dir <folder> [--shot-every N]]
//
// --seconds N      stop after N seconds of wall time (for unattended test runs)
// --no-idle-skip   let the main loop spin while it waits for VBlank (for A/B measurements)
// --no-host-catchup  events wait for accounted EE cycles only (for A/B measurements)
// --input SCRIPT   scripted controller input, e.g. "8:cross 20:start 25:cross*10" (seconds:button,
//                  +button for chords, /S to hold S seconds instead of 0.25, *N to repeat every
//                  second N times; lup/ldown/lleft/lright and rup/... are full stick deflections)
// --record FILE    write every controller change (port 0) with its VBlank count to FILE
// --replay FILE    feed a --record file to the game by VBlank count; after its last line the real
//                  controller takes over (app/input_record.cpp)
// --selftest       call recompiled game library functions (pow, fabs) on the host and check them;
//                  exits before the game starts (app/selftest.cpp)
// --probe LIST     count and log calls of recompiled functions (hex addresses, comma separated)
// --vu1 ENGINE     VU1 engine: microvu (PCSX2 recompiler, default), pcsx2interp (PCSX2 interpreter),
//                  interp (the toolkit's interpreter; slow)
// --gs RENDERER    GS renderer: cpu (the toolkit's CPU backend, default) or pcsx2 (PCSX2's hardware
//                  GS through kzgs, Direct3D 11)
// --spu2 ENGINE    SPU2 (sound processor): toolkit or pcsx2 (PCSX2's SPU2 through kzspu2). Default: toolkit in
//                  test runs, the sound_engine setting in a normal start
// --aspect A      display aspect: 4:3 (original), 16:9 or 21:9 (or a number such as 1.78); wider than
//                  4:3 widens the 3D view (Hor+, as PCSX2's 16:9 patch) and the window
// Player options (a normal start; ignored by test runs with --seconds, --replay, --input or --selftest): they
// override kessen2.ini for one run. --launcher / --no-launcher, --display borderless|fullscreen|windowed,
// --resolution desktop|WIDTHxHEIGHT, --internal-res 1-8, --movies 4:3|stretch, --wide-2d on|off, --fps-counter on|off, --rumble on|off,
// --card-backup on|off, --present-new-only on|off (for Lossless Scaling), --sharpening on|off, --button-icons auto|playstation|xbox|original, --menu-font sharp|original, --fine-depth on|off, --far-soldiers on|off, --smooth-60 on|off, --vsync on|off, --ee-loop-cycles 1-64 (guest cycles per loop step; default 4, 32 = old timing). In game: F1 FPS counter, F12 screenshot, Alt+Enter window / full screen.
// --shots-dir DIR  save a screenshot into DIR every --shot-every seconds (default 10)
#include "game_code.h"
#include "ps2_runtime.h"

#include "gs_pcsx2.h"
#include "wide2d.h"
#include "input_record.h"
#include "input_script.h"
#include "kessen2_overrides.h"
#include "launcher.h"
#include "updater.h"
#include "boot_elf.h"
#include "card_import.h"
#include "disc_finder.h"
#include "first_start_build.h"
#include <fstream>
#include <iterator>
#include "sysinfo.h"
#include "player.h"
#include "settings.h"
#include "ai_hud.h"
#include "ai_movies.h"
#include "hd_textures.h"
#include "jp_voice.h"
#include "win_platform.h"
#include "overlay_manager.h"
#include "ee_sampler.h"
#include "perf_split.h"
#include "probes.h"
#include "vu1_microvu.h"
#include "runtime/ee_scheduler.h"
#include "screenshots.h"
#include "selftest.h"
#include "soldier_distance.h"
#include "spu2_pcsx2.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif
#include <vector>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <sstream>
#include <iostream>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace
{
    struct Options
    {
        std::filesystem::path iso = "game/Kessen II (USA).iso";
        bool isoGiven = false;              // --iso was on the command line: used as is, never searched around
        std::filesystem::path elf = "game/disc/SLUS_202.75";
        int seconds = 0;
        bool idleSkip = true;
        bool hostCatchUp = true;
        bool selfTest = false;
        kessen2::Vu1Engine vu1 = kessen2::Vu1Engine::MicroVU;
        kessen2::GsRenderer gs = kessen2::GsRenderer::Cpu;
        kessen2::Spu2Engine spu2 = kessen2::Spu2Engine::Toolkit;
        std::string shotsDir;
        float aspect = 0.0f; // 0: not set, the original picture
        // Player options (command line overrides kessen2.ini for this run)
        bool gsSet = false, spu2Set = false, replay = false;
        int launcher = -1;                 // -1 as the settings say, 0 --no-launcher, 1 --launcher
        std::string aspectText, display, movies, hdTextures, aiMovies, fpsCounter, rumble, cardBackup, presentNewOnly, fineDepth, farSoldiers, smooth60, checkUpdates, vsync, wide2d, sharpening, buttonIcons, menuFont, battleHud;
        std::string voice;                  // english or japanese
        std::filesystem::path japaneseIso;
        bool checkJapaneseVoice = false;    // --check-japanese-voice: compare every clip, then exit
        bool makeHdTextures = false;                        // --make-hd-textures: the HD texture step, then exit
        bool makeAiMovies = false, prepare = false;         // --make-ai-movies: the AI movie step, then exit
        bool getAiHud = false;                              // --get-ai-hud: the battle HUD's upscaler, then exit
        std::filesystem::path importCard;                   // --import-card FILE: a PCSX2 card image or PSU into mc0, then exit
        bool overwriteSave = false;                         // --overwrite: with --import-card, replace a save already there
        bool findDisc = false;                              // --find-disc: find (or pick) and remember the disc, print it, exit
        bool buildGameCode = false;                         // --build-game-code: build game\code from the disc, then exit
        int windowHeight = 0, internalRes = 0, resWidth = -1, resHeight = -1; // -1: not given; 0: desktop
        int eeLoopCycles = 0;              // 0: not given
        int uiScale = 0;                   // --ui-scale 100-200: the launcher's text size for this run (0: as the settings say)
        int shotEvery = 10;
    };

    bool parseCount(const char *v, long max, int &out)
    {
        char *end = nullptr;
        const long s = std::strtol(v, &end, 10);
        if (end == v || *end != '\0' || s <= 0 || s > max)
            return false;
        out = static_cast<int>(s);
        return true;
    }

    // Path arguments come from the wide command line, so an ISO under a name outside the ANSI code page is found
    // (narrow argv would turn those characters into '?'). Falls back to the narrow text when the counts differ.
    struct WideArgs
    {
        std::vector<std::filesystem::path> v;
        WideArgs(int argc)
        {
#ifdef _WIN32
            int n = 0;
            wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
            if (w)
            {
                if (n == argc)
                    for (int k = 0; k < n; ++k)
                        v.emplace_back(std::wstring(w[k]));
                LocalFree(w);
            }
#endif
        }
        std::filesystem::path path(int i, const char *narrow) const
        {
            return (i >= 0 && i < static_cast<int>(v.size())) ? v[i] : std::filesystem::path(narrow);
        }
    };

    bool parseArgs(int argc, char *argv[], Options &opt)
    {
        const WideArgs wide(argc);
        for (int i = 1; i < argc; ++i)
        {
            const std::string a = argv[i];
            auto next = [&]() -> const char * { return (i + 1 < argc) ? argv[++i] : nullptr; };
            if (a == "--no-idle-skip")
            {
                opt.idleSkip = false;
            }
            else if (a == "--selftest")
            {
                opt.selfTest = true;
            }
            else if (a.rfind("--japanese-iso=", 0) == 0) // the form RecompLauncher passes an optional input in
                opt.japaneseIso = (i < static_cast<int>(wide.v.size()) && wide.v[i].native().size() > 15)
                                      ? std::filesystem::path(wide.v[i].native().substr(15))
                                      : std::filesystem::path(a.substr(15));
            else if (a == "--no-update-check")
                opt.checkUpdates = "off";
            else if (a == "--launcher" || a == "--no-launcher")
            {
                opt.launcher = a == "--launcher" ? 1 : 0;
            }
            else if (a == "--resolution")
            {
                const char *v = next();
                int w = 0, h = 0;
                if (v && std::string(v) == "desktop")
                    opt.resWidth = opt.resHeight = 0;
                else if (v && std::sscanf(v, "%dx%d", &w, &h) == 2 && w >= 640 && h >= 360 && w <= 15360 && h <= 8640)
                    opt.resWidth = w, opt.resHeight = h;
                else
                {
                    std::cerr << "[kessen2] --resolution takes desktop or WIDTHxHEIGHT (e.g. 2560x1440)" << std::endl;
                    return false;
                }
            }
            else if (a == "--display" || a == "--movies" || a == "--ai-movies" || a == "--hd-textures" || a == "--fps-counter" || a == "--rumble" || a == "--card-backup" || a == "--present-new-only" || a == "--fine-depth" || a == "--far-soldiers" || a == "--sharpening" || a == "--button-icons" || a == "--menu-font" || a == "--battle-hud" || a == "--smooth-60" || a == "--check-updates" || a == "--vsync" || a == "--wide-2d" ||
                     a == "--window-height" || a == "--internal-res" || a == "--ee-loop-cycles" || a == "--ui-scale")
            {
                const char *v = next();
                const std::string s = v ? v : "";
                auto onOff = [&](std::string &out) { if (s != "on" && s != "off") return false; out = s; return true; };
                bool ok = false;
                if (a == "--display")
                    ok = (s == "borderless" || s == "fullscreen" || s == "windowed") && (opt.display = s, true);
                else if (a == "--movies")
                    ok = (s == "4:3" || s == "zoom") && (opt.movies = s, true);
                else if (a == "--button-icons")
                    ok = (s == "auto" || s == "playstation" || s == "xbox" || s == "original") && (opt.buttonIcons = s, true);
                else if (a == "--menu-font")
                    ok = (s == "sharp" || s == "original") && (opt.menuFont = s, true);
                else if (a == "--battle-hud")
                    ok = (s == "ai" || s == "sharp" || s == "original") && (opt.battleHud = s, true);
                else if (a == "--ai-movies")
                    ok = onOff(opt.aiMovies);
                else if (a == "--hd-textures")
                    ok = onOff(opt.hdTextures);
                else if (a == "--fps-counter")
                    ok = onOff(opt.fpsCounter);
                else if (a == "--present-new-only")
                    ok = onOff(opt.presentNewOnly);
                else if (a == "--vsync")
                    ok = onOff(opt.vsync);
                else if (a == "--smooth-60")
                    ok = onOff(opt.smooth60);
                else if (a == "--check-updates")
                    ok = onOff(opt.checkUpdates);
                else if (a == "--wide-2d")
                    ok = onOff(opt.wide2d);
                else if (a == "--sharpening")
                    ok = onOff(opt.sharpening);
                else if (a == "--fine-depth")
                    ok = onOff(opt.fineDepth);
                else if (a == "--far-soldiers")
                    ok = onOff(opt.farSoldiers);
                else if (a == "--rumble")
                    ok = onOff(opt.rumble);
                else if (a == "--card-backup")
                    ok = onOff(opt.cardBackup);
                else if (a == "--ee-loop-cycles")
                    ok = parseCount(s.c_str(), 64, opt.eeLoopCycles);
                else if (a == "--ui-scale")
                    ok = parseCount(s.c_str(), 200, opt.uiScale) && opt.uiScale >= 100;
                else if (a == "--window-height")
                    ok = parseCount(s.c_str(), 4320, opt.windowHeight) && opt.windowHeight >= 360;
                else
                    ok = parseCount(s.c_str(), 8, opt.internalRes);
                if (!ok)
                {
                    std::cerr << "[kessen2] bad value for " << a << ": " << s << std::endl;
                    return false;
                }
            }
            else if (a == "--voice")
            {
                const char *v = next();
                opt.voice = v ? v : "";
                if (opt.voice != "english" && opt.voice != "japanese")
                {
                    std::cerr << "[kessen2] --voice takes english or japanese" << std::endl;
                    return false;
                }
            }
            else if (a == "--japanese-iso")
            {
                const char *v = next();
                if (!v)
                {
                    std::cerr << "[kessen2] missing value for --japanese-iso\n";
                    return false;
                }
                opt.japaneseIso = wide.path(i, v);
            }
            else if (a == "--check-japanese-voice")
            {
                opt.checkJapaneseVoice = true;
            }
            else if (a == "--get-ai-hud")
            {
                opt.getAiHud = true;
            }
            else if (a == "--make-hd-textures")
            {
                opt.makeHdTextures = true;
            }
            else if (a == "--make-ai-movies")
            {
                opt.makeAiMovies = true;
            }
            else if (a == "--prepare")
            {
                opt.prepare = true; // RecompLauncher's build step: the game code (player build), then the asked extras
            }
            else if (a == "--import-card")
            {
                const char *v = next();
                if (!v)
                {
                    std::cerr << "[kessen2] missing value for --import-card\n";
                    return false;
                }
                opt.importCard = wide.path(i, v);
            }
            else if (a == "--overwrite")
            {
                opt.overwriteSave = true;
            }
            else if (a == "--find-disc")
            {
                opt.findDisc = true;
            }
            else if (a == "--build-game-code")
            {
                opt.buildGameCode = true;
            }
            else if (a == "--no-host-catchup")
            {
                opt.hostCatchUp = false;
            }
            else if (a == "--iso" || a == "--elf" || a == "--seconds" || a == "--shots-dir" || a == "--shot-every" || a == "--probe" || a == "--input" || a == "--record" || a == "--replay" || a == "--vu1" || a == "--gs" || a == "--spu2" || a == "--aspect")
            {
                const char *v = next();
                if (!v)
                {
                    std::cerr << "[kessen2] missing value for " << a << "\n";
                    return false;
                }
                if (a == "--iso")
                    opt.iso = wide.path(i, v), opt.isoGiven = true;
                else if (a == "--elf")
                    opt.elf = wide.path(i, v);
                else if (a == "--shots-dir")
                    opt.shotsDir = v;
                else if (a == "--input")
                {
                    if (!kessen2::parseInputScript(v))
                    {
                        std::cerr << "[kessen2] --input: bad script (expected e.g. \"8:cross 20:start 25:cross*10\")" << std::endl;
                        return false;
                    }
                }
                else if (a == "--record")
                {
                    if (!kessen2::openInputRecording(v))
                    {
                        std::cerr << "[kessen2] --record: cannot write " << v << std::endl;
                        return false;
                    }
                }
                else if (a == "--replay")
                {
                    opt.replay = true;
                    if (!kessen2::loadInputReplay(v))
                    {
                        std::cerr << "[kessen2] --replay: cannot read " << v << " (missing, empty or malformed)" << std::endl;
                        return false;
                    }
                }
                else if (a == "--aspect")
                {
                    opt.aspectText = v;
                    if (opt.aspectText == "auto")
                    {
                        opt.aspect = 0.0f; // the screen's shape (player mode)
                        continue;
                    }
                    // Tolerant: quotes, spaces, and 16x9 / 16/9 / 16:9 all mean the same.
                    std::string s;
                    for (const char *c = v; *c; ++c)
                        if (*c != '"' && *c != 0x27 && *c != ' ')
                            s += (*c == 'x' || *c == 'X' || *c == '/') ? ':' : *c;
                    const size_t colon = s.find(':');
                    char *end = nullptr;
                    if (colon != std::string::npos)
                    {
                        const float w = std::strtof(s.c_str(), &end);
                        const float h = std::strtof(s.c_str() + colon + 1, nullptr);
                        opt.aspect = (h > 0.0f) ? w / h : 0.0f;
                        if (s == "21:9")
                            opt.aspect = 64.0f / 27.0f; // the 2560x1080 shape TVs call 21:9
                    }
                    else
                    {
                        const float n = std::strtof(s.c_str(), &end);
                        opt.aspect = (end != s.c_str() && *end == 0) ? n : 0.0f;
                    }
                    if (!(opt.aspect >= 1.0f && opt.aspect <= 4.0f))
                    {
                        std::cerr << "[kessen2] --aspect got \"" << v << "\" (" << std::strlen(v)
                                  << " chars): takes 4:3, 16:9, 21:9 or a number from 1 to 4" << std::endl;
                        return false;
                    }
                }
                else if (a == "--vu1")
                {
                    if (!kessen2::parseVu1Engine(v, opt.vu1))
                    {
                        std::cerr << "[kessen2] --vu1 takes microvu, pcsx2interp or interp" << std::endl;
                        return false;
                    }
                }
                else if (a == "--gs")
                {
                    opt.gsSet = true;
                    if (!kessen2::parseGsRenderer(v, opt.gs))
                    {
                        std::cerr << "[kessen2] --gs takes cpu or pcsx2" << std::endl;
                        return false;
                    }
                }
                else if (a == "--spu2")
                {
                    if (!kessen2::parseSpu2Engine(v, opt.spu2))
                    {
                        std::cerr << "[kessen2] --spu2 takes toolkit or pcsx2" << std::endl;
                        return false;
                    }
                    opt.spu2Set = true;
                }
                else if (a == "--probe")
                {
                    if (!kessen2::requestProbes(v))
                    {
                        std::cerr << "[kessen2] --probe needs up to 16 hex addresses separated by commas" << std::endl;
                        return false;
                    }
                }
                else if (!parseCount(v, 86400, a == "--seconds" ? opt.seconds : opt.shotEvery))
                {
                    std::cerr << "[kessen2] " << a << " needs a whole number from 1 to 86400\n";
                    return false;
                }
            }
            else
            {
                std::cerr << "[kessen2] unknown argument " << a
                          << "\nusage: kessen2 [--iso <disc.iso>] [--elf <SLUS_202.75>] [--seconds N] [--no-idle-skip] [--no-host-catchup] [--probe LIST] [--vu1 microvu|pcsx2interp|interp] [--gs cpu|pcsx2] [--spu2 toolkit|pcsx2] [--aspect auto|4:3|16:10|16:9|21:9|32:9] [--launcher|--no-launcher] [--display borderless|fullscreen|windowed] [--resolution desktop|WxH] [--internal-res 1-8] [--movies 4:3|zoom] [--ai-movies on|off] [--make-ai-movies] [--hd-textures on|off] [--make-hd-textures] [--prepare] [--build-game-code] [--find-disc] [--import-card <card.ps2|save.psu> [--overwrite]] [--voice english|japanese] [--japanese-iso <disc.iso>] [--check-japanese-voice] [--fps-counter on|off] [--rumble on|off] [--card-backup on|off] [--present-new-only on|off] [--sharpening on|off] [--fine-depth on|off] [--far-soldiers on|off] [--smooth-60 on|off] [--check-updates on|off|--no-update-check] [--ee-loop-cycles N] [--ui-scale 100-200] [--shots-dir <folder> [--shot-every N]]\n";
                return false;
            }
        }
        return true;
    }
}

// One line with every guest thread (where it is and what it waits on) and every semaphore:
// the first thing to read when the game runs but shows nothing.
uint64_t ps2xIopEeCyclesGiven() noexcept; // fork: ps2_runtime.cpp (diagnostics)
std::string ps2xIopIrqCounters();         // fork: ps2xIOP iop_intrman.cpp (diagnostics)
std::string ps2xIopCallsCut();            // fork: ps2xIOP iop_emulator.cpp (diagnostics)

static void dumpThreads(PS2Runtime &runtime)
{
    const EeKernelSnapshot s = runtime.eeScheduler().snapshot();
    // Rates since the previous dump: host frames are VBlanks, game frames are main-loop passes.
    static uint64_t lastVsync = 0, lastFrames = 0, lastSlow = 0;
    static auto lastTime = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(now - lastTime).count();
    const uint64_t vsync = runtime.eeScheduler().currentVSyncTick();
    const uint64_t frames = kessen2::stats().framesReleased;
    const uint64_t slow = kessen2::stats().slowFrames;
    std::ostringstream o;
    if (dt > 0.5)
    {
        o << "[kessen2] rate vblank/s=" << (vsync - lastVsync) / dt << " game_fps=" << (frames - lastFrames) / dt
          << " slow_frames=" << (slow - lastSlow) << " vsync=" << vsync << " game_time=" << vsync / 59.94 << "\n";
    }
    lastVsync = vsync;
    lastFrames = frames;
    lastSlow = slow;
    lastTime = now;
    o << "[kessen2] threads running=" << s.runningThreadId;
    for (const EeThreadSnapshot &t : s.threads)
    {
        o << " | id=" << std::dec << t.id << std::hex << " pc=0x" << t.pc << " ra=0x" << t.ra
          << " entry=0x" << t.entry << std::dec << " status=" << static_cast<int>(t.status)
          << " wait=" << static_cast<int>(t.waitReason) << ":" << t.waitId << " prio=" << t.currentPriority;
    }
    o << " | sema(id=count/max,waiters):";
    for (const EeSemaphoreSnapshot &m : s.semaphores)
    {
        o << " " << m.id << "=" << m.count << "/" << m.maxCount << "," << m.waiters;
    }
    // PS2X_WATCH=0xADDR[,0xADDR...]: guest RAM words printed with each thread line (game state
    // words of a stall, read without touching the code paths that race).
    static const std::vector<uint32_t> watch = []
    {
        std::vector<uint32_t> list;
        if (const char *v = std::getenv("PS2X_WATCH"))
        {
            std::string text(v);
            size_t pos = 0;
            while (pos < text.size())
            {
                const size_t end = text.find(',', pos);
                list.push_back(static_cast<uint32_t>(std::stoul(text.substr(pos, end - pos), nullptr, 16)));
                if (end == std::string::npos)
                    break;
                pos = end + 1;
            }
        }
        return list;
    }();
    if (!watch.empty())
    {
        const uint8_t *ram = runtime.memory().getRDRAM();
        // IOP time against host time: EE cycles handed to the IOP / EE clock (294.912 MHz).
        static const auto start = std::chrono::steady_clock::now();
        const double hostSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        const double iopSeconds = static_cast<double>(ps2xIopEeCyclesGiven()) / 294912000.0;
        o << "\n[kessen2] watch host_s=" << hostSeconds << " iop_s=" << iopSeconds
          << " iop_irq(delivered/disabled/nohandler):" << ps2xIopIrqCounters()
          << " iop_calls_cut=" << ps2xIopCallsCut();
        for (const uint32_t address : watch)
        {
            uint32_t value = 0;
            std::memcpy(&value, ram + (address & (PS2_RAM_SIZE - 1u) & ~3u), 4);
            o << " 0x" << std::hex << address << "=0x" << value << std::dec;
        }
    }
    std::cout << o.str() << std::endl;
}

int main(int argc, char *argv[])
{
    // The exe (PCSX2's GS, SPU2 and VU code) is built for AVX2: say so in plain words instead of crashing.
    if (!kessen2::cpuSupported())
        return 26;
    Options opt;
    // Until the start is past the disc, everything printed is kept in `early`: a failed start must not rotate the play logs
    // (only three are kept), and the text is replayed into the log, or to the console, once the start has gone on. A failure
    // before that point lands in logs\start-error.txt (not rotated) and, in player mode, in a message box.
    std::ostringstream early;
    std::streambuf *const realOut = std::cout.rdbuf(), *const realErr = std::cerr.rdbuf();
    std::cout.rdbuf(early.rdbuf());
    std::cerr.rdbuf(early.rdbuf());
    const auto u8 = [](const std::filesystem::path &p)
    {
        const auto t = p.u8string();
        return std::string(t.begin(), t.end());
    };
    const auto flushEarly = [&]
    {
        std::cout.rdbuf(realOut);
        std::cerr.rdbuf(realErr);
        std::cout << early.str();
        std::cout.flush();
        early.str("");
    };
    const auto startFailed = [&](const std::string &why, bool box)
    {
        std::cout.rdbuf(realOut);
        std::cerr.rdbuf(realErr);
        std::cerr << early.str() << "[kessen2] " << why << std::endl;
        std::error_code e2;
        std::filesystem::create_directories(kessen2::exeDir() / "logs", e2);
        if (std::ofstream f(kessen2::exeDir() / "logs" / "start-error.txt", std::ios::trunc); f)
            f << early.str() << why << "\n";
        if (box)
            kessen2::showMessage("Kessen II PC could not start:\n\n" + why, true);
        return 2;
    };
    if (!parseArgs(argc, argv, opt))
    {
        std::string text = early.str();
        early.str("");
        // A dialog unless the invocation looks like a helper or test run (those answer on stdout and in their exit code).
        bool looksHelper = false;
        for (int i = 1; i < argc; ++i)
            for (const char *h : {"--build-game-code", "--prepare", "--get-ai-hud", "--make-hd-textures", "--make-ai-movies",
                                  "--check-japanese-voice", "--find-disc", "--import-card", "--seconds", "--replay", "--selftest", "--input"})
                looksHelper = looksHelper || std::strcmp(argv[i], h) == 0;
        return startFailed(text.empty() ? "the command line is not valid" : text, !looksHelper);
    }
    std::error_code ec;
    const bool helperMode = opt.buildGameCode || opt.prepare || opt.getAiHud || opt.makeHdTextures || opt.makeAiMovies ||
                            opt.checkJapaneseVoice || !opt.importCard.empty();
    const bool testRun = opt.seconds > 0 || opt.replay || opt.selfTest || kessen2::hasInputScript();
    const bool playerMode = !helperMode && !testRun && !opt.findDisc;
    if (!opt.importCard.empty())
    {
        // Needs no disc: the card folder next to the exe, a verified backup under backups\ before any overwrite.
        flushEarly();
        kessen2::ImportOptions io;
        io.overwrite = opt.overwriteSave;
        io.backupRoot = kessen2::exeDir() / "backups";
        std::string message, error;
        // The card folder is mc0 beside the boot ELF, as the runtime and the start-up backup have it (game\disc\mc0).
        const std::filesystem::path cardDir =
            (std::filesystem::is_regular_file(opt.elf, ec) ? std::filesystem::absolute(opt.elf).parent_path()
                                                           : kessen2::exeDir() / "game" / "disc") / "mc0";
        if (kessen2::importCard(opt.importCard, cardDir, io, message, error))
        {
            std::cout << message << std::endl;
            return 0;
        }
        std::cout << "Import failed: " << error << std::endl;
        return 1;
    }
    // Where is the disc? Player mode and --find-disc only (helper modes and test runs keep what they did): --iso as given
    // (checked), else the remembered path, beside the program, its game folder, the working folder's game/, and last a
    // file picker, whose choice is checked and remembered at once.
    if (playerMode || opt.findDisc)
    {
        std::string why;
        if (opt.isoGiven)
        {
            if (!kessen2::checkUsDisc(opt.iso, why))
                return startFailed("The disc image " + u8(opt.iso) + " cannot be used: " + why + ".", playerMode);
        }
        else
        {
            std::filesystem::path found;
            std::string how, message;
            std::vector<std::string> notes;
            const bool ok = kessen2::findDisc(kessen2::readRememberedIso(), found, how, notes);
            for (const std::string &n : notes)
                std::cout << "[kessen2] " << n << std::endl;
            if (ok)
            {
                opt.iso = found;
                std::cout << "[kessen2] disc image (" << how << "): " << u8(found) << std::endl;
            }
            else if (kessen2::askForDisc(found, message))
            {
                opt.iso = found;
                kessen2::Settings s = kessen2::loadSettings();
                s.iso = u8(std::filesystem::absolute(found, ec));
                const bool saved = kessen2::saveSettings(s);
                std::cout << "[kessen2] disc image (chosen" << (saved ? ", remembered" : ", NOT remembered: kessen2.ini cannot be written")
                          << "): " << u8(found) << std::endl;
            }
            else
                return startFailed(message + (playerMode ? " Start it again and choose your disc image, or start it with --iso <disc.iso>, "
                                                           "or put your US disc image (.iso) beside kessen2.exe."
                                                         : ""),
                                   playerMode);
        }
        if (opt.findDisc)
        {
            flushEarly();
            std::cout << "disc " << u8(opt.iso) << std::endl;
            return 0;
        }
    }
    // Past the disc: from here on the log (player mode, started from a console or by double-click) gets everything.
    if (playerMode && kessen2::winStdoutIsConsole())
    {
        std::cout.rdbuf(realOut);
        std::cerr.rdbuf(realErr);
        kessen2::winRedirectLog(kessen2::exeDir() / "logs" / "kessen2.log");
        std::cout << early.str();
        std::cout.flush();
        early.str("");
        std::error_code e2;
        std::filesystem::remove(kessen2::exeDir() / "logs" / "start-error.txt", e2); // a stale reason would mislead
    }
    else
        flushEarly();
    if (opt.buildGameCode || opt.prepare)
    {
#if defined(K2_PLAYER_BUILD) && K2_PLAYER_BUILD
        // The game code first (docs/first-start-build.md step 3): "progress 1 Already built" when it is current.
        if (!std::filesystem::is_regular_file(opt.iso, ec))
        {
            std::cout << "The disc image was not found: " << u8(opt.iso) << std::endl;
            return kessen2::kBuildWrongDisc;
        }
        const int buildRc = kessen2::buildGameCodeConsole(opt.iso);
        if (buildRc != kessen2::kBuildOk || opt.buildGameCode)
            return buildRc;
#else
        if (opt.buildGameCode)
        {
            std::cout << "progress 1 This build links its game code: nothing to build" << std::endl;
            return 0;
        }
#endif
    }
    int hudRc = 0;
    if (opt.getAiHud)
    {
        hudRc = kessen2::aiHudGet();
        if (!opt.makeAiMovies && !opt.makeHdTextures) // RecompLauncher can ask for several
            return hudRc;
    }
    if (opt.makeHdTextures)
    {
        if (!std::filesystem::is_regular_file(opt.iso, ec))
        {
            std::cout << "The disc image was not found: " << u8(opt.iso) << std::endl;
            return 2;
        }
        const int texturesRc = kessen2::hdTexturesMake(opt.iso);
        if (texturesRc || !opt.makeAiMovies)
            return texturesRc ? texturesRc : hudRc;
    }
    if (opt.prepare && !opt.makeAiMovies)
    {
#if !(defined(K2_PLAYER_BUILD) && K2_PLAYER_BUILD)
        std::cout << "progress 1 Nothing to build" << std::endl;
#endif
        return 0;
    }
    if (opt.makeAiMovies)
    {
        if (!std::filesystem::is_regular_file(opt.iso, ec))
        {
            std::cout << "The disc image was not found: " << u8(opt.iso) << std::endl;
            return 2;
        }
        const int moviesRc = kessen2::aiMoviesMake(opt.iso);
        return moviesRc ? moviesRc : hudRc;
    }
    kessen2::aiMoviesSetIso(opt.iso);
    kessen2::hdTexturesSetIso(opt.iso);
    // The Japanese disc: --japanese-iso, the setting, else beside the US image.
    auto japaneseIso = [&](const std::string &fromSettings)
    {
        if (!opt.japaneseIso.empty())
            return opt.japaneseIso;
        if (!fromSettings.empty())
            return std::filesystem::path(fromSettings);
        return opt.iso.parent_path() / "Kessen II (Japan).iso";
    };
    if (opt.checkJapaneseVoice)
        return kessen2::jpVoiceCheck(opt.iso, japaneseIso(kessen2::loadSettings().japaneseDisc));
    if (std::filesystem::is_regular_file(opt.iso, ec) && !std::filesystem::is_regular_file(opt.elf, ec))
    {
        // A player has only the disc image: read the boot ELF from it, once, into the program folder.
        const std::filesystem::path dest = kessen2::exeDir() / "game" / "disc" / "SLUS_202.75";
        const std::string want = "image_size=" + std::to_string(std::filesystem::file_size(opt.iso, ec)) + "\n";
        std::string have;
        if (std::ifstream mk(dest.parent_path() / "extracted.ok", std::ios::binary); mk)
            have.assign(std::istreambuf_iterator<char>(mk), std::istreambuf_iterator<char>());
        if (std::filesystem::is_regular_file(dest, ec) && have == want) // the same image, fully extracted
            opt.elf = dest;
        else
        {
            std::string err, warn;
            if (kessen2::extractBootElf(opt.iso, dest, err, warn))
            {
                opt.elf = dest;
                std::cout << "[kessen2] boot program read from the disc image" << std::endl;
                if (!warn.empty())
                    std::cout << "[kessen2] WARNING: " << warn << std::endl;
            }
            else
                std::cerr << "[kessen2] " << err << "\n";
        }
    }
    if (!std::filesystem::is_regular_file(opt.iso, ec) || !std::filesystem::is_regular_file(opt.elf, ec))
    {
        std::cerr << "[kessen2] need the disc image (" << u8(opt.iso) << ") and the boot ELF ("
                  << u8(opt.elf) << ")\n";
        if (playerMode) // the play log was already rotated by now: keep the reason where the next start finds it too
        {
            std::error_code e3;
            std::filesystem::create_directories(kessen2::exeDir() / "logs", e3);
            if (std::ofstream f(kessen2::exeDir() / "logs" / "start-error.txt", std::ios::trunc); f)
                f << "need the disc image (" << u8(opt.iso) << ") and the boot program (" << u8(opt.elf)
                  << "); the reason is in kessen2.log\n";
        }
        if (playerMode)
            kessen2::showMessage("Kessen II PC could not start: the disc image or its boot program was not found (" +
                                     u8(opt.iso) + ").\n\nStart it with --iso <disc.iso>, or put your US disc image "
                                     "(.iso) beside kessen2.exe.",
                                 true);
        return 2;
    }

    // Declared outside the try block so that every exit path, an exception included, can stop
    // and join the watchdog (destroying a joinable std::thread calls std::terminate).
    std::atomic<bool> done{false};
    std::thread watchdog;
    auto stopWatchdog = [&]()
    {
        done.store(true);
        if (watchdog.joinable())
            watchdog.join();
    };

    // Player mode: a normal start, not a test run. Settings from kessen2.ini, the launcher, a log file, the main
    // build's engines (PCSX2 hardware GS, VU1 on its worker thread). Test runs keep the old defaults.
    if (!testRun)
    {
        kessen2::Settings s = kessen2::loadSettings();
        kessen2::logSystemInfo();
        kessen2::updaterCleanup();
        if (!opt.checkUpdates.empty())
            s.checkUpdates = opt.checkUpdates == "on";
        if (opt.uiScale >= 100)
            kessen2::setLauncherUiScaleOverride(opt.uiScale); // this run only; never saved by itself
        if (kessen2::updaterCheckAndApply(s.checkUpdates)) // started the new version: this one ends
            return 0;
        if (opt.launcher == 1 || (opt.launcher == -1 && s.launcher))
        {
            kessen2::setLauncherCardFolder(std::filesystem::absolute(opt.elf).parent_path() / "mc0");
            if (!kessen2::runLauncher(s))
            {
                std::cout << "[kessen2] launcher: quit" << std::endl;
                std::cout.flush();
                return 0;
            }
        }
        // Command-line overrides, for this run only.
        if (kessen2::validAspect(opt.aspectText))
            s.aspect = opt.aspectText;
        if (!opt.display.empty())
            s.display = opt.display == "fullscreen" ? kessen2::DisplayMode::Fullscreen
                        : opt.display == "windowed" ? kessen2::DisplayMode::Windowed : kessen2::DisplayMode::Borderless;
        if (opt.windowHeight > 0)
            s.resWidth = (opt.windowHeight * 16 / 9 + 1) & ~1, s.resHeight = opt.windowHeight;
        if (opt.resWidth >= 0)
            s.resWidth = opt.resWidth, s.resHeight = opt.resHeight;
        if (opt.internalRes > 0)
            s.upscale = opt.internalRes;
        if (opt.eeLoopCycles > 0)
            s.eeLoopCycles = opt.eeLoopCycles;
        if (!opt.movies.empty())
            s.movies = opt.movies;
        if (!opt.hdTextures.empty())
            s.hdTextures = opt.hdTextures == "on";
        if (!opt.aiMovies.empty())
            s.aiMovies = opt.aiMovies == "on";
        if (!opt.fpsCounter.empty())
            s.fpsCounter = opt.fpsCounter == "on";
        if (!opt.rumble.empty())
            s.rumble = opt.rumble == "on";
        if (!opt.cardBackup.empty())
            s.cardBackup = opt.cardBackup == "on";
        if (!opt.presentNewOnly.empty())
            s.presentNewOnly = opt.presentNewOnly == "on";
        if (!opt.vsync.empty())
            s.vsync = opt.vsync == "on";
        if (!opt.buttonIcons.empty())
            s.buttonIcons = opt.buttonIcons;
        if (!opt.menuFont.empty())
            s.menuFont = opt.menuFont;
        if (!opt.battleHud.empty())
            s.battleHud = opt.battleHud;
        if (!opt.sharpening.empty())
            s.sharpening = opt.sharpening == "on";
        if (!opt.fineDepth.empty())
            s.fineDepth = opt.fineDepth == "on";
        if (!opt.farSoldiers.empty())
            s.farSoldiers = opt.farSoldiers == "on";
        if (!opt.smooth60.empty())
            s.smooth60 = opt.smooth60 == "on";
        if (!opt.wide2d.empty())
            s.wide2d = opt.wide2d == "on";
        if (!opt.voice.empty())
            s.voice = opt.voice;
        kessen2::wide2d::setEnabled(s.wide2d);
        kessen2::activeSettings() = s;
        if (s.voice == "japanese")
            kessen2::jpVoiceInstall(opt.iso, japaneseIso(s.japaneseDisc));
        // --aspect with a number (1.85) wins; otherwise the setting's aspect ("auto": the screen's shape).
        if (opt.aspect <= 0.0f || kessen2::validAspect(opt.aspectText))
            opt.aspect = kessen2::effectiveAspect(s);
        if (!opt.gsSet)
            opt.gs = kessen2::GsRenderer::Pcsx2;
        if (!opt.spu2Set && s.soundEngine == "pcsx2")
            opt.spu2 = kessen2::Spu2Engine::Pcsx2;
        if (!std::getenv("PS2X_VU1_THREAD"))
            _putenv_s("PS2X_VU1_THREAD", "1");
        if (!std::getenv("K2_GS_UPSCALE"))
            _putenv_s("K2_GS_UPSCALE", std::to_string(s.upscale).c_str());
        // The graphics settings, unless a switch was set by hand (tests).
        auto setDefault = [](const char *name, const std::string &value)
        {
            if (!std::getenv(name))
                _putenv_s(name, value.c_str());
        };
        if (s.diagnostics)
            setDefault("PS2X_PERF_LOG", "1");
        // In-between pictures (docs/second-engine-plan.md): the switches of the play-tested set. Only where it was play-tested
        // (Direct3D 11) and can run (microVU on the VU1 worker thread).
        const char *vu1Thread = std::getenv("PS2X_VU1_THREAD");
        const bool smoothOn = s.smooth60 && opt.gs == kessen2::GsRenderer::Pcsx2 && s.renderer == "d3d11" &&
                              opt.vu1 == kessen2::Vu1Engine::MicroVU && vu1Thread && std::string(vu1Thread) == "1";
        if (smoothOn)
        {
            setDefault("K2_FIG_INTERP", "replay-shadow");
            setDefault("K2_FIG_SHADOW_EVERY", "1");
            setDefault("K2_FIG_SHADOW_DELAY", "1");
            setDefault("K2_FIG_SHADOW_HASH_EVERY", "64");
            setDefault("K2_FIG_HELPER", "1");
            setDefault("K2_FIG_PRESENT", "1");
            setDefault("K2_FIG_ENGINE2", "1");
            setDefault("K2_FIG_TAIL_OK", "1");
            setDefault("PS2X_PRESENT_NEW_ONLY", "1");
        }
        if (s.presentNewOnly)
            setDefault("PS2X_PRESENT_NEW_ONLY", "1");
        setDefault("K2_GS_RENDERER", s.renderer);
        setDefault("K2_GS_AA", s.antiAliasing);
        setDefault("K2_GS_FILTER", s.textureFilter);
        setDefault("K2_GS_ANISO", std::to_string(s.anisotropy));
        setDefault("K2_GS_EDGEAA", s.edgeAA ? "1" : "0");
        setDefault("K2_GS_SHARPEN", s.sharpening ? "1" : "0"); // PCSX2's lowest step: already as crisp as the movies' cas 0.6
        setDefault("K2_GS_FINE_DEPTH", s.fineDepth ? "1" : "0");
        setDefault("K2_FAR_SOLDIERS", s.farSoldiers ? "1" : "0");
        setDefault("K2_GS_HD_TEXTURES", s.hdTextures && kessen2::hdTexturesMade() ? "1" : "0");
        // Loop cost (the fork reads PS2X_LOOP_CYCLES once, at its first checkpoint, after this).
        setDefault("PS2X_LOOP_CYCLES", std::to_string(s.eeLoopCycles));
        std::cout << "[kessen2] diagnostics setting " << (s.diagnostics ? "on" : "off") << ", PS2X_PERF_LOG "
                  << (std::getenv("PS2X_PERF_LOG") ? "set" : "NOT set") << " (timing lines need both)" << std::endl;
        kessen2::playerConfigure(opt.aspect);
        kessen2::setGsMenuFont(s.menuFont == "sharp"); // before the first frame: the first dialog must not use the old letters
        kessen2::setGsBattleHud(kessen2::battleHudMode(s));
        if (s.battleHud == "ai")
            kessen2::aiHudLoad();
        std::cout << "[kessen2] player mode: ee_loop_cycles " << (std::getenv("PS2X_LOOP_CYCLES") ? std::getenv("PS2X_LOOP_CYCLES") : "?")
                  << ", aspect " << s.aspect << ", display " << int(s.display) << ", internal resolution "
                  << s.upscale << "x, sharpening " << (s.sharpening ? "on" : "off") << ", fine depth " << (s.fineDepth ? "on" : "off") << ", smooth 60 " << (smoothOn ? "on" : "off") << ", wide 2d " << (s.wide2d ? "on" : "off") << ", movies " << s.movies << ", ai movies " << (s.aiMovies ? "on" : "off") << ", hd textures " << (!s.hdTextures ? "off" : kessen2::hdTexturesMade() ? "on" : "on (not completely made)") << ", rumble " << (s.rumble ? "on" : "off") << ", button icons " << s.buttonIcons << ", menu font " << s.menuFont << ", battle hud " << s.battleHud
                  << std::endl;
        if (s.cardBackup)
            kessen2::backupMemoryCard(std::filesystem::absolute(opt.elf).parent_path() / "mc0");
    }

    try
    {
        kessen2::setIdleSkip(opt.idleSkip);
        if (testRun && opt.voice == "japanese") // test runs; player mode has installed it from the settings
            kessen2::jpVoiceInstall(opt.iso, japaneseIso(""));
        if (!opt.wide2d.empty()) // test runs; player mode has set it from the settings
            kessen2::wide2d::setEnabled(opt.wide2d == "on");
        if (opt.aspect > 0.0f)
            kessen2::setAspect(opt.aspect); // before initialize() (window shape) and loadELF (overrides)
        // Before the runtime exists: its IOP emulator looks for the host SPU2 when it starts.
        kessen2::installSpu2(opt.spu2);
        {
#if defined(K2_PLAYER_BUILD) && K2_PLAYER_BUILD
            // First start (or a new version): build game\code from the disc, with a window for players.
            if (std::string why; !kessen2::gameCodeCurrent(why))
            {
                std::cout << "[kessen2] building the game code: " << why << std::endl;
                const int buildRc = testRun ? kessen2::buildGameCodeConsole(opt.iso)
                                                                        : kessen2::buildGameCodeWindow(opt.iso);
                if (buildRc != kessen2::kBuildOk)
                {
                    std::cerr << "[kessen2] " << kessen2::buildGameCodeMessage(buildRc) << std::endl;
                    return buildRc;
                }
            }
#endif
            // The resident game code fills the runtime's function table (linked in, or kessen2_game.dll).
            std::string gameCodeError;
            if (!kessen2::loadGameCode(gameCodeError))
            {
                std::cerr << "[kessen2] " << gameCodeError << std::endl;
                return 1;
            }
        }
        PS2Runtime runtime;
        // Destroyed before `runtime` (reverse order), so the watchdog can never touch a dead runtime,
        // whichever way this block is left.
        struct JoinOnExit
        {
            std::function<void()> join;
            ~JoinOnExit() { join(); }
        } joinWatchdogFirst{stopWatchdog};
        if (!opt.shotsDir.empty())
        {
            std::filesystem::create_directories(opt.shotsDir);
            kessen2::configureScreenshots(std::filesystem::absolute(opt.shotsDir).generic_string(), opt.shotEvery);
        }
        if (!opt.shotsDir.empty() || kessen2::hasInputScript() || kessen2::playerActive())
        {
            // The runtime calls the draw callback once per presented frame; it must be set before initialize().
            runtime.setDebugUiCallbacks([](PS2Runtime &, void *) { kessen2::playerWindowInit(); },
                                        [](PS2Runtime &rt, void *)
                                        {
                                            // Game time (VBlanks at 59.94 Hz), not wall time: a loaded machine
                                            // must not shift the script against what is on screen.
                                            kessen2::applyInputScript(rt, static_cast<double>(rt.eeScheduler().currentVSyncTick()) / 59.94);
                                            kessen2::screenshotTick();
                                            kessen2::playerFrame(rt);
                                        },
                                        [](PS2Runtime &, void *) {},
                                        nullptr);
        }
        // Before initialize(): the VU1 engine lends its memory to the runtime.
        kessen2::prepareVu1(opt.vu1);
        if (!runtime.initialize("Kessen II PC"))
        {
            std::cerr << "[kessen2] runtime initialisation failed\n";
            return 1;
        }
        // The runtime opens the ELF by a narrow name: a folder outside the ANSI code page goes by its 8.3 name.
        std::string elfNarrow = std::filesystem::absolute(opt.elf).string();
#ifdef _WIN32
        {
            const std::wstring wide = std::filesystem::absolute(opt.elf).wstring();
            bool ascii = true;
            for (wchar_t c : wide)
                ascii = ascii && c < 128;
            if (!ascii)
            {
                wchar_t sp[MAX_PATH * 4];
                const DWORD n = GetShortPathNameW(wide.c_str(), sp, static_cast<DWORD>(sizeof(sp) / sizeof(sp[0])));
                if (n > 0 && n < sizeof(sp) / sizeof(sp[0]))
                {
                    std::string s;
                    for (DWORD k = 0; k < n && sp[k] < 128; ++k)
                        s += static_cast<char>(sp[k]);
                    if (s.size() == n)
                        elfNarrow = s;
                }
            }
        }
#endif
        if (!runtime.loadELF(elfNarrow))
        {
            std::cerr << "[kessen2] could not load " << opt.elf.string() << "\n";
            return 1;
        }
        // loadELF sets the IO roots from the ELF's folder; add the disc image so CD reads and
        // file lookups use the real disc (see the ISO 9660 lookup in our PS2Recomp fork).
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.cdImage = std::filesystem::absolute(opt.iso);
        PS2Runtime::setIoPaths(paths);
        kessen2::writeSoldierDetail(runtime.memory().getRDRAM()); // the recompiled game reads it
        kessen2::installOverlays();
        kessen2::installFrameRateOverlayHooks(); // needs the overlay tables
        kessen2::installProbes(runtime);
        kessen2::installInputRecorder(runtime);
        if (opt.selfTest)
            return kessen2::runSelfTest(runtime);
        kessen2::installVu1(runtime);
        kessen2::installGs(runtime, opt.gs);
        runtime.eeScheduler().setHostTimeCatchUp(opt.hostCatchUp);
        std::cout << "[kessen2] elf=" << u8(paths.elfPath) << " iso=" << u8(paths.cdImage) << std::endl; // UTF-8: a path outside the ANSI code page must not throw

        if (opt.seconds > 0)
        {
            watchdog = std::thread([&runtime, &done, s = opt.seconds]()
                                   {
                const auto begin = std::chrono::steady_clock::now();
                const auto until = begin + std::chrono::seconds(s);
                auto nextDump = begin + std::chrono::seconds(10);
                while (!done.load() && std::chrono::steady_clock::now() < until)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if (!done.load() && std::chrono::steady_clock::now() >= nextDump)
                    {
                        nextDump += std::chrono::seconds(10);
                        dumpThreads(runtime);
                    }
                }
                if (done.load())
                    return;
                dumpThreads(runtime);
                std::cout << "[kessen2] --seconds " << s << " reached, stopping" << std::endl;
                runtime.requestStop();
                for (int i = 0; i < 150 && !done.load(); ++i)   // 15 s grace, then hard exit
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (!done.load())
                {
                    std::cout << "[kessen2] did not stop in time, exiting" << std::endl;
                    std::cout.flush();
                    std::_Exit(3);
                } });
        }

        const auto started = std::chrono::steady_clock::now();
        kessen2::startPerfSplit(runtime);
        kessen2::startEeSampler(runtime);
        runtime.run();
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        kessen2::stopEeSampler();
        kessen2::stopPerfSplit();
        stopWatchdog();
        // PS2X_RAM_DUMP=<file>: write the 32 MB of EE RAM at exit (game data: local reading only).
        if (const char *dumpPath = std::getenv("PS2X_RAM_DUMP"); dumpPath && *dumpPath)
        {
            if (const uint8_t *ram = runtime.eeScheduler().rdram())
            {
                constexpr size_t kRamBytes = 32u * 1024u * 1024u;
                std::FILE *f = std::fopen(dumpPath, "wb");
                const bool written = f && std::fwrite(ram, 1, kRamBytes, f) == kRamBytes;
                const bool closed = f && std::fclose(f) == 0;
                std::cout << "[kessen2] RAM dump to " << dumpPath << (written && closed ? " written" : " FAILED") << std::endl;
            }
        }
        kessen2::shutdownVu1();
        kessen2::shutdownGs();
        const kessen2::Stats st = kessen2::stats();
        const uint64_t vsyncs = runtime.eeScheduler().currentVSyncTick();
        const uint64_t eeCycles = runtime.eeScheduler().snapshot().eeCycle;
        const uint64_t caughtUp = runtime.eeScheduler().hostTimeCatchUpCycles();
        std::cout << "[kessen2] stats seconds=" << elapsed << " vsync=" << vsyncs << " (" << vsyncs / elapsed << "/s)"
                  << " frames=" << st.framesReleased << " (" << st.framesReleased / elapsed << "/s)"
                  << " polls=" << st.polls << " waits=" << st.waits
                  << " idle_skip=" << (opt.idleSkip ? "on" : "off")
                  << " host_catchup=" << (opt.hostCatchUp ? "on" : "off")
                  << " ee_cycles=" << eeCycles << " caught_up=" << (eeCycles ? 100.0 * caughtUp / eeCycles : 0.0) << "%" << std::endl;
        kessen2::printOverlayStats();
        kessen2::printFrameRateStats();
        kessen2::printProbeTotals();
        std::cout << kessen2::vu1Stats() << std::endl;
        std::cout << kessen2::gsStats() << std::endl;
        std::cout << kessen2::spu2Stats() << std::endl;
        kessen2::shutdownSpu2();
        kessen2::playerShutdown();
        kessen2::closeInputRecording();
        std::cout << "[kessen2] run ended" << std::endl;
    }
    catch (const std::exception &e)
    {
        stopWatchdog();
        std::cerr << "[kessen2] fatal exception: " << e.what() << std::endl;
        return 1;
    }
    catch (...)
    {
        stopWatchdog();
        std::cerr << "[kessen2] fatal exception: unknown" << std::endl;
        return 1;
    }
    std::cout.flush();
    std::cerr.flush();
    std::_Exit(0);
}
