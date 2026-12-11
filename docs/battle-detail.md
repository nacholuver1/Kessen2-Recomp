# Battle detail and draw distance (2026-12-04)

Investigation only: no change to the game or the renderer. PCSX2 was launched twice, with the user's go-ahead, for the
upscale trial below.

## Status: notes only, nothing to be built (user, 2026-12-04)

Keep these findings for later. Do not start any of the options below without the user's go-ahead.

## Switch found (2026-12-10, static reading and the wide snapshot; not yet run)

The user asked to find it. Nothing is changed in the game yet.

- **Per-soldier record:** 0x1C0 bytes, 50 per unit (unit block 0x5790 bytes, array at 0x6B2780; count at +0x5788 of the
  block). Position at +0x30, visible flag +0x78, **camera distance +0x7C** (copied from +0x10C). In the wide snapshot
  every picture soldier reads 6,074 or more.
- **The switch:** in the resident soldier draw loop, the instructions at **0x1466B0/0x1466B4** load 6000.0 (0x45BB8000;
  **0x1466A4**, a `lui` in a branch delay slot, is the one normal soldiers use: that branch skips 0x1466B0 and lands on
  0x1466B4, so all three must change). Distance below it calls 0x1468E0 (3D), else 0x149CF0 (picture). Record
  byte +0x1B8 == 2 forces distance 0, so those are always 3D.
- **Emulator test (2026-12-10):** with only 0x1466B0/B4 changed, the threshold became 6004 and the wide view came out
  identical (33 3D soldiers, none beyond 5,931). With 0x1466A4 included (patched into a copy of the save state, no
  cheat file): the 3D list went from 33 to **89**, out to 8,955 units. The far pictures carry **no weapons** (no bows,
  quivers or spears) and are blurry; the 3D soldiers show them and cast ground shadows. Looks only: speed in the port
  is not measured. Comparison: `work/lod/zoom-6000-left-9000-right.png` (game data, never commit).
- **A second 6000** at 0x1715A0/0x1715A4 reads the same distance (0x171540, calls 0x1717A0 with 1 or 0). Its role is
  not yet confirmed; it probably has to move together with the first.
- For 9,000.0 the words are `lui 0x460C` (0x3C02460C, was 0x3C0245BB) and `ori 0xA000` (0x3442A000, was
  0x34428000).
- **The 1,800 swap** (detailed figure or normal soldier model) is `lui 0x44E1` at 0x145324 and 0x14562C, on the same
  field. Leave it alone.
- **3D list size:** 0x1468E0 adds to a list at 0x26B650, 12 bytes an entry, count at 0x26CDC8, with no check. The space
  up to the next variables holds 500 entries, which is 10 units of 50 soldiers.
- **Frame drawing buffers:** 1.5 MB each, two of them (docs/plan.md, Ghidra reading of 0x14D6E0; not measured here).
  The wide view used about 480 KB and one 3D soldier costs about 4 KB, so 89 3D soldiers come to about 0.7 MB. A close,
  crowded view with several hundred soldiers within 9,000 has not been checked and could be much heavier.
- **Test scripts:** `work/soldrec*.py` (records), `work/lodscan.py`, `work/lodread.py`, `work/dis.py`, `work/bufuse.py`.

### Test build in the port (2026-12-10 20:30; not yet run)

The recompiler config (`make_recomp_config.py` PATCHES) now loads the constant from guest word 0x000F0000, written at
start by `app/soldier_distance.h`: 6000 by default, `K2_SOLDIER_DISTANCE=9000` for the test (6000 to 9000 accepted).
Only five generated files changed; they match a fresh recompile. Codex reviewed it ("no findings" after one fix: a file
left uncopied). Previous exe: `out/kessen2-before-lod/`. Still open: speed, buffer use in big battles, and a player
setting.

#### First speed check (2026-12-10 20:32-20:45; `sh work/lod/ab.sh`, one run each)

Ru Nan tutorial replay (`runan-play4.rec`, 360 s, 4x, 16:9), 165 s from the battle start in each:

| Switch distance | VBlank/s | game fps | slow frames | underruns | VU1 worker busy, mean / max |
|---|---|---|---|---|---|
| 6,000 | 59.98 | 30.0 | 0 | 0 | 27.2% / 33.1% |
| 9,000 | 60.00 | 30.0 | 0 | 0 | 26.1% / 33.6% |

