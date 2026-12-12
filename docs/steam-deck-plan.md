# Steam Deck support and testing plan (2026-12-12; plan only, nothing built or run)

Route: the Windows zip under Proton (as Crimson Skies); no native Linux build. v1.0.0 says "Steam Deck/Proton is
untested". **Measured** = from a run or log; **read** = from the code today; **inferred** = untested.

## 0. Where we stand
**Read (this repo, 2026-12-12):**
- Already there: Wine version in the log block (`app/sysinfo.cpp:76-78`); `X:\Users\<user>` and `X:/home/<user>` masked
  (`maskUserNames`, `sysinfo.cpp:178-196`); AVX2 check (`app/cpu_check.cpp`; the Deck's CPU has all of it); the launcher
  takes a gamepad (`app/launcher.cpp:630-641`).
- Graphics: PCSX2 GS on **D3D11** by default (`app/gs_pcsx2.cpp:727`, `settings.h:44`), `renderer = d3d12|vulkan`
  selectable; opened without a window (`kzgsOpen(nullptr, ...)`, `:795`), each frame read back and drawn in the
  **raylib (OpenGL) window**. No swap chain in `app/` or `external/kzgs/src`. Smooth 60 runs on D3D11 only
  (`main.cpp:719`). If the GS cannot open, the game falls back to the toolkit CPU renderer (`:797`), not to Vulkan.
- Shader compiler: kzgs links `d3dcompiler.lib` and calls `D3DCompile` (`external/kzgs/CMakeLists.txt:386`,
  `kz_smaa11.cpp:121`; PCSX2's DX11 device too). The zip's DLL allowlist has `dxcompiler` and `shaderc_shared` but
  **no `d3dcompiler_47.dll`** (`tools/package-release.py:59-62`), so under Proton Wine's own is used. That is the
  Crimson Skies black-screen mechanism (`tools/make_release.ps1:44-47` there bundles Microsoft's).
- Defaults are for a fast desktop: `internal_resolution = 6` (3840x2688), Smooth 60 on, far soldiers on, battle HUD
  `ai` (`settings.h:43,67`). No first-start hardware check exists.
- First-start build: clang/lld children inside a job object, "no build without it" (`first_start_build.cpp:436-442`);
  jobs = min(cores - 1, free RAM / 600 MB) (`:1515-1519`); about 68,000 small files.
- Updater and HUD-upscaler download run `System32\curl.exe` and `tar.exe` (`app/updater.cpp:35-40,168,248,254`,
  `app/ai_hud.cpp:182,186`). No Deck tag in the log block; `recomplauncher.json` has no `internal_resolution` or
  `renderer` row.

**Measured (earlier, this PC: Ryzen 7 5700X, RTX 4070 SUPER):**
- Handheld imitation 2026-12-02 (`docs/testing-notes.md:60-118`, `work/handheld.sh`): game on 4 cores + SMT, boost
  off: 60.0 VBlank/s, 29.3-29.4 game fps, 0 underruns, 26.1 new pictures/s (baseline 28.4); off course after ~150 s.
  The 60% processor-state limit did **not** apply. GPU clock cap (600/810 MHz) at 6x: 17.3 new pictures/s, 29.0 with
  the scaled readback (now default). The GS-thread sleep (`KZGS_FRAME_DELAY_MS`) was shown not to imitate a GPU.
- Game thread about 14.5 ms per 30 fps frame in a typical battle stretch, 22 ms in the slowest tenth; VU1 worker
  23% median, 40% max; IOP 3% median (`docs/performance-architecture.md` §1-2; before Smooth 60 and far soldiers).
- First-start build: 315-317 s on 16 threads; 1,484 s limited to 2 logical cores (`docs/release-checklist.md:61-62`).

**Inferred:** the Deck's limit is the **CPU** (one busy game thread; Zen 2 at 3.5 GHz is roughly 0.6-0.7x the 5700X
per thread), not the GPU. 22 ms / 0.65 = 34 ms: the heaviest tenth of battle frames would miss 33.3 ms, before
Smooth 60 and far soldiers add their cost. Expect "30 with dips in big battles"; Smooth 60 probably off on a Deck.

## 1. What we can verify without a Deck
**1a. Code audit (no launch; Haiku reads, Sonnet decides; half a day).** One table: site | assumption | Wine risk.
1. Shader compiler: every `D3DCompile` user and how a failure surfaces (message or black picture).
2. Wine without those tools: do `curl.exe`/`tar.exe` exist in a Proton prefix (inferred: no); what the player sees
   when they don't (updater, HUD upscaler with `battle_hud = ai` as default, HD textures, AI movies, Real-ESRGAN exe).
3. First-start build: job-object flags, `CreateProcessW` flags and environment, long paths (`Z:\home\deck\...`,
   SD card `Z:\run\media\...`), file locking; is `built.txt` tied to a path or PC (decides "build on Windows, copy").
4. Paths and log: every log line goes through `maskUserNames`; `/run/media/<user>/` and paths without a drive letter
   are not masked today; exe folder writable; no known-folder or registry writes.
5. Timing and threads: timer resolution, sleeps and waitable timers, affinity or priority calls (`win_platform.cpp`,
   fork `Kernel/Syscalls/Thread.cpp`); `ee_sampler.cpp` (SuspendThread) stays diagnostics-only.
6. Launcher: ISO picker (a Win32 file dialog is awkward in Game Mode; `--iso` avoids it), fullscreen/borderless at
   1280x800, whether `PS2X_PERF_LOG` lines reach `logs\` (they go to stderr).

**1b. Slowed-host imitation (CPU first; fixed now, before any run).** It reuses `work/handheld.sh` and a short
recording from a save just before a battle, compared up to VBlank 9000 (150 s).
- Arms: **A** control (16 threads, boost on, Deck preset); **B1** Deck-like CPU + release defaults; **B2** Deck-like
  CPU + Deck preset. Deck-like CPU = affinity `FF` (4 cores + SMT) and boost off (`PERFBOOSTMODE 0`), restored after.
  Deck preset = internal resolution 2x, Smooth 60 off, far soldiers off, FXAA. All arms: window 1280x800, upper right,
  `--gs pcsx2`, sound engine pcsx2, `PS2X_PERF_LOG=1`, settings by flags and environment only (check `kessen2.ini` is
  unchanged afterwards), the user's card copied aside and put back.
- Instrument checks before any reading (a failed check discards the run): the CPU clock in `load.csv` at or under base
  clock in B arms and above it in A; the overlay-load sequence equal to the recording's in every arm; exe time and
  commit recorded (`work/run-id.sh`). New: a game-thread **busy share** per 5 s window; if no existing `[perf:ee]`
  field gives it, add a counter in `app/perf_split.cpp` (a .cpp, no header change) and check it on arm A first.
- Bars per B arm: **pass** = guest VBlank/s median >= 59.9 and no window under 59.0, 0 audio underruns, game fps
  median >= 29.0, busy share 95th-percentile window <= 80%. **Marginal** = the first three hold, busy share 80-100%.
  **Fail** = any of the first three missed. The 80% bar is the allowance for our boost-off Zen 3 still being about
  1.2x a Deck per thread (inferred), so "pass" predicts 30 on a Deck and "marginal" predicts dips.
- Runs: proof of concept A, B1, B2 = 3 launches of 150 s (about 10 min). Only if B1 and B2 differ by more than 5% in
  busy share or game fps: B1 B2 B2 B1 = 4 more (about 12 min). Optional GPU arm: one run of the Deck preset under the
  12-02 GPU clock cap (admin), bar >= 28.5 new pictures/s median. **At most 8 launches, about 30 min, hands off the
  controller, each batch needs the user's yes.** Stop early if arm A is off course or a limit did not apply.

## 2. What only a Deck tester can answer, and the ask
Does it start at all (DXVK + Wine OpenGL window + Wine's or our shader compiler); does the build finish and how long;
real fps, VBlank/s and underruns in a big battle; sound through PipeWire; controls, suspend/resume, battery; which
Proton version; whether `renderer = vulkan` behaves differently. Issue-thread template (the user posts it):

> **Steam Deck test, Kessen II PC 1.0.x.** Thank you for trying this; any partial answer helps.
> 1. Deck model (LCD / OLED), SteamOS version, Proton version used (Properties > Compatibility).
> 2. Where the folder is (internal / SD card) and how you started it (Non-Steam game, Game or Desktop Mode).
> 3. First start: did "Building the game code" finish? Minutes it took. If not: `logs\build-game-code.log`.
> 4. Settings changed from default (internal resolution, Smooth 60, renderer, far soldiers).
> 5. In the first battle, with launch options `PS2X_PERF_LOG=1 %command%`: the FPS counter's range (F1), and three
>    `[perf]` and `[perf:ee]` lines from the log (guest_vps, game_fps, audio_underruns).
> 6. Sound: clean / crackle / skipping / none. Picture: one screenshot of a battle (Steam + R1).
> 7. Attach `logs\kessen2.log` (it starts with a system block and holds no user or device names).
> If the screen stays black or it closes: say which, try `renderer = vulkan` in `kessen2.ini`, and attach the log.

## 3. Code and doc changes, ranked
| # | Change | Files | Cost | Risk |
|---|---|---|---|---|
| 1 | Bundle Microsoft's `d3dcompiler_47.dll` (Windows SDK redist); log which module loaded; say so on failure | `tools/package-release.py`, `app/gs_pcsx2.cpp`, `THIRD_PARTY_NOTICES.md` | 1-2 h | low; unproven for PCSX2's shaders |
| 2 | Log block: Steam Deck tag (env `SteamDeck`), Proton tool name (folder name only, masked), GS renderer; perf lines into `logs\` behind a setting | `app/sysinfo.cpp`, `main.cpp`, `settings.cpp` | 1-2 h | low |
| 3 | Masking gaps: `/run/media/<user>/`, paths with no drive letter; selftest cases | `app/sysinfo.cpp`, `app/selftest.cpp` | 1 h | low |
| 4 | Missing `curl.exe`/`tar.exe`: plain message and exit code, no silent failure; decide WinHTTP later | `app/updater.cpp`, `app/ai_hud.cpp` | 1-2 h | low |
| 5 | First-start build: elapsed time and job count in the log; clear text if the job object fails; "build on a Windows PC, copy the folder" documented if audit item 3 allows | `app/first_start_build.cpp`, README | 1-3 h | low-medium |
| 6 | Manifest rows `internal_resolution` and `renderer`, same commit as any new setting | `recomplauncher.json` | 30 min | low |
| 7 (done 2026-12-12, user: ship in 1.0.x) | Deck preset at first start (no `kessen2.ini` and `SteamDeck` set), or Blitz's two-bar check (`blitz_spec_check.cpp`): 2x, Smooth 60 off | `app/settings.cpp`, `main.cpp`, manifest | 2-4 h | medium: only after tester numbers |
| 8 | GS open fails on D3D11: try Vulkan before the CPU renderer | `app/gs_pcsx2.cpp` | 2 h | medium: renderer, needs review |
| 9 | README "Steam Deck" section (Crimson Skies steps: extract, Non-Steam game, force Proton, 1280x800), release notes "Tested on", bug-form field | `README.md`, release notes, issue form | 1 h | none; no "supported" claim before a tester confirms |

Items 1-6 are cheap and safe without a Deck. Items 7-8 wait for section 1b or a tester. Review: Fable stands in for
Codex until Dec 23; item 8 needs it, items 1-6 only if the diff passes about 150 lines.

## 4. Risks, unknowns, weak evidence
- **Nothing here has run under Wine.** Section 1 can only remove known hazards; "starts on a Deck" needs a tester.
- The CPU imitation is optimistic: boost-off Zen 3 is still faster than Zen 2, with more cache and memory bandwidth,
  no 15 W power limit shared with the GPU, no Proton overhead. A pass is "worth a tester's time", not "holds 30".
- The 12-02 runs: 8 logical CPUs alone are no limit here (`docs/plan.md:606-608`), the 60% state did not apply, and
  the GS-thread sleep misled us once. A run whose limit did not apply looks like a pass: hence the clock check.
- Replays drift in real-time battles, and Smooth 60 or far soldiers may shift timing: compare only on-course runs
  of the same path, up to VBlank 9000.
- Both arms holding 30 shows cost, not headroom; the busy-share counter is new and unproven until arm A checks it.
- The shader-compiler lead comes from another renderer (Crimson Skies, D3D12). PCSX2's D3D11 shaders may be fine or
  may fail differently; DXVK's handling of a per-frame staging readback is unmeasured.
- Build time on a Deck is a guess (inferred 10-25 min); clang under Wine, the job object and 68,000 files on an SD
  card are untested. `curl.exe`/`tar.exe` absence under Proton is inferred, not checked.
- RecompLauncher on Linux with a Windows-only game: not checked against its guide.

## 5. Implementation checklist
1. Code audit 1a; write the table into this file. No launch.
2. Items 1-6 from section 3, one commit each with a symptoms row where a fault is fixed; `--selftest` cases for item 3.
3. Build at low priority; check exe time and version. **[user approval: download]** if the Windows SDK redist DLL is
   not already on this PC.
4. Package; content check over the zip; VirusTotal on the new exe; clean-folder first start. **[user approval: launch]**
5. Busy-share counter (if needed), then extend `work/handheld.sh` with arms A, B1, B2 and the instrument checks; write
   the bars from 1b into `docs/plan.md` unchanged before the first run.
6. Proof of concept: 3 runs of 150 s. **[user approval: launches, power-plan change; hands off]**
7. Only if step 6 shows a difference: 4 ABBA runs. **[user approval]** Optional GPU-cap run. **[user approval, admin]**
8. Record results in `docs/testing-notes.md` (pass / marginal / fail per arm, discarded runs named).
9. Draft the tester ask (section 2) in `work\`; **the user posts it** and decides whether to release 1.0.x first.
10. With tester numbers: decide items 7 and 8 (scope and defaults change: **the user's decision**), implement, review,
    repeat steps 3-4.
11. README section, release notes "Tested on" with the tester credited, manifest re-check, KB and SOP notes
    (`kb\consoles\ps2.md` house rules) for what proved itself.

## 6. Fixed before the first run (2026-12-12)
- Scripts: `work/deck-sim.sh` (arms A, B1, B2; session `work/sessions/dev-20261202-1621`, 150 s, 1280x800, aspect 1.6,
  settings by flags only, the ini's hash checked after) and `work/deck-analyze.py` (instrument checks, then the bars).
- Busy share needs no new counter: it is 100 - `idle` of the existing `[perf:late]` line.
- Window for medians: `[perf:ee]` lines with VBlank 1500 to 9000 (the first 1500 are loading). Bars exactly as in 1b;
  an arm that fails the clock check, leaves the recorded overlay-load sequence, or has under 10 windows is discarded.
- Replay input was recorded with other graphics switches (lossless mode on); input only, so the arms differ from it freely.

**Correction 2026-12-12 (after the first batch):** flags and settings are ignored in replay runs (`main.cpp:624-625`), so
section 6's "settings by flags only" is wrong: `work/deck-sim.sh` exports the player's settings as environment variables.
The busy-share bar of 1b is replaced by ms per game frame (busy x 10 / game_fps): pass = vps, underruns and mean fps bars
as before and ms/frame p95 <= 26.7; marginal <= 33.3; fail above. The first batch is void (see `docs/testing-notes.md`).
