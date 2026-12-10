# Kessen II PC (PS2 static recompilation)

This is a native PC port of Kessen II (Koei, PS2, 2001). It is built by statically recompiling the
game's executable with PS2Recomp. The game files come from the player's own disc.

## Hard rules
- **Content boundary.** Never commit game data:
  - no ISO, ELF, IRX or LINKDATA files;
  - no assets, and no extracted text or images;
  - no disassembly dumps, and no generated (recompiled) code.

  `game/`, `generated/` and `work/` are gitignored.
  - `tools/content-check.sh` runs as the pre-commit hook (install with `sh tools/install-hooks.sh`)
    and in CI. Run it over every release folder too: `sh tools/content-check.sh <folder>`. Never
    bypass it with `--no-verify`.
  - It is a safety net, not proof. It fails closed on paths it can't read. It catches:
    - known game file types and names;
    - ELF and ISO content;
    - files over 5 MB;
    - PS2Recomp's generated-code shapes.

    It can miss an unknown asset format under 5 MB. When we learn a new game format, add it.
- **Never hand-edit generated code.** Fixes go in:
  - the analysis or recompiler config (TOML), keyed by function address or name;
  - the runtime and override layer;
  - our PS2Recomp fork, as separate commits.

  Every fixup script checks its own end state on the parsed result, not just the text
  (`make_recomp_config.py` parses its TOML with tomllib).
- **Runtime headers are an ABI.** `ps2xRuntime/include` (above all `ps2_runtime.h`) is compiled into
  all 1,120 game-code batches. Diagnostics go in a .cpp with the accessor declared where it is used. A
  header change means a clean full rebuild (about 30 min at 4 jobs); never stop it halfway or reset
  timestamps (2026-11-29: that produced builds that fed the game zeroed pad data).
- **Licenses.** PS2Recomp is GPL-3.0, so this project is GPL-3.0.
  - creativeprofit22/kessen2 is an independent project on the same game. Its public notes may be read
    for leads; anything we use is credited in THIRD_PARTY_NOTICES. Write our own code, and send that
    project no PRs or issues.
  - The free AI tools (Codex, Gemini, Groq, OpenRouter) may get game images (screenshots, rendered frames, comparison
    sheets; user, 2026-12-05) but never game data files, extracted assets, disassembly or generated code.
- **Commits** that Claude contributed to carry a `Co-Authored-By: Claude` line.

## Layout
- `docs/interpolation-progress.md`: **source of truth** for interpolated 60 fps pictures; read it first, update it after
  every step.