Both stayed on course and showed no glitches in the sampled screenshots. At exit the 9,000 run listed 88 3D soldiers,
out to 8,542 units, so the setting works in the port. The load is about the same in both, so **this battle does not
strain it**: not checked are a crowded or zoomed-out battle, the 60 fps pictures option, and 6x resolution.

#### Player setting (2026-12-10 20:47; built, not yet launched)

`far_soldiers = on|off` (default off = 6,000; on = 9,000): launcher Graphics row "Far Soldiers", `--far-soldiers`,
`recomplauncher.json`. `K2_SOLDIER_DISTANCE` still overrides it for tests. Codex reviewed. Waiting on: the user's look
in a big battle.

#### Second limit: a 3D budget of 50 points (found 2026-12-10 from the user's F9 captures, 21:26-21:30)

Inside the distance limit the game still draws only some soldiers as models. `FUN_00147100` walks the sorted 3D list
(nearest first), adds 1.6 per model (1.2 for the `+0x1B8 == 1` kind) plus 0.8 if flagged `+0x78`, and stops when the
total (`0x6B25B4`, starting at `0x6B25B8 + 0x6B25BC`) reaches the budget float at `0x6B25B0` (50.0 in the captures),
or after 70 models (`0x14712C`/`0x147138`; stack array holds 72, slot table at `0x26CE10` exactly 70: the first-soldier descriptors start at `0x26DF90`). The rest of the
list is drawn as pictures (`0x149890`). Models actually drawn (byte `0x26E210`): 21 of 85 listed (close-up), 19 of 64,
39 of 145. So "3D list 88" in the 9,000 replay above was the list, not models drawn.
Candidate change (not made): read the budget from our own guest word (`0x147188` / `0x147190`) and raise it to about
170 (70 models), which needs no stack or table change. Frame time at 70 models is unmeasured.
Codex checked this independently (2026-12-10, `work/lod/cx/answer.md`): same two gates, same counts. Model pools in
`0x147330` are also 70 slots each, so keep the 70 cap. With the cap as the guard, the budget can simply be high (500);
170 can fall short because each unit's first soldier (`0x1469E0`) spends part of it.

#### Budget lifted with `far_soldiers`, now on by default (2026-12-10 21:47; built, not launched)

The user asked for it. `far_soldiers = on`: 9,000 distance, and the three per-soldier costs `FUN_00147100` reads
(patched at `0x14714C`-`0x14716C` to load guest words `0x000F0004/8/C`) are zero, so only the 70-model cap is left.
Off: the game's costs, bit for bit. The game's own budget at `0x6B25B0` (50 or 100) is never written. Player mode sets
`K2_FAR_SOLDIERS`; test mode stays as the game unless it is set (stock baseline for replays). Only two generated files
changed (`FUN_00147100`, `entry_0014713c`). Codex: two findings (test-mode baseline, fixed; the 10-slot type-8 model
pool), then none. Unverified: the type-8 pool has no check of its own (no type 8 in 81 captures); the 1.5 MB packet
buffers and frame time with 70 models in a crowded battle.

## Your last battle could not be used

The 18:26-18:29 battle left no graphics capture, input recording or screenshots. Its log
(`out/kessen2/Release/logs/kessen2.log`) shows load (VU1 programs and GS packets per second), not geometry.

## What was used instead

Three PCSX2 save states: two from the Ru Nan tutorial battle (2026-11-29 and 11-30) and a zoomed-out one the user
made on 2026-12-04 ("wide", Zhang Fei against Cao Ren). They hold the PS2's
memory, including the list of what is drawn in the frame and the models.

| Snapshot | View | Soldiers drawn | Unit strength on screen |
|---|---|---|---|
| "clash" | close, archers fighting | 38 | 5650 / 6122 |
| "far" | wider, one formation | 56, plus 2 officers | 6490 |
| "wide" | zoomed far out, several formations | 34 models + 386 pictures, 4 officers | 6720 / 10265 |

This is the original game in PCSX2. The port runs the same game code, but this was not re-checked in the port.

## Findings

**Correction (same day, from a third, zoomed-out snapshot):** the first version of this file said far soldiers are
not flat pictures. That held only for the two close snapshots (nothing past 5,400 units). Past about 6,000 units
they **are** flat pictures.

