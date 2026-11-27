# Phase 17 M5: Integration Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Put the dance engine into MilkDrop: the figure layer (spec 16), the controls and the info card (spec 17), the build and release packaging of the dance content and the model, and CHANGES.md. The milestone ends with E4 green and the user's manual tests V2 and V3.

**Architecture:**
- **Pure glue, testable headless:** a new `figure/figure_session.*` owns everything that is not D3D or Win32 settings:
  - the model search, the model, the `RigModel`;
  - the content, the `BeatTracker` and the `DanceEngine`;
  - the per-frame pipeline (tracker → snapshot → engine) and the skinning buffers;
  - the neon colour, the glow fade-in, and the card data.
- **Pure figure maths:** CPU skinning goes into `figure/figure_model.*`. Facing, neon colour and placement go into `figure/figure_motion.*`. Both are ported from `suri/phase-16`, with their tests.
- **D3D:** `figure/figure_render_win32.*` is the phase 16 renderer, ported. It has no beat sway.
- **The plugin:** `plugin.cpp` keeps only the event wiring: settings, commands, the toasts, the device lifetime, and the calls in `MyRenderFn`. The pure command helpers live in `features/commands.*` and `features/context_menu.*`, as in phase 16.
- **Assumed done:** the layer blend at switches (`2026-11-10-phase-17-layer-blend.md`) is merged before this plan starts.

