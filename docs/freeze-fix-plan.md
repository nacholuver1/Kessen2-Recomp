# Land-mine freeze: fix plan (2026-12-02, reviewed by Codex)

Status 2026-12-03, afternoon: **fixes C, A, D and E are committed** (local, not pushed) after the user's play test:
fork `kessen2-next` 54150f8 (C), f569b06 (A), 525207b (D), 7827dc9 (E), 8c0a7a2 (tests); 562/562 tests on the
committed source. **Fix B committed the same afternoon** (fork d7a04c1) on the user's word, before their play test
(see "D+E+B" and "Fix B committed" at the end). **Measured** means from a run;
**estimate** means my inference from measured sample shares. Sections below are in order of time.

## Baseline
- Event: the land-mine trap in the replay of `work/sessions/dev-20261202-1621` (game frame ~6380, ~81.7M guest cycles).
- Measured freeze length, normal build: 1.32-1.42 s over several replays. 60 guest VBlank/s and no audio underruns.
- Profile inside it (sampler, 651 samples): guest memory helpers 28.7%, scheduler/timers/locks 26.2%, recompiled game
  code 23.8%, dispatch 5.4%.
- Counters inside it (temporary build, since removed; 90 VBlanks, 76.5M cycles):
  - slow-path accesses 49,504,048, **all scratchpad**, all in 0x70003500-0x70003EFF (several hot functions use only
    stack-pointer addressing: the game's stack is there);
  - DMA-completion drains 8,242,640, all empty, one mutex each;
  - `processPendingEvents` 2,477,092 calls, none with a deadline due, 3 mutex locks and a clock read each; 180 events;
  - checkpoints / `advanceEeTimers` 10,735,804, no timer interrupt; catch-up checks 18,668; IOP flushes 37,336;
    no lock contention.
- These costs are general to battle (per VBlank, ordinary battle: 238k slow accesses, 41k drains, 29.7k event checks).
  The freeze is one game frame with far more work.

## Investigation 1: guest memory access
Current path for a scratchpad access: macro in generated code -> `Ps2IsSpecialAddress` -> `PS2Runtime::LoadN/StoreN`
(`ps2_runtime.cpp`, try block) -> `PS2Memory::readN/writeN` (alignment test, GS-register test, `isScratchpad`) ->
`translateAddress` (`isScratchpad` again) -> `inRange` -> copy. Stores also run `ps2TraceGuestWrite`; `Store32` then
drains DMA completions.

### Fix C: direct scratchpad copy in `PS2Runtime::LoadN/StoreN`
- Change (`ps2_runtime.cpp` only): `off = vaddr - 0x70000000; if (off < 0x4000 && (vaddr & (N-1)) == 0)` copy N bytes at
  `m_memory.getScratchpad() + off`. Anything else (misaligned, bit-31 alias, other regions) takes today's path unchanged.
  Stores keep the trace hook before the copy; `Store32` keeps the drain after it.
- Checked: today's scratchpad read/write does nothing but bounds-check and copy (no code-modification mark, no I/O side
  effect, for all widths read so far).
- No overrun at the end: N divides 0x4000, so an aligned start below 0x4000 always ends inside scratchpad.
- Risks: a missed side effect for some width (8/16-bit and 128-bit to be re-read at implementation); alignment exceptions
  must stay identical; an alias mapped differently.
- Tests: for every width, read and write at the first, last valid and first invalid offsets against the old path;
  misaligned address signals the same guest exception; the 0x7FFFxxxx alias still takes the old path; toolkit tests.
- Gain (estimate): 18-23% of the freeze. The helpers it bypasses are measured at ~23% of samples.

## Investigation 2: timing and housekeeping

### Fix A: no lock for an empty DMA-completion queue
- Function: `PS2Memory::consumeCompletedDmacCauses` (called by `drainCompletedDmacHandlers` after every slow `Store32`
  and from the GIF fast paths).
- Change (`ps2_memory.cpp` only): a file-static `std::atomic<uint32_t>` count of queued causes, incremented in
  `queueCompletedDmacCause` and reduced by the number of causes removed in `consume` and in the `clear()` inside
  `initialize`, all under the existing mutex (never set to zero outright).
  `consume` returns an empty vector without locking when the count reads 0. No header change.
