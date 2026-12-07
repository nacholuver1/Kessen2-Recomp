# 30 Hz logic, 60 fps interpolated pictures: feasibility (2026-12-04)

**Current state and next steps: `interpolation-progress.md`.**

Assessment only. No game code changed, no game or emulator run, no new capture.

## Verdict
**Possible in principle, not proven.** Both candidate methods work on a copy of what the game already sends to be
drawn, so the simulation can stay at 30 Hz. Frame-to-frame matching looks good in the data we have. No in-between
picture has been produced yet, and the hardest case (a moving battle at the GS level) has no capture.

## Verified in code or documents
- The game's loop is gated at 2 VBlanks per frame; it builds into one of two 1.5 MB packet buffers while the other is
  sent (docs/plan.md "MTVU-style sync", Ghidra reading of 0x14D6E0).
- A VIF1 chain send is flattened into one self-contained byte block, REF data included
  (`ps2_memory.cpp`, chain walk about lines 1720-1900). With `PS2X_VU1_THREAD=1` that block goes whole to the worker
  (`app/vu1_microvu.cpp` `streamHook`). Source addresses and CALL targets are **not** kept in the block.
- Every GIF packet and VBlank passes through `app/gs_pcsx2.cpp` (`onGifPacket`, `onVsync`).
- The window loop can already present only changed pictures (`PS2X_PRESENT_NEW_ONLY`, `ps2_runtime.cpp`).
- Animation, cloth and timers are stepped by game code per frame (docs/plan.md "60 fps test"). Neither method below
  calls game code.

## Measured today on existing captures

### Two consecutive frame lists inside each battle save state (PCSX2, not the port)
`work/interp/lists2.py`, `match.py`, `match2.py` on `work/unused/p2s-{clash,resume,zoom}`. That the two buffers are
consecutive frames is inferred from the buffer swap and their near-equal content.

| | clash | resume | zoom |
|---|---|---|---|
| Top-level CALL draws in one list | 3255 | 7042 | 9910 |
| ... preceded by 4x4 matrix uploads | 2392 (73%) | 3069 (44%) | 2030 (20%) |
| ... on a CALL target the other list lacks | 13% | 29% | 48% |
| Same-order partner is also the closest matrix set | 89% | 93% | 91% |
| Position change, nearest one-to-one pairing: median / p99 (units) | 1.7 / 35 | 35 / 56 | 21 / 33 |

- About three quarters of matrices sit at a different RAM address in the other buffer: both frames' values coexist.
- **Order alone is not a safe identity**: pairing the k-th with the k-th gives jumps of thousands of units in some cases.
- Nearest pairing leaves no jump over 200 units, but it favours small jumps by construction. It does **not** prove the
  partner is the same soldier.
- The block at buffer offset of the camera (0x29946C) moved 33 and 29 units in resume and zoom, and 984 in clash.
  The clash value is unexplained.
- Counts are draws, not vertices. How much of the picture lacks a matrix is not measured.

### War council GS trace, vsyncs 1420-1818 (dolly, then a cut)
`work/interp/gsframes.py work/council.trace 1420 1818`
- Drawing arrives every second VBlank: 197 game frames, 196 pairs.
- 100% of vertices have a partner run with the same state and length (about 60,260 vertices a frame).
- Matched vertices move about 1 px (median); about 1% move more than 32 px (real motion or mismatches: not checked).
- The cut stands out: 99.5% move more than 32 px (vsync 1806). Draw structure alone does not detect it.
- Draws go to two frame buffers (FBP 0, 210), shown alternately. No texture base equals a drawn-to buffer base (a
  narrow check for feedback effects). About 84 texture uploads per game frame.
- This is an easy scene: same characters, fixed vertex count. It says nothing about battles.

## Candidate methods

| | A. Interpolate GS vertices | B. Interpolate matrices, run VIF1/VU1 again |
|---|---|---|
| Where | GIF packets, before the GS | the flattened VIF1 block |
| Needs | same draws in the same order | object identity (addresses, to be recorded), meaning of each upload |
| Covers | anything with stable structure, including CPU animation | only what has matrices (plus camera); the rest stays 30 |
| Weak spots | clipping, culling and sorting change vertex counts | VU1/VIF state when run twice; pictures and dust without matrices |
| Extra cost | vertex blend, second GS draw | second VIF1 + VU1 + GS pass |

- **Rejected: running game or render code twice** (it mutates state; no clean render-only path is known).
- **Repeating the last picture** gives 60 presents but no new motion. External frame generation already covers that.