**Tech Stack:** C++17 (MSVC v143), Win32 x86, Direct3D 9 + D3DX9, cgltf, nlohmann/json, `mini_test.h`, PowerShell (`build.ps1`, `tools/test-tools.ps1`).

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` v3.1. Read §3, §5.2–§5.3, §11, §12, §13.1, §13.2, §13.5 (errors file and toast only; reload is M6), §15, §16, §17, §18, §20 (E4, V2, V3), §22, §23.4–§23.5. Also read `docs/dance/architecture.md` ("Per-frame order", "Include paths", "Build integration").

**Reference code:** `git show suri/phase-16:<path>` for:
- `code/vis_milk2/features/figure_render_win32.*`, `figure_motion.*`, `figure_model.cpp` (`SkinMesh`);
- `plugin.cpp` (`FigureUpdate`, `FigureDraw`, `FigureCommand`, `FigureApplyEffective`, `FigureFail`, `SaveFigureToPreset`);
- `commands.*`, `context_menu.cpp`, `state.cpp` (`nFigure`);
- `code/tests/test_figure.cpp`, `test_figure_motion.cpp`, `test_context_menu.cpp`.

Port what this plan names. Do not merge the branch.

## Global Constraints

- **Language and platform:** C++17, Win32 x86, MSVC v143, D3D9.
  - `dance/` stays pure: no `<windows.h>` and no D3D.
  - `figure/figure_model.*`, `figure_motion.*` and `figure_session.*` are pure too. Only `figure_render_win32.*` and the plugin use Win32 and D3D.
- **Build check:**
  - `.\build.ps1 -Test` exits 0, and the runner prints `0 failed`.
  - `.\build.ps1` prints `Build OK`. The only warnings allowed are the two known C4477 warnings.
  - Task 2 also needs `pwsh tools/test-tools.ps1` to exit 0.
- **Per frame (§3, §18):** `FigureSession::Update`, `FigureSession::Skin`, `DanceEngine::Update` and everything they call allocate nothing, throw nothing and touch no files. All buffers are sized in `FigureSession::Load`.
- **Frame order (architecture.md, M2 note):** `tracker.Add(bass, mid, treb, dt)` → one `tracker.Snapshot(tuning.latencyMs)` → `engine.Update(snap, dt, &pose)`. The snapshot and `BeatPosition` both mean "now".
- **Zero cost when off (§16):**
  - nothing is loaded at start-up;
  - the model and the content load on the first turn-on;
  - after a failure the figure stays off until the user toggles it again.
- **Failure isolation (§18):** a failure turns the figure off with one toast `Figure: <reason>`, and the visualizer keeps running. No exception leaves `FigureSession::Load`.
- **Debug builds:** no static-initialisation-order dependencies (§18).
- **Licence (§16, §23.4):**
  - the model ships only as `skeleton/skeleton-30k-slim.glb`, and every packaged or built copy of `models\` carries `MODELS-LICENSE.md`;
  - `tools/slim-glb.py` is never part of the build or of `-Package`.
- **Line endings:** new and touched files use LF, except the spec, which keeps CRLF. Check with `git cat-file -p HEAD:<path> | tr -cd '\r' | wc -c`, which must print `0`.
- **Docs:** English only; no references to the old upstream version number anywhere.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- **Agents never** click, minimize, open or otherwise touch desktop windows, and never run `MilkDrop3.exe` or `-Run`. V2 and V3 are the user's. All automated tests are headless.
- **Git:** implementers never merge or push. No `git stash` and no `git reset` (other sessions share the tree; use worktrees).

## Rulings made while planning

Each ruling gives the choice, why, and (in brackets) the cost if it is wrong.

1. **Merge `main` into `suri/phase-17` first (Task 0).** `main` is 10 commits ahead: preset search, `plugin.cpp`, `resource.h` (IDs 853–854 are now taken), `plugin.vcxproj`. Integrating on the old base would push every conflict into the final merge. [A noisier final merge.]
2. **A new pure `figure/figure_session.*`,** in addition to spec 15's three figure files. It holds the session glue, so loading, E4, the frame order, the toasts and the card data are unit-tested without a window. [One more file pair.]
3. **The model search moves to `figure_session` (`std::filesystem`)** instead of `figure_render_win32`, so it can be tested.
   - The order is phase 16's: the first `.glb` (extension compared without case) under `models\` and its subfolders.
   - Paths are compared by their path relative to `models\`, as ordinal text without case.
   - Directories named `*.glb` are skipped. [None.]
4. **The dance `dt` is the measured wall-clock time between displayed frames (QPC)**, not `1/GetFps()` and not the calm-Speed animation clock, because the musical clock must follow real time. The first frame after a turn-on uses `dt = 0`. Facing still uses `m_animClock` (§16). [The clock drifts against the music while the fps estimate lags.]
5. **Update and skin cadence (phase 16):**
   - `FigureSession::Update` runs on every displayed non-redraw frame;
   - `Skin` and `Upload` run only on preset steps (at most 60 per second);
   - `Draw` runs on every displayed frame, hold frames included. [Over 60 fps the skinned mesh lags a step behind; invisible.]
6. **Phase 16's vertical beat sway (`swayY`) is dropped.** The placement is fixed by §16, and the engine's moves carry the bounce. This also keeps the rule that no placement value follows the music (§16 "Shaking"). [Less bounce; the user judges it in V3.]
7. **Failures at turn-on turn the figure off and latch it,** each with one toast:
   - no model;
   - a model that fails to load;
   - content errors;
   - sidecar errors;
   - `RIG_UNSUPPORTED`;
   - D3D resources that cannot be created.

   `NO_ELIGIBLE_CONTENT` keeps the figure on in the neutral pose, with the toast `Figure: no dance fits this model` once per session (§13.2). [A user with broken content sees no figure instead of a neutral one.]
8. **A `<model>.dance.json` sidecar with errors** is reported like content errors (dance-errors.txt and the toast). It is not silently skipped, because the user wrote it on purpose. [The figure is off until the sidecar is fixed.]
9. **The `dance-errors.txt` file:**
   - **Where:** the folder of `GetConfigIniFile()` (§13.5).
   - **Content:** UTF-8, overwritten by each failed load.
   - **On a successful load:** it is deleted, so a stale file cannot mislead. [Someone keeping the file by hand loses it.]
10. **The style commands** (Ctrl+6 and the Style radio items):
    - They are enabled only while the figure is on, because the style list comes from the loaded content.
    - The lock is session-only (§17). It survives turning the figure off and on, and starts as Auto at program start.
    - The menu shows at most 8 style slots; Ctrl+6 cycles through all of them. [A user who wants to pre-lock before turning on cannot; more than 8 styles hide the rest from the menu.]
11. **Activity** is saved as `nFigureActivity` in `milk2.ini [settings]`: 0 Low, 1 Medium, 2 High, default 1. It maps to `tuning.activityLevels` at turn-on and on change. There is no key. [None.]
12. **The global figure setting `bFigure` defaults to off** (phase 16; zero cost). See the open question. [New users do not discover the figure.]
13. **Card line format** (§17 gives one example):
    - **Normal:** `Figure: <style name> · <phrase> · <bpm> BPM`.
    - **The phrase** is its id without the style prefix (the text after the first `.`, so `house.basic-eight` shows `basic-eight`). It is left out for the safe motion and the neutral pose.
    - **The BPM** is the integer `bpm` rounded, left out when it is 0.
    - **Additions:** ` · free` in free-run, then ` (locked)`.
    - **States:** `Figure: Silence`, `Figure: Warm-up · 124 BPM`, `Figure: Peak · 128 BPM`, without a phrase.

    The middle dot is U+00B7. [Cosmetic.]
14. **The seed** is `GetTickCount64() ^ QPC` at each turn-on. It is written to `MilkDrop3.log` together with:
    - the model path;
    - the descriptor source;
    - the usable motion count;
    - every compatibility warning.

    Warnings never become toasts. [None.]
15. **Post-build copying:**
    - `content\dance` is **mirrored** to `plugins\Milkdrop2\dance` (delete, then copy), because a stale unlisted file there would fail `CheckIndexComplete` with `INDEX_MISMATCH`.
    - `content\models` is copied with `/D` (no delete), so a model the user dropped into the build folder survives.
    - `MODELS-LICENSE.md` is copied into `models\`.

    [Hand edits in `build\...\dance` are lost on rebuild (content is edited in `content/dance`).]
16. **The package uses a models allow-list in `build.ps1`:** `$ShippedModels = @('skeleton\skeleton-30k-slim.glb')`. A local, untracked or unlicensed `.glb` (the user's main checkout has the 5.7 MB original) can never be packaged by accident. [A new character needs a one-line edit; a test checks that every listed file exists.]
17. **`MODELS-LICENSE.md` goes into the package twice:**
    - at the root, next to `LICENSE.txt` and `PROVENANCE.md`;
    - in `plugins\Milkdrop2\models\`, because the file says that it accompanies any copy and names that folder.

    Both packages (all presets and curated) ship the dance content and the model (§23.5, user decision 2026-11-10). [None.]
18. **`content/PROVENANCE.md`** gets rows for `dance/` (our own, `LICENSE.txt`) and `models/` (see `MODELS-LICENSE.md`). Its sentence "None of it was made for this build" is corrected. [None.]
19. **Hitch (carry-over):** when `BeatTracker::Add` gets a `dtSec` over `kMaxFrameDt`, that call adds no onset. The log levels are re-based to the current input. [A real onset in a hitch frame is lost; one beat.]
20. **Bind warnings (carry-over):**
    - `NEGATIVE_SCALE <joint>` is added when the determinant of a joint's global 3×3 is below 0.
    - Repeated `NONUNIFORM_SCALE` and `NEGATIVE_SCALE` collapse to one line each: `<CODE> <first joint> (+N more)`. [Log only.]
21. **`Diagnostics::ToText`** escapes bytes below 0x20, and 0x7F, as `\xNN` (two upper-case hex digits) in every field, so each item stays on exactly one line. [Log/display only.]
22. **"Reload dance content" is not in the M5 menu.** §17 marks it (M6), and 13.5 reload is M6. [None.]
23. **The figure keys need `!textEditActive && !inputModeOpen`** (§17: "do nothing while a text prompt, list, menu or K/Y prompt is open"). Phase 16 checked only the first. [None.]
24. **Turning the figure off** calls `Stop()` and releases the D3D resources. The model, the rig and the content stay in memory, so turning it on again does not reload them. [A few MB held while off.]
25. **Per-file C++17:** the `dance\*.cpp` and `figure\*.cpp` entries in `plugin.vcxproj` get `<LanguageStandard>stdcpp17</LanguageStandard>` per file. The project stays C++14, because the old MilkDrop sources were never checked under C++17. `ConformanceMode` is added per file only if a compile error needs it. [More XML lines.]
26. **Placement (§16):**
    - the bind-pose height becomes 65 % of the view height;
    - the feet sit at 12 % above the bottom edge;
    - x/z are centred on the bind-pose bounds;
    - the scale is fixed at load, not per frame. [Cosmetic.]

## Review Focus

1. **The figure flips off and on quickly** (auto preset change every 15 s, with presets that set `nFigure` 0 or 1). Expected: no reload, no leak, a clean new session, and `Update` stays allocation-free after each restart. Test: `TestFigureSession_StopStartNoReload` (Task 5).
2. **Broken content or a broken sidecar at turn-on.** Expected: one toast, a readable dance-errors.txt, the figure off, the visualizer running, and a retry on the next toggle. Tests: `TestFigureSession_BadContentReported` and `TestFigureSession_BadSidecarReported` (Task 5).
3. **A long hitch** (window drag, breakpoint, a 1 s frame). Expected: no jump in the dance and no dent in confidence. Tests: `TestBeat_HitchNoConfidenceDent` (Task 4) and `TestFigureSession_HitchFrameFinite` (Task 5).
4. **Odd model folders.** Cases:
   - several `.glb` files in subfolders;
   - `.GLB` in capitals;
   - a non-ASCII path;
   - a directory named `x.glb`;
   - an empty `models\`.

   Expected: a deterministic choice, or `no model`. Test: `TestFigureSession_ModelSearch` (Task 5).
5. **The figure turned on with no audio** (capture failed, all-zero levels) or in a long silence. Expected:
   - finite poses;
   - state `Silence`;
   - the card `Figure: Silence`;
   - no NaN in colour or glow.

   Test: `TestFigureSession_NoAudioRestsInSilence` (Task 5).

## Carry-over folded in

**Folded into M5:**

| Item (memory: phase17-carryover) | Task |
|---|---|
| plugin.vcxproj: `$(ProjectDir)` + `$(RepoRoot)third_party` includes, stdcpp17 for dance/figure | 1 |
| Long hitch: skip the first onset after a clamped dt | 4 |
| `NEGATIVE_SCALE` warning (mirrored Armature); collapse repeated `NONUNIFORM_SCALE` | 4 |
| Escape control chars in `Diagnostics::ToText` before writing dance-errors.txt | 4 |
| Frame order: tracker.Add → one Snapshot(latencyMs) → Update (M2 note) | 5 |
| Mocap clip knees pump; Walking warm-up slides the planted foot: recheck in MilkDrop (V2); clip prefilter only if it shows | 10 |
| Tracker known limits (70 BPM triplet hats at 30 fps; 170–175 BPM reads 2/3): mention in the user's V3 listening test | 10 |
| M3b plan still names `StepPhrasesV1` (now `TestLibrary_PhrasesV1`) | 9 |
| Dance content and model ship in the release packages, with the licence (user, 2026-11-10) | 2 |

**Out of scope (M6):**
- reload (13.5) and its menu item, E3;
- the content minimum for `freeRunAfterSec` (> 0);
- `docs/dance/content-authoring.md`, including "match.file is case-sensitive" and "schemas are looser than the loader";
- negative tests for the style and character ranges;
- the PL4 1.3×-vs-1.2× boundary through the engine;
- the unreachable no-active-fade branch;
- the PL2 golden being Release-x86 only;
- the preview viewer's Auto clip jump on wrap;
- V1 at the phrase repeat boundary;
- the deferred M3a minors (curves prepared at load and the rest);
- the B1 benchmark;
- the tracker-limit recheck;
- `core.step-and-roll` in no pool (a product decision).

---

### Task 0 (controller): bring `main` in

- [ ] **Step 1:** In the phase-17 worktree, run `git merge main`. Resolve the conflicts by keeping both sides. No stash or reset.
- [ ] **Step 2:** Run `.\build.ps1 -Test` (expect `0 failed`) and `.\build.ps1` (expect `Build OK`). Commit the merge with the trailer.

### Task 1: Build wiring (parallel wave A)

**Files:**
- Modify: `code/vis_milk2/plugin.vcxproj`, `code/vis_milk2/plugin.vcxproj.filters`

**Interfaces:**
- Produces: the plugin compiles and links `dance\*.cpp` (every file the test project lists from `..\vis_milk2\dance\`) and `figure\figure_model.cpp`, with `#include "dance/..."` and `<cgltf/...>`/`<nlohmann/...>` resolving.
- Produces: post-build staging of `dance\` and `models\` (ruling 15).

- [ ] **Step 1:** Add `$(ProjectDir);$(RepoRoot)third_party` to `AdditionalIncludeDirectories` in the shared `ClCompile` block. Add each file as `ClCompile` with `LanguageStandard stdcpp17` (ruling 25), plus its headers as `ClInclude` and `.filters` entries under `dance` and `figure`.
- [ ] **Step 2:** Add these PostBuildEvent lines:

```
if exist "$(OutDir)plugins\Milkdrop2\dance" rmdir /S /Q "$(OutDir)plugins\Milkdrop2\dance"
xcopy /Y /Q /E /I "$(RepoRoot)content\dance" "$(OutDir)plugins\Milkdrop2\dance"
if exist "$(RepoRoot)content\models" xcopy /Y /Q /E /I /D "$(RepoRoot)content\models" "$(OutDir)plugins\Milkdrop2\models"
xcopy /Y /Q "$(RepoRoot)content\MODELS-LICENSE.md" "$(OutDir)plugins\Milkdrop2\models\"
```

- [ ] **Step 3:** Run `.\build.ps1` and expect `Build OK` with no new warnings. Then run `.\build.ps1 -Config Debug` and expect `Build OK` (§18 Debug rule).
- [ ] **Step 4: Check the staging.** The file list of `build\Release\plugins\Milkdrop2\dance` (relative paths) must equal that of `content\dance`. Put a dummy `stale.json` into the build `dance\` folder, rebuild, and expect it gone. `models\skeleton\skeleton-30k-slim.glb` and `models\MODELS-LICENSE.md` must exist.
- [ ] **Step 5:** Update "Include paths" and "Build integration" in `docs/dance/architecture.md` to say that this is done. Commit `build(dance): compile the dance engine into MilkDrop3; stage dance content and the model`.

### Task 2: Release packaging (parallel wave A)

**Files:**
- Modify: `build.ps1`, `tools/test-tools.ps1`, `content/PROVENANCE.md`

**Interfaces:**
- Produces: the stage and the zip contain `plugins\Milkdrop2\dance\**` (all of `content\dance`), `plugins\Milkdrop2\models\<each $ShippedModels entry>`, `plugins\Milkdrop2\models\MODELS-LICENSE.md` and `MODELS-LICENSE.md` at the root (rulings 16, 17).

- [ ] **Step 1: Write the failing tests** in `tools/test-tools.ps1`. Each skips like the others when there is no build output.
  - `Test-Package_DanceContent`: after `-StageOnly`, the relative file list of `stage\plugins\Milkdrop2\dance` equals that of `content\dance`, byte for byte (compare SHA256).
  - `Test-Package_ModelAndLicence`: `stage\plugins\Milkdrop2\models\skeleton\skeleton-30k-slim.glb` exists and matches the source hash. `MODELS-LICENSE.md` exists at the stage root and in `models\`.
  - `Test-Package_OnlyShippedModels`:
    - plant `content\models\zz-local\extra.glb` (only if absent);
    - run `-StageOnly`;
    - assert that the only `.glb` in the stage is the allow-listed one;
    - remove exactly what you planted in `finally`.
  - `Test-Package_CuratedHasDance`: `-StageOnly -PresetSet Curated` also has `dance\index.json`, the model, and both licence copies.
  - `Test-Package_NoSlimTool`: no `slim-glb.py` and no `*.py` anywhere in the stage.
- [ ] **Step 2:** Run `pwsh tools/test-tools.ps1` and expect the new tests to FAIL (or SKIP without build output; then build Release first).
- [ ] **Step 3: Implement in `build.ps1`.**
  - Copy `content\dance` to `$m2\dance`.
  - For each `$ShippedModels` entry, copy the file to `$m2\models\<entry>`. Throw `shipped model missing: <entry>` if it is absent.
  - Copy `content\MODELS-LICENSE.md` to `$stage` and to `$m2\models`.
- [ ] **Step 4:** Update `content/PROVENANCE.md` (ruling 18).
- [ ] **Step 5:** Run `pwsh tools/test-tools.ps1` and expect exit 0. Commit `build(package): ship the dance content, the model and its licence`.

### Task 3: Pure figure maths: skinning, facing, colour, placement (parallel wave A)

**Files:**
- Modify: `code/vis_milk2/figure/figure_model.h/.cpp` (skinning)
- Create: `code/vis_milk2/figure/figure_motion.h/.cpp`
- Test: `code/tests/dance/test_figure_model.cpp`; create `code/tests/dance/test_figure_motion.cpp`. Add the new files to `code/tests/unit_tests.vcxproj`. Do **not** touch `plugin.vcxproj`: Tasks 7 and 8 add the figure files there.

**Interfaces:**
- Consumes: `RigModel`, `Pose`, `ParentFirstOrder`, `ComputeGlobals`, `Mat4` (dance).
- Produces:

```cpp
// figure_model.h (namespace dance)
// Pre-sized buffers: globals >= joints, pos/nrm == 3 * vertices; otherwise returns false and writes nothing.
// Skin matrix of joint j = G_j * inverseBind_j (G from ComputeGlobals, root ancestors included). No allocation.
bool SkinMesh(const FigureModel& m, const RigModel& rig, const std::vector<int>& order, const Pose& pose,
              std::vector<Mat4>* globals, std::vector<float>* pos, std::vector<float>* nrm);

