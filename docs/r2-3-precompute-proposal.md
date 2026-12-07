# R2-3 proposal: take reusable work out of the t=0.5 critical window (design only, nothing implemented; 2026-12-06)

Critical window = from the moment the replay of frame N could start (frame N+1's live send finished, worker idle) until the
patched candidate is published. Today's plan puts scan(N+1), pair(N+1,N) and patch after N+1's send starts on the worker.
Measured (stage 4, on the worker, whole pipeline): scan + world + pair 3.8 ms average, 13.1 ms max per frame; patch not timed;
the split scan / pair / patch is NOT measured (first step below). Everything marked "est." is an inference to be measured.

Key observation: one send per frame (H3). `streamHook` MOVES the game's byte vector into the queued job, so from the push the
job owns the bytes (nothing else writes them); the worker recycles the buffer after processing it (`ps2xRecycleChainBuffer`).
So work that needs only N+1's bytes can start at push time and overlap N+1's live execution (mean ~7 ms, heavy 13+); only work
that needs both frames or the final patched bytes stays in the window.

**Ownership contract (round-1 review findings 1/2, round-2 finding 3):** the job's byte buffer becomes reference-counted. At push
the game thread creates exactly two references: the WORKER's (travels with the job in the worker queue; the worker releases it
after processing) and the MAILBOX reference (put into the helper's one-element mailbox). The mailbox reference belongs to whoever
takes it out by exchange: the helper (claim; released after its scan/patch work on that job) or the game thread (displacement
at the next push; released at once). A displaced job was never claimed, so no scan of it is in progress when its reference is
released. The buffer returns to the recycle pool when the LAST reference drops, so neither side waits for the other and the
helper never reads recycled memory. The helper's input slot owns the refcounted
buffer plus the send's monotonic sequence number `seq` (assigned at push, with its frame index); every scan, cached scan, code
prediction and candidate carries `seq` (assigned at push by an atomic counter on the game thread, so a displaced or dropped job
leaves a visible gap), and the helper validates on EVERY claimed job that its `seq` is exactly the previous claimed job's + 1,
and the identity of the N / N+1 pair, before it publishes. A
candidate for N is valid only if scan(N).seq + 1 == the seq of the next send the worker processed and that send is N+1's (no
skipped, held, dropped or reordered send in between). The prediction is an immutable 16 KB block tagged with the `seq` of the scan that produced it
(published by an atomic pointer after the scan of seq s); it may only be used for the job with seq s+1: the helper uses it for
its own scan only if the claimed job's seq == pred.seq + 1 (a gap, i.e. a displaced or failed scan, leaves it unusable and that
job is not scanned: counted), and the worker, at the start of the send with seq s+1, reads the latest prediction and requires
pred.seq == s before the memcmp, else MISS ("no prediction" / "lineage"). So a dropped job needs no message to the helper:
the seq gap itself invalidates the lineage, on both sides. At the worker's start of N+1's send a full 16 KB memcmp of the real micro memory against the prediction decides: a
candidate built from a prediction that fails the memcmp (or whose flag is cleared) is NOT published (dropped, counted by reason).
The memcmp is made by the worker on the worker thread at the moment it takes over VU1 for N+1's send, so it is atomic with the
state the send will run on; micro memory can be written by the EE only through kind-6 syncs, which wait for the worker to be idle
(`WorkerSync`), so there is no write between that check and the end of the send other than the send's own MPG uploads, which the
scan models. MATCH is stored only if the memcmp matched AND the worker's frame grouper (R2-1) said Publish for the pair, so a
held group (multi-send, gap, refused) is communicated through the same handshake;
a rescan is done only to refresh the cache for the next frame, never to rescue this pair, so there is no "late rescan
completes" publication path. No hash is used (no collision case).

