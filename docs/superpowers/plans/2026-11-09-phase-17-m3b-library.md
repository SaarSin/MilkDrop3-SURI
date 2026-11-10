# Phase 17 M3b: Dance Library Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship the remaining 12 motions and the Deep House and Trance styles (spec section 19), with phrases that read as dancing: the legs step, and each phrase changes move inside its 8 or 16 counts.

**Architecture:** Content only, plus one test change. Motions, phrases and styles are JSON under `content/dance/`, listed in `content/dance/index.json` and loaded by the existing loader and validator. The engine (M4) needs no change. `TestLibrary_SpecV1` gains a stepping rule for motions tagged `step`. The preview exporter writes one file per engine run, so the two new styles fit under the artifact file limit.

**Tech Stack:** JSON content (schema 3.1.0), C++17 unit tests (MSVC v143, Win32), the three.js preview in `docs/dance/preview/index.html`.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md`: section 19 (library), sections 4.1–4.8 (content formats), section 20 (tests C1 and V1), section 21 (M3b row).

**Order:** the user moved M3b before M5 on 2026-11-09. The new order is M4 → M3b → M5 → M6.

## Global Constraints

- C++17, MSVC v143, Win32 x86. `.\build.ps1 -Test` must print `0 failed`. `.\build.ps1` must print `Build OK` with only the two known C4477 warnings (plugin.cpp).
- LF line endings in every new or changed file.
- English only, in code, content and docs. no references to the old upstream version number anywhere.
- All content uses `"schemaVersion": "3.1.0"`. Ids are `<group>.<name>`: motions `core.*`, `house.*`, `hiphop.*`, `chillout.*`, `trance.*`; styles `<group>.style`; phrases `<style group>.<name>`.
- Style bands come from spec section 19:
  - Deep House: 110–125 BPM.
  - Trance: 125–145 BPM.
  - The existing bands stay: House 115–130, Hip-Hop 70–110 (half time), Chillout 60–100.
- Stepping moves stay in place, with no foot locking:
  - each foot's horizontal distance from neutral is at most 0.08 h;
  - while a foot is low (within 0.01 h of its cycle minimum), its horizontal speed is at most 0.15 h/s (V1).
- Calm: no track joint turns faster than 360 °/s at 130 BPM (`TestLibrary_Calm`).
- The validator caps an accent's weight at 0.5. Clip motions are never accents (spec 9.4 / K1).
- Look rule from the user's M3a review: moves must be clearly visible.
  - The main joints of a motion swing at least 15° at intensity 1.0.
  - `intensity.min` is at least 0.6 for track motions.
- Every motion, phrase and style is usable on the shipped model (`TestLibrary_AllUsableOnShippedModel`). Every shipped file loads with 0 errors (C1).
- The shipped model's licence is non-commercial. No new model or clip files.
- Git rules:
  - No `git stash`, `git reset` or checkout of another branch in a shared tree; each task works in its own worktree.
  - Commit trailer: `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
  - Implementers never merge or push.
- Agents never open, click or touch desktop windows.

## Review Focus

1. **A stepping motion composed with a primary on another region** (for example step-touch plus arm-wave) still keeps the feet in V1 bounds, because the legs belong only to the stepping layer. Pinned by Task 2's `TestLibrary_StepPhrasesV1`, which runs V1 on whole phrases that contain a `step` motion.
2. **A style whose BPM band overlaps another style's** (Deep House 110–125 and House 115–130; Trance 125–145 and House) must not make the Auto planner flip styles every run at 124 BPM. Pinned by Task 5's `TestLibrary_AutoStyleStable124`.
3. **The engine's half-time rate on Hip-Hop** (countRate 0.5) makes 1-count moves run at half speed. Hip-Hop phrases built from new 1-count motions must still pass Calm and V1 at both rates. Pinned by Task 3's `TestLibrary_HipHopHalfTime`.
4. **The dog-head character** (neck only) binds the new content without errors. A style whose phrases need legs is simply unusable for the dog, with no crash. Pinned by Task 5's `TestLibrary_DogBindsNewStyles`.
5. **Preview file size:** the six engine runs must stay under the 16,000,000-byte file limit. Pinned by Task 6. The exporter fails on any file at or over the limit.

## Rulings made while planning

