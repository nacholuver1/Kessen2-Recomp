# What this port changes from the original PS2 game

Everything below is a setting you can change (launcher or `kessen2.ini`), unless it says "always on".
Options that make new pictures or movies work from your own disc on your own PC; none of that is shipped.

## Picture
| Improvement | Original PS2 | This port |
|---|---|---|
| Resolution | 640x448 interlaced | 1x to 8x internal resolution (default 6x), Direct3D 11, 12 or Vulkan |
| Widescreen | 4:3 only | 16:9, 16:10, 21:9, 32:9 or auto. The 3D view is widened, the HUD, map, march arrows and place names are moved with it. Optional `wide_2d` keeps menus and portraits in shape |
| Anti-aliasing | none | FXAA or SMAA, plus the PS2's own edge anti-aliasing |
| Texture filtering | PS2 bilinear | up to 16x anisotropic filtering, or forced/nearest options |
| Sharpening | none | gentle contrast-adaptive sharpening |
| Armour and clothing flicker | z-fighting | finer 3D depth (16x more precision) removes it |
| Frame rate | 30 fps | "Smooth 60": an in-between picture for 60 on screen. Moving figures and ships are blended; the game itself still runs at 30, so nothing about its logic changes |
| Display | fixed | borderless, fullscreen or windowed, any resolution, vsync on/off, `present_new_only` for frame-generation tools such as Lossless Scaling |

## Textures, maps, movies (made on your PC from your disc, off by default)
| Improvement | What it does |
|---|---|
| HD textures | the game's textures upscaled 4x with Real-ESRGAN (45 MB download, a few minutes) |
| Sharp maps | each campaign map, its buildings and place-name sheets made whole at higher resolution |
| Sharper movies | all 85 movies upscaled (about 15 minutes, 6 GB of disk); the original keeps timing and sound |
| Movie shape | movies in 4:3 with bars, or "zoom" to fill the width |
| Battle HUD | lettering and numbers redrawn sharp; frames optionally upscaled with Real-ESRGAN |
| Menu font | dialog and prompt text redrawn sharp |
| Button pictures | PlayStation or Xbox button icons, picked automatically by controller |

## Battles
- More soldiers in 3D: up to 9,000 units (the game draws 6,000) and up to 70 soldier models at once (`far_soldiers`).
- No allocator hitches: the game's loop timing was adjusted (always on).

## Sound
- PCSX2's SPU2 emulation: the console's reverb and noise are present (the toolkit's own sound chip lacked them).
- Fixed battle music that fell silent after a few fights (the Zhou Yu flute: a leak in the sound processor's memory; always on).
- Japanese voices from your own Japanese disc (see the README).

## Controls and play
- Keyboard and mouse as a controller (the mouse can drive either stick; every key and button is rebindable). Controller rumble can be switched off.
- Fixed the map menu: Triangle had been mirroring port 1 onto port 2 (always on).
- Memory card: saved to `backups\` at each start, newest five kept (`card_backup`).
- Input record and replay (`--record`, `--replay`) for testing.
- F1 FPS counter, F12 screenshot, Alt+Enter window/fullscreen.

## Under the hood
- The game's code is statically recompiled to native x64 (no emulator for the CPU), the vector units run through PCSX2's microVU, and graphics through PCSX2's hardware renderer.
- A checked self-updater (SHA-256 verified), a launcher, portable folders.
