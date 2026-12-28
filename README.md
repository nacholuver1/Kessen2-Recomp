<p align="center">
  <img src="docs/banner.png" alt="Kessen II Recompiled" width="520">
</p>

# Kessen II PC

<a href="https://github.com/nacholuver1/Kessen2-Recomp/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/nacholuver1/Kessen2-Recomp/total?style=flat-square&label=downloads"></a> <a href="https://github.com/nacholuver1/Kessen2-Recomp/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/nacholuver1/Kessen2-Recomp?style=flat-square&label=release"></a> <img alt="Windows x64" src="https://img.shields.io/badge/Windows_x64-0078D6?style=flat-square"> <a href="LICENSE"><img alt="License: GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-blue?style=flat-square"></a>

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a> <a href="https://recompendium.com/en/recomp/kessen-ii/"><img alt="Recompendium status" src="https://recompendium.com/insignias/recomp/kessen-ii.svg"></a> <a href="https://quiverlauncher.com/apps/kessen-ii-kessen-ii-pc"><img alt="Available on Quiver Launcher" src="https://quiverlauncher.com/badges/available-on-quiver.png" height="48"></a> <a href="https://playported.com/ports/3687-kessen-ii/"><img alt="Listed on PlayPorted" src="https://playported.com/badge.svg" height="24"></a>

A native Windows port of **Kessen II** (Koei, PlayStation 2, 2001), made by statically recompiling the
game's executable with [PS2Recomp](https://github.com/ran-j/PS2Recomp) and a reimplemented runtime.

> **AI-assisted.** This project was written with Claude (Anthropic) as a coding assistant, with
> independent review by other AI tools and testing by a human. See "Credits".

**You need your own copy of the game.** This repository contains no game data: no disc image, no game
executable, no assets, no generated game code.