// figure_motion.h (namespace dance)
namespace FigureFacing { const float kSwayDeg = 17.5f, kSwayPeriod = 10.0f, kTurnEvery = 75.0f,
                         kTurnStart = 40.0f, kTurnSeconds = 5.0f; }
float FigureYaw(double animSec);                       // radians, wrapped to [-pi, pi); negative t counts as 0
void  FigureNeonColour(float r, float g, float b, float bassRel, float out[3]);   // full brightness, dark -> cyan, hue by bass
struct ColourSmoother { float rgb[3] = {0, 1, 1}; float bass = 1;
                        void Step(const float wave[3], float bassRel, float dt); };   // 0.25 s colour, 1.5 s bass; NaN-safe
struct FigurePlacement { float scale; float offset[3]; };   // model units -> NDC-height units
FigurePlacement PlaceFigure(const float boundsMin[3], const float boundsMax[3]);   // 65 % height, feet at 12 %, x/z centred
```

- [ ] **Step 1: Write the failing tests.** Port phase 16's `TestFigure_Skin*` to the new signature:
  - `TestFigure_SkinBindPoseIsIdentity`: on the shipped model, the rest pose gives the bind vertices within 1e-4.
  - `TestFigure_SkinFollowsJoint`.
  - `TestFigure_SkinBlendsTwoJoints`.
  - `TestFigure_SkinWrongSizesNoWrite`.
  - `TestFigure_SkinNoAllocation`: the buffer data pointers are unchanged over 100 calls.

  Then add the motion tests:
  - `TestFigureMotion_YawFront`: |yaw| ≤ 17.5° at t in [0, 40).
  - `TestFigureMotion_YawFullTurn`: one 2π turn between 40 and 45 s, continuous modulo 2π.
  - `TestFigureMotion_AwayLessThan10Percent`: over 0–750 s at 0.1 s steps, |yaw| > 90° in less than 10 % of the samples.
  - `TestFigureMotion_NeonDarkIsCyan`.
  - `TestFigureMotion_ColourSmootherNaN`: NaN wave and bass inputs leave finite values.
  - `TestFigureMotion_PlacementFeetAndHeight`: bounds y [0, 2] → feet at NDC −0.76, head at NDC 0.54.
- [ ] **Step 2:** Run `.\build.ps1 -Test`. Expected: compile errors or FAIL for the new tests only.
- [ ] **Step 3:** Implement. Port phase 16's maths. `PlaceFigure` does not depend on any audio value (§16 "Shaking").
- [ ] **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`. Commit `feat(figure): CPU skinning, facing, neon colour and placement (pure)`.

