# Plan of attack (team meeting 2026-11-28)

Reviewers: Codex, OpenRouter (nemotron-3-ultra), Groq (gpt-oss-120b). Gemini was out of daily quota.
Brief and answers: `work/codex/brief-plan.md`, `plan-codex.md`, `plan-openrouter.md`, `plan-groq.md`.

## Evidence since the brief
The user played Ru Nan (briefing, battle, duel, Volley) with the toolkit's verbose logging off: no
slowdowns, one mild audio hiccup at the end of Volley. So the tutorial's slowdowns and most of its
hiccups were the logging. Performance drops from "investigate" to "measure once".

## Where all three agree
- The pow/fabs bug is a class: audit every bound HLE function first, by machine, not by reading.
- Replay with a state fingerprint every 15 VBlanks is the most valuable test tool.
- Slowdown with low CPU/GPU use means waiting, not computing: measure waits before changing code.
- Memory-card write safety is a correctness item (save loss), not release polish.
- Release packaging, Linux, widescreen and 60 fps come after coverage.

## Rejected or changed
- "HashCacheOverflow means our texture keying is broken" (OpenRouter), "cap the cache at 512 MB"
  (Groq): no. It is PCSX2's own safety valve (purge once, then partial preload) and appears for PCSX2
  players too. Watch only.
- "Performance second" (Groq): overtaken by the Ru Nan evidence.
- "Headless replay CI on a separate box": we have one PC that the user plays on; replays run when
  the user is away.
- "Force-load all 113 overlays 1000 times": the static `check_exits` pass already proves every exit
  has an entry in all sets; the open items are two resident function starts and one latent exit.
- Codex's caution kept: VBlank-keyed input does not make runs deterministic (GS, IOP and audio
  threads). Prove replay stability first (replay twice, compare fingerprints) before trusting diffs.

## Phases
0. **Overlay coverage first** (team meeting 2, after the Ru Nan stop at 0x860530; Codex, OpenRouter,
   Groq agree; `work/codex/brief-crash.md`, `crash-*.md`). Three of the last four stops were overlay
   function-discovery gaps.
   - Gap fill: a stretch right after a `jr ra` delay slot (and padding) starts a function even
     without a prologue or a return of its own, when it decodes as code (leaf and branch-first
     functions). Done first: prologue within the first four instructions (0x860530).
   - Cross-overlay pointers: words in any overlay's or the resident data that point into a shared
     slot become `ptr_` rows in every overlay that can occupy that slot, where the target is a
     function boundary.
   - Diagnostic net: a missing target shows an on-screen message and writes the dump (registers,
     overlay in each slot, RAM). An interpreter fallback is deferred: much work, and it would hide
     gaps that the static rules should close.
1. **Then, no game runs needed**
   - HLE audit. List every function the config binds to a host handler at an address where the game
     has its own code (libc, libm, string, memory, Sony library copies). For pure functions, a
     `--selftest` mode calls both the host handler and the recompiled game copy with the same inputs
     (edge cases, random values) and compares registers and memory. Unbind or fix each mismatch;
     record what must stay HLE (kernel, SIF, GS, pad, CD).
   - Memory-card writes: temp file, flush, rename. Done 2026-12-07 (fork libmc; no previous-file copy in the card folder,
     the game would list it; the start-up card backup covers that). Not yet tried with a real in-game save: the
     `[mc:open]` / `[mc:delete]` log lines will show whether the game overwrites in place or deletes first.
   - Ignore writes to vf0 in the VU0 macro path (cheap, ISA-correct).
   - Split the two folded resident function starts (0x10CFCC, 0x603DE0) and the latent exit at
     0x10CF70, in the same regeneration as any audit unbinds.
2. **With the user's recordings (unattended, when the user is away)**
   - Add a fingerprint (EE RAM, registers, VU, GS/IOP state hashes) every 15 VBlanks to `--record`,
     and `--replay` that compares and reports the first divergent VBlank.
   - Replay `work/tutorial.rec` twice; if the runs diverge, find the nondeterminism first.
   - A coverage ledger in `docs/coverage.md`: screens, battles, overlays, save/load seen working.
3. **Measure once**
   - Windows Performance Recorder (CPU + wait analysis) over a replayed special attack, or phase
     timers around EE, VU1, GS submit, SIF/DMA and audio queueing behind a switch. Act only on a
     measured wait. Interrupt timing (taking pending interrupts at EI/syscall return) is the lead if
     the audio hiccups come back.
   - Input delay: frames from a replayed press to the screen change, against PCSX2 (low priority).
4. **Release prep** (later): SOP §6 checklist (single exe, settings and CLI options, launcher
   manifest, player log header, updater, VERSIONINFO, licences and notices, Linux route).

## Progress (2026-11-28, evening)
- Phase 0: prologue-within-four and after-return gap fill, cross-overlay data pointers (22 entries),
  missing-target RAM dump and message box. Built; not yet checked at Ru Nan in play.
- Phase 1 HLE audit: done (`--selftest`, 45 functions, 502 cases). Unbound sprintf, rand,
  _mbtowc_r, __ieee754_rem_pio2f. ClipScreen/ClipScreen3 stay bound: the host is right; the
  mismatch was the recompiler (below). sceVu0ClipAll not audited (no row at its address).
- Replay: in step for 15 minutes from a fresh boot with an empty card, then off course inside the
  real-time tutorial battle. Next: test `--no-host-catchup` (guest time following host time is a
  likely source), and record short stretches from saves.
- Replay with `--no-host-catchup` (25 min): drifted earlier (tutorial map cursor, 11 overlay loads
  in step), so host catch-up is not the cause; next suspects are the threads beside the game
  (PCSX2 GS, IOP, audio). Finding the first divergence needs the state fingerprints.