- Ruling: motions tagged `step` may lift a foot up to 0.08 h, matching the horizontal bound. Sink stays at ≤ 0.01 h, and the spec's distance and low-foot-speed bounds apply unchanged. Why: a step needs a lifted foot, and the M3a lift bound of ≤ 0.01 h only made sense for non-stepping moves. If wrong: steps that look too high; tighten in the look review.
- Ruling: `trance.reach` and `trance.pulse-bounce` are track motions. The optional `Running` clip is not used, because running in place reads badly. If wrong: one clip-motion phrase to add later.
- Ruling: tasks that change a style pool regenerate the PL2 golden in their own worktree. After merging parallel tasks, the controller regenerates it once on the merged tree and checks that the diff is limited to the phrase picks. Why: parallel goldens conflict. If wrong: nothing; the golden is a snapshot.
- Ruling: parallel tasks each add their own lines to `content/dance/index.json`. The controller resolves the neighbouring-line conflicts at merge.

## Motion designs (Tasks 2–5 transcribe these into tracks)

Every motion has `kind: "tracks"` and `loop: true`. Keys are on counts, and interpolation is cubic unless the design says `step`.

The listed amplitudes are at intensity 1.0. Legs that carry no step counter-rotate the hips, as `house.jacking` does, so that planted feet stay put.

| Id | Counts | Tags | Move | Main joints and amplitude |
|---|---|---|---|---|
| `core.step-touch` | 2 | step, legs | Step right, touch the left foot beside it; then mirror. Hips shift ±0.03 h sideways (X) toward the standing leg. | Lifted thigh flexes 25° with knee 40° at the half count. Standing-leg thigh rolls to cancel the hip shift. Hips Z ±6°. |
| `core.two-step` | 4 | step, legs | Step-together, step-together: right foot lifts on counts 0 and 1, left on counts 2 and 3. Arms swing opposite. | Thigh 20°, knee 35°. UpperArm swing X ±20°. Hips Y-rotation ±8°. |
| `core.shoulder-roll` | 2 | arms, torso | Alternating shoulder rolls (circle in Y/Z). | Shoulder Z ±12° and X ±10°, a quarter cycle out of phase. Chest Y ±6°. |
| `core.head-isolation` | 2 | head | Head slides left and right with the chest still (a neck and head counter pair). | Neck Z ±12°, Head Z ∓6°, Head Y ±10°. |
| `core.arm-lift` | 4 | arms, hands-up | Both arms rise overhead over counts 0–2 and pulse on counts 2 and 3, then come down. | UpperArm Z from 0 to ∓150°. LowerArm X 20°. Chest X −8° (opens). |
| `house.shuffle` | 2 | step, legs | Running-man feel in place: one knee drives up while the other foot slides back a little. | Thigh 35°, knee 50°. Hips Y ±0.015 h bob each count. The sliding foot stays within V1. |
| `house.groove-step` | 4 | step, legs, torso | Side step with a chest bounce on every count. | As step-touch at 0.8 scale, plus Chest X ±8° per count. |
| `hiphop.rock` | 2 | torso | Rock back and forth from the hips, knees soft. | Hips X ±10°, Spine X ∓6°, knees 15° on the back rock. |
| `hiphop.body-roll` | 4 | torso, wave | Wave down the body: Head, then Chest, Spine, Hips, a quarter count apart. | Each joint X 12–18°, with Hips translation Z ±0.02 h. |
| `hiphop.chest-pop` | 1 | torso, hit | Chest pops forward on the beat and releases (`step` interpolation on the hit key). | Chest X 14°, Spine X 6°, Shoulders Z 6°. |
| `trance.pulse-bounce` | 1 | legs, bounce | Fast small bounce with the arms pumping on every count. | Knee 22°, thigh −11°, Hips Y −0.03 h. UpperArm X pump 30°. |
| `trance.reach` | 4 | arms, hands-up | One arm reaches up and out on counts 0–2, then the other. | UpperArm Z −120° and X −30°, LowerArm 15°. Chest Y ±10° toward the reach. |

## Phrase rules (Tasks 2–5)

