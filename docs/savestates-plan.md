# Save states: feasibility and plan (2026-12-07)

Goal (user): "we need save states like the emulator has. it would be way easier to troubleshoot if i could load a
save state right before a bug". Status: **plan only, nothing built, nothing run.** Code facts below were read in the
source; effort figures are estimates.

## Verdict
Feasible, and easier than usual for a static recompilation. Recommended: explicit save and load of the guest
machine at one safe point. Start with the read-only probe (step 0), which can kill or reshape the idea cheaply.

## Why it is possible
- Guest EE threads are not host threads. One host game thread runs them; a block or preemption unwinds the whole
  host call chain (`throw EeDispatcherTransfer`, or a checkpoint return) and resumes later by guest PC
  (`EeScheduler.cpp`, `run()`). At the top of `run()` no recompiled code is on the host stack, so a thread is its
  `R5900Context` plus kernel fields.
- Code overlays are chosen from guest memory on every lookup (`app/overlay_manager.cpp`): restoring RAM restores them.
- The IOP is an interpreter: its threads are data, not host stacks.
- PCSX2 already has freeze code for the GS and SPU2, and our VU1 wrapper already saves VU1 (`kzvuSaveVu1`).

## The catch: host closures
The scheduler keeps `std::function` closures that cannot be written to a file: `wait.completion`,
`resumeCompletion` and `GuestInvocation::onComplete`. Users: CD stream read waiting for sectors (`CD.cpp`), RPC
calls with guest handlers or end callbacks (`RPC.cpp`), SIF commands, syscall overrides, thread exit handlers, MPEG
and IPU callbacks. A save is only possible at a moment when none is pending. Most look short-lived. The CD stream
wait could be long-lived or constant while music streams: **not measured**, and it is the main thing step 0 must
answer. If it blocks, its captured state is plain data and can be turned into a serialisable wait.

**The frame-idle wait is one of these closures** (found by Fable, checked in the source). Our idle skip parks the
main thread every frame with `eeWaitVSyncTicks` (`app/kessen2_overrides.cpp:548`), whose closure only sets the resume
PC (`ps2_runtime.cpp:2736`). So the quietest moment of a frame, the natural place to save, always has a closure
pending. It must become plain data before anything is probed: setting the PC before blocking should do it in the
`.cpp` (not yet verified), or the PC goes into the wait record (header).

**Where to save:** at that frame-idle point only, after `processPendingEvents`. Mid-frame moments have DMA, VU1 and
GS work in flight and are not used. Reading found no HLE call that runs guest code on the host stack; the IOP's
host-side waits finish before control returns to the top of `run()`.

Movies also use an FFmpeg decoder whose state cannot be saved. **No saving during a movie** (the game says so).

## What a state must hold
| Part | Where | How |
|---|---|---|
| EE RAM, scratchpad, VU0/VU1 code and data | `PS2Memory` | copy |
| EE threads, semaphores, event flags, alarms, IRQ handlers, pending events, clock | `EeScheduler` | write fields; host deadlines recomputed on load |
| DMAC, VIF, GIF, timers, I/O registers, masked PATH3 FIFO, IPU | `PS2Memory` | write fields |
| VU0 / VU1 registers | `R5900Context`, kzvu | `kzvuSaveVu1` exists; drain the VU1 worker first |
| GS (4 MB local memory, registers) | PCSX2 `GSState::Freeze/Defrost` | add a wrapper in kzgs; the fork's small GS state too |
| IOP RAM, CPU, threads, timers, interrupts, DMA, RPC servers, modules, CD, files | `ps2xIOP` (about 8,500 lines) | write fields; **largest single job** |
| SPU2 (default engine `pcsx2`) | PCSX2 `spu2freeze.cpp` (not compiled in today) | compile it, add a wrapper |
| HLE library state: RPC/SIF tables, CD stream, DMA env, GS params, `rand` seed, guest heap blocks, module lists, open files, pad | globals in `Kernel/` stubs and syscalls | each file saves its own |
| Scheduler bookkeeping: EE cycle count, slice end, pending IOP cycles, timer interrupts, reschedule flag, queued invocations and per-thread invocation stacks, vsync flag/tick addresses, GS vsync callback, exit handlers | `EeScheduler`, `PS2Runtime` | write fields |
| VU1 partial XGKICK packet; VU1 data and micro memory (not in `kzvuSaveVu1`) | kzvu, `PS2Memory` | copy |
| Memory card controller state (open file stream), card library handles | `iop_sio2`, card HLE | define a clean state on load |
| Override wrappers' pending work (patched guest words, scaling counters; only with the animation-scale switch) | `app/kessen2_overrides.cpp` | save, or refuse while active |
| Other game-side host state: frame pacing and in-between picture history | `app/` | reset on load, not saved |

Size: about 40 MB raw per state.

## What a loaded state would and would not give
- **Would:** the same scene, units, camera, game timers and RNG, so logic bugs and drawing bugs that follow from
  game data reproduce, including after a rebuild with a fix (see compatibility).
- **Would not:** host-side history (microVU code cache, GS texture cache, in-between history, audio queue, thread
  timing). Races, timing hangs and cache bugs may not reproduce. Memory already damaged before the save stays damaged,
  and a fix cannot undo it.
- **Not restored on purpose:** the memory card and settings. Loading an old state and then saving in game writes the
  older progress to the card, so the card is backed up before the first load of a session.
- **Compatibility:** states hold guest data only (no host pointers), with a format version and the game ELF's hash.
  A rebuild that leaves the format and the recompiled function entry points alone can load old states. A
  regenerated game build must be checked: a saved PC must still be a registered entry, else refuse to load.