### Task 4: Core carry-over fixes (parallel wave A)

**Files:**
- Modify: `code/vis_milk2/dance/beat_tracker.cpp`, `bind.cpp`, `content.cpp` (`Diagnostics::ToText`)
- Test: `code/tests/dance/test_beat.cpp`, `test_bind.cpp`, `test_content.cpp`

**Interfaces:** no new API. The warning text changes (ruling 20), and `ToText` escapes (ruling 21).

- [ ] **Step 1: Write the failing tests:**
  - `TestBeat_HitchNoConfidenceDent`:
    - feed 20 s of the 120 BPM synthetic kick (`test_music.h`) at 60 fps;
    - feed one `Add` with `dt` 1.0 and the levels of the frame after it;
    - feed 6 s more.

    The minimum confidence over those 6 s must be ≥ the confidence just before the hitch − 0.05. Run this test first and record the dip. If it does not fail before the fix, report the dip and assert instead that the hitch call adds no onset above the 95th percentile of the onsets before it.
  - `TestBind_NegativeScaleWarnedOnce`: a rig fixture with `rootAncestors` scale (−1, 1, 1) gives exactly one warning starting `NEGATIVE_SCALE `, ending in `(+N more)` when N > 0.
  - `TestBind_NonUniformScaleCollapsed`: the existing non-uniform fixture gives one `NONUNIFORM_SCALE` line. Update the old per-joint assertions to match.
  - `TestContent_ToTextEscapesControlChars`: a `Diag` whose message is `"a\nb\x01"` and whose file holds `"\t"` gives one line containing `a\x0Ab\x01` and `\x09`. The output has exactly as many `'\n'` as items.