- **Variety inside a phrase:** every new phrase changes something inside its length: a primary that changes at count 4 (8-count phrases) or count 8 (16-count phrases), or an arm or head primary on top of a leg primary.
- **Legs:** every new phrase outside Chillout moves the legs, through a `step` or bounce motion.
- **Fields:**
  - `lengthCounts` is 8 or 16;
  - `crossfadeCounts` is 2;
  - `repeat` is `{"min": 1, "max": 2}` for 16-count phrases and `{"min": 2, "max": 3}` for 8-count phrases;
  - `energy.target` is set from the style's feel.

---

### Task 1: Stepping rule in V1, and phrase-level V1

**Files:**
- Modify: `code/tests/dance/test_library.cpp` (`TestLibrary_SpecV1`, plus one new test)

**Interfaces:**
- Produces: the `step` tag rule. Tasks 2–5 tag their stepping motions `step`. A motion tagged `step` may lift a foot ≤ 0.08 h; every other limit is unchanged.
- Produces: `TestLibrary_StepPhrasesV1`. It runs the V1 measurement on every phrase that has a layer whose motion carries the `step` tag. It composes all of the phrase's layers over the phrase length plus one settle cycle, at activities 1.0 and 0.0, at 120 BPM and 60 fps. It skips with a printed note (not a failure) while no such phrase exists.

- [ ] **Step 1:** Refactor the V1 foot measurement in `TestLibrary_SpecV1` into a static helper `FootStats MeasureFeet(const RigModel&, const BoundCharacter&, const Registry&, const ActiveLayer* layers, int count, double counts, double settleCounts, float activity)`. `TestLibrary_SpecV1` keeps printing the same lines and still passes.
- [ ] **Step 2:** In `TestLibrary_SpecV1`, take the lift limit from `HasTag(m, "step") ? 0.08f : 0.01f`. Keep the sink limit at 0.01 and keep the distance (0.08) and low-foot-speed (0.15 h/s) limits.
- [ ] **Step 3:** Write `TestLibrary_StepPhrasesV1`. Produce the phrase's `ActiveLayer`s with a `RunPlayer` (runs.h: `Bind`, `Start`, `Update`, as `test_runs.cpp` does) so that accents, windows, weights and region masks match the engine. Apply the same limits; the lift limit is 0.08 because the phrase contains a step motion.
- [ ] **Step 4:** Run `.\build.ps1 -Test`. Expected: `0 failed`, and the new test prints its skip note.
- [ ] **Step 5:** Commit: `test(dance): V1 stepping rule and phrase-level V1 (M3b)`.

### Task 2: Core motions

**Files:**
- Create in `content/dance/motions/core/`: `step-touch.json`, `two-step.json`, `shoulder-roll.json`, `head-isolation.json`, `arm-lift.json`.
- Create in `content/dance/phrases/core/`: `step-and-roll.json` (16 counts: step-touch with shoulder-roll on 0–8, two-step with arm-lift on 8–16).
- Modify: `content/dance/index.json`; `code/tests/dance/test_library.cpp` (the `motions[]` list in `TestLibrary_Loads`).

**Interfaces:**
- Consumes: the `step` tag rule (Task 1).
- Produces: motion ids `core.step-touch`, `core.two-step`, `core.shoulder-roll`, `core.head-isolation`, `core.arm-lift`, used by Tasks 3–5. Phrase `core.step-and-roll` (tags: none). It is not added to any style pool here.

- [ ] **Step 1:** Add the five ids to `TestLibrary_Loads`' `motions[]`. Run it and expect it to FAIL with "missing motion core.step-touch".
- [ ] **Step 2:** Write the five motions from the design table.
  - `requiredJoints` lists the main joints.
  - Every other joint with a track goes in `optionalJoints`.
  - `fallback`: steps fall back to `["core.knee-bounce", "core.sway"]`; arm and head moves fall back to `["core.arm-wave"]` or `["core.head-nod"]`.
- [ ] **Step 3:** Write the phrase and add every new file to `index.json`.
- [ ] **Step 4:** Run `.\build.ps1 -Test`. Expected: `0 failed`.
  - V1 and Calm print a line for each new motion.
  - `TestLibrary_StepPhrasesV1` now measures `core.step-and-roll`.
- [ ] **Step 5:** Tune amplitudes until V1, Calm and the 15° look rule all hold. Record the final V1 numbers in the commit message.
- [ ] **Step 6:** Commit: `content(dance): core step-touch, two-step, shoulder-roll, head-isolation, arm-lift (M3b)`.

