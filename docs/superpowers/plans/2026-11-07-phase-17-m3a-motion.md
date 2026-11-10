# Phase 17 M3a: Motion Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Turn content into joint poses, with:
- the model loaded from the GLB;
- clip playback;
- keyframe-track evaluation;
- layer composition, joint limits, the speed limit and smoothing.

M3a also ships the first 8 motions and 3 styles, and a preview that the user reviews in a browser before M4.

**Architecture:**
- **Model loader:** a pure glTF loader in `code/vis_milk2/figure/figure_model.*`. It is re-implemented from phase 16 and fills `dance::RigModel`, now including the clip keys.
- **Motion code:** evaluation and composition in `code/vis_milk2/dance/`: `motion.*` (tracks, clips) and `compose.*` (layers, post-processing).
- **Preview:** a `--dance-preview` mode of `unit_tests.exe` writes pose frames to JSON. A self-contained HTML viewer (three.js) plays them on the real model.
- **Not yet:** there is no planner (M4) and no MilkDrop integration (M5).

**Tech Stack:** MSVC v143, C++17, cgltf 1.14, nlohmann/json 3.11.3, `mini_test.h`, and three.js for the viewer page only.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` v3.1. Read §4.4–§4.6, §5.1, §6, §7, §8.3, §9, §16 (model limits), §19 and §20 (L1–L4, K1–K4, V1).

## Global Constraints

- **Code rules:**
  - C++17, Win32 x86, MSVC v143.
  - All new code lives in `namespace dance`.
  - No `<windows.h>` and no D3D in `dance/` or `figure/figure_model.*`.
  - Include style: `#include "dance/<file>.h"` and `#include "figure/<file>.h"`.
- **Build check:** `.\build.ps1 -Test` must print `0 failed`, and `.\build.ps1` must print `Build OK`. The only warnings allowed are the two existing C4477 warnings.
- **Per frame:** no heap allocation, no exceptions and no file access in per-frame functions (§3). All buffers are sized at bind time.
- **Conventions:** spec §6.1–§6.4, unchanged.
  - Quaternions `[x,y,z,w]`; `Mul(a,b)` applies b first.
  - `FromEulerDeg = qY·qX·qZ`.
  - `ApplyCharacterDeltas` / `ComputeGlobals` need pre-sized `globals`.
  - `rotationCorrection` is applied **once**, when the neutral pose is built; per-frame calls pass `correction = nullptr`.
- **Clip speed:** clips play at `clamp(bpmS/clipBpm, rateRange)`, slew 0.5/s, with **no** extra speed factor (§9.2).
- **Intensity:** use `MusicalClock::IntensityFactorSmoothed()`.
- **Line endings:** new files use LF. Check the stored bytes with `git cat-file -p HEAD:<path> | tr -cd '\r' | wc -c`, which must print `0`. `grep` is unreliable here.
- **Docs:** in English; no references to the old upstream version number anywhere.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Rulings made while planning

- **Joint limits act on the joint's own rotation** (§6.7, decided now as M1 asked). A limit applies to the rotation the joint adds relative to its neutral local rotation, expressed in character space: `Δown = rot(G_j) · (rot(G_parent,now) · R_j^N)⁻¹`. It does not apply to the rotation the joint inherits, so a Neck limit never counter-rotates the head when the Chest bends.
- **The user review happens in a browser preview** instead of a MilkDrop debug build (§21 says "debug build"). The renderer only arrives in M5. The preview runs on the PC and on a phone and never touches the user's MilkDrop. The final look on top of presets is still checked in M5 (V2/V3).
- **The GLB loader moves from M5 to M3a.** Clip playback and the preview need real clip keys.
- **Draft content is replaced.** `content/dance/` gets the real M3a content, and C1's "byte-identical to `content-good`" check is dropped. Both trees must still load with zero errors.

## Review Focus

1. **A phrase change in the middle of a clip loop.** A layer that starts must restart its clip at time 0 on the layer start. It must not continue from where another layer left the same clip. Test `TestCompose_ClipTimePerLayer` (Task 4).
2. **Very slow or very fast music:** 60 BPM against `clipBpm` 120, and 220 against 95. The rate clamps to `rateRange`, and the slew keeps it from jumping when the tempo estimate jumps. Test `TestClip_RateClampAndSlew` (Task 2).
3. **A model whose clip has no key for some joints.** Those joints keep their neutral pose (not their rest pose) while the clip plays. Test `TestClip_UnanimatedJointsKeepNeutral` (Task 2).
4. **Activity 0** gives restrained but not frozen motion. The intensity minimum still moves the joints. Test `TestCompose_ActivityZeroStillMoves` (Task 4).
5. **NaN reaching the composer** (a corrupted key). That joint reverts to neutral, and no NaN reaches the output pose (§13.1). Test `TestCompose_NonFiniteJointReverts` (Task 4).