- [ ] **Step 2:** Run the tests and expect FAIL.
- [ ] **Step 3:** Implement rulings 19–21.
- [ ] **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`. The PL2 golden must not change; it has no hitch.
- [ ] **Step 5:** Commit `fix(dance): no onset from a hitch frame; collapse scale warnings; escape control chars in diagnostics`.

### Task 5: FigureSession, the pure integration core (wave B; needs Tasks 3 and 4)

**Files:**
- Create: `code/vis_milk2/figure/figure_session.h/.cpp`
- Create: `code/tests/dance/test_figure_session.cpp`; move `MakeGltf`/`Opts`/`Bytes` from `test_figure_model.cpp` into `code/tests/dance/gltf_builder.h` so both tests use them
- Modify: `code/vis_milk2/dance/content.h/.cpp` (add `LoadCharacterFile`); `code/tests/unit_tests.vcxproj`

**Interfaces:**
- Consumes: `LoadFigureFile`, `MakeRigModel`, `SkinMesh`, `FigureYaw`, `ColourSmoother`, `PlaceFigure` (Task 3); `BeatTracker`; `DanceEngine`; `Diagnostics`; `ParseJsonText`/`ParseCharacter`.
- Produces:

```cpp
// content.h: 5.2 step 1 sidecar; same validation as a content character file; false + diagnostics on error
bool LoadCharacterFile(const std::filesystem::path& file, Character* out, Diagnostics* d);

// figure_session.h (namespace dance)
bool FindFigureModel(const std::filesystem::path& modelsDir, std::filesystem::path* out);   // ruling 3
struct FigureLoadResult {
    bool ok;
    std::string toast;        // the reason after "Figure: " ("no model", "dance content has errors (see dance-errors.txt)",
                              // "this model cannot be posed", or the loader's English reason); "" when ok
    std::string errorsText;   // dance-errors.txt contents (Diagnostics::ToText); "" when there is nothing to write
    std::vector<std::string> log;   // MilkDrop3.log lines: model path, descriptor source, usable motions, warnings
};
struct FigureFrameInput { float bass, mid, treb, dtSec; float wave[3]; float bassRel; };
struct FigureCardInfo { DanceState state; TimingMode mode; std::string styleName, phrase; float bpm; bool locked; };
class FigureSession {
public:
    FigureLoadResult Load(const std::filesystem::path& modelsDir, const std::filesystem::path& contentDir); // never throws
    bool Loaded() const;
    void Start(const std::string& styleId, uint64_t seed, float activity);   // tracker Reset, engine Start, glow 0
    void Stop();
    void Update(const FigureFrameInput& in);   // Add -> Snapshot(latencyMs) -> engine.Update; colour, glow (0.5 s fade-in)
    void Skin();                               // last pose -> Positions()/Normals()
    const std::vector<float>& Positions() const; const std::vector<float>& Normals() const;
    const FigureModel& Model() const; FigurePlacement Placement() const;
    void Colour(float out[3]) const; float Glow() const;
    FigureCardInfo Card() const;               // phrase without the style prefix (ruling 13)
    int DanceStyleCount() const; const std::string& DanceStyleId(int i) const; const std::string& DanceStyleName(int i) const;
    void SetStyle(const std::string& id); void SetActivity(float a);
    const Tuning& TuningProfile() const;
    bool TakeNoDanceToast();                   // true once per Start when the status is NO_ELIGIBLE_CONTENT
    int LoadCount() const;                     // tests: completed loads
};
```

- **The sidecar** is `<model stem>.dance.json` next to the `.glb`.
- **`Load` order:**
  1. find the model;
  2. load it (inside `try/catch(...)`);
  3. `MakeRigModel`;
  4. `LoadContent`;
  5. read the sidecar;
  6. `RegisterCharacter`;
  7. size the skin buffers.
- **A second `Load` after success** returns the cached result (ruling 24).

- [ ] **Step 1: Write the failing tests.** They run on the shipped model and `content/dance`, and on temp copies under `%TEMP%` that are removed in each test.
  - `TestFigureSession_LoadShipped`:
    - `ok`;
    - the log names `mixamo` as the descriptor source;
    - `DanceStyleCount()` = 5, in content order;
    - `Placement()` is finite.
  - `TestFigureSession_FrameOrderMatchesEngine`:
    - feed 30 s of the 124 BPM synthetic levels;
    - build a hand pipeline (`BeatTracker::Add` → `Snapshot(latencyMs)` → `DanceEngine::Update`) with the same content, rig, seed and inputs;
    - the poses must be byte-identical every frame.
  - `TestFigureSession_UpdateNoAllocation`: 2 min at 60 fps of `Update` plus `Skin` every frame; the alloc count (`alloc_count.h`) is 0.
  - `TestFigureSession_StopStartNoReload` (Review Focus 1):
    - 20 cycles of `Stop`/`Start` with 1 s of `Update` each;
    - `LoadCount()` stays 1;
    - no allocation after the first `Start`.
  - `TestFigureSession_BadContentReported` (Review Focus 2): a content copy with one broken JSON gives:
    - `ok == false`;
    - toast `dance content has errors (see dance-errors.txt)`;
    - `errorsText` starting with `PARSE_ERROR`.
  - `TestFigureSession_BadSidecarReported` (Review Focus 2): a sidecar with an unknown field gives the same toast and `UNKNOWN_FIELD` in `errorsText`.
  - `TestFigureSession_ModelSearch` (Review Focus 4). In a temp tree:
    - `b\Z.GLB` and `a\y.glb` → `a\y.glb`;
    - a directory `c.glb` is skipped;
    - a non-ASCII folder name works;
    - an empty dir gives `false` and the toast `no model`.
  - `TestFigureSession_E4_CraftedInputs`:
    - a crafted GLB (huge accessor count, out-of-range accessor) in a temp `models\` gives `ok == false` and a non-empty toast, with no crash;
    - a 1.1 MB `tuning.json` in a temp content copy gives `TOO_LARGE` in `errorsText`.
  - `TestFigureSession_E4_MutatedModel`: 100 seeded mutations of the shipped model bytes (random byte flips and truncations, seed 1) through `LoadFigureGlb`. Each one either loads or returns a non-empty error, never crashes, and the whole test finishes.
  - `TestFigureSession_RigUnsupported`: a `MakeGltf` model with one joint named `Tail` and no clips gives the toast `this model cannot be posed`.
  - `TestFigureSession_NoDanceToastOnce`: a model whose only mapped joint has no usable motion keeps `ok`. `TakeNoDanceToast()` is true once, then false until the next `Start`.
  - `TestFigureSession_HitchFrameFinite` (Review Focus 3): one `dtSec` 1.0 frame mid-dance gives finite `Positions()`, and the per-frame joint rotation stays within the speed limit (+1 %).
  - `TestFigureSession_NoAudioRestsInSilence` (Review Focus 5): 60 s of zero levels give:
    - `Card().state == DanceState::Silence`;
    - finite positions, colour and glow;
    - glow reaching 1 after 0.5 s.
  - `TestFigureSession_CardPhraseShort`: in Normal at 124 BPM, the phrase has no `.`, and `styleName` is a dance style's name.
- [ ] **Step 2:** Run the tests and expect FAIL.
- [ ] **Step 3:** Implement. `Update` follows the frame order in Global Constraints, and passes `in.dtSec` unchanged to both `Add` and `Update` (they sanitise it).
- [ ] **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`. Commit `feat(figure): FigureSession ties model, content, tracker, engine and skinning together`.

