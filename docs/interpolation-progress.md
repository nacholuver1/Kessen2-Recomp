# Interpolated 60 fps pictures: progress (source of truth)

Read this first; update it after every step. Background and early measurements: `interpolation-feasibility.md`.
Last updated: 2026-12-06. Newest: "Stage 4 result: T4" (after "Stage 4 counter run 6"): the offline VU1 replay is
byte-identical on all 692 logged frames (PASS), and the replay cost factor c is about 0.72 (0.75 corrected), in the
plan's middle band, so the next step is the user's call. Earlier: "Stage 4 plan" (end of the Figures section).

## Cross Roads (2026-12-05, 14:15): start here
**Decision point (user's direction):** three things kept separate.
1. **Current method (A):** `arm5` is the candidate (see "arm4 and arm5" below). Judge by motion videos and the user's eye;
   no more matching rules without end. Four-clip pass with videos started 2026-12-05 (`battle/run_arm5.sh`, logs
   `battle/pass_arm5_w*.log`); not yet reviewed; 9316 not diagnosed.
2. **VU1 identity (the main open question):** can the labels the port drops (CALL target, REF source addresses) follow a
   program run to its output packets, and so feed method A? Council logging run done: tracing passes, the experiment as
   a whole did not. Offline follow-up done; battle logging experiment designed, not run (see "Identity labels" below).
3. **External frame generation:** an experiment at most, never a requirement; the user rejects depending on a paid
   program. Free driver options not checked.
No larger architectural rewrite is authorized.

**Team meeting** (`work/interp/battle/team{3,4,5}-*`; opinions, not evidence):
- Path (A triangles, B matrices, C native 60, D external, E hold figure): Codex, OpenRouter, Groq put A first and keep C
  parked; Gemini says A is not the right path and ranks D, then E+A. Pictures are weak evidence in their hands (Groq and
  Gemini each described something the sheets do not show).
- Labels: Codex and Groq favour "A fed by labels" over more rules; OpenRouter said not in the input; Gemini 503.
- **Proposed test (reconciled, mine):** per MSCAL/MSCNT log run id, entry PC, TOP/ITOP, the chain byte ranges since the
  previous run with their source labels and UNPACK destinations; per XGKICK log packet id, run id, VU start address,
  size. A label from "latest run" alone is not accepted: a packet's data may come from an earlier run's VU memory, a run
  may kick several packets or none. Pass: every packet traced to known input ranges (inherited or unknown ones counted
  and shown); fail: any packet that can only be labelled by recency. Then, separately: do the labels pair the same mesh
  and figure in consecutive frames of a **moving** scene.
- Code facts: chain flattening is the toolkit's design (git blame, not our speed-ups); `onXgkick`
  (`app/vu1_microvu.cpp`) ignores `startQw` and is called from inside the program run (inferred for all kicks).

### Independent review of goal and paths (2026-12-05 15:50; Fable 5.2 + team meeting 6; opinions, nothing tested)
Files `work/interp/battle/team6-{brief,codex,gemini,groq,openrouter}.md`. Runs 1 and 2 of the matrix-watch logger were
**not started** (user: "not now").

**Own review (untested):**
1. Path A's battle faults share one root: identity and structure are recovered after VU1 has destroyed them (look-alike
   soldiers, clipping and sprite-frame changes, a held piece beside a moved one). Seven stacked rules, tuned and judged
   on the same four clips, mostly on stills; the automatic measures miss what the eye finds. Freeze it at `arm5`
   pending the user's eye; no further rules.
2. The goal lacks: a real-time budget (the Python blend takes about 14 s per game frame; never estimated), a stop rule,
   held-out clips, and a baseline (an image-space interpolator such as RIFE on the existing `r_orig` pictures).
3. The label work is framed too narrowly ("feed A"). If a node record's other matrix copy still holds the previous
   frame's matrix, the game itself keeps N-1 and N side by side for everything drawn through record matrices: no
   pairing. **Not checked.** Interpolating at the VU1 input and running VU1 again would make clipping self-consistent.
4. **New path, not examined before: camera-only reprojection.** Post-divide (x, y, z) of static geometry in two views
   are related by one 4x4 projective map T per frame pair. Move every vertex of frame N to the halfway camera; objects
   keep frame N's pose. No identity, pairing or rules; camera at 60, animation at 30. Also the better fallback for any
   object path: an unpaired piece moves with the camera instead of sticking at N. T can be fitted from confidently
   paired static draws in the existing traces (no run, no build).

**Team (all four answered):**
- Agree, all four: freeze A; the goal needs held-out clips, a time budget and a stop rule; **Run 2 (write traps) is not
  worth it now**, only if Run 1 leaves an important class that needs the writer. Element-wise matrix blending is
  unsafe in general (decompose: translation, rotation by quaternion, scale).
- Ranking: Codex, Groq, OpenRouter put camera-only reprojection first; Gemini puts reprojection + object interpolation
  where identity is certain first and VU1-input interpolation second. A as it is: last or near last for all.
- Cheapest next step: Codex and OpenRouter: camera-only reprojection on the four existing clips, video to the user.
  Groq: Run 1 with the sibling-copy check. Gemini: the sibling-copy check on existing logs (possible only if
  `id1.log.ram` was taken inside the logged window: not checked).
- Risks named for the sibling copy: stale or reused (pooled) records, both copies written before the draw, static
  palettes. For a second VU1 pass: persistent registers and data memory, TOPS double-buffering (hypotheses).
- Reprojection failure cases named: HUD and screen-space draws (must stay), sky and passes with another projection
  (shadows), depth precision, the strip at the screen edge. Cheap detection: fit residual per draw on static geometry.
- **Rejected:** Codex's "a homography only maps a plane" (true of a 2D map; with depth the map between two views'
  (x, y, z) is a 4x4 projective map, exact for static geometry: Gemini and OpenRouter agree). "Clipped polygons break
  it" (all of N's polygons move together; the real cost is the screen-edge strip). Groq's quality score and "<5 min
  run"; Groq's reading of free driver frame generation as a paid dependency.

**Proposed order (waiting for the user):** (1) camera-only reprojection on w1-w4, offline, video for the eye, with the
fit residual reported; (2) Run 1 with the sibling-copy check and the pairing marks already fixed; (3) Run 2 only if (2)
leaves a class that needs the writer; (4) image-space baseline if the user downloads the tool.

### Camera reprojection: is the information in the existing traces? (2026-12-05 16:50; offline, no run, no render)
**Question (user, before any implementation):** do the GS traces hold enough to reconstruct the camera change between
two game frames and to reproject frame N's geometry correctly?
Scripts in `work/interp/battle/`: `camfit.py` (map from paired draws), `camdiag.py`, `camground.py` (pairing-free check
on large polygons), `camground2.py` (map fitted from large polygons); logs `camfit_w*.log`, `camground*_w*.log`;
pictures `heat/cam3_*.png`. Seven frame pairs: w1 9362, 9400; w2 11311; w3 21487, 21570; w4 24896, 24930.
Model: for static geometry s*(x', y', 1) = M (x, y, 1, Q), M 3x4 (11 values), and Q' = k*Q/s.

**Verified:**
- **Depth is there for every vertex.** All vertices are XYZF. z is a straight line in Q: residual 1-2 z units median
  (relative 0.0001; p99 0.0003-0.011). Driving the map with z instead of Q costs 0.2-0.3 px median, p99 0.5 px.
- **Pairing cannot find the camera.** A RANSAC fit on paired draws finds the largest group that moves rigidly, which
  need not be the world. On w2 (camera at rest: ground texture offset 0.00 px) that map shifts the ground by 1.17 px
  median; on w3 and w4 it also leaves or makes ground error (2.6-5.6 px). **Rejected as the camera source.**
- **The large polygons give the camera without pairing.** A point on a large textured triangle of N is looked up in
  N-1 by its texture coordinate on the same draw state (linear equations on screen). Map fitted on half the samples,
  other half (560-970 samples per frame):

  | | w1 9362 | w1 9400 | w2 11311 | w3 21487 | w3 21570 | w4 24896 | w4 24930 |
  |---|---|---|---|---|---|---|---|
  | unmoved, median px | 2.27 | 2.06 | 0.00 | 0.66 | 0.82 | 8.17 | 11.07 |
  | plane map (8 values), within 0.5 px | 64.8% | 61.1% | 90.3% | 68.7% | 67.8% | 99.8% | 98.8% |
  | camera map (11 values), within 0.5 px | 95.8% | 96.9% | 90.3% | 97.1% | 98.1% | 99.8% | 98.8% |
  | ... within 1 px | 100% | 100% | 100% | 99.0% | 100% | 99.8% | 98.8% |
  | ... median px | 0.08 | 0.06 | 0.00 | 0.14 | 0.13 | 0.00 | 0.01 |
  | Q' predicted by the map, relative error median | 0.0003 | 0.0003 | 0 | 0.0006 | 0.0003 | 0.0000 | 0.0000 |

  In w1 and w3 the large polygons are two layers (ground state 11200/13504 and a second texture at very different
  depth), which is why the plane map fails there and the full map is determined. Q' is not used by the fit.
- **Flat ground leaves part of the map open.** In w4 the large polygons lie on one plane (Q off the plane 0.001-0.005
  relative), plane map = camera map, and the constant k comes out 1.027 and 0.766: the three values that say how
  things standing above the ground shift are not fixed by the ground there.
- Half step (square root of the 4x4 form), tested only with the paired-draw map on its own inliers, "N+1 moved half way
  to N-1 against the real N": within 0.5 px 95.9% (w3), 99.3% and 98.6% (w4; screen midpoint 54.7% on 24930, whose
  frames are 4 and 3 vsyncs apart), 62-66% (w1, same as the screen midpoint).

**Seen on two pictures only (`heat/cam3_w3_21487.png`, `cam3_w1_9400.png`):** small cloud pieces and the distant tree
line, which were not in the fit, follow the ground-fitted map; figures do not. Paired vertices of the other draws
within 0.5 px of that map: 6.6-7.6% (w1), 18% (w3), under 2% (w4), 37% (w2, camera at rest). That most of the rest
move by themselves is **inferred**, not shown.

**Not established:**
- Flat-ground frames: the off-ground part of the map. Named way: camera constants (focal lengths, centre) from frames
  with two depth layers, checked for agreement across frames, then the motion from the plane map. Untested.
- Untextured draws (16-37% of vertices) and textured vertices with Q <= 0 (6-13%): z is available, but that they use
  the same projection is not checked; what the Q <= 0 draws are is not known.
- HUD: these frames have no sprite primitives, yet the HUD is on screen, so it is drawn as triangles and must be
  told apart (it must not move). Not done.
- The half step with the ground-fitted map; the screen-edge strip; any rendered picture; more than seven frame pairs.

**Answer:** yes for depth and for the camera's effect on ground and sky (sub-pixel, no pairing); not yet for objects
above a flat ground, and three draw classes are unchecked. Nothing here says the result will look right in motion.

### Camera-only reprojection, five-step offline test (2026-12-05 evening; offline, no run, no render, no build)
Scripts in `work/interp/battle/`: `cammap.py` (module: one camera map per frame pair from the large textured polygons,
cached in `cam/<win>.json`; logs `cam/step1_w*.log`), `camconst.py` (constants, flat-ground completion), `cam/*.py`
(diagnostics: `texcal.py`, `texsolve.py`, `leavelayer.py`, `ksens.py`, `longbase.py`, `hud.py`, `diag_*.py`).
**Stopped at step 2** (stop rule: the constants disagree). Steps 4 and 5 not started; step 3 partly done. No videos.

**Step 1: camera map for every frame pair.** Mark fixed before the run: at least 95% of held-out samples within 0.5 px.
One fix made before the run counted: a draw's size is measured over its vertices with Q > 0 only (unchanged result).

| | w1 | w2 | w3 | w4 |
|---|---|---|---|---|
| pairs | 59 | 59 | 59 | 57 |
| pass the mark as fixed | 38 | **0** | 56 | 57 |
| held-out within 0.5 px, median (min) | 95.9% (69.3%) | 91.5% (89.7%) | 97.1% (92.9%) | 99.6% (97.7%) |
| same, without "moving layers", median (min) | 99.9% (85.4%) | 99.7% (98.8%) | 98.1% (96.0%) | 99.8% (98.9%) |
| pairs whose camera map = plane map (flat) | 0 | 29 | 0 | 57 |

- **Why frames fail (verified on samples):** w2 (camera at rest, ground unmoved 0.00 px): 8-11 sky draws in rows 8-56
  drift about -0.87 px per frame (clouds on the ground's texture page); every failing sample is in the top 64 px.
  w1: sky/cloud draws at the upper right drift 0.5-0.9 px (rows below 160 px: 0% misses); 9384>9382 (69.3%): five large
  moving draws in rows 216-440 (a large object in front). "Moving layer" = a draw with at least 10 samples and at least
  10% of them off the final map (or at least 3 and half); the final map is refitted without them. This second number is
  for diagnosis; the mark as fixed is the headline.
- **Not explained:** w1 9318>9316 (89.5% without moving layers), 9350>9348 (85.4%), 9386>9384 (90.8%); w3 21489, 21543,
  21547 fail the mark (92.9-94.4%) but pass without moving layers (97.8-99.3%).
- No cut in any clip (every pair has 1,100-1,950 samples). Frame gaps of 1-4 vsyncs occur.

**Step 2: camera constants. FAILED the stop rule (constants disagree / not determined); flat-ground frames not solved.**
- K-free check passes: with T scaled to Q row (0, 0, 0, 1), det(H) - 1 is about 3e-4 on 116 two-layer pairs (w1, w3),
  so Q behaves as 1/depth (verified).
- Adjacent pairs: rotation is tiny (w1 about 0.2 deg per frame, about one vertical axis; w3 about 0.09 deg, about one
  horizontal axis). Joint solve has no valid answer (negative focal length squared). With the centre and the 4:3 pixel
  ratio assumed, fx per pair scatters 434-465 (w1, p10-p90) and 335-440 (w3), medians 448 vs 375.
- Frames 14-56 apart (rotation adds up): only the ground plane holds together (camera map = plane map, 47-83% of
  samples). The near layer (state 12224, Q 7-45, rows 248-440) loses its texture identity over that span even with
  chained prediction, so long gaps give no depth information.
- Single frames, texture as a ruler (`texcal.py`): state 12224 has one planar texture mapping shared by all its patches
  (residual about 1e-7 texture units with a per-patch offset); state 13504 does not (0.1). Assuming square,
  right-angled texels: fx about 405 px in w2 and w3 (each stable within 0.5%), 425-431 in w1, 815-970 in w4 (the
  close-up clash), fy mostly negative. Either the zoom differs between clips, or the texel assumption is wrong; the data
  cannot separate the two.
- **Sensitivity (verified, `leavelayer.py`, `ksens.py`):** on w1 9362, fit a plane map from the flat near layer only,
  complete it with constants, score on the held-out hilly ground (1,378 samples): plane map alone 12.12 px median
  (4.0% within 0.5 px); completed with any fx from 300 to 800 (fy/fx 0.933 or 1): 0.38-0.39 px median, 61-64% within
  0.5 px, p90 1.06-1.09; full two-layer map 0.10 px. A 10% fx error moves predictions by 0.013 px median (0.05 max) at
  0.22 deg per frame, 0.001 px at 0.09 deg. **At these camera speeds the constants hardly matter**; what limits the
  completion is the reference plane's own flatness (12224's Q is 0.85% off one plane at the median). Inferred, not
  measured: they start to matter at several degrees per frame (fast player turns).

**Question (user): can existing controls or recorded camera states give larger rotations?** Answer from the data:
- The existing recording has them: `battle/index.png` (one picture per 120 vsyncs of `battle.trace`) shows the camera
  swinging from a horizon view to near top-down between 22080 and 22200 and back between 22560 and 22680, and turning
  between 21120 and 21360. Using them needs a new trimmed window (about 14-17 GB per 120 vsyncs from the 57 GB trace;
  233 GB free). Not done.
- Exit-time RAM of the same run exists (`work/battle-gs-ram.bin`) and probably holds the game's own camera and
  projection values; finding them needs a structure search. Not done.
- **A controlled capture would sharpen the constants but would not materially improve these clips:** the completion
  error does not depend on them at 0.1-0.2 deg per frame. It would matter only for fast turns, and those frames carry
  enough rotation to estimate the constants themselves. Zoom may differ between camera modes (w4's numbers), so a
  capture for constants should hold the zoom fixed.

**Step 3, partial (verified on frames named):**
- **HUD:** the parser does not read vertex data sent as REGLIST packets (flg 1) or by A+D (`stats` in `blend_flat.py`:
  268 and 6 per frame). That stream is the HUD (`cam/hud.py`, w3 frames 21481-21491): textured strips (156 vertices),
  sprites (84), untextured fans (28), z 0-71, the whole screen box. So every blend leaves the HUD untouched by
  construction; this is also why the earlier note said "no sprite primitives". Not yet checked in all four clips or
  on rendered pictures.
- **Textured vertices with Q <= 0:** behind the camera. Q is negative and z wraps to 2^28 minus a small number (z read
  as a signed 28-bit value), e.g. soldier cut-outs off screen and ground strips crossing the camera plane. The 4x4 map
  is valid for them (homogeneous form); to be moved with z rewritten as signed. Inferred, not rendered.
- Untextured draws: not examined.

**Correction (2026-12-05, after team meeting 7; verified, `cam/ksens4.py`):** the sensitivity result holds for w1-w3
only. w4's camera turns about 1.6 deg per frame (completed map, nearly the same for fx 300-900), and there the constants
matter: for points with Q 1.2x the ground's at the same screen place, fx 405 vs 900 moves the full-step prediction
2.3-2.5 px (median; max 6-10), 405 vs 300 0.55 px; at Q 2x, 12 px and 2.9 px. So w4 needs fx within roughly 10-15%,
and the two estimates in hand (405 from w2/w3, 815-970 from w4's texture ruler) are far apart.

**Team meeting 7** (`work/interp/battle/team7-{brief,codex,gemini,groq,openrouter}.md`; opinions, not evidence).
Chance of a video the user judges smooth camera motion without new artefacts / constants within 1% (B-D):

| option | Codex | Gemini | Groq | OpenRouter | mine (after the w4 check) |
|---|---|---|---|---|---|
| A fixed K, continue | 35% | 35% | 70% | 45% | 35% |
| B constants from big swings in the recording | 40 / 20% | 35 / 70% | 60 / 65% | 55 / 30% | 40 / 35% |
| C constants from RAM | 30 / 10% | 35 / 40% | 45 / 55% | 35 / 80% if found | 35 / 25% |
| D controlled capture | 55 / 75% | 35 / 85% | 80 / 85% | 65 / 85% | 45 / 80% |
| E plane map only in flat frames | 25% | <5% | 30% | 10% | 10% |
| F drop it | 5% | 0% | 0% | 0% | - |
| G (new, mine): K from w4's own ~90 deg turn, texel shape unknown | - | - | - | - | 45 / 55% |

- First choice: Codex and Gemini A (a bounded video trial; constants premature), OpenRouter B, Groq D.
- Biggest risks named: screen-edge strip and untextured/shadow draws (Codex, Groq, OpenRouter); figures stepping at
  30 Hz against a 60 Hz camera (Gemini, Codex). Gemini's "feet slide" is rejected: in the in-between picture ground and
  figure are both drawn from the halfway camera with the figure at its frame-N place, so figures step, not slide.
- Accepted doubts: OpenRouter and Gemini said the K-insensitivity does not carry over to w4 (checked: right). Gemini:
  61-64% within 0.5 px for the completion is a fail by our own mark (agreed; limited by the reference plane's flatness).
  Rejected: Gemini's "sky drift cannot fail 80 pairs" (in w2 the drifting draws hold about 140 of 1,500 samples, which is
  the 10% the score loses); Groq's "the half step is already proven at 95%" (step 4 has not run).
- **G (my proposal, untested):** w4's ground texture state has one exact planar mapping, so every frame gives the
  plane-to-screen map without lookups; with an unknown texel shape (2 values) added to K, each frame gives 2 equations
  and the turn adds up to about 90 deg over the clip. Pass: one K explains all w4 frames, then the leave-layer-out
  test is not possible in w4 (one layer), so check it on any upright static object or by Q' of paired off-plane draws.

**Next (needs a decision):** G first (offline, about an hour), then steps 3-5 with w1-w3 on any plausible K and w4 on
G's K; D only if G fails. **User chose C instead (below).**

### Option C: the game's own camera block in RAM (2026-12-05; offline, RAM dumps only; verified)
Scripts `work/drawlist/projmat.py`, `projsplit.py`, `projscan.py` (log `work/interp/battle/cam/projscan_all.log`),
`work/interp/battle/cam/texfx.py`.
- Each draw list starts with one 21-quadword upload to VU1 address 0: the view matrix (rigid: rotation orthonormal to
  1e-7, camera position), the view-projection, a viewport matrix (x, y scale 2047.969, z scale -32767.5, offset
  (2048, 2048, 32767.5)), then lighting-like and fog-like values. Both double-buffered lists are in the exit RAM, so
  two consecutive frames' cameras are there.
- P = V^-1 (V P) is diagonal (off-diagonal below 1e-7 of the scale): x/w = a X/Z, y/w = b Y/Z, w = 1e-5 Z. So the camera
  has **no skew and its centre exactly at the screen centre (320, 224)**; fx = 2047.969 a, fy = 2047.969 b in px.
- `battle-gs-ram.bin` (exit of the battle recording): fx 290.98, fy 362.11. Over 253 dumps with a camera block
  (375 scanned): one family with **fy = 1.2444 fx** (fx 290.98, 405.59, 461.58, 608.95, 757.80, 952.78; the clash
  profile dump: 405.59), one with **fy = 0.9333 fx** (= 448/480, the original 4:3 picture) sharing the same fy values (fx 387.98, 540.78, 811.93,
  1010.4), and fx 1000 / fy 933.33 (also 0.9333) with another depth scale (menus or indoor: not checked). 1.2444 = 0.9333
  x 4/3: the first family is the port's 16:9 `--aspect` widening (Hor+), so the four clips were captured at 16:9.
  (Corrected 2026-12-05: an earlier line here said 1.0714, which is fx/fy.)
- **The zoom changes; the rest is fixed.** With fy = 1.2444 fx and the centre imposed, the texture ruler's two equations
  (right angle, equal texel lengths) give the same fx, so its square-texel assumption holds: w3 405.5 (game value
  405.59, 0.03% off), w2 405.2, w1 428.2 all through the clip (not a value in the list: the zoom moves between levels),
  w4 about 950 on 4 of 7 frames checked (game value 952.78 exists); 3 w4 frames found no solution (not examined).
- So step 2 reduces to one unknown per frame (the zoom), read from the ground texture of that frame. What this changes:
  the flat-ground completion in w4 can use per-frame constants instead of a guess.

**Next:** per-frame fx from the ruler for every frame of the four clips (and the three failing w4 frames explained),
then step 2's completion of the flat-ground frames with those constants, then steps 3-5.

**Team meeting 8 (2026-12-05; brief and answers `work/interp/battle/team8-*.md`; Gemini's answer cut off mid-way):**
the four answered independently and agreed on the order: zoom for every frame, then explain the three failing w4 frames,
then the step 2 completion, then steps 3-5. Every pass mark and clip stays. Their odds: zoom 70-85%, the w4 failures
60-70%, completion 75-95%, the half step 90%, the render checks 75-85%. All four suggested recording the VU1 address-0
block every frame in future captures. With that, T comes from the game's own matrices and no fitting is needed. That
would need a game run. Also said: blend the camera pose itself (rotation by slerp, position linearly) rather than the
matrix square root; check that shadows stay attached to their units; the eye may still reject a 60 Hz camera over 30 Hz
figures.
Points rejected:
- Gemini, "a fixed table of zooms, drop the ruler": w1 sits at 428.2, which is not in the table.
- Groq and OpenRouter, "known constants will fix step 1's failures and the three w1 pairs": those pairs have two layers
  and are already fitted in full; the failures come from draws that move by themselves.
- Groq, "tighten the mark to 0.3 px": that would change a fixed mark after the fact.

**User's order (2026-12-05), a report after each:** 1 zoom per frame, 2 the failing w4 frames, 3 step 2 with real
values, 4 step 3, 5 step 4, 6 step 5 only if step 4 passes.

**Order step 1: zoom for every frame (done; `cam/zoomall.py`, results `cam/zoom_w?.json` and `.log`).** The clean ruler
is the ground texture state `5,1,11200,12224`, plus `4,1,11200,12224` where it is present. Their planar-mapping
residual is 1e-7 texture units. State `...,13504` is not a planar mapping (residual 0.06-0.09) and is ignored.
Aspect 1.2444, centre (320, 224):

| clip | frames | zoom fx (right angle / equal length, median) | spread over the clip | equations agree | game value |
|---|---|---|---|---|---|
| w1 | 60/60 on state 4 | 428.2 / 428.1 | 427.9-428.6 | 0.04% | (none in the dumps) |
| w2 | 60/60 | 429.9 / 405.2 | none (camera at rest) | **5.9% apart** | 405.59? |
| w3 | 60/60 | 405.4 / 405.6 | 404.4-406.5 (one outlier at 21525 on state 5; state 4 gives 405) | 0.1% | 405.59 |
| w4 | 27 of 58 | 952-953 | 937-971 (single equation outliers) | 0.5% | 952.78 |

- **The zoom does not change within any clip** where it can be measured.
- **Aspect:** w1 and w3 cannot tell the two aspects apart (both give the same fx). w4 prefers 1.2444 (the equations
  agree within 0.5%, against 1.8% at 0.9333). That agrees with the 16:9 capture.
- **w2:** neither aspect makes the two equations agree (5.9% and 3.8% apart). Its texture may not have square texels.
  It hardly matters: the camera is at rest there.
- **w4 is not "three frames":** the ruler fails on 31 of 58 frames.
  - Frames 24894-24948 fail. There the ground is one draw, the fit is exact (residual 1e-16), and the depth parts of
    the texture gradients are round numbers that differ between u and v (-32, -64, -128). So in those frames the
    texture is stretched unevenly on the ground, and the ruler's square-texel assumption does not hold.
  - That is a fault in the measuring tool, not a sign the zoom changes: before and after the gap it reads 952-953.
  - 24902, 24904 and 24912 have no usable ground state at all.

**Order step 2: the failing w4 frames (done; `cam/w4scan.py`, log `cam/w4scan.log`, `cam/w4scan.json`).** This
measures the zoom from the camera's motion, without the texture ruler. For flat ground, the frame-to-frame plane map
H obeys K^-1 H K e = R e for every direction e in the ground plane: the translation term vanishes there. So two
orthonormal ground directions must stay orthonormal: equal lengths and a right angle. The test depends only on fx (aspect
1.2444, centre fixed), not on texture squares. I scanned fx from 500 to 1650 in 1% steps for each pair.
- **All 57 w4 pairs give a best fx of 936-955**, which is within the 1% grid of the game's 952.78. That includes the 28
  frames where the ruler failed and the three frames with no usable state. The ground lookups work there (1120
  samples per pair); only the ruler's square-texel assumption broke.
- **The minimum is sharp.** 10% either side, the deviation is 15-50 times the best (about 4.3e-3 against 0.4-5e-4).
- **Verdict:** w4's zoom is constant at the game's value 952.78 through the whole clip. Nothing in the 31 frames
  points to a zoom change. Constants for step 3: centre (320, 224) and fy = 1.2444 fx; fx 428.2 (w1), 405.6 (w2,
  w3; w2's camera is at rest), 952.78 (w4).

**Order step 3: step 2 completed with the real values (done; `cam/complete.py`, `cam/complete_w?.json` hold M and k
for every pair, logs `cam/complete_w?.log`).**
- **w4 (flat, every pair completed with fx 952.78):** the camera turns 1.654-1.683 deg per frame (median 1.676) about
  an almost constant axis. The largest change between neighbouring pairs is 0.016 deg, a smooth orbit with no jumps.
  The in-plane checks hold to 2e-4 (max 9e-4). The ground fits within 0.5 px for 99.5% of samples (median; min 93.6%).
- **w2 (flat, camera at rest):** rotation 0.000-0.002 deg, so the map is the identity. Ground within 0.5 px 90% (the
  drifting cloud draws known from step 1).
- **Leave-a-layer-out test in w1 and w3:** complete from the flattest layer alone, score on the other layer's static
  geometry:

| clip | completed with the real K: within 0.5 px / median / p90 | fx x0.8 | fx x1.25 | plane map alone | step 1 full map |
|---|---|---|---|---|---|
| w1 (57 pairs) | 46.7% / 0.55 / 1.43 px | 46.9% / 0.55 | 46.5% / 0.56 | 4.1% / 12.7 px | 91.3% / 0.10 |
| w3 (59 pairs) | 73.2% / 0.36 / 0.74 px | 72.9% / 0.36 | 73.5% / 0.36 | 4.6% / 28.5 px | 95.5% / 0.17 |

  - At these speeds (0.1-0.2 deg per frame) K makes no difference, as found earlier.
  - The completion's error grows with distance from the reference plane. In w3, points within 25% of the plane in Q
    are within 0.1 px (all within 0.5 px), and the far layer has a median of 0.39 px.
  - In w1 even near-plane points have a median of 0.44 px, because its reference layer is itself 1% off one plane.
  - So this test measures the plane map's noise carried off the plane, not K.
- **Not testable:** w4 has no static geometry off the ground, and the figures are animated. So the completion's
  error on figures in w4 cannot be measured on held-out static points. Step 4 (the half step against real frames) is
  the first test there.
- An attempt to measure how far w4's figures stand off the ground plane gave inconsistent units (even the ground's own
  vertices came out off-plane). I left it unresolved, and nothing above depends on it.

**Team meeting 9 (2026-12-05; guidance for order step 4; brief `work/interp/battle/team9-brief.md`, answers
`team9-*.md`; given numbers only, no recommendation).**
- **Where the four agree:**
  - Hold the HUD and check it on rendered pictures.
  - Drop vertices with Q <= 0 and count them.
  - Treat sky and clouds as a class of their own (own motion, or held), never as the camera map.
  - Animated figures: camera half step only, with the pose stale, and keep them out of the static score.
  - Untextured draws: test them, don't assume they are shadows.
- **Criteria set before running (Codex, Gemini):**
  - Every draw gets a label or an explicit "unknown".
  - Report counts and screen area per class, not only vertex counts.
  - No class may flip between neighbouring frames.
  - Nothing may be quietly left out to make a pass.
- **The biggest risk (Codex, OpenRouter):** depth of geometry off the ground plane, above all w4's figures. They ask
  that step 4 measure where the figures' Q lies relative to the ground, and so resolve the units problem left from
  step 3.
- **OpenRouter's question:** "camera moves ~9 px/frame" against 952 x tan(1.676 deg) = 28 px. The 9 px is ground-texture
  speed on screen. An orbit's translation cancels most of the rotation near its centre, so the two may both be
  right. Not checked.
- **Rejected:**
  - Gemini and Groq, "the map is a 2D homography and fails off the plane": T is the 4x4 map on (x, y, 1, Q). The
    two-layer maps reach 0.10/0.17 px off the plane. Only the one-layer completion test is weaker.
  - Groq, "Q <= 0 is the sky" and "drop the clouds": Q <= 0 is behind the camera, and dropping clouds would leave holes.
  - Groq, "hold the shadows": shadows lie on the ground and would slide against it.
  - Gemini, "w2 must be 100%": its 10% are cloud draws among the samples, known from step 1.

**Order step 4: geometry classification. Criteria fixed before running (2026-12-05).** The user's rule: classification
and validation pass separately. A correct classification proves nothing about the half step; step 5 tests that against
real frames, with its own mark (95% within 0.5 px), reported per class.
- **Found before the run (w4 frame 24900, 14 largest texture states):** Q is one consistent depth across draws:
  z = 671.5 (Q - 1) in every state, relative residual 4e-5 to 1e-4. So untextured draws get their depth from z.
  This also clears step 3's units puzzle: Q is not scaled per draw.
- **Classes, per draw (run of vertices with one GS state):**
  - static layer: large and textured, at least 90% of its lookup samples within 0.5 px of the pair's map;
  - moving large: large and textured, below that; sky or cloud when far, object otherwise; Q median reported;
  - small textured: figures, props, effects; its motion is not tested by lookups;
  - untextured on ground: its depth from z is within 1% of the visible static layer's depth at the same pixel;
  - untextured off ground;
  - sprite (2D), points/lines;
  - behind camera: vertices with Q <= 0, counted per draw, so the draw keeps its label;
  - HUD: the address+data vertices the parser skips, counted per frame;
  - unknown.
- **Step 4 passes when:**
  1. every draw has a label ("unknown" counts as a label, and is listed);
  2. unknown covers at most 1% of the screen in every clip (screen share from painter's order on an 8 px grid,
     without the z test; stated as approximate);
  3. per texture state, the majority label changes between neighbouring frames only at events that are listed and
     explained;
  4. z = a + b Q holds for textured draws in every clip (relative residual median below 1e-3);
  5. counts and screen share are reported per class and clip, with HUD and behind-camera counts.
- Not part of step 4's pass: whether any class moves correctly. That is step 5.

**Order step 4 results (`cam/classify.py`, `cam/classify_w?.json` and `.log`).** Screen share is painter's order on an
8 px grid with no z test, averaged per frame:

| class | w1 | w2 | w3 | w4 |
|---|---|---|---|---|
| static layer | 33.7% (23.5 draws) | 58.2% (19.0) | 35.3% (26.5) | 34.8% (2.1) |
| small textured (figures, props) | 36.4% (11,883) | 35.1% (14,071) | 61.0% (14,423) | 59.7% (8,754) |
| moving large (clouds, objects) | 4.4% (4.1) | 5.9% (10.2) | 3.0% (2.8) | 0.2% (1.1) |
| untextured (shadows) | 0.39% (2,625) | 0.13% (1,638) | 0.21% (2,187) | 5.17% (2,424) |
| sprite (2D) | **25.0%** (2) | 0 | 0 | 0 |
| unknown | 0.10% | 0.66% | 0.42% | 0.15% |
| never-drawn Q<=0 vertices per frame | 8,783 | 3,488 | 5,723 | 8,722 |

- **Found in the run:**
  - **w1 is letterboxed.** Its last draw is two opaque black sprites, rows 0-56 and 392-448: 25% of the screen. These
    stay fixed to the screen (hold them, like the HUD).
  - All Q <= 0 vertices carry the GS no-draw bit, so none is drawn. Drawn vertices behind the camera: 0 in every clip.
  - The HUD sends 6 address+data vertices per frame in every clip.
  - **The untextured draws are blob shadows**: black, alpha 48. By the 1% mark fixed beforehand almost all are "off
    ground": their depth from z is 4-8.5% nearer than the ground under them (w4 frame 24844: 9,911 vertices, quantiles
    1.040-1.085, a tight band). They sit a little above the ground; the mark was not changed.
  - **z against Q:** per texture state, z = b (Q - 1) to 2e-5 to 8e-4, with b 671.5 (w1, w3, w4) and 2424 (w2). The one
    exception is the far terrain state `11200,13504`: its z is not tied to Q (up to the 28-bit limit).
- **Verdict on the fixed criteria:**
  1. **Pass:** every draw has a label.
  2. **Unknown at most 1% of the screen:** passes on the clip average (0.10 / 0.66 / 0.42 / 0.15%). Single frames go
     higher (max 0.78 / 0.76 / **2.97 / 2.30%**). The criterion said "in every clip", not "every frame"; the strict
     per-frame reading fails in w3 and w4.
  3. **Label flips:** 16 / 0 / 2 / 51. Every one is between "unknown" and a label: large-textured draws crossing the
     size threshold of the lookup test (figures near the camera) and shadows leaving the screen. Listed and explained,
     so a pass by the wording, but it is a weakness of the classifier, not of the scene.
  4. **Fails as written** in w2 and w3: the single fit over all textured draws is polluted by the far terrain state
     (medians 110 and 2.2). It holds per state everywhere except that state. It matters only for depth from z, which is
     used for the shadows, and they lie on the near ground.
  5. **Pass:** reported above.
- What it means for step 5 (no judgement on motion here): figures and props are 35-61% of the screen and their own
  motion is untested. Step 5 will see their stale pose wherever they move. Its score should therefore be split by
  class, as planned.

**Order step 4, fixed (user: "fix step 4 first"; same script, rerun 2026-12-05).** Three changes to the classifier:
- Large textured draws with too few lookups take the label of their texture state in the frame, or else the label it
  had in the previous frame.
- Untextured draws that are all black at alpha 48 form the class "shadow". Their depth against the ground is recorded,
  not used as a pass mark.
- z against Q is fitted per texture state. **This revises criterion 4**, which was fixed as one fit over all states;
  states that fail are now listed by name.

Criteria 1, 2, 3 and 5 are unchanged.

| | w1 | w2 | w3 | w4 |
|---|---|---|---|---|
| unknown, largest single frame | 0.00% | 0.00% | 0.00% | 0.00% |
| label flips (all unknown to small textured) | 1 | 0 | 1 | 0 |
| worst good state, z against Q (max over frames) | 1.0e-3 | 2.9e-4 | 9.4e-4 | 4.1e-4 |
| shadow depth / ground depth, 5% / 50% / 95% | 1.02 / 1.12 / 29 | 1.02 / 1.04 / 1.08 | 1.00 / 1.08 / 21 | 1.045 / 1.067 / 1.083 |

- **Verdict:**
  1. Pass.
  2. Pass on every frame (unknown below 0.01%).
  3. Pass: 2 flips in 234 frame pairs, both an unknown draw getting a label.
  4. Revised version: pass for the good states. The failing states are listed below.
  5. Pass.
- **Where z and Q disagree (step 5 must choose the depth source per state):**
  - The far terrain states `11200,13504`, `11264,13508` and `11280,13512` (every frame in w2 and w3, a few in w1 and
    w4): their z is not tied to Q. The step 1 maps were fitted on their Q and work, so Q is right there.
  - State `11200,15688` in w1 (all 59 frames; 10 frames in w4): small textured objects whose **Q is twice what their
    z implies** (Qz/Q = 0.502-0.503 for 90%). So Q is not always one depth across draws, which corrects the "Q is
    consistent" note above. These objects should take their depth from z.
- **Shadows:** in w4 and w2 they sit 2-9% nearer than the ground in a tight band. In w1 and w3 the median is 8-12%, but
  5-10% of shadow vertices read 20-30 times nearer than the "visible static layer" at their cell. That comes from the
  ground depth used for the comparison on hilly terrain, not from the shadows' own z; not resolved. Watch shadows on
  hills in step 5.

**Order step 5: half-step test (done; `cam/halfstep.py`, `cam/halfstep_w?.json` and `.log`).** Frame N+1 is moved back
by T(N+1 -> N-1)^s and compared with the real frame N.
- s = 0.5 is game-frame time. s_vsync is display time, taken from the vsync numbers.
- Static-layer samples come from the texture lookups. That is the class the fixed mark applies to: 95% of samples
  within 0.5 px per frame triple.

| clip | static triples passing, s = 0.5 | within 0.5 px (median / worst) | median / p95 error | s_vsync passing | held unmoved, median |
|---|---|---|---|---|---|
| w1 | 56 / 58 | 99.9% / 56.5% | 0.07 / 0.28 px | 52 / 58 | 2.37 px |
| w2 | 58 / 58 | 100% / 100% | 0.00 / 0.00 px | 58 / 58 | 0.00 px |
| w3 | 57 / 58 | 98.6% / 95.0% (94.98) | 0.13 / 0.37 px | 54 / 58 | 0.75 px |
| w4 | 55 / 56 | 100% / 73.9% | 0.13 / 0.22 px | 48 / 56 | 9.19 px |

- **Static: 226 of 230 triples pass at s = 0.5.**
  - The failures are w1 9350 (62.3%) and 9384 (56.5%), close to step 1's three unexplained w1 pairs (9318, 9350,
    9386); w3 21489 (94.98%); and w4 24844 (73.9%, the clip's first triple).
  - None of the four has been examined.
  - The single step N+1 -> N passes in all 230 triples.
- **Uneven vsync spacing:** s = 0.5 is right and s_vsync is wrong. On uneven triples s_vsync gives 28.7% (w1), 64.4%
  (w3) and 0.0% (w4), against about 99-100% for s = 0.5. The camera moves per game frame, not per vsync, so the in-between
  is half a game frame.
- **Other classes (reported, not under the mark; every 4th triple, s = 0.5):**
  - Figures and props are matched by texture state and texture coordinates, taking the nearest identical draw if
    unambiguous. That choice slightly favours "held".
  - Results, as median error, moved by the camera against held:
    - w1: 4.49 against 2.08 px (34,783 vertices per triple);
    - w2: 0.65 against 0.65 px;
    - w3: 3.75 against 1.03 px;
    - w4: 7.26 against 5.61 px.
  - In w4 the figures' depth was checked: Q equals the depth from z (ratio 1.00), and halving or doubling it makes
    the error 2-5 times larger. The full step N+1 -> N also leaves them 6-9 px off.
  - So the figures move on screen less than the ground: the camera follows them (the cavalry in w1, the clash in w4).
  - Consequence, inferred, not seen: in the in-between picture a figure the camera follows would sit about half the
    ground's motion away from its true place, and come back at the next real frame. That is a back-and-forth at 30 Hz
    of about 1 px (w1) to 4-5 px (w4). This is the "figures at 30 Hz against a 60 Hz camera" risk; only the eye can
    judge it.
  - Clouds and moving large draws: 0-75% within 0.5 px, median 0.26-14 px. They have their own motion, as expected.
- Step 5's mark was set per triple; no rule was fixed beforehand on how many triples must pass. That is the user's
  call.

**Team meeting 10: diagnose the four failing triples (2026-12-05; brief `work/interp/battle/team10-brief.md`).**
Codex and Groq answered. Gemini had used up its daily quota, and OpenRouter hit its length limit; the user said to skip
both.
- **Facts gathered for the brief:**
  - In w1 9350 and 9384, the bad samples are on the near ground state `5,..,12224`. The error grows with Q: 10-16 px
    at Q 50-80, 1 px at Q 7, 0.6 px on the far state.
  - The same draws are fine in the single step N+1 -> N (0.03 px).
  - The earlier map T(N -> N-1) failed its own fitting test (88.9% and 69.3%). The moving-layer rule removed 3-5
    draws (450-568 samples) there.
  - w3 21489's earlier map is at 94.4%, with 5 draws and 638 samples removed.
  - w4 24844: an even 0.46 px offset with no tail. The completed maps at the clip start fit the ground less well
    (93.6-94.1% at 24846-24848).
- **Codex:**
  - w1: bad earlier maps (high confidence). Cheapest check: score each of the two maps on the same static draws by Q,
    and list the samples the moving-layer rule removed. Fix: repair and refit those pairs only, with no global change.
  - w3: a borderline map (medium confidence).
  - w4: the completion at the clip start (medium-high confidence).
  - Leave triples whose earlier map failed its own test out of the half-step count until those maps are repaired.
- **Groq:**
  - The same "bad earlier map" view for the flagged pairs.
  - It also says the matrix square root loses the depth term and that k is ignored. **Rejected:** k is in the 4x4
    map, and the same square root passes 226 triples and both neighbours of each failure.
  - It suggests refreshing camera constants per frame for w4. **Rejected:** the zoom is constant over the clip.
- **Lead both point to:** in w1, the moving-layer rule probably removed near static ground from the earlier pair's fit
  (it fired in rows 8-440 and 216-440), leaving that map's depth terms wrong. Not checked yet.

**Diagnosis plan for the four failures (user, 2026-12-05):** w1, then w3, then w4, with a recount only after
diagnosis. **Definition frozen before any refit (user's clarification):**
- **A pair map passes its own fit test** when at least 95% of its fixed-scenery samples are within 0.5 px of the map
  that the half-step test actually used for that pair.
  - Fixed-scenery samples: samples of draws not removed by the step 1 moving-layer rule. That rule is unchanged.
  - The test uses the held-out half for step 1's own maps, and all samples for completed maps.
- **A triple counts in the recount** only when both of its pair maps pass. A triple whose map fails is listed as "map
  not repaired", never as a half-step pass or fail.
- **A refit counts as a repair** only if the refitted map passes the definition above, its triples pass the half-step
  mark, and no triple that passed before now fails.
- **Found while freezing (a fact, before any change):** step 1's full map for w1 9350>9348 scores 85.4% on fixed
  scenery, and 9384>9382 scores 99.7%. But `halfstep.py` did not use them: their raw scores (88.9%, 69.3%) are below
  the 90% raw threshold in `camconst.two_layer`, so the test fell back to the one-plane completed map. That map fits
  their ground at only 53.4% and 59.4%. w3 21489>21487 used step 1's full map (94.4% raw, 99.3% on fixed scenery).
  Pairs failing on fixed scenery with step 1's own maps: w1 9318>9316 (89.5%), 9350>9348 (85.4%), 9386>9384 (90.8%);
  none in w2, w3 or w4. The completed w4 maps at 24846 and 24848 fit all their ground samples at 93.6% and 94.1%.

**w1 diagnosis (done; `cam/uvshift.py`, log `cam/uvshift.log`):**
- **Triple 9350: a fault in the test, not in the fit.** With step 1's full maps for both pairs, the half step gives
  100% within 0.5 px (median 0.08). The failure came from `halfstep.py` falling back to the completed one-plane map for
  9350>9348. Scored on fixed scenery with all samples, step 1's map for that pair is at 100% in every depth band; the
  completed map is at 0% for Q above 15.
- **Triple 9384: wrong texture lookups for the near ground in 9384>9382.** The moving-layer rule then removed all near
  ground (draws 834, 844, 845 and two small ones; 568 samples), so the map was fitted on the far layer alone.
  - **a) Original lookup:** 573 near-ground samples. Median 99.3 px from the place the neighbouring camera motion
    predicts; only 14% within 2 px. A refit with these kept: 69.3% held-out, the near draws 53-168 px off.
  - **b) Predicted place:** from T(9386 -> 9384). All 573 land on near ground in 9382.
  - **c) Texture coordinate at the predicted place:** equal to the sample's own for 567 of 573 (whole-tile shift (0, 0);
    distance from a whole tile median 0.000, p90 0.001). So **the texture origin is not re-based**. The tile-shift idea
    from the u range is rejected. The original lookup picked a *different* place with the same texture coordinates:
    these coordinates repeat across the near ground.
  - **Geometry check:** 566 corrected matches (each solved inside the triangle at the prediction, within 2 px of it; 7
    inconsistent) lie on the 9382 near ground with depth 2.1% off one plane (median; p90 6.2%). That fits hilly near
    ground, and is as consistent as the near layer elsewhere in w1 (1% off a plane at 9338).
  - **d) Refit** with the corrected near matches plus the far-layer lookups: held-out 96.7% within 0.5 px (far 95.5%,
    near 100%). This passes the frozen definition. Step 1's map on the same held-out samples: 72.4%.
  - **Half step:** 9384 at 100.0% (median 0.10, p95 0.28). The neighbours stay passing: 9382 at 99.5% (was 99.3%),
    9386 at 99.9% (does not use this pair).
  - The guided lookup that `ground_pairs` already has (predict, 8 px) found no candidate near the prediction for 490 of
    1904 samples, although the right coordinate is there. Why is not examined (its texture-box prefilter is a guess).
- Under the frozen rule, 9384>9382 counts as repaired, but only with the corrected lookups. Neither the step 1 data nor
  `halfstep.py` has been changed: the refit exists only in `uvshift.py`.

**w3 21489 diagnosis (done; same frozen criterion, threshold unchanged):**
- **Selection is right.** The triple used step 1's full maps for both pairs. Frozen scores: 21491>21489 at 98.06%,
  21489>21487 at 99.34%. Both pass.
- **Matching is right.** The earlier pair's lookups agree with the neighbouring camera motion: 100% within 2 px for
  the far terrain (1,371 samples, median 0.16 px) and for both near states. The exception is 14 samples on texture
  state `11200,15688` (objects, 46 px: they move).
- **Where the misses are:** 93 of 1,844 samples over 0.5 px, all in the far band (Q < 5: 93.1% within; every nearer
  band 100%). 91 of them are on two far-terrain draws of state `11200,13504` (53 of 351 and 38 of 285 samples, medians
  0.25 and 0.13 px). In the earlier pair, the moving-layer view puts those same far-terrain draws slightly off the map
  (medians 0.19-0.32 px).
- **Verdict:** a genuine but marginal shortfall, not a selection or matching problem: 94.96% against the 95% mark.
  It sits on the far terrain state `11200,13504`, the same state whose z is not tied to Q (step 4). A guess, not
  tested: that state's Q is slightly off as a depth, so the 4x4 map carries a sub-pixel error there. It stays a fail
  under the frozen rule.

**w4 24844 diagnosis (done):**
- Both maps pass the frozen score: 24846>24844 at 95.3% and 24844>24842 at 99.6%. The first frame's draw count is
  normal.
- The camera's motion is still settling at the clip start. The two real steps differ from the later step taken twice by
  1.13 / 0.91 / 0.89 px for triples 24844 / 24846 / 24848, against 0.28 px from 24850 on.
- So the half step over two frames misses N by about 0.45-0.56 px, evenly across the picture. No time fraction fixes it
  (best s 0.49-0.50).
- **Verdict:** sound maps and lookups. The test assumes the same motion over two frames; the blend itself needs it only
  within one. It stays a half-step fail under the frozen rule.

**Revised step 5 scorecard (`cam/scorecard2.py`, raw rows `cam/scorecard2.csv`, audit trail
`cam/audit-2026-12-05-scorecard2/MANIFEST.txt` with SHA-256 of inputs, scripts and outputs plus script copies).**
- **Fixed-scenery membership** comes from step 1's own removed-draw sets. They were recovered by re-running step 1's
  `fit_pair` unchanged with one added line, and the run asserts that it reproduces M, k, M_in_static and the removed
  counts. It did for every pair in all four clips.
- **The 9384>9382 guided refit** is scored like a step 1 map: held-out half, step 1's fixed-scenery draws. Result
  95.48% (n 686, far layer only, because step 1 removed the near ground).
- **Column A** is as run. **Column B** has the selection fixed (two-layer clips always use step 1's map) plus the refit.

| | A: counted / passing | B: counted / passing |
|---|---|---|
| w1 | 51 / 51 | 52 / 52 |
| w2 | 58 / 58 | 58 / 58 |
| w3 | 58 / 57 (fails 21489) | 58 / 57 (fails 21489) |
| w4 | 56 / 55 (fails 24844) | 56 / 55 (fails 24844) |
| **total** | **223 / 221** | **224 / 222** |

- **Map not repaired:** A lists 9316, 9318, 9348, 9350, 9382, 9384 and 9386. B lists 9316, 9318, 9348, 9350, 9384 and
  9386. Their maps 9318>9316, 9350>9348 and 9386>9384 fail on fixed scenery (89.5 / 85.4 / 90.8%), although every one
  of those triples passes the half step (96.4-100%).
- No triple that passes in A fails or drops out of the count in B.
- **Codex verification (round 11; answers `work/codex11/`):**
  - VERIFIED: both maps of each triple are scored on their own (3); both columns use the right map selection (4);
    membership comes from step 1's recovered removed-draw set (2); the refit is scored by the same criterion (5).
  - **Totals:** Codex wrote its own counting script. Its sandbox could not run it, so Claude ran it unmodified (script,
    output and hashes are in the audit folder). It gives exactly the totals above, and an empty list for "passing in A,
    failing or uncounted in B".
  - **NOT VERIFIED (1):** the half-step score in `half()` picks its static draws by step 4's rule (at least 90% of a
    draw's samples within 0.5 px of the single-step map Ta), not by step 1's removed-draw set. Codex reads the frozen
    definition as requiring step 1's set there too. The definition was written for the pair-map fit test; the half-step
    class came from step 4's frozen criteria. That reading is open, and the half step has not been rescored with step
    1's set.

**Step 5 rescored with step 1's membership in the half step too (user, 2026-12-05; `cam/scorecard3.py`, raw rows
`cam/scorecard3.csv`, log `cam/scorecard3.log`).**
- **Rule change:** for triple N, the half-step static samples are now all samples of pair N+1>N from draws step 1 did not
  remove (`cam/step1_moving_ids.json`). The step 4 rule (90% agreement with Ta) is gone. Map scores and selections are
  unchanged, the threshold stays 95%, and the 9384>9382 refit is rebuilt by the same code and seed.
- **Effect:** at least 949 samples per triple. The median change against the step 4 rule is -0.29 points: the step 4
  rule had dropped draws that disagreed with Ta, and those now count.

| | A: counted / passing | B: counted / passing |
|---|---|---|
| w1 | 51 / 51 | 52 / 51 (fails 9382, 93.94%) |
| w2 | 58 / 58 | 58 / 58 |
| w3 | 58 / 57 (fails 21489, 94.94%) | 58 / 57 (fails 21489) |
| w4 | 56 / 54 (fails 24844 73.86%, 24852 94.84%) | 56 / 54 (same) |
| **total** | **223 / 220** | **224 / 220** |

- **New fails against scorecard 2:**
  - **w1 9382** (A 93.86%, B 93.94%; 99.3/99.7 under the step 4 rule). It is in A's not-repaired list, so it counts
    only in B. It is not the 9384>9382 lookup fault: the default and guided lookups give the same 1,336 samples with
    identical targets and the same score (`cam/diag9382.py`). All 81 misses are on the far-terrain 11200,13504 family.
    None misses the single-step refit by more than 2 px; the miss is in the two-step half.
  - **w4 24852** (94.84%; 95.09% before). 55 of its 58 misses are on the ground state 11200,12224, median 0.53 px. It
    is a marginal fail by the rule. It is the next-but-one triple after the settling start (24844-24848), but whether
    it has the same cause is not shown.
- **Old fails, sizes now known (`cam/diagfails3.py`):**
  - **w3 21489:** 94 misses, all on 11200,13504, median 0.59 px, max 0.87 px.
  - **w4 24844:** 292 of 293 misses on 11200,12224, median 0.53 px.
- **Pattern (an observation, not a cause):** the half-step fails on two-layer clips all sit on the 11200,13504 family,
  whose depth is not tied to Q (step 3). The step 4 rule had hidden part of that family in 9382.
- **No regression from A to B:** B gains 9382 into the count and it fails; no A-passing triple fails in B.
- **Codex verification, round 12 (`work/codex12/`, copies and hashes in the audit manifest):**
  - **Totals:** Codex's own counting script, run unmodified by Claude, gives exactly the table above. The only result that
    differs between A and B is w1 9382. No value lies within 0.01 of 95, so CSV rounding decides nothing.
  - **VERIFIED:** half() takes its samples only from step 1's set for pair N+1>N, with no agreement filter left (2). Both
    columns use their maps for Ta and Tb, the refit included for 9384 and 9382 (3). The refit is rebuilt identically
    to scorecard2, with the same inputs, seed and rng-consuming calls (4, round 12b with both scripts).
  - **Refit status:** under the frozen repair rule the 9384>9382 refit **no longer counts as a repair**: its triple 9382
    misses the half-step mark (93.94%). Codex reached the same verdict but gave a wrong reason (it called 9382
    "passing before"; in A it was "map not repaired"). The deciding clause is that the refit's triples must pass.
  - **Consequence (corrected 2026-12-05; the first version said "B equals A, 223/220", which was wrong):** without the
    refit, B uses step 1's own 9384>9382 map. It passes its frozen fit test (99.70%, `cam/scorecard2.log`), so triple 9382
    counts with step 1's maps for both pairs. Its half step on step 1's set scores **97.53%** (n 1336, `cam/half9382.py`):
    a pass. Triple 9384 stays "map not repaired" (9386>9384 at 90.8%). **B without the refit: 224 counted, 221 passing**;
    the fails are w3 21489 and w4 24844 and 24852.

**Order step 6 on w2 (user's small version, 2026-12-05): stopped at the first result, because w2's camera does not move.**
- **Plan:** fixed scenery re-drawn with the half-step camera map, everything else held (`blend_cam.py`, `run_cam.sh`
  modes `mid`, `heldout` and `scenery`; held-out check `cam/heldcmp.py`). Renders are in `w2/r_cam_*`. The tools work:
  the scenery-only render shows the ground with figures and props removed; the HUD stays, being A+D data.
- **Finding:** step 1's maps for w2 move a point by 0.00 px per game frame (median and max over 59 pairs), and the
  completed maps by at most 0.03 px. So the half step is the identity:
  - the playback in-betweens equal the original frames;
  - the held-out synthetic frame equals the uncompensated baseline (median mean difference 0.07 for both).
- **Consequence:** w2's 58/58 pass in step 5 holds trivially; it tests nothing about camera motion. Camera motion per
  game frame by clip, step 1's maps: **w1 median 2.67 px (max 3.09); w2 0.00; w3 0.23 (max 0.66); w4 49.7 (max
  525)**.
- **Not judged:** no motion was shown, so there is nothing for the eye test on w2.

**Order step 6 on w1, held-out check (2026-12-05): gate FAILS, and the cause is in our renderer, not the maps.**
- **Set-up (agreed before the run):**
  - `blend_cam.py` gained an `empty` mode, used for the mask.
  - Pairs whose map fails the frozen fit test are held: slots 9318, 9320, 9350, 9352, 9386 and 9388.
  - A count of draws that switch between moved and held.
  - `cam/heldcmp2.py` checks which game frame each picture shows (rule '<': 57 consistent, 0 inconsistent) and compares
    only pixels the scenery covers.
  - Gate: median synthetic mean difference at most 0.5 times the median baseline difference, then the user's eye on the
    three worst sheets.
- **Result:** 51 triples compared (the six held ones skipped). The synthetic difference is 4.99 against a baseline of
  5.91, ratio 0.84: **gate FAILS**. Only 6 triples are under 0.5 on their own (9388-9402).
- **Switching draws:** in 23 of 58 frames, 1-3 fixed-scenery draws switch between moved and held. Triple 9382's large
  difference (27.5) is one such switch: step 1 removed the near ground in pair 9384>9382, so the synthetic picture has no
  near ground there.
- **Diagnostics after the gate (not the gate; `cam/heldblur.py`, `cam/stateerr.py`, `cam/neardiag.py`):**
  - Blurred by 3 render px, the upper part of the picture (far ground) improves: synthetic 0.44 against baseline 1.54.
    The lower part (near ground) does not: 5.49 against 5.85.
  - The maps are right for the near ground. Its samples (state 5,1,11200,12224, Q/QS 12-116) are within 0.5 px 100% of
    the time, median 0.04-0.14 px, in triples 9330 and 9400.
  - The renderer is wrong there. Near-ground fans have vertices far off screen and close to the camera (example: x 2368
    px, Q/QS 153). The half-step map moves such a vertex by hundreds of px (to x 2952, plus the 1728 px offset), past the
    GS coordinate limit of 4096 px. `blend_cam.py` leaves such vertices unmoved (8 of 13 in one fan in frame 9402) while
    the fan's other vertices move. That bends the near ground, and the 9400 sheet shows the edge between right and wrong.
- **Offset shift measured (`cam/spread.py`):**
  - The original frames already span the whole 0-4096 px range in x.
  - After the move, x spans about -400..6000 px, and a few frames reach spans of 30,000-120,000 px.
  - A uniform per-frame offset shift fits in 2 of 58 held-out frames and 0 of 58 playback frames, so it is ruled out.
- **Team meeting 12 (`team12-brief.md`, answers `team12-codex.md` and `team12-openrouter.md`; neutral brief, no
  preference stated):** Codex and OpenRouter independently chose **C**: clip in homogeneous space against a guard band
  and re-emit the near-ground draws as new, longer GIF records.
  - Shared risks: perspective-correct STQ and depth through the clipping, cracks between draws clipped independently,
    and the unknown nature of the original 0/4096 extremes.
  - Codex's smallest test: clip one bad 13-vertex fan in one frame, compare the near ground against the real frame and
    the current fallback, check for cracks and that the replay accepts the packets, then run the 51-frame check.
  - OpenRouter proposes a target of near-ground blurred difference <= 0.6, matching the far ground's 0.44. That target is
    not adopted: the frozen gate stays as it is.
- **Decided (user, 2026-12-05): clipping (C).**

**w1 held-out check with clipping (2026-12-05): the numerical gate PASSES; the user's eye on the worst sheets is
pending.**
- **Extremes check (`cam/extremes2.py`):** the original corners at the GS range ends look like the game's own clip
  vertices. All 4 that can be checked lie on their surface's plane (worst relative Q/S/T residual 0.0008). The sample fan's
  end corners have texture coordinates on its edges. Most near fans have too few interior corners to check (163 skipped):
  supportive, not conclusive.
- **Renderer `blend_cam2.py`** (blend_cam.py kept):
  - Every corner of a moved draw is moved.
  - A draw with a corner outside [8, 4088] px, or behind the camera, is clipped in the map's homogeneous output.
  - Source S, T, Q, z, fog and colour are carried linearly; they are linear on screen. A first version interpolated s/q
    directly, which is not linear on screen, and smeared the texture; fixed.
  - The draw is re-emitted as a triangle list in a new GIF record that replaces its own one-draw record.
- **One-frame test (frame 9402, three near-ground fans):**
  - Near-ground region against the real 9400: re-emitted 0.35 raw (0.18 blurred), old fallback 8.80, uncompensated
    baseline 9.98.
  - The difference image shows no cracks.
  - The first fan tried (837) lies off screen and changed no pixel.
- **Full check (`w1/r_cam_heldout2`, `cam/heldcmp2.py w1 heldout2`):**
  - 162 draws re-emitted (337 triangles, 6 clipped away entirely). The picture-to-frame rule is consistent again (57/0).
  - **Median synthetic difference 0.63 against a baseline of 5.91, ratio 0.11: gate PASSES** (needed at most 0.5).
- **Triples above 0.5 on their own: 9346, 9366, 9368 and 9382.**
  - 9346 and 9366 (sheets in `cam/heldcmp2_w1_heldout2/`): the ground matches. The difference is a sky/cloud area that is
    fixed scenery in one pair and removed in the next, so it shows on one side only.
  - 9382 is the known near-ground switch (step 1 removed the near ground in 9384>9382).
  - These are step 1 membership switches, not reprojection errors (from the sheets; not measured apart).
- **Team meeting 13 (user's request; the three worst sheets sent as images, neutral brief, `work/team13/`):** Gemini was
  out of daily quota on both flash models, so OpenRouter's free vision model answered in its place.
  - **Codex:** the difference in 9346 and 9366 is mostly edge or visibility mismatch; ground and sky look aligned.
    9382's difference is scenery present in only one picture, not texture swimming. It flags a thin blue strip at the
    horizon and edge slivers in 9366. Its verdict: move on to a playback prototype, provisionally, and look first at a
    short playback around 9382.
  - **OpenRouter:** 9346 and 9366 are presence/absence or slight misalignment of sky elements, not ground distortion.
    9382 is missing terrain plus a black triangle. Its verdict: "No" until 9382 is explained. Its point: the mean counts
    only pixels covered in both pictures, so it can hide absent content.
- **Coverage check answering that point (`cam/coverage2.py`):** the share of pixels covered by scenery in only one of the
  two pictures.
  - Median: synthetic 0.08%, baseline 0.50%.
  - Where it is large (9382 19.6%, 9346 13.1%, 9366 11.9%, 9368 11.8%, 9394 11.2%, 9396 10.6%, 9412 9.8%, 9414 9.7%), the
    baseline of two real frames is the same within 0.1 point.
  - So the uncovered areas come from the fixed-scenery set changing between consecutive frame pairs, which the real frames
    show too. They are not holes made by the reprojection.
  - Not explained by this: Codex's thin horizon strip in 9366.
- **Playback videos (user: "render as is and look", 2026-12-05):**
  - Rendered with `blend_cam2.py` mode `mid` into `w1/r_cam_mid2`: 171 draws re-emitted, 364 triangles.
  - Held because a map fails (scenery not moved): 9318, 9350 and 9386. Exactly those three in-betweens are identical to
    the original pictures, which checks the hold.
  - Videos from `video_cam.py`: `videos/w1-cam-60fps.mp4` (11.4 s) and `videos/w1-cam-slow.mp4` (1/8 speed, 30.4 s),
    original | camera-only.
  - Labels: every in-between is labelled. Held ones are orange. The in-between before 9384 is red ("near ground not in
    the fixed set: held").
  - Figures, props, shadows and HUD are held at the real frame.
  - **Not judged here:** the motion is the user's call.
- **User's report: a thin vertical line in the sky above the rider in green.** Checked on picture 9378 (the in-between
  before 9376). It is a boundary between scenery groups that our rule made; the original scene has no such line.
  - The sky there is two adjacent draws of the same state (11200,13504): draw 23 (screen x 169-403, fixed scenery, moved)
    and draw 41 (x 400-698, removed by step 1, held).
  - Moving one and holding the other opens a 1-px gap at render column 801 (screen x about 400). Through it shows what
    lies behind (pixel 140,140,100 against the sky's 96,132,159); the difference is 19-25 there and 0-3 elsewhere.
  - The original picture is continuous across that column.
  - The draws step 1 removes most often in w1 are 40 and 44 (46 of 59 pairs), then 39, 41, 45 and 42. On the step 1 map
    they are mostly close: draw 41 median 0.19 px (max 4.22), draw 40 median 0.19-0.20 px (max 1.1-1.2), draws 43-45
    median 0.5-0.8 px. They fail the step 1 rule on a minority of their samples.
  - Draw 840 in pair 9330 is genuinely off (median 34.7 px).
  - Fix options are in the session report; none applied.
- **Team meeting 14 (`work/team14/`, neutral brief, seam crop attached):**
  - **Codex:** move connected sky pieces of the same texture state together, playback only, and keep genuinely off draws
    held. Risk: a median can hide bad local regions.
  - **OpenRouter:** option 1, moving removed draws whose median error is <= 1 px. Risks: the cut-off is a guess, and the
    worst samples reach 4.2 px.
  - **Groq:** no usable answer ("not in the input").
  - Smallest test, both: re-render the pictured pair with the held piece moved, and check that the edge column drops from
    19-25 to the 0-3 seen elsewhere with no new seam.
- **Rule applied (user, 2026-12-05):** `blend_cam2.py ... rescue=1`, playback (mode mid) only.
  - A draw that step 1 removed is moved anyway when its median sample error under the pair's map is <= 1 px. Step 1's
    membership and every score built on it are unchanged.
  - Render `w1/r_cam_mid3`: 149 draws moved by the rule.
  - 9 kept held: draw 840 in 9330 (34.7 px); draws 832 and 834 (24.6 and 468.8 px); in 9384 the near-ground lookup-fault
    draws 794, 834, 843, 844 and 845 (3.7-167 px); and draw 39 in 9343, just over the cut-off at 1.16 px.
  - **Result:**
    - At the reported seam (picture 9378, column 801) the difference from the original drops from 19-25 to 0-1.
    - In-betweens with a 1-px vertical seam (a column of at least 40 rows differing by >= 15 while both neighbours
      differ by < 6, upper picture): **33 before, 0 after**.
  - New videos: `videos/w1-cam2-60fps.mp4` and `videos/w1-cam2-slow.mp4`. The motion is the user's call.
- **Team meeting 15 (`work/team15/`):** the tools read still images only, so they got four three-picture sequences
  (before | in-between | after): typical, former seam, near ground held at 9384, late.
  - Both found no seam, hole, smear or horizon step in the stills. Neither could confirm the C (9384) near/far boundary
    at that resolution.
  - Both predict, marked as prediction, that held figures slide against half-step ground: subtle for distant soldiers,
    stronger at hooves and large foreground subjects, repeating every other picture.
  - Codex next: judge the 60 fps playback at foot and hoof contacts and shadows; check 9384 in motion; compare against
    holding the whole frame; move figure layers only where correspondence is reliable.
  - OpenRouter next: interpolate figures, or accept the slide.
- **User's eye (2026-12-05):** soldiers and horses still show visible 30 fps animation stepping, most of all the central
  mounted figure. That is expected by design: step 6 moves fixed scenery only, and figures are held at the real frame.
  Their 30 fps poses and positions remain, now against 60 fps ground. Figures are the open problem (object identity and
  animation): moving them by the camera map was worse than holding them (step 5: w1 4.5 vs 2.1 px), and the N64
  research's top-ranked lead is replaying the VU1 input with a blended camera and object matrices
  (`docs/interpolation-n64-research.md`), which needs a build. The renderer must be fixed before the held-out check can say anything about the near ground; no playback
  render yet.

### Figures: VU1 replay investigation (2026-12-05 night; offline, no run, no build; stages 1-2 of the user's five)
Hypotheses kept apart: **(a)** blended camera, original VU1 input (figures move with the camera, poses stay at 30);
**(b)** blended camera plus blended object transforms (in-between positions and poses). Scripts and logs in
`work/interp/battle/figs/` (`s1_*.py` stage 1, `s2_*.py` stage 2; trace tail offsets `tail.txt` from `tailscan.py`).
Data: council identity log `work/drawlist/id1.log`; battle exit RAM `work/battle-gs-ram.bin`, written at the same
moment as `battle.trace` ends (both 2026-12-04 21:26), so its draw lists can be checked against the last traced frames.

**Stage 1: is the VU1 input available, and what state carries over? (verified unless marked)**
- **The input is self-contained bytes.** The fork flattens a VIF1 source chain into one buffer, copying every REF
  payload (`appendData`, `external/PS2Recomp/ps2xRuntime/src/lib/ps2_memory.cpp:1684`, `:1865`); in thread mode the
  buffer is moved to the host (`:2588`, `app/vu1_microvu.cpp` `streamHook`) and recycled after use. A copy kept at that
  point is the whole frame's VU1 input; nothing has to be re-read from RAM later.
- **Microcode is re-sent every frame.** Council (`s1_council.py`, 20 frames): one send of about 1 MB per frame, 12 MPG
  uploads (17,664 bytes) each; all 80 MSCAL entries ran code uploaded in the same frame. Battle (`s1_battle.py`): about
  180 MPG uploads (206 KB) per list; programs are identified by code bytes + entry (`s2_programs.py`, table below).
- **Little VU1 data carries over:** council, 19-57 kicked quadwords per frame (of about 120,000) were last written in an
  earlier frame. Registers (VF/VI/ACC, Q, P, flags) persist and 5,701 of 5,705 runs per frame are MSCNT (continue with
  the previous registers). So a replay needs a snapshot of VU1 data + registers + VIF1 registers at the frame's first
  send; kzvu exposes all of them (`external/kzvu/include/kzvu.h:84-85`, `:176-181`). Open risk (not checked): VU0 micro
  code can write VU1 registers (`kzvu.h` VU0 section); such writes would be missed by a replay.
- **The camera is only at VU1 address 0, sent four times per list** (`s1_blk0.py`): offsets 0, ~1.86 MB, ~2.19 MB,
  ~2.65 MB, each with the same view, view-projection and viewport (the last adds light vectors). No other upload is a
  view-projection (`s1_mats.py`: 0 of about 1,160 matrix-sized uploads).
- **Camera baked on the EE elsewhere:** program 0x3000 (271 runs per list) uploads a 3x3 per run that equals the
  inverse view rotation x ~105: camera-facing billboards. Under (a) they move with the blended camera but keep frame N's
  facing (0.75 deg off in this frame pair). Program 0x2000/2eaa8374's matrices change by exactly the camera's 0.75 deg
  turn with large translations (median 5,032): camera-dependent objects, nature not established (W x V is not
  constant, so not view-locked).
- **Transform verified on the battle frame** (`s2_verify.py`): for every program class with a 4x4 matrix,
  screen = position x part matrix x address-0 VP, x/w x 2048 + 2048, reproduces the vertices of traced frame **26319**
  and of no other traced frame (e.g. 2eaa8374: 625 batches unique to 26319, 1,610 tied; terrain 793 unique). The
  camera-baked reading (part matrix x V^-1 VP) matches nothing. So **list 0x299430 = frame 26319**, the last traced.
- **List 0x419430 matches no traced frame:** list 0's terrain projected with its camera is found in 26319 for 798 of
  841 batches, with list 1's camera in no frame above noise (27-49 of 868). Its address-0 block is in its own packet
  buffer (`s1_src0.py`). Stage 2 below shows it is frame N+1, built before the exit and never traced.

**Stage 2: figure transforms (verified unless marked)**

| program (entry/code) | runs per list | what is uploaded | between the two lists |
|---|---|---|---|
| 0x0/511caf66 and 0x0/8093c493 | 1 MSCAL + 260 MSCNT each | one rigid world matrix per body part (slots 31/71, ITOP markers), then its batches | same 215 matrices, same sources: one figure set drawn in two passes |
| 0x2000/2eaa8374 | 124 + 2,434 | one rigid matrix @21 per MSCAL | 25 identical; rest turn with the camera |
| 0x2000/f868366b | 7 + 2,247 | terrain, 9 matrices | 8 identical |
| 0x2000/78041076 | 1 + 300 | one rigid matrix per batch, in the packet buffer | all 300 translate by the same 81.37, no rotation; vertex data identical |
| 0x3000/298d08cd | 271 | billboard 3x3 + sprite data | positions change; texture coordinates change in 36 of 540 uploads (sprite frames, inferred) |

- **Figure program layout** (`s2_layout.py`): hierarchical, not palette-skinned. Each part's world matrix is rigid
  (row scales 0.99-1.0) and camera-free.
- **Vertex positions, per body part** (`s2_parts.py`, `s2_parts2.py`; your request): each part's vertices projected
  with its own matrix and its list's camera, looked up in the eight last traced frames (within 0.5 px):
  - list 0: of 33 testable parts (127 of 160 are behind the camera, under 3 vertices or under 6 px), **31 only in
    26319, 2 in several frames including 26319, none in any other frame**;
  - control, a part's vertices with the matrix of a part at least 100 units away: found in a frame 2 of 95 times;
  - list 1: 0 of 33 in any traced frame.
- **Temporal pairing on vertices:** the two lists have the same 160 parts in the same order, with the same vertex
  counts and the same model positions per part. For the 21 parts confirmed in 26319 that move at least 2 px between
  the lists (median 2.6, max 10.3 px), back-extrapolation 2 x P(list 0) - P(list 1) puts **82% of their vertices** in
  traced frame 26317 (16 of 21 parts with every vertex found), against 36% held at N (0 parts whole), 10% with a
  shuffled pairing (0 parts) and 39% against 26315. So list 1 is frame N+1 and the parts pair one-to-one in order:
  the pairing follows consecutive frames, with smooth motion. Matrix motion N to N+1: 97 of 215 identical; the rest
  median 1.9 deg (max 17.3) and 17.8 units (max 30.1).
- **Which figure:** the 118 placed parts form one cluster at screen x 288-345, y 169-386 (640x448), the place of the
  central mounted general in `battle/index/out_26280.png` (20 frames earlier). 42 parts have a zero translation and
  project behind the camera: what they are (relative matrices, hidden pieces, the horse's head or spear) is **not
  established**, and neither is whether the horse is in this program.
- **Mass soldiers are not in the figure program** (inferred from the table): the per-batch-matrix instances move as one
  rigid block with identical vertex data, and the billboards change sprite frames. Neither carries a pose to
  interpolate; at most their placement could be blended.

**Answer and go/no-go for stage 3**
- (a) is supported for everything with a 4x4 matrix: the camera exists only in the address-0 block, and replacing it in
  all four uploads moves those draws with the blended camera. Billboards and the camera-turning 2eaa8374 objects would
  keep frame N's EE-side camera terms.
- (b) is supported **for the hierarchical figure program only** (the central general): per-part rigid world matrices
  exist in the VU1 input, pair one-to-one between consecutive frames by order (shown on vertices, one frame pair), and
  are rigid, so slerp + lerp is safe in form. Not shown: more than one frame pair, frames where the part list changes,
  the 42 zero-translation parts, the horse.
- **Go for stage 3, on a reduced scope:** the only data holding consecutive VU1 inputs with traced output is this exit
  pair (N = 26319 traced, N+1 untraced). w1 has no VU1 input, so the one-figure w1 proof the brief names needs a
  logging run (the existing `kessen2-idlog.exe`, no build, but a game run: the user's OK). Offline now: one in-between
  still of the general from the exit pair in three versions (hold, (a), (b)), by moving the 26319 packet vertices that
  matched each part, plus the stage 4 checks that a still allows. Motion judgement needs the logging run.

**Team meeting 16** (`work/team16/`: neutral brief + one battle screenshot; Codex, OpenRouter, Groq answered; Gemini
out of daily quota; opinions, not evidence):
- **All three:** one frame pair does not show that order pairing holds in general. Culling, LOD switches, changes in
  part count, re-sorting or pooled records could shift the order. The cheapest check is consecutive frames of VU1
  input: compare part count, order, vertex counts and model positions, and flag the first frame where they change.
- **Next step:** Codex puts (i) the offline stills first and (ii) the logging run second. OpenRouter and Groq put (ii)
  first. Groq calls (i) a quick proof of concept; OpenRouter says (i) is "likely misleading".
- **Hierarchy (OpenRouter):** blending each part's world matrix on its own opens joint gaps; blend local transforms and
  recompose. Codex: plausible as a prototype, may open joints. Groq: safe.
  - **Partly accepted, as a check rather than a blocker (my estimate, untested):** for a joint shared by two parts, the
    half-step mismatch is of second order, about L x theta^2 / 8. At the measured maximum of 17 deg per frame, that is
    about 1% of the limb length L. Local blending needs the parent links, which the VU1 input does not carry (the RAM
    node records do). The stills can measure joint gaps directly.
- **Camera terms (Codex):** billboards and the 124 camera-turning objects need their own treatment, or they jump while
  the scenery runs smoothly. Accepted; already in the answer above.
- **Billboards:** Codex and OpenRouter agree: never blend sprite-frame flips; snap them, and blend only position and
  facing. Groq's "interpolate the UV offset" is rejected (it would crossfade animation frames).
- **Latency (OpenRouter), accepted and recorded:** a live N+1/2 needs N+1 first. That costs one game frame of display
  delay (33 ms), or else extrapolation. This applies to every interpolation design here, the scenery method included.
- **Rejected:**
  - OpenRouter: "replaying an old buffer with new microcode may fail". The kept buffer carries its own microcode
    uploads.
  - Groq: CPU-side skinning would make matrix blending produce ghost limbs. The model positions of all 160 parts are
    byte-equal between the two lists.
  - Groq misquoted the shuffled control as 0% (it is 10%), and called the 300 instances soldiers (not established).

**My plan after the meeting:**
1. **(i) first, offline, about an hour:** the stills, plus a direct measure of the gap at every shared joint vertex,
   world blending against the hold.
2. **Then (ii):** a logging run over a battle stretch for the pairing-stability check and a motion video. This needs
   the user's OK.

**Battle VU1 capture (2026-12-05 21:00; user-approved runs; files in `work/figcap/`, game data, local only):**
- **Run 1 (user played, logging off):** `play.rec` plus screenshots `shots1/`. Battle of Chang Ban Po. The battle
  starts at about 53 s; the general is close-up from 65 to 75 s.
- **Replay with logging: failed twice at the same place.** After the strategy screen the map opens instead of the
  battle, then the game sits on the council's "Retreat via western bridge". So it is a fixed drift, not chance. The two
  council-only logs were deleted. The user's card was restored and checked both times.
- **Live run (user played with the logger on, VBlanks 3000-5400; ended at 5129):** `live.log.bin` (13.7 GB) with its
  RAM dump at window open, `live.rec`, screenshots `shots3/`.
  - At that speed (VU1 on the game thread, plus logging), the user could not steer the camera onto the general: the
    stretch is mostly the formation view.
  - It holds 692 consecutive logged frames (`figs/s3_scanlive.py`). The entry-0 figure program draws 3,900-5,900 part
    matrices per frame, with 28,000-55,000 vertices on screen: here the soldiers come through the hierarchical figure
    program.
  - The part count changes between frames (for example 5,694 > 5,670 > 5,550), so order pairing must cope with
    changing counts.
  - Not yet checked: that every MSCAL at entry 0 in this scene is the same code as in the exit pair (the scan keyed on
    the entry address only).
- **Next (offline, no run):** the pairing-stability check the team asked for, on these consecutive frames. Per frame
  pair: part count, order and vertex sources; where they change; and whether order or source labels still pair parts
  whose vertices agree under the matrices. **Done: see the next block.**

**Pairing stability across consecutive frames (2026-12-05 late; offline on the live log, no run, nothing
interpolated).** Scripts in `work/interp/battle/figs/`: `s3_extract.py` (log to `work/figcap/parts.pkl`, 692
frames), `s3_pairing2.py` (classes, all 691 pairs), `s3_examples.py` (layout breakdown and sheets),
`s3_distance.py` / `s3_distance_t.py` (classes by camera distance, reach as an argument), `s3_track.py` (61
soldiers followed frame by frame), `s3_lost.py`, `s3_fmtjump.py`, `s3_near.py`, `s3_lod.py`, `s3_lodsheet.py`;
sheets in `sheets/`. Method: each part's first ≤6 vertices go through its matrices into world space. Its partner is
the nearest part with the same mesh (vertex sources and matrix count) within the reach. A match counts only if the
second-nearest same-mesh part is at least twice as far. List order is compared separately (SequenceMatcher over the
mesh labels).
- **The five classes** (battle, A→B, every part of the first-pass figure program):
  - with a 60-unit reach: matched 77.2%, ambiguous 15.7%, format/layout change 0.58%, visibility (off screen or
    behind the camera) 0.73%, new/disappeared 0.28%, unmatchable 5.5%. Unmatchable is the slot-20 layout (35,744
    parts), which has no vertex blocks.
  - **Ambiguous was an artifact.** When only one copy of a mesh was inside the grid reach, d2 was set to the reach
    itself. Measuring the real distance to the other copies moves every ambiguous part to matched: 0 ambiguous in
    the sample, at 60, 100 and 150 units.
  - **Format/layout change was mostly reach.** For 405 of 581 such parts the same mesh is 60-100 units away (fast
    moves), and most of the rest are culled. At a 100-unit reach, soldier format changes go to 0. The one left is a
    real switch (next point).
  - By camera distance at a 100-unit reach, matched is 97.5-99.2% in every band from 1,500 to 8,000 units. The band
    under 1,500 has 11.4% new/disappeared and 5.4% visibility: parts close to the camera at the screen edge and the
    LOD switch below.
- **List order is not identity.** For 23% of matched battle parts the list-order partner is another part at least
  300 units away. Three-frame acceleration checks: the geometric chains are smooth (15,680 under 2 units, 493
  broken); the order chains all have an acceleration of 40 or more (18,267 tested, 1,419 broken). The game reshuffles
  its list. **Geometry plus the mesh label identifies parts, and position in the list does not.**
- **Vertex sources are stable labels.** Over the whole battle, every soldier mesh's count per frame follows the
  soldier count exactly (37-60, culling). No soldier ever trades one mesh for another.
- **Camera distance, one soldier at a time.** 61 anchors were followed through every battle frame. For example,
  track 0 ran 265 frames from 4,896 down to 1,773 units, and tracks 45-56 covered ranges like 1,780-4,800. Result:
  0 mesh switches and 0 changes in the body's set of meshes. Every track ended "lost" because the soldier left the
  screen (last position x ≈ 766 of 640, a culling margin), or at the scene change at frame 589. Soldier-model parts
  never appear closer than about 1,765 units.
- **One real model switch: an LOD swap at about 1,800 units.** A detailed figure (20 rigid meshes plus palette parts)
  is drawn only within about 1,800 units of the camera. At frames 217→218, 384→385 and 474→475 it appears at 1,793-1,799
  units, in the exact place where the previous frame drew a soldier-model body (one soldier anchor mesh plus 4 rigid
  parts). At 638→639, 647→648 and 676→677 it goes back to the soldier model at 1,800-1,804 units. The swap happens in
  one frame step, never back the next frame. Its other disappearances are culling: the spot is below the screen,
  y 535-582, with nothing drawn there next frame, or it is the camera cut at frame 438. Sheet: `sheets/lod_switch.png`.
- **Caveat:** palette3 parts come out about 96,000 units from the camera, so their matrices are not world space (they
  may already hold the view). They pair just as well (98.5% matched), but their camera distances mean nothing. The
  distance statements above use the rigid parts.
- **Verdict:** reliable pairing is possible across consecutive frames for whole armies. It needs geometric nearest
  same-mesh matching, a reach of about 100 units and a real second-nearest test. Over 98% of on-screen battle parts
  then match one to one, there is no true ambiguity, and soldiers keep their model across a 2.8x change in camera
  distance. Three things must not be blended:
  1. parts culled in one of the two frames;
  2. the detailed/soldier LOD swap: whole figure, same spot, about 1,800 units; detected as a set of meshes appearing
     where another set disappeared;
  3. scene cuts.
  For each of these, draw the new frame's figure as is.
- **Not done:** the slot-20 layout (5.5%) has no vertices and needs its own identity. Palette3 world space is not
  understood. The LOD threshold is seen on one figure only.

**Team meeting 17 (2026-12-05 21:35; Codex, OpenRouter nemotron-3-ultra, Groq gpt-oss-120b; brief and answers in
`work/team17/`).**
- **All three:** the evidence is enough to start a prototype. Decompose part matrices (lerp the translation, slerp
  the rotation, keep the scale) rather than lerp each element. Try the matrix source address as a cheap identity.
  Guard against same-mesh soldiers crossing, mirrored parts and skipped updates.
- **Where they differ:**
  - Order of work: Codex wants the skinned (palette) space understood first, because skinned parts are common and
    blending them in the wrong space would look plausible but be wrong. OpenRouter and Groq want the interpolation
    first.
  - Timing: Codex and Groq prefer interpolating between N and N+1 (one frame of delay). OpenRouter prefers
    extrapolating from N-1 and N.
  - LOD swap: OpenRouter and Groq suggest a crossfade. Codex says hold the new frame and test a crossfade later.
- **Their questions, checked at once on the log** (`s3_team17.py`, `s3_detflip.py`, every 14th battle pair):
  - **Matrix address as identity: rejected.** For geometrically matched chains N→N+1→N+2, the address in N+2 equals
    the one in N for only 68% of parts (rigid 15,056 of 22,244; palette 14,794 of 21,718). The buffer slots move
    with the list reshuffle, so geometry stays the identity.
  - **Crossing:** no risk in this capture. The second same-mesh candidate was never within 60 units. Its distance
    ratio is 10 or more for 30,222 parts, between 5 and 10 for 860, and under 5 for only 3.
  - **Mirrored parts:** 1,780 rigid matrices have a negative determinant, but every matched rigid pair is
    positive→positive (22,440), so no part flips. 14% of matched rigid matrices have a scale that is not 1, so
    decomposition must keep the scale (or use a polar decomposition).
- **Plan (mine):** first the skinned space, as Codex says. It is offline and cheap: invert the frame's view
  against a skinned part's matrices and see whether a stable local pose comes out. Then, offline, a rigid-plus-
  skinned stage 3 prototype on the logged frames: N→N+1 with decomposition, and new-frame fallbacks for culling,
  LOD swaps and cuts. Check it against the real N+1 (blend N-1→N+1 at the midpoint, compare with N). No crossfade
  until the user has seen the hold. Slot-20 last.

**Skinned (palette3) space: solved (2026-12-05 22:00; offline, `s4_skin1.py`-`s4_skin3.py`, 10 battle frames).**
- **The "96,000 units" was my own artifact.** The pairing scripts pushed every vertex through all three matrices and
  averaged the results. Matrix 2 is a local matrix near the origin, so it pulled each centroid about a third of the
  way toward the world origin.
- **What the three matrices are:**
  - Matrices 1 and 3 are ordinary world bone matrices, in the same space as the rigid parts. Example: part 9's
    matrix 3 equals rigid part 0's matrix, and its matrix 1 equals rigid part 1's.
  - Matrix 2 is a constant bind offset: an identity rotation plus a small translation (for example (37.6, 3.0, 0)),
    or a mirror diag(-1, 1, -1). It is identical across frames for all 35 skinned meshes seen.
- **Which combination is right,** measured as the distance from each vertex to the nearest rigid vertex of the same
  frame:

  | combination | median | share at 25 units or more |
  |---|---|---|
  | M1·v | 10.6 | 15% |
  | M3·(M2·v) | 10.5 | 17% |
  | M3·v | 22.6 | 47% |
  | the rest | 25 | 90-100% |

  For comparison, rigid parts sit about 10-15 units from their neighbours. So a skinned vertex is a two-bone blend:
  bone 1 directly, bone 2 through the bind offset. The two results differ per vertex (median 4.1 units; under 1 unit
  for 15%, near the joint; 30 units at the 90th percentile). That suggests a per-vertex weight, probably the 4th
  component of the V4 position, which the extractor drops (guess, not read from the microprogram).
- Bones are shared: matrix 1 equals some rigid part's matrix in 2,750 of 5,090 skinned parts, and matrix 3 in 2,225.
  The rest are bones used only by skinned parts.
- Camera distance through M1: 1,659-5,147 units (median 3,340), the same band as the rigid soldiers.
- **What this means for interpolation:** the skinned parts need no space of their own. Blend matrices 1 and 3 like
  any rigid world matrix (decomposed), keep matrix 2 unchanged, and leave the weights to the microprogram on replay.
  Interpolating each distinct bone matrix once covers the rigid and skinned parts that share it.
- **To fix before the prototype:** skinned-part world positions in `s3_pairing2.py` `world()` should use M1·v
  rather than averaging all three matrices. Their 98.5% pairing was measured in the mixed space; recheck it after
  the fix.
- **Rechecked after the fix** (`s3_pairing2.py` now uses bone 1 for skinned parts and a reach of 100; the old version
  is kept as `s3_pairing2_v1.py`). On every 14th battle pair: skinned parts matched 21,731 of 21,982 (98.9%), 0
  ambiguous, 195 at the screen edge, 32 new/disappeared, 24 other matrix layout (the LOD swap). Rigid parts: 22,256
  matched, 2,580 slot-20.

**Stage 3 offline prototype (2026-12-05 22:30; `s5_proto.py`, `s5_sheet.py`, `s5_sample.py`; nothing drawn by the
game, no run).**
- **Test:** for every battle triple N-1, N, N+1 with gaps of exactly 2 VBlanks (133 triples), parts are chained
  geometrically N-1→N→N+1. The in-between of N-1 and N+1 at t = 0.5 is then compared with the real frame N. This
  spans twice the real 60 fps gap, so it is a harder test than the runtime will face. Screen errors use frame N's own
  camera, so they measure object motion only.
- **Methods compared:**
  - hold: N-1 as is, which is what 30 fps shows;
  - lerp: per-element matrix blend;
  - decomp: polar decomposition, with the translation lerped, the rotation slerped and the stretch lerped.

  Skinned parts blend bones 1 and 3 and keep the bind offset.
- **Result** (131,212 chained parts; motion over the triple median 41.6 units):

  | parts | method | screen px, median | 90% | 99% | max | world units, median |
  |---|---|---|---|---|---|---|
  | rigid | decomp | 0.092 | 0.51 | 1.55 | 7.0 | 0.66 |
  | rigid | lerp | 0.094 | 0.56 | 1.63 | 7.0 | 0.67 |
  | rigid | hold | 2.24 | 6.16 | 14.2 | 34.1 | 20.8 |
  | skinned | decomp | 0.079 | 0.44 | 1.57 | 5.8 | 0.55 |
  | skinned | lerp | 0.080 | 0.49 | 1.56 | 5.5 | 0.55 |
  | skinned | hold | 2.21 | 5.80 | 13.4 | 32.5 | 20.8 |

  Blending removes about 96% of the error that holding the frame leaves. Decomp is slightly better than lerp at the
  90th percentile; over 1/15 s the rotations are small.
- **Chain broken** (the part would be drawn as N+1): 1.0% of parts. A further 7,840 rigid parts are slot-20, with no
  vertices.
- **Worst cases** (`sheets/proto_worst.png`, up to 41 world units, frames 552 and 476-553): the real middle pose lies
  off the straight path between N-1 and N+1. These are swings and turns that change speed within 1/15 s. Over the
  real 1/30 s gap, such curvature error shrinks to about a quarter (guess, from the quadratic term).
- **The user's representative sample** (`sheets/sample4.png`; figures grouped by shared bone matrices, in-between vs
  real N, screen px):

  | figure | frame | camera | motion | median | max | held, median |
  |---|---|---|---|---|---|---|
  | ordinary soldier | 475 | 3,971 | 42 u | 0.03 | 0.06 | 3.28 |
  | most bent skinned joints | 403 | 1,685 | 43 u | 0.03 | 1.11 | 6.38 |
  | fastest soldier | 486 | 2,003 | 85 u | 0.54 | 0.57 | 9.87 |
  | detailed figure at the LOD boundary | 386 | 1,795 | 32 u | 0.06 | 0.11 | 4.38 |

  Every chain in these figures was intact. Caveat: the bone grouping splits the detailed figure into pieces, so its
  row covers only 5 of its parts. Soldiers are small on screen, so the sheet shows blobs, but the red in-between sits
  on the green real frame each time.
- **Not covered:** a real picture. This test compares vertex positions, not shaded pixels. Stage 4 would replay the
  VU1 input with blended matrices through the game's own microprogram; that needs a build and a run, so it waits for
  the user's OK. The LOD swap frames themselves fall under "chain broken" and are drawn as N+1.

### Stage 4 plan: replay the VU1 input with blended matrices (2026-12-05 late; plan + preparation code; no game run, no exe build)
Scripts `work/interp/battle/figs/s6_*.py`, test files `work/stage4/` (game data, local only). Preparation code behind
switches, off by default: `app/fig_interp.{h,cpp}`, `K2_FIG_INTERP=scan` (hook in `app/vu1_microvu.cpp` workerMain),
`K2_GS_TRACE_MARKS=1` (`app/gs_pcsx2.cpp`). Not compiled into the exe yet (the file alone compiles at /W4; the exe build
waits for the user's OK).
**Marked traces are not generally readable.** Only these s6 scripts know the type-3 mark records: `s6_buffers.py` uses
them, `s6_cuts.py`, `s6_flips.py` and `s6_dupframe.py` skip them, and `s6_window.py` keeps them (or removes them with
`--drop-marks`). `kzgs_replay` stops at the first record whose type is not 1 or 2 (`external/kzgs/tools/kzgs_replay.cpp`
l.426-427), so a marked trace must go through `s6_window.py --drop-marks` before rendering. Every other trace reader
(the stage 1-3 scripts, `work/stage4/reconcile_*.py`, `scan_*.py`) was written for unmarked traces and has not been
checked against marks.

**Invalid results, kept only so nobody reuses them.** The first ownership checks (`work/stage4/dup/`) ran on
`battle/w1/trim.trace` at k = 20, i.e. its vsyncs 1-61. That stretch holds **no VU1 draw packets** (0 PATH1; 582 PATH3
packets with 16 full-screen uploads of 1.2 MB, a picture every 2 vsyncs, the same make-up as `council.trace` vsyncs
1-60; what the picture is, movie or still, was not checked), so it says nothing about battle drawing, and the
"identical" results came from a compare script that read alpha only (`getbbox` on RGBA; fixed: RGB pixel counts). The
first buffer check (`s6_buffers_w1.log`) ran over the whole of w1 with the old parser (its 52,988 "cut" counts are the
transfer-skip artifact described below) and with the "DISPFB written after" reading only. **None of the w1 numbers are
evidence of anything.** Correction (2026-12-05, `work/stage4/reconcile_composition.log`): an earlier version of this
paragraph called w1 "not the game's GS stream" and guessed the uploads came from the earlier interpolation work; both
were wrong. w1 and `council.trace` each start with about 325 vsyncs of full-screen uploads, then nothing drawn by VU1,
then a real draw stream: w1 from vsync 9242 (1,453,535 PATH1 packets), `council.trace` from vsync 1270 (1,919,827).
Only `battle/battle.trace` is used below.

**Source check (real stream).** `work/stage4/battle_tail.trace` = vsyncs 26200-26319 of `battle.trace` (the frames of
stages 1-2), cut by `s6_window.py`: 336,096 PATH1 packets (VU1 XGKICK output), 22,046 PATH2 packets (58.7 MB of IMAGE
data: textures re-sent every frame), 1,320 PATH3, no record of 1 MB or more, 1,849,372 vertex register writes (XYZ2/3, XYZF2/3; `work/stage4/reconcile_source.log`). Display
changes every 2 vsyncs in 12,931 of 13,047 gaps of the whole battle trace (the rest 3-14 vsyncs: slow frames). **[2026-12-07: scene textures only; HUD textures stay resident. See "Data path".]**

**What the GS stream shows (verified on that window, 59 frames).**
- Each frame's packets all arrive in the one vsync interval that ends with a display change; every packet's last tag
  has EOP and 0 primitives of any type have vertices on both sides of a vsync (`buffers_*.log` check 3 "none"; both
  counters shown to fire on `synth_check3.trace`, `synth_check3.log`); no GIF tag runs past its packet (`s6_cuts.py`,
  `cuts.log`); each of the 4,716 image transfers is split over two packets (TRXDIR, then an IMAGE tag whose NLOOP
  equals the transfer size: normal, not an error) and none is still pending at a vsync (`transfers.log`). Round 3
  fixes: the EOP counter existed but check 3 did not print it; the old span test (`vq % 3`) was wrong for strips and
  fans and is replaced by "does the first vertex after a vsync complete a primitive begun before it". **Parser fix (2026-12-05):**
  the first `buffers_*.log` (now `*_oldparser.log`) reported 2,838 "cut" tags. Cause: after TRXDIR, `s6_buffers.py`
  skipped the transfer's size at the start of the next packet as raw data, which ate that packet's IMAGE tag and read
  its last data qword (3 in 120 cases) as a GIF tag. Corrected on a scratch copy first: the 4,716 changed packets are
  exactly the packets after a TRXDIR packet; checks 1 and 4 are unchanged; 211 draws close a few packets later (same
  pages, same frame). The same skip meant the old "IMAGE unfinished at vsync" check could never fire.
  **Limit of these checks** (Codex round 4 R4-6, accepted): `s6_buffers.py` models vertices and the primitive queue
  from the tags it parses. The synthetic trace proves the listed positive and negative cases only, not every GIF
  encoding or packet-boundary pattern, so "none" in check 3 means none of the cases this parser models.
- **The order of the DISPFB write inside that interval is not in the traces** (no marker existed). Under "written before
  the interval's packets", every one of 1,224,904 kicks draws the back buffer, nothing touches the displayed buffer, and 0
  frames read a page before writing it (draw, blend, depth test, texture, CLUT, transfer; page estimates). Under "written
  after", every kick draws the displayed buffer. Nothing in between. Deciding check: one capture with
  `K2_GS_TRACE_MARKS=1` (needs the exe build and a game run: the user's OK).
- **Rendered (kzgs_replay, software GS):** the present at a display change shows the buffer drawn **before the previous**
  change, not the one drawn just before it (e.g. present at vsync 39 vs buffer 0 drawn in that interval: 232,881 px
  apart; buffer 0 is on screen from vsync 41). So, **in stream order** (the replayed trace, not wall-clock time), when
  flip k puts frame N on screen, frame N+1's packets have already gone to the other buffer. This reading assumes the
  DISPFB order above (unknown until T2) and says nothing about when the GS finishes them.
- **Ownership, insertion before a later frame** (`s6_dupframe.py same|minus2`, k = 20): frame 20's or frame 18's packets
  inserted before frame 20, plus an extra vsync. The inserts were consumed (frame 18's left both dumped buffers 247,033
  and 230,213 px different at the extra vsync; frame 18's re-run reproduced frame 18's buffer exactly). From real frame
  20 to the window end, every present and both buffer dumps equal the original (0 px).
- **Ownership at the proposed insertion point** (`after1|after3`, k = 20): frame N's packets (N = k-1, the frame flip k
  shows) re-run right after flip k, shown at the middle vsync: present identical to the original (the replay reproduces
  the shown picture exactly); frame k-3 there instead: 246,651 px different (consumed). Both change GS memory outside
  the picture (buffer-0 decode rows 448-511, buffer-210 decode rows 384-511, most likely the texture area) at the middle
  vsync only; frame N+2's stream rewrites it, and from the next vsync to the window end every present and both dumps
  equal the original. Batch over k = 8-56: see T1 below.
- Limits: only two 640x512 decodes of GS memory are compared, not all 4 MB (the 210 decode is not the displayed layout:
  its present differs from it everywhere); one 120-vsync window of one battle; no wall-clock timing.

**Design (from the above; the earlier "hold frame N+1 at the GS input, +1 vsync" design is dropped).**
- **Insertion point: the middle vsync, frame N's own stream.** Assumed, in stream order only: if T2 confirms the DISPFB
  order, then when flip k puts frame N on screen, frame N+1's packets have already been sent to the other buffer (the
  rendered reading above). Whether the GS has *finished* drawing N+1 by then, and when, is not known: a runtime
  question for T2 and T6 (unknowns 1 and 2 below). Before the vsync between flip k and flip k+1, replay frame N's VIF1 sends with each paired figure matrix moved halfway
  toward its N+1 partner and the camera block halfway toward N+1's, into N's own buffer, and present it there. Then
  flip k+1 shows N+1 as today. **No added latency is the design aim, not a result:** it holds only if T2 confirms the
  DISPFB order and the stream-order reading above, and T6 shows the replay is complete before the middle vsync (today
  the middle vsync repeats N). It draws into the buffer frame N+2 will use next, so it must be complete and presented
  before N+2's first packet reaches the GS.
- Fallback falls out of it: a part without a partner keeps frame N's matrix and moves only with the halfway camera
  (scenery and every VU1 4x4 draw get camera reprojection from the camera block for free). New parts in N+1 appear at the
  flip, one vsync later. Stage 3's measured errors were for "blend toward the partner", which is unchanged.
- **Kept per frame:** the VIF1 send buffers (moved, not copied: the worker hands them to a frame record instead of
  `ps2xRecycleChainBuffer`, and recycles frame N's when N+1's in-between is built); the VU1 state at the frame's first
  send (16 KB data, 16 KB code, VF/VI/ACC/Q/P/flags through `kzvuGet*`); the scan (`fig_interp::scanSend`).
- **Pairing at runtime:** `fig_interp` per send, mesh label from content (checked: `s6_contentlabel.py`, 50 battle frames,
  147,940 parts, 151 source labels = 151 content labels, 0 splits, 0 merges, so no source addresses are needed),
  paired per program (first and second pass separately), grid of 100 units, second-nearest test 2x, a partner claimed
  twice dropped. Size: 3,894-5,911 figure matrix uploads per frame over 70 sampled frames of the logged battle
  stretch (`work/stage4/reconcile_scanlive.log`; not the brief's 1,000).
- **Substitution:** byte patch of the matrix payloads in a copy of frame N's sends (V4-32 UNPACK, no mask, STMOD 0,
  exactly 64 bytes; anything else is not patched). One result per distinct matrix (bones shared by rigid and skinned
  parts stay consistent); conflicts and failed blends keep N's bytes; the skinned bind offset is never touched. Camera:
  every address-0 block equal to the first; view by rotation slerp and camera-position lerp, P = V^-1 VP lerped (zoom),
  rows 8-20 from N (open: whether lighting rows change between frames).
- **Replay engine:** a job on the VU1 worker between live sends (kzvu is single-instance and bound to that thread): save
  live VU1 state, load N's snapshot, run the patched sends through **our own VIF1 replay interpreter** (not the runtime's
  `processVIF1Data`, which would change live VIF1 registers and send DIRECT/SIGNAL packets to the CPU GS and so to the
  guest), XGKICK and DIRECT output to a replay queue, restore live state. Open risk (stage 1): VU0 micro code writing
  VU1 registers.
- **GS side:** at the middle vsync, the replay queue goes to kzgs before any packet of frame N+2, then that vsync
  presents. If the replay is not complete in time, it is dropped (the middle vsync repeats N, as today). Never stall
  the game thread.
- **Frame boundary:** by the display mark and the buffer each packet draws, not by vsync timing alone; fixed only after
  the marked capture (above).
- **Extrapolation instead:** not needed for latency any more; not planned.
- **Fallbacks (no in-between, middle vsync repeats N):** camera cut (turn over 20 deg or move over 400 units between N
  and N+1; thresholds to fix from data), view not rigid, scan untrusted (unknown VIF code, truncated payload), a gap of 3
  or more vsyncs (slow frames: first version shows no in-between), replay late, display not alternating as above.
  Per part: no partner, conflict, mirror mismatch, not patchable: N's matrix. Billboards (0x3000) and the
  camera-turning 0x2000/2eaa8374 objects keep N's EE-side camera terms (known limit). Slot-20 parts (no vertices): N's
  matrix unless their matrix bytes equal a paired bone.

**Still unknown (none of it is answered by traces, which carry order but no time):**
1. Whether the replay reaches the GS early enough to change the middle-vsync present: needs a runtime log per frame of
   flip time, replay submitted, middle-vsync present and first packet of N+2 (T2, T6).
2. Whether the GS has finished that work before the buffer is shown: kzgs runs on its own thread; the present must
   follow the replay's completion, measured with the present sequence number and a check that the presented picture
   is the in-between (T6: a readback hash differing from N's when figures moved).
3. Whether the behaviour holds across frames and scenes: T1 covers one 120-vsync battle window and nothing else.
   Before the runtime work counts as safe: the council stretch of `council.trace` (vsyncs 1270-1818), new real captures
   (the T2 run can provide them) of another battle, a camera cut, a slow frame (3+ vsyncs), menus and the movie path,
   each with the source checked first as above (w2-w4 have not been checked at all).

**Test plan (limits fixed now, before any result).**
- **T0 (offline, done):** content label = source label (above). Blend math: `work/stage4/fig_selftest.cpp`, 11 checks
  (rotation direction, endpoints, mirror, camera endpoints and halfway position, cut refusal): all pass.
- **T1 ownership batch (offline, done):** pass = for every k, after1's middle present equals the original (0 px),
  after3's differs, and every later present and buffer dump equals the original (0 px). Any difference: fail.
  **What T1 can prove: stream order only** (a replay placed at that point in the GS stream leaves nothing the game
  needs). It says nothing about time: whether the replay gets there before the middle vsync and is finished when shown
  (unknowns 1 and 2) is T2/T6 alone. A T1 pass is never quoted as timing evidence.
  **Result (2026-12-05, `work/stage4/dupr/batch_after.log`): PASS on 9 values of k (8, 14, ..., 56) of
  `battle_tail.trace`.** after1 middle present 0 px from the original each time; after3 244,545-253,028 px (consumed);
  0 px in every present and both buffer dumps over the 5 vsyncs after each insert. Limits: one battle window, 5 vsyncs
  (about 2.5 frames) after each insert, two 640x512 memory decodes, not all 4 MB. Other scenes: not tested. `council.trace`
  vsyncs 1270-1818 hold a real draw stream of the council scene (370,000-487,000 PATH1 packets per 100 vsyncs from
  1401), so T1 can be repeated there after the same source check (not done; its vsyncs 1-60, checked earlier, are the
  upload stretch).
- **T2 marked capture (needs the exe build and one game run):** `K2_GS_TRACE=... K2_GS_TRACE_MARKS=1`, a battle stretch.
  Pass = the DISPFB change comes before every packet of its interval in at least 99.9% of frames and no packet draws the
  displayed buffer; also count packets arriving between flip k and the middle vsync (wall clock): the design needs 0.
  Fail = otherwise: the insertion point is wrong and the design goes back to the plan.
- **T3 scan mode (same run as T2 if the user agrees):** `K2_FIG_INTERP=scan`. Pass = matched at least 97% of parts with
  vertices in battle, 0 unknown codes, 0 truncated sends, scan + pair at most 1.5 ms average and 4 ms maximum per frame
  on the worker.
- **T4 offline replay identity (kzvu, `live.log.bin`):** our VIF1 replay interpreter on the logged sends, starting from
  the logged VU memory, warm-up one frame. Pass = every KICK packet of 50 consecutive frames byte-identical to the log.
  Any mismatch: fail (the engine, not the blend, is wrong).
- **T5 offline motion check (kzvu + kzgs_replay):** for 2-vsync triples N-1, N, N+1, replay N-1's stream with matrices
  and camera moved halfway toward N+1, render, and compare with the real N, against holding N-1 (what 30 fps shows).
  Limits: figure vertices in the kicked packets, median at most 0.15 px and 99th percentile at most 2.0 px from real N
  (stage 3: 0.09 and 1.55); pixels inside the figures' screen boxes: the in-between's mean absolute difference from real N
  at most 30% of the hold's; scenery pixels (camera only) at most 50% of the hold's. Over a doubled gap, so harder than
  the runtime. Fail any: no in-between until understood.
- **T6 runtime (needs the user's OK):** guest VBlank/s unchanged within 1% against the switch off, in-betweens shown in at
  least 95% of 2-vsync gaps in battle, new pictures/s 60 in a still-camera battle stretch; then the user's eye.

### Stage 4 result: T2 marked capture (2026-12-06): FAIL on (c); T3 not run
**T2: FAIL (limit (c) missed; the plan's rule: FAIL = any limit missed), without the live scan, with the trace writer
in the GS hook.** Exe run-id: exe
2026-12-05 23:56:06 124236288 bytes; project e5de552+dirty; fork d7a04c1+dirty (env PS2X_LOOP_CYCLES=4 PS2X_PERF_LOG=1
PS2X_VU1_THREAD=1, K2_GS_TRACE_MARKS=1, K2_GS_UPSCALE=2; K2_FIG_INTERP unset). Order evidence only (arrival at the GS
hook); nothing here is a timing claim about when the GS finished. Run plan `work/stage4/t2t3_plan.md`, criteria fixed
before the run, ledger `work/stage4/t2plan_findings.md`.
- **2 attempts.** Run 1 INVALID on on-course check 2 (replay drift at the war council: battle loaded at vsync 11476 vs
  8455; the known intermittent drift of this recording, 5 of 28 earlier replays); its trace was not read. Repeat approved
  by Codex and Fable under the user's delegation ("I give them permission to approve more testing"); the user later
  allowed up to 5 runs.
- **Run 2 on course:** checks 1-2 PASS (`work/stage4/t2/oncourse.txt`: same overlays and stream LBNs, battle at
  8439-8700 vs 8455-8756); check 3 PASS (Fable confirmed: in step with the reference at equal vsync; sheets
  `work/stage4/t2/cmp_run2_samevsync.png`, `run2_end.png`); check 4 PASS (trace clean, vsyncs 22466 and per-path packets
  97,208,957 / 5,843,801 / 246,104 equal the log's `[gs] pcsx2` line); check 5 PASS (0 INVALID lines in the battle stretch).
- **Content limit (Fable):** run 2 is slower under the trace writes (22,466 vsyncs in 500 s vs 26,319), so the stretch
  covers the battle intro, the tutorial boxes over the 3D battlefield and about 45 s of real-time command view with units
  marching; it does not hold the melee (the reference reaches it after vsync ~22,400).
- **Battle stretch:** from vsync 8733 (shot 29, first 3D battlefield shot after the efdet01 load, between rate lines 8385
  and 8942, linear) to the end, 6,718 flips. The plan's cross-check (every frame interval over 10,000 packets, column
  `packets_in_mark_interval` of `s6_t2.csv`) does **not** hold: 1,673 frames have 10,000 or fewer there (counted flip
  to flip instead, 1,513 gap-2 frames are still below), spread over the whole stretch (tutorial boxes, fades, the command
  view; the 10,000 figure came from melee frames). The verdict does not depend on the start: (c) is missed in every
  1,000-vsync block from 8,000 to 22,000 (fewest: 1, in block 19,000).
- **(a) before: PASS.** 6,718 of 6,718 frames "before" (100.0000%): the display write reached the GS hook ahead of every
  packet of its interval; 0 empty, 0 unresolved (whole trace: 11,063 of 11,064, one empty).
- **(c) packets in the first interval after a flip: FAIL.** 328 of 6,718 flips have packets there (limit 0): 214 of
  6,557 gap-2 flips, and 114 of the 160 flips with gaps of 3 or more (exact gaps in `s6_t2.csv`: 3 to 18; the last
  flip, gap open, had none). Packets in those intervals: median 14,065 (min 18, max
  20,853), against a median of 15,845 per mark interval, so usually a frame's worth of packets (by count) lands in the
  interval the design keeps free. Information, not a rule: the share rises as the guest slows (1.8% of flips in perf windows at 57+
  VBlank/s, 5.9% at 45-57, 9.1% under 45), so the trace write load (the scope above) likely adds to it, but (c) is also
  missed at full speed. Normal pattern: in 6,343 gap-2 frames the display write comes first, a whole frame's worth of
  packets follows in the same interval, and the interval after the flip is empty.
- **(b) draws into the displayed buffer: PASS (0).** `work/stage4/t2/buffers_battle.log` (prefix parsed from boot,
  counted from vsync 8733): all 475,602,144 vertex kicks target the back buffer; front-buffer access none; 0 front kicks
  ahead of the display mark (order unresolved), 0 in an interval without a mark; 0 after the last vsync record. So the
  packets in the 328 first intervals of (c) draw into the non-displayed buffer.
- **(d) primitives with vertices on both sides of a vsync: PASS (0).** Information beside it: 12 PATH2 IMAGE transfers
  unfinished at a vsync (uploads, none into the displayed buffer; not a (d) item in the plan); one frame's draws span
  1 interval in 6,390 frames, 2 in 232, 3-6 in 96.
- (b) and (d) were not needed for the FAIL (plan: FAIL = any limit missed); they decide the next step: the buffer model
  holds, so only the unconditional insertion is ruled out (team meeting, `work/stage4/next_move_meeting.md`).
- **Next (planned, not authorised):** a counter run in the design's configuration (no trace, scan on) measuring the share
  of gap-2 flips with a quiet first interval, as a go/no-go for a conditional middle-vsync insertion (gate: "N+1 closed at
  flip k"). Plan and criteria: `work/stage4/counter_run_plan.md` (reviewed by Codex and Fable, no open issues). Needs
  the user's OK: new `app/flip_counter.{h,cpp}`, two hook calls in `app/gs_pcsx2.cpp` (outside the trace writer), an app
  build, offline validation against the T2 trace, then one 500 s run (run 3 of 5).
- **Consequence (plan: "Fail = the insertion point is wrong and the design goes back to the plan"):** the middle-vsync
  insertion point cannot assume a free first interval after a flip: in about 3% of 2-vsync frames (and more when slow),
  packets reach the GS hook between the flip's vsync record and the next vsync record (the middle vsync, in hook
  arrival order, as the plan defines it); which frame they belong to, and when the GS drew them, is not in the trace. The design
  needs to handle that (detect the frame's sends before inserting, or another insertion point) before T3-T6. **T3 not
  run** (plan: only after a T2 PASS). Outputs: `work/stage4/t2/s6_t2.log`, `s6_t2.csv`; trace kept locally (46 GB).

### Stage 4 counter run (run 3 of 5, 2026-12-06): INVALID on check 1 as written; numbers information only
- **Authorised by the user** ("Yes" to: counter code, app build, offline check, one 500 s run). Code: new
  `app/flip_counter.{h,cpp}` (`K2_FLIP_COUNT=1`, off by default), hook calls in `app/gs_pcsx2.cpp` at the trace's record
  points (trace writer unchanged), final line appended to the `[gs] pcsx2` stats. Uncommitted.
- **Offline validation: PASS.** `work/stage4/counter/flip_driver.exe` feeds traces through the same `flip_counter.cpp`;
  `compare_flip.py` against `s6_t2.py`: run 2's 46 GB trace, 11,063 per-flip records equal `s6_t2.csv` row by row, and
  every table, total, no-circuit count and the packets after the last vsync equal `s6_t2.log` (`compare_t2.log`); the
  three synthetic traces (open last flip, excluded last flip, off/split displays, gap 1) equal too.
- **Build:** exe 2026-12-06 03:00:15, 124,244,480 bytes (only `gs_pcsx2.cpp`, `flip_counter.cpp` recompiled); project
  e5de552+dirty, fork d7a04c1+dirty. Run: `work/stage4/counter/run3.sh`, log `work/counter-run3.log`, shots
  `work/shots/counter-run3/`, evaluation `work/stage4/counter/run3/eval.txt` (`eval_run3.py`). Card restored.
- **On course:** check 1 **FAIL as written** (9 overlay switches, not 7: the untraced run reached 30,003 vsyncs against the
  traced reference's 26,319 and loaded efevt16 after 26,269 and efihasha after 28,082, both beyond the reference log's end
  at 26,261; the first 7 and the 3 stream LBNs are equal; two earlier untraced replays load the same 9). Codex
  (`work/stage4/codex/run3_result_codex.md`): **INVALID**, the QFI numbers are not usable under the plan. Check 2 PASS
  (efdet01 8454-8757), check 3 PASS on my reading (battle on screen to the end, 4 same-vsync pairs in step;
  `run3/cmp_samevsync.png`, `sheet_a.png`, `sheet_b.png`; not reviewed by Fable), live hook check PASS (counter totals =
  `[gs]` line), load PASS (-0.9% / -2.1%), scan ran PASS, dropped presents 0.
- **Information only (not a verdict; the run is INVALID):** battle stretch (from 8757): 97.93% QFI of gap-2 flips, 97.44%
  of all flips, but blocks 29194-29498 at 88.0% and the last block (150 + 43 merged) at 0.0%; melee (from 24760): 91.59% /
  90.03%. Every 150-flip block from 8758 to ~29,190 is 99-100%; from ~29,450 to the end every gap-2 flip's first interval
  holds ~27,000 packets (a whole frame's worth), during the "Volley" special, in the last rate window with game_fps 27.9
  and slow_frames 41 (earlier windows 30.0, 0-1). Under the plan's limits such a run would FAIL on the block floor (and
  the melee ratios). T3 numbers (information, "NOT PASSED: 4 ms per-frame limit not judged"): matched 98.6%, unknown codes
  0, truncated 0, frame_ms_avg 3.81 (44,897.8 ms / 11,775), frame_ms_max 13.0.
- **Check 1 amended for the next run** (`work/stage4/counter_run_plan.md`, Codex `run3_amend_codex.md`: a broader rule,
  not fitted to run 3 if frozen before the run): frozen sequences, nothing else changed.

### Stage 4 counter run 4 (run 4 of 5, 2026-12-06, user's "Yes"): valid; battle FAIL, melee FAIL
- Same exe (03:00:15) and script as run 3 (tag only: `work/stage4/counter/run4.sh`), scan on, no trace. Log
  `work/counter-run4.log`, shots `work/shots/counter-run4/`, outputs in `work/stage4/counter/run4/` (`check1.txt`,
  `oncourse.txt`, `eval.txt`, `sheet_all.png`, `cmp_samevsync.png`). Card restored.
- **On course: valid** (Codex `work/stage4/codex/run4_result_codex.md`). Amended check 1 PASS (`check1_amended.py`: the
  reference's 7 overlays in order, LBNs equal, efevt16 after 26,268, efihasha after 28,081); check 2 PASS (efdet01
  8452-8754); check 3 PASS on my reading (battle to the end, same scene sequence as run 3, 4 same-vsync pairs in the same
  scene; not reviewed by Fable); live hook check PASS (30,001 vsyncs, 157,625,182 / 9,860,884 / 331,509 packets = `[gs]`
  line); load +0.2% / -1.2% PASS; scan ran PASS (11,767 frames); dropped presents 0.
- **Battle stretch** (from vsync 8754, shot 29; to 29998): 10,586 flips, 10,522 gap-2, 10,329 QFI: **98.17%** of gap-2,
  **97.57%** of all flips (both over the PASS limits), but the block floor is missed: 70 blocks of 150 gap-2 flips (the
  last merged with the remainder: 150 + 22 = 172), every block judged; under 90%: only the last, vsync 29503-29998, at
  **0.0%** (the block before it, from 29197, 91%; all earlier blocks 99-100%). **FAIL** (block floor).
- **Melee stretch** (from 24456, shot 81 "Entered battle with Yue Jin"): 2,739 flips, 2,684 gap-2, 2,495 QFI: **92.96%** /
  **91.09%** (below MARGINAL) and the last block (150 + 134 merged, 29273-29998) at 34.5%. **FAIL** (ratios and block floor).
- Where it fails (the same as run 3): from ~vsync 29,500 to the end every gap-2 flip's first interval holds ~27,000
  packets (a whole frame's worth), during the in-battle "Volley" special; last rate window game_fps 27.3, slow_frames 53
  (earlier ~30, 0-1). What the packets are (which frame, when the GS drew them) is not in the count.
- T3 numbers (information, "NOT PASSED: 4 ms per-frame limit not judged"): matched 98.6%, unknown codes 0, truncated 0,
  frame_ms_avg 3.80 (44,739.8 ms / 11,766), frame_ms_max 13.1.
- Plan rule on FAIL: a scan-off run (run 5, approved by the user in advance; Codex: as the plan calls for, on-course
  "scan ran" replaced by "scan off").

### Stage 4 counter run 5 (run 5 of 5, scan off, 2026-12-06): INVALID (replay drift); nothing read
- `work/stage4/counter/run5.sh` (run 4's script with `K2_FIG_INTERP` unset; env logged in `run5/env.txt`: K2_FLIP_COUNT=1,
  no K2_FIG_INTERP). Log `work/counter-run5.log`. Card restored.
- Check 2 **FAIL**: efdet01 loaded at 11,476-11,778 against the reference's 8,455-8,756 (about 3,000 vsyncs, ~50 s
  late): the war council (warconf) stayed on screen from ~vsync 8,000 until efbase at ~11,400, the known drift of this
  recording (T2 run 1; about 5 of 28 earlier replays). Check 1 (amended) passes on what it reached (7 overlays; the run
  ended before efevt16). Under the plan the run is INVALID; its QFI numbers were not read. Whether the scan being off
  makes the drift more likely is not known (one run).
- **State:** the user's 5 runs are used. The scan's share in the late-melee FAIL (runs 3-4) is not measured; a repeat
  of the scan-off run needs a new OK.

### Stage 4 counter run 6 (scan off, repeat of run 5 approved by the user, 2026-12-06): valid; battle PASS, melee PASS
- `work/stage4/counter/run6.sh` (run 5's script; env: K2_FLIP_COUNT=1, no K2_FIG_INTERP). Log `work/counter-run6.log`,
  shots `work/shots/counter-run6/`, outputs `work/stage4/counter/run6/` (`check1.txt`, `oncourse.txt`, `eval.txt`,
  `sheet_all.png`, `cmp_samevsync.png`). Card restored. Codex `work/stage4/codex/run6_result_codex.md`: valid.
- On course: amended check 1 PASS (efevt16 after 26,270, efihasha after 28,083); check 2 PASS (efdet01 8455-8757); check 3
  PASS on my reading (same scene sequence as runs 3-4, 4 same-vsync pairs; not reviewed by Fable); live hook PASS
  (30,001 / 155,402,439 / 9,845,910 / 332,147 = `[gs]` line); load -1.6% / -2.1% PASS; scan off (no `[figinterp]` frame
  lines); dropped presents 0.
- **Battle** (from 8757, shot 29): 10,612 flips, 10,602 gap-2, 10,577 QFI: **99.76%** / **99.67%**, 70 blocks, worst
  92.86%: **PASS**. **Melee** (from 24460, shot 81): 2,765 flips, 2,763 gap-2, 2,740 QFI: **99.17%** / **99.10%**, 18 blocks,
  worst 92.02%: **PASS**.
- **Runs 4 and 6 side by side** (gap-2 flips with packets in the first interval, per 250 vsyncs from 28,000): run 4 (scan
  on): 0, 0, 0, 0, 0, 13/122, 92/92, 81/81; run 6 (scan off): 0, 0, 0, 0, 0, 0, 9/125, 9/125. Last rate window: run 4
  game_fps 27.3, slow_frames 53; run 6 30.0, 0.
- **Reading (Codex's wording):** in these replays, the scan-off run passed the quiet-first-interval statistic in both
  stretches; the scan-on run failed it in the heaviest late scene, where game fps was lower and slow frames higher. This
  is consistent with the scan's overhead (it runs on the VU1 worker) contributing to the late failure, but one valid run
  per condition does not establish causation. The statistic counts packet arrivals; it does not attribute frames or
  measure worker-queue state or GS timing. A PASS here is not a T6 verdict.
- **Check 3 review (Fable and Codex, independent, 2026-12-06, at the user's request):** material is in
  `work/stage4/counter/run6/review/`: sheets, `run6.csv` / `ref.csv`, `disputed_pairs.png`. The answers are
  `work/stage4/codex/run6_check3_fable.md` and `run6_check3_codex{,_r2,_r3}.md`.
  - **Mapping fault (found by Fable):** shot names carry wall-clock seconds, but `game_time` is `vsync / 59.94`
    (`app/main.cpp:326`). My new sheet script `shot_vsync_sheet.py` mapped one onto the other, which mislabelled the
    reference's shots by up to about 3,000 vsyncs, because the reference ran slowly in places. It is fixed: wall time is
    now rebuilt from the vsync steps and the measured rates. Codex's round-1 pairs came from the wrong table and are void.
  - **Not affected:** the run's battle and melee starts. `oncourse.py` places shots by the log position of their "saved"
    line. My earlier 4 pairs are correct under the fixed mapping.
  - **Battle to the end:** both reviewers say yes: shots 29-99 are battle or in-battle screens.
    - The black shot 84 is matched by the reference's shot 94 (Δ76, minimap only) and follows a recorded Cross press.
    - Shots 89-99 (efevt16 event, commands, Volley special) have no reference; the reference ends at vsync 26,319.
      Run 4 shows the same pictures.
  - **Same-vsync pairs:** in step up to about vsync 25,235.
    - Fable found 8 matching pairs: run 6 shots 45, 47, 57, 65, 67, 72, 81 and 84 against reference shots 49, 51, 63, 72,
      74, 79, 91 and 94.
    - In round 3 Codex agreed on 55/61, 56/62 and 84/94.
    - After the Cross press at 25,235, the melee camera differs. In 85/95, 86/96 and 87/99, run 6 (and run 4) view Luo
      Luo's unit, while the reference views Zhang Fei's melee. HUD strengths differ by up to about 30, and one AI message
      comes earlier in run 6. **Both reviewers say this is more than unit-position drift.**
    - Fable also saw a tutorial dialog phase at vsyncs 17,400-18,500 that can't be told apart from a 100-300 vsync slip.
      The runs agree again from 18,650.
  - **Verdicts:**
    - Fable: PASS on the check as written, with the late view difference and the mapping fault recorded.
    - Codex: CAN'T TELL. Round 2 rested on two claims the tables contradict: that no pair is within ±150 after 25,000,
      and that Mei Sanniang appears at 55/61 in one run only. Round 3 saw only the composite. Its round-3 description of
      81/91 ("Mei Sanniang against a darkened background") also does not match the pictures.
  - **Codex round 4 (three explicit questions, at the user's request; all images attached;
    `run6_check3_codex_r4.md`):**
    - Late pairs 84/94, 85/95, 86/96 and 87/99 are within ±150 (Δ76, 67, 103, 124). Its first sentence says the opposite,
      but its answer for each pair says yes.
    - It says the Mei Sanniang panel does not match. That is wrong for 50/55: `review/mei_50_55.png` shows the same
      banner, portrait, name plate and position in both runs. At 56/62 the reference panel is part-drawn (the name plate
      in the same place, the banner not yet open), so it is the same panel at another point of its animation. Neither
      run shows the panel at 55/61.
    - Verdict: **PASS** on the check as written, with the late camera difference as a reservation. It said the Mei
      differences don't affect the verdict.
  - **My reading:** check 3 as written (battle to the end, at least 3 same-time pairs in step) is met.
- **Next move (2026-12-06, not authorised):** `work/stage4/next_move_plan.md` draft 2, after independent reviews by Fable
  and Codex (`work/stage4/codex/next_move2_{fable,codex}.md`).
  - The worker budget, recomputed from the existing logs:
    - a battle frame is one send;
    - worker stream ≈ 1.58 × `vu1=`: 14.3 ms median, 23.6 ms at the Volley;
    - a same-worker replay fits if (1 + c) × stream + 1.7 + 2 ≤ 33.3 ms. The Volley fits at no c; elsewhere c decides
      (44 of 70 windows at c = 1.0, 68 at 0.63).
  - New risks: a replay on the worker stalls the game thread at every `vu1Sync`; "N+1 closed" needs frame-stamped jobs;
    the kzvu shim statics; `max_late_ms` is reset every frame.
  - Proposed:
    - scan and pairing off the worker (a decision);
    - T4 with a full replay-cost line to measure c, with a decision rule fixed beforehand;
    - a per-frame timeline run only if c ≤ 0.9;
    - alternatives: cut the live worker cost (unpack 37%, kicks 27%), a second VU1 instance, adaptive in-betweens with
      a camera-only fallback.
    - The late melee view difference (from about 25,235 to the reference's end, roughly the last 30% of the melee
      stretch's reference overlap) is an open reservation. It does not touch the run 4 against run 6 comparison, because
      both runs show the same views. It does mean the melee stretch was not drawn exactly as in the reference.
    - The load check (per-vsync medians within 15%) passed.
- Not done: no commit; T4 onward not started (needs the user's separate authorisation).

### Stage 4 result: T4 offline VU1 replay identity and cost factor c (2026-12-06, user-approved, offline only): PASS; c ≈ 0.72 (middle band)
No game launch, no exe build, no commit. Tool and outputs in `work/stage4/t4/` (game data stays local):
`t4_replay.cpp` (our VIF1 replay interpreter + kzvu, built by `build.bat` against the game build's `kzvu.lib`), `t4_c.py`
(c from the CSVs and run 6), logs `full.log`, `time2.log`, `time3.log`, `notimer.log`, `final.log`, `diag_all.log`,
`snap3.log`, `final4.log`, `snap4.log`, CSVs of the same names, `run6_windows.txt`. Codex review in
`work/stage4/t4/codex/` (rounds 1-5).
- **Method.** Input `work/figcap/live.log.bin` (692 frames of the Chang Ban Po formation view, VU1 inline). kzvu starts
  from VUDM/VUCD with the game's config (clamp 1, flag hack, no IbitHack, no XgKickHack). Every send is replayed in order
  through our own VIF1 interpreter. It follows the fork's `processVIF1Data` exactly, including its non-hardware choices,
  because the test is byte identity with what that code produced. It covers UNPACK in all formats with CL/WL, masks and
  modes, STCYCL/STMASK/STROW/STCOL/OFFSET/BASE/ITOP/STMOD, MPG, MSCAL/MSCALF/MSCNT, the FLUSH family, and
  DIRECT/DIRECTHL with the pending-IMAGE continuation. DIRECT goes to its own queue, never to VU1.
  - XGKICK packets go to a list and are compared with the KICK records afterwards, outside the timed region.
  - FBRST is not logged and is set to 0.
  - The first send's data commands before its first MSCAL are skipped, because VUDM already holds them.
- **Identity: PASS.** Warm-up frame 0, judged frames 1-50: 618,850 kicks, 0 mismatches in count, order (start address)
  or bytes. Beyond the rule, **all 692 frames** are identical: 9,487,976 program runs, of which MSCALF 1,384 and MSCNT
  8,316,986. There were 0 budget stops, 0 unknown VIF codes and 0 truncated UNPACKs.
  - The DIRECT queue equals the logged path-2 packets in every frame but frame 0, whose pre-MSCAL DIRECTs are skipped by
    design. 0 path-2 packets exceeded the logger's 256 KB cap, so that comparison covered whole packets here. It is not
    part of the pass rule.
- **Causes the brief asked about (`--diag`, all 692 frames):** VIF state at each MSCAL against RUNB (pc, top, itop),
  each UNPACK's state against UNPA, the qwords changed between runs against RUNB's list, and the qwords changed by each
  run against RUNE's.
  - Every mismatch is in warm-up frame 0: 2,668 run states and 3 UNPACKs, all from VIF TOPS being unknown at log start.
  - From frame 1 on there are 0 mismatches of any kind. So in this stretch nothing outside VIF1 changed VU1 data
    memory between programs: no EE store, and no VU0 write to VU1 memory.
  - VU0 writing VU1 *registers* would not show in these lists, but with all kicks identical it changed nothing here.
    For this stretch the open risk is closed; other scenes are not tested.
- **Snapshot replay (`--snapshot`, the runtime's own cycle):** per frame, save the VU1 state at the frame start, run the
  frame (the live pass), save the end state, load the start state, replay the frame with kicks compared to the log
  again, restore the end state and go on.
  - The state is data and code memory, VF, VI 1-15, status, MAC, clip, R, I, Q, P, TPC, ACC and our VIF registers.
    TPC was added after Codex round 1: MSCNT continues at TPC. No frame starts with an MSCNT, so TPC at a frame start is
    always reset by an MSCAL here.
  - Result: **691 of 691 frames identical**, and every following live pass is still identical after the restore.
  - Save, load and restore cost 1.6-2.7 µs each (median). The replay costs 0.986-0.988 × the frame's own live pass.
    That includes the JIT re-validation after code memory is put back: every frame has 39-90 MPGs.
- **kzvu shim statics** (`KzvuShims.cpp:140-178`):
  - **Divert:** the XGKICK callback is one static function pointer set by the config. In the tool it fills the replay
    list, and every kick reached it. A runtime replay can divert the same way, with a mode flag in the one callback.
  - **Partial packet:** the in-place path delivers from VU1 memory only while `s_gif_buf` is empty; anything else is
    delivered from the buffer, which is outside VU1 memory.
    - All 9,487,976 deliveries came from VU1 memory, and every frame has kicks. So the buffer was empty before every
      delivery, and hence at every frame boundary except possibly after the log's last frame.
    - With XgKickHack off, `mVU_XGKICK_` hands over the whole packet in one call (two for a wrap), so a leftover tail
      would need a malformed packet.
    - Not measurable directly: kzvu has no accessor for the buffer. The runtime should add one and refuse a replay
      while it is non-zero.
- **Timing, idle PC** (median per frame, warm-up left out, 691 frames, sends 4.5-6.1 MB, 10.5k-15.1k kicks): replay
  7.75-8.17 ms = **VIF1 3.59-3.66 + VU1 3.89-4.32 + diverted kicks 0.23-0.25**, over 4 runs. Without the clock inside
  the kick callback the total is 7.74 ms, so the timer costs nothing measurable. That is 0.55-0.58 µs per program run.
- **c, the replay cost ÷ the same frame's live worker stream.** The log has no live worker time of its own (VU1 ran on
  the game thread under logging), so the live stream is inferred from run 6 (scan off, threaded worker):
  - **c_A, same-work anchor (primary): 0.716-0.724** in the three clean runs, 0.684 in the fourth (VU1 time drifted up).
    Per-frame p5-p95 is 0.69-0.74.
    - Live stream = 2.767 × the replay's VU1-pure time. 2.767 is run 6's stream/VU1-pure over its 9 slow battle frames
      with one send each (range 2.66-2.89). Live split: unpack 36.4%, VU1 36.1%, xgkick 27.1%.
    - The replay runs the same programs on the same engine, so c_A amounts to "live minus the GS hand-off, plus the
      divert": (VIF + VU1 + divert) / (2.767 × VU1).
    - Assumption, inferred: the replay slows under live conditions as much as the live stream does.
  - **c_C, per-run anchor: 0.575-0.604.** Live = 0.962 µs per program run, the median of 72 run 6 battle windows
    (0.919-1.379). It compares offline time with live time of other frames, so it carries the offline speed advantage
    (no game or GS thread competing) and reads low.
  - **c_B, per-MB anchor: 0.64-0.67.** A content-dependent cross-check only.
  - **Live instrumentation:** run 6 ran with `PS2X_PERF_LOG`, which reads the clock twice per program run and twice per
    kick, at 19.6 ns per `steady_clock::now` (measured, `clockcost.cpp`). That is about 1.2-1.4 ms of a ~14 ms live
    stream (~9%).
    - Corrected, inferred: **c_A ≈ 0.75**, c_C ≈ 0.63.
  - **Snapshot cycle** (save live + load N + replay + restore): c_A 0.68-0.71, the same as the plain replay.
- **Volley coverage: not covered.** The logged sends are 4.5-6.1 MB; the Volley's are about 11 MB (run 6 window 29894:
  24,808 runs and 23.6 ms of stream per frame).
  - c at the Volley is **extrapolated**: c_A is scale-free if the split holds (0.68-0.72); c_C gives 0.58-0.61.
  - The replay there would take about 14 ms offline.
  - Under the plan's window, (1 + c) × 23.6 + 3.7 ≤ 33.3 needs c ≤ 0.25, so the Volley still fits at no measured c.
- **Decision rule (fixed beforehand): c is in the middle band (0.65 < c < 0.9) → adaptive (2b) at best; the user
  decides.**
  - By the plan's zero-run table, c ≈ 0.72-0.75 fits about 63-64 of 70 windows, against 68 at 0.63 and 53 at 0.90.
  - Only c_C, the anchor known to read low, falls under 0.65.
  - The replay's own cost is fixed by its make-up: it saves only the GS hand-off (27% of the live stream) and adds about
    3% for the divert. So the plan's alternative 1 (cut the live unpack and VU1 cost) lowers both terms of the budget,
    while a cheaper replay alone cannot get below about 0.7.
- **Limits:**
  - One battle stretch: the formation view of Chang Ban Po, 692 frames. Other scenes, cuts and slow frames are not
    replayed.
  - The live baseline is inferred from another run (run 6, same battle and route family), not measured on these frames.
  - The VIF1 interpreter matches the fork's semantics, not hardware. A future fork change to `processVIF1Data` would
    need the same change here.
  - Timings are offline on an idle PC; the runtime's contention is not included (it is what c_A assumes away).
  - The snapshot test replays each frame right after its live pass (warm JIT, warm caches), while the runtime would
    replay N after N+1's live sends.
- **Codex review** (`work/stage4/t4/codex/round1*.md`, `round2*.md`): round 1 found no issue in the VIF semantics, the
  pass window, the timing split or the c computation, and raised 4 items. Each was answered:
  - snapshot: TPC added; the shim-buffer inference above;
  - record bounds: checked, fail closed;
  - DIRECT prefix: counted, 0 over the cap;
  - c limits: kept with the numbers.

  Later rounds:
  - Round 2 accepted the TPC fix, the shim inference (for this log, not after its last frame) and the timing correction,
    and raised 3 tool items: truncated-log detection, the DIRECT declared size, and integer pointer compares.
  - Round 3 raised 4 items. One was rejected (`Frame::clear` does clear the DIRECT queues). The others were fixed: exit
    codes, unknown records fail closed, and the UNPA layout assert.
  - Round 4 raised 2 CLI items, now fixed: the exit-code precedence and `--frames` giving no verdict.
  - **Round 5: "no issues".**
  - Final tool run `final4.log`: PASS, exit 0, log read to its clean end (13,728,737,929 bytes), 0 unknown records.
    Snapshot run `snap4.log`: 691 of 691 frames identical.
- Not done: T5/T6, any build or run, any commit (each needs the user's OK).
- **User's decision (2026-12-06, after T4): adaptive 2b.** An in-between is made only when the replay fits the frame's
  window; otherwise the middle vsync repeats N, as today. No more work on alternative architectures (second VU1
  instance, cutting the live worker cost, kicked-vertex transforms) unless the next test exposes a problem. Next is the
  per-frame timeline run (plan C in `work/stage4/next_move_plan.md`), read as 2b coverage at the measured c (0.72 and
  0.75). It needs the user's OK for the code, the app build and one run.
- **Timeline run 7 (2026-12-06, user's "Yes"): INVALID, replay drift.** Stuck at the war council (the user saw Zhang
  Fei's screen); at vsync 9,634 the battle was not loaded (efbase/efdet01 missing; the reference loads efdet01 by about
  8,455). This is the same known drift as T2 run 1 and counter run 5. The game was closed at about 160 s and the card
  restored. Nothing was read from it.
  - Code (uncommitted, off by default): `app/timeline_log.{h,cpp}` (`K2_TIMELINE=<file>`, 32-byte E/S/F/W/R/Y/V
    records), hooks in `app/vu1_microvu.cpp`, `app/kessen2_overrides.cpp`, `app/gs_pcsx2.cpp`, and a CMakeLists entry.
    Script `work/stage4/timeline/run7.sh` (run 6's route plus K2_TIMELINE), analysis `work/stage4/timeline/tl_slack.py`.
  - The logger was checked on the invalid run's file (record counts only): it writes every record type. Y was logged on
    every busy poll; fixed to once per frame, exe rebuilt 2026-12-06 08:03:00.
- **Timeline run 7, repeat (2026-12-06, user's "Yes, repeat once"): valid; adaptive 2b covers most battle frames, not
  all, and none of the Volley.** The invalid run's outputs were renamed `*_invalid`.
  - On course: same 9 overlay switches and stream LBNs as runs 4 and 6, efdet01 at 8,435 (run 6: 8,455), last perf
    vsync 29,822 (29,894), path 1 bytes within 3%. check1_amended reports FAIL only on (b): efevt16 loaded at 26,205, 56
    vsyncs before its 26,261 bound, but inside (c)'s +-600. oncourse.py's check 1 expects T2's 7 switches, so it
    reads FAIL on any full run.
  - Log: 133,582 records (E/S/F 14,821, R/Y 12,267, V 29,678, W 34,907). Vsync period 16.689 ms. Delivered after due:
    median 3.2 ms, p95 5.5 ms.
  - `tl_slack.py` covers frames with 2-vsync gaps on both sides and big sends: 7,827 in the battle (nearly all of it),
    2,510 in the melee, 89 in the Volley. The live streams were timed with PERF_LOG on, so the matching c is about 0.72
    (c_A), not the corrected 0.75.

    | stretch | stream(N) median | deadline − end(f) median (p5) | fit at c=0.72, 0 ms margin / 2 ms | c that 95% allow (0 ms) | vu1Sync in window |
    |---|---|---|---|---|---|
    | battle | 14.3 ms | 14.2 (10.8) ms | 86.0% / 67.4% | 0.63 | 2.9% of frames |
    | melee | 14.1 ms | 14.4 (9.1) ms | 81.4% / 67.8% | 0.47 | 20.7% |
    | Volley | 21.7 ms | 6.1 (4.3) ms | 0% / 0% | 0.20 | 98.9% |
  - The misses cluster. In the battle, 7 of 53 blocks of 150 frames fit under 50% at c=0.72 with 0 ms margin (1%, 0%,
    13%, 25%, 27%, 45%, 47%), mostly late in the stretch; 33 blocks fit 95% or more. So adaptive 2b would interpolate
    the light parts of a battle and fall back to 30 fps in the heavy parts. The Volley never fits (deadline 6 ms
    against 22 ms of stream), which matches T4's extrapolation.

### Stage 4 T5 (offline motion check; user's go 2026-12-06): rendering checks before the test
Files in `work/stage4/t5/` (game data, local only). The identity log `work/figcap/live.log.bin` holds no path-3 packets
and no FRAME_1 write at all (`survey.cpp`, `survey_all.log`, 692 frames, each one VIF1 send of 4.0-4.5 MB kicks plus about
1.3 MB of path-2 data with 74-102 texture uploads (mostly 92-96), textures re-sent every frame). The per-frame set-up must be added. **[2026-12-07: scene textures only; HUD textures stay resident. See "Data path".]**
- **Preamble.** `preamble.bin` = the 22 path-3 packets of one frame of `battle_tail.trace`: FRAME_1/2 (FBP 0 or 0xD2, FBW
  10, PSMCT32), ZBUF_1/2 0x8C, XYOFFSET (1728, 1824), SCISSOR 640x448, PRMODECONT, COLCLAMP, DTHE, TEST, then a full-screen
  sprite with Z always (the clear), then TEST back to Z greater-equal.
  - Whole battle (`pre_scan.cpp` over all 26,319 vsyncs of `work/interp/battle/battle.trace`, `pre_scan_battle.log`):
    every interval from vsync 7,740 to the end carries exactly this set (10,494 intervals, the FBP masked). The 2,534
    other sets all end by vsync 7,739 (pre-battle screens, mostly 23 packets). 326 drawn intervals have no path-3 set.
    FBP alternates 0 / 210 (6,523 / 6,525 intervals, the same FBP twice in a row 3 times).
  - The T5 log is another session of the game. It cannot show its own path-3 packets. Indirect check (`vstats.csv`, all
    692 frames): the kicked vertices fill exactly the 12.4 coordinate range, -1728..2368 x -1824..2272 px under this
    XYOFFSET. Its centre is (320, 224), the centre of the 640x448 scissor, as for a projection centred on 2048. The render
    checks below are the direct evidence.
- **Buffers.** The game alternates FBP 0 / 0xD2. Frames 380-445 rendered both ways (one buffer, FBP 0; and the game's
  alternation): 66 of 66 pictures identical, 0 differing pixels (`base_check.py`). Each frame clears its buffer first, and
  T1 found no frame reading a page before writing it, so one buffer is used.
- **Baseline against the real screen.** All 692 frames exported with the preamble (`export_orig.cpp`, logged kicks and
  path-2 packets, which T4 showed the replay reproduces exactly) and rendered (kzgs_replay, software GS, 51 s). Then 5
  screenshots of the live run, spread over the window, were searched among all frames (`match_shots.py`). Each screenshot
  was resized to 640x448 with the HUD banner and button bar masked: the log does not carry them (minimap: drawn and
  matching). **[Wrong, corrected 2026-12-07: the log has these draws; their textures are not in it. See "Data path".]**

  | screenshot | best frame | mean abs diff | best other view (more than 3 frames away) | median |
  |---|---|---|---|---|
  | 55.1 s | 56 | 4.42 | 5.04 (frame 52; near-still opening) | 8.57 |
  | 74.4 s | 198 | 3.94 | 7.33 | 8.55 |
  | 100.1 s | 342 | 3.73 | 6.30 | 10.23 |
  | 124.4 s | 478 | 3.04 | 4.86 | 8.47 |
  | 138.7 s | 569 | 3.03 | 5.86 | 8.88 |

  - The sheets (`base/sheet_shot-*.png`: screenshot | render | difference) show the same view, the same soldiers and
    riders in the same places, and the same sky and minimap. What remains is edge detail: the screenshot is the 6x
    hardware renderer, the render is the native software GS. The yellow grass tufts are slightly brighter in the
    screenshots.
  - Not checked: frames 0-55 against a screenshot (the opening hardly moves). The shot-to-frame mapping comes from the
    image search only (screenshots carry no vsync).

### Stage 4 T5 result (2026-12-06): FAIL against the preset limits; far better than holding, two causes named
Offline only (no exe build, no game run, no commit). Tool `work/stage4/t5/t5_motion.cpp` (= `t5_head.inc` +
`core_from_t4.inc` + `t5_main.inc`, built by `build_t5.bat`, links `app/fig_interp.cpp`), comparison `compare.py`,
output `work/stage4/t5/full/` (traces, renders `r_orig`/`r_inter`, `triples.csv`, `pixels.csv`, `sheets/`).
For each battle triple N-1, N, N+1 (tick >= 3300, both gaps 2 vsyncs; 133 in the 692 frames), N-1's VIF1 send is replayed
with the figure part matrices and the camera blended halfway to N+1 (pairParts reach 100 / ratio 2, patchSend t = 0.5).
- **Checks that hold.** Live identity 0 mismatches; 133 of 133 control replays of the unpatched N-1 equal the live
  output; 0 camera cuts; 399,756 chained parts, all with equal vertex counts (coverage gate passes). In the renders, all
  691 real frames of `inter.trace` are pixel-identical to `orig.trace`.
- **Camera finding (verified, fixed in `fig_interp`).** The first full run was worse than holding from frame 195, where
  the camera starts following the army. The figure program reads its camera from an **8-quadword VP-first block** at VU1
  address 0 (VP rows 0-3, viewport rows 4-7), uploaded just before the first figure part. The scan only took V-first
  blocks of 12 or more quadwords, so this camera was never blended. Figures moved half a step while their camera stayed
  at N-1. A 20-quadword VP-first block (VP, viewport, lights, fog) at the end of the send has the same VP.
  Fix: `SendScan::zeroBlocks` (address-0 V4-32 uploads of 8-21 quadwords). patchSend writes the blended VP into each one
  whose rows 0-3 equal B's VP and rows 4-7 its viewport (2 per triple). No V-first camera counts as a cut.
  Patchable uploads also need CL == WL, and every write is bounds-checked. Codex reviewed the change in 5 rounds and found
  4 real issues, all fixed; one finding was rejected with the code. It ended with "no issues". The outputs on the 80
  triples did not change.
- **Vertices** (in-between and hold against real N, 7,991,546 vertices):

  | | median | p90 | p99 | max |
  |---|---|---|---|---|
  | in-between | **0.0625** | 0.476 | **5.91** | 45.3 |
  | hold N-1 | 0.940 | 4.16 | 26.65 | 45.9 |
  | in-between, paired parts only (7,858,423) | 0.0625 | | 3.17 | |
  | limit | 0.15 | | 2.0 | |

  The median passes and p99 fails. Over the first 400 frames (80 triples, little camera motion) both pass: 0.0625 / 1.56.
- **Pixels** (mean absolute RGB difference against real N, sums over 133 triples): figure mask 6.37 vs hold 18.12, ratio
  **0.351** (limit 0.30, FAIL); scenery 1.16 vs 2.66, ratio **0.437** (limit 0.50, pass). Sheets: `full/sheets/`
  (hold | in-between | real N over |hold - N| | |in-between - N| | mask outline). Frame 214 (largest motion): the
  in-between is close to real N. Frame 456 (worst ratio): worse than holding.
- **Where p99 comes from** (`triples.csv`, the modes `camonly` and `nocam` over all triples):
  1. *Unpaired parts* (150-250 of about 3,100 per triple, 1.7% of the compared vertices) keep N-1's matrices but get
     the blended camera. When the camera follows the army (frames 466-648: hold median 0.8 px, camera only 3.9, figures
     only 4.0, both 0.12), they slide by half the camera step. Paired parts alone give p99 3.17. Unpaired parts raise the
     total to 5.91.
  2. *Uneven motion.* In a few triples the step N-1 to N differs from the step N to N+1, so the midpoint misses N:
     frame 456 (hold median 1.0, in-between 6.8; the camera starts moving after N), 159, 372, 445, 452.
- **Limits of the test.** The mask and the vertex statistics cover only parts drawn by the entry-0 figure program. The
  flat distant cut-out soldiers are drawn another way: T5 neither blends them nor counts them as figures, so they fall
  into "scenery". The frame pairs are 2 vsyncs apart, so any acceleration within them shows as error.
- **Tool review.** Codex reviewed `t5_motion.cpp` and `compare.py` in 9 rounds and ended with "no issues". Fixes from it:
  - compare.py fails on incomplete input: frames, in-betweens, masks.bin records, pictures, index rows, size;
  - the coverage gate described above;
  - truncated logs, read errors and write errors fail;
  - only figure runs take part starts;
  - the vsync columns of `triples.csv` are renamed to `intertrace_vsync_*`.

  Rejected with reasons: the quantile convention; the `--frames` stop point; restricting the mask to the compared parts,
  which would hide unpaired errors.
  The final tool reproduces all 133 rows of the full run exactly (`diag_final/`).
- **Prototype (a), offline only (2026-12-06; not in the runtime, `fig_interp` unchanged).** T5 option `--unpaired-hold`.
  Each matrix of an N-1 part with no partner in N+1 that patchSend left unchanged gets M' = M V(N-1) Vb^-1. V is the view
  matrix of the first V-first camera block; Vb is the blended one. Under the blended camera the part should then land
  where the hold draws it. Diagnostics: `K2_T5_COMP=ident|vp|rigid|verts|dump`. Baseline = the original T5 run (all 133
  triples; the first rows below reproduce it exactly).

  | variant | paired median / p99 | unpaired median / p90 / p99 | all p99 |
  |---|---|---|---|
  | 1. original interpolation (baseline) | 0.0625 / **3.17** | 4.47 / 11.5 / 22.4 | 5.91 |
  | 2. compensation, all unpaired parts (18,547 matrices) | 0.0884 / **13.12** | 2.87 / 23.9 / 63.1 | 16.15 |
  | 3. compensation, matrix-only parts skipped (10,702) | 0.0625 / **3.17** | 2.24 / 19.8 / 37.7 | 4.97 |
  | hold N-1, for reference | 0.93 / 25.9 | 2.96 / 22.0 / 37.8 | 26.65 |

  133,123 unpaired and 7,858,423 paired vertices.
  - Writing the unchanged matrices (`ident`) reproduces the baseline exactly, so the write path itself is sound.
  - Variant 2 damages paired parts. Some "parts" are matrix uploads with no vertices of their own, so pairing cannot
    match them. Compensating them moves paired parts drawn after them. Skipping them (variant 3) leaves the paired
    parts exactly as in the baseline.
  - Why later parts read those uploads (a parent or root transform, or a slot reused) is inferred, not traced.
  - Variant 3 does what it should: unpaired parts follow the hold, with median 2.24 and p99 37.7 vs the hold's 37.8.
    The hold has a long tail on these parts, though. They are mostly parts that move a lot, which is likely why they go
    unpaired. So unpaired p99 is worse than the baseline's 22.4 even though their median is better.
  - Overall p99 drops from 5.91 to 4.97, still far over 2.0. Vertex limits still FAIL.
  - Neither treatment fixes the unpaired parts: one slides with the camera, the other drags behind fast motion. What
    remains is getting more of them paired, or another fallback.
  - Not run for this prototype: pixel comparison (traces and renders), Codex review (diagnostic code in the offline tool).
- **Team opinion on T5 (Codex and Fable, 2026-12-06; brief `work/stage4/t5/codex/opinion_brief.md`).**
  - Both: split the gate into three. Paired parts get a strict limit. Unpaired parts must be no worse than hold. Cut-outs
    are judged on their own.
  - Both: improve pairing next, structurally (whole figures first, then parts by label and upload order inside the
    figure). Codex warns against simply widening the reach.
  - Fable: drop the hold compensation, because it tears figures. Remaining unpaired parts should take their figure's
    rigid motion. Trace what the matrix-only uploads are first: if they are parent matrices, they need blending too.
  - Fable's main point: T5 blends over 4 vsyncs (N-1 to N+1), while a shipped version blends adjacent frames 2 vsyncs
    apart. Curvature error scales with the step squared, so the shipped error would be about a quarter. Cause 2 (the
    midpoint missing N) exists only in the test.
  - Codex: treat uneven motion as an inherent limit, and add rules only if it dominates what is visible. Report
    screen-space and silhouette error, not only vertex percentiles. Fable: add a per-part worst-case measure and a cut
    detector (a camera jump, or a collapse in the pairing rate).
  - Checked from `full/triples.csv`, which supports Fable's point: N-1 parts paired over 4 vsyncs 95.51%, over 2 vsyncs
    97.59%. In frames 466 on: 92.90% vs 97.47%. The error at the 2-vsync step cannot be measured directly (no real frame
    at the odd vsync); T5 remains a stricter stand-in.
- **Chained pairing run (2026-12-06, offline, `--chain`, all 133 triples; `diag_chainall/`, log `diag_chainall.log`).**
  Parts are paired N-1 to N and N to N+1, the 2-vsync step a shipped version bridges, instead of N-1 to N+1 directly.
  The blend still spans N-1 to N+1. No hold compensation. Split gate as proposed by the team.

  | | direct pairing (baseline) | chained pairing | hold |
  |---|---|---|---|
  | N-1 parts paired | 391,213 (95.51%) | 397,951 (97.15%) | |
  | paired vertices: median / p99 | 0.0625 / 3.17 (7,858,423) | 0.0625 / **3.21** (7,958,701) | 0.94 / 26.1 |
  | unpaired vertices: median / p90 / p99 | 4.47 / 11.5 / 22.4 (133,123) | **3.20 / 8.68 / 14.7** (32,845) | 6.58 / 36.3 / 38.4 (chained set) |
  | all vertices: p99 | 5.91 | **3.57** | 26.65 |

  - Unpaired vertices drop by 75%. The remaining ones are better than holding at every quantile, so the unpaired part of
    the split gate passes.
  - Paired parts stay at p99 3.2, still over the strict 2.0. Overall FAIL as before.
  - The worst triples barely change: 456 at 35.1 px (uneven motion), 589 at 14.3, 496 at 10.6. Late frames such as 468
    (median 0.09, p99 8.5 vs hold 4.4) keep a tail on *paired* parts. Running animation curving over the 4-vsync span
    is the likely cause, not checked.
  - Whether that tail shrinks at the shipped 2-vsync step (Fable: about a quarter) cannot be measured directly.
  - Offline test that would check the scaling: blend N-2 to N+2 (8 vsyncs) against N. If paired p99 grows about 4x
    from 4 to 8 vsyncs, the quarter estimate for 2 vsyncs is credible. Needs a 5-frame ring in the tool; not built.
- **Scaling test and frame 468 (2026-12-06, offline).** New T5 options:
  - `--span S`: blend N-S to N+S against N, pairing chained through every frame in between;
  - `--parts-csv`: one row per compared part;
  - `K2_T5_CENTERS=<file>`: only the listed centers;
  - an on-screen split of the vertex statistics (real-N vertex inside 640x448).

  Analysis `scale_parts.py`; runs `span1/`, `span2/`, `span1c/` (span 1 on span 2's centers), each with a log. `--span 1
  --chain` reproduces the earlier chained run exactly. Span 2 needs 5 consecutive 2-vsync frames: 60 triples (frames
  86-563).

  On the same 60 centers:

  | | 4 vsyncs (span 1) | 8 vsyncs (span 2) | ratio |
  |---|---|---|---|
  | paired, all vertices: median / p99 | 0.0625 / 1.15 | 0.198 / 3.37 | 2.9x at p99 |
  | paired, on screen: p99 / p99.9 | **0.95** / 1.82 | 2.81 / 4.39 | 3.0x |
  | per-part mean error, vertex-weighted q50 / q90 / q99 | 0.060 / 0.280 / 1.08 | 0.207 / 0.936 / 3.26 | 3.5 / 3.3 / 3.0x |
  | parts with a max over 3 px at 4 vsyncs (153) | | | 2.3x (median) |

  - Doubling the span multiplies the error by about 3, between linear (2x) and quadratic (4x).
  - The ~3x factor (bulk errors near 4x, the tail about 2.3x) suggests about a third at the shipped 2-vsync step:
    on-screen paired p99 near 0.3 px. Inferred, not measurable.
  - On these 60 frames, paired on-screen p99 (0.95) already passes the 2.0 limit at 4 vsyncs.
  - Over all 133 triples at 4 vsyncs, paired on-screen p99 is 2.60 (all vertices 3.21). The harder triples (456, most of
    frames 466-648) are not in the 60-frame set.
  - About half of the paired parts over 3 px have their screen centroid outside the picture: 2,724 of 5,218 at span 1.
- **Frame 468** (span 1, paired p99 8.5 px; `scale_parts.py span1/parts.csv span2/parts.csv 468`). Figures were grouped
  as runs of parts in draw order whose world centroids lie within 120 units: 341 figures, median 5 parts.
  - *Which figures:* 7 of 341 have a part over 3 px. Five groups (7, 2, 7, 29 and 4 parts) sit together at screen
    (750-780, 500-530), right of and below the 640x448 picture. That is the guard band, close to the camera. The other
    two figures are just over 3 px (3.0 and 3.2), where holding is worse (5.6 and 6.6).
  - *Which body parts:* no particular one. In the five groups every part is off: 49 of 49 parts, about 8.7 px each, a
    few up to 13.6. Rigid and skinned parts alike, all labels.
  - *Limbs or whole figure:* the whole figure, as a uniform offset. That points to projection, not animation.
  - *At 8 vsyncs:* the same parts double (8.7 to 17.4, 13.5 to 24.7): linear in the step, unlike the bulk.
  - A likely cause (not checked): perspective near the camera. Linear world motion is not linear on screen when the depth
    is small, so the midpoint of the blend misses N by a share of the motion.
  - These figures are not in the picture. The visible tail in the later frames needs its own look.
- **Audit (Codex) and challenge (Fable), 2026-12-06** (brief `work/stage4/t5/codex/audit_brief.md`, answers
  `audit_codex.md` and in this session).
  - *Perspective hypothesis for frame 468: withdrawn.* Fable: a world-space blend followed by projection is the correct
    operation, and real N is projected the same way. Perspective only magnifies a world error. Codex agrees it is not
    established. A uniform whole-figure offset that grows linearly with the step points to an input those figures read
    that was not blended: a matrix-only upload, or another camera-like block. Check: does the 8.7 px equal the camonly
    or nocam half-step for those parts?
  - *Extrapolation to 2 vsyncs (about 0.3 px): unvalidated.* Both: the 60 shared frames are the easy ones. The tail
    scales about 2x (velocity-like), not 4x, so at most it halves. The median 0.0625 is the 1/16 px quantisation floor
    and carries no information.
  - *Statistics:* pooled vertex quantiles hide bad frames, figures and parts (Codex): report per frame and per figure
    too. "On screen" means the real-N vertex is inside the bounds, not that it is visible. The pixel mask is a union of
    boxes, not silhouettes. Equal-vertex-count filtering drops clipped and LOD-changing parts, which are the near-camera
    and edge cases (Fable).
  - *Visual significance (Fable):* what matters is error within a figure. An unpaired part leaves its body for 16.7 ms
    and comes back, a 30 Hz flicker, worst when it repeats over consecutive frames. Also mixed cadence: cut-outs, grass
    tufts and maybe shadows step at 30 Hz next to 60 Hz figures. Paired sub-pixel p99 and the pixel ratios matter little.
  - *Rejected:* Codex finding 1 ("direct mode patches with a mismatched mapping"). `pairParts(rec, A)` is the direct
    N-1 to N+1 mapping used by patchSend, and `pairParts(M, A)` is the N-1 to N mapping used only for the comparison,
    which is exactly what Codex asks for. Finding 2 (common centers not intersected) has no effect here: span 1 covers
    all of span 2's centers, and `span1c` was run on exactly those 60. Worth making explicit in the script.
  - *Open, from Codex:* check that vertex k corresponds to vertex k; report pairing ambiguity per step; check the
    structure of the derived projection P; trace what reads the matrix-only uploads.
  - *Fable's proposed next step instead of more tail statistics:* first resolve the frame 468 offset. Then make an
    offline 60 Hz clip at the shipped step (N toward N+1 at t = 0.5 for every frame) for 466-648 and a calm stretch,
    viewed at play size beside the 30 fps original. Log, with no ground truth needed, the on-screen parts that deviate
    over 2 px from their figure root's half-step, how many in-betweens each persists, and the 30 Hz draw classes.
    - Build if the user prefers 60 Hz in both stretches and the log shows at most about one detaching figure per
      in-between, none lasting 3 or more.
    - Fall back to whole-figure blending if parts detach visibly.
    - Abandon if the mixed 30/60 cadence reads worse than 30.
- **Frame 468 offset resolved (2026-12-06; corrects the frame 468 analysis above).** Runs `f468_full|camonly|nocam|t0`
  (`K2_T5_CENTERS=c468.txt`, span 1, chained, parts dump).
  - The off-screen groups are **unpaired**: whole figures with no N+1 partner. All 7, 2, 7, 29 and 4 parts of figures
    27, 28, 29, 209 and 268 are unpaired; overall 49 of the frame's 51 parts over 3 px are unpaired.
  - The earlier per-figure analysis did not filter by the paired flag. `scale_parts.py` now shows unpaired counts per
    figure and intersects the centers of both runs.
  - Median mean error of the 44 offset parts: full 8.58, camera only 8.58, figures only 2.29, hold 2.29 (t0: 19.5).
    So it is exactly cause 1 (unpaired parts slide by half the camera step). No missed input. It grows linearly with the
    span because the camera step does.
  - Why whole figures at the edge go unpaired is not checked. Likely they leave the view or are culled in N+1.
  - Paired parts in frame 468: p99 1.21 px (hold 4.43). Paired parts near the offset groups: median 0.05 px.
  - Unchanged: the scaling table (it compared only parts paired in both spans).
  - Not visible in the picture; but the same mechanism on screen is the detach-and-return flicker Fable warns about.
- **Offline 60 Hz clip at the shipped step (2026-12-06; Fable's proposal).** T5 option `--clip`. After each real frame
  N, the tool inserts N replayed with figures and camera blended halfway toward N+1 (direct pairing N to N+1). Cuts and
  pre-battle frames (tick < 3300) are held instead. It writes `clip.csv` (one row per in-between) and `detach.csv`.
  Clip builder: `make_clip.py`. Output on E: (local game images): `E:\kessen2-t5\clip\` (trace, index, logs, renders)
  and the clips `E:\kessen2-t5\calm_81-159_*.mp4` and `follow_466-648_*.mp4`, each as `_60hz`, `_30fps` (every real
  frame twice) and `_side_by_side` (left 30, right 60). Software GS, native 640x448 scaled 2x, no HUD banner.
  - The logged run paced its frames 2-7 vsyncs apart (logging slowed it; gaps 2: 239, 3: 292, 5: 128). Every consecutive
    pair is treated as one game step played at 2 vsyncs, as a locked-30 game would show it. This assumes the game logic
    steps once per frame.
  - 622 in-betweens, 68 holds (all before the battle), 0 cuts, control replays exact. Paired on-screen parts follow their
    own half-step (chord deviation p99 0.16 px; per in-between median 0.08).
  - *Detach log, first definition* (on-screen part more than 2 px from its figure's median half-step): 2,676 figures,
    3,557 parts. 3,538 of those parts are paired. This definition flags real limb, weapon and horse-leg motion relative
    to the body, so it does not measure detachment.
  - *Real detachment* (unpaired parts more than 2 px from their figure's half-step): 19 parts in 12 of 622 in-betweens,
    at most 4 in one, 2.2-5.0 px. Never two in-betweens in a row (all streak 1). None in the calm stretch.
    - They recur every 13 frames (221, 234, 303, 316, 462 ... 552), most likely an animation cycle; not checked.
    - On-screen figures that are wholly unpaired (sliding with the camera): median 0 per in-between.
  - Against Fable's rule (at most about one detaching figure per in-between, none for 3 or more in a row) the log passes.
  - **User's eye test (2026-12-06): "60 Hz looks better"** (side-by-side clips of both stretches). With the detach log,
    that meets Fable's "build" rule for the offline stage. Still open before the runtime: the cut-outs and other 30 Hz
    draws (no complaint from the eye test), the 13-frame detach pattern, and the cost in real time.
  - Not covered: the flat distant cut-outs and other non-figure draws keep their own motion at 30 Hz. They may move with
    the blended camera if they read the patched V-first block (not checked). The clip will show it.
- **Not done:** any change aimed at the two causes. Candidates, untested: (a) give unpaired parts a compensating matrix
  M' = M VP(N-1) VPb^-1 so their screen position equals the hold's; (b) cut or fall back when the two half-steps of the
  camera differ, which needs a frame after N+1 or the N-1 to N step live.

### Stage 5 runtime design, v5 after review rounds 1-4 (2026-12-06; design only: no code, no build, no game run, no commit)
Brings the offline replay of T4/T5 (`work/stage4/t4/t4_replay.cpp`, `work/stage4/t5/t5_motion.cpp --clip`) into the
exe, behind a switch that is off by default. Tags: **[M]** measured (the source is named), **[C]** read from code (file
named; fork paths under `external/PS2Recomp/ps2xRuntime/src/lib/`), **[I]** inferred and not tested. Nothing here has
run in the exe. v1 and the review that changed it: "Review round 1" below; what changed for each finding: "Round 1
resolution" at the end.

**Frame timeline the design rests on** (2-vsync frames; flip k = the vsync where the display moves to frame N):
- Interval (k-3, k-2]: N's sends and packets go to buffer X.
- Interval (k-1, k]: the game writes DISPFB (show X), then N+1's packets go to buffer Y.
- Flip k: X (frame N) is presented.
- Interval (k, k+1]: quiet. **This is where the in-between of N toward N+1 is presented, into X, at the middle vsync
  k+1.**
- Interval (k+1, k+2]: N+2's packets go to X, which every frame clears first. Flip k+2 then shows Y (N+1).

Evidence:
- [M] T2 (a): in 6,718 of 6,718 battle frames, the display write reaches the GS hook before every packet of its
  interval.
- [M] T2 (b): all 475,602,144 kicks draw into the back buffer.
- [M] T1 render: the present at a flip shows the buffer drawn before the previous flip.
- [M] Counter run 6 (scan off): the interval after the flip is quiet in 99.76% of gap-2 battle flips and 99.17% of
  melee flips.
- [M] T5 buffers: every frame clears its buffer first.
- So, in stream order, N+1 has already been sent when N is presented.
- **Latency claim, narrowed (Codex 1):** when an in-between is ready in time, showing it needs no deliberate delay of any
  real frame. Whether it is ready in time is a per-frame wall-clock question; a frame that misses is held (the middle
  vsync repeats N). Nothing here claims a deadline is met; R2-R4 measure it.

**Threads and who may feed kzgs.** kzgs wants one producer (`kzgs.h:9-10`) [C]. GIF packets reach `onGifPacket`
(`app/gs_pcsx2.cpp`) from:
- the worker, inside a job: PATH1 kicks; PATH2 DIRECT and IMAGE from `processVIF1Data`
  (`ps2_vif1_interpreter.cpp:329,506`); PATH3 packets flushed by an MSKPATH3 unmask (`:391-397`) [C, checked];
- the game thread: PATH3 from the HLE GS stubs through `GS::writeRegister`, which waits for the worker only under
  `PS2X_VU1_SYNCPATH_NOWAIT=1` (`gs/gs_frontend.cpp:1068-1089`), so by default it lands **during** a worker job [C,
  checked]; other game-thread GIF sends drain through the arbiter (serialized, `ps2_gif_arbiter.cpp:118`, Fable).
- The window thread is a kzgs producer too: readback (`kzgs.cpp:1144`) and `kzgsUpdateConfig` (`app/gs_pcsx2.cpp:486`)
  [C, checked]. The batch call of step 6 covers it.
- The worker feeds kzgs only while it runs a job: drains happen inside `submitGifPacket` calls made by the job [I, from
  the code paths above]. Jobs are queued only by the game thread (`streamHook`).

**Where each step runs**
1. **Frame stamp: counted at the display writes, not polled (v3, Codex r2-1).**
   - **v4 (Fable r3-1): one argument-less fork notifier**, called after every write of PMODE, DISPFB1 or DISPFB2. The
     app re-reads the tuple and counts. It is a setter in a fork .cpp, declared in the app. [C, checked: the writers are
     several]:
     - `PS2Memory::write32`, `write64` and `writeIORegister` (`ps2_memory.cpp:1188,1247,1419`, through `gsRegPtr`; the
       32-bit paths write half a register at a time);
     - the HLE `applyGsDispEnv` (`Kernel/Stubs/Helpers/Support.h:2113-2124`), a direct assignment called by
       `sceGsPutDispEnv`, `sceGsSwapDBuffDc` and `sceGsSwapDBuff` (`Kernel/Stubs/GS.cpp:821,1201,1266`). It notifies
       once, at its end, so both circuits move in one step;
     - the SetGsCrt syscall's PMODE bit (`Kernel/Syscalls/System.cpp:22-24`);
     - GS registers 0x59/0x5B in the front end (`gs/gs_frontend.cpp:1546,1554`).

     - the memory initialisation (`ps2_memory.cpp:491-497`, a memset plus default DISPFB values). It is whitelisted by
       name, and if it runs after boot it resets the app's boundary state, which holds (Fable r4-2).

     These run on the game thread [I]. An A→B→A sequence therefore counts 2 changes. R2 logs the notifier count per
     site. A grep-based check in the fork's tests asserts that no other code writes these fields, so a new writer fails
     the build tests. `write8`, `write16` and `write128` do not reach `gsRegPtr` [C, Fable r4-2].
     - Limit (Codex r4-1): neither the grep check nor the counts can prove that no unlisted writer exists (aliases,
       helpers). That is accepted. R2's rule "every flip counted by exactly one site, as one boundary" catches a writer
       that is actually used on the route.
   - Only the FBP fields are compared, so a 32-bit half store of another field gives no false change.
   - A flip is two stores (Fable r2-7): a boundary counts when DISPFB1 and DISPFB2 both show the new frame buffer.
   - **Half flip, explicit (Codex r4-5).** A flag `halfFlip` is set by the notifier when exactly one circuit's FBP
     differs from the last boundary, and cleared when both match (boundary +1) or both return (no boundary). Every send
     and packet stamped while it is set marks its frame untrusted, whatever stamp it gets. A PMODE change is a
     scene-change hold.
   - The stamp of a send (`streamHook`) or packet (`onGifPacket`, under the producer lock of step 2) is the boundary
     count at that moment. The old polled sampler stays only as a cross-check: a disagreement holds. It is blind to A→B→A too, so the per-site
     counts and the grep check, not the sampler, are what guard against a missed writer.
   - Convention, pinned in R1: a send or packet stamped s belongs to the frame shown after boundary s+1. "On screen"
     means the stamp of the last successful present [C, `app/gs_pcsx2.cpp:246`].
   - **Trusted only if all of these hold:**
     - the frame buffer alternates between boundaries;
     - every stamp holds at least one send;
     - the frame spans one vsync interval;
     - no foreign packet stamped s+1 lands inside a worker send stamped s (that is the "ambiguous position" hold).

     Otherwise hold. [M] T2 (d): 232 frames span 2 intervals and 96 span 3-6; all of them are held.
2. **Record frame N (in `onGifPacket` and the worker).** The record is the exact live sequence kzgs received for that
   stamp, so the in-between can be rebuilt in the same order (Codex 6/7, Fable 2).
   - **Producer lock.** In record mode, `onGifPacket` takes one producer lock around these steps:
     1. stamp the packet;
     2. increment the packet counter, before the transfer (Codex r2-8);
     3. append the record entry;
     4. call `kzgsGifTransfer`.

     So record order equals transfer order, and every `onGifPacket` origin goes through the same lock. Lock order:
     arbiter, then producer lock, then kzgs's internal mutex. Fable checked the worker drain, the game-thread drain and
     the unlocked `GS::writeRegister` path and found no inversion [C, Fable r2-8].
     - `kzgsGifTransfer` already blocks when the ring is full, under kzgs's own mutex. Wrapping it adds no new wait
       chain [I].
     - Contention is measured in R2 (Codex r2-5), with a ring-backpressure stress case.
   - Each packet's origin is known when it is submitted:
     - worker, in send s: a thread-local (send s, packet index i) is set by `workerMain` and advanced per packet. Kicks
       and DIRECT/IMAGE packets are not stored as bytes, because the replay interpreter regenerates them. Each keeps
       **its size and a 64-bit hash** (Fable r2-3). The 20 frames dumped in R2 keep full bytes.
     - foreign packets (game-thread PATH3/arbiter packets) are stored with their bytes and their position (send s,
       worker packets of s before it, or "between sends").
   - At t = 0.5 the frame is held when the replay's packet count per send differs from the record, because the splice
     positions would shift.
   - **Worker send context (Codex r4-6).** `workerMain` sets the thread-local (send s, index 0) just before
     `processVIF1Data` and clears it just after, on every exit path (RAII). `onGifPacket` advances the index only for
     PATH1 and PATH2 packets on the worker. A PATH3 packet on the worker is the masked flush, already a hold. Packets on
     other threads are foreign and take the position of the worker context current at that moment, under the producer
     lock. Nothing in this path re-enters `onGifPacket` [I; the R0 splice test covers nesting with synthetic input].
   - GS-memory writes (uploads, local-to-local transfers, the draw targets FRAME/ZBUF) are noted per GS block at record
     time on the submitting thread, which is the worker for DIRECT IMAGE. They feed the step 7 hold.
   - **Hold** if N or N+1 has a PATH3 packet that arrives on the worker thread. That is a masked-PATH3 flush, which the
     T4 interpreter does not model.
   - The send bytes go to the record instead of `ps2xRecycleChainBuffer` (`app/vu1_microvu.cpp:237`) [C]. N, N+1 and
     the arriving N+2 are alive: 4.5-6.1 MB each in battle (T4), about 11 MB at the Volley [M]. Buffers are reused.
   - Which packets draw the HUD banner and button bar is open (T5 [M]: not in the identity log). The record covers them **[Corrected 2026-12-07: the HUD draws are in that log; their textures are not. See "Data path".]**
     whatever they are, and the t=0 identity (R2) proves it.
3. **Snapshot at the first send of each stamp (worker, before `processVIF1Data`).**
   - **kzvu state:** data and code memory, VF, VI, ACC, Q, P, R, I, status/MAC/clip, TPC, VPU_STAT. kzvu must not be
     running, and pending GIF bytes must be 0. That needs a kzvu accessor for `s_gif_buf` (`KzvuShims.cpp:140-178`;
     vendored library, a patch file, not a runtime header). If any of these is not idle, **no snapshot**, and the
     frame is held.
   - **Fork VIF1 state, read only:** TOPS, ITOP, CYCLE, MASK, ROW/COL, MODE, OFFSET/BASE. The snapshot is refused when
     a VIF1 command is pending (partial UNPACK/MPG/DIRECT, `m_vif1PendingPath2ImageQwc` ≠ 0), PATH3 is masked, or the
     masked-PATH3 queue is not empty (Fable 7).
   - The reader is a free function in a fork .cpp, declared in the app (ABI rule: never in `ps2_runtime.h`). Separate
     fork commit.
   - The replay never writes the fork's VIF1 state (own interpreter), so **only kzvu state is restored afterwards**.
   - Cost [M, T4]: 1.6-2.7 µs per save, load or restore. The JIT re-validation after a code restore is inside T4's
     replay time (0.986-0.988 × the live pass). Its cost on the next *live* program is not measured: R2 logs it.
4. **Scan, pair and patch (a helper thread, not the worker).**
   - [M] Runs 4 and 6 suggest the scan on the worker cost the Volley its quiet intervals.
   - `scanSend` runs on each send of N+1 as soon as the worker has started it. Bytes are immutable, and
     `processVIF1Data` takes const bytes (`ps2_memory.h:367`, Fable) [C]. It uses a 16 KB copy of code memory taken
     by the worker at that send's start. N's scans are kept from the previous frame.
   - Then `pairParts(N+1, N)` (reach 100, ratio 2) and `patchSend(t = 0.5)` into a copy-free patch of N's bytes.
     - [M] Scan + pair: 3.8 ms average, 13.1 ms maximum (T3 numbers, on the worker, runs 3-4).
     - Patch: not timed.
     - Pair + patch run **after** N+1's last scan, so they are on the critical path (Fable 9).
   - The camera fix (VP-first `zeroBlocks`) is reviewed but **uncommitted**: commit it before stage 5.
5. **Worker state machine and the replay (worker).** All transitions happen under `g_workerMutex`. The lock order is
   `g_workerMutex` then nothing: the replay takes no arbiter or kzgs lock, because its output is diverted.
   - **States.**

     | state | means |
     |---|---|
     | IDLE | queue empty, no replay |
     | LIVE | running a live job (as today) |
     | REPLAY | rebuilding an in-between |
   - **Starting a replay.** The worker enters REPLAY only from IDLE, and only when all of these hold:
     - no stream job and no worker call is queued;
     - `!g_eeOwnsVu1` (below);
     - a candidate is published: snapshot of N, patched bytes, the record. The helper publishes it under
       `g_workerMutex` and notifies, and "candidate ready" is part of the worker's wait predicate, so no wake-up is
       missed (Fable r2-8).

     It then sets `g_replayActive = true` and `g_workerIdle = false` under the mutex before releasing it (Fable 1).
   - **Wait sites, one by one (v5, Codex r4-1).** Every predicate is read under `g_workerMutex`.

     | site (`app/vu1_microvu.cpp`) | today waits for | v5 |
     |---|---|---|
     | `workerMain` wakes on | calls, jobs or stop | the same, or `candidateReady && !g_eeOwnsVu1` |
     | `vu1Sync` fast path | `g_workerIdle` (lock-free) | kinds other than 6: a new live-only idle flag (false only for live jobs and worker calls), so REPLAY never delays them. Kind 6 never takes a fast path while the feature is on (Fable r5-2) |
     | `vu1Sync` wait, kind 6 | calls, jobs and busy empty | sets stop if active, then the same plus `!g_replayActive`; then sets `g_eeOwnsVu1` |
     | `vu1Sync` wait, other kinds | as today | the live-only predicate: it neither stops nor waits for a replay (Fable r5-1) |
     | `runOnWorker` | calls, jobs and busy empty | sets stop if active, queues, then the same plus `!g_replayActive` |
     | `streamHook` backpressure | queue under 64 | unchanged; after queueing, sets stop if active and notifies |
     | shutdown | worker joined | sets stop and `g_workerStop`, notifies, then joins (REPLAY's exit function runs first) |

     Kinds other than 6 ignore REPLAY: they touch only the fork's VIF1 state (read at the snapshot, never written by
     the replay) or the live kzgs (never fed by it). Clearing `g_eeOwnsVu1` in `streamHook`/`onVsync` notifies under the
     mutex, so a ready candidate is not left asleep (Fable r5-3). A shutdown during REPLAY runs the exit function
     (restore), and the worker then sees `g_workerStop` and leaves its loop without starting another replay (Codex r5).
     A half flip that never completes is its own hold reason, so a silent disable shows in the counters (Fable r5-5).
     The kzvu patch functions that touch `microVU1` (`kzvuAbortProgram`, the `lpState` part of save and load) go in
     kzvu's unity file `shim/unity/KzvuMicroVU.cpp`, where `microVU1` is visible (`microVU.h:278`). The feature refuses
     to run unless the VU1 engine is microVU (Fable r5-4).
   - **EE ownership of VU1 memory (v3, Fable r2-1).** [C, checked] A kind-6 sync (EE access to VU1 memory,
     `ps2_memory.cpp:759-768`) hands the guest a raw pointer that it uses after `vu1Sync` returns.
     - Such a sync stops and waits for any replay, then sets `g_eeOwnsVu1` under the mutex.
     - The game thread clears it at its next `streamHook` or `onVsync`.
     - The worker never enters REPLAY while it is set, and it is a hold reason.
     - First read the existing shutdown counter `vu1_mem=` from earlier battle logs: if it is 0 in battles, the rule
       costs nothing.
   - **Who stops a replay (v3, Fable r2-2).** Only events that need the live VU1 stop it:
     - a queued send (`streamHook`);
     - a kind-6 sync;
     - `runOnWorker`;
     - the shutdown.

     Kinds 4, 5 and 7 touch only the fork's VIF1 state, which the replay read at the snapshot and never writes, or the
     live kzgs, which the replay never feeds. They wait as today for live jobs only. Kinds 1-3 run on the worker. Run 7's
     sync counts are split by kind before the coverage estimate is revised (2.9% / 20.7% / 98.9% of frames had any
     sync in the window [M]).
   - **Stopping.**
     - Each stopping path sets `g_replayStop` under the mutex, and only while `g_replayActive`, before it queues or
       waits.
     - Queue priority in `workerMain`: worker calls first, then stream jobs, then a replay. A replay never starts while
       either queue is non-empty.
     - The replay checks the flag between VIF commands and between bounded execution units. `kzvuExecute(pc,
       maxCycles)` with a cycle budget, continued with `kzvuContinue`, splits long programs into bounded stop points
       [C, `kzvu.h:106-109`] (Codex r2-9).
     - **Every exit from REPLAY** (stop, done, error) runs one function. It restores the kzvu state, then under the
       mutex clears `g_replayActive` and `g_replayStop`, sets idle if both queues are empty, and notifies all. So a stop
       is acknowledged only after the restore (Codex 4, r2-2).
     - Stop latency is reported as a distribution. Its maximum is an operating limit (R2), backed by the cycle budget.
   - **The replay.** It loads N's snapshot and runs the patched sends through our VIF1 interpreter (T4's, moved to
     `app/fig_replay.cpp`).
     - It calls `kzvuExecute` directly, not `runProgramCore`, so VPU_STAT (`g_vpuStatDirty` → guest), the program
       counters and the perf counters are untouched (Fable 7).
     - **Per-program setup, as live (v4, Codex r3-1).** Before each MSCAL/MSCALF/MSCNT the replay does what
       `runProgramCore` does: `kzvuSetTop(top, itop)` from its own VIF1 state, and `kzvuSetFBRST` with the FBRST
       recorded for that send (`StreamJob::fbrst`) [C, `app/vu1_microvu.cpp:363-364`, `streamHook`]. After every MPG
       in the replayed sends, and after loading N's code image, it calls `kzvuMicroWritten` for the changed range. After
       the restore of the live image it does the same, so the JIT re-validates by content and never runs a stale
       program. T4's interpreter already did all of this, and its identity covered 39-90 MPGs per frame [M]. The R2 t=0
       identity and the restore hash cover it at run time.
     - **Execution units (v4, Codex r3-2, Fable r3-4).** An MSCAL starts `kzvuExecute(pc, budget)`. While
       `kzvuRunning()`, the replay checks the stop flag, then calls `kzvuContinue(budget)` [C, `kzvu.h:106-111`]. The
       next MSCAL is issued only once the program has ended, as a VIF1 stall would. So `kzvuExecute`'s "finish the
       running program first" path is never taken during a replay.
       - **Mid-program stop (v5, Fable r4-1; read by Fable in kzvu and microVU, not re-read by me).**
         - `kzvuReset` is **not** used. It zeroes the VU0 and VU1 registers, resets the VU0 recompiler, flushes the VU1
           cache and resets the GIF buffer (`kzvu.cpp:239-248`).
         - "Running" is VPU_STAT bit 0x100 (`kzvu.cpp:335-338`).
         - microVU keeps a resume state, `microVU1.prog.lpState` (`microVU.h:76`). A budget exit saves it, only an
           E-bit end zeroes it, and the next `kzvuExecute` starts from it.
         - New kzvu patch `kzvuAbortProgram()`, called by the exit function before the restore: clear VPU_STAT 0xFF00,
           zero `lpState`, empty `s_gif_buf` (`KzvuShims.cpp:142,158`).
       - **Snapshot contract, extended (v5).** The whole VU1 `VURegs` (registers, flags, `cycle`, the pipeline fields),
         plus `lpState`, the GIF buffer length and VPU_STAT, through one kzvu patch pair `kzvuSaveVu1`/`kzvuLoadVu1`
         instead of per-register accessors. The state hash covers the same bytes.
       - `kzvuSetTop` and `kzvuSetFBRST` need no restore, because every live program sets them again
         (`kzvu.cpp:287-297`, `runProgramCore`) [C, Fable r4]. With Execute then Continue and no MSCAL while running,
         `kzvuExecute`'s "finish the running program first" branch (`kzvu.cpp:307-316`) is never entered.
     - A mode flag in `onXgkick` sends kicks into the replay queue, never `submitGifPacket`, so the arbiter, the CPU GS
       and the guest never see them. kzgs ignores SIGNAL/FINISH/LABEL anyway (`kzgs.h:19`) [C].
     - The foreign packets of step 2 are spliced in at their recorded positions.
     - Then the live kzvu state is restored.
   - **The in-between's version.** It carries the send counts of N and N+1 it was built from. A later send stamped N+1
     stops the replay (it is a live send) and makes the version stale; the worker may rebuild from IDLE. At the
     middle vsync, the version must equal the current counts (Fable 3).
   - **Start point** (stated, Fable 3): as in `tl_slack.py` (lines 1-12), the replay may start as soon as the worker is
     IDLE after a send of stamp N+1, before flip k. That is speculative; the version check makes it safe.
   - Optional debug check (R2): a hash of the full kzvu state before the save and after the restore.
6. **Present at the middle vsync (game thread, `onVsync`).**
   - **Gate, v3 (Codex r2-3/4/8, Fable r2-4).** Three steps:
     1. **Under `g_workerMutex`, briefly:**
        - worker IDLE and `!g_replayActive`;
        - the in-between complete and its version current;
        - its stamp is the frame on screen.

        If all hold, the finished queue is *moved out* of the candidate slot, so no new REPLAY can reuse it, and the
        mutex is released. Nothing is copied under it.
     2. **Under the producer lock (step 2):** the packet counter shows no packet since the last present. The lock is
        held through step 3, so no `onGifPacket` of any origin can interleave.
     3. **One kzgs call, `kzgsSubmitInterframe(...)`** (kzgs patch). Under kzgs's own producer mutex it:
        - checks 0 frames queued and ring space for the whole batch;
        - pushes `envPush`, the in-between packets in record order, `envPop`, and the vsync with flip k's field;
        - returns false, having pushed nothing, if either check fails.
        - It holds `s_produce_lock` once, around `Reserve`/`Publish` per command. `Push` locks per command and the
          mutex is not recursive [C, `kzgs.cpp:202-208`] (Fable r3-2).
        - "Transfer in progress" is decided on the producer side (v4): the record tracker parses every upload, and the
          frame is held when N+1's stream (the last thing before the present) ends inside an unfinished image transfer.
          The tracker follows Fable's provisos (r4-3):
          - it is one global transfer state over all paths, in producer-lock order;
          - it starts as "unknown, hold" when the feature is enabled, until the first complete host-to-local TRXDIR;
          - it mirrors kzgs dropping an IMAGE tag still open at the end of a call (`kzgs.h:41-44`);
          - it holds on a local-to-host transfer (TRXDIR = 1).
        - Codex's "a real present can race the batch" (r4-3) does not apply: real presents are made only in `onVsync`,
          on the game thread, which is the thread that runs the batch. It is noted in the tests anyway.
        - GS-thread safety net (v5, Codex r4-4, Fable r4-3): the batch carries a batch id in its `envPush` command and
          its vsync.
          - If `envPush` finds `m_tr` open, the GS thread discards commands up to and including the vsync with that
            id, and nothing else. Everything queued after it is processed as normal.
          - That vsync still decrements `s_queued_frames` (`kzgs.cpp:811`), or later presents would be refused.
          - The skip is counted, and the last skipped batch id is published. The game thread reads it before the next
            gate and treats that in-between as not shown: the "on screen" stamp stays N's.
          - R0 fake-kzgs test: a transfer open at batch processing, with live packets queued behind the batch.

        That mutex also covers the window thread's other kzgs producer calls: readback (harmless,
        `kzgs.cpp:1144` [C]), `kzgsUpdateConfig` (`app/gs_pcsx2.cpp:486`) and resize. None can land inside the batch
        (Fable r2-4).

        Today the app sets `maxQueuedFrames = 2` (`app/gs_pcsx2.cpp:406`), and `kzgsVsyncTry` refuses only above that
        (`kzgs.cpp:1075`) [C, checked]. The new call requires 0.
   - Field: the in-between presents with flip k's field. The default interlace mode is Automatic (`kzgs.h:77`), and
     gap-2 flips always present on the same field (`EeScheduler.cpp:2142`, `tick & 1`) [C, checked]. The t=0 test in R3
     proves the choice.
   - Why atomic: the batch is checked and pushed in one kzgs critical section, and no `onGifPacket` can run meanwhile.
     A present can never show a half-sent in-between, and nothing becomes visible unless its present is accepted
     (Codex 12 in full).
   - Any gate failing: nothing is sent, and the middle vsync repeats N, as today.
   - The window thread reads back the last merged frame (`kzgs.cpp:456`, Fable) [C], so a half-drawn X never reaches
     the screen through readback either.
   - If the guest makes a slow frame after the in-between (gap 3 or more), the in-between stays for 2 vsyncs [I; eye
     test].
   - `present_new_only` counts it as a new picture. Whether a window loop at monitor rate shows every one is measured
     in R4.
7. **GS state after the in-between (Codex 10, Fable 10).** v1 relied on T1 (0 px over 9 inserts, one window [M]).
   v2 does not.
   - **Drawing environment: `envPush`/`envPop`**, a kzgs/PCSX2 patch in `tools/patches/pcsx2-*.patch`
     (`tools/fetch-pcsx2.sh:14-18`). Feasibility was read in `external/pcsx2/pcsx2/GS` by Fable (r2-5); I have not
     re-read it.
     - Not `Freeze`/`Defrost`: `Defrost` flushes, calls `Reset(true)`, reloads all GS memory and resets the CLUT
       (`GSState.cpp:3702-3824`).
     - **Push:** `Flush`, then copy `m_env`, `m_v`, `m_q`, the `m_tr` fields, `m_backed_up_ctx` and the vertex-queue
       head, tail and next (plain members, `GSState.h:135,296`), plus the CLUT. An image transfer in progress is
       excluded on the producer side; the GS-thread check is the safety net of step 6.
     - **Pop:** `Flush`, restore, then redo the derived state as `Defrost` does (`:3800-3815`): `m_prev_env`,
       `UpdateContext`, `UpdateVertexKick`, both contexts' `UpdateScissor` and offsets. Mark all of `m_dirty_gs_regs`.
     - **CLUT:** `GSClut` gets `Save`/`Restore` of `m_clut` (8,192 bytes), `m_CBP`, `m_write` and `m_read` (private
       members). After a restore it sets `m_read.dirty` and `m_gpu_clut_dirty`.
     - The register-tail fallback is dropped: it cannot restore the CLUT.
   - **GS memory outside X (v3, Codex r2-7, Fable r2-6).** Tracked per GS block (256 bytes, the renderer's smallest
     addressing unit) in stream order, last writer wins, for N and N+1. Writers: uploads (by BITBLTBUF/TRXPOS/TRXREG and
     PSM, mapped to blocks through the swizzle of that PSM), local-to-local transfers, and draw targets (FRAME and ZBUF
     by FBP/ZBP/PSM and scissor).
     - Hold unless every block N writes outside X's colour buffer and the shared Z buffer ends with the same content
       after N as after N+1: the block hash of the uploaded bytes **and the same coverage mask**. A block that N and
       N+1 cover differently (partial-block writes) holds (Fable r3-3).
     - **Feedback:** hold when any of N's draws samples a texture (TEX0 TBP, with its PSM and size) that lies in X, Y or
       Z. The live N read the previous frame there; the replay would read N+1. The TEX0 parse is the same pass as
       the FRAME/ZBUF parse.
     - **Read-before-write:** if N reads a block before its own upload, or never uploads it, and N+1 wrote it, the
       in-between draws with N+1's content. That is not a state leak. It is accepted and counted, and R3's t = 0 run
       shows it if the route has it.
     - Hold if N draws into any target other than X and Z.
     - Hold on any write the tracker cannot map (unknown PSM, partial transfer, aliasing it does not model).
     - Then GS memory after the in-between equals memory after N+1 everywhere but X and Z.
     - Z keeps the in-between's depth: R1 confirms that every trusted frame's set-up clears Z as well as colour before
       any Z test. [M] T5: the set-up sprite is drawn with Z always.
     - [M] Textures are re-sent every frame: 74-102 uploads (mostly 92-96), 1.1-1.3 MB. Hash and tracking cost are measured in R2. The
       hashes are taken on the submitting thread: the worker for DIRECT IMAGE, the game thread for PATH3. **[2026-12-07: scene textures only; HUD textures stay resident. See "Data path".]**
   - Display circuits are untouched: the in-between writes no privileged register, and they are snapshotted by
     `kzgsVsyncTry` from our copy (`snapshotPrivRegs`) [C].

**What holds the whole frame (the middle vsync repeats N; a counter per reason, printed every 5 s):**
- **Content.**
  - camera cut: `blendCamera` false (thresholds to fix from shadow data), or no V-first camera in N or N+1;
  - pairing collapse: paired share of parts with vertices under 90%, threshold to fix from R2. [M] Typical: 97.59% at
    the 2-vsync step (T5), 98.6% (T3);
  - not a figure scene: no entry-0 figure runs in N, or N's PATH3 set-up is not the battle set [M: every interval from
    vsync 7,740];
  - GS memory outside X and Z not equal after N and after N+1, a draw target other than X and Z, or an unmapped write
    (step 7).
- **Scene.**
  - overlay switch, PMODE change, frame buffer not alternating, flip gap other than 2 before N;
  - stamp untrusted (step 1).
- **Record and replay.**
  - masked-PATH3 flush (step 2);
  - snapshot refused (step 3);
  - a foreign packet whose position is ambiguous;
  - record or replay queue over its size;
  - the replay interpreter meets an unknown VIF code, a truncated payload or a budget stop;
  - the scan is untrusted;
  - the replay's packet count per send differs from the record (t = 0.5);
  - `g_eeOwnsVu1` set (step 5);
  - a half flip (step 1).
- **Timing and GS.**
  - the replay is not complete, was stopped, or is stale;
  - `kzgsSubmitInterframe` refused: frames queued, not enough ring space, or a transfer in progress at `envPush`;
  - a packet in the quiet interval.
- **Debug mode:** a kzvu state-hash mismatch after a restore turns the feature off for the session and logs it.

**Cost per battle frame (2-vsync window 33.3 ms)**

| where | what | cost | evidence |
|---|---|---|---|
| worker | snapshot, code copy per send | ~3 µs, plus JIT re-validation on the next live program | [M] T4; re-validation not measured |
| game thread / worker | producer lock around ~12k packets; block tracking and hashes of ~1.3 MB of uploads on the submitting thread | not measured | [I] |
| helper thread | scan of N+1 | ≤ 3.8 ms avg, 13.1 max (with pair) | [M] T3 numbers |
| helper thread, critical path | pair + patch after the last scan | pair inside the 3.8; patch not timed | open |
| worker | replay of N | 0.72-0.75 × 14.3 ms median ≈ 10.3-10.7 ms (battle); ≈ 15.6 ms at the Volley | [M] c (T4, offline, inferred live anchor), stream (run 7) |
| game thread | the injection, one kzgs call (~5.5 MB into the 32 MB ring, `kzgs.cpp:106`), under the producer lock | not measured; guessed 1-2 ms | [I] |
| GS thread + GPU | one more frame per game frame; window readbacks also double to 60/s behind it (`kzgs.cpp:1144`, Fable); texture-cache invalidation by the re-uploads | not measured; the largest unknown at 6x upscale | [I] |
| CPU | a fifth busy thread (helper) | matters on 4-core handhelds, where the feature should stay off or measure itself out | [I] |
| memory | 3 send records + replay queue + snapshots | ≤ ~45 MB | [M] sizes |

**Coverage to expect: an upper bound** [M, run 7 `tl_slack.py`, PERF_LOG on, c ≈ 0.72].
- Share of eligible frames that fit:
  - battle: 86.0% at 0 ms margin, 67.4% at 2 ms;
  - melee: 81.4% and 67.8%;
  - Volley: 0%.
- That model leaves out pair + patch on the critical path, the record mutex, the injection and the GS queue gate
  (Codex 8, Fable 9).
- Then subtract the stops. Frames with any sync inside the window: 2.9% in battle, 20.7% in melee, 98.9% at the Volley
  [M]. In v3 only kind-6 syncs and new sends stop a replay, so the loss is at most that. It is split by kind from run 7
  before any new estimate.
- Then subtract the holds. The real share comes from R2.

**Open items**
1. Flat distant cut-outs, grass tufts, shadows and other 30 Hz draws. Do they read the patched V-first camera? This is
   an offline check in the clip run (non-entry-0 programs' kicked vertices against the half-step of N and N+1). The eye
   test raised no complaint, but covered two stretches only [M].
2. The 13-frame unpaired detach pattern (19 parts in 12 of 622 in-betweens, never consecutive [M]). Read the labels in
   `detach.csv`. The candidate fix is Fable's per-figure rigid fallback, tested in T5 first.
3. Matrix-only uploads: what reads them is not traced [M, prototype variant 2]. Offline perturbation test in T5.
4. Which packets draw the HUD banner and button bar: covered by the record, proved by the t=0 identity. Knowing them
   still helps the hold rules. **[2026-12-07: the draws are in the PATH1/PATH2 stream; their textures are resident.]**
5. `envPush`/`envPop`: feasible by Fable's reading of PCSX2's GSState (step 7); the patch is to be written and
   checked by R3's t = 0 run, including frames whose N+2 starts with CLD = keep (counted).
6. Scenes beyond the Chang Ban Po formation view: identity and motion were checked offline on one stretch only [M].
7. Uneven motion is an accepted limit (team, T5).

**Test plan (limits fixed now)**
- **R0, offline (no exe build).** `app/fig_replay.cpp` (interpreter, snapshot, divert, splice, version) is plain C++ with
  no runtime types, and the T4 and T5 tools link it.
  - Pass: T4 identity on 692 of 692 frames (kicks and DIRECT byte-identical), snapshot cycle 691 of 691.
  - Pass: T5 `--clip` gives the same `clip.csv` and `detach.csv`, and renders pixel-identical to
    `E:\kessen2-t5\clip\`.
  - **New, fault-injected stops** (Codex 11, Fable 6): at 1,000 random program and VIF-command boundaries, and (v4)
    1,000 random cycle-budget points in the middle of programs, over the 692 frames, stop, restore and continue live.
    After each mid-program stop, the next live program runs at once, and its kicks are compared with the log (v5,
    Fable r4-1: catches a leftover `lpState`). Pass: the live kicks byte-identical to the log, and the full kzvu state
    hash after each restore equal to the hash before the save.
  - **New, splice unit test:** synthetic foreign packets at (send, index) positions come out at exactly those
    positions.
  - **New in v3, deterministic state-machine tests** (Codex r2-10), with a fake kzvu and a fake kzgs. A stop is forced
    at every transition: before and after the candidate is published, at REPLAY entry, mid-replay, at the exit path,
    during the gate and inside the batch call. Also covered:
    - a queue-full kzgs and a ring short of space, where the batch call refuses;
    - a failed present;
    - `runOnWorker` and the shutdown during REPLAY;
    - concurrent worker and game-thread packets under ring backpressure.

    Pass: no deadlock (each case within 1 s), state restored and waiters woken on every exit, and 0 in-between packets
    visible to the fake kzgs after any refused or held gate.
  - **New in v3, block tracker unit test:** synthetic uploads that overlap in part, use other PSMs, local-to-local
    transfers and draws into other targets. Pass: each produces the hold or pass the rule says.
  - Codex review of the new files (whole files).
- **R1, offline.**
  - **New, stamp check against T2** (Fable 6/8): run the stamp rules over run 2's marked trace (46 GB, kept). Its
    type-3 marks are written on display-register changes and sampled on the game thread, so they stand in for the
    store hook. Pass: in the battle stretch, every frame the rules trust gets the same packets as `s6_t2.csv`'s
    attribution (0 disagreements), and every multi-interval frame is held. This does not prove the store hook catches
    A→B→A; R2 does, by comparing the hook's count with the polled sampler's (each A→B→A logged).
  - **New in v3:** in the same trace, every trusted frame's set-up clears Z before any Z-tested draw (Fable r2-6).
  - The gate on run 7's timeline: reported as the upper bound it is, not a pass limit.
- **R2, shadow run** (needs the user's OK: exe build, one 500 s run on the run-6 route; `K2_FIG_INTERP=replay-shadow`,
  off by default). Everything runs; nothing is sent to kzgs.
  - **New, t=0 identity** (Fable 6): every 10th eligible frame is also rebuilt unpatched (t = 0). Pass: its packet
    sequence (all paths, in order) equals N's live record byte for byte in 100% of compared frames. This catches
    origin, splice and missing-stream errors.
  - **New, state check:** kzvu hash before the save and after the restore, 0 mismatches. 20 sampled frames are dumped
    (record, snapshot, patched bytes, output), and offline `fig_replay` reproduces each byte for byte.
  - **New, injected stops at runtime:** 10% of replays are stopped at a random boundary or mid-program budget point;
    same state check. The hash includes kzvu's running flag and TPC.
  - **New in v4:** the display notifier count per writer site is logged. Every flip in the battle stretch must be
    counted by exactly one of them, as one boundary.
  - Pass:
    - guest VBlank/s within 1% of a switch-off run in each 5 s battle window;
    - added game-thread `vu1Sync` wait p50 ≤ 0.05 ms, p99 ≤ 0.5 ms, max ≤ 2 ms per frame;
    - stop latency: the distribution is reported; max ≤ 1 ms with the cycle budget in force (the budget is tuned until
      it holds);
    - in-between complete with a current version before the middle vsync in at least 60% of eligible frames of the named
      R4 calm stretch. This is the go/no-go for R4, not a coverage claim (Codex r2-11). Completion and hold rates are
      reported per scene (battle, melee, Volley) at the user's upscale.
  - Logged: holds by reason, scan, pair and patch times, producer-lock wait and hold time, block-tracking time, JIT
    re-validation, syncs by kind, `vu1_mem` count.
- **R3, inject runs with a GS trace** (user's OK; two short runs). The injected packets get their own trace mark.
  - **t = 0 run** (Fable 5/6): every injected present must be 0 px from N's real present in the offline render. This
    catches field, splice, env and texture state. The frames whose N+2 starts with CLD = keep, the read-before-write
    count and the safety-net skips are reported.
  - **t = 0.5 run:**
    - every real flip's present and both buffer decodes 0 px from the same trace with the injected segments removed;
    - each in-between equal to an offline render of its dumped record (not just "differs from N");
    - 0 injected packets after a held or failed gate.
  - Timing is not read from these runs (trace load).
- **R4, inject run without a trace** (user's OK; one run). Pass:
  - new pictures/s in every 5 s window of the named calm stretch at least 30 + 30 × (R2's completion share for that
    window) − 2 (Fable r2-9);
  - refused real-flip presents ≤ the switch-off run's, per 5 s;
  - present order log (stamp, kind): 0 cases of an in-between after N+1 or out of order;
  - guest VBlank/s within 1%.

  Logged: GPU busy, GS-thread frame time, readback time. Then the SOP strain test (CPU limit, the user's upscale) for
  both sides.
- **R5, the user's eye test** at real settings: a calm battle, the follow-the-army stretch, melee and the Volley, on and
  off. Then the war council, a movie, menus and save/load: the holds must engage (counters), with nothing different
  from off.
- After R5: a player setting (off by default) and a launcher/manifest row, in one commit.

**Risks**

| risk | evidence | kind |
|---|---|---|
| GS thread or GPU cannot render twice per game frame at the player's upscale | none yet; R4 | [I] |
| `envPush`/`envPop` patch misses a piece of GS state | Fable's reading of GSState; R3 t = 0 | [I] |
| A→B→A display changes missed (store hook not on every write path) | R2 compares hook and sampler | [I] |
| Producer lock or injection too costly on the game thread | not measured; R2/R4 | [I] |
| Replay differs from live in other scenes (VU0 writes, other programs) | identity on one stretch | [M], limited; t=0 identity in R2 covers the route |
| Stop latency longer than expected | cycle-budget stop points; R2 distribution | [I] |
| Many frames held by the stamp or texture rules | not measured | [I]; R2 counts |
| HUD, cut-outs and other draws step at 30 Hz next to 60 Hz figures | eye: no complaint in two stretches | [M] eye, [I] elsewhere |
| Unpaired parts detach for one in-between | 19 parts in 12 of 622 | [M] |
| Coverage well under the upper bound | model omits several costs | [I] |
| Fork VIF1 semantics change later | T4 limit | [I]; R0 catches it |
| Replay drift of the test recording (about 1 run in 5-7) | earlier runs | [M]; on-course checks stay |

**Not done:** any code, any build or run, any commit. Implementation waits for the user's go.

**Review round 1 (Codex and Fable, 2026-12-06, at the user's request).** Input: `work/stage5/review/input1.md` (brief,
this section, `fig_interp.h`, `vu1_microvu.cpp`, `gs_pcsx2.cpp`, kzgs threading notes). Answers:
`work/stage5/review/codex_r1.md` and `fable_r1.md`. **Both: not ready to implement as written; neither proposes a
different approach.** Those findings are on v1; v2 answered them, and v3 is the current text.
- Both, and confirmed in code: the "GS has no frame queued" gate is wrong. `app/gs_pcsx2.cpp:406` sets
  `maxQueuedFrames = 2`, and kzgs has no accessor for its queued-frame count.
- Both: the single-producer argument for kzgs and the segment record are not established.
  - Fable found the code paths, not yet checked by me: VIF1 DIRECT (PATH2) is submitted by the worker; HLE
    `GS::writeRegister` PATH3 reaches the hook with no `vu1Sync`; an MSKPATH3 unmask flushes PATH3 from the worker in
    the middle of a send.
  - Fix: tag each packet's origin when it is submitted, and record its position as (send, kick index).
- Fable (from code): `vu1Sync` would skip its wait during a replay the worker started itself, because `g_workerIdle`
  stays true. The replay must be visible in the wait predicates.
- Both: stop and restore need a written state machine and lock order. The snapshot must cover everything kzvu and the
  fork's VIF1 hold (pending command, IMAGE remainder, `m_path3Masked`, VPU_STAT), or refuse to start.
- Fable: an in-between can be built on an incomplete N+1. It must carry the send counts of N and N+1, and any later
  send of N+1 invalidates it.
- Fable: field parity. The in-between presents on the other field (kzgs interlace mode Automatic).
- Both: the tests need more.
  - a t=0 identity: the unpatched replay queue must equal the packets kzgs received live, all paths, in order;
  - a t=0 injected present must be 0 px from N;
  - full state hashes before the save and after the restore;
  - stops injected at random program boundaries;
  - p99 and maximum waits, not only the median.
- Both: the 86% coverage is an upper bound. Pairing and patching run after the scan and are not in `tl_slack`; the
  injection, readback, ring and GPU costs are not measured.
- Codex: state the latency claim narrowly, as no deliberate delay when an in-between is ready.
- Fable: send the register tail by default. Hold when N's texture uploads are not repeated by N+1.

**Round 1 resolution (v2; Fable's code claims checked by me in the fork, kzgs and the app before revising).**

| finding | change in v2 |
|---|---|
| Codex 1 latency claim | Narrowed to "no deliberate delay when ready"; deadlines are measured in R2-R4 |
| Codex 2, Fable 2: single producer, origins | Producer list from the code. Record = exact live kzgs sequence under one mutex. Origin tagged at submit with (send, index). Masked-PATH3 flush held. Injection gate under `g_workerMutex` with the worker IDLE |
| Codex 3, Fable 4: queue depth | kzgs accessors: 0 frames queued and ring space before sending, so the present cannot be refused after the send |
| Codex 4, Fable 1: stop and waits | State machine IDLE/LIVE/REPLAY under `g_workerMutex`. `g_replayActive` in every wait predicate. Stop acknowledged after the restore. No µs bound claimed until R2 measures the unit |
| Codex 5, Fable 7: snapshot | kzvu contract listed. Fork VIF1 read only and refused when anything is pending. `kzvuExecute` direct (no VPU_STAT leak). Full-state hash check |
| Codex 6, Fable 3/8: stamp, completeness | One (PMODE, DISPFB1, DISPFB2) sampler. Off-by-one pinned. Trust rules. Version by send counts. Start point stated. R1 checked against T2's attribution |
| Codex 7: whole frame | The record is the whole live sequence; t=0 identity in R2 |
| Codex 8, Fable 9: costs | Coverage marked as an upper bound. Pair+patch on the critical path. Readbacks, ring, texture cache, fifth thread in the table |
| Codex 9: holds | Operational fail-closed reasons added; content thresholds calibrated from R2 |
| Codex 10, Fable 10: GS state | kzgs `envPush`/`envPop` including the CLUT buffer (open: feasibility), register-tail fallback, texture-area hold |
| Codex 11, Fable 6: tests | Fault-injected stops (R0, R2). Splice unit test. t=0 identity (R2). t=0 injected present 0 px (R3). Offline-render comparison of in-betweens. p99 and max limits. Present-order log |
| Fable 5: field | Present with flip k's field; proved by R3 t=0 |
| Codex 12: fenced batch | Taken in substance: the injection is one batch on the game thread with a gate that guarantees its present |

**Review round 2 (Codex and Fable, on v2, 2026-12-06).** Input `work/stage5/review/input2.md`; answers `codex_r2.md`,
`fable_r2.md`.
- Both: close, but not ready. Still open in v2:
  - display changes missed by polling (A→B→A);
  - the producer gate not part of packet submission;
  - the kzgs batch not reserved atomically (and the window thread is a second kzgs producer);
  - GS-state restore not specified;
  - the texture hold too coarse.
- Fable (code): kind-6 syncs hand out a raw VU1 pointer, so a self-started replay can still race the guest.
- Fable: the t=0 identity had nothing to compare worker packets with.
- Fable read PCSX2's GSState: `envPush`/`envPop` is feasible, and the doc now gives the exact state.
- Fable verified the lock order arbiter, then record, then kzgs on all three paths.

**Round 2 resolution (v3 = the current text; Fable's kind-6, readback and config claims checked by me).**

| finding | change in v3 |
|---|---|
| Codex r2-1 stamp A→B→A | Boundaries counted by a fork hook on the PMODE/DISPFB stores, not polled. The sampler is a cross-check, and R2 compares the two |
| Fable r2-7 two stores | A boundary needs both DISPFB circuits on the new buffer. A half flip holds |
| Codex r2-2, Fable r2-8 waits and wake-ups | Queue priority; every stopping path sets stop under the mutex while active; one exit function restores, clears and notifies; candidate published under the mutex |
| Fable r2-1 kind 6 | `g_eeOwnsVu1`: no REPLAY between a kind-6 sync and the next send or vsync; a hold reason |
| Fable r2-2 which syncs stop | Only kind 6, sends, `runOnWorker` and the shutdown |
| Codex r2-3/4/8, Fable r2-4 gate and batch | Brief `g_workerMutex` check that moves the candidate out; the producer lock held over the packet-count check and the batch; one kzgs call that checks and pushes envPush, packets, envPop and the vsync under kzgs's mutex, or pushes nothing |
| Codex r2-5 record lock | Lock order verified by Fable; contention measured in R2; backpressure stress test |
| Codex r2-6, Fable r2-5 GS state | envPush/envPop specified from GSState, including the CLUT; tail fallback dropped |
| Codex r2-7, Fable r2-6 texture hold | Per-block last-writer tracking of uploads, local transfers and draw targets; holds on unmapped writes; Z-clear check in R1 |
| Fable r2-3 worker packets | Hash and size per worker packet; hold on a count mismatch |
| Codex r2-9 stop limit | Cycle-budget stop points; the limit applies with the budget, and the distribution is reported |
| Codex r2-10 tests | Deterministic state-machine tests with a fake kzvu and kzgs; block tracker unit test |
| Codex r2-11, Fable r2-9 limits | R2's 60% is only the go/no-go for the named stretch; R4's limit derives from R2's share; per-scene rates |

**Review round 3 (Codex and Fable, on v3, 2026-12-06).** Input `work/stage5/review/input3.md`; answers `codex_r3.md`,
`fable_r3.md`.
- Both: the round-2 findings are resolved or partly resolved in the design.
- Codex: the record lock still spans a transfer that can block. Accepted, measured in R2.
- New:
  - Codex: the replay's per-program VU setup and microcode invalidation were not specified, and `kzvuExecute` finishes
    a running program first, which could defeat the stop bound.
  - Fable (code): there is no single DISPFB/PMODE write path. The HLE `applyGsDispEnv` alone would bypass a
    memory-store hook.
  - Fable: the batch call cannot see the GS thread's transfer state.
  - Fable: three more per-block cases.
  - Fable: mid-program stops were missing from the tests.

**Round 3 resolution (v4 = the current text; the writer sites and `Push` locking checked by me).**

| finding | change in v4 |
|---|---|
| Fable r3-1 write paths | One argument-less notifier after every writer (sites listed); FBP-only compare; per-site counts in R2; grep check in the fork tests |
| Fable r3-2 transfer state, lock | Transfer state decided from the producer-side record; GS-thread skip as a counted safety net that keeps the "on screen" stamp at N; batch under `s_produce_lock` once |
| Codex r3-1 VU setup | SetTop, FBRST and MicroWritten per program, after MPGs and after both code restores, as `runProgramCore` and T4 do |
| Codex r3-2, Fable r3-4 stop bound | Execute/Continue with a budget; the next MSCAL only after the program ends; running state cleared on exit and hashed; mid-program stops in R0 and R2 |
| Fable r3-3 blocks | Coverage mask, feedback hold, read-before-write accepted and counted |

**Review round 4 (Codex and Fable, on v4, 2026-12-06).** Input `work/stage5/review/input4.md`; answers `codex_r4.md`,
`fable_r4.md`.
- Fable: one design change left, plus two small additions; "nothing else blocks implementation".
  - The change: the mid-program stop must also clear microVU's resume state `lpState` and the GIF buffer, without
    `kzvuReset`, and the snapshot must cover the whole VU1 register block.
  - The additions: the memory-init DISPFB writer, and provisos for the transfer tracker.
- Codex: two resolved, three partly.
  - New items: per-site wait predicates, a skip of exactly one batch, an explicit half-flip state, the worker send
    context, and the limit of the grep check.
  - One item rejected: a real present racing the batch. Both run on the game thread.

**Round 4 resolution (v5 = the current text).**

| finding | change in v5 |
|---|---|
| Fable r4-1 abort state | `kzvuAbortProgram()` (VPU_STAT, `lpState`, GIF buffer); `kzvuSaveVu1`/`kzvuLoadVu1` for the whole VURegs; R0 runs a live program right after each mid-program stop |
| Fable r4-2 init writer | Whitelisted; resets the boundary state if run after boot |
| Fable r4-3 transfer provisos | Global tracker; unknown until the first TRXDIR; kzgs's dropped-IMAGE rule; hold on TRXDIR = 1; skipped vsync decrements the queue count |
| Codex r4-1 grep limit, predicates | Limit stated and accepted; wait-site table |
| Codex r4-3 real present race | Rejected: same thread |
| Codex r4-4 batch skip | Batch id; skip exactly that batch; published back; R0 fake-kzgs test |
| Codex r4-5 half flip | Explicit `halfFlip` flag |
| Codex r4-6 send context | RAII scope around `processVIF1Data`; index advanced only for worker PATH1/2 |

**Review round 5 (on v5, 2026-12-06; Codex `codex_r5.md`, Fable `fable_r5.md`; both: nothing blocks R0; Fable's three wait-site fixes are now in the table above).**
- Codex: **no finding blocks starting R0.** Under the user's rule ("start R0 if Codex finds no blocking issues"), R0
  started.
- Codex's open items, to be settled inside R0 before R0 counts as done:
  - **Major: shutdown during REPLAY.** The exit function must check `g_workerStop`. The order is stop → restore →
    worker exit, never a return to the wait loop or a new replay.
  - The new predicates and stop/wake must be tested in the real `workerMain`/`vu1Sync`/`runOnWorker`/`streamHook`
    code, not only in a model.
  - The skipped batch id needs a thread-safe handoff that also covers several skips before the next gate (a counter
    plus the last id, both atomic).
  - Exact `halfFlip` transitions: intermediate values, and PMODE during a half flip (it holds).

### R0 progress (2026-12-06; offline only: no exe build, no game run, nothing committed)
Files (new, untracked): `app/fig_replay.h/.cpp` (the replay engine as a library), `app/fig_worker.h` (the worker state
machine as pure functions over the flags kept under `g_workerMutex`), and in `work/stage5/r0/`: `t5_lib.cpp` (T5's
clip tool on the library), `test_splice.cpp`, `test_worker.cpp`, and the build scripts. Not in CMakeLists yet.

| test | result | kind |
|---|---|---|
| T5 clip on the library (692 frames) against the T5 reference | all eight outputs byte-identical (clip.csv, detach.csv, triples.csv, masks.bin, both indexes, both traces: 8.3 GB), log identical; live identity 0 kick mismatches, control mismatches 0 | measured |
| Boundary stops (`K2_R0_STOPS=5`: every 5th full frame replayed from its snapshot with a stop after a random number of execution units, then restored) | 138 frames, 135 stops landed inside the frame, kzvu running after 0, snapshot hash after restore differs 0; the live pass after each restore still 0 kick mismatches; outputs unchanged | measured |
| Splice (`figreplay::splice`: foreign packets back at their (send, index) positions) | PASS: before the first packet, mid-send, end of send, an empty send, two at one position, after the last; rejects positions past the end, out of order, empty packets | measured |
| Worker state machine, threaded with a fake kzvu (200 rounds × 3000 random operations: sends, syncs of every kind, kind 6, `runOnWorker`, vsyncs, candidates from a helper thread; every second round shuts down during a replay) | PASS: 240k live jobs, 30k calls, 78k kind-6 syncs, 17.8k replays (11.4k stopped); one kzvu owner at a time; every kind-6 sync returns with no replay and the live state intact; no replay while the guest holds its VU1 pointer; 6.1k other-kind syncs returned while a replay ran (not delayed); shutdown during REPLAY restores and exits; max stop latency 321 µs (fake units of ~2000 spins, says nothing about real units) | measured |
| The worker test catches broken predicates | kind 6 waiting for live work only: 13,500 failures; the guest's pointer not recorded: 49 failures; stop acknowledged before the restore: failures and a deadlock | measured |

Codex code review of the new files (whole files; `work/stage5/review/codex_r0code*.md`), three rounds to "no issues":
- r1: a budget stop now ends the replay (`stopped`; live gives up the same way, so identity is unchanged, re-measured);
  the shutdown-in-REPLAY test now shuts down inside the lock that sees the replay (100 of 100 rounds landed);
  `runOnWorker`'s return is checked (call finished) and the deviation counted (2,081 returns while a replay ran);
  `splice` guards sizes over 4 GB. One finding rejected (stop after the first unit: `processSend` checks per command).
- r2: the same point narrowed to a send whose last command is the MSCAL: fixed with a check right after the first
  `kzvuExecute`. Re-measured after each round: clip run with injected stops byte-identical, tests PASS, mutants caught.
- r3: no issues.

Decisions made while writing `fig_worker.h` (to check in review):
- `runOnWorker` waits for its own call to finish and live idle, not for `!g_replayActive`. Calls are taken only
  outside REPLAY (priority calls → jobs → stop → replay), and the caller touches no kzvu state after return, so waiting
  out a replay that started after the call would only add latency. The v5 table says "plus `!g_replayActive`": this is
  the one deviation.
- `workerNext` checks `g_workerStop` before a candidate, and a replay is never entered with a queue non-empty, so
  shutdown during REPLAY is: stop → restore → exit function → the loop sees `Exit` (Codex r5).
- Shutdown's existing `vu1Sync(0)` is a live-only sync; the shutdown stop comes from `requestStop` with `g_workerStop`.

**kzvu patch and mid-program stops (2026-12-06, user: "Yes, patch kzvu").** `external/kzvu` (vendored; listed in
its `VENDORED.txt`): `kzvuSaveVu1`/`kzvuLoadVu1`/`kzvuAbortProgram` in `include/kzvu.h` and `shim/unity/KzvuMicroVU.cpp`,
GIF-buffer, packet-count and pending-interrupt accessors in `shim/KzvuShims.cpp` and `shim/include/kzvu_shim.h`. The blob
holds VU1's whole `VURegs` (Mem/Micro pointers kept on load), `microVU1.prog.lpState`, the VU1 half of VPU_STAT, the
partial XGKICK packet, the VU1 thread's pending interrupts and the packet count: a superset of what PCSX2's own savestate
keeps for VU1 (`vuMicroFreeze` fields + `vuJITFreeze`'s lpState). `figreplay::Engine::putSnap` now restores only
through abort + memories + `kzvuLoadVu1` (no register setters). `kzvu.lib` rebuilt (target `kzvu` only; the exe is
not rebuilt and calls none of the new functions).

| test (692-frame clip, `t5_lib`) | result | kind |
|---|---|---|
| no stops | all outputs byte-identical to the baseline (traces, CSVs, log); live identity 0 | measured |
| 135 boundary stops (`K2_R0_STOPS=5`) | restore hash equal 135/135; outputs identical | measured |
| 691 stops at a random execution unit (`K2_R0_STOPS=1 K2_R0_MID=1`: units of 8-135 cycles; pass 1 counts the frame's units, pass 2 stops at a random one), 525 mid-program | kzvu running after the restore 0, hash equal 691/691, the next live program's kicks byte-identical to the log on every frame; all outputs and the log identical to the baseline | measured |
| interrupt leak: INTC_VU1 forced pending after each stop (as a D/T-bit stop in a replay) | pending after the restore 0/691, after the next live pass 0; live passes never raise one in this clip; no replay raised one by itself | measured |

Codex review of the patch, five rounds to "no issues" (`work/stage5/review/codex_kzvu*.md`): r1 the pending interrupt
state and the packet count were not saved (fixed: both in the blob, abort clears INTC_VU1); r2-r4 bounds checks on the
blob size (none reachable on x64, all fixed: subtraction check, u64 size field, empty GIF load clears) and a note that
the blob copies padding and is process-local.

Still to do in R0:
- Wiring `fig_worker.h` into `app/vu1_microvu.cpp` (the real wait sites; Codex r5 wants the real code tested), behind
  the feature switch with today's predicates when it is off. Changes the exe: asked first.
- Block tracker unit test (the tracker is not written yet); the skipped-batch counter and last id (atomics); the
  `halfFlip` transition table and its test.
- (done) Codex review of the new files: no issues after three rounds.

### Stage 5 integration into the exe (2026-12-06; exe built, feature off by default; no game run, nothing committed)
What changed (all uncommitted):
- **`app/fig_worker_sync.h` (new):** `figworker::WorkerSync<Job>`, one class with the worker's queues, mutex, condition
  variable, the `fig_worker.h` flags, the live-only idle atomic and the replay stop atomic. It holds the worker loop
  (`workerLoop(runJob, runReplay)`) and every wait site of the v5 table: `pushJob` (streamHook), `fastIdle`/`waitIdle`
  (vu1Sync), `runOnWorker`, `onVsync`, `requestShutdown`, `publishCandidate`. The stop is acknowledged (exitReplay,
  notify) only after `runReplay` has returned, and it must have restored before returning. Test-only mutants are
  compile switches (`K2_FIGWORKER_MUT`, 0 in the exe).
- **`app/vu1_microvu.cpp`:** the worker uses `g_sync`. The job body is `runStreamJob`, unchanged apart from the shadow
  hooks. `shutdownVu1` calls `requestShutdown`. `vu1OnVsync()` is new and is called from the game-thread vsync hook in
  `app/gs_pcsx2.cpp`. `app/fig_replay.cpp` is now in `CMakeLists.txt`.
- **Switch `K2_FIG_INTERP=replay-shadow`** (`figinterp::mode() == 2`; the stage-4 scan runs only for `scan`). It is
  refused unless VU1 is microVU on the worker thread (`PS2X_VU1_THREAD`). No settings or launcher row.
  - Every `K2_FIG_SHADOW_EVERY`-th live send (default 8) is captured on the worker: the kzvu state before the send
    (`takeSnap`), the fork's VIF1 registers (`vif1_regs`, DBF = stat bit 7), its bytes and FBRST, and the hash of its live
    kicks.
  - A capture is refused on a pending IMAGE remainder, masked PATH3 or a non-empty masked FIFO, or a running program.
  - When the worker is idle it replays the send. Kicks go to the engine (`g_kickDivert` in `onXgkick`; nothing reaches
    the GIF or kzgs). It compares the kicks with the live ones (a t=0 identity per send), then runs the exit function:
    `putSnap(live)`, i.e. abort and restore, then the state hash. A hash mismatch or a refused load turns the feature
    off for the session.
  - `K2_FIG_SHADOW_STOP=<percent>` injects stops at a random execution unit.
  - At shutdown a `[figshadow]` line prints: captures and refusals; replays done and stopped; t=0 equal/differ; hash
    equal/differ; JIT re-validations; replay time; stop latency; other-kind syncs during a replay. Replay cycles are
    subtracted from `vu_cycles` in `vu1Stats`.
- **Feature off:** no candidate is ever published. `workerWakes`/`workerNext` reduce to calls, jobs, stop. Every kind,
  6 included, keeps the lock-free fast path and the live predicate, and the counters are as before. The one difference:
  the backpressure counter is now incremented after its wait, not before. `runOnWorker` still has no caller in the exe.

Reviews. **Codex**, on the whole changed files (`work/stage5/review/input_int*.md`, `codex_int1-3.md`):
- r1: one minor finding, that the shadow paths are covered only by the game run. Accepted as a known gap.
- r2: "No issues".

**Fable** (project rule after a Codex finding; same input plus the real files): 5 findings, all checked in code by me.
Codex had missed the major one.
1. **Major, fixed:** a kind-6 sync arriving during a live job asked its stop once, before waiting. The worker finished the
   job, kept the mutex and entered a replay, so the game thread waited for a whole replay. Fix: `Flags::eeWaiters`.
   `workerWakes` and `replayMayStart` refuse a replay while a kind-6 sync waits.
2. **Test gap, fixed:** the class counts `replaysWithEeWaiter` (must be 0), and mutant 4 drops the waiter condition.
3. **Minor, fixed:** `kzvuMicroWritten` zeroes microVU's `lpState`, and it ran after `kzvuLoadVu1`. `putSnap` now
   re-validates before loading the blob.
4. **Minor, fixed:** with the feature on, every EE VU1-memory access took the mutex. Kind 6 now has a fast path,
   `eeOwnedIdle_`, while the guest already owns VU1 memory and nothing has been queued since. It is cleared by
   `pushJob`, `runOnWorker` and `onVsync`.
5. **Minor:** `s_total_cycles` is subtracted in the stats. TOP/ITOP/FBRST are not restored, because every live program
   sets them first.

**Codex r3** on the fixed files: "No issues found".

Tests (offline):

| test | result | kind |
|---|---|---|
| Threaded test on the real `WorkerSync` (`work/stage5/r0/test_worker.cpp`, `build_worker_sync.bat`): 200 rounds × 3000 random operations, 50 rounds with the feature off, fake kzvu only in the job/call/replay bodies | PASS: 240k jobs, 30k calls, 77.7k kind-6 syncs (21.7k fast path, 11.2k of them with the feature on, each while the test's own record said "owned, nothing queued"); 13.2k replays (0 with the feature off), 10.6k stopped; 0 replays started while a kind-6 sync waited; 50 of 50 shutdowns landed in REPLAY; max stop latency 178 µs (fake units) | measured |
| Mutants on the real class | 1 (kind 6 waits live only): 5,528 failures; 2 (no EE ownership): 28; 3 (stop acknowledged before the restore): failures, then a deadlock caught by the watchdog; 4 (waiting kind 6 ignored): 150 failures, 2,803 replays started with a waiter | measured |
| T5 clip with 691 mid-program stops after the `putSnap` change (`int_mid.sh`, `E:\kessen2-t5\clip_k_int`) | hash after restore equal 691/691, kzvu running after restore 0, interrupts pending 0; live identity 0 kick mismatches; all eight outputs and the log identical to the baseline | measured |
| Exe build, switch off by default | `out/kessen2/Release/kessen2.exe` 2026-12-06 13:40:56, no warnings from the changed files | measured |

Not tested yet: the shadow paths in the running game (capture, kick diversion, vsync hook, the fork's VIF1 read at a send
start), and whether the feature-off exe runs as before. Both need the game runs proposed to the user:
- run A: switch off;
- run B: `K2_FIG_INTERP=replay-shadow K2_FIG_SHADOW_STOP=10`;
- both on the run-6 route, `PS2X_PERF_LOG=1`.

Still open (R0/R2): block tracker, `halfFlip` transitions, the skipped-batch counter, the helper thread's
scan/pair/patch and candidate publishing, the display notifier, the producer lock.

**Game runs (user: "Yes, run both", 2026-12-06 13:52-14:10).** Script `work/stage5/run_int.sh A|B`: run 6's route,
recording and settings, 500 s, exe 13:40:56. Logs `work/int-runA.log` and `work/int-runB.log`, shots in
`work/shots/int-run*`, summary by `work/stage5/cmp_int.py`. Cards restored after both.

| | run 6 (reference) | A: switch off | B: replay-shadow, 10% injected stops |
|---|---|---|---|
| on course | check 1 PASS, all 9 overlays | **off course**: check 1 PASS only "as far as reached". It stopped on a tutorial dialog around 400 s (the user saw it pause), and efevt16/efihasha were never loaded | all 9 overlays in run 6's order; check 1 FAILs only on (b): efevt16 at vsync 26,203, 58 before the frozen 26,261, inside (c)'s ±600 |
| guest VBlank/s (99 windows of 5 s) | median 60.00, min 59.9 | median 60.00, min 59.8 | median 60.00, min 59.8 |
| game fps, slow frames, audio underruns | 30.00, 12, 0 | 30.00, 15, 0 | 30.00, 12, 0 |
| VU1 programs (route weight) | 155.1M | 126.8M (lighter path, off course) | 157.7M |
| worker wait time, reg_read waits | 80.7 s, 11,487/32,625 | 81.3 s, 11,617/32,674 | **89.8 s** (+11%), 11,510/32,625; path3 1/2,609 |
| vu1_mem syncs (kind 6) | 0/0 | 0/0 | 0/0 (kind 6 never runs on this route) |

Shadow line (run B), measured:
- **Captures:** 1,874, none refused.
- **Replays:** 1,874; 1,564 done, 310 stopped (196 of them injected).
- **t=0 kicks:** equal on 1,564 of 1,564 completed sends, 0 differ.
- **State hash after restore:** equal 1,874 of 1,874, 0 differ; 0 loads refused.
- JIT re-validations 341. Replay time 13.9 s in total, longest single replay 23.9 ms.
- **Stops acknowledged:** 654, latency mean 1.6 ms, max 5.7 ms.
- Other-kind syncs returned during a replay: 1,461.

Reading:
- The integration works in the game. Every replay restored the exact state, and every completed replay reproduced the
  live kicks of its send.
- Feature off shows no speed regression on the stretch run A covered. Run A's drift is the known replay drift; that it
  was caused by the change is not excluded, but there is no sign of it: the sync counts match run 6 within 1%.
- One measured cost to fix before R2: stop latency mean 1.6 ms and max 5.7 ms, against the design's limit of
  max ≤ 1 ms. The engine's `unitCycles` is still one unit per program (1 << 24), so a stop waits for the running
  program and VIF command to end. Shadow mode does not set a cycle budget yet. Run B's +9 s of worker wait time
  (+11%) is consistent with live sends waiting for those stops (inferred, not split).
- Next step for R2: set a cycle budget (e.g. `K2_FIG_SHADOW_UNIT`) and measure the latency distribution.

**Run C: cycle budget (user: "Yes, add the budget", 2026-12-06 14:15).**
- What changed: `K2_FIG_SHADOW_UNIT`, default 2,048 VU cycles per execution unit (0 = one unit per program), plus a
  latency split in the `[figshadow]` line. Exe 14:15:25. Same script (`run_int.sh C`), log `work/int-runC.log`.
- On course: same scene sequence as run 6. Check 1 FAILs only on (b): efevt16 at vsync 26,192, inside (c)'s ±600.
- Speed: guest VBlank/s median 60.00, min 59.8; 0 underruns; game fps median 29.99; slow frames 18; worker wait 87.3 s.
- Shadow, measured:
  - replays 1,873: done 1,559, stopped 314 (injected 196);
  - t=0 kicks equal 1,559 of 1,559;
  - state hash equal 1,873 of 1,873;
  - 16.1M execution units.
- **Stop latency split.** The stop is seen in the replay after mean 1 µs, max 59 µs (160 real stops). The restore takes
  mean 2 µs, max 25 µs; the debug hash mean 34 µs, max 183 µs. Ask → acknowledge is still mean 1.77 ms, max 5.3 ms.
- Cause (found in the code): a stop that arrives after `processSend` has ended waits for the t=0 comparison. That
  comparison hashed every kick byte one at a time (several MB per send), in the exit path, without checking the stop.
  The same byte-wise hash ran on the live worker for every captured send, which probably explains part of the worker
  wait time (inferred).
- Fix (exe 14:26:40, not run yet): the hash now takes 8 bytes per step; the comparison checks the stop per kick and
  is skipped when a stop arrives (counted as "skipped by a stop"); the class also reports ask → replay-return.
  (Superseded by the review rounds below: the skip is gone.)

**Review rounds 4-7 on the fix and the run D plan (user: "have fable and codex review and confirm plan", 2026-12-06).**
Inputs and answers: `work/stage5/review/brief_int4-5.md`, `input_int4-7.md`, `codex_int4-7.md`.
- Round 4, Codex: (1, major) the acknowledgement time was sampled before `exitReplay` and the notify; (2, minor) stops
  that arrive after the send had no phase. Fable: (1, major) skipping the t=0 comparison on a stop dropped exactly the
  heavy sends; (2) the live side still hashes per captured send (accepted as a measured cost); (3) as Codex 2;
  (4) injected stops only covered the first ~400 units; (5) `xgkicks` counted diverted kicks, budget stops not shown;
  (6) workload differs between runs by a few percent (folded into the plan). All accepted and fixed:
  - acknowledgement sampled after `exitReplay` + `notify_all`, under the mutex; new count of stops over 1 ms;
  - phase split per stop: before the send, in it, after it (count and max of ask → return each);
  - each replay kick is hashed as it arrives in the divert branch of `onXgkick`, same chunking as the live hash; the
    exit comparison is O(1) and never skipped;
  - injected stops drawn over the last completed replay's unit count; budget stops in the `[figshadow]` line.
  They agree on the phase gap (Codex 2 = Fable 3); each found one major the other missed.
- Round 5: Codex "no issues, plan confirmed". Fable: 4 findings, all fixed: the `xgkicks` correction was double
  (the save blob already carries the GIF packet count; subtraction removed); injected-stop counting and phase
  attribution edge cases; plan wording (phase counts may sum to less than acknowledged stops).
- Round 6, Codex on Fable's fixes: (1) a real stop coinciding with the injected unit was counted as injected; (2) a
  replay whose captured state failed to load was given a phase. Both fixed (exe 14:41:21).
- Round 7, Codex: "no issues", "plan confirmed".
- Offline after the fixes: threaded test on the real class PASS; mutants 1-4 all caught; clip test 691 of 691
  mid-program stops identical with hash equal.

**Run D plan, confirmed (not run; needs the user's OK).** One 500 s replay of the run-6 route, unattended, card
protected, exe 14:41:21, `K2_FIG_INTERP=replay-shadow K2_FIG_SHADOW_STOP=10`, unit 2,048 (`run_int.sh`).
- Valid only if on course: the 9 overlays in run 6's order, efevt16 within ±600 vsyncs of 26,209 (check (b) reported).
- Pass limits: t=0 kicks differ 0 and equal = done; state hash differ 0; loads refused 0; not turned off; budget stops 0.
  Stop ask → acknowledged max ≤ 1 ms and mean ≤ 100 µs (an outlier with the mean under 100 µs and ask → return close
  to it is OS preemption: reported); over-1-ms count and phase maxima reported. VBlank/s within 1% of run 6 in every
  window, underruns 0. Game fps median ≥ 29.9, slow frames flagged above 18. Worker wait within 5% of run 6 (80.7 s,
  155.1M programs; per program if programs differ by over 2%; a miss under ~3% beyond is inconclusive).
- A failed limit: read the split, fix the located part, no further run without the user's OK.

**Run D result (user: "Yes, run D", 2026-12-06 14:44; exe 14:41:21; log `work/int-runD.log`): one limit FAILS (worker wait).**
- On course: the 9 overlays in run 6's order, efevt16 at vsync 26,208 (reference 26,209); check (b) fails as on B/C.
- Shadow: 1,873 captured, 1,873 replays, done 1,710, stopped 163 (injected 103); t=0 kicks equal 1,710/1,710; hash
  equal 1,873/1,873; loads refused 0; budget stops 0; not turned off; JIT re-validations 200. **PASS.**
- Stop latency: 61 acknowledged, mean 28 µs, max 845 µs, over 1 ms 0; all but one in the send (max 843 µs, seen after
  mean 14 µs, max 826 µs); restore mean 2 µs, hash mean 8 µs. **PASS** (B/C: mean 1.6-1.8 ms, max 5.3-5.7 ms).
- Speed: guest VBlank/s median 60.00, min 59.8, no window under 59.4; underruns 0; game fps median 30.00; slow frames 13.
  **PASS.**
- Worker wait: 87.2 s against run 6's 80.7 s (+8.0%); programs 158.0M against 155.1M (+1.9%, under the 2% rule, so
  totals compare; per program +6.0%). **FAIL** (limit 5%, beyond the 3% inconclusive band). B and C had the same excess
  (89.8 s, 87.3 s), so it did not come from the stop latency, which is now ~2 ms in total over the run.
- Not located: the extra ~6.5 s is on the live side or caused by the replays, but no counter splits it. Candidates
  (inferred, not measured): copying every 8th send and its pre-snapshot on the live worker (~8.7 GB over the run);
  hashing the live kicks of captured sends; live microVU blocks recompiled after a replay with different code changed
  the JIT state (200 re-validations); cache contention from 11.4 s of replay work. Next: time each of these on the live
  path (counters only, feature off unchanged), then one run with the user's OK.

**Plan to locate the extra wait, reviewed by Codex and Fable independently (user: "check plan with codex and fable
independently", 2026-12-06). Brief `work/stage5/review/brief_int6.md`; answers `codex_int8.md` and the Fable report
below. Both: "changes wanted"; nothing built or run.**
- They agree: keep the capture-only run conditional/second; no clock read per kick (Codex: sample; Fable: count bytes,
  calibrate the hash in ns/byte at shutdown); (a) and (b) are parts of (d), not extra time; judge the 5% limit as a
  guard for the parts the shipping replay keeps, not for harness-only capture and hashing.
- Fable only, from logs already on disk (summed `[perf:ee]` windows): the worker slowdown is uniform, not bursty
  (exec per program +7.6% over run 6, above +3% in 75 of 79 windows; GS hand-off per packet +19% in every window);
  part of it is build/session drift, not the feature (run A, feature off, light route: exec +3% and GS 132 vs 119 ns
  over run 5 on the same route, but wait per program only +0.8%); identical-config exec spread 5%. So run 6 is not a
  clean baseline: a same-build feature-off run in the same session is needed. Also: counters (a)-(c) cannot see the GS
  excess; `kzvuMicroWritten` is cheap (restore incl. it ~4 ms in total), so drop (c) for the free `kzvuVu1MemoStats`
  deltas; a missed candidate: `Engine::kick` copies every replayed packet (18.4M kicks) just before live work resumes;
  the waits are kind 4 (`reg_read`), not kind 6 (`vu1_mem=0/0`): corrected; +1.9% programs is route drift
  (replays are not counted in programs).
- Codex only: record (e)'s class at wait entry under the sync lock, and tell "a replay ran since the last live job"
  apart from "a candidate was pending".
- Revised plan (merged; not built):
  1. One build, feature off unchanged: per live send class (captured; 1st..7th send after a replay; others) the worker
     time split into exec and GS hand-off, per MB; one timer pair per captured send for capture; bytes hashed live
     and replay-side plus a shutdown `fnv` calibration; bytes copied per replay by `Engine::kick`; `kzvuVu1MemoStats`
     deltas; wait-entry counts (replay ran since last live job / candidate pending); a switch
     `K2_FIG_SHADOW_REPLAY=0` (capture and hash, no replay).
  2. Two 500 s runs back to back in one session, same route: E shadow, F feature off. Limit judged per program against
     F; 5% applied to the shipping share (replay, restore, cache effects), harness-only share reported.
  3. Only if E/F do not split it: run G with `K2_FIG_SHADOW_REPLAY=0`. Each run with the user's OK.

**Wait-split instrumentation built (user: implement the revised plan, Codex to review the counter definitions and the
wait attribution before the build; "Don't optimize anything yet"; 2026-12-06; exe 15:31:23; nothing run, nothing
committed).** Question: how much of run D's extra worker wait is caused by work that shipping interpolation would keep?
- Switch `K2_WAIT_SPLIT=1` (diagnostic, off by default; with `PS2X_PERF_LOG=1`), plus `K2_FIG_SHADOW_REPLAY=0`
  (capture and hash, no replay) for run G. Definitions and attribution model: `work/stage5/review/wsplit_definitions.md`;
  analysis `work/stage5/wsplit.py E=.. F=.. G=..`; batch `work/stage5/run_wsplit_batch.sh` (E1 F1 G1 G2 F2 E2).
- Counters (`app/vu1_microvu.cpp`, namespace `wsplit`): per live send, by [captured][position since the last replay]:
  sends, bytes, programs, kicks, time (exec, GS hand-off, rest), capture time with the pre snapshot timed apart, bytes
  hashed live, microVU programs created and JIT bytes; the overlap with a blocked game-thread wait; a busy-period buffer
  banked to "critical path" cells when a send ends inside a blocked wait (extra time anywhere in a waited busy period
  delays the wait 1:1). Per wait: entry state under the sync mutex (replay active, candidate ready), wait and overlap.
  The blocked-wait stamp is set by `WorkerSync::waitIdle` under its mutex only when the wait blocks. Replay side: bytes
  copied by `Engine::kick`, replay hash bytes, JIT activity, pre/send/exit time; at shutdown the hash speed (median and
  max, at the run's mean kick size) and the microVU memo counters.
- Attribution (labelled model-based): critical-path estimate with a b x overlap lower bound for harness (byte copy +
  live hash), shipping-like pre snapshot, shipping-like live after-effects of replays (dexec/dgif/drest against F's
  per-program, per-kick and per-byte/per-send costs, with a heuristic low end), ambiguous captured-send effects, stop
  latency (upper bound on its wait), not attributed. With G: per-program E-G (replay) and G-F (capture and hash).
  Scope: the shadow's shipping-like part at its every-8th-send rate; shipping also loads in-betweens into kzgs and runs
  a helper thread (absent here).
- Reviews: Codex rounds 9-16 (`codex_int9..16.md`): scaling, residual, floor, rest model, hash calibration, disabled
  path, labels; the wait stamp race (r14-1); snapshot scope; ends "definitions confirmed". Fable (independent, after
  Codex's findings): b x component is only a lower bound (-> critical path), one E/F pair cannot resolve 6.5 s against
  2.5-4 s noise (-> E F G G F E), GS hand-off hidden in dcore (-> dexec/dgif split), scope limits, stop latency includes
  the check hashes, code-counter wrap. Both agree on the counters; Fable's model points were all taken; Codex then
  found the stamp race in the new critical-path code, fixed.
- Offline: the analysis script runs on synthetic logs. Threaded worker test on the final class (with the wait stamp):
  PASS; mutants 1, 2, 4 FAIL (5,369 / 26 / 150 failures), mutant 3 FAILs its state check (`work/stage5/r0/test_r16.txt`).
- Next (needs the user's OK): `sh work/stage5/run_wsplit_batch.sh`, six 500 s replays E1 F1 G1 G2 F2 E2 (~55 min,
  unattended, card protected), each checked on course; result in `work/stage5/wsplit_result.txt`.

**Wait-split batch result (user: "Yes, run the batch", 2026-12-06 15:56-16:47; exe 15:31:23; logs `work/int-runE1..E2.log`,
analysis `work/stage5/wsplit_result.txt`). Answer: none of the extra wait measurable here comes from work shipping would
keep; the shadow's extra (~1.4 s per 500 s run) is its harness-only capture copy and live hash.**
- Route: the replay alternated between two paths by run order, not by configuration: runs 1, 3, 5 (E1, G1, F2) took the
  full path (154.5M programs, efevt16 loaded, 17 slow frames); runs 2, 4, 6 (F1, G2, E2) the lighter path seen in run A
  (128.7M, efevt16 never loaded, 11 slow frames). The amended check 1 passes the light runs only because (c) accepts an
  overlay that never loaded (a weakness to fix). Each configuration has one run of each path, so the sums compare like
  with like; paired by path the numbers agree.
- Everywhere: guest VBlank/s median 60.00 (min 59.8), underruns 0; shadow identity t=0 equal 1,718 + 1,770, differ 0;
  state hash equal 3,747, differ 0.
- Game-thread wait for the worker: full path E1 84.81 s, G1 84.90 s, F2 83.04 s; light path F1 83.40 s, G2 84.86 s,
  E2 84.37 s. Per run: E-F +1.77 / +0.97 s, G-F +1.86 / +1.46 s, E-G -0.09 / -0.49 s. Summed (x2): E 169.18 s, F 166.44 s,
  G 169.76 s; excess E vs F 2.78 s (+1.7%), G vs F 3.43 s, E-G -0.65 s (the replay adds nothing beyond noise).
- Per unit of work (E vs F): worker time 986 vs 979 ns per program, VU1 exec 355 vs 349 ns per program, GS hand-off 289.0
  vs 289.5 ns per packet. Sends right after a replay are not slower: d per program on the critical path -5.8 (1st), -0.5
  (2nd), 0.4 (3rd), 0.4 ns (4th-7th) against F. JIT: no programs created during replays, 0 code-cache resets.
- Attribution of E's 2.78 s (critical path, per-byte rest model): harness (capture copy + live hash) 2.96 s (lower bound
  1.87 s); shipping-like pre snapshot 0.01 s; shipping-like live after-effects of replays -0.16 s (heuristic low end 0,
  lower bound -0.27 s); stop latency 0 (41 stops; no wait ever began while a replay ran); captured-send d -0.43 s; not
  attributed 0.40 s. The per-send rest model is not usable (it gives 18 s: the critical-path subset has a different
  send-size mix), so the per-byte model is the one read.
- Nearly every send is its own busy period (29,969 periods for 29,969 sends): the worker goes idle between sends.
- So run D's +6.5 s against run 6 was mostly build/session drift, as Fable suspected; within one session the shadow costs
  ~1.4 s per run, all harness. Scope: shadow rate (every 8th send); shipping's kzgs load of the in-between and its
  helper thread are not measured.

**Team meeting on the next step (user, 2026-12-06; brief and answers `work/stage5/review/meeting_next.md`, `m_*.md`;
Codex, Groq, OpenRouter, Opus independently, Gemini skipped by the user; Fable decided). Not started.**
- Decision (Fable): first tighten the on-course check (the scene-load sequence must equal the recorded one exactly, no
  credit for a load that did not happen; label which of the two paths a run took). Then shadow at the shipping rate:
  t = 0 replay of every send, kick hash on every 8th only; per-frame log of replay start (once N+1's send exists, the
  planned one-frame-delay timeline), replay end against the middle vsync, stopped or completed, game-thread sync wait.
- Limits fixed before the run: complete before the middle vsync in >= 60% of frames of the named calm stretch; wait p50
  <= 0.05 ms, p99 <= 0.5 ms; stop latency max <= 1 ms; guest >= 59.9 VBlank/s, 0 underruns; sampled hashes and restored
  state 100% equal; the heavy stretch reported, not gated. Runs: 2 x 500 s on the battle route, on course and on the
  same path, baseline = existing F runs of that path; at most 4 launches; ask the user first.
- Agreement: no R3 yet; the loose on-course check endangers every result. Rejected: Codex's "check only" (no go/no-go
  evidence), Groq's "R2 proper now" (helper code before the cheap test that can kill the plan), OpenRouter's "check is
  orthogonal" (the two paths differ in load).
- Uncertainties: t = 0 cost assumed equal to the patched replay; pairing/patching unmeasured; the 17% extra worker time
  inferred; the route may stay non-deterministic (then compare per path); a pass does not pass R2.
- Implementer (delegation policy): Sonnet; Opus only if `WorkerSync` must change. Rerun the threaded test with its
  mutants. Codex review only if the synchronisation class changes (the rest is diagnostic, off by default).

**Team-meeting decision implemented (2026-12-06, Sonnet; exe 17:10 built, nothing run, nothing committed).**
- On-course check v2: `work/stage5/oncourse.py` (overlay/scene-load sequence must equal run 6's exactly, LBNs equal; label
  FULL = 7 + efevt16 (vsync within +-600 of 26,270) + efihasha, LIGHT = the 7 only; anything else FAIL, no credit for a
  load that did not happen). Verified on the six logs: E1, G1, F2 = FULL (efevt16 at 26,273 / 26,271 / 26,275); F1, G2,
  E2 = LIGHT; a log with efihasha removed = FAIL.
- Shipping-rate shadow, `app/vu1_microvu.cpp` only (`fig_worker_sync.h` and runtime headers untouched; WorkerSync did not
  need to change): `K2_FIG_SHADOW_EVERY=1` (existing) and new `K2_FIG_SHADOW_HASH_EVERY=N` (default 1 = unchanged; the live
  and replay kick hash and the t=0 compare only on every Nth captured send; the final line prints "not sampled"; the
  state-hash check after restore still runs on every replay). New diagnostic `K2_FIG_SHADOW_FRAMELOG=<file>` (off by
  default): per captured send push / live start / live end / replay start / replay end / bytes / status (not replayed,
  completed, stopped, refused) / hashed; a stamp per vsync (same numbering as the `[flip] v=` records); game-thread
  sync-wait p50 / p99 / max per 1000-vsync block and overall (calls that did not block count as 0). The frame model is
  applied offline by `work/stage5/framefit.py <framelog> <run.log> [v0 v1]`: group G_k = sends pushed between flip k and
  k+1; replays of G_k may start when G_{k+1}'s first send exists; deadline = flip vsync + gap/2 of the first flip at/after
  that time; reports the share of frames with every send completed and with start+sum(replay durations) before it (a
  model, labelled; the real worker replays earlier, when idle). Switch off: no new code path runs (flags default off).
- Worker test rebuilt (`work/stage5/r0/build_worker_sync.bat`): base PASS (0 failures). Mutants: 1 FAIL (4,976 failures), 2 FAIL (29), 4 FAIL (150), 3 FAIL (state check, then watchdog deadlock, exit 2); outputs `work/stage5/r0/out_m1..m4.txt`.
- Runs: `sh work/stage5/run_int.sh H1` (shadow every send, hash every 8th, frame log, K2_WAIT_SPLIT on like F; no injected
  stops, `K2_FIG_SHADOW_STOP` unset: stops come from the next send as in shipping). Proposal: 2 x 500 s (H1, H2), ~18 min
  total incl. start-up, unattended, card protected; check each with oncourse.py, both runs on the same path, compare
  with the F run of that path (F1 light, F2 full). Up to 2 more launches if a run is off course. Pass limits as fixed
  above. Needs the user's OK; no game launch yet.

**Shipping-rate shadow result (H1, H2; user: "Yes, run H1+H2", 2026-12-06 17:41-18:0x; exe 17:10:12; logs
`work/int-runH1.log`, `H2`, frame logs `work/stage5/int-runH1|H2/framelog.txt`, analysis `work/stage5/framefit.py`).**
- On course (oncourse.py v2): H1 PASS **light**, H2 PASS **full** (efevt16 at 26,272). The two runs took different paths again
  (route alternation), so "both on the same path" is not met; each is compared with the F run of its own path (F1 light,
  F2 full). A third launch of the same path would be needed for a pair (3 of at most 4 launches left: 2 used).
- Everywhere: guest VBlank/s median 60.0 (min 59.8), audio underruns 0; 14,988 / 14,980 sends, every one captured and replayed;
  state hash after restore equal 14,988 / 14,980, differ 0; t=0 kick hash (every 8th send) equal 1,874 / 1,832, differ 0.
- Replays: H1 14,988 completed, 0 stopped; H2 14,694 completed, 286 stopped by the next send; stop latency max 40 us (limit
  1 ms: pass), 0 over 1 ms. Replay duration mean ~5.0 ms (H1) / 5.8 ms (H2), max 10.9 / 15.0 ms.
- Frame fit (model, whole run, not the named calm stretch; framefit.py): every send of the frame replayed to completion and
  start (when the next frame's first send exists) + sum of replay durations before the middle vsync: H1 14,975 of 14,975
  (100%), H2 14,683 of 14,968 (98.1%); limit >= 60%: pass. Caveats: the model runs replays alone (no helper-thread contention
  with the next frame's live sends, not measured), the sum assumes the helper starts at T; the calm stretch was not
  isolated and the heavy stretch not reported separately.
- Game-thread wait: **p50 0 ns (pass), p99 10.2 ms / 11.4 ms, max 17.3 / 18.1 ms (limit 0.5 ms: fail as written)**. This is the
  game thread waiting for the live worker (VIF1 register reads, 11.6k blocked of 35k sync calls), the same in F: F1 had 11,634
  blocked waits, 83.4 s; H1 11,633, 75.3 s; waits that began while a replay ran: 0 (entry_replay 1: n 0) in both. So the p99
  limit measured the live baseline, not the replay; no baseline p99 exists (F has no frame log). Total wait H1 75.3 s vs F1 83.4 s
  and H2 81.5 s vs F2 83.0 s (H lower; programs also 1.5% fewer in H1: 126.9M vs 128.8M, a drift between sessions as before).
- Verdict: replay at the shipping rate neither added game-thread wait nor stops over 1 ms, and fits the model's timeline; the
  absolute p99 limit as fixed cannot be passed by any run (the baseline waits 6-7 ms per blocked call) and should be restated
  as "p99 not above the F run's". Not passed: R2 (helper thread, kzgs load, contention).

**Team meeting after the shipping-rate runs (user, 2026-12-06; brief `work/stage5/review/meeting_h.md`, answers `m_h_codex.md`,
`m_h_or.md`; Codex and OpenRouter, no Fable round needed: they agree). Decision: step B, nothing started.**
- Both: record the p99 <= 0.5 ms limit as FAILED as written (the live baseline alone is ~10 ms at p99; that explains it, it does
  not turn it into a pass). Any relative limit ("p99 not above the feature-off run's", Codex/OpenRouter: or + a margin) is set
  and written down BEFORE the new pair and applied unchanged to both arms; no post-hoc rewording.
- Step B: (1) small change: let the wait histogram run with the feature off (today the frame log needs the shadow);
  (2) one same-path pair, feature off vs shadow-every-send, 2 launches (2 of 4 used so far); (3) then fix the relative limit
  text first, evaluate, and only then R2 proper. Not yet: R2 proper, R3, a launch without the user's OK.
- Validation status (separate): implemented = hash sampling, frame log; validated = replay at the shipping rate adds no game-thread
  wait and no stop over 1 ms, completes in the model's timeline (two runs, different paths, whole run); NOT validated = wait
  limit, same-path pair, calm and heavy stretches separately, helper-thread contention; accepted = no.
- Reviews: sync class unchanged, so no Codex code review is called for.

**Step B part 1 built (2026-12-06, Sonnet; exe 18:07; nothing run, nothing committed).** `K2_FIG_SHADOW_FRAMELOG=<file>` now also
works with the feature off: it writes only the vsync stamps and the game-thread wait histogram (p50/p99/max per 1000 vsyncs and
overall, calls that did not block count as 0), no send records (`app/vu1_microvu.cpp` only; nothing runs without the variable).
`work/stage5/run_int.sh J1|J2` = feature off + K2_WAIT_SPLIT + that log (the baseline); `H1|H2` as before. The pair must be run
on this exe (the H runs were on 17:10): J and H on the same path, 2 launches of 500 s each... plan: one J, one H (the
path decides: if they land on different paths, a third launch of the missing one). Relative-limit text to fix BEFORE the runs
(proposal, needs the user's OK): "H game-thread wait p99 <= J's p99 + 1 ms and p50 equal to J's within 0.05 ms, same path".

**Limit fixed before the J/H runs (user: "Yes, fix it and run", 2026-12-06):** same path, same exe (18:07): H game-thread wait
p99 <= J's p99 + 1 ms and H's p50 within 0.05 ms of J's; the other limits (completion >= 60%, stop latency <= 1 ms, guest >= 59.9
median, 0 underruns, hashes and restored state 100%) as before. The earlier absolute p99 <= 0.5 ms stays recorded as failed.

**J1 / H3 result (same path, same exe 18:07; user-approved limit above; logs `work/int-runJ1.log`, `H3`, frame logs
`work/stage5/int-runJ1|H3/framelog.txt`). Limit PASSED: stage-5 shadow at the shipping rate adds no measurable game-thread wait.**
- On course: both PASS **full** (efevt16 at 26,270 / 26,263): the first same-path pair. Launches used: 4 of 4 (H1, H2, J1, H3).
- Game-thread wait, all sync calls: J (feature off) p50 0, p99 11.07 ms, max 19.7 ms, 11,446 blocked of 35,229; H (shadow on every
  send, hash every 8th) p50 0, p99 11.67 ms, max 17.5 ms, 11,298 blocked of 35,224. p99 difference +0.60 ms (limit: <= +1 ms),
  p50 equal (limit 0.05 ms). Total wait 80.98 s (J) vs 82.24 s (H), +1.5%; programs 154.6M vs 152.0M (the game's own variance
  between runs). No wait began while a replay ran (entry_replay 1: n 0).
- H3: 14,979 sends captured and replayed, 14,673 completed, 306 stopped by the next send (stop latency max 219 us, 0 over 1 ms);
  frame fit (model, whole run) 98.0% of 14,967 frames; guest VBlank/s median 60.0 (min 59.8), 0 underruns; t=0 kicks equal 1,816,
  differ 0 (sampled); state hash after restore differ 0.
- Not validated (unchanged): helper-thread contention, the named calm / heavy stretch separately, R2 proper (patched replay),
  GS injection. Acceptance of the shadow stage: the user's call.

**R2 proper: implementation plan (user: "Yes, plan R2", 2026-12-06; planning only, nothing built, nothing run).**
Basis: the design above (steps 2-5, R2 tests) and the shadow results. What stage 5 already provides: the worker state machine
(`fig_worker_sync.h`, tested with mutants), capture of the VU1 state before a send, replay on the worker when idle with stop and
restore, t=0 identity, wait/frame logs. What is missing is only: frame grouping, the helper thread (scan, pair, patch),
the one-frame-delayed candidate, and the t=0.5 checks. Fact that simplifies it (measured, H3): ~14,980 sends per ~14,970
flips, i.e. about ONE VIF1 send per frame in this battle route, so "frame N's send" is a single send and a candidate is a
single (snapshot, patched bytes) pair; frames with 0 or several sends are held (counted) until multi-send frames are
understood.

| step | content | files | owner | proof (fixed now, before building) |
|---|---|---|---|---|
| R2-1 frame grouping | assign each captured send a frame index from the flip detection the flip counter already does at vsync (display register change), by push time; hold (and count) frames with 0 or >1 sends, or an ambiguous flip gap | `app/vu1_microvu.cpp`, `app/flip_counter.*` (read-only accessor) | Sonnet | on H3's frame log: groups equal `framefit.py`'s; counters: held frames by reason; no behaviour change with the switch off (build + J-style run is not needed: unit check offline) |
| R2-2 candidate delay | keep the pre-send snapshot and bytes of frame N until frame N+1's send exists (two snapshot slots; the live capture of N+1 rotates them); candidate = (N's snapshot, N's bytes, record) published once N+1's send has started | `vu1_microvu.cpp` | Sonnet; **Opus** for any `WorkerSync` change | with patch = identity (t=0) the replay still equals live at the delayed time: t=0 equal 100% of sampled sends, restored state 100%; if `WorkerSync` must change: threaded test + mutants rerun, **Codex review of the final source** |
| R2-3 helper thread | on N+1's send start the worker takes a 16 KB code-memory copy and queues (bytes, code copy) to a helper; the helper runs `scanSend`, `pairParts(N+1,N)`, `patchSend(t=0.5)` into a copy of N's bytes and publishes the candidate under the sync mutex | `vu1_microvu.cpp`, uses `fig_interp.*` (stage 4 code, offline-tested) | Sonnet; **Opus** for the publish/stop interlock | threaded test extended with a helper (random delays, stops at each transition, shutdown during scan); Codex review whole files; no wait on the worker or game thread by the helper (lock held only to publish) |
| R2-4 patched replay checks | replay of the patched bytes (t=0.5); output cannot equal live, so check: per-kick packet count and sizes equal N's record (else hold and count); restored state hash equal 100%; 20 sampled frames dumped (record, snapshot, patched bytes, output) and reproduced byte for byte offline by `fig_replay`; displacement of patched vertices within the stage-4 cap | `vu1_microvu.cpp`, `fig_replay.*`, offline script | Sonnet; Fable on the check design if a result is surprising | offline reproduction 20 of 20; holds by reason reported |
| R2-5 measurement run | one same-path pair against J-type baseline (feature off + wait histogram) | `run_int.sh` (new run types), `framefit.py` | Sonnet; **user approval before launches** | limits below |

Limits fixed now (reasoning: same limits the shadow stage passed, plus the new cost items; relative to the same-path baseline
because the live wait alone is ~11 ms at p99):
- game-thread wait p50 within 0.05 ms and p99 <= baseline + 1 ms (the margin is the shadow stage's measured +0.6 ms plus
  headroom for the helper's cache/memory load); stop latency max <= 1 ms; guest >= 59.9 VBlank/s median, 0 underruns;
  restored state 100% equal, sampled t=0 identity 100% equal;
- in-between candidate complete (patched replay done) before the middle vsync of the planned one-frame-delay timeline in >= 60%
  of eligible frames, measured on the real timeline (the helper's scan+pair+patch time is now included, which the shadow
  model did not have); frames held by reason reported; heavy stretch reported, not gated;
- helper thread: scan+pair+patch time p50/p99 reported (stage 4 measured 3.8 ms average, 13.1 ms max on the worker).

Process: Sonnet implements; Opus only for `WorkerSync`/concurrency changes; Codex reviews the final source of any change
touching the worker, helper, sync or replay (mandatory by the SOP: concurrency), repeated until no findings; a numerical
assertion that fails on a planted fault accompanies each step (as `test_worker` mutants). Fable is consulted at R2-4 only if the
checks give an ambiguous or surprising result (SOP threshold). Launches: none until the user approves a count for R2-5;
earlier steps need no game run (offline and unit checks). Order and gating: R2-1 -> R2-2 -> R2-3 -> R2-4 -> R2-5; each step
is recorded here when done. Not in R2: GS injection, the producer lock, the display notifier (R3), the setting.
Risks to watch: the delayed candidate holds snapshot memory one frame longer (two slots, a few MB, measured at R2-2); the helper's
memory load may slow the worker (the R2-5 wait/fps limits catch it); the scan cost spikes (13 ms) exceed the frame budget in
heavy scenes (reported, held).

## R2-1/R2-2 done, R2-3 proposal (2026-12-06)
R2-1/R2-2 implemented (`app/fig_frame_group.h`, `app/vu1_microvu.cpp`, `K2_FIG_SHADOW_DELAY=1`); exe 18:39; unit test PASS, mutants 1-3 FAIL; Codex "No issues" after fixing 3 findings. Correction: the in-game proof (delayed t=0 identity 100%) needs a game launch, which needs the user's approval (the earlier "no game run" statement was wrong for it). R2-3 is design only: `docs/r2-3-precompute-proposal.md` (candidates C1-C6, est. remaining window ~1-2 ms of ~4-5 ms, unproven until step 0 microbenchmark); 16 Codex rounds, three protocol points open (listed at its end). Nothing committed.
Step 0 (offline microbenchmark, `work/stage5/step0/`, 60 frames, user-approved 2026-12-06): copy 1.19 + scan 2.15 + world 0.05 + pair 2.39 (grid build 0.49, probe ~1.9) + patch 1.69 ms = ~7.5 ms today; C1+C3+C5 move ~3.9 ms out, leaving ~3.6 ms in the window (the 1-2 ms estimate was optimistic); C4 unmeasured, <= ~0.8 ms.

## R2-3 helper implemented (2026-12-06, user: "Yes, implement"; not committed, not run in game)
Mechanism simplified from the proposal (recorded in `docs/r2-3-precompute-proposal.md` "Implementation decision"): the helper scans each send from the worker's real 16 KB code snapshot (no prediction protocol) and patches a pre-made private copy (no undo log). New `app/fig_helper.h/.cpp`; worker integration in `app/vu1_microvu.cpp` (`K2_FIG_HELPER=1`, needs `K2_FIG_SHADOW_DELAY=1`; capture buffers are now shared and recycled; claim at replay start, never waits; the claimed bytes are NOT replayed yet, that is R2-4). `WorkerSync` and runtime headers untouched. Exe 19:37 built (low priority). Offline test `work/stage5/r2/test_helper.cpp` (24 real frames): helper output equals the monolithic stage-4 result, original untouched, no pair across a seq gap, fast-producer accounting: PASS; planted faults (pair across gap, patching the shared original) FAIL as required. Codex round 1: pool-lifetime finding fixed (pool leaked by design), unused field removed; round 2: one finding rejected by design (patched bytes not replayed yet). Round 3 could not run: Codex hit its usage limit until 2026-12-23; an OpenRouter second opinion returned nothing usable (output truncated). So the review is NOT complete. Deferred: C3 (0.49 ms), C4, C6. Not done: no in-game run (needs the user's launch approval), no measurement of the live window.

### R2-3 in-game check: plan and limits fixed BEFORE the run (2026-12-06; awaiting the user's launch approval)
Proof of concept, 2 runs of the same 500 s replay route (`work/runan-play4.rec`, card swapped and restored by `run_int.sh`), run order K1 then L1:
- K1 = delayed candidate, helper off (control; also gives the R2-2 delayed t=0 identity proof). L1 = same + `K2_FIG_HELPER=1`.
- ABBA (4 runs) only if L1 passes the functional limits and the wait comparison is inconclusive. About 17 min total, plus restores.
Limits (functional, fixed now): on-course check passes (oncourse.py, same path label for both); L1 and K1 guest 60.0 +-0.5 VBlank/s and 0 audio underruns;
state hash differ 0; sampled t=0 kick identity differ 0 in both; L1 helper: scan truncated 0, claimed >= 80% of worker replays, stale <= 2% of
replays, patch copy missed 0, job-to-result max reported; game-thread wait: L1 p99 <= 1.5 x K1 p99 + 1 ms, else FAIL; between K1 and that bound is "inconclusive, ABBA".
Not a limit: claimed margin (reported), 60 fps timing of the helper itself (R2-5). Hands off the controller and keyboard during each run (automated replay); the
user gets the PC back after the second run. Game window placed upper right by the script.

### R2-3 K1 run result and the bug it found (2026-12-06)
K1 (delayed candidate, helper off) ran 500 s with exe 19:37: guest/state OK (state hash differ 0, t=0 kicks differ 0 of 1,528 sampled, wait p99 11.7 ms) but only 7,484 of ~14,983 sends became candidates: "refused 7483" (the `!g_have` branch). Cause (R2-2 code, first live run): `replay()` cleared `g_have`, which in delay mode describes the NEWER captured send, so every second Publish found it false. Fix: clear it only when not in delay mode. Also: a result older than the candidate is now counted "late", not "stale". L1 was stopped after ~1 min by closing the game (card restored); its 935-send start showed the helper working mechanically (0 gaps, 0 truncated scans, 0 missed copies). The K1 numbers above are therefore NOT the R2-2 identity proof (half the candidates); K1/L1 must be rerun with the fixed exe (19:5x, see list_files time). Nothing committed.

### R2-3 K2/L2 result (2026-12-06 20:14; exe 19:55; both on-course PASS (full), same path)
K2 (delayed, helper off) vs L2 (helper on): guest 60.0 +-0.1 VBlank/s both, 0 audio underruns, state hash differ 0 both, t=0 kick identity differ 0 (1,832 / 1,834 sampled) with 14,969 / 14,967 candidates of ~14,984 sends: **R2-2 delayed identity proof PASSED** (K2). Game-thread wait p99: K2 11.755 ms, L2 11.823 ms (bound 1.5 x K2 + 1 = 18.6 ms; the same-config pair K1 11.683 vs K2 11.755 differs by the same 0.07 ms, so by the letter "inconclusive" resolves as noise; no ABBA needed, judgement stated plainly). Helper (L2): 14,982 pairs, scan truncated 0, gaps 0, patch copy missed 0, stale 0, cuts 4,293 (29%: camera cut or none, nothing patched); **claimed 11,972 of 14,967 = 79.99%, limit was >= 80%: FAILED by 0.01 point**, late 2,995 (20%). Per pair ms mean/max: scan 1.38/5.4, pair 1.49/8.1, patch 0.97/3.9, job-to-result 3.86/17.2; claimed margin mean 7.5 ms. The claim at replay start is stricter than R2's deadline (flip vsync + gap/2); the limit stays recorded as failed and is restated for the next run as "report only" with the deadline view in R2-5.
### R2-4 patched-replay check: plan and limits fixed BEFORE run M1 (2026-12-06 evening, overnight approval)
Implemented (exe 20:16, `K2_FIG_HELPER_REPLAY=1`): on hashed sends with a claimed patched (non-cut) result, a second replay of the patched bytes from the same captured state; checks completion, equal count and sizes of kicks and DIRECT blocks vs the original replay, and the usual state-hash restore. Offline step, stated plainly: no offline replay of patched bytes was built; the chain stands in (helper output == monolithic stage-4 patchSend, bitwise, test PASS; stage 4 T5 replayed that patchSend output offline). One run M1, same route. Limits: on-course PASS full; guest 60.0 +-0.5, 0 underruns; state hash differ 0; t=0 identity differ 0; patched replays >= 500; patched done >= 95% of runs; kick/direct COUNT differs 0; SIZE differs 0; loads refused 0; wait p99 <= 18.6 ms. Claimed share reported only.

### R2-4 run M1 result (exe 20:16; on-course PASS (light path, not full as K2/L2); recorded 2026-12-06)
Common limits all met: guest 60.0 +-0.1, 0 underruns, state hash differ 0 (14,977), t=0 identity differ 0 (1,871 sampled), loads refused 0, wait p99 11.25 ms, 14,977 candidates, helper claimed 11,914 / 14,977 (79.5%, late 3,063, stale 0, cuts 5,754). Patched replays 935 (done 665, stopped 270, skipped cut/no write 554). **Predeclared limits FAILED: done >= 95% (71%) and kick/direct COUNT differs 0 (75) / SIZE differs 0 (36).** Reading: the second replay doubles replay time on those sends, so a new send stops it (270 stops acknowledged = the stops of this run; every stop restored cleanly); and equal kick count and sizes is not a valid invariant for t = 0.5, because blended matrices legitimately change clipping and culling. By the measurement-quality rule the instrument cannot tell a plumbing fault from a legitimate change, so it is fixed before another batch: a control arm. The helper (control mode) also patches a second copy at t = 0, which must reproduce the original's kicks in count and size.
### R2-4 run M2: limits fixed BEFORE the run (exe 20:27, control arm; test PASS incl. t=0 copy == monolithic t=0 patch)
Limits: on-course PASS (path labelled); guest 60.0 +-0.5, 0 underruns; state hash differ 0; t=0 identity differ 0; loads refused 0; wait p99 <= 18.6 ms; control t=0 arm: >= 300 runs, COUNT differs and SIZE differs each <= 1% of its completed runs (float rounding can flip a cull at a threshold; any larger rate is a plumbing fault); t=0.5 arm: >= 300 runs, no limit on its completion share (a stop by the next live send is by design; hash restore covers it); drift reported only.

### R2-4 run M2 result (exe 20:27; on-course PASS (full)); verdict FAIL on the control limit, cause found: the control was wrong
Common limits met: guest 60.0, 0 underruns, state hash differ 0 (14,967 replays incl. 2,280 patched), t=0 identity differ 0 (1,835), loads refused 0, wait p99 12.04 ms (bound 18.6). Control arm (patch at "t=0"): 1,140 runs, done 480, **COUNT differs 38 and SIZE differs 38 (7.9% each of done) vs the limit <= 1%: FAILED**. Cause (offline, `work/stage5/r2/diff_t0.cpp`): `blendMatrix(a = partner, b = N, t)` gives the PARTNER's pose at t = 0 and N's own pose at t = 1, so my "t=0 control" replayed the next frame's pose (50k float words differ, up to 35 units), which legitimately changes clipping; the control must be t = 1 (offline: 48 words differ, max relative 1e-7, camera rounding only). Stops: control 660 of 1,140 and t=0.5 935 of 1,140 were stopped by the next live send (by design; every restore was clean). The helper's t = 0.5 patched replays complete cleanly (205 done, 935 stopped, none refused, hash differ 0); drift 16 count / 18 size of 205 done (reported).
### R2-4 run M3: limits fixed BEFORE the run (exe 20:3x, control at t = 1)
Same limits as M2 (the control arm now at t = 1; COUNT and SIZE differs each <= 1% of its completed runs; >= 300 runs per arm; everything else as M2).

### R2-4 run M3 result (exe 20:38, on-course PASS (full)): ALL predeclared limits PASSED
Guest 60.0 +-0.1, 0 underruns, state hash differ 0 (14,968 replays), t=0 identity differ 0 (1,836 sampled), loads refused 0, wait p99 11.81 ms (bound 18.6). Control arm (patch at t = 1, N's own pose): 1,141 runs, done 498, **COUNT differs 0, SIZE differs 0** (limit <= 1%): the patch plumbing reproduces the original's kicks and DIRECT blocks. t = 0.5 arm: 1,141 runs, 205 done, 936 stopped by the next live send (by design, every restore clean), drift 16 count / 18 size of 205 done (legitimate clipping/culling change, reported only), skipped cut/no write 322. Helper: claimed 11,987 (80.1%), late 2,981 (19.9%), stale 0, scan truncated 0, patch copy missed 0; per pair ms (mean/max, control mode adds a second patch): scan 1.34/6.3, pair 1.49/7.2, patch 1.86/7.3, job-to-result 4.71/19.5. R2-4 conclusion: the helper's patched bytes replay to completion or a clean stop with state restored; they are structurally equal to the original at t = 1. What this does NOT show: that the t = 0.5 picture looks right (R3: the images) or that a patched replay finishes before the deadline (the worker runs it when idle, and 82% of them were stopped by the next live send at 2 extra replays; R2-5 must size the idle window). 3 of the 4 overnight runs used.

### Interim Opus review of R2-3/R2-4 (subagent standing in for Codex, out of quota until 2026-12-23; NOT a Codex review) and the pair-lookup experiment
Review: no race, use-after-free, lost wakeup or ABA found in mailboxes/pools; shutdown order sound. Findings and what I did: (1) delay mode without the helper changed with the g_have fix, documented above, older delay baselines (R2-2 half-candidates) are not comparable; stale comment corrected. (2) arms kept running after a stop request: FIXED (break on stop or stopped arm). (3) arm 0 is not bit-exact (rounding can flip a cull): known, M3 control showed 0 of 498 differing; labels "t=0" corrected to t=1. (4) worker allocated a 16 KB Job per send: FIXED (Job pool with a return stack, no value-init; the shared_ptr control block of a capture buffer is still a small allocation). (5) dead code (capture pool, comment) removed. (6) per-arm scratch vectors: left.
Pair lookup experiment (`pairPartsFlat`, flat open-addressing grid, identical candidate order and 64-bit keys): identical result vector and all PairStats fields on 798 pair directions of 400 frames (control with another reach differed in all 798, so the test discriminates); 2,281 -> 1,788 us per pair (1.28x, -0.5 ms), now used by the helper. An exact centroid-distance prune on top made it slower (1.08x) and was removed. The "previous partner first" idea is not exact (d2 needs the whole neighbourhood) and was not built.
### R2-4 run M4: validation of the review fixes; limits fixed BEFORE the run (exe, see timestamp; same limits as M3)
Changes since M3: Job pool, stop break in the arms, pairPartsFlat in the helper. Limits: exactly those of M3 (on-course PASS; guest 60.0 +-0.5; 0 underruns; state hash differ 0; t=0 identity differ 0; loads refused 0; wait p99 <= 18.6 ms; control COUNT/SIZE differs <= 1% of completed; >= 300 runs per arm; scan truncated 0; stale <= 2%). Reported: helper pair ms (M3 mean 1.49 ms), claimed share. Last of the 4 overnight runs.

### R2-4 run M4 result (review fixes; on-course PASS (full)): ALL predeclared limits PASSED (4 of 4 overnight runs used)
Guest 60.0 +-0.1, 0 underruns, state hash differ 0 (14,967), t=0 identity differ 0 (1,835), loads refused 0, wait p99 11.91 ms, scan truncated 0, stale 0. Control (t = 1): 1,140 runs, done 455, COUNT differs 0, SIZE differs 0. t = 0.5 arm: 452 runs (done 205, stopped 247; the stop break halves the extra replay time, 9.25 s -> 4.24 s total), drift 16 count / 18 size of 205. Helper per pair ms mean/max: scan 1.40/5.5, pair 1.13/5.1 (was 1.49, flat grid), patch 1.91/7.4 (control mode adds a second patch), job-to-result 4.44/17.0. Claimed 11,984 of 14,967 (80.07%), late 2,983.

### C4 and C6 measured offline (2026-12-06): neither implemented (below the ~0.5 ms bar)
`work/stage5/step0/step0_bench.cpp` (60 frames): patchSend 1.65 ms; blendMatrix on the 1,160 unique B matrices per frame 0.87 ms (the patch already shares results per matrix). Precomputing polar factors would only move the B side (the partner side needs N+1), so the saving is at most ~0.4 ms: not built. C6 (container reuse): scan runs beside the live send now, est. <= 0.3 ms: not built. Flat pair grid (built, 0.5 ms) was the only item over the bar.

### R2-5 plan (user "All approved" 2026-12-06; limits fixed BEFORE the run)
Run L3 (helper on, no patched replay, frame log with H records, exe 21:11) on the usual route, then `python -I work/stage5/helperfit.py int-runL3/framelog.txt int-runL3.log`. It judges the helper result against the true deadline (middle vsync) over single-send frames, not at replay start. Decision bar for R3 feasibility of idle-window patched replays (model-based, labelled): B (patched replay could finish before the middle vsync, worker idle from max(T, ready)) over non-cut frames >= 90% viable; 70-90% needs mitigation; < 70% architecture change (second instance / deadline-driven replay). Common limits: on-course PASS, guest 60.0 +-0.5, 0 underruns, state hash differ 0, t=0 identity differ 0, wait p99 <= 18.6 ms. One run, ~9 min, hands off.

### R2-5 result (L3 discarded: the helper log was off, order bug fixed; L4 exe 21:20, on-course PASS (full))
Common limits met: guest 60.0 +-0.1, 0 underruns, state hash differ 0 (14,969), t=0 identity differ 0 (1,835), wait p99 11.66 ms. `helperfit.py` over the 14,695 single-send frames with a result: ready before the middle vsync **100%** (all and the 10,417 non-cut); patched replay could finish before it (worker assumed idle from max(T, ready)) **100% of non-cut = above the 90% bar: idle-window patched replays are viable by this model**. Timing: slack to the middle vsync p5 23.5 / p50 25.8 / p95 32.9 ms; helper ready after T (frame N+1's first push) p50 6.05, p95 7.68, p99 8.24, max 12.0 ms. Caveats: model-based (as framefit.py: replays assumed uninterrupted and the worker idle); in the real runs the worker's idle window is shared with the original replay, which is stopped by live sends (M-runs: 82% of the two EXTRA replays), so R3 must schedule the patched replay as the frame's only replay and handle stops by deferring, not by double replay. The earlier claimed share (80%) measured the stricter replay-start claim only.

### Fable challenge of the R3 architecture (2026-12-06): answers in docs/r3-architecture-note.md
Eight objections, all accepted. The R2-5 model (100% fit) is contradicted in part by the measured stop rate of extra replays; next experiment: patched replay as the only replay, null sink, per-frame completion log, busy-wait sweep (2/4/8 ms) and one CPU-limited run (needs a launch approval). R2-4 proves "no state corruption, structure equal at t=1" only; vertex betweenness test offline before a renderer. The 29% no-blend share is long runs of scenes without a V-first camera, not isolated cuts (L4 H records). kzvu shim has static globals: a second in-process VU1 instance is not available cheaply. Latency of about one game frame is an acceptance criterion for the user.

## Identity labels: logging experiment (2026-12-05; run once, result below: did not pass as a whole)
**Question:** can the labels the port drops (CALL target, REF source address) be followed through a VU1 program run to
the packet it kicks, so that method A could pair triangles by source instead of by look-alike rules?

### From reading the code (read-only; nothing traced)
- `ps2_memory.cpp` (VIF1 source chain, ~l. 1680-1920): tags and payloads are appended to one byte buffer; only the
  bytes travel on. Normal-mode sends and FIFO writes reach `processVIF1Data` separately.
- With the VU1 thread the buffer is moved, not copied (`streamHook`), so a side list keyed by its data pointer could
  follow it without a header change (inferred).
- `ps2_vif1_interpreter.cpp`: UNPACK writes VU1 data memory, partly relative to TOPS (double-buffered); MSCAL/MSCNT call
  back into `app/vu1_microvu.cpp` and carry no identity. DIRECT/DIRECTHL go straight to the GS (PATH2), with no program.
- `onXgkick` gets `startQw` and ignores it. `kzvu.h` states the callback runs synchronously inside the program run, once
  per complete GIF packet.
- VU1 data memory **and registers** persist between runs. Nothing records what a program reads, so logging alone cannot
  show which inputs made a packet; it can only show candidates. Hence the separate content check below.

### What existing data already shows (2026-12-05, offline; no run, no build)
Data: `battle/w*/trim.trace` (output) and `work/battle-gs-ram.bin`, the exit-time RAM of **the same run** (about 75 s
after w4; the last screenshot still shows the battle). Scripts in `work/drawlist/`: `vif.py`, `match.py` (logs
`match_w*.log`), `keys.py`.
- **Input format (seen in the draw lists):** per MSCNT batch under TOPS a header quadword, texture coordinates (V2-32),
  V4-8, positions (V3-32). Many batches have 4 vertices.
- **Content check works.** Output S/Q, T/Q against the V2-32 blocks in RAM (tolerance 0.001), 6 game frames per window,
  textured non-sprite vertices (fans and untextured draws excluded):

  | | w1 | w2 | w3 | w4 |
  |---|---|---|---|---|
  | one source address | 51% | 48% | 66% | 63% |
  | several addresses, one model | 14% | 21% | 21% | 21% |
  | several addresses, several or no model | 12% | 15% | 12% | 14% |
  | no block found | 23% | 16% | 1% | 1% |

  - Control: with the coordinates shifted so no true source exists, 0.0% match in every window.
  - w1/w2 misses are mostly long strips in a few textures (top 5 textures hold 93-100%). What they are is not examined.
    Blocks built in the packet buffers are stale in an exit dump, so misses may be overstated (inferred).
  - A match shows that a block with those coordinates is in RAM, not that VU1 read that block.
- **Vertex source alone cannot identify a figure:** of the vertex runs with one source, 87-97% share it with runs
  elsewhere on screen in the same frame (the same mesh drawn many times).
- **Adding matrix labels helps a lot (input side only, one list per buffer):** of about 5,800 batches, vertex source
  alone is unique within the frame for 53%; with the source addresses of the 4-quadword uploads in force, **89%**.
  Not shown: that those uploads are the matrices VU1 uses, or that the labels repeat from frame to frame.
- Not usable for this: the earlier logger run (`drawlist/run1.log`, tutorial screen, static, no output packets).

**Still needs a logging run:** following a batch through VU1 to its packets, and labels across consecutive moving frames.
No existing file holds the input list and the output of the same frame.

### Result of the logging run (2026-12-05 14:33; user-approved build and one 70 s run)
Files in `work/drawlist/`: `idlog_patch.py` (apply/restore; patch in `idlog.patch`), `idrun.sh`, `id1.log` (195 MB),
`id1.log.ram`, `idshots/`, `idan.py` -> `idan_id1.txt`, `idfit.py`, `idmat.py`, `idlook.py`, `iddraw.py`,
`id_frame{0,8,19}.png`. Source restored (3 files), normal `kessen2.exe` put back byte for byte, logger exe kept as
`out/kessen2/Release/kessen2-idlog.exe`, user's card restored. The next build recompiles the restored files.

**Run valid.** Overlay load order as in earlier council replays; kicks logged = `kzvuXgkickCount` (114,020); no kick
outside a run; no UNPACK without a source label. VBlanks 3310-3372 gave 22 sends, 20 of them full game frames: the war
council with its figures (flat renders from the packets). The screenshot nearest the window is black (a fade,
inferred).

| Pass mark (fixed before the run) | Result | |
|---|---|---|
| Traced, at least 95% of textured PATH1 vertices | **98.67%** (1.33% ambiguous, none untraced) | pass |
| Matrix confirmed, at least 80% of traced | **56.0%** | **fail** |
| Partner with the same labels incl. matrix (±0x4d0), at least 90% | **40.6%** of matrix-confirmed | **fail** |
| 20 sampled pairs checked on pictures | not done | - |

**The experiment as a whole did not pass.** What it did establish, in this scene:
- **A batch can be followed through VU1 to its packet.** 114,100 runs: 114,020 with one kick, 80 with none, none with
  more. The packet's texture coordinates match a texture-coordinate upload still live at the kick; the latest such
  upload was always one of the matching ones (0.00% wrong).
- **Transform found for part of it:** screen position = position x uploaded slot matrix x the matrix at VU address 0,
  then /w, x 2048 + 2048 (no free values, within 1.5 px). Positions are the first n entries of the V3-32 block
  (`idfit.py`). The unconfirmed 44% have other batch layouts (extra V4-32 per vertex, several V3-32 blocks);
  blended or skinned vertices are inferred, not examined.
- **The ±0x4d0 allowance was too narrow:** the same vertex block's matrix source moved by ±0x4d0, ±0x50, ±0x390 and
  ±0x610 between frames (four frame pairs looked at).
- **Vertex source + CALL stack alone paired 100% with no ties** (after the fact, not part of the verdict). On-screen
  first vertices moved 0.06 px median, 0.36% over 32 px. This holds because every vertex block was drawn once per frame
  here, so **it says nothing about the same mesh drawn for many soldiers**.
- Vertices by path: PATH1 735,520, PATH2 6,022, PATH3 none.

**Not shown:** anything about battles or repeated figures; that the unconfirmed matrices can be found; vertex-level
correspondence; labels joined to GS trace draws; a better picture.
**Next (not started):** the instance question needs the same log on a battle (a new run, to be approved); the matrix
share can be studied offline on `id1.log`.

### Offline follow-up on `id1.log` and the battle RAM (2026-12-05 afternoon; no run, no build)
**Measurement bug in the as-run analysis:** the screen comparison ignored that 16-bit GS coordinates wrap every 4096 px.
Fixed (`idan_wrap.py` -> `idan_id1_wrap.txt`): matrix confirmed **67.1%** (was 56.0%), still below the 80% mark; partner
with the full label 34.1% of the confirmed. This is after the fact: the as-run verdict stands.

**Unconfirmed matrix layouts** (`idbatch.py`, `idskin.py`, `idblend.py`):
- The largest group (V3-32 2n after V2-32, V4-8) was only the wrap bug: 98% explained.
- Layout with positions in an extra per-vertex V4-32 block: one slot matrix explains 64% of vertices.
- Layouts with an extra V4-32 after the V3 block and a palette of slot matrices: only 36-41%.
- The fourth V4 component lies in 0..1, but two-matrix blends explain no more than one matrix. **Unresolved**; skinning
  is a guess, not shown.

**Why matrix addresses move** (`idaddr.py`, `idaddr3.py`): every transform has two copies (four fixed spacings, per
block; 2 addresses for all but 5 labels). Over 19 frame steps: values changed -> the address moved, always (15,086);
same address -> same values, always (13,797); the address also moves with equal values (38,435). In steps 10-18 no
transform changed, 2,016 labels kept alternating and 1,541 stayed put; why those stay is not examined.

**Do contents and relations survive the move?** (`idpersist.py`; 125 distinct two-address transforms, this scene only):
- Equal values move byte for byte. Layout: 77 of 77 neighbours (64 bytes apart) are neighbours in the second copy too.
- Identifying a transform by nearest contents in the next frame: unchanged and unique 44.4%, changed and own successor
  nearest 37.7% (82.1% right), another transform nearer 8.8%, tied 4.2%, unchanged but shared by several 4.8%. Of the
  changed ones alone 74% right. **Contents are a fallback, not an identity**, and battles are far denser.
- Neighbouring matrices: 4th-row distance kept for 24 of 77, relative rotation for 5 (weak test: neighbours in memory
  are not known to be parts of one body).
- So the key that works so far is CALL stack + vertex source; the matrix address must be treated as a pair.

**Battle draw list and the user's five questions** (`inst.py`, `inst2.py` on `battle-gs-ram.bin`, one list, 5,808 batches):
1. One VU1 run = one batch: 3-29 vertices (4: 59.5%, 3: 15%). So a piece, not a formation. Whether a 4-vertex quad is a
   whole soldier is not checked.
2. Council log: 0 or 1 packet per run (80 of 114,100 none). A mesh is many batches and packets; one vertex block is
   drawn many times by separate runs.
3. Transforms are mostly set before runs of batches, not per batch: 234 distinct transform states, 295 changes; median 3
   batches per upload, up to 1,022. Palettes and per-vertex V4-32 exist (14.8% of batches), so several transforms
   inside one batch are possible; several soldiers in one batch is **not shown**.
4. 89 groups (1,678 batches) share positions and texture coordinates: transform state differs per instance in about
   67%, and the whole input differs in 100% (colour, header or V4-32 uploads where transforms match). Consistent with
   shared pose data and separate placement; **not proven**, and the game's animation code was not examined.
5. No per-soldier record found by the earlier pointer search; that is not proof there is none.

**Who owns the matrices** (RAM structure only, `who.py`, `heap.py`, inline scans; no code read; Codex
`drawlist/codex/who_result.md`):
- Each figure's two matrix copies are two adjacent heap blocks of equal size (header: prev, next, data, size).
- **A node record points at both copies:** [pointer into a 0x20-stride table, copy A, copy B, parent node], then a
  local 4x4 matrix. Council: the 18 drawn transforms belong to 18 such records, 16 of them in 4 groups of 4 (one
  root, three children with the same parent) inside larger objects (node ids 1024-1027 seen), 0x6e0 apart.
  This looks like a persistent scene-graph or skeleton node per figure part (inferred). The 0x20-stride table holds
  pointers into a separate area (a loaded model, inferred).
- **Battle RAM:** 654 records of the same shape in one array (stride 0x70): 506 with one matrix, 74 with 19, 74 with
  28. So persistent nodes exist in battle too; whether a single-matrix node is one soldier, a unit or a formation piece
  is **not known**. No record pointing at the group objects was found.
- **Not answered offline:** which code writes the matrices, where its values come from, and whether it loops per
  soldier. Codex agrees: the decisive test is a write log on the palette blocks with guest PC and source (one run).

**Matrix-writer logger, plan under review (2026-12-05; nothing built):** host write protection on the matrix
blocks. Codex (`drawlist/codex/logger_result.md`): too costly and lossy as the default; first-write-per-page loses
order and granularity; check whether guest registers are current at the fault; validate the handler on a known write;
keep the heavy trace short and apart from the pairing run. **Checked:** generated code sets `ctx->pc` before every
guest instruction and keeps registers in `ctx->r`, so the guest store's PC and arguments are probably readable at the
fault (compiler may drop or delay those stores: to be checked on a known write).

**Matrix-watch logger built (2026-12-05 15:08, user's OK for the build; runs not yet approved):**
`out/kessen2/Release/kessen2-matlog.exe` = draw-list logger (`idlog_patch.py`) + `work/drawlist/k2_matwatch.cpp`
(included at the end of `app/ee_sampler.cpp` by `matwatch_patch.py`; two lines in `main.cpp`). No headers touched;
source restored (3 + 2 files, only the pre-existing `ps2_runtime.cpp` lines differ), normal `kessen2.exe` put back
byte for byte; its PDB is the logger's, kept in `work/drawlist/matlog-sym/` for naming. Runs: `sh work/drawlist/mwrun.sh 1|2`;
analysis `python -I work/drawlist/mwan.py mw1 id2.log` / `mw2`.
- Run 1: record scan every 30 VBlanks from boot, every record diffed each VBlank (creation, reuse, pointer changes),
  matrix blocks and the draw-list log in VBlanks 24880-24920.
- Run 2: write traps on all records and matrix blocks in VBlanks 24900-24903, RAM copy at the start; per trap guest
  pc, the instruction word there, all 32 guest GPRs, host RIP + 8 frames, 32 bytes before/after. Check per trap: the
  instruction at `ctx->pc` must be a store whose base + offset is the fault address (statement 1). Host handler
  self-test at start (`HSLF`).
- Assumption: trace vsync numbers = VBlank ticks (not checked); Run 1 screenshots and record counts will show.

### Battle logging experiment: design (2026-12-05; NOT run, needs the user's OK)
**Question:** in a battle, can a drawn batch be paired with itself in the previous game frame by label, and how often
is the pairing ambiguous or wrong?
- One run, no build (`kessen2-idlog.exe` exists): replay `work/runan-play4.rec`, card
  `work/saves/mc0-before-runan-play4` (copy the user's card aside and back, as `battle/capture.sh`),
  `PS2X_LOOP_CYCLES=4`, `PS2X_VU1_THREAD=0` (the capture used 1, so the replay may go off course), screenshots every
  2 s. Log 40 VBlanks (about 20 game frames) at 24880-24920 (inside w4, the clash; assumes trace vsyncs and VBlank
  counts agree, not checked). About 7-8 minutes; hands off keyboard and controller. Log is game data, stays in `work/`.
- Key: CALL stack + vertex source (normalised to the buffer) + vertex count; same-key batches paired in draw order,
  counted separately as "tied".
- **Invalid:** not a battle on the screenshots and flat packet renders; kicks logged differ from the counter; kick
  outside a run; unlabelled UNPACK; fewer than 8 consecutive full game frames.
- **Marks, fixed now** (share of textured PATH1 vertices):
  - traced to input at least 95%;
  - paired with a unique key or an equal-count tie group at least 80%;
  - of the paired, at most 1% with a centroid jump over 32 px (at 640x448) and at least 99% with equal texture
    coordinates (checks that do not use the key);
  - 20 random pairs highlighted on consecutive pictures, user judges, at least 19 the same part of the same figure.
- Reported: tied share, tie group sizes, share paired only by a tie, wrap-aware matrix confirmed share (no mark).
- **Decision:** all pass -> offline blend using identity labels, compared with `arm5` on video. Any fail -> keep the
  screen-space method and drop the identity route unless the failure has a named, cheap cause.
- Would not show: effects or soldiers drawn outside VU1, vertex correspondence after clipping, a better picture.

### Experiment: one logging run, then offline analysis
- Scene: war council of the session `work/sessions/tested-20261130-1545` (`input.rec` + `card-before`, as in
  `work/fps-baseline.sh`), animated figures. Log VBlanks 3310-3370 (30 game frames); run about 70 s; one run. VU1
  inline (`PS2X_VU1_THREAD` unset, checked in the log). The log (estimated 200-300 MB, game data) stays in
  `work/drawlist/`.
- Files touched (throwaway, off unless the env variable is set, saved as a patch, source reverted afterwards, exe kept
  beside the normal one): `ps2_memory.cpp` (logger, chain side list, other send kinds), `ps2_vif1_interpreter.cpp`
  (UNPACK, MSCAL, MSCNT, DIRECT), `app/vu1_microvu.cpp` (run start/end, `onXgkick`). No headers.

| Record | Fields |
|---|---|
| send | seq, VBlank, kind (chain / normal / FIFO), start address |
| segment | offset in the flattened block, length, tag address, tag id, data (REF) address, CALL stack targets |
| UNPACK | seq, segment(s), source address, format, num, cl, wl, mask, mode, TOPS, destination quadwords, payload bytes |
| run start | run id, MSCAL/MSCNT, entry PC, TOP, ITOP, VU code generation, quadwords changed since the last run by neither an UNPACK nor a run |
| run end | quadwords the program changed (16 KB before/after compare), budget stop, kick count (0 kept) |
| XGKICK | packet id, run id, index within the run, startQw, size, packet bytes, last writer of every quadword it was read from |
| direct | PATH2 size and source segment (no VU1 run) |

**Tracing a packet to its input** (a table of the last writer of each VU1 quadword: UNPACK id, run id or unknown):
1. Live set: every UNPACK block still unoverwritten at the kick, however old. "Fresh since the previous run" is marked
   but not assumed to be the input. Several kicks share one run id and are checked one by one; runs with no kick stay in
   the log as possible set-up runs.
2. Content check (independent of recency): which live block reproduces the packet's texture coordinates (S/Q, T/Q) and
   vertex count? One block = traced; several with one source address = traced to the mesh; several sources = ambiguous;
   none (clipped, generated, other format) = untraced.
3. Matrix: apply each live matrix-sized upload to the traced block's positions; a screen position match within 1 px for
   all vertices confirms it. Otherwise "matrix not confirmed" (combined or skinned transforms, or one held in registers).
4. Separately, on the confirmed packets only: do the labels (CALL target, vertex source, matrix source) pair mesh and
   figure between consecutive game frames of the moving scene?

### Pass and fail, fixed before the run
- **Invalid** (no verdict): screenshot or scene-load log shows the run off course; any kick outside a run; logged kicks
  differ from `kzvuXgkickCount` over the window; any UNPACK without a source label.
- **Inconclusive:** the content check cannot be made to work for the packet format at all.
- **Trace passes:** at least 95% of textured PATH1 vertices are traced (to a block or to the mesh).
  **Fails:** less than that, or the source can only be assigned by "latest run".
- **Matrix passes:** at least 80% of traced vertices have a confirmed matrix source.
- **Pairing passes:** at least 90% of traced vertices find a partner with the same labels in the previous game frame
  (the matrix address may differ by the double-buffer step 0x4d0; ties broken by draw order, tied share reported, since
  11% of batches shared both labels in the dumped list), and 20 sampled pairs spread over moving figures show the same
  part in both frames on rendered pictures.
- Reported whatever the verdict: PATH1/2/3 vertex shares, runs with 0, 1 and more kicks, how often "latest upload" would
  have named the wrong block, ambiguous and untraced shares.

### What it would and would not prove
- Would: whether, in this scene, a packet's source mesh (and perhaps matrix) can be established, and whether the labels
  repeat from frame to frame.
- Would not: anything about battles, distant cut-out soldiers or effects (they may not go through VU1 at all);
  vertex-level correspondence after clipping; identity over longer than the window; what a program reads from registers;
  a better picture; the cost of doing this live. A pass leads to the same log on a battle (a second run, asked
  separately; the last battle replay went off course), then labels joined to GS trace draws by packet bytes.

## Handover (2026-12-04, end of the battle session)
**State:** battle proof done offline and the user has judged the block-order videos (verdict below). Nothing implemented in the game;
no game or runtime code changed. Nothing committed.

**Recommendation (not yet accepted by the user):** keep "look-alike check + block order" and work on the distant
flicker; drop the reject-and-hold fallbacks for battles.

**User's verdict, 2026-12-05** (order videos; panels read as 1 original, 2 blend all, 3 `agree`, 4 `agree` + block order):

| Clips | Distant soldiers | Horse legs |
|---|---|---|
| 1-2 cavalry | some flicker still in 3 and 4 | fixed in 4 ("seem fixed") |
| 3-4 formations | 3 and 4 better than 2, not as solid as 1 | not mentioned |
| 5-6 running soldiers | flicker still in 3 and 4 | fixed in 4 |
| 7-8 mounted clash | all panels look ok | all panels look ok |

So battles do **not** pass yet. No new fault from block order was reported. The distant flicker is in 3 and 4 alike,
so it comes from what they share (inferred; cause not examined).

**Keep (user, 2026-12-05): do not overwrite or delete these.** Paths under `work/interp/` (gitignored: they exist only
on this disk).

| What | Where |
|---|---|
| Horse-leg correction (successful by eye, cavalry and running soldiers) | panel 4 of `battle/videos/w{1,3}-order-*.mp4`; cause and rules in "Broken horse legs" below |
| Four captures | `battle/battle.trace`, `battle/w{1..4}/trim.trace`; windows in `battle/windows.sh`: w1 9300-9420 cavalry, w2 11220-11340 formations, w3 21480-21600 running soldiers, w4 24840-24960 clash |
| Comparisons | `battle/videos/w{1..4}-{60fps,slow}.mp4` (blend all), `-fix-` (+ look-alike), `-order-` (+ block order); renders `battle/w*/r_*` |
| Look-alike baseline | `blend_agree_baseline.py` (copy of `blend.py ... mid agree`), `battle/run_agree.sh`, `battle/w*/r_agree` |
| Hybrid block-order experiment | `battle/blend_order_judged.py` (copy of `blend_order.py` as judged), `battle/run_order.sh`, `battle/w*/r_order` |
| Commit state | **nothing committed**; this file is untracked in git |

`run_agree.sh`, `run_order.sh` and `video.py` overwrite their renders and videos: give a new variant its own names.

| Variant | User's eye | Evidence |
|---|---|---|
| blend all | fails: flicker in all four clips, broken horse legs | verified |
| + look-alike check (`blend.py ... mid agree`) | soldiers "look good" (cavalry clips 1-2); legs broken | formations, running, clash not judged |
| + block order (`battle/blend_order.py ... mid agree`) | legs fixed; distant flicker remains (clips 1-6) | verified by eye, table below |
| reject + hold part / whole figure | not shown to the user | rule fires in 55-57 of 58 frames per clip |

- Block order, checked on stills (the five largest differences from `agree` in w1, w3, w4): the moved piece sits
  halfway between the real pictures where `agree` had left it at N or broken. w2 differs in 2 pixels per picture.
  One possible seam: w1 picture 9402. The other pictures have not been looked at.
- Still wrong in both: a pale diagonal stripe in w3 picture 21490 (in neither real picture; cause not examined).
- **`ghostpix.py` counts cannot rank block order against `agree`:** a correct halfway pose of a fast thin part counts
  as "stray" (w1 106 -> 395, w3 552 -> 704, w2 and w4 medians unchanged).
- Council has not been re-run with `agree` or block order: do that before calling either an improvement overall.
- **Upload-block "figure" rule does not survive battles:** held vertices (whole-clip share, not a median) 17-60% (w1 24, w2 17,
  w3 31, w4 60) against 3-25% for the partial hold. Blocks hold up to 1138 draws; several figures in one block is
  inferred. The 3 px jerk threshold from the council does not transfer (5-76 rejected groups per frame, median).
- Fallback trigger: none worked out. "A held group of 100+ vertices on screen" fires on almost every battle frame
  (measured on w1 before the frame-split fix only).
- Shadows: on screen in battle. On two stills (w1 9364, w3 21544) a held figure sits over a blended shadow with a
  small offset; not judged in motion.
- Not done: Codex review of the `blend.py` changes (frame splitting, `agree`), a synthetic test for either, accuracy
  test (`truth` renders exist in `battle/w*/r_truth`, not scored), real-time cost.

**Data (`work/interp/battle/`, about 100 GB):** `battle.trace` 54 GB, `w*/trim.trace` 41 GB together (rebuildable with
`orig.sh`). **Deleted 2026-12-23** with the user's approval: every `.trace` file under `work/interp/` and
`work/stage4/` (51 files, 236.6 GB; list in `work/deleted-traces-2026-12-23.txt`), so trace paths named anywhere in
this document no longer exist and `orig.sh` has no input. Scripts, notes and videos were kept. The same day, also
approved: the `.png` screenshots and rendered frames under `work/{interp,stage4,stage5,seams,icons,shots,bloom,fireboxes}`
(25,324 files, 50.5 GB; list in `work/deleted-pictures-2026-12-23.txt`; texture dumps and replacement textures kept), so
picture paths named in the docs for those folders are gone too, and replay scripts that compared against a reference
screenshot there need a fresh one. Videos: `videos/w{1..4}-order-{60fps,slow}.mp4`
(panels: original, blend all, `agree`, block order).

**Next:** (1) diagnose the distant flicker (clips 1-6) before changing rules; (2) move block order into `blend.py` with
tests, re-run the council, Codex review; (3) look at the stripe and the seam; (4) a trigger for holding what still
cannot be paired.

**Paused 2026-12-05 (user), step (1) barely started:** only the handover, `blend.py` and `blend_order.py` were read. No
flicker location or cause found, no new renders or videos. Next: make a flicker map per window (pixels of each `r_order`
in-between outside the range of both neighbouring `r_orig` pictures, summed over the clip) to find the spots, or ask the
user to point at one; then isolate those draws, partners, distances and refusals.

**Team meeting 2026-12-05** (Codex + OpenRouter, our code and numbers only; `battle/team1-{brief,codex,openrouter}.md`).
All of it is opinion; no cause is verified.
- Agree: suspects are (1) draws held at N among halfway neighbours, (2) wrong look-alike pairs that pass the neighbour
  check; behind them unparsed packet forms, draw-list/LOD changes, attribute averaging. The pixel map can only locate,
  not rank. Neither knows a clearly better pairing method; global one-to-one assignment is a candidate to test.
- Differ: which is first (Codex: held draws; OpenRouter: wrong pairs). Codex: one user-pointed spot, then render it
  with those draws frozen at N. OpenRouter: per-draw report first, no renders.
- Rejected: "rounding gives 1 px jitter" (coordinates are 1/16 px); "blend only valid partners" as a control (that is
  what `blend()` already does).
- Own finding from reading `agreeing()` (code verified, effect not measured): it only revisits draws that already have
  a partner within 96 px, so draws the matcher refused or paired farther away never get the neighbour-predicted retry.
- **Counted 2026-12-05** (`battle/agree_gap.py` -> `agree_gap.log`; offline, frame N against N-1, non-sprite draws,
  58/58/58/56 frames). "Skipped" = no partner from `partners()`, or one over 96 px, so `agreeing()` never retries it.

  | | w1 | w2 | w3 | w4 |
  |---|---|---|---|---|
  | skipped per frame, median (share of all draws, whole clip) | 1067 (9.0%) | 364 (2.2%) | 1200 (7.2%) | 2635 (28.9%) |
  | on screen, median (share of on-screen draws, whole clip) | 356 (6.1%) | 261 (2.1%) | 295 (2.8%) | 191 (14.4%) |
  | retried and still unpaired, median (for comparison) | 323 | 249 | 387 | 522 |
  | on-screen skipped, mean per frame: no candidate within 96 px | 381 | 41 | 110 | 377 |
  | ... plausible candidates within 96 px, all already taken | 218 | 228 | 169 | 136 |
  | ... candidates within 96 px all fail depth/shape | 49 | 8 | 68 | 7 |

  - "Candidate" = same draw state, vertex count and texture coordinates in N-1. Under 2 per frame had a plausible,
    unused one.
  - So only part of the skipped draws lack a candidate within 96 px (on screen: w1 59%, w2 15%, w3 32%, w4 72%).
    "Taken" is measured before the retry, which frees some partners.
  - Not shown: that any of these draws flicker, or that they are distant soldiers; draws are counted, not pixels.
    w4 has the largest share and looked fine to the user (different view, so this is only weak evidence against).
- Plan: spot(s) from the flicker map or the user -> per-draw report there (partner, motion, median, held reason,
  parsed or not) -> one render with the suspect class frozen at N -> only then a rule change.

## Distant flicker, 2026-12-05 (morning): formations fixed (user's eye); cavalry and running soldiers open
**Cause (verified on w2, frames 11312/11314/11328).** Distant soldiers are flat cut-outs (all corners one depth) whose
texture coordinates change between game frames. `partners()` needs equal texture coordinates, so it refuses the piece at
the same place (true movement about 0.5-1 px) and takes a look-alike several pixels away; pairs then shift along the
row. `agree` allows 16 px, wider than the soldiers' spacing. The in-between shows shields without bodies and displaced
bodies (`heat/w2_left.png`). So: geometry/texture change between frames leading to wrong pairing.
- On-screen flat draws in w2: about 1,600 per frame, ~20% paired over 4 px away and ~20% unpaired; solid (3D) draws
  under 2% (`census.py`). w4 has almost no flat draws, which fits its looking fine.
- This is not the "skipped draws never retried" suspicion: most of these draws had a partner and passed the check.

**Test fix** (`battle/make_flat.py` writes `blend_flat.py` = block order + `flat_position()`; `blend.py` and
`blend_order.py` unchanged). A flat draw whose pair is missing or over 3 px from the place its neighbours' median motion
predicts is paired with the flat draw of the same state, length, shape and depth (2%) there, **for position only**
(texture coordinates and colours stay at N). Nothing there: the pair stays. Solid draws are never touched, so the leg
fix is untouched by construction. Tests `test_flat.py`: 9/9. Renders `w*/r_flat` (`run_flat.sh`); videos
`videos/w{1..4}-flat-{60fps,slow}.mp4`, panels: original, `agree`, block order, new.

| | w1 cavalry | w2 formations | w3 running | w4 clash |
|---|---|---|---|---|
| draws paired by position / nothing there (whole clip) | 6263 / 2348 | 38420 / 3270 | 1229 / 6827 | 128 / 2698 |
| differing pixels against block order, median per picture | 1698 | 8746 | 257 | 0 |
| stray patch pixels, median (worst), block order -> new | 395 (1195), same | 116 (697) -> 0 (167) | 704 (2934), same | 1466 (18321), same |

- Stills (`heat/w2_left_flat.png`): the lone shields and missing bodies are gone in the three pictures looked at.
- **w1 and w3: not solved, cause not found.** The distant crops looked at show no clear fault in either variant; the
  flicker map there is swamped by the moving ground. Needs the user to point at a spot.
- **Possible side effect:** distant trees are flat too and some are re-paired (w3). Against real N the tree crop is a
  little worse in picture 21568 and better in 21576; not judged in motion.
- **Fault found in block order (stills):** w3 picture 21490 has a stretched brown wedge at a character's neck in block
  order and in the new variant, not in `agree` (`heat/w3_b2.png`). Probably the "pale stripe" noted before (inferred).
  So "no new fault from block order" no longer holds.
- **User's eye test, 2026-12-05: "Formations fixed"** (w2; the new fix is panel 4 of `videos/w2-flat-*`).
  No verdict given on the `-flat-` videos of cavalry, running soldiers or the clash, so the side effect on trees and
  w4 "no change" are not judged by eye. Distant flicker in w1/w3 stays open.
- **User's eye test of the other `-flat-` videos, 2026-12-05:** cavalry "looks fine to my eye at least"; running
  soldiers: no character flicker seen, but **a line flickers in the terrain** (in all three 60 fps panels, not in the
  original, so it comes from the shared blend; picture 21490 shows it). Probably the "pale stripe" noted before
  (inferred). Examined: see "Terrain line" below. Clash `-flat-` video: no verdict.
- Not done: Codex review, council re-run, merge into `blend.py`.

## Terrain line, 2026-12-05: cause verified, no acceptable fix yet (open; start here)
**Cause (verified, w3).** Large ground polygons are clipped differently between game frames, so some find no partner and
stay at N while the neighbour sharing an edge moves halfway; the background shows through. Found by bisection
(`battle/bisect_line.py`): frame vsync 21487 (pictures 21488-21492, again 21570-21574), moved draw 1072, held draw 1073,
edge (185,275)-(2367,915) in PS2 px.

**Tried, all offline; none accepted.** No game code changed, nothing committed, no new videos sent.
| Rule | Line | Mounted clash (user had judged it fine) |
|---|---|---|
| v1 held corners follow the moved neighbour (`make_seam_pull.py`) | gone | ground warped |
| v2 all held corners stay at N in moved polygons (`make_seam_corners.py`, `r_seam`) | gone, all six pictures (stills) | changed; one patch error 3.1 -> 14.4 |
| v3 only ends of edges moving > 0.5 px, unsigned (`make_seam_edges.py`, `r_edge` w4 only) | not rendered | same regression (13.9); 33 of 58 pictures identical |
| v4 signed pull-back (`make_seam.py` -> `blend_seam.py`, `test_seam.py` 12/12) | geometry only | **still fires: fails** |

**Three checks asked by the user before any further render** (`battle/sep.py`; + = pulled back, - = overlap):
1. Line edge has positive separation: **yes**, +1.2 / +20.6 px.
2. Clash problem edge has overlap: **yes** for 40/39 (581,105)-(604,-96), -14.1 / -15.3 px; its sibling 43/39
   (581,105)-(1184,263) is mixed, +1.4 / -2.6 px, with the held polygon on the same side by the centroid test.
3. Rule fires for the line only: **no.** It fires on that sibling (and so pins the shared end of draw 40), and on other
   clash edges (frames 24896, 24930). Therefore not rendered.

**Team meeting** (Codex + OpenRouter, code and numbers only; `battle/team2-{brief,codex,openrouter}.md`). Opinions.
- Both: requiring the held polygon on the opposite side removes most of the false firings; take the side from the owning
  triangle, not the draw centroid (long strips are not convex).
- Codex: edge-distance rules are not a sound test. Compare rasterized coverage in draw order: pixels covered at N that
  nothing covers in the in-between. OpenRouter: the opposite-side requirement could miss real gaps; no data either way.
- Rejected: drawing the held layer first (changes draw order and blending).
- By the numbers above, opposite-side plus on-screen measurement would still fire on clash frame 24930 (1018/1031).

**Next:** (1) coverage test, no render: fill the large ground triangles at N and as blended into 640x448 masks (PIL is
enough), count pixels covered at N and uncovered after. It must find the line in 21487; see what it finds in clash
frames 24894/24896/24930 (v4 fires there; stills show no gap). (2) Only if it separates the two, pin just the edges
next to uncovered pixels. (3) Render w4 first, then the line frames, and only then all four. (4) Then the user's two
requests: reuse one working trace per clip (overwrite and restore the window's frames, as `bisect_line.py` does)
instead of a 10-15 GB copy per variant, and one script for the whole pass (render, compare, gaps, videos), checked
against the current scripts' pictures.

### Coverage test and separation check, 2026-12-05 (done; offline, no render)
- `battle/coverage.py` fills triangles into 640x448 masks (kick bit honoured). Hole = covered at N and N-1, uncovered in
  the in-between. **Verified:** it finds the line. But it depends on what counts as cover (px, line / clash):

  | Cover | w3 21487 | w3 21568-21572 | w4 24894 | w4 24896 | w4 24930 |
  |---|---|---|---|---|---|
  | all draws | 74 | 207-582 | 0 | 0 | 13 |
  | large draws | 392 | 207-1255 | 0 | 412 | 138 |
  | large draws, one draw state at a time, whole screen | 2673 | 2097-2834 | 883 | 924 | 1110 |

  Whole-screen counts do not separate: "all draws" misses most of the line (something else is drawn behind it, so it is
  covered with the wrong thing), and per state the clash has holes too (mostly untextured alpha draws).
- `battle/gate.py` counts, **per shared held/moved large edge**, the same-state holes inside the area that edge swept.
  **Verified, this separates:** the line edge has 1390-2016 px in all five line frames (separation +1.2..+2.6 /
  +20.6..+31.6 px) and is the only edge with any; **no edge in the three clash frames has any** (the two old problem
  edges 40/39 and 43/39 included). Other edges show a few large-layer pixels there but 0 same-state ones.
- Not explained: about 1,100 same-state hole px in w3 21487 belong to another state `(4,1,12608,15748)` and to no such
  edge (not examined).

### v6: pin only edges with uncovered pixels (`make_gate.py` -> `blend_gate.py`), 2026-12-05
- Rule: an edge shared in N by a held and a moved large polygon of one state is pinned (its two ends stay at N in the
  moved large polygons of that state) only if its swept area holds same-state holes. `blend_flat.py` unchanged. The new
  parser stores the real kick flag (XYZ3/XYZF3 never draw). Synthetic tests `test_gate.py` 13/13; `test_flat.py` passes.
- **w4 clash (verified):** 58 of 58 pictures identical to `r_flat`; the rule changed no game frame in the whole window.
  Renders `w4/r_gate`; videos `videos/w4-gate-*` (their "before" and "new" panels are therefore the same).
- w3 (line) running; w1, w2 not yet run. The all-frames `gate.py` run was stopped at the user's wish (about 20 frames
  of w1 done, `gate_all_w1.log`, partial).
- **New pass script (verified on w4):** `pass.py <variant> <window> [video]`: one reused `w*/work.trace` (the window's
  frames are put back before and after), blend, render, compare with `r_flat`, gap check, videos.
  `pass.py flat w4 out=flatcheck` gave 58/58 pictures identical to `r_flat`. Timed (with another job running part of the
  time): working copy 128 s once, blend 473 s, render 41 s; with the new rule and gap check, blend 838 s, total 952 s.
  The blend is the slow part. `w4/work.trace` (16.7 GB) is kept.

### v6 on w3, and v7 (`make_gate2.py` -> `blend_gate2.py`), 2026-12-05
- **v6 on w3 (verified on crops, stills):** the line is gone in the pictures where the rule fired (21486-21498,
  21520-21522, 21530, 21536-21576; the middle ones had not been reported before). Hole sampling at 640x448 found no new
  holes. 32 pictures differ from `r_flat`. Ground at the repaired edge stays 4.5-9.4 px (PS2 px, on screen) behind its
  halfway place; corners far off screen 6-40 px. Videos `videos/w3-gate-*` (superseded, see below).
- **v6 faults:** (1) the line stays in 21524-21528, 21532, 21534; (2) a faint **new** dashed hairline in 21548 and 21556
  (not in `r_flat`; the 640x448 gap check does not see it).
- **Cause of (1), verified (21523, 21529, 21531):** the two polygons share the edge, but a far corner's depth differs by
  1 (1/16 of a Z unit), and corners were matched exactly. That (2) is the same mismatch on another neighbour of a pinned
  polygon is **inferred**, to be checked on the new render.
- **v7:** corners match when depths differ by at most one Z unit (16). `test_gate.py` 15/15 on it; the two new tests fail
  on v6. It now fires on 21521-21531 (91-417 px) and on none of the clash frames 24894/24896/24930. Running: w4, then w3
  (stops if w4 differs from `r_flat`); w1, w2 after that.

### v7 result and v8 (`make_gate3.py` -> `blend_gate3.py`), 2026-12-05
- **v7 (verified on stills):** w4 58/58 identical to `r_flat`; on w3 the line is gone in 21524-21534 too (37 pictures
  differ). The dashed hairline in 21548/21556 **stays**: it was not the depth mismatch (the inference above was wrong).
- **Hairline cause (verified by render):** the pinned ground fan (primitive 5) has strip (4) neighbours with the same
  texture, which counted as another state. **v8** groups by draw state without the primitive kind. Tests 18 on it pass.
  Hairline gone in 21548 and 21556 (`quick.py` single-picture renders, `w3/q_gate3`).
- **The clash is not free of this fault (verified on an enlarged crop):** `r_flat` w4 picture 24898 has a thin grey
  diagonal line in the ground. The earlier "stills show no gap" was wrong. v8 pins there (frames 24896, 24930): the line
  becomes a much fainter texture seam; no warp seen in the whole picture (stills, 24898 and 24932). So **v8 changes the
  clash**; "clash identical" and "gap closed" cannot both hold. User's eye needed.
- Running: `pass.py gate3 w4 video`. Not run with v8: w3 as a whole, w1, w2.
- Tool: `quick.py <variant> <window> <frame:picture,...>` renders single pictures in about a minute.

### v8 on the whole clash window, 2026-12-05 (waiting for the user's eye)
- `pass.py gate3 w4 video`: 25 of 58 pictures differ from `r_flat` (up to 74,538 px at 2x), 23 game frames pinned
  (24896-24906, 24918, 24922-24957; not every frame in between). Videos `videos/w4-gate3-{60fps,slow}.mp4`, panels:
  original, judged variant, v8.
- **Cost, larger than on w3:** along the pinned edge the ground stays **15.5-23.5 px** (PS2 px, on screen) behind its
  halfway place (w3: 4.5-9.4). It comes and goes between frames, so it may read as a hitch or flicker. Not judged.
- Line in `r_flat` verified by eye only in picture 24898; the other changed pictures were not checked for it.
- The gap numbers in `w4/gate3.log` are **blind** for v8: the check still grouped by primitive kind (so base = new).
  `pass.py` now groups like v8; not re-run.
- Speed-up timings (per window): working copy 106-128 s once, blend + gap check 830-965 s, render 36-41 s, restore 3 s,
  compare 1 s, videos 22 s. The blend and gap check dominate; speeding those up is the next thing worth doing.
- **User, 2026-12-05:** asked whether v8's clash looks at least as good as the judged one: **"Yes, render rest"**.
- **Running:** `pass.py gate3 <w> video` for w3, w1, w2 (first run with the fixed gap grouping). w4's gap check with the
  fixed grouping has not been run.
- **w3 and w1 done** (`pass_gate3_w*.out`, summary by `summarize.py`; videos `videos/w{3,1}-gate3-*`):

  | | w3 running | w1 cavalry |
  |---|---|---|
  | pictures differing from `r_flat` | 58 of 58 (up to 177,003 px at 2x) | 44 of 58 (up to 80,881) |
  | pinned edges (total; per frame median / max) | 332; 5 / 13 | 52; 1 / 2 |
  | of those under 10 uncovered px | 114 | 30 |
  | ground lag at the edge, PS2 px (median / max) | 8.9 / 31.6 | 1.1 / 13.6 |
  | holes of any cover, `r_flat` -> v8 | 3690 -> 0 | 404 -> 0 |
  | same-texture holes, `r_flat` -> v8 | 77,055 -> 38,270 | 839 -> 411 |
  | new holes where `r_flat` had none | 0 | 0 |

- On stills (verified): w3 line gone in the pictures checked (21488-21498, 21524, 21534, 21570, 21576), hairline gone
  in 21548/21556, no visible breakage in six whole pictures of w3/w1. Motion not judged.
- **Concern:** v8 fires far more widely than v6/v7, also on tiny hole counts and on a clip with no reported line (w1).
  A minimum uncovered count is a candidate; not tried.

### User's verdict on v8 and the arm fault, 2026-12-05
- **w2 formations with v8: 58 of 58 identical to `r_flat`**, no game frame changed. Videos `videos/w2-gate3-*`.
- **User's eye, w3 `w3-gate3` video:** "the man in the foreground left arm is the only issue i see". So no ground
  complaint there. No verdict yet on `w1-gate3`.
- **Arm (verified on stills):** picture 21494, the soldier's far forearm is detached, with a loose skin piece; whole in
  the real pictures. Identical in `r_flat` and v8 (the ground rule does not cause it). Present already in `r_agree`
  and `r_order`, whole in `r_mid`, so it appears with the look-alike check (**inferred** from these renders; `r_mid` may
  predate the frame-split fix). Broken skirt/leg triangle in 21494-21496 too (cause not examined). Not fixed.

### Arm fix attempts: arm, arm2, arm3 (2026-12-05, offline; version three stays)
Scripts in `work/interp/battle`: `make_arm{,2,3}.py` -> `blend_arm{,2,3}.py`, `test_arm.py <variant file>`,
`review.py <window>`, `zoom.py`. `blend_flat.py` and `blend_gate3.py` unchanged.
- **arm** (restore draws the look-alike check changed if they share corners with a kept draw): forearm fixed, collar and
  shoulder armour broke. Rejected.
- **arm2** (also restore a loose cluster that overlaps an accepted one with a median motion within 16 px): returned large
  ground polygons too and drew a new ground line (w1 9400).
- **arm3** (arm2 without large polygons), all four clips against version three; judged on stills, no motion verdict:

  | Clip | Differ | Same-texture holes, third -> arm3 | Seen |
  |---|---|---|---|
  | w1 cavalry | 12/58 | 582 -> 619 (46 new, 2 frames) | mixed: better 9306, 9330, 9338, 9384, 9418; worse 9316 (lower leg detached), 9414 (floating hoof pieces) |
  | w2 formations | 0/58 | - | identical |
  | w3 running | 32/58 | 32830 -> 32830 | foreground arm whole in many pictures; worse: headband and ear off the head (21490, 21502; 21504 on sheets), trouser leg split (21554, 21582) |
  | w4 clash | 39/58 | 62891 -> 62894 (6 new, 2 frames) | clearly better: horse head (24902-24906), officer's chest hole (24940), hindquarters (24948), doubled spear blades; no clear new fault |

- No holes of any cover are new on any clip. **Verdict: do not adopt arm3 as it is.** Part of it is worth keeping.
  Likely cause of the regressions (**inferred, not checked**): only some pieces of a limb or head come back. One bounded
  next attempt: bring a connected part back whole or not at all, quick-render a fixed set (21494, 21490, 21502, 21554,
  9316, 9414, 9388, 9420, 24902, 24940), stop if it does not separate. Not started; the user decides.

### Draw-list identity (2026-12-05; separate from arm3)
- Read-only, from RAM dumps (Codex audit; side-session notes `drawlist-identity`): ~40-75% of top-level CALL draws
  trace to one `TMD2` model; the game double-buffers the packet lists and matrices (slot offsets +-0x4d0); no
  per-soldier object record found. The port's chain walk drops CALL targets and REF addresses before VU1/GS.
- **Logger replay (one run):** `work/drawlist/` (`drawlist-logger.patch`, `run.sh`, `analyze.py`, `run1.log`); source
  reverted, exe `kessen2-drawlog.exe`. **The replay went off course:** both windows recorded a tutorial briefing screen,
  not the running soldiers or the clash (screenshots; cause not known).
- On that screen (60 frames per window, the two windows give identical figures): exact addresses repeat after 2 frames
  94%, never after 1; direction alternates 58/58; 80.1% of draws partnered, all in full-window tracks; no address
  changes model (0 of 1132). Matrices are static (median and p90 change 0), so **identity of moving figures is
  untested**. About 4% of partnered matrices still differ by more than 200 units (wrong pairs: inferred).

### arm4 and arm5 (2026-12-05, offline; fixed picture set only, stills)
- Cause of the headband (**verified** on the draw data): a joined group spanning two upload blocks was labelled with its
  first draw's block only, so loose pieces of the other block found no group. **arm4** labels it with all its blocks.
- Cause of the trouser split (**verified**): a few restored pieces touch pieces with no partner, which stay. **arm5**
  (`make_arm5.py`) keeps a group that shares a corner with such a piece. `test_arm.py blend_arm5.py` passes; the new
  tests fail without the changes.
- Fixed set (`quickset.sh <variant>`, `fixsheet.py`, sheets `heat/fix_{w3_a,w3_b,w1,w4}.png`): headband, forearm and
  trousers right (21490, 21494, 21502, 21504, 21554, 21582; a boot stays detached or offset as in version three);
  horses 9388, 9414, 9420 as good or better; clash gains kept (24902, 24940). **Still wrong: 9316**, lower leg
  detached (whole in version three). arm4's 21554 render used the wrong frame (picture mapping after the split frame is
  p-2 for even frames); disregard that cell.
- Not done: full four-clip pass with arm5, videos, the user's eye. 9316 not diagnosed.

**Four-clip pass, 2026-12-05 afternoon** (`run_arm5.sh`; sheets `battle/heat/rv_arm5_*`; stills only, videos not judged):
- **w1** (done): 39 game frames changed, 7 of 58 pictures differ from the third version. 9316 worse (horse lower leg
  detached, known); 9388, 9414 better; 9418 as good or better; 9420 plausible; 9320, 9360 negligible. Same-texture holes
  582 -> 615 (34 new where the third version had none, 2 frames); any-cover holes 0.
- **w3** (done): 48 game frames changed, 30 pictures differ. The near officer's detached arms are mended in most of
  21486-21518. New or remaining faults: 21492 near upper arm loses its skin part (far arm mended); 21520 dark triangle
  hole in the shoulder armour; 21582 lower leg broken into a dark lump; 21600 a detached dark piece (about as before).
  Same-texture holes 32,539 both, none new; any-cover 0. **The hole numbers do not see the faults above.**
- **w4** (done): 52 game frames changed, 34 pictures differ. Mostly better: the officer's horse head and lance in
  24900-24912 and 24928-24932 lose the stray pieces and broken muzzle of the third version; officer torso
  24936-24948 about equal. No new fault seen on the sheets. Same-texture holes 59,316 -> 59,318 (4 px new, 1 frame).
- **w2** (done): identical to the third version (0 pictures differ).
- Summary (stills only): better in w4, mixed in w3 (mends the near officer's arms, adds 3-4 faults), one known worse
  frame in w1, no change in w2. Videos sent to the user for the eye test; not judged yet.

**Matrix-watch logger, Codex review loop (2026-12-05 15:10-15:36):** 12 rounds (`drawlist/codex/code_result*.md`),
fixed: disarm race (stale fault retried), metadata captured under suspension, trap arming after resume, protect
failures, guarded context/stack reads, single-step ownership incl. two-page writes, auto-stop wrap with no UNTIL,
shutdown under the lock, handler kept if pages stay protected, rdram check. Rejected with reasons: guest2 attribution,
merged kinds, self-test fault. Accepted limits: other-thread writes while a page is open; writes between resume and
arming. Round 12: no issues. Exe rebuilt 15:35 and checked by its strings; source restored.
- Team may now get game images (user, 2026-12-05). `llm.py --image` added for Groq and OpenRouter.

## Goal and rules (user)
- Game logic stays at 30 Hz; draw 60 pictures a second by interpolation. Not the parked native 60 unlock.
- **No implementation in the game yet.** Prove convincing in-between frames offline.
- The user judges the motion by eye; numbers alone are never "success".
- No new captures, game launches or expensive tests without the user's OK.
- Codex gets our code and numbers; game frames only when the user approves them for that item (one frame sheet was
  approved 2026-12-04 for the first failures).

## Where things are (`work/interp/`, gitignored)
| File | What |
|---|---|
| `blend.py` | `blend.py <trace> <out> <first> <last> mid|truth [reject [fallback=hold\|skip\|figure\|fit\|figfit] [at=<vsync>]]`: rewrites vertices of a GS trace |
| `blend_v5_reject.py` | before the fallbacks (partial hold only), for tests |
| `fb/` | fallback work: `run.sh` (blend + render, 2.5 min), `check.py` (controls, crop sheets), `blocks.py`, `rule.py` (figure rule), `shadow.py`, `scan_fb.py`, `video_fb.py`, renders `r_*/`, `*.png`, `fallbacks-*.mp4` |
| `blend_v1_first.py`, `blend_v2_centre.py`, `blend_v3_noreject.py` | older matchers, for tests |
| `test_blend.py [blend.py]` | synthetic regression tests (23, all pass on `blend.py`, 15 on `blend_v5_reject.py`; no game data) |
| `run.sh` | blend, render (kzgs_replay 2x), score, scan, videos: about 25 min |
| `score.py`, `scan.py`, `video.py`, `sheet.py` | accuracy test, stray-patch scan, side-by-side videos, sheets |
| `evidence.py` -> `evidence.pkl` | per frame: objects, movement, jerk (about 10 min) |
| `groups.py`, `analyze.py` | grouping variants and the four rejection questions |
| `blend_v4_connected.py` | rejection with connected grouping, for tests |
| `r_orig/`, `r_mid/`, `r_truth/`, `r_rej/` | renders; `r_rej` = rejection, pictures 1780-1818 (`rej.trace`, window 1770-1818) |
| `s8.png` ... `s11.png`, `crop_seam.py` | evidence sheets: head pieces, rejection, the new seam |
| `motion.py`, `objects.py`, `overlay.py` | one-off diagnostics; `cache/` parsed frames |
| `codex*-brief.md`, `codex*-result.md` | Codex briefs and answers |

Input: `work/council.trace` (throne hall dolly, cut at the end; GS packets and VBlanks, window vsync 1420-1818).
A rendered picture named N shows the game frame drawn about 2 vsyncs earlier (picture 1806 = frame 1804).

## Done
1. **Feasibility** (2026-12-04): two methods, A blend GS vertices (chosen for the proof), B blend VU1 matrices.
2. **Council proof, method A.** Matcher: same draw state, vertex count and texture coordinates; depth and shape check;
   partner with the smallest corner-by-corner difference; held if moved over 96 px; whole frame held on a cut.
   98.1% of vertices blended; accuracy test 0.10% pixels off (repeating the frame: 4.71%); patch scan 1 frame, 2 px.
   **User's eye test: motion looks natural.**
3. Faults found and fixed: screen-filling polygon and floor patch (depth/shape check); post losing its shaft (faces
   with equal texture coordinates and centre: corner cost). Videos: `council-60fps.mp4`, `council-quarter-speed*.mp4`.

## Open fault
- Picture 1806 (just before the cut): one character's head starts turning abruptly; the in-between is mangled. Both
  picture checks missed it; found by eye.
  Rejection (below) fixes the head but opens a seam on the same figure, so the fault is still open.

## Milestone 2: reject bad object motion without losing smoothness elsewhere (tested 2026-12-04)
**Result: the head fault is fixed, but holding part of a figure makes a new fault. Not good enough yet.**

Method: draw "jerk" = change of corner speed between game frames; a group is held for frame N when over 50% of its
judged draws jerk over 3 px (groups of 4+ draws). `blend.py ... reject` now uses `near` grouping: connected objects
merged when screen boxes are within 2 px and depths within 4% (only objects up to 100 px; merged up to 400 px).

Measured (`analyze.py`, 192 frames away from the cut; "head" = 764 draws at vsync 1804):

| | connected | near | together (near + alike movement) |
|---|---|---|---|
| Head draws in the largest group | 48% (46 groups) | 97% (2 groups) | 92% (5 groups) |
| Head draws held | 94.8% | 100% | 99.7% |
| Held vertices per frame: median / p90 / max | 0.10 / 0.33 / 16.2% | 0.00 / 0.10 / 18.6% | about as near |
| Movement of held draws, px per frame: median / p90 / max | 4.5 / 12.5 / 111 | 6.5 / 65.6 / 111 | about as near |
| Held for one game frame only | 90% | 97% (longest 10) | about as near |

- Frames with an on-screen held group of 100+ vertices: 1 of 192 (vsync 1804). At 1804 `near` holds one character's
  head and upper body (4558 vertices) and two other pieces of 716.
- Thresholds: jerk over 3 or 5 px with share 0.3-0.5 keeps the head 100%; jerk over 8 with share 0.5 holds none of it.
  Draw jerk, all draws: p50 0.09, p90 0.52, p99 7.88 px; head draws: p10 3.74, p50 7.22, p90 10.46. So the two
  distributions overlap: a trade-off, not a proven separator.
- Render (picture 1806): head and headdress clean, as in the real frame. **New fault:** robe shows through the green
  skirt and gold hem just below the belt (`s11.png`; absent in real and blend-all). Cause inferred, not verified:
  held and blended layers of one figure no longer fit in depth.

The user's four questions:
1. Grouping identifies the head: `near` yes in this one case, but its groups also hold non-head draws.
2. Judder from rejecting: not judged by eye (stills only, no rejection video). Rare in the numbers; one frame holds
   up to 18.6% of vertices.
3. Other characters wrongly rejected: almost none in this clip at 3 px / 50%, but the clip has little animation.
4. Thresholds: unproven. One positive example; "calm" frames are not labelled; jerk includes camera acceleration.

Codex review (`codex6-result.md`) agrees: promising to test, not ready to trust; compare other fallbacks than holding,
never hold across a cut, validate on more annotated clips with held-out data.

## Milestone 3: fallbacks for the rejected frame (2026-12-04, offline; user's verdict: **"(b) looks good"**)
Applied to frame vsync 1804 only (`at=1804`); every other picture is blend-all.

- (a) `skip`: the whole picture is not interpolated (the in-between slot shows real N).
- (b) `figure`: the whole figure is held. "Figure" = all textured draws of a texture upload block (draws between two
  image uploads) that has a rejected draw. Untextured draws are never added.
- (c) `fit`: each rejected group moves back by half its median motion (x, y, z), keeping the shape of N.
- (c2) `figfit` (added): the same per whole figure block; leftovers of each rejected group (shadow) get their own.

Picture 1806, by eye on crops (whole figure, head, belt and skirt, bottom strip), verified on renders:

| | head | belt / skirt | costs |
|---|---|---|---|
| blend-all | mangled | clean | |
| partial hold (before) | clean | seam | |
| (a) skip | clean | clean (0 pixels from real N) | one 30 fps step for everything, camera included |
| (b) hold figure | clean | clean | one step for one figure |
| (c) move rejected group | clean | **seam, worse than partial hold** | out |
| (c2) move whole figure | clean | clean | figure and shadow fitted separately |

- Controls: partial hold with `at=1804` is pixel-identical to the old `r_rej` picture 1806; pictures 1804 and 1808
  of every variant are identical to blend-all.
- Figure identity: frame 1804 has 43 upload blocks. Rejected draws are in the figure's block (895 draws, 819
  rejected: the other 76 are what made the seam), a 16-draw piece by the head, and 911 untextured draws.
  `rule.py` at vsyncs 1500/1600/1700/1800/1804: each of the four characters seen has its own block with a constant
  draw count (895, 874, 849, 1000). Identification by screen position is inferred. **One calm scene only**; the
  shadow pass has no uploads (its block holds 3,640 draws), so the rule does not work there.
- Shadow (user's question): the 895 + 16 untextured draws mirror the figure's draw layout (that they are its shadow,
  vertex for vertex, is inferred). Only 18 of 5,812 of those vertices are on screen: **not judgeable by eye here**.
  Change of the figure-to-shadow offset against real N, lowest 5% of figure vertices, median px at 640x448:
  (a)/(b) 0 (both are frame N), (c) 0.40, partial hold 0.57, (c2) 1.34. Whether a held shadow looks stuck against
  the moving floor is untested.
- The stray-patch measure of `scan.py` misses the seam (no solid patch for partial hold or (c)), as it missed the
  head. Eye checks decide.
- Videos (`fb/`): `fallbacks-figure-{slow,60fps}.mp4` (close-up), `fallbacks-full-{60fps,slow}.mp4`; pictures
  1782-1818 looped, red square = in-between 1806, slow = 1/8 speed.
- Codex (`codex7-result.md`): try (b) first, keep (a) for comparison, defer (c2) until the shadow fit is coupled.
  Applied: unknown options and a wrong `at=` are now refused. Rejected after checking the code: its rounding claim
  (same result as blend), "leftovers share one fit" (one per group), "block counts at PRIM" (at run creation).

**User's eye test (2026-12-04): "(b) looks good"**, after the videos were sent. No separate verdict on (a) or (c2).
**Chosen for the next test:** (b), with (a) when no figure can be identified. (c) is out. One failing frame
in one scene proves none of this generally.

## Next steps
1. Done: the user accepted (b) on this clip (2026-12-04).
2. Battle scene (needs a new GS trace: ask first): does the upload-block rule survive many soldiers (shared uploads,
   instancing), are shadows on screen, and second examples for the thresholds. Check shadow alignment by eye there.
3. If the battle scene allows it: the trigger rule for the fallback (here: only 1804 has an on-screen held group of
   100+ vertices; the many small held groups elsewhere were left blended in this comparison).

## Battle test (step 2 above), 2026-12-04
- Capture planned, **not run: waiting for the user's OK**. `work/interp/battle/capture.sh`: one 500 s replay of
  `work/runan-play4.rec` with `K2_GS_TRACE` (about 8.5 min, hands off; memory card swapped and restored).
- Trace size estimate from the old replay logs' GS path totals: about 60-70 GB (temporary; D: has 381 GB free). The
  recorder has no window option and the rules allow no code change, so it records from boot.
- Expected content, from old shots of the same replay (inferred; replays drift in battles): cavalry cutscene with
  officers and a soldier line (about 150-200 s), army views (200-300 s), close mounted melee (about 440-460 s).
- If kzgs_replay is too slow on the whole file: trim path 1 packets before the window offline and prove the window
  renders pixel-identical (idea, untested).

### Results so far (replay run once with the user's OK; supersedes "not run" above)
- Trace `work/interp/battle/battle.trace`: 57 GB, 26,319 VBlanks; memory card restored. A full replay takes 136 s.
- Windows (`battle/windows.sh`): w1 9300-9420 cavalry gallop, w2 11220-11340 marching formations, w3 21480-21600
  close running soldiers, w4 24840-24960 mounted officers in the clash. About 16,000 draws per frame in w1.
- `battle/trim.py` (drops geometry packets before a window): pictures pixel-identical to the full trace (232 checked).
- **Frame splitting fixed in `blend.py`** (verified): battles split some game frames over two VBlanks; frames are now
  cut at the game's frame-start packet. Council: same 197 frames; tests 23/23. Old file: `blend_v6_figure.py`.
- `battle/run.sh` makes mid, truth, reject+figure and reject+hold per window (`<w>/r_*`).
- **Fault in blend-all, seen on a still (w1, picture 9364):** the galloping white horse's legs break into pieces;
  real N-1 and N are whole. Cause not examined. Rest of that picture and one each of w2, w3 look clean in small view.
- Rejection fires on many groups in every sampled w1 frame (measured before the split fix; re-measure).

### User on the blend-all videos: "flickering in background soldiers"
- Cause (verified on w1 frame 9360): look-alike draws are paired with a soldier 30-50 px away (typical motion 3 px),
  so the in-between shows soldiers that are in neither real picture. Taking cheapest pairs first removed only ~25%
  (`battle/match_try.py`).
- Fix under test: `blend.py ... mid agree` re-pairs (or leaves unblended) draws moving over 16 px unlike their screen
  neighbours; default behaviour unchanged, tests 23/23, no test of its own yet. `battle/run_agree.sh`, w1 and w3.
  **Not yet verified by picture or by the user.**
- **User's eye test of blend-all (2026-12-04): fails in battle.** Flicker in all four windows: w1 both speeds;
  w2 both speeds (formation horses and soldiers); w3 and w4 at normal speed in distant soldiers, their slow versions
  look OK. `agree` renders for w2 and w4 added.
- `agree` on w1 and w3: stray patch pixels per in-between (`battle/ghostpix.py`, median / worst) w1 496/1617 ->
  106/1044, w3 886/5740 -> 552/2934. The extra soldier at w1 9362-9366 is gone on crops (checked). Draws left
  unpaired by the check: about 300-400 per frame (they stay at 30). Videos `battle/videos/w{1,3}-fix-*.mp4` sent;
  **waiting for the user's eye test.** Stray patches remain, so some flicker is expected.

### Broken horse legs (user: broken in both blend-all and `agree`) and block-specific order pairing
- Cause (verified, white horse, w1 frame 9362; `battle/horse2.py`): one block of 115 draws, 111+ in the same order in
  both frames. Of 32 lower-body/leg draws the matcher paired 18 right, refused 11 although the true piece exists (9 by
  the depth/shape check) and paired 3 wrongly. None moved over 96 px.
- Order pairing everywhere gives whole legs but damages the rest (stray patches median 1322 vs `agree` 106).
- Experiment in `battle/blend_order.py` (copy; `blend.py` unchanged by it), `battle/run_order.sh`: after `agree`, a
  block may be completed by order only if its draw list lines up, pairs are near, and order agrees with the matcher on
  80%+ of its pairs; a draw must move like its neighbours, or belong to a cluster that touches the accepted body with
  no contradicted shared corner. Everything else keeps the matcher's result.
- The 8 draws refused by the first version: their 30 shared-corner links are all preserved in the previous frame
  (`battle/horse4.py`); with the cluster rule all 32 leg draws equal the order pairing.
- Cracks (shared corners coming apart over 2 px, sampled frames, `battle/cracks.py`), `agree` -> block order:
  w1 7746 -> 6942, w2 528 -> 528, w3 3263 -> 1881, w4 11773 -> 11248. No draw is paired outside its draw state.
- User's eye test (2026-12-05): legs fixed, distant flicker remains; verdict table in the Handover.
- User's requirements: never force order pairing (fall back to the matcher); do not judge by the horse alone.

## Known limits
- Two vertex packet forms (A+D, REGLIST; about 4,000 writes) are not parsed and stay at 30.
- Greedy matching; held next to blended can crack; identical soldiers cannot be told apart reliably.
- Python proof: nothing is known about real-time cost.
- Codex has twice wrongly claimed the packed vertex decoding is wrong (it is right: X 0-15, Y 32-47, Z+fraction 64-91).

## Research: N64 recomps
`interpolation-n64-research.md` (2026-12-05, research only): RT64, MM, OoT and Conker all blend matrices and re-run the vertex transform, with GPU clipping in homogeneous space; none moves finished screen vertices.
For Kessen II it ranks first a camera-only replay of the VU1 input with a blended VU1 address-0 camera block (no identity needed; avoids the 4096 px problem), then cut/spawn safeguards, then homogeneous clipping of GS records.
The report gives licences (RT64 and Conker MIT, MM and OoT GPL v3, AI contributions refused) and commit-pinned source links; nothing tested.

## R3 null-sink run set: design and limits (written 2026-12-07, BEFORE implementation and runs)
User: "Approved run set. 25ms approved" (about 5 runs of 9 minutes, hands off; a display delay of about one game frame,
about 25 ms, is accepted).

**Switch** `K2_FIG_NULLSINK=1` (needs delay + helper; off by default; throwaway diagnostic, not Codex-reviewed: Codex is
over its limit). The patched t = 0.5 replay is the frame's only replay (no original replay, no control arms); kicks are
only copied into the replay engine (null sink). No patch (cut / no camera, or helper late) = nothing replayed.
`K2_FIG_NULLSINK_WAIT_MS` = busy-wait after the replay, ended by a stop request (stand-in for GS cost; real GS work
would be spread over the kicks).

**Runs** (route of L4, 500 s each): N0 wait 0 (+ kick dump), N2, N4, N8 (wait 2/4/8 ms), NC (wait 4 ms, game limited to
8 logical CPUs; CPU boost is NOT changed: no system setting is touched).

**Primary number:** on-time share = candidates whose patched replay (incl. wait) completed before the middle vsync
(framefit.py's model of it), over all candidates the helper's own record marks as having a blend (late, stale, stopped
and lost count as misses). **Bar, applied to N0 and N4:** >= 90% option A viable; < 70% change the architecture;
between: report, no decision. N2, N8 and NC are reported (where the share falls), no bar.
**Validity:** state hash differ 0, loads refused 0, not turned off, replay on course and on the same path.
**Report only:** done vs stopped by send size; game-thread wait p99 (earlier runs 11.8 ms; cross-session, weak).
**Kick dump (N0):** up to 12 frames, each with N's own kicks, the t = 0.5 patch, the t = 0 patch (partner pose) and
N+1's own kicks, for the offline vertex-betweenness test. Those frames ignore stops, are marked status 7 and are excluded
from the share. Game data: stays in `work/`.

### Null-sink runs, results (2026-12-07; N0, N4, N8, NC; N2 dropped)
First N0 launch crashed at shutdown (diagnostic divide by zero with kick hashing nearly off; fixed) and gave no data, so
the 2 ms run was dropped to stay at 5 launches. All four: state hash differ 0, loads refused 0, card restored.

| run | wait | path | on time, as predeclared | on time without "nothing written" frames (post hoc) |
|---|---|---|---|---|
| N0 | 0 | full | 83.3% (8889/10672) | 94.7% |
| N4 | 4 ms | full | 69.8% (7455/10688) | 79.3% |
| N8 | 8 ms | full | 28.8% | 32.8% |
| NC | 4 ms, 8 logical CPUs | **light** | 79.3% (not comparable) | - |

- **The predeclared denominator was wrong:** the helper's record stores only "cut", and about 1,287 frames per run (26
  stretches of up to 266) were not cuts but had nothing written, so the runtime replayed nothing. As written: N0 "report,
  no decision", N4 under the 70% bar (by 0.2). Without them: N0 over 90%, N4 between. **Not decided either way**; the
  limit is not restated after the fact.
- **NC fails validity** (took the light path: efevt16 never loaded, no 9-11 MB sends). No strain result.
- Misses are the big sends: at N0 every 10-11 MB send was stopped; at N4 most over 8 MB.
- The wait that matters is the real GS cost. Live PATH1 hand-over per send on the worker (waitsplit gif_ns) is the best
  proxy so far (see below); a second GS context's cost is not measured.
- Game-thread wait p99 12.4 / 12.3 / 11.9 / 11.3 ms (earlier runs 11.8): no visible change (cross-session).

### Offline vertex test: limits (written before looking at the dump)
12 dumped frames; screen XY from the XYZ registers of the kicks. A = N's own, M = t 0.5, B = t 0 (partner pose),
C = N+1's own. A, M, B share geometry, so vertices correspond when the kick sizes match.
- **Positive control:** of C's vertices with no A vertex within 1 px (they moved), at least 50% have a B vertex within
  1 px (median over frames). Fails = the test says nothing about the blend.
- **Betweenness:** of vertices with 2 px < |A-B| < 200 px, at least 95% have M within max(1 px, 25% of |A-B|) of the
  midpoint of A and B (pooled). Screen-space midpoint is an approximation under perspective.

Live PATH1 hand-over on the worker for sends following a replay: 4.45 ms (N0), 4.31 ms (N4); the 2.78 ms of L4 is over
all sends. So a 4 ms wait is about what a same-thread replay render would cost, not a pessimistic case (hypothesis for a
second GS context: includes back-pressure of the live one).

### Offline vertex test, result (`work/stage5/vertexfit.py`, N0's dump)
- Positive control median **78.4%** (needs 50): pass. Betweenness **99.79%** of 167,993 moved vertices (needs 95): pass.
- **The totals hide three frames** (seq 7601, 9122, 12871): N+1's vertices moved (2,500 to 11,700) but the t = 0 patch
  reproduces 0 to 1% of them, so that motion is not in the patched matrices/camera and would stay at 30. 4 frames had no
  motion; 5 reproduce N+1 well (77 to 93%); 1 (11298) differs by one kick and is not comparable. Cause not examined.

### Where this leaves R3 (2026-12-07)
- Blend correctness of what is patched: shown (screen space). Not shown: how it looks.
- Timing with the replay's GS work on the worker: not shown to meet the bar (N4 69.8% as predeclared, 79.3% post hoc).
- Untested idea: keep the worker to the VU1 replay (N0: 83 / 95%) and hand the copied kicks to the second GS context
  on its own thread. No strain result (NC invalid). No renderer started.

### Missed motion, examined (2026-12-07, offline; `work/stage5/missed.py`) - corrects the bullet above
On screen (640x448 around 2048,2048; offset assumed, not read) the three frames barely moved: seq 7601 502 vertices
(2.0%), 9122 70 (0.3%), 12871 50 (0.1%); the thousands counted before were mostly off screen. The patch reproduces 7%,
64% and 2% of those. Screenshots about 2 s away show a still-camera officer close-up (255.8 s) and a high battle overview
(431.1 s). The sparse moved points are not identified (guess: particles or sprites whose motion is in vertex data). In the
five frames with real on-screen motion (3 to 35% of vertices) the patch reproduces 92 to 99%.

### Drawing off the worker: two facts that change the idea (read from source)
- `kzgsGifTransfer` only copies into a command ring (`external/kzgs/src/kzgs.cpp:1009`): drawing is already on the GS
  thread. The 4.4 ms per send is the hand-over itself (not split further).
- PCSX2's GS here is one global instance (`g_gs_renderer`, `g_gs_device`): a "second GS context" is not available
  in process. An in-between must go through the same GS, with its registers and buffers kept apart.

### Picture test on the live drawing order: design and bars (2026-12-07, written before rendering; user: heavy scenes
may stay at 30, "test the picture first")
Offline, no launch: T5's `full/orig.trace` and `inter.trace` (692 battle frames; kicks + PATH2 + the per-frame set-up)
re-ordered. A = T5's replayed frame, mid = its patched replay (4-vsync blend, stricter than shipping), M, P = the two
frames after A. 10 centers spread over the upper half of motion; 8 warm-up frames before A.
- Trace X: warm, mid, A, M, P, **mid again** (late), P+1. Trace Y: warm, A, M, P, **A again** (late), P+1.
- **Identity control:** late A equals first A: <= 0.1% pixels differ in every center, else the late draw is not sound.
- **Late mid:** late mid vs mid drawn at A's time: < 1% pixels differ in at least 9 of 10 centers.
- **No damage:** P+1 in X and in Y: <= 0.1% pixels differ in every center.
- Then the user's eye on a sheet. Renderers: software (exact) and D3D11 hardware at 2x, both judged.
- **Not covered:** anything absent from this log (HUD textures; the HUD draws are in it, see "Data path"; PATH3 beyond the
  per-frame set-up), a display buffer choice, readback/present, effects that sample the previous frame.

**Extension (written before it ran): the same late draw on the full recording**, which has every GIF path and the HUD
(`battle/w1-w3/trim.trace`). Every 8th game frame k is drawn again, with its own packets, after k+2. Bars: late k equals
first k, <= 0.1% pixels in every case; frames k+3 to k+7 equal the unmodified render, <= 0.1%. It tests late drawing
only (no blend: this recording has no VU1 input).

### Picture test, result (offline drawing approximation only; limits in "Data path" below) (2026-12-07; `work/stage5/pictest.py`, `pictest_neg.py`, `hudtest.py`): PASS on every bar
| | software GS | D3D11 2x |
|---|---|---|
| identity: late A = first A | 10/10 (0 pixels differ) | 10/10 |
| late mid = mid at A's time | 10/10 (0) | 10/10 |
| frame after unchanged | 10/10 (0) | 10/10 |
- Full recording, software: w1 (cutscene gallop, no HUD) 7/7 and w2 (battle with HUD) 6/6, identity and frames
  k+3..k+7 all 0 pixels. w3/w4 not run.
- The comparison can fail: late A without its PATH2 data differs in 94.8% of pixels. Dropping the per-frame set-up/clear
  changed nothing, so that control showed nothing.
- The mid is a different picture from A (66-92% of pixels) and closer to the next frame (mean difference 1.6-3.8 vs
  4.9-6.1 for holding A). Sheet `work/stage5/pictest/inbetween-sheet.png`: looks correct to me; the user's eye is open.
- **Corrected (twice; Opus audit 2026-12-07):** earlier text said each frame carries what it needs, then that uploads
  were identical two frames later. Image payloads were; destinations were not in center 385 (6 of 74 transfers moved in
  M and P). A late frame re-sends its own scene textures, so per-frame uploads could not fail the identity. Resident textures are
  absent from these traces: the minimap draws, but the banner, strength bar and button hints do not, in either arm.
  Nothing is shown about those.
- **Open (inferred; the test used one buffer and could not show it):** drawn one game frame late, the in-between of N
  would land in a buffer that has already received N+2. The live design therefore draws it at N's middle vsync ("Frame
  timeline the design rests on"), after N's flip and before N+2's stream: no display delay.
- Not covered: a blended picture in a HUD scene; scene or texture changes; effects not in these scenes; the upscaled
  image (the D3D11 2x run was compared after readback to 640x448 GS memory); PCRTC, widescreen, readback, present.

### Data path of the picture test (traced 2026-12-07 at the user's request; `work/stage5/trace/`)
1. **Capture:** 692 single frames (not pairs), one session the user played, Chang Ban Po, mostly the formation view.
   Throwaway logger build (`work/drawlist/idlog.patch`), VU1 inline (live uses the worker thread): sends, VU1 memory at
   the start, kicks, non-PATH1 packets. No GS memory, privileged (display) registers or FBRST (ordinary GS
   register writes are in the packets). Offline replay of the input is
   byte-identical on all 692 (T4). Logging slowed the game: 133 triples had even 2-vsync steps; the picture test took
   10 spread over the upper half by motion. Each mid blends over 4 vsyncs (live design: 2).
2. **State:** geometry and PATH2 uploads are the frame's own. The per-frame set-up and clear (22 PATH3 packets) come from
   another recording (`battle_tail.trace`), forced to one buffer; privileged registers are zeros; GS memory is empty plus
   8 warm-up frames. The runtime replay holds no PATH3 either: it must issue the set-up and clear itself.
3. **Textures:** scene textures are re-sent each frame (one frame tested: cold GS equals 8 warm-up frames of this log,
   neither holding HUD textures); A w2 frame
   rendered cold differs from the in-sequence render in 8.4% of pixels, so some resident GS state is needed (measured);
   that it is HUD textures is inferred. One upload re-layout was crossed (center 385) and passed;
   resident-texture changes were never crossed, and w1/w2 were not checked for changes.
4. **HUD:** the captured frame does contain the HUD draws: on GS memory borrowed from the full recording (w2 history) the
   banner, strength bar and button hints appear (`trace/hudstate.png`). The capture alone cannot reproduce it.
5. **Presentation:** live = GS thread, two alternating buffers, PCRTC with real display registers, scaled readback to the
   window, droppable presents. Offline = one buffer, GS memory decoded at 640x448. An approximation of drawing, not of
   presentation. Widescreen and aspect not exercised. The window loop runs on its own 60 Hz host timer, not
   locked to guest vsyncs, so a presented in-between can be replaced before the window reads it, or be held unevenly.

## Live prototype (2026-12-07; experimental switch `K2_FIG_PRESENT=1`, off by default)
- Code: `app/fig_present.cpp/.h`, `publishMid` in `vu1_microvu.cpp`, two hooks in `gs_pcsx2.cpp`. Needs
  `PS2X_VU1_THREAD=1 K2_FIG_INTERP=replay-shadow K2_FIG_SHADOW_EVERY=1 K2_FIG_SHADOW_DELAY=1 K2_FIG_HELPER=1`.
- Real frames are presented as before. One vsync after N's flip: N's saved set-up and clear plus the t = 0.5 replay's
  packets are drawn into N's buffer and presented. No added delay (the approved 25 ms is not used). Skipped (the 30 fps
  picture stays) when the in-between is late or for another frame, live work has started, or no set-up is saved.
- First design (one frame late) was wrong: it would have shown N+2's buffer as N. Found by the Sonnet challenger before
  any run.
- Missing on purpose: no GS state push/pop, no texture tracking, no hold rules for cuts or bad pairs.
- Expect possible picture faults (Opus review): N's textures/CLUT/registers are left in the GS for N+2; N's PATH3
  packets are all drawn before the figures (an overlay sent later live would sit under them). Z: T5 saw the set-up clear it.
- **First run, criteria fixed before it:** (1) no crash or hang and the route stays on course; (2) `[figpresent]` shows
  in-betweens presented on at least half the flips in some 5 s battle stretch; (3) guest VBlanks/s and underruns no worse
  than the usual 30 fps run by eye of the perf lines; (4) the user's eye on smoothness and picture faults. (3) is a rough
  check without a paired control. If (2) fails, the held counters name why.

### First live run (P1, 2026-12-07 05:04, exe 04:52:44, af778c6; log `work/int-runP1.log`)
- (1) pass: exit 0, `oncourse.py` PASS (full path), memory card restored. State hash differ 0.
- (2) pass: in many 5 s battle stretches an in-between was shown on all 150 of 150 flips. Whole run: 8,061 of 14,975
  flips (menus and loading have none).
- (3) pass: guest VBlanks/s median 60.0, min 59.8, 0 audio underruns, 0 dropped; same as J1 and F2 (feature off, older
  exe, not a paired control). Injection at most about 2 ms.
- (4) user, watching about 5 minutes: "everything looks good", battle "smoother. maybe one or two really light
  stutters but the emulator had that too i believe." (The emulator comparison is their recollection, not measured.)
- Held: "no in-between" (late or none; includes menus) 6,324; "wrong frame" (late one found at the next frame) 432 and
  "next frame already started" 104, clustered in some stretches (vsync about 21,600-24,000 and 28,200-29,400); 5
  presents dropped by a busy GS. In those stretches the picture alternates between 60 and 30; whether that is the light
  stutters is a guess (not matched in time).
- Not shown: what reaches the monitor (the window loop is not locked to guest vsyncs), any other scene or route, a long
  session, Codex review (limit resets Dec 23).

### Fallback stretches: P2 (written before the run)
- Seen in P1: the worker claimed the helper's result once and dropped the frame when it was not ready (`late 3055` of
  14,970). Change (K2_FIG_PRESENT only): it waits for that pair while idle, at most 12 ms, ended by a stop.
- Also measured (`[figlate]`): for each missed middle vsync, was the in-between ready before the next live packet.
- Pass: `late` below 1,000; in-betweens shown above P1's 8,061; guest VBlanks/s median 60, no underruns; on course.
- Next step rule: if 50% or more of the remaining misses were "ready before the next frame drew", present them late (at
  that first packet); otherwise leave timing alone.
- **Result (P2, exe 05:16:21; `work/int-runP2.log`): pass, small gain.** On course; median 60.0 VBlanks/s, 0 underruns.
  Helper `late` 3,055 -> 0, but most of those frames had nothing to blend anyway (`no blend` 2,623 -> 5,565).
  In-betweens shown 8,061 -> 8,406. State hash differ 0; stop latency max 2.0 ms.
- Of 9,402 frames with a patch, 8,406 were shown (89%); 325 replays were stopped by the next send.
- **Late presentation: no.** Only 23 of 6,469 misses were ready before the next frame drew (587 ready after, the rest
  not ready); the next frame starts about 0.06 ms after the middle vsync. An in-between must be ready by that vsync. (Sonnet review:
  the probe can only over-count the 23, so the answer stands.)
- Left: replays too slow for the window (heavy frames; the user accepted 30 fps there). The `no blend` frames (cuts,
  nothing paired; menus and loading among them) are not broken down by scene.

## Next-step plan (2026-12-07: Fable review, Sonnet web research, Opus plan; not started, user to decide)
1. **What reaches the screen** (1 launch, no code): the P2 route with `PS2X_PRESENT_NEW_ONLY=1` added. Pass, fixed now:
   in 5 s battle stretches with at least 140 of 150 in-betweens, `[present]` new_fps median >= 55 and `over_42ms` 0; on
   course, 60 VBlanks/s, 0 underruns. User watches for tearing and stutter.
2. **Misses by scene** (offline, P1/P2 logs). Go to 3 only if 60/30 alternation is >= 10% of battle time.
3. **Hysteresis** (`fig_present.cpp` only, own switch): simulate first (>= 50% fewer switches, <= 5% fewer
   in-betweens), then an eye A/B (2 launches).
4. **Before calling it done:** strain run, a second battle route, a HUD/texture-change scene (3 launches), Codex review.
- Skipped: size gate, GIF hand-over split, game-thread re-profile, deterministic replay, paraLLEl-GS, vertex matching.
- Research: nothing found for Kessen. `vs-sr-dev/pc-dynastywarriors2` (symbols) and `TheSlackbringer/dw5xl-recomp`
  (GPL-3.0, PS2Recomp) are the nearest Koei projects; nothing taken.

### Step 1 result: S1 (2026-12-07 06:03): failed on one line
- On course, median 60.0 VBlanks/s, 0 underruns. 31 stretches with >= 140 of 150 in-betweens: new_fps median 58.6
  (pass, >= 55; min 46.0). `over_42ms` 44 in total, only 2 stretches at 0 (**fail**, line was 0).
- About one long gap per 5 s also in stretches without in-betweens; the run takes a screenshot every 5 s. Suspected
  cause (not shown). S2 = the same run with no periodic screenshots, same pass line.
- **S2 (06:11, no periodic screenshots): still fails that line.** Good stretches (31): new_fps median 59.1, min 46.0;
  `over_42ms` 21 in total, 19 stretches at 0. Screenshots explain about half the gaps; the rest are unexplained
  (no feature-off control with present-new-only). User's eye for stutter and tearing: open (after 14:00 EST).

### Step 2 and 3 result: S3 (06:21, exe 06:21:51; per-frame `[figseq]`; `work/stage5/alt.py`)
- Step 2 could not run from old logs (`drop_mid` is not about in-betweens), so S3 recorded each frame's outcome.
- Battle (first to last in-between) 10,482 frames: 8,508 shown, 1,596 none ready (includes nothing to blend),
  253 late one from the frame before, 94 next frame already drawing, 31 other.
- 1 s windows: 192 all 60, 29 all 30, **128 of 349 mixed (36.7%, above the 10% line)**. Miss runs: 317 single frames,
  30 of 2-3, 21 of 4-29, 19 of 30 or more.
- **Step 3's rule fails its simulation:** switches 774 -> 239 (pass), shown 8,508 -> 7,388, 13% fewer (**fail**, limit 5%).
  Not built, not re-tuned: most misses are single frames, which a hold-at-30 rule can only remove by giving up many
  good ones. Open: why single frames miss (nothing to blend or replay late).

### Why single frames miss: S4 (06:39, exe 06:39:13; `work/stage5/why.py`)
- On course, median 60.0 VBlanks/s, 0 underruns. **The 365 single misses: 304 finished too late, 61 the next frame was
  already drawing. None is a camera cut or "nothing to blend".** Runs of 2-3: mostly late too (79 of 95 frames).
- Long runs (30+) are mostly "nothing to blend" (1,149 of 1,565 frames), which timing cannot change.
- So alternation is a lateness problem. How many ms late is not measured; neither is which part of the chain to cut
  (helper scan/pair/patch, then the replay).

### How late: S5 (written before the run; `work/stage5/ms.py`)
For each late in-between, ms from its middle vsync to publish. Reading, fixed now: if half or more of the single late
ones are within 3 ms, speeding the helper's preparation (3.6 ms mean) could recover them; if the median is over 8 ms,
no cheap fix.

**S4's breakdown and S5 are invalid (found by S5):** the reason log was one frame off (a miss got the next frame's
reason), so S5 showed every single "late" in-between published before its vsync. S4's "single misses are lateness"
is withdrawn. S3's alternation numbers do not use reasons and stand. S6 = fixed log, same reading rule, plus a check
that late values are positive.

### How late, corrected: S6 (06:59 build; check PASS)
- On course, median 60.0 VBlanks/s, 0 underruns. Late values positive (1 of 283 singles at or below 0).
- **418 single misses: 283 finished late, 103 next frame already drawing, 23 replay stopped, 9 camera cut.**
- **Late singles: median 0.86 ms, 90th percentile 2.4 ms; 279 of 283 within 3 ms.** All late: median 1.4 ms,
  591 of 712 within 3 ms. By the rule written before S5, shortening the preparation could recover them.
- Long runs (30+): mostly nothing to blend (1,162 of 1,521 frames).
- Independent check (Opus, 2026-12-07): the f-3 fix and every other index are right; S3 and the failed smoothing rule
  stand. Limits: "no late presentation" holds only for the rule tested (inject at the first live packet, which probably
  does not draw N's buffer); a newer in-between can replace one still wanted (shows as late with a value <= 0); "?" lumps
  held, lost and refused candidates. Codex: unavailable until Dec 23 (brief saved, `work/stage5/codex-present.md`).


### Where the lateness comes from (offline, N0 frame log; `work/stage5/chain.py`)
- **Correction:** S5's reading rule assumed a faster helper could recover late in-betweens. It cannot: in 9,070 replayed
  frames the helper never held up the replay start (it runs beside the next frame's live VU1 work and ends first).
- Chain from the next frame's push to replay end: live send mean 15.2 ms, then the replay 8.3 ms, total 23.5 (slowest
  10%: 19.3 + 10.6 = 30.1). So a 1-3 ms gain has to come from the replay itself or from the order of work.
- Limit: N0 is the null-sink build without the presenter; S6's helper counters (late 0, claim margin 6.7 ms) agree.
- Not measured: where the replay's 8 ms go.

### Where the replay's time goes, and the cheap cut (2026-12-07, offline)
- Stage 4 T4 had the split: replay 7.75-8.17 ms = VIF1 3.59-3.66 + VU1 3.89-4.32 + diverted kicks 0.23-0.25.
- UNPACK mix, 200 battle sends of `work/figcap/live.log.bin` (`work/stage5/unpackhist.py`): V3-32 33%, V2-32 23%,
  V4-8 21% of vectors, all through `Engine::unpack`'s per-component loop; V4-32 (memcpy) 20%; none masked or in a mode.
- `work/stage5/unpackbench` (100 sends, UNPACKs only): current loop 2.55-2.60 ms per send, per-format copies for those
  three 0.39-0.40 ms, VU1 data memory identical. **About 2.2 ms per replay**, not yet built into the game.
- Estimate only: S6's late singles were median 0.86 ms, p90 2.4 ms late, so most of them should become on time.
- The live path (`processVIF1Data` in the fork) may have the same kind of loop (36% of the live stream is unpack): not
  checked.

### Per-format unpack in the replay: built (exe 07:39:10), not yet run
- `Engine::unpack` (`app/fig_replay.cpp`): direct stores for V3-32, V2-32, V4-8. Replay only; the live path is untouched.
- `work/stage5/unpackbench/difftest.py` (HEAD's function against the new one): 3,000,000 random cases identical, 320,857
  on the new paths; a planted fault (16-byte V3-32 store) is caught. Sonnet review: no findings. Codex: after Dec 23.
- Run S7, limits written before it: on course, 60 VBlanks/s, 0 underruns; late single misses (`work/stage5/why.py`,
  S6: 283) at most 140. More than 140 = the estimate was wrong.

**S7 result (2026-12-07, one run, same route, path "full" like S6): PASS.** 60.0 VBlanks/s, 0 underruns, 0 dropped.
Late single misses 283 -> 90 (limit 140); all late 712 -> 117; all single misses 418 -> 222 (now mostly "next frame
already drawing", 117). Mean replay 9.7 -> 7.4 ms (offline prediction: 2.2 less). In-betweens shown 8,049 (by flip
14,973) -> 8,771 (by flip 14,824). Compared with an earlier run, not ABBA. Not judged by eye.

## Volley and special attacks: measurement and team meeting (2026-12-07)
User's goal: in-betweens in the special-attack scenes (volley, lightning, meteor ...) eventually. Fallback first: tag
`fallback-2026-12-07` (both repos, local), copy in `out/fallback-2026-12-07`. Runs V1 (light path, no volley), V2 (full).
- Volley, 10-11 MB sends (`work/stage5/volley.py`): live 23.8 ms, replay 12.2 (only the 62 of 327 that finished), helper
  11.4, chain 35.6; 264 replays stopped. Game 30 fps, 60 VBlanks/s, 0 underruns. Only the volley is measured.
- Kill test 1 (`work/stage5/volleyfit.py`, per frame, own deadline, second engine, no slowdown): ready p50 12.2, deadline
  p50 30.3 ms; fit 100% at 12.2 ms replay, 97% at 14.2, 93% at 15.2. (L3's 25.8 ms deadline was not this population.)
- Fable: two GS instances no (singletons) and not needed; sharing GS textures no; two VU1 engines in one image no, a
  second kzvu DLL probably yes (inferred). Opus: DLL feasible, C function table, own thread, 2-4 days; the GS painting
  both pictures at volley load is unmeasured (V2 skipped_busy 6 of 36,000, but the volley had no in-betweens).
- Groq, OpenRouter: feasible with the contention risk. Rejected: OpenRouter's "start the helper earlier" (it needs frame
  N+1's data). Codex unavailable until Dec 23.
- Plan, not approved: (1) offline harness, static kzvu + DLL kzvu on two threads over `work/figcap/live.log.bin`: same
  output as one engine, and the slowdown (stop if live-like work slows over 5% or volley fit under 70%); (2) only then
  the game build, with GS busy skips read at the volley. Alternative/extra: faster unpack on the live path.

### Plan step 1: two engines offline, PASS (2026-12-07, `work/stage5/twin`)
`twin.exe` (static kzvu) + `twin_engine.dll` (the same replayer with its own kzvu) on two threads, 38 battle frames of
`work/figcap/live.log.bin`, 30 back-to-back replays each, ABBA, unpinned.
- Output: 0 kick mismatches against the log in every replay of both engines.
- Median replay solo 6.90 / 6.91 ms; side by side 6.96, 6.94 (exe) and 6.90, 6.90 (dll): under 1% slower (limit 5%).
  Wall time solo 9.4 s, both 9.6 s (they overlapped). Control: both forced onto one core 12.6 / 12.9 ms, wall 16.6 s.
- Not covered: the game's other threads (EE, GS), volley-size sends (these are 4.5-6.1 MB), the GS painting both
  pictures, and a DLL boundary the game's own code would call through (the harness has the whole replayer inside).

## Cutscene shots held at 30 (2026-12-10, open)
- User's play log 07:28 (`work/playlog/`): real-time cutscene near the `efevt18.bin` load; whole shots show `w`
  (nothing to blend) in `[figseq]` between shots that interpolate. `w` = camera not cut but no matrix written, and
  then the camera blend is thrown away too (`fig_engine2.cpp`). Cause not yet known: unrecognised models, or no figures.
- Diagnostic (uncommitted, off by default): `K2_FIG_NONE_DIR=<folder>` prints `[fignone]` and keeps the newest 80
  samples of the two sends (`app/fig_helper.cpp`). Needs Codex/stand-in review only if kept.
- Next: the user's one recorded run, `work/play-cutscene.ps1` -> `work/sessions/cutscene-<time>/`.
- 2026-12-10 update: the user's complaint in cutscenes is also/mainly **sound blips** (most cutscenes). Recorded run
  `cutscene-20261210-081631` skipped no shot; `audio_dropped_frames` +24157 (war council load) and +22333 (movie end ->
  battle load), the same sizes as the morning session (+23795, +22337). Next: the user listens with
  `PS2X_AUDIO_NODROP=1` (`docs/plan.md` "Audio ring: dropped frames").
- 2026-12-10 08:25: with `PS2X_AUDIO_NODROP=1` the user still hears blips; that run had 0 discards and 0 underruns in all
  24 windows, so the ring is not the cause. Next: user listens with `--spu2 toolkit` and `PS2X_AUDIO_CAPTURE`
  (`work/cutscene/blips-standard.wav`, game audio: local only); then analyse the capture for gaps.
- 2026-12-10 **blips found** (`work/cutscene/gaps.py` on the toolkit-SPU2 capture): six 81.3 ms runs of exact zeros at
  105.3-155.3 s, inside movie 1246683; user counted 5-6. Same blips with both SPU2 engines, so the mix itself has them.
  Measured: IOP interpreter at 37.07-37.21 MHz while EE/8 = 36.86 (+0.6-0.9%), SPU2 output 48,425/s in the movie.
  Inferred: the sound chip consumes the movie stream faster than it is fed. Candidates for the extra cycles: nested
  waits (`handleRpc` etc.) and per-call slice overshoot; neither measured. Proposed fix (fork `iop_emulator.cpp`):
  `runEeCycles` runs toward a cumulative EE-granted target, so extra cycles are paid back. Timing change: review.
- 2026-12-10 Fable challenge (accepted): direction probably right, not proven; measure before changing timing. Gaps sit
  on one 81.36 ms chunk grid (spacings 143, 7, 152, 154, 158, 118 chunks). Open: the 60 s before the first gap needs
  more head start than the game's buffer is thought to hold; a refused/lost chunk would look the same.
  Plan: run 1 = old behaviour with (a) an IOP debt counter (`totalCycles` - granted, split by source) in `[perf:iop]`,
  (b) `PS2X_MPEG_AUDIO_LOG` with its 600-line cap raised. Run 2 only if debt tracks the drift and no refusals: payback
  behind an env switch, off by default, capped at 12-25% of each grant, debt clamped. Pass: movie `audio_rate`
  48,048 +-20 and 0 in-movie gaps (`work/cutscene/gaps.py`). Fallback: repay SPU2 time only. Then hang replay batch.
  Audio buffer: host ring and delaying the mix cannot remove zeros already in the mix; a larger game buffer postpones.
- 2026-12-10 two replays of `cutscene-20261210-081631` (`work/replay-blips.sh`, toolkit SPU2, same scene sequence):
  - payback off: six 81 ms gaps in the movie (reproduced), IOP ahead +47 ms per 5 s (0.94%), 1.37 s by the end;
    only 0.08 s from outside waits and 4 ms from RPC waits, so the source is elsewhere (not isolated). 1606 audio
    packets, 0 refusals. SPU2 48,420-48,530/s.
  - `PS2X_IOP_PAYBACK=1`: 0 gaps in the movie, ahead 0.0 ms, IOP 36.86 MHz, SPU2 about 48,018/s, 0 refusals,
    0 underruns, 0 drops, nothing forgiven. The written limit 48,048 +-20 was missed: that expectation was wrong
    (IOP now equals EE/8, so about 48,000 is the correct rate). The 27 ms gap at 7 s is in both runs.
  - IOP tests pass with the switch on and off; ps2x_tests 565/565 (off). Open: user's ear test on PCSX2 SPU2,
    review (timing), hang replay batch, then default on.
  - Correction: with the switch ON `ps2_iop_emulator_tests` FAILS ("IOP time did not pass while a poll loop was
    skipped"; later assertions not reached). Likely: module loading runs the IOP outside any grant and payback takes it
    from the test's next grant (inferred, not checked). Settle before default on: count load time as granted, or not.
- 2026-12-10 08:52 user's player run, payback on, PCSX2 SPU2: "sounds better". ahead 0.0; two outside waits of about
  0.55 s (war council load, movie end -> battle), each 0.25 s repaid and about 0.3 s forgiven. Those points still
  discard about 0.48 s and now also underrun (+1/+2 at three points; no player run without payback had any). Proposal:
  repay only the small steady excess, not long outside waits (may also settle the emulator test), then listen again.
- 2026-12-10 Codex (`work/blips-codex.md`) and Opus on the adjustment. Source of the drift found (Opus, figure checked):
  `outside_instr` about 1.75M per 5 s in run1 = 0.95% of the IOP clock, the measured +0.94%: guest handlers run through
  `callFunction` (interrupts, callbacks, RPC bodies; assumes about 1 cycle per instruction). Agreed plan, not yet built:
  forgive all outside waits and module load (any length), keep handler time as debt; cap repayment near 2% of a grant
  (under the host ring's 5% correction) with a fractional carry; scoped guard for `inBorrow`; check `target - totalCycles`
  in `runCyclesBody` cannot wrap; emulator test stays as written, add one for handler time repaid.
- 2026-12-10 adjusted rule built (excuse only waits/loads past the running grant; repay at most 1/50). Codex review
  (`work/blips-review.md`): one defect (a wait inside a grant cancelled owed debt), fixed after replays run3-5 with
  the test tightened; its other points: a pre-existing callback-wait stall, log cost, test gaps. Re-review pending.
  IOP tests on/off and ps2x_tests 565/565 pass. Movie gaps (80 ms class): replay toolkit on 0, PCSX2 on 0, PCSX2
  off 6+ (run3-5, build before the review fix); opening movie, no input, PCSX2: on 0 (final build), off 9. No
  underruns in any run; load-point drops (about 3k/24k/22k frames) the same on and off. Open: user's ear test,
  hang batch, default on.
- Codex round 2 (`work/blips-review2.md`): fix correct, no new defect. Open: no unit test for a wait inside a grant with debt outstanding (needs a waiting-callback IRX); add before default on.
- 2026-12-10 committed, switch still off by default; the user's playthrough with it on is the ear test.
- 2026-12-10 payback on by default (user's decision, before the hang replay batch; `PS2X_IOP_PAYBACK=0` turns it off). A sound hang or lock-up in play: try 0 first. Still open: hang batch, ear test, the in-grant-wait unit test.
