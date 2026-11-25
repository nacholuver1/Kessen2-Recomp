# Renderer options, Koei engine in emulators, SPU2 beep, difficulty of PS2 recomps (2026-11-25)

Method: read-only `gh api` / `gh search`, web fetch, local reads (KillzoneRecomp sparse clone, GameIndex.yaml). About 45 calls. Nothing cloned, run or posted.
Not repeated: the two earlier surveys. Licences read from LICENSE files unless marked.

## 1. Renderer options

| option | who uses it | licence | how it attaches | reported result | known breakage | effort for us |
|---|---|---|---|---|---|---|
| **PCSX2 hardware GS as a library, via GIF-level API** (kzgs / "gsbridge" family) | [KillzoneRecomp](https://github.com/drakolordx7/KillzoneRecomp) `ext/kzgs` (archived; continued in [KillzoneRecomp-Extended](https://github.com/Tzeentchnet/KillzoneRecomp-Extended)); [battlestadium-don](https://github.com/dvilelaf/battlestadium-don) `src/gsbridge` (libdon_gs, 3 PCSX2 patches, Vulkan, Linux+Windows); [urban-reign-recomp](https://github.com/thiagordsfx/urban-reign-recomp) (`thirdparty/pcsx2-gs`, D3D11/Vulkan, feasibility study `docs/GS_PCSX2.md` dated 2026-10-11, earliest of the three); [rogue-galaxy-recomp](https://github.com/victor-takai/rogue-galaxy-recomp) README says "PCSX2's" texture packs (backend is the DQ8 SDL GPU one, see below); [hctp-recomp](https://github.com/BigDaddyJRich/hctp-recomp) uses its own native D3D11 renderer (not PCSX2, README) | Killzone: MIT, but `ext/kzgs` stays GPL-3.0 (LICENSE "Scope"); BSD GPL-3.0; Urban Reign GPL-3.0; PCSX2 GPL-3.0+. All fit our GPL-3.0 | Replace `GS::processGIFPacket` + CPU backend with a GS-thread ring calling `GSgifTransfer1/2/3`; privileged regs laid out as PCSX2 `GSPrivRegSet`; vblank calls `GSvsync`; PCSX2 host/VM/MTGS modules stubbed (`shim/`); window HWND handed over (`docs/gs_integration.md`, patches 0002, 0012, 0025). Keeps the toolkit's DMAC, VIF1, VU1, GifArbiter | KZ: GS thread 3.2 ms/vblank at 120 Hz, 46.7% busy at ~75 fps while EE thread 65% busy, so the GS is no longer the limiter (`findings.md` 'What limits fps now'). BSD: dumps replay identically to PCSX2's own runner on both renderers, SSIM 1.0000 (STATUS T-107); v1.0 60 fps playable, created 2026-11-02, v1.1 2026-11-16. Urban Reign: 60 fps with 8 fighters, v1.4.1 | KZ: PCSX2 D3D11 on NVIDIA with VS sprite expansion gave 3-7 wrong frames per run; fixed by `vertexShaderExpand=false` for D3D11 (findings.md ~l.891-911). BSD: first screens wrong until VU1 engine matched (journal 008); the FP rounding mode must be reset around GS library calls (T-206). KZ known gap: no local-to-host VRAM reads. BSD T-120: no game code reads pixels back (checked for its game; ours unchecked) | **Medium.** Three independent projects did it, the glue is documented, and kzgs is already a library with `kzgsOpen/GifTransfer/Vsync/Readback`. Cost: MSVC x64 only build (~160 TUs, 170 MB deps), replacing raylib present with an HWND/SDL window, reading the PS2Recomp GS hook layer, checking readback use in Kessen II (movies, effects) |
| **paraLLEl-GS (Vulkan compute)** | [Devil Kings port fork](https://github.com/DavvidMac/PS2Recomp-DevilKings) optional via `-DPS2X_PGS_DIR`, up to 4x. No other recomp found | [Arntzen-Software/parallel-gs](https://github.com/Arntzen-Software/parallel-gs): LGPL-3.0 (`COPYING.LGPLv3`) | Standalone from scratch, does not use GSdx. Feed it GS traffic; needs Vulkan descriptorIndexing, 8/16-bit storage, subgroup size control. Its own PCSX2 integration is "early days, very experimental / hacky" (README) | Aims at SW-renderer accuracy plus upscaling, not bit-exact hardware. Devil Kings fork claims 60 fps in battle, but credits translated VU1 + threads for that, and calls the Vulkan path optional | AA1 "questionable"; no local-to-host details checked | **Medium-large.** Only one adopter, I did not read its glue. Licence fine. Worth a look only if kzgs fails |
| **CoreGS (moesuito/coregs), Vulkan, clean-room** | extracted from a GT4 recomp; 0 stars, created 2026-11-06 | **Apache-2.0** (LICENSE file; GitHub description says "MIT": mismatch) | `gif_transfer(path,..)`, `write_privileged`, `read_transfer_fifo` (local-to-host supported), `attach_window(HWND)`; docs/INTEGRATION.md | "Proven on Gran Turismo 4. Other games need testing and per-game optimisation" (README) | Brand new, no independent adopter, no battle-scale evidence | **Medium, risky.** Cleaner API and has readbacks, but unproven |
| **Own SDL3 GPU GS backend** | [DQ8-Recompiled](https://github.com/Sinan-Karakaya/DQ8-Recompiled) (`src/gfx`, GPL-3.0; "playable performance still in progress"); Rogue Galaxy uses the same backend (`thirdparty/dq8-gfx`), plays whole game at 50-60 fps with the heaviest scene limited by VU1; its docs/GS-PERFORMANCE.md measures GPU power per draw category | GPL-3.0 | Pixel-exact GS emulation in fragment shaders with a 4 MB VRAM buffer | Works, but Urban Reign's study says this model costs ~13 ms at 2x for 8 fighters and cannot do HD textures | Tied to their code structure | Large (write or adapt) |
| **Toolkit CPU rasteriser, made faster** | [pc-dynastywarriors2](https://github.com/vs-sr-dev/pc-dynastywarriors2) (MIT, own "ps2kit" runtime, Koei DW2): threaded "fast rasteriser" with 2-8 drawing threads, a heavy battle field 50.7 to about 18 ms, light 12.7 to 5 ms (`docs/16-speed.md`, `17-latency.md`) | MIT | Idea only, different runtime | Battle field still ~18 ms | No GPU | Medium; stays on CPU, gives at most ~3x |
| **Native renderer, no GS emulation** | hctp-recomp (D3D11), rogue-galaxy (opt-in `RG_NATIVE_PIPELINE`, plan only) | GPL-3.0 | Re-implement the game's drawing | Not shown | Per-game | Large |

ran-j/PS2Recomp upstream: no open PR or issue for a GPU renderer (searched "renderer", "GPU", "vulkan", "pcsx2"; only closed #10 'Graphics (GS) implementation'). Open GS CPU backend items are correctness only: #362/#364 fill rule, #365/#366 sub-pixel sprites, #340 mip LOD, #424, #425. No issue on small-triangle speed or batching. PR #332 and #175 touch pacing and mpeg, not the Submit wait.

**Most independent adopters:** PCSX2's GS as a library (Killzone, battlestadium-don, urban-reign; three separate repos, urban-reign earliest). **Smallest integration:** kzgs, because it already exists as a library with the stub layer done, and BSD/Urban Reign show the same hooks work on the PS2Recomp base.

### Recommendation
1. Try kzgs first, headless-replay a Kessen II GS trace through `kzgs_test`-style replay before wiring the runtime (BSD and KZ both built replay tools and found most bugs there).
2. Before wiring, run a "does the game read GS memory back" check on Kessen II (movies, battle effects): kzgs has no local-to-host reads; CoreGS does.
3. Keep our microVU VU1 path unchanged. KZ and BSD both keep VIF1/VU1/GifArbiter in the toolkit and swap only the GS.
4. Use D3D11 with `vertexShaderExpand=false` and reset the FP rounding mode around library calls (both are lessons from these projects).
5. Keep raylib only for non-GS UI, or move the window to SDL3/HWND. Fallback order if kzgs breaks: CoreGS, then paraLLEl-GS.

## 2. Kessen II / Koei engine in emulators

| problem | game | source | fix or setting | relevant to a recomp? |
|---|---|---|---|---|
| COP2 (VU0 macro) timing: a MAC flag check right after a `vsub` gets the wrong flag | Kessen II, all regions (US patch key 53A803AF at EE 0016EFB0..0016EFBC) | GameIndex.yaml (local, `SLUS-20275`); [PCSX2 #4439 Meta COP2 timing](https://github.com/PCSX2/pcsx2/issues/4439) lists "Kessen 2" | EE patch swaps instruction order (words 48438800, 4BE521AC, 30848000, 4BE72B3C) | **Yes.** Our VU0 macro code must give exact MAC flags at that site; check it in the recompiled function at 0x16EFB0 |
| Compat status | Kessen II US | GameIndex `compat: 5` (perfect); no `gsHWFixes`, `clampModes`, `gameFixes` entries for any region | none needed beyond the patch | Yes: **PCSX2's hardware renderer plays Kessen II with no game-specific GS fix** (as of the local GameIndex) |
| Kessen (1) | SLUS-20098 | GameIndex `compat: 5`, no fixes | none | Same engine family suggests low GS risk |
| "Quite playable on a powerful CPU, minor graphical errors in magic attacks" | Kessen II | [PCSX2 wiki Kessen II](https://wiki.pcsx2.net/Kessen_II) via search snippet (page returned 403 to me) | none stated | Possible effect-drawing issue; not verified, old comment |
| FMV animation flicker on upscaling, fixed by "large framebuffer" | Dynasty Warriors 3 | [PCSX2 #3805](https://github.com/PCSX2/pcsx2/issues/3805) comment | Enable large framebuffer | Only if we upscale movies |
| Garbage on post-character-select screen with **software** renderer, fine on hardware | DW2 / Shin Sangoku Musou | [PCSX2 #4673](https://github.com/PCSX2/pcsx2/issues/4673) (open) | none; use hardware | Interesting: the hardware renderer is the safer one for this engine |
| Seams or lines on ground, vertical lines, any renderer or setting | DW4, DW5 | [#5218](https://github.com/PCSX2/pcsx2/issues/5218), [#12908](https://github.com/PCSX2/pcsx2/issues/12908) (open) | none | Later Koei engine; not Kessen II. Low relevance |
| No GameIndex fixes at all | DW2, DW3, DW3XL, Dynasty Tactics, Kessen III (US entries have only compat 5 or nothing) | local GameIndex | none | No known engine-level GS, VU or clamp problem |

Reports that a scene needs the software renderer: none found for Kessen/Kessen II. Dynasty Warriors 3 appears in the "needs SW for FMV" meta (#3805) only as a flicker note. Forum threads at forums.pcsx2.net for Kessen II: not found by search.

## 3. The loud beep

Direct emulator reports describing a beep with a stated cause and fix: **not found** (searches in PCSX2, Play!, DobieStation issues returned nothing relevant; forums blocked 403 for fetch). Ranked guesses, mine, from the weak leads below:

1. **A voice that should have been keyed off or released keeps playing a looping tone** (premature or missing key-off, wrong ADSR release, or ENDX/loop-flag handling playing a loop block repeatedly). Lead: a PCSX2 forum thread with "Voice Off by EndPoint" vs "Voice Off by ADSR" and an SPU2-X "parked voice" optimisation disabled by a commit to fix a Silent Hill: Shattered Memories sound problem (web-search snippet only; [SPU2 X v2 thread](https://forums.pcsx2.net/Thread-SPU2-X-v2?page=56), not opened). Cheapest check: at the beep, dump voice state (KON/KOFF/ENDX, ADSR phase and level, loop address, pitch) from `PS2X_AUDIO_CAPTURE`.
2. **Pitch or sample address wrong** (stale pitch, LSAX/NAX not reloaded after key-on): a pure tone from a one-block loop. DW2's SPU2 notes say the loop address comes from the block flags unless the IOP wrote LSAX after key-on ([docs/18-sound.md](https://github.com/vs-sr-dev/pc-dynastywarriors2/blob/HEAD/docs/18-sound.md)). Check: log the sample address and loop flags of the loud voice.
3. **Missing SPU2 features** (noise, PMON, AutoDMA input, reverb): ran-j PR #308 lists noise, reverb and AutoDMA input as not emulated, and DW2's SPU2 models noise and PMON. A voice with the noise bit set would be silent or tonal instead of noise. Check: is the NON or PMON register nonzero at the beep.
4. **Uninitialised sample RAM / a block played before its upload finishes** (one DMA race). Check: compare the voice's first block with what the IOP sent.

Not found: any DobieStation, Play! or hps2x64 thread; any PCSX2 GitHub issue.

## 4. Difficulty of PS2 static recomps

| project | state (from README/STATUS/releases) | duration (repo created to last push or release) | engine parts replaced or written |
|---|---|---|---|
| [Killzone](https://github.com/drakolordx7/KillzoneRecomp) | Released v0.1.7-alpha, archived; 190 stars | 2026-09-30 to 2026-11-16 (~7 wk) | microVU VU1/VU0, PCSX2 GS (kzgs), SPU2 host audio, MPEG HLE, IOP thread, frame pipeline, 28 runtime patches |
| [Battle Stadium D.O.N](https://github.com/dvilelaf/battlestadium-don) | v1.1, playable Linux and Windows, 60 fps | 2026-11-02 to 2026-11-16 (~2 wk, heavy AI orchestration) | microVU bridge, PCSX2 GS bridge, IOP fixes, FP mode |
| [Urban Reign](https://github.com/thiagordsfx/urban-reign-recomp) | v1.4.1 beta, 8 releases | 2026-10-12 to 2026-10-29 (release) | PCSX2 GS, 60 fps, threading |
| [Dragon Quest VIII](https://github.com/Sinan-Karakaya/DQ8-Recompiled) | Reaches field gameplay; "sustained playable performance in progress"; 16 releases | since 2026-09-23 (>2 months, ongoing) | own SDL3 GPU GS, game's own IOP drivers |
| [Rogue Galaxy](https://github.com/victor-takai/rogue-galaxy-recomp) | v0.3.0, whole game plays, 50-60 fps | 2026-10-27 to 2026-11-13 (~2.5 wk) | DQ8's SDL GPU GS, VU1 ahead-of-time compiled, installer |
| [WWE HCTP](https://github.com/BigDaddyJRich/hctp-recomp) | v0.3.7 work in progress, 60 fps 1-on-1 | 2026-10-13 to 2026-11-21 | native D3D11 renderer |
| [Drakan 2](https://github.com/ChristopherVR/Drakan2PC) | v0.1.42, 30 releases, also in browser | 2026-10-28 on | not read |
| [Dynasty Warriors 2](https://github.com/vs-sr-dev/pc-dynastywarriors2) | own runtime, battles run; no release; last push 2026-10-23 | 2026-10-19 to 10-23 push (fast, then stopped) | VU1 translated to C++, threaded rasteriser, IOP sound stack (LIBSD etc.) |
| [Devil Kings fork](https://github.com/DavvidMac/PS2Recomp-DevilKings) | full game to playable, 60 fps in battle (README); no release, last push 2026-10-18 | 2026-10-17/18 as a fork export | VU1 translation, VU1 and VIF1 threads, optional paraLLEl-GS |
| [kof-xi-recomp](https://github.com/Tel-BR/kof-xi-recomp) | early, no release | 2026-11-11 on | IOP fixes |
| Shadow the Hedgehog, Haunting Ground, LEGO and Shrek 2 web ports, Ape Escape 2 | early or code only (README/descriptions) | n/a | n/a |

Count with a public release among those I found: Killzone, Battle Stadium, Urban Reign, DQ8, Rogue Galaxy, HCTP, Drakan 2 = **7** repos with releases that run the game (several flagged beta or work in progress). recomp.fyi listed only 1 PS2 row in the excerpt fetched (Ape Escape 2, in progress); recompendium returned no list. These counts are from a GitHub search of ~13 hits, so they are a lower bound.

### General to PS2 recomps (appear in nearly every project)
- The toolkit's VU1 interpreter is too slow; microVU or offline translation is needed (Killzone, BSD, Fixer, DW2, Devil Kings, Rogue Galaxy).
- The CPU GS rasteriser is too slow or inaccurate for 3D; most go to a PCSX2 or own GPU renderer (Killzone, BSD, Urban Reign, DQ8, Rogue Galaxy, HCTP, Devil Kings).
- IOP and SPU2 emulation plus IOP scheduling fixes; DMA chain tag cap; interrupt delivery inside DI/EI; async stack placement (earlier survey).
- Exact floating-point semantics and COP2 flags; FP rounding mode around GS calls.
- Movie decoding (MPEG HLE or FFmpeg).

### Specific to games like ours
- Code overlays sharing addresses (LINKDATA.BNS, 113 overlay sets): I found no other project that reports this; Drakan 2 and VP2 hit related "entered by save-load" and missing-target problems.
- Very long display lists (~25,000 DMA tags per battle field, DW2 docs) and thousands of small triangles per frame.
- Large battle scenes stress GS fill and triangle count, which the CPU rasteriser cannot handle; DW2 and Devil Kings (also battle games) both needed threaded or GPU rendering and VU1 translation.
- A strategy game with real-time battles is less common than action or sports games among these projects.

### Plain answer
Not unique: almost every PS2 recomp has had to replace the VU1 interpreter, the GS renderer and the IOP/SPU2 layer, and the successful ones did it by reusing PCSX2 code. Kessen II is harder than average because of its overlays and huge battle display lists, but the projects that reuse PCSX2's GS and microVU got to playable in two to seven weeks. Your next step (kzgs) is the same route Killzone, Battle Stadium and Urban Reign took.

## 5. Not verified
- Whether kzgs builds cleanly with our MSVC and PCSX2 pins, and its speed on Kessen II (only Killzone's numbers read).
- The glue code of BSD gsbridge, Urban Reign's wrapper and Devil Kings' paraLLEl-GS integration: I read READMEs, STATUS and docs, not the source.
- That Kessen II never reads GS memory back (BSD checked this for its own game only).
- PCSX2 wiki Kessen II page (403); seen only through a search snippet.
- Whether Devil Kings' 60 fps in battle uses paraLLEl-GS or the CPU rasteriser (README says the Vulkan path is optional).
- Release dates and durations are repo creation vs last push or release; actual work may predate GitHub.
- Drakan 2 and several smaller projects' engine parts.

## 6. Looked for, not found
- Any PCSX2 GitHub issue or forum thread on Kessen II rendering, speed or sound (only #4439 COP2 meta and GameIndex entries).
- Any beep/buzz thread on SPU2 noise, PMON or ENDX in PCSX2 issues, Play! or DobieStation (forums returned 403).
- Any other recomp using paraLLEl-GS besides the Devil Kings fork.
- An open PR or issue in ran-j/PS2Recomp for a GPU renderer or GS speed.
- A working recompendium or recomp.fyi PS2 list with state counts.
- Any other PS2 recomp mentioning code overlays like LINKDATA.BNS.