### Task 3: House and Hip-Hop motions and phrases

**Files:**
- Create: `content/dance/motions/house/shuffle.json`, `content/dance/motions/house/groove-step.json`, `content/dance/motions/hiphop/rock.json`, `content/dance/motions/hiphop/body-roll.json`, `content/dance/motions/hiphop/chest-pop.json`.
- Create phrases:
  - `content/dance/phrases/house/shuffle-eight.json` (shuffle 0–4, groove-step 4–8, head-nod accent);
  - `content/dance/phrases/house/step-and-jack.json` (16 counts: step-touch with arm-wave 0–8, jacking with shoulder-roll 8–16);
  - `content/dance/phrases/hiphop/rock-and-pop.json` (rock 0–4, chest-pop with bounce 4–8);
  - `content/dance/phrases/hiphop/roll-and-step.json` (16 counts: body-roll 0–8, two-step with head-isolation 8–16).
- Modify: `content/dance/styles/house.json` and `content/dance/styles/hiphop.json` (add the new phrases to the pools; the existing weights stay); `content/dance/index.json`; `code/tests/dance/test_library.cpp`; `code/tests/dance/fixtures/snapshots/engine-120s.txt` (regenerated).

**Interfaces:**
- Consumes: the Task 2 motion ids. A Task 3 worktree starts with Task 2 merged.
- Produces: the five motion ids above; the phrase ids `house.shuffle-eight`, `house.step-and-jack`, `hiphop.rock-and-pop` and `hiphop.roll-and-step`.

- [ ] **Step 1:** Add the five motion ids to `TestLibrary_Loads`. Add `TestLibrary_HipHopHalfTime`: for every phrase in `hiphop.style`'s pool, run Calm and V1 at count rate 0.5 (counts advance at half speed). Run both and expect them to FAIL on the missing motions.
- [ ] **Step 2:** Write the motions and phrases, add them to the pools and index, and tune until V1, Calm and the look rule hold.
- [ ] **Step 3:** Run `unit_tests.exe --write-golden` and then `.\build.ps1 -Test`. Expected: `0 failed`. The golden diff only changes phrase picks.
- [ ] **Step 4:** Commit: `content(dance): house shuffle and groove-step, hip-hop rock, body-roll and chest-pop, new phrases (M3b)`.

### Task 4: Trance motions and style

**Files:**
- Create: `content/dance/motions/trance/pulse-bounce.json`, `content/dance/motions/trance/reach.json`, `content/dance/styles/trance.json`.
- Create phrases in `content/dance/phrases/trance/`:
  - `pulse-eight.json` (pulse-bounce, reach accent 4–8);
  - `reach-and-pulse.json` (16 counts: pulse-bounce with reach 0–8, step-touch with arm-lift 8–16);
  - `hands-up.json` (arm-lift with pulse-bounce, for high energy).
- Modify: `content/dance/index.json`; `code/tests/dance/test_library.cpp`.

**Interfaces:**
- Consumes: the Task 2 motion ids.
- Produces: style `trance.style`.
  - `name`: `"Trance"`;
  - `bpmRange`: `{"min": 125, "max": 145}`;
  - `countRates`: `[1, 0.5]`;
  - `energy`: `{"target": 0.75, "width": 0.5}`;
  - `minConfidence`: 0.5;
  - pool weights: pulse-eight 4, reach-and-pulse 3, hands-up 2.

- [ ] **Step 1:** Add the ids to `TestLibrary_Loads`. Run it and expect it to FAIL.
- [ ] **Step 2:** Write the files and tune them.
- [ ] **Step 3:** Run `.\build.ps1 -Test`. Expected: `0 failed`.
- [ ] **Step 4:** Commit: `content(dance): trance pulse-bounce, reach and style (M3b)`.

### Task 5: Deep House style, Chillout phrases, style stability

**Files:**
- Create: `content/dance/styles/deephouse.json`.
- Create phrases in `content/dance/phrases/deephouse/`:
  - `groove-eight.json` (groove-step with head-nod accent);
  - `roll-and-two-step.json` (16 counts: two-step with shoulder-roll 0–8, body-wave with step-touch 8–16);
  - `smooth-sway.json` (sway with head-isolation, low energy).
