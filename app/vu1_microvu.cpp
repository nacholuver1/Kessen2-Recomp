// VU1 through PCSX2's microVU (kzvu, GPL-3.0+; see external/kzvu/VENDORED.txt).
//
// Why: the toolkit's VU1Interpreter models the VU pipeline cycle by cycle. In this game every 3D
// object goes through VU1 microprograms, and the interpreter took about two thirds of the game
// thread (everything outside movies ran at a third of full speed). microVU is PCSX2's recompiler
// for the same microcode; kzvu wraps it, unmodified, as a library.
//
// How it fits the runtime (the hook kzvu's README sketches):
// - kzvu owns VU1 micro and data memory (its JIT encodes their addresses). The runtime is told to
//   use those buffers (PS2Memory::setExternalVu1Memory, our fork), so VIF1 UNPACK and MPG and the
//   EE's mapped access write straight into them.
// - VIF1 MSCAL/MSCALF/MSCNT call the two callbacks below instead of the interpreter.
// - XGKICK packets go to the GIF arbiter as PATH1, as the interpreter's did.
#include "vu1_microvu.h"

#include "kzvu.h"
#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/gs/ps2_gif_arbiter.h"
#include "runtime/ps2_memory.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>

namespace kessen2
{
    namespace
    {
        // A guard against a program that never ends, as in the runtime (kVu1ProgramCycleBudget):
        // the hardware runs a program to its E bit.
        constexpr uint32_t kProgramCycleBudget = 1u << 24;

        Vu1Engine g_engine = Vu1Engine::ToolkitInterp;
        bool g_ready = false;
        PS2Runtime *g_runtime = nullptr;
        uint64_t g_lastCodeGeneration = ~0ull;
        std::atomic<uint64_t> g_programs{0};
        std::atomic<uint64_t> g_budgetStops{0};
        // PS2X_PERF_LOG: host time inside runProgram (the program and the XGKICK packets it sends).
        const bool g_perfLog = std::getenv("PS2X_PERF_LOG") != nullptr;
        std::atomic<uint64_t> g_perfNs{0};

        void onXgkick(void *user, const uint8_t *packet, uint32_t bytes, uint32_t /*startQw*/)
        {
            static_cast<PS2Memory *>(user)->submitGifPacket(GifPathId::Path1, packet, bytes);
        }

        void runProgram(uint32_t startPcOrContinue, uint32_t top, uint32_t itop)
        {
            PS2Runtime &runtime = *g_runtime;
            PS2Memory &memory = runtime.memory();

            // MPG wrote micro memory since the last program: let the JIT re-validate its cache.
            const uint64_t generation = memory.getVU1CodeGeneration();
            if (generation != g_lastCodeGeneration)
            {
                kzvuMicroWritten(0u, PS2_VU1_CODE_SIZE);
                g_lastCodeGeneration = generation;
            }

            R5900Context *context = runtime.eeScheduler().currentContext();
            const uint32_t fbrst = context ? context->vu0_fbrst : 0u;
            kzvuSetFBRST(fbrst);
            kzvuSetTop(top, itop);

            if (g_perfLog)
            {
                const auto t0 = std::chrono::steady_clock::now();
                kzvuExecute(startPcOrContinue, kProgramCycleBudget);
                g_perfNs.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                             std::chrono::steady_clock::now() - t0)
                                                             .count()),
                                   std::memory_order_relaxed);
            }
            else
                kzvuExecute(startPcOrContinue, kProgramCycleBudget);
            if (kzvuRunning())
            {
                // Out of budget without reaching the E bit. Say so (the first few times): the rest
                // of the program's vertices are not kicked until the next call finishes it.
                const uint64_t n = g_budgetStops.fetch_add(1, std::memory_order_relaxed) + 1u;
                if (n <= 5u)
                {
                    std::cerr << "[vu1] program still running after " << kProgramCycleBudget
                              << " cycles (occurrence " << n << ")" << std::endl;
                }
            }
            g_programs.fetch_add(1, std::memory_order_relaxed);

            if (context)
            {
                context->vu0_vpu_stat = (context->vu0_vpu_stat & ~0x0600u) | (kzvuVpuStat() & 0x0600u);
            }
        }
    }

    bool parseVu1Engine(const std::string &name, Vu1Engine &out)
    {
        if (name == "microvu")
            out = Vu1Engine::MicroVU;
        else if (name == "pcsx2interp")
            out = Vu1Engine::Pcsx2Interp;
        else if (name == "interp")
            out = Vu1Engine::ToolkitInterp;
        else
            return false;
        return true;
    }

    bool prepareVu1(Vu1Engine engine)
    {
        g_engine = engine;
        g_ready = false;
        if (engine == Vu1Engine::ToolkitInterp)
            return true;

        // PCSX2's defaults: its game database entry for this game (SLUS-20275) sets no VU clamp
        // mode and no VU game fix, so clamp mode 1 ("normal"), no IbitHack, no XgKickHack, and the
        // mVU flag hack on as in PCSX2's default speed hacks.
        KzvuConfig config;
        config.useJit = engine == Vu1Engine::MicroVU;
        config.clampMode = 1;
        config.iBitHack = false;
        config.flagHack = true;
        config.xgkickHack = false;
        config.xgkick = nullptr; // set in installVu1, once the runtime's memory exists
        std::string error;
        if (!kzvuInit(config, &error))
        {
            std::cerr << "[vu1] microVU could not start (" << error << "): using the toolkit's interpreter" << std::endl;
            g_engine = Vu1Engine::ToolkitInterp;
            return false;
        }
        PS2Memory::setExternalVu1Memory(kzvuCodeMem(), kzvuDataMem());
        g_ready = true;
        return true;
    }

    void installVu1(PS2Runtime &runtime)
    {
        if (!g_ready)
        {
            std::cout << "[vu1] engine: toolkit interpreter" << std::endl;
            return;
        }
        g_runtime = &runtime;
        PS2Memory &memory = runtime.memory();
        if (memory.getVU1Code() != kzvuCodeMem() || memory.getVU1Data() != kzvuDataMem())
        {
            // The runtime did not take the engine's buffers: the JIT would run on memory the game
            // never writes. Leave the interpreter in place rather than draw nothing.
            std::cerr << "[vu1] the runtime is not using the engine's VU1 memory: keeping the toolkit's interpreter" << std::endl;
            g_ready = false;
            return;
        }

        KzvuConfig config;
        config.useJit = g_engine == Vu1Engine::MicroVU;
        config.clampMode = 1;
        config.iBitHack = false;
        config.flagHack = true;
        config.xgkickHack = false;
        config.xgkick = &onXgkick;
        config.xgkickUser = &memory;
        kzvuSetConfig(config);

        memory.setVu1MscalCallback([](uint32_t startPC, uint32_t top, uint32_t itop)
                                   { runProgram(startPC, top, itop); });
        memory.setVu1MscntCallback([](uint32_t top, uint32_t itop)
                                   { runProgram(0xFFFFFFFFu, top, itop); });
        std::cout << "[vu1] engine: " << (g_engine == Vu1Engine::MicroVU ? "PCSX2 microVU" : "PCSX2 VU interpreter")
                  << " (kzvu)" << std::endl;
    }

    void vu1PerfCounters(uint64_t &programs, uint64_t &hostNs)
    {
        programs = g_programs.load(std::memory_order_relaxed);
        hostNs = g_perfNs.load(std::memory_order_relaxed);
    }

    std::string vu1Stats()
    {
        std::ostringstream o;
        if (!g_ready)
        {
            o << "[vu1] toolkit interpreter";
            return o.str();
        }
        o << "[vu1] programs=" << g_programs.load() << " vu_cycles=" << kzvuCycles()
          << " xgkicks=" << kzvuXgkickCount() << " budget_stops=" << g_budgetStops.load()
          << " jit_cache_resets=" << kzvuCacheResets(1);
        return o.str();
    }
}
