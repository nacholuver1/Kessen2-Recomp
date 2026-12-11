# What this port changes from the original PS2 game

Everything below is a setting you can change (launcher or `kessen2.ini`), unless it says "always on".
Options that make new pictures or movies work from your own disc on your own PC; none of that is shipped.

## Picture
| Improvement | Original PS2 | This port |
|---|---|---|
| Resolution | 640x448 interlaced | 1x to 8x internal resolution (default 6x), Direct3D 11 (Windows) |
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

## Battles at high frame rates, without speeding up the game
The game's logic is built around 30 steps a second. Running it faster makes everything move faster, so this port
keeps the game at its own speed and works on two things: making the 30 steps always arrive on time, and showing
more pictures between them.

**Making every 30 fps frame arrive on time** (the first recompiled battles ran at about 19 frames a second):
- Profiled the game thread and fixed the biggest costs one at a time, measured on the same replay each time:
  battles went from 19.4 to 27.5, then 28.4 game frames a second (memory-pool allocation, the VBlank backlog, loop cost).
- Long DMA sends made VBlanks arrive late and be re-anchored, which showed as stutter. A bounded VBlank backlog
  (up to 3 periods) now gives 60 VBlanks a second with no audio underruns in the replay we measured.
- Cheaper guest loop accounting (`ee_loop_cycles`), which removed the game's allocator hitches.
- Shorter freezes at the land-mine attack and before special moves, and a faster idle scheduler pass.
- The sound processor's poll loops are fast-forwarded when nothing changes; without that, 3D scenes ran at two thirds speed.
- Vector units run through PCSX2's microVU (VU1 on its own worker thread, VU0 too), and the graphics hand-over is multithreaded.
- Movie sound gaps fixed (the sound CPU's clock now follows the main CPU's) and the battle music that fell silent fixed.

**More pictures, same speed ("Smooth 60"):**
- The game still runs 30 logic steps a second. Between two real pictures the port draws an in-between picture:
  soldiers, generals and ships are blended from the two neighbouring frames' poses, with whole figures kept together
  so limbs never detach. Camera motion and ship bobbing come out smooth; nothing about game logic or timing changes.
- Checked offline before it was built (replay fidelity for one formation view, not proof that every in-between picture is right): an offline replay of the in-between method reproduced all 692 logged real frames
  byte for byte, and the in-betweens were judged against the real motion in videos and in play.
- Fixes along the way: stretched faces and hands, twitching ships (now blended), and a faster helper for heavy special attacks.
- Works with `present_new_only` and frame-generation tools such as Lossless Scaling if you prefer those.

**Tried and set aside:** running the game loop itself at 60 with scaled timers, animation and cloth. It worked in
places, but battles were mostly over budget and some scenes (a fade) read the frame-rate variables and went black.
The code stays in the tree behind switches, off by default.

**More soldiers in battle:** the game switches distant soldiers to flat pictures at 6,000 units; the port moves that to 9,000,
so more soldiers keep their weapons, shadows and animation (up to 70 soldier models at once).

**Known:** the Meteor Shower attack still has a short hitch at its end. It is the game's own work volume
(about 30 million guest cycles in one frame), not a stall and not Smooth 60.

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