**One lifecycle for a pair (round-3 finding 1).** The helper scans N+1 from the prediction when the job arrives. At the start of
N+1's live send the worker requires job.seq == lastProcessedSeq + 1 (the worker queue is never dropped, so the pair is
consecutive in pushed AND processed order), pred.seq == lastProcessedSeq, the grouper's Publish and the memcmp; on success it
stores `predOk = MATCH` (release), on any failure it writes the real 16 KB into a separate `realCode` block of the job (never the prediction, which stays immutable
and is read by the helper concurrently) (the worker always reads the prediction attached to the job it is starting, never a global latest-prediction pointer, so a newer prediction published for a later job cannot invalidate it) and then stores `predOk = MISS` with release (no lock); the helper reads `realCode`
only after an acquire load of `predOk` returned MISS. Before it publishes, the helper reads `predOk`
(acquire); MISS -> the pair is irrevocably dropped (counted "prediction miss"), the helper's work for it is discarded, and the
helper uses the real code (if the worker supplied it) for the NEXT scan. If the helper finishes before the worker's memcmp, it
waits for nothing: it keeps the finished candidate unpublished until `predOk` is set (true on match), which happens at the start of
N+1's send, before N+1's live send ends, i.e. before the replay could start anyway. `predOk` is a three-state atomic
{PENDING, MATCH, MISS}, initialised PENDING when the job is created; the worker stores MATCH or MISS with release; the helper
publishes only after an acquire load returns MATCH, so it can never publish from PENDING.

**Attachment handoff (round-12 finding 1).** The job's prediction field is one atomic pointer, initially null; the helper attaches the finished block with a compare-exchange (null -> block, release) and the worker reads it once at its send start with an acquire load. If the worker reads null (the helper has not finished the previous scan yet) the pair is a MISS with reason "late prediction" (counted, included in the 60% limit), and the helper, whose later compare-exchange then fails, drops the block back to the pool and re-anchors from `realCode`. Nothing waits. Ownership: a block starts with refcount 1 (the helper). Before the compare-exchange the helper adds 1 (the job's reference); if the exchange fails it subtracts that 1 and then its own, returning the block to the pool. After a successful exchange the job object owns its reference until the job is freed, so the worker (which holds the job, itself refcounted) never needs its own reference to the block and cannot see it recycled; the helper drops its own reference when it has finished using the block.

**Early prediction (round-14 finding 1).** When the helper finishes scan(s) before job s+1 exists, it stores the block (tagged s) in a one-element atomic `pendingPred` slot instead. Both sides use publish-then-check so neither order loses it: the game thread, in push(j), first makes j visible as `latestJob`, then exchanges `pendingPred` out and, if the block's seq == j.seq - 1, does the compare-exchange attach (a mismatching block goes back to the pool); the helper, after storing into `pendingPred`, re-reads `latestJob` and, if a job with seq == s+1 is visible, exchanges `pendingPred` out and attaches the same way. Whoever's exchange returns the block owns it; the other sees null. The worker therefore finds the prediction attached unless the helper truly finished after the worker started that send (the counted "late prediction" miss).

**Early prediction, rules added (round-15).** A push takes `pendingPred` only if the block's seq == j.seq - 1 (peek first, then exchange and re-check; a block that does not match is put back, never discarded by a later push; only the helper's next scan replaces it, and then the older block returns to the pool). Job lifetime: `latestJob` is a refcounted pointer, so the helper takes a reference when it reads it and drops it after the attach attempt; a job freed by the worker meanwhile stays valid until then and the attach just fails harmlessly (the block goes back to the pool). These two points are protocol details that the offline threaded test with planted faults (step 0b) must exercise, and any change to them in `WorkerSync` needs the Opus plus Codex review already required.

**Prediction block lifetime (round-10 finding 1).** A prediction block is never reused in place: the helper makes a fresh block per scan (from a small pool) and attaches a reference to it to job s+1 (the same refcounted job object that holds the byte buffer; the job pointer is the only thing the worker loads). The block returns to the pool only when the last reference to that job is dropped (after the worker's memcmp and the helper's finish), so neither side can see it change or vanish; the pool is bounded and, when empty, the helper skips the prediction for that job (counted "no pred block", handled as an unpredicted job below).

**Re-anchoring after a MISS or a gap (round-8 findings 1-3).** `realCode` is a per-job block, written once by the worker before
the release store of MISS and never again; the prediction is a different block, so the worker's write cannot race the helper's
scan from the prediction, and the helper reads `realCode` only after an acquire load shows MISS (the scan of that job keeps
running from the prediction and its result is discarded). The helper keeps its own chain pointer `chainSeq` = seq of the scan
whose final code it holds. A prediction is usable for job j only if `chainSeq == j.seq - 1`. After a MISS on job s the helper does
a re-anchor scan: it re-runs scanSend(s) from `realCode(s)` (real start state of s), which yields the real final code after s, sets
`chainSeq = s`, and the result is used only as the code predictor (not published as a candidate for s, which was dropped). If
job s+1 is already claimed with a stale prediction it is dropped by the worker's `pred.seq` check and re-anchored the same way.
After a displacement gap (job j claimed with `chainSeq != j.seq - 1`) the helper marks j "unpredicted": it publishes nothing
for j, waits for the worker's `realCode(j)` (available at j's send start, stored with a separate NONE-prediction MISS), and
re-anchors from it, so processing resumes with the next job; nothing ever blocks the worker, and the dropped pairs are counted
("prediction miss", "gap re-anchor") and included in the 60% limit.

