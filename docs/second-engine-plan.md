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
   50 ms, or no heartbeat for 1 s). Fallback to today's path only on: DLL or init failure, refused state blob, output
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
