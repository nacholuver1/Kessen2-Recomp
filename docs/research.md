# Kessen II (PS2) — recomp research notes

Date: 2026-11-24. Leads with links; items marked UNVERIFIED need checking.

## Releases and serials
| Region | Serial | PCSX2 CRC | Notes |
|---|---|---|---|
| NTSC-U | SLUS-20275 | 53A803AF | GameIndex compat 5 (perfect) with the COP2 patch |
| PAL-E | SLES-50578 | 9FAC4FF3 | |
| PAL-F | SLES-50579 | FD4E2837 | |
| PAL-G | SLES-50580 | 33611180 | |
| NTSC-J | SLPM-65015 | 7C012435 | JP release 2001-03-29 |
| NTSC-K | SLPM-67531 | 46CFF455 | |
| NTSC-J | SLPM-74413 | ? | PlayStation 2 the Best, 2004-02-26 |
| NTSC-J | SLPM-66093 | ? | Koei Teiban Series, 2005-08-11 |
| PS3 PSN | NPUD-20275 | ? | PS2 Classics (US), 2013-03-12: an emulated re-release of the PS2 game, not a port |

## Our disc (dumped 2026-11-24)
- **ISO:** `game/Kessen II (USA).iso`, 4,373,020,672 bytes.
  - SHA-1 5e90db4309b289e4ca24197167d34af28d2bf21d, MD5 46470562a1015bb123e45a9f0148e4c7.
  - Matches the Redump entry Kessen II, PS2, v1.00 Original, SLUS 20275 (redump.org quicksearch on the
    SHA-1).
- **SYSTEM.CNF:** `BOOT2 = cdrom0:\SLUS_202.75;1`, `VER = 1.00`, `VMODE = NTSC`.
- **Boot ELF SLUS_202.75:** 1,371,008 bytes.
  - SHA-256 8eb60179b67e4abc74724db092959d345c7a0eed25126c19fac3236028d5b4d1, CRC32 BAFBDE3F.
  - Entry 0x00100008.
- **Compiler:** `.comment` says "MW MIPS C Compiler (2.4.1.01)", Metrowerks CodeWarrior, not ee-gcc.
- **Sony SDK 2.3.0:** the version strings are PsIIlibcdvd, libdma, libgraph, libipu, libkernl and libpad
  at 2300, and libmc at 2320.
- **Symbols:** none (`.symtab` and `.strtab` are empty). Analysis has to start from a stripped binary.
- **Segments:** one loaded segment, 0x100000 with 0x14C580 bytes in the file and 0x4A4800 in memory.
  Then 114 NOLOAD overlay segments:
  - 1 at 0x5A4800 (0x24D000);
  - 2 at 0x7F1800;
  - 111 at 0x860000 (up to 0xFD000 each);
  - one empty end marker at 0x95D000.
- **Root files:**
  - SYSTEM.CNF and SLUS_202.75;
  - LINKDATA.ANS, 1.25 GB, at LSN 30923;
  - LINKDATA.BNS, 538 MB, at LSN 643314. Its first word is 0x42, with a table after it;
  - LINKDATA.CNS, 2.52 GB, at LSN 905850.
- **IOP modules in MODULES/:**
  - IOPRP23.IMG;
  - Koei's own driver, KOEISND.IRX;
  - Sony's standard modules: LIBSD, MCMAN, MCSERV, MODHSYN, MODMSIN, PADMAN, SIO2MAN.

## Is it in progress elsewhere? YES
**github.com/creativeprofit22/kessen2** is a PS2Recomp static recomp of SLUS-20275, licensed GPL-3.0-or-later.
- History: created 2026-09-26, 37 commits, last push 2026-10-06 (about 7 weeks idle), 0 stars.
- The README says "does not boot yet". That is stale: `docs/BRINGUP.md` is further along.
- Furthest point reached: the Koei logo, "A Kou Shibusawa Production" and the opening FMV play, once and
  letterboxed. The title screen is not yet confirmed and the next blocker is not identified.
- It is set up the way the SOP asks: AGENTS.md, a guard hook against committing game data, ADRs, probe
  diagnostics, PS2Recomp pinned as a submodule, and engine fixes kept as a `patches/ps2recomp/000N` series.
