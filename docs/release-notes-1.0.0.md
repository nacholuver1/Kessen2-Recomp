**Kessen II PC 1.0.0.** Source and build instructions: https://github.com/nacholuver1/Kessen2-Recomp (tag `v1.0.0`; the zip was built from commit 9c5183a plus the manifest fix 8f2fd95 and the PS2Recomp fork commit a7e07ff; other later commits are documentation only).

First public release: Kessen II (PS2, 2001) as a native Windows program, statically recompiled from your own disc. Windows only.

- **Native, widescreen, sharp.** 16:9, 16:10, 21:9 or 32:9 with the HUD, map, march arrows and place names moved to match; 1x to 8x resolution (default 6x); FXAA or SMAA; 16x anisotropic filtering; gentle sharpening; finer 3D depth that stops armour flicker.
- **Battles at the game's own speed.** About 30 fps frames (profiling and timing fixes took battles from about 19 to about 28-30 game frames a second, with no stutter from late VBlanks), more soldiers kept in 3D (to 9,000 units, up to 70 models), and **Smooth 60**: in-between pictures for soldiers, generals and ships, so the picture is 60 per second while the game logic still runs at 30. Nothing moves faster than on the PS2.
- **Built on your PC from your disc.** The zip holds no game code: the first start translates the game with our recompiler and compiles it with the bundled Clang/LLD (about 4-5 minutes on 16 threads, about 2 GB of free disk, once). The result was checked byte for byte against the developer build, and the game ran with identical memory and speed.
- **Made on your PC from your disc:** HD textures (4x) and sharper movies (all 85) are off by default; sharp maps and place names come with the HD textures; the sharper battle HUD and smooth menu text are settings you can switch.
- **Sound.** PCSX2's sound chip emulation (reverb and noise), a fix for battle music that fell silent after a few fights, and fixed movie sound gaps.
- **Japanese voices** from your own Japanese disc (SLPM-65015): see the README.
- **Keyboard and mouse** as a controller, rebindable; Xbox or PlayStation button pictures; memory card backups at every start.
- **Launcher, updater, logs.** A launcher for every setting; the program checks GitHub for a newer release and asks before installing (SHA-256 checked, old files kept as `.old`, off with `check_updates = off`); every log starts with a block describing your PC, with no user or device names.
- **RecompLauncher** is supported (`recomplauncher.json`, optional Japanese disc input).

### Known issues
- The Meteor Shower attack has a short hitch at its end. It is the game's own work volume, not a stall, and not Smooth 60.
- Smooth 60 needs Direct3D 11 and costs some CPU in the heaviest battles; turn it off if a battle drops below 30.
- Windows 10/11 64-bit only. No Linux build: the toolkit path used here is Windows-only. Steam Deck/Proton is untested.
- The first start builds the game code (about 4-5 minutes on 16 threads, longer on fewer cores) and then reads the disc. The CPU must support AVX2 (the program says so and exits otherwise). Only the US disc (SLUS-20275) is accepted. A disc image path with characters outside your Windows code page works from this version on.
- The optional extras (movies about 15 minutes and 6 GB, textures and the HUD upscaler need a 45 MB download) take longer.
- Japanese voices have no English subtitles.
- The updater had only a short test.

### Downloads
- **Windows** (10/11, 64-bit, Direct3D 11): `Kessen2PC-1.0.0-Windows-x64.zip`

You need your own US Kessen II disc (SLUS-20275) as an `.iso`. This download contains no game data. Updating: the program (or RecompLauncher) offers new releases itself; your settings, saves and game files stay.

Tested on: **AMD Ryzen 7 5700X (8 cores, 16 threads), NVIDIA GeForce RTX 4070 SUPER, 32 GB RAM, Windows 11 (10.0.26300)**. VirusTotal (2026-12-12): `kessen2.exe` 0 of 68; `ps2_recomp.exe`, `ps2_analyzer.exe` 0 of 69; the official LLVM 23.1.6 `clang.exe` 0 of 68; its `lld-link.exe` 1 of 68 (Trapmine machine-learning score; Microsoft: undetected).

**AI-assisted:** the code was written by Claude (Anthropic's AI, via Claude Code), directed and play-tested by nacholuver1.

SHA-256: win64 zip **C0C7A2F7B70A51D6AC51818CA12ED5D79030880760EBD4CB22E108EC41C03D43** (package of 2026-12-12; repackaging changes it)