---

### Task 1: The figure model (§16, from phase 16)

**Files:**
- Create: `code/vis_milk2/figure/figure_model.h/.cpp`. It is re-implemented from `MilkDrop3-phase16/code/vis_milk2/features/figure_model.*`; read that code, and keep its caps and its try/catch.
- Create: `code/tests/dance/test_figure_model.cpp`. Port the loader tests of `MilkDrop3-phase16/code/tests/test_figure.cpp`:
  - RootParent
  - LoadMinimal
  - LoadGlbContainer
  - CubicSplineUsesValues
  - LoadRejectsBadInput
  - RejectsHugeVertexCount
  - RejectsHugeKeyCount
  - RejectsBufferFileReference
  - FindClip

  Skip its pose and skin tests; they belong to the M5 skinning and dance/pose.
- Modify: `code/vis_milk2/dance/rig.h`. `RigClip` gains its keys.
- Modify: `code/tests/dance/test_vendor.cpp`. Drop `CGLTF_IMPLEMENTATION`; it now lives in `figure_model.cpp`.
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Produces:**
  ```cpp
  // rig.h additions
  struct RigTrack { int joint; enum Path { T, R, S } path; std::vector<float> times, values; bool step; };   // values: 3 (T,S) or 4 (R) per key
  struct RigClip  { std::string name; float duration; std::vector<int> animatedJoints; std::vector<RigTrack> tracks; };
  // figure_model.h
  struct FigureModel { /* vertices (pos,nrm,joint[4],weight[4]), indices, joints (parent, inverseBind, rest TRS, name), clips, rootAncestors, boundsMin/Max */ };
  bool LoadFigureGlb(const void* data, size_t size, FigureModel* out, std::string* error);   // caps of §16; never throws
  bool LoadFigureFile(const std::wstring& path, FigureModel* out, std::string* error);       // reads the file (≤ 64 MB), then LoadFigureGlb
  void MakeRigModel(const FigureModel& m, RigModel* out);   // joints, rootAncestors, height = boundsMax.y − boundsMin.y, clips with tracks
  ```

**Steps:**

- [ ] **Step 1: Write the failing tests.**
  - The ported tests above.
  - `TestFigure_ShippedModel`: `LoadFigureFile(<repo>/content/models/skeleton/skeleton-30k-slim.glb)` succeeds, and then:
    - there are 67 joints;
    - the joint names equal those in `fixtures/rigs/meshy-skeleton-67.json`, in the same order;
    - the 6 clip names and durations match that fixture (±1e-4);
    - `height` is 1.70 ± 0.01;
    - every clip has at least one R track.
  - `TestFigure_RigMatchesFixture`: `MakeRigModel` rest T/R/S equal the fixture within 1e-5.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(figure): glTF model loader with clip keys for the dance core`.

### Task 2: Clip sampling, clip playback and the clip-based neutral pose (§9, §5.2, §6.1)

**Files:**
- Create: `code/vis_milk2/dance/motion.h/.cpp` (the clip part)
- Modify: `code/vis_milk2/dance/bind.cpp`. The neutral pose now goes rest → clip sample at `neutralTime` → offsets + correction.
- Create: `code/tests/dance/test_clip.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Produces:**
  ```cpp
  // Writes the clip's T/R/S at time t (wrapped to [0,duration)) into the joints it animates; other joints untouched.
  void SampleClip(const RigModel& rig, int clip, double t, Pose* inOut);        // linear (R: slerp), step; cubic uses key values
  class ClipPlayer {                                                            // one per active clip layer
  public:
      void Start();                                                             // t = 0, rate = 1, first = true
      void Advance(float dtSec, float bpmS, float clipBpm, float rateMin, float rateMax, float duration);
      double Time() const; float Rate() const;
  };
  ```
- **Rate rule:**
  - `rate = 1` when `clipBpm` is 0 or `bpmS` is 0;
  - otherwise the target is `clamp(bpmS/clipBpm, rateMin, rateMax)`, approached at no more than 0.5 per second;
  - on the first Advance after `Start` the rate is set to the target directly;
  - `t` wraps with `fmod`, in double.