- Ordering: a push from another thread that the check just misses is picked up at the next call, as today when the
  consumer wins the lock. A same-thread push is always seen. Handlers run in the same order.
- Several `PS2Memory` instances (tests) share the count: nonzero only means "take the lock and look", as today. An
  instance destroyed with causes queued leaves it nonzero, which costs speed only.
- Upstream: open PR ran-j/PS2Recomp#343 (abilliontokens) adds the same check as a member flag; credit it. Not taken
  whole, because (a) it also drains after 8/16/64/128-bit stores, which changes when handlers run, and (b) it changes
  a header, so all game code rebuilds. Its extra drains are a correctness fix to decide on separately, and only after
  Fix A: without the check they would add ~15M locks to this freeze.
- Risks: count and queue drifting apart (a push or clear path missed) would strand an interrupt.
- Tests: queue then consume; `initialize` then consume; two instances (re-initialising one keeps the other's cause);
  cause order preserved; producer thread against consumer loop loses nothing.
- Gain: measured share of the drain 6.5% of samples; estimate ~6%.

### Fix B: early return in `EeScheduler::processPendingEvents`
- Change (`EeScheduler.cpp` only): return after `applyPendingPreemption()` when `m_checkpointPending` is false, no EE
  timer interrupt is pending, and `m_nextDeadlineCycle` is 0 or still ahead of `m_eeCycle`.
- Why it should be equivalent: `postEvent` (the only producer of `m_events`) and `requestStop` set
  `m_checkpointPending` before returning; every change to `m_deadlines` other than reset calls `updateNextDeadline`,
  which publishes the smallest deadline cycle; the deadline loop acts only when some deadline cycle <= `m_eeCycle`.
  In that state today's code takes three locks, reads the clock, changes nothing and leaves the flag false.
- Risks: a producer that does not set the flag (would delay an event until the next VBlank deadline); reliance on the
  mutex as a memory barrier for data written by other threads (x86 acquire loads should cover it).
- Review point rejected: Codex held that a deadline due in guest cycles but not yet in host time could be skipped.
  It cannot: the early return requires the smallest deadline cycle to be ahead of `m_eeCycle`; a due one takes
  today's path, including its host-time wait.
- Not proposed: dropping one of the two back-to-back calls per loop pass; that would move events relative to the
  thread-reschedule decision.
- Tests (the proof of ordering; replay logs do not record interrupt order, and replays are not deterministic): event
  posted from another thread is processed at the next pass; deadline due in cycles but early in host time still
  waits; alarms and VBlank start/end fire in today's order; timer interrupt dispatched; stop request ends the loop.
  Each must pass on today's code too.
- Gain (estimate): 12-14% (measured inclusive share of the function 14.8%, almost all calls would return early).

### Looked at, not proposed now
- `advanceEeTimers` (7.7%, 10.7M calls): batching it changes when timers update.
- Catch-up checks and IOP flushes: tens of thousands of calls, too few to matter.
- Inlining scratchpad in the macro header: would likely gain more, but rebuilds all game code.
- Why the scheduler loop runs ~1.2M passes in the freeze (guest code returns to it about every 60 counted cycles): not
  investigated; possibly a larger item.

## Expected result (estimate)
A+B+C: somewhere around 25-40% shorter freeze, about 0.8-1.0 s. A shorter hitch, not a removed one. Shares overlap and
the changes interact, so the parts do not simply add; only the combined measurement decides. Effect on ordinary battle
is likely in the same direction; not measured.

## Existing fixes searched
ran-j/PS2Recomp pull requests (search and recent open list, 2026-12-02): #343 as above; nothing found for the
scratchpad path or the scheduler event check. Forks were not searched.

## Order and testing
Order: **C** (largest), **A** (small), then **B**, only once its tests pass.
1. Build variants from the same sources, each exe kept aside: today's (base), C only, A only, B only, all three.
   Runtime `.cpp` files only, so no game-code rebuild. If B fails its tests, it stays out of the combined build.
2. Per variant: toolkit tests, `--selftest`, then replays. 2 replays each in mirrored order (base, C, A, B, ABC, ABC,
   B, A, C, base), ending shortly after the freeze: about 40 minutes of runs, asked for before launching.
3. Measure the freeze frame's `wall_ms` and `ns_per_cyc` from the existing `[perf:slow]` line, and ordinary-battle
   game time. A replay counts only if its scene order matches and the mine fires.
4. Stopping rule: if a variant's two runs differ by more than 3%, or its gain is under 5%, add 2 more. Report median
   and range. Accept a change only if its gain exceeds the spread and ordinary battle is not more than 3% worse.
5. Behaviour check per run: same scene order, 60 VBlank/s, zero underruns, screenshots of the mine.
6. Then your own play test of a battle before anything is committed (one commit per fix; the fork's earlier
   uncommitted timers stay out of those commits).

## Implemented 2026-12-03 (not validated in the game)

### Code
- Patches (against the fork at 1cb73f4 plus its earlier uncommitted timers, which they do not contain), in
  `work/freeze-fix/patches/`: `fix-c.patch` (`ps2_runtime.cpp`), `fix-a.patch` (`ps2_memory.cpp`), `fix-b.patch`
  (`EeScheduler.cpp`), `tests.patch`. The three fixes touch different files and apply independently. No header change.
- Fix A credits the check-before-locking idea to ran-j/PS2Recomp PR #343 (abilliontokens); its extra drains and header
  change are not taken. Add that credit to `THIRD_PARTY_NOTICES.md` when A is committed.
- Open item "re-read 8/16/128-bit for side effects": done, scratchpad accesses of every width only bounds-check and copy.

### Toolkit tests (`ps2x_tests.exe`, logs in `work/freeze-fix/logs/`)
- 14 new tests: `ps2_memory_tests.cpp` (suites `00FreezeFixScratchpad`, `00FreezeFixDmacQueue`: 7) and
  `ps2_runtime_interrupt_tests.cpp` (suite `PS2EeEventPass`: 7). The `00` prefix runs the queue tests before any other
  test can leave fix A's process-wide count above zero.
- Result: 562 of 562 (548 existing + 14) on the unchanged code, with C only, A only, B only and all three. B passes its
  ordering tests, so it is in the combined build.
- Checked by breaking the code on purpose. Caught: C without the alignment test (crashes), A without the count
  increment, A resetting the count to zero on consume, B ignoring the "event posted" flag (only after one test was
  tightened to require handling before the next VBlank).
- **Not caught:** B without its deadline condition, and B without `applyPendingPreemption()`. Observed: all tests pass.
  Likely reason: `checkpointDue()` raises the flag again before the next guest function, and `run()` applies preemption
  itself after the post-function pass. Both parts are kept as planned; no test proves them.
- B, additional case: an event posted between the flag read and the early return is handled by the next pass, before
  any further guest function. Same outcome as a post just after the old code's event swap.

### Codex review of the diff (3 rounds, `work/freeze-fix/codex/`, ends "No issues")
- Rejected: B delays a concurrently posted event (next pass or `checkpointDue()` takes it before more guest code).
- Rejected: A can miss a push that is still in progress (concurrent calls; same result as the consumer taking the mutex
  first, as the plan states).
- Noted: the coverage limit above.

### Variants (`work/variants/<name>/`: `kessen2.exe`, PDB, source patch; hashes in `work/variants/SHA256SUMS`)
| variant | contents | exe SHA-256 (first 8) |
|---|---|---|
| base | the 2026-12-02 18:31 exe (`source-uncommitted-timers.patch`) | b7d7aba7 |
| c | base sources + fix C | 261b0524 |
| a | base sources + fix A | c8520447 |
| b | base sources + fix B | b0249919 |
| abc | base sources + all three | 79b98716 |

All keep the earlier uncommitted timers. Each built without errors at low priority on half the cores
(`work/freeze-fix/build-variants.sh`). Base is the existing exe, not a rebuild of the same day.

### State left behind
- `out/kessen2/Release`: the original exe and PDB (SHA-256 verified).
- Fork runtime sources: back to the original (only the earlier timers). The fixes are **only** in the patches and in
  `work/freeze-fix/fixed/`. `sh work/freeze-fix/apply.sh base|c|a|b|abc` copies a set into the fork.
- Fork test sources: the 14 new tests are left in (uncommitted); they pass without the fixes.
- Objects: both build trees (`out/kessen2`, `out/ps2recomp`) were rebuilt from the restored sources, so neither holds
  variant objects. The restored exe is older than the rebuilt libraries, so the next game build may relink it.

### Next, as planned before the runs (1 and 2 done since, see below)
1. `--selftest` per variant.
2. Replays as in "Order and testing" (about 40 minutes). A variant exe has to run from `out/kessen2/Release` (DLLs).
   `work/count-run.sh` waits for the removed counters' log lines, so a replay script for this batch is still to write.
3. Play test, then one commit per fix.

## Self-tests and replays, 2026-12-03 (03:41-04:23, run by `work/freeze-fix/replays.sh`)
Results in `work/freeze-fix/runs/20261203-0342/` (`summary.txt`, `analysis.txt` from `work/freeze-fix/analyze.py`).

**Self-tests.** All five exes: own checks 0 failures, HLE audit the same 6 mismatching cases as `work/audit5.log`
(2026-11-28). All five, base included, end with exit code 127 under Git Bash; cause not investigated. The script first
stopped on that code after base; it now compares each variant's output with base's. Base was not re-run.

**Freeze frame** (measured; two counted runs each except b):
| variant | counted runs | wall_ms median (range) | vs base |
|---|---|---|---|
| base | 2 | 1314 (1308-1320) | |
| c | 2 | 926 (926-926) | -29.5% |
| a | 2 | 1258 (1254-1261) | -4.3% |
| b | **1** | 1076 | -18.1% |
| abc | 2 | 623 (623-624) | -52.6% |

- Ordinary battle (my metric: VBlank 2710-12935, game-thread busy share and CPU ms per VBlank, from sparse log lines):
  base 48.7% / 7.16 ms, c 45.8 / 6.44, a 47.5 / 7.30, b 45.8 / 6.24 (one run), abc 43.0 / 4.73. None more than 3% worse
  than base.
- Every run: 60 VBlank/s in that window, 0 audio underruns, 0 re-anchored VBlanks, the mine fired.
- **Run 4 (b) diverged and is not counted:** one effect overlay (`efikki.bin`, loaded by every other run and the
  recording) never loaded, the mine came about 600 VBlanks later, screenshots show another part of the battle. Replays
  are not deterministic; the other b run and both abc runs (which contain B) matched. Neither blames nor clears B.
- **Screenshot check not met:** with a shot every 20 s and the run ending 15 s after the mine, no counted run has a
  picture of the mine's effect.

**Against the plan's rules:** c and abc exceed the 5% threshold and the run spread. a is under 5%: 2 more runs due. b has
one counted run: more due. Nothing is committed; the play test has not happened.
Codex checked these results and the two scripts (`work/freeze-fix/codex/results-review.md`); its correction (run 4 was
still in b's medians) is applied.

## Second batch, 2026-12-03 (04:31-05:15): 10 replays + 1 spare
`work/freeze-fix/runs/20261203-0431/` (`summary.txt`, `analysis.txt`, `mine-sheet.png`). Conditions set by the user: two
valid runs per build, the mine's effect on screen, scene order and timing recorded, all executables preserved; plus, agreed
before the run: if a build containing B diverges again, B is not accepted without investigation. Changes to the batch:
each run checked against the recording's scene order (`check-run.sh`), a screenshot every 4 s, invalid runs repeated.

**Freeze frame, valid runs of both batches pooled (same exes; screenshot interval differs, 20 s and 4 s):**
| variant | valid runs | wall_ms median (range) | vs base | status |
|---|---|---|---|---|
| base | 4 | 1306 (1294-1320) | | |
| c | 4 | 928 (926-932) | -29.0% | meets the plan's rule; play test due |
| a | 4 | 1257 (1254-1261) | -3.7% | meets the plan's rule (gain above spread, added runs done); small; play test due |
| b | 3 of 5 | 1076 (1072-1078) | -17.6% | **held: investigate** |
| abc | 4 of 4 | 623 (623-626) | -52.3% | **held, contains B** |

- All 11 runs: 60 VBlank/s, 0 underruns, 0 re-anchors; mine explosion, crater, smoke and "Mines" banner on screen. Ordinary
  battle: no variant more than 3% worse in game-thread busy share. At +4 s base and a show a black frame, the faster builds
  do not (likely the same fade arriving later; not checked).
- Battle positions differ between runs of the same exe, so the pictures show that the effect appears, not that the battle
  behaves identically.
- An a+c build does not exist and is unmeasured.

**The divergence (both batches, run 4, B only; freeze at game frame 6640 both times).** Up to about 172 s the diverged run
looks like a normal one (same HUD values). The recording presses a command button at VBlank 10511 (about 175 s). Normal
runs open the command's map and play a duel (`efikki` loads); in both diverged runs an enemy "Volley" cutscene is playing,
the duel never happens and the mine comes about 10 s later. Likely the cutscene swallowed the press; not proven.
Counts: B only 2 of 5 diverged, abc 0 of 4, base/c/a 0 of 12. Too few to tell whether B causes it, by changed behaviour or
by changed timing. Both divergences were also the same batch position.

**Codex** (`work/freeze-fix/codex/results2-review.md`): agrees with the statuses above. A shadow-check build of B (count
passes where the early return would skip real work) could find a fault but **zero findings would not clear B**: it changes
timing itself, and it must record lock outcomes, ready queue, deadlines and event order, not only counters.

## A+C build for the play test (2026-12-03 05:37), asked for by the user
- Fixes A and C, not B; timers as in every variant. `work/variants/ac/` (exe SHA-256 8cc18e7a..., PDB, `fix.patch`).
  Unit tests 562/562 on a freshly built test exe. **Not run as a game: no self-test, no replay, freeze unmeasured.**
- It is now `out/kessen2/Release/kessen2.exe`, which the desktop shortcut "Kessen II 30fps" starts (shortcut and
  `kessen2.ini` unchanged). The fork's runtime sources are left with A and C applied (uncommitted) so a later build
  does not silently drop them. Memory card before the play test: `work/variants/ac/card-before-playtest/`.
- Back to the original: `sh work/freeze-fix/apply.sh base`, and copy `work/variants/base/kessen2.exe` and `.pdb` into
  `out/kessen2/Release/`.
- `test.sh` had run an old test exe once when `MSYS_NO_PATHCONV` was set in the calling shell (the build step did
  nothing). It now unsets it and fails if the build did not run. The earlier per-fix test logs show real compiles.

**A+C, one replay** (2026-12-03 05:40, `work/freeze-fix/runs/20261203-0539/`, the play-copy exe): valid (scene order
matches, mine at VBlank 13268), no crash and no error lines up to mine + 900 VBlanks, where the script closed it.
Freeze **855 ms** (base median 1306: -35%), min 59.9 VBlank/s, 0 underruns, 0 re-anchors, ordinary-battle busy 44.2%
(base 47.5-47.8), mine explosion, crater and banner on screen. One run: no spread, self-test not run.

## The user's play test of A+C (2026-12-03, log `work/freeze-fix/playtest-ac-20261203.log`)
User: "an improvement", but still a slight delay and fps drop before special moves (volley, duel, charge) and a little
before the minefield.
- Log (`python -I work/freeze-fix/dips.py <log>`): no speed line under 59.5 VBlank/s and no underruns. The hitches are
  single long frames where the **game thread alone** is busy (VU1 wait 0-2 ms, no disc reads, IOP 0), 10-22 ns per guest
  cycle (real time needs 3.4): mine 851 ms; others 578+217, 529+228, 523, 240 (`efikki` duel), 206-225, 124-132 ms.
- The replay `dev-20261202-1621` has the same hitches. Base run -> A+C run: 423->285, 792->534, 308->218, 1304->855 ms
  (one run each). So A and C shorten them all, and the replay can be used to profile what is left (not done).
- Estimate only: some pause may exist on a PS2 too (47.9M guest cycles is 162 ms at 295 MHz by the port's cycle
  counting, which is approximate). Not compared with PCSX2.

## Remaining hitches: team meeting before profiling (2026-12-03)
Brief `work/freeze-fix/codex/meeting-hitch-brief.txt`; answers `meeting-hitch-codex.md`, `meeting-hitch-openrouter.md`.
- From the A+C replay log (measured, one run): hitch frames cost 10.4-13.6 host ns per counted guest cycle, ordinary
  heavy frames 4.3-6.2. The count is rough: `PS2X_LOOP_CYCLES=4` charges loop steps below their real cost, so the
  ratio alone does not show that the code runs slower.
- Both: profile first; B stays held; batching `advanceEeTimers` changes timing; no profile of the non-mine hitches
  exists; whether PCSX2 pauses at the same moments is unknown and should be known before calling a change a fix for a
  port-only slowdown (OpenRouter: before any timing change).
- Rejected from OpenRouter's list: "elide empty `processPendingEvents` without B" (that is B); skip
  `advanceEeTimers` when no interrupt is pending (it also advances the timer counts); a higher loop charge per
  function (changes timing); inlining scratchpad "eliminates 28.7%" (that share is from before fix C);
  rdtsc probes around calls made millions of times per frame (they would distort the frame).
- Profiling tool: the sampler now tags each sample with the frame number of its `[perf:slow]` line and can dump raw
  stacks (`PS2X_EE_SAMPLE_RAW=1`; `app/ee_sampler.cpp`, `app/frame_stats.{cpp,h}`, uncommitted). Exe
  `work/variants/ac-prof/` (A+C plus the sampler; SHA-256 b703179f...); the play copy is unchanged (8cc18e7a).
  Runner `work/freeze-fix/profile.sh <session>` (one replay, about 5 min). Not run yet.

## Profile of the remaining hitches (2026-12-03, one replay, approved by the user)
`work/freeze-fix/runs/20261203-1421-prof/` (valid, scene order matches; `ee.txt`, `ee.txt.raw`), analysed with
`python -I work/freeze-fix/prof_analyze.py <run>` and `prof_eventpass.py <run>`. Sampled mine frame 984 ms (855 ms
unsampled in the A+C replay): the sampler inflates times, so read shares, not milliseconds. One run.

**Where the game thread is (measured, % of that frame's samples; columns by unsampled A+C length):**
| bucket | mine 855 ms | 534 ms | 285 ms | 218 ms | six of 60-160 ms | ordinary frames |
|---|---|---|---|---|---|---|
| recompiled game code | 40 | 41 | 31 | 38 | 29 | 27 |
| scheduler event pass (`processPendingEvents`) | 23 | 22 | 37 | 31 | 42 | 19 |
| - of it: allocating and freeing an empty queue | 8 | 8 | 13 | 13 | 14 | 6 |
| - of it: reading the host clock | 4 | 7 | 6 | 8 | 10 | 5 |
| - of it: mutexes | 7 | 4 | 14 | 9 | 15 | 6 |
| call dispatch and scheduler loop | 8 | 10 | 6 | 13 | 7 | 5 |
| EE timers (`advanceEeTimers`) | 9 | 9 | 8 | 4 | 6 | 8 |
| guest memory helpers | 9 | 8 | 9 | 10 | 8 | 4 |
| checkpoints, other | 6 | 4 | 3 | 2 | 2 | 3 |
| sound (IOP), DMA drain, DMA sends, HLE, rest | 6 | 6 | 5 | 3 | 5 | 33 (16 waiting) |

- Samples per frame: 634, 386, 219, 160, 400. Hitch frames: no waiting, almost no DMA or sound work.
- Recompiled code: self time is spread out. The mine and the 534 and 285 ms frames share one overlay call chain
  (0x66F1E0 -> 0x63AC10 -> 0x63B940, 25-45% inclusive); the 218 ms frame (`efikki`) runs under 0x5F1230.
- The war-council load frame (1288 ms, not one of the reported moves): 63% event pass, 25% of it the allocation.
- The allocation: `processPendingEvents` constructs `std::deque<EeEvent> pending` on every call; MSVC's empty deque
  allocates once per construction (checked with a stand-alone Release test: 1 allocation of 16 bytes).
- The clock: `processDueDeadlines` reads `steady_clock::now()` before it knows whether any deadline is due.

**Proposed (not implemented; waiting for the user):** both in `EeScheduler.cpp`, no header change, same events in the
same order under the same locks.
- **D:** construct `pending` only when `m_events` is not empty (checked under `m_eventMutex`).
- **E:** read the clock only after a due deadline was found.
- Estimate (the removed samples' share, an upper bound): mine 855 -> about 750 ms (-12%), 534 -> about 450 (-15%),
  285 -> about 230 (-19%), 218 -> about 175 (-21%), the smaller ones about a quarter shorter. Ordinary frames gain too.
- Hitches would remain visible after D and E.

**Not proposed now:** mutexes in the event pass (that is held fix B's ground); `advanceEeTimers` batching (changes
timing); scratchpad inlining in the header (all game code rebuilds); `hasFunction` + `lookupFunction` double lookup in
the run loop (about 2% each); host-native replacements of the effect code (large, per function, needs self-tests).
Open: whether PCSX2 pauses at the same moments.

## PCSX2 comparison before D and E (chosen by the user, 2026-12-03; waiting for the recording)
PCSX2's frame-time graph shows the emulator's own frame times, not a game pause, so record instead: PCSX2 2.8.2
(EE cycle rate and skip at default), Tools > Video Capture, a duel / volley / charge (and the minefield if reachable);
files in `D:\Tools\pcsx2-v2.8.2\videos`. Then
`ffmpeg -i <file> -vf freezedetect=n=0.001:d=0.1 -an -f null -` lists the stretches of unchanged picture; check the
pictures around each (a fade or still shot is not a stall) and compare lengths with the port's `[perf:slow]` frames.

## D and E implemented (2026-12-03, user: "Skip it, do D and E"; PCSX2 comparison not done)
- `EeScheduler.cpp` only (`work/freeze-fix/patches/fix-de.patch`, source copy `fixed-de/`); the fork's runtime sources
  now hold A, C, D, E (uncommitted; `apply.sh acde`, `apply.sh ac` goes back). B stays held.
- Unit tests 562/562. With D broken on purpose (queue never taken) the tests hang at the posted-event test (stopped by
  hand). With E's wait removed they still pass: the loop then spins until the host time, because the partition checks
  the host deadline again, so that break changes no result. No new test was added.
- Codex review of the diff with both functions and the run loop (`codex/de-review.md`): "No issues".
- Game build `work/variants/acde/` (exe SHA-256 f505f7c8..., includes the inactive frame-tag sampler change in `app/`).
  The play copy is still A+C (8cc18e7a). **Not run as a game: gain unmeasured.**
- Next: one replay, `QUEUE=acde MAXSPARES=0 SKIP_SELFTEST=1 sh work/freeze-fix/replays.sh work/sessions/dev-20261202-1621`,
  against the A+C replay's 855 / 534 / 285 / 218 ms (one run each side).

**D+E, one replay** (2026-12-03 14:47, `work/freeze-fix/runs/20261203-1446/`, approved by the user): valid (scene order
matches, mine at VBlank 13246), min 59.9 VBlank/s, 0 underruns, 0 re-anchors; mine explosion, crater, smoke and
"Mines" banner on screen. Against the A+C replay (`runs/20261203-0539/`), hitches matched by guest cycles
(`work/freeze-fix/compare.py`), one run each side:
| guest Mcycles | 81.9 (mine) | 47.2 | 21.1 | 16.4 | 10.5 | 8.6 | 6.5 | 6.4 |
|---|---|---|---|---|---|---|---|---|
| A+C ms | 855 | 534 | 285 | 218 | 142 | 117 | 87 | 81 |
| A+C+D+E ms | 712 | 426 | 227 | 171 | 101 | 93 | 69 | 59 |
| change | -17% | -20% | -20% | -22% | -29% | -21% | -21% | -27% |
- A ninth hitch (58 ms) fell under the 55 ms cut-off of the comparison. Ordinary battle (VBlank 2708-12942): game
  thread busy 44.2% -> 42.4%, CPU 6.07 -> 5.17 ms per VBlank.
- Gains exceed the estimate for the longer hitches, which I had called an upper bound: that label was wrong.
- Not done: self-test of this exe, a second run (no spread), the user's play test. Play copy still A+C.

**Play copy switched to A+C+D+E** (2026-12-03, user: "Yes, switch it"): `out/kessen2/Release` holds
`work/variants/acde/` (exe f505f7c8..., verified). Memory card before the play test:
`work/variants/acde/card-before-playtest/`. Play log: `out/kessen2/Release/logs/kessen2.log` (earlier sessions rotate
to `.1`-`.3`). Back to A+C: copy `work/variants/ac/kessen2.exe` and `.pdb` into the release folder
(`sh work/freeze-fix/apply.sh ac` for the sources). Awaiting the play test; commit only after it.

**User's play test of A+C+D+E** (2026-12-03 15:05-15:13, log `work/freeze-fix/playtest-acde-20261203.log`). User: "works
really well", a new scene, no slowdown seen during an avalanche.
- Log: 89 speed lines, min 59.9 VBlank/s, 0 underruns, no error lines.
- After the `efstfall.bin` overlay loads (taken to be the avalanche, from its name and place: inference) no frame is over
  36 ms for the rest of the log; the 5-s windows after the first have worst frames of 13-20 ms.
- Hitches remain: `efikki` duel 188 + 101 ms (A+C session: 240 ms for the same guest work, 17 Mcycles), others up to
  327 ms; two loading transitions of 1.3 and 2.1 s (many sends: war council and a later one).
- In-game hitches of 55 ms or more: A+C session 17, median 14.1 ns per guest cycle, longest 851 ms (the mine); this
  session 11, median 10.8, longest 327 ms. Different scenes and no minefield, so only the per-cycle cost compares.

## Next: fix B (to be discussed in its own session)
- What it is: `work/freeze-fix/patches/fix-b.patch`, an early return in `processPendingEvents` when nothing is
  pending ("Fix B" above). Not in any commit or in the play copy.
- Why held: 2 of 5 B-only replays diverged (a recorded command press met an enemy "Volley" cutscene, the duel never
  happened); 0 of 12 runs without B and 0 of 4 A+B+C runs. "Second batch" above and `codex/results2-review.md`.
- What changed since: B was written against the old event pass. D and E removed its allocation and clock-read cost,
  so what B could still save is mostly the three mutex locks (profile before D and E: 4-15% of hitch frames in
  mutexes) and the pass's own code. Its old figure (-17.6% on the mine) no longer applies. The patch needs rebasing
  onto D and E, and its gain measuring again, before it is worth investigating.
- Also open: the PCSX2 comparison (skipped for now), the remaining hitches (up to 327 ms in the last play test),
  `advanceEeTimers` and call dispatch.
- State: `work/freeze-fix/apply.sh` and `orig/`, `fixed/`, `fixed-de/` predate these commits: `apply.sh` would
  overwrite committed fixes with old copies, so don't run it; build a B variant from `fix-b.patch` instead. The
  29 lines of K2_FRAME_TIMING window timers in `ps2_runtime.cpp` stay uncommitted.

## D+E+B: first two replays (2026-12-03 15:23-15:31, approved by the user)
- Build `work/variants/acdeb/` (committed sources, uncommitted timers, `fix-b.patch`; `work/freeze-fix/build-acdeb.sh`).
  Unit tests 562/562 with B applied. Self-test not run. Not committed; the play copy is still D+E (f505f7c8).
- Runs `work/freeze-fix/runs/20261203-1523/01-acdeb` and `20261203-1527/01-acdeb`. The batch meant to hold both stopped
  after run 1 (copying the test exe: "Device or resource busy"), so run 2 was started on its own.
- Both valid: scene order matches (`efikki` loaded), 60 VBlank/s, 0 underruns, 0 re-anchors, mine explosion, crater,
  smoke and "Mines" banner on screen.

| hitch | D+E (1 run) | D+E+B run 1 / run 2 | change |
|---|---|---|---|
| mine | 712 ms | 638 / 625 | -10% / -12% |
| second longest | 426 | 373 / 365 | -13% / -14% |
| 227 ms one | 227 | 195 / 186 | -14% / -18% |
| duel | 171 | 138 / 139 | -19% |

- Smaller hitches -13 to -27%. Ordinary battle: game thread busy 42.4% -> 43.1 / 43.0%, CPU 5.17 -> 4.67 / 4.77 ms per
  VBlank.
- Meets the agreed first gate (mine saves 8% or more, neither run diverges). Two runs do not clear the divergence
  seen with B alone. Next, if the user agrees: 4 more replays, then a play test before any commit.

## Fix B committed (2026-12-03, user: "Commit B with D and E and i'll test by hand")
- Fork d7a04c1 (`EeScheduler.cpp` only; one comment corrected for fix E, no code difference from the tested build).
  The 4 further replays were not run. The divergence of the B-only build stays unexplained: if a recorded or played
  command is ignored, or a battle takes an odd turn, suspect this commit first (`git revert d7a04c1`).
- Play copy: `work/variants/acdeb/` (exe 96ad1970..., see SHA256SUMS). Memory card before the play test:
  `work/variants/acdeb/card-before-playtest/`. Back to D+E: copy `work/variants/acde/kessen2.exe` and `.pdb` into
  `out/kessen2/Release/`. Awaiting the play test.
