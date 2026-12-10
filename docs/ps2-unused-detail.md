# What the PS2 threw away, and what the PC port could use (survey, 2026-12-04)

Survey only at the time of writing. Afterwards the user asked for a `sound_engine` setting (see `docs/plan.md`).

**Update, same day:** item 1 below is acted on. PCSX2's SPU2 is now the player default (setting `sound_engine`);
the sections below describe the state before that.

## Short answer

The depth fraction behind the armour flicker (`fine_depth`) looks like the one real piece of "hidden detail" in the
graphics stream. Colours, texture coordinates, textures, movies and the frame buffer have nothing extra worth taking.
Three things are still worth doing, and none of them is a second `fine_depth`:

1. **Sound: our default sound chip does less than the PS2's.** No reverb, no noise voices, simpler resampling. This
   is something the port loses, not the PS2. A better engine is already built in behind a switch.
2. **Battles are unexamined.** Soldier detail levels, draw distance, shadows and distant-texture shimmer can only be
   judged from a battle recording, and we have none.
3. **AI textures**, if wanted: an enhancement (new detail invented), not recovered detail.

## Ranked

| # | Candidate | Is something there? | Expected gain | Cost / risk |
|---|---|---|---|---|
| 1 | Sound engine: reverb, noise, resampling | Yes (port side); whether the game uses reverb is unknown | Audible if it does | Low: switch exists. Speed and battle stability not checked |
| 2 | Battle LOD, soldier count, draw distance | Unknown | Possibly the largest visible gain | Proof test cheap; a change would be high (game logic and VU1/EE load) |
| 3 | AI texture pack | No hidden data; upscaling only | Visible at close-ups (council, portraits) | Medium; risk of the too-aggressive look rejected for movies |
| 4 | Mipmaps for distant textures | Game ships and uses none | Less shimmer far away, if it shimmers at 6x | Low to try the filter setting; medium to generate mipmaps |
| 5 | Sub-pixel vertex position (before the VU's 1/16-pixel rounding) | Lost inside VU1, not in the packet | Small: slightly steadier edges in slow camera moves | High: changes in microVU |
| 6 | Per-pixel lighting | Not checked | Smoother lighting | Very high: replaces VU1 programs; changes the look |
| - | Fraction bits of Z | Yes, done (`fine_depth`) | Flicker gone | Done |

## Graphics stream (GIF packets)

Measured with `work/unused/scan.py` on `work/council.trace` (1,818 vsyncs, 11.9 million 3D vertices) and
`work/banner.trace`.

| Field | Spare bits hold data? | Verdict |
|---|---|---|
| Z (packed XYZF2) | Yes, 94% of vertices | Used by `fine_depth` |
| Fog (F) fraction | 9.5% of vertices | Nothing visible to gain: fog is a smooth 8-bit blend |
| X, Y upper bits | Only in non-drawing vertices (ADC set) | Nothing. X/Y arrive already rounded to 1/16 pixel |
| Bits above Z | Only in non-drawing vertices | Nothing |
| S, T, Q (texture coordinates) | Full 32-bit floats | Nothing to do: PCSX2 already keeps them (`GIFPackedRegHandlerSTQ`) |
| Colour (RGBA) | Upper bits all zero | Nothing: VU1 has already made whole numbers 0-255 |
| UV | No spare bits set | Nothing |

"VU1 output memory before the XGKICK" is these same packet words, so it holds nothing more. Higher precision exists
only earlier, in VU1's float registers (rows 5 and 6 above).

## Lighting and colour

- Both frame buffers are 32-bit (CT32, 640x448). Dithering is off (`DTHE=0`) in every frame of both recordings.
- The only 16-bit buffer is depth (Z16S). No low-resolution effect buffers appear in these two recordings; battle
  effects (24 effect overlays) were not recorded.
- Some vertices are brighter than "normal" (about 8% above 128, which doubles a texture's brightness). The result
  still clips at white, as on PS2. An HDR path could keep the excess, but that changes the look. Not recommended.
- **Nothing extra here.**

## Textures

- On screen: 4-bit and 8-bit paletted textures, mostly 64x64 to 256x512, one 1024x512. Palettes are 32-bit, some
  16-bit (15-bit colour; the font and some 256x512 textures).
- On disc: 20 of the 25 largest textures uploaded in the war council were found byte-for-byte on the disc (all in
  `LINKDATA.BNS`); the other 5 partly (`work/unused/find_uploads.py`). The disc copy is what the PS2 drew.
- The 162 standard `TIM2` pictures on disc are 16-bit or small 8-bit, with one level each.
- No mipmaps: every `TEX1` write in both recordings has `MXL=0`. No larger copy was seen next to the matched
  textures. A larger master elsewhere in another format cannot be ruled out, but nothing points to one.
- **No higher-resolution source found.** Anything sharper has to be made by upscaling. `kzgs` already has PCSX2's
  texture dump and replacement switches (`dumpTextures`, `loadTextureReplacements`); the app does not set them.
- Distant textures: the game asks for nearest-pixel sampling when a texture shrinks. At 6x most textures are
  enlarged, so this may not matter. Check in a battle with `texture_filtering = forced`.

## Models, soldier detail, draw distance

- Models are in Koei's `TMD2` files: 4,391 in the archives, most under 32 KB, some far larger. The format was
  **not decoded**, so I cannot say whether each character has several detail levels.
- The two recordings are menus and a council scene: they say nothing about battle LOD, culling or how many soldiers
  are drawn versus simulated.
- In the council scene 39% of 3D vertices are flat, half-transparent black with no texture. Probably shadows; not
  confirmed.
- Risk if we change limits: the game's one host thread and VU1 are already the cost in big battles, and soldier
  counts are game logic (saves, balance, replays).

## Sound

- Disc sources (`work/unused/av.py`): 28 sound banks with 256 samples, about 22 at 11 kHz, 51 at 16 kHz, 172 at
  22 kHz and 11 at 44.1 kHz. The 85 movies carry 44.1 kHz stereo. The streamed music and voice files' rate was
  **not determined**. All are the disc's compressed samples; there is no higher-quality copy to switch to.
- Our default engine (`ps2xIOP/src/emulator/core/iop_spu2.cpp`) resamples each voice **linearly**; the PS2 uses a
  4-point Gaussian filter (as in PCSX2's `SPU2/Mixer.cpp`). It has **no reverb and no noise voices** (also noted in
  `docs/research.md`).
- PCSX2's SPU2 is already available with `--spu2 pcsx2`. Checked earlier only on the logo and story movies.
- A "better than PS2" option later: a higher-quality resampler (keeps a little more treble from 11-22 kHz samples).
  Small gain, changes the character of the sound; only worth it after the faithful version.

## Movies

- On disc: MPEG-2, 640x352 (a few 640x448), 30 fps, 3.5-4.5 Mbit/s.
- The port decodes them with FFmpeg to 32-bit RGBA with bilinear colour upsampling
  (`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`, from reading the code; not confirmed in a run for this game).
- **Nothing extra here.** Only filtering or upscaling (the AI movie work) can change them. Interlacing was not
  checked.

## What to try first

**Step 1: listen to the other sound engine** (5 minutes, no code). Play the same stretch with and without the
switch: a battle, a spell, a hall conversation. If echo or room sound appears, the default should change (after a
speed check and a stability run).

```powershell
Set-Location "D:\Kessen II"; & "D:\Kessen II\out\kessen2\Release\kessen2.exe" --spu2 pcsx2
```

It must be started from `D:\Kessen II` (as the desktop shortcut does), or it cannot find the disc image. This is a
normal player start (launcher and `kessen2.ini` settings apply; read from `app/main.cpp`).

**First listen (2026-12-04, user):** "I think the sound is better" with `--spu2 pcsx2`. From that run's log (about
60 s, only the last seconds in a heavy 3D scene): 60 VBlank/s and 30 game fps held; one audio underrun; dropped
audio frames in three bursts (2587 at the start, then 6206 and 154 near vsync 3000-3300), where the three previous
toolkit-engine logs show none. Not yet known whether the drops are audible, or how it behaves in a long battle.

**Step 2: record one battle moment** to answer the LOD, shadow and shimmer questions together. The cheapest form is
a few-frame GS dump in PCSX2 (Shift+F8, as for the council), once with the camera near the soldiers and once far.
The test: count vertices per soldier near and far (fewer far away = the game has detail levels, and the switching
distance can then be looked for), and see what disappears with distance. The port's `K2_GS_TRACE` records from
launch at roughly 20-40 MB per second, so it needs many GB to reach a battle.

AI textures (row 3) are a matter of taste; if wanted, start with a few council textures shown side by side before
building anything.

## Limits of this survey

- Two recordings (war council, banners). No battle, no battle effects.
- `TMD2` models and the streamed audio format were not decoded.
- No listening or in-game test.
- Scripts: `work/unused/` (local; they read game data and print only numbers).

## HD texture pack (built 2026-12-10, row 3 above)
- Disc containers, both 16-byte aligned: a 16-byte `ff ff 03|04` header (palette, then indices; 32-bit palettes are
  wrapped in upload packets) and a TEX0 + GIF IMAGE packet with the palette after the indices. Details in
  `app/hd_textures_disc.cpp`. 1,030 textures, about 940 MB, about 5 minutes on an RTX 4070 SUPER.
- Names verified against the renderer's own dumps: 92 identical, no pixel mismatches. Not on the disc as drawn (or not
  mapped): the soldier sprite sheets, 32-bit portraits, some map sheets, a few textures with a shared palette.
- Battle replay A/B (2026-12-10, `work/hd-ab.sh`, one run each, RTX 4070 SUPER, 6x): 30 fps and no slow frames both
  ways, video memory +40 MB average / +86 MB peak. Close-ups of people are sharper. **Defect: the battlefield grass loses
  its grain and turns flat green** (the upscaler treats it as noise). Shimmer in motion not judged.
  Fixed the same day: where under half the fine grain survives, the pack holds the original (89 of 1,030; grass kept
  16-23% before). Re-checked in the battle replay: the grass grain is back, 30 fps.
