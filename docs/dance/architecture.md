# Dance engine architecture

Phase 17 adds a pure C++ dance engine. The full design is in
`docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md`.

## Modules (spec section 15)

`code/vis_milk2/dance/` (pure core):

- `seeded_random`: splitmix64 seeding and the xoshiro128** generator.
- `quat`: quaternion, Euler conversion, slerp/nlerp, Catmull-Rom.
- `beat_tracker`: beat and tempo tracking from the music snapshot.
- `musical_clock`: beats, bars and phrases as the engine's time base.
- `rig`: canonical bone ids, regions and the model-side `RigModel` (`RigHeight` gives a safe H).
- `pose`, `mat4`: local poses, globals, character-space deltas, joint limits.
- `bind`: descriptors, `BindCharacter` (the neutral pose) and the CompatibilityReport.
- `content`, `content_entities`: loader, validator, registry and diagnostics for the JSON content.
- `motion`: tracks evaluation, clip sampling and `ClipPlayer` (M3a).
- `compose`: `PoseComposer`: layers, composition, limits, speed limit and smoothing (M3a), split in M4 into
  `ComposeLayers`, `BlendPoses` and `PostProcess`.
- `dance_state`: the dance state machine.
- `runs`: `RunPlayer` (one phrase run, the minimum hold, layer spans, clip players, the track lead) and `Crossfade`
  (the fade between runs and the frozen-pose retarget) (M4).
- `planner`: phrase scores, the style choice with hysteresis, the run history and the fallback chain (M4).
- `engine`: `DanceEngine`, which ties the modules together in one per-frame `Update` (M4).
- `flow`: the flow dance's join graph (`content/dance/flow/graph.json`) and `FlowWalker`, which picks the next piece
  (see "Flow dance" below).

`code/vis_milk2/figure/` (figure layer):

- `figure_model`: glTF/GLB loading with cgltf and the conversion to a `RigModel` (pure). CPU skinning
  comes in M5.
- `figure_render_win32`: D3D9 drawing and model search (M5).
- `figure_motion`: the neon colour and placement (pure, M5). The automatic sway and turn were removed (2026-11-10):
  the figure faces the camera and turns only when the dance turns it.

The loader rejects the whole file on non-finite data (vertex positions, inverse bind matrices, armature
and rest transforms, key times and values) and on zero-length rest or key rotations, so nothing non-finite
can reach the pose (spec 13.1). It caps joints (128), triangles (200,000), vertices (600,000), keys per
sampler (100,000) and keyframe memory over all joint channels of a file (2,000,000 floats, 8 MB), each
before the allocation it guards. A flat or broken bounds height becomes 1.

## The `dance/` rule

`dance/` is pure: no Win32, no D3D, no window or file-dialog calls. It takes plain data in
and gives plain data out, so every module can be unit tested in the console test program.
Platform work stays in `figure/` and the plugin.

## Per-frame order

Once per rendered frame, with the frame time `dt` and the raw band levels:

1. `tracker.Add(bass, mid, treb, dt)`
2. one `snap = tracker.Snapshot(tuning.latencyMs)`: the snapshot describes "now", the end of the
   interval just added
3. `clock.Update(snap, dt)` and `state.Update(snap, dt)`, with the same snapshot and the same `dt`;
   after the update, `clock.BeatPosition()` also describes "now"
