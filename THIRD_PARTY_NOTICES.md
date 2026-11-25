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

## Studied, not copied
- **PCSX2** (https://github.com/PCSX2/pcsx2, GPL-3.0+): used as the reference for correct behaviour.
  Game database notes on the Kessen II COP2 patch.
- **creativeprofit22/kessen2** (https://github.com/creativeprofit22/kessen2, GPL-3.0-or-later): an
  independent PS2Recomp project on the same game. Its public bring-up notes were read for leads; any
  idea we use is credited here with the matching commit.
- **Play!** (https://github.com/jpd002/Play-, BSD-2-Clause style): reference for IOP module HLE.
- **ps2sdk** (https://github.com/ps2dev/ps2sdk, AFL-2.0): reference for Sony library behaviour.
- **Other PS2Recomp game projects** whose public notes gave leads (no code taken): Scotho/socom-unzipped,
  dvilelaf/battlestadium-don, jjmhalew/RampageRE, YYOzcan/Tobiichi-Port, koaque/Metropolismania-PC,
  Destinity13/TimeSplitters-2-Native-Recomp.
