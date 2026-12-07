# Second VU1 engine for in-betweens: plan (approved to build 2026-12-07)

## The user's conditions (binding)
1. The existing renderer stays completely untouched as the fallback.
2. The new path is off by default, behind its own experimental switch (`K2_FIG_ENGINE2=1`).
3. No changes to game timing, VBlank scheduling or simulation logic.
4. Watchdogs and counters for worker stalls, missed deadlines and synchronization waits.
5. Recorded volley-sized frames are tested before any live game integration.
6. Heavy scenes, special attacks and ordinary battles are compared against the existing renderer.
7. No silent fallback: every fallback is logged with when and why.
8. Fable does the reviewer role Codex has, until 2026-12-23.

## Shape
- `k2_engine2.dll`: `app/fig_replay.cpp` plus its own copy of kzvu, so none of its state is shared with the live engine.
  Called from one thread of its own. The GS renderer, `fig_worker_sync.h`, runtime headers and the game thread are not
  changed. With the switch off nothing loads and the code path is today's.

## Stages and limits (fixed before measuring)
1. Recorder `K2_FIG_SENDDUMP=<file>` (off by default; needs `K2_FIG_INTERP=replay-shadow`, `PS2X_VU1_THREAD=1`,
   `K2_FIG_SHADOW_DELAY=1`, `K2_FIG_HELPER=1`, `K2_FIG_PRESENT=1` or `K2_FIG_NULLSINK=1`, `K2_FIG_SHADOW_HASH_EVERY=1`;
   run type `W` of `work/stage5/run_int.sh`; the log must say `send dump armed` and no `NOT recording`): candidates of
   10 MB or more (VU1 state, send bytes, live kick hash), up to 60, written at exit. One game run (user approves).
2. Offline on those frames. Pass: both engines' unpatched replays match the live kick hash on every frame, and B's
   DIRECT blocks and packet order equal A's (the hash covers kicks only); side by side the median of each engine is no
   more than 5% slower than alone; helper-then-second-engine ends within 28 ms of the start (deadline p5 29.0) in at
   least 90% of consecutive frames that have something to blend (late or undrawn count as misses; at least 30 such
   frames), while the first engine works beside it. Any miss: stop and report. A pass is necessary, not sufficient: the
   test PC is otherwise idle.
3. Game integration behind the switch. Counters, printed with the other fig lines: second-engine jobs, done, stopped,
   missed deadline, longest job, time the game-side threads waited on it (must stay 0), watchdog trips (a job over
   50 ms, or no heartbeat for 1 s; the 50 ms is the patched replay alone, and the first 8 drawn in-betweens are exempt
   while programs compile). The output check runs after the picture is handed over, so the failing picture itself can be
   seen once. Fallback to today's path only on: DLL or init failure, refused state blob, output
   check failure, watchdog trip. Each writes one `[engine2] fallback` line (vsync, frame, reason) and the exit summary
   repeats it; a fallen-back run counts as a failed test.