4. `DanceEngine::Update` does steps 3 and 4 itself: the caller passes it the snapshot and `dt` (see "Choreography
   (M4)" below for the rest of the frame)

The frame-time rule (spec 13.1) has one owner, `SanitizeDt` in `dance/frame.h`: a non-finite or
non-positive `dt` becomes 0 (the frame changes no timer), a `dt` over 0.25 s becomes 0.25 s. The
tracker, the clock and the state machine all call it.

## Motion pipeline (M3a)

How one frame's pose is made (spec 6-7, 9, 10.4, 13.1):

1. **Binding, once.** `BindCharacter` builds the neutral pose N: the rest pose, then the descriptor's neutral
   clip sampled at `neutralTime` (Idle_02 at 0 on the shipped model), then the neutral offsets and the
   rotation correction. A joint whose result is not finite keeps its rest pose (warning `NONFINITE_NEUTRAL`).
   `PoseComposer::Bind` sizes every buffer once; nothing in the per-frame path allocates or throws.
2. **Sampling, per layer.** A `tracks` layer runs `EvaluateTracks(motion, countInLayer, span, stretch)`:
   per canonical joint a character-space rotation delta, and a Hips `translationH` delta, from step, linear
   or Catmull-Rom keys. A `clip` layer samples the model clip with `SampleClip(rig, clip, player.Time())`,
   which gives an absolute local pose.
3. **Clip time.** Each clip layer owns a `ClipPlayer`. The caller (the M4 run player; the preview exporter)
   calls `Advance(dt, bpmS, clipBpm, rateMin, rateMax, duration)` once per frame before `Compose`; `Compose`
   only reads `Time()`. The rate is `bpmS / clipBpm` clamped to `rateMin..rateMax` (1 when either is 0) and
   slewed at 0.5 per second; the first Advance after `Start` takes the target directly. Clips are
   tempo-matched, not phase-locked to the beat.
4. **Composition.** `PoseComposer::Compose` makes one parent-first sweep over the model joints (regions in
   5.1 order). Each joint starts from N and takes its layers in a canonical order (primaries, then accents;
   then by motion index, regions, weight, ...), so the order of the layer array never changes the result.
   - **Regions:** a layer writes only the joints whose region is in its `regionMask`. Tracks write only
     canonical joints; a clip writes every model joint of its regions (fingers too).
   - **Primary:** a tracks delta D is applied as `slerp(R, P^-1 D P R_N, weight * i)`, with P the rotation
     of the parent's final global; a clip blends toward its sampled pose with `weight * i`. An in-place clip
     loses its Hips X/Z travel in character space.
   - **Accent:** the delta's Euler components times `weight` are clamped to ±`accentMaxDeg` (translation
     to ±`accentMaxH`), scaled by the accent's intensity and applied after the primary. Clip motions cannot
     be accents: the validator rejects them, and `Compose` skips one that slips through.
   - **Intensity, per layer:** `i = lerp(intensity.min, intensity.max, activity) * intensityFactor`.
   - **Joint limits** clamp the joint's own rotation relative to its neutral, under the parent's final
     global, so a parent's bend is inherited and never counter-rotated.
   - **13.1:** a joint with any non-finite input reverts to N (`NonFiniteCount()` counts it). N itself is
     sanitised in `Bind`, and H is `RigHeight(rig)` (1 when the height is not finite or not positive).
5. **Post-processing, on the whole pose.** A speed limiter (`maxJointSpeedDegPerSec`, 3600 in `tuning.json`; the Hips
   translation at most 1 h/s in character space) followed by a first-order low-pass toward the limiter's
   output (`smoothingSec`, 0.03 in `tuning.json`; the built-in default is 0.12). Both were loosened from 720 and
   0.09 for the recorded dances, which move at the dancer's own speed. A `dt` of 0 or NaN holds
   the pose. `ResetFilter()` makes the next output the unfiltered result.

M4 split `Compose` for the 8.5 crossfade (M3a final review, I4): `ComposeLayers` (no state, joint limits included),
`BlendPoses` and `PostProcess` (speed limit and smoothing, with state). `Compose` = `ComposeLayers` + `PostProcess`.

## Choreography (M4)

`DanceEngine` (`engine.*`, spec 3) owns the registry, the bound character, the clock, the state machine, two
`RunPlayer`s (outgoing and incoming), one `PoseComposer`, one `Crossfade`, a `RunHistory`, a `SeededRandom`, the raw
poses and the visible pose. Every buffer is sized in `RegisterCharacter`; `Update` and `Status` allocate nothing,
throw nothing and touch no files (`TestEngine_LongSessionNoAllocation` counts heap allocations over 2 h at 30 fps).
`RegisterCharacter` keeps a pointer to the `RigModel`, which must outlive the engine (or the next call).

**One frame of `Update(snapshot, dt, out)`:**

