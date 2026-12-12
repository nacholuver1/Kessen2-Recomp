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

## 2026-12-02: battle-event freezes (traps, camera cut), from existing logs only
Not the readback path. One game frame takes 0.3-1.4 s right after a trap/effect overlay loads (`[perf:slow]`).
- `dev-20261202-1819`: efihasha 851 ms (frame 4539), efikki 316 (5676), efkiriko 1030 (6365), efzirai 1381 (7574).
  game_ms = wall, no VU1 wait, CD, blocking or DMA; guest 60 VBlank/s, no underruns.
- Same in sessions before the downscale (`dev-20261201-1123`, `-20261202-1621`) and in every replay of `1621`
  (`work/handheld/`, `work/present-ab/`): replay frame 6384 (land mine, VBlank ~13490) 1321-1363 ms, GPU normal or
  capped, GS delay, downscale off or on. Readback averages stay flat around the events (timer runs 1738, 1743, 1814).
- Lead, not proven: the two `[stall]` guest PCs per freeze (first ~85 ms only) are mostly 0x66bxxx-0x66cxxx, a
  quadtree (insert 0x66C380, free 0x66C300, query 0x66C040) filled from two nested lists by 0x66BDC0.
- Open: where the whole freeze goes (host profile: `PS2X_EE_SAMPLE`, `PS2X_EE_SAMPLE_FROM=13491`,
  `PS2X_EE_SAMPLE_SECONDS=1`, replay of `1621`); whether PCSX2 also hitches; the efkiriko window's 14.6 new
  pictures/s is more than its freeze explains.

## 2026-12-02 18:46: profile inside the land-mine freeze (`work/event-sample/20261202-1846`, exe 18:31)
`sh work/event-sample.sh work/sessions/dev-20261202-1621 240 12000 1 efzirai` (trigger: first long frame after the
effect overlay). Freeze 1421 ms from about VBlank 13414 (sampler on; 1323-1380 ms in earlier runs), sampled
13426-13486: 651 samples, no idle. Self time (top 60 functions = 89.1%): guest memory helpers 28.7%
(translateAddress, inRange, advance of Load/Store slow path), scheduler/timers/locks 26.2% (advanceEeTimers,
consumeCompletedDmacCauses mutex, checkpoints), recompiled game code 23.8%, call dispatch 5.4%, heap/copies 4.4%.
Tree insert 0x66C380 is only 8.6% inclusive: the earlier quadtree lead was overstated.
Unproven: the slow-path accesses are scratchpad (macros call runtime->Load/Store only for special addresses).
Two earlier attempts the same evening missed (script path; fixed VBlank after the freeze).

## 2026-12-02 19:26: counters inside the land-mine freeze (temporary build, since removed)
- Run `work/count-run/20261202-1926` (game.log, report.txt, functions.txt); patch `work/counters_patch.py`, script
  `work/count-run.sh`, totals `work/k2c_report.py`. Instrumented exe and PDB: `work/counters-backup/instrumented`.
  Originals restored, SHA-256 verified. Timing from this run is invalid (freeze 1601 ms).