| # | candidate | saves in the window | needs / available when | stale / invalid? | memory | verification |
|---|---|---|---|---|---|---|
| C1 | **Scan N+1 at push time** with a *predicted* micro-memory: the code memory at the start of N+1's send equals the code after N's scan (scanSend already applies the send's MPG uploads to a private copy) | the whole scan(N+1) + computeWorld: est. 2-3 of the 3.8 ms average (hidden fully when live send time >= scan time); ~13 ms spikes only if the live send is shorter | N+1's bytes at push (game thread queues them; the helper reads the const buffer); predicted code = final copy from scan(N); the worker, at N+1's send start, compares the real 16 KB micro memory with the prediction by full memcmp (cost ~2 us, replaces today's 16 KB copy) | yes: any change of micro memory outside the sends (EE write to VU1 code memory, a send that was skipped/held, a failed previous scan) | 16 KB code copy | prediction hit rate logged; a mismatch drops this pair (see the lifecycle below); the staged scan must equal a fresh scan at the worker start field for field on every frame of a capture set (offline) and the 20 dumped live frames |
| C2 | **Keep scan(N) as the B side** (parts, world, centroid, labels) from the previous frame, never re-scanned | scan(N) is already off the critical path in the plan; this makes it explicit and removes any rescan | N's scan, done one frame earlier | no: immutable; invalid only if N was held | 2 SendScans: ~3k parts x ~0.45 KB = ~1.3 MB each, 2.6 MB | cached scan == fresh scan of N's bytes (bitwise, offline) |
| C3 | **Build the partner grid while scanning N+1** (insert each completed part into the grid/bySig maps as the scan produces it) | the map build of pairParts (est. 0.5-1 ms per 3k parts: ~6k hash-map inserts with vector nodes) | N+1's parts (only; no N data) | no: the grid is a function of N+1's parts alone; rebuilt if C1's prediction fails | grid ~0.5 MB | pair result with the pre-built grid == pairParts(a, b) for every frame of the capture set (the probe loop stays in the window: it needs both frames) |
| C4 | **Per-frame polar factors per unique matrix** (rotation quaternion, stretch, sign, valid flag) computed in the scan stage, deduplicated by the 64-byte key; the blend at t becomes slerp + lerp + mul only | 2 polar decompositions + top3 per unique blended matrix at t=0.5: est. 1-2 ms of the patch step (to be measured on a captured frame; the cost of polar() is unknown to me) | each frame's own matrices (N and N+1 separately) | no: pure function of the matrix bytes; blendMatrix semantics unchanged (sign mismatch -> keep B) | ~56 B + 64 B key per unique matrix, ~0.5 MB per frame | cached-factor blend == blendMatrix bitwise (float compare of the 16 outputs) over all matrices of the capture set; same patched bytes as today |
| C5 | **Patch in place on the candidate's own bytes** (cand.bytes is already a private copy made by the capture) with an undo log of (offset, original 64 B) for the t=0 identity samples | the 4.7 MB copy of N's bytes that "copy of N's bytes" implies: est. 0.5-1 ms (memcpy at 5-10 GB/s) | N's candidate bytes; the patch list is computed after pairing | explicit buffer states, one writer at a time: FREE -> HELPER (helper patches; the worker never touches it) -> PUBLISHED -> REPLAYING (worker reads) -> UNDO (the WORKER, after its replay returned, applies the undo log, and only when a t=0 sample is due; the helper never undoes) -> FREE. The next candidate always uses the other of two slots, and a slot is not FREE (so not patchable and not replayable) until its UNDO finished; if neither slot is FREE the frame is dropped and counted (this CAN happen: the worker may hold one slot in REPLAYING/UNDO while an earlier candidate it has not claimed yet occupies the
other; a published-but-unclaimed candidate is then displaced by the helper only when the helper is ready to publish a NEWER
one, so a helper that needs a slot before it has a result finds none free and drops that frame: counted "no free slot", reported,
and included in the 60% completion limit).
Claim and displacement are mutually exclusive: whichever exchange on the mailbox returns the pointer owns that slot, the other
sees nullptr; a slot is only ever made FREE by its owner (the worker after UNDO, or the helper after displacement, and the helper first applies the undo log it wrote itself for that displaced candidate, so a freed slot always holds the original bytes and a later undo log never records patched data), and the helper
only patches slots it took from FREE. Transitions are atomic stores/CAS; a state not owned is never written | ~4k x 80 B = 320 KB log, 2 candidate slots of ~4.7 MB (the capture slot swap of R2-2 already holds two) | patched bytes == today's patched copy (memcmp); after undo == original (memcmp); state-machine test with forced overlap of helper patching and worker replay/undo |
| C6 | **Reuse containers across frames** (SendScan vectors reserved from the last frame's counts, hash maps cleared not freed, byBytes/grid storage kept in the helper) | allocations: est. 0.2-0.5 ms | none | no | the high-water size, ~2-3 MB | identical outputs; allocation counter drops (log) |
| rejected | cache blendCamera/inv4 per frame | 2 inversions per frame, microseconds | | | | not worth the code |
| rejected | change the pairing direction (grid over N, probe with N+1 as parts stream in) | would hide the probe too, but the rule is not symmetric (nearest/second ratio, claimed twice) so it needs the stage-4 pairing quality re-measured | | | | out of R2: a later experiment if the window stays too long |

Stays in the window (depends on both frames or the final bytes): the probe loop of pairParts (N's parts against N+1's grid),
the claim/ambiguity resolution, blendCamera, the matrix lookups and writes of patchSend, the camera/VP-first writes, the publish.
Estimated remaining window per frame: ~1-2 ms average (est.; probe + writes + publish) instead of ~4-5 (scan+pair+patch),
against a budget of up to ~16 ms to the middle vsync. This is the average over frames that get a candidate. Frames with a
prediction miss, a helper-behind drop, no free slot or a late mailbox notice get NO candidate for that pair (the middle vsync
repeats N, as today); their rates are reported and enter the 60% completion limit, so the estimate is not a guaranteed window.
A spike is only hidden if the live send is at least as long as the scan; that is NOT assumed: the 13 ms spikes may stay exposed
and are reported. Nothing here is a claim until step 0 (per-stage times AND the end-to-end window with the helper running
concurrently with live sends, since memory and cache contention is unmeasured).

Never block the worker or game thread (R2 requirement; round-1 findings 2/3): the helper owns or co-owns every buffer it reads.
Hand-off game thread -> helper: a one-element mailbox with exclusive ownership by atomic exchange. The game thread does
`old = slot.exchange(newJob)`; the helper claims with `job = slot.exchange(nullptr)`. Exactly one side owns a job at any time. If
`old != nullptr` the helper had not taken it yet: the game thread releases its reference (the buffer returns to the recycle pool
when the worker's reference is gone too; the pool has its own short mutex) and counts "helper behind"; the dropped send breaks
the sequence, so the pair for it is dropped by the seq rule. Nothing is ever queued behind a wait. Publishing helper -> worker: the candidate is
placed in a one-element atomic mailbox: `old = mailbox.exchange(cand)`; if `old != nullptr` it was never consumed, so the helper
sets that slot FREE (it was PUBLISHED, not REPLAYING) and counts "candidate displaced"; the worker claims with
`cand = mailbox.exchange(nullptr)` and only then sets REPLAYING, so a slot is never freed under a replay and never leaked. The
helper then asks the worker to look with a `try_lock` on the
sync mutex + notify, and if the try fails it simply leaves it: the worker re-reads the mailbox at its next wake-up (any push or
event), so the candidate may arrive late (counted, treated as late/held) but nobody waits for the helper, and the
helper never holds the sync mutex while doing real work. A failed `try_lock` must not strand a candidate: while the helper
has a job in flight or a candidate unclaimed (an atomic counter the helper maintains), the idle worker waits with a bounded
timeout (<= 1 ms) instead of indefinitely, so it re-reads the mailbox within 1 ms with no notification needed; with the
counter at 0 the wait is untimed as today (no extra wake-ups in the feature-off or idle case). (Today's `publishCandidate` takes the mutex normally; this keeps
the same wake-up semantics in WorkerSync for the worker side, so the change to `WorkerSync` is a new mailbox predicate:
**Opus + Codex review + threaded test with mutants**, per the plan.) One helper thread; its start is deferred if the previous
candidate is unreplayed (counted as held). **Eligibility at claim time (round-5 finding 3):** a candidate carries `seq` of N and
N+1; when the worker claims it, it replays only if no newer send than N+1 has been pushed (latest pushed `seq` == seq(N+1)),
else it is dropped as stale (counted) and its slot freed by the worker (UNDO if a sample was due, then FREE). Whether the result
is early enough for the middle vsync is NOT decided by the worker in R2: R2 measures lateness (replay end vs the middle vsync,
the frame log); the real gate that drops a late in-between is the R3 present gate.

Order of work (when approved): 0. offline microbenchmark on captured sends of the stage-4 data (scan, computeWorld, pair build,
pair probe, patch, blendMatrix, memcpy) -> a measured split and real estimates, no game run; 1. staged helper with C1+C2+C5+C6
(simple, high value, bit-exact checks); 2. C3 and C4 only if step 0 shows they pay (> ~0.5 ms each).
Correctness gate for every candidate: staged output bit-identical to the monolithic stage-4 functions on every frame of the
capture set (this shows equivalence on that data, not on unseen input or races), plus targeted planted faults, each of which
must FAIL the test or be dropped safely without blocking: a stale code prediction (micro memory changed by an EE write or an
MPG-only send), a skipped / duplicated / reordered send (sequence mismatch), a buffer reused or mutated while the helper reads,
a candidate patched while the worker replays or undoes it (state-machine overlap), a failed `try_lock` publish (late notice, no
wait), helper behind (drop); and the threaded test with a helper thread and mutants (Opus/Codex per the plan).

## Review status (2026-12-06)
Sixteen Codex rounds. Rounds 1-15 each produced concrete findings, all fixed in the text above. Round 16 still lists three
protocol points, NOT yet written into the design: (1) the worker must always supply `realCode` and a ready flag at send start,
also for jobs with no attached prediction; (2) the claim-time staleness check needs an atomic cutoff against later pushes (make
the claim and the replay start one decision under the mailbox exchange, or re-check at replay start); (3) claim and slot-state
change (PUBLISHED -> REPLAYING) must be one atomic step so the helper cannot undo a slot the worker has claimed (a CAS on the
slot state, not on the mailbox alone). These are lock-free protocol details; they belong to the implementation step with the
threaded planted-fault test and the Opus plus Codex review that any `WorkerSync` change requires. The design's contracts and the
time estimates are unaffected. The estimates remain unproven until the offline microbenchmark (step 0).

## Step 0 result (2026-12-06, offline, no game run, nothing built into the exe)
Tool `work/stage5/step0/step0_bench.cpp` (links `app/fig_interp.cpp`; reads 61 consecutive frames of `work/figcap/live.log.bin` from
frame 200, the Chang Ban Po formation view; 3,068 parts per frame; B = N, A = N+1; one warm-up pass discarded). Raw output in
`work/stage5/step0/plain.txt` and `contend.txt` (a second thread scanning and copying sends concurrently, imitating the helper).
Single process, one frame range, one scene, 60 frames: a first measurement, not a replacement for the end-to-end run.

| stage | mean (us) | p95 | contended mean / p95 |
|---|---|---|---|
| copy of N's 5.7 MB bytes | 1,189 | 1,330 | 1,141 / 1,321 |
| scanSend(N+1) | 2,151 | 2,406 | 1,748 / 2,319 |
| computeWorld loop | 51 | 63 | 88 / 174 |
| grid + bySig build (own re-implementation of the inserts) | 494 | 605 | 492 / 678 |
| pairParts total (build + probe) | 2,386 | 2,666 | 2,514 / 3,203 |
| patchSend (blend + writes, no copy) | 1,691 | 1,852 | 1,816 / 2,174 |
| blendMatrix on every paired matrix, no dedup (5,402 calls) | 4,015 | 4,219 | 4,123 / 4,648 |

Reading it: today's per-frame path after N+1 arrives is copy + scan + world + pair + patch = ~7.5 ms (the live stage-4
number 3.8 ms covered scan + world + pair only; here 4.6 ms, same order). The probe is pairParts minus the grid build = ~1.9 ms,
larger than I assumed (est. was inside 0.5-1 ms for the map plus an unmeasured probe). Contention from a concurrent scanner
raised pair and patch p95 by 15-20% and did not slow the scan itself.
Measured savings if moved out of the window: C1 (scan + world) 2.2 ms, C5 (copy) 1.2 ms, C3 (grid build) 0.5 ms = ~3.9 ms of
7.5. C4 (polar factors) is bounded above by patchSend's 1.7 ms, probably well under it (the patch already shares results per
matrix; no-dedup blending of all matrices costs 4.0 ms, i.e. ~0.74 us each); it is NOT measured and stays optional (the SOP bar is
~0.5 ms; not shown). C6 (allocations) was not measured separately.
Remaining window with C1+C3+C5: ~3.6 ms (probe 1.9 + patch 1.7), not the 1-2 ms estimated above; with a C4 saving of up to
~0.8 ms, ~2.8 ms. Both are far below the ~16 ms to the middle vsync, but the old estimate was optimistic and is replaced
by these numbers.
Opportunity noted under the new SOP rule (hypothesis, not measured): the probe (1.9 ms) is now the largest piece left. It does
27 hash lookups per part. Trying the previous pairing's partner index (or the same slot index) first and validating it with
the same distance/ratio rule could skip most lookups, but it changes the lookup order, so it needs the stage-4 pairing
equivalence test (identical pairs on all frames) before it is worth keeping. Verification: pair vectors equal to today's on the
capture set; probe time by this tool.

