# R3 architecture note: how is the in-between picture produced? (2026-12-06; for a Fable methodology challenge)
Goal: for single-send frames at 30 game fps, show a computed in-between picture at the middle vsync (60 fps look), using the VU1 replay of frame N with patched matrices/camera (t = 0.5), rendered through the GS to the display buffer, without changing game logic or making the game thread wait.
## Evidence (all from our runs; measured unless labelled)
- Delayed candidates: 14,969 of ~14,984 sends become candidates; replay of N after N+1's send exists; t=0 kick identity 100% (1,835 sampled), state hash restore equal in every replay (K2, L2, M1-M4, L4).
- Helper (second thread, scan + pair + patch from the real code snapshot): published 14,982 pairs; job-to-result mean 4.4 ms, max 17 ms; ready after T p99 8.2 ms; 29% of pairs are camera cuts/no camera (nothing patched). No change in game-thread waits (p99 11.8 vs 11.8 ms; the same-config pair differs by 0.07 ms).
- Patched replay check: patch at t = 1 reproduces the original's kicks 953/953 (control); t = 0.5 replays complete or stop cleanly, drift in kick count/size 16 and 18 of 205 completed (legitimate clip/cull change).
- Frame model (labelled model, not measured end to end): the worker is idle enough: 100% of 10,417 non-cut frames could finish a patched replay before the middle vsync; earlier unpatched fit 98%.
- Unknown: how the patched replay's kicks are rendered and how the result is shown without disturbing the real GS state; whether the t=0.5 picture looks right; whether the idle window holds when the replay renders (GS cost), and under a slower GPU/CPU.
## Options
A. Idle-window replay on the worker (current design): the patched replay is the frame's only replay (the original replay is dropped; t=0 identity sampled elsewhere); kicks go to a SECOND GS context (kzgs pcsx2 instance or an offscreen render pass) and the picture is held until the middle vsync. Cost: GS work on the worker's idle window; stops by live sends must defer, not double.
B. A second VU1 instance (own kzvu state) on its own thread replays patched sends continuously: no idle-window dependence, no restore/state-hash dance (the dominant complexity and replay risk), needs the VU1 data/code memory mirrored per send (snapshot already captured per candidate).
C. Skip VU1: transform captured kick packets on the CPU (apply the blend to GS vertex data) - rejected: the point of the work is to reuse the game's own vertex program output; vertices after VU1 lose matrix structure.
## Questions for the challenger
1. Is the frame model (idle worker, single send per frame) sound enough to pick A? What would make it mislead (e.g. frames with two sends, the replay's GS cost, a slower PC)?
2. Do the control arm and the structural checks justify "patched replay is safe" or only "does not corrupt state"? What control or measurement is missing before building the renderer?
3. Is the 29% camera-cut share (nothing patched) a limit on value, or a measurement artifact of the camera finder?
4. Which cheapest experiment decides A vs B?

## Fable methodology challenge: answers (2026-12-06; each accepted or rejected with reasons)
Fable's verdict: the evidence does not yet support picking A; A vs B is not the most important open question; the only number favouring A is modelled and the measurements contradict it.
1. Model vs measurement (100% fit modelled; 55% to 82% of extra replays stopped). ACCEPTED. "Double replay" as the cause is untested. Next experiment (needs a launch approval): run A's schedule without a renderer: the patched replay is the frame's only replay, kicks to a null sink, completion time logged per frame against the middle vsync; bar as R2-5 (>= 90% viable, < 70% change the architecture).
2. Completed sample probably biased (205 done, drift 16/18 identical in M2, M3, M4). ACCEPTED as the likely reading (the route and the stop timing are deterministic, so the same cheap sends complete). The next run logs the outcome of each arm per send (size, scene) so done vs stopped is tabulated by send size.
3. The control proves plumbing, not the blend. ACCEPTED. R2-4's claim is "does not corrupt state, structure equals at t = 1" only. Before any renderer: dump kicks of live t = 0.5 replays and test offline that matched vertices lie between N's and N+1's, with t = 0 against N+1's own kicks as a positive control; then T5's offline picture path on a few battle frames for the user's eye.
4. The 29% "cut" share. ACCEPTED, and checked now on L4 (offline, `H` records): 4,293 no-patch pairs are in 32 runs; only 30 are runs of 1-5 pairs; 4,151 are in runs over 300 (the first run is the first 3,723 sends, the scenes before the battle; others 428 and 91). So it is mostly scenes without a V-first camera (menus, 2D, council), not isolated cuts and not a finder failure shown by this data; the label "cut" is misleading ("no blend: cut or no camera") and stays so in notes. Non-cut pairs sit in long runs (10,691 pairs; 6,850 in runs over 300), so the cadence inside battles is steady.
5. No measurement under strain. ACCEPTED: the next run adds a busy-wait per replay (2, 4, 8 ms, a stand-in for GS cost) and one CPU-limited run.
6. A vs B does not turn on the dominant unknown; B may be unavailable. ACCEPTED, and checked: `external/kzvu/shim/KzvuShims.cpp` keeps static globals (code pointer, xgkick callback and buffer, packet counters; vuRegs array), so a second in-process VU1 instance is not available without reworking the shim: B is expensive. Both options need an offscreen GS and a present path that does not disturb real GS state; prototype that first.
7. Effective coverage unstated. ACCEPTED: report non-cut x single-send x on-time x completed per scene from the next run; steady runs (item 4) mean the 60/30 mix is rare inside battles.
8. Latency cost: displaying mid(N, N+1) needs N+1 first, so the picture is about one game frame later (slack p50 25.8 ms). ACCEPTED as an acceptance criterion for the user, not a routine choice (asked in the morning list).
Decision: option A stays the working hypothesis, option B is demoted (static shim state), the null-sink only-replay run decides whether A holds. No renderer before that run and the offline vertex test.

## Second Fable challenge, after the null-sink runs (2026-12-07): answers
1. Heavy sends fail at zero added cost; the pooled share hides it. ACCEPTED and checked on N0/N4 (existing logs). N0 on
   time by send size: 3-7 MB 99-100%, 8 MB 80%, 9 MB 4%, 10-11 MB 0% (N4: 7 MB 67%, 8 MB 5%). Sends of 8 MB and up are
   754 of 10,672 blend candidates (7%), 9 MB and up 410 (4%). 0-1 MB are the nothing-written frames.
2. "4 ms" is not a defined stand-in (timer overhead, ring back-pressure, selection of big sends; GS-thread and GPU cost
   of twice the draws unmeasured). ACCEPTED; my "about what a same-thread render would cost" is withdrawn.
3. The model ends at "replay ended": drawing, readback and present are not in it. ACCEPTED.
4. Dominant unknown: whether a correct full picture can be composed on the one GS (VRAM, buffers and registers are
   already N+1's; PATH2/3 draws are not replayed). ACCEPTED.
5. Neither pooled share decides; predeclare a per-scene minimum. ACCEPTED.
6. Still open: the picture for the user's eye, strain, present path, coverage per scene. ACCEPTED.
7. Other routes: hold N+1's GIF commands and feed the GS N, mid, N+1 (needs every frame fully redrawn); resume a stopped
   replay instead of discarding it. ACCEPTED as candidates, both untested.
**Order from here:** no renderer. (a) the user's call on the heaviest scenes staying at 30; (b) offline picture test with
Fable's bars (identity control <= 0.1% pixels; mid on N+1's GS state vs on N's state < 1% in 4 of 5 motion frames, plus
the user's eye); it needs a GIF trace of dumped frames, so one launch, not yet asked or approved.