- **In place** (§9.3): applied by the composer in Task 4. Hips X/Z take the neutral values.

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestClip_SpecK2`:
    - `bpmS` 100 with `clipBpm` 95 gives rate 1.0526 ± 1e-3;
    - at 160 the rate is 1.25 (clamped);
    - stepping `bpmS` from 100 to 128 changes the rate by at most 0.5·dt per frame.
  - `TestClip_RateClampAndSlew`:
    - 60 BPM against `clipBpm` 120 gives 0.8;
    - 220 against 95 gives 1.25;
    - a jump of `bpmS` from 95 to 190 in one frame changes the rate by at most 0.5·dt.
  - `TestClip_SampleMatchesKeys`: on the shipped model, sampling `Idle_02` at a key time gives that key's rotation exactly (1e-5). Halfway between two keys gives the slerp (AngleBetweenDeg < 0.01).
  - `TestClip_WrapsAndStep`: t = duration + 0.1 samples the same pose as t = 0.1. A STEP track holds the earlier key.
  - `TestClip_UnanimatedJointsKeepNeutral`: a test clip animating only Hips leaves the other joints exactly as they were in `inOut` (the neutral pose).
  - `TestBind_NeutralFromClip`: for the shipped model with the Mixamo descriptor, the bound neutral pose equals rest → `Idle_02` sampled at time 0 → offsets (none) → correction (identity), within 1e-5 per float.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): clip sampling, tempo-matched clip playback, clip neutral pose`.

### Task 3: Keyframe-track evaluation (§4.4, §6.3, §6.6, §8.3)

**Files:**
- Modify: `code/vis_milk2/dance/motion.h/.cpp` (the tracks part)
- Create: `code/tests/dance/test_tracks.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Consumes:** `Motion`, `Track`, `Key` (`content.h`); `FromEulerDeg`, `Slerp`, `CatmullRom` (`quat.h`).
- **Produces:**
  ```cpp
  struct JointDelta { bool hasRot; Quat rot; bool hasTrans; Vec3 transH; };   // character-space delta from neutral
  struct MotionDeltas { JointDelta joint[(int)Joint::Count]; };
  // countInLayer: counts since the layer started; span = end − start. Loop: cycle = durationCounts, or span when stretch.
  // Non-loop: holds the last key after one cycle. Rotation keys → quaternions (FromEulerDeg), then step / slerp / Catmull-Rom
  // (neighbours wrap for loops, end keys repeated otherwise); translation component-wise the same way.
  void EvaluateTracks(const Motion& m, double countInLayer, float span, bool stretch, MotionDeltas* out);
  ```

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestTracks_AtKeysExact`: `core.knee-bounce` from the §4.9 example, at counts 0, 0.5 and 1, gives exactly the keyed `[-12,0,0]`, `[0,0,0]` and `[-12,0,0]` (AngleBetweenDeg < 1e-3), and Hips transH `(0,−0.03,0)` at count 0.
  - `TestTracks_Linear`: a linear track from `[0,0,0]` to `[40,0,0]` gives 20° at the midpoint.
  - `TestTracks_CubicPassesKeysAndIsSmooth`: a cubic loop's value at keys equals the keys. The angular velocity is continuous across a key: the difference between the left and right finite derivatives is < 5 % of their mean.
  - `TestTracks_LoopWrap`: count 1.25 on a 1-count loop equals count 0.25.
  - `TestTracks_NonLoopHolds`: count 3 on a 1-count non-looping motion equals its last key.
  - `TestTracks_Stretch`: `stretch` on a span of 8 with a 2-count motion makes count 4 equal the original count 1.
  - `TestTracks_OnlyItsJoints`: joints without a track report `hasRot = hasTrans = false`.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): keyframe track evaluation`.

### Task 4: Composition and post-processing (§7.3–§7.5, §6.7, §9.3, §10.4, §13.1)

**Files:**
- Create: `code/vis_milk2/dance/compose.h/.cpp`
- Create: `code/tests/dance/test_compose.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Consumes:** Tasks 2–3; `BoundCharacter`, `RigModel`, `Registry`, `Tuning`, `ApplyCharacterDeltas`, `ComputeGlobals`, `LimitRelativeRotation`, `ClampAccentDeg`.
- **Produces:**
  ```cpp
  struct ActiveLayer { int motion; bool accent; float weight; unsigned regionMask; double count; ClipPlayer* clip; };
      // regionMask: bit (1u << (int)Region); count: counts since the layer started; clip: the layer's player (clip motions)
  class PoseComposer {
  public:
      // Sizes every buffer once (poses, globals, filter state). Call again after a rebind.
      void Bind(const RigModel& rig, const BoundCharacter& bc, const Tuning& t);
      // One frame. layers: at most 4, already filtered to usable motions. intensityFactor: MusicalClock::IntensityFactorSmoothed().
      // Steps (§7.4, §7.5): neutral → primary (tracks: Δ applied to N; clip: sampled pose, own regions only, in-place Hips X/Z)
      // → accent (Δ·weight, Euler components clamped ±accentMaxDeg, translation ±accentMaxH) → intensity slerp(N, R, i)
      // with i = lerp(intensity.min, intensity.max, activity)·intensityFactor → limits (own-rotation ruling) → speed limit
      // (maxJointSpeedDegPerSec·dt, Hips 1 h/s) → smoothing (k = 1 − exp(−dt/smoothingSec)). Non-finite joint → neutral.
      void Compose(const Registry& reg, const ActiveLayer* layers, int count, float activity, float intensityFactor,
                   float dtSec, Pose* out);
      void ResetFilter();                     // next Compose output = its unfiltered result
  };
  ```