4. Comparison runs, switch off and on (ABBA), each approved: ordinary battle (current route), volley (same route, full
   path), other special attacks (needs the user's recording). Pass: 60 VBlanks/s, 0 underruns, GS busy skips and
   game-thread wait no worse than off, more in-betweens in heavy scenes; then the user's eye.

Review (Fable, 2026-12-07): recorder, DLL and test, two rounds, no blocking findings. Stage 1 run: not done yet.

## Results
**Stage 1 (run W1, 2026-12-07 08:59):** 60 consecutive volley candidates (sends 14722-14781, over 10 MB), full path;
`work/stage5/int-runW1/sends.bin` (626 MB, game data, local).
**Stage 2 (`work/stage5/e2/e2test.exe`, same day): PASS.** Both engines match the live kick hash 60/60; B equals A in
kicks, DIRECT blocks and order 60/60. Medians alone A 10.09 / B 10.18 ms, side by side 9.73 / 9.90. Chain 59 of 59
frames drawn: p50 20.96, p90 21.80, max 22.30 ms; 100% within 28 ms.
Not shown by this: an otherwise busy PC (in game the live volley frame takes 24 ms and a replay 12 ms, against 10 ms
here), the GS painting both pictures, and anything about the game integration itself.

## Stage 3 built (2026-12-07): in the game, off by default

- Switch: `K2_FIG_ENGINE2=1` (with `K2_FIG_PRESENT=1`). Without it the DLL is not loaded.
- Code: `app/fig_engine2.cpp` (engine thread, counters, watchdogs, logged fallbacks), hand-over in
  `app/vu1_microvu.cpp`. Frame-log status 8 = handed to the second engine.
- Offline thread test on the recorded volley frames: 58 of 59 drawn, none late, the first stopped
  by the next (warm-up), 14 output checks equal. A refused state, a wrong output and a missing DLL
  each log `[engine2] fallback` with the reason.
- Fable review (Codex role): no findings left.
- Not verified: never run in the game; the DLL engine's process-wide state and the worker's
  synchronization over a long run without its own candidates. Both belong to the stage 4 runs.
  A play copy would need `k2_engine2.dll` beside the exe.

## Stage 4, first pair (2026-12-07, approved): X1 on, Y1 off, 520 s each

- Stable: 60 VBlanks/s, 0 underruns, 0 re-anchors in both. X1: 15,567 jobs, 9,962 drawn, 151 output
  checks ok, 0 bad, no watchdog trip, no fallback.
- Not comparable after VBlank 26,100: X1 took the full route (with the volley), Y1 the light one.
- Before the split (VBlank 0-25,800) shown in-betweens X1 55.6%, Y1 52.5%, S7 56.3% (older off run).
  Held because the next frame had started drawing: X1 211, Y1 9, S7 94.
- Heaviest stretch (29,700-30,300): X1 showed 164 of 449, V2 (older off run, failed the route check,
  indicative only) 110 of 449. X1 computed almost all (1 without an in-between) but 283 were held as
  late; V2 mostly had none. The offline 28 ms limit was the wrong deadline: the picture is due at the
  middle VBlank.
- X1 GS busy skips 8 (Y1 0, S7 6). `dropped` 3 and `real frame not presented` 7 in X1, 0 in Y1, but the off runs S7 (4, 3) and V2 (5, 4)
  show them too.
- Verdict: no clear gain, stage 4 not passed. The switch stays off.
- Scripts: `work/stage5/e2cmp.py`, `work/stage5/e2win.py`.

## Why X1's in-betweens were refused (2026-12-07, code and existing logs, no launches)

**Correction:** they did not finish late. `[figseq]` of X1 has 9,202 shown, 1 too late, 0 stopped,
591 `q`. The line above that says "held as late" means `q`.

- `fig_present.cpp inject()` refuses a picture if **any** GS packet arrived since the last flip
  (`g_livePackets`), meant to catch frame N+2 drawing into N's buffer.
- V2's frame log: in heavy frames the live VU1 drawing of N+1 runs past that flip. Sends still
  running after the flip vs `q`, per 600 VBlanks from 23,400 (V2): 3/3, 54/43, 88/82, 2/2, 20/7,
  1/0, 1/1, 2/2, 25/6, 1/1, 190/0, 57/5, 0/0. Where the counts differ, V2 had no picture at all
  (stopped or too late), so the check was never reached.
- Inference (counts match, the packets themselves are not logged): the refused packets are the tail
  of N+1, which goes into the other buffer. The check is stricter than needed.
- The current method loses the same pictures (V2 168, S7 126), mostly in medium-heavy frames.
- Open: X1 has more `q` than V2 in some windows; no frame log in X1, so a slower live drawing with
  the second engine can't be ruled out.

Proposed (not built): behind its own switch, refuse only if the next frame's set-up (a path 3
FRAME_1 write to the displayed buffer) has been seen since the flip; the worker-idle check stays.
Counters for both rules in one run say how many pictures differ. Risk: a wrong picture if the
inference is wrong, so the user's eye decides. Scripts: `work/stage5/spill.py`.

## Narrower check built (2026-12-07): `K2_FIG_TAIL_OK=1`, off by default

- Packets after a flip no longer refuse an in-between when no set-up (PATH3) arrived and no VIF1
  send was queued since the flip (`figpresent::sendQueued`). Worker-idle check unchanged.
- `[figtail]` prints in both modes: frames only the new rule accepts, and how many were shown.
- Offline (`work/stage5/tail/tailtest.cpp`): off shows only the quiet case; on shows quiet and tail,
  refuses a new set-up and a new send. Fable review: no findings left.
- Not run in the game; whether those pictures look right is the user's eye test.

### T1, first game run of the narrower check (2026-12-07, approved, unattended, current method)

- Full route, 60 VBlanks/s, 0 underruns. `[figtail]` tail-only frames 166, **shown 0**: the next
  check (`realPending`: any packet since the last present) refused every one of them
  (`real frame not presented` 173, a few in other runs). The offline test had faked that check.
- Fixed: a tail frame now asks whether the flip vsync presented the real frame (`realShown`). The
  offline test models both checks and adds a dropped-present case. Fable: no findings. Not yet run
  in the game.
- T2 (same, with the fix): 60 VBlanks/s, 0 underruns, tail-only frames 12, shown 12, no `q`, no `r`.
  But the **light route** (no volley), which has few tail frames (Y1: 9). The fix works; its gain in
  heavy scenes is unmeasured. The route has alternated by run order (X1 full, Y1 light, T1 full,
  T2 light).
- T3: light route again (so the alternation is not reliable). Tail-only 15, shown 15, 60 VBlanks/s,
  0 underruns. Size of the gain for the current method, from T1 (full route, before the fix): 166
  frames reached the tail test and would now be shown, about 1% of ~15,400. The larger case is the
  second engine with this check (X1 lost 591); not run yet.

