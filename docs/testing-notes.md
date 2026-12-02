# Play-test notes

One dated section per play session. Each note: session tag, time, in-game place, what the user
reported, evidence (log lines, screenshot path in `work\`). Screenshots stay in `work\` (never
committed). New bugs also get a row in `docs/agents/symptoms.md`.

## 2026-12-01: dev build 337d3d1 (fork pin 01f2e03)

Build: `out\kessen2\Release\kessen2.exe`, 2026-12-01 11:05:05, 124,128,256 bytes.
Start: `powershell -File work\play-build.ps1 -Build dev -Vu1Thread`.
Watch: (1) capes and cloth calm (vrsqrt fix); (2) new 3D oddities (vdiv by zero, vsqrt of
negatives); (3) 60 VBlank/s and no skipping sound.
Regression replay of this build (75 s): clean, 59.8-60.2 VBlank/s, 0 underruns.

Session tag: `dev-20261201-1113` (`work\sessions\dev-20261201-1113\`), launched 11:13 with the launcher's default graphics options unless noted below.

### Notes
1. Session `dev-20261201-1123` (the user's relaunch; 505.7 s, ended before 11:34), time not
   given. Place: a new scene in the next chapter. User reports the cape worked (calm) there.
   Result: pass.
2. Same session, original chapter (war council cape) re-checked: user says "everything seems
   right". Result: pass.

Log check of `dev-20261201-1123` (`work\sessions\dev-20261201-1123\game.log`, 11:34):
- 100 `[perf]` lines: guest_vps min 59.8, avg 60.0; 0 audio underruns in total.
- Final stats: 505.7 s, vsync 30341 (59.99/s), frames 29.2/s (the game's own 30 fps rate),
  overlay switches 12. No slow_frames lines found.
- Earlier shorter runs, same build: `dev-20261201-1113` (204 s, 59.98/s, 0 underruns) and
  `dev-20261201-1047` (54 s, 59.95/s, 0 underruns).

Summary so far: no new bugs. Cape calm, no odd 3D, speed and sound normal.

## 2026-12-01 evening: player build 563f00a, chapter 4 finished

Log: `out\kessen2\Release\logs\kessen2.log` (16:50-17:18, 1709.8 s). Player mode, diagnostics on.
Settings: 16:9, internal resolution changed in game up to 6x (ended at 3x), aniso 16, FXAA, edge AA.
User report: steady 30 fps, one drop to 28 during the "Meteor" attack.
- Speed and sound: guest_vps min 59.8 over 339 windows, 0 audio underruns, 0 re-anchors, max lateness 4.1 ms.
- Frames: 44,445 game frames; 92% of the 3D-scene frames under 33.3 ms. No hangs, no errors.
- The one sustained dip: vsync ~78,800-82,400 (about 60 s, roughly 22 min in): game_fps 23.5-29.4, frames 33-45 ms.
  VU1 work about double the usual battle (~490-560k programs/s), vu1wait 0, game thread cpu/wall 98-99%,
  late frames 27 ns per EE cycle vs 20 on time. So: the game thread's own EE work, not GPU, VU1 or IOP.
  Probably the Meteor scene (time fits; not confirmed by screenshot).
- Other windows under 29.5 fps are loads and movies (game_fps 0) or single long frames at scene changes.
- Log noise: ~560 `[MC]` lines with no newline during saves/menus; harmless, but they glue onto other lines.
- User (2026-12-01): the original PS2 also slowed down at the Meteor attack, so the dip matches the console. Not a bug.
  Holding 30 fps there would be an improvement over the PS2 (profile the game thread on a replay); optional, not scheduled.

## 2026-12-02 16:50: banner scene fps check (player build, exe 16:09)

Log: `out\kessen2\Release\logs\kessen2.log` (123 s). 60 FPS off, internal resolution 6x, present_new_only on.
User report: the drop in battle banner scenes was not noticed this time.
Screenshot: `out\kessen2\Release\Screenshots\Kessen2_2026-12-02_16-50-47.png` (Luo Luo banner).
- Game frames: 29.9-30 fps around the scene, 60 VBlank/s, no late frames; the window after the screenshot had all
  152 frames under 20 ms.
- One `[present]` window at the screenshot: new_fps 25.1, 2 gaps over 42 ms (cause not known: F12 save or the scene).
- The earlier session (16:39) had `fps60 = on` and its 30 lock engaged: a 60 -> 30 step may be what was seen before
  (not confirmed). Not reproduced is not fixed.

## 2026-12-02 17:06: handheld imitation (exe 17:06, `work/handheld.sh`, results `work/handheld/20261202-1706`)
Replay of `dev-20261202-1621`, lossless mode on, 60 fps off, 6x. Compared up to VBlank 9000 (150 s); baseline is
`work/present-ab/20261202-1627/on`. Test switch: KZGS_FRAME_DELAY_MS / KZGS_FRAME_JITTER_MS (external/kzgs).
- All runs: 60.0 guest VBlank/s, 0 audio underruns.
- Shown new pictures/s (median): baseline 28.4; GS delay 24 ms 10.0; 40 +-8 ms 6.5; 4 cores no boost 26.1.
  Game fps stayed 29.9-30 under both delays, so only the picture path fell behind.
- Readback (GS to window) average: baseline 23 ms, 24 ms delay 79 ms, 40 ms delay 138 ms. Cmd::Readback waits in
  the GS ring behind queued frames. The delay applies per GS present (more often than 30/s), so it is harsher
  than "72% / 120% of a 30 fps frame".
- CPU runs: 29.3-29.4 game fps; left the recording's course after about 150 s (pause screen). The 60% maximum
  processor state did not apply (clock 99% of nominal in both runs), so run 4 repeats run 3.
- No eye test yet.

Correction after team meeting (Codex, OpenRouter; `work/meeting-handheld/`): the delay runs do NOT show a GPU
bottleneck. The sleep holds the GS CPU thread, GPU use fell (30% to 10-14%), and Cmd::Readback queues behind the
sleeping vsyncs. They only show how the window behaves when the GS thread is slow. Next: time each readback stage
(queue wait, copy/map wait, CPU copies, upload, draw) and the output size, then compare under a real GPU limit.

## 2026-12-02 17:38 and 17:43: frame timers, normal vs real GPU clock cap (exe 17:37, K2_FRAME_TIMING=1, 150 s each)
Cap: nvidia-smi -lgc 210,600 and -lmc 810,810 (ran at 600/810 MHz). 6x, lossless mode, 60 fps off. Same overlays in
both. Results `work/handheld/20261202-1738/normal`, `20261202-1743/capped`. Frame read back: 3840x2688.
| median per shown frame, ms | normal | capped |
|---|---|---|
| GPU wait (staging Map) | 5.4 | 26.9 |
| copy out of staging (GS thread) | 10.3 | 10.1 |
| readback total | 17.3 | 38.7 |
| alpha pass / copy out | 5.8 / 2.6 | 6.0 / 2.6 |
| GL upload / compare and keep | 4.6 / 2.9 | 3.5 / 3.5 |
| new pictures/s | 28.9 | 17.3 |
Game fps 29.9, guest 60 VBlank/s, 0 underruns in both. GPU use 31% / 60%: the synchronous readback serialises the
GPU and CPU. The memory clock cap is probably harsher on bandwidth than a handheld.
Stopped here (user). Next, if resumed: (1) capped run at K2_GS_UPSCALE=2; (2) remove the extra full-frame copies and
the alpha pass; (3) read the frame back one frame late. Uncommitted: timers and the test frame delay (external/kzgs,
app/gs_pcsx2.cpp, fork ps2_runtime.cpp); scripts work/handheld.sh, load-sample.ps1, handheld-summary.py.

## 2026-12-02 18:00: downscaled readback trial (exe 17:56, `K2_READBACK_SIZE=2560x1440`, GPU capped 600/810 MHz)
One 150 s run, `work/handheld/20261202-1800`, against `20261202-1743/capped` (6x, lossless mode, 60 fps off).
- New pictures/s 17.3 -> 28.9; readback 38.7 -> 15.1 ms; alpha 6.0 -> 2.1; copy to caller 2.6 -> 0.9; upload 3.5 -> 1.4;
  compare 3.5 -> 1.3 (medians). 60 VBlank/s, 0 underruns, same overlay switches. GPU use 60% -> 47%.
- Picture is WRONG: drawn at 4:3 (1920 wide) with black side bars inside the 16:9 box (the PCSX2 snapshot path
  applies its own aspect; kzgsVsyncTry is called without `wide`). Trial only, do not enable.
- The GPU wait timer does not cover this path. One run, no repeat, no eye test. The 100 s screenshot shows another
  camera view than the baseline; 120 s and 140 s match.
- Next: own stretch to the exact window size with reused textures, then repeat in alternating order.

## 2026-12-02 18:11: proper scaled readback built (exe 18:11), offline check only
`K2_READBACK_SIZE=auto|WxH` (off by default): `kzgsReadbackScaled` scales the whole frame to the picture box (never
up, no aspect work), own render target and download texture, alpha 255. `kzgs_replay --scaled WxH` on
`work/seams/title.trace` at 6x (vsyncs 500/1000/1500), against a bilinear sample of the full frame:
2560x1440 mean diff <= 0.006/255, 967x544 <= 0.018, full size 0.000; no pixel off by more than 8; all opaque.
Negative control (the earlier trial path): mean diff up to 20, 46% of pixels off by more than 8.
Not tested yet: in game, window resize, internal-resolution change, movie zoom, AI movies, speed.

## 2026-12-02 18:14: proper scaled readback, capped run (exe 18:11, `K2_READBACK_SIZE=2560x1440`)
One 150 s run `work/handheld/20261202-1814` against `20261202-1743/capped` (same cap 600/810 MHz, 6x, lossless mode).
- New pictures/s 17.3 -> 29.0; readback 38.7 -> 15.2 ms; GPU wait 26.9 -> 10.9; copy out of staging 10.1 -> 3.8;
  alpha 6.0 -> 0; copy to caller 2.6 -> 1.4; upload 3.5 -> 1.3; compare 3.5 -> 1.2 (medians).
- 60 VBlank/s, 0 underruns, same overlay sequence, all 8 screenshots show the same scenes with correct geometry.
- One run each, test window 967x544 with the size fixed at 2560x1440. No repeats, no eye test, `auto` not run.

## 2026-12-02 18:19: user play test, `K2_READBACK_SIZE=auto` (exe 18:11, normal GPU clocks)
Session `dev-20261202-1819` (306 s), 6x, 16:9 borderless 2560x1440, lossless mode, AI movies on, movies 4:3.
- User: "looked much smoother".
- Auto size worked: 2560x1440 in game, 1920x1440 in 4:3 movies. 120 s screenshot correct.
- 60 VBlank/s, 0 underruns. New pictures/s median 29.6, readback average 7.0 ms. Earlier session `dev-20261202-1621`
  (full size): 28.2 and 23.0 ms (other play path, so not an exact A/B).
- AI movies drawn upscaled: 147/148, 193/194, 347/357 (7 over the match limit; the earlier full-size session also
  had some in that movie, 5 of 42).
- Not exercised: window resize, internal-resolution change, movie zoom.

## 2026-12-02 18:31: downscale on by default (exe 18:31)
`auto` unless `K2_READBACK_SIZE=off|WxH`. `kzgs_replay --scaled 2560x1440` matches on D3D11, D3D12 and Vulkan (6x),
and 1x on all three before the last two lifetime changes. Codex: no issues. This exe has not been run in game.
Scripts that compare with older runs (`work/handheld.sh`) must now set `K2_READBACK_SIZE` (off or a fixed size).
