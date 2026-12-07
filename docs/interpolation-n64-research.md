# How the N64 recompilations draw 60 fps pictures, and what Kessen II can take from them

Research only, 2026-12-05. Nothing was built, run, captured or committed. The four sources were shallow-cloned into the
session scratchpad and read there; nothing from them is copied into this project.
Method: three Sonnet subagents read the sources, and I spot-checked the claims marked **(checked)** in the clones.
Line numbers came from the subagents. Where I did not check them, treat them as close pointers, not exact lines.

Pinned commits (all links below use them):

| project | repo | commit | licence (read from the file) | AI-contribution rule |
|---|---|---|---|---|
| RT64 | rt64/rt64 | `d9817c68ffd7328cd0af383af124971489366e18` | `LICENSE`: plain MIT, "Copyright (c) 2024 RT64 Contributors" **(checked)** | CONTRIBUTING.md bans AI-written contributions |
| Majora's Mask Recompiled | Zelda64Recomp/Zelda64Recomp | `b65c482ed672258eb684ab94a4e8c8aa662615ee` | `COPYING`: unmodified GPL v3 (no LICENSE file) | CONTRIBUTING.md and README ban any GenAI use **(checked)** |
| OoT recompiled (unofficial) | AsadSi/ocarina-of-time-recomp | `82f81ce7378ab85184b79c07e2e7dcac732d5026` | `COPYING`: GPL v3 | upstream's ban copied in; the fork itself says it was written with Claude |
| Conker's Bad Fur Day Recompiled | sciaschi/CBFD-Recompiled | `d5818e0fcd23803ad0fac6a46e439c5da3255696` | `LICENSE`: MIT, "Copyright (c) 2026 Sean Ciaschi" **(checked)** | AI-assisted PRs allowed if declared |

Consequences:
- RT64 and Conker are MIT, so ideas and code may be reused with credit. Even so, write our own code: our pipeline is
  not RT64's.
- The two Zelda projects are GPL v3, the same as ours. Their authors refuse AI work, so use them for ideas only and send
  them nothing.
- Send no PRs or issues to any of the four.
- RT64's and Zelda64Recomp's CONTRIBUTING files contain a paragraph addressed to AI agents (asking them to discourage
  the user). It was read as file content and not acted on.

There is **no official OoT recompilation**: the Zelda64Recomp org has only the MM repo, and its README says "soon".
The OoT project studied is an unofficial fork with 1 star that ports MM's patches. It is useful only as a second
example of the same method. Ship of Harkinian is a decomp port, not a recompilation, and was not studied.

## 1. The common core: RT64 re-runs the transform with blended matrices

RT64 does not blend finished pictures or screen-space vertices.
- It records each game frame's display-list work: vertices in model space, the world, view and projection matrices, and
  tile, look-at and lighting state. It does this through its RSP HLE.
- For each display frame it pairs this frame's matrices with last frame's, blends them, and re-runs its own GPU version
  of the RSP vertex transform (`RSPWorldCS.hlsl`, `RSPProcessCS.hlsl`), then rasterises.
- Interpolation therefore happens **before** the original transform pipeline. Lighting, fog, texture generation and
  perspective all come out consistent, because they are computed fresh from the blended matrices.

Key facts, with links (B = `https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/`):

