# Third-party notices

## PS2Recomp
- Source: https://github.com/ran-j/PS2Recomp (fork: https://github.com/nacholuver1/PS2Recomp)
- License: GPL-3.0 (see external/PS2Recomp/LICENSE)
- Use: static recompiler and runtime, pinned as the submodule `external/PS2Recomp`.
- Our changes are kept as separate commits on the fork.

## Upstream pull requests carried in our fork
- **ran-j/PS2Recomp PR #410**, "Share one first-fit IOP memory pool between modules and
  AllocSysMemory", by Ethan Hurst (0xLeathery), GPL-3.0. Cherry-picked as 8 commits with the author
  kept (fork branch `kessen2`).

## Studied, not copied
- **PCSX2** (https://github.com/PCSX2/pcsx2, GPL-3.0+): used as the reference for correct behaviour.
  Game database notes on the Kessen II COP2 patch.
- **creativeprofit22/kessen2** (https://github.com/creativeprofit22/kessen2, GPL-3.0-or-later): an
  independent PS2Recomp project on the same game. Its public bring-up notes were read for leads; any
  idea we use is credited here with the matching commit.
- **Play!** (https://github.com/jpd002/Play-, BSD-2-Clause style): reference for IOP module HLE.
- **ps2sdk** (https://github.com/ps2dev/ps2sdk, AFL-2.0): reference for Sony library behaviour.
