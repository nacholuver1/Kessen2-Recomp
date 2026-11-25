# Third-party notices

## PS2Recomp
- Source: https://github.com/ran-j/PS2Recomp (fork: https://github.com/nacholuver1/PS2Recomp)
- License: GPL-3.0 (see external/PS2Recomp/LICENSE)
- Use: static recompiler and runtime, pinned as the submodule `external/PS2Recomp`.
- Our changes are kept as separate commits on the fork.

## Upstream pull requests carried in our fork
Since 2026-11-25 the fork branch `kessen2-next` is based on upstream main ccc1655f, which contains
PR #359 by Ethan Hurst (SPU2 and host audio, IPU, multithreaded GS, shared IOP arena) and
equivalents of #410, #328, #332, #331 and #336. On that branch we still carry **#412** and **#376**
(below), cherry-picked with `-x`, authors kept. The older branch `kessen2` carries all of the
following on upstream e5636981.
- **ran-j/PS2Recomp PR #410**, "Share one first-fit IOP memory pool between modules and
  AllocSysMemory", by Ethan Hurst (0xLeathery), GPL-3.0. Cherry-picked as 8 commits with the author
  kept (fork branch `kessen2`).
- **PR #412**, "Call the libmpeg NoData callback when GetPicture runs out of frames", by Ethan Hurst
  (5 commits).
- **PR #328** (flush EE timers and IOP service in 4096-cycle quanta), **#332** (cap VBlank pacing debt),
  **#331** and **#336** (GS stub arguments per the EE ABI; sceGsSetDefDBuff, sceGsSetDefDispEnv and
  sceGszbufaddr laid out like libgraph), by abilliontokens.
- **PR #376**, "sceMpegCreate: clear the end-of-stream word that sceMpegIsEnd reads", by Pablo
  (Lautreck).
- All of these are GPL-3.0 and were cherry-picked with `-x`, authors kept.

- **On `kessen2-next`, cherry-picked 2026-11-25 (still open upstream), authors kept:**
  - PR #312, "Fix VU1 EFU sub-opcode numbering", by Yan Moura (yanm1103);
  - PR #418, "VU1: JR and JALR read the current VI", by Noah Peterson;
  - PR #306, "VU1: skip commitReadyPipelines until the next entry is due", PR #305, "VU: don't
    hide a VI write in a taken branch's delay slot from the target", and PR #303, "Route all four
    VU memories through the special-address path", by Peter J De Sousa (VariableDeclared);
  - PR #437, "wrap VIF MPG uploads within micro memory", by Tzeentchnet.
  - PR #297, "Raise the DMA chain tag limit and warn when it is hit", by Peter J De Sousa: it no
    longer applies to main, so the same change was re-applied by hand (fork d3f001d).

## PCSX2 VU engine (microVU) through kzvu
- **kzvu** (`external/kzvu`): PCSX2's VU1 execution as a static library, by drakolordx7, from
  https://github.com/drakolordx7/KillzoneRecomp (`ext/kzvu`, commit 23bcab57, 2026-11-16).
  Licence: GPL-3.0+ (its README; `external/kzvu/LICENSE-GPL-3.0`). Copied unmodified, without its
  `test` folder. See `external/kzvu/VENDORED.txt`.
- **PCSX2** (https://github.com/PCSX2/pcsx2, GPL-3.0+): kzvu compiles PCSX2's VU sources
  (microVU, the VU interpreter, the x86 emitter and part of `common`) and its bundled fmt and
  fast_float, unmodified, from commit 646df006 (2026-09-28). The source is fetched by
  `tools/fetch-pcsx2.sh` into `external/pcsx2` and is not committed here. The executable contains
  PCSX2 code, which is one more reason this project is GPL-3.0.
- The hook into the runtime (`app/vu1_microvu.cpp`, fork `PS2Memory::setExternalVu1Memory`) follows
  the integration sketch in kzvu's README; dvilelaf/battlestadium-don (`src/vubridge`) showed the
  same approach working in a second project.

## Studied, not copied
- **PCSX2** (https://github.com/PCSX2/pcsx2, GPL-3.0+): used as the reference for correct behaviour.
  Game database notes on the Kessen II COP2 patch.
- **creativeprofit22/kessen2** (https://github.com/creativeprofit22/kessen2, GPL-3.0-or-later): an
  independent PS2Recomp project on the same game. Its public bring-up notes were read for leads; any
  idea we use is credited here with the matching commit.
- **Play!** (https://github.com/jpd002/Play-, BSD-2-Clause style): reference for IOP module HLE.
- **ps2sdk** (https://github.com/ps2dev/ps2sdk, AFL-2.0): reference for Sony library behaviour.
- **vs-sr-dev/pc-dynastywarriors2** (MIT, own runtime): notes on a Koei battle's display list
  length (about 25,000 DMA tags) and on VU1; led us to the 4096-tag chain cap.
- **Scotho/socom-unzipped** HAZARDS notes: the VU1 cycle budget cutting programs off.
- **sp00nznet/reo** (`docs/mwo3-overlay-format.md`): an independent description of the MWo3 overlay header.
- **Other PS2Recomp game projects** whose public notes gave leads (no code taken): Scotho/socom-unzipped,
  dvilelaf/battlestadium-don, jjmhalew/RampageRE, YYOzcan/Tobiichi-Port, koaque/Metropolismania-PC,
  Destinity13/TimeSplitters-2-Native-Recomp.
