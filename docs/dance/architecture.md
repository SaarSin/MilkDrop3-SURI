# Dance engine architecture

Phase 17 adds a pure C++ dance engine. The full design is in
`docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md`.

## Modules (spec section 15)

`code/vis_milk2/dance/` (pure core):

- `seeded_random`: splitmix64 seeding and the xoshiro128** generator.
- `quat`: quaternion, Euler conversion, slerp/nlerp, Catmull-Rom.
- `beat_tracker`: beat and tempo tracking from the music snapshot.
- `musical_clock`: beats, bars and phrases as the engine's time base.
- `rig`: canonical bone ids, regions, descriptors, binding and the CompatibilityReport.
- `content`: loader, validator, registry and diagnostics for the JSON content.
- `motion`: tracks and clip evaluation.
- `blend`: layers, composition, limits, speed limit and smoothing.
- `planner`: runs, scoring, style choice and states.
- `engine`: `DanceEngine`, which ties the modules together.

`code/vis_milk2/figure/` (figure layer):

- `figure_model`: glTF/GLB loading with cgltf, RigModel and CPU skinning (pure).
- `figure_render_win32`: D3D9 drawing and model search.
- `figure_motion`: facing (pure).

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
  - **Track motions (8)**, all looping with cubic keys, `intensity {0.3, 1.0}` and a `fallback`:
    `core.knee-bounce` (1 count; thighs -12, shins +24, feet -12 so the soles stay flat, Hips dip 0.021 h),
    `core.sway` (4 counts; Hips roll 4, Spine 3 against it), `core.head-nod` (1 count; Head 7 + Neck 3),
    `core.arm-wave` (4 counts; right arm out 28, forearm and hand follow), `core.body-wave` (4 counts; a
    4-degree pitch ripple from Spine to Chest to Neck), `house.jacking` (2 counts; Spine 6 / Chest 5 forward,
    Hips only 1.5 so the feet stay put), `hiphop.bounce` (1 count; a deeper knee bounce with a Chest pump) and
    `chillout.slow-wave` (4 counts; side lean with the arms floating out in turn, 20 degrees).
  - **Clip motions (6)** wrap the shipped model's clips, tempo-matched by `clipBpm`: `clip.idle` (Idle_02, 0),
    `clip.walk` (Walking, 100), `clip.hiphop` (Hip_Hop_Dance, 95), `clip.house` (Joyful_Dance_with_Hand_Sway,
    124), `clip.peak` (Boom_Dance, 120) and `clip.run` (Running, 160; not in a phrase yet).
  - **Styles:** `house.style` (115-130), `hiphop.style` (70-110, `countRates [1, 0.5]`), `chillout.style`
    (60-100) and `core.style` (`core.idle`, `core.warmup`, `core.peak`, `core.free-run`).
  - **Phrases:** each dance style has a clip phrase, a track phrase (one main move, at most one subtle
    `core.head-nod` accent) and one phrase with two primaries on disjoint regions (for example
    `house.jacking` on the body with `core.arm-wave` on the right arm).
  - **Measured rules** (`test_library.cpp`): every motion and phrase is usable on the shipped model; V1 (feet
    within 0.08 h of neutral, a low foot slides at most 0.15 h/s, 8 counts at 120 BPM); "calm" (no track motion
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