## Options compared
| Option | Restores | Does not | Cost | Risk |
|---|---|---|---|---|
| **A. Serialised state at a safe point (recommended)** | guest machine, across runs | host history, movies | several sessions | missed state gives crashes or odd behaviour after load |
| B. A, kept in memory only (same run) | as A, closures copyable | nothing after closing the game or rebuilding | not much less than A | useless for "fix, rebuild, retry"; only a stepping stone |
| C. Windows process snapshot / memory dump restore | nothing usable: the snapshot API is for diagnostics, and D3D, audio and thread handles cannot be restored | | high | very high. Rejected |
| D. Input replay from a recording (exists) | the path from boot | drifts in real-time battles | none | already known not to reach battle bugs |
| E. D plus fast-forward | shorter wait through menus | same drift; speed-up unknown (CPU-bound in 3D) | small | low value |
| F. Make replay deterministic | exact repro including timing bugs | | open-ended (host-time catch-up, VU1 worker, host-paced events) | high |
| G. PCSX2 save state | emulator behaviour only; cannot load into the port | | none | reference only |

## Smallest proof of concept
**Step 0: "could we save now?" probe (about one session).** First make the frame-idle wait plain data (above). Then a
switch (`PS2X_STATE_PROBE=1`) counts, **at the frame-idle point only**, whether a save would be allowed and which
condition blocks it, per closure kind, VU1, queued DMA and movie. One play session by the user through menus, a
battle, a special attack and a cutscene.
- Pass: in battles and menus no wait for an allowed moment exceeds 1 second.
- Fail: a blocker holds for longer. That wait is made data-only first and step 1 is re-estimated.
- It cannot show that restoring works; it only rules out "no moment to save".

**Step 1: state in a file, loaded into a freshly started game (about 5-8 sessions).** Everything in the table; sound
may be wrong at first. Loading into a new process from the start matters: a same-run load leaves every forgotten host
field alive and nearly right, so it would pass with large omissions. A same-run load is only a development aid.
- Pass: save in a battle, restart, load, play 5 minutes; 10 loads in a row with no hang or visible corruption.
- Comparison check: run N VBlanks after saving and after loading with the same recorded input (host-time catch-up
  off) and compare EE and IOP RAM hashes. Two controls first: saving run against itself repeated (is it deterministic
  enough at all? unknown), and a load with one field deliberately left out (does the check notice?).
- Save, load, save again must give identical files. This finds fields saved but not restored, not fields never saved.

**Step 2: sound (about 2 sessions).** SPU2 and the sound driver's streams. This project's hangs have been there.

**Step 3: polish.** Hotkeys (checked against existing bindings), slots, on-screen note, a rolling automatic state
every N seconds in battle (so a bug can be reached even when nobody pressed save), `--load-state FILE` for unattended
repro runs.

**Cheaper route for some bugs, unchecked:** an in-game save just before the trouble spot plus a short input replay.
It needs the game to offer a save close enough, which we have not looked at, and replay still drifts in battle.

## Build notes
- Steps 1+ need access to private members of `PS2Runtime`, `PS2Memory`, `EeScheduler` and the IOP classes: header
  changes, so **one clean full rebuild** (about 30 min at 4 jobs). Do all header additions in that one go.
- `out\kessen2\Release\kessen2.exe` is what the user's desktop shortcut runs. Build elsewhere or back the exe up and
  say so first. A second build tree costs about 9 GB (100 GB free).
- The checkout holds another session's uncommitted work (Smooth 60, FPS counter, frame-timing lines in the fork);
  state work must wait for it to be committed, or use a worktree.
- State files hold game data: keep them under a gitignored `states/` folder and add the file type and magic to
  `tools/content-check.sh`. Never send one to an external AI tool.
- Review: Fable stands in for Codex until 2026-12-23. This is far over 150 lines and touches runtime and renderer.

## Review (Fable, 2026-12-07)
Accepted: the frame-idle closure; probing and saving only at that point; the missing state rows; fresh-process loading
from the first step; determinism and omission controls; a larger estimate. Not verified by me: the line references for
the override wrappers and IOP waits. Not reviewed by anyone: closure captures, kernel globals, whether generated code
has a resume entry at every saved PC, the GS and SPU2 freeze internals, the VU1 worker drain.

## Survey (known blockers)
Full report: side-session notes, `savestate-survey.md`. Nothing was compiled or run.
| Finding | Source, licence | Use |
|---|---|---|
| No save-state work found in PS2Recomp (forks' branches not searched) | ran-j/PS2Recomp, GPL-3.0 | write our own |
| Fiber scheduler PR would put host stacks back into the state | ran-j/PS2Recomp PR 137 (open), GPL-3.0 | do not take |
| `GSfreeze` (our `kzgs_replay.cpp` already loads with it), `SPU2freeze`, `vuMicroFreeze`/`vuJITFreeze`, `FreezeInternals` as a field checklist | PCSX2, GPL-3.0+ | use |
| Save-state design: park at kernel boundaries, rebuild GPU caches (unproven) | MisterAlex95/Xrecomp design doc, MIT | ideas |
| Hash checks and clear refusal reasons | YuutaTsubasa/ChaotixRecompiled, MIT | idea |
| Same-session prototype not pursued: updates and mods change memory layout | Zelda64Recomp issue 418, GPL-3.0 | idea: save guest data only |
| Process-level savestate tools fail with GPUs and rarely survive a restart | libTAS FAQ; CRIU material | confirms rejecting C |