- Create: `content/dance/phrases/chillout/shoulder-float.json` (slow-wave with shoulder-roll, then head-isolation on 8–16; no legs needed).
- Modify: `content/dance/styles/chillout.json` (pool + shoulder-float, weight 2); `content/dance/index.json`; `code/tests/dance/test_library.cpp`; the golden.

**Interfaces:**
- Consumes: all motion ids from Tasks 2 and 3. The worktree starts with Tasks 2–4 merged.
- Produces: style `deephouse.style`.
  - `name`: `"Deep House"`;
  - `bpmRange`: `{"min": 110, "max": 125}`;
  - `countRates`: `[1, 0.5]`;
  - `energy`: `{"target": 0.5, "width": 0.5}`;
  - `minConfidence`: 0.5;
  - pool weights: groove-eight 4, roll-and-two-step 3, smooth-sway 2.

- [ ] **Step 1:** Write `TestLibrary_AutoStyleStable124`.
  - Run a `DanceEngine` in Auto (no style lock, seed 1) on a steady 124 BPM synthetic snapshot at energy 0.6 for 120 s, building the `MusicSnapshot`s the way test_engine.cpp does (copy its small snapshot builder into test_library.cpp; do not share headers).
  - Assert that the style changes at most 3 times after the first 20 s.
  - Assert that no two style changes are less than `styleHoldCounts` apart.

  Write `TestLibrary_DogBindsNewStyles`: binding `characters/dog-head.json` reports no errors, and every phrase is usable or reported unusable with a reason. Run both and expect them to FAIL on the missing style.
- [ ] **Step 2:** Write the files.
  - If `AutoStyleStable124` fails, tune only the content: style `energy` and band edges inside the spec bands.
  - Never change `styleSwitchRatio` or engine code. Record what was changed.
- [ ] **Step 3:** Run `--write-golden`, then `.\build.ps1 -Test`. Expected: `0 failed`.
- [ ] **Step 4:** Commit: `content(dance): deep house style, chillout shoulder-float, Auto style stability test (M3b)`.

### Task 6: Preview with six engine runs, then the user's look review

**Files:**
- Modify: `code/tests/dance/dance_preview.cpp`, `docs/dance/preview/index.html`, `tools/dance-preview.ps1`.

**Interfaces:**
- Consumes: the whole library.
- Produces the preview files:
  - `preview.json` (phrase clips);
  - `preview-engine-<n>.json`, one file per engine run (`n` = 0..k, in the exporter's order), each under 16,000,000 bytes;
  - `preview-engines.json`: `{"files": ["preview-engine-0.json", ...]}`.
- The viewer reads `preview-engines.json`. If it is missing, it falls back to `preview-engine.json`, and if that is missing, it uses phrase clips only. It loads the engine files in parallel and keeps their order in the "Engine run" list.
- The Auto script gains a 140 BPM, 0.8-energy segment (20 s) before its drop, so that Trance appears.

- [ ] **Step 1:** Change the exporter and viewer, and extend `preview_timeline_check.js` for the file-list fallback (a pure helper `engineFilesOf(listJson)` between BEGIN/END markers). Run the check and expect it to print OK.
- [ ] **Step 2:** Run `tools\dance-preview.ps1`. Expected: `0 failed`; every file under 16,000,000 bytes; sizes printed.
- [ ] **Step 3:** Commit: `preview(dance): one file per engine run, Deep House and Trance runs (M3b)`.
- [ ] **Step 4 (controller):** port the viewer change to the artifact copy (`preview-pub`) and publish it as a new version of https://claude.ai/artifact/1VN8cX5BWdsHhEutkq1QdF. Ask the user to judge:
  - whether the new phrases read as dancing;
  - the steps;
  - Deep House and Trance;
  - the beat, using the Drums option.

  Their notes drive one tuning round of the content only. The round must stay inside the V1 and Calm bounds and end with a republish.

### Final

The whole-milestone review runs on the most capable model, over the range from this plan's commit to HEAD. Then one fix wave, then the ledger's rulings listed to the user. Memory (phase17-carryover, branches-and-open-work) and the dashboard are updated. M5 (integration) follows.