### Cost (inferred from earlier measurements)
Slow battle frames spent about 14 ms on the VU1 worker (VIF ~5.2, VU1 ~5.3, GS hand-over ~3.6 ms; docs/plan.md). Method
B would roughly double that to about 28 of 33 ms, and the game thread already waits on the worker in those frames.
Method A avoids the VU1 part. GPU cost of a second draw is not measured for either.

### Latency
The in-between picture needs the next frame first: about **+17 ms** if both draws fit in time, about +33 ms if not.

### Drawing twice: what must be handled (assumed, none tested)
- The in-between must not damage the buffer on screen or the real frame: draw it, copy it out on the host, then draw
  the real frame, including its clears.
- Replay the whole stream in order, texture uploads included.
- The display swap is written by the VBlank handler from the game thread; its order against a held frame needs design.
- Field/half-line offsets in the in-between picture.
- Fall back to repeating on a cut, a changed structure or an unmatched draw.

## Assumptions still open
- Which uploads are object, bone, camera or light matrices; whether blending them element by element looks right.
- That unmatched CALL targets are per-frame built chains.
- Behaviour in the port's battles (all list data here is from PCSX2), movies, map and menus.
- That 2D and HUD draws can be left alone (held at 30).

## Codex's independent assessment (`work/interp/brief.md`, `codex-result.md`)
It saw our documents and source excerpts, not game data or these measurements.
- **Agrees:** no design is established; VIF1 level is plausible but needs state and matching work; GS-level packets carry
  no object identity; second draws have side effects; cuts must be rejected.
- **Differs:** it recommends repeating the last picture at 60. That does not meet the goal. It rates a game-level
  render-only path as the best in theory; I reject it for now, since none is known.
- **It could not know:** each save state holds two lists (it judged frame-to-frame matching untestable), and the council
  trace matches fully.

## Next step proposed (offline, needs your go-ahead)
Method A on the existing council trace: a script blends vertex positions of two consecutive frames into a modified
trace, and `kzgs_replay` renders the in-between. No game code, no capture.
- Pass: over the dolly, no torn or flying triangles by eye; unmatched or over-threshold vertices under 0.5%; the cut
  is rejected; text and HUD unchanged.
- Fail: visible breakage that a simple movement threshold cannot remove.

A pass proves the idea only for a calm 3D scene. A battle would need a new GS trace, which is a later, separate ask.

## Offline proof on the council trace (2026-12-04, method A)
Scripts in `work/interp/`: `blend.py`, `test_blend.py` (7 synthetic cases), `score.py`, `scan.py`, `video.py`;
`sh work/interp/run.sh` redoes everything (about 25 minutes, offline). No game code, game launch or new capture.

### Measured (final matcher: state, vertex count, texture coordinates, depth and shape check, corner-by-corner cost)
- 98.1% of vertices blended; 0.6% held as moved too far, 1.3% held without a partner. About 4,000 vertex writes in
  two packet forms (A+D, REGLIST) are not parsed and stay at 30 fps.
- Accuracy test (blend N-1 and N+1, compare with the real N): median 0.10% of pixels off by more than 24 of 255,
  against 4.71% for repeating the previous frame.
- Stray-patch scan: 1 of 196 in-between frames, 2 pixels (the first matcher: 43 frames).
- The camera cut is held.

### Not passed: a one-frame pose snap (picture 1806, just before the cut)
One character's head and headdress change orientation abruptly between two game frames. The in-between frame is
mangled: the headdress breaks up and the face shows through the hair. The whole-frame cut test does not see it (only
one object jumps) and **both picture checks missed it**; it was found by looking at the frame. Needs per-object
snap detection, which GS data does not give directly.

### Faults found and fixed on the way
Screen-filling polygon and floor patch (matches between unrelated draws: depth and shape check); a post losing its
shaft (faces with equal texture coordinates and centre: corner-by-corner cost).

### Limits (also from Codex's reviews, `codex2..5-result.md`)
Greedy matching can leave a draw without a partner; held and blended neighbours can crack; identical soldiers cannot be
told apart reliably; the picture checks miss plausible but wrong pairings; the Python script says nothing about the
speed a real-time version would need. Images sent to Codex: one frame sheet, with the user's OK (2026-12-04).

### Status
Convincing for the calm dolly by still frames and numbers, **user's eye test passed** (2026-12-04: motion looks natural).
The one-frame head fault above is still unfixed. Battles not tried; they need a new GS trace (ask first).