## Implementation decision (2026-12-06, before coding; user: "Yes, implement")
Opportunity found while planning the code (new SOP rule; routine mechanism choice, recorded here because it replaces C1's
mechanism): the worker already holds the real 16 KB micro memory at the start of every send, so the helper can be given
that copy with the job and scan N+1 from the REAL code, from the moment the worker starts the send (it overlaps the live send
exactly as a push-time scan would). That removes the prediction block, MATCH/MISS handshake, `realCode`, `pendingPred`,
`chainSeq`, re-anchoring and the prediction lifetime rules: all of rounds 3-15's protocol and the round-16 point 1 vanish,
because nothing is predicted. Cost: the scan starts when the worker starts the send instead of at push (equal when the
worker is idle; the worker is never made to wait either way). Likewise C5 becomes "pre-copy N's bytes into the helper's own
patch slot while idle, patch that copy": no in-place patching, no undo log, no UNDO state, no displacement undo (round-9
finding gone), and the worker's pristine candidate bytes stay untouched for the t=0 identity samples.
Protocol that remains (all in a new file `app/fig_helper.h/.cpp`, `WorkerSync` and the runtime headers untouched):
- capture buffers are shared (`shared_ptr<vector<uint8_t>>`, recycled through a lock-free return stack); the helper holds a
  reference to N's capture buffer, so the worker can never recycle it under the helper;
