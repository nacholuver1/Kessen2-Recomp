# Using PCSX2 as the reference (plan)

Written by Codex on 2026-11-25 from a brief with no game data. It is a plan, not verified work: its
own last section lists what must be checked against PCSX2 2.8.2 before relying on it. PCSX2 has not
been started yet.

## 1. Do first

1. Keep PCSX2’s portable data beside the executable. Since `portable.txt` is present, launch from `D:\Tools\pcsx2-v2.8.2`; confirm the first run creates `inis\PCSX2.ini`. I could not inspect the local folder because the environment blocks PowerShell reads.

2. Run `pcsx2-qt.exe -help` and save the output. The current official CLI documentation lists `-batch`, `-nogui`, `-portable`, `-datapath`, `-elf`, `-gamecfg`, `-logfile`, `-fastboot`, `-slowboot`, `-state`, `-statefile`, `-fullscreen`, `-nofullscreen`, and `-bigpicture`. It does **not** list a `-no-update` switch. [`-nogui` implies batch mode](https://pcsx2.net/docs/advanced/cli/).

3. Use a short-lived GUI launch once to complete or bypass first-run setup if necessary; then close PCSX2 cleanly and inspect the generated INI files. Do not guess keys or rely on a nonexistent “wizard done” setting: the exact BIOS, PINE, fast boot, and update-check keys for 2.8.2 need confirmation from its generated config or tagged source.

4. Once configured, try the unattended launch:

   ```powershell
   Set-Location D:\Tools\pcsx2-v2.8.2
   .\pcsx2-qt.exe -portable -nogui -fastboot -nofullscreen -logfile D:\Kessen II\pcsx2.log -- "D:\path\game.iso"
   ```

   `-fastboot` forces fast boot for the provided image; `-nofullscreen` prevents fullscreen. The CLI docs do not promise that `-nogui` suppresses every first-run prompt, so verify on this installation.

5. For a known state, replace `-fastboot` with `-statefile "D:\path\checkpoint.p2s"`; `-statefile` is documented. For repeatable discovery, keep `-fastboot` and start from power-on.

6. Pin BIOS explicitly in the GUI/config after first launch, selecting one of the user’s PAL BIOS files. A PAL BIOS can boot an NTSC-U disc, but it changes the BIOS environment; use the same BIOS for every oracle run and compare against a NTSC BIOS later if region-sensitive behavior appears.

## 2. Coverage method

**Primary: instrument PCSX2 with a target-coverage bitmap, then run the scripted path once.** PCSX2’s release build is not documented as exposing a full execution trace, and PINE is a memory/control protocol rather than a PC register feed. Treat PINE as useful for pausing, reading/writing guest memory, and save-state operations—not as a source of sampled EE PCs—until confirmed in the 2.8.2 protocol/source.

A small source patch can mark executed EE addresses in a 32 MiB bitmap (4 MiB if one bit per aligned instruction word) and dump it periodically or at exit. For this recomp project, mark instruction PCs or decoded call destinations, then map covered addresses against the function table. A JAL/JALR-target bitmap alone misses functions entered by exception/return tricks; instrumenting executed instruction PCs is more complete. Also track overlay slot contents/headers at overlay load transitions so addresses can be associated with the correct overlay set.

Expected effort: moderate C++ build/setup work, then low per-run cost. Hook placement in PCSX2 2.8.2 should be identified by reading its EE interpreter and recompiler source at the pinned tag; I can’t responsibly name an exact function without checking that source. Instrumenting the interpreter is simpler but may be slow; a brief scripted route is a reasonable first benchmark. A recompiler-side hook is preferable if the interpreter cannot sustain the needed run speed.

**Fallback: periodic save states plus offline memory/stack analysis.** The claim that a `.p2s` is a ZIP containing `eeMemory.bin` is supported by PCSX2 save-state source and observed 2.x states, but do not assume every internal component has a directly readable file entry. The EE RAM snapshot is useful for both overlay slots, function-pointer tables, vtables, and stack contents. Stack return addresses are only a *partial* execution record: stacks are transient, omit tail calls and overwritten frames, and do not enumerate all executed functions. They cannot stand in for a trace.

PCSX2 save states serialize broader machine state, but exact 2.8.2 entry names for scratchpad, IOP RAM, VU state, SPU2 RAM, GS state, and CPU registers should be checked by listing the archive contents. Guest thread stacks/registers are game-managed structures in EE RAM, not a PCSX2-provided per-thread trace. A state’s EE CPU PC is a point-in-time register, not a history.

The debugger can set breakpoints, but automated breakpoint-file loading, log-only conditional actions, and external driving should be verified against the 2.8.2 debugger docs/source. Do not plan around a GDB server or MCP interface without confirming one exists in that release.

## 3. Reproducible runs and comparison points

- Prefer a PCSX2 input recording (`.p2m2`) made from a known starting state for deterministic frame-by-frame input. PINE-driven pad input may work, but verify protocol support and timing before depending on it. Save a paired starting state for recordings started from a checkpoint.
- For fully automatic runs, use a small PCSX2 source patch to stop/dump at a chosen emulated frame, or use the PINE pause/state controls if confirmed. The CLI documents state *loading*, not a frame-count stop or state-save command. Keyboard hotkeys via GUI automation are a fallback, not the primary automation path.
- Capture comparison screenshots using PCSX2’s own screenshot hotkey or a source/PINE hook. GS dumps are for graphics debugging, not lightweight frame-by-frame capture. PCSX2’s official CLI options do not document screenshot, video, or audio capture flags. Use the port’s WAV/screenshots as its output; PCSX2 audio capture automation needs separate verification.
- Align by a game-owned frame/VBlank counter if identified and stable in EE RAM. Otherwise use the input recording’s frame index and compare after the same number of emulated frames from the same state. Do not align by wall-clock seconds or PCSX2’s global frame counter alone.
- At sync points (boot/menu transition, overlay load, battle start, selected battle turns), compare small, meaningful ranges: overlay bytes and headers, global state, pointer tables, thread state, and game-owned counters. Mask volatile timers, addresses, and renderer/audio-owned regions. Hashing the full 32 MiB EE RAM is cheap, but mismatches need targeted interpretation.
- For COP2/VU0 flags, make a minimal case: identical starting state and input; capture EE state immediately before and after the suspected COP2 instruction sequence, including COP2 data/control registers and relevant EE MAC/status state. Compare PCSX2 and the port at that boundary. Check whether the GameIndex MAC-flag fix is active, then repeat with it disabled to distinguish emulator patch behavior from recomp behavior.

## 4. Pitfalls and settings to pin

- **Fast boot versus full boot:** Fast boot skips BIOS startup and is efficient for repeatable game runs. Use full boot when BIOS behavior, boot-time setup, or region interaction is under investigation.
- **GameIndex fixes:** Decide whether the oracle represents PCSX2’s default configured behavior or unpatched hardware behavior. For this game’s COP2 flag investigation, record the GameIndex patch state and test both settings; a game-specific fix can hide or alter the behavior being investigated.
- **Timing:** Disable speedhacks and patches that change EE cycle timing; disable MTVU for the baseline; keep EE cycle rate at default; use one renderer and fixed internal resolution. These are sensible determinism controls, but their exact config keys should be read from the generated 2.8.2 INIs.
- **Machine load:** Run only one oracle instance, cap each capture to the scene needed, and avoid long video captures. Use interpreter mode only for targeted coverage if its slowdown is acceptable.
- **BIOS and region:** Keep one BIOS file, disc image, PCSX2 version, and GameIndex configuration pinned for all comparisons. PAL BIOS plus NTSC-U disc is not automatically invalid, but can introduce differences from a North American console.

## 5. Claims to verify before relying on them

- Exact `PCSX2.ini` keys for BIOS selection, setup completion, PINE enable/port, fast boot, and update checks; the docs I checked do not give these.
- Whether 2.8.2 PINE exposes EE PC or any execution trace; assume no until the tagged protocol/source confirms it.
- Exact `.p2s` contents and compression; inspect an actual 2.8.2 state before building an extractor.
- Automated debugger breakpoint loading/actions and any GDB-like server in 2.8.2.
- Input recording command-line playback, automatic frame stop/state save, and CLI screenshot/audio capture.
- Exact PCSX2 source hook for instruction coverage and interpreter speed on this machine.
- Exact INI keys for speedhacks, MTVU, cycle rate, GameIndex fixes, renderer, and resolution; record the effective settings from the GUI-generated config.

Sources: [official PCSX2 CLI docs](https://pcsx2.net/docs/advanced/cli/), [PCSX2 save-state source](https://github.com/PCSX2/pcsx2/blob/master/pcsx2/SaveState.cpp), [PINE source](https://github.com/PCSX2/pcsx2/blob/master/pcsx2/PINE.cpp), and [PCSX2 input-recording source](https://github.com/PCSX2/pcsx2/blob/master/pcsx2/Recording/InputRecording.cpp). The source links are current branch references; verify against the v2.8.2 tag before treating implementation details as release-specific.