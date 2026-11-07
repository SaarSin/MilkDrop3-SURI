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