- **Identity, explicit path.** Games emit the extended display-list command `G_EX_MATRIXGROUP_V1` (pushed by
  `gEXMatrixGroup*`, popped by `G_EX_POPMATRIXGROUP_V1`).
  - Its fields are a 32-bit ID, push and proj bits, a mode (SIMPLE or DECOMPOSE), and 2-bit SKIP/INTERPOLATE/AUTO flags
    for each of pos, rot, scale, skew, persp, vert, tile, texcoord and lookat. Also an order (LINEAR or AUTO), an edit
    flag and an aspect field.
  - Sources: [include/rt64_extended_gbi.h#L94-L99, L318-L333, L377](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/include/rt64_extended_gbi.h#L318-L333) and
    [src/hle/rt64_transform_group.h#L11-L27](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_transform_group.h#L11-L27).
  - Equal IDs are matched in submission order ([src/hle/rt64_game_frame.cpp#L299-L320, L813-L828](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_game_frame.cpp#L299-L320)).
  - The ID `G_EX_ID_IGNORE` (0) is never matched.
- **Identity, automatic path** (used for untagged draws; the README calls it "highly experimental"):
  - Scenes (projection pairs) are matched greedily by the summed difference of their view and projection matrices.
  - Within a scene, draw calls are bucketed by a hash of combiner, other-mode, geometry mode, triangle count and
    matrix-ID hash.
  - Candidate matrix pairs are scored by three terms:
    - the distance between the previous position plus its tracked velocity and the current position;
    - the turn between them (the sum of 1 minus the dot product of the basis axes);
    - the screen distance of the origin.
  - Mirror flips (determinant sign change) are rejected. Pairs are taken greedily, best first.
  - Sources: [rt64_game_frame.cpp#L219-L253, L331-L375, L508-L612, L787-L845](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_game_frame.cpp#L508-L612).
- **What is blended.**
  - World matrices go through `RigidBody::lerp`: decomposed into translation, quaternion rotation (slerp, shortest
    arc), scale, skew and perspective, blended, then recomposed ([src/common/rt64_math.cpp#L430-L491](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/common/rt64_math.cpp#L430-L491),
    [src/hle/rt64_rigid_body.cpp#L100-L137](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_rigid_body.cpp#L100-L137)).
  - In upstream, view matrices also go through the rigid-body blend. Projections use a plain element blend, and only
    when the view's translation or rotation was blended ([src/render/rt64_projection_processor.cpp#L119-L136](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/render/rt64_projection_processor.cpp#L119-L136)) **(checked)**.
  - Tile scroll and look-at vectors are blended.
  - Optional per-vertex position and texcoord velocity is applied as `pos - vel*(1-w)`, but only when the vertex counts
    match ([rt64_game_frame.cpp#L730-L785](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_game_frame.cpp#L730-L785), [src/shaders/RSPProcessCS.hlsl#L66](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/shaders/RSPProcessCS.hlsl#L66)).
- **Camera versus objects.** The view-projection is its own group (the proj bit) and is blended on its own. The shader
  computes `viewProj * world * pos`, so camera and object motion never mix and need no separating.
- **Unmatched or changed.**
  - An unmatched transform is drawn at its current pose, unblended ([src/render/rt64_transform_processor.cpp#L40-L58](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/render/rt64_transform_processor.cpp#L40-L58)) **(checked)**.
  - A draw with a different triangle count, hash or matrix count does not match.
  - A vertex-count change turns off vertex blending for that draw.
- **Clipping, depth, texture coordinates.**
  - `RSPProcessCS` divides by w to get N64 screen coordinates, but keeps w.
  - `RasterVS.hlsl` multiplies x, y and z by w again and hands **homogeneous clip coordinates** to the host GPU
    ([src/shaders/RasterVS.hlsl#L14-L37](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/shaders/RasterVS.hlsl#L14-L37)) **(checked)**.
  - So clipping, perspective-correct texture coordinates and depth are done by the PC's rasteriser, which has no
    fixed integer screen range. The only special case is a hack for w == 0 ([RSPProcessCS.hlsl#L121-L124](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/shaders/RSPProcessCS.hlsl#L121-L124)) **(checked)**.
- **Safeguards.**
  - Translation in AUTO mode snaps instead of blending when speed exceeds 5 units and also exceeds 10 times last
    frame's speed. Both constants are hard-coded with "make configurable" TODOs ([rt64_rigid_body.cpp#L19-L36](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_rigid_body.cpp#L19-L36)) **(checked)**.
  - Rotation in AUTO mode always blends (a FIXME).
  - Wrapped tile scrolls and large tile jumps are not blended.
  - There is a per-frame `skipInterpolation()` in the present queue.
  - Upstream has **no camera-cut detector**: games must send SKIP flags themselves.
- **Pacing.** RT64 is given the game's rate (`gEXSetRefreshRate`). Each game frame yields
  `(logicalTicks - displayTicks) / viRate` display frames, weighted from previous to current; the last one has weight 1.
  - The picture is therefore about one game frame late (inferred from the weighting).
  - Display frames are dropped when rendering falls behind.
  - Source: [src/hle/rt64_workload_queue.cpp#L989-L1100](https://github.com/rt64/rt64/blob/d9817c68ffd7328cd0af383af124971489366e18/src/hle/rt64_workload_queue.cpp#L989-L1100).

## 2. Majora's Mask Recompiled: hand-tagged IDs, around 11,600 lines of patches

The game logic is unchanged. C patches compiled into the recompilation wrap every draw that should move smoothly in a
matrix group with a stable ID. Read in code (Z = `https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/`):

- **IDs** ([patches/transform_ids.h](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/transform_ids.h)):
  - fixed ranges for the camera, UI pieces, skybox, particles (0x200 + pool slot), stars and effects;
  - actors: `spawn_index * 512 + 0x1000000` ([patches/actor_data.c#L51-L55](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/actor_data.c#L51-L55)) **(checked)**.
  - `spawn_index` comes from a counter in the native runtime that is reset per scene, so a despawned actor's ID is
    never reused ([src/game/recomp_actor_api.cpp#L45-L60, L148](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/src/game/recomp_actor_api.cpp#L148)).
  - A new actor has no partner and is drawn unblended on its first frame.
- **Skeletons.** Each limb gets ID + limb index; the post-limb draw gets + 256. Rigid limbs use decomposed mode, skinned
  limbs use per-vertex mode ([patches/actor_transform_tagging.c#L232-L290](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/actor_transform_tagging.c#L232-L290)).
  Actors that write a single matrix are tagged afterwards by scanning the commands they emitted (L1310-L1350).
- **Camera cuts** are a heuristic: `should_interpolate_perspective` predicts eye and look-at from last frame's velocity
  ([patches/camera_transform_tagging.c#L150-L215](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/camera_transform_tagging.c#L150-L215)) **(checked: the predictor)**.
  - Thresholds "picked via testing": interpolate when the velocity difference is at most 3 and both errors are at most
    100 (or one error at most 10 and the other at most 300).
  - Skip when the velocity difference exceeds 50, the look-at error exceeds 50 or the eye error exceeds 300.
  - On a cut, the camera group is emitted with SKIP components.
  - Hand-made lists force interpolation on (boss fight, targeting, some rooms, menus) or force a skip (one cutscene frame
    where the camera teleports a tiny distance).
- **Per-object opt-out.** A per-actor "skip this frame" bit is set on cutscene teleports (a cue that starts far away)
  and on some animation changes ([patches/actor_transform_tagging.c#L1425-L1437](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/actor_transform_tagging.c#L1425-L1437),
  [patches/cutscene_patches.c#L15-L35](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/cutscene_patches.c#L15-L35)).
- **Followers of the camera skip.**
  - The skybox switches to SkipAll on a camera cut.
  - Billboards: 1,023 lines track billboard matrices through the matrix-stack functions and edit them to skip rotation
    on a cut ([patches/billboard_tagging.c](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/billboard_tagging.c)).
  - Particles: SkipAll on the first frame after their pool slot is reset ([patches/particle_transform_tagging.c#L12-L100](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/particle_transform_tagging.c#L12-L100)).
  - Stars and some 2D overlays are redrawn as 3D quads so they can be tagged.
- **Culling.** Frustum culling of actors is turned off, so actors at the screen edge still exist in both frames
  ([patches/culling.c](https://github.com/Zelda64Recomp/Zelda64Recomp/blob/b65c482ed672258eb684ab94a4e8c8aa662615ee/patches/culling.c)).
- **Effort.** About 11,600 lines of interpolation patches, 109 tag sites, more than half of all patch code.

OoT (unofficial fork, O = `https://github.com/AsadSi/ocarina-of-time-recomp/blob/82f81ce7378ab85184b79c07e2e7dcac732d5026/`):
- the same design, ported from MM;
- an actor registry with a counter that never repeats (the comment says the game reuses actor addresses)
  ([patches/actor_tagging.c#L18-L73](https://github.com/AsadSi/ocarina-of-time-recomp/blob/82f81ce7378ab85184b79c07e2e7dcac732d5026/patches/actor_tagging.c#L18-L73));
- MM's camera predictor and thresholds copied ([patches/camera_tagging.c#L41-L130](https://github.com/AsadSi/ocarina-of-time-recomp/blob/82f81ce7378ab85184b79c07e2e7dcac732d5026/patches/camera_tagging.c#L41-L130));
- particles by slot with a reset flag;
- the text box and letterbox redrawn as tagged quads, because RT64 cannot blend 2D rectangles ([patches/ui_tagging.c#L16-L20](https://github.com/AsadSi/ocarina-of-time-recomp/blob/82f81ce7378ab85184b79c07e2e7dcac732d5026/patches/ui_tagging.c#L16-L20));
- game rate declared with `gEXSetRefreshRate(50/updateRate)` ([patches/frame_setup.c#L59-L80](https://github.com/AsadSi/ocarina-of-time-recomp/blob/82f81ce7378ab85184b79c07e2e7dcac732d5026/patches/frame_setup.c#L59-L80)).

## 3. Conker: no decomp, so tags come from hooks on the draw function, and RT64 is patched

C = `https://github.com/sciaschi/CBFD-Recompiled/blob/d5818e0fcd23803ad0fac6a46e439c5da3255696/`. This is the closest
case to ours: a binary with no source.
- **Tagging by recompiler hook.** Hooks on the per-object draw function and the shadow draw ([conker.toml#L536-L560](https://github.com/sciaschi/CBFD-Recompiled/blob/d5818e0fcd23803ad0fac6a46e439c5da3255696/conker.toml#L536-L560))
  write raw RT64 MatrixGroup and PopMatrixGroup words into the display list ([host/src/interpolation.cpp#L46-L172](https://github.com/sciaschi/CBFD-Recompiled/blob/d5818e0fcd23803ad0fac6a46e439c5da3255696/host/src/interpolation.cpp#L46-L172)).
  - IDs: `0x43000000 | kind<<16 | objectIndex` for objects and `0x53480000 | index` for shadows **(checked)**. Kind and
    index are taken from the hooked function's arguments.
  - There is no spawn counter, so reuse of an object index is not handled.
  - Display lists are enlarged to make room for the tags.
- **Why it was needed** ([recomp/README.md#L430-L470](https://github.com/sciaschi/CBFD-Recompiled/blob/d5818e0fcd23803ad0fac6a46e439c5da3255696/recomp/README.md#L430-L470), **checked**): RT64's automatic pairing
  "from draw calls that look alike" paired Conker's parts at random. The game batches triangles differently from frame to
  frame, so models vibrated and came apart.
- **Conker's own RT64 patch** (`recomp/rt64.patch`, about 4,100 lines, MIT like RT64):
  - **`GameFrame::alignTransforms`**: when a group has a different number of matrices than last frame (meshes drawn in
    chunks, one bone per chunk, cut differently as the animation changes), each matrix is paired with last frame's
    nearest one (position moved on by velocity, plus the turn). Several may share one partner, and their vertices are
    not blended (issue #76).
  - A change of direction alone no longer counts as a teleport: snapping on swing reversals made models shake.
  - The camera is blended as a camera (the inverse of the view matrix), not as a view matrix, which keeps the
    in-between camera on its path. Upstream blends the view matrix.
  - **`RigidBody::updateCameraCut`**: a cut is a move over 150 units or a turn over 50 degrees in one game frame, and at
    least 4 times the previous frame's motion. Cuts are not blended. Without this, cutscene shot changes showed the
    camera partway between shots, inside scenery (issue #59).
  - Vertex motion is blended only under 64 units per frame.
  - Frames that draw the game's motion blur pause interpolation through `RT64::setInterpolationPaused` (issue #77).
  - Split-screen views are kept as separate scenes, paired by scissor.

None of the three runs game logic faster. All of them draw in-between pictures from the game's own 20 or 30 fps frames.

## 4. Comparison

| | RT64 (no tags) | MM / OoT | Conker | Kessen II today (camera-only, GS records) |
|---|---|---|---|---|
| Camera | view-proj group blended (rigid body); no cut test | tagged camera; velocity-predictor cut test with hand lists | blended as camera inverse; 150 units / 50 deg / 4x cut test | 4x4 map fitted from ground texture; game camera block found in RAM (VU1 address 0) |
| Object identity | hash of draw state + nearest matrix | stable IDs: spawn counter + limb index | hook gives object index + kind; nearest-matrix fallback when counts change | none (camera-only holds objects at frame N) |
| Geometry | model-space vertices re-transformed with blended matrices | same | same | final GS vertices moved by a screen-space map |
| Clipping, depth, UV | host GPU clips homogeneous output; perspective-correct by construction | same | same | GS 12.4 fixed-point screen coordinates; moved vertices leave 0-4096 (the w1 failure) |
| Animation | per-matrix decomposed blend; vertex blend only on equal counts | per-limb decomposed blend; skinned limbs by vertex | per-bone blend, nearest fallback; no vertex blend on count change | earlier per-vertex figure pairing: 30 Hz back-and-forth; now held |
| Unmatched / new | drawn at current pose | drawn at current pose; SkipAll on spawn and particle reset | same; shadows returning after a gap dropped for a frame | held at frame N |
| Effort | built into renderer | ~11,600 lines of game patches | hooks + 4,100-line RT64 patch | offline Python so far |

## 5. The research questions answered

1. **Identity across frames.** Primarily explicit IDs chosen by people who know the game (MM, OoT) or taken from the
   game's own draw-function arguments (Conker). RT64's automatic fallback (state hash plus nearest matrix) is officially
   experimental, and Conker documents it failing on real models.
2. **What is blended.** Matrices: world, view and projection, decomposed with slerp for world and view. Vertices only as
   an opt-in velocity with equal vertex counts. Plus tile scroll and look-at. A mix, but matrices first.
3. **Camera versus objects.** Not inferred from motion: the camera is a separate matrix in the pipeline (view-proj
   versus world), so the two are separate by construction.
4. **Appear, disappear, topology.** Unmatched draws are drawn at their current pose. New objects and reset particle
   slots get SkipAll. A matrix-count change gets the nearest-matrix fallback (Conker), with vertex blending off.
5. **Projection, clipping, depth, UV.** Re-done from blended matrices, then clipped by the host GPU in homogeneous
   space. Nothing is ever clipped in integer screen space.
6. **Before or after the transform.** Before: model space plus matrices, transform re-run.
7. **Safeguards.**
   - Explicit SKIP flags per component and per object.
   - Spawn and reset skips.
   - Camera-cut heuristics: velocity prediction (MM) or distance, angle and ratio (Conker).
   - A translation speed-ratio snap.
   - Mirror rejection.
   - Tile-wrap rejection.
   - A per-frame pause for effects that read the previous picture (motion blur).
   - Frustum culling turned off so edge objects exist in both frames.
   - There is **no disocclusion handling**. None is needed: every picture is a real render of the whole scene from
     blended inputs, never a warped image.
8. **N64-specific versus general.**
   - Specific to the N64: display-list opcodes, RSP HLE state capture, TMEM tile fields and the N64 viewport.
   - General:
     - capture renderer inputs, not outputs;
     - blend matrices by decomposition;
     - keep camera and objects as separate transforms;
     - give stable IDs from game-side state (spawn counter + part index);
     - draw unmatched objects at the current pose;
     - test for cuts and spawns;
     - clip in homogeneous space;
     - pace by ticks with frame drops.
9. **What a PS2 port working from GS packets after VU1 can adapt.** Only the safeguards: a camera-cut test, a
   "hold at current pose" policy, a pause for frames with feedback effects, and the snap-on-speed-ratio rule.
   - The core idea (re-run the transform) cannot be done on GS packets: VU1 has already applied the matrices and
     clipped, and the packets keep no model-space positions.
   - Our current route reconstructs the transform from screen data (the fitted 4x4 map). Its 4096 px problem is exactly
     what RT64 avoids by keeping w and letting the host GPU clip.
10. **A better architecture.** Yes, at least for the camera: interpolate at the VU1 input. See section 7, item 1.

## 6. Verified in code versus assumed

**Verified in source (by the subagents; items marked (checked) were also confirmed by me in the clones):**
- RT64 re-runs the vertex transform from model space with blended matrices and hands homogeneous clip coordinates to
  the GPU **(checked)**.
- Unmatched transforms are drawn at the current pose **(checked)**.
- The AUTO translation snap uses 5 / 10 **(checked)**.
- Projection is blended only with the view **(checked)**.
- MM: spawn-counter IDs **(checked)**, the velocity-predictor cut test **(checked)**, the per-limb tags, the per-actor
  skip bit and the particle slot reset.
- Conker: hook-based tags with index-based IDs **(checked)**; `alignTransforms` and `updateCameraCut` exist in its RT64
  patch **(checked)**.
- All licences **(checked)**: RT64 MIT, Conker MIT, MM and OoT GPL v3.

**Assumed or undocumented (not verified):**
- The roughly one-game-frame added latency: inferred from RT64's weighting, not measured.
- RT64 has no 2D-rectangle interpolation: not exhaustively searched. OoT's comment says so, and MM and OoT redraw rects
  as quads, which is consistent.
- Where RT64 consumes `G_EX_SETNEARCLIPPING_V1` beyond `setNoN` was not traced.
- MM's scrolling textures: no tile tags found in the patches. Whether RT64 blends them automatically there was not checked.
- Conker's particles, HUD and sky rely on automatic matching: inferred from the absence of tags.
- Conker's "logic stays at 30": inferred from README wording; not traced in code.
- How well any of this looks in motion: the projects' own claims, not seen.

## 7. Ranked techniques for Kessen II

The accepted baseline and the camera-only experiment stay as they are. Each item below names the evidence it would need
first. None is a recommendation to drop current work without that evidence.

1. **Camera-only replay of the VU1 input with a blended camera block (the RT64 core idea, PS2 form).**
   Known from our own notes:
   - each draw list starts with one 21-quadword upload to VU1 address 0 holding the view, view-projection and viewport
     matrices, and both buffered lists (frames N-1 and N) are in RAM;
   - for confirmed batches, screen position = position x slot matrix x the matrix at address 0, with no free values
     (67% of council vertices confirmed).

   Re-sending frame N's VIF/VU1 chain with the address-0 block replaced by a blended camera (rotation by slerp,
   position linear, zoom per frame) would make VU1 itself produce the in-between packets. The game's own clipping, depth,
   texture coordinates and fog would then come out self-consistent, and the 0-4096 problem would disappear by
   construction. It needs no object identity.
   - Feasibility: medium. The replay machinery (microVU, GS hand-over) exists in the port.
   - Unknowns to check first:
     - the chain's lifetime after it is sent (is the buffer intact until the next frame's build?);
     - VU1 data memory and register state that persist between runs;
     - the 33% of batches whose transform layout is unconfirmed (billboards, soldier cut-outs, skinned figures may bake
       the camera into other uploads, and those would then not move);
     - shadow and sky passes with other projections;
     - the cost of a second VU1 pass per display frame.

   Cheapest test, offline in principle: the council trace has inputs and outputs. Re-run one frame's chain with the
   address-0 block of frame N-1 and compare against the real frame N-1 for static scenery. It needs a build, so the
   user's OK.
2. **Explicit cut and spawn safeguards, whatever the renderer.** Port the rules, not the code:
   - a camera-cut test on the game's camera block: Conker's distance + angle + ratio rule is simpler than MM's predictor
     and works on matrices we already read;
   - per-draw "hold at frame N" on spawn, reset or count change;
   - pause interpolation on frames whose effects read the previous picture.

   Feasibility: high, cheap. Limit: thresholds need tuning per game (MM's are "picked via testing" and still need scene
   lists).
3. **Homogeneous clipping for the current GS-record renderer (team meeting 12's choice, now with precedent).** RT64 never
   clips in integer screen space; it keeps w and lets the GPU clip. For us this means one of two things:
   - clip moved triangles against a guard band in (x, y, z, w) before re-emitting GS records;
   - or bypass GS coordinate limits by drawing the moved scenery through the PCSX2 GS's host-GPU path with float
     coordinates.

   The first is what the meeting proposed. The second needs a hook below the GS packet level and is unexplored.
   - Feasibility: medium for the first, unknown for the second.
   - Limit: it keeps the screen-space reconstruction, with its sky-drift, moving-layer and untextured-draw classes.
4. **IDs from game-side state instead of packet matching (MM's and Conker's method).** The node records (654 in battle,
   two matrix copies each, a parent link) are the closest thing to MM's actor + limb. A hook at the code that walks them
   and builds the VU1 list (like Conker's hook on its draw function) could tag each batch with node address + part index
   at the VU1 input, where the label survives.
   - Feasibility: low to medium. The walking code is not found yet (the matrix-writer logger was built and not run).
   - Limits:
     - pooled node records need a spawn serial (OoT's comment: addresses get reused);
     - Kessen's mass soldiers may share pose data (not proven);
     - MM needed about 11,600 lines with full source.
5. **Use the game's two matrix copies as N-1 and N.** If a node's other copy still holds last frame's matrix at draw
   time, the game supplies the pair, as RT64's ID path does. Already on our list as the "sibling-copy check" and not
   checked. Combined with item 1 it would give object motion at the VU1 input.
   - Risks named before: stale or pooled records, both copies written before the draw.
6. **Nearest-matrix fallback when part counts change (Conker's `alignTransforms`).** Only relevant once matrices are
   blended (items 1, 4, 5). It addresses the same "batched differently each frame" problem our figures show.
   - Limit: vertex blending must stay off for those parts.
7. **Not worth adopting:**
   - RT64's automatic draw-hash matching (it failed on Conker and resembles our path-A rule stack);
   - per-vertex velocity blending on figures (RT64 allows it only with equal counts; our 30 Hz back-and-forth came from
     exactly this kind of pairing).

**Answer to question 10:** for camera motion, interpolating at the VU1 input (item 1) is the better architecture by the
evidence of all four projects. They never move finished screen vertices; they re-run the transform. It would also make
the current homogeneous-clipping work unnecessary for the camera case. It is not yet shown to be possible here: the
chain-lifetime and persistent-state questions are open, and only 67% of batches have a confirmed transform layout. A
single-frame replay test, after the user's OK for a build, would decide it before any further work on GS-record
clipping.