- **Regions:** clip and track layers write only the joints of their `regionMask`, using `BoundCharacter::modelRegion` for model joints. The order is fixed: regions in §5.1 order, parents first.

**Steps:**

- [ ] **Step 1: Write the failing tests.** Use the shipped model and the Mixamo descriptor.
  - `TestCompose_SpecL2`: an accent of `[40,0,0]` at weight 0.5 with `accentMaxDeg` 15 rotates the joint by 15°, before smoothing (use `ResetFilter`, smoothing 0). A Hips accent translation of 0.1 h is clamped to `accentMaxH`.
  - `TestCompose_SpecL3`: a target 180° away, with the speed limit 720°/s at 60 fps, moves at most 12° in one frame.
  - `TestCompose_SpecL4`: the same two layers passed in either order give identical output poses, float for float.
  - `TestCompose_SpecK3`: a clip layer with `regionMask = Head` changes no joint outside the head region (the fingers count as LeftArm/RightArm).
  - `TestCompose_SpecK4`: `Walking` with `inPlace` keeps the Hips X/Z equal to neutral over 2 s, while Hips Y varies (> 0.005 h).
  - `TestCompose_LimitsOwnRotation`:
    - with a Neck limit of x ±10°, a 30° Chest bend (from a test track) leaves the head's own delta at 0, with no counter-rotation;
    - a 30° Neck track is clamped to 10°.
  - `TestCompose_Smoothing`: from rest, a 0.12 s smoothing reaches 1 − e⁻¹ of a step after 0.12 s (± 2 %).
  - `TestCompose_ActivityZeroStillMoves`: activity 0 with intensity `{0.3, 1.0}` moves the knee by 30 % of the activity-1 motion (± 2 %).
  - `TestCompose_NonFiniteJointReverts`: a NaN key makes that joint neutral, and the output has no NaN.
  - `TestCompose_ClipTimePerLayer`: two layers on the same clip with separate `ClipPlayer`s, started at different times, sample different clip times.
  - `TestCompose_NoAllocation`: after `Bind`, 600 `Compose` calls leave every internal vector's `capacity()` unchanged. Expose a test-only `CapacitySignature()`.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): layer composition, joint limits, speed limit and smoothing`.

### Task 5: The first content: 8 motions, 3 styles (§19, §20 L1/V1)

**Files:**
- Replace: `content/dance/` (`index.json`, `tuning.json`, styles, phrases, motions, characters)
- Modify: `code/tests/dance/test_content_files.cpp`. In C1, both trees load with 0 errors and the byte-identity check is removed.
- Create: `code/tests/dance/test_library.cpp`
- Modify: `docs/dance/architecture.md`. The Content section now describes the shipped library.