- Freeze window VBlanks 13670-13760 (76.5M of the frame's 81.7M cycles); no table overflow.
- Slow path: 49.50M accesses, all scratchpad, all in 0x70003500-0x70003EFF; 117 functions, top 6 = 40%. Several use
  only stack-pointer addressing, so the game's stack is in scratchpad there.
- Store32 DMA drain: 8,242,640 calls (one mutex each), all empty, 0 causes.
- processPendingEvents: 2,477,092 calls (two per scheduler loop pass), 100% found no deadline due; each takes 3 mutex
  locks and processDueDeadlines reads the host clock. 180 events fired.
- Checkpoints: 10,735,804 (8,388,261 x 8 cycles, 2,347,543 x 4), advanceEeTimers once each, 0 timer IRQs; host
  catch-up checks 18,668 (180 skips), IOP flushes 37,336, lock contention 0.
- Per VBlank, freeze vs ordinary battle: slow accesses 550k/238k, drains 92k/41k, event checks 27.5k/29.7k,
  checkpoints 119k/94k. So these costs are general; the freeze is one frame with far more guest work.

## 2026-12-03 03:42: land-mine freeze, fix variants (`work/freeze-fix/runs/20261203-0342`)
- Freeze frame wall_ms: base 1320/1308, c 926/926, a 1254/1261, b 1076 (run 4: 1071, diverged, not counted), abc 624/623.
- All runs 60 VBlank/s in battle, 0 underruns. Table, ordinary-battle figures and open checks: `docs/freeze-fix-plan.md`.

## 2026-12-03 04:31: land-mine freeze, second batch (`work/freeze-fix/runs/20261203-0431`)
- Pooled medians: base 1306, c 928, a 1257, b 1076 (3 of 5 valid), abc 623 ms. All runs 60 VBlank/s, 0 underruns, mine
  effect on screen. B-only run 4 diverged again (enemy cutscene over a timed button press). `docs/freeze-fix-plan.md`.

## 2026-12-03 05:37: A+C build installed for the user's play test
- `out/kessen2/Release/kessen2.exe` = A+C (8cc18e7a...), original in `work/variants/base/`. Not launched yet.

## 2026-12-03 05:40: A+C, one replay (`work/freeze-fix/runs/20261203-0539`)
- Valid, no crash, freeze 855 ms (base 1306), 59.9+ VBlank/s, 0 underruns, mine effect on screen. Card restored.

## 2026-12-12 09:02: Steam Deck CPU imitation, proof of concept (`work/deck-sim.sh`, results `work/deck-sim/20261212-0902`)
Exe 08:42 (dirty tree: `app/fig_helper.cpp`), replay `dev-20261202-1621`, 150 s, 1280x800, windows VBlank 1500-9000,
bars from `docs/steam-deck-plan.md` 1b / section 6, analysed with `work/deck-analyze.py`. All three runs passed the
instrument checks (clock A 122%, B 99%; overlay loads a prefix of the recording's; settings file unchanged).
- A (16 threads, boost on, Deck preset): guest_vps 60.0 (min 59.8), 0 underruns, game_fps 30.0, busy p95 73% -> PASS.
- B1 (4 cores + SMT, boost off, release defaults): 60.0 (min 59.8), 0 underruns, game_fps 28.7, busy p95 83%, median 75% -> FAIL (fps bar 29.0).
- B2 (same CPU, Deck preset): 60.0 (min 59.8), 0 underruns, game_fps 27.8, busy p95 82%, median 67% -> FAIL.
- Reading: the limit costs about 1-2 game fps in this stretch. B2 (lighter) has lower busy share but not higher fps, so the
  preset's benefit is not shown; one run per arm cannot separate that from noise (3% fps, 8 points median busy).
**CORRECTION (same day, Fable review; verified in the logs):** the entry above is VOID. A replay is a "test run":
`main.cpp:624-625` skips all player settings and ignores `--internal-res`, `--smooth-60`, `--far-soldiers`, `--resolution`,
so all three arms ran one config (`[gs] ... upscale 1`, screen 717x448, VU1 inline with `worker_ms=0`, toolkit sound), not
6x vs 2x. The process used about 1.0 core, so the 4-core affinity limited nothing; only boost-off differed between A and B.
B1 vs B2 was an accidental A/A test: it shows the replay's noise (mean fps 27.08 vs 26.96, median 28.7 vs 27.8). What the
batch does show: boost-off costs about 1.35x per game frame (median 18 -> 23-26 ms, heavy windows 23-24 -> 32-36 ms), with VU1
inline (not the release config). The busy-share bar was also unsound (VBlank quantisation); replaced by ms per game frame
(`work/deck-analyze.py`). `work/deck-sim.sh` now exports the player settings as environment variables and the analyser
discards a run whose `[gs]` upscale or VU1 worker does not match its arm. Not yet re-run.

## 2026-12-12 09:21: Steam Deck CPU imitation, valid batch (`work/deck-sim.sh`, results `work/deck-sim/20261212-0921`)
Exe 08:42, replay `dev-20261202-1621`, 150 s, windows VBlank 1500-9000, player settings exported as env vars, analysed with
`work/deck-analyze.py` (bars: `docs/steam-deck-plan.md` section 6 and its correction). All instrument checks passed (`[gs]`
upscale 2/6/2, VU1 worker on, clock A 121% / B 99%, overlay loads a prefix of the recording's, settings file unchanged).
One run per arm. All arms: 60.0 guest VBlank/s (min 59.8-59.9), 0 underruns.
- A (16 threads, boost on, Deck preset): game_fps mean 29.5, ms/frame median 13.8, p95 18.1, max 21.5 -> PASS.
- B1 (4 cores + SMT, boost off, release defaults 6x + Smooth 60 + far soldiers): mean 29.2, ms/frame median 20.7, p95 27.7, max 30.9 -> MARGINAL.
- B2 (same CPU, Deck preset 2x, Smooth 60 off, far soldiers off): mean 29.3, median 17.8, p95 20.9, max 27.3 -> PASS.
- Reading: boost-off costs about 1.5x per frame (A 13.8 -> B2 17.8 on the same preset, B1 20.7). The preset saves about 3 ms
  median and 7 ms at p95 against release defaults on this CPU. Every arm has the same fps dips (min 22): scene content in the
  replay, not cost. B1's worst window (30.9 ms) is under the 33.3 ms budget by 7%; a Deck (inferred slower than this boost-off
  Zen 3, not measured) would likely cross it with release defaults in big battles and stay under with the preset.
- Not shown: GPU, Wine/DXVK, memory, power sharing at 15 W. Single runs; the earlier same-config noise was about 3 ms median.
