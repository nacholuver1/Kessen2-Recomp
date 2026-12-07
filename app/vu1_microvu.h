// VU1 through PCSX2's microVU (the kzvu library) instead of the toolkit's interpreter.
#pragma once

#include <cstdint>
#include <string>

class PS2Runtime;

namespace kessen2
{
    enum class Vu1Engine
    {
        MicroVU,        // PCSX2's VU recompiler (default)
        Pcsx2Interp,    // PCSX2's VU interpreter (slow; a second reference)
        ToolkitInterp,  // PS2Recomp's own VU1Interpreter (the old path)
    };

    bool parseVu1Engine(const std::string &name, Vu1Engine &out); // "microvu", "pcsx2interp", "interp"

    // Before PS2Runtime::initialize(): starts the engine and lends its VU1 memory to the runtime.
    // Returns false (with a message on stderr) if the engine cannot start; the caller then keeps
    // the toolkit's interpreter.
    bool prepareVu1(Vu1Engine engine);

    // After loadELF(): routes MSCAL/MSCNT and XGKICK through the engine. No-op for ToolkitInterp
    // or when prepareVu1 failed.
    void installVu1(PS2Runtime &runtime);

    // PS2X_VU1_THREAD: drains and joins the VU1 worker and prints its wait statistics (no-op otherwise). Call after
    // runtime.run() returns, before shutdownGs().
    void shutdownVu1();

    // Game thread, every vsync (GS hook): K2_FIG_INTERP=replay-shadow drops the guest's VU1 memory pointer of a kind-6
    // sync here, so a waiting replay may start. No-op otherwise.
    void vu1OnVsync(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2);

    // K2_FIG_PRESENT: true when the VU1 worker has no live send queued or running.
    bool vu1LiveIdle();

    // One line for the exit statistics.
    std::string vu1Stats();

    // PS2X_PERF_LOG: programs run and host nanoseconds inside them (XGKICK submission included).
    void vu1PerfCounters(uint64_t &programs, uint64_t &hostNs);
}