### Task 6: Commands, menu, help and card text (pure; parallel wave A, after Task 0)

**Files:**
- Modify: `code/vis_milk2/features/commands.h/.cpp`, `context_menu.h/.cpp`, `context_menu_win32.cpp` (style labels, hidden slots), `help_text.cpp`, `resource.h`, `plugin.rc`
- Test: `code/tests/test_commands.cpp`, `test_context_menu.cpp`, `test_help_text.cpp`

**Interfaces:**
- Produces:

```cpp
// Cmd, appended after CalmApplySuggestion:
FigureToggle, FigureGlobalToggle, FigureStyleLockCycle,          // Ctrl+5, Ctrl+Shift+5, Ctrl+6
FigurePresetFollow, FigurePresetOn, FigurePresetOff,
FigureStyleAuto, FigureStyle0, FigureStyle1, FigureStyle2, FigureStyle3, FigureStyle4, FigureStyle5, FigureStyle6, FigureStyle7,
FigureActivityLow, FigureActivityMedium, FigureActivityHigh,
// AppSnapshot additions
bool figureHasModel = false; int figurePreset = -1; bool figureGlobal = false; bool figureOn = false;
int figureStyleCount = 0; std::wstring figureStyleName[8]; int figureStyleLock = -1; int figureActivity = 1;
// helpers
int  FigureNextPresetSetting(int current);             // -1 -> 1 -> 0 -> -1
bool FigureEffective(int presetSetting, bool global);
std::wstring FigurePresetMessage(int presetSetting, bool global);   // phase 16 texts
std::wstring FigureGlobalMessage(bool global, int presetSetting);
int  NextStyleLock(int current, int styleCount);       // -1 -> 0 .. count-1 -> -1; count 0 -> -1
int  FigureStyleSlotOf(Cmd c);                         // Auto -1, FigureStyle0..7 -> 0..7, else -2
int  FigureActivityOf(Cmd c);                          // 0, 1, 2, else -1
std::wstring StyleLockMessage(int lock, const std::wstring& styleName);   // L"Figure: style Auto" / L"Figure: style House (locked)"
struct FigureCard { int state; std::wstring style, phrase; float bpm; bool freeRun, locked; };   // state: 0 Normal 1 Silence 2 Warm-up 3 Peak
std::wstring FigureCardLine(const FigureCard& c);      // ruling 13
bool CmdVisible(Cmd c, const AppSnapshot& s);          // false only for style slots >= figureStyleCount
```

- **QueryState:**
  - every figure command needs `figureHasModel && !textEditActive && !inputModeOpen` (ruling 23);
  - the per-preset ones also need `hasPresetFile`;
  - the style ones also need `figureOn` (ruling 10).
  - **Checked:** the preset radio by `figurePreset`, global by `figureGlobal`, style by `figureStyleLock`, activity by `figureActivity`.
- **Menu:** View → Figure, right after Motion:
  - `For this preset` {Follow, On, Off};
  - `On for all presets`;
  - `Style` {Auto, Style0..7};
  - `Activity` {Low, Medium, High}.

  Ctrl+5 and Ctrl+6 are key-only, as in phase 16.
- **String IDs:** the next free IDs after the merge.
- **Win32 builder:** `context_menu_win32.cpp` skips items where `!CmdVisible` and labels a style slot with `s.figureStyleName[slot]`.

- [ ] **Step 1: Write the failing tests:**
  - `TestCommands_FigurePresetCycle`: −1 → 1 → 0 → −1.
  - `TestCommands_FigureEffective`.
  - `TestCommands_NextStyleLock`: count 5 gives −1, 0, 1, 2, 3, 4, −1; count 0 gives −1.
  - `TestCommands_FigureKeysBlockedInPrompts`: with `textEditActive` or `inputModeOpen`, Ctrl+5, Ctrl+Shift+5 and Ctrl+6 are disabled.
  - `TestCommands_StyleNeedsFigureOn`.
  - `TestCommands_FigureCardLine`: one case per ruling-13 form, exact strings including U+00B7, `free` and `(locked)`.
  - `TestCommands_KeyBindings`: Ctrl+5, Ctrl+Shift+5 and Ctrl+6 map to the three commands.
  - `TestMenu_FigureSubmenuInView`: the shape above, position right after Motion.
  - `TestMenu_StyleSlotsHidden`: `CmdVisible` hides slots ≥ count.
  - `TestMenu_EveryCommandExactlyOnce`: updated to exclude `FigureToggle` and `FigureStyleLockCycle`.
  - `TestHelp_FigureKeys`: the help text lists the three keys.