| Question | Answer | How sure |
|---|---|---|
| Do soldiers get simpler with distance? | **Yes, at about 6,000 units from the camera.** Nearer: the full 3D model. Farther: one flat, pre-drawn picture per soldier (plus one for a shield). | Measured: farthest 3D soldier 5,991, nearest picture 6,103 |
| Is there anything between? | No low-detail 3D soldier was seen: 19 soldier models are loaded (506-923 vertices); the only smaller one (183 vertices) is a shadow. | Measured |
| Officers and horses | 3D models at every distance seen (up to about 20,000). | Measured, 4 officers and 4 horses |
| Shadows | Under about 1,800 units: the full model. To about 6,000: a 183-vertex stand-in. Beyond: one flat 4-vertex quad. | Measured; the quad's role is read from its shape and count |
| How many figures are drawn? | The wide view had 34 3D soldiers, 386 pictures and 4 officers. Close views showed a few dozen (one unit of 6,490: 56 and 2 officers). | Measured. How many the game simulates one by one: not checked |
| Draw distance | No cut-off seen: pictures drawn out to about 21,800 units. Whether farther units in view are left out is **not known**. | Partly |
| Where is the 6,000 switch in the code? | **Not found.** A 6,000 in a small table (0x82CAB0) is read by an effect routine, not shown to be this switch. | - |
| Dust | About 2,700 small animated puffs (4 vertices each) in the wide view. | Measured |
| Terrain | One mesh per map square (20,000 units wide), drawn tens of thousands of units out. | Partly: the close frames only |
| Distant-texture shimmer | **Not measured** (needs moving pictures). The game samples nearest-pixel when a texture shrinks and uses no mipmaps (`TEX1` MXL=0, as in menus). | Settings measured, effect not |

### The far pictures

Eight sheets of pre-drawn soldiers and shields (many angles and animation frames), 256x256 or 512x512, **16 colours**
each. A soldier's picture cell is only some tens of pixels tall, a shield's about 11. They were decoded from the
snapshot for local viewing (`work/unused/imp-sheet.png`, game data, never commit).

### Shadow numbers (close snapshots)

| Snapshot | Near soldiers (model drawn twice: shadow, then body) | Far soldiers (body once, plus 183-vertex shadow) |
|---|---|---|
| clash | 24 | 14 |
| far | 3 | 53 (and both officers) |

The counts add up exactly: body draws = soldiers + near soldiers (62 = 38 + 24; 59 = 56 + 3). The shadow draws are
identified by their drawing state (no depth write, one shared texture), and the screenshots show body-shaped shadows
near and small ones far.

Vertex counts per model (strip vertices, summed over all pieces): soldiers 506-923, officers about 2,300-2,500,
horse 686 (its shadow 242), soldier shadow 183.

The 39% flat black vertices seen in the war council were **not** re-checked.

## Existing patches and codes

- PCSX2's shipped patches have only a widescreen patch for SLUS-20275 (one word at 0x156F84); its game database only
  a timing fix. The knowledge base has nothing on this game's detail levels.