1. `SanitizeDt`; the planner's energy and confidence keep their last valid values (13.1).
2. `clock.Update` and `state.Update`, with the same snapshot and `dt`.
3. **A state change** interrupts the run at once (12). The state's phrase is the planner's draw from the `core`
   pool restricted to the state's tag (`idle`, `warmup`, `peak`), with novelty and the same PRNG; the style lock does
   not apply. A return to `Normal` runs the planner at once: the style is kept if it still has a usable phrase,
   otherwise it is chosen again with no hysteresis. The new run starts on the grid at
   `floor(beat * countRate) / countRate`. The fade lasts `stateFadeSec`, through `Retarget` (the frozen pose) when a
   fade is active.
4. **The incoming run** is updated. Without a state change, its end (8.4) is checked first (`AtEnd` does not depend
   on the frame's `Update`), so a run that carries on is extended before its `Update` and the layer tails of its last
   play wrap into the next one (7.5). At its end the next run is planned: in `Normal` the
   style is chosen with hysteresis (10.3) unless locked, and in `free-run` the locked dance or the current style keeps
   playing (there is no `core.free-run` phrase); in the other states the state's phrase is drawn again. It starts at the outgoing run's `EndBeat`, and the
   fade lasts `CrossfadeSeconds` of the incoming phrase (2 counts for the safe motion and neutral), fixed at its start
   (13.3).
   When the plan is the playing phrase (or safe motion) at the same `countRate`, the run is extended in place
   instead (`RunPlayer::Extend`): no new run and no fade, so the figure never fades into itself.
5. During a fade from the live outgoing run, that run is updated too: it keeps advancing and looping. It is marked
   fading out (`RunPlayer::SetFadingOut`) when the fade away from it starts, before its `Update` on the boundary
   frame, so its layer tails wrap past its end as in a continuing run (7.5 rule 5) and the switch at its loop point
   blends inside the fade's source instead of cutting.
6. `ComposeLayers` of the incoming run; during a fade, `BlendPoses(outgoing raw or the frozen pose, incoming raw,
   weight)`; then one `PostProcess` into the visible pose, which is copied to `out`; then `Crossfade::Advance(dt)`.

**Runs and the planner:**

- **Run length:** `plays = min + round((max - min) * (1 - activity))`; the run adds whole phrases until at least
  `minRunSec` has passed. A run that starts on the grid in the past (at `EndBeat`, or at the grid floor after a state
  change) is given the time at which the clock passed its start beat, so `minRunSec` counts from its first count.
- **Boundaries** live in counts (`(beat - startBeat) * countRate`), so a tempo change never moves one.
- **Fallback chain (13.2):** the style's pool, its `fallbackStyle` chain, the character's safe motion (resolved at bind
  time, played as a one-layer 8-count phrase), then the neutral pose with status `NO_ELIGIBLE_CONTENT`.
- **Blend at layer switches (7.5):** a layer that starts or ends inside a phrase ramps in over `layerBlendCounts`
  (0.5 counts) and keeps a tail of the same length past its end, flagged `outgoing`. Per region, the tail holds its
  weight where the incoming primaries cover it (`holdMask`; the composer applies outgoing layers first, so the switch
  is a slerp from the old move to the new one) and fades to neutral elsewhere; an accent's tail always fades. A
  blending primary forms its own pose (neutral on joints it does not animate) and mixes it in by its `ramp`, so a
  ramp of 1 lands exactly on it and nothing snaps when a tail ends. Whole-phrase layers have no
  ramp and no tail; `layerBlendCounts` 0 gives hard switches.
- **Track lead:** tracks are evaluated at `count + smoothingSec * bpmS / 60 * countRate` to compensate the
  smoothing lag.
- **`SetStyle`** (`""` = Auto; an unknown id counts as Auto) is applied at the next planning in `Normal` and shows
  in `Status()` as `stylePending` / `pendingStyleId` until then. `Start` takes `SessionConfig.styleId` and drops a
  pending request. `SetActivity` changes the intensities at once and the plays and `activityFit` at the next plan.
- **Not copyable or movable:** the run players and the composer point into the engine's own registry and binding.
- **Start:** a `WarmUp` run at beat 0, faded in from the neutral pose over `stateFadeSec`.

**Facing at the output:** `BindCharacter` measures the neutral pose's chest yaw against the rest pose
(`ComputeFacing` in `bind.cpp`). When it is turned (the shipped `Idle_02` frame 0: chest −12.2°), `BoundCharacter`
gets one turn about the world vertical, expressed in the Hips' parent frame (`facing`, `facingJoint`). The engine
applies it to the Hips rotation and position of every output pose (`ApplyFacing`, after `PostProcess` and in
`OutputNeutral`). The neutral and every motion stay as authored, so foot contact is unchanged. `Visible()` is the
pose before the turn (for tests).

**Dance lock and menu-only entries:** `SetPhrase` (or `SessionConfig::phraseId`) locks one dance: it starts at the
next beat with a crossfade. A pool entry with `"menuOnly": true` is listed in the dance menu and plays when locked, but
the planner never draws it and it does not count as a usable phrase of its style (the single recorded steps).

**A style chosen without a beat** (the clock held or free-running, for example while it glides up to the tempo at the
start of a song) is chosen again, without hysteresis, at the first plan once the clock follows a beat (soft or
locked), before the rule that keeps the style on a return to `Normal` (`styleWithoutBeat_`). A style chosen in soft
mode is still chosen again once the clock locks (`styleProvisional_`).

**Replaying a MilkDrop session:** `unit_tests.exe --dance-trace <figure-trace.csv> <out.json> <log.csv> <label> <seed>`
feeds the engine the band levels and frame times of the trace, with the session's seed (`MilkDrop3.log`), and writes
a preview clip and a per-second log, so a session the user saw can be measured frame by frame.

**Tempo memory:** in `held`, a tracker tempo that matches the remembered `bpmS` or a musical ratio of it (1/2, 2/3,
3/4, 4/3, 3/2, 2, within ±4 %) does not count toward `free-run`; silence, no tempo or an unrelated tempo does.

**Flow dance** (`flow.*`; the engine's `SessionConfig::flow`; MilkDrop's default, View > Figure > Dance mode, `bFigureFlow`; on in the preview's flow
runs): `tools/dance-lab/flow_build.py` cuts the recorded dances into 4-count pieces (`motions/flow/`) and writes a join
graph: each piece's edges to pieces whose start pose is close to its end pose (the distance includes joint velocity),
with the recording's own next piece as the `natural` edge. In `Normal` the engine plays one piece per run and asks
`FlowWalker::Next` for the next one. The score of an edge is
`exp(-dist / distScale) * (natural ? 3 : 1) * energy match * tempo match * style preference * novelty`; the draw is
weighted among the 4 best edges. A jump (a non-natural edge) is drawn only when it is no farther than `distScale`
while the natural successor is there, and not before the walk has stayed 16 counts in the current recording
(`kFlowMinStayCounts`). A natural join plays on with no fade; other joins fade while the outgoing piece keeps
dancing its own continuation; the root is pulled back softly toward the stage centre and the camera. `FlowTuning`
holds the rest (`halfTime`: each count lasts two beats).

**Flow front (2026-11-29):** a piece's Hips yaw is a delta over the neutral, so a piece faces the camera when the
root yaw plus its Hips yaw equals `FlowFrontDeg() = -(neutralHipsYawDeg + facingDeg)` (shipped model: +23 − 12 = +11),
not 0. The walk start and the pull aim there; `FlowRootInfo::headingDeg` is the heading against it. The recordings
turn slowly one way (Rokoko: +1..+2° per count), and a plain pull lags a steady turn by rate × tau, so each
recording's turn (`FlowPiece::turnDegPerCount`, from `FlowGraph::Finish`) is cancelled in advance and a slow integral
(PI, Ti = 2 tau, at most 10°/s) takes what is left. Test `TestFlow_FacesCamera`.

**Determinism (PL2):** `code/tests/dance/fixtures/snapshots/engine-120s.txt` holds one line per second of a scripted
120 s session with seed 42: `<second> <state> <phrase id> <fnv1a-64 of the output pose bytes, hex>`. It is produced by
the Release x86 build. Regenerate it with `unit_tests.exe --write-golden` only when a change of output is intended,
and say so in the commit message.

## Integration (M5)

- **`FigureSession`** (`figure/figure_session.*`, pure) owns the model search, the model and `RigModel`, the content, the `BeatTracker`, the `DanceEngine`, the skinning buffers, the neon colour, the glow fade-in and the card data. `Load(modelsDir, danceDir)` does all the work and sizes every buffer; it never throws, and after a success it returns the cached result. Only `plugin.cpp` includes it (built as C++17; `plugin.h` forward-declares it and holds a pointer).
- **The plugin's frame order** (`MyRenderFn`): `DoCustomSoundAnalysis` -> `FigureUpdate` (when the figure is on, or on the frame it turns off) -> `RenderFrame` / `CalmHoldFrame` -> `FigureDraw`. Inside `FigureSession::Update` the order is the one in "Per-frame order": `tracker.Add` -> one `tracker.Snapshot` -> `engine.Update`.
- **The `dt` rule (ruling 4):** `dt` is the measured wall-clock time between displayed frames (QPC), not `1/fps` and not the calm-Speed clock, because the musical clock must follow real time. The first frame after a turn-on uses `dt = 0`. The plugin passes `dt` unchanged and the session sanitises it (`SanitizeDt`).
- **The cadence (ruling 5):** `Update` runs on every displayed non-redraw frame. `Skin` and `Upload` run only on preset steps (at most 60 per second), and again when the vertex buffer is new after a device reset. `Draw` runs on every displayed frame, hold frames included, so above 60 fps the mesh lags one step behind.
- **Turn-on and off:** nothing is loaded at start-up. The first turn-on loads; turning off stops the session and releases the renderer but keeps the model and content in memory. A failure turns the figure off, shows one `Figure: <reason>` toast and latches it until the user toggles again. Content errors also write `dance-errors.txt` next to `milk2.ini` (deleted after a successful load).
- **Layer blend:** at a layer switch inside a phrase, the outgoing layer keeps a tail and the weights blend over `layerBlendCounts` (spec 7.5; see "Choreography (M4)").

## Hardening (M6)

- **Reload (spec 13.5):**
  - `DanceEngine::QueueContent(root, diag)` loads, validates and binds new content beside the active one: a new `Registry`, `FlowGraph` and `BoundCharacter` in a `PendingContent`.
    - A content error, or content that cannot pose the registered character, changes nothing.
    - Stopped, the content is active at once.
    - Running, it swaps at the next run end, as a branch of step 4 of `Update`.
  - **The swap:**
    - The new registry, graph and binding are moved in.
    - The run players are bound again.
    - The composer takes `PoseComposer::Rebind`, which keeps the speed-limit and smoothing state, so there is no snap.
    - The style lock, the dance lock and the current style are found again by id. A locked style that is gone goes back to Auto (`TakeLockLost`).
    - The new run fades from the frozen visible pose.
    - The clock and the state machine run on, so the new timing and state tuning applies at the next `Start`.
    - The swap allocates. Spec 13.5 step 5 allows that at the swap point; it never happens on an ordinary frame.
    - At most two registries exist: a second `QueueContent` replaces the pending one.
  - **`FigureSession::Reload`:**
    - It is a full `Load` when nothing is loaded yet.
    - After a swap, `Update` rebuilds the style list in its reserved capacity.
  - **The plugin** (`FigureCommand`, `FigureAfterSwap`):
    - It writes or deletes `dance-errors.txt` and shows the toasts.
    - It finds its menu slots for the locks again by the ids saved when Reload ran.
- **Prepared curves (spec 18):**
  - `PrepareTrack`, called by the loader, stores each track's kind, its interpolation and every key's quaternion.
  - `EvaluateTracks` then compares no strings and converts no Euler angles per frame.
  - A track built in memory without it (tests, tools) is evaluated from its strings with the same result (`TestEngine_PreparedTracksMatch`).
- **Benchmark B1:**
  - `TestEngine_B1_UpdateBenchmark` times `DanceEngine::Update` over 60 s at 60 fps, classic and flow. It fails at p95 ≥ 2 ms in Release.
  - On the user's PC (2026-11-28): p95 0.059 ms classic, 0.038 ms flow.
  - `TestFigureSession_B1_FrameAndSkinTimes` reports the session frame (p95 0.26 ms) and the CPU skin of 19,735 vertices (p95 1.24 ms).
- **Content authors:** [content-authoring.md](content-authoring.md).

## Include paths

The test project adds `$(RepoRoot)third_party` and `$(RepoRoot)code\vis_milk2`:

- `#include <cgltf/cgltf.h>`, `#include <nlohmann/json.hpp>` (see `third_party/README.md`)
- `#include <dance/engine.h>` and so on, relative to `code/vis_milk2`

`plugin.vcxproj` adds `$(ProjectDir)` (`code\vis_milk2`) and `$(RepoRoot)third_party` to
AdditionalIncludeDirectories (done in M5), so the same `#include "dance/..."` and `<cgltf/...>`
lines resolve there. All files in `dance/` use the `#include "dance/<file>.h"` style, and the
core lives in `namespace dance`.

## Tests

Tests live in `code/tests/dance/` (fixtures in `code/tests/dance/fixtures/`). They use
`code/tests/mini_test.h` and are listed in `code/tests/unit_tests.vcxproj`. Run
`.\build.ps1 -Test`. To run only some tests, set `MINI_TEST_FILTER` to part of their name, for example
`MINI_TEST_FILTER=E3_ build\tests\Release\unit_tests.exe`.

## Build integration

`plugin.vcxproj` builds C++14 by default. These files carry a per-file `stdcpp17`:
`features/now_playing_winrt.cpp`, all `dance/*.cpp`, all four `figure/*.cpp` (`figure_model`,
`figure_motion`, `figure_render_win32`, `figure_session`) and `plugin.cpp` (it includes
`figure/figure_session.h`, which needs `<filesystem>`; done in M5). The other old MilkDrop
sources stay on C++14.

The engine is compiled and linked into the plugin (done in M5). The unit test project builds
the same sources.

The post-build step stages the content next to the exe (done in M5):

- `content/dance` is mirrored to `plugins\Milkdrop2\dance` (delete, then copy), so a stale
  unlisted file cannot fail `CheckIndexComplete`.
- `tools/stage-models.ps1` copies only the models listed in `content/models/SHIPPED.txt` (and
  `MODELS-LICENSE.md`) into `plugins\Milkdrop2\models`. It is the same list and script that
  `build.ps1 -Package` uses, so the dev build runs on the model that ships. Any `.glb` in the build's
  `models\` that is not on the list is deleted (MilkDrop uses the first `.glb` in alphabetical order, so
  an old or local copy would win). To try another model in a dev build, add it to the list.

## Content

- **Location:** the dance content lives in `content/dance/` (`index.json` plus the files it lists).
  `content/dance/local/` (git-ignored) may hold a second `index.json` with content whose licence forbids
  redistribution; it is loaded on top when present (`SetLocalContentEnabled`) and `build.ps1 -Package` removes it from
  the package. The
  spec 4.9 examples live on, unchanged, in `code/tests/dance/fixtures/content-good/` (the M1 tests use them).
- **The shipped library (M3a, spec 19).** Every value is a starting point for the user's review.
  - **Track motions (8)**, all looping with cubic keys, `intensity {0.6, 1.0}` and a `fallback` (degrees):
    `core.knee-bounce` (1 count; thighs -20, shins +40, feet -20 so the soles stay flat, Hips dip 0.042 h),
    `core.sway` (4 counts; Hips roll ±8, Spine ±6 against it, thighs ±8 countering the Hips so the feet stay
    planted), `core.head-nod` (1 count; Head 14 + Neck 6), `core.arm-wave` (4 counts; right arm out to 75-85,
    forearm ±25 and hand ±20 follow), `core.body-wave` (4 counts; a ±10-degree pitch ripple from Spine to
    Chest to Neck), `house.jacking` (2 counts; Hips 5/-3, Spine 14/-4 and Chest 10/-4, thighs -17/+3, shins
    24, feet -12, Hips dip 0.02 h), `hiphop.bounce` (1 count; thighs -22, shins +44, feet -22, Hips dip
    0.049 h, a Chest pump 14/-4, Head 10) and `chillout.slow-wave` (4 counts; Spine lean ±6 with the arms
    floating out in turn, upper arms 10-50).
  - **Clip motions (6)** wrap the shipped model's clips, tempo-matched by `clipBpm`: `clip.idle` (Idle_02, 0),
    `clip.walk` (Walking, 100), `clip.hiphop` (Hip_Hop_Dance, 95), `clip.house` (Joyful_Dance_with_Hand_Sway,
    124), `clip.peak` (Boom_Dance, 120) and `clip.run` (Running, 160; not in a phrase yet).
  - **Styles:** `house.style` (115-130), `hiphop.style` (70-110, `countRates [1, 0.5]`), `chillout.style`
    (60-100) and `core.style` (`core.idle`, `core.warmup`, `core.peak`; `core.free-run` was removed 2026-11-23).
  - **Phrases:** each dance style has a clip phrase, a track phrase (one main move; house and hip-hop add a
    `core.head-nod` accent at weight 0.5, bounded by the accent clamp) and one phrase with two primaries on
    disjoint regions (for example `house.jacking` on the body with `core.arm-wave` on the right arm).
  - **M3b additions (spec 19):** 12 more track motions — steps tagged `step` (`core.step-touch`,
    `core.two-step`, `house.shuffle`, `house.groove-step`, which may lift a foot up to 0.08 h), torso moves
    (`hiphop.rock`, `hiphop.body-roll`, `hiphop.chest-pop`), arms and head (`core.shoulder-roll`,
    `core.head-isolation`, `core.arm-lift`, `trance.reach`) and `trance.pulse-bounce`; two more styles,
    `deephouse.style` (110-125) and `trance.style` (125-145); about 13 phrases that change move inside their
    length, blended at each switch (spec 7.5). V1 and Calm are measured per phrase at each style's band edges
    and count rates, over two plays (`TestLibrary_PhrasesV1`, `TestLibrary_PhrasesCalm`).
  - **Measured rules** (`test_library.cpp`): every motion and phrase is usable on the shipped model; V1 (feet
    within 0.08 h of neutral, a low foot slides at most 0.15 h/s, 8 counts at 120 BPM); the feet neither lift
    nor sink more than 0.01 h from neutral after a one-cycle settle, at intensity 1 and 0.6 (a project ruling
    beyond V1, M3a final review I3); "calm" (no track motion
    turns a joint faster than 360 deg/s at 130 BPM, before the speed limit); the dog rig can do only
    `core.head-nod`.
- **Recorded dances.** Motions tagged `mocap` are motion-capture recordings: six Rokoko dances (`motions/rokoko/`,
    whole looping dances in the House, Deep House, Hip-Hop and Chillout pools, their single steps menu-only) and the
    AIST++ styles `aistpop.style` (80-100) and `aisthouse.style` (125-140), three phrases each. They travel on the
    floor and move at the dancer's own speed, so the library's V1 and Calm rules skip them, and the engine's run-length
    tests use a copy of the content without them (`HandMadeContentRoot`). Motions tagged `captured` (steps captured
    from video by `tools/dance-lab/video_to_content.py`) must only keep finite poses and feet that never go through
    the floor (`TestLibrary_CapturedSane`); none ship today.
- **Index rule:** `index.json` lists every other `.json` file under the content root exactly once. An
  unlisted or duplicated file is an `INDEX_MISMATCH`. List order is the content order.
- **Reading `dance-errors.txt`:** each line is `CODE file#pointer message`. `CODE` is one of the
  codes in spec 13.5, `file` is the path relative to the content root and `pointer` is a JSON pointer inside
  that file (empty for the whole file), for example
  `UNKNOWN_REFERENCE motions/clips/idle.json#/fallback/0 unknown motion "core.swayy"`.
  A load with any error changes nothing.
- **Schemas:** `docs/dance/schemas/*.schema.json` (JSON Schema Draft 2020-12) document the file formats for
  authors and editors. They are documentation, not the validator: the C++ tables (`KnownFields`) are the
  truth, and test C4 fails when a schema and the tables disagree.
- **Tests:** C1 loads the shipped content and `content-good` with 0 errors, C2 uses one folder per error code in
  `code/tests/dance/fixtures/content-bad/` (`TOO_LARGE` is generated in a temporary copy, `NONFINITE`
  cannot be written in a file and is checked in memory), C3 checks the index rule.