- PCSX2 2.8.2 reference set up without the wizard (`tools/py/pcsx2_config.py`): US BIOS
  scph39001 (user's dump), on-screen FPS/speed/CPU/GPU, updater check off, gamepad on SDL beside
  the keyboard, and memory card `memcards/Kessen2-save.ps2` holding a copy of the user's
  after-tutorial save (`tools/make-pcsx2-card.sh`, mymcplus 3.0.5 GPL-3.0 in D:\Tools\mymcplus).
  Boot test: opening movie at 29.98 FPS, 100% speed. Start it with
  `pcsx2-qt.exe -fastboot -- "D:\Kessen II\game\Kessen II (USA).iso"`.
- Fork follow-up: VU0 macro arithmetic never updates the status register (vi16); only cfc2/ctc2
  touch it. No live game code reads it (only libvu0's ClipScreen copies, which are bound), so no
  effect today; PCSX2 derives status from the MAC flags.

## Open small items
Pad port 1 mirrors port 0. Lip sync looks like the original's dub (no action).

## Team meeting 3 (2026-11-29): hang after loading a save
Brief and answers: `work/codex/brief-loadhang.md`, `loadhang-codex.md`, `loadhang-openrouter.md`,
`loadhang-groq.md`. Symptom: 2 of 10 replays of the save-load recording (and the user's live run) go
black after the card reads; no overlay is ever loaded; music and VBlank continue; PCSX2 loads the same
save fine.
- Agreed lead (all three): the main thread spins in a short timer wait (Timer 1 compare written,
  interrupts enabled, loop until a handler clears a flag) and the timer interrupt is never delivered
  or never clears the flag. Our timer code only raises a compare interrupt while EQUF is clear, so a
  missed flag clear or a catch-up jump in the wrong place would stall it. Check: the stack of a hung
  run, then a probe on the timer handler and the flag.
- Rejected: save corruption or bad overlay bookkeeping (identical card reads, PCSX2 loads it, no
  overlay is ever requested); a memory-barrier race (interrupt handlers run on the EE scheduler thread
  with the guest); "pc=0 means a dead end" (the thread table shows a stale context for the thread on
  the CPU); a resolver thread (the resolver is a host table, not a thread).
- Plan change: fix this hang first (it blocks the Ru Nan check), then replay fingerprints. Menu speed
  joins the wait measurement (phase 3) right after: slow menus with low CPU are waits, possibly the
  same timer path. Memory-card write safety stays after both.

## Team meeting 4 (2026-11-29): instant CD reads
Brief and answers: `work/codex/brief-cdlatency.md`, `cdlat-codex.md`, `cdlat-openrouter.md` (Groq
answered "not in the input" to every question: its strict system prompt; no input from it).
- Codex: instant reads alone should make a Sync-polling loader faster, not stall it; the stronger
  suspects are a state change that only a callback or a busy-then-idle edge triggers, or a read that
  overlaps the music stream. OpenRouter: plausible cause, likely the busy-to-idle edge or the callback.
- Both: before a drive model, two cheap switches: (1) fire the registered CD callback after each read,
  (2) make `sceCdSync(1)` report busy once per read. Replay the save load with each.
- Model if needed (both agree): one drive queue shared by file reads and the stream; read queues and
  returns, data lands after a sector-count delay, `Sync(1)` busy until then, `Sync(0)` waits in guest
  time, callback as an invocation at a checkpoint, errors visible at completion; tunable timing.
- My call: wait for the loader-helper call counts (running), then the two switches; the drive model
  only if a switch changes the hang rate.

## Team meeting 5 (2026-11-29): results so far
Brief and answers: `work/codex/brief-results.md`, `res-codex.md`, `res-openrouter.md`, `res-groq.md`
(Groq given a system prompt that allows general knowledge; it answered this time).
- Results: baseline 8 hangs in 26 replays (~30%; the callback switch was a no-op: the game never calls
  sceCdCallback here); 16 loader probes: 0 in 10 (slowing hides the race); busy-once switch: 1 in 8 so far.
- All three: test next whether file commands moving the stream position cause it. Our HLE sets the
  stream's next sector to the end of every file read, and `sceCdSearchFile` sets the stream's start and
  end to the searched file; the loader calls both while the title music streams. Switch
  `PS2X_CD_KEEP_STREAM=1` leaves the stream alone while it runs.
- Codex and OpenRouter: observe with an in-memory event ring buffer dumped at exit (no formatting or
  I/O on the hot path), not with per-call logs or probes, which hide the race.
- Rejected: OpenRouter's "busy-once confirms the race" (8 runs say nothing yet); Groq's ranking of a
  callback implementation (the game registers none) and its loader-side hacks (patching the game's
  wait loop or sleeping in a host thread would hide the cause, not fix it).

## Team meeting 6 (2026-11-29): probe effect and read latency
Brief and answers: `work/codex/brief-latency2.md`, `lat2-codex.md`, `lat2-openrouter.md`, `lat2-groq.md`.
- All three: the probe batches (0 in 10 twice) don't prove that guest time during the read is what
  matters; a probe also flushes stdout, lets other host threads (GS, IOP, audio) run, and shifts when
  catch-up happens. Controls: a pure guest-cycle advance in the read (no host wait), and a host delay
  with catch-up off. Run order randomised, 20+ runs per variant for a ~30% base rate.
- All three: the real fix, if latency is it, is a drive model in guest time (read accepted at once,
  completion scheduled after a sector-based delay, Sync(1) busy until then, Sync(0) blocking through the
  scheduler), not charging time inside the call.
- Host-delay switch (370 us per sector): 2 hangs in 15 runs (13%, against ~30%: not decisive), so host time
  inside the read does not close the race; the probe effect must be something else (or chance).
- Confounder to control: the user played PCSX2 during some batches (host CPU load differs per batch;
  the callback batch had 5 hangs in a row, the probe batches none).

## Team meeting 7 (2026-11-29): the hang is a sound-driver step
Brief and answers: `work/codex/brief-sounddrv.md`, `snd-codex.md`, `snd-openrouter.md`, `snd-groq.md`.
- RAM diff of hung vs good runs: loader state 4 (sound-driver commands, status block read back by RPC);
  transfer progress 0x42920 of 0x43000 in both hung runs, 0x42FF0 in the good one. SOP/KB review found
  skipped steps: second SPU2 (`--spu2 pcsx2`), IOP-side state at the hang, data walk at each hand-over,
  the subsystem survey (upstream #307 IOP time behind host, #296 latch causes raised while masked,
  #338 RPC servers on their own IOP threads), decompiling the driver.
- All three: most likely a lost or masked DMA-complete interrupt for the last block; IOP-time lag and a
  race with the music stream's SPU2 DMA are the next candidates.
- Order: Codex `--spu2 pcsx2` first, OpenRouter the upstream PRs first, Groq decompiling first. My call:
  `--spu2 pcsx2` replays next (no code), decompile the driver locally while they run, then an IOP-state
  dump at the hang; the upstream PRs one at a time only once the dump points at them.
- Rejected (Groq): a loader watchdog that forces completion or writes the missing bytes, forcing the
  IRQ mask (hides the cause); its block-size arithmetic (0x43000 is a whole number of 0x1000 blocks).

## Team meeting 8 (2026-11-29): the IOP-clock lead
Brief and answers: `work/codex/brief-iopclock.md`, `iop-codex.md`, `iop-groq.md` (OpenRouter: free daily
quota used up, HTTP 429).
- New data: `--spu2 pcsx2` hangs too, more often (9 of 15), so the SPU2 is cleared; the fault is in what
  reaches it (IOP timing or the driver's input). Every hung run stops at the same progress values
  (0x42890 at 50 s, 0x42920 from 60 s), with both SPU2s: a fixed stop point, not a random crawl.
- Codex: fits IOP starvation but unproven; measure IOP cycles against host time first; treat #307's
  real-time catch-up as a diagnostic or bounded mitigation, not the root fix (host-time dependence,
  replay determinism, IOP running ahead). Groq: same measurements; keep #307 only as a watchdog fallback.
- Rejected (Groq): replacing the game's spin loop with a host sleep (a game-code patch that hides the
  cause); its claim that the helper thread starves the IOP between checkpoints (the IOP runs inside the
  same checkpoints the timer wakes).
- Next: the watch line now prints host seconds and IOP seconds (EE cycles handed to the IOP / EE clock);
  replay until a hang and compare the IOP clock rate in hung and good runs.

## Team meeting 9 and survey (2026-11-29): the interrupt lead
Brief and answers: `work/codex/brief-irq.md`, `irq-codex.md`, `irq-groq.md` (OpenRouter out of quota).
Survey of other PS2 recomps by a Sonnet helper (links in the session; summary here).
- Team: a dropped SPU2 or SPU2-DMA interrupt fits; if counters show drops, latch per line (I_STAT
  style), keep pending bits through CpuSuspendIntr, deliver on enable/CpuResumeIntr, once per raise;
  if no drops, instrument the path from playback to refill (DMA starts and completions, handler budget).
- Survey: nothing upstream or downstream latches IOP interrupts; EE-side models are PR #296 (pending
  mask, drained on re-enable) and #302 (hold while EIE/IE clear). rogue-galaxy-recomp (GPL-3.0) logs
  IOP handlers that "did not return" within their budget (its sound driver stopped that way);
  VP2S_Recomp found EE thread switches inside handlers dropping an alarm. PCSX2 latches I_STAT and
  delivers when I_MASK, I_CTRL and the CPU allow (from memory; verify in IopHw.cpp/R3000A.cpp).
- Correction: the counter runs with builds 09:38-09:57 were broken runs, not the hang. Those builds fed
  the game zeroed pad data (sticks 00, presses lost), so every replay missed the Start press at the title
  and fell into the opening movie; card reads stopped after the title's card check and the IOP sat idle.
  Rebuilding Pad.obj at 10:03 fixed it (likely fallout of the reverted ps2_runtime.h edit; a clean full
  rebuild is due). Their numbers (no dropped interrupts, SPU2 DMA lines quiet, IOP threads asleep) say
  nothing about the hang. Lesson: check that a replay stayed on course (screenshot at the first press,
  card-operation count) before reading any of its diagnostics.
- Measured and valid: the IOP clock tracks host time 1:1 (`iop_s` vs `host_s` on the watch line).
- Diagnostics now in the build: per-line IOP interrupt counters, guest calls cut by their budget, the
  IOP kernel state every N s (`PS2X_IOP_DESCRIBE_EVERY`), failed IOP-side CD reads (`PS2X_IOP_CD_LOG`),
  the pad data source (`PS2X_PAD_LOG`).

## Team meeting 10 (2026-11-29): making the agent follow the SOP
Brief and answers: `work/codex/brief-sop-compliance.md`, `sop-codex.md`, `sop-groq.md` (OpenRouter out of
quota). Failures that prompted it: the subsystem survey and the replay-on-course check were skipped,
the runtime-header edit had no rule, small A/B batches were over-read.
- Agreed (Codex, Groq): hooks only for narrow, observable risks, and blocking where a hard rule
  forbids; scripts that carry the procedure; a short always-on core with event checklists (skills);
  audit from evidence the scripts record, not from the agent's self-report.
- Done: `tools/hooks/sop_guard.py` as a PreToolUse hook (`.claude/settings.json`; cases in
  `tools/hooks/test_sop_guard.py`): blocks edits to `ps2xRuntime/include`, edits under `generated/`
  and a no-verify commit; adds the launch rules to commands that start the game, PCSX2 or the replay
  scripts; warns on builds not at low priority. Verified in session (it blocked a no-verify dry run,
  and once a heredoc that only mentioned it: pattern tightened, now 11 of 11 cases). The replay
  delivery check (in the exe) warns when replayed input does not reach the game; verified both ways.
  SOP §2 now makes the guard hook standard for every project.
- Rejected: Groq's `--jobs=1` rewrite of builds, per-checklist git branches, a survey script before
  every replay (noise); a Stop-hook quiz (self-report proves nothing, Codex).
- Open (own session): split the global SOP into a short core plus event checklists exposed as skills
  (new subsystem, test batch, trusting diagnostics, release), and a scripts-recorded evidence log.
- Note: 12 of 12 replays with all diagnostics on went through (no hang); the diagnostics may hide the
  race again, or today's builds changed it. Next hang work: a clean full rebuild first, then baseline
  replays without diagnostics to re-measure the hang rate.

## Clean rebuild, baseline and a captured hang (2026-11-29, afternoon)
- Clean full rebuild 10:28-10:49 (`ps2_runtime.h` had a reset time stamp, 20:00:00.000; touched, 1,199 of
  1,501 objects rebuilt, every game-code batch; exe 10:49:21).
- Baseline without diagnostics (`work/baseline.sh`, 20 replays of `work/runan.rec`): 1 hang, 19 good,
  0 off course, 0 with the replay delivery warning (`work/baseline-batch.txt`). Earlier baseline 8 of 26;
  the rate is now ~5%, not ~30% (the old batches ran on mixed builds and with the user's PCSX2 load).
  The one hang was the first run after the build; one sample, so no cold-start claim.
- Same signature as before: loader state 0x24C764 = 4, stream ring 0x42920 of 0x43000 (good runs 0x43000).
- Hang captured with cheap diagnostics (`PS2X_WATCH` + `PS2X_IOP_DESCRIBE_EVERY=10`, `work/diagwatch-batch.txt`):
  run 8 of 8 (`work/dw8.log`, good comparison `work/dw7.log`). What the IOP shows:
  - IOP interrupt lines 36 and 40 (the SPU2 DMA channels the driver's voice transfers complete on) stop
    after ~30 s in the hung run (48 and 12, unchanged to the end); in the good run they keep counting
    (56 and 16). Line 9 (SPU2 IRQ) keeps firing at ~9/s in both. Nothing disabled or without handler,
    no guest calls cut, no `[iop:wait]` lines: no interrupt is dropped by our delivery code.
  - KOEISND thread 11 (entry 0x5f4f4, prio 0x78, the stream reader) is still running in both: it reads
    disc data into the ring while there is room, so the ring fill (`0x629f4`, the value the EE sees)
    stops just under capacity. 0x42920 is "full minus less than one read", not a special stop point.
  - The ring is drained only by the SPU2 IRQ handler (0x5ef50): on its core's IRQ it disables the IRQ,
    flips the half, points IRQA (`sceSdSetAddr |0x1f00`) at the other half, refills one half by
    `sceSdVoiceTrans` (lowering the fill, setting event flag 0x100000) and re-enables the IRQ. A single
    missed stream IRQ breaks this self-re-arming chain for good: no transfers, ring stays full, the EE
    loader waits forever for the stream status it wants. That matches every number above.
  - Event flag 3 in the hung run: bit 0x20000 never sets again and flag 4 stays 0 (good: 0x40120003, 1).
    The hung run's stream also changed state earlier (EE status 0x43 and fill 0x23800 at 30 s; the good
    run was still 0x8003 / full at 30 s and drained to 0x9000 at 40 s before refilling).
- So the fault is in raising the stream core's SPU2 IRQ after the handler re-arms it, or in the handler
  not running for that core. PCSX2's SPU2 hangs too, so the shared parts are the suspects: libsd's IRQ
  dispatch and its read of IRQINFO (0x7C2, which our SPU2 clears on read for both cores at once), the IRQ
  enable/IRQA write order against the voice position (an IRQA set behind a voice that already passed it
  never fires), and `checkIrq` skipping a core whose info bit is still set.
- Next: one batch with `PS2X_SPU2_IRQ_LOG=1` (low volume: IRQA/enable writes and raises) until a hang, to
  see whether the last re-arm wrote an IRQA the voice had already passed, or the IRQ was raised and not
  dispatched. Check PCSX2's IRQINFO read and IRQ re-trigger rules in its source before changing ours.

## Team meeting 11 and the SPU2 IRQ log (2026-11-29, evening): correction
Brief and answers: `work/codex/brief-spu2chain.md` (+ `-addD.md`), `spu2chain-codex.md`, `spu2chain-groq.md`
(OpenRouter: daily quota, 429).
- Codex ranked IRQINFO clear-on-read first, handler latency second; Groq ranked D (handler entering the
  driver's CpuSuspendIntr section, leaving the stream IRQ disabled) first. Code check: our IOP delivers
  every interrupt (SPU2 line 9 included) through `servicePendingDmaInterrupts` without looking at I_CTRL,
  unlike RPC, which waits out critical sections. A fix with a stress mode is saved, unbuilt, in
  `work/iop-irq-suspend.patch` (hardware-accurate, but nothing yet ties it to this hang).
- The IRQ log (`work/irqlog-batch.txt`, hang `work/irq8.log`, good `work/irq7.log`) refutes D and corrects the
  section above: the stream IRQ chain never stops. Core1 IRQ raises, IRQA re-arms (0x2808/0x2c08) and enable
  toggles run at ~10/s to the end of the hung run (796 raises vs 725 in the good one). Line 9 IS the stream
  IRQ. Lines 36/40 were silent because the IRQ-mode refill transfers by PIO (mode 8); only thread-side
  refills use DMA, and those happen when a new stream starts.
- So the real difference: in the good run a new stream starts at ~40 s (ring drops to 0x9000, thread-side DMA
  refills, event flag 4 = 1) and the EE loader leaves state 4. In the hung run no new stream ever starts; the
  old stream keeps playing (the music the player hears). The hung run's stream paused and resumed ~10 s
  earlier (EE status 0x43, fill 0x23800 at 30 s). Lead: an ordering race between the EE loader's commands and
  the driver (state 4 waits for a change that already happened, or a start command is dropped/overridden).
- Next: read the EE loader's state-4 code (local Ghidra; game code, never sent out) to learn which command it
  sends and which status field it waits on, then compare the command order in hung and good runs with a
  low-volume log of the driver's RPC commands.

## Team meeting 12 (2026-11-29): the corrected evidence
Brief and answers: `work/codex/brief-newstream.md`, `newstream-codex.md`, `newstream-groq.md` (OpenRouter: quota).
- Agreed (Codex, Groq): first a command-sequencing race between the EE loader and the sound driver (a
  pause/seek still in flight when the next command comes, or state 4 waiting on a status that was already
  set or cleared). "The new stream never starts" describes the outcome, not the cause.
- Agreed next step: read state 4 and follow its command into the driver (which command, which status field,
  level or one-shot event; the pause/seek/resume and new-stream handlers' set/clear order). Then log only
  command events and status transitions, sequence-numbered, at the EE send/return and the driver's
  receive/complete boundaries, into an in-memory ring dumped at exit (no per-poll lines, no printf on the
  hot path).
- Accepted (Codex): 10 s samples are too sparse to infer order; the 0x20000 pulse may have been missed, not
  absent. IRQ counts don't prove the reader thread's refill path ran.
- Second place differs: Codex keeps interrupts delivered inside CpuSuspendIntr (`work/iop-irq-suspend.patch`)
  as a timing changer; Groq a driver deadlock in a critical section.
- Rejected (Groq): "a new-stream command is issued and then lost" (overreads one 10 s sample); a driver
  deadlock (thread 11 is in RUN state with its PC moving at every sample, and the IRQ handler runs ~10/s);
  EE/IOP ring-pointer desync (the EE reads the driver's own counters by RPC); prefixing sequence numbers into
  the guest's RPC packets (changes guest-visible data; log on the host side instead).

## The mechanism and a fix (2026-11-29, afternoon)
Evidence chain (local reading of the loader and the driver; game code stays local):
- Loader state 4 waits while the stream status shows "open, not paused" (`status & 0x41 == 1`). Before it, the
  loader sends the driver "resume" (no-wait RPC) and then "pause" (blocking RPC), and state 4 waits for the
  pause to show. Hung run's last RPCs (in-memory ring, `work/rpc1.log`): resume, status, pause, then 37k status
  polls.
- Driver pause handler: if open and not paused, set REQUEST in the stream event flag, WaitEventFlag(ACK|SLEEPING,
  OR), clear REQUEST|ACK, return. Its reader thread (lowest priority, polls, never blocks) sets ACK|PAUSED when it
  sees REQUEST. Resume clears PAUSED only.
- Flag-operation ring (`work/fopb*.log`): the reader sets ACK|PAUSED repeatedly while the handler waits, then once
  more AFTER the handler cleared REQUEST|ACK (bits before 0x40100003: no REQUEST), from a read made before the clear.
  That leaves a stale ACK; a later resume clears PAUSED and keeps it (a good run ended with flag 0x40120003). The next
  pause's wait is then satisfied at once by the stale ACK, REQUEST is cleared before the reader sees it, the stream
  never pauses, and the loader waits forever.
- Why: our fork runs RPC servers inline; `waitOutsideThread` emulates a blocking wait by running other IOP threads
  in 2048-cycle slices and re-checking between slices. On hardware the reader's SetEventFlag wakes the
  higher-priority server thread, which preempts it at that call; here the reader runs on to the slice end and can
  stop between its read and its set. Counters: pause waits satisfied 2-3 per run, failed 0, blocked 0; every wait
  saw REQUEST|ACK|PAUSED already set (0x40130043).

## Team meeting 13 (2026-11-29): the handshake evidence
Brief and answers: `work/codex/brief-staleack.md`, `staleack-codex.md`, `staleack-groq.md` (OpenRouter: quota).
- Both: the trace supports the stale-read race; both flagged the reader's 11 loop passes inside an inline handler
  as unexplained. Answered since by the code: `waitOutsideThread` runs threads in slices.
- Fix direction (both): real preemption at the wake-up. Groq: running servers on their own thread is not enough
  unless the wake preempts the lower-priority setter at once. Codex: #338 is the right direction.
- Validation (Codex, accepted): 40 clean runs is weak at 5-12%; ~60 zero-hang runs put the one-sided 95% bound
  near 5%. The "ACK without REQUEST" bit pattern is not an invariant (it shows in good runs); count the event
  instead: the reader setting ACK|PAUSED while REQUEST is clear (`stale_acks` on the describe line).
- Rejected (Groq): other games "using this driver", an `SCE_SIF_EVF_PREEMPT` flag, latency numbers and file
  paths it invented; 200-run batches (60 with the event counter is enough to decide).
- My call: a narrow fix in our own `waitOutsideThread` first (what the hardware does at this point), #338 later
  as the general change. Fork (uncommitted until validated): when an outside-thread wait becomes satisfiable by a
  call the running thread just made, that thread stops right after the call and the waiting handler resumes at
  once (`iop_emulator.cpp`; `PS2X_IOP_WAKE_PREEMPT=0` restores the old behaviour). Diagnostics in `iop_kernel.cpp`
  and `iop_rpc.cpp` (describe line only). Toolkit tests on it: ps2x_tests 544/544, IOP emulator tests pass,
  compatibility 18/18, import-version 7/7 (`ps2_iop_import_tests` does not compile on MSVC: `localtime_r`, existing).
- Validation running: 5 control replays with the fix off, 60 with it on (`work/validate-wake.sh`).
- Result: control (fix off) 5 good, stale acks in 4 of 5 runs; fix on: 59 of 59 valid runs good, 0 hangs,
  0 stale acks in 60 (`work/validate-fix.txt`). One run (fix33) was off course: it ran slow from the start (IOP
  clock ~3 s behind host by 70 s), the recorded confirm press came before the "Load complete" prompt, loader state
  0: a replay timing drift, not the hang. Fork e6c1f8d. Earlier lead parked in `work/iop-irq-suspend.patch`
  (interrupts delivered inside CpuSuspendIntr) stays a separate accuracy question.
- Next (own session): the Ru Nan check the hang was blocking; #338 as the general RPC-server change later; a unit
  test for the wake preemption in `ps2xIOP/tests`; `ps2_iop_import_tests` does not build on MSVC (`localtime_r`).

## Team meeting 14 (2026-11-29): the Ru Nan check and a GitHub backup
Brief and answers: `work/codex/brief-runan.md`, `runan-codex.md`, `runan-groq.md` (OpenRouter: daily quota).
- Exe current: the 13:04 build is newer than every fork and app source; fork clean at e6c1f8d.
- Both: one play-through is a first check of the known stop, not proof of the class; do a static audit of every
  slot pointer first (no play needed). Codex: define the decision rule up front, keep the recording as a replay
  only up to where it drifts, and look at the fork's diff before a public push.
- Static audit (`tools/py/audit_slot_pointers.py`, 4 s): every word in the boot ELF, app.bin and all overlays
  (data parts, and j/jal of code parts) that points into a slot. 3,927 targets: 1,817 registered entries, 1,988
  data-only, 121 mid-code, 1 candidate. The candidate (0x860084, efstfall) is the second instruction of its
  registered 0x860080 (an `li` before the prologue), and dozens of unrelated data parts hold the same word: a
  constant. Two padding words were also flagged before the script learned to skip zero words. 0x860530 is now an
  entry (efevt01's `gap_00860530`). Mid-code sample: round values (0x80xx08 and the like), not read one by one.
- Backup: project history scanned (258 blobs, clean). Fork diff: 38 commits of toolkit code; the content check
  flags 15 toolkit sources as generated-code shapes, and upstream's own copies of the same files trip it too
  (false positives); the game is named only in comments; no file over 1 MB. No binary release (not player-tested).
- Decision rule for the play session: pass = through the battle's end with no `missing-target` line or box; a
  `missing-target` = read the bytes at the target, add a rule for all overlays, rerun the audit; any other stop
  (hang, crash) = CLAUDE.md "How to debug a stall", not counted against this fix.

## Ru Nan play session and team meeting 15 (2026-11-29, evening): slow motion and skipping sound
- First play session after the save-load fix (`work/play-runan.sh`, recording `work/runan-play3.rec`): after the
  save loaded, the 3D story event before Ru Nan ran in slow motion with badly skipping sound. Ru Nan itself not
  reached yet. (No sound at first was Windows: the mixer had kessen2.exe muted; `work/audio-check.ps1` reads the
  default device and every app's mute.)
- Numbers: guest VBlanks 45/s over the session; one thread at 93% of a core, the next 34%, the rest idle (16
  logical cores, under half the PC busy). Build settings are the toolkit defaults (aggressive logs off).
- Team meeting 15 (`work/codex/brief-slow.md`, `slow-codex.md`, `slow-groq.md`; OpenRouter out of quota): A/B the
  fix before anything else, objective audio numbers, scene window only. `PS2X_PERF_LOG=1` already gives guest
  VBlanks/s, host fps, audio rate and underruns every 5 s.
- A/B (`work/ab-slow.sh`, replay of runan-play3.rec, 2 min each, from VBlank 2500):

  | run | wake-preempt fix | guest VBlank/s | underruns / 75 s |
  |---|---|---|---|
  | 1 | on | 39.6 | 461 |
  | 2 | off | save-load hang (no overlay loaded) | - |
  | 3 | off | 39.8 | 464 |
  | 4 | on | 39.8 | 459 |
  | 5 | off | save-load hang | - |

  The fix is cleared: same speed on and off. Both hangs were fix-off runs (more evidence the fix is needed).
- The drop starts at about VBlank 2450 (~40 s from boot), at the menus after the title, before the save loads:
  from 60 to ~35, recovering towards 48, and the sound output falls with it (48,000 to ~28,000 samples/s), so the
  skipping is the guest running slow, not a separate sound bug.
- Lead, not checked: a 2026-11-25 29-minute play log ran 60.0 VBlank/s throughout; a 2026-11-28 replay ran 46.
  Either the menus were always this slow (no earlier per-5-s numbers), or something between those builds
  regressed. Next: name the busy thread and measure where its time goes (game code, microVU, GS submission) in
  this menu stretch, which the replay reaches in 45 s; and run the same replay on an older build if one is kept.

## Team meeting 16 (2026-11-29, evening): review of the day, SOP/KB, next step
Brief and answers: `work/codex/brief-review.md`, `review-codex.md`, `review-groq.md`. Gemini (asked for by the
user) and OpenRouter were both out of daily quota (HTTP 429 on gemini-3-flash and gemini-3.8-flash).
- Review, both agree: the hang fix is validated for the hang only (nobody timed or listened); the Ru Nan fix is
  still unverified in play; the slowdown A/B is sound. Codex: the 60.0 VBlank/s of 2026-11-25 is an end-of-run
  average and cannot be compared with today's 5-second samples, so "regression" is a lead, not a finding; the 121
  mid-code audit targets were sampled, not all read (open item).
- Slips named: validation without speed or sound numbers; the first A/B batch was stopped by killing the game
  only, and the script started two more runs; build log options checked only after the slowness report.
- Rules added (global SOP §4, KB `symptoms.md` and `topics/audio.md`): every replay batch and play session logs
  the 5-second speed and sound line and the build identity (`work/replay-save.sh` and `work/play-runan.sh` now
  set `PS2X_PERF_LOG=1` and call `work/run-id.sh`); stop a batch by its process tree, then close the game
  normally, then check the card; "no sound" first check is the OS per-program mute (`work/audio-check.ps1`).
- Rejected: Groq's host profiling snapshot "at each checkpoint" as a standing rule (the 5-second line plus
  per-thread CPU on demand does it; a rule that fires constantly is noise) and its reading that verbose logs
  should be on (they must be off). Taken from Groq in changed form: close the game normally after stopping the
  script, so the end stats are kept.
- Next step, agreed order A, B, then C only if needed, then D:
  A. Name the busy thread and sample its stacks in the slow menu stretch (the replay of `work/runan-play3.rec`
     reaches it 45 s after boot; `out/kessen2/Release/kessen2.pdb` exists; one lldb session).
  B. Same stretch, per 5 s beside the speed line: EE cycles run, host catch-up jumps and cycles skipped, time in
     inline IOP pumping, VU1 programs, GS submissions; decide "EE computing" against "EE clock not advancing"
     (KB lead: checkpoint-only cycle accounting; end stats show ~50% "caught up"). Diagnostics go in a .cpp,
     never in a runtime header.
  C. Only if A and B do not explain it: rebuild an older commit in a separate tree and replay the same stretch.
  D. Ru Nan play check at full speed with the speed line on (pass rule in meeting 14).

## The slowdown: an IOP poll loop, found and fixed (2026-11-29, evening; team meeting 17)
Order as agreed in meeting 16 (A, B; C was not needed).
- A, stack samples (`work/slow-sample.sh`, `work/lldb_sample.py`: one lldb session, 20 samples of every
  thread, 65-75 s into a replay of `work/runan-play3.rec`): one thread at 96% of a core (GS thread 23%,
  window thread 7%). 10 of its 20 samples were inside the IOP interpreter (import dispatch and event-flag
  code), 5 in VIF1 unpacking, 1 in a microVU XGKICK hand-over, 1 mixing SPU2, 3 idle. lldb's detach kills
  the game on this Windows build, so sampling is the last act of such a run.
- B, counters every 5 s (`PS2X_PERF_LOG=1`: new lines `[perf:ee]` from `app/perf_split.cpp` and `[perf:iop]`
  from the fork's `iop_emulator.cpp`; all in .cpp files):

  | stretch | guest VBlank/s | IOP busy | IOP share of the EE thread | DMA (VU1, GS) | other EE |
  |---|---|---|---|---|---|
  | logos, to VBlank 1200 | 60 | 1% | 1.5% | 1% | idle |
  | title with music, 1500-2400 | 60 | 100% | 83% | 0% | 17% |
  | menus with a 3D scene, from 2500 | 33-42 | 100% | 45-60% (IOP gets 20-26 of 36.9 MHz) | 15-25% | 25-30% |

  The interpreter does about 44 million instructions a second at best and a busy IOP needs 36.9 million, so it
  eats the thread as soon as the EE needs more than the rest. Not "the EE clock is not advancing" (caught-up
  share 50-65%, but the limit is host compute), and not a regression of the wake-preempt fix; the 60.0 session
  of 2026-11-25 was the older base without the emulated sound driver.
- Who: one IOP thread, the sound driver's stream reader (thread 11, lowest priority). While a stream is
  active it never blocks: about 490,000 passes a second of "set a busy bit in an event flag, refer the flag,
  compare ring-buffer counters, clear the bit" (7.35 million refer, 2.45 million set and 2.45 million clear
  calls per 5 s). Harmless on hardware, where the IOP is its own CPU.
- Team meeting 17 (`work/codex/brief-iopspin.md`, `iopspin-codex.md`, `iopspin-groq.md`; OpenRouter out of
  daily quota): both took option 1, a generic poll-loop fast-forward behind a switch with the proof conditions
  written down, and asked for synthetic tests; cheaper import dispatch later; a game-specific hook and an IOP
  host thread rejected for now.
- Fix, fork b529546 (and 4fc2257, the DMA time counter): when the running IOP thread's loop is proven to
  change nothing, IOP time jumps to the next wake as in the idle path until something it could observe
  changes; `PS2X_IOP_POLL_SKIP=0` turns it off. Proof and checks are in the commit message and above
  `PollLoop` in `iop_emulator.cpp`.
- A/B (`work/ab-pollskip.sh`, ABBA, replay of runan-play3.rec, 2 min each, from VBlank 2500, all four on
  course):

  | run | fast-forward | guest VBlank/s | underruns / 75 s | IOP share | game fps |
  |---|---|---|---|---|---|
  | 1 | on | 60.0 | 0 | 2.8% | 28.9 |
  | 2 | off | 38.0 | 473 | 49.9% | 14.2 |
  | 3 | off | 38.3 | 467 | 50.5% | 14.0 |
  | 4 | on | 60.0 | 0 | 2.7% | 28.9 |

  The user, listening during run 1: "audio sounds good". Final exe (16:40): one more replay, 60.0 and 0
  underruns, 98.2% of IOP cycles skipped.
- Save-load batch (`work/baseline.sh`, 10 replays of `work/runan.rec`; the pause handshake runs through the
  parked thread): 10 of 10 good, fast-forward active across the load (98% skipped). Run on the build before
  the last review round, whose changes can only prevent skips.
- Tests: toolkit 544 of 544; ps2xIOP emulator tests with three new cases (a pure poll loop is skipped and
  still sees a host write; a counting loop is never skipped; a delayed higher-priority thread wakes on time).
- Codex review of the diff (the user asked; SOP: over 150 lines and timing): seven rounds
  (`work/codex/pollskip-review1.md` to `7.md`), closed with "NO ISSUES". Held and fixed: per-slice pointers
  not restored when a slice throws; kernel state compared by a hash (now exact values); RAM writers that
  bypassed the write counter (SPU2-to-RAM DMA in both SPU2s, the RAM clear on reset); the perf thread reading
  a non-atomic VBlank counter. Rounds 2 to 5 were mostly about code outside the diff's context lines; the loop
  converged once the whole files were sent (rounds 6 and 7).
- What is left of the thread at 60 VBlank/s in the 3D scenes: DMA sends 42-44% (VU1 18%, up to 300,000
  programs a second), other EE work and idle 54%. The next limit, not a problem now.
- Open small items: `EeScheduler::m_vsyncTick` is a plain integer read by the window and watchdog threads
  (make it atomic at the next full rebuild: runtime header); cheaper IOP import dispatch (string compares per
  call); the toolkit target `ps2_gs_clut_cache_tests` does not link (unresolved `ps2HostGs`, older than
  today).
- Audit open item closed: all 121 "mid-code" slot-pointer targets read by machine
  (`work/audit_midcode_detail.py`, `work/audit_midcode_cases.py`): 83 are lone words (constants), 28 point
  into the holder overlay's own data past its code, 7 are constant-shaped values (0x00808080 and the like)
  held by overlays of other slots that land in straight-line code (no block start), and 3 are one real jump
  table in overlay 004, whose resume cases are in the generated code. No missing entry.

## Ru Nan play session on the fixed build, and the next limit (2026-11-29, night)
- `sh work/play-runan.sh runan-play4` on the final exe (16:40; fork b529546): the user loaded the save after
  Xu and played 43.7 minutes, 38 of them in and around the Ru Nan battle, until the controller's battery died
  (the game stood at a "unit defeated" prompt in the battle; closed normally, end stats written).
  155,859 VBlanks at 59.49/s on average; no `missing-target` line, no message box, no `[iop:wait]` give-up, no
  hang. Slot 0x860000 held sopen, politact, warconf, efdet01, efikki, efihasha, efevt16, eftanki, efevt04,
  efevt39 in turn (15 overlay loads).
- Against the pass rule of meeting 14: not a pass yet. The battle's end was not reached, and efevt01 (overlay
  041, the one whose 0x860530 was the old stop) was never loaded in this session. Three other event overlays
  of the same family ran through efbase without a missing target, and the static audit is clean, so the
  class looks fixed; the play-through to the battle's end is still owed.
- Recording for later checks: `work/runan-play4.rec` (3,793 lines) from the card in
  `work/saves/mc0-before-runan-play4` (the play did not change the card). It reaches big battle scenes; expect
  it to drift inside the real-time battle as earlier recordings did.
- New symptom, the user's words: "slight stutter with big battles", "stutters during volley", "raid special
  stutters too", "cpu show unoptimized core use". Measured in the same log: 24 of 522 five-second lines under
  57 VBlank/s (lowest 46.0), 439 audio underruns, in six clusters (VBlanks 27,000-28,000, 31,100,
  34,700-36,100, 48,100-49,400, 57,200-59,600, 76,900-78,200).
  - In those lines the game thread is full: IOP 3.5% (never above 6% all session: the poll-loop fix holds),
    DMA sends 29.0% (VU1 13.1%, about 220,000 programs a second), everything else on the thread 67.5%
    (recompiled game code, HLE calls, scheduler), game frames 11.2 a second. Battle lines at full speed have
    the same shares but with idle time inside "rest" and 18.8 game frames a second. The build is /O2 with
    inlining; "unoptimized core use" is one thread doing all guest-side work, by design.
  - Lead, read in the code, not measured: `EeScheduler::processDueDeadlines` chains each VBlank from the last
    one's host deadline, but a VBlank that fires more than one period late is re-anchored to "now", so that
    VBlank's worth of guest time is dropped (the comment says why: no fast-forward after an overload). Events
    fire only at checkpoints, and a DMA send is host code with none inside. At 11 game frames a second the
    29% DMA share is about 26 ms per frame; if one send takes longer than 16.7 ms, the VBlank inside it is
    late by more than a period and is dropped: about one VBlank a frame, which is the size of the dips
    (60 to 46-51), and each dropped VBlank is 16.7 ms of sound never made (the underruns).
  - First checks for the next session: count re-anchored VBlanks and the longest single DMA send per 5 s
    beside the speed line (in .cpp files), replay into a battle, and see whether dips are re-anchors. If so,
    the options to weigh in a team meeting: a bounded backlog (re-anchor only after several periods), a
    checkpoint inside long DMA sends, VU1 on a worker thread. If not, profile "rest" (an in-process sampler:
    lldb's detach kills the game, so it cannot be used on a play session).

## Battle stutter measured: re-anchored VBlanks behind long DMA sends (2026-11-29, night; team meeting 18 open)
- Counters (`PS2X_PERF_LOG=1`, new line `[perf:late]` every 5 s; fork `EeScheduler.cpp` and `ps2_memory.cpp`,
  app `perf_split.cpp`, .cpp files only): VBlanks re-anchored in `processDueDeadlines`, the largest VBlank
  lateness, EE thread idle in the scheduler's waits, the longest single DMA send and sends over 16.7 ms.
- One replay of `work/runan-play4.rec`, 700 s (`work/late1.log`; on course: overlays 4, 2, 5, 4, 6, 3, 40, 31,
  33; card restored and unchanged). Battle stretch from VBlank 9,000 (110 lines): mean 59.76 VBlank/s,
  120 re-anchors, 30 underruns, 1 line under 57 (the replay's battle is lighter than the user's play).
  - Sends over 16.7 ms: 35-99 per 5 s in battle, about one per game frame; longest 19-31 ms.
  - Largest lateness 15-27 ms (never over 2 periods). The EE thread is idle 7-21% of each 5 s in battle
    (mean 25.6%): not short of time.
  - Dips follow re-anchors: 32 re-anchors = 53.4 VBlank/s, 17 = 56.1, 9 = 57.5, 0 = 59.8. Each drops its
    lateness (17-31 ms) of guest time, and EE, IOP and SPU2 time with it (the underruns): 32 x 19 ms = 0.6 s
    of 5 s, matching 53.4/60.
- Cause: the re-anchor rule, not a short thread. A DMA send has no checkpoint inside, so a VBlank due in a
  long send fires 17-31 ms late and the rule drops the time.
- Team meeting 18 (`work/codex/brief-vblank-backlog.md`; Groq answered `vblank-groq.md`, Codex
  `vblank-codex.md` was still running at hand-over; OpenRouter out of daily quota): Groq agrees with the
  diagnosis and takes option A, a bounded backlog with K = 3 periods (50 ms), applied to VBlankStart and
  VBlankEnd alike, behind a switch; tests: ABBA replay K = 0/3, a forced lateness over K (the re-anchor still
  works), VBlank count never jumping by more than the debt.
- Next: read Codex's answer, build `PS2X_VBLANK_BACKLOG=<periods>` (0 = today's rule) in
  `processDueDeadlines`, ABBA A/B on the same replay like `work/ab-pollskip.sh` (mean VBlank/s, underruns,
  lines under 57, re-anchors over the battle stretch), toolkit tests, Codex review loop with whole files.
  Then the Ru Nan play to the battle's end (`sh work/play-runan.sh runan-play5`).
- Aside: the user's Flydigi Vader 4 dropped off USB mid-session; the cause was its mode switch on the back
  (moved by hand), not the game. Windows lists it as an Xbox 360 controller when it is on.
- PCSX2 reference (`external/pcsx2/pcsx2/VMManager.cpp`, `Internal::Throttle`): guest time stays on cycles;
  when a frame ends a full period or more late the limiter moves forward by whole periods only, keeping the
  phase, and lateness under a period is paid back. Our rule drops the whole lateness (17-31 ms). So the fix
  chains on the grid and, past the bound, skips whole periods instead of re-anchoring to "now".
- Codex (`work/codex/vblank-codex.md`) agrees with Groq: diagnosis right, option A with K = 3, same rule for VBlankEnd; test the K boundary, overdue start and end together, and event order. Meeting 18 closed: build A.
- KB check: `kb/topics/timing-framerate.md` already holds the shape (x360: "deliver a bounded number of elapsed
  vblanks after a late wake"; Xbox EngineX: a 20 ms frame paid back by a 13 ms frame after it). Nothing in the KB
  argues for re-anchoring guest time.
- Team meeting 18b (`work/codex/brief-vblank-goal.md`; Codex AGREE, Groq agree with tweaks). Decided:
  - Rule: chain on the grid (hostBase = missed host deadline) while late <= K periods; past K advance hostBase by
    whole periods to within one period of now (phase kept). `PS2X_VBLANK_BACKLOG=<K>`, 3 for the fix, 0 = old.
    Same rule for VBlankEnd. Groq's "snap to half a period" rejected: whole periods keep the phase, and the next
    VBlank is then due within a period anyway.
  - Taken from Groq: a toolkit unit test that forces lateness over K (the snap works, the VBlank count never jumps
    by more than K+1) and one just under K (no snap); report the longest run of underrun lines.
  - Goal (pass/fail), ABBA replay of runan-play4.rec, battle stretch from VBlank 9,000: with K = 3 mean guest
    VBlank/s >= 59.9, re-anchors 0, audio underruns <= 5 per 10 min, no 5-s line under 58, game_fps not below the
    old rule; toolkit tests all pass; Codex review loop closed. Then the user's Ru Nan play to the battle's end
    with no 5-s line under 57 and no missing target.

## Battle stutter fixed: bounded VBlank backlog (2026-11-29, evening; fork commit below)
- Fix: `ps2xVBlankHostBase` in `EeScheduler.cpp` (fork). A VBlank up to K periods late stays on its host-time
  grid, so the next VBlanks fire at once and the time is paid back; past K whole periods are skipped, phase kept.
  `PS2X_VBLANK_BACKLOG=<K>`, default 3; 0 = the old re-anchor-to-now rule. Toolkit test "VBlank backlog ..."
  (545 of 545). Codex review: three rounds, "NO ISSUES" (`work/codex/backlog-review1-3.md`; round 1's "advance the
  cycle deadline too" rejected: past K the time is dropped on purpose and a VBlank interval stays one period of
  cycles; round 2's counter naming fixed in a comment).
- A/B (`work/ab-backlog.sh`, ABBA, replay of runan-play4.rec 700 s, battle stretch from VBlank 9,000, 550 s each,
  all four on course, card unchanged; `work/ab-backlog-a.txt`):

  | run | rule | mean VBlank/s | min | lines < 58 | VBlanks with time dropped | underruns | game fps |
  |---|---|---|---|---|---|---|---|
  | 1 | K = 3 | 60.00 | 59.8 | 0 | 0 | 0 | 19.33 |
  | 2 | old | 59.97 | 59.6 | 0 | 15 | 0 | 19.22 |
  | 3 | old | 59.81 | 56.4 | 4 | 89 | 18 | 19.08 |
  | 4 | K = 3 | 60.00 | 59.6 | 0 | 0 | 0 | 19.47 |

  Every goal of meeting 18b is met with the fix on (>= 59.9, no time dropped, underruns 0, no line under 58,
  game fps not lower). The replay's battle is lighter than the user's play (the old rule's run 3 dipped to 56.4,
  the play to 46), so the user's Ru Nan play is still the final check.
- Game frames per second are unchanged by the fix (12-20 in big battles): that is the next limit (team meeting 20,
  VIF1/VU1 on a worker thread; first measured with the `[perf:sync]` counters in the overnight runs).

## Overnight regression on the backlog fix (2026-11-29, 20:42-22:16; `work/overnight.sh`, summary `work/overnight.txt`)
- Exe 20:42 (fix default on, `[perf:sync]` counters). All runs on course unless noted; card unchanged.
- Save-load batch: 10 of 10 good. Menus and story (runan-play3.rec, 300 s): 60.00 VBlank/s, 0 underruns, 0 black
  frames, no missing target.
- Soak, the whole 44-minute Ru Nan recording: battle stretch 2,550 s at 60.01 VBlank/s (min 59.7), 0 VBlanks with
  time dropped (max lateness 28.2 ms, under the 50 ms backlog), 0 underruns, game fps 17.8; overlays up to 43, no
  missing target. Host memory (private): 535 MB at start, 738 MB after 10 min, then flat (738-746) to the end: loading,
  not a leak.
- 4-core stress (game limited to 8 logical CPUs): fix on 60.00, 0 dropped, 0 underruns; fix off drifted off course
  early (overlays stop at 40), so the off run is not a comparison. On this PC 8 logical CPUs are no limit for a game
  that uses one main thread; a real weak-PC test needs the slowed-thread delay, not an affinity mask.
- VU1-thread feasibility (`[perf:sync]`, soak battle stretch): EE accesses to VU1 memory 0/s, D_STAT 0/s, GS
  privileged registers 0/s, VIF1 registers 36/s (max 60), DMA channel 1 registers 71/s: a few per game frame. A worker
  would need few waits; where in the frame they fall decides the overlap.

## PCSX2 reference in the Ru Nan battle, and team meeting 21 (2026-11-29, night)
- PCSX2 run, unattended (`work/pcsx2-key.ps1` presses PCSX2's keyboard bindings and screenshots its window): the
  user's save (Liu Bei, after Xu) -> story -> Ru Nan tutorial -> a large clash. PCSX2 holds 29.97 game fps the whole
  way, in the clash too: its EE thread 6.6-9.4 ms a frame (40-56% of a core), its VU1 thread (MTVU) 3.7-7.5 ms, GS
  2-4 ms (`work/pcsx2ref/s19.png`, `osd-stack.png`). Our port at the same point: 12-20 game fps, one thread ~86% busy,
  50-80 ms a frame. So the game runs at 30 there on a PS2, and our port is 3-5x slower per frame than PCSX2's EE JIT,
  mostly in "rest" (68%), not in DMA/VU1 (29%). The user's card was unchanged; PCSX2 save state in the clash:
  `D:\Tools\pcsx2-v2.8.2\sstates\SLUS-20275 (53A803AF).01.p2s` (F1 slot 1) for later reference pictures.
- Team meeting 21 (`work/codex/brief-night-review.md`; Codex `night-codex.md`, Groq `night-groq.md`): both say profile
  "rest" first; VU1 on a worker thread alone cannot reach 30 (it removes at most ~29%), decide on it after the profile.
- Path forward (agreed order and goals):
  1. In-process sampler of the EE host thread (app .cpp only, behind a switch): a thread suspends it every 1 ms, reads
     RIP (and the guest PC from the EE context), resumes; runtime/app symbols through DbgHelp and the PDB, generated
     game functions through the registration table's ranges; a shallow native stack. Measure its own overhead (on/off).
     Run it on the battle replay. Goal: a ranked list where the top 3 items explain >= 60% of "rest".
  2. Fix the top one or two (suspects: COP2/VU0 macro-mode helpers for soldier animation, the special-address check
     in every load/store, dispatch/checkpoint cost, HLE calls, a polling loop). Goal: median battle frame time down
     >= 20% on the same replay, no regression in the overnight checks (save-load, menus/movies, soak).
  3. Then VIF1+VU1 on a worker thread if still needed (design and sync counts from meetings 20 and this night).
  4. The user's Ru Nan play to the battle's end (`sh work/play-runan.sh runan-play5`).
  Target: 30 game fps in big battles, like PCSX2; claimed only when a replay sustains it.

## Profiler and three speed fixes: battle 19.4 -> 27.5 game fps (2026-11-30, early morning)
- Sampler (`app/ee_sampler.cpp`, `PS2X_EE_SAMPLE=<report>`, `_FROM=<VBlank>` default 9000, `_SECONDS` default 120,
  `_US` default 1000): suspends "GameThread" every ~1 ms, walks its stack with the x64 unwind data, resumes; names
  addresses through DbgHelp and the PDB (public symbols cover the generated code too). Cost ~24 us a sample (~2.4%).
  Reports `work/prof1.txt` (before) and `work/prof2.txt` (after fix 1).
- First profile, Ru Nan battle stretch (61,134 samples): waiting for the next VBlank 22-24% (frames just missing the
  33 ms of a 30 fps frame and waiting a third VBlank), DMA sends 24% (VIF1 UNPACK 13.9% self, vector copies of chain
  data 5.5%, XGKICK/GS hand-off 7%), VU0 micro programs (VCALLMS) through the toolkit's cycle-by-cycle VU interpreter
  22.8%, of which `resetScheduler` 7.7%.
- Fixes (fork), each measured on the same 700 s replay of runan-play4.rec (battle stretch from VBlank 9,000, 110
  lines, all at 60.00 VBlank/s and 0 underruns):

  | build | change | game fps | idle | DMA share |
  |---|---|---|---|---|
  | backlog fix (bla1/bla4) | - | 19.33 / 19.47 | 22-28% | 29-30% |
  | 59a9634 | `resetScheduler` no longer zeroes the 64 KB XGKICK buffer (twice per VU0 call) | 20.86 | 29.0% | 29.9% |
  | 0f76bc6 | VIF1 UNPACK fast path (no mask, mode 0, CL == WL, 32/16/8-bit; same bytes as the general loop) | 21.91 | 33.8% | 22.6% |
  | 2a05377 + app 9f591db | VU0 micro mode through PCSX2's microVU0 (`kzvu0Call`; `PS2X_VU0_JIT=0` = interpreter) | 27.46 | 36.2% | 28.7% |

- VU0 check (`PS2X_VU0_VERIFY=50000`: both engines on the first 50,000 calls, compared): 253 differ, almost all
  only in sticky status bits (US/SS, which microVU's flag hack skips, as in PCSX2) and a few in float lanes (the
  rounding differences Killzone's kzvu tests also show); VI, Q, clip and VU0 memory the same. PCSX2 runs the game with
  the same microVU settings. Pictures of a large clash correct (`work/shots/vu0jit1`).
- Toolkit tests 545 of 545 after each change. Codex review of the three changes (whole files): round 1 found verify
  mode not comparing R and I (fixed; P is not EE-visible); round 2 "NO ISSUES".
- Remaining gap to PCSX2's steady 30: the thread is idle 36%, so most frames now fit; the next items in the profile
  are VIF1/XGKICK hand-off and chain-data copies (DMA share ~29%). Next: re-profile on this build.
- Fourth fix (fork, GS hand-off): GIF packets and DMA chain data reuse pooled buffers instead of a new vector each
  (allocate, zero-fill, free; large ones went back to the OS). Same replay: 28.43 game fps (27.46 before), 5-s
  lines under 27 fps 21 (31 before), thread idle 40%; this run drifted onto a slightly different path (overlay 31
  not loaded), so part of the difference may be path. Codex: no issues. Tests 545/545.
- Re-run of the regression set on the microVU0 build (exe 04:16; `work/overnight.txt`): save-load 10/10, menus/story
  60.00 and no underruns, soak 60.00 VBlank/s and 28.9 game fps in battle with 0 dropped and 0 underruns, stress on
  and off both 60.00. The soak's recording ends at VBlank 82,241 (the user's controller died there); the rest idles
  on the battle map, as in the original session. Open: one 30-s memory sample at 513 s in two runs shows 1.27-1.29 GB
  committed with under 400 MB in use (back to ~670 MB 30 s later): a short-lived large allocation, new on this build.
- Where it stands: battle ~28.5 game fps against PCSX2's steady 30; the thread is idle 40%, so most frames fit.
  Remaining profile items: the GS ring copy in kzgs (the "GSOptions::operator=" lines are a folded copy routine),
  timer reads (~4%, partly the perf log). Next: the user's recorded playthrough (Ru Nan to its end first).
- Team meeting 22 (`work/codex/brief-next-speed.md`; Codex `next-speed-codex.md`, Groq `next-speed-groq.md`).
  Codex: C, E, D, B, A (measure the player build first). Groq: A, D, B, C, E (VU1 thread first). Decided: C, then D,
  then A only if misses remain; Groq's "A first" rejected: the largest-risk change before measuring the player build
  is against the measure-first rule, and the generated game code itself is only 1.65% of the thread.
  - C: a cheap frame-time counter that does not need PS2X_PERF_LOG (game frames per 5 s and frames over 33 ms, from
    the existing frame-release count), run on the player build (no perf log) over the battle replay. Pass: at least
    4 of 5 battle stretches average >= 29.5 game fps. Pass = stop speed work, validate by the user's play.
  - D if C fails: skip the arbiter's per-packet copy for PATH1 when its queue is empty and it drains at once; same test.
  - A (VIF1+VU1 worker) only if D still fails.
- Step C result (player build, `NO_PERF_LOG=1`, `work/player1.log`, 700 s replay; new `slow_frames=` in the 10-s
  `[kessen2] rate` line = frames that took 3+ VBlanks): battle 28.25 game fps at 60.00 VBlank/s (perf log costs
  almost nothing: 28.43 with it). Five stretches 29.3 / 29.3 / 25.3 / 28.8 / 28.7: none >= 29.5, so C fails.
  Shape: most 10-s lines 29.5-30 with 0-3 slow frames; a few heavy clashes drop to 20-25 (up to 200 slow frames in
  10 s). D alone (2-3%) cannot fix those; next: D, then a sampler run started at a dip (around VBlank 33,000), then a
  team meeting on A (VIF1+VU1 worker) with that evidence.
- Step 2 (decided after a sampler run inside the dips, `work/prof4.txt`, VBlank 20,500-26,500, player build): the
  arbiter copy is under 1% since the pools, so D was dropped; the cheap item with weight was `advanceEeTimers` at
  every checkpoint doing two unordered_map lookups (fromIPU CHCR in serviceIpuDma, GIF_STAT), ~4% with the IPU
  idle. Fork commit caches the two entries (generation bumped by initialize and the destructor). Player build
  (`work/player2.log`, same path as player1): 29.14 game fps (28.25), stretches 29.5 / 29.5 / 27.4 / 29.9 / 29.3
  = 3 of 5 >= 29.5 (goal 4), slow frames 782 (1,754). Tests 545/545; Codex three rounds, no issues (round 1:
  operator[] outside the try, and a new object at the same address; both fixed).
- Quick estimate for A (from the perf-log replay's dip lines): busy time per frame in the dips is 23-40 ms (mostly
  31-34), of which DMA/VU1/GS hand-off 10-17 ms; without it 13-25 ms, so all 21 dip lines would fit 33.3 ms with a
  VIF1+VU1 worker (an upper bound: 5-s averages, sync waits not counted).
- PCSX2 unlocked (F4) from the clash save state: 63-75 game fps (212-252% speed), its EE thread 97-100% and VU1
  thread 78-91%: about 2.3x headroom with VU1 on its own core; our port ~1.3-1.5x on one thread.
- Frozen tested build for the user's play: `out/play-tested` (exe 07:08, project 97f5e7b, fork bb0de91); launchers
  `work/play-tested.bat` and `work/play-vu1-proto.bat` (`work/play-build.ps1`: per session in `work/sessions/<tag>/`
  game.log with perf and slow-frame lines, input.rec, a shot a minute, the card as it was before).
- VU1 worker prototype farmed to Codex (brief `work/codex-vu1/BRIEF.md`, scratch copy `work/codex-vu1`): it cannot
  run commands or write on this Windows setup in any sandbox mode, and in stdin mode (210 KB of input) it twice
  declined, saying parts of the included files were missing (probably the input is cut). Not built; `out/play-vu1`
  does not exist yet.
- VU1 worker prototype, written here after the Codex farm-out failed (`PS2X_VU1_THREAD=1`, 2 = also wait before every
  UNPACK; off by default; fork hooks `ps2xVu1Sync`, app `vu1_microvu.cpp` worker). First build crashed at the first
  VU0 compile: kzvuInit had run on the worker after kzvuBindVu1Thread, which points that thread's VU0 registers at a
  private copy, so the real VU0 state was never initialised (lldb: GameThread in mVUcompile via mVUexecute<0>);
  init and config now stay on the main thread. Smoke test (`work/vu1t2.log`, 700 s replay, player build): no crash,
  picture correct, but 22.0 game fps against 29.1: 139.6 M of 156 M MSCALs found the previous program still running
  (programs are ~4.5 us, 220,000/s), 214 s of 700 s spent waiting; per-program hand-off costs more than it saves.
  Lesson: for many tiny VU1 programs move the whole VIF1 stream to the worker (PCSX2 MTVU; meeting 20 design) so the
  game thread queues a DMA send once, never per program. Kept as `out/play-vu1` for comparison.
- Second VU1 worker design (`PS2X_VU1_THREAD=1`): the whole VIF1 stream moves. The fork hands every VIF1 send (DMA
  channel 1 data, VIF1 FIFO writes) to `ps2xSetVif1StreamHook` as one byte block; the app's worker runs
  processVIF1Data on it in order and MSCAL runs the program there; the game thread waits only at the sync points.
  Smoke test (`work/vu1s1.log`, 700 s, player build): **29.83 game fps, 5 of 5 battle stretches >= 29.5, 29 slow
  frames** (single-thread 29.14 / 3 of 5 / 782), 60.00 VBlank/s, no crash, no missing target, a full clash drawn
  right. Worker: 20,897 sends, 231 M programs, no backpressure; the game thread waited
  67 s in 700 s, all at VIF1 register reads (12,506 of 44,450 found the worker busy). Not yet done: Codex review,
  the regression set. Kept as `out/play-vu1` (launcher `work/play-vu1-proto.bat`) for the user's play-test.

## User play on the VIF1+VU1 worker prototype: Ru Nan passed (2026-11-30, afternoon)
- `work/play-vu1-proto.bat` (`out/play-vu1`, PS2X_VU1_THREAD=1), session `work/sessions/vu1-20261130-1509` (game.log,
  input.rec from card-before, shots every 60 s, RAM at exit). The user: "No slow downs or audio clutches", "Able to
  complete the battle this time", made a second save. Log: 21 overlay loads incl. efevt01 (overlay 041, the old
  black-screen stop) and the events after the battle, no missing-target, no IOP give-up, 1 audio underrun.
  **The Ru Nan pass rule of meeting 14 is met.** Worker: 60,832 sends, 719 M programs, no backpressure.
- New report, open: "during cutscenes there are a few dancing black dots on faces" - the user's first session in
  fullscreen, so it may not be new. To split: replay this session's input.rec (from its card-before) to the first
  cutscene with the frozen build and the prototype, same window size, and compare the faces; if both show them,
  try the same at the windowed size (an upscaling artifact of PCSX2's hardware GS at a larger output?).
- Launcher fix: PowerShell 5 with ErrorActionPreference=Stop treated the game's first stderr line as a script
  error and killed the game; the game now runs through cmd with plain redirection (UTF-8 log).

## 60 fps test (2026-11-30)
- PCSX2 Unlimited only fast-forwards the whole console (vblank clock included), so it says nothing about frame ties.
  Team meeting (Codex, OpenRouter; `work/meeting-fps/`): expect a mix; test by changing the frame wait at a fixed
  60 Hz vblank, not the clock.
- The frame gate: the main loop sets the frame-busy word (gp-0x6B60) and waits; the VBlank node 0x14D590 counts down
  a skip counter (gp-0x7FA8), then clears busy and flips. The main loop rearms the counter each frame from the frame
  interval (gp-0x7FAC), set once at graphics init by 0x14D8A0(1). That setter also stores fps = 60/(n+1)
  (gp-0x7FA4), seconds per frame (gp-0x7FA0) and their squares. Hundreds of functions read fps and seconds per
  frame; the frame counter gp-0x6B54 (+1 per frame) has ~10 reader functions.
- Switch `PS2X_FRAME_INTERVAL=N` (app/kessen2_overrides.cpp; 0 = 60 fps), launcher `work/play-fps60.bat`.
  User's play (`work/sessions/dev-fi0-20261130-1626`): 60 fps in light scenes, ~30 when frames run long (a frame
  over 1 VBlank waits for the next). Sound normal speed; in-engine cutscene character animation double speed; the
  camera zoom at its own (normal) pace, so it misses its target (the zoom on Mei lands to the left). So: mixed
  engine. Camera follows seconds-per-frame; the character animation steps per frame.
- Next: find the animation clock of the in-engine cutscenes (start with the frame-counter readers, then a RAM
  scan at interval 0 vs 1 for words that advance per frame) and step it by seconds-per-frame or every other frame.
- Notes review (2026-12-01): the 12 frame-counter readers all use it modulo 3-72 (UI blink/pulse, probably "every
  3rd frame" jobs): none is the animation clock. Expected but unmeasured: with N = 0, stretches that overrun to 30 fps
  run everything on seconds-per-frame at half speed (the value stays 1/60).
- Frame-rate team meeting (`work/meeting-fps2/`, Codex + Nemotron): both keep 30 as default and roll 60 out per scene (menus and
  map first), both want the animation step found and scaled, both reject interpolation (D) for now. Codex: adaptive
  timing plus scaling the animation step by the ELAPSED vblanks (/2), which also covers overruns; don't halve the
  modulo readers wholesale (some may be gameplay schedules). Nemotron: per-scene policy only, no adaptive switching
  (rejected points: N changing mid-frame can't upset the flip, the counter is re-armed after the frame; --selftest
  does not replay). Decided: variable step, not switching N: keep N = 0 and each frame set fps and seconds-per-frame
  from the previous frame's elapsed vblanks (the setter's derived values written directly, N untouched, or the
  setter called and N put back); animation step x elapsed/2.
- Order: (1) measured baseline: replay a 30-fps session to its first in-engine cutscene at N = 1 and N = 0, per-second
  log of vblanks per frame, N and the two timing globals; (2) find the animation step: per-second call counts at 30
  vs 60 (probes), then RAM diff at matched scene events, then write tracing on the character's data; (3) variable step
  + animation scaling behind the switch; (4) the measured table (anim phase, camera, fades, UI blink, map clock) at 30
  and 60 from the same replay; (5) menus and map first, cutscenes after, battle when it is fast enough.
- Baseline (2026-12-01, `work/fps-baseline.sh`, session tested-20261130-1545 replayed from its card-before, 110 s,
  logs `work/fpsbase-n1.log` / `fpsbase-n0.log`, shots `work/shots/fpsbase-n*`). gp = 0x253270, so the interval is at
  0x24B2C4, fps at 0x24B2CC, seconds per frame at 0x24B2D0. N = 1: 30.0 throughout, on course (same 7 overlays,
  ends in battle). N = 0: menus and movies 33-52, the Mei cutscene banner 60, the battle (tutorial) exactly 30 with
  caught_up ~45% (frames of 17-33 ms wait for the second VBlank: port-bound, and seconds-per-frame then says 1/60 for
  a 1/30 frame). It went off course in the first 20 s (overlay order differs, ends in the tutorial battle): the menus
  react per frame, so a 30-fps recording cannot drive a 60-fps run through menus.
- So matched comparisons need one run that switches mid-way: replay at N = 1 to a vblank just before the scene, then
  write N = 0 and the derived values (fps, seconds per frame, squares) directly at that vblank (planned switch
  `PS2X_FRAME_INTERVAL_AT=<vsync>`); run A without the switch, run B with it, both in step up to that point.
- Built and run (2026-12-01): `PS2X_FRAME_INTERVAL_AT=<vsync>[:N]` (app/kessen2_overrides.cpp; one-shot, fires at
  the first frame release at or after that absolute VBlank on the game thread, writes the setter's five words with
  its formulas, logs old/new values read back, the next 8 release VBlanks and a recheck 60 VBlanks later). The
  host-computed floats match the game's own bit for bit (run A writes N = 1: hex identical). Run A (`1860:1`) and
  run B (`1860:0`), logs `work/fpsmatch-a.log` / `fpsmatch-b.log`, shots `work/shots/fpsmatch-*`: screenshots 0-30 s
  identical, the same 7 overlays in the same order to the end, all 65 recorded inputs used in both: in step. B's
  cadence changed at once (releases at +1, +2, ... VBlanks, no extra 2-VBlank frame) and nothing rewrote the values.
  B ran 53-60 fps in the cutscene stretch, 29-30 in the battle. The cutscene pictures differ from 40 s on (A: Mei
  waving; B: a dark close-up; at 50 s A is black, B shows the map arrow): the in-engine cutscene runs ahead at 60.
- Next: RAM snapshots of A and B at the same VBlanks inside the cutscene (a `PS2X_RAM_DUMP_AT=<vsync>,...` option),
  then words that advance twice as fast in B per VBlank = per-frame clocks; per-second call counts of candidate
  functions in A vs B; then write tracing on the character's data.
- Snapshots (2026-12-01): `PS2X_RAM_DUMP_AT=<dir>|<first>:<step>:<count>` (app/kessen2_overrides.cpp; copy at a frame
  release, written on a background thread; index.txt with vsync, frames, host ms). Runs fpssnap-a / -b (switch at
  1860, snapshots 1850-2150 every 10, `work/ramdumps/a|b`, ~2 GB, game data, local only). Snapshot 1851 byte-identical
  in A and B; at 1861 the first difference is the interval word. Classifier `work/ramrate.py` (plain Python, ~80 s),
  output `work/ramdumps/rates2.txt`. Validation: frame counter 0x24C71C rises 0.50/vblank in A, 0.90 in B (B drops some
  frames), so per-frame values show ratio ~1.8-2.0, not exactly 2.
- Per-frame candidates (ratio ~2): (1) in the event overlay's data (evs.bin, slot 0x7F1800): 12 floats 0x80323C..
  0x804700 counting 0 -> 101 (A) / 206 (B), and 0x803094 / 0x814434 0 -> 3030 (= 101 x 30) / 6180, 0x815854 -> 3300,
  0x815858 -> 3600 in 2 steps: looks like the event script's timeline in frames (guess); (2) ten ints 0x17755CC,
  0x177897C, 0x17794CC ... 0x17854BC (spacing ~0xB30-0x2FB0) counting 0 -> 110 / 225: per-object counters, maybe the
  characters' animation frames (guess); (3) floats 0x1768xxx / 0x176Axxx 0 -> 0.19-0.58 (ratio 1.8-2.3) and a group
  at ratio 1.27-1.6 that level off near 1.0-1.13 / 100-160 (capped blends, guess).
- Real-time (ratio 1.00, many small steps): 691 words, e.g. 0x2A5E88 0 -> 71.2 in both, with copies at 0x2C9688 and
  0x425E88 (double/triple-buffered scene data; the camera's path is a guess).
- Next: hardware watchpoints (lldb) on 0x803240 (timeline float) and 0x17755CC (object counter) in run B, first on the
  frame counter 0x24C71C as a check, to name the writers; then read those functions locally.
- Watchpoints (2026-12-01, `work/fps-watch.sh`, `work/lldb_watch.py`; the exe logs `rdram host base`; lldb attaches
  2 s after the switch in run B; the game closes when lldb detaches). Frame counter check: written by 0x153BA0 from
  the VBlank handler chain (0x1B67B0 -> 0x1B6670). 0x803094 (+30 per frame) is written by the event overlay's 0x7F5260
  (called from 0x7F4DA0): it adds a literal 30.0 per frame and divides by the game's fps before use, so that timeline
  is already frame-rate independent (its doubled rate is harmless). 0x803240 and 0x17755CC (+1 per frame) are written
  through the runtime's shared store helper (lldb names it FUN_00104F40 = libmpeg _motionVector: wrong, nearest
  symbol, no unwind info); r15 held the return address 0x140328 of the call at 0x140320 in 0x13FDD0 to 0x15BFA0 (a
  skeleton evaluator: per-bone 0x40 matrices from the time in $f12 = obj+0xB8).
- The animation clock: 0x13FDD0 (object update, called from the event overlay 0x7F5610 and battle overlays 012-014)
  loads the object's animation speed obj+0xF8 into $f21 (and $f22) and adds it to the animation time obj+0xB8 once
  per frame (0x1403CC, 0x1404DC; subtracts at 0x140400 for reverse), never scaled by fps / seconds-per-frame. Nothing
  writes obj+0xF8 in that function. Planned fix (switch, off by default): a host wrapper on 0x13FDD0 that scales
  obj+0xF8 by 30/fps (fps from 0x24B2CC) around the original call and puts the value back afterwards; factor 1 at 30
  fps. Then a snapshot pair to check 0x803240 and the 0x17755CC counters drop to ratio ~1, and the user's eye test.
- First fix tried (2026-12-01, `PS2X_ANIM_SCALE=1`, wrapper on 0x13FDD0 scaling obj+0xF8 by 30/fps around the call).
  Pair fpsfix-a / -b (`work/ramdumps/a2|b2`, `rates-fix.txt`): at 30 fps RAM byte-identical to the run without it; at
  60 the animation times (0x803240 ...) now advance at the 30 fps rate (0 -> 101 in both), but ~630 words that kept
  real time before now run at half rate (0x2A5E88 0 -> 71.2 at 30, 0 -> 35.6 at 60): obj+0xF8 is ALSO a scale. The
  update passes it (and a second load of it into $f22 at 0x13FF78) to the VU0 vector-times-scalar helper 0x127B58 on
  the rows of two matrices: 8 calls, return addresses 0x13FF08 (negated, mirrored case), 0x13FF20, 0x13FF30,
  0x13FF40, 0x140040 (negated), 0x140058, 0x140068, 0x140078. The helper has ~470 other callers. The ten int counters
  (0x17755CC ...) still count per frame (readers unknown). One "did not return straight to its caller" at object
  0x803860 (logged once).
- Team meeting on the fix shape (`work/meeting-fps2/fix-*.md`, Codex + Nemotron): both choose option 1, keep the
  update wrapper and also wrap 0x127B58 so the 8 known return addresses get the unscaled value; a next experiment,
  not a proven fix. Codex: check camera, sound, battle overlays and the mirrored and reverse cases; identify the ~630
  words and the counters' readers. Rejected from Nemotron: the update moving with overlays (it is resident code at
  fixed addresses) and a per-frame matrix-norm log (the snapshot pair measures the same). Refinement: the helper
  wrapper puts back the update wrapper's saved original value (sign kept for the negated calls) instead of multiplying
  by fps/30, so the matrix scale is bit-exact at any rate.
- Second fix (2026-12-01, same switch `PS2X_ANIM_SCALE=1`): plus a hook on 0x127B58 that puts back the original value
  only when (1) $ra is one of the 8 call sites, (2) the update wrapper is active and changed the field, (3) the
  scalar is exactly the scaled value or its negative; all other calls untouched. Pair fpsfix2-a / -b
  (`work/ramdumps/a3|b3`, `rates-fix2.txt`): 30 fps RAM byte-identical to no fix; same overlays in both; no "wrapper
  not active" or "value mismatch" lines. Half-rate words 630 -> 0; 0x2A5E88 back to 71.2 in both. Animation time
  0x803240: 30 fps 0,1,21,...,101; 60 fps with fix 0.5,...,97.5 (no fix: 206). The 3.5% shortfall is the stretches
  where B dropped below 60 (each frame still steps 1/60): the variable-step part (step by the VBlanks the frame really
  took) is still to do. Still per-frame: the ten int counters (ratio 1.94; readers unknown), the event timeline
  0x803094 (harmless, divided by fps), the frame counter. The exit stats line (atexit) did not print: the game ends
  another way; print it from the run-ended path instead.
- Elapsed-time step (2026-12-01, same switch): E = VBlanks the previous frame took (measured at the frame release);
  the fps / seconds-per-frame globals stay 60 / 1/60. Animation: F x E/2 (E capped at 4, capped VBlanks counted).
  Event timeline (overlay #2 0x7F5260, hooked through the overlay table, `replaceOverlayFunction`): T1 0x803094 is
  read for the pose before the +30 and only for the end check after, so it is corrected after the call to
  before + 30 x E; T2 0x803064 is used after its +30 in the same call, so it is pre-adjusted by 30 x E - 30 and the
  adjustment is taken back if the call did not add. Stats line at run end (`[kessen2] anim scale stats`, `elapsed
  step stats`). First build used 15 x E: the timeline ran at HALF speed at 60 (the divisor is the fps global = 60,
  so +30 is already right for E = 1); Codex's review missed it too, the value comparison caught it.
- Numerical assertions (`work/fps-assert.py <30fps dir> <60fps dir> [<30fps no-fix dir>]`): each timing word's median
  rate per VBlank (first rising step left out; snapshots land +-1 VBlank off target) must match the 30 fps run
  within 2 %, and 30 fps must be byte-identical to no fix; exit 1 on any failure. Proven on the three runs: no fix
  FAILS (animation 1.800, timeline 0.900), the 15 x E build FAILS (timeline 0.500), the fixed build PASSES (animation
  1.000 both records, timeline 1.000, 30 fps byte-identical). Run it after every timing change; add a row for each
  timing value a change touches (still missing: a seconds-per-frame reader such as the camera).
- Fixed run fpsfix4-b (`work/ramdumps/b5`): frames by VBlanks 1=1453 2=537 3..8=3 >8=2, 96 VBlanks capped for
  animation (two load stalls); helper fixed at sites 0x140058/68/78 5,423 times each, at 0x13FF20/30/40 twice,
  0x13FF08 / 0x140040 (mirrored) never; 3 helper calls at a site while the wrapper was not active (left alone: the
  field had already been put back); 1,952 of 5,426 scaled updates did not return straight to the caller (the
  animation rates still pass). Still per frame: the ten int counters.
- User's play (2026-12-01, `work/sessions/dev-fi0-anim-20261201-0957`, fix on, VU1 worker thread, 1x): Mei's cutscene
  timing perfect. Battle start ~30 fps for ~15 s (port speed, caught_up 40 %), then ~60 in the small battle. A cape
  fluttering too fast and looking broken, in the war council (warconf.bin, 3 characters around a desk), two
  cutscenes before the battle.
- Cape (snapshot pair fpswar-a/-b in the war council, VBlank 3310-3600, `work/ramdumps/wa|wb`, `rates-war.txt`):
  per-frame suspect 0x16B04A0 (float, +2.6e4/VBlank at 30, +5.2e4 at 60, ratio 2.04). Watchpoint: written through
  the store helper; the return address at rsp names the caller 0x166F10, a damped spring between two particles
  (VU0: spring vector, rest-length term via vrsqrt, adds the impulse to particle A and subtracts it from B): cloth.
  Its driver 0x16A920 (3,800 bytes, the cloth step, called from 0x16CA40) takes the time step in $f12 from the cloth
  object (+0x120 in the caller), divides it by the substep count (obj+0xFA) and uses 1/dt: a per-object constant,
  not the fps global, so at 60 fps the cloth gets two full steps per 1/30 s. 0x16AB804 (also ratio ~2, 3-4 steps)
  is a pose value from the skeleton chain (0x13FDD0 -> 0x15BFA0 -> 0x159070 -> 0x15B480 -> 0x1569B0), not cloth.
- The cloth update 0x16CA40 (1,228 bytes, called from 0x171600; a0 = cloth object) reads the time step obj+0x120 on
  every path: the 5-call warm-up loop into 0x16A920 (then obj+0x7FC = 0), the per-frame step into 0x16A920, and
  a branch at 0x16CB6C that takes 1/step itself; nothing in the game writes obj+0x120 with an FPU store. Planned cloth
  fix (same switch): a wrapper on 0x16CA40 that scales obj+0x120 by E/2 around the call when unlocked and puts it
  back after (as for the animation speed), so every path sees the same step. Open: the warm-up loop would also run
  with the smaller step (settles half as far in the first frame). Check: snapshot pair in the war council,
  0x16B04A0 as a new row in fps-assert.py, then the user's eye test.
- Cloth fix, first try (step obj+0x120 x E/2 around 0x16CA40, run fpswar2): ratio 2.10 -> 1.87 only. The spring
  0x166F10 applies a fixed impulse per step with no time step in it, so the cape's speed follows the number of steps.
  Second try (built 10:21, run fpswar3, `work/ramdumps/wa3|wb3`): the cloth keeps the game's 30 steps a second; at
  each frame release the frame gets a step budget E/2 (remainder carried, at most 2, a long stall not made up); the
  wrapper on 0x16CA40 skips the update when the budget is 0 (returns to the caller; 0x171600 ignores the result) and
  runs it twice when 2. Stats: 1,858 steps run, 1,428 skipped, 2 doubled. fps-assert.py --scene war: cloth
  accumulator 0x16B04A0 ratio 1.006 PASS; 30 fps byte-identical to the run before any cloth change PASS. Scene loads
  unchanged. Watch in the eye test: the cape keeps its pose on skipped frames, so if its attachment to the body is
  set inside the cloth step it may trail a moving character by a frame at 60.
- User's eye test of the cloth fix (2026-12-01, `work/sessions/dev-fi0-anim-20261201-1028`, F12 shots in
  out/kessen2/Release/Screenshots 10-29-55 .. 10-30-28): the purple cape (character with the horned helmet, back to
  the camera in the war council) is "still tweaking out". Cloth steps run 4,943, skipped 4,943 (exactly 30 a second),
  so the step rate is right and the remaining fault is something else. Not known yet: whether the cape looks the same
  at 30 fps in the port (a fault that predates the unlock) or only at 60 (e.g. the cape's anchor following the
  body every frame while the cloth steps every other frame). Next: the user's eye test of the same scene at 30 fps.
- 30 fps check (2026-12-01, `work/sessions/dev-20261201-1032`, same dev build, no unlock or fixes, `work/play-dev-30.bat`):
  the user sees the same cape twitching at 30 fps. So it predates the unlock and is a separate fault (the 60 fps
  cloth fix stands: 30 steps a second, assertion PASS). The user does not remember whether the original game did it.
  Next for the cape: PCSX2 as the reference (the same war council scene); if PCSX2 shows a calm cape, it is a port bug
  in the cloth path (VU0 macro maths in the spring 0x166F10 / step 0x16A920 are the first suspects).
- PCSX2 reference (2026-12-01, PCSX2 2.8.2, the user's own PCSX2 card, VU clamp mode not at its default): the cape is
  calm ("it's right in pcsx2"); screenshots D:\Tools\pcsx2-v2.8.2\snaps\Kessen II_SLUS-20275_20261201103613..103636.png.
  So the cape twitch is a port bug in the cloth path, at 30 fps too, separate from the unlock: its own task.

## Widescreen 16:9 (2026-11-30, evening)
- PCSX2's patch for this game (patches.zip, SLUS-20275_53A803AF.pnach, "Widescreen 16:9", works in the emulator per
  the user): one word, 0x156F84 `lui v0,0x3F80` -> `0x3F40` (1.0 -> 0.75), plus gsaspectratio=16:9. 0x156F10 builds
  the 3D projection matrix at $a0 (por s0,a0); [0][0] = 1.0/f22, and the closing matrix multiply only touches Z/W.
- Ours: `--aspect 4:3|16:9|21:9|<number>` (app/main.cpp). A wrapper on 0x156F10 runs the game's function, then scales
  matrix[0][0] by (4/3)/aspect (0.75 at 16:9, the patch's value); the fork's present loop fits a box of that aspect
  (`ps2SetDisplayAspect`, ps2_runtime.cpp, no header change) and opens the window at that shape. Without --aspect
  nothing changes. No code regeneration.
- The user: the VU1 worker prototype is the main build from now on. out/play-vu1 refreshed (old exe kept as .old),
  work/play-build.ps1 defaults to -Build vu1 -Aspect 16:9; work/play.bat starts it.
- To check in play: 2D (HUD, menus, map, movies) is stretched to 16:9 as in PCSX2; whether that looks right and
  whether anything is culled at the side edges.

## Themed launcher and player options (2026-11-30, evening)
- The user chose: 16:9, F1 FPS, F12 screenshots, Fullscreen / Borderless / Windowed, plus internal resolution, movies at
  4:3, Borderless default with Alt+Enter, key and controller bindings with rumble, memory card backup, and the
  standard rows (launcher at start, logs, reset, quit). AI movie upscaling: later.
- Files: app/settings.cpp (kessen2.ini next to the exe), app/launcher.cpp (raylib, own window before the game's;
  layout after Crimson Skies' launcher, look after Kessen II's title cards: lacquer, gold Palatino, astrolabe rings,
  ink hills), app/player.cpp (display mode, Alt+Enter, F1, F12, movies 4:3, bindings mapper, rumble), app/win_platform.cpp
  (Windows calls apart from raylib.h: XInput, Explorer, log redirect). Fork: ps2MpegPictureCount (MPEG.cpp),
  g_ps2xPadActDirect (Pad.cpp), ps2SetDisplayAspect (ps2_runtime.cpp); no header changes.
- Player mode = a start without --seconds/--replay/--input/--selftest: test scripts keep their old defaults.
  Player mode defaults to --gs pcsx2 and PS2X_VU1_THREAD=1; K2_GS_UPSCALE from the setting. Esc no longer closes the
  window (raylib's default exit key, which also was Circle).
- Codex review (work/codex-launcher): 4 rounds to "no issues"; real finds: inline comments in the ini were parsed as
  values; movies accepted any value; the screenshot-hook finding was rejected with raylib's source.
- Not yet: recomplauncher.json, a message box when the disc image is missing (player mode logs only), the HUD at 4:3.

## Graphics options, resolutions, and the battle hitches (2026-11-30, late evening)
- Launcher: Resolution row (the monitor's modes, Desktop default), aspect Auto/4:3/16:10/16:9/21:9/32:9, Graphics page
  (internal resolution, renderer D3D11/D3D12/Vulkan, AA off/FXAA/SMAA, texture filtering, anisotropic, edge AA), volume;
  F3/F4 change internal resolution live (kzgsUpdateConfig). Settings reach kzgs as K2_GS_* variables.
  Check runs (`work/gfx-test.sh`, `work/shots/gfx`): D3D12 and Vulkan open and match D3D11 pixel for pixel; FXAA and
  SMAA change the picture; anisotropic, Nearest and edge AA unproven in the intro scenes (battle check by eye).
- Fork fix: the present path cut upscaled host frames to their top-left 640x512 (looked like a zoom); the texture now
  follows the frame size. The face dots are gone at internal resolution >= 2x (symptoms table).
- Team meetings 23-23c (`work/meeting-perf/`): per-frame counters (`[perf:frame]`, app/frame_stats.cpp) on the battle
  replay: 99.6% of frames fit 33.3 ms; 36 near-misses in heavy clashes; 21 frames over 100 ms with 77-106 ms "blocked".
  Stall trace (`[stall]` lines; CD counters in the fork): no CD reads in those frames; the main guest thread is in the
  game's heap free routine, a linked-list walk (5 instructions a step, ~1,850 blocks, many frees in one frame).
  Cause: every loop back-edge checkpoint charges a flat 32 guest cycles (the 8-cycle dispatch charge is separate), so
  the walk ran ahead of real time in guest cycles and the scheduler slept: 4-9 VBlanks per hitch.
- Fix: `ee_loop_cycles` (kessen2.ini, `--ee-loop-cycles`, fork `PS2X_LOOP_CYCLES`), player-mode default 8; test runs
  keep 32 unless the variable is set. Proof of concept (`work/loop-compare.sh`, VBlank 9,000-23,000): 32 -> 29.80 fps,
  12 frames over 100 ms; 8 -> 29.92, 0 (6 at ~55 ms); 0 (diagnostic) -> 29.96, none over 50, but a loading screen 3.2 s
  instead of 1.0. Regression at 8: save-load 3/3 good, menus/story/movies same scene loads, 60.00 VBlank/s, 0 underruns,
  pictures identical to the 32 run through 160 s. Codex reviews: no issues (trace, settings; small hardening applied).
- Not yet: K=4 (would remove the ~55 ms frames), per-loop instruction-count charges in the recompiler (exact, but
  big-body loops would get more expensive), the HUD at 4:3.
- K=4 (2026-11-30, night): battle stretch 29.95 fps, 0 frames over 50 ms (K=8: 6 at ~55 ms, now 40-48 ms), loading
  frame 1.04 s (same as 32 and 8; K=0 3.17 s). Regression: save-load 3/3 good, movies/story same scene loads, 60.00
  VBlank/s, 0 underruns, story-scene shots the same moments (small real-time animation drift). Default is now 4.
- Clash profile (2026-11-30, night): sampler on the battle replay (work/runan-play4.rec, K=4, VU1 worker, GS 4x) over
  VBlank 22,405-26,005, the heavy-clash windows with the remaining 33-48 ms frames: `work/prof-clash.txt` (30,794
  samples), run log `work/profclash.log` ([perf:frame] lines). First look: 58% waiting (idle/sync), memmove 8.4%,
  memchr 3.3%, advanceEeTimers 2.4%, NtFreeVirtualMemory 1.6%. Analysis handed to a new session.

## Clash profile analysis (2026-11-30, night)
Source: `work/prof-clash.txt` (VBlank 22,405-26,005), compared with `work/prof4.txt` (before the VU1 worker).
Busy time = samples outside `RtlSleepConditionVariableSRW` (idle VBlank wait 13,115 + VU1-worker sync 4,918):
12,587 of 30,794 samples. One sample is ~1.9 ms of wall time (the sampler got ~510 samples/s), so a share of all
samples x 33.3 ms = ms per game frame.

**Caveat: the profiled range has no late frames.** `loop-compare.sh 22400 26000` gives 0 frames over 33.3 ms in both
`profclash.log` and `loop4.log`; the 33-48 ms frames sit in VBlank ~9,600-21,000 (9,000-21,500: profclash 12, loop4 22). The
profile still shows the per-frame costs; the clash frames send larger VIF1 chains, so item 1 grows with them.

Ranked (share of busy time):
1. **VIF1 chain buffers are no longer recycled: ~36% of busy (up to ~45% with the heap frees).**
   `_Insert_counted_range` 4,477 samples inclusive (14.5% of all; was 2.8% in prof4), all from `PS2Memory::writeIORegister`
   <- `submitDmaSend` <- `sceDmaSendI`; under it `memmove` 2,584, `memchr` 1,024 (both leaf <- insert), `_Change_array`
   494 (reallocation). `NtFreeVirtualMemory` 501 (<- "RtlCharToInteger", a misnamed heap internal), `free_base` 652 and
   `RtlSizeHeap` 857 are big-block frees, most likely the old arrays dropped while the vector grows.
   Cause: fork `ps2xRuntime/src/lib/ps2_memory.cpp` builds each chain in `chainBuf = takeChainBuffer()` (395878a: spare
   buffers so a send reuses capacity). With the VU1 worker on, the VIF1 stream hook (260489c, line ~2508) moves
   `p.chainData` to the worker (`app/vu1_microvu.cpp` `streamHook` -> `StreamJob::bytes`), which frees it, so
   `recycleChainBuffers` sees capacity 0 and every send regrows a vector from empty: ~25 reallocations to the average
   3.8 MB per send (`[vu1] worker stream: sends 16786, MB 63540`), each on fresh pages (page faults, zeroing).
   Fix: the worker hands the emptied vector back. Fork: `ps2xRecycleChainBuffer(std::vector<uint8_t>&&)` in
   ps2_memory.cpp, a mutex-guarded spare list that `takeChainBuffer` also drains; raise the 8 MB cap (clash chains may be
   bigger; keep the count cap). App: call it after the worker finishes a job, declared in vu1_microvu.cpp like
   `ps2xSetVif1StreamHook` (no runtime-header change, so no full rebuild). The direct-mode path that fills `bytes` from
   scratch (line ~2535) can take a spare buffer too.
   Expected: insert back to the prof4 level, ~4.8 -> ~0.9 ms per game frame in this stretch, plus part of the ~0.7 ms of
   frees; more in clash frames. That should clear most 33-40 ms frames, not all of the 40-48 ms ones.
2. **EE scheduler and timers: ~8-9%.** `EeScheduler::advanceGuestCycles` 964 (`PS2Memory::advanceEeTimers` 735 self),
   `processPendingEvents` 1,152, `checkpointDue` 853 (overlapping). ~0.6-0.9 ms/frame. Next step only after item 1: count
   calls per second and what advanceEeTimers does per call (it runs at every checkpoint).
3. **Inline IOP + SPU2: ~6.6%.** `IopEmulator::Impl::runCycles` 827, of which `mixSpu2` 466 (`IopSpu2::generate` 435).
   ~0.5 ms/frame; SPU2 mixing could move off the game thread, but it is small.
4. **Locks and clocks: ~6.7%.** `Mtx_lock/unlock` 482 (GIF arbiter / worker queue; ~190k GS packets/s),
   `QueryPerformanceCounter` 367 (likely the PERF_LOG timing; players run without it). Measure before touching.
5. Generated game code and memory accessors (`translateAddress` 393, `inRange` 259, Load/Store): the remaining ~40%,
   spread thin (top function `FUN_00104f40` 0.8%). No single target.
Not busy, for the record: `sceGsSyncPath` -> `vu1Sync` waits 4,918 samples (~2.7 ms/frame); the late-frame split shows
vu1wait ~0 in the slow frames, so it is slack, not a cause.

Proof of concept for item 1 (after the user's OK): build the fork lib + app (no game-code rebuild), one battle replay
(`work/frame-diag.sh`, same length as profclash, ~6.5 min, hands off), then
`bash work/loop-compare.sh 9000 21500 work/profclash.log work/loop4.log work/<new>.log` (the clash windows) and the same
over 22400 26000. Success: fewer frames over 33.3 ms than both baselines (12, 22) and the 25-33 ms bins shrinking; same
scene loads, 60.00 VBlank/s, 0 underruns. Optional second check: a sampler run over the same range should show the
insert near 3% of samples.

### Chain-buffer recycle fix: first replay (2026-11-30, 20:28-20:36), void
- Fix (uncommitted): fork `ps2_memory.cpp` `ps2xRecycleChainBuffer` + mutex-guarded returned list drained by
  `takeChainBuffer` (also used by the direct VIF1 path); app `vu1_microvu.cpp` worker hands `job.bytes` back after
  `processVIF1Data`. Game-thread pool keeps 16 x 8 MB, returned list 8 x 16 MB, >= 64 KB. Codex: 2 low findings (lock
  inside the noexcept's try; keep the old 8 MB pool cap), fixed; round 2 "no issues".
- Replay `work/recycle1.log` (K=4, 450 s, reached VBlank 26,847): 97 frames over 33.3 ms in 9,000-21,500 vs loop4 22,
  late frames dominated by VU1-worker wait (max 25-45 ms per 5 s vs ~10 ms in loop4), same VU1 programs/s as loop4
  (in step). The user ran something else on the PC during this run, so it does not count; repeat.
- Baseline alignment: `profclash.log` enters the battle (overlay #40) at VBlank 11,418, loop4 and recycle1 at ~8,415:
  profclash VBlank ranges are ~3,000 later than the others. Compare with loop4 (or a fresh K=4 run), not profclash.
  The clash profile's 22,405-26,005 is ~19,400-23,000 in loop4 terms.

### Chain-buffer recycle fix: clean replay (2026-11-30, 21:01; PC idle)
- `work/recycle2.log` (K=4, 480 s). The title path varies between replays: the battle (overlay #40) starts at VBlank
  11,419 here and in profclash, 8,413-8,419 in loop4/recycle1, so compare battle-aligned ranges (240 s from #40).
- Frame-time bins (ms), 240 s of battle:

  | run | <=20 | 20-25 | 25-30 | 30-33 | 33-36 | 36-40 | 40-50 | 50+ |
  |---|---|---|---|---|---|---|---|---|
  | loop4 (K=4, before) | 3405 | 3284 | 486 | 23 | 11 | 5 | 6 | 0 |
  | profclash (K=4, before, sampler on) | 3631 | 3378 | 205 | 6 | 3 | 3 | 6 | 0 |
  | recycle2 (fix) | 6997 | 216 | 9 | 0 | 5 | 4 | 1 | 0 |

  game_fps 29.96, 59.99 VBlank/s, 0 underruns, same scene loads; same worker stream volume (~4 MB/send).
- Frames over 33.3 ms: 22 / 12 -> 10. The rest is now the VU1 worker: each of the 10 waits 13-15 ms on it
  (`vu1wait`), on top of ~20-25 ms of game-thread work. Next target: the worker's own time in heavy frames (VIF1
  unpack + microVU), not the game thread. recycle1 (97 late) was spoiled by another program running.
- Status: implemented, measured (1 replay). Not committed; play copy `out/play-vu1` not updated yet.

### The 10 slow battle frames: VU1 worker split (2026-11-30, 21:19; `work/slowsplit1.log`)
- New perf-log counters (uncommitted): `[perf:slow]` per frame over 33.3 ms with the worker's time in that frame
  (`app/vu1_microvu.cpp` `vu1WorkerCounters`: processVIF1Data, VU1 programs, XGKICK hand-off; `app/frame_stats.cpp`).
  Cost: none seen (battle window 11 late vs 10 in recycle2; 29.96 fps, 0 underruns). Battle at #40@8412 this run.
- Every vu1wait slow frame has the same shape: ONE VIF1 send of 6.7-7.2 MB, worker 13.6-14.6 ms on it
  (unpack/VIF ~5.2, VU1 programs ~5.3, XGKICK to the GIF/kzgs ~3.6), and the game thread waits 12.7-14.5 ms for it:
  no overlap. queue_max=1. A few slow frames (35-39 ms, vu1wait 0) have the worker 19-25 ms busy beside 1-2 MB
  sends, i.e. game-thread compute.
- The wait is the fork's HLE `sceGsSyncPath(0)` (Kernel/Stubs/GS.cpp): its VIF1_STAT read goes through
  `readIORegister` -> `ps2xVu1Sync(4)` (every read in 0x10003C00-0x10003DFF waits for the worker).
  PCSX2 MTVU (`pcsx2/Vif.cpp vifRead32`) waits for the VU1 thread only on VIF1 ROW/COL reads, not STAT; VU memory reads
  wait (Memory.cpp), and MTGS keeps PATH1 packets in EE order (MTGS.cpp semaXGkick). So under MTVU the game's
  sceGsSyncPath does not wait for VU1, and PCSX2 holds 30 fps here.
- Candidate fix (not built): MTVU-style sync, behind a switch: sceGsSyncPath / VIF1_STAT reads don't wait for the
  worker (STAT answered as idle: all data is already handed off; ROW/COL and VU memory still wait). Open questions
  before building: (1) ordering of the next frame's PATH2/PATH3 and the display flip (DISPFB, privileged GS writes)
  against the worker's PATH1 (PATH3 already syncs, kind 7; privileged writes do not); (2) whether FUN_0014d6e0 syncs
  before or after its send (guest PCs: sync 0x14D734, send 0x14D848): if the game waits on the previous frame's list,
  the overlap gain is smaller. Cheap check: read that function locally in Ghidra, or add send/sync times to [perf:slow].

### MTVU-style sync: static reading and team meeting 24 (2026-11-30, night; `work/meeting-mtvu/`)
- (a) Read locally in Ghidra: the present function 0x14D6E0 builds the list, calls sceGsSyncPath #1 (ra 0x14D734), sets
  frame-busy and polls it (ra 0x14D75C, our frame "ready"), reads the pad (0x142D10), sceGsSyncPath #2 (0x14D79C), then
  sceDmaSendI (ra 0x14D848) and swaps the 1.5 MB packet buffers. So the send is at the START of our frame window and
  sync #1 at its end: the game already double-buffers, and the 14 ms worker job should overlap ~22 ms of game work.
  The measured no-overlap contradicts that, and the 0x14D734 attribution came from a profile with no slow frames.
- (b) The display swap is done by the VBlank node (HLE sceGsSwapDBuffDc: DISPFB plus FRAME and the draw environment,
  written straight to kzgs from the game thread). If STAT answers idle, that swap can overtake the worker's PATH1 for
  the current list: half-drawn display and PATH1 drawn with the new FRAME. A guard is required.
- Team (Codex, OpenRouter): both say solve the puzzle first; G1 (a VIF1 register read right after the send blocks on
  the job just queued) most likely; guard A (the VBlank swap waits for the worker) over B. Codex adds: log enqueue-to-
  start delay and split XGKICK submission (a GIF arbiter stall would look the same). OpenRouter's lead: something
  right after the send polls VIF1_STAT (FIFO/idle). Rejected: OpenRouter's dismissal of G3 (it read the window order
  backwards).
- Next (not run): app-only timeline in `[perf:slow]` (send enqueue, worker start/end, XGKICK lock wait, each blocking
  sync's start, length, register offset and guest pc/ra), one 8-min replay. Only then decide on the switch.

### Timeline replay: the slow-frame wait found (2026-12-01, 05:37; `work/timeline1.log`)
- App-only `[perf:slow]` timeline (`app/vu1_microvu.cpp` event ring: E send queued, S/F worker job, W blocking sync
  with kind and guest ra; `app/frame_stats.cpp` prints from 40 ms before the frame release). One 480 s replay, card
  restored, battle reached (#40).
- Every vu1wait slow frame: the send (ra 0x14D848) at +1.4-2.5 ms after the release, worker starts at once (S = E),
  and 0-0.2 ms later a blocking VIF1 read waits for the whole job (13.1-17.3 ms) at ra 0x643170: a SECOND
  `sceGsSyncPath(0,0)` call, in a periodic game step (0x643100, runs when a flag is set; after the sync it calls a
  dozen setup functions). The game then does ~20 ms of work: no overlap. G1 confirmed; G2 (worker starved or lock
  stall) ruled out: S = E, longest single XGKICK hand-off 4-114 us. G3 ruled out.
- Normal frames, for comparison: send at +2 ms, the present function's sync #1 (ra 0x14D734) ~7 ms later waits the
  rest of the job (7-10 ms) and the thread then idles until the VBlank: that wait is slack.
- The HLE `sceGsSyncPath` (fork `Kernel/Stubs/GS.cpp`) polls VIF1_STAT & 0x1F000003 through `readIORegister`, which
  syncs the worker. The HLE GS stubs' register writes (`GS::writeRegister`, gs_frontend.cpp) go to kzgs at once, not
  through the worker, and nothing orders them after the worker's PATH1.
- Proposed proof of concept (not built): switch `PS2X_VU1_SYNCPATH_NOWAIT=1` in the fork: (1) the HLE sceGsSyncPath
  skips its VIF1_STAT poll (other VIF1 reads still wait); (2) guard: `GS::writeRegister` calls ps2xVu1Sync(3) before
  forwarding (not inside the arbiter drain, which holds the arbiter lock the worker's XGKICK needs). No header change.
  Measure with the same timeline: do the waits vanish or move to k3/k7 inside 0x643100's step?

### sceGsSyncPath no-wait switch: first replay (2026-12-01, 06:31; `work/nowait1.log`)
- Fork (uncommitted): `PS2X_VU1_SYNCPATH_NOWAIT=1`: HLE `sceGsSyncPath(0)` skips its VIF1_STAT poll
  (`Kernel/Stubs/GS.cpp`); guard: `GS::writeRegister` (HLE GS stubs' register writes: swap, draw env, clear) calls
  `ps2xVu1Sync(3)` before forwarding to kzgs (`gs/gs_frontend.cpp`). No header change, no game-code rebuild.
- One 480 s replay, PC idle, card restored, same scene sequence as the baselines. 240 s from the battle start (#40):

  | run | game fps | VBlank/s | underruns | frames over 33.3 ms |
  |---|---|---|---|---|
  | slowsplit1 (off) | 29.96 | 60.00 | 0 | 11 |
  | recycle2 (off) | 29.96 | 59.99 | 0 | 10 |
  | timeline1 (off) | 29.96 | 60.00 | 0 | 14 |
  | nowait1 (on) | 29.97 | 60.00 | 0 | **3** |

- Worker wait over the whole run: 40,095 ms -> 0 ms; VIF1 register reads 31,406 -> 0; the guard ran 316,074 times
  and never blocked (the HLE writes always came after the worker had finished). The remaining slow frames have
  vu1wait 0: game-thread work beside 9 MB sends (the worker overlaps 22-30 ms jobs).
- Status: implemented, measured (1 replay). Picture not yet eye-tested (tearing, half-drawn frames).
- Guard audit (all host-GS entry points): GS::writeRegister now guarded; PATH3 submits follow ps2xVu1Sync(7); PATH2
  comes only from the VIF1 interpreter on the worker; hostGs.vsync/copyFrame carry no GS state (display follows
  DISPFB, set only by the guarded swap); game writes to 0x12000000 are not forwarded to kzgs.
- Codex review (`work/meeting-mtvu/review1-5.md`): 5 rounds to "No issues". Fixed: timeline window bounds, events sorted
  by time, E recorded after the push. Answered: guard coverage (audit above). Fork ps2x_tests 545/545 (fresh exe).
- Next: the user's eye test with the switch on (half-drawn frames, tearing, missing clears); then decide on default on.

### Slow-frame CPU split: one replay (2026-12-01, 06:55; `work/cpusplit1.log`)
- New `[perf:slow]` fields (app only, plus a fork .cpp counter `ps2xEeExecutedCycles`, no header change): game-thread
  CPU (QueryThreadCycleTime), worker CPU over the same interval, unaccounted = wall - CPU - timed waits (idle,
  vu1wait), guest cycles run, game and worker logical CPU, `[perf:cores]` SMT map; `[perf:frame]` adds a 25-33.3 ms
  baseline. Limits (the user's points): CPU ~ wall rules out descheduling, not memory stalls; CPU < wall does not
  by itself separate preemption from other host waits. Guest cycles count only checkpointed guest code, so host
  work on the game thread (inline IOP, HLE) is outside them: ns_per_cyc turned out too noisy to judge contention.
- Same replay (runan-play4, 480 s, PS2X_VU1_SYNCPATH_NOWAIT=1), same 9-overlay sequence as nowait1.
- Real slow frames (no idle): 4661, 7691, 9304, 9389, 9390: CPU = wall within 0.4 ms (executing throughout), worker
  CPU only 3-6 ms in them, sends 1.6-2.6 MB, game and worker on different physical cores. Points to game-thread work,
  not worker contention. The 6.5-9 MB big-send slow frames of nowait1 did not recur as such (5 frames: a lead only).
- NEW, not in any earlier run: 18 hitches of 104-155 ms (3-4 frame periods), game thread idle 80-104 ms of it
  (blocked = scheduler idle), unaccounted 0, game_fps 29.5 in the 10-s lines that hold one (nowait1: 1 such frame,
  slowsplit1/recycle2/timeline1 1 each). Published thread state t1 pc 0x13f0b0 ra 0x15c8ec (a list walk that spins
  on a field: parked by idle skip, so a wait for a flag something else sets). Cause unknown: this build is the first
  replay of committed 467c34a (Codex-round changes after nowait1) plus the new counters. Next: A/B the same build
  without the counters to split the two.
- A/B without the counters (`work/ab-nocount1.log`, 467c34a as committed): the same 18 hitches at the same frames.
  Cause: both runs lacked `PS2X_LOOP_CYCLES=4` (nowait1 had it; outside player mode the fork keeps 32, the known
  allocator list-walk hitch at 0x13f0b0). Not a regression of 467c34a or the counters. cpusplit1's numbers are at
  loop charge 32: rerun at 4 before drawing conclusions. `work/frame-diag.sh` now defaults to 4, and
  `work/run-id.sh` warns when it is unset.
- Codex review of the counters (`work/meeting-cpusplit/review1-3.md`): 3 rounds to "No issues". Added: `[perf:cpucal]`
  every 300 frames (cycle-derived CPU vs GetThreadTimes) and `cal=ok|BAD|none` on each `[perf:slow]` line; field
  renamed `worker_lastjob_cpu` (may be an earlier frame's job). Answered: worker_ms is interval-wide on purpose
  (contention question); SMT map assumes one processor group (true here). Conclusion 1 reworded per Codex: game CPU
  close to wall, so substantial descheduling unlikely; worker CPU small in those frames; memory stalls not excluded.
- Next: one replay at loop charge 4 (frame-diag.sh default now) to judge the 6.5-9 MB big-send slow frames.

### Loop charge 4 rerun: off course (2026-12-01, 07:20; `work/cpusplit2.log`)
- Same replay at PS2X_LOOP_CYCLES=4: overlays only up to #40 (nowait1: then #55, #33); screenshots part from nowait1
  from ~150 s inside the battle, and at 440 s it waits on a tutorial dialog where nowait1 is in the cavalry clash.
  The known replay drift in real-time scenes: the heavy 6.5-9 MB send scene never ran, so no answer on big sends.
- The long allocator hitches are gone at loop charge 4 (1 idle frame >= 50 ms, as in nowait1): confirms the
  diagnosis above. 0 underruns.
- [perf:cpucal]: ratio 0.998 over the first 84 s of CPU, but 0.94-1.13 per 300-frame window: GetThreadTimes is
  charged by clock-tick sampling, so it is the noisy side at ~10 s windows. The per-window cal flag is too strict
  (it marked frame 1308 BAD); a cumulative ratio since start would be the fairer check.

### Loop charge 4 rerun 2: on course (2026-12-01, 07:33; `work/cpusplit3.log`)
- Same 9 overlays as nowait1, 1 long idle frame, 0 underruns, cpucal cumulative ratio 0.999-1.005 (cal=ok on all lines).
- The 6.5-9 MB big-send slow frames of nowait1 did NOT recur: the clash ran, its frames stayed under 33.3 ms. Frame
  histogram (all run) 20/25/30/33.3/36/40/50/66.7/100/more: cpusplit3 10111/1570/51/1/2/1/0/1/1/3, nowait1
  9874/1734/117/11/3/2/0/1/1/3: nowait1 had more 25-33 ms frames overall, so its big-send frames were near the
  budget edge in a slower run. No evidence for worker contention; none against it either (not reproduced).
- The slow frames that reproduce in every run are deterministic game events, not big sends:
  - 9343/9428/9429 (nowait1 9342/9427/9428, cpusplit1 9304/9389/9390): 38-73 ms, game CPU = wall within 1.6-3.1 ms,
    worker 3 ms, sends 1.5 MB, iop 0.8 ms, no waits. Guest work 1.75-4 Mcyc against ~1.4 for a 25-33 ms frame, at
    the same ~16-21 ns per guest cycle as busy frames (19): more work, not slower work.
  - 4678 and 7730: 35.5 ms, same shape (2.3 Mcyc). 11619: 316 ms, a load (game CPU 314 ms, no CD reads in the frame).
- Next lead: profile the 9343 cluster with the in-process sampler (`app/ee_sampler.cpp`) to name the game code.

### 30 lock for 60 fps mode (2026-12-01, `PS2X_FPS60_LOCK30=1`, uncommitted; exe 14:11)
- `app/kessen2_overrides.cpp`: per frame the work time (release to the first poll that finds the frame done) is
  measured; >= 5 of the last 16 frames over 15 ms lock the game's frame interval word (gp-0x7FAC) to 1 (even 30 fps);
  150 fast frames in a row release it to 0 (the stretch doubles, up to 8x, when the lock returns within 20 s). fps and
  seconds-per-frame globals stay 60 / 1/60, so all steps stay E-based (E = 2 while locked = the game's own 30 fps
  steps). Only acts while the game is unlocked: 30 fps mode untouched. Launcher "60 FPS" row sets it (main.cpp).
  Test aid: `PS2X_LOCK30_FAKE_WORK_MS=<ms>` adds to the measured work. Log: `30 lock: engaged/released`, stats line.
- Test: `sh work/fps-lock-test.sh` (A 30 fps, B 60 fps + lock + 22 ms fake work, war-council window) then
  `fps-assert.py --scene lock`: frame counter 0.5 per VBlank and interval word 1. Old build (wa3/wb3) FAILS both
  (ratio 2.000, word 0); new build (la/lb) PASSES (ratio 1.000, 29/29). Locked run: 1,240 locked frames, E = 2 for 1,238.
  Scene words are not compared (the locked run's scene drifts from the 30 fps run's).
- Eye test open: engage/release behaviour in battle, cape, no judder.
- Black screen at the end of the politact cutscene (2026-12-01, user's play, windowed): the game stays alive at 60 fps
  but warconf (council) never loads. Bisect: 30 fps reaches the council; 60 fps with all hooks + lock black; 60 fps
  with cloth hook off (`PS2X_CLOTH_FIX=0`, new switch) black; plain `PS2X_FRAME_INTERVAL=0` with no hooks
  (`PS2X_ANIM_SCALE=0`) black. So it is the unlock itself (a game wait or fade tied to the frame rate), not the lock,
  cloth or animation hooks; the 09:57 run passed only because the cutscene was skipped by input. Lock never engaged in
  that scene (frames ~12 ms). Next: snapshots (`PS2X_RAM_DUMP_AT`) at the black state vs the 30 fps council start, find the
  word the scene waits on. Note: in player mode (no --no-launcher/--seconds) kessen2.ini's fps60 row applies the
  60 fps switches unless PS2X_* is set explicitly.
- Black screen workaround (2026-12-01, user's test, exe 14:55): `PS2X_FORCE30_OVERLAYS=5` (overlay #5 politact) alone (interval 1,
  fps globals still 60) stayed black; adding `PS2X_FORCE30_GLOBALS=1` (while overlay #5 is loaded, also write the setter's
  30 fps values: fps 30, 1/30 s; back to the 60 values on leaving) reached the council: "worked". So that scene reads the
  fps / seconds-per-frame globals at 60 and breaks (the user's guess: a fade that never completes; not verified). Both
  are now defaults of the launcher's 60 FPS row (main.cpp). Cause not located (the fade word); the workaround is per
  overlay, other scenes may need entries (`PS2X_FORCE30_OVERLAYS=5,<n>`). Eye test of the lock in battle still open.

### 60 fps PARKED (2026-12-01, user's decision after the battle test)
- Battle test of the 30 lock (exe 14:59, `work/sessions/lock-battle-20261201-1502`): the lock engaged on entering the battle
  (#40) and held an even 30 (frames 20-30 ms, none over 33), as designed; but with the black-screen workaround (overlay #5
  held at 30, plus the fps globals) and battles that are mostly over budget, the user judged 60 fps "not practical".
- Parked: focus on a solid 30 fps with the efficiency improvements already made. All 60 fps code stays in the tree behind
  switches (launcher row "60 FPS (experimental)" off by default; PS2X_FRAME_INTERVAL, PS2X_ANIM_SCALE, PS2X_FPS60_LOCK30,
  PS2X_FORCE30_OVERLAYS/GLOBALS, PS2X_CLOTH_FIX, PS2X_LOCK30_FAKE_WORK_MS); 30 fps is untouched when they are off.
- Open if resumed: cause of the politact black screen at 60 (a fade or other scene code reading the fps globals; the
  workaround is per overlay), battle frames at 20-30 ms (profile: no single cheap fix), uncommitted files (ee_sampler,
  launcher, main, settings, overrides, overlay_manager, work/fps-assert.py, work/fps-lock-test.sh, work/meeting-black,
  work/meeting-lock30).

### Player-mode start bug: env defaults applied too late (2026-12-01, found from the first shortcut log with Diagnostics on)
- The desktop shortcut starts the exe in player mode, which sets defaults (PS2X_VU1_THREAD=1, PS2X_PERF_LOG from the Diagnostics
  setting, ...) in main(). Code that read the variable at program load (namespace-scope `static`/`const`) had already run:
  `g_vu1ThreadMode` (app/vu1_microvu.cpp) read 0, so every player-mode start ran VU1 inline on the game thread (log:
  `worker stream=0.0 ... sends=0`, `[perf:slow] ... vu1=5.5 xgkick=4.2` on the game thread, 38-47 ms frames and 17-25 fps
  stretches in the big battle with game thread CPU = wall) and the timing lines were missing.
- Fixes (exe 16:3x): `vu1ThreadMode()` and the four PS2X_PERF_LOG modules read at first use; `app/early_env.cpp`
  (`#pragma init_seg(compiler)`) applies `diagnostics = on` from kessen2.ini before any static initializer; startup line
  `[kessen2] diagnostics setting ... PS2X_PERF_LOG set/NOT set`; log redirect (one handle, flush thread, cout via cerr);
  settings defaults = the user's launcher choices (16:9, 6x, FXAA, aniso 16, edge AA, FPS counter); desktop shortcut
  `Kessen II 30fps.lnk` (start in D:\Kessen II).
- Check next: log line `[vu1] worker thread: mode 1` and `worker stream` sends > 0 in the big battle; then the volley.
- Result (16:46 run, exe 16:35): worker mode 1; game_fps median 29.8 (max 30.0), 2,394 frames: 95% under 25 ms, 99% under 33.3 ms; the few over 40 ms are scene loads. User: rock solid at 30, volley screenshots taken.

### Lossless Scaling mode (2026-12-02)
- Player setting `present_new_only` (launcher "Lossless Scaling Mode", `--present-new-only on|off`, recomplauncher.json),
  off by default; test switch PS2X_PRESENT_NEW_ONLY=1. The host window loop (fork `ps2_runtime.cpp`) presents only a
  changed picture (refresh after 100 ms) instead of on its own 60 timer, so a frame generator gets about 30 distinct
  frames. DLSS FG / FSR 3 are not options (no motion vectors); Smooth Motion needs a D3D/Vulkan presenter (ours is
  raylib OpenGL). Lossless Scaling needs borderless or windowed.
- Log (Diagnostics on): `[present] new_fps=... same_skipped_fps=... over_42ms=...` every 5 s.
- User's play with it: "seemed pretty tight". Replays of that 4-min session, on vs off
  (`work/present-ab.sh work/sessions/dev-20261202-1621 255`): in step for 3 min 20 s, game fps within about 1 fps,
  60 VBlank/s, 0 underruns, same readback time; after that the battle drifted, not comparable.
- Open: window hotkeys with the mode on not yet confirmed by the user; CPU/GPU load not measured.

## Land-mine freeze: where we stopped (2026-12-02, evening; resume 2026-12-03)
- Investigation done; plan written and reviewed by Codex: `docs/freeze-fix-plan.md` (fixes C, A, B). Counter results
  in `docs/testing-notes.md`.
- Nothing implemented. Waiting for the user's OK. Question left open: implement the three fixes as separate builds
  and run their tests, without launching the game yet? Replays (~40 min) need a separate OK.
- OpenRouter was skipped for the plan review at the user's request.
- Uncommitted: `docs/testing-notes.md`, `docs/freeze-fix-plan.md`, this file; fork `ps2_runtime.cpp` has 29 lines of
  earlier timers (keep them out of the fix commits). Restored build verified; no counter code left in it.
- Tools kept in `work/`: `count-run.sh`, `counters_patch.py`, `k2c_report.py`, `counters-backup/`, `count-run/20261202-1926`.

## Land-mine freeze: fixes built, not validated (2026-12-03)
- Implemented: C, A, B of `docs/freeze-fix-plan.md`, as three separate patches; variants base/c/a/b/abc in
  `work/variants/`. Details, coverage limits and state left behind: that file's "Implemented 2026-12-03".
- Unit-tested: toolkit tests 562/562 (548 + 14 new) on unchanged code, each fix alone and all three. Codex: no issues
  after 3 rounds.
- Not validated: the game was not launched. No `--selftest`, no replays, no timing; the freeze gain is still the estimate.
- Left: `out/kessen2/Release` is the original exe; fork runtime sources have only the earlier timers; the new tests are
  uncommitted in the fork's `ps2xTest`. Nothing committed or pushed.
- Next (ask first): `--selftest` per variant, write the replay script, then the ~40 min replay batch.

## Land-mine freeze: replays done (2026-12-03, 04:23)
- Freeze frame: abc -52.6% (1314 -> 623 ms), c -29.5%, b -18.1% (one counted run), a -4.3%. Self-test checks pass.
- Open before accepting: 2 more a runs and more b runs (one b run diverged), a screenshot of the mine's effect, then the
  user's play test; commits only after that. Details: `docs/freeze-fix-plan.md`. Ask before any run.
- Noticed, separate: `--selftest` ends with exit code 127 on the 2026-12-02 exe too, though its checks pass.

## Land-mine freeze: second batch done (2026-12-03, 05:15)
- c (-29%) and a (-3.7%) meet the plan's rule; b and so abc (-52%) are held: a B-only run diverged again.
- Nothing committed. Next options (ask first for anything that launches): build a+c and measure it; investigate B;
  the user's play test before any commit. Details: `docs/freeze-fix-plan.md`, "Second batch".

## Land-mine freeze: A+C build in the play copy (2026-12-03, 05:37)
- The desktop shortcut now starts the A+C build (uncommitted, unmeasured as a game). Waiting for the user's play test;
  B stays held. `docs/freeze-fix-plan.md`, last section.

## Backlog: user's notes (2026-12-04; nothing investigated in game yet)
1. **Done (user, 2026-12-07)**, finer depth: Texture flickering. The user suspects texture filtering. Where and when it happens is not recorded. First check: the
   same spot with Texture filtering = PS2 / anisotropic off and at 1x internal resolution (K2_GS_FILTER, K2_GS_ANISO,
   K2_GS_UPSCALE), to split filtering from upscaling from a fault present at native settings.
2. **Done (user, 2026-12-07):** Marks under text in menu banners at higher internal resolution. Likely lead (not verified): upscaling seams on 2D
   sprites. Round Sprite is already Half (app/gs_pcsx2.cpp); half-pixel offset and native scaling did nothing for the
   title-screen seams but are untried on banners. First check: 1x vs 6x, then a GS trace (K2_GS_TRACE) replayed in
   kzgs_replay with Round Sprite / HPO / native scaling variants.
3. **Tabled by the user (2026-12-07):** back burner; few players would notice, and the original game may do it too.
   Battle 5 (ocean battle?): A stops responding on one screen after choosing to set the boats on fire and entering the
   planning menu. Needs: a save just before it, a recording (--record), PS2X_PAD_LOG=1; check whether the game still
   draws and whether other buttons work. Then compare with PCSX2.
   **Raised again and reproduced, 2026-12-09** (user: the same bug). The note's "A button" meant a button, not the A
   button. On the map screen with the "Select / End" prompt, Triangle (Xbox Y) is ignored: the presses are in the pad
   reads and the game keeps running at 30 fps. `sh work/replay-menu.sh` (recording dev-20261209-2156, about 5 min)
   ends on the stuck menu unattended; not yet compared with PCSX2, cause unknown.
   **Solved 2026-12-10:** PCSX2 closes the map with Triangle (user). Cause: our port 2 mirrored controller 1 and the map
   wants the pressed word of both ports to be exactly Triangle. Fix in the fork's `ps2_pad.cpp` (details in
   `docs/agents/symptoms.md`).
4. 30 Hz simulation with 60 Hz rendering at original speed. Related: "60 fps PARKED" above. That attempt ran the game
   loop at 60 with scaled timing; rendering extra frames between 30 Hz steps is a different design and not yet studied.
   Start with a feasibility write-up, no code. Frame generation (Lossless Scaling mode) exists today.
   Write-up done 2026-12-04: docs/interpolation-feasibility.md Offline council test done, the user judged the motion natural; open: one-object pose snap, battles.
5. Redo the AI-upscaled movies so they keep the PS2 look (not sharpened or modern). Current recipe: realesr-animevideov3
   x2, h264_mf 8M (app/ai_movies.cpp kRecipe; change the string with the recipe). First step: a few frames from several
   movies as original / current / candidates (e.g. a blend of the model output with a plain Lanczos upscale) for the
   user to pick from.
   **Done 2026-12-09, user liked the test video.** The movie step (`app/ai_movies.cpp`, recipe 2) is FFmpeg only:
   `deblock=filter=weak:block=8,scale=iw*2:ih*2:flags=lanczos,cas=0.6`, h264_mf 8M, straight from the disc stream; the
   Real-ESRGAN download is gone. All 85 remade in 14 min, 6.2 GB; the AI copies are kept in
   `out/kessen2/Release/movies/ai_old_realesrgan/` until the new ones have been seen in game. Test files: `work/aiv2/`.
   Same request: setting `sharpening` (on by default, user 2026-12-09; PCSX2 CAS on the read-back frames, strength 1 = its lowest step,
   which already measures as crisp as the movies' cas 0.6). SMAA turned on in the user's settings. Not added: sky
   de-banding (hardly visible on two frames), mipmaps (shimmer not seen; needs a battle recording). Seen in one run
   2026-12-09 (user: "looks good"): logo 142/143 and next movie 4145/4168 frames drawn sharpened, 60 VBlank/s, no
   underruns. Not seen in a
   game run.

6. **Done (user, 2026-12-09: "Widescreen looks good")**, commit 31d4206; the side bars on map screens stay as they are.
   (2026-12-07, user: add to the to-do list; investigated 2026-12-09, findings at the end of this item) Widescreen HUD, menus and portraits are stretched (about
   a third wider at 16:9); the 3D view is not (Hor+). Keep the 2D in proportion: tell 2D draws from 3D without breaking
   screen effects (draws that sample render targets) or markers that follow units, and check what the Smooth 60
   in-betweens do with the same draws.
   Built 2026-12-09, not yet seen in a game run. Setting `wide_2d` (launcher "Widescreen HUD & Menus", `--wide-2d`),
   off by default; `app/wide2d.cpp`, applied in `onGifPacket` (pcsx2 GS only; no fork change, no regen). The 3D world is
   GIF PATH1 and the flat 2D is PATH2 REGLIST (in the logs checked); PATH2 X and narrow SCISSOR rectangles are scaled
   by (4/3)/shown aspect: battle HUD to the corners (rectangles in `anchorFor`: banner, tutorial label, minimap, button
   bar), the rest to the centre; screen-wide draws and frame-buffer textures untouched; background tiles past the
   screen are cut at its edge. User, 2026-12-09: HUD pinned to the corners. Checked on offline renders
   (`work/ws/`, title, council map, tutorial HUD, order screen, name plate; no mid-battle 3D frame) and Codex, 3 rounds
   to "no issues". Release build compiles.
   Play test 2026-12-09: every 2D object flickered in battle with Smooth 60 (the in-between's PATH2 packets reach the
   GS through `figTransfer`, which now rewrites them too; user: flicker gone). The taller minimap panel of one
   battlefield stayed centred while its dots went left (corner rule widened; numeric test `work/ws/test_wide2d.cpp`;
   seen together in play). A map label ("Yi") was then pinned by that wider rule: nothing goes to a corner unless the
   battle's unit banner was drawn in the last 8 VBlanks, so menu button hints now stay centred with their menu.
   Then the battle orders menu, which hides the banner, sent the minimap to the centre: the minimap panel marks a
   battle too (fixed 2026-12-09, confirmed by the user).
   True 16:9 map screens (asked 2026-12-09): the campaign map checked in the GS log is one still picture, 640x512
   (640x448 shown), so there is nothing to show at the sides; only decoration could fill them (blurred copy, black).
   To check in play: minimap and HUD in a real battle; any menu text near a corner being pulled outward (no
   battle-state test); unit markers (none seen in the samples); movies; Smooth 60 (the in-betweens get the rewritten
   packets); effects at the sides of the council screen (a faint gradient remains on the right).
   Unit markers (2026-12-10, play test: off their troops while aiming a special attack): they are blended untextured
   8x8 rhombus fans, already placed for the wide view, now narrowed around their own centre (symptoms row). Checked on
   the F9 captures of that view; not yet seen in play.

7. **Done (user, 2026-12-09: fixed)**; which change fixed it was not established. (2026-12-07, seen once by the user, not easily repeated; cause unknown) Face broken in a letterboxed charge scene:
   the gold-armoured general's face skin is torn and displaced, eyeballs and teeth stand out; other faces fine. Same
   shape in two screenshots 2 s apart (Release/Screenshots/Kessen2_2026-12-07_17-50-17.png, -19.png), Smooth 60 on.
   Seen again the same day on build 82a535f, no capture.

8. (2026-12-07, user: "caused some slowdown") Fire Castles attack, 6x, Smooth 60 on
   (Kessen2_2026-12-07_18-53-57.png): host fps fell to about 28-47 for about 15 s, around the screenshot; game held
   60.0 VBlank/s and 30 game fps, no audio underruns or drops; VU1 programs about doubled and caught_up reached 41%.
   Cause (CPU or GPU) not measured.

9. **Open** (user): save states like the emulator, to troubleshoot from right before a bug. Plan only, nothing built or
   run: `docs/savestates-plan.md`; start with its step 0, the read-only probe.

Added 2026-12-09 (user: add them), from a sweep of the notes for missed items:
10. **Open** (user, 2026-12-08): solid 60 fps, "still getting fps drops throughout the game". See "Solid 60" below;
    the goal reading (60 pictures with the game at 30, recommended, or native 60 Hz) still waits for the user.
11. Vertical ticks right of battle name banners (noted with the menu text fix; not checked).
12. One dead controller in the first run-ahead test run: unexplained, not seen again, no pad data logged.
13. A message box when the disc image is missing (player mode only logs it; whether the launcher covers it: not checked).
14. AI textures for portraits and close-ups, optional (docs/ps2-unused-detail.md row 3; risk of the modern look).
15. Player features not in the port: cheats and cheat hotkeys, a language choice (voices done, item 17), an in-app
    updater. Mouse controls: done 2026-12-09, see "Mouse support".
16. Before a public release: README, bug report form, system details block in player logs, Linux build.
17. **Open** (user, 2026-12-09): Japanese voices with English text (undub), part of the language choice in 15.
    - The user played samples of the US disc's clips and long streams: all English. Each of the 85 movies has one audio
      track (85 SShd headers). No language names or paths in the text search of the boot ELF and overlays 001, 002, 004.
    - Voices would come from the player's own Japanese disc (SLPM-65015) beside the US one. The user dumped it
      2026-12-09: `game/Kessen II (Japan).iso`, SHA-256 1353312b91d41be243ededa8a504c4c8862a3893f96539b0417b134c03aa57be,
      boot ELF SLPM_650.15 b29e6e608b7eacd5f2200a76865d24985765023c6a99ad746f56e719fbbca985 (not checked against Redump).
    - Disc comparison (`work/lang/compare.py`): same movie counts (24 in ANS, 61 in CNS), all 44.1 kHz stereo; audio
      length differs in 6 of 85. CNS short clips: 3,016 on both; the 119 byte-identical ones sit at the same
      positions. **Numbering confirmed** 2026-12-09: 30 clips spread over the list, transcribed with the local Whisper
      large-v3 (`work/lang/transcribe.py`, `E:\tts\kokoro` Python, torch\lib on PATH), are the same line at the same
      number on both discs (wording differs, as a localisation does). Streams after
      the last ANS movie: 381 US, 383 JP, so two need matching. Clip and movie lengths differ, so the replacement
      must handle other sizes than the US ones.
    - Movie picture (`work/lang/video.py`, video stream hashed): identical in 81 of 85. Different: ANS #0 and CNS
      #58-60 (not looked at). So the US disc mostly reuses the Japanese animation; the user sees lips that don't follow
      the English lines. An undub can mostly swap the sound and keep the picture (AI movies included). In-engine
      scenes' lip data: not checked.
    - Subtitles: none burned into frames sampled from 12 of the 85 movies (the 12 largest AI MP4s). Battle notices are
      English text boxes. Captions for voiced scenes: not seen in the screenshots, which hold no conversation; not
      checked. The user (2026-12-09) has seen none in any cutscene or conversation while playing. So an undub needs our
      own subtitles: idea, made on the player's PC from the US audio (never shipped, it is game text); not tried.
      Web search 2026-12-09 (3 queries): no fan undub, subtitle patch or script found for Kessen II.
    - **Decision (user, 2026-12-09): offer the Japanese voices option without subtitles.** Off by default. The
      setting's description, READMEs and release notes say it needs the player's own Japanese disc and that story
      scenes then have no English subtitles.
    - **Short clips, design (2026-12-09):** table in LINKDATA.ANS at +0xD000 (u16 count 3016, u16 rate 16000, then
      3016 x u16 start sector in CNS, u16 length in 16-byte blocks), same place on both discs. KOEISND.IRX reads a
      clip with sceCdRead in 32 KB chunks into SPU2 RAM. So, only with the option on: (a) reads of the table get the
      Japanese entries; (b) the IOP's reads in the CNS clip head come from the Japanese disc at the same CNS offset.
      Nothing in guest code or on the discs changes. Longest clip: 114.69 KB (JP) vs 114.63 KB (US).
    - Pass before any play test: `--check-japanese-voice` finds 3,016 of 3,016 clips byte-identical to the Japanese
      disc through the same hook the game uses (chunked as the driver reads them). Then the user's ear test.
      Not covered here: the longer streams, the movies, the small tables at +0xA800 and +0xC800.
    - **Built 2026-12-09, not played.** `app/jp_voice.cpp` + the fork's `ps2x/iop/iop_host_disc.h` hook. Check 3016 of
      3016; toolkit tests 563/563, four IOP test programs pass. Fable review: three fixes applied (sceCdReadIOPm now
      redirected, silence on a failed Japanese read, no patch on virtual-ISO bytes) plus `[voice]` log lines.
    - **Speeches and movies added 2026-12-09** (user: "do all of them"). Speeches: seven tables at ANS+0x9800..0xA800,
      340 entries (u32 start sector from the group base, u32 bytes), same layout on both discs, groups ending at the
      end of ANS; entries get the Japanese length and a start inside the US CNS movie area (+100,000 sectors), where
      the IOP's reads are served from the Japanese disc. Movies: the EE's reads of 81 movies come from the Japanese
      disc (3 differ by one pack; the 4 with another picture stay English). Check: clips 3016/3016, speeches 340/340,
      movies 81/81. Unproven until played: how the game adds up a speech's start sector. BGM and the 2,414 sectors
      before the speech groups are identical or stereo music on both discs and untouched.
    - Fable round 2: fixed the per-group longest-speech values (ANS+0x98A4, now the Japanese ones), EE log line for a
      speech read, sceCdReadIOPm patched once. Left: the 3 movies a pack longer or shorter lose or pad 16 KB at the
      end (watch them); that the IOP never reads CNS movie sectors is not measured with the option off.
    - **Played 2026-12-09, user: "perfect".** Log of the session (about 2.5 min, 60.0 VBlank/s): 3 movies, 1 speech and
      2 short clips served from the Japanese disc, no speech read at its US position, no EE speech read, no read
      failure. So all three paths work in game; long war councils, a full battle and the 3 length-mismatched movies
      have had little or no play.
    - Open, for the play test: (a) the driver's table loader returns -99 when the game's IOP buffer is too small, so a
      longer line may be silent (2,366 clips are longer in Japanese); (b) which path reads clips (log shows it);
      (c) nothing but clips is assumed to be read by the IOP in the 4,970 sectors the Japanese area overruns the US
      one; (d) +0xA800 / +0xC800 differ between discs and stay US.
    - **Release note required:** this option needs the player's own Japanese copy too. Say so in the READMEs, the
      release notes and the setting's description; never ship its audio.

- Note 7 follow-up (2026-12-07): blend, apply and rotation sceVu0 functions now run the game's own code
  (app/vu0_ps2.cpp); not shown to be the face bug. With Diagnostics on, a `[vu0ps2]` log line says an old handler would
  have made a NaN. F9 saves a bug capture (Release/bugcaptures); gate or remove it before any release.
- 2026-12-07, user asked: Normalize / DivVector(XYZ) / InnerProduct now run the game's own code; F12 with Diagnostics on
  also writes a bug capture and logs the last pictures (R real, I in-between). Built 19:51; self-test passed (12 of 12 replaced); not yet played.
  Comparison capped at 1,000,000 calls per function. Previous exe: work/build/kessen2-82a535f.exe.
- On hold by the user until other bugs show up: the translated
  instructions (EE compares, CVT.W.S rounding, VDIV/VSQRT, VCLIP, VFTOI, VMAX/VMINI; upstream PRs #383 #318 #317 #321 #293).

User's answers (2026-12-04):
- Note 3: the other buttons still work; the only case found so far.
- Note 2: screenshots exist, in out/kessen2/Release/Screenshots. Kessen2_2026-12-01_16-08-42.png shows thin vertical
  ticks just right of the name text on battle banners (Zhang Fei, Cao Ren, Li Li, the "Cao" label); crop in
  work/banner-marks.jpg. Not yet confirmed that these are the marks meant. Guess: text sprites sampling one texel past
  the string when upscaled.
- Note 1: the flicker is usually seen in war room (council) meetings.
- Note 5 (read from "4. the previous one"): the previous AI upscale was way too aggressive and inconsistent.
- Note 2 correction: the user says the vertical ticks on the name banners are not the marks meant. Confirmed by the user 2026-12-04, they are these
  : two small dark dashes below the text on button-prompt banners, under "Forward"
  (Kessen2_2026-12-03_18-32-24.png) and under "Orders" (Kessen2_2026-12-01_20-57-56.png); crop in work/banner-marks.jpg.
- F3 test by the user (2026-12-04): the dashes disappear at 1x, so upscaling causes them. Next: user compares variants
  by environment variable for one run each: K2_GS_ROUND_SPRITE=2, K2_GS_NATIVE=2, K2_GS_HPO=2.
- Test 1 (K2_GS_ROUND_SPRITE=2) did not fix it. 6x: Kessen2_2026-12-04_16-58-37.png has dashes under the first line of the
  "Data loaded from memory card" box; 1x: ..16-58-48.png has none. That box (right after loading) is an easy repro.
- Offline replay (2026-12-04): the user recorded work/banner.trace (264 MB, 1,796 vsyncs, ends on the "Data loaded" box);
  kzgs_replay at 6x reproduces the dashes in about 2 s per run (`sh work/banner/ab.sh`, crops `work/banner/sheet.py`;
  replay at vsync 1776; FXAA, aniso and edge AA not set in the replay). No change: Round Sprite 0/1/2, nearest filtering,
  half-pixel offset 1/2/4/5, native scaling 1/2, AlignSpriteX, MergePPSprite, TCOffsetX, negative TCOffsetY.
  Positive TCOffsetY thins them (50-250) and removes them at 500, but as a global offset it adds a dark line across the
  screen below the text, so it is not a fix. Inference: the glyph sprites sample the row next to the glyph when
  upscaled. Next: dump the frame's draws (--dump-draws), identify the text draws (texture, UVs), and apply the
  correction to those only (kzgs, keyed on the draw), then check this trace plus the title-screen trace.

### Banner dashes: fixed, confirmed by the user in play (2026-12-04)
- Cause (draw dump): the font is drawn as nearest-filtered FST triangle quads, V = n + 0.5 at one texel per pixel; upscaled,
  the bottom of the last pixel row samples the next row of the font texture. Round Sprite does not touch triangles.
- Fix: tools/patches/pcsx2-text-rows.patch (applied by tools/fetch-pcsx2.sh): such draws sample V half a texel higher
  when upscaling. K2_GS_TEXT_FIX=0 turns it off.
- Checked offline (`work/banner/verify.py`): dash pixels 72 -> 0 at 6x; only the text and button icon change; 1x
  identical; title-screen trace identical. Not checked: battle banners, other screens, speed.
- Game built 17:09; previous exe in work/variants/before-textfix/. Committed locally, not pushed. Not reviewed by Codex.
- Not covered: the vertical ticks right of battle name banners (same idea horizontally; not what the user asked about).

### War council texture flicker (note 1): the game's own depth fighting, not a port bug (2026-12-04)
- Emulator notes: no texture-flicker entry found for Kessen II. PCSX2 GameIndex SLUS-20275 has only the COP2 patch (no
  GS fixes); a GitHub issue search for "Kessen" shows none; the knowledge base and docs/surveys have none (the nearest is an
  FMV flicker note for Dynasty Warriors 3, PCSX2 #3805). The wiki page could not be re-read (bot check); the 2026-11-24
  reading in docs/research.md lists black screens, magic-attack errors, CPU load and speed only.
- User (2026-12-04): mostly clothing and armour, e.g. the throne hall council (Kessen2_2026-12-04_17-21-28.png). Still
  flickers with K2_GS_ANISO=0, so 16x anisotropy is not the cause. 1x not yet checked.
- Trace `work/council.trace` (1,818 vsyncs; throne hall dolly about vsync 1420-1806, then a cut to a close-up at 1807).
  Replay scripts and `flicker-frames.png` in `work/council/`.
- Seen offline: on the right-hand warrior, pieces of layered meshes break through each other (back of the vest, belt,
  leg wraps): dark slivers and a notch that appear and vanish whole within one or two game frames.
- Ruled out: texture filtering, upscaling and the hardware renderer. PCSX2's software renderer at 1x draws the same
  breakups from the same stream, so they are in the geometry/depth the game sends.
- Likely, not proven: depth fighting. The 3D pass uses a 16-bit Z buffer (Z16S, GEQUAL) but one frame's vertex Z spans
  only 120-3044; at one leg pixel the front layers differ by about 1-4 units. A single-pixel winner track did not follow
  the moving leg, so the flips are not yet matched to the notch frame by frame (`work/council/tris.py`, `winner.py`).
- Not known: whether a PS2/PCSX2 shows the same. Our stream could differ if EE/VU0 code scales Z or places vertices
  differently. A search of the generated code for calls to sceVu0ViewScreenMatrix (0x128100) found none, so the game
  seems to build its projection itself; where it sets the depth scale is not located yet.
- User (2026-12-04) confirmed from `flicker-frames.png` that this is the flicker; also on that warrior's breastplate,
  and other characters in similar scenes.
- PCSX2 comparison prepared (user said yes): new card `memcards/Kessen2-council.ps2` with the port's current save
  (`Kessen2-save.ps2` left untouched), PCSX2.ini at 6x with uncompressed GS dumps (previous ini:
  `PCSX2.ini.before-council`; `work/council/pcsx2_ini.py`). The user takes a Shift+F8 dump in the throne hall; compare
  its vertex Z range with the port's (3D pass, ztst GEQUAL: median 690, p90 790, max 3044 at port vsync 1600).
- Not fixed. Options: (a) compare the same scene in PCSX2; (b) if native, an opt-in enhancement that widens the game's
  Z range (needs the projection's zmin/zmax located; check 2D and shadow draws that use fixed Z).

#### PCSX2 comparison: same fault, same numbers (2026-12-04)
- PCSX2 2.8.2, same save and hall, 6x: its screenshots show the same breakups (leg-wrap notch, vest slivers, belt edge).
- Its GS dump (`snaps/...20261204173920.gs`, `work/council/dumpz.py`) against the port's recording: same Z16S buffer;
  3D pass min/p10/median/p90/p99/max 119/241/687/793/1192/3304 vs 120/242/690/790/1184/3044 (camera position differs
  slightly); second pass 601/645/989/1121/1157/1312 vs 601/646/987/1125/1163/1333; vertices per game frame equal for
  that pass (48,063).
- Conclusion: the depth values and the breakups are the original game's. No port fix needed; nothing changed in code.
  This supersedes "Likely, not proven" and "Not known" above as far as port vs original goes. That finer depth would
  remove the breakups is still unproven.
- Possible enhancement (not started, user to decide): off-by-default finer depth by scaling the game's own projection Z
  (location unknown; not sceVu0ViewScreenMatrix).
- PCSX2.ini is still set to `Kessen2-council.ps2`, 6x, uncompressed dumps (previous: `PCSX2.ini.before-council`).

#### Fix built, behind a switch: finer depth (2026-12-04; user: fix it and keep it)
- Packed XYZF2 vertices (VU1, PATH1) still carry the four fraction bits of Z that the GS drops.
  `tools/patches/pcsx2-fine-depth.patch`: with `K2_GS_FINE_DEPTH=1` the hardware renderer keeps them (every vertex Z
  and the format's upper limit scaled by 16). The software renderer is unchanged. Not handled: 32-bit Z shared with
  alpha, depth readback (this game uses neither: Z16S at page 0x8c, between the two frame buffers).
- Offline (`work/council/cmp.py`, `allcmp.py`): leg wrap clean in all 36 hall frames (vsync 1570-1640) and belt and
  vest in those checked; original shows breakups there. Whole council recording at 2x, every 12th vsync: 119 of 151
  frames identical, the rest differ by at most 0.13% of pixels. Banner recording: all 149 identical.
- Game built 17:49 with the switch off by default; previous exe in `work/variants/before-finedepth/`.
- User's play test (2026-12-04, switch on): "WOW! looks great".
- Now a saved setting, on by default: `fine_depth = on|off` in kessen2.ini, launcher Graphics row "Fine Depth",
  `--fine-depth on|off`, recomplauncher.json; the app sets `K2_GS_FINE_DEPTH` from it. Game built 17:55.
- Codex review of the patch and the app wiring: no issues.
- Not checked: battles and effects, shadows, speed; the launcher row and the setting's off position in game.

### Sound engine setting (2026-12-04; user: add it)
- Survey `docs/ps2-unused-detail.md`: the toolkit SPU2 has no reverb or noise and resamples linearly. The user listened
  with `--spu2 pcsx2`: "I think the sound is better".
- New setting `sound_engine = standard | pcsx2` (default standard): kessen2.ini, launcher row "Sound Engine",
  recomplauncher.json; `--spu2 toolkit|pcsx2` overrides it. Test runs are unchanged (toolkit).
- Built 18:09; previous exe in `work/variants/before-soundsetting/`. Not launched since: launcher row and setting not
  checked in the running game. Not reviewed, not committed.
- Open before it could be the default: the dropped-audio bursts in the user's first run (2587, 6206, 154 frames; none
  in the three toolkit-engine logs), a long battle, speed under load.
- Later the same day: the user played with the setting on PCSX2 ("sounds great! make it the default"). Default is now
  `sound_engine = pcsx2` (18:24 build); test runs and replays still use the toolkit engine unless `--spu2 pcsx2`.
  That run (about 2.5 min by mixed samples, no errors logged) had Diagnostics off, so dropped audio and speed were not
  measured. Still open: the dropped-audio bursts of the first run, a long battle, speed under load.
- Battle with Diagnostics on (2026-12-04 18:26-18:29, about 3 min, PCSX2 engine): 60 VBlank/s throughout (min 59.9),
  battle at 30 game fps (one 5 s interval at 27.4), 0 audio underruns, no errors. Dropped audio 20,706 frames (0.43 s
  in all), every burst in the first 3,609 VBlanks (boot, menus, loads); none in the roughly 115 s after, battle included.
  The cause of the bursts is still unknown.
  The user heard no skips or jumps ("all fine"): leave the bursts unless they become audible.

## Battle slowdowns (open, 2026-12-08)
From the 2026-12-08 playthrough log (before the face fix): Fire Storm 15:17 about 23-26 fps, Meteor Shower 15:18 down to 19, Charge 15:39 about 24. Guest 60 VBlank/s, 0 audio underruns. Typical slow frame about 33 ms game thread, 25 ms VU1 worker. Late frames 5.2% against 1.3% the session before (not shown to be a regression). Not investigated further.

### Diagnosis from existing logs (2026-12-08 evening; no game run, nothing built)
Logs: `kessen2.log.1` (15:00-15:49) and `kessen2.log` (16:28-17:26). The 12-07 screenshot sessions' logs have rotated away.
Measured:
- Slow shots: 15:17 23-28 fps, 15:18 19-29, 15:39 24-28; 16:45 28-30. The others held 30. Smooth 60's new pictures fall to
  19-31/s in the slow ones.
- 15:00 session, 3,996 frames of 33-80 ms with sends over 3 MB (medians): wall 36.8 ms, game-thread CPU 32.7, VU1 worker
  25.3 on 11 MB (unpack 10.3, microVU 8.7, XGKICK 6.3). 1,885 wait over 5 ms on the worker (median 7.8, mostly
  sceGsSyncPath at 0x14D734); 1,924 have game-thread CPU over 30 ms and little wait.
- At equal VU1 programs/s (620-700k) frames over 33 ms: 12-07 evening 8%, 12-08 15:00 55%, 12-08 16:28 4%.
Not shown: why the 15:00 session was worse. Different battle maps, so programs/s is only a proxy for load. No Claude
commands ran during either session; other programs unknown. The 16:28 build was b2fc481 plus the face fix (its counter
wrote to the wrong stream), not the same exe.
Not measured: where the game thread's time goes in these scenes; what Smooth 60 costs here.
Candidates: (1) per-format copies in the fork's live UNPACK fast path (the replay's gained 2.55 -> 0.39 ms per send against
a slower loop; live gain unmeasured); (2) existing `PS2X_VU1_SYNCPATH_NOWAIT=1` (14 -> 3 late frames on 12-01; no eye
test, untested with Smooth 60); (3) pause in-between work when frames run late; (4) profile the game thread first, then
decide. Plan: offline unpack bench (no launch); then, with the user's OK, two `work/runan-play4.rec` replays with Smooth 60
on: A baseline with `PS2X_EE_SAMPLE`, B with the no-wait switch (same sampler). Stop if A has under 2% late frames.

#### Replay A and the offline unpack bench (2026-12-08 17:49)
- `sh work/slow-ab.sh slowA 0` (player settings, Smooth 60, 6x): on course (same overlays as nowait1), 60 VBlank/s, 0
  underruns, but only 0.31% late frames (max 569k programs/s; play reached 676k). Under the 2% limit: run B not started.
- Game-thread profile `work/slowA-prof.txt` (200 s average, not heavy frames): about 63% waiting, of which 13% of all
  samples on the VU1 worker in sceGsSyncPath; of the rest roughly 13% scheduler/timer checkpoints, 11% building the VIF1
  chain (sceDmaSendI), 10% IOP + SPU2.
- `work/stage5/unpackbench` (its `current` loop has the shape of the fork's live fast path): 2.55-2.73 ms per 4.5-6 MB
  send against 0.39-0.46 with per-format copies, VU1 memory identical. About 2.2 ms per send; 4-5 ms on an 11 MB send is
  an extrapolation.

#### Fix 1 built: per-format UNPACK loops (2026-12-08 18:06; not committed, not played)
- Fork `ps2_vif1_interpreter.cpp`: V4-32, V3-32, V2-32, V4-8 get their own loops in the existing fast path.
- Real old and new blocks on 100 captured sends: 2.59-2.63 -> 0.42-0.44 ms per send, VU1 memory identical.
  `work/stage5/unpackbench/livediff.py`: 3,000,000 random cases identical; a planted fault is caught.
- Fork tests 563/563. Fable review: no correctness findings; its one portability finding (include) fixed.
- Previous exe: `work/build/kessen2-107b961.exe`. Open: the user's play test (picture, and `[perf:slow]` unpack ms per MB:
  before about 0.9 on 11 MB sends; expected 0.5-0.6, an extrapolation); game-thread-bound slow frames are not addressed.

#### Play test of fix 1 (2026-12-08 about 18:08-18:25, 17 min, `kessen2.log`)
- 60 VBlank/s, 0 underruns, no errors in the log. Late frames 239 of 31,521 (0.76%).
- Frames over 33 ms with sends over 8 MB (231): unpack 0.54 ms/MB (before 0.93-0.98), worker 1.85 ms/MB (2.27-2.36).
- Slowest stretch: the closing Meteor Shower, 22.6 fps: game thread 32.9 ms CPU, worker 23.4 ms on 12.9 MB, wait on the
  worker 7.3 ms (medians of 146 slow frames). The no-wait switch targets that wait. Other shots held 28.6-30 fps.
- Not compared like for like: different battles from the earlier sessions. User: everything looked perfect and the difference was noticeable.

#### Play test of fix 2, `PS2X_VU1_SYNCPATH_NOWAIT=1` (2026-12-08 about 18:33-18:40, `kessen2.log`, now rotating)
- Switch on: no `ra14d734` waits (466 in the previous session), 24 `k3` waits at 0x14D698 instead. 60 VBlank/s, 0
  underruns, no errors. User: no glitches; pressed F12 on slowdowns (6 captures: Meteor Shower, Fireball, Fire Storm).
- Meteor Shower, same send size as the baseline's (12.9 MB), medians of slow frames, off -> on: wait 7.25 -> 0 ms,
  game-thread CPU 32.9 -> 37.5, worker 24.3 -> 19.4, wall 39.6 -> 38.6. Estimated 24.8 -> 26.4 fps over the stretch
  (slow-line walls, other frames taken as 33.3 ms; not the same method as the 22.6 above).
- So the wait is gone but the frames are now bound by the game thread; little of the 7 ms came back. Why game CPU rose
  is not known (one run each, F12 captures inside the new stretch, worker also faster with no change to it).
- Late frames 536 of 12,235 (4.38%) against 0.76%: shorter session with more special attacks, not like for like.
- Switch stays off by default; no clear gain. Next: profile the game thread in these shots.

#### Plan: game-thread profile of the special attacks (2026-12-08; not run)
Question: what fills the game thread's 33-40 ms in the slow shots, and is any of it removable?
- One play session by the user with the normal settings (no-wait off, Smooth 60 on). No rebuild: `app/ee_sampler.cpp`
  with `PS2X_EE_SAMPLE=workttacks-prof.txt`, `PS2X_EE_SAMPLE_RAW=1`, `PS2X_EE_SAMPLE_FROM=0`,
  `PS2X_EE_SAMPLE_SECONDS=900` (about 190 MB of buffer), `PS2X_PERF_LOG=1`, from a `work/play-profile.cmd` shortcut.
  A replay is not used: `runan-play4.rec` does not reach these shots (0.31% late).
- User: reach a battle within the first minutes, trigger Meteor Shower / Fire Storm / Fireball, no F12, close the game
  normally (the report is written at exit; wait for it).
- Analysis (script): join samples to `[perf:slow]` frames; per slow frame (>33 ms, in the attack stretches) against
  ordinary frames of the same battle, ms per frame for: waits (VU1 worker, other), building the VIF1 chain, scheduler
  and timer checkpoints, IOP + SPU2, Smooth 60's own work, recompiled game functions (top 20), other runtime/HLE.
- Valid only if: at least 300 slow frames carry samples, mean sample cost is under 5% of the period, and slow-frame
  wall times stay within 10% of today's (Meteor Shower median 39.6 ms at 12.9 MB). Otherwise say so and do not rank.
- Output: a ranked table with possible gain per item and the architectural alternative for each large one. No fix is
  built from this step.

#### Profile result (2026-12-08 about 19:06-19:15; `work/attacks-prof.txt(.raw)`, `work/attacks_split.py`)
Valid: 724 of 724 slow frames (>33 ms, >8 MB) sampled; sample cost 33.5 us (3.4% of the nominal 1 ms, 2.2% of the real
1.55 ms period); heavy stretch wall 38.9 ms (the earlier Meteor Shower 39.6 at a larger send). 60 VBlank/s.
Game-thread ms per frame, 710 attack frames (mean wall 37.1) against 7,658 ordinary frames of the same battles:

| Item | attack | ordinary | possible gain |
|---|---|---|---|
| VIF1 send: building the chain copy (`sceDmaSendI` -> `writeIORegister`) | 14.8 | 2.0 | large, below |
| Recompiled game code (top `FUN_00104f40` 1.0, then under 0.5 each) | 8.5 | 4.7 | small per function |
| Runtime/HLE (`mulMatrix` 0.6, function lookup/dispatch about 1.3) | 5.1 | 2.6 | some |
| Scheduler/timer checkpoints (`advanceEeTimers` 2.3) | 3.6 | 2.0 | some |
| Wait on VU1 worker | 1.7 | 1.1 | - |
| IOP / SPU2 | 1.6 / 1.4 | 0.4 / 0.4 | - |
| Smooth 60 on the game thread | 0.1 | 0.0 | none |

- Chain copy: all inside `vector<uint8_t>::insert` at `ps2_memory.cpp:1713`: memmove 8.8, NtFreeVirtualMemory (the
  old block freed on growth) 2.2, `memchr` symbol 1.6, rest 2.2. Frees from inside `insert` mean the buffer is
  regrowing although `takeChainBuffer` recycles buffers.
- Inferred, not measured: the recycled buffer is empty-handed or too small (returned list mixes sizes >= 64 KB, or the
  host still holds them), so each big send regrows and page-faults new memory.
- Next, in order: (1) count capacity-before and final size per send to confirm; (2) local fix: reserve the last big
  size / pick a large enough returned buffer. A plain 11 MB copy should cost 1-2 ms, so perhaps 10 ms back
  (estimate). (3) Subsystem alternative if more is needed: hand the worker the tag list instead of a copy (risk: the
  game may overwrite the data before the worker reads it).

#### Fable challenge of the chain-copy fix (2026-12-08)
- Its re-split: send cost 0.17-0.31 ms/MB up to 6 MB, 1.1-1.4 above (a step, near the 8 MB spare limit; only 12 frames
  below it). Likely mechanism, from code, not counted: `takeChainBuffer` takes spares (capped 8 MB, line 36) before
  returned buffers; the pool is shared with GIF/VIF0; growth past 16 MB is dropped on return (line 83).
- Accepted, replaces step (2): a VIF1 pool of its own for the hook path, returned buffers first, largest kept, limit
  about 32 MB, reserve the high-water size. Optional later: size the chain first, then memcpy (about 1.3 ms).
- Accepted: the counter also logs source pool, capacity before/after, reallocations, GIF/VIF0 chain sends, drops; an
  offline bench prices the fix first; judge the play test on wall and `vu1wait`, since the VU1 worker (19-24 ms) can
  become the limit (the no-wait test returned 1 of 7 ms). Tag-list hand-over deferred (2-3 ms at most, hazard).
- Noted for later: Smooth 60 makes its own full copy of each captured send on the worker (`app/vu1_microvu.cpp:593`).

#### Fix 3 built: VIF1 chain-buffer pool (2026-12-08 19:26; not committed, not played)
- Fork `ps2_memory.cpp`: with a VIF1 stream hook, returned buffers are VIF1's own, the largest goes to a chain and is
  reserved to the largest size seen + 25%, limit 32 MB; plain sends take a close fit or nothing.
  `PS2X_CHAIN_POOL=0` = old behaviour; `[perf:chain]` (with `PS2X_PERF_LOG`) counts fresh, reserved, grew.
- Offline `work/stage5/chainbench`: from empty 10.9 ms per 11 MB send, from an 8 MB spare 4.7, kept buffer 1.2.
- Fork tests 563/563. Fable review: three passes, no findings left. Previous exe `work/build/kessen2-prechainpool.exe`.
- Departure from the agreed order: no counter run on the old policy first (it would cost a play session). If the fix
  does not show, one run with `PS2X_CHAIN_POOL=0` tests the cause.
- Play test: "Kessen II profile" shortcut (before-data kept as `work/attacks-prof-before*`). Pass: `grew` near 0 and
  the VIF1 send item well under 14.8 ms. Judge speed on wall time and `vu1wait`, not game ms alone; watch the picture.

#### Play test of fix 3 (2026-12-08 about 19:31-19:37, `work/chain_cmp.py`, before -> after)
- 60 VBlank/s, 0 underruns, no errors. Late frames 785/14,317 (5.48%) -> 50/8,963 (0.56%).
- VIF1 send per frame, slow frames over 8 MB: 12.5-18.0 ms -> 3.1-3.8; all frames p95 13.9 -> 3.1, p99 17.0 -> 4.6.
- `[perf:chain]`: after start-up and the first growth, fresh 0 and grew 0, with sends up to 12.8 MB.
- Slow frames over 8 MB: 724 -> 27. Seven of 12-14 MB are now worker-bound (worker 31 ms, wait 12 ms; small sample).
- Not like for like: a shorter session (5.3 against 8.8 min) and the attack count was not matched. The per-send cost
  is comparable; the late-frame share only roughly.
- User: the picture looked right.

## Solid 60 (open, 2026-12-08; plan only, nothing built or launched)
User (2026-12-08): "still getting fps drops throughout the game. We need a solid 60fps."
**Goal reading, awaiting the user:** (A, recommended) 60 pictures/s with the game still at 30 (Smooth 60); (B) native
60 Hz game logic (parked 2026-12-01; special attacks need 31-37 ms of game thread against a 16.7 ms budget).

### Measured from the four play logs of 12-08 (`work/drops60.py`, `work/drops60_late.py`)
Only `kessen2.log` (19:31-19:37, 5.2 min) has the VIF1 buffer-pool fix; the logs are different battles and builds.
- Late game frames, latest log: 49 of 8,772 (0.56%), loads over 80 ms among them. Earlier logs 0.77%, 4.4%, 5.6%.
- Smooth 60 holds far more often. Latest log, stretches where it is active (7,441 game frames): shown 84.6%; nothing to
  blend 7.8, finished late 3.1, camera cut 2.0, not attempted (frames not steady) 1.6, other 1.0.
- All four, active stretches (56,033 frames): shown 80.1; nothing to blend 10.4, late 3.9, not attempted 2.7, cut 2.6.
- Whole sessions (menus, council, movies included): game frames with an in-between 58-69%.
- The picture flips between 60 and 30 79-162 times a minute inside active stretches (mostly single misses).
- Windows without late frames show 85-90%, with late frames 63-76% (correlation: heavy scenes cause both).
- Late frames in the older log with 239 of them: partly game-thread bound (95), partly waiting on the VU1 worker (146),
  mostly eftubute / efjoumon / efihasha. Latest log: too few (30) to rank.
- Monitor: 144 Hz (read from Windows). 60 does not divide 144, so without variable refresh each picture is held 2 or 3
  refreshes. Whether VRR is active for our window is not known. What reaches the screen has never been measured.

### From the code (read, not measured)
- `patchSend` (`app/fig_interp.cpp:785`) counts bone matrices only; with 0 bones the in-between is dropped
  (`vu1_microvu.cpp:751`, `fig_engine2.cpp:146`) although the camera may have been blended. "Nothing to blend" therefore
  mixes: nothing moved (a hold is no drop), camera moved only (recoverable), figures unpaired (camera-only looks worse,
  T5). The split is unknown.

### Ranked plan
| # | Level | Step | Gain (basis) | Cost / risk |
|---|---|---|---|---|
| 1 | local, no code | User sets the monitor to 120 Hz and plays a battle | even 2-refresh cadence (inferred) | none |
| 2 | measure | One instrumented play: split "nothing to blend" (camera delta, `PatchStats` kept counts), a per-present id and time, PresentMon beside it, a Smooth 60 hotkey for in-run A/B | decides 3-6 | small build; 1 launch |
| 3 | local | Presenter paced to the guest vsync (and monitor refresh) if 2 shows uneven spacing | unknown | window loop, fork; review |
| 4 | local | Camera-only in-between where the camera moved and nothing else moves by itself (offline clip and eye first; t = 1 identity arm) | part of the 7.8-10.4% | wrong motion on cut-out soldiers/effects |
| 5 | local | Late in-betweens: shorten the replay or reorder (helper is not the limit) | up to 3-4% | worker timing |
| 6 | subsystem | Late game frames in attacks: game-thread profile, VU1-worker-bound 12-14 MB sends | the true slowdowns | timing; review |
| 7 | architecture | In-between built from GPU-side data (no VU1 replay), or native 60 | removes the replay deadline / full 60 | large; not recommended now |

### Pass limits (fixed now; battle stretches, loads over 80 ms and camera cuts excluded)
- In-between shown >= 95% of game frames in which something moved (now not separable: step 2 gives the baseline).
- 60/30 switches <= 30 per minute (now 79-162, cuts included).
- Late game frames <= 2 per minute (latest log about 8).
- Screen: gaps over 25 ms between new pictures <= 1% (no baseline).
- Valid run: 60 VBlank/s, 0 underruns, scene labelled, and the user's eye as a separate gate.
A limit that proves unmeasurable or unreachable is reported as failed, then restated before the next run.

### Fable challenge (2026-12-08)
Accepted: shown share alone is the wrong metric (use switches and gaps); count whole sessions; split "nothing to blend"
before building; presentation is unmeasured; Smooth 60 cannot fix a game frame over 33 ms; Lossless Scaling is no
per-frame fallback (dropped). Its point that 95% is unreachable with cuts counted: met by excluding cuts. Not taken up
yet: offline split on `work/figcap` captures (battle-only, a lower bound; do it with step 2's build).

### User's answers (2026-12-08) and the reordering they cause
Goal = **A, 60 pictures/s with the game at 30**. Drops are seen as **counter dips**, in **special attacks**. (The F2
counter has three lines: Game, Interpolated, Display; which dips was not asked.)
Latest log by effect overlay (an overlay stays loaded longer than its attack, so shares are diluted):
| overlay | in-between shown | main holds | lowest 5 s game fps |
|---|---|---|---|
| eftubute | 68.2% | finished late 16.5, nothing to blend 9.7 | 29.2 |
| efkakyu | 85.6% | frames not steady 7.0, nothing to blend 4.3 | 28.4 |
| efenran | 95.1% | - | 30.0 |
| efthund | 98.7% | - | 25.4 |

Order now: **(i)** late in-betweens in heavy sends (step 5; first read-only: replay ms against send MB and the deadline
in the existing logs and `work/stage5` data, then name the cut or reorder); **(ii)** late game frames in attacks
(step 6); **(iii)** the "nothing to blend" split (step 2's counters, same build, so one play covers all three).
Steps 1 and 3 (120 Hz, presenter pacing) wait: the user did not report judder.
Pass, special-attack stretches with the same overlay before and after: Interpolated counter's source figure (shown
share) in eftubute >= 90% (now 68), "finished late" <= 4% (now 16.5), late game frames <= 2 per minute, 60 VBlank/s,
0 underruns, picture unchanged by the user's eye. Different battles are not like for like and will be said so.
Nothing is built until the user agrees.

### Late in-betweens: what is on the critical path (2026-12-08, user "Yes, start"; no game run)
- Late ones miss by median 2.6 ms (latest log, 228: 87 within 2 ms, 161 within 4; `work/late_mid.py`).
- With the second engine the replay waits for the helper (`fig_engine2.cpp:121`): scan N+1, pair, patch N, then replay.
  Live helper means 4.7-5.2 ms job-to-result, max 20-24 (`[fighelper]` exit line). The 12-07 "helper never holds up the
  replay" was about the older worker replay and no longer applies.
- Offline split on 5-6 MB captured sends (`work/stage5/helperbench`): scan 1.5, pair 1.6-2.1, patch 1.5-1.8 ms. The
  diagnostic figure count inside `patchSend` (on whenever PS2X_PERF_LOG is, so in the user's play) adds 0.4-0.8.
First cuts, output unchanged: (1) the figure count behind its own switch `K2_FIG_BONES`; (2) `patchSend`'s
unordered_map replaced by a flat table. Limits fixed before measuring: patched bytes and return value identical to HEAD's
on every captured pair; helper total down at least 0.8 ms against HEAD with PS2X_PERF_LOG set.
Not yet: pairing on several threads (about 1 ms, estimate); replay starting while the patch is still being written
(about 3 ms, changes the engine DLL).

#### First helper cuts: built (2026-12-08 19:53; not committed, not played)
- Done: both cuts. Offline, HEAD against new: bytes and return identical on 690 captured pairs, all stats identical with
  the count on (599 pairs), control (t = 0.4) differs. Helper total with PS2X_PERF_LOG set: 6.30 -> 4.66 and 4.79 ->
  3.79 ms (limit 0.8: PASS; separate runs, not ABBA). Patch alone about 2.4 -> 1.2.
- Fable review: no correctness findings; its doc finding (symptoms row) fixed. Its optional further cuts (no Entry
  copies, reused scratch vectors) not done.
- Previous exe: `work/build/kessen2-prehelpercut.exe`.
- Estimate, not measured: 1-1.6 ms earlier should rescue roughly a third of late in-betweens (lateness distribution
  above); the 4% limit for eftubute likely needs the further cuts too.
- Play test (user, any special attacks, normal shortcut): `work/drops60.py` and `work/late_mid.py` on the new log.
  Pass: eftubute "finished late" down from 16.5% (target <= 4), 60 VBlank/s, 0 underruns, picture unchanged by eye.

#### Play test of the first helper cuts (user, 2026-12-08 19:56-20:01, `kessen2.log`): limit FAILED
- 60 VBlank/s, 0 underruns, engine2 checks 96 ok / 0 bad, no fallbacks. Picture: no report from the user yet.
- eftubute "finished late" 16.5 -> 18.4% (limit 4); shown 68.2 -> 63.3%. All active stretches: late 3.1 -> 3.2%.
- The cut itself shows live: helper patch mean 2.15 -> 0.98 ms, job-to-result 5.17 -> 4.27.
- Not like for like: this session's attack was heavier (slow frames in eftubute 43 against 9, sends 14.3 against
  12.4 MB, `work/load_cmp.py`), so neither a gain nor a loss is shown for the late share.
- Late in-betweens sit in two 5 s windows (the attack itself: 119 of 149 and 84 of 141 frames late), by p90 over 10 ms.
  A 1 ms saving does not reach them. Inferred: at 14 MB, helper (about 10 ms) plus replay (up to 24) does not fit the
  frame beside a 27 ms worker and 30 ms game thread.

#### Fable challenge of the overlap design (2026-12-08, user: "check with fable first"): measure before designing
Its numbers (from the logs; budget at 14 MB inferred): the in-between has about 25 ms from submit, not a frame
(heavy frames push about 8 ms after frame start). Best case threaded scan/pair 3-4 ms + replay 17-24 = 20-28: marginal.
At the peak the live VU1 worker (27 ms, from +8) overruns and the game waits (vu1wait 5.7), so the game itself misses 30.
Replay and helper times at 14 MB have never been measured.
- Accepted: no design until measured; the live worker's cost is the bigger target (its gain counts twice); replace
  engine2's yield spin if the design goes ahead; do not start the helper from the game thread's push (no gain).
- Held back: a size gate (steady 30 in peaks) is an interim for flicker, not the goal; one-frame-delayed presentation
  (budget about 58 ms, but +33 ms latency and GS buffering) parked; camera-only when heavy rejected.
- Correction to its plan: the frame log does not time engine2's replay (jobs show only "handed over"), so measurement
  (a) needs a small instrumentation build.
Measurement, limits fixed before it (not run): per heavy job (>= 13 MB) deadline, submit, helper ready, replay start and
end; send dump (`K2_FIG_SENDDUMP_MIN=13000000`) for offline solo and side-by-side timing; a second pass of the same
attack with Smooth 60 off. Kill the overlap design if: median budget < 24 ms, or replay alone > 20 ms, or offline
threaded scan+pair + replay > 22 ms, or live-like work slows > 5% beside the replay. If Smooth 60 off clearly improves
the worker's time or late game frames, Smooth 60 is costing the game its 30 and that comes first. The send dump needs a
hash of every send (`K2_FIG_SHADOW_HASH_EVERY=1`), which perturbs live time: take timings from a pass without it.

#### Ready for the morning play test (2026-12-08 20:10; not committed)
- Exe 20:10: the helper cuts plus `K2_FIG_E2_TIMING` (`[e2t]` lines: helper ready, replay start/end, deadline). Previous
  exes in `work/build` (`kessen2-prehelpercut.exe`, `kessen2-pre-e2t.exe`). Compiles; not run. `threadtest` and `e2test`
  need send dumps that no longer exist, so engine2's thread test was not re-run.
- Desktop shortcuts "Kessen II test 1 - on / 2 - off / 3 - capture" (`work/play-pass.cmd`; saves the log as
  `work/pass-*.log`, restores kessen2.ini). Same heavy special attack in each; close the game normally.
- Then: `python -I work/e2t_stats.py`; offline timing of `work/heavy.dump` (local only, game data).
- Offline "nothing to blend" split on `work/figcap` (691 pairs): none occur there, so it says nothing; needs live counters.

#### Morning play test result (2026-12-09; pass 1 on, pass 2 off, pass 3 capture; not like for like: attacks differ)
- `e2t_stats.py`: sends >=13 MB (123 jobs): budget p50 29.4 ms (p10 26.9), helper ready p50 15.1, replay p50 13.1 (p90 13.7),
  finished late 39/123 (32%). >=11 MB: late 66/278. Whole session: Smooth 60 on late game frames 34/8590 (0.40%), off 21/9208 (0.23%).
- Kill limits: budget p50 29.3 >= 24 (not killed); replay alone 13.1 <= 20 (not killed). Helper 15.1 + replay 13.1 = 28.2 against
  a 29.3 budget: sequential work has ~1 ms slack, hence the late ones; overlap would recover ~5-8 ms. Not yet measured: offline
  threaded scan+pair+replay (<= 22 ms) and the live slowdown beside the replay (<= 5%).
- Smooth 60 off did not clearly improve the game's own speed (late game frames 0.23% vs 0.40%, different attacks): the 30 comes
  second, the late in-betweens first. `work/heavy.dump` (749 MB, game data, local only) captured for the offline timing.
- Next: offline timing of the overlap design on heavy.dump, then decide whether to build it.

#### Offline chain timing on work/heavy.dump (2026-12-09; `work/stage5/e2/e2test.exe`, rebuilt from current sources, BelowNormal)
- 60 records, first 12.2 MB. Identity: engine A 60/60, engine B 60/60, B output equal to A 60/60.
- Alone A 11.34 / B 11.44 ms; side by side 10.98 / 11.05 (no slowdown, limit 5%: PASS).
- Chain (submit next send, helper scan+pair+patch, then replay in-between, while engine A replays the next frame):
  p50 21.09, p90 22.32, max 22.95 ms, all 59 within 28 ms. No gaps, no nothing-to-blend, none late.
- Live, same size class (>=13 MB): helper ready p50 15.1, replay p50 13.1 = 28.2 ms, 32% late. Offline: helper ~9.7 + replay 11.4 = 21.1.
  So the serial chain already meets the 22 ms limit offline; the live excess (~5 ms helper, ~2 ms replay) is contention
  (game thread, VU1 worker, GS and audio threads, spin of engine2), not work. Overlap would save at most the ~3-5 ms of
  scan+pair that could run before the patch; the first lever is the live contention.
- Next: find the live contention (helper thread priority/affinity, engine2 spin-yield burning a core, core count) before building overlap.

#### Fable challenge of the "contention" conclusion (2026-12-09; accepted)
- "Contention" is not shown and as worded unfalsifiable: it is the residual of a non-equivalent comparison. Live [e2t] helper-ready is
  timed from `figengine2::submit` (vu1_microvu.cpp:562), BEFORE takeSnap, the 13 MB `g_bytes->assign` and the helper submit (~602);
  offline t0 sits at the helper submit with bytes in memory. Part of the ~5 ms "helper excess" may be that serial pre-submit work.
  Also: live >=13 MB (to 14.3) vs offline 12.2 MB (replay +15% by size alone); helper idle-time 13 MB copy and queueing
  (`drainForTest` offline only); memory-bandwidth sharing; the 0.40% vs 0.23% late frames must not be cited either way.
- Pass-1 summary line (all sizes, not heavy): helper scan 1.38 + pair 1.67 + patch 1.07 ms, job-to-result 4.14 ms (max 22.6), patch copy missed 0, displaced 0.
  It has no per-job split for heavy sends.
- Predeclared reading, medians, jobs >=13 MB, split helper-ready into (a) engine2 submit -> helper submit, (b) helper submit -> ready minus
  scan+pair+patch (queue/wake), (c) scan+pair+patch vs offline at matched size:
  contention supported only if (c) >= 1.25x offline AND wall minus thread-CPU time >= 2 ms per job (or CPU time itself inflated);
  rejected if (a)+(b) >= 3 ms AND (c) within 10% of offline -> lever is ordering (submit the helper job before takeSnap/copy, or hand over the buffer without the copy).
- Needs one instrumented play pass (frame log with H lines + e2t, thread CPU times); not run.

#### Per-job split, play pass 2026-12-09 07:15 (build 06:51; `work/pass-on.log`, script `work/e2t_split.py`; earlier log kept as `work/pass-on-0933.log`)
- Meteor Shower once per run; this run's sends peaked at 11.4 MB (the 13-14 MB of the first pass did not recur), so the set is
  229 jobs >= 10.5 MB (mean 10.5 MB). Late: 11/228 (4.8%).
- Medians (p90) ms: (a) engine2 submit -> helper submit 0.84 (1.06); (b) helper submit -> start 0.01 (0.02);
  helper start -> ready wall 12.44 (13.47), thread CPU 12.30 (13.32), wall - CPU 0.32; replay wall 11.81 (12.70), CPU 11.72, wall - CPU 0.11;
  helper ready 13.27, middle vsync 28.82.
- Offline same exe sources, work/heavy.dump, mean 12.4 MB, engine A concurrent: helper 9.37 (p90 10.59), replay 11.3; chain p50 20.67, max 23.07.
  Scaled to 10.5 MB by size: helper ~7.9 offline vs 12.3 live (~1.55x), replay ~9.6 vs 11.8 (~1.2x).
- Predeclared reading: ordering/queueing REJECTED ((a)+(b) = 0.85 < 3 ms). Preemption REJECTED (wall - CPU 0.3 and 0.1 ms < 2).
  What remains is the "CPU time itself inflated" branch: the helper does the same work ~1.5x slower live than offline while running
  the whole time (cache, memory bandwidth, SMT sibling or frequency; thread priority and affinity will not fix that). Not separated: which
  of cache/bandwidth/SMT/frequency. Calibration of the cycle counter is a 20 ms spin; wall, measured independently, agrees with it.
- Consequence: the lever is less helper work (the helper is 12.3 ms of CPU, ~60% of the chain), not scheduling. Candidates: the scan (~1.4 ms mean)
  and pair (~1.7) and patch (~1.1) are all-size means; split by stage for heavy sends first.

#### Fable challenge of the per-job split (2026-12-09; accepted)
- Rejection of queueing/preemption stands (cycle counter = scheduled TSC time on Zen 3, so wall~CPU rules out waiting only). "CPU inflated 1.5x by
  shared resources" is NOT shown: the size scaling compares two different attacks by bytes only, and pass-on.log itself is non-linear
  (8 MB jobs hcpu ~6 ms = 0.74 ms/MB; 10.5 MB jobs 12.3 ms = 1.17 ms/MB). Per-job scan/pair/patch are not in [e2t].
  Replay (11.8 ms, as large as the helper) is unexamined. CPU: Ryzen 7 5700X, 8 cores / 16 threads.
- The 8 late jobs of 143 (>=10.5 MB with both times known): 3 replay spikes (21.0, 16.1, 16.4 ms; rcpu equals wall), 3 helper spikes
  (16.1, 18.4, 21.8 ms; hcpu equals wall), 2 only ~0.3-0.5 ms late. Tails are CPU-time spikes in either thread, not waits.
- Next, predeclared: add hscan/hpair/hpatch to [e2t] and log cyclesPerNs once; re-capture a heavy attack with the send dump
  (aim for the 13-14 MB case, which had 32% late and is unmeasured with this instrumentation); run e2test idle on that same capture; ratio of
  live/offline helper median per matched job, jobs >= 10.5 MB: <= 1.15 no inflation (cut work), >= 1.30 real inflation (controls, one
  variable each: SMT pinning, 64 MB memcpy streamer, per-core MHz), between: repeat once. Do not optimise before this.

#### Matched pass prepared (2026-12-09; build 07:20, not run)
- `[e2t]` lines now also carry `seq`, `hscan`, `hpair`, `hpatch` (helper stage times for that pair); `[e2t] cycles_per_ns=` printed once.
  `e2test.exe` prints `[e2off] seq= kb= hscan= hpair= hpatch=` per chain job; match live and offline jobs by `seq`.
- Shortcut "Kessen II test 4 - matched" (`work/play-pass.cmd matched`): K2_FIG_E2_TIMING + send dump `work/heavy2.dump` (sends >= 10 MB) +
  SHADOW_HASH_EVERY=1. Hashing every send perturbs the live game thread (not the helper); pass-on.log (no hashing) stays the unperturbed
  live reference. Predeclared ratios: see the Fable challenge above (<= 1.15 / >= 1.30 / between).

#### Opus review of the 07:20 build (2026-12-09): no bugs; fixes taken, build 07:24
- Flat patch table: cannot fill (cap >= 2 x bones, full 64-byte key compared, no rehash), flags as the old map, output identical; g_midAt seqlock
  pattern is correct. Taken: cycle-rate calibration is now the best of three 7 ms spins (a preemption only lowers a rate); all K2_FIG_E2_TIMING
  gates now mean "set and non-zero"; helper startNs only under timingOn_. Left: g_midAt stores run every middle vsync (3 atomic stores,
  negligible), the C4456 shadow at fig_interp.cpp:810/903 and a possibly unused <unordered_map> include (nits).

#### Matched result (2026-12-09 07:33; build 07:24; `work/pass-matched.log`, `work/heavy2.dump`, `work/e2t_match.py`; cycles_per_ns 3.39)
- 58 jobs matched by seq (same send sizes, 11.6 MB mean; the dump holds 60 records). Offline idle (engine A concurrent): helper 8.09 ms,
  replay ~10.8, chain p50 18.96, max 20.83, identity 60/60.
- Live helper scan+pair+patch: median 10.79 vs offline 8.09: ratio of medians 1.33, median per-job ratio 1.31 (limits: <= 1.15 none, >= 1.30 real, between repeat).
  By stage (live/offline): scan 1.20, pair 1.28, patch 1.30; live medians scan 3.25 / pair 4.21 / patch 2.50, offline 2.71 / 3.33 / 1.85.
- Reading: just over the 1.30 line, and uniform across stages (Fable: uniform points to frequency or SMT, concentrated to cache). Marginal; this pass had
  every-send hashing and the 1 GB dump writing on, which adds load of its own, so the ratio may overstate the unperturbed game.
- Next (controls, offline, one variable each, only now justified): helper on an SMT sibling of a busy core vs its own physical core; a 64 MB memcpy
  streamer on another core; per-core MHz during a live pass.

#### Offline controls (2026-12-09; `work/stage5/e2/controls.ps1`, e2test with E2_CHAIN_ONLY, heavy2.dump 11.6 MB, Ryzen 7 5700X 8c/16t, BelowNormal; logs ctl-*.log)
Helper scan+pair+patch p50 (ms): own physical cores (CPUs 0,2) 8.00 / 8.08 (ABBA); free (all CPUs) 8.06; SMT siblings of ONE core (CPUs 0,1) 11.21 / 10.87;
own cores + a 64 MB memcpy streamer on another core 12.23. Chain p50: 19.9 / 20.1, free 18.9, siblings 26.5 / 26.6, streamer 24.3.
- Live/offline ratio 1.31-1.33 is reproduced by either control: an SMT sibling busy beside the helper (+37%) or heavy memory traffic (+53%, an extreme load).
  With nothing else running the helper keeps 8.0 even when free to move: so live, the helper is probably landing beside a busy thread. Not separated live which of the two it is.
- Candidate lever (cost small, risk low): reserve physical cores for the chain: pin the helper and engine2 threads to two physical cores whose SMT siblings are
  excluded from the process affinity (derive from GetLogicalProcessorInformationEx, no-op when < 8 logical CPUs or on any doubt), off by default, setting + CLI flag.
  Also catches CPU-bound game threads sharing one core. Expected: helper 10.8 -> ~8 ms, chain 28 -> ~25 ms live against a 29 ms budget.
  Test: live ABBA (pin on/off, same attack, same session) with K2_FIG_E2_TIMING; limits to state before: helper median <= 9.0 ms and late share
  down by >= half; a fall in the game's own vsync rate (guest_vps < 60) or in other threads' speed fails it.

#### Fable on the pinning proposal (2026-12-09; accepted) and the logging build 07:41
- The controls show two loads that can each give ~1.3x; they do not identify the live one. Per-job live/offline ratio is not constant: 0.98-2.22
  (p10 1.08, p25 1.17, p75 1.45, p90 1.57), ~10 jobs <= 1.16, while the offline SMT arm is a tight ~1.35x: live is an intermittent slowdown.
  Removing sibling CPUs from process affinity does not reserve cores (CPU sets would), and takes 4 of 16 CPUs from the EE/VU1/GS/audio threads.
  Absolute 9.0 ms limit is invalid across attacks (0.74 ms/MB at 8 MB, 1.17 at 10.5): use the per-job ratio to offline on the same sends.
  ABBA by pass cannot work (Meteor Shower once per run, differs): toggle inside one run in blocks of ~8 jobs. Decision: log first, build no pin option yet.
- Build 07:41 (zero behaviour change, only with K2_FIG_E2_TIMING): `[e2t]` adds hcpuA/hcpuB (logical CPU at helper start/end), sibcpu, sibbusy and selfbusy (busy
  share of the sibling and own CPU during the pair, NtQuerySystemInformation class 8), kern (a fixed 150000-step integer spin in ns at helper job start),
  rcpuA/rcpuB (replay CPUs). Offline check with K2_FIG_E2_TIMING=1 (chain only): own cores helper 8.08 ms sibbusy 0.00; SMT siblings 11.06 ms sibbusy 1.00;
  free 8.12 ms sibbusy 0.00. The kernel (193.6 us vs 195.2 us in the SMT arm) does NOT see SMT (latency-bound chain), so it reads frequency only.
- Predeclared reading (from Fable), one play pass without hashing or dump, per matched job vs offline ctl-sep1 / p-sep: SMT placement if jobs with sibbusy >= 0.5
  have median ratio >= 1.25 and the rest <= 1.12; frequency if kern is uniformly 8-15% over offline regardless of sibling; memory/cache if neither
  explains the slow jobs (then no pin option; cut or copy less); otherwise mixed and no pin justified.

#### Probe pass 2026-12-09 07:48 (build 07:41, `work/pass-on.log`, no hashing, no dump; analysis inline, 204 jobs >= 9.5 MB, mean 10.1 MB)
- SMT sibling: busy for 39 jobs (sibbusy >= 0.5), idle for 165. Helper median 12.84 ms (busy) vs 12.23 (idle), at 10.0 vs 10.3 MB: +5% only
  (by size bin 9.5-10.5 MB: 12.81 vs 12.18; 10.5-11.5 MB: 12.89 vs 12.23). Offline the same placement cost +37%. Own-CPU busy 1.0; the helper migrated between CPUs in 135 of 204 jobs.
- Spin kernel at job start: two levels, 242 us (80%) and 194 us (20%, the offline value 193.6). Helper median 12.40 ms at the 242 us level vs 11.94 at the 194 us
  level (+4%) at equal size. So neither a busy sibling nor the start-of-job clock level explains a 1.3-1.5x helper time. (The two levels may be a wake-up ramp after
  idle rather than the sustained clock; not separated.)
- Rejected by the predeclared reading: the SMT-sibling pin/core-reservation option (the busy-sibling effect is 5%, limit for support was >= 25%).
  Remaining: memory/cache traffic from the other game threads, a sustained clock/power effect during the job, or attack-specific work (no offline reference for
  this attack). Next lever by the plan's own rule: cut or copy less (the helper is ~12 ms CPU of the chain).

#### Helper work cut (2026-12-09; build 07:57, not yet played; not committed)
- Profile on heavy2.dump (11.6 MB, 5,616 parts/send): scan 2.85 / world 0.13 / pair 3.11 / patch 1.80 ms = 7.89 (`work/stage5/helperbench/bench2.cpp`).
  Pair: 149,478 grid lookups per send (27 per part) of which only 7,381 hit a cell; each lookup hashed 12 bytes byte-wise with FNV.
- Changes (app/fig_interp.cpp/.h, fig_helper.cpp/.h): (1) pairPartsFlat: a multiply-mix cell key and a 64 Kbit occupancy filter in front of the table
  (pair 3.11 -> 1.9 ms; hash only addresses the table, candidates are still visited in cell and index order); (2) scanSendInto reuses the SendScan storage
  (helper keeps a spare, no gain measurable offline, kept for page faults live); (3) the 0x800-byte program hash is taken only when an MPG upload may have changed
  the code (progStale): 1,508 runs a send, 3 recomputes (~0.15 ms; the scan is mostly the 350k-code walk, ~7 ns a code).
- Identity: `pairsame.exe` (HEAD's scanSend, pairPartsFlat and patchSend compiled beside the new ones) on both captures (117 consecutive pairs / 120 sends): scans equal
  in every Part and camera field, pairs and PairStats equal, patched bytes equal; e2test identity 60/60 live-hash, B equal to A 60/60.
- Result offline (e2test chain, same machine): helper 8.09 -> 7.05 ms p50 (p90 8.00), chain p50 20.67 -> 18.00 ms, max 20.98. About -13% on the helper, -1 ms; the live
  helper at ~1.3x offline would gain ~1.3 ms of the ~28 ms. Not enough on its own; the replay (10.9 ms, half the chain) is unexamined.
- Review: not yet (Fable stands in for Codex; change is ~70 lines of fig_interp/fig_helper with an identity harness).

#### Codex review of the helper changes (2026-12-09, first Codex run on the new subscription; result `work/codex-helper-result.md`)
- Confirmed by Codex: scan reuse resets every field; MPG invalidation covers all writes incl. wraparound; no new race; occupancy filter has no false negatives.
- Taken (build 08:20): K2_FIG_BONES now means set, non-empty and not "0"; zero cycle calibration returns 0 instead of an undefined conversion; NtQuery length checked.
- Rejected, with reasons: (a) hash collision merging cells: a 64-bit key, same exposure as the old FNV key (collision odds ~n^2/2^64 for ~6k cells); exact (label, program, x, y, z)
  equality would cost on every probe; (b) float->int UB on non-finite centroids and the n_ counter race are pre-existing, outside this change; (c) group-relative CPU ids
  (one processor group here), readyNs stamp order and 2 KiB CpuLoad zero-init (diagnostics only, microseconds); (d) patch table sizing: a small allocation saving, not a bottleneck.
- Second Codex round on the final diff: not run (the fixes are diagnostics-only).

#### Replay profile and what a cut would buy (2026-12-09; `work/stage5/e2/replaybench.cpp`, heavy2.dump 10.0 MB sends, engine A only)
- Replay 10.7 ms per send: VU1 execution (execTicks) 7.7, kick copies 0.6, parse + unpack + clear 2.4. 26,564 programs and 26,614 kicks per send (~290 ns per program).
- Sampler (every ~150 us, 360 sends): JIT code 46%; Engine::unpack 10.7%; onKick 6.9%; processSend 6.1%; kzvuExecute 5.0%; runProgram 3.8%; FPControlRegister::GetCurrent 2.7%
  (twice per kick: GifDeliver saves and restores MXCSR, KzvuShims.cpp:218); _NLG_Return2 2.3%; mVUexecute 1.9%; GetGSPacketSize 1.5%; mVUcleanUpVU1/XGKICK ~2%; vector inserts ~3%.
  Real VU1 work is about half of the replay; per-program and per-kick overhead is the other cut-able part (~1 ms at most, in vendored kzvu and our onKick/unpack).
- Projection from the 13-14 MB pass (122 heavy jobs, 32.8% late): shifting every job's end earlier by 1.3 ms (the helper cut live, 1.0 ms offline x 1.3) gives 16.4% late;
  2.3 ms gives 6.6%; 3.5 ms gives 1.6%. A shift model (middle vsync fixed), an estimate, not a measurement.

#### Replay overhead: MXCSR switch per kick tried and dropped (2026-12-09)
- Skipping the host MXCSR save/switch/restore around each XGKICK callback (KzvuConfig::xgkickKeepVuFpcr, vendored kzvu patch; our onKick copies bytes) ABBA on
  heavy2.dump (240 sends per arm): base 11.11 / 11.15 ms, keep 10.99 / 10.94 ms: -0.17 ms (1.5%), under the 5% noise bar and not worth diverging the vendored kzvu.
  Reverted. The sampler's 2.7% for FPControlRegister::GetCurrent overstated the saving.
- Remaining replay overhead is per-program (~100 ns x 26.5k programs in kzvuExecute/mVUexecute/cleanup, ~2.6 ms) and the 2.4 ms parse/unpack/clear; neither has a cheap local cut. Unpack
  is already direct stores for the common formats. A further cut means batching programs inside kzvu, a deeper change.

#### Play test of the helper cut (2026-12-09 08:26; build 08:14; `work/pass-on-helpercut.log` vs `work/pass-on-0933.log`; different sessions and attacks, not ABBA)
- Max send 11.9 MB this time (the 13-14 MB case did not recur). Size bands: 11.5-12.5 MB: late 7/137 (5.1%) vs 25/146 (17.1%) before; helper-ready p50 11.62 vs 15.00 ms
  (-3.4 ms, more than the ~1.3 ms projected: sessions differ); end p50 24.47 vs 27.26. 10.5-11.5 MB: late 6/122 (4.9%) vs 1/45 (2.2%), helper p50 10.53 vs 13.30 (small n).
  >= 11 MB overall: 11/170 (6.5%) vs 66/270 (24.4%), mid-vsync margin p10 +0.90 vs -1.38 ms. guest_vps 59.9-60.1 throughout, no audio underruns.
- Reading: consistent with the projection (late share falls to ~5% where the old build had ~17-33%), but not an ABBA, so the size of the gain is not established; the 13+ MB case is untested.
  The user's eye test of the picture is still pending. Nothing committed.

#### Hand-over for the next Solid 60 session (2026-12-09)
- State: uncommitted, built 08:14 (`out/kessen2/Release/kessen2.exe`): helper speedup (fig_interp.cpp pair hash + occupancy filter, scanSendInto, progStale; flat patch table),
  K2_FIG_E2_TIMING diagnostics (fig_engine2.cpp, fig_helper.cpp/.h, fig_present.cpp/.h), K2_FIG_BONES switch. Verified identical to HEAD offline (`work/stage5/helperbench/pairsame.exe`),
  Codex reviewed (work/codex-helper-result.md), play test: late in-betweens 17% -> 5% at 11.5-12.5 MB (not ABBA). Not committed: the user decides (a commit is the natural cut).
- Open: (1) the user's eye test of the special attacks; (2) the 13-14 MB Meteor Shower case never recurred, re-test it with test 1 (shortcut) and compare with `work/pass-on-0933.log`
  (`work/e2t_split.py`, `work/e2t_match.py`); (3) levers left: overlap of helper and replay (Fable: marginal), batching programs inside kzvu (~2.6 ms per-program overhead, deep),
  later presentation of the in-between (parked); (4) the "nothing to blend" and cut categories (7.8% + 2.0% of active frames) are unexplained live.
- Tools: shortcuts "Kessen II test 1 - on / 2 - off / 3 - capture / 4 - matched" (`work/play-pass.cmd`); offline `work/stage5/e2/e2test.exe`, `replaybench.exe`, `controls.ps1`.

#### Eye test of build 08:14 (user, 2026-12-09, shortcut "Kessen II 60fps")
- "Slight improvement, I think." No picture problems reported. Next: test 1 (Meteor Shower, 13+ MB case).

#### Test 1 re-run on build 08:14 (user, 2026-12-09 08:37; `work/pass-on.log`; `work/e2t_bands.py` bands by send size; not ABBA, different sessions)
- Max send 12.4 MB: the 13-14 MB case did NOT recur a third time, so the 13+ MB late share stays unmeasured on the new build. 60 VBlank/s (59.8-60.1), 0 underruns.
- Late in-betweens by send size, new build (this run / earlier 08:26 run) against the old build (`pass-on-0933.log`):
  11-12 MB 7.3% (8/110) / 5.8% against 13.8% (18/130); 12-13 MB 10.3% (15/146) against 31.0% (13/42); 13-15 MB none on the new build against 35.1% (34/97).
  Helper-ready p50 at 12-13 MB: 12.2 against 15.4 ms; in-between end p50 25.5 against 28.3 ms (budget ~29).
- Reading: late share falls roughly 3x at 12-13 MB, but 10% is still above the 5% bar there; the trend with size means 13+ MB would probably still be over it. Smaller sends (<11 MB) are at 0-1%.
- Eye test (above): slight improvement.

#### Meteor Shower: one clear game hitch near the end of the attack (user report 2026-12-09; read from the existing logs, nothing run)
- User: "one clear slowdown in meteor, fps drops to ~28". In `pass-on.log` the 5 s window at vsync 10882 reads 28.8 game fps: one frame of 136.9 ms (frame 5043), one of 82.7 (5059), one of 42.9 (5090).
- It follows the heavy part (sends 12 MB, windows before are 30.0). The slow frames are small: sends 0.9 MB, vu1wait 1.6 ms, blocked 0, worker 1.6 ms; game_ms 135 for guest_mcyc 18 (ns_per_cyc 7.5, normal ~3.4), so the game thread itself is slow, not the VU1 worker, helper or in-between.
- Same place in every Meteor pass: `pass-on-helpercut` frame 5437 114.7 ms, `pass-on-0933` frames 5487 197.1 and 5503 111.5, and **`pass-off` (Smooth 60 off)** frames 6148 220.4 and 6164 66.2, all sends 0.83-0.90 MB. So Smooth 60 does not cause it and the helper work does not touch it.
- `[stall]` samples of the game thread during these frames show guest pc 0x66c338 / 0x66c534 / 0x66c644 (4-6 hits per log), a spot not yet identified. Hypothesis, not tested: effect teardown or a load at the end of the attack. Next, cheapest first: `--probe` on the function around 0x66c3xx for counts and arguments, or the in-process sampler on a replay to the same spot.

## Next direction after the helper cut: Meteor Shower hitch first (2026-12-09; read-only analysis, nothing run or built)
**Recommendation: (B) first, (A) parked.** Basis is all read from existing logs (`work/pass-on*.log`, `pass-off.log`, `e2t_bands.py`); no new run.

### What each is worth (measured / inferred)
- (A) Late in-betweens, whole Test-1 passes (measured): new build `pass-on.log` 25 late of 1,106 jobs (2.3%), `pass-on-helpercut.log` 14 of 367 (3.8%), old
  `pass-on-0933.log` 71 of 1,586 (4.5%). A late in-between costs one picture of 30 fps for one game frame; the user's eye test said "slight improvement" and reported
  no picture problem. Remaining late ones are concentrated at 12-13 MB (10%). Visible gain left: small (inferred: a handful of single-frame misses per attack).
  Cost: batching programs inside vendored kzvu (~2.6 ms, deep, regression-prone) or overlap (Fable: marginal). Risk medium, benefit hard to see.
- (B) Hitch (measured): present in all four Meteor passes including Smooth 60 off (`pass-off` frames 220 and 66 ms), 1-3 frames of 43-220 ms per attack, the user saw it as the
  one clear dip (~28). A game frame over 33 ms cannot be hidden by Smooth 60 (plan 12-08), so it is the one thing that breaks "solid 60" visibly. Game thread ~2x slow per guest
  cycle (7.5 vs 3.4 ns/cyc) at 0.9 MB sends, so not VU1/GS/helper. Fix size unknown; diagnosis is cheap.
- Confounders: sessions and attacks differ between logs, so "same place" rests on frame numbers near the attack's end (5043-5090, 5437, 5487-5503, 6148-6164: different
  per run because the passes differ in length, not proven same moment). The `[stall]` pc hits (4-6 per log at 0x66c338/534/644) are samples, not a profile; a pc range could also be
  a generic helper (memcpy/decompress) called from the cause. Hypotheses: effect teardown/overlay unload, a decompress or file read (cd_reads/blocked_ms were 0 in the sample, which argues
  against I/O), or host-side: allocation/page-fault storm, or a host thread (audio, helper, AI) stealing the core. ns/cyc 2x with blocked 0 favours host contention or cold memory over game logic.

### Ranked options
1. **B1 diagnose (recommended, ~1 hour, 1 short launch):** identify 0x66c338-0x66c644 offline first (Ghidra headless on `game/`, local only, name function and callers; no launch).
   Then one Meteor run with `--probe` on that function (counts, args) plus `PS2X_PERF_LOG` and, in the slow frames only, a lightweight time split (ee/dma/rest) to see if
   the time is in guest code (count of guest cycles high) or host (cycles low, wall high). Guest cycles was 18 M for 135 ms: low, so host/wall is expected. Then check page faults / working set / other threads
   in that window (Windows ETW or `GetProcessMemoryInfo` page-fault delta sampled per game frame; cheaper than a profiler).
2. B2 fix whatever B1 names (prefetch/pre-touch memory, move work off the game thread, avoid a Sleep or lock). Size unknown until B1.
3. A (kzvu program batching / overlap) only if B1 shows the hitch is unfixable or after the user reports remaining visible misses at 12+ MB. Re-measure 13+ MB when it recurs, no special run.
4. Not now: later presentation of the in-between, native 60 (parked).

### Predeclared test for B1/B2 (fixed before the run)
- Run: build with the diagnostics only, Meteor Shower via shortcut 1 (Smooth 60 on), same save and attack, 2 runs (one extra if the first has no hitch); user hands off the controller as the existing pass does.
- Valid run: attack reaches its end, 60 VBlank/s, 0 underruns, the hitch reproduces (>= 1 game frame over 60 ms with send < 2 MB after the heavy part); otherwise the run is unusable, not a pass.
- B1 passes if the time of a slow frame is split into guest cycles vs wall with a named cause class (guest function / host contention / memory faults) in both runs.
- B2 (after a fix) passes if, in 2 consecutive Meteor runs, no game frame over 50 ms follows the heavy part (baseline: 1-3 per attack, 43-220 ms) and the lowest 5 s game fps is >= 29.5 (baseline 28.8); a control: a different attack must not regress (late game frames <= 2 per minute, 60 VBlank/s, 0 underruns). A/B in ABBA on Smooth 60 on/off is unnecessary since the hitch exists with it off; compare against the existing logs only for the baseline numbers, and say they are different sessions.
- Cheapest confirmation that (B) is host-side: the guest-cycle count of the slow frames already logged (18 M cycles for 135 ms) versus normal frames; that is already in `pass-on.log` and is consistent with it.
- Fable methodology challenge: not triggered (diagnosis of a routine bug); Codex review required for any timing or game-thread change from B2.

#### B1 step 1: what is at 0x66c3xx (2026-12-09; Haiku read of `generated/` headers and call sites, offline, not yet checked by hand)
- All three sampled pcs are the instruction after a JAL return inside one family of resident (non-overlay) recursive functions: FUN_0066c300 (0x66c300-0x66c37c: visits four child
  pointers at +0x2C/+0x28/+0x24/+0x20, then tail-calls 0x634CC0; looks like a tree free/visit), FUN_0066c380 (0x66c380-0x66c580: node type word == 1, float bounds work, recurses into
  children; looks like a per-node update/cull), FUN_0066c580 (0x66c580-0x66c660: float bound compares, allocates a node via 0x634D10 when a child slot is empty; looks like a tree insert).
  Callers: FUN_0066bd80, FUN_0066bd50, FUN_0066c280. Roles are guesses from control flow. Reading: a spatial tree (4-way) built, updated and freed around the attack; samples are one
  stack at three depths, consistent with deep recursion at the hitch.
- Consequence for B1: guest cycles were only 18 M for 135 ms, so a tree walk of that size alone does not explain the time; the host side (allocator 0x634D10/0x634CC0 reaching host
  memory, page faults, a first-touch of a big arena) is still the lead. Next: `--probe 0x66c280,0x66bd50,0x66bd80,0x634d10,0x634cc0` counts per frame plus per-frame page-fault delta in the
  slow frames (needs a small diagnostics build and one Meteor run; ask the user first).

#### B1 sampler run (user, 2026-12-09 08:55, shortcut "Kessen II test 5 - hitch" = `work/play-pass.cmd hitch`, build 08:14, no new code; `work/pass-hitch.log`, `work/hitch-report.txt(.raw)`)
- Hitch reproduced: frame 4203 270 ms (game_ms) and 4219 164 ms, sends 0.9 MB, vu1wait 1.6 / 0. In-process sampler (2 ms period, 94 and 56 samples in those frames).
- Not a stall: no waiting leaf, no page-fault or lock wait; the game thread is running guest code the whole time, spread over many functions. Tree family (FUN_0066c/0066b/0067) is on the
  stack in 23 of 94 (24%) and 16 of 56 (29%) samples; runtime overhead leaf (PS2Memory::advanceEeTimers, EeScheduler::advanceGuestCycles/checkpointDue/run) 26 of 94 and 14 of 56 (28% / 25%).
- Numbers: 4203 = 30.4 M guest cycles at 8.88 ns/cycle; 4219 = 15.7 M at 10.4 ns/cycle (normal frames ~3.4). At the console's 294.5 MHz, 30.4 M cycles = **103 ms**. So the game itself
  needs about 3 frames of EE time at this point on real hardware: the hitch is guest work volume (about 3x the 33 ms budget) times our per-cycle slowdown (2.6x). The cost per cycle is high because
  recursion = call/return dispatch, and every `dispatchGuestBranch` calls `checkpointDue(8)` -> `advanceGuestCycles` -> `advanceEeTimers` (ps2_runtime.cpp:1652, EeScheduler.cpp:482-540).
- Bound on any fix: removing ALL runtime overhead (25-28%) takes 270 ms to ~195 ms, still ~6 frames; the console's own 103 ms is the floor without changing what the game does. So a runtime-only
  speed-up cannot make this frame hold 30; it could only shorten it. A fix that reaches 33 ms would have to skip or shrink the game's own work (a patch to the tree rebuild at its trigger), which is
  game-logic risk and needs the trigger understood first (what the tree holds, why it is rebuilt at the end of Meteor Shower).
- Candidate (not built): batch the per-dispatch timer/IOP accounting (accumulate cycles, run advanceEeTimers only when the next timer deadline or a cycle threshold is reached). Touches timing
  in the fork core: Codex review mandatory + numeric timing assertion; expected gain at most ~15-20% of this frame, and a small gain on every recursion-heavy scene. Needs a decision.

## Meteor hitch on a modern PC: options and ceilings (2026-12-09; read-only analysis for the Solid 60 session; nothing run, built or edited)
Read: B1 sections above, `work/hitch-report.txt`, `ps2_runtime.cpp` dispatchGuestBranch (1640-1700), `EeScheduler.cpp` checkpointDue/advanceGuestCycles/catchUpToHostTime (482-560), `ps2_memory.cpp` advanceEeTimers (630+).
`ee_sampler.cpp` and the Ghidra side were not re-read; function behaviour of the tree is not understood yet (unknown, not assumed).

### What the numbers do and do not say
- Measured: 270 ms for 30.4 M accounted cycles; runtime-overhead leaves 25-28% of samples; tree family on stack 24-29%; no waits. The sampler itself costs ~2% (37.6 us per 2 ms sample).
- Caution (inferred): "guest cycles" are the scheduler's model (8 per call dispatch, 32 per backward branch), not real EE cycles. "103 ms on the console" is therefore a modelled figure; call-heavy
  code is charged more or less than hardware. Do not quote 103 ms as fact. 8.9 vs 3.4 ns per modelled cycle is mostly "this code is call-dense": 270 ms / (30.4 M / ~8) is at most ~70 ns per dispatch,
  i.e. a per-call cost, not a memory-latency signature (rdram 32 MB sits in the 5700X's 32 MB L3; SMT and page faults showed no leaf in the sampler). Cheapest check that is not yet done: count dispatches
  (and distinct hasFunction/lookup hits) in the frame; if ns/dispatch is ~60-70 everywhere, per-call cost is the whole story.
- Per call today (read in code): `checkpointDue(8)` -> `advanceGuestCycles` -> `advanceEeTimers(elapsed)` which every time runs `m_ipu.advance`, a CHCR read, a GIF_STAT write, and for each running
  EE timer two 64-bit divides/modulos by kEeClockHz plus compare logic; then deadline loads (atomic acquire x3), `hasFunction` + `lookupFunction` (two lookups) + `isSpecialAddress` before the real call.
  IOP (`kIopBatchEeCycles`) and host catch-up (`kHostCatchUpCheckCycles`) are already batched; the EE timers, IPU and GIF_STAT are not.

### Options (ceiling = best case on this one frame, inferred from the sample shares; none reaches 33 ms)
| # | Level | Step | Ceiling on the 270 ms frame | Basis | Cost / risk |
|---|---|---|---|---|---|
| 1 | local | Lazy timer/IPU accounting: keep `m_eeCycle` as truth, run `advanceEeTimers`/`m_ipu.advance` only (a) when a precomputed "cycles until next timer match/overflow/IPU event" threshold is crossed, (b) before any guest MMIO read or write of the timers, IPU, DMA status or GIF_STAT, (c) at VBlank/event checkpoints. GIF_STAT FQC clear happens on the read path instead of every call. Same modelled cycles, same observable state at every guest-visible point | -20 to -25% (to ~205 ms) | measured shares 25-28%, minus unavoidable per-call counter add | deterministic by construction if (a)-(c) are complete; Codex review mandatory + shadow assertion (below); touches fork core |
| 2 | local | Fast call path: one function-pointer table indexed by address (no hasFunction+lookup+isSpecial), one non-atomic "next work at cycle X" compare per call, inline `Load/Store32/128` with a rdram-range fast path | -10 to -15% more (inferred; `hasFunction`/`lookupFunction`/`isSpecialAddress`/`translateAddress`/`Load128`/`Store128` leaves in the 133 s sampler run, each 0.4-0.8% of all samples, ~5% together of busy time) | sampler list | small; risk low-medium (special addresses, overlays must still resolve) |
| 3 | subsystem | Native host version of the 4-way tree family (FUN_0066c300/380/580 + callers 0066bd50/bd80/c280), bit-exact on rdram, calling the guest allocator at 0x634D10/0x634CC0 as before, and adding the exact modelled cycle charge it would have had (counted per path, 8/call, 32/back edge) so timing stays identical | removes at most the 24-29% tree share, and most of its overhead; together with 1+2 ~ 130-150 ms (inferred) | share of stacks | needs the code decompiled and understood first; selftest harness (hle_audit style: same inputs, compare return + all RAM) over captured RAM states; float-bounds math must match the recompiled FPU semantics; medium effort, medium risk |
| 4 | architecture | Parallel / speculative tree rebuild on another core | none usable | the tree is built by calls to the guest's shared heap allocator (0x634D10/0x634CC0) and the game thread reads/writes the same RAM; a snapshot-and-run-ahead cannot be merged without knowing exactly what the rebuild reads and writes; PS2 EE is one thread to the game, and results must be bit-identical | not recommended; reconsider only if step 0 shows the tree is a pure function of a small input and its result is not read for several frames |
| 5 | game-level | Spread or defer the work over frames (if the rebuild is not needed in the same frame) or skip it (if its result is unused after the attack) | the only route that gets to 33 ms | nothing known yet about why the tree is rebuilt at the attack's end | game-logic risk; patch at the trigger via the override layer; needs the code understood; step 0 decides |
| 6 | hide | Present something during the long frame (keep presenting the last pair, flip the picture, keep pad and audio alive) | covers the stutter but not the 28 fps counter dip | inferred: the user sees the counter; the picture would still freeze | Smooth 60 cannot do it (needs the next game frame); only a repeat of the last picture, which is what happens now |

Combined ceiling of 1+2+3 is about 130-150 ms (4-5 frames at 33 ms, from 8): a shorter but still visible hitch. Do not promise "solved". Only 5 (or removing the work) reaches the limit.

### Recommended order (cheapest information first)
0. **Understand the trigger (no launch, ~half a day):** Ghidra headless on the tree family and its callers (what does the 4-way float-bound tree hold: effect/particle/collision/visibility? who calls 0066bd50 at the attack's end? is the result read in the same frame?). Also look at the same moment in PCSX2 (user's own BIOS, allowed) for whether the original game hitches there: frame time in its on-screen stats at the same attack. If the console game also dips, the dip is the game's, and the goal becomes shortening not removing it.
1. **Option 1 + 2 together as one subsystem change** (they are the same hot path and a shared test): benefits every recursion-heavy scene, not only this frame.
2. Option 3 only if step 0 says the tree is stable, small in interface, and 5 is not possible.
3. Option 5 as soon as step 0 shows the work can be deferred or skipped; it beats everything else on ceiling.

### Cheapest confirming measurement for the top choice (no game launch)
- Offline microbench on the fork: time `advanceEeTimers` + `checkpointDue` per call with 0-4 running timers (what Kessen II's game enables is read from the timer mode registers in the log or a probe; unknown now) and extrapolate to 3.8 M dispatches. If the call costs >= 20 ns the 25-28% claim is plausible and the lazy path can reach ~5 ns. Takes minutes, no game data.
- Shadow assertion (what makes 1 safe): a debug build that runs the old and the new accounting side by side and, at every guest MMIO access to timers/IPU/GIF_STAT/DMA status and at every checkpoint, compares timer counts, remainders, pending-interrupt mask, IPU state and `m_eeCycle`. Run over the existing replay (a recorded Meteor replay, with the user's approval for launches).

### Predeclared test for option 1+2 (fixed before the work)
- Equivalence (must be exact): shadow compare 0 mismatches over one Meteor replay and one normal battle replay (>= 5 min each, >= 1e9 accounted cycles), scene and overlay-load sequence unchanged, VBlank count at the end of the replay identical to the old build's.
- Existing tests: the toolkit's `ps2x_tests` 544 of 544 plus the IOP tests, rebuilt fresh; a new unit test that drives both accounting paths with random cycle charges and random timer/IPU register accesses and compares state (fails on a version missing the "flush before MMIO read" rule).
- Speed (same session, ABBA, build A = HEAD, B = change, 3 Meteor replays each, medians; settled): game-thread ms per accounted megacycle in the hitch window and in a normal battle window; limit stated before running: hitch-frame wall time down >= 20% (270 -> <= 216 ms) and normal-battle game_ms per megacycle down >= 5% with no scene slower; anything less is reported as failed, not relaxed. Sampler on: runtime-overhead share falls from 25-28% to <= 10%.
- Guard: 60 VBlank/s, 0 underruns, no new `[iop:wait] gave up`; eye test by the user in a battle and Meteor, as a separate gate. Codex review before any play test (timing change in the fork core). Fable methodology challenge: this is the direction-setting "is a faster dispatcher the right lever" question given a ceiling below 33 ms, so consult it before building if step 0 is not done first.

## B1 step 0: what the tree is (2026-12-09; Ghidra headless on the existing project, local output `work/ghidra/tree/*.c`, read by hand; no launch, nothing built)
Decompiled 0x66bd00-0x66c670 and the allocator 0x634cc0-0x634e00. Words only here (game code stays local).
- **It is a point quadtree of units, rebuilt per call of FUN_0066bdc0**: that function walks every unit through the game's list iterators (two nested lists, units hold a position vector at +0xE0),
  averages the positions, splits them into four quadrants around the mean (FUN_0066c040), seeds the tree with up to four mean points (FUN_0066c280, type 2), then inserts every unit again:
  one point per unit (type 1), or eight points at +0x260 for units whose class check (FUN_00659850) returns 2, skipping units whose state word at +0x224 is 0x4E. FUN_0066c280 / FUN_0066c580 are the
  insert (recurse to the child slot chosen by comparing x then y with the node's point; allocate where empty). FUN_0066c380 is the range query (bounding-box flags from the node's point, optional
  filter callback, a result callback, recurse into the quadrants the box touches). FUN_0066bd80 frees the whole tree (post-order recursion into FUN_0066c300, one free per node) and FUN_0066bd50 starts a query.
- **Nodes come from a fixed pool of 610 (0x262) nodes of 0x30 bytes**; alloc scans a free-flag array from a rotating cursor (worst case 610 steps), free sets one flag. No heap, no host memory: the earlier
  "allocator reaches host memory / page faults" lead is dead for these functions. If the pool runs out the allocator returns null and the insert then writes through address 0 (harmless on the console,
  worth knowing: a full pool means the tree silently loses units).
- **Not balanced.** A point quadtree inserted in list order degenerates to a chain when many points share an x/y ordering (units in a column, or piled at the same spot at the end of an attack):
  insert cost per unit grows with depth, so the build is O(n^2) in the worst case with 600 units x up to 8 points; each recursion level is one guest call (8 modelled cycles + the host dispatch cost).
  This explains deep recursion on the stack and the call-dense profile (inferred, not measured: depth and node counts are not logged).
- **The tree is 24-29% of the frame's samples, not all of it.** The other ~70% is plain guest code over many functions, so even a free tree would leave ~190-205 ms (inferred from the share).
  Option 5 (skip or defer the tree) therefore cannot reach 33 ms alone; it would need the whole 30 M-cycle frame to shrink to one third. That moves the realistic goal to "shorten the hitch with the
  dispatch cost cut (options 1+2) and, only if cheap and safe, a faster tree", not "remove it".
- Not yet known: who calls FUN_0066bdc0 and how often per frame (the callers are above 0x66c280; the sampler stacks name 0x66bd50/bd80/c280 only), whether a query follows every build, and node counts at the hitch.
- **Cheapest next measurement (needs a launch, so ask first):** per-frame counters in the slow frames only: calls of FUN_0066bdc0/0066c280/0066c580/0066c380 and the maximum recursion depth of 0066c580
  (a `--probe` on those four addresses plus a depth counter in a diagnostics-only override). If depth per insert is in the hundreds the tree is a real O(n^2) and a native (or depth-bounded, bit-exact) version
  pays; if depth is shallow the tree share is just 600 units x 8 points and only dispatch cost matters (option 1+2 first, as ranked).
- Consequence for the ranking above: option 3 (native tree) rises a little only if the depth counter says so; options 1+2 stay first, and they do not depend on this answer.

#### B1 step 0b: who builds and queries the tree (2026-12-09; Ghidra DumpRefs on the existing project, local `work/ghidra/tree/refs.txt`; no launch)
- Builders: only two callers. FUN_005b8df0 (frees and rebuilds one side's tree, then goes on to per-unit work) and **FUN_005b7a90, which rebuilds the trees of both sides inside a loop of `param_3` iterations**
  (free, rebuild, then FUN_005b7e50 on each side per iteration). The tree sits at +0xB0 of each side's record. Reading (inferred from the loop shape): an iterative unit push-apart / formation relaxation, so
  tree cost is multiplied by the iteration count and by units per side; this is the likeliest reason the work spikes when many units are crowded together at the end of the attack.
- Queriers: 17 call sites (FUN_0066bd50 with a result callback per site: 0x5d4aa0, 0x5d59d0, 0x5da5b0, 0x195b80, 0x5dbda0, 0x5de440, 0x64ef10, 0x64f990, 0x65d490, 0x65e5f0/6c0, 0x5e11a0 ...): hit and
  range tests for attacks and AI against the opposing side's tree. Each query recurses with the box-flag pruning; many queries against a degenerate tree are the second multiplier.
- So the 24-29% tree share is build x iterations plus queries x units. Two cheap things to read next, offline, before any launch: the value of `param_3` at the call sites of FUN_005b7a90 (is it a constant like 2-4 or
  unit-count driven?) and what FUN_005b7e50 changes between rebuilds (if it moves units only a little, a rebuild-free update would be game-logic equivalent only if bit-exact: not recommended).
- A host-side fast path remains option 3: a native bit-exact insert/query/free over the same 610-node pool, charged the same modelled cycles. Its value is bounded by the 24-29% share; decide after the depth
  counters (previous section) and the `param_3` read. No change of the ranking above.

#### B1 step 0c: the loop is a one-shot "settle" step (2026-12-09; Ghidra DumpRefs, local; no launch)
- FUN_005b7a90 has one caller, FUN_00620280, which calls it twice with **30 iterations each** (both side orders): 2 x 30 iterations x (2 frees + 2 rebuilds + 2 FUN_005b7e50 passes) = **~120 tree rebuilds and 120
  relaxation passes inside a single game frame**. FUN_00620280 has one caller: case 3 of a state machine in FUN_00165000 (a phase counter at +0x84 that advances one step per call, then FUN_00624a60).
- That shape (a one-frame burst of 60 relaxation iterations) matches "one or two frames of 160-270 ms, then normal" much better than a gradual per-frame cost: a single step of a phase machine, not the steady
  battle loop. It also fits the sampler: tree 24-29%, the rest relaxation code (FUN_005b7e50 and friends) and general guest code.
- Hypothesis, now cheap to test: the hitch frame is the frame in which case 3 runs. Predicted by `--probe 0x620280` (or a counter at the entry): exactly 1 hit, in frame 4203-class frames only (and one at the
  matching 5043/5437/5487/6148-class frames of the other logs); 0 hits elsewhere. Also not yet known: whether this phase machine runs at the end of an attack or at some other point (battle setup, a
  resumed formation after a special attack); the frame numbers say "end of Meteor" only by the user's description.
- If confirmed, the options change: the work is one-shot and its result is the settled positions after 60 iterations, so (5) "spread over frames" is plausible without touching the other 70%: run the 30+30
  iterations as e.g. 6 steps of 10 over 6 phase calls is NOT safe unless the phase machine already tolerates it (the game checks nothing in between; units must not act between iterations); a host-native tree
  and the dispatch cuts (options 1-3) shorten every one of the 120 rebuilds and are the safe route. A cheaper and safer variant for 60 fps: since the game thread is the only one running, run
  the frame's 270 ms while the presenter keeps showing the last in-between pair (hide, option 6) so the picture does not look frozen: still a 28 fps counter dip.
- Next step: one launch with `--probe 0x620280,0x5b7a90,0x66bdc0` on Meteor (counts per frame; the existing `--probe` prints arguments and counts): approval needed from the user first; no code edit.

#### B1 probe run (user, 2026-12-09 09:28, `play-pass.cmd probe` = Smooth 60 on + `--probe 0x620280,0x5b7a90,0x66bdc0`; `work/pass-probe.log`; read by hand)
- Totals: FUN_00620280 **1 call** (ra 0x165624, the phase machine), FUN_005b7a90 **2 calls** (a2 = 0x1e = 30 iterations each, as read in Ghidra), FUN_0066bdc0 **5,899 calls** (884 returns logged: the probe prints
  calls 1-12 and powers of two, so per-frame counts are not available from it; only timestamps by log position).
- The one 620280 call is printed at log line 1131, after the [perf] block of vsync 9666 (game frame ~4833). **No [perf:slow] line follows near it** (previous: frame 4437 at 24 ms; next: 5426 at 34.9 ms):
  in this run the "settle" step did not produce a visible hitch frame, and the log has no game frame over ~60 ms in the attack's second half. So either the hitch did not reproduce in this run, or step 3 is not the
  hitch (the user's report on this run decides; not asked yet).
- What the probe did show: the early burst. Frames 1416 (1,666 ms, 458 M accounted cycles) and 1417 (304.5 ms, 33.4 M cycles, 9.1 ns/cycle: the same signature as the Meteor hitch, 30.4 M at 8.9) sit
  right beside the first 128 calls of FUN_0066bdc0 (log lines 740-757), i.e. the tree build coincides with the big-frame signature at battle start, not at the end of Meteor.
- Status of the hypothesis: **not confirmed**. The tree builder is called in bursts and a one-frame burst has the right size elsewhere, but the 620280 step did not coincide with a hitch here. Do not build option 3
  on this evidence. Next cheapest: ask the user whether this run showed the dip; if yes, find its frame in the log (`work/pass-probe.log` has [perf:slow] only above ~33 ms wall: the hitch would be listed). A per-frame
  counter (not a print on powers of two) needs a diagnostics edit.

#### B1 probe run: where the dip the user saw is in the log (2026-12-09; user confirmed "yes" he saw it; read by hand)
- The only 5 s window below 30 near the end is vsync 11479-11781 (game_fps 29.6, right after the heavy part ends at e2t frame ~5840; windows before 30.0, after 29.8/29.7). No `[perf:slow]` line (wall > ~33 ms)
  after frame 5722 (48.5 ms) and no `[perf:frame]` line with a frame over 66 ms after the loading frames. So in this run the end-of-attack dip is at most a few frames of 35-50 ms, **not** the 137-270 ms
  hitches of `pass-on` (frame 5043) and `pass-hitch` (4203, 4219). The hitch therefore varies between runs (different battle/attack state), and the settle call (vsync ~9666, mid-attack) is not at the dip.
- So "settle step = the Meteor hitch" is not supported by this run; the big-frame signature (33 M cycles at 9 ns/cycle) was seen at battle start with the tree-builder burst. Open: which game event triggers the
  end-of-Meteor frame in the runs that have it. Cheapest next: rerun test 5 (sampler, which caught it twice) with a per-frame counter of FUN_0066bdc0/0066c280 calls added in a diagnostics override, so a
  slow frame can be matched to a tree-build count; needs a small edit and the user's OK. Until then options 1+2 (dispatch cost) remain the only change justified for every call-heavy frame.

## Team meeting 22 (2026-12-09): the end-of-attack hitch (Codex + Fable; brief `work/meeting-brief.md`, Codex answer `work/meeting-codex.md`)
SOP checklist: Fable's trigger (d) applies (conflicting evidence: the probe run did not reproduce the hitch); Codex as planner/reviewer; both given words-only evidence. Nothing built or launched.
- **Agree (both):** option 6 (find the trigger by instrumentation) comes first; option 1 (dispatch cuts) cannot bring the worst frame under 33 ms (own ceiling ~170-190 ms), so it is a general speed-up to be judged
  on normal battles, not the hitch fix. Cheapest decisive step: one diagnostics edit, printed only for frames over ~60 ms: modelled cycles split into call-charged vs branch-charged, call counts of the tree builder,
  the query, FUN_005b8df0 and FUN_005b7a90, the phase counter at +0x84 (and caller of each build), then 1-2 sampler-test Meteor runs, with a clean run on the same replay for contrast.
- **Accepted corrections to my reading:** (1) ns/cycle is not a slowness unit: the model charges 8 per call and 32 per branch, so call-heavy code looks "slow" per cycle with no contention (3.8 M calls x ~71 ns fits); the
  brief's "normal 3.4" is not what battle frames in `pass-probe.log` show (4.9-5.6; 3.6 in a loading frame): the call/branch split tests it directly. (2) "Same signature at frame 1417" matched two scalars only (it follows a
  1.7 s load frame, sends 0, game thread changed core): not evidence of the same work. (3) The 24-29% share rests on ~135 samples (about +-8 points) from two hitch frames in sampler runs; the probe run had no hitch,
  so the tree's role is untested, neither confirmed nor refuted. (4) "4 of 6 runs" mixes builds and settings; reproduction from an identical save and inputs has never been shown. (5) Some overhead leaves may exist
  only with `PS2X_PERF_LOG` on (eeSchedPerfEnabled, QueryPerformanceCounter): add a diagnostics-off arm. (6) Windows could deschedule/migrate the game thread: compare game-thread CPU time with wall in slow frames
  (`[perf:cpucal]` exists).
- **Test for option 1, restated before any work:** the -20% hitch-frame gate is unmeasurable while the hitch varies 35-270 ms between runs: replace it by wall time per call-charged cycle on matched replay frames (same replay,
  paired), keep 0 shadow mismatches plus a guest-RAM/state hash at fixed VBlanks and a list of timer/IPU/GIF interrupt paths the replays exercised, add unit checks for MMIO boundaries, coincident timer/IPU/GIF events and
  interrupt ordering, report peak frame time and frames over 33 ms per run (the user-visible bar), and include a diagnostics-off arm. Hitch frequency and severity are reported separately; every run is kept, misses included.
- **Rejected / not taken:** nothing substantive rejected. Not accepted yet: Codex's "compare instrumentation off / counters / sampling" matched-run triple for the trigger search is more than the first step needs; two sampler-test runs with the
  counter edit come first.
- **Plan:** (1) small diagnostics override for the counters above (needs the user's OK to edit and to launch); (2) 1-2 sampler-test Meteor runs; (3) decide between option 1 as a general speed-up (test as restated), a tree change,
  or a game-side deferral, on the counts. Fable is consulted again only on the new evidence.

#### Diagnostics build for the trigger search (2026-12-09 09:58; user approved the edit and the launches; not committed, not reviewed by Codex: counters only)
- `out/kessen2/Release/kessen2.exe` 09:58 (relinked; EeScheduler.obj rebuilt, no header touched, so game code did not rebuild). Changes: fork `EeScheduler.cpp` two plain counters in `checkpointDue` (cycles == 8: call dispatches,
  else other checkpoints) + `ps2xEeCheckpointCounts`; `app/frame_stats.cpp` prints `[perf:hitch] frame=N wall_ms game_ms guest_mcyc dispatches other_checkpoints ns_per_dispatch probes: 0xADDR=calls-in-this-frame ...` for every game
  frame >= 60 ms (needs `PS2X_PERF_LOG=1`); `app/probes.cpp` prints the frame number on each logged probe call, `probeSnapshot` for the per-frame deltas.
- Run: `work\play-pass.cmd probe` (Smooth 60 on, e2t timing, probes on 0x620280, 0x5b7a90, 0x5b8df0, 0x66bdc0, 0x66bd50 (query entry), 0x66c280 (insert entry)) -> `work/pass-probe.log`. First run: counters only, no sampler (least perturbation).
- Read after the run: `[perf:hitch]` lines (calls vs other checkpoints, ns per dispatch, which tree functions ran in that frame); compare to a clean frame's ns/dispatch from the same log (`[perf:slow]` lines give game_ms and mcyc).

#### Counter run result (user, 2026-12-09 10:40; build 09:58; `work/pass-probe.log`; hitch frames >= 60 ms listed by `[perf:hitch]`; first run, counters only, no sampler)
| frame | game_ms | guest Mcyc | dispatches | other chkpts | ns/dispatch | FUN_005b8df0 calls | queries (0x66bd50) | inserts (0x66c280) | caller of 5b8df0 (ra) |
|---|---|---|---|---|---|---|---|---|---|
| 4685 (mid-attack, the hitch) | 329 | 37.1 | 4.36 M | 0.57 M | **75.6** | **702** | 14,693 | 57,337 | 0x624a74 (inside FUN_00624a60) |
| 1418 (battle start) | 308 | 33.3 | 3.96 M | 0.39 M | 77.7 | 153 | 11,622 | 34,754 | 0x624ac0 (inside FUN_00624aa0) |
| 1653 | 105 | 12.0 | 1.44 M | 0.11 M | 73.0 | 108 | 4,430 | 13,932 | 0x624ac0 |
| 1417 / 1149 / 10 (loading) | 1025 / 1350 / 6445 | 144 / 356 / 1740 | 17 M / 43 M / 213 M | | **30-61** | 0 | 0 | 0 | none (not tree frames) |
- **Measured: every non-loading hitch frame (>= 60 ms) is a tree-builder burst**: FUN_005b8df0 (rebuild one side's tree, then per-unit work) ran 108-702 times inside one game frame, with 4k-15k queries and 14k-57k inserts.
  Time per call of 5b8df0 is roughly constant (0.47 / 2.0 / 1.0 ms per call: 329/702, 308/153, 105/108), so frame cost scales with how many times the step runs in the frame, not with one slow call.
- **The settle step FUN_00620280 never ran in a hitch frame** (0 hits in all hitch frames; 1 call in the whole run): hypothesis 3 (the 30+30 iteration loop) is rejected as the hitch. The hitch is
  FUN_00624a60 / FUN_00624aa0 (the per-side "update" wrappers: 00624a60 calls 5b8df0 for both sides and bumps a counter; 00624aa0 for one side) being run hundreds of times in one frame. 624a60's callers: FUN_00165000
  (a phase state machine, 7 call sites); 624aa0's callers: FUN_00165d90, 00166000, 00166210, 00166350, 006452a0, 005ee620 (called 4 times in a row). Why 351 side-updates run in one frame is **not yet known**
  (a catch-up/fast-forward loop in the caller is the obvious reading; not read yet).
- **Per-dispatch cost is 2.5x higher in these frames** (75 ns vs 30 ns in the loading frames, no sampler on): the tree/unit code costs more per call than dispatch overhead alone explains (memory accesses through the
  runtime's Load/Store paths, float and VU0 macro instructions, the guest allocator scan). So option 1 (dispatch accounting) can save part of it, but the tree's own per-node cost (option 3) is larger than assumed
  (inferred from ns/dispatch; the sampler share 24-29% was with the 2 ms sampler on).
- Counter overhead: the two plain counters in `checkpointDue`; loading frames show 30 ns/dispatch, battle frames outside hitches were not printed (below 60 ms): compare against the sampler-free `[perf:slow]` ns_per_cyc (4.9-5.6 earlier) before drawing a baseline.
- **Next (offline, no launch):** read the callers: who runs FUN_00624a60 / 00624aa0 so often in one frame (FUN_005ee620 calls 624aa0 four times in a row; FUN_00165000 once per state step) and why 700 side-updates run in one frame: if it is a catch-up of
  skipped simulation steps, spreading or capping it is a game-logic question; if it is a loop over units (one side-update per unit), a native tree or a cached tree (rebuild only when positions changed) is the fix to examine.

#### Who calls FUN_005b8df0 (2026-12-09; Ghidra DumpRefs, local; no launch)
- FUN_005b8df0 has three callers: FUN_00624a60 (both sides), FUN_00624aa0 (one side), and **FUN_006241c0, the per-frame battle update** (calls it once per active side, 2 per frame, then does per-unit work with the tree). Steady battle
  frames therefore show 2 calls; the probe's ra 0x62421c (frames 2566, 3242) is exactly that. Hitch frames show 108-702: the battle update or the side-update wrappers run **many times inside one frame**.
- FUN_006241c0's callers: FUN_006436c0 (a frame routine with a guard flag at gp-0x68b0, which is why it cannot nest), FUN_0019e400, FUN_001b7bf0, FUN_005ba820 (3 call sites), FUN_00165000 (the phase machine).
  FUN_00624aa0's callers include FUN_00165d90/00166000/00166210/00166350, FUN_006452a0, FUN_005ee620 (4 in a row, a UI/map draw routine).
- Reading (inferred, not tested): 351 side updates in one frame is a loop or recursion in one of those callers (a catch-up or fast-forward of game steps, or an effect applying many steps) rather than the per-frame update running 351 times.
  If it is a catch-up driven by elapsed host time, the hitch feeds itself (a slow frame asks for more steps next frame).
- Cheapest next measurement (one more run, same `probe` mode, counters only): swap the probe list to the callers: 0x6241c0, 0x5ba820, 0x165000, 0x6436c0, 0x19e400, 0x1b7bf0, 0x624a60, 0x624aa0 (8 probes, <=16 allowed). Per-hitch-frame counts then name which caller loops and how many times; its hitch frame count is expected to match 702 = 2 x 351 in one of them.
  Needs the user's OK for the launch (same Meteor test; the hitch reproduced in 1 of 2 counter runs so far, so plan for 2 runs).

#### Caller counter run (user, 2026-12-09 10:48; same build 09:58; `work/pass-probe.log`; previous kept as `pass-probe-1040.log`)
- No mid-attack hitch this time (no 4685-class frame): hitch lines are loading frames plus two tree frames: **1257** (305 ms, 33.4 Mcyc, 76.6 ns/dispatch) with FUN_00624aa0 x **151**, 5b8df0 x 153, queries 11,689, FUN_006241c0 x1, FUN_006436c0 x1;
  **1534** (112 ms, 12.1 Mcyc) with 624aa0 x **108**, 5b8df0 x 108, queries 4,457, FUN_005ba820 x1. Same shape as 1418/1653 of the earlier run (153 / 108 builds): the battle-start frames repeat to the call (deterministic, not luck).
- So: in these frames **FUN_00624aa0 (one-side update) runs 108-151 times in one frame, while FUN_00165000 (phase machine), 6241c0 and the other probed callers run 0-1 times**. A caller of 624aa0 loops: not the phase machine,
  not the per-frame update. Candidates from the earlier ref list: FUN_00165d90, 00166000, 00166210, 00166350 (3 call sites, 2140 bytes), 006452a0, 005ee620 (4 in a row). The 4685 hitch of the first run came through 624a60 (ra 0x624a74), also not yet
  traced to its loop. The mid-attack hitch did not recur in 2 counter runs of 2: it needs a trigger we have not controlled (in the first run it happened once, mid-attack, after the settle step).
- Sub-ms ratio per 5b8df0 call: 305/153 = 2.0 ms and 112/108 = 1.0 ms (the first run's 1418 / 1653 matched): per-call cost varies with unit count, so a per-call cache of the tree (rebuild only when positions changed) could matter more than loop count.
- Next, one more run (same shortcut, counters only): probe the callers of 624aa0/624a60: 0x165d90, 0x166000, 0x166210, 0x166350, 0x6452a0, 0x5ee620, 0x624a60, 0x624aa0, 0x165000, 0x5b8df0 (10 probes). The battle-start frames
  reproduce every run, so one short run (to the first battle-start, about 1 minute) names the looping caller without needing the mid-attack hitch; the mid-attack path (via 624a60) needs a Meteor run. A savestate just before a hitch would make
  this reproducible: `docs/savestates-plan.md` (another session, uncommitted) is the relevant work.

## Team meeting 23 (2026-12-09): before the next counter run (Codex + Fable; briefs `work/meeting2-brief.md`, `work/meeting2-codex.md`)
SOP: Fable trigger (d) (a hypothesis rejected, two mechanisms suspected); Codex reviewed the counter diff (`work/diag-diff.patch`). Nothing launched; no further run proposed yet.
- **The next run was redundant** (Fable): the probe log already prints `ra` on logged calls; all logged FUN_00624aa0 calls in battle-start frames 1257/1534 have ra 0x166884, inside **FUN_00166350** (checked: the 16 logged calls in `pass-probe.log`).
  Offline reading (done, `work/ghidra/tree/refs4.txt`): FUN_00166350 is the mode-0 handler of a small mode dispatcher FUN_00164f20 (mode word at 0x675d30: 0 -> 166350, 1 -> 166210, 2 -> 165d90, 3 -> 166000, 4 -> phase machine 165000; guard word 0x6763d8).
  Its movement states advance the side update **up to 4 times per call** (`do { ... FUN_00624aa0(side); } while (i < 4)`, three such sites), so 151 one-side updates = about 38 calls x 4: the dispatcher itself runs many times per frame.
  The dispatcher's callers are FUN_00164e30, FUN_00164ec0 and FUN_005ba980 (three call sites at 0x5bab1c/0x5babf4/0x5bacec); one of them loops. **Next: read those three offline (no launch).**
- **Two mechanisms, do not transfer conclusions** (both): battle start enters via 624aa0 from 0x166884 (deterministic, identical counts both runs); the mid-attack hitch entered via 624a60 (ra 0x624a74, 1 occurrence, intermittent).
  Per-build costs differ 2-4x (2.0/1.0/0.47 ms), queries per build 76/41/21, inserts per build 227/129/82. Separator: the caller chain above 624a60 in a 4685-class frame; needs a savestate or a Meteor run with `ra` logged for 624a60.
- **Host-time catch-up reading is contradicted for battle start** (identical counts across runs with different timings; bursts separate, not escalating); still open for mid-attack.
- **Measurement corrections accepted:** (1) the 8/32 model does not close: frame 1257 3.98 M x 8 + 0.395 M x 32 = 44.5 Mcyc vs 33.4 reported (loading frame 10: bigger gap): the "other" bucket lumps several charge sizes or `guest_mcyc` differs;
  resolve before using the call/branch split. (2) `ns_per_dispatch` is frame CPU time over dispatches, not dispatch cost; loading frames are not a baseline (frame 1417, no tree work, 60.6); the 60 ms print threshold excludes ordinary battle frames, so an
  ordinary-frame control is missing (lower the threshold to print every Nth frame or add a per-5s average). (3) no counters-off arm for the two hot-path counters (small next to 30 ns, unmeasured). (4) probe cost bounded by a natural control (1418 with the insert probe 308 ms vs 1257 without 305 ms).
  (5) the sampler remains a corroboration tool, a savestate is the right way to get the mid-attack case on demand. Codex: verify only dispatches use kGuestDispatchCycles (a grep of checkpointDue callers is pending).
- Plan: read FUN_005ba980 / 164e30 / 164ec0 offline; then decide cap/cache/native with the loop bound known; mid-attack waits for a savestate or a Meteor run with the ra of 624a60 logged. No more probe runs until then. `work/play-pass.cmd probe` still holds the last probe list (not needed).

#### Dispatcher callers read (2026-12-09; Ghidra, local `work/ghidra/tree/c1.c c2.c r164ec0.txt r164e30.txt`; no launch)
- FUN_00164f20 (mode dispatcher, one step per call; returns non-zero when the mode is finished). Its callers: **FUN_00164ec0(n)** = run n steps (loop, stops early when a step reports done); **FUN_00164e30** = `do step while (not done)` then
  the frame routine FUN_006436c0 (a run-to-completion loop, called from FUN_005b9f30, a battle-load/setup routine that initialises about 30 subsystems); FUN_005ba980 (states 9, 10, 0xD of a battle-intro state machine: ONE step per call, not a loop).
- **FUN_00164ec0 is called with n = 0x1e (30) in the battle-intro state machine** (FUN_005ea370 and two sites in FUN_005e3d80, one in FUN_005ba980): "run 30 mode steps in this one frame". Each step of mode 0 (FUN_00166350) runs the one-side update up to 4 times,
  so a 30-step run is 30 x (1-4) side updates = the 108 and 151 one-side updates seen in battle-start frames 1534 and 1257, and the 153-build, 305 ms frame. **The battle-start burst is the game's own deliberate fast-forward of 30 placement steps**
  (same family as the 30-iteration settle step), a one-off per battle start, not a steady cost.
- Open for the mid-attack hitch: FUN_00165000 (mode 4) is also stepped by FUN_00164ec0 and FUN_00164e30; 702 builds in one frame is not 30 x 2 (=60), so it needs a longer run-to-completion (FUN_00164e30's loop) or several 30-step runs. Not yet traced
  (the ra of the 624a60 calls in a 4685-class frame is the discriminator; one logged call there had ra 0x624a74). Who calls the mode-4 loop mid-attack is unknown.
- What this changes: battle-start frames (300 ms) are a design feature of the game's setup (cost is by 30 steps x per-step update); they can be hidden behind the existing fade/loading or shortened, but they are not the "dip during a special attack".
  The Meteor hitch needs its own caller chain; until it is read there is no change justified for the dispatch path beyond the general speed-up.

## Team meeting 24 (2026-12-09): plan after the caller reading (Codex + Fable; briefs `work/meeting3-brief.md`, `work/meeting3-codex.md`)
SOP: Fable trigger (d) again (a reading questioned); Codex as planner. Nothing launched.
- **Correction (Fable, accepted):** frame 1257 (151 one-side updates + 2) does not fit "30 steps x at most 4 = 120". Its 0x6436C0 = 1 and 0x6241C0 = 1 are the signature of the run-to-completion helper FUN_00164e30
  (loop, then the frame routine): 151 + 2 = 153 builds. Frame 1534 (108, FUN_005ba820 = 1) fits the 30-step helper. So the battle-start bursts are two different calls of the same game-side fast-forward, both setup-time.
  "Identical counts across runs" holds for builds only (queries differ 11,622 vs 11,689): same code path, not identical state.
- **The mid-attack path rests on one logged call** (call #4096 of 702 in frame 4685, ra 0x624a74, a1 0x3d, a3 0x3fd); nothing yet ties frame 4685 to the dip the user described at the end of the attack (earlier logs: frames 5043, 4203/4219).
  Prediction to test offline: 702 = 350 mode-4 steps x 2 (FUN_00624a60) + 2 (one FUN_006241c0), i.e. FUN_00164e30 run to completion over mode 4. FUN_00164e30's only caller is FUN_005b9f30 (the battle-load routine), called from FUN_005b9bc0
  (read just now: a load/setup function). If 4685 is a battle (re)load inside the Meteor session, it is the same one-off as battle start, not the attack's end.
- **Plan (agreed order, both):** (a) offline, time-boxed half a day: read every caller of FUN_00164e30 and FUN_00164ec0 reachable in battle (not only the setup routine), plus callers of FUN_005b9bc0 and FUN_005b9f30 and what the frame-4685 scene was;
  **pass** = a loop whose bound explains 702 +-2 and an owner reachable from the Meteor attack/end; **fail** = no such bound, then stop theorising and go to (b). (b) a savestate/replay that reproduces the hitch on demand (`docs/savestates-plan.md`),
  then a probe with a **per-frame ra histogram for every FUN_00624a60 / 00624aa0 call in that frame** (not powers of two). (c) ordinary-frame control (print every 100th ordinary frame) and the 8/32 cycle fix only together with (b). (d) dispatch-cost work: not now (own ceiling 170-190 ms).
- **Limits fixed now:** savestate/replay passes if >= 4 of 5 loads from the same state show a frame >= 200 ms with >= 600 builds at the same frame +-2 with the ra histogram; fewer = the trigger is not in the state (reported failed, not relaxed).
  Any eventual fix: baseline hitch reproduced on the same input, then 3 paired runs with every non-loading special-attack game frame <= 33 ms and equal attack outcome and simulation state at phase boundaries; runs without a reproduced baseline are inconclusive.
- **Battle-start burst:** no work until its visibility is known: ask the user whether a freeze shows at battle start, or check existing screenshots at frames 1257/1534 for a fade or black (Fable/Codex); if hidden by a fade it is not part of "solid 60 in attacks".
- **Abandon "make the frame cheaper" if:** the loop is a run-to-completion whose results the game uses in the same frame (a cap or spread changes game logic; ~0.47 ms per build needs ~10x, beyond dispatch cuts plus a native tree); or the hitch is rare (once or less per attack) and sits on a cut/fade: then hold
  the last picture; or it cannot be reproduced in 5 of 5 loads and the user rates it minor: accept. Test "hold the last picture" for acceptability before building it.
- **Question to state:** the 33 ms bar is missed without the hitch (13 and 22 frames over 33 ms after frame 1700 in the two counter runs, max 44 ms in the run with none): those are the late-frame class of the earlier work (`[perf:late]`), not this hitch; the goal "no frame over 33 ms" needs a scope decision: hitches >= 60 ms (this work) vs all frames > 33 ms (a different, larger problem). Asked of the user.

#### User's answers (2026-12-09) and what they change
- "I see a slight freeze in the middle of Meteor and when there is a switch between battle scenes. I basically want an uninterrupted 60fps while playing." **Scope is now every game frame that freezes (hitches >= ~60 ms, scene switches included),
  not only the end-of-attack frame.** The battle-start/scene-switch bursts (frames 1257/1418, 108-153 builds, ~305 ms) are therefore in scope, and they reproduce on every run (no savestate needed).
- Offline: FUN_005b9bc0 (calls the battle-load routine FUN_005b9f30, which runs FUN_00164e30's run-to-completion loop) has no direct caller: it is entered through a pointer (a scene/state table), consistent with "switch between battle scenes".
  FUN_005ea370 (the n = 30 step helper) is called from FUN_005e40b0, FUN_005e54c0, FUN_005e7e50; FUN_005e3d80 from FUN_005e2c30: battle-intro states. So "freeze in the middle of Meteor" is plausibly a scene switch inside the attack (a camera/cut scene
  entering a battle-load state) and the same mechanism as battle start; **to confirm: frame 4685's scene** (not yet shown).
- Consequence for the goal: these frames are sequential deterministic game code (setup fast-forward: 30-350 steps, each rebuilding trees and per-unit work); no presentation trick makes them move (a held picture is the freeze the user sees).
  The only routes to "no freeze" are (1) make the work itself far cheaper: native/cached tree and unit loops, plus dispatch cuts: the burst costs 0.5-2 ms per build x 108-702 builds; a 10x cut turns 305 ms into ~30 ms (inferred, not measured);
  (2) run the fast-forward behind something the game already shows (fade) so a long frame isn't a freeze: not possible without changing what is drawn; (3) skip/shorten the fast-forward (game logic: setup placement result must be identical).
- **Cheapest decisive measurement now (one launch, ~1.5 min, no code change):** the existing sampler (`work\play-pass.cmd hitch`, set PS2X_EE_SAMPLE_FROM to start just before the first battle start, about vsync 2400) on a battle start: the burst reproduces every run,
  so the profile gives the share of tree/dispatch/other for the 300 ms frame (inclusive stacks), which bounds options 1 and 3 with evidence. Needs the user's OK; no edit (the hitch shortcut already exists; FROM needs one number changed in the script).

#### Sampler run on battle start + Meteor (user asked "run your tests, follow SOP", 2026-12-09; mode `bstart` in `work/play-pass.cmd`)
- Plan before the run: 1 launch, sampler on (2 ms, from vsync 2000, 300 s, `PS2X_PERF_LOG=1`, Smooth 60 on, no probes: least perturbation), build 09:58 (counters only). The user plays: load the save, go into the first battle (battle-start burst, expected frame ~1257-1418),
  keep playing until the Meteor Shower attack has ended, close the game normally. Outputs: `work/pass-bstart.log`, `work/bstart-report.txt(.raw)`. Reads after: `[perf:hitch]` lines (>= 60 ms), the sampler's inclusive stacks for those frames
  (tree functions, runtime overhead, rest). Pass for this measurement: at least one battle-start burst frame (>= 200 ms with tree work) and its >= 50 samples are captured; otherwise reported as not captured.

#### Sampler run result: battle start + Meteor (user, 2026-12-09 11:09-11:15; build 09:58; `work/pass-bstart.log`, `work/bstart-report.txt(.raw)`, script `work/hitch_frames.py` per-frame stacks)
- **11 hitch frames (>= 60 ms) in one 300 s session** besides loading: 1416 (330 ms, battle start), 1671 (121), **7252 (235), 7268 (133), 7442 (152), 7592 (86), 7793 (81), 9369 (120), 9624 (253), 9640 (120), 9984 (79)** = 6 or more freezes in the Meteor stretch and the scene switch:
  this is what the user sees (mid-Meteor and scene-switch freezes). All have 7-33 M modelled cycles and 62-95 ns per dispatch. Frames 7252/7268 and 9624/9640 come in pairs 16 frames apart (a scene event each).
- Aggregate of the 528 sampler samples inside these 11 frames (measured): leaf in the runtime-overhead set (EE timers, scheduler, call lookup, Load/Store helpers) **32%**; tree insert/query/free/alloc functions on the stack **21%**; the common parent chain FUN_0065a740 / 0065ac30 / 0065b710
  **23%**; FUN_005b8df0 10%, FUN_005b7e50 8%, FUN_005e0cc0 14%; the remaining ~45% is plain guest code spread over many functions. (An earlier script line "overhead 92%" included the always-present run loop and is wrong.)
- **Ceiling of making the frames cheaper, now with evidence:** removing all runtime overhead (32%) and the whole tree (21%, partly inside the overhead) at best halves a hitch (e.g. 250 -> ~120 ms): still 3-4 frames frozen. Reaching 33 ms needs 7-10x. **Option 1/2/3 (dispatch, native tree) cannot deliver "uninterrupted 60"**;
  they remain worth doing as a general speed-up only.
- **The 33 ms hitches are the game's own work** (on the console the same 33 M modelled cycles at 294.9 MHz would be ~113 ms; the cycle model is approximate), so the console likely hitched there too.

### Architecture proposal: decouple simulation from presentation with a run-ahead frame queue (SOP "Architectural challenge", level 3; evidence only, nothing built)
- Idea: let the game thread run ahead of the display by up to K game frames (it is idle 56% of the time on median, 8.8% in the heaviest windows; `[perf:late] idle=`), keep the finished pictures (and the Smooth 60 in-betweens, and the audio the guest produced for those frames) in a queue, and present them at an even 60 Hz with a
  fixed added latency L. A 250 ms game-thread hitch then consumes buffered frames instead of freezing the picture. Guest time is already virtual (VBlanks come from modelled cycles), so the game does not notice that it ran earlier than the wall clock.
- Offline estimate from this log (a model, not a measurement): replay the game-frame times of this session (22 slow/hitch frames > 33 ms known exactly, the rest assumed at 10-28 ms of compute) through a producer that runs flat out and a presenter at 33.33 ms per game frame, queue depth L/33 frames:
  **the smallest added latency that never underruns is ~300 ms** (297 ms, 9 frames) for every assumed ordinary cost from 10 to 28 ms (the largest hitch is 253 ms). So in this session ~300 ms of added latency would have hidden all 22 freezes (inferred; the heaviest windows have little idle time to refill).
- Costs and risks (to be argued, none tested): +~300 ms input latency (adaptive variant: grow the lead only in scenes that hitch, i.e. scene switches and the Meteor-class attacks, and shrink it in normal play); audio must be delayed by the same amount (the host audio queue already exists); memory for ~10 frames of pictures plus pairs (modest);
  the scheduler's host-time pacing and catch-up (`catchUpToHostTime`, deadlines on the host clock) must be changed to pace against a virtual presentation clock; every host-clock-dependent feature (movie playback with sound, the pad read time, the F2 counters, replay/record) needs a check;
  the in-between presenter (`fig_present`, one-frame-delayed replay) already holds pairs and is the natural place for the queue; the PCSX2 GS path renders on its own thread (frames would need to be captured at flip into a ring). Large change, review mandatory (timing, renderer, concurrency).
- Alternatives ranked by "uninterrupted 60": (1) the run-ahead queue (only option shown to reach it, at a latency cost); (2) shorten the hitches (halves them at best; helps the queue need less latency: with every hitch halved, the estimate drops to about 150 ms (inferred from the same model with half-length hitches; not run));
  (3) hide behind fades: not possible without changing what is drawn; (4) accept.
- Cheapest next steps (no game launch): (a) rerun the model with exact per-frame game times (needs a per-frame time log for every game frame: a diagnostics counter in `frame_stats.cpp`, one more play session) and with the heaviest windows' real compute (to test the refill assumption); (b) read how the scheduler paces VBlanks (is a run-ahead cap a few lines in `processDueDeadlines` or a rewrite?);
  (c) a prototype switch `--run-ahead-ms N` that only lets the game thread run ahead (no queue yet) and counts how far it gets, to measure the refill rate without changing what is presented. Needs team meeting (major architecture / direction-setting, Fable trigger a, b) and the user's decision on the latency trade-off.

## Fable: feasibility of the run-ahead frame queue (2026-12-09; brief `work/runahead-brief.md`; read-only, nothing built or run)
Consulted alone (Fable triggers a, b: direction-setting architecture). **Verdict: feasible with conditions; large.**
- (a) **Scheduler pacing: small.** Events fire when the cycle deadline and the host deadline are both reached; idle is `wait_until(pacingDeadline)` (EeScheduler.cpp:2043-2046, 2056-2060); comparing against `hostDeadline - lead` there is the run-ahead cap.
  `catchUpToHostTime` (568-595) must stay on the unshifted deadline.
- (b) **Pictures: medium.** Readback is pull-based into one slot (`g_frame`, gs_pcsx2.cpp:372-414): a producer running ahead overwrites unpulled frames. It needs push capture at each present (`figPresent` / `kzgsVsyncTry`, gs_pcsx2.cpp:219-229) into a ring stamped by guest time, plus a host presenter clock.
- (c) **Audio:** the SPU2 advances with EE cycles (EeScheduler.cpp:550-551, 598-606), so audio arrives L early; the ring discards above `m_maxLatency` and speeds up 5% when long (ps2_audio_stream.cpp:59-77): target and max must rise by L, or it skips. (d) input: pad read site not read; sampled at guest time it adds +L. (e) movies, F2 counters, record/replay: not checked.
- **Premise correction (measured, pass-bstart.log:1381-1427):** VBlanks fire on time inside the hitch frames (`reanchored=0`, `max_late_ms <= 2.4`), i.e. one game frame spans several guest VBlanks: guest time is virtual, but a frame still *takes* its modelled cycles.
  The queue converts host stalls into smooth presentation but cannot remove the modelled-cycle length of a frame: audio for those VBlanks arrives with little picture time (A/V drift of up to ~60-80 ms per hitch, recoverable through the ring's 5% speed-up), or pictures stamped by guest time keep a residual gap.
- **Step 0 result (no launch, from `pass-bstart.log`; VBlank = 4.915 Mcyc; residual gap if pictures are stamped by guest time = (guest VBlanks - 2) x 16.7 ms):**
  | frame | wall ms | Mcyc | guest VBlanks | residual gap ms |
  |---|---|---|---|---|
  | 7252 | 239 | 27.2 | 5.5 | 59 |
  | 7268 | 134 | 13.4 | 2.7 | 12 |
  | 7442 | 154 | 15.4 | 3.1 | 19 |
  | 7592 / 7793 / 9984 | 88 / 83 / 79 | 7.6-7.8 | 1.5-1.6 | 0 |
  | 9369 | 122 | 15.8 | 3.2 | 20 |
  | 9624 | 271 | 29.0 | 5.9 | 65 |
  | 9640 | 121 | 13.5 | 2.7 | 12 |
  **Fable's pass limit (fail if most hitches leave > 50 ms): 2 of 9 exceed it, so the queue is not ruled out.** With a ~300 ms lead, the 9 hitches in this session would show as at most a ~60 ms stutter (two of them) and none longer than 20 ms otherwise, instead of freezes of 80-270 ms (inferred; the model uses assumed ordinary frame times).
  The loading frames (10, 1127, 1415: 8.1 s, 1.19 s, 1.14 s; 1416: 338 ms) always underrun: define what the display does there (hold, fade).
- **Weak points to test:** refill rate in the heaviest windows (the 8.8% idle windows: do hitches coincide with them? near the Meteor cluster idle was 61-63%); ordinary frame times are assumed, not measured; menu and cursor feel at +300 ms (an adaptive lead only in heavy scenes changes game speed visibly when it grows or shrinks);
  audio ring behaviour under a varying lead; shortening the hitches (halving them ~150 ms estimated lead) is a prerequisite that helps in every case, not an alternative.
- **Cheapest decisive experiments:** (1) per-frame time log of every game frame (diagnostics) to replace the assumed ordinary times, plus idle% per frame, then rerun the model; (2) the latency-only prototype: shift the pacing wait by L (EeScheduler.cpp:2043/2060), raise the audio ring limits, log the lead depth per frame (informative for refill and side effects, not for the picture).
  **Pass for the prototype:** lead never reaches 0 outside loads, refills within 2 s, `reanchored=0`, `audio_dropped_frames=0`, replay stays on course. Needs the user's OK (an edit in the fork's scheduler, review mandatory: timing and concurrency).
- **Top 3 risks (Fable):** (1) hitch frames are also long in guest time (the queue hides host stalls, not modelled-cycle length); (2) A/V sync and ring behaviour under a varying lead; (3) latency feel, and lead changes being visible as speed-ups/slow-downs.

## Run-ahead diagnostics play test (2026-12-09; user played both runs; no code changes; logs `work/pass-frames.log`, `work/pass-runahead.log`, `work/frames-base.txt`, `work/frames-ra.txt`)
Two runs, same intended route (battle, Meteor Shower a few times, battle-scene switches), played by hand, so the routes differ in detail: baseline 8,962 game frames / 19.2k VBlanks; run-ahead (`PS2X_RUN_AHEAD_MS=300`) 13,364 frames / 27.5k VBlanks. The diagnostics build does NOT delay presentation.
- **Lead (91 windows of 300 VBlanks):** 86 windows have min lead 232-297 ms (avg ~298), 0 underruns, `reanchored=0` everywhere. Every window with lead < 0 (windows 1, 2, 11, 12, 14) sits on a load: the boot load (frame 10, 7.7 s), the load at frame 1401 (3.8 s, VBlank ~3182) and the load at frame 1677 (2.3 s + 308 ms frame, VBlank ~3920). After a load the lead was below 0 for 138-156 of 300 VBlanks (~2.3-2.6 s) before it refilled, so the "refills within 2 s" limit is missed after loads (about 2.5 s; one window each, no window after that showed it still low).
  The 13 hitches of 100-190 ms outside loads (Meteor-class, battle start, VBlanks 4.9k-23k) all left min lead >= 232 ms: refill within one window.
- **Audio:** `audio_underruns` = +0 in all 91 run-ahead and all 64 baseline windows. `audio_dropped_frames` is NOT 0 in either run: baseline 5 windows (at VBlank 301, 2707, 3910, 4812, 10521; 1.7k-6.8k frames), run-ahead 10 windows (301, 620, 1224, 1824, 3632, 3932, 4232: boot and load windows, up to 18.8k; plus 15362: 2905, 17167: 2910, 23778: 784 in play). Limit "dropped = 0" fails in both; run-ahead is not better than baseline here (the ring discards above its limit).
- **On course:** not checked by a replay (hand play, different lengths); only the lead and audio counters above were read.
- **User noticed:** no difference between the runs (no audio skips, speed change or lag; expected, since pictures are not delayed in this build).
- **Pass limits:** lead never 0 outside loads: PASS. Refills within 2 s: PASS outside loads, FAIL after loads (~2.5 s). reanchored=0: PASS. audio_dropped_frames=0: FAIL (both runs). audio_underruns not worse: PASS (0 and 0). On course: not verified.
- **Offline queue model on measured frame times** (`frames-*.txt`; row = game frame; guest length = max(2, Mcyc/4.915) VBlanks x 16.7 ms: sums match the logged VBlanks, 19,071 vs ~19.2k and 27,366 vs 27.5k; pictures stamped by guest time; producer at most D ahead; frames > 1000 ms treated as loads and re-anchored; ordinary frame wall time measured, median 13.6 ms baseline / 9.9 ms run-ahead run, p95 23.2 / 21.4, p99 26.7 / 24.9):
  | | baseline | run-ahead run |
  |---|---|---|
  | smallest added latency that never underruns (loads > 1 s excluded) | **205 ms** | **200 ms** |
  | same, also treating the 300 ms frame after each load as a load | 80 ms | 110 ms |
  | underruns at D = 0 / 100 / 200 / 300 ms | 46 / 6 / 1 / 0 | 81 / 7 / 0 / 0 |
  The 200 ms figure is set by the 308-316 ms frame right after a load (6.8 VBlanks, 80 ms residual gap); outside it, hitches need ~80-110 ms. Residual gaps (guest-stamped pictures, (VBlanks-2) x 16.7 ms) over 20 ms: baseline frame 1625 (80), 5389 (29); run-ahead frames 1678 (80), 6922 (21), 8197 (25), 9875 (33), 10085 (44), 11220 (49); none over 50 ms except the post-load frame (80). Earlier estimate of ~300 ms (assumed ordinary times) is replaced by ~200 ms (measured).
  Caveat: model, not a presented-picture test; the real queue (picture ring, audio ring limits) is not built. Next decisive step is the audio ring (dropped frames in both runs) and what the display does at loads.

## Audio ring: dropped frames (2026-12-09, side session; proposal before editing)
- **Reading (`ps2_audio_stream.cpp:59-77`, `Impl` ctor):** ring 250 ms, max 200 ms, target 100 ms; run-ahead adds N ms to all three. `pop()` hard-discards everything above max (`audio_dropped_frames`), the 5% speed-up only moves 5% of the surplus.
- **Where the drops are (`[perf]` windows with dropped > 0):** baseline VBlank 301 (3027), 2707 (6766), 3910 (4825), 4812 (3473), 10521 (1680); run-ahead 301, 620, 1224 (43), 1824 (9253), 3632, 3932, 4232 (18773) - all boot/load windows - plus mid-play 15362 (2905), 17167 (2910), 23778 (784). Each mid-play drop is ~60 ms (2.9k frames) at once: a burst where the guest produces audio faster than the device drains it (refill after a hitch; the load windows drop up to 400 ms). underruns = 0 everywhere.
- **Proposal (smallest):** new off-by-default switch `PS2X_AUDIO_EXTRA_MS=N` adds N ms to ring capacity and max latency only (target unchanged, so the 5% speed-up still pulls the queue back to target). Test N=200: baseline max 400 ms, run-ahead max 700 ms (300 lead + 200 + 200). Risk: more A/V lag (up to N ms) after a burst until the speed-up drains it (5%: ~20 ms/s, so 200 ms excess ~10 s); no effect when unset. Loads may still drop (excluded by the pass limit). If mid-play drops persist, next step is drop-less (max = capacity).

### Result of `PS2X_AUDIO_EXTRA_MS=200` (2 hand-played runs, 2026-12-09; logs `work/pass-framesx.log`, `work/pass-runaheadx.log`; routes differ in detail)
| run | windows | windows with dropped > 0 (VBlank: frames) | underruns |
|---|---|---|---|
| baseline, before | 64 | 301: 3027, 2707: 6766, 3910: 4825, 4812: 3473, 10521: 1680 | 0 |
| baseline + extra 200 (`framesx`) | 59 | 2412: 6455 (host_fps 31.6, load), 4518: 3052 (host_fps 56, **mid-play**) | 0 |
| run-ahead 300, before | 91 | 301, 620, 1224 (43), 1824, 3632, 3932, 4232 (boot/loads); mid-play 15362: 2905, 17167: 2910, 23778: 784 | 0 |
| run-ahead 300 + extra 200 (`runaheadx`) | 54 | 920: 2400, 2126: 5137, 3030: 1928 (host_fps 30-33, guest_vps 63.6: loads), 3632: 12165 (host_fps 56, guest_vps 63.5: load tail) | 0 |
- Run-ahead: no drops after VBlank 3632 over ~13k further VBlanks (before: 3 mid-play drops of 0.8-2.9k). **Pass** for "0 outside loads" there (3632 judged a load tail by guest_vps 63.5; not proven).
- Baseline: one mid-play drop (4518, ~64 ms burst) remains with max 400 ms. **Fail** for baseline. Next step if wanted: drop-less mode (max = capacity, rely on the 5% speed-up), or N=300+.
- Underruns not worse (0 / 0). Run lengths shorter than before (54/59 windows vs 91/64), so the comparison is indicative only. Review (Fable) still required; diff uncommitted (`ps2_audio_stream.cpp`, `work/play-pass.cmd`).

### Drop-less test (2026-12-09): `PS2X_AUDIO_NODROP=1`
- Never discards queued audio (max latency = capacity, capacity +1 s); the 5% speed-up drains the surplus. Baseline run `play-pass.cmd framesn` -> `work/pass-framesn.log`. Pass: `audio_dropped_frames=0` outside loads, underruns 0. Risk: after a load burst the A/V lag stays up to ~1 s for ~20 s (5% drain).
- **Result (`framesn`, 45 windows, 13.8k VBlanks, boot included):** `audio_dropped_frames` = 0 in all windows (loads too), `audio_underruns` = 0. **PASS** for baseline (0 outside loads, underruns not worse). Single hand-played run, shorter than the earlier ones; audio lag after loads not measured (listen test: user to say if sound felt late). Not yet run: drop-less + `PS2X_RUN_AHEAD_MS=300` (expected to pass; `runaheadx` already had 0 mid-play drops). Fable review of `ps2_audio_stream.cpp` (diag env switches `PS2X_AUDIO_EXTRA_MS`, `PS2X_AUDIO_NODROP`) still required; diff uncommitted.

### Codex review of the audio diff (2026-12-09)
- **High (accepted, fixed):** with `NODROP`, a full ring made `push()` reject frames uncounted, so `audio_dropped_frames=0` of the `framesn` run was not proof. Fix: `push()` now adds rejected frames to `m_latencyDroppedFrames`. The `framesn` PASS above is therefore **provisional; rerun needed** (exe 12:28:48).
- Low (accepted, fixed): `NODROP` parser now exact `"1"`.
- Noted, not changed: 5% speed-up has a 10% dead band around a target raised by run-ahead, so a fixed surplus may not be pulled back; a sustained producer rate above 1.05x would fill any finite ring. Constant `1u<<30` sentinel could be replaced by the capacity (cosmetic). Arithmetic and threading: no issues; unset switches unchanged.
- **Rerun of `framesn` after the fix (push rejections now counted; exe 12:28:48; 48 windows, 15.0k VBlanks, boot included): `audio_dropped_frames` = 0 in every window, `audio_underruns` = 0. PASS, now valid** (a full ring would have shown). Summary vs target "0 outside loads, underruns not worse": baseline + `PS2X_AUDIO_NODROP=1` PASS; run-ahead 300 + `PS2X_AUDIO_EXTRA_MS=200` PASS mid-play (loads still dropped; drop-less + run-ahead not run). Diff uncommitted; audio lag after loads not measured.

## Run-ahead frame queue: next step, the picture side (2026-12-09, side session; proposal before editing; nothing built or launched)
**Read:** `onVsync` (gs_pcsx2.cpp:~232-310) presents on the guest thread (`kzgsVsyncTry`, `g_presentedSeq++`); `onCopyFrame` (372-414) runs on the host window thread and does the (scaled) readback of whatever the GS holds *now* (`readback_ms_avg` 8.4 ms in `pass-runahead.log`, 22.5k readbacks of 27.5k VBlanks). So the picture shown is always the newest one: with run-ahead the picture would be early by L, and a push capture on the guest thread would put ~8 ms of readback on the critical path per presented frame (the thing run-ahead is meant to relieve).
**Design decision (to review before building):**
1. **Stamp, don't copy yet (step P0, small, safe):** at each present record `(presentedSeq, guest_time_ms, host_now)` into a ring (no pixels). Log per window: lead at present, picture age distribution. Confirms the stamps and the lead per picture without changing what is shown.
2. **Pixel ring (P1):** capture each presented picture into a ring slot stamped by guest time. Preferred: a **GPU-side copy** of the scaled picture into one of N=~24 (300 ms at 60 Hz plus slack) device textures at present, with the host presenter sampling the slot whose guest stamp <= (guest_now - L); only if kzgs cannot do that fall back to a readback on a separate capture thread (needs a second GS context: ruled out unless GPU copy fails). Open question for the code read: does `kzgsReadbackScaled` have a device-side output usable as a texture? (to answer first, read-only).
3. **Presenter clock:** present slot k when `host_now >= stamp_k + L` where the stamp is guest time anchored once at start and re-anchored at loads; show the newest slot due, drop none otherwise (one picture per 16.7 ms of guest time). Pictures stamped by guest time keep the modelled-cycle gap (offline model: only post-load frame > 50 ms residual; run-ahead run 6 frames of 21-49 ms).
4. **Loads (decision):** after a >~500 ms stall (frames > 1000 ms in the model) the queue is empty by design: **hold the last picture** (what the game itself shows as the last frame), re-anchor the stamps when the first new picture arrives, and let the lead refill (measured ~2.5 s with lead < 0 after loads). No fade (a fade needs a second GPU pass and hides nothing the hold does not). Menu feel: L ~200 ms (the model's smallest, 300 ms the safe value) added to input->picture; user judges at 200 and 300.
5. **Audio:** run-ahead already sends audio L early, so delaying pictures by L re-aligns A/V (the audio ring stays with the EXTRA/NODROP diagnostics); audio lag after loads is the thing to listen for.
6. **Input:** pad is sampled at guest time (adds +L). Decide after the first feel test whether to sample the pad at presenter time (record/replay stays on guest VBlank counts, so replay is unaffected either way).
**Steps and gates:** P0 stamp log (needs 1 hand-played run ~8 min; asks first) -> read-only answer on GPU-side copy -> P1 prototype behind `PS2X_PICTURE_QUEUE_MS=N` (off by default; requires `PS2X_RUN_AHEAD_MS`) -> Codex review (mandatory: timing, renderer, concurrency) -> hand-play run with `reanchored=0`, picture age 0 underruns outside loads, `audio_dropped_frames=0` outside loads, replay on course. Fable's weak points still open: refill in the heaviest windows, menu/cursor feel at +L, lead varying visibly. Not built; asking the user before the P0 run.

### P0 built (2026-12-09; exe 12:42; diagnostics only, uncommitted)
- Fork `EeScheduler.cpp`: `ps2xLastVblankDeadlineNs()` (nominal host deadline of the VBlank just fired, set only with `PS2X_RUN_AHEAD_MS>0`). `app/gs_pcsx2.cpp`: `presentLeadStat()` prints `[picq] pres+busyskip=.. presents=.. skipped_busy=.. lead_at_present_ms min/avg late(lead<0)` per 300 present attempts (needs `PS2X_PERF_LOG`), lead taken at submission. Run: `work\play-pass.cmd picq` (run-ahead 300 + audio extra 200) -> `work/pass-picq.log`.
- **Codex review (`work/p0-codex.md`):** (1) lead sampled before the scheduler->onVsync work, so it could miss a deadline crossed before submission: accepted, fixed (deadline stored, lead computed at submission). (2) getenv per present and fprintf on the pacing thread: getenv cached, fprintf every 300 attempts stays (diagnostic). (3) window counts present attempts only (unchanged-frame VBlanks and interpolation returns excluded): accepted, label now `pres+busyskip`. (4) atomic unnecessary on the same thread: kept (relaxed, harmless). `kzgsVsyncTry` true does not prove the GS drew it: noted, P0 measures submission lead only.

### P0 result (2026-12-09; one hand-played run, `work\play-pass.cmd picq`, run-ahead 300 + audio extra 200; log `work/pass-picq.log`; exe 12:42)
- 24 [picq] windows (7,173 present attempts, ~5 min of play; shorter than planned), 27 busy-skips. **Lead at present** (submission, ~18 ms below the 300 ms setting): median window min 282 ms; the smallest non-load window min is 244 ms (next 264, 265, 266). Windows with late presents (lead < 0): #1 (233 of 300, boot), #2-ish boot tail, #5 (18) and #6 (33) (the two windows after a load); the late ones all have min only -0.4 to -1.6 ms, i.e. the lead sits near 0 while a load/refill is under way, never deeply negative at present. `[runahead]` (VBlank level) agrees: underruns only in the boot/load windows, `reanchors=0`.
- Outside loads: **0 late presents in 20 of 24 windows**, no window below 244 ms. The 5 hitches of this run are absorbed by L=300 with >= 244 ms left (supports the offline model, ~200 ms smallest lead).
- Audio (extra 200): underruns 0 in all 48 windows; dropped frames > 0 in 4 windows (+265, +1640, +11210, +14016: boot/load windows by position and size; mid-play 0). 
- Not shown by this build: the picture is not delayed, so this is the supply side only. Open: picture ring (GPU-side copy question), hold-at-load behaviour, post-load refill of ~2.5 s (windows #5, #6 again).

### GPU-copy question answered (2026-12-09, read-only: `external/kzgs/src/kzgs.cpp`, `include/kzgs.h`)
- **Yes, a GPU-side ring is feasible and small.** `ReadbackScaled` (kzgs.cpp:~500-545) already does `g_gs_device->StretchRect(current -> s_scale_rt)` on the GS thread, then a download texture + `Map` (the 8.4 ms is the download/map wait, not the copy). `Cmd::Vsync` (770-812) runs `GSvsync` and then hooks (`ExternalCapPresent`, `BurstCaptureAfterVsync`) on the GS thread: a `RingCaptureAfterVsync` there can `StretchRect(current -> ring[s_vsync_seq % N])` (same call as today, GPU only, no download, no CPU wait) and record the sequence per slot.
- **API sketch (kzgs, GS-thread-owned textures):** `kzgsRingConfigure(slots, w, h)` (0 = off), `kzgsRingReadback(seq, rgba, w, h)` = the existing `DoReadback` path reading `ring[seq % N]` instead of `current` (still on the GS thread via the Readback command, still ~8 ms but on the host window thread, as today), `kzgsRingLatestSeq()`. Ring textures use the same generation/lost-device handling as `s_scale_rt` (`ReleaseScaled`). VRAM: slots at the readback box size (`readbackSize()`), e.g. 20 slots x 1280x720x4 = 74 MB; at 2560x1440 ~295 MB, so cap the slot count (L / 16.7 ms + 3) and size to the box.
- **Stamps:** the guest thread keeps `deadline(seq)` (from `ps2xLastVblankDeadlineNs()`, P0) in its own ring keyed by `g_vsyncs`/GS sequence; the presenter picks the newest slot with `deadline + 0 <= host_now` (the deadline is already the nominal presentation time; the lead is the run-ahead itself, so no extra L is added). `onCopyFrame` then calls `kzgsRingReadback(seq)` instead of `kzgsReadbackScaled` when `PS2X_PICTURE_QUEUE=1`.
- **Risks to review:** (1) the GS thread is behind the guest by up to `maxQueuedFrames` (2) frames, so slot `seq` may not exist yet when its deadline arrives (hold the previous slot; log it); (2) one slot copy per VBlank that presented (7.2k in 5 min) must fit the GS thread's idle time (check `[kzgs]` GS idle us, trace id 2); (3) the presenter's `g_presentedSeq` gate (onCopyFrame re-reads only on a new sequence) must key on the chosen slot's seq; (4) F12 screenshots, movies and `--shots-dir` read `onCopyFrame` and would see the delayed picture (acceptable, delay is the point); (5) record/replay and input are guest-time, unchanged.
- **Next:** build P1 behind `PS2X_PICTURE_QUEUE=1` (needs `PS2X_RUN_AHEAD_MS`): kzgs ring + app stamp ring + presenter selection + hold at loads (empty queue -> keep last slot; re-anchor when the first fresh picture's deadline is in the future), counters line `[picq1]` (shown seq age, holds, missing slots, GS copy ms). Then Codex review, then 1 hand-played run (~8 min, asks first).

## Team meeting 25 (2026-12-09): picture queue P1 design, before building (Codex, Gemini, Groq; OpenRouter failed; brief `work/pq-brief.md`, answers `work/pq-codex.md`, `pq-gemini.md`, `pq-groq.md`)
Content: our own design text and measured numbers only. SOP checklist: survey/research n/a (own design); review of the built change stays mandatory. Attendees: three answered; OpenRouter (nemotron free) returned an empty answer (reasoning used the whole 1500-token budget; not retried, nothing it could add that the others did not cover).
- **All agree:** build P1 behind the flag; fixed lead first; hold the last picture at loads; pad latency grows by ~L (accepted, to be judged by feel); VRAM cap and device-loss/resize invalidation needed.
- **Accepted into the design:**
  1. Select the slot by `deadline - presenter budget` (download ~9 ms + upload + present), not `deadline <= now` (Codex). Budget logged.
  2. Slot lifetime: the ring readback is a GS-thread command, so it is ordered after later copies; N must exceed lead + GS lag (maxQueuedFrames 2) + 2; log peak occupancy and any overwritten-before-read slot as an error counter (Codex "pin slots").
  3. Ring invalidated on resize/device generation change like `s_scale_rt` (Codex, Gemini, Groq); stop capture before teardown; on allocation failure disable the queue and fall back to today's path (Groq).
  4. Re-anchor at loads: audio and picture together (Codex: a future timestamp alone is not enough). Open for the code read: how the audio ring and the deadline chain restart after a re-anchor; P1's first run reports it, no fix before.
  5. Counters in `[picq1]` per window: holds (no slot due), missing-slot (GS behind), picture age at display, peak occupancy, presenter interval p99/max, copy cost via GS idle us (trace id 2), plus the P0 lead.
  6. Gemini's 59.94 vs 60.00 Hz point: the queue drains or fills slowly if the presenter ticks at the display rate while the guest chain is paced at its own rate. Check what paces the host window (vsync or raylib FPS cap) and log picture-interval jitter (alternating 16.7/33.3 ms judder); the guest chain is one clock, the presenter picks by deadline, so repeats/skips would show as holds and skipped slots.
- **Rejected, with reasons:** (a) presenter-side ring that copies from the GS output (Groq): the GS thread overwrites its output, so the copy must be queued on the GS thread in order; (b) sampling the ring on the GPU in the window swapchain, no readback (Gemini, Codex "if devices support"): the window is raylib, a different device from PCSX2's, so it needs shared handles; kept as a later optimisation if the 8 ms download shows as a cost; (c) adaptive lead (Gemini, Groq) and time-stretching audio: the lead changing is visible as speed changes (Fable's risk 3); fixed lead first, adaptive only if the fixed one fails; (d) "fix the root cause first / shader compile" (Gemini): the hitches were attributed to guest-side work in the earlier sampler sections of this plan (Meteor tree, battle start), not to pipeline compilation; shortening them stays a separate, parallel line, not an alternative; (e) pausing the EE on hitch (Groq): no.
- **First-run gates (set before the run):** outside loads: holds = 0 except frames whose guest length > 3 VBlanks (the residual-gap model); missing-slot = 0; overwritten-before-read = 0; presenter interval max <= 50 ms outside those frames (p99 <= 20 ms); `reanchored=0`; audio underruns 0, `audio_dropped_frames=0` outside loads; A/V: logged guest deadline minus audio ring depth within 1 refresh after recovery (no drift over the run); feel verdict from the user at L=300 (and 200 if 300 passes). Loads: hold the last picture, no flash or garbage, resume within ~3 s.
- Decision: build P1 as designed with these changes.

## Picture queue P1 built (2026-12-09; exe 13:13; uncommitted; never launched yet)
- **Code:** `external/kzgs` (`kzgsRingConfigure`, `kzgsRingReadback`, `kzgsRingStats`: GS-thread `RingCapture` right after `GSvsync` = `StretchRect(current -> ring[n % slots])`, readback of a slot as a queued command) and `app/gs_pcsx2.cpp` (`notePush` stamps each queued vsync with the VBlank's nominal host deadline; `picqCopyFrame` on the host thread shows the newest picture with `deadline - budget <= now`, budget `PS2X_PICQ_BUDGET_MS` default 12; holds when nothing newer; black during warm-up; legacy path when the box size is unknown or the ring is unavailable). Off unless `PS2X_PICTURE_QUEUE=1` and `PS2X_RUN_AHEAD_MS>0`; slots = lead/16.7 + 8 (off above 64). Run: `work\play-pass.cmd picq1` (lead 300, audio extra 200) -> `work/pass-picq1.log`, `[picq1]` line every 5 s.
- **Codex review round 1 (`work/p1-codex.md`)**: P1 allocation failure froze the picture (fixed: -2 "unavailable" switches to the legacy path); P1 ring textures outliving the device (fixed: ReleaseRing before GSclose, stale-generation reads rejected); P2 future frame at warm-up (fixed: black); P2 stamp pairing race (fixed: seqlock-style, full 128 scan); P2 config not atomic (one packed word; not on the FIFO, not needed because the slot actually read gives the size); P2 numbering assumes `true` = queued (gated on `kzgsIsOpen`, accepted otherwise); P2 capacity vs lead (off above 64 slots); P3 off-path cost (stamping gated), logs relabelled.
- **Round 2 (`work/p1-codex2.md`)**: partial-allocation leak, ring rebuilt on source size change (now fixed-size at the box), huge warm-up buffer, env overflow/NaN, readback after switch-off: all fixed in the 13:13 build. **Round 3 not yet run** (SOP: repeat until none remain); the fixes were mechanical, a round 3 is still owed before calling P1 done.
- **First run (needs the user's OK, hand-played ~8 min):** gates from Team meeting 25. Watch in `[picq1]`: `repeat`/`none_due` outside loads, `skipped_slots`, `missing`, `evicted`, `interval_max_ms`/`>50ms`, `queue_frames` (~17 expected), ring_read_evicted = 0.

### Picture queue P1: Codex rounds 3-4 (2026-12-09; `work/p1-codex3.md`, `work/p1-codex4.md`; exe 13:2x)
- Round 3: a ring miss erased the shown picture (fixed: separate buffer, swap on success); startup could latch the queue off (fixed: "configured but not built" answers 0, -2 only when the configuration is off); a resize flashed black (fixed: `everShown` hold).
- Round 4: first picture predating the ring on a still screen stayed black (fixed: after 300 ms overdue with nothing shown, fall back to the current frame); allocation failure clearing a newer posted box (fixed: compare-exchange). **Accepted, not changed:** a resize discarding a not-yet-due picture (user-driven, rare: held older picture until the refilled ring catches up); the device-change leak of ring textures (same convention as the existing `ReleaseScaled`, a leak once per device reset). Review stops here for the prototype; no further findings were of the timing/ordering kind. The first run's counters decide the next step.

### Picture queue P1: Opus review (2026-12-09, subagent, read-only; user asked for it; exe 13:23)
- **Opus findings and what was done:**
  1. HIGH (open question, not changed): the ring readback is an ordinary queued GS command, so the window thread (holding `g_frameMutex`) waits for the whole GS backlog; a hitch on the GS thread or GPU (not the EE) would stall presentation too. The legacy path had the same wait, so this is not new, but the ring hides only EE-side hitches. **First run decides:** `readback_ms avg/max` and `age_after_max_ms` are now in `[picq1]`; if max readback tracks the hitches, the fix is the one Opus proposed (per-slot download textures filled on the GS thread, mapped N frames later into a CPU ring).
  2. MEDIUM, fixed: `kzgsRingNewestCaptured()`; the presenter only chooses pictures already captured (older captured ones are shown instead of retrying an uncaptured one as a blocking round trip every tick).
  3. MEDIUM, fixed: blank frames (`GetCurrent() == null`, display off) are captured as black.
  4. MEDIUM, not changed: slots are the exact box (up to ~290 MB at 1920x1440, 26 slots); deliberate (no rebuild on source size change). Test windows are small; revisit if VRAM shows.
  5. LOW, fixed: `chosen <= shownSeq` counts as a repeat (never steps back). 6. fixed: log `age_after_max_ms` and readback time. 7. noted: `repeat` counts window ticks (judge on `interval_max_ms`, `>25ms`); `[picq]` leaves out fig presents (fig path is not used in normal play). 8. fixed: ring switched off (`kzgsRingConfigure(0,0,0)`) when the queue path is left. 9. fixed: stale comment.
  Checked clean by Opus: vsync numbering contract, stamp seqlock ordering, GPU resource/texture pool/Vulkan layout handling, switch-off behaviour.
- Fixes after Opus are not yet re-reviewed by Codex (small: captured gating, black slot, config-off calls, extra counters).

### Picture queue P1: Codex rounds 5-6 (2026-12-09; `work/p1-codex5.md`, `work/p1-codex6.md`; exe 13:27)
- Round 5 (after the Opus fixes): stale capture watermark after a reconfigure and off/on reuse of old slots. Fixed: `s_ring_epoch` (every `kzgsRingConfigure` bumps it, the GS thread rebuilds), `kzgsRingRange` gives [firstValid, newest) of the current build only, the presenter chooses inside it, 1 s fallback to the legacy path when nothing is readable.
- Round 6: readback/range ignoring a pending epoch (fixed: both return "not yet" until the GS thread has rebuilt); an old allocation failure zeroing a newer request (fixed: CAS only if the epoch is unchanged); fallback bypassed while an older due slot stays selectable, and repeated `Map()` failures freezing a shown picture (fixed by one watchdog: > 90 vsyncs queued beyond the shown picture and no new picture for 1.5 s -> legacy for that tick; `watchdog=` in `[picq1]`).
- Round 7 not run: the remaining findings are reconfigure/failure edge cases (resize, device loss, allocation failure), none about the timing path the first run tests. The watchdog and epoch logic is un-run code: a play-test failure in those paths shows as `watchdog>0`, `missing`/`evicted`>0 or a hold.

### P1 first run (2026-12-09 13:28-13:32; hand-played ~3 min, user ended it early; exe 13:27; `work/pass-picq1.log`, 30 `[picq1]` windows, 6,798 window ticks)
- **User report: "button presses wouldn't do anything in battle".** Not yet pinned down (menus too, or timed prompts only?). **Hypothesis from the arithmetic, not tested:** the guest runs L = 300 ms ahead of the host clock and the picture is delayed by L, so the guest reads the pad in real time but the game state it acts on is L ahead of what the player sees. A prompt the guest shows at guest time g is seen at host time g (picture delay) and a press at g + r (reaction r) is read by the guest at guest time g + r + L. Any response window shorter than r + L (~500-600 ms at L = 300) is missed, so timed battle inputs (counters etc.) cannot be hit; the queue's latency is therefore not only "feel" but a change to game rules for timed inputs. The previous diagnostics runs (run-ahead, pictures undelayed) showed no input problem, which fits: there the picture was not delayed. A pad-time shift cannot fix it (a press cannot be read before it happens); only a smaller L or a presentation-side approach helps.
- **Picture counters (no stalls on the GS side):** `missing` 0, `evicted` 0, `watchdog` 0, `ring_read_evicted` 0; readback avg 7.5-8.7 ms, max 9.7-19.1 ms (no sign of GS-backlog stalls; Opus's HIGH risk did not show); `queue_frames` avg ~17-18 (as designed); window lead stable (`[runahead]` min 288-294 ms, `reanchors=0`, audio underruns 0, dropped 0, host_fps 52.6-59.8).
- **Picture cadence is uneven:** repeats 516 and skipped slots 400 of 6,798 ticks (each repeat is followed by a skip: the "newest due" rule jumps over a picture when the host tick jitters against the 12 ms budget; windows with 56 intervals > 25 ms per 300 ticks, interval max 41-47 ms in steady play, 380 ms at the worst). Fix candidate: advance one picture per tick (shownSeq + 1 when due and within 3 of the newest due), jump only when further behind.
- **Ring churn:** 7 rebuilds in 3 minutes: the readback box alternates 2560x1440 <-> 1920x1440 (16:9 vs 4:3 content), each rebuild drops the ring (26 slots x 14.7 MB = 380 MB at 2560x1440) and freezes the display for about the lead. Fix candidate: slots at source size, scaled at readback (ring_slot -> scale target -> download on the GS thread), so aspect changes do not rebuild.
- **Verdict so far:** the supply side and the ring mechanics work (no stalls, no missing slots); the cadence and rebuild churn are fixable; the input-window effect is inherent to a delay of L and needs the user's description to confirm before more picture work.

### P1 input failure (user, 2026-12-09 13:3x): "once the battle started all controller inputs didn't work; menus before the battle were very slightly delayed but fine"
- This is **all** inputs for the whole battle, not only timed prompts, so the "response window shorter than r + L" arithmetic above cannot be the whole story (it explains missed timed prompts, not a dead controller; menus at the same L were fine). Treat as a possible bug until shown otherwise.
- Log read (`work/pass-picq1.log`): guest_vps 60.0, game frames 27.9/s (normal), host_fps 52-60, pictures flowing in every window (`new` ~250-300 per 300 ticks), `watchdog` 0, no `[iop:wait] gave up`. Nothing in the log says what the pad HLE answered.
- Code read: the pad is read on the guest thread (`ps2_pad.cpp` `readState`, raylib state), raylib is polled by the window loop; the picture queue changes only `onCopyFrame` (still returns a frame every tick) and adds `notePush` stamps, neither touches the pad. Earlier hand-played runs with run-ahead 300 and undelayed pictures included battles and had working input. The difference in this run is the picture queue (and the battle path uses smooth-60 `figPresent`, which also pushes vsyncs: stamps for those go through the same `notePush`).
- **Next (needs the user's OK, 2 runs of ~3 min, hand-played):** `play-pass.cmd picq1pad` (queue on + `PS2X_PAD_LOG=1`: what the guest read) and, only if input fails again, `play-pass.cmd rapad` (same without the queue, to separate the queue from run-ahead + pad logging). Read: did the guest see the presses (pad log) while nothing happened (game logic / state) or never see them (host side)?

### P1 second run: `picq1pad` (2026-12-09 13:36-13:4x; `work/pass-picq1pad.log`, 50 `[picq1]` windows, ~15k VBlanks) and the decision
- **Input:** worked in battle this time (the first run's dead controller is unexplained: not reproduced, no pad data logged then; the pad log of this run is in the log file, not read). The user: the +300 ms input lag is "just enough to be annoying"; **Meteor still slowed down.**
- **Meteor in the counters (window 46, the heavy one):** `readback_ms max=152`, `age_after_max_ms=168`, `interval_max_ms=155.8`, `>50ms=10`, `queue_frames min=5` (the lead drained from ~17 to 5 frames); next window `>50ms=4`, interval 63 ms. Everything else steady: lead 295-299 ms, `missing`/`evicted`/`watchdog` 0, readback ~5 ms outside Meteor. So the **ring read waited 152 ms behind the GS thread: the Meteor stall is on the GS side (GS thread / GPU), not only the EE**, which is exactly Opus's HIGH finding. The queue as built cannot hide it: the readback is serialised behind the GS thread, and the guest is throttled by `maxQueuedFrames = 2`, so a GS-side stall is passed straight to the picture.
- **What would be needed to make it work:** deeper GS queue (`maxQueuedFrames` ~ lead/16.7), per-slot download textures filled on the GS thread and mapped later into a CPU ring (the window thread never waits on the GS queue), box-independent slots (7 rebuilds in the first run), advance-one-picture cadence; and it only helps transient GS stalls, not sustained GS overload; plus the ~300 ms input lag the user finds annoying (smallest model lead ~200 ms). Large work, uncertain gain, a real cost to play.
- **Recommendation recorded: park the picture queue** (code stays off by default and uncommitted; this plan section is the record). Cheap decisive next step instead, no code: find where the 152 ms goes on the GS side with `KZGS_STATS=1` (kzgs prints push->done mean/max per 600 frames and producer wait) on a normal run (no run-ahead, no queue) through Meteor, plus an A/B of internal resolution 6x vs 3x on the same Meteor (is it GPU fill, or the GS thread's CPU work on path1 data?). Hitch-shortening at the source is also what Fable's earlier review called a prerequisite in every case.

## Picture queue PARKED (2026-12-09, user: "Yes, park it")
- Code stays in the tree, off by default (`PS2X_PICTURE_QUEUE` unset), uncommitted: `external/kzgs` (ring), `app/gs_pcsx2.cpp` (P0 lead log, stamps, presenter), fork `EeScheduler.cpp` (`ps2xLastVblankDeadlineNs`). Revisit only with a deeper GS queue and readback outside the GS queue, and only if a GS-side stall proves transient.
- **Next (needs the user's OK per run):** Meteor GS timing, no lead, no queue: `work\play-pass.cmd gsstats6` and `gsstats3` (same Meteor each, ~4 min each, `KZGS_STATS=1`, `K2_FRAME_TIMING=1`, internal res 6x vs 3x). Read: `[kzgs] frames ... push->done mean/max` and `producer held back`, `[timing:gs]` readback, `[perf:ee]`. If the hitch shrinks at 3x it is GPU fill; if not, the GS thread's CPU work on path-1 data.

## Backup commit of the 12-09 diagnostics and parked picture queue (2026-12-09)
- Codex review of the uncommitted hitch counters, frame log and run-ahead pacing (`work/commit-review-result*.md`, 4 rounds). Fixed: counters now run only with `PS2X_PERF_LOG`; the lead applies only to VBlank events (alarms kept their time); host catch-up uses the same effective deadline; the lead is rounded up to whole periods in the re-anchor test. Rebuilt (exe 13:51), 563 of 563 toolkit tests pass; not play-tested.
- **Not fixed, run-ahead only (parked, `PS2X_RUN_AHEAD_MS` unset = no effect):** (1) with `PS2X_VBLANK_BACKLOG=0` any lead switches to whole-period re-anchoring; (2) `waitForEvent()` and `updateNextDeadline()` pick the next event by guest cycle, so an alarm due just before a shifted VBlank can delay it by up to the lead. Fix both before reviving the picture queue.
- The `K2_FRAME_TIMING` lines in the fork's `ps2_runtime.cpp` stay uncommitted.

## Mouse support (2026-12-09; user chose "mouse as controller", not point-and-click)
- **Scope:** the mouse drives a PS2 stick and mouse buttons and wheel press PS2 buttons, beside the keyboard and a
  controller. The game still sees a DualShock; nothing in the game is mouse-aware (no mouse or USB driver on the disc).
  True point-and-click (reverse engineering the game's cursor per screen) is not part of this.
- **Design:** pure logic in `app/mouse_pad.cpp`; the window thread feeds it once per host frame, the game thread reads
  the result in the input mapper, so `--record`/`--replay` hold mouse play too. Off by default (`mouse = on`).
  **Remapping:** every mouse button and wheel direction picks its PS2 button on the launcher's Mouse page; the
  keyboard page gains four right-stick keys (number pad 8/2/4/6), so both sticks are bindable. F2 is fixed.
  Defaults: moves the **right** stick (IJKL is the left stick), left Cross, right
  Circle, middle held = the other stick, side back Triangle, side forward Square, wheel L1 / R1.
- **Chosen values:** full deflection at 6000 / sensitivity px/s (sensitivity 1-10, default 5 = 1200 px/s); smallest
  deflection 0.3 (past the game's dead zone, not measured: the eye test judges it); movement kept over fast flicks up
  to 0.2 s of full deflection; a click or wheel notch is held at least 70 ms (two reads at 30 per second).
- **Capture:** a click in the window takes the mouse (that click is not sent to the game); F2 or losing focus gives it
  back.
- **Test plan:** (1) `--selftest` checks the pure logic: steady speed gives the expected stick byte, a flick ends
  within 0.35 s, a short click lasts at least two game reads, two wheel notches give two presses, middle switches
  sticks. (2) One launcher screenshot for the new page. (3) The user's play test: which stick the cursor and camera
  want, dead zone and speed, F2 and Alt+Tab. (2) and (3) need the user's approval before any launch.
- **Not covered:** the host cursor's Windows acceleration applies (no raw input); no pointer or click-on-target.
- **Known limits (Codex review, rejected as fixes):** in Lossless Scaling mode on a still picture, movement alone or a
  focus loss reaches the game at the next present (up to 100 ms): forcing a present on every mouse move would send the
  frame generator duplicate pictures. Both wheel directions bound to one PS2 button can merge into one press. The
  mouse goes to both ports like the keyboard (the runtime gives port 1 port 0's pad; replays rely on it).
- **Built and checked 2026-12-09** (exe 19:08; committed, the fork's mouse hunk on `kessen2-next`; not pushed): Codex review to
  "no issues" (`work/mouse-codex*.md`); `--selftest` 0 failures with the mouse checks (the 5 HLE audit mismatches are in
  earlier logs too); toolkit tests 563 of 563; launcher pictures of the main and Mouse pages
  (`work/shots/mouse/`, `work/launcher-mouse-shot.ps1`). **Open:** the user's play test (stick per screen, dead zone,
  speed, F2 and Alt+Tab); the keyboard page with the new rows has not been looked at.
- **User's verdict 2026-12-09:** "I like it" (play of the dev build; which stick, speed and release keys were not reported one by one).

## Controller button icons (asked by the user 2026-12-09; built and passed a play test the same day)

Setting `button_icons = auto|playstation|xbox|original` (default auto), launcher row "Button Icons",
`--button-icons`, recomplauncher.json. Auto: Xbox for an Xbox/XInput pad (and unknown pads), PlayStation for a Sony pad
or the keyboard. Mapping by position: cross=A, circle=B, square=X, triangle=Y, L1/R1=LB/RB, L2/R2=LT/RT.

- All icons are on one 512x128 4-bit sheet (PCSX2 texture hash `202ae47d70f6f833`), drawn with several palettes.
- `tools/patches/pcsx2-button-icons.patch` swaps it for a 2048x512 copy: the sheet's pixels repeated, the icons redrawn
  by `external/kzgs/src/kz_button_icons.cpp` in colours sampled from the current palette. Our own shapes; no game art.
- Repeating pixels (not smoothing) matters: the box art on the same sheet is nearest-sampled.
- Checked offline: banner, council and title recordings, every 50th frame at 6x, differ only inside button icons
  (`sh work/icons/compare.sh`; previews of the sheet `sh work/icons/test.sh`).
- Codex review, four rounds; fixed: stale icons after a controller change, GPU-CLUT path, texture dumping.
- Slowdown at banners (user's first play, session dev-20261209-2012): each sheet build took about 240 ms on the GS
  thread, one per palette (xgkick stalls of 635-860 ms). Fixed: shapes recorded once per style (about 0.45 s at the
  first frame), each build now 4-6 ms in replay, up to four in one frame (about 15 ms). Fable reviewed diagnosis and fix.
- **Passed in play** (session dev-20261209-2046, user: "looks good"): builds 3.4-5.2 ms, up to five in one frame (about
  19 ms), longest xgkick 3.9 ms, no audio underrun, guest 59.9-60.0 VBlank/s. Keeping built sheets is not needed.
  The limits it was checked against: `[icons] build` lines at banner times with ms under 10 each; no
  `[perf:slow]` line with xgkick over 100 ms; no underrun in a window that has builds; no hitch seen. A long xgkick
  without an `[icons] build` line means another cause. If four-at-once still shows, keep built sheets in the cache.
- Seen in play: Auto picked the Xbox set for the user's pad. Not reported one by one: the launcher row, a PlayStation
  pad, the battle HUD. Limits: pcsx2 GS only; icons follow
  the default layout, not rebound pads; with forced texture filtering the rest of the sheet may look a touch crisper.

## Smooth menu font (asked by the user 2026-12-09; built and accepted by the user 2026-12-10)

Setting `menu_font = sharp|original` (default sharp), launcher row "Menu Text", `--menu-font`, recomplauncher.json.
PCSX2 GS only.

- The dialog and prompt font is one 512x128 4-bit sheet of 14x28 cells (PCSX2 texture hash cc6c57c3b4be67b3, white with
  half-strength edges), drawn as nearest-filtered quads for 640x448; enlarged, it looked blurry or blocky.
- `tools/patches/pcsx2-menu-font.patch` swaps it for a 2048x512 sheet drawn by `external/kzgs/src/kz_menu_font.cpp`
  from our own stroke paths (`kz_menu_font_glyphs.inc`, 115 characters on the original cells, so spacing is unchanged).
  Smoothing the old pixels was tried first and looked about the same (the user: "not much better").
- The game's quads reach half a texel into the next cell: the left 0.75 texel of every cell stays empty.
- Checked offline (kzgs_replay `--menu-font 0|1`): banner and council recordings (message boxes, load menu); one
  sheet build, 2-4 ms. Codex review: no issues. The user tried it in game; accented letters were only seen on the sheet.
- Not covered: the serif officer names on the map (a different source, not located). A second, heavier sheet with the
  same layout was dumped from the banner recording (hash 90c6423fb53f218, noise in its bottom rows); where it is drawn
  is not known, and it is not replaced.

## Sharp battle HUD (user picked option 2, 2026-12-10: redrawn lettering plus AI frames; original stays selectable)

Why it is soft: banners, gauge, frames and digits are one 512x128 4-bit sheet (PCSX2 texture hash 821671af0ccbfc28);
general names are word pieces on separate sheets. At 1440p one texel covers about 3 to 4 screen pixels.
The HUD sheet's palettes are tints of one picture, so one upscale serves them all.

Design (predeclared):
- Setting `battle_hud = ai|sharp|original` (launcher row, flag, launcher manifest). `original` leaves every texture
  alone. `sharp`: lettering redrawn (names, digits, gauge words) from a Windows serif font, frames as the original.
  `ai`: also the frames from one Real-ESRGAN pass on the player's own PC (SHA-256 pinned download, opt-in), kept in
  `hud\` next to the exe; until that exists it looks like `sharp`. Nothing made from game textures is committed.
- PCSX2 GS only, like the icons and menu font. kzgs gets pixels in and out; files and processes stay in app/.
- No upscaler run on the GS thread.

Limits, checked before the user sees it:
- Offline replay (`work/interp/battle/w2`, no game): `original` is pixel-identical to a build without the feature;
  `sharp` and `ai` differ only inside HUD sprites.
- No smudge on the morale gauge and no missing thin line on the bar frames (both seen in the 12-10 mock-up).
- A sheet is built in under 20 ms on the GS thread (logged per build).
- Then the user's eye in a battle (green and red side).

Built 2026-12-10 (`external/kzgs/src/kz_hud.cpp`, `app/ai_hud.cpp`, `tools/patches/pcsx2-sharp-hud.patch`; default `ai`,
which is `sharp` without the upscaler; `--battle-hud`, `--get-ai-hud`). Offline replay (w2 frames 10200 and 10500, w4
frame 24600): `original` pixel-identical to the previous build; changes only in HUD sprites (banners, gauge, digits,
dragon name plate, field name tag); gauge and bar lines clean on both sides. Build times: HUD sheet up to 8 ms, name
sheet 31 ms at first, 5 to 11 ms after drawing its words in parallel (same pixels). Not yet seen by the user in a battle.

## Sound discarded at loading points (2026-12-10, measuring)
- Known: three discards per run of the cutscene recording (about 0.07 s, 0.49 s, 0.45 s), the same with IOP payback on or
  off; they coincide with long IOP waits (excused_ms steps). Not known: which request waits, or whether the discarded
  sound is audible.
- Logging added (PS2X_PERF_LOG, behaviour unchanged): `[audio:drop]` (ring, with the capture position) and
  `[iop:longwait]` (waits over 50 ms of IOP time, with source and RPC).
- Run: one replay of `cutscene-20261210-081631`, PCSX2 SPU2, payback on, sound capture (about 3 min).
- Valid only if the scene sequence matches and the `[audio:drop]` frames sum to the `[perf]` dropped totals.
- Decision, written before the run: discarded span with peak under 200 of 32767 = silent, no fix. Otherwise audible, and
  the fix is chosen by what the wait is (not before).
- Result (`work/sessions/blips-drop1`, same scene sequence; `work/cutscene/drops.py`): war council 23,829 frames and movie
  end 21,767 frames (both equal to the `[perf]` totals); the discarded stretches peak at 140 and 0, so silent by the rule.
  Boot: perf 3,093 against 1,668 logged (about 30 ms unlogged, not explained; the capture is all zeros there). No wait
  over 50 ms: the 0.55 s steps are many short waits. **No fix: nothing audible is discarded at these points.** Not
  covered: the small (~56 ms) discards near effect loads in battle (this recording does not reach them).

## Sharp maps (asked by the user 2026-12-10; built, checked offline, not yet seen in play)

- The game draws a 640x512 window of a map picture (China overview and provinces, 640 to 1024 wide) as two PSMT8
  textures, 512x512 and 128x512 (TBW 2, from the window's column 511). Larger pictures scroll, so no texture name
  fits: `hd_textures` makes each picture whole (2x, `textures\SCUS-97402\maps\*.kzm`, 14 on the US disc), and
  `external/kzgs/src/kz_maps.cpp` finds the window by its palette indices (`tools/patches/pcsx2-sharp-maps.patch`).
- Checked: `kzgs_replay` of the F9 capture of the Xu Province map, with the palette upload the capture lacks added in
  front (`work/look/inject.py`): sharper, no seam. Codex review: no issues after five rounds.
- Open: the user's look in game (including a scrolling map).

### Buildings and place names (asked 2026-12-10; built, checked offline, not yet seen in play)

- The map draws them from 4-bit 512x128 sheets the game assembles in memory (TBP 0x33c0 to 0x35c0), one palette per
  faction, so no texture name fits. Five sheets on the US disc: four of names, one of buildings. A palette table lies
  in front of the building sheet (0x730 before its header: the pink one; the names' brown ramp is its first entry).
- `hd_textures` upscales each sheet 4x (buildings in the pink palette's colours, names by brightness) and keeps, per
  pixel, two palette indices and a weight (`maps\*.kzs`); `kz_maps.cpp` applies whatever palette the game draws with.
  Brightness alone left blotches on the buildings: their colours do not follow the index.
- Checked: `kzgs_replay` of the same capture at 3x and 6x with the sheet and palette uploads added (`work/look/inject2.py`),
  and the building sheet rendered under every table palette. Open: the user's look in game.

### Battle ability icons and character pictures (asked 2026-12-10; built, checked offline, not yet seen in play)

- The ability names and their two 16x16 icons (drop, shield; coloured per ability, grey once used) are one more
  sprite sheet (`b6e537755a74e290`), handled as above. Checked in `kzgs_replay` of the battle capture with the sheet
  and a stand-in palette added (`work/look/inject4.py`).
- The characters are full-colour pictures (`ff ff 00 ff`): 91 at 256x511, 44 at 256x256, 13 at 512x255, 5 others.
  The pack makes them like other textures (PNG, 4x). 511 and 255 rows are one short of their texture and the last
  row holds whatever video memory had (portraits load where map tiles and battle art do), so the renderer names
  those two shapes by the disc's rows only (`tools/patches/pcsx2-sharp-portraits.patch`).
- Checked: replay of a capture of the generals, repeated six times because replacements load in the background.
- Faces (the user, same day): `realesrgan-x4plus` redrew eyes. These pictures take `realesr-animevideov3` and are
  then matched to the original (back-projection: the 4x picture shrunk back differs by under 1 of 255). Compared on
  seven faces (`work/look/others.py`). Open: the user's look in game.

## Save import (GitHub issue 3, built 2026-12-13, unreleased)

- `app/card_import.{h,cpp}`: `kessen2 --import-card FILE [--overwrite]` and the launcher row "Import Save". Reads a raw PCSX2/PS2 card image (512- or 528-byte pages, spare bytes skipped, not verified) or a flat PSU into `game\disc\mc0\BASLUS-20275DATA` (US only, one save directory per import). Stages first, refuses an existing save without `--overwrite`, takes a verified backup (`backups\import-mc0-*`), keeps the old save until the new one is in place.
- Found by testing against mymcplus: a subdirectory's own "." entry holds 0 as count; the count comes from the parent's entry.
- Tests: `tools/test-card-import.cpp` (build with `work\cardtestuild.bat` style: cl /std:c++20 tools	est-card-import.cpp app\card_import.cpp; `selftest <scratch parent>`, 95 checks) and `python tools/test-card-import.py` (card and PSU made by mymcplus from a local save; 10 checks). Codex reviewed five rounds; accepted, not fixed: ECC bytes not verified, non-Windows branches not hardened, a crash between creating `.import-old` and its marker leaves a folder the next import asks the user to move away.
- In-game proof (2026-12-13, scratch disc folder `work/ingame`, user at the controller): the imported save was read (`[mc:open] ... flags=0x1 existed=1`), Load Game went through the campaign scenes and the user played a battle. Not proven, by choice: saving again (the game saves only after a battle, which tests the game's own write path, not the importer). Seen, separate from the import: the picture went black when the window lost focus (alt-tab to another app) while the game kept running; not investigated.
- NOT yet done: a release, and a reply on the issue. The reporter's own card has not been seen; the format risk is a real PS2 dump with an ECC layout or a card from another tool.
