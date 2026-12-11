# Kessen II PC

A native Windows port of **Kessen II** (Koei, PlayStation 2, 2001), made by statically recompiling the
game's executable with [PS2Recomp](https://github.com/ran-j/PS2Recomp) and a reimplemented runtime.

> **AI-assisted.** This project was written with Claude (Anthropic) as a coding assistant, with
> independent review by other AI tools and testing by a human. See "Credits".

**You need your own copy of the game.** This repository and its releases contain no game data: no disc
image, no executable, no assets, no generated game code. The program reads the US disc image
(SLUS-20275) that you dump from your own disc.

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

## Using it
1. Dump your own US Kessen II disc to an `.iso`.
2. Start `kessen2.exe` (or use [RecompLauncher](https://recomplauncher.com), which reads
   `recomplauncher.json`) and choose the `.iso`.
3. The first start builds what the game needs from the disc; this can take a while.

Everything stays in the program's folder (portable). Settings and logs are written there; send the log
file when you report a problem.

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
keyboard and mouse. Battles run at the game's own speed with steady 30 fps frames and an optional **Smooth 60**
that draws in-between pictures without speeding up the game logic. The full list, including how battles were made
fast and smooth, is in [docs/improvements.md](docs/improvements.md).

## Before and after
Left: the original PS2 game (1x resolution, 4:3, original textures, no filtering). Right: this port (8x resolution,
16:9 widescreen, HD textures, SMAA, sharpening). Both are screenshots from the same replay of the author's own game;
the HD textures are made on your PC from your own disc.

**War council**
![War council: original PS2 and this port](docs/images/before-after-council-1.jpg)
![War council, second scene: original PS2 and this port](docs/images/before-after-council-2.jpg)

**Portrait banner**
![Portrait: original PS2 and this port](docs/images/before-after-portrait-2.jpg)

## Known issues
See the release notes for the current list.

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
  optional upscaling steps (downloaded on your PC, not shipped).
- Written with Claude (Anthropic); reviewed with Codex.

Kessen II is a trademark of its owner. This project is not affiliated with Koei Tecmo.
