# Performance: architectural options (first pass, 2026-12-03)

Rule (user): for each major problem weigh (1) local, (2) subsystem, (3) architectural fixes; evidence, risks, code
locations and a test plan before any implementation. Goal: the best faithful PC version. **Nothing here is
implemented.** "Measured" is from a run or log; "read" is from the code; "inferred" is untested.

Paths: `RT` = `external/PS2Recomp/ps2xRuntime/src/lib`, `RC` = `external/PS2Recomp/ps2xRecomp/src/lib`.

## 0. Prerequisite: replays that can prove "behaves the same"
Evidence: the same exe gives different battle positions between runs; fix B's divergences could not be explained.
Read: host time enters guest state through `catchUpToHostTime` (`RT/Kernel/EeScheduler.cpp:555`, already has the switch
`m_hostTimeCatchUp`), timer deadlines in `waitForEvent` (:2241), and events posted by other threads (`postEvent` :466).
- Option: a test-only deterministic mode (guest time from counted cycles only, external wakes delivered at fixed guest
  cycles), plus a hash of guest RAM every N VBlanks.
- Risk: a game thread yield loop may stall without catch-up (the reason it exists). Other nondeterminism is unknown.
- Test: two runs of one exe give equal hashes. Until then, no larger change below can be proven faithful.

## 1. Battle hitches and heavy battle frames (game thread)
### 1a. The host call stack is thrown away and rebuilt
Read: `dispatchGuestBranch` (`RT/ps2_runtime.cpp:1638-1705`) returns false for a due checkpoint, for a jump routed
through the runtime, and for a call whose callee ends anywhere but the fall-through; generated callers then `return`
(`RC/control_flow_emitter.cpp:187-208`), up to `EeScheduler::run` (:394-450), which looks the continuation up by
address. Measured (2026-12-02): about 1.2M scheduler-loop passes in 76.5M cycles of the mine frame.
Inferred, not measured: most passes follow such unwinds (then one pass per stack level on the way back).
- Local: one lookup instead of `hasFunction` + `lookupFunction` (`ps2_runtime.cpp:1353,1382`; ~4-5% of hitch samples).
- Subsystem: at the call site, follow tail transfers in a loop and keep the host stack (runtime .cpp only).
- Architectural: the recompiler emits real calls and tail calls (merge split functions), or each guest thread runs on a
  host fiber so nothing ever has to resume by address.
- Risk: non-local returns, thread switches and exceptions rely on the unwind. A tail jump and a real transfer look
  alike from `pc` alone.
- Test: counters in `run()` for why each pass happened, one replay. Go on only if unwinds dominate.

### 1b. Bookkeeping at every call and loop back-edge
Read: `checkpointDue` -> `advanceGuestCycles` -> `advanceEeTimers` (`EeScheduler.cpp:482-543`,
`ps2_memory.cpp:540-640`) runs the IPU, GIF_STAT and four timers each time. Measured: 10.7M calls in the mine frame,
about 6-10% of hitch samples (profile before D/E/B).
- Local: cheaper function body.
- Subsystem: event-driven timers (compute COUNT when read; one "next interrupt cycle" compare).
- Architectural: charge cycles per basic block with one inline countdown (header change, full regeneration).
- Risk: interrupt timing moves. Test: eager and lazy timers side by side in unit tests, then section 0.

### 1c. The recompiled code itself (~40% of hitch samples) and memory helpers (~9%)
- Local: check compiler settings for the generated code; PGO / LTO / AVX2. **Not checked yet.** Behaviour risk is
  low but not zero (floating point flags must not change).
- Subsystem: inline scratchpad access (full rebuild); keep guest registers in host registers within a block (`RC`).
- Architectural: native replacements for the hot effect routines (shared chain 0x66F1E0 -> 0x63AC10 -> 0x63B940 in
  three of the four longest hitches), each checked against the recompiled original with `--selftest`.

### Looked at and not worth it now
Moving the IOP (sound processor) to its own thread: measured median 3% of the game thread in battle, max 6%.

## 2. Frame rate and smoothness
Measured (B replays): game thread ~14.5 ms per 30 fps frame in a typical battle stretch, ~22 ms in the slowest tenth;
VU1 worker median 23% of real time, max 40% (5-s windows). 60 fps needs < 16.7 ms.
Already decoupled: VU1/GS thread; optional present-on-new-picture (`ps2_runtime.cpp` host loop).
- Local: section 1.
- Subsystem: external frame generation (done, "Lossless Scaling Mode").
- Architectural A: interpolate between 30 Hz game states in the renderer (re-run VU1 with interpolated matrices).
  Simulation stays exactly as on PS2. Unknown whether objects and matrices can be matched between frames.
  Test: offline, from two captured frames' VIF uploads / the GS trace recorder. Adds about one frame of latency.
- Architectural B: native 60 Hz simulation (parked 2026-12-01, `docs/plan.md`): changes game timing, needs every
  per-frame value audited.

## 3. Correction: the long single "frames" are probably not loading freezes
Measured in play logs: the 1.3 s, 2.1 s, 8 s and 96 s `[perf:slow]` frames all send pictures at 29.5-30 per second.
Inferred: movies or animations during which the frame counter does not advance (MPEG decoding shows in the profile of
one). The earlier statement that these are waits on real time worth fixing is withdrawn until someone watches one.

## Suggested order
1. Count why scheduler passes happen (one replay). 2. Check compiler settings (no run). 3. Deterministic replay mode.
4. Re-profile the current build (one replay). 5. Decide 1a/1b/1c from the numbers. 6. Interpolation feasibility
(offline), only if smoother motion is wanted.
