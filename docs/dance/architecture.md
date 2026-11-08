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
- `compose`: `PoseComposer`: layers, composition, limits, speed limit and smoothing (M3a).
- `dance_state`: the dance state machine.
- `planner`: runs, scoring and style choice (M4, not written yet).
- `engine`: `DanceEngine`, which ties the modules together (M4, not written yet).

`code/vis_milk2/figure/` (figure layer):

- `figure_model`: glTF/GLB loading with cgltf and the conversion to a `RigModel` (pure). CPU skinning
  comes in M5.
- `figure_render_win32`: D3D9 drawing and model search (M5).
- `figure_motion`: facing (pure, M5).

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
4. the planner (M4)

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
3. **Clip time.** Each clip layer owns a `ClipPlayer`. The caller (the M4 planner; the preview exporter
   today) calls `Advance(dt, bpmS, clipBpm, rateMin, rateMax, duration)` once per frame before `Compose`;
   `Compose` only reads `Time()`. The rate is `bpmS / clipBpm` clamped to `rateMin..rateMax` (1 when
   either is 0) and slewed at 0.5 per second; the first Advance after `Start` takes the target directly.
   Clips are tempo-matched, not phase-locked to the beat.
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
5. **Post-processing, on the whole pose.** A speed limiter (`maxJointSpeedDegPerSec`, 720; the Hips
   translation at most 1 h/s in character space) followed by a first-order low-pass toward the limiter's
   output (`smoothingSec`, 0.12). A `dt` of 0 or NaN holds the pose. `ResetFilter()` makes the next output
   the unfiltered result.

M4 still has to split `Compose` for the 8.5 crossfade (blend two composed poses, then post-process once);
see the M3a final review, I4.

## Include paths

The test project adds `$(RepoRoot)third_party` and `$(RepoRoot)code\vis_milk2`:

- `#include <cgltf/cgltf.h>`, `#include <nlohmann/json.hpp>` (see `third_party/README.md`)
- `#include <dance/engine.h>` and so on, relative to `code/vis_milk2`

In M5 `plugin.vcxproj` must add `$(ProjectDir)` (`code\vis_milk2`) and `$(RepoRoot)third_party`
to AdditionalIncludeDirectories so the same `#include "dance/..."` and `<cgltf/...>` lines
resolve there. All files in `dance/` use the `#include "dance/<file>.h"` style, and the
core lives in `namespace dance`.

## Tests

Tests live in `code/tests/dance/` (fixtures in `code/tests/dance/fixtures/`). They use
`code/tests/mini_test.h` and are listed in `code/tests/unit_tests.vcxproj`. Run
`.\build.ps1 -Test`.

## Build integration

`plugin.vcxproj` builds C++14 by default (only `now_playing_winrt.cpp` is stdcpp17). The
`dance/` and `figure/` files need C++17, so in M5 they must get `stdcpp17` (per file or
project-wide).

The engine joins `plugin.vcxproj` in M5. Until then it is built and tested only by the
unit test project.

## Content

- **Location:** the dance content lives in `content/dance/` (`index.json` plus the files it lists). The
  spec 4.9 examples live on, unchanged, in `code/tests/dance/fixtures/content-good/` (the M1 tests use them).
- **The shipped library (M3a, spec 19).** Every value is a starting point for the user's review.
  - **Track motions (8)**, all looping with cubic keys, `intensity {0.6, 1.0}` and a `fallback` (degrees):
    `core.knee-bounce` (1 count; thighs -20, shins +40, feet -20 so the soles stay flat, Hips dip 0.042 h),
    `core.sway` (4 counts; Hips roll ±8, Spine ±6 against it, thighs ±8 countering the Hips so the feet stay
    planted), `core.head-nod` (1 count; Head 14 + Neck 6), `core.arm-wave` (4 counts; right arm out to 75-85,
    forearm ±25 and hand ±20 follow), `core.body-wave` (4 counts; a ±10-degree pitch ripple from Spine to
    Chest to Neck), `house.jacking` (2 counts; Hips 5/-3, Spine 14/-4 and Chest 10/-4, thighs -17/+3, shins
    24, feet -12, Hips dip 0.02 h), `hiphop.bounce` (1 count; thighs -22, shins +44, feet -22, Hips dip
    0.048 h, a Chest pump 14/-4, Head 10) and `chillout.slow-wave` (4 counts; Spine lean ±6 with the arms
    floating out in turn, upper arms 10-50).
  - **Clip motions (6)** wrap the shipped model's clips, tempo-matched by `clipBpm`: `clip.idle` (Idle_02, 0),
    `clip.walk` (Walking, 100), `clip.hiphop` (Hip_Hop_Dance, 95), `clip.house` (Joyful_Dance_with_Hand_Sway,
    124), `clip.peak` (Boom_Dance, 120) and `clip.run` (Running, 160; not in a phrase yet).
  - **Styles:** `house.style` (115-130), `hiphop.style` (70-110, `countRates [1, 0.5]`), `chillout.style`
    (60-100) and `core.style` (`core.idle`, `core.warmup`, `core.peak`, `core.free-run`).
  - **Phrases:** each dance style has a clip phrase, a track phrase (one main move; house and hip-hop add a
    `core.head-nod` accent at weight 0.5, bounded by the accent clamp) and one phrase with two primaries on
    disjoint regions (for example `house.jacking` on the body with `core.arm-wave` on the right arm).
  - **Measured rules** (`test_library.cpp`): every motion and phrase is usable on the shipped model; V1 (feet
    within 0.08 h of neutral, a low foot slides at most 0.15 h/s, 8 counts at 120 BPM); the feet neither lift
    nor sink more than 0.01 h from neutral after a one-cycle settle, at intensity 1 and 0.6 (a project ruling
    beyond V1, M3a final review I3); "calm" (no track motion
    turns a joint faster than 360 deg/s at 130 BPM, before the speed limit); the dog rig can do only
    `core.head-nod`.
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