- [ ] **Step 2:** Run and expect FAIL. **Step 3:** Implement. The plugin's command dispatch must still build; the new commands do nothing until Task 8.
- [ ] **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`, then `.\build.ps1` and expect `Build OK`. Commit `feat(figure): figure commands, menu, help and card text (pure)`.

### Task 7: The D3D9 renderer (wave B; needs Tasks 1 and 3)

**Files:**
- Create: `code/vis_milk2/figure/figure_render_win32.h/.cpp`
- Modify: `plugin.vcxproj` and `.filters` (add `figure_motion.cpp` and `figure_render_win32.cpp`, stdcpp17)

**Interfaces:**
- Consumes: `FigureModel`, `FigurePlacement` (Task 3).
- Produces:

```cpp
class FigureRenderer {   // global namespace, as in phase 16
public:
    bool Init(LPDIRECT3DDEVICE9 dev, const dance::FigureModel& m, const dance::FigurePlacement& p, std::wstring* error);
    void Release();                 // before a device Reset (CleanUpMyDX9Stuff)
    bool Ready() const;
    bool Upload(LPDIRECT3DDEVICE9 dev, const std::vector<float>& pos, const std::vector<float>& nrm);
    bool HasMesh() const;
    void Draw(LPDIRECT3DDEVICE9 dev, const RECT& view, float yaw, const float colour[3], float glow);
};
```

**What it ports from phase 16:**
- a static IB and a dynamic VB (`D3DPOOL_DEFAULT`, `D3DLOCK_DISCARD`);
- vs_2_0/ps_2_0 shaders through `D3DXCompileShader`;
- a D16 depth surface matching the back buffer's size and MSAA;
- three passes: depth pre-pass, body (ZERO/INVSRCALPHA, 0.85 × glow), and neon additive colour × (0.15 + 1.2·rim²);
- every render state, the depth surface and the viewport are restored.

There is no `swayY` (ruling 6), and the placement comes from `FigurePlacement`.

- [ ] **Step 1:** Port and adapt it. `Init` failures return a short English reason (the toast text after `Figure: `).
- [ ] **Step 2:** Run `.\build.ps1` (expect `Build OK`) and `.\build.ps1 -Test` (expect `0 failed`). It is not run in a window; the user checks it in Task 10.
- [ ] **Step 3: Self-review checklist,** written in the commit body:
  - every `Create*` has a `Release`;
  - every `SetRenderState`/`SetTexture`/`SetDepthStencilSurface`/`SetViewport` changed in `Draw` is restored;
  - `Init` releases everything on failure.
- [ ] **Step 4:** Commit `feat(figure): D3D9 neon renderer ported from phase 16`.

### Task 8: Plugin wiring (wave C; needs Tasks 1, 5, 6 and 7)

**Files:**
- Modify: `code/vis_milk2/plugin.h`, `plugin.cpp`, `state.h`, `state.cpp`
- Modify: `plugin.vcxproj`/`.filters` (add `figure_session.cpp`, stdcpp17)

**Interfaces:**
- Consumes: `FigureSession` (Task 5), `FigureRenderer` (Task 7), the command helpers (Task 6).
- Produces these `CPlugin` members (phase 16 names where they exist):
  - `m_bFigure`, `m_bFigureOn`, `m_bFigureWasOn`, `m_bFigureFailed`;
  - `m_nFigureStyleLock` (−1 Auto), `m_nFigureActivity`;
  - `m_figSession`, `m_figRender`, `m_figLastQpc`, `m_bFigureSkinned`;
  - `FigureApplyEffective()`, `FigureModelExists()`, `SaveFigureToPreset(int)`, `FigureCommand(Cmd)`;
  - `FigureUpdate(int redraw)`, `FigureDraw(bool bSkin)`, `FigureFail(const std::wstring&)`, `FigureCardText()`.
  - `CState::m_nFigure` (−1, 0 or 1), imported and exported as `nFigure`, as in phase 16.

**Wiring:**
- **`MyReadConfig`:** reads `bFigure` (default 0) and `nFigureActivity` (default 1, clamped 0..2).
- **`FigureApplyEffective`** runs on events only: start-up, preset load, and the figure commands.
- **`MyRenderFn`:**
  - after `DoCustomSoundAnalysis`: `if (m_bFigureOn || m_bFigureWasOn) FigureUpdate(redraw);`
  - after `RenderFrame`/`CalmHoldFrame`: `if (m_bFigureOn) FigureDraw(bStep && !redraw);`
- **`FigureUpdate`, on the first frame on:**
  - `Load(<Milkdrop2Path>models\, <Milkdrop2Path>dance\)` with `try/catch(...)`;
  - write or delete dance-errors.txt (ruling 9);
  - `LOG` each log line and the seed (ruling 14);
  - on failure, `FigureFail(toast)`; otherwise create the renderer and `Start(lockStyleId, seed, activityLevels[m_nFigureActivity])`.
- **`FigureUpdate`, on later non-redraw frames:**
  - `dt` from QPC (ruling 4);
  - `Update({imm[0], imm[1], imm[2], dt, wave rgb from m_pState->var_pf_wave_*, imm_rel[0]})`;
  - `TakeNoDanceToast()` shows `Figure: no dance fits this model`.
- **`FigureUpdate`, on the frame it turns off:** `Stop()` and release the renderer (ruling 24).
- **`FigureDraw`:**
  - on `bSkin` or when not yet skinned: `Skin()` and `Upload`;
  - after a device reset, re-upload the last mesh;
  - the view excludes the canvas margins;
  - `yaw = FigureYaw(m_animClock.Now())`.
- **Device lifetime:** `CleanUpMyDX9Stuff` releases the renderer. `AllocateMyDX9Stuff` re-creates it while the figure is on and loaded. A failure there calls `FigureFail`.
- **`FigureCommand`:**
  - **No model:** the toast `Figure: no model`.
  - **Ctrl+5 and the preset items:** save `nFigure` to the preset file. If the file cannot be written, show a toast and change nothing.
  - **Ctrl+Shift+5:** write `bFigure`.
  - **Toggles:** each one clears `m_bFigureFailed`.
  - **Ctrl+6 and the Style items:** set `m_nFigureStyleLock`, call `SetStyle(id or "")`, and show the toast `StyleLockMessage`.
  - **Activity items:** write `nFigureActivity` and call `SetActivity`.
- **`GetAppSnapshot`** fills the Task 6 fields. The style names come from the session (UTF-8 → `MultiByteToWideChar`).
- **The info card** adds `FigureCardText()` (built from `FigureCardLine`) while the figure is on.

- [ ] **Step 1:** Implement the wiring above. Follow phase 16's `plugin.cpp` structure. Do not port `DanceDirector`, `figure.ini`, `kFigDanceSpeed`, the pose low-pass (the engine smooths) or the beat sway.
- [ ] **Step 2:** Run `.\build.ps1` (expect `Build OK`) and `.\build.ps1 -Config Debug` (expect `Build OK`). Run `.\build.ps1 -Test` and expect `0 failed`.
- [ ] **Step 3: Static checks, with the output in the commit body:**
  - `git grep -n "m_figSession\.\(Load\|Update\|Skin\)" code/vis_milk2/plugin.cpp` shows `Load` only in `FigureUpdate`, `Update` only in `FigureUpdate`, and `Skin` only in `FigureDraw`;
  - `git grep -n "FigureModelExists" code/vis_milk2/plugin.cpp` shows no per-frame call site.
- [ ] **Step 4:** Commit `feat(figure): the dancing figure in MilkDrop (spec 16, 17)`.

### Task 9: Docs (after Task 8)

**Files:**
- `CHANGES.md`: a "Dancing figure (phase 17)" section covering:
  - what it is;
  - the keys, the menu and the card;
  - the content and the model;
  - the packaging and `MODELS-LICENSE.md`;
  - dance-errors.txt;
  - the work-plan links.
- `docs/PROJECT_STATUS.md`: a phase 17 M5 row and the layout (`plugins\Milkdrop2\dance`, `models`).
- `code/resources/Milkdrop2/docs/user-guide.html`: a "Dancing figure" section with the keys, the menu, the activity levels, the no-model case, the licence note, and how to add a model (`plugins\Milkdrop2\models\`, first `.glb` alphabetically, an optional `<model>.dance.json`).
- `docs/dance/architecture.md`: an "Integration (M5)" section: FigureSession, the plugin's frame order, the dt rule, the cadence (rulings 4–5).
- `docs/superpowers/plans/2026-11-09-phase-17-m3b-library.md`: `StepPhrasesV1` → `TestLibrary_PhrasesV1`.

- [ ] **Step 1:** Write the docs. They must describe only behaviour that exists after Task 8.
- [ ] **Step 2:** Run `git grep -n "3\.37" -- CHANGES.md docs/PROJECT_STATUS.md docs/dance code/resources content/PROVENANCE.md`; it must print nothing. (The plans quote the rule itself, so they are left out.) Check the LF rule on every touched file.
- [ ] **Step 3:** Commit `docs: dancing figure (phase 17 M5)`.

### Task 10 (controller + user): manual tests V2 and V3 (gate)

- [ ] **Step 1 (controller):**
  - build Release;
  - run `.\build.ps1 -Package`;
  - unpack the zip into an empty temporary folder;
  - list its `plugins\Milkdrop2\dance`, `models` and both `MODELS-LICENSE.md` files.

  The controller does not start the program.
- [ ] **Step 2 (controller):** Give the user this checklist, in English, with the package path.
  - **V2 (feet):**
    - music at 100–130 BPM, viewed from the front;
    - no visible ice skating; the feet planted or lightly tapping;
    - watch the Walking warm-up (planted-foot slide, carry-over) and the mocap clips (knees pumping fast).
  - **V3 (look):**
    - front-facing, calm, flowing, on the beat;
    - one main move at a time, and the switches inside phrases now blend;
    - no shaking with the bass;
    - F5 fps the same with the figure on and off;
    - the card text in Normal, Silence, Peak and free-run;
    - known tracker limits: 70 BPM with triplet hats can read about 106 BPM, and 170–175 BPM with strong off-beats reads 2/3. Note them; they are not M5 bugs.
  - **Controls:**
    - Ctrl+5 cycle, saved in the preset;
    - Ctrl+Shift+5;
    - Ctrl+6 through Auto and the 5 styles;
    - the View → Figure menu (Style, Activity);
    - the keys do nothing while the preset list search or a K/Y prompt is open.
  - **Robustness:**
    - Alt+Enter fullscreen toggle and a window resize with the figure on;
    - rename the build's `models` folder → `Figure: no model` and greyed items;
    - break one JSON in the build's `dance\` → the toast and dance-errors.txt; the next toggle retries after the fix;
    - a window drag of several seconds → no jump.
  - **Package:** the unpacked zip runs, and the figure works there.
- [ ] **Step 3:** The user's findings become one fix and tuning round (content and `tuning.json` within the V1 and Calm bounds; a clip prefilter only if V2 shows the knee pump or the slide). Re-run `.\build.ps1 -Test`, then repeat Step 2 for the items that changed.
- [ ] **Step 4:** M5 is done when the user signs off V2 and V3. Then the whole-branch review (most capable model) and one fix wave. Update `memory/phase17-carryover.md` (remove the M5 items) and the dashboard.

## Parallelism

| Wave | Tasks | Notes |
|---|---|---|
| — | 0 | The controller does it first |
| A | 1, 2, 3, 4, 6 | Independent files. Expected conflicts: only the `<ClCompile>` lists of `unit_tests.vcxproj` (Tasks 3 and 4 when they add tests) — the controller keeps both sides |
| B | 5, 7 | Task 5 needs 3 and 4 merged; Task 7 needs 1 and 3. Both touch `.vcxproj` files in different projects |
| C | 8 | Needs 1, 5, 6 and 7 |
| D | 9, then 10 | Task 10 is the user's gate |