- worker -> helper: one-element atomic job mailbox (exchange; a displaced job is dropped and counted, which breaks the chain
  for one pair, counted "gap"); helper wake by atomic notify (never blocks the sender);
- helper -> worker: one-element atomic result mailbox of raw `Result*` (the helper's exchange frees a displaced unclaimed
  result; the worker's exchange(nullptr) takes ownership); `Result.source` is the capture buffer the patch copy was made from,
  so the worker proves the result belongs to its candidate by pointer equality with the candidate's buffer, not by seq alone;
- a pair (N, N+1) exists only if the two jobs have consecutive seq (the worker counts every send incl. refused ones);
- the worker claims at replay start, never waits; a missing or non-matching result is counted ("late" / "stale"), the replay
  proceeds as today. In this step the claimed bytes are not yet replayed (R2-4); the claim measures and checks.
Deferred (below the SOP's ~0.5 ms bar or needs a scan callback): C3 grid-during-scan (0.49 ms measured), C4 (unmeasured), C6.
Verification: offline test (`work/stage5/r2/test_helper.cpp`) feeds captured frames through the real `Helper` and requires
every patched buffer equal to the monolithic scanSend/pairParts/patchSend result, with planted faults (wrong code snapshot,
pairing across a seq gap, patching the shared original instead of a copy) that must FAIL; a threaded stress with a slow
consumer for the mailboxes (no pair across a gap, no use after release, drops counted).