> **Status: released.** Download the Windows zip from the
> [Releases](https://github.com/nacholuver1/Kessen2-Recomp/releases/latest) page, or use RecompLauncher. It contains no game code:
> the game's code is translated to native code on **your own PC, from your own disc**, the first time you start it
> (as in our Crimson Skies PC port). The zip carries our recompiler and a compiler (Clang/LLD, Apache-2.0 with LLVM
> exception), and the program uses them with your disc image. You can also build everything yourself: see "Building".

## Features
- Runs the recompiled game natively, with the PS2's graphics, vector units and sound chip handled by
  code taken from PCSX2 (GPL-3.0+) through the KillzoneRecomp-derived libraries in `external/`.
- Widescreen with a repositioned HUD, map and place names.
- Optional, made on your own PC from your own disc, off by default:
  - sharper movies (Real-ESRGAN),
  - HD textures and sharper maps (Real-ESRGAN),
  - sharper battle HUD frames,
  - longer soldier draw distance in battles.
- Keyboard and mouse as a controller.
- Input record and replay for testing.

## Using it (the Windows zip)
1. Dump your own US Kessen II disc (SLUS-20275) to an `.iso`.
2. Start `kessen2.exe` (or use [RecompLauncher](https://recomplauncher.com), which reads
   `recomplauncher.json`) and choose the `.iso`. Windows 10/11 64-bit, a CPU with AVX2 (any since about 2015).
3. **The first start builds the game code from your disc.** A window shows progress and takes about **4 to 5
   minutes** on a 16-thread PC (longer on fewer cores; needs about 2 GB of free disk space). Nothing is downloaded:
   the compiler is in the zip. It happens once; later starts check the result in under a second. The program refuses
   any disc but the US release and says why. If the build fails, `logs\build-game-code.log` says where; send it with
   your report. `kessen2.exe --build-game-code --iso <file>` does the build without a window.
4. The game's boot program and sound modules are then read from the disc as before.

Everything stays in the program's folder (portable). Settings and logs are written there; send the log
file when you report a problem.

## Bringing a PS2 or PCSX2 save over
The port keeps its memory card as plain folders (`game\disc\mc0\BASLUS-20275DATA`), so a card image cannot just be
copied in. Use the launcher's **Import Save** row, or `kessen2.exe --import-card <file>`, with:
- a PCSX2 memory card (`.ps2`, `.mc2`, `.mcd`; 8 MB, with or without error-correction bytes), or a card dumped from a
  real PS2 in the same format; or
- a PSU export of the save (uLaunchELF, mymc). `.max`, `.cbs` and `.xps` files: convert to PSU first.

Only the **US** release's save (`BASLUS-20275...`) is read; a Japanese or European save is refused and the message
lists what the file holds. Close the game first. If your card already holds a save, nothing changes unless you confirm
(or add `--overwrite`); a verified copy of the memory card goes to `backups\` first. Credit for the format knowledge:
Ross Ridge's mymc (public domain) and PCSX2's card-format notes.

## Steam Deck and Linux (untested, experimental)
There is no native Linux build. The Windows zip may run on a Steam Deck through Proton, but **nobody has tried it yet**:
we have no Deck, so we cannot say it starts, how long the first-start build takes under Proton, or how fast it runs.
Reports are welcome (see below). What is prepared:
- The zip carries Microsoft's `d3dcompiler_47.dll` next to the exe. A sibling project's Deck players needed it
  (Proton's own copy gave a black screen there); whether it matters here is unknown.
- On a first start where Steam sets `SteamDeck=1`, the new `kessen2.ini` gets lighter picture settings: 2x resolution,
  Smooth 60 off, far soldiers off, battle HUD "sharp". On a PC with a Deck-like CPU (a 4-core limit, boost off) they
  cut the game thread's time per frame in battles by about 15 to 25%; that is not a Deck measurement. Change them in the launcher.
- The log starts with a block that names Steam Deck and the Proton version when it can tell, and the shader compiler
  it loaded. The updater and the HUD download need Windows' `curl.exe` and `tar.exe`, which Proton may not have; the
  program says so instead of failing silently.

To try it, as other recomp projects' Deck players do: extract the zip in Desktop Mode (Ark), add `kessen2.exe` to
Steam as a non-Steam game, force Proton Experimental (or the newest) under Compatibility, and start it in Gaming Mode.
Then open an issue with the **Steam Deck report** form and attach `logs\kessen2.log`.

## Japanese voices (optional)
You need your **own Japanese Kessen II disc** (Koei, PS2, product code **SLPM-65015**) next to the US one.
1. Dump the Japanese disc to an `.iso`, the same way as the US disc.
2. Put it in the same folder as the US image and name it **`Kessen II (Japan).iso`**. Or set its path:
   in `kessen2.ini` as `japanese_disc = D:\games\Kessen II (Japan).iso`, with `--japanese-iso <file>`, or, if you use
   RecompLauncher, in its optional "Japanese disc" row.
3. In the launcher choose **Voices: Japanese** (`voice = japanese`, or `--voice japanese`).
4. Check the match with `kessen2.exe --check-japanese-voice`: it compares every clip and says what is wrong.

Story movies, speeches and battle voices change; there are no English subtitles for the Japanese voices.
Only reads from your discs are used: nothing on either disc is changed or copied into the project.

## Improvements over the original
Widescreen, up to 8x resolution, more soldiers in battle, sharper maps, movies, textures and HUD, better sound,
keyboard and mouse. Battles run at the game's own speed at about 28-30 fps (the game's own 30, with occasional dips) and an optional **Smooth 60**
that draws in-between pictures without speeding up the game logic. The full list, including how battles were made
fast and smooth, is in [docs/improvements.md](docs/improvements.md).

## Known issues
Each release lists them in its notes on the [Releases](../../releases) page.

## Building
Needs Visual Studio 2022, CMake and the PS2Recomp toolchain. `sh tools/run-pipeline.sh` goes from the disc
image to the exe; `sh tools/fetch-pcsx2.sh` and `sh tools/fetch-pcsx2-deps.sh` fetch the PCSX2 sources
and dependencies (not committed). Read `CLAUDE.md` first: it lists the hard rules (no game data in
commits, never edit generated code).

## License
GPL-3.0 (see `LICENSE`), because PS2Recomp and the PCSX2-derived code are GPL. Third-party components
and credits: `THIRD_PARTY_NOTICES.md`.

## Credits
- [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j and its contributors (several upstream pull
  requests are carried in our fork; authors kept, see `THIRD_PARTY_NOTICES.md`).
- [PCSX2](https://pcsx2.net) (GS, microVU and SPU2 code), via KillzoneRecomp.
- [Real-ESRGAN ncnn Vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan) and FFmpeg for the
  optional upscaling steps (downloaded on your PC, not part of this repository).
- Written with Claude (Anthropic); code reviewed with Codex and challenged by another Claude model.

Kessen II is a trademark of its owner. This project is not affiliated with Koei Tecmo.
