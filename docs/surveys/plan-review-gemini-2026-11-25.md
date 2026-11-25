**Verdict: Valid with changes.** The core strategy is sound, but the ordering is backwards: running cheap profiling and cleaning build flags must happen before diagnosing render bugs, as debug/logging overhead distorts diagnostics and wastes iteration time.

### A. Ordering & Parallelism
- **Reorder: Run Step 2 first, then Step 3, then Step 1.**
- Disabling aggressive logging and enabling `PS2X_GS_STATS` immediately provides draw call, vertex, and primitive counts. Knowing whether 3D unit draw calls are even being dispatched to the GS fundamentally changes how you investigate Problem 1.
- Validating the PCSX2 save file (Step 3) takes minutes; if it works, it slashes the 25-second iteration cycle to zero.
- Run Step 4 only as an ultimate fallback if guest execution diverges.

### B. Problem 1: Root Causes & Cheapest Checks
1. **VU1 Path 1 (VIF1 MSCAL / XGKICK) Unimplemented or Broken:**
   - *Rationale:* In 2001 Koei engines, static terrain and shadows commonly go via Path 2/3 (GIF DMA), whereas animated/skinned unit meshes almost certainly use VU1 microcode [Guess]. If VU1/XGKICK is unhandled or desynced, units vanish completely.
   - *Cheapest Check:* Inspect `PS2X_GS_STATS` or log GIF transfer paths to see if Path 1 packets or `XGKICK` instructions are ever dispatched.
2. **Texture Formats, CLUT Swizzling, or Missing Alpha:**
   - *Rationale:* The grey dialog box strongly indicates a failed texture/CLUT fetch (e.g., PSMT4/PSMT8 font/portrait textures unswizzled incorrectly, invalid CSM2 CLUT offset, or improper alpha expansion).
   - *Cheapest Check:* Log GS register state (`TEX0`, `TEX1`, `CLAMP`) during the dialog draw; inspect if the source texture address holds raw CLUT data or unpopulated VRAM.
3. **COP2 / VU0 Macro MAC-Flag Timing (Culling/Clipping):**
   - *Rationale:* The known PCSX2 patch specifically targets VU0 MAC flag timing for this game. If clipping status flags update out-of-sync with branch tests, entire unit bounding boxes will be culled before reaching the GS.
   - *Cheapest Check:* Set a guest probe on the engine's model-culling branch or temporarily force the culling test to always pass.
4. **Alpha Test / Z-Test / Scissor Discard:**
   - *Rationale:* Geometry is rasterised but fully discarded by depth/alpha testing (`TEST_1`/`TEST_2`) or scissor boundaries.
   - *Cheapest Check:* Temporarily force depth test (`ZTST`) and alpha test (`ATST`) to "ALWAYS PASS" inside the GS rasteriser.

### C. Problem 2: Bottleneck Analysis & Quick Wins
- **Where CPU GS time goes:** Inner rasteriser loops (barycentric interpolation, unaligned memory accesses in pixel buffers, per-pixel CLUT palette lookups, and branchy alpha/Z testing).
- **Distinguishing Bottlenecks:**
  - *Logging/IOP:* Rebuilding without logs immediately quantifies this delta.
  - *GS Rasteriser vs EE/VU:* Attach an external host sampling profiler (e.g., Superluminal, Tracy, or Visual Studio Profiler). If threads spend time in GS raster functions, it is GS-bound. If the main thread spins on GS FIFO sync/wait-vblank, the recompiler/guest logic is bottlenecked.
  - *Primitive overhead:* Check `PS2X_GS_STATS` for abnormal primitive counts (e.g., degenerate micro-triangles).
- **Quick Wins (CPU GS):**
  - Pin `PS2X_GS_THREADS` strictly to physical cores (avoid hyperthread contention).
  - Cache decoded CLUT palettes per draw rather than doing per-pixel table lookups.
  - Vectorise span/tile clearing and standard depth/color writes using AVX2.

### D. Borrowing from PCSX2
- **Realistic & Self-Contained:**
  - CLUT decoding and VRAM unswizzling algorithms (PSMT8/PSMT4/CSM1/CSM2 bit manipulation math).
  - COP2 MAC flag pipeline delay logic and status flag evaluation rules.
  - GS register bitfield extraction and standard color/alpha blend equations.
- **Not Self-Contained (Do Not Port):**
  - PCSX2's GSsw rasteriser cores (deeply reliant on custom x86 JIT dynamic code emitters, macro templates, and internal thread rings).
  - VU interpreters/recompilers (tightly tied to PCSX2's memory map and VM state machine).

### E. Gaps, Removals, and the Single Change
- **Missing from Plan:**
  - A tool or hook to dump GS packets/GIF state (equivalent to a PCSX2 `.gs` dump) for offline frame analysis.
  - Standard host sampling profiling before any code inspection.
- **Step to Drop:** Drop Step 4 for now; missing functions have not manifested in the battle scene, making it a speculative distraction.
- **Single Change:** **Make Step 2 the immediate first step.** Stripping aggressive logs, setting thread switches, and inspecting `PS2X_GS_STATS` will determine if units fail at the EE/VU1 geometry level or the GS pixel level, while drastically accelerating your iteration cycle.