**Content** (all values are starting points for the user's review):
- **Track motions (8):**
  - `core.head-nod` (Neck, Head)
  - `core.sway` (Hips, Spine)
  - `core.knee-bounce` (legs + Hips)
  - `core.arm-wave` (right arm)
  - `core.body-wave` (Spine, Chest, Neck)
  - `house.jacking` (Hips, Spine, Chest)
  - `hiphop.bounce` (Hips, legs, Chest)
  - `chillout.slow-wave` (Spine, Neck, arms)

  Each is a looping track motion with cubic keys, small amplitudes (the user wants calm and flowing), a `fallback`, and `intensity {0.3, 1.0}`.
- **Clip motions (6):** `clip.idle` (Idle_02), `clip.walk` (Walking), `clip.hiphop` (Hip_Hop_Dance), `clip.house` (Joyful_Dance_with_Hand_Sway), `clip.peak` (Boom_Dance), `clip.run` (Running), each with the `clipBpm` from phase 16:
  - Walking 100
  - Hip-hop 95
  - House 124
  - Running 160
  - Boom 120
  - Idle 0
- **Styles:** `house.style` (115–130), `hiphop.style` (70–110, countRates [1, 0.5]) and `chillout.style` (60–100), plus `core.style`.
- **Phrases:**
  - each dance style gets at least 3 phrases: one clip phrase, one track phrase, and one combination of two primaries on disjoint regions (the user allowed this);
  - shipped phrases use one main move plus at most one subtle accent;
  - `core` gets `idle`, `warmup`, `peak` and `free-run` phrases (`clip.idle`, `clip.walk`, `clip.peak`, `core.sway`).

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestLibrary_Loads`: `content/dance` loads with 0 errors. It has at least 8 track motions, 6 clip motions, 3 dance styles plus core, and at least 3 phrases per dance style.
  - `TestLibrary_AllUsableOnShippedModel`: binding the shipped model makes every motion and every phrase usable.
  - `TestLibrary_SpecV1`: every track motion, run for 8 counts at 120 BPM on the shipped model:
    - each foot's horizontal distance from neutral stays ≤ 0.08 h;
    - while a foot is low (y within 0.01 h of its cycle minimum), its horizontal speed is ≤ 0.15 h/s.
  - `TestLibrary_Calm`: no shipped track motion drives any joint faster than 360°/s at 130 BPM, before the speed limit. This makes "calm" a measurable rule.
  - `TestLibrary_SpecL1Adjacent`: in a phrase, accents on [0,4) and [4,8) are valid, and two primaries on the same region at [0,4) and [4,8) are valid.
  - `TestLibrary_DogHeadNod`: the `char.dog-head` fixture rig can do `core.head-nod` and no shipped leg or arm motion.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Author the content.**
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `content(dance): first library: 8 motions, 6 clips, 3 styles`.

### Task 6: Preview export and viewer (for the user's review)

**Files:**
- Modify: `code/tests/test_main.cpp`. The argument `--dance-preview <out.json>` runs the exporter instead of the tests and exits 0 on success.
- Create: `code/tests/dance/dance_preview.cpp`. The exporter uses the shipped model, `content/dance` and a synthetic clock.
- Create: `docs/dance/preview/index.html`. A single file, three.js r160 from `cdn.jsdelivr.net/npm/three@0.160.0`, which loads `model.glb` and `preview.json` from its own folder.
- Create: `tools/dance-preview.ps1`. It builds, runs the exporter into `build/dance-preview/preview.json`, and copies `index.html` and the model next to it.

**Exporter:**
- **What it plays:** for each dance style, every phrase plays for 16 counts at the middle of the style's `bpmRange`.
- **Settings:** activity 0.65, `intensityFactor` 1.
- **Clock:** the musical clock is driven by synthetic perfect beats.
- **Output:** `PoseComposer` output at 30 fps. Per frame, the local `[x,y,z,w]` rotation of every model joint by name, plus the Hips translation.
- **Metadata:** for each clip, its style, phrase id, BPM and frame count.
- **Size:** at most 25 MB.

**Viewer:**
- **Model:** the model is drawn as a dark body with a neon rim (an emissive rim shader), facing the camera.
- **Selection:** a style and phrase list.
- **Controls:** play/pause and a speed control.
- **Audio:** a beat tick (WebAudio click on every count) so the timing can be judged.
- **Layout:** it works on a phone.

**Steps:**

- [ ] **Step 1: Write the test `TestPreview_ExportSmall`.** It runs the exporter into a temp file for one phrase and checks the JSON:
  - it parses;
  - its frame count is `16 counts / (bpm/60) · 30` ± 1;
  - every quaternion is finite and unit length (± 1e-3).
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failure.
- [ ] **Step 3: Implement the exporter, the viewer and the script.**
- [ ] **Step 4: Run.** `.\build.ps1 -Test` must print `0 failed`. Then `powershell -File tools/dance-preview.ps1` must produce `build/dance-preview/{index.html, preview.json, model.glb}`. Do not open a browser.
- [ ] **Step 5: Commit** with the subject `tools(dance): pose preview export and browser viewer`.
- [ ] **Step 6, controller:** publish `build/dance-preview/` as a private artifact. The user reviews the look (calm, flowing, one main move at a time, front-facing, timing on the beat). Their feedback goes into a tuning round before M4.

---

**M3a gate (spec §21):**
- **Tests:** L1–L4, K1–K4 (K1 is covered by M1's binding tests) and V1 are green.
- **Builds:** `.\build.ps1 -Test` prints `0 failed`, and `.\build.ps1` prints `Build OK`.
- **Review:** the whole-milestone review signs off.
- **User:** the user has reviewed the preview, and any tuning they asked for is done.
