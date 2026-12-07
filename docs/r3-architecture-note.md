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