- A web search found cheat codes (troops, supplies, technology) but nothing for draw distance, soldier counts or
  detail levels: [Almar's Guides](https://almarsguides.com/retro/walkthroughs/PS2/Games/KessenII/Codebreaker),
  [CheatCC](https://www.cheatcc.com/articles/kessen-2-cheats-codes-cheat-codes-walkthrough-guide-faq-unlockables-for-playstation-2-ps2-psx2/).
  Search results only; the pages were not opened.

## Recommendation, ranked

| # | What | Gain | Cost | Risk |
|---|---|---|---|---|
| 1 | Shimmer and picture eye test: the same wide battle view with `texture_filtering` at default and `forced` | Unknown until seen | None: existing setting | None. Effect on shrunk textures unverified |
| 2 | Sharper far pictures (AI upscale of the 8 sheets): **tried, not worth building** (see the trial below) | Barely visible | Medium: needs its own texture matching (see below) | Low |
| 3 | Option: push the 3D-to-picture distance out (for example 6,000 to 9,000) | The largest visible gain: real soldiers farther away | Find the switch first. Wide view: 54 more 3D soldiers at 9,000, 100 at 12,000, all 386 at 25,000, each about 500-900 vertices plus animation work on the game thread | High: speed in big battles, and the size of the game's draw lists and bone buffers is unknown |
| 4 | Option: full-model shadows at every 3D distance | Modest | Find the switch; about 26,000 more vertices in the "far" close snapshot. Not timed | Speed |
| - | More soldiers on the field | Large look change | Very high | Game logic, saves, balance |

For cost: in typical battle replays the VU1 worker used a median 23% (max 40%) of real time and the game thread about
14.5 ms of each 33 ms frame (`docs/performance-architecture.md`). Turning all 386 pictures into models would add
roughly 200,000-350,000 vertices to that frame, several times its soldier geometry, so it is not a realistic goal.

## Upscale trial (PCSX2, wide view, 2026-12-04)

The 8 sheets were upscaled 2x (`realesrgan-x4plus`, original colours put back) and loaded through PCSX2's texture
replacement. One run loaded the wide state with them on, then off, with screenshots at the same delays (internal
resolution 4778x2688).

- **It works:** the changed pixels are exactly the far soldiers and shields, nothing else.
- **The gain is very small:** 0.3% of pixels differ by more than 12 of 255 levels. Magnified 3x, the largest far
  pictures are slightly crisper; the smaller ones look the same.
- **A pack would be awkward:** each sheet was dumped under 3 to 14 different names. The dumps of one sheet differ only
  in the bottom rows, which hold leftover memory, so a lookup by the whole texture's hash misses unseen variants. The
  port would need to match on the used rows only.

Picture: `work/unused/pcsx2ab/shots/far-pictures-in-game.png` (game data, never commit).

## Cheap proof tests

- **Switch distance** (3 and 4): locate the code that chooses model, picture or shadow (not done; constants alone did
  not find it). Then change the value in a throwaway run, compare one wide view and read the `[perf:ee]` and
  `[perf:sync]` lines.

The zoomed-out snapshot used here: PCSX2 slot 2 (2026-12-04 18:44), card `Kessen2-battle.ps2`. `PCSX2.ini` still
points to that card (previous: `PCSX2.ini.before-battle`). The trial's texture settings were put back and its
replacement files removed; PCSX2's texture dumps remain in `textures\SLUS-20275\dumps`.

## If this is picked up again

**Sharper far pictures** (tried; parked)
- Scripts in `work/unused/`: `uppack.py` (upscales one picture per sheet and copies it to every dumped name; sheet
  palette hashes are listed in it), `ini_set.py` and `pcsx2-ab2.ps1` (the on/off run: slot 2, F11 toggles
  replacements, F8 screenshots), `dmask.py` (which pixels changed), `crop2.py` (comparison picture).
- Results: `work/unused/upscale/pack/`, `work/unused/pcsx2ab/shots/`. A copy of the wide save state is in
  `work/unused/sstates-backup/`.
- The wide camera swings back within seconds of loading, so take screenshots within the first second.
- In the port: `kzgs` has PCSX2's replacement switches, off; sheets would have to be matched on their used rows.
- Not checked: shimmer in motion, the port itself.

**3D-to-picture distance** (the visible gain; not started)
- First find the code that picks model, picture or shadow (switch between 5,991 and 6,103 units). The 6,000 at
  0x82CAB0 is read by func 0x804C20, an effect routine, and is not shown to be it.
- Then one throwaway change and one wide-view comparison, with the `[perf:ee]` and `[perf:sync]` lines.
- Unknown: the size limits of the draw lists and bone buffers, and the speed cost in big battles.

## Method (for reuse)

A `.p2s` save state is a zip with zstd entries. EE RAM holds the VIF1 display lists, so draws can be counted without
a GS dump: CALL tags give the number of instances, the GIF tags inside the called chains give vertices, the 4-qword
matrix upload before each CALL gives the position, and the camera block gives the distance. Scripts in
`work/unused/` (local; they read game data): `p2s_extract.js`, `models.py`, `calls.py`, `pos.py`, `depth.py`,
`dist.py` (written by `sed` from `depth.py`), `state.py`, and for the wide snapshot `zoom_map.py`, `zoom_dist.py`,
`imp.py`, `tex.py` (decodes textures from the upload data still in RAM). The camera block's address (0x29946C) is specific to these
two snapshots.
