Verdict: **Valid with changes**—the plan is pointed in the right direction, but I’d run cheap speed measurements alongside the first graphics diagnosis and defer the PCSX2 save experiment until it has a clear compatibility path.

## A. Order

Start the picture work and cheap speed checks in parallel. Both have low cost, and neither needs the other’s result. Keep the first graphics pass diagnostic: compare the same battle scene in PCSX2 software and hardware modes, then inspect the recompiler’s draw submissions and GS state before changing renderer code.

The PCSX2 memory-card save is useful only if the runtime can load that card format and the save can be made at a stable battle point. Check those prerequisites before spending time on it; a save made in battle may also depend on setup or state not captured by the save. The address-table diff is a reasonable fallback for a later, specific missing-function problem, not a current priority.

## B. Likely graphics causes

The symptoms do not identify a single cause. Terrain and shadow-like draws working shows that some 3D or compositing path works; it does not establish that unit geometry or the dialog use the same path, textures, or GS state. This ranking is a **guess** based only on the summary.

| Rank | Candidate | Cheapest separating check |
|---|---|---|
| 1 | **Unit geometry path failure:** VU1 microprogram execution, VIF1 unpack/MSCAL, or XGKICK/output handling. This fits missing models while terrain still draws if those draws use a different path. | Capture one expected unit draw through VIF1/MSCAL and XGKICK. Check that vertices/primitives reach the GS and compare counts with PCSX2. First establish whether the game actually uses VU1 microprograms for units. |
| 2 | **Texture/CLUT handling** for the dialog or unit textures: PSMT4/8, CLUT loading and CSM2/swizzling, or TBW/address interpretation. This fits a grey panel if geometry is present but texture lookup fails. | Check whether the panel’s textured primitives are submitted and whether its texture and CLUT memory are populated. Compare decoded texels and resulting GS texture state with PCSX2. |
| 3 | **GS state causing rejection or invisibility:** alpha test/blending, Z test or Z format, scissor, XY offset, or fog. Different per-draw state could affect models and dialog while leaving terrain and other 2D draws intact. | Log the effective state and screen-space bounds for one missing draw. Temporarily bypass one suspect test at a time in a diagnostic run and see whether pixels appear. |
| 4 | **COP2 MAC-flag timing** causing bad clipping or culling. The game-specific PCSX2 patch makes this a credible suspect, but the summary does not show that it affects these draws. | Compare the relevant VU0 macro outputs/flags and the resulting unit bounds against PCSX2 with the game database patch active. A correctly submitted draw with bad or empty bounds points this way. |
| 5 | **TEXA/alpha expansion** producing transparent or incorrect texels. | Compare sampled texel alpha and post-TEXA alpha for one missing draw against PCSX2. If alpha is valid and the draw still disappears, look at alpha test/blending or geometry/state instead. |
| 6 | **Path 1/2/3 handling mismatch** or ordering/synchronisation between paths. | Trace the missing draw’s path and completion/order. Compare its submission and resulting framebuffer region with PCSX2. |

A flat grey dialog panel is especially useful: first determine whether it is a solid-color primitive or textured geometry with missing/transparent output. That quickly separates texture decode from geometry and GS-state causes. Do not assume the shadows are unit shadows until their draw source is identified.

The software and hardware PCSX2 comparison is useful for establishing the game’s expected picture, but a discrepancy between them does not by itself identify the failing feature in this renderer. A per-draw trace and state comparison will.

## C. Speed

A CPU GS usually spends time in per-pixel work: rasterizing triangles, texture sampling, CLUT lookup, blending, depth/stencil-like tests, and framebuffer reads/writes. A 3D scene can be much slower than 2D because it may have many more triangles and covered pixels, texture accesses, overdraw, and state changes. **Guess:** with a recently rewritten multithreaded renderer, queueing, locking, or waiting for GS work could also dominate; the facts given do not establish the bottleneck.

Measure a repeatable battle interval with wall-clock time and guest progress, and collect the available renderer stats/perf log. Compare:

- GS worker utilization, queued work, time spent rasterizing, and time the EE waits for GS completion.
- EE and VU thread time, especially time in recompiled functions versus GS calls.
- Time and volume spent in logging, RPC tracing, debug UI, and synchronization.
- A build with diagnostics disabled against the current build, keeping the scene and input identical.

The proposed logging/UI reduction and thread-switch experiments are good first checks. Make one change at a time and record VBlank rate and battle-loop passes; switch names alone do not indicate which settings will help. Quick wins include disabling verbose logs/traces and debug UI, removing unnecessary synchronization or flushes if measurements show they dominate, and checking worker/thread configuration and oversubscription. Avoid tuning based only on total frame rate: the guest clock follows host time, so distinguish GS time, guest CPU time, and waits.

## D. Borrowing from PCSX2

Small, well-bounded algorithms can be realistic to port, subject to license and compatibility review. Texture format decoding and CLUT handling are good candidates if their inputs and outputs are clear. Specific COP2/VU flag rules may also be portable, but timing and instruction interactions need careful validation. A VU interpreter is a larger, more coupled subsystem; copying it may be less useful than implementing or correcting the specific missing instruction or behavior identified by a trace.

The full GS path is tightly connected to PCSX2’s memory model, state tracking, threading, cache, and framework. “Copy a small piece” should mean a small algorithm with explicit dependencies, not a source-file-sized transplant. GPL compatibility is likely favorable for a GPL-3.0 project, but check notices, source obligations, and the exact code’s license before copying.

## E. Changes

Keep steps 1 and 2 in parallel. In step 1, establish whether missing draws reach the GS before investigating texture and pixel state; this avoids debugging rasterization when geometry was never emitted. Add a cheap per-draw diagnostic summary—path, primitive count, bounds, texture/CLUT state, and test/blend state—if existing probes do not expose that information.

Keep step 3 conditional on confirming card compatibility and a reproducible save point. Keep step 4 conditional, as written; first use the existing probes and function tables to find a concrete gap.

**Single change:** make the first graphics milestone “trace one missing unit and the dialog from submission to framebuffer,” using PCSX2 as a reference. That gives the later fixes a specific failure to target instead of starting with a broad renderer search.