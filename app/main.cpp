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
// --spu2 ENGINE    SPU2 (sound processor): toolkit (default) or pcsx2 (PCSX2's SPU2 through kzspu2)
// --shots-dir DIR  save a screenshot into DIR every --shot-every seconds (default 10)
#include "ps2_runtime.h"

#include "gs_pcsx2.h"
#include "input_record.h"
#include "input_script.h"
#include "kessen2_overrides.h"
#include "overlay_manager.h"
#include "ee_sampler.h"
#include "perf_split.h"
#include "probes.h"
#include "vu1_microvu.h"
#include "runtime/ee_scheduler.h"
#include "screenshots.h"
#include "selftest.h"
#include "spu2_pcsx2.h"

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
        std::filesystem::path elf = "game/disc/SLUS_202.75";
        int seconds = 0;
        bool idleSkip = true;
        bool hostCatchUp = true;
        bool selfTest = false;
        kessen2::Vu1Engine vu1 = kessen2::Vu1Engine::MicroVU;
        kessen2::GsRenderer gs = kessen2::GsRenderer::Cpu;
        kessen2::Spu2Engine spu2 = kessen2::Spu2Engine::Toolkit;
        std::string shotsDir;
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

    bool parseArgs(int argc, char *argv[], Options &opt)
    {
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
            else if (a == "--no-host-catchup")
            {
                opt.hostCatchUp = false;
            }
            else if (a == "--iso" || a == "--elf" || a == "--seconds" || a == "--shots-dir" || a == "--shot-every" || a == "--probe" || a == "--input" || a == "--record" || a == "--replay" || a == "--vu1" || a == "--gs" || a == "--spu2")
            {
                const char *v = next();
                if (!v)
                {
                    std::cerr << "[kessen2] missing value for " << a << "\n";
                    return false;
                }
                if (a == "--iso")
                    opt.iso = v;
                else if (a == "--elf")
                    opt.elf = v;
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
                    if (!kessen2::loadInputReplay(v))
                    {
                        std::cerr << "[kessen2] --replay: cannot read " << v << " (missing, empty or malformed)" << std::endl;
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
                          << "\nusage: kessen2 [--iso <disc.iso>] [--elf <SLUS_202.75>] [--seconds N] [--no-idle-skip] [--no-host-catchup] [--probe LIST] [--vu1 microvu|pcsx2interp|interp] [--gs cpu|pcsx2] [--spu2 toolkit|pcsx2] [--shots-dir <folder> [--shot-every N]]\n";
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
    Options opt;
    if (!parseArgs(argc, argv, opt))
    {
        return 2;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(opt.iso, ec) || !std::filesystem::is_regular_file(opt.elf, ec))
    {
        std::cerr << "[kessen2] need the disc image (" << opt.iso.string() << ") and the boot ELF ("
                  << opt.elf.string() << ")\n";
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

    try
    {
        kessen2::setIdleSkip(opt.idleSkip);
        // Before the runtime exists: its IOP emulator looks for the host SPU2 when it starts.
        kessen2::installSpu2(opt.spu2);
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
        if (!opt.shotsDir.empty() || kessen2::hasInputScript())
        {
            // The runtime calls the draw callback once per presented frame; it must be set before initialize().
            runtime.setDebugUiCallbacks([](PS2Runtime &, void *) {},
                                        [](PS2Runtime &rt, void *)
                                        {
                                            // Game time (VBlanks at 59.94 Hz), not wall time: a loaded machine
                                            // must not shift the script against what is on screen.
                                            kessen2::applyInputScript(rt, static_cast<double>(rt.eeScheduler().currentVSyncTick()) / 59.94);
                                            kessen2::screenshotTick();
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
        if (!runtime.loadELF(std::filesystem::absolute(opt.elf).string()))
        {
            std::cerr << "[kessen2] could not load " << opt.elf.string() << "\n";
            return 1;
        }
        // loadELF sets the IO roots from the ELF's folder; add the disc image so CD reads and
        // file lookups use the real disc (see the ISO 9660 lookup in our PS2Recomp fork).
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.cdImage = std::filesystem::absolute(opt.iso);
        PS2Runtime::setIoPaths(paths);
        kessen2::installOverlays();
        kessen2::installProbes(runtime);
        kessen2::installInputRecorder(runtime);
        if (opt.selfTest)
            return kessen2::runSelfTest(runtime);
        kessen2::installVu1(runtime);
        kessen2::installGs(runtime, opt.gs);
        runtime.eeScheduler().setHostTimeCatchUp(opt.hostCatchUp);
        std::cout << "[kessen2] elf=" << paths.elfPath.string() << " iso=" << paths.cdImage.string() << std::endl;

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
        kessen2::printProbeTotals();
        std::cout << kessen2::vu1Stats() << std::endl;
        std::cout << kessen2::gsStats() << std::endl;
        std::cout << kessen2::spu2Stats() << std::endl;
        kessen2::shutdownSpu2();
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