### U1: second engine + narrower check (2026-12-07, approved, unattended, full route)

- 60 VBlanks/s, 0 underruns, GS busy skips 7, no fallback, no watchdog trip, 148 output checks ok,
  0 bad, 6 not finished.
- `[figtail]` tail-only 857, shown 855. No `q`.
- Heaviest stretch (29,700-30,300): **439 of 448 shown** (X1 164 of 449, T1 current method with the
  unfixed check 112 of 449). Volley stretch 94.7%.
- Whole run: 9,944 shown; of the rest, 5,436 are camera cuts or nothing to blend, and 13 are lost
  to present drops or lateness.
- Open: one run only, compared with runs at other times; whether the pictures look right (user's
  eye); lightning, meteor and other special attacks (needs the user's recording).

## Audit before the visual test (2026-12-07)

**Buffers.** An in-between is written into the buffer on screen (frame N's: its saved set-up's FRAME
equals DISPFB, else it is not drawn). What the window shows is the GS merge taken at a Vsync command,
and all producers go through one locked queue, so later live drawing cannot change it. The reverse
risk is live drawing landing in that buffer after the injection. `work/stage5/fbscan.py` on two
recorded battle traces (not the volley): FRAME is written only by PATH3, and no display buffer is
ever sampled as a texture. The tail check used to infer the target from timing; it now also reads it
(`g_liveFbp`, the last live FRAME write).

**Fable, independent review.** Could not break the buffer claim; no check-to-use race.
- F1: nothing proves frame N+1 is finished at the injection. Counted, not guarded: `[figsafe]` /
  `[figsafe] STRAY` must stay 0. Limit: a drawing kick sent as a single PATH3 write is not counted.
- F2: saved set-up could include other PATH3 packets: counted ("odd set-ups").
- F5: the second engine could lose every picture with no fallback: fixed (30 in a row -> logged
  fallback; offline mode `nohelper`).
- Recorded, not changed: F3 a dropped present still costs the draw; F4 "shown" counts presents
  queued, so it is an upper bound; F6 one replay over 50 ms turns the engine off for the session
  (logged); F7 a hung DLL thread is left running; F8 only 1 send in 64 is output-checked; F9 DLL
  check compares two sizes, init has no timeout, a crash on the engine thread is not a fallback.

**U1 misses.** Heaviest stretch, 9 of 448: 1 camera cut, 3 ready late (10.3, 11.7, 0.2 ms), 5 not
attempted after an uneven frame. Whole run after the opening (VBlank 8,700 on): 9,833 shown, 1,190
nothing to blend, 174 camera cut, 28 not attempted, 10 present dropped (GS busy, one burst near
27,000-27,300), 3 late. Before 8,700 almost all are "camera cut" (3,993): title and menu screens.
How close shown pictures came to their deadline was not logged; it is now (`[figsafe]` histogram).

**Visual test.** `sh work/stage5/visual.sh U2`: U settings, video of the game window
(`record.ps1`, 60 fps), `events.txt` per frame. A defect at video time mm:ss:
`python -I work/stage5/seekev.py int-runU2 mm:ss`. Volley: VBlank ~26,300-28,000, heaviest
29,700-30,300 (about 7:20-8:25 after the start). Recording is untried on the game window.

### U2: recorded run (2026-12-07, approved; checked by me, the user has not watched it)

- Full route, 60 VBlanks/s, 0 underruns, no fallback. 9,785 shown; tail 743 of 743; heaviest
  figures as U1. **`[figsafe]` strays 0.** Odd set-ups 2,559, all before VBlank 7,800 (title and
  menus), none in battle.
- Margin (ready before use, shown pictures): under 4 ms 29, 4-8 ms 296, 8-16 ms 4,766, more 4,694.
- Video (796x448, 60 fps, `work/stage5/int-runU2/video.mkv`): `flash.py` found 3 single odd frames
  in 30,972 (two in the opening movie, one in the volley at 07:49, which looks normal). New pictures
  on screen reach 53-59 a second in battle stretches. Sampled frames show nothing wrong.
- Limits: the scan only catches one-frame outliers over a sizeable patch; stills can't judge small
  flicker, wrong limb positions or how the motion feels.
- User's judgement (2026-12-07, the 75 s volley clip, over Remote Control): "It looks outstanding".
  Smoothness live on the PC not yet judged.
- User, live on the PC (2026-12-07): six different special attacks played, "looks and feels great".
  Which attacks, and the run's speed and sound lines, were not checked against this.
- Smooth 60 became a player setting, on by default (2026-12-07). The user's 20-minute session at windowed 6x: 60.0
  VBlanks/s, 0 underruns, 25,814 in-betweens shown, 6 dropped, 0 fallbacks, 412 output checks ok; "smooth playthrough".