- What its BRINGUP log has found so far. Most of these apply to any PS2Recomp project:
  - **Code overlays.** Kessen II loads code overlays from `LINKDATA.BNS` (Metrowerks `MWo3` header):
    - one fixed overlay at 0x5A4800;
    - 2 alternates at 0x7F1800;
    - 111 alternates at 0x860000.
    - PS2Recomp has a single address-to-function table, so overlays that share an address need a core
      design change. It is still open (#4) and is the big structural blocker.
  - **Libraries and middleware:** Koei sound driver `KOEISND.IRX` (KSND/KSNE/KSNF/KSNG RPC), Sony libmpeg
    PSS movies, libcdvd and libgraph. No CRI middleware has been seen so far.
  - **HLE and IOP bugs fixed:**
    - the VSync callback cause value;
    - the IOP AllocSysMemory pool;
    - `sceCdReadIOPm` writing to EE RAM instead of IOP RAM;
    - the libmpeg stream type values, the Nodata callback and `sceMpegCreate` resetting its status;
    - toIPU DMA;
    - the `sceGsSetDefDBuffDc` buffer layout;
    - the guest vblank following host time.
- Nobody else turned up: the Recompendium catalogue (4 MB) and the local survey cache have no Kessen
  entry, and a GitHub repo search shows no other Kessen recomp, decomp or port. recomp.fyi, checked in
  the browser on 2026-11-24: 0 of 7,170 rows match "kessen", so kessen2 isn't listed there either.

## Official PC port / remaster / remake: none found
- I found no PC port, Steam or GOG release, remaster or remake. GOG has only a "dreamlist" request page:
  https://gog.com/dreamlist/game/kessen-ii-2001
- Re-release on PS3: PS2 Classics NPUD-20275 (US), 2013-03-12, confirmed by the PCSX2 wiki. It is an
  emulated PS2 release, not a remaster. Related re-releases:
  - Kessen III did come out as a PS2 Classic on PS3: https://digitallydownloaded.net/?p=49880
  - Kessen 1 was in Japan's 2012 PS2 Game Archives lineup:
    https://www.gematsu.com/2012/07/ps2-game-downloads-coming-to-ps3-in-japan
- PCGamingWiki, checked 2026-11-24 in Chrome after the user passed the bot check: a full-text search
  for "Kessen" returns no results, so no Kessen game has a PC page.

## PCSX2
- **GameIndex** (bin/resources/GameIndex.yaml): every Kessen II entry carries a "COP2 flag instance patch
  by refraction". The patch reorders code because the game does "a mac flag check just after a vsub".
  There are no gameFixes, clamp modes or speed hacks.
- **Open meta issue:** https://github.com/PCSX2/pcsx2/issues/4439 (COP2 timing). Related:
  - https://github.com/PCSX2/pcsx2/pull/6842 (J patch moved)
  - https://github.com/PCSX2/pcsx2/pull/9303 (F/G patches)
- **Recomp implication:**
  - Statically recompiled VU0 macro mode (COP2) must produce the MAC flags exactly.
  - Check the flag-read sites against what the hardware does. The PCSX2 patch addresses show where they
    are (US: see the SLUS entry in GameIndex).
- **PCSX2 wiki** (https://wiki.pcsx2.net/Kessen_II, read in Chrome 2026-11-24): NTSC-U rated Playable
  on Windows and Linux. Test reports:
  - **CPU-heavy:** with many soldiers on the field an FX-4300 struggles. The game advertises "Agen
    Technology" with up to 500 soldiers on screen, so EE/VU performance matters.
  - **Black screens:** some scenes show a black screen in hardware rendering and need software mode.
    This is a GS feature our renderer must get right; find which scenes.
  - **Magic attacks** have minor graphical errors.
  - **Speed:** menus and movies can run at 200% speed. That is a lead that movie and menu timing come
    from vsync rather than wall-clock time (to check).
- **pcsx2_patches:** widescreen hacks for US, F, J and K (SLUS-20275_53A803AF.pnach etc.). They are a
  source of known camera and FOV addresses. There is no 60 fps patch.

## Toolkit
- PS2Recomp (ran-j, GPL-3.0) is the de facto toolkit (`kb/consoles/ps2.md`).
- Its GS and VU1 are slow, so plan a native renderer later. Reference projects are listed in the KB.
- The existing project is also GPL, so forking it or contributing to it is license-compatible.

## Overlays: state of the toolkit (2026-11-24)
This is the main design problem. LINKDATA.BNS holds 114 overlays, and many of them load at the same
addresses: 2 at 0x7F1800 and 111 at 0x860000.
- **Upstream PS2Recomp** has one generated function table and one set of global symbols. It has no
  overlay support, and a grep of its source finds none.
- **Open RFC:** https://github.com/ran-j/PS2Recomp/issues/438, "support multiple recompiled images in
  one executable", by Tzeentchnet, 2026-11-10. It names overlays sharing an address as a use case. No
  maintainer had answered yet.
- **Prototype, GPL-3.0 fork:** Tzeentchnet/PS2Recomp, commits 4301048 and d042263. It adds three
  config keys: `symbol_prefix`, `table_register_function` and `table_end_min`.
  - It lets several generated sets link into one exe, each registering its function table.
  - It does not yet swap in an overlay when the game loads one.
- **Other forks** (BigDaddyJRich, Sinan-Karakaya, sp00nznet): no overlay commits.
- **KB leads from other consoles** (`kb/topics/cpu-recompiler.md`, "Self-modifying code, overlays"):
  - **PS1:** link each overlay under its own namespace.
  - **DS:** call a function directly when only one overlay can be at the target address; go through
    the runtime table when several can.
  - **PSP:** identify the loaded overlay by hashing guest memory, with an `unregister_functions(range)`
    hook.
  - **N64:** wrap the game's own loader, call unload_overlay then load_overlay, and still run the
    original loader.
- **Plan (to confirm after the dump):**
  1. Generate each overlay separately with its own symbol prefix. Follow #438 so we stay close to
     where upstream goes.
  2. Hook the game's overlay loader (the sceCdRead into 0x5A4800/0x7F1800/0x860000).
  3. Identify which overlay was loaded by its LINKDATA index or a hash of its bytes.
  4. Swap that address range's entries in the dispatch table.
  5. Make an overlay we can't identify a hard error.

## LINKDATA.BNS overlays (extracted 2026-11-24)
- `tools/py/bns_overlays.py` finds 114 `MWo3` overlays at sector boundaries in LINKDATA.BNS. Their
  indices run 1 to 114 with no gaps. It writes them to `game/overlays/` along with `overlays.json`.
- **Header:** 0x80 bytes, documented in the script.
  - +0x08 load address, +0x0C image size, +0x10 extra size, +0x14 BSS size.
  - +0x18 = +0x1C = BSS start = load + image + extra, rounded up to 0x80. This holds for all 114.
  - +0x20 file name.
  - None of the overlays runs past its ELF slot.
- **0x5A4800:** `app.bin`, the main game, loaded at boot. Its image is 0xD10C0 bytes and its BSS ends
  at 0x7F1200.
- **0x7F1800:** `evs.bin` and `efbase.bin`.
- **0x860000:** 111 overlays.
  - `sopen`, `politact` and `warconf`, likely the opening, the political/strategy actions and the war
    council.
  - 108 effect overlays, `ef*`: one per magic attack or event effect, e.g. `efthund`, `eftornad`,
    `efhail`, `efevt01`. The PCSX2 wiki's glitches on magic attacks point at this group.
- **Boot index:** the BNS file starts with a 66-entry table (count 0x42), not yet decoded.

## Analysis pipeline (first run 2026-11-24)
1. `python -I tools/py/iso_extract.py <iso> game/disc SYSTEM.CNF SLUS_202.75`
2. `python -I tools/py/bns_overlays.py <iso> game/overlays`
3. `python -I tools/py/make_combined_elf.py game/disc/SLUS_202.75 game/overlays game/analysis/SLUS_202.75.app.elf 001_app.bin`
   puts app.bin into its NOLOAD segment so it gets analysed with the boot code.
4. Run Ghidra 12.2 headless (`tools/ghidra-headless.ps1`): import with the r5900 language, auto
   analysis, then PS2Recomp's `ExportPS2Functions.java` as a post-script.
   - It exports 5,426 functions and 24,626 code labels, but names only 49 kernel syscall wrappers.
   - In headless mode the script's `.properties` keys must include the button text, e.g.
     `Choose output TOML config file Save = <path>`.
5. Run `ps2_analyzer` (embedded SCE symbol database) on the same ELF.
   - It matches 521 SDK functions, among them libmpeg, libcdvd, libmc, libgraph and SIF RPC.
   - Spot-checked against kessen2's BRINGUP log: `sceGsSyncVCallback` 0x101020,
     `sceGsSetDefDBuffDc` 0x1012A0 and `sceMpegCreate` 0x1085D0 all agree.
   - It also names the Metrowerks overlay loader, **`mwOverlayInit` at 0x100190**: the hook point
     for overlay swapping.
   - **Gap:** the libcdvd function at 0x114C80 (a `sceCdDiskReady` variant that binds CDVDFSV) is not
     matched. Kessen2's BRINGUP log hit it as its first hang (an idea credited to that project);
     it needs a hand binding.
6. `python -I tools/py/make_recomp_config.py ...` merges the analyzer names with the Ghidra CSV and
   applies our overrides, each checked:
   - **Removes the analyzer's 51 NOP patches.** They are false positives: it took stores to data (e.g.
     sceMpegAddBs writing 0x1C85C0) for self-modifying code.
   - **Skips** `caseD_3@0x241978` and `caseD_5@0x24B610`. That range is the officer-name table
     (data), which Ghidra took for switch-case code; it caused all 1,798 "unhandled instruction"
     errors.
7. Run `ps2_recomp work/recomp/kessen2.toml`. Result: 30,052 functions, 29,740 recompiled, 231 stubs,
   81 skipped; 0 decode failures, 0 unhandled instructions, 0 `// ERROR` markers. 427 warnings remain
   for unresolved JR/JALR, which go through the fallback dispatch table.
   - Output: 30,060 files (246 MB) in `generated/` (gitignored).
   - Not yet built or run. The swappable overlays (0x7F1800 and 0x860000) are not included yet.

## Build and first boot (2026-11-24)
- **Build:** `cmake -S . -B out/kessen2`, then `cmake --build out/kessen2 --config Release --target kessen2`.
  - The top-level CMakeLists.txt builds only the toolkit's runtime and IOP, plus `k2_generated`
    (unity batches of 64) and `app/main.cpp`.
  - The FFmpeg DLLs are staged next to the exe.
  - Configure takes about 7 minutes and the build about 17 minutes on 16 threads. A regeneration
    rewrites every generated file, so the next build is a full rebuild.
- **Run:** `out/kessen2/Release/kessen2.exe [--iso ...] [--elf ...] [--seconds N]`. The defaults are
  `game/Kessen II (USA).iso` and `game/disc/SLUS_202.75`. The disc root is `game/disc`, which needs
  the MODULES/ folder extracted (`iso_extract.py ... MODULES/`): the IOP loads its IRX files from
  there.
- **Fork commit e5f6d39 on branch `kessen2`:** with `--iso` set, sceCdSearchFile reads the image's
  ISO 9660 directory and returns real LSNs.
  - Verified: `\LINKDATA.BNS;1` comes back as lsn 0x9D0F2 = 643314, its real sector.
  - The toolkit's old pseudo LBNs started at 0x100000, inside this disc's real sector range.
- **Boot 1:** stopped within 2.5 s, before any window, because the FFmpeg DLLs were missing.
  Fixed by staging them.
- **Boot 2:** ran 120 s and exited cleanly, but MODHSYN.IRX could not be opened and has no HLE
  replacement. The game retried the load 3.8 million times.
  - Five other modules fell back to HLE.
  - Fixed by extracting MODULES/. All 8 IRX then load as real modules, KOEISND included.
- **Boot 3:** found LINKDATA.BNS at the real LSN, then spun at PC 0x114D20 inside 0x114C80, as
  predicted.
  - Bound as `sceCdDiskReady@0x00114C80` in `make_recomp_config.py` (EXTRA_STUBS).
- **Boot 4:** got past the disc-ready check: the vsync callback was set, DMA started and the first GS
  primitive was drawn. Then it jumped to address 0 from inside app.bin.
  - Cause: the MWo3 header is part of the loaded image (code starts at load + 0x80), but the
    extractor had stripped it, so every app.bin function was recompiled 0x80 bytes too low.
  - Evidence:

    | Distinct call targets that land on a function start | Header kept | Header stripped |
    |---|---|---|
    | Boot ELF calls into app.bin (246) | 140 | 4 |
    | app.bin internal calls (1,792) | 1,186 | 52 |
    | sopen.bin internal calls (138) | 71 | 5 |

  - Codex agreed it was the best explanation and asked for exactly this check before rebuilding.
  - With the correct layout Ghidra no longer takes the officer-name table for code, so the
    caseD_3/caseD_5 skips are gone.
  - Those skips also had a bug: `name@addr` skip entries skip every function with that name, which
    here meant 128 real switch cases. The config script now allows only address-only skips.
- **Big function:** the next build hung on a 12 MB generated file. Ghidra had folded the shared tail
  0x5F83F0 into FUN_005d10e0, a 60-byte body exported with a 160 KB range over 403 other functions.
  - `tools/py/fix_ghidra_csv.py` trims such ranges to the next function start; it trimmed 1.
  - The pipeline now refuses generated files over 4 MB (register_functions.cpp excepted).
  - The same problem appears as #3a in kessen2's BRINGUP log.
- **Boot 5:** no more jumps to missing code. The main loop then spun at 0x14D754 waiting for the
  frame-busy flag.
- **Fork commit 895c078:** the sceGsSyncVCallback handler is now called like an INTC handler, with
  a0 = 2 (VBLANK_S) and a1 = 0. The runtime had passed the tick count, and Kessen's handler
  returns early unless a0 == 2. Codex agreed that this should be fixed generically. Same finding as
  kessen2 BRINGUP #5.
- **Boot 6:** the frame loop runs. The double buffer swaps, textured sprites are drawn, DMA counts
  rise and 73 frames were presented.
  - It is very slow: 31 buffer swaps in 120 s.
  - The main thread still sits in the poll at 0x14D754. Guest time follows counted EE cycles, so a
    vsync spin burns host time (kessen2 BRINGUP #6/#8c).
  - Next: an idle-loop skip and EE events following host time.
- **The toolkit's aggressive logging is on by default:** a 2-minute run wrote 290 MB. Turn it off or
  filter it before long runs.

## Decision (2026-11-24)
This is our own independent project: no fork of creativeprofit22/kessen2 and no contact with its author.
- Its public bring-up log may be read for leads.
- Credit it in THIRD_PARTY_NOTICES for any idea we use.
- Write our own code rather than copying theirs.

## Reference resources (so we don't rebuild what exists)
Licences were read from the licence files themselves. SOP §1 says to do this survey before
building; it was done late, on 2026-11-24, after the first boots.

| Resource | Licence | Use |
|---|---|---|
| PCSX2 (PCSX2/pcsx2) | GPL-3.0 | Reference for behaviour; code is reusable with credit (same licence family). Files: `pcsx2/IPU/IPUdma.cpp`, `IPU/IPU.cpp`, `CDVD/CDVD.cpp`, `IopDma.cpp`, `GS/GSState.cpp`. |
| Play! (jpd002/Play-) | BSD-2-Clause style (`License.txt`) | HLE of the IOP modules, the closest match to how PS2Recomp works. Files: `Source/iop/Iop_Sysmem.cpp`, `Iop_Cdvdfsv.cpp`, `Iop_Cdvdman.cpp`, `Source/ee/IPU.cpp`. Reusable with its notice. |
| ps2sdk (ps2dev/ps2sdk) | AFL-2.0 | Open rewrites of Sony libraries and IOP modules, with struct layouts (`iop/system/sysmem`, `ee/mpeg`, `ee/graph`). Read-only for now: check AFL against GPL before copying. |
| DobieStation | GPL-3.0 | A readable emulator for hardware timing. Stale since 2021. |
| paraLLEl-GS | LGPL-3.0 | A fast GS renderer, already wired into a PS2Recomp fork (BigDaddyJRich `hctp`). For the performance stage. |

**Upstream PS2Recomp, checked 2026-11-24.** Our pin base is e5636981. Main has one newer commit,
ccc1655f (#359, +14k lines: IOP module loading and CD search), which we have not taken. Open PRs
that match our blockers:

| Blocker | Upstream | Status here |
|---|---|---|
| IOP AllocSysMemory pool too small | PR #410 (0xLeathery / Ethan Hurst) | **cherry-picked**: 8 commits, author kept |
| | #315 + #342 (alternative), #349 (4 GiB wrap) | not taken |
| sceCdReadIOPm writes EE RAM | none | **our own fix**, fork d012497 |
| sceMpegAddStrCallback type values | none | open |
| MPEG Nodata callback, Create reset, IsEnd | #412, #376, #414 | open |
| A real IPU with DMA channels 3/4 | #345 (+1826 lines) | open |
| sceGsSetDefDBuff layout | #336 | open |
| VBlank and timer timing | #332, #328, #307; issue #423 | open |
| RPC servers on their own thread | #338 | open |
| Multiple images / overlays | issue #438 (RFC), Tzeentchnet prototype | open |

**Forks with relevant work not upstream:**
- **sp00nznet:** branches `pr/ipu` (the Play! IPU behind channels 3/4), `pr/iop-devices` and
  `pr/sif-iop`, with a cdvdfsv read service and runtime-private memory kept out of the guest heap.
- **Sinan-Karakaya:** `main`, with the MPEG create reset, "dispatch overlaid code" (1d4c4dc1) and
  interlace weave.
- **Tzeentchnet:** disc-image search, scheduler waits.

**creativeprofit22/kessen2 patches** (`patches/ps2recomp/0001`-`0012`, GPL-3.0): all generic toolkit
fixes. We use them as leads and write our own (see Decision).

## Boots 7-12 (2026-11-24, evening)
- **Function log.** PS2X_ENABLE_AGRESSIVE_LOGS also turned on a per-function enter/exit log, with
  two flushed lines per guest call: 1.7 GB in 2 minutes.
  - The fork got a separate switch (a42a71a), which our CMakeLists.txt turns off.
  - Result: about 10x more DMA transfers per second, but still only 26.7 VBlank/s.
- **Idle skip** (`app/kessen2_overrides.cpp`). The main loop polls the frame-busy getter 0x14D960 at
  3.2 million polls/s. Each poll accounts about 48 EE cycles, so the cycle deadline of each VBlank
  lagged.
  - Fix: when the poll comes from the main loop (ra 0x14D75C) and the flag is set, the thread
    sleeps until the next VBlank (`eeWaitVSyncTicks`) and polls again.
  - Measured in the same build, 60 s each:

    | Idle skip | VBlank/s | Game frames/s |
    |---|---|---|
    | Off (`--no-idle-skip`) | 26.7 | 13.2 |
    | On | 60.0 | 29.9 |

  - The game runs at 30 fps.
- **Diagnostics added to the app:**
  - `--seconds N` prints a guest thread dump every 10 s and a stats line at exit;
  - `--probe 0xADDR,...` counts and logs calls of recompiled functions;
  - `--shots-dir DIR` saves screenshots.
- **Black screen at full speed.** A thread dump and probes showed the sound start-up failing, both
  causes as in kessen2 BRINGUP #7:
  - The Koei sound RPC wrapper 0x1B7F20 called fn 0x1E, which returned -9 forever, while
    sceSifCallRpc polled KSNG fn 0x9E 970 times in 30 s.
  - **IOP memory.** The AllocSysMemory behind KSNG fn 0x91 failed. Fixed by upstream PR #410; the
    polling dropped to 68 calls.
  - **sceCdReadIOPm** read the sound bank into EE RAM instead of the IOP buffer 0x6DD00. Fixed in
    the fork (d012497); fn 0x1E now returns 0.
- **Boot 12.** The game starts its movie threads (entries 0x153890 and 0x1B5AA8), and the log shows
  `[MPEG:DemuxPssRing:BACKPRESSURE]`.
  - VBlank drops to 4.5/s while two threads spin in thread-rotate calls.
  - The screen is still black. This is the next blocker: the libmpeg HLE (kessen2 BRINGUP #8-#10
    are leads).

## Boots 13-27: movies (2026-11-24, night)
The screenshots before boot 18 were all black whatever the window showed: `LoadImageFromScreen` ran
before raylib flushed its draw batch. Fixed with `rlDrawRenderBatchActive()`. The user's own eyes
caught it ("grey bar on top and black bar on bottom").

| # | Symptom | Cause | Fix |
|---|---|---|---|
| 13 | Movie stage at 5 VBlank/s; two movie threads spin in RotateThreadReadyQueue | Cycles are accounted only at checkpoints (8 per dispatch, 32 per back-edge), so yield loops and syscalls cost almost no guest time and every cycle-gated event crawls | Upstream #328 (4096-cycle flush) did not help here. **Host-time catch-up** (fork 6ce7ba5): when the next event is overdue on the host clock, the EE clock jumps to it, and timers and the IOP advance by the same amount. 5.65 -> 59.94 VBlank/s. `--no-host-catchup` for A/B. Also took #332 (VBlank debt cap). |
| 19 | Movie stops after 2 pictures; no error | Every MPEG stream callback was dropped silently: the runtime's own guest allocations used the game's heap, and Kessen's `_malloc_r` (bound to the HLE) had taken all of it | **Runtime-private arena** 0x01F00000-0x01F80000 (`runtimeAlloc`, fork 172e2a9); the drop is now logged |
| 21 | Still 2 pictures | Stream type values off by one: the game registers its audio callback as type 3 (ADPCM), but the HLE used PCM=1, ADPCM=2 | PCM=2, ADPCM=3 (fork bc54cea). The KOEI logo plays, lower half only |
| 22 | Picture in the lower half only | `sceGsSetDefDBuffDc` put display buffer 0 at the Z-buffer address; Kessen runs FIELD mode and places its second buffer itself | Upstream #336 (+#331) for DBuff/DispEnv/zbufaddr, and the same rule applied to the Dc variant (fork 353963a). Logo full screen |
| 23-26 | Logo movie never ends; 0x1B5940 (ring fill = `(ring[0x10] << 11) + ring[0x14]` at mpeg+0x48) returns 0x7F000 forever; end test 0x1B5A60 is "ring empty and sceMpegIsEnd" | The game's own IPU input ring is filled by its video stream callback and emptied only by its NoData callback (0x1B5F68 -> feed 0x1B4C40 -> DMA channel 4). The HLE called NoData only when its picture queue ran dry, and toIPU DMA never completed | Upstream #412 (NoData) and #376 (Create clears the end word); **toIPU DMA completes at once** and **a NoData round before every picture fetch** (fork 09cbe59) |
| 27 | | | The logo movie ends, `sceMpegIsEnd` returns 1, the stream reopens (generation 2) and the **opening movie plays**, full picture, letterboxed (rows 56-391) |

Current state: 60 VBlank/s; logo movie, then opening FMV. Not yet checked: movie audio, what happens
after the FMV (title screen), input.

**Tips from other PS2Recomp projects** (research pass, 2026-11-24). Not yet needed, but likely next:
- **`sceMpegIsEnd` is game code** reading `mp->sys+0`: the HLE must write that word, and should end on
  the PSS program-end code, not only on CD EOF (upstream #414; socom-unzipped research/09; TS2
  FINDINGS).
- **Run stream callbacks synchronously** inside demux/GetPicture, and stop the demux when a callback
  refuses data (RampageRE NOTES; socom HAZARDS).
- **Thread calls must return what the kernel returns:** `WakeupThread`/`ResumeThread` return the thread
  id, and `ReferThreadStatus` must report a runtime pacing wait as READY (battlestadium-don
  19-videos).
- **`sceMpegAddStrCallback` should replace** an existing callback for the same stream, not add a second
  one (Tobiichi FMV notes).
- **Hard-coded addresses in MPEG.cpp:** the inherited stub writes to another game's addresses
  (0x1717BC, 0x171800-0x171904, 0x1209F8). Audit them and remove them (battlestadium journal 009).
- **Yield loops:** collapse yields by a thread alone at its priority, then jump time to the next
  event (Metropolismania-PC STATUS item 13). Our host-time catch-up covers the second half.
- **Movie audio** goes through ADMA into SPU2, not only the ring callback (Tobiichi, socom).

## State at the end of 2026-11-24
- **Fork** branch `kessen2` at 190deb4 (not pushed): upstream e5636981, 7 upstream PRs (18 commits by
  their authors) and 10 commits of ours.
- **Toolkit tests:** 459/459. Codex reviewed our fork commits in two rounds: "No issues found".
- **Game:** a 200-second unattended run boots, plays the KOEI logo movie to its end
  (`sceMpegIsEnd` = 1), reopens the stream and plays the opening movie continuously, with a
  different full picture at every 12-second sample.
  - 59.95 VBlank/s.
  - No missing-target jumps, dropped callbacks or arena errors in the log.
- **Not verified:**
  - sound (nobody has listened);
  - what follows the opening movie (it is longer than 200 s; the title screen needs Start);
  - controller input;
  - the 113 swappable overlays, which are not recompiled yet. Anything past the title screen that
    loads `sopen`, `politact`, `warconf` or an effect overlay will stop there.
- **Next, in order:**
  1. Known-blockers survey for input and pad (libpad/PADMAN), movie audio (ADMA/SPU2) and the
     title screen. SOP §1 was updated today to require this before each new subsystem.
  2. A run with the user pressing Start to get past the movie.
  3. Overlay swapping: the design is in "Overlays: state of the toolkit" above. Start from
     Sinan-Karakaya 1d4c4dc1 "dispatch overlaid code" and upstream issue #438.

## First play session by the user (2026-11-24, late)
The user ran the build by hand, with screenshots every 5 s (`work/shots/play`, log `work/boot/play.log`).
- **Works:**
  - the KOEI logo and the opening movie, skippable with the pad;
  - the **title screen** renders correctly through the toolkit's GS: title art, translucent text boxes,
    font, button icons;
  - the memory-card check runs and reports no save data ("There is no Chronological data on the
    memory card ... Continue?");
  - input reaches the game through the HLE libpad (`scePad*` are bound stubs);
  - Start begins a new game, and a third movie stream plays (CdStreamStart generation 3) and can be
    skipped.
- **Black screen after that movie.** `[guest-branch:missing-target] kind=DirectCall op=JAL
  source=0x641eb0 target=0x868a70`: app.bin calls into the 0x860000 overlay slot, which is not
  recompiled. Of the 111 overlays for that slot, only `sopen.bin` (index 4) has a function start at
  0x868A70, so the game had loaded **sopen**. This is the overlay blocker predicted in "Overlays:
  state of the toolkit".
- **No sound at all.** The toolkit has no SPU2 emulation.
  - `ps2xIOP` keeps the SPU2 register range (0x1F900000) as plain storage.
  - `ps2xRuntime/src/lib/ps2_audio.cpp` only plays VAG samples for one specific HLE sound-driver
    profile.
  - Kessen runs the real LIBSD, MODHSYN and KOEISND modules on the IOP, so its voices are written to
    SPU2 registers that nothing mixes.
  - It needs an SPU2 core. Leads for the survey: upstream forks sp00nznet `pr/iop-devices`
    (c1b51425 SPU2 auto-DMA) and Sinan-Karakaya (SPU2 input path tests); Play! `Source/iop/Iop_Spu2*`
    (BSD) and PCSX2 `pcsx2/SPU2` (GPL-3.0).
- **Log tip:** PowerShell's `*>` writes UTF-16. Convert before grepping:
  `iconv -f UTF-16LE -t UTF-8 play.log`.

## Overlay swapping (built 2026-11-24/25)
**Survey first** (SOP §1). Two PS2Recomp game projects had already solved MWo3 overlays:
- Sinan-Karakaya/DQ8-Recompiled and victor-takai/rogue-galaxy-recomp. Each overlay gets its own
  recompiler run and its own function table, and the runtime asks a host resolver for addresses the
  resident table does not have (Sinan-Karakaya/PS2Recomp 1d4c4dc1).
- Upstream issue #438 is still an RFC with no replies. Its prototype (Tzeentchnet 4301048, by drako)
  gives the recompiler `symbol_prefix`, `table_register_function` and `table_end_min`.

**What we built**
- **Fork (0caa98f):**
  - the prototype commit cherry-picked;
  - `PS2Runtime::setOverlayResolver` (ours, smaller than the FunctionRegion design);
  - a register-function set may omit the ELF entry point.
- **`tools/py/make_overlay_sets.py`**, per overlay:
  1. Analysis ELF = boot + app.bin + the overlay.
  2. Ghidra export, about a minute each, cached with a manifest.
  3. Keep the rows inside the overlay's **code part** only.
  4. Run ps2_recomp with prefix `ovlNNN_` into `generated/ovl/NNN`.
  - `--jobs N` runs sets in parallel.
- **MWo3 header, corrected:** +0x0C is the size of the code part (header included) and +0x10 the size
  of the data part.
  - Resident code calls fixed slot addresses (0x868A70, 0x860660, 0x868940, 0x860080 ...), so Ghidra
    makes a "function" there in every overlay, code or not.
  - In the first full run 31 of 113 sets failed with 43,105 unhandled instructions. Every one was
    in a data part and none in a code part.
  - With the filter: **113 sets, 32,827 functions, 0 errors.**
- **`app/overlay_manager.cpp`:** on each lookup the resolver reads the MWo3 header in guest memory at
  the slot base (magic, index at +4, load address at +8) and uses that overlay's table.
  - There is no loader hook, so nothing can get out of step.
  - It is safe because the game loads an overlay with one synchronous sceCdRead, and the runtime
    stores guest addresses, never host function pointers.
- **Loader:** resident 0x142AF0(a0 = MWo3 index) loads an overlay. The scene state machine at
  0x641DB0 loads one and then calls a fixed entry in the slot.
- **`tools/py/merge_resident_csv.py`:** resident functions that only overlays refer to were missing
  (`missing-target source=0x868f78 target=0x148590`). The resident list now gains:
  - the rows the overlay analyses found inside resident code areas;
  - gap-filled unreferenced code.
  - The added rows are listed in `work/recomp/resident-added-rows.csv`.
- **Scripted input:** `--input "t:button ..."` in game time (VBlank count / 59.94).

**Result with sets 2-6:** the game ran past "new game" through sopen -> politact -> sopen -> evs ->
warconf -> efbase (77,322 overlay lookups, 7 switches) and stopped at effect overlay #105
(efevtt01), not generated at that point. All 113 are generated now.

**Codex review of the overlay code:** 10 points.
- **Fixed:** manifests for cached sets; the Size column after clamping; duplicate indices; the
  registry includes validated sets only; a report of added resident rows; a header load-address
  check.
- **Not bugs here, with reasons recorded in the code:** torn header (single synchronous read);
  stale function pointers (none stored); the time-critical lookup path (77k lookups in 150 s).

## New toolkit base, sound, first battle (2026-11-25)
**Why:** our base (upstream e5636981) had no SPU2, so the game was silent. Upstream main ccc1655f
(PR #359, a 91-commit squash) adds register-level SPU2 with host audio, real IPU emulation, a
multithreaded GS and many fixes we had cherry-picked. Picking only its SPU2 commits conflicted in
5 files, so the fork moved onto upstream main instead (branch `kessen2-next`).

**What was carried over** (all local, never pushed): ISO 9660 lookup, vsync callback arguments,
function-log switch and CD extent checks, the runtime-private arena, MPEG stream types, PR #376,
PR #412 (5 commits), the toIPU drain and NoData round, review fixes, the recompiler's
`symbol_prefix` prototype, the overlay resolver and scripted pad input. Dropped as already
upstream: #410, #328, #332, #331/#336, sceCdReadIOPm, the sceGsSetDefDBuffDc layout.
- **IPU ownership (de35345):** upstream's IPU takes every toIPU transfer. With the libmpeg HLE
  decoding on the host it gets no commands, so `sceMpegCreate` marks the channel as owned by the
  host decoder and our drain keeps completing the transfers.
- **Host-time catch-up (67618dd):** re-implemented on upstream's `advanceGuestCycles` /
  `flushIopCycles` split.
- **Upstream main is red on its own CI** (run 45496408310): MSVC fails on GCC attributes in two GS
  files, GCC and Clang on a missing `<cstring>` in a test. Fixed in the fork (86ff0e1).
  ps2x_tests: 536 of 536.
- The Ghidra export script changed only in its stub-name table. The overlay step uses only the
  CSV, so its cache is now keyed on the script without that table and the 113 exports were kept.

**Results on the new base**
- Sound: the logo and opening movies and the battle produce stereo audio (checked from
  `PS2X_AUDIO_CAPTURE` with `tools/py/wav_levels.py`: lag-1 autocorrelation 0.98 to 0.99, no clipping).
- Speed: game logic runs about 10 times faster (20 main-loop passes per second where the old base
  did 2); host catch-up fell from about 90% of cycles to about 5%.
- The scripted run (`--input "4:cross*580 4.5:start*29"`) reaches the first battle in about 25 s.
  The old stop after the story movie (black screen, movie threads spinning) did not come back.

**MWo3 header, corrected again:** the size at +0x0C is not the exact end of the code. In 43 of 113
overlays the last function runs past load + size, by up to 0x34 bytes; nothing code-like lies
more than 0x40 past it and the data starts at load + size + 0x40.

**Function discovery in overlays: four gaps, all found at the first battle, all closed statically**
| Stop | Cause | Rule added to `make_overlay_sets.py` |
|---|---|---|
| `target=0x813540` (efbase) | last function cut at the declared size | `CODE_TAIL = 0x40` |
| `target=0x860664` (efevtt01) | caller ended on the `jal`, return address without entry | `ret_ADDR` rows (23 rows, 15 overlays) |
| `target=0x8601e0` (efevtt01) | function reached only through a pointer, in no row | gap fill like the resident set (178 rows, 49 overlays); a chunk may flow into the next row; one printable word is not text |
| `target=0x7f1a20` (efbase) | function folded into the row before it | `fn_ADDR` rows after each return; `ptr_ADDR` rows for pointers in the overlay's data |
A set is now redone when its rows change (the manifest records a hash of them).
**Open:** the resident set has two folded function starts (0x10CFCC, 0x603DE0) not yet added.

**First battle (opening event, efevtt01):** runs without missing targets for 5 minutes, with sound.
Open problems there: only terrain and shadows are drawn (no units, the dialog box is grey without
text), and it runs at about 17 VBlank/s.

**PCSX2:** allowed by the user since 2026-11-25, with their own BIOS dumps. Plan: `docs/pcsx2-plan.md`.

## VU1: speed and missing units (2026-11-25, evening)
**Measured first** (Codex and Gemini both asked for it): in the battle the GS thread is 85% idle
(`PS2X_GS_STATS=1`), `PS2X_GS_THREADS=14` and `PS2X_GS_ASYNC=0` change nothing, and one host thread
sits at 94% of a core (`work/thread_cpu.ps1`). A build with `-DK2_SYMBOLS=ON` sampled with lldb
(`work/lldb_sample.py`) puts about two thirds of that thread in the toolkit's `VU1Interpreter`
(`commitReadyPipelines`, exact FMAC flags). Everything outside movies ran at about 20 VBlank/s.

**Surveys** (research agents; `docs/surveys/`): other PS2Recomp projects hit the same wall and two
of them (KillzoneRecomp, battlestadium-don) replaced the interpreter with PCSX2's microVU built as
a library. Killzone's profile: about 70% of the game thread before, 8 to 10% after.

**What was done**
- Upstream PRs #312, #418, #306 (speed: about 20 to 24 VBlank/s), #305, #303, #437 cherry-picked.
  The first three did not bring the units back.
- Two limits lifted, each with a log line when hit: DMA source chains stopped silently after 4096
  tags (a Koei battle list in another project is about 25,000), and a VU1 program was cut off after
  65536 cycles.
- **microVU:** `external/kzvu` (vendored, GPL-3.0+) compiles PCSX2's VU sources from
  `external/pcsx2` (pinned commit, fetched by `tools/fetch-pcsx2.sh`). It built with our MSVC on
  the first try; its own test passes 1608 checks. `app/vu1_microvu.cpp` routes MSCAL/MSCNT and
  XGKICK through it; the fork lets the engine own VU1 memory. Settings follow PCSX2's defaults:
  the game database entry for SLUS-20275 has no VU clamp mode or VU fix, only the COP2 patch at
  0x16EFB0. `--vu1 interp` selects the old interpreter, `--vu1 pcsx2interp` PCSX2's.
- Ruled out: macro-mode stores to the VU1 register window (the Dynasty Warriors 2 "black models"
  bug). The generated code has no VLQI/VSQI/VILWR/VISWR at all.

**Measured in the first battle** (same scripted run, 90 s, same build, `--vu1` A/B):
| | VBlank/s in battle | main-loop passes/s | picture |
|---|---|---|---|
| toolkit interpreter, old 4096-tag cap (before) | about 20 to 24 | 5 to 7 | terrain and shadows only |
| toolkit interpreter, cap lifted (`--vu1 interp`) | 3.9 | 1.3 | complete |
| PCSX2 microVU, cap lifted (default) | 30 to 33 | 9 to 12 | complete |
- The log line `[dma] longest chain so far: 36486 tags` settles the missing units: the battle's
  display list is about nine times the old cap, so nine tenths of each frame was never sent.
  With the cap gone the units, textures and HUD draw (Liu Bei, troop count, the balance bar).
- microVU ran 8.4 million programs (2.39 billion VU cycles, 8.4 million XGKICKs) in 90 s with no
  budget stop and no JIT cache reset, about 7.7 times the interpreter's rate on the same list.
- The renderer now has real work: about 486,000 primitives per second (13,000 before) and the GS
  thread is 68% busy. The battle is at half speed; the next profile decides between the game
  thread and the renderer.

## PCSX2 hardware GS (`--gs pcsx2`, 2026-11-25, night)
**Why:** with microVU in place the first battle ran at about 30 VBlank/s. Profiling showed the game
thread waiting about 40% of the time in the CPU GS backend's Submit and its GS thread about 70%
busy on roughly 480,000 small textured triangles a second; 4, 8 or 14 raster threads changed
nothing. Surveys (`docs/surveys/renderer-research-*-2026-11-25.md`): KillzoneRecomp,
battlestadium-don and urban-reign-recomp all moved to PCSX2's GS as a library. PCSX2's game
database has no GS fixes for SLUS-20275.

**Gate first: does the game read GS memory back?** kzgs cannot return VRAM. The fork now logs
every local-to-host transfer (`[gs] local-to-host transfer`, on TRXDIR=1; `[gs] local-to-host
read` when bytes reach the guest) and every VIF1 DMA with DIR=0 (`[gs] VIF1 DMA to memory`). The
scripted run (logo movie, title, map, opening event, first battle, 90 s) logged **none**. Only
this path was covered; later scenes are unchecked (the log lines stay in to catch them).

**What went in**
- `external/kzgs`: KillzoneRecomp's `ext/kzgs` (23bcab57, GPL-3.0+), vendored without `test/`.
  Two CMake changes (VENDORED.txt): its C sources in their own target (under the Visual Studio
  generator the C++-only forced include reached them), and OneCore.lib replaced by mincore +
  version (OneCore also exports user32's CloseWindow, which clashed with raylib's).
- `tools/fetch-pcsx2-deps.sh`: PCSX2's Windows dependency bundle (moving tag, pinned by SHA-256
  c74f3608..., 173,760,352 bytes) into `external/kzgs/deps`. `tools/fetch-pcsx2.sh` widens the
  PCSX2 sparse checkout (xbyak, imgui, lzma, cpuinfo, d3d12memalloc, vulkan, winwil,
  winpixeventruntime, simpleini) and no longer deletes an existing checkout.
- kzgs built standalone with its own test (Ninja, `tools/vsenv.bat`, `work/kzgs-test-build.bat`):
  **PASS, 46 checks, 0 failures** (D3D11, 2x upscale, ring stress, self-contained packets, D3D12
  switch) on the RTX 4070 SUPER.
- Fork, `runtime/ps2_host_gs.h` (re-implemented after KillzoneRecomp patches 0002/0012, not
  applied): the GIF arbiter forwards each drained packet with its PATH; `GS::writeRegister`
  forwards the HLE GS stubs' direct register writes (sceGsSwapDBuffDc, PutDrawEnv, the clear) as
  A+D packets; VBlankStart calls the host; the present loop takes the host's frame; the native GIF
  fast paths are off while a host is attached. In exclusive mode the CPU GS only sees packets that
  write SIGNAL/FINISH/LABEL. With no hook nothing changes. ps2x_tests 541/541 (one new test).
- `app/gs_pcsx2.cpp`, `--gs cpu|pcsx2` (default cpu): kzgs opened surfaceless, D3D11,
  `vertexShaderExpand=false`, half-pixel offset and native scaling off (PCSX2 defaults; kzgs's
  defaults are Killzone's fixes), self-contained packets. Privileged registers copied into the
  GSPrivRegSet layout at each VBlank, with the NTSC SMODE1/SYNCV values when unset (our HLE
  sceGsResetGraph never writes them). A frame is presented only when packets or display registers
  changed, with the non-blocking `kzgsVsyncTry`. The raylib window reads the newest frame back
  (`kzgsReadback`, about 1.1 ms), so movies, `--shots-dir` and the debug UI work unchanged.
  `K2_GS_RENDERER=d3d12|vulkan|sw`, `K2_GS_UPSCALE=N`, `K2_GS_KEEP_CPU=1` for experiments.
- FP rounding mode: kzgs runs PCSX2's GS on its own thread and the producer calls do no floating
  point, so the battlestadium-don lesson (reset MXCSR around GS calls) does not apply here.

**Measured** (same build, `--seconds 90 --input "4:cross*580 4.5:start*29"`, one run each):
| | VBlank/s in battle | main-loop passes/s in battle | whole run | picture |
|---|---|---|---|---|
| `--gs cpu` | 30 to 35 | 9 to 12.5 | 37.8 VBlank/s, 11.4 passes/s | complete |
| `--gs pcsx2` | **60** | **16 to 27** | 60.0 VBlank/s, 19.4 passes/s | complete, same as CPU |
- pcsx2 run: 5402 VBlanks, 2025 presented, 0 skipped because the GS was busy; 16.5 million PATH1
  packets (XGKICK), 1.26 million PATH2, 44,551 PATH3.
- Screenshots: `work/gsab/{cpu,pcsx2}/shots`, side by side in `work/gsab/sheet.png`. Logo movie,
  title, map ("Battle of Xu"), the battle with units and HUD, dialog boxes with text and the
  officer portrait all look right with PCSX2's GS. The `caught_up` share stays about 50% in both
  runs (host-time catch-up); why the main loop runs 16 to 27 passes at a full 60 VBlank/s is the
  next question (a guess, not measured: the game's own frame pacing or the EE side).

**Open:** only one run each (no ABBA); later scenes and the "minor graphical errors in magic
attacks" an old PCSX2 wiki note mentions are unchecked; kzgs's DLL staging copies PCSX2's
libpng/libwebp/jpeg62/zstd next to the exe, where the FFmpeg runtime also has DLLs of those names
(movies played, but the two sets should be checked before a release); the CPU renderer stays the
default until the user has looked at the new one.

## New Game: loud beep and freeze in the story movie (2026-11-25, night) [fixed]
**Symptom (user, with `--gs pcsx2`):** after New Game the story movie starts, a loud steady tone
begins and the picture freezes. Scripted runs never saw it: they press X every second to the end
and so skip this movie. Repro: `--input "4:cross*86 4.5:start*4"` (X each second, Start only at
the beginning) freezes at 13.3 s of game time with either renderer. So it was not the renderer.

**How it was found** (each step cleared one layer; cheapest first):
1. Debugger on the frozen process (`lldb -p PID -b -o "thread backtrace all"`): both GS threads
   idle; the game thread inside an IOP RPC handler that waits on an IOP event flag.
2. A report on such waits (`[iop:wait]`, fork f5af978): KOEISND.IRX waits for bit 0x100000 of its
   event flag 3, gives up after a second of IOP time, and is called again, for ever.
3. PCSX2's SPU2 swapped in (`--spu2 pcsx2`, kzspu2): the same freeze at the same moment. Two
   independent SPU2s agreeing cleared the sound chip.
4. KOEISND decompiled locally (`tools/irx-decompile.sh`, output in `work/`): the stuck call is its
   "push stream data" request. The game sends up to 0x1000 bytes of movie audio; when the driver's
   ring is full the request waits until the SPU2 interrupt handler has uploaded half a buffer.
   The stream plays on core 1 voices 22/23 from two half buffers with an IRQ address ping-pong.
5. `PS2X_SPU2_IRQ_LOG=1`: the second half buffer ends in blocks with flags 0xFF/0x1F/0x0B, so
   each voice loops on one block (the tone) and never reaches the IRQ address (the freeze).
6. `PS2X_SIF_ADPCM_CHECK` on the data as the game hands it to the IOP: already wrong on the EE
   side. From stream offset 0x1FB0 the ADPCM block headers sit 11 bytes into each block.
7. `PS2X_MPEG_AUDIO_LOG=1`: this movie carries its audio in 4 KB packets (PES length 0xFFA,
   private stream 1, sub-stream FF A1 = ADPCM), four of them in the first 32 KB. The game's audio
   buffer holds 8 KB.

**Cause:** the libmpeg HLE ignored the stream callbacks' answer. `sceMpegDemuxPssRing` reported
all 32 KB as processed and queued the callbacks for later. libmpeg calls them in stream order
inside the demux call, and a callback that returns 0 ("no room") stops it: only the bytes before
that packet count as processed and the game offers the packet again. With the answer ignored, the
third and fourth audio packets were lost and the stream lost its block alignment.

**Fix (fork ba0dc7e):** the demux stops in front of each packet that has stream callbacks, runs
them as guest invocations of the calling thread, and feeds or erases the packet only when all
accepted it; a refusal hands the packet and the rest of that call back. One upstream test encoded
the old "queued outside NoData" behaviour and was changed; a new test covers a refusal.
ps2x_tests 542/542.

**Verified** (60 s runs, movie left to play): no freeze with `--gs cpu` and `--gs pcsx2`; the
movie plays through (galaxy, armillary sphere, calligraphy, palace); 9 refusals handled; the
captured audio has moving levels, identical between the two renderers, where it was a constant
tone before. The regular scripted run to the first battle is unchanged (60 VBlank/s with
`--gs pcsx2`). The user reported a second beep in the encampment scene before the first battle:
not re-checked by ear yet.

**PCSX2's SPU2 kept as an option:** `--spu2 pcsx2` (`external/kzspu2`, `app/spu2_pcsx2.cpp`, fork
hook `ps2x/iop/iop_host_spu2.h`, 7f8983c). Its own test passes; in the game it plays the logo
and story movies like the toolkit's SPU2 (it has reverb, noise and AutoDMA input, which the
toolkit's lacks). Default stays `toolkit`. Use it as a second opinion on sound bugs.

**Open:** an RPC handler's wait that gives up still returns as if it had succeeded
(`waitOutsideThread`); Codex suggested returning an error (`work/codex-hang/result.md`). Not
changed: nothing needs it now and the report line shows when it happens. A packet that straddles
two demux calls is still taken in part by the HLE (its callback then points at ring bytes the game
may have refilled); Kessen II's packs are sector aligned, so it cannot happen here.

## Black screen after the opening movie (2026-11-25, late) [fixed]
**Symptom (user):** watched the whole intro; instead of the title screen the picture stayed black.
Not caused by the refusal fix above: nobody had let that movie play to its end on this base.

**How it was found**
- The frozen game, attached once (`lldb -p`; a second attach fails on Windows): the game thread
  loops between the HLE's `sceMpegGetPicture` and the game's NoData callback.
- The game's movie player, decompiled from the existing Ghidra project
  (`tools/ghidra/DumpFunctions.java`, output in `work/`):
  - read thread 0x1B33A0: counts the bytes the demux reports; when the file is done it appends
    its own sequence end code to its video input ring (0x1B5998) and waits for
    "ring empty and no pictures held" (0x1B5A60) or for the decode thread to finish;
  - decode thread 0x1B5C38: leaves its loop when `sceMpegIsEnd` is true. Both `sceMpegIsEnd`
    (0x108968, `*mp->sys`) and `sceMpegIsRefBuffEmpty` (0x108978, `mp->sys[1] == 0`) are the
    game's own copies; an earlier note here called 0x108978 "IsEnd", which was wrong;
  - NoData callback 0x1B5F68: yields, feeds whole 2048-byte blocks of the ring to the IPU, and
    always returns 1.
- `PS2X_MPEG_END_LOG=1` and `--probe` on those functions, intro played to its end (200 s run):
  the logo movie ends on its program end code; the opening movie has a video sequence end
  code 12 KB before its end and **no program end code**, and the game stops reading at its own
  file size, so the producer's end is never seen. 4469 pictures served, then 1.9 million NoData
  calls in 30 s. The ring was empty, but `mp->sys[1]` was not 0: `sceMpegCreate` cleared only
  word 0, and the second movie's work area had been used in between.

**Fix (fork ea0c55b):** the HLE ends a stream at the video sequence end code (found also when
split over two packets): the decoder is flushed there, and when the last picture is fetched
`mp->sys[0]` is set, as libmpeg does. `mp->sys[1]` follows the decoded pictures not yet fetched.
`sceMpegCreate` clears words 1 and 2. ps2x_tests 543/543.

**Verified** (no input, `--gs pcsx2`): logo movie (150 pictures) and opening movie (4470, one more
than before: the true last frame) end, the title screen follows, and after idling the attract
movie starts. The story movie after New Game (384.7 s, with a
program end code) plays to its end too: 11,543 pictures, then the "Battle of Xu" title and the map
scene (overlay code running, 5 switches). Pressing Start during it skips to the map as before.
Scripts: `work/movie-end.sh <seconds> [args]`; the New Game path needs
`--input "4:cross*86 4.5:start*7"` (Start presses must stop before the movie starts at about 11 s:
with `start*4` the title is sometimes missed, with `start*10` the movie is skipped).

**Still open in that code:** `sceMpegCreate` and `sceMpegReset` write to fixed addresses of the
game the stub was decompiled from (0x1717BC, 0x171800 to 0x171820, 0x171904). In Kessen II those
lie inside a function's code (FUN_001717a0), which is never run from memory here, so nothing
breaks; they should still go.

## First play session by the user: two blockers in the tutorial battle (2026-11-25, late; work 2026-11-26)
The user played from boot with `--gs pcsx2` for about 16 minutes: logo, intro, title, New Game,
story movie, map, into the tutorial battle. Log: `work/play.log`.

**1. Lock on a black screen when the tutorial's second part loads (fixed in the rows, in-game check pending).**
- Log: `[overlay] slot 0x860000 now holds #106 (efevtt02.bin)`, then
  `[guest-branch:missing-target] kind=DirectJump ... target=0x860664 pc=0x860664 ra=0x8605d8`.
- In efevtt02 the address 0x860660 is the delay slot of a `beqz` at 0x86065C, in the middle of a
  function. Our rows cut the function there: resident code calls the fixed slot address 0x860660
  in other overlays, so Ghidra makes a "function" at it in every overlay. The first half then
  ends on the branch, and its not-taken path, 0x860664, has no entry.
- This is a class, not one address. A scan of the current rows of all sets (direct branch and `j`
  targets that leave their row and are not a row start; the not-taken address when a row ends
  between a branch and its delay slot) finds **37 such targets in 49 overlays**, and 75 rows that
  start in a delay slot. Examples: efikki 0x8605CC/0x860664/0x868944/0x868A74, efevt13 and
  efevt18 0x860664, efevt14/16/23/32/39 0x860214, efbase 0x7F1AB4/0x7F1CC4/0x7F4474/0x807614.
- Fix to make in `tools/py/make_overlay_sets.py` (next session): (a) when a row starts in the
  delay slot of a conditional branch that belongs to the row before it, extend that row over it
  (one function again); (b) for every remaining direct target outside its row that is not a row
  start, add a `flow_ADDR` entry row, repeated until none is left; (c) the script asserts the
  end state: no such target in any set. Then regenerate the changed sets and rebuild. The same
  scan should be run once over the resident rows.

**2. Troops did not move in the tutorial's first part (left stick and d-pad): not reproduced in scripted runs.**
Buttons work (the user got through menus and dialogs with A = Cross and Start). Leads, cheapest
first, none checked:
- The COP2 timing patch PCSX2 applies to every region of this game is **not applied here**.
  At 0x16EFB0 the code is `vsub vf6,vf4,vf5; andi; vmove vf7,vf5; cfc2 v1,vi17; andi v1,0x20;
  beqz`: it tests a MAC flag bit of the result computed before the `vsub`. On hardware the
  `vsub`'s flags are not visible yet when `cfc2` runs; with instant flags (PCSX2 without its
  patch, and our recompiled COP2 if it sets flags at once) the test reads the wrong value.
  PCSX2's patch moves `cfc2` in front of the `vsub` (words 48438800, 4BE521AC, 30848000,
  4BE72B3C at 0x16EFB0..0x16EFBC). The function (entry_0016ef70) transforms a point and tests
  a sign; what breaks without the patch is not documented. Apply the same reorder through the
  recompiler config's `[patches] instructions` and look at the result.
- The pad the game sees: `ps2_pad.cpp` reports an analog pad (0x73) with stick bytes; whether the
  game asks for pressure mode (`scePadEnterPressMode`) or checks `scePadInfoMode`, and what the
  HLE answers, is unread. The `[padread]` log stops after 48 lines, so the play log does not show
  what the game received during the tutorial.
- A scripted run cannot yet tell the two apart: `--input` has no stick input.

### What was done (2026-11-26, overnight)
**Item 1, overlay rows.** `tools/py/row_flow.py` lists every way control leaves a row the way the
emitter does it (branch, `j` and call targets; branch + 8 when a row ends between a conditional
branch and its delay slot, where the emitter synthesises the slot and publishes the not-taken pc;
the row end when it falls through). `make_overlay_sets.py` gained three rules:
`delay_slot_joins` (a row ending on a conditional branch is extended over the row starting at its
delay slot; that row stays as an entry), `flow_entries` (a `flow_ADDR` row for every exit still
without an entry, iterated), and `check_exits` (runs on every invocation, also for sets that are up
to date, and fails the set if any exit is left or a row is empty or unaligned).
- Before: 47 such exits in 25 sets (31 not-taken paths, 13 branches, 2 fall-throughs, 1 call) and
  73 rows starting in a delay slot. After: none in all 113 sets (33,167 rows and 94,000 exits
  checked); the 46 delay-slot rows left follow unconditional transfers or calls.
- efevtt02: `entry_0086065c` now runs 0x86065C-0x8606D8, so 0x860664 is a label inside it.
- Resident rows, scanned once (`work/scan_resident.py`, 34,219 rows): one exit,
  `entry_0010cf68` (4 bytes, a `beqz` whose delay slot starts the next row), not-taken 0x10CF70
  has no entry. It lies inside `FUN_0010cf18`, so only entry through the small rows would hit
  it. Not fixed (it needs a resident regeneration rule); nothing has hit it.
- Not yet run through the tutorial's second part in game: a scripted run cannot get there (see
  below). The user's next play-through is the check.

**Item 2, pad.** `PS2X_PAD_LOG=1` (fork 169809c) shows the game opens both ports, reads
`scePadInfoMode`, then `scePadSetMainMode(1, lock 3)` and reads in analog mode 0x73. Scripted
sticks (`--input "40:lup/4"`) reach the status buffer (`ly=00`, `lx=ff`) and **move the unit**:
in a run with the left stick held the view goes forward and turns and the troops march (dust),
in a control run with no stick input the frames at the same times are identical. The d-pad bits
reach the buffer too. After the march the tutorial asks for Square (opens the Battle Map), then
pages of Cross dialogs, then a map step the scripts did not solve, so overlay 106 never loaded in
a scripted run (four runs, up to 420 s, no `missing-target` line).
- So on the build of 2026-11-26 the stick works in scripted input. The user's run used the build
  of 2026-11-25, and a real Xbox pad through raylib. Next check: the user plays with
  `PS2X_PAD_LOG=1` and the log shows whether their stick bytes reach the buffer.

**VU0 MAC flags (found while chasing item 2).** Our recompiler's macro-mode COP2 ops never set
`vu0_mac_flags`: `cfc2 vi17` read 0 for ever, with or without PCSX2's reorder. Only three places
in the game read vi17: 0x16EFBC (entry_0016ef70, PCSX2's patched function: after the reorder it
tests the Z sign of the second transformed point) and 0x199CCC (in FUN_00198440, which also calls
0x16EF70 during battle, once per unit and frame). Fork e42ab63 sets Z and S for the fields an FMAC
op writes (no O/U, no status flag, flags at once), with a test; `make_recomp_config.py` applies
PCSX2's reorder at 0x16EFB0-0x16EFBC (`PATCHES`, original words checked against the ELF). No
visible change in the scripted runs; it is correct behaviour now rather than a proven fix.
- Codex reviewed it and flagged reads after a write to vf0; the generator does not protect vf0
  (a write overwrites the constant register), but no macro op in this game writes vf0 (0 of
  7,832), so neither problem applies here. A fork follow-up: ignore writes to vf0.

## Second play session (2026-11-26, 04:23-04:56): numbers missing after the battle, then a lock

The user played the build of 01:40 (`--gs pcsx2`, `PS2X_PAD_LOG=1`) through both parts of the
tutorial: no overlay `missing-target`, and the pad log shows their real stick changing `lx`/`ly`.
Both blockers above are closed by that run. After the battle:
- two messages lost their numbers: "Liu Bei's forces have increased from / to /" and "... supplies
  have increased from / to =/" (screenshots `work/snap-forces.png`, `work/snap-supplies.png`);
- then the game locked: `[guest-branch:missing-target] DirectJump target=0x81408140`, which is two
  Shift-JIS full-width spaces, so a return address had been overwritten by text. All guest threads
  were waiting (lldb stacks in `work/lock-supplies-bt.txt`, 0.1 core busy).

**Cause of the missing numbers.** The post-battle code (0x5A5CA0 ff.) calls
`func_13E710(1, 4, old, new)`, a variadic message fetcher, and then `sprintf(0x675A00, msg)`. The
fetcher's formatter (0x13E750) handles its own `%d`: it counts the digits with a divide by 10, then
writes each digit as `'0' + value / pow(10.0, n)`, using libgcc soft-float (`litodp`, `dptoli`) and
libm `pow`. `pow@0x11C038` and `fabs@0x11B198` were bound by the analyzer to the toolkit's handlers,
which read floats from $f12/$f14 and answer in $f0. The game's versions are double versions, and on
the EE a double is software floating point in one 64-bit GPR (a0, a1, result in v0). So every power
of ten was garbage, and so was every digit: '=' is '0' + 13.
- Fix: `make_recomp_config.py` `UNBIND` removes both bindings, so the game's own `pow` and `fabs` are
  recompiled like the rest of its double maths. The script checks the end state (no handler bound at
  either address, both are function starts in the Ghidra CSV).
- The lock is very likely the same bug: a digit byte of 0x80 or more is the lead byte of a two-byte
  Shift-JIS character, which swallows the next byte and can step over the terminator, so the text
  code runs on past its buffer. Not proven; the in-game check is the next play-through.
- The other bound libm routines are float versions (`__kernel_sinf`, `__kernel_cosf`,
  `__ieee754_rem_pio2f`), where the FPU registers are right.

**Other changes from this session.**
- `PS2X_ENABLE_AGRESSIVE_LOGS` is now OFF (CMakeLists.txt, forced): it printed two lines per
  `sceSifSetDma` call, many per frame in battle, which the user saw during slowdowns and sound
  hiccups. The `[iop:wait]` and `missing-target` reports do not depend on it.
- `PS2X_SPRINTF_LOG=1` (fork) logs each host `sprintf`: caller, arguments, format bytes, result.
- `--record FILE` / `--replay FILE` (`app/input_record.cpp`, fork `PSPadBackend::setInputHook`):
  record port 0's controller changes by VBlank count, replay them, then hand the controller back. A
  test file (`work/replay-test.txt`) took the game from boot into the tutorial in 80 s.
- `PS2X_RAM_DUMP=<file>` writes EE RAM at exit (local reading only: game data).
- `[kzgs] OSD [HashCacheOverflow]`: PCSX2's own guard. Past 1 GB of hashed textures it clears the
  texture cache once and switches to partial preloading (GSRendererHW.cpp), as it does for PCSX2
  players. Left alone unless the slowdowns remain with the logs off.
- Still open: port 1 reports the same pad as port 0 (`readState` ignores the port); the resident
  latent exit at 0x10CF70; ignoring writes to vf0.

## Survey update 2026-11-29: upstream PRs and ps-recomp
**Upstream ran-j/PS2Recomp.** Main has not moved since our base ccc1655f. Open PRs we lack:
- #443 (PSLLH/PSRLH/PSRAH use sa & 15): not needed. Every halfword shift in our generated code
  uses a count of 1, 2 or 15.
- #444 (VCALLMSR starts at CMSAR0): not needed. The game has no VCALLMSR (no `vi[27]` in the
  generated code).
- #415 (the final branch's delay slot when the next function starts there): already in our base
  (merged with #359, `ps2_recompiler.cpp` `endsInBranch`). `work/scan/delay_slot_scan.py` found 56
  such rows: 1 resident, 55 in 33 overlay sets, mostly at the slot entries 0x860660, 0x864D34 and
  0x860210. The generated code holds the real delay slot for the ones checked (ovl002 0x7F8990
  `addiu sp`, ovl006 0x860660).
- Kept in reserve, no symptom yet: #411 (GS FINISH/SIGNAL interrupt), #413 (invocation stacks out
  of game RAM), #419 (MADR after DMA), #436 (JALR fallback entries).

**plaught-armor/ps-recomp** (GPL-3.0, read from its LICENSE file; Odin, PS1 and PS2, created
2026-10-25, active; no binaries, nothing run). It is a separate framework, not a PS2Recomp fork,
so we have no code to merge. Ideas worth having, all written fresh:
- Deterministic replay: guest threads are coroutines on one host thread, driven by the console's
  frame count, so a replay of the same session (same disc, settings and starting saves) takes the
  same input on the same frames (`core/record.odin`, `core/coroutine*.odin`). Its rollback netplay
  depends on that. This is the design answer to our drift in real-time battles, whose likely cause
  is our runtime's host threads (GS, IOP, audio).
- Rollback and save states: per-frame records with written-page tracking (`core/rollback*.odin`,
  `core/snap*.odin`). A model for the phase-2 fingerprints and for save states.
- Interpreter fallback plus "learned code": code the converter could not see (loaded at run time)
  runs in the interpreter, is recorded, and is compiled natively on the next run (`core/learn.odin`,
  `ps2/interp*.odin`). It is the safety net we deferred for overlay missing targets.
- `tools/hle_scan`: lists the Sony calls a disc makes and which ones the HLE serves (compare with
  our host-coverage audit).
- Tzeentchnet (PRs #436/#437, the overlay prototype for #438) built a Windows port of Macross on it.

**spimdisasm cross-check (2026-11-29).** splat (ethteck/splat, MIT) is a splitter for matching
decompilations; we don't need it. Its disassembler spimdisasm 1.42.4 (MIT, in D:\Tools\spimdisasm)
was run over the resident code and all 113 overlays as a second opinion on function starts
(`work/scan/spim_starts.py`, output local). It found 1,800 starts in app.bin and 8 to 516 per
overlay, every one already a row of ours (0 starts of its own, and none inside a row). Without
symbols it only splits at `jal` targets, so it sees far fewer functions than Ghidra plus our rules.
Result: no new boundary leads; the gaps that crashed us (pointer-only and cross-overlay targets)
are invisible to it as well.

## Movies: aspect and AI upscaling (2026-12-01)
- **On the disc:** 85 MPEG-2 program streams inside LINKDATA.ANS and LINKDATA.CNS (no PSS files). Each opens with a
  pack + system header at a sector start; packs are 16 KB apart. 84 are 640x352 at 30 fps (16:9-ish, letterboxed by the
  game in its 640x448 frame), the KOEI logo is 640x448. The game's `sceCdStStart` LBN is exactly a stream's first
  sector (7 of 7 checked in logs), so a movie is named by its start LBN. FFmpeg's PS demuxer reads them fine.
- **Survey** (Sonnet subagent, web only): no public recomp, decomp or emulator swaps in upscaled movies at run time
  (community mods re-encode files; PCSX2 texture replacement skips FMV); Crimson Skies PC (our own) is the reference.
  PS2Recomp movie PRs worth knowing: #344 (interlaced FRAME/FIELD presentation), #178 (host-fed CD-stream ES), #175
  (GetPicture pacing), #414 (IsEnd at PSS program end), #345/#324 (IPU core). Real-ESRGAN v0.2.5.0's Windows zip has
  no GitHub digest: we pin our own SHA-256 (same as Crimson Skies).
- **Movie aspect:** `movies = 4:3` (default, pillarbox) or `zoom` (fork `ps2SetDisplayCrop`: the 4:3 frame fills the
  width, top and bottom cut; at 16:9 that removes just the letterbox bars). `stretch` is gone and reads as 4:3.
- **Sharper movies** ("AI movies" in names; the AI recipe was replaced 2026-12-09, see plan.md item 5):
  `--make-ai-movies` (`app/ai_movies.cpp`) scans the ISO for the streams and filters each with the ffmpeg.exe of the
  LGPL FFmpeg package the runtime already ships (weak deblock, Lanczos x2, CAS 0.6), then
  encodes `h264_mf` 8M into `movies\ai\<lbn>.mp4` (temp + rename; `done.txt` only when all succeed). In game
  (`app/ai_movies_play.cpp`) the MP4 is decoded ahead on a thread; the fork's `ps2MpegLastPicture` (picture number
  from PTS) picks candidates and a 48x27 brightness grid against the presented frame (`ps2PresentedFrame`) confirms
  the match, else the original stays. Sound and timing stay the game's.
- **Made and tested 2026-12-01:** all 85 movies, 216,842 frames, 5.5 GB, 2 h 23 min on the user's PC (18:02-20:25).
  Play test (user approved): opening movie 5,574 of 5,575 presented frames upscaled, logo 176 of 180, zoom and 4:3
  both fine. Fast motion (the opening's horse charge) looks softer, from the MPEG source and the model; accepted.

## Upscaling seams on the title screen (2026-12-01)
- Symptom: above 1x, the title screen showed a grey bottom row (3x) and seams between background tiles (2x/4x/6x).
- Method: one 30 s run recorded a GS trace (`K2_GS_TRACE`, kzgs_replay's KZ_GS_TRACE format: `{1 GIF | 2 vsync, path |
  field, size}` + data); `kzgs_replay` (built with `-DKZGS_BUILD_TOOLS=ON`) replayed it offline per setting in about 2 s each,
  and `work/seams/metric.py` measured the bottom row and 1-pixel column/row outliers.
- Result at 3x: off, HPO 1/2/3/5, native scaling 1/2, Align Sprite, Merge Sprite: unchanged (bottom row 192, columns 767/1535).
  HPO 4 (Native): bottom row fixed, columns reduced. Round Sprite Half or Full: both fixed at 2x, 3x, 4x and 6x, and the
  frames differ from the default only at sprite edges. Chosen: Round Sprite Half (`KzgsConfig::roundSprite`, added to our kzgs
  copy; `K2_GS_ROUND_SPRITE` overrides). `KZGS_GS_OPTS` now also takes `UserHacks_RoundSprite` and `UserHacks_TCOffsetX/Y`.
- The line under "PRESS START BUTTON" is present at native 1x too: game art, not upscaling.
- Not yet checked: whether `ai_movies_play.cpp` `moviesDrawEdgeMask` (one row past a 640x352 movie texture) is still needed.
