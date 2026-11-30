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

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>

// Fork hooks (ps2_memory.cpp, ps2_runtime.cpp), declared where they are used.
void ps2xSetExternalVu0Memory(uint8_t *code, uint8_t *data) noexcept;
void ps2xSetVu0MicroprogramHandler(bool (*handler)(PS2Runtime &, R5900Context *, uint32_t)) noexcept;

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

    // ---- VU0 micro mode through PCSX2's microVU0 (kzvu0Call) -------------------------------------------------------
    // Why (2026-11-30 battle profile): VCALLMS ran the toolkit's cycle-by-cycle VU interpreter, 18.6% of the game
    // thread. PS2X_VU0_JIT=0 keeps the interpreter. PS2X_VU0_VERIFY=<n>: the first n calls run on both and are
    // compared (VF, VI, ACC, Q, flags, VU0 data memory); mismatches are logged and the JIT result is kept.
    const bool g_vu0Jit = []
    {
        const char *v = std::getenv("PS2X_VU0_JIT");
        return v == nullptr || *v != '0';
    }();
    bool g_vu0Ready = false;
    uint64_t g_vu0LastGeneration = ~0ull;
    std::atomic<uint64_t> g_vu0Calls{0};
    uint64_t g_vu0VerifyLeft = []
    {
        const char *v = std::getenv("PS2X_VU0_VERIFY");
        return (v && *v) ? std::strtoull(v, nullptr, 10) : 0ull;
    }();
    uint64_t g_vu0VerifyDone = 0, g_vu0VerifyMismatch = 0;
    bool g_vu0Bypass = false; // set while the verify mode runs the interpreter

    Kzvu0CallOut callVu0Jit(R5900Context *ctx, uint32_t startPc)
    {
        Kzvu0Host host;
        host.vf = reinterpret_cast<uint32_t(*)[4]>(ctx->vu0_vf);
        host.vi = ctx->vi;
        host.acc = reinterpret_cast<uint32_t *>(&ctx->vu0_acc);
        host.status = &ctx->vu0_status;
        host.mac = &ctx->vu0_mac_flags;
        host.clip = &ctx->vu0_clip_flags;
        host.clip2 = &ctx->vu0_clip_flags2;
        host.r = reinterpret_cast<uint32_t *>(&ctx->vu0_r);
        host.i = reinterpret_cast<uint32_t *>(&ctx->vu0_i);
        host.q = reinterpret_cast<uint32_t *>(&ctx->vu0_q);
        const Kzvu0CallOut out = kzvu0Call(host, startPc, kProgramCycleBudget, ctx->vu0_fbrst);
        ctx->vu0_pc = out.tpc;
        ctx->vu0_tpc = out.tpc;
        ctx->vu0_vpu_stat = (ctx->vu0_vpu_stat & 0xFF00u) | (out.vpuStat & 0x6u);
        ctx->vu0_vpu_stat2 = 0;
        return out;
    }

    bool runVu0(PS2Runtime &runtime, R5900Context *ctx, uint32_t startPc)
    {
        if (g_vu0Bypass || !g_vu0Ready)
            return false;
        const uint64_t generation = runtime.memory().getVU0CodeGeneration();
        if (generation != g_vu0LastGeneration)
        {
            kzvu0MicroWritten(0u, kKzvu0CodeSize);
            g_vu0LastGeneration = generation;
        }
        g_vu0Calls.fetch_add(1, std::memory_order_relaxed);
        if (g_vu0VerifyLeft == 0u)
        {
            callVu0Jit(ctx, startPc);
            return true;
        }

        // Verify: the interpreter first, then the JIT from the same input; compare.
        --g_vu0VerifyLeft;
        static std::array<uint8_t, kKzvu0DataSize> dataIn, dataInterp;
        uint8_t *data = kzvu0DataMem();
        std::memcpy(dataIn.data(), data, kKzvu0DataSize);
        const R5900Context in = *ctx;
        g_vu0Bypass = true;
        runtime.executeVU0Microprogram(nullptr, ctx, startPc);
        g_vu0Bypass = false;
        const R5900Context interp = *ctx;
        std::memcpy(dataInterp.data(), data, kKzvu0DataSize);
        *ctx = in;
        std::memcpy(data, dataIn.data(), kKzvu0DataSize);
        callVu0Jit(ctx, startPc);
        ++g_vu0VerifyDone;
        const bool vfSame = std::memcmp(ctx->vu0_vf, interp.vu0_vf, sizeof(ctx->vu0_vf)) == 0;
        const bool viSame = std::memcmp(ctx->vi, interp.vi, sizeof(ctx->vi)) == 0;
        const bool accSame = std::memcmp(&ctx->vu0_acc, &interp.vu0_acc, sizeof(ctx->vu0_acc)) == 0;
        const bool qSame = std::memcmp(&ctx->vu0_q, &interp.vu0_q, sizeof(float)) == 0;
        const bool dataSame = std::memcmp(data, dataInterp.data(), kKzvu0DataSize) == 0;
        // R and I too; P is not compared: the EE cannot read it (only VU0 micro code, MFP), and microVU keeps its own.
        const bool flagsSame = ctx->vu0_mac_flags == interp.vu0_mac_flags && ctx->vu0_status == interp.vu0_status &&
                               ctx->vu0_clip_flags == interp.vu0_clip_flags &&
                               std::memcmp(&ctx->vu0_i, &interp.vu0_i, sizeof(float)) == 0 &&
                               (_mm_cvtsi128_si32(_mm_castps_si128(ctx->vu0_r)) & 0x7FFFFF) ==
                                   (_mm_cvtsi128_si32(_mm_castps_si128(interp.vu0_r)) & 0x7FFFFF);
        if (!(vfSame && viSame && accSame && qSame && dataSame && flagsSame))
        {
            const uint64_t n = ++g_vu0VerifyMismatch;
            if (n <= 20u)
            {
                int vfDiff = 0;
                for (int r = 0; r < 32; ++r)
                    if (std::memcmp(&ctx->vu0_vf[r], &interp.vu0_vf[r], 16) != 0)
                        ++vfDiff;
                int dataDiff = 0;
                for (uint32_t q = 0; q < kKzvu0DataSize / 16u; ++q)
                    if (std::memcmp(data + q * 16u, dataInterp.data() + q * 16u, 16) != 0)
                        ++dataDiff;
                std::cerr << "[vu0:verify] mismatch #" << n << " start=0x" << std::hex << startPc << std::dec
                          << " vf_regs=" << vfDiff << " vi=" << !viSame << " acc=" << !accSame << " q=" << !qSame
                          << std::hex << " mac=0x" << interp.vu0_mac_flags << "/0x" << ctx->vu0_mac_flags << " status=0x"
                          << interp.vu0_status << "/0x" << ctx->vu0_status << " clip=0x" << interp.vu0_clip_flags << "/0x"
                          << ctx->vu0_clip_flags << std::dec << " data_qwords=" << dataDiff << " (interp/jit)" << std::endl;
            }
        }
        if (g_vu0VerifyLeft == 0u)
            std::cerr << "[vu0:verify] done: " << g_vu0VerifyDone << " calls, " << g_vu0VerifyMismatch << " mismatches"
                      << std::endl;
        return true;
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
        config.vu0UseJit = true;
        config.vu0ClampMode = -1; // as VU1: PCSX2's default for this game
        std::string error;
        if (!kzvuInit(config, &error))
        {
            std::cerr << "[vu1] microVU could not start (" << error << "): using the toolkit's interpreter" << std::endl;
            g_engine = Vu1Engine::ToolkitInterp;
            return false;
        }
        PS2Memory::setExternalVu1Memory(kzvuCodeMem(), kzvuDataMem());
        if (g_vu0Jit && engine == Vu1Engine::MicroVU)
            ps2xSetExternalVu0Memory(kzvu0CodeMem(), kzvu0DataMem());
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
        config.vu0UseJit = true;
        config.vu0ClampMode = -1;
        kzvuSetConfig(config);
        if (g_vu0Jit && g_engine == Vu1Engine::MicroVU)
        {
            if (memory.getVU0Code() == kzvu0CodeMem() && memory.getVU0Data() == kzvu0DataMem())
            {
                g_vu0Ready = true;
                ps2xSetVu0MicroprogramHandler(&runVu0);
                std::cout << "[vu0] engine: PCSX2 microVU0 (kzvu)" << (g_vu0VerifyLeft ? " with verify" : "") << std::endl;
            }
            else
                std::cerr << "[vu0] the runtime is not using kzvu's VU0 memory: keeping the toolkit's interpreter" << std::endl;
        }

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