- `docs/research.md`: what we know about the game, its serials, PCSX2 notes and other projects.
- `docs/agents/symptoms.md`: symptom → cause → first cheap check. Add a row for every bug solved.
- `external/PS2Recomp`: our fork (nacholuver1/PS2Recomp), with the `upstream` remote pointing at
  ran-j. Branch `kessen2-next` (in use since 2026-11-25): upstream main ccc1655f (PR #359: SPU2
  and host audio, IPU, multithreaded GS), plus the upstream PRs it still lacks (#412, #376) and
  our own fixes; the list is in THIRD_PARTY_NOTICES.md and docs/research.md. Branch `kessen2`
  (upstream e5636981, silent) is the previous base; a build of it is kept in `out/fallback-silent`.
  Move the pin one fix at a time. Credit cherry-picked upstream PRs and keep their authors.
  Upstream main fails its own CI: our fork carries the MSVC fix (86ff0e1).
  Backup (2026-11-29): our fork branches are pushed only to the private repo
  nacholuver1/PS2Recomp-kessen2 (remote `private`), not to the public fork, until the user says so.
  `.gitmodules` still names the public fork, so a fresh clone needs, before `git submodule update`:
  `git config submodule.external/PS2Recomp.url https://github.com/nacholuver1/PS2Recomp-kessen2.git`.
- `app/`: our exe.
  - `main.cpp`: the options `--seconds`, `--probe`, `--shots-dir`, `--no-idle-skip`, `--vu1`, `--gs cpu|pcsx2`,
    `--spu2 toolkit|pcsx2`, `--input` (buttons, sticks `lup`/`ldown`/`lleft`/`lright`/`r...`, `/hold`
    seconds, `*repeat`; `app/input_script.cpp`). `PS2X_PAD_LOG=1` logs what the pad HLE answers. `--record FILE` writes every controller
    change with its VBlank count; `--replay FILE` plays it back, then hands the controller back
    (`app/input_record.cpp`). `PS2X_SPRINTF_LOG=1` logs each host `sprintf` (format bytes, args, result).
    `PS2X_PERF_LOG=1` prints guest VBlanks/s, host fps, audio rate and underruns every 5 s: on for every
    replay batch and play session (the work scripts set it), so slow motion or skipping sound has numbers.
    The same switch prints where the game's one host thread spends its time: `[perf:ee]` (IOP, DMA sends
    with VU1 and GS hand-over, the rest; `app/perf_split.cpp`) and `[perf:iop]` (the interpreter's share,
    busy and skipped cycles, the busiest IOP threads and imports; fork `iop_emulator.cpp`).
    `PS2X_IOP_POLL_SKIP=0` turns off the fork's fast-forward of IOP poll loops (b529546): without it the
    sound driver's stream reader keeps the IOP interpreter at 100% and 3D scenes run at two thirds speed.
  - `vu1_microvu.cpp` (PCSX2 microVU via `external/kzvu`), `gs_pcsx2.cpp` (PCSX2's hardware GS via
    `external/kzgs`, behind `--gs pcsx2`; fork hook `runtime/ps2_host_gs.h`) and `spu2_pcsx2.cpp`
    (PCSX2's SPU2 via `external/kzspu2`, behind `--spu2 pcsx2`, a second opinion on sound bugs; fork
    hook `ps2x/iop/iop_host_spu2.h`). All three vendored from
    KillzoneRecomp (GPL-3.0+); PCSX2 source from `tools/fetch-pcsx2.sh`, its Windows dependency
    bundle from `tools/fetch-pcsx2-deps.sh` (neither committed).
  - `ai_movies.cpp` / `ai_movies_play.cpp`: player options `movies = 4:3|zoom` and `ai_movies` (`--make-ai-movies`
    makes `moviesi\<start LBN>.mp4` with Real-ESRGAN; in game a grid match swaps frames). Never commit `movies/`.
  - `hd_textures.cpp` / `hd_textures_disc.cpp`: player option `hd_textures` (`--make-hd-textures`, 4x Real-ESRGAN
    textures read from the disc and named as PCSX2 texture replacement expects, into
    `textures\SCUS-97402\replacements`). Never commit `textures/`. The maps are bigger than a texture and scroll: made whole into `maps\*.kzm` (the map's building and place-name sheets as palette blends, `*.kzs`) and swapped in by
    `external/kzgs/src/kz_maps.cpp`.
  - The pcsx2 GS frame is scaled on the GPU to the picture box before it is read back (default since 2026-12-02).
    `K2_READBACK_SIZE=off` reads it at internal resolution, `WxH` fixes the box size (use one of the two for
    comparisons: test windows are small). `K2_FRAME_TIMING=1` times the frame path.
  - `kessen2_overrides.cpp`: game-specific hooks, keyed by address.
  - `mouse_pad.cpp`: the mouse as a controller (`mouse = on`; click captures, F2 releases; docs/plan.md "Mouse support").
  - `probes.cpp` and `screenshots.cpp`: diagnostics.
- `tools/`: content check, hooks and build scripts. `sh tools/run-pipeline.sh [--from STEP]` goes from
  the disc image to the exe.
- `game/`: the player's disc image and extracted files (gitignored).
- `work/`: scratch space shared by Bash and PowerShell (gitignored).

## Tools (installed 2026-11-24 in D:\Tools, each checked against its published SHA-256)
- **Ghidra 12.2** (`D:\Tools\ghidra_12.2_PUBLIC`) with ghidra-emotionengine-reloaded v2.1.39, the
  12.2 build. Ghidra 12.2 needs JDK 25: Temurin 25.0.5.1 in `D:\Tools\jdk`. Run headless through
  `tools\ghidra-headless.ps1`, which sets JAVA_HOME for that process only.
- **PCSX2 v2.8.2**, portable, in `D:\Tools\pcsx2-v2.8.2` (`pcsx2-qt.exe`).
  - The user allowed PCSX2 runs on 2026-11-25 (reversing the 2026-11-24 decision) and put their
    own BIOS dumps (two PAL sets) in its `bios` folder. Never download a BIOS.
  - Not started yet: the first start needs its setup wizard. Plan for using it (by Codex, to be
    checked against the source): `docs/pcsx2-plan.md`.
  - The release build has no execution trace: use it for reference pictures, sound, timing and
    guest memory (save states), not for "which functions ran".
- **PS2Recomp toolkit build:** `out\ps2recomp` (Release), built from `external\PS2Recomp`.
  - Run `ps2x_tests.exe` from `external\PS2Recomp`, because it reads the source headers.
  - 544 of 544 tests pass on branch `kessen2-next` at b529546 (459 on the old branch `kessen2`).
  - The IOP library has its own tests in `out\ioptests` (`cmake --build out/ioptests --config Release`,
    then the four `ps2_iop_*_tests.exe` from `external\PS2Recomp\ps2xIOP`); `ps2_iop_import_tests` does not
    build with MSVC (`localtime_r`), and the toolkit target `ps2_gs_clut_cache_tests` does not link.
  - Rebuild and rerun them after every fork change, and check the test exe is fresh: a stale
    exe once reported "446 passed" over a test file that did not compile.

## How to debug a stall (cheapest first)
1. `kessen2.exe --seconds 30 --shots-dir work/shots/x`. Read the `[kessen2] stats` and
   `[kessen2] threads` lines and look at a screenshot. `[iop:wait] ... gave up` lines mean the game
   thread is stuck in an IOP (sound driver) request: read the state dump that follows them.
   A frozen game that is still open: `lldb -p PID -b -o "thread backtrace all"` before closing it.
   Slow, not stuck (guest VBlanks under 60, one busy thread): read the `[perf:ee]` and `[perf:iop]` lines
   first; for stacks, `sh work/slow-sample.sh TAG` samples every thread 20 times in one lldb session
   (`work/lldb_sample.py`; the game dies when lldb detaches, so sample last).
2. `--probe 0xADDR,...` on the functions the stuck thread is in: arguments, return values, counts.
3. Check upstream PRs and forks for the subsystem (table in docs/research.md) before writing a fix.
   For a fault inside an IOP module (KOEISND, LIBSD ...): `PS2X_IOP_TRACE_IMPORTS=lo-hi` lists what it
   calls, and `sh tools/irx-decompile.sh <module> <load base>` decompiles it into `work/irx/` (game
   data: local reading only). Check the data at each hand-over (EE to IOP, IOP to SPU2) before
   blaming the last component: `PS2X_SIF_ADPCM_CHECK`, `PS2X_SPU2_IRQ_LOG`, `PS2X_MPEG_AUDIO_LOG`.
4. Send the diagnosis and the planned fix to Codex (never game data or generated code).
5. After the fix: add a symptoms row, credit sources, commit locally. No pushes until the user says.

## Game facts
- Target build: US release, SLUS-20275 (PCSX2 CRC 53A803AF). Record the boot ELF's SHA-256 in
  docs/research.md once the disc is dumped.
- Code overlays are loaded from `LINKDATA.BNS` (Metrowerks `MWo3` header), several of them sharing an
  address. Each is recompiled as its own set (`tools/py/make_overlay_sets.py`). Resident code calls
  fixed slot addresses, so Ghidra starts bogus functions there, sometimes mid-function: the script's
  row rules repair that, and `check_exits` fails a set if any exit has no entry (`tools/py/row_flow.py`).
- Every region's entry in PCSX2's game database carries a COP2 MAC-flag timing patch. Our fork sets
  macro-mode MAC flags at once (e42ab63), and `make_recomp_config.py` applies the same reorder at
  0x16EFB0 (`PATCHES`, original words checked). Only three places read vi17 (0x16EFBC, 0x199CCC x2).
- Reference behaviour: PCSX2. The KB is at `D:\Tools\ai-home\recomp-references\kb\consoles\ps2.md`.
