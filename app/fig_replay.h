// Interpolated 60 fps pictures, stage 5 (R0): replay engine for one frame's VIF1 sends on kzvu (PCSX2 microVU).
// Design and tests: docs/interpolation-progress.md, "Stage 5 runtime design". Taken from the offline T4/T5 core
// (work/stage4/t5/core_from_t4.inc, identity PASS on 692 frames), made a library: no globals, a stop flag checked
// between programs and between cycle-budget units, and kicks and DIRECT blocks kept in production order.
// App-side header (not a runtime ABI header): plain C++, no runtime types, so the offline tools link it too.
// Not wired into the exe yet (R0 is offline only).
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace kessen2::figreplay
{
    // Our VIF1 registers (the fork's processVIF1Data semantics, ps2_vif1_interpreter.cpp).
    struct Vif
    {
        uint32_t cycle = 0, mode = 0, mask = 0, row[4] = {}, col[4] = {}, ofst = 0, base = 0, tops = 0, itops = 0;
        bool dbf = false;
        uint32_t pendingImageQwc = 0; // DIRECT IMAGE data still to come (the fork's m_vif1PendingPath2ImageQwc)
    };

    // VU1 state: data and micro memory, kzvu's whole VU1 state (kzvuSaveVu1: VURegs, microVU's resume state, VPU_STAT,
    // the collected XGKICK bytes; design v5 snapshot contract), and our VIF registers. vf/vi/acc are the register view
    // T4's snapshot cycle used (kept for the offline tools' hash and diagnostics; putSnap restores from `vu1`).
    struct Snapshot
    {
        std::vector<uint8_t> mem = std::vector<uint8_t>(0x4000), code = std::vector<uint8_t>(0x4000);
        std::vector<uint8_t> vu1;
        uint32_t vf[32][4] = {}, vi[32] = {}, acc[4] = {};
        Vif vif;
    };

    struct Engine
    {
        Vif vif;
        uint8_t *mem = nullptr, *code = nullptr; // kzvuDataMem(), kzvuCodeMem() (set by the caller)
        bool codeDirty = true;                   // the next run calls kzvuMicroWritten (after an MPG or a code restore)
        uint32_t fbrst = 0;                      // FBRST for the programs of the current send (the live StreamJob's)
        uint32_t mpgCount = 0;

        // Diverted output, in production order: order[i] = {1, kick index} or {2, direct index}.
        std::vector<uint8_t> kickBytes, directBytes;
        std::vector<std::pair<size_t, uint32_t>> kicks, directs; // offset, size
        std::vector<uint32_t> kickStartQw, kickRun;
        std::vector<std::pair<uint8_t, uint32_t>> order;
        std::vector<int> kickPart; // T5: figure part of the run that produced each kick (-1: not attributed)
        int curPart = -1;
        int (*mapRun)(uint32_t op, uint32_t imm, uint32_t cmdOffset) = nullptr;

        // Diagnostics hooks for the offline tools (nullptr = off).
        void *hookUser = nullptr;
        void (*beforeRun)(void *user, uint32_t pc, uint32_t top, uint32_t itop) = nullptr;
        void (*afterRun)(void *user) = nullptr;

        // Stop (design step 5): checked between VIF commands and between execution units of `unitCycles`.
        const std::atomic<bool> *stopRequest = nullptr;
        uint32_t unitCycles = 1u << 24;           // one unit per program by default (identical to T4)
        uint32_t programCycleBudget = 1u << 24;   // as app/vu1_microvu.cpp: a program past this is a budget stop
        bool stopped = false;                      // a stop or a budget stop was taken; processSend returns false
        // Test hook: stop after this many execution units in total (0 = never). For R0's injected stops.
        uint64_t stopAtUnit = 0;
        uint64_t unitsRun = 0;

        // Counters.
        uint64_t execTicks = 0, divertTicks = 0;
        uint32_t runs = 0, budgetStops = 0, unknownCodes = 0, unpacks = 0, truncated = 0, mscnt = 0, mscalf = 0;
        uint32_t copyPathKicks = 0, copyPathNonWrap = 0;
        uint64_t codeRevalidations = 0; // kzvuMicroWritten calls made by putSnap
        bool kickTimer = true;
        bool skipToFirstRun = false; // first replayed send of a log: its data commands before the first MSCAL are in VUDM

        // order.size() at the start of each processSend since clearOutput (send boundaries for the splice).
        std::vector<size_t> sendStart;

        void clearOutput();
        // One send through the replay VIF1. false = stopped (state left mid-send; the caller restores a snapshot).
        bool processSend(const uint8_t *data, uint32_t size);
        // The XGKICK callback body (kzvu config: xgkick = &figreplay::onKick, xgkickUser = this engine).
        void kick(const uint8_t *packet, uint32_t bytes, uint32_t startQw);

        void takeSnap(Snapshot &s) const;
        // Ends any program a stop left running (kzvuAbortProgram), then restores everything; re-validates the JIT
        // (kzvuMicroWritten) before the register blob when micro memory changed. false = the kzvu blob was refused
        // (not this build's): the caller must not trust VU1 state.
        bool putSnap(const Snapshot &s);

    private:
        void runProgram(uint32_t pc, uint32_t top, uint32_t itop);
        void unpack(uint32_t cmd, const uint8_t *src, uint32_t avail, uint32_t &consumed, bool &trunc);
        void divertDirect(const uint8_t *p, uint32_t bytes);
        bool stopNow();
    };

    // A packet that did not come from the replayed sends (game-thread PATH3/arbiter packets; design step 2), recorded
    // with its position: before the `index`-th worker packet (kick or DIRECT block) of send `send`; index equal to that
    // send's packet count = after its last packet (also "between sends").
    struct Foreign
    {
        uint32_t send = 0, index = 0;
        uint8_t path = 3;
        std::vector<uint8_t> bytes;
    };
    struct OutPacket
    {
        uint8_t path = 0; // 1 kick, 2 DIRECT, 3 foreign (its own path in `foreignPath`)
        uint8_t foreignPath = 0;
        const uint8_t *data = nullptr;
        uint32_t size = 0;
    };
    // Worker packets per send of the engine's output (kicks + DIRECT blocks), for the count check of design step 2.
    std::vector<uint32_t> packetsPerSend(const Engine &e);
    // The frame's packets in transfer order: the engine's output with the foreign packets put back at their positions.
    // `foreign` must be in record order (non-decreasing (send, index)). false = a position outside the output, or out
    // of order (the frame is held).
    bool splice(const Engine &e, const std::vector<Foreign> &foreign, std::vector<OutPacket> &out);

    // kzvu XGKICK callback: user = Engine*.
    void onKick(void *user, const uint8_t *packet, uint32_t bytes, uint32_t startQw);

    // Size of a DIRECT block's IMAGE data that runs past its end (the fork's pendingGifImageQwc).
    uint32_t pendingImageQwc(const uint8_t *data, uint32_t size);
}
