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
- **Licenses.** PS2Recomp is GPL-3.0, so this project is GPL-3.0.
  - creativeprofit22/kessen2 is an independent project on the same game. Its public notes may be read
    for leads; anything we use is credited in THIRD_PARTY_NOTICES. Write our own code, and send that
    project no PRs or issues.
  - The free AI tools (Codex, Gemini) must never get game data, disassembly or generated code.
- **Commits** that Claude contributed to carry a `Co-Authored-By: Claude` line.

## Layout
- `docs/research.md`: what we know about the game, its serials, PCSX2 notes and other projects.
- `docs/agents/symptoms.md`: symptom → cause → first cheap check. Add a row for every bug solved.
- `external/PS2Recomp`: our fork (nacholuver1/PS2Recomp), with the `upstream` remote pointing at
  ran-j. Branch `kessen2`: upstream e5636981 (2026-10-22), plus cherry-picked upstream PRs (#410,
  #328, #332, #331, #336, #376, #412) and our own fixes; the list is in THIRD_PARTY_NOTICES.md and
  docs/research.md. Move the pin one fix at a time. Credit cherry-picked upstream PRs and keep
  their authors.
- `app/`: our exe.
  - `main.cpp`: the options `--seconds`, `--probe`, `--shots-dir`, `--no-idle-skip`.
  - `kessen2_overrides.cpp`: game-specific hooks, keyed by address.
  - `probes.cpp` and `screenshots.cpp`: diagnostics.
- `tools/`: content check, hooks and build scripts. `sh tools/run-pipeline.sh [--from STEP]` goes from
  the disc image to the exe.
- `game/`: the player's disc image and extracted files (gitignored).
- `work/`: scratch space shared by Bash and PowerShell (gitignored).

## Tools (installed 2026-11-24 in D:\Tools, each checked against its published SHA-256)
- **Ghidra 12.2** (`D:\Tools\ghidra_12.2_PUBLIC`) with ghidra-emotionengine-reloaded v2.1.39, the
  12.2 build. Ghidra 12.2 needs JDK 25: Temurin 25.0.5.1 in `D:\Tools\jdk`. Run headless through
  `tools\ghidra-headless.ps1`, which sets JAVA_HOME for that process only.
- **PCSX2 v2.8.2**, portable, in `D:\Tools\pcsx2-v2.8.2` (`pcsx2-qt.exe`), but there is no BIOS.
  - The user decided (2026-11-24) not to run comparisons in an emulator.
  - "Check the reference emulator" means reading PCSX2's source code, GameIndex and docs, not running
    it.
  - Don't ask for a BIOS, and never download one.
- **PS2Recomp toolkit build:** `out\ps2recomp` (Release), built from `external\PS2Recomp`.
  - Run `ps2x_tests.exe` from `external\PS2Recomp`, because it reads the source headers.
  - 459 of 459 tests pass on branch `kessen2` at 190deb4 (446 at upstream e5636981).
  - Rebuild and rerun them after every fork change, and check the test exe is fresh: a stale
    exe once reported "446 passed" over a test file that did not compile.

## How to debug a stall (cheapest first)
1. `kessen2.exe --seconds 30 --shots-dir work/shots/x`. Read the `[kessen2] stats` and
   `[kessen2] threads` lines and look at a screenshot.
2. `--probe 0xADDR,...` on the functions the stuck thread is in: arguments, return values, counts.
3. Check upstream PRs and forks for the subsystem (table in docs/research.md) before writing a fix.
4. Send the diagnosis and the planned fix to Codex (never game data or generated code).
5. After the fix: add a symptoms row, credit sources, commit locally. No pushes until the user says.

## Game facts
- Target build: US release, SLUS-20275 (PCSX2 CRC 53A803AF). Record the boot ELF's SHA-256 in
  docs/research.md once the disc is dumped.
- Code overlays are loaded from `LINKDATA.BNS` (Metrowerks `MWo3` header), several of them sharing an
  address. PS2Recomp can't handle that as it stands.
- Every region's entry in PCSX2's game database carries a COP2 MAC-flag timing patch, so VU0
  macro-mode flags must be exact.
- Reference behaviour: PCSX2. The KB is at `D:\Tools\ai-home\recomp-references\kb\consoles\ps2.md`.
