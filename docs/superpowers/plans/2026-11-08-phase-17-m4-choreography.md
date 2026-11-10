# Phase 17 M4: Choreography Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make the figure dance a sequence instead of one looping phrase:
- phrase runs, the minimum hold and crossfades;
- the deterministic planner and the automatic style choice;
- the fallback chain;
- one `DanceEngine` that ties the clock, the states, the planner and the composer together.

M4 ends with a preview of whole engine runs, so the user can review and tune how moves are combined.

**Architecture:**
- **Composer split:** `PoseComposer` is split into a stateless layer pass, a pose blend and a stateful post-process, so a crossfade can blend two raw poses and post-process the visible result once (§7.5, §8.5).
- **New files in `code/vis_milk2/dance/`:**
  - `runs.*`: one playing run and the crossfade between runs;
  - `planner.*`: phrase scores, style choice and the fallback chain, all pure functions plus a small history;
  - `engine.*`: `DanceEngine` from §3.
- **Not yet:** no MilkDrop integration (M5) and no content reload (13.5, M6). `LoadContent` here loads once, before `Start`.

**Tech Stack:** MSVC v143, C++17, `mini_test.h`, and three.js for the preview page only.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` v3.1. Read §3, §7.3–§7.5, §8 (all), §10, §12, §13.1–§13.3 and §20 (T1, T2, T4–T7, PL1–PL4, S5, E2).

## Global Constraints

- **Code rules:**
  - C++17, Win32 x86, MSVC v143.
  - All new code lives in `namespace dance`.
  - No `<windows.h>` and no D3D in `dance/`.
  - Include style: `#include "dance/<file>.h"`.
- **Build check:** `.\build.ps1 -Test` must print `0 failed`, and `.\build.ps1` must print `Build OK`. The only warnings allowed are the two existing C4477 warnings.
- **Per frame:** `DanceEngine::Update` and everything it calls allocate nothing, throw nothing and touch no files (§3, §18). Every buffer is sized in `RegisterCharacter`. `Status()` returns pointers into the registry and copies no strings.
- **Frame order** (architecture.md): the caller adds audio to the tracker, takes one `Snapshot(latencyMs)` and passes it to `Update`. Inside `Update`, `clock.Update` and `state.Update` get the same snapshot and dt, and then the runs, the planner and the composer run. The snapshot and `BeatPosition` both mean "now".
- **Intensity:** use `MusicalClock::IntensityFactorSmoothed()`.
- **Conventions:** spec §6.1–§6.4, unchanged; per-frame pose calls pass `correction = nullptr`.
- **Line endings:** new and touched files use LF, except the spec, which keeps its CRLF. Check with `git cat-file -p HEAD:<path> | tr -cd '\r' | wc -c`, which must print `0`.
- **Docs:** in English; no references to the old upstream version number anywhere.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Rulings made while planning

- **Composer split (M3a final review, I4):** `ComposeLayers` (no state, joint limits included), `BlendPoses`, and `PostProcess` (speed limit and smoothing, with state). `Compose` stays as a wrapper with today's behaviour, so every M3a test keeps passing.
- **Files:** `runs.*` and `planner.*` instead of the spec's single `planner.*`, and `compose.*` keeps the spec's `blend.*` role. This keeps each file to one job. It costs nothing if wrong.
- **Clip time across repeats:** a layer that covers the whole phrase (`start == 0` and `end == lengthCounts`) keeps its clip time and its track count across the repeats of one run, instead of restarting at each phrase boundary. Otherwise a 16-count clip would pop every 16 counts. §9.2 ("t = 0 when its layer starts") still holds for the run's first play and for partial layers. If this is wrong, a clip loops at its own length inside long runs.
- **Minimum hold:** the run adds whole phrases until at least `minRunSec` has passed. In T5's case that is exactly the one extra phrase §8.4 names. If this is wrong, a very short phrase can repeat more than once.
- **Grid start after a state change:** a run started by a state change sets `runStartBeat = floor(beatPosition · countRate) / countRate`. It starts at count `frac`, and its boundaries stay on beats (needed for T1). If this is wrong, the first phrase after a state change is up to one count short, and the state fade hides it.
- **Smoothing lag (M3a review, M6):** smoothing at τ = 0.12 s delays a 1-count move by about 75–100 ms and halves it. The run evaluates track motions at `count + leadCounts`, with `leadCounts = smoothingSec · bpmS / 60 · countRate`. `tuning.json` `smoothingSec` goes from 0.12 to 0.09 (first planned as 0.06; 0.06 broke the hiphop feet bound, ledger ruling A). The user judges the result in Task 7.
- **States pick their phrase with the planner's score,** restricted to the `core` pool entries carrying the state's tag (`idle`, `warmup` or `peak`; `free-run` in free-run mode), with novelty and the same PRNG.
- **Built-in descriptors' safe motion:** `MixamoDescriptor` and `GenericDescriptor` set `fallback = ["clip.idle", "core.sway", "core.head-nod"]`. Ids that are not in the registry are skipped.
- **Determinism golden (PL2):** a text file `code/tests/dance/fixtures/snapshots/engine-120s.txt`, one line per second: `<second> <state> <phrase id> <fnv1a-64 of the output pose bytes, hex>`. It is produced by the Release x86 build. The test prints a diff and fails when a line differs. Regenerate it with `unit_tests.exe --write-golden` only when a change of output is intended, and say so in the commit message.

## Review Focus

1. **The tempo jumps in the middle of a crossfade.** The fade length stays fixed (§13.3), the weight stays monotonic, and the visible pose never jumps. Test `TestRuns_FadeLengthFixedAtStart` (Task 4).
2. **Two state changes within one fade** (silence, then the music returns 0.5 s later). The frozen-pose rule applies both times, and the pose step stays within the speed limit. Test `TestEngine_DoubleStateChangeNoJump` (Task 6).
3. **A style whose pool has no usable phrase for this rig** (the dog fixture with House). The style falls back along `fallbackStyle`, then to the safe motion, and never plays neutral while a usable motion exists. Test `TestPlanner_DogFallsBackToSafeMotion` (Task 5).
4. **No tempo at all** (`bpmS` = 0 at start-up and in free-run). `bpmFit` = 0.5 with r = 1, a fade lasts `fade.maxSec`, and nothing divides by zero. Test `TestPlanner_ZeroBpm` (Task 5), with the fade case in `TestRuns_ZeroBpmFade` (Task 4).
5. **A two-hour session.** `beatPosition` and the counts stay exact, the history ring does not grow, and allocation stays at zero. Test `TestEngine_LongSessionNoAllocation` (Task 6) simulates 2 h at 30 fps with a counting allocator hook (or the `CapacitySignature` pattern of M3a).

---

### Task 1: Tempo fix at 128 BPM with off-beat claps (carry-over from M2)

**Files:**
- Modify: `code/vis_milk2/dance/beat_tracker.cpp` (and `.h` if a constant moves)
- Modify: `code/vis_milk2/dance/musical_clock.cpp`
- Test: `code/tests/dance/test_timing.cpp`, `code/tests/dance/test_clock.cpp`

**Interfaces:**
- Consumes: `BeatTracker`, `MusicalClock` (M2), unchanged signatures.
- Produces: no new API.

The problem:
- **What happens:** at 128 BPM, with off-beat onsets at 0.8 of the kick's strength, the tempo estimate flips to 2/3 tempo (about 85.5 BPM) for about 0.5 s every 3.75 s, so the clock errs by about 107 ms.
- **What failed:** a 3:2 guard made it worse in M2.
- **The tripwire:** `test_timing.cpp` holds this case only to the tracker phase, and `CHECK(r.tempoGlitchFrames > 0)` fails once the flip is fixed.

- [ ] **Step 1: Turn the tripwire into the real test.** In the 128 BPM, 0.8 off-beat case, require `tempoGlitchFrames == 0` and a clock error of at most 25 ms after 5 s, the same bound as the other cases. Run `.\build.ps1 -Test`. Expected: this case FAILS.
- [ ] **Step 2: Find the cause** with the existing diagnostics in `test_timing.cpp`. Print the autocorrelation peaks near 128 and 85.3 BPM at the flip frames. Write the cause in the commit message.
- [ ] **Step 3: Fix it in the estimator.** Candidates: weight the autocorrelation by a prior around the current `bpmS`, or require a 3:2 or 2:3 jump to persist like the octave guard (4 s). Every other case in `test_timing.cpp` and `test_beat.cpp` must stay green, unloosened.
- [ ] **Step 4: Recovery ramp (M2 carry-over).**
  - **Test:** `TestClock_RecoveryFromFreeRunViaHeld`: confidence 0.3 for 6 s at 120 BPM (free-run, clock at 90), then 0.55 for 1 s (held), then 0.9. Within 3 s of the 0.9 step, `SmoothedBpm()` is within 1 BPM of 120. It must not crawl from 90 with τ = 2 s after passing through held.
  - **Fix:** the snap of `bpmS` to the tracker's bpm also applies when leaving held, if the previous mode was free-run.
- [ ] **Step 5:** Run `.\build.ps1 -Test` (expect `0 failed`), then commit `fix(dance): 128 BPM off-beat tempo flip; recovery from free-run through held`.

### Task 2: Composer split (§7.4, §7.5)

**Files:**
- Modify: `code/vis_milk2/dance/compose.h/.cpp`
- Test: `code/tests/dance/test_compose.cpp`

**Interfaces:**
- Consumes: M3a `PoseComposer`, `ActiveLayer`.
- Produces:

```cpp
// compose.h, class PoseComposer (Bind unchanged; it sizes the buffers below too)
void ComposeLayers(const Registry& reg, const ActiveLayer* layers, int count, float activity,
                   float intensityFactor, Pose* raw);               // 7.4 + joint limits (7.5 step 1); no state
void PostProcess(const Pose& raw, float dtSec, Pose* out);          // speed limit + smoothing (7.5 steps 2-3), stateful
void Compose(...);                                                  // unchanged signature = ComposeLayers + PostProcess
// free functions
void BlendPoses(const Pose& a, const Pose& b, float w, Pose* out); // per joint: slerp R, lerp T and S; w clamped 0..1
unsigned LayerRegionMask(const Registry& reg, const Motion& m, const Layer& l); // l.regions if set, else the regions m touches (7.1)
```

- `ComposeLayers` intersects a clip layer's `regionMask` with the clip motion's declared regions (M3a review, M2).
- `out` and `raw` must already be sized by the caller; size mismatch → no write. `BlendPoses` aliasing `out == &a` is allowed.

- [ ] **Step 1: Write the failing tests:**
  - `TestCompose_SplitEqualsCompose`: for 3 shipped phrases over 120 frames, `ComposeLayers` followed by `PostProcess` is bit-identical to `Compose`.
  - `TestCompose_BlendEndpoints`: `BlendPoses(a,b,0) == a` and `(a,b,1) == b`, to within 1e-6, and w = 0.5 of two 90° rotations gives 45°.
  - `TestCompose_PostProcessAfterBlend`: a 180° step between two raw poses blended at w 0→1 in one frame moves at most 12° in that frame at 60 fps (L3 on the blended path).
  - `TestCompose_ClipMaskIntersect`: a clip layer passed `kAllRegions` writes only its declared regions.
  - `TestCompose_RegionMaskHelper`: `LayerRegionMask` for `core.arm-wave` = rightArm, for `house.jacking` = core | head | leftLeg | rightLeg, and the layer's `regions` win when they are set.
- [ ] **Step 2:** Run `.\build.ps1 -Test`. Expected: compile errors or FAIL for the new tests only.
- [ ] **Step 3: Implement.** Move the code; do not duplicate it. `Compose` calls the two halves. `CapacitySignature` covers the new buffers.
- [ ] **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`; every M3a compose test must be unchanged.
- [ ] **Step 5:** Commit `refactor(dance): split the composer into layers, blend and post-process`.

### Task 3: Run player (§8.3, §8.4, §9.2)

**Files:**
- Create: `code/vis_milk2/dance/runs.h/.cpp` (this task adds `RunPlayer`; Task 4 adds `Crossfade` to the same files)
- Create: `code/tests/dance/test_runs.cpp` (and add it to `code/tests/unit_tests.vcxproj` and `.filters` next to the other `dance\` tests)
- Modify: `content/dance/tuning.json` (`smoothingSec` 0.09 (planned as 0.06; 0.06 broke the hiphop feet bound, ruling A))

**Interfaces:**
- Consumes: `Registry`, `Phrase`, `Layer`, `BoundCharacter` (usability), `ClipPlayer`, `ActiveLayer`, `LayerRegionMask` (Task 2).
- Produces:

```cpp
struct RunPlan { int phrase; float countRate; int plays; };        // plays = min + round((max-min)*(1-activity)), 8.3
int RunPlays(const Phrase& p, float activity);

class RunPlayer {
public:
    void Bind(const Registry& reg, const BoundCharacter& bc);     // sizes ClipPlayers (kMaxComposeLayers)
    void Start(const RunPlan& plan, double startBeat, double nowSec);
    // advances clip players; fills layers (usable ones only, unusable accents dropped, 13.2) and returns their count
    int  Update(double beatPosition, double nowSec, float dtSec, float bpmS, float leadCounts, ActiveLayer* layers);
    bool AtEnd(double beatPosition, double nowSec) const;          // last boundary reached and nowSec-start >= minRunSec
    double EndBeat(double nowSec) const;                           // beat of the boundary at which AtEnd becomes true
    int  Phrase() const; float CountRate() const; double StartBeat() const;
    double CountInPhrase(double beatPosition) const;               // fmod((beat - startBeat) * countRate, lengthCounts)
};
```

- `count = (beatPosition − startBeat) · countRate` (§8.1).
- A layer is active while `start ≤ countInPhrase < end`.
- A layer's own count is `countInPhrase − start`, except that a whole-phrase layer counts from the run start (ruling).
- Clip players restart when a partial layer becomes active, and once per run for whole-phrase layers.
- Track layers receive `count + leadCounts`.

- [ ] **Step 1: Write the failing tests:**
  - `TestRuns_T4_RepeatByActivity`: `repeat {2,4}` gives 4 plays at activity 0 and 2 at activity 1 (and 3 at 0.5, rounded half away from zero).
  - `TestRuns_T5_MinHold`: an 8-count phrase, 1 play, at 128 BPM (3.75 s) with `minRunSec` 8 → `AtEnd` first true at 24 counts, i.e. after 2 more phrases, not before 8 s.
  - `TestRuns_LayerSpans`: `house.basic-eight`'s accent is active only for counts [4, 8) of each play.
  - `TestRuns_ClipKeepsTimeAcrossRepeats`: `house.hand-sway` (16 counts, `clip.house`) at 124 BPM: the clip time is continuous across the 16-count boundary (difference ≤ 2 · dt · rate).
  - `TestRuns_PartialClipRestarts`: a partial clip layer (in-memory phrase) restarts at time 0 at each of its starts.
  - `TestRuns_BoundariesInCounts`: a tempo step 100 → 128 at count 5 does not move the boundary at count 8, measured in counts.
  - `TestRuns_HalfTime`: with `countRate` 0.5 an 8-count phrase lasts 16 beats.
  - `TestRuns_NoAllocation`: 10 000 updates leave `CapacitySignature`-style buffer addresses unchanged.
- [ ] **Step 2:** Run the tests and expect FAIL.
- [ ] **Step 3:** Implement `runs.h/.cpp`.
- [ ] **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`. Re-run `TestLibrary_SpecV1` and `TestLibrary_Calm` after the `smoothingSec` change; if the feet bound fails, retune only the Hips dip in the three bounce motions.
- [ ] **Step 5:** Commit `feat(dance): phrase runs, repeats and the minimum hold`.

### Task 4: Crossfade and frozen pose (§8.5)

**Files:**
- Modify: `code/vis_milk2/dance/runs.h/.cpp`
- Test: `code/tests/dance/test_runs.cpp`

**Interfaces:**
- Consumes: `BlendPoses`, `PoseComposer::ComposeLayers`/`PostProcess` (Task 2), `RunPlayer` (Task 3).
- Produces:

```cpp
float CrossfadeSeconds(float crossfadeCounts, float bpmS, const FadeTuning& f);  // counts*60/bpmS clamped; bpmS<=0 -> f.maxSec
float Smoothstep01(float x);

class Crossfade {
public:
    void Bind(int jointCount);                                   // sizes the frozen pose
    void Start(float seconds);                                   // the outgoing source is the live outgoing run
    void Retarget(const Pose& visible, float seconds);           // copies visible into the frozen pose; source = frozen
    void Advance(float dtSec);
    bool Active() const; float Weight() const;                   // smoothstep of elapsed/seconds
    bool FromFrozen() const; const Pose& Frozen() const;
};
```

- [ ] **Step 1: Write the failing tests:**
  - `TestRuns_T6_FadeSeconds`: 2 counts at 120 BPM give 1.2 s (minimum), 4 counts at 100 give 2.4 s, 8 counts at 60 give 3.0 s (maximum). The weight at half time is 0.5 and follows smoothstep at 0.25 (0.15625).
  - `TestRuns_T7_RetargetNoJump`: in the middle of a fade from A to B, retarget to C. On that frame the visible pose (blended, then post-processed) differs from the previous frame's by no more than one frame of normal motion, and from the frozen copy by ≤ 1e-5 before post-processing.
  - `TestRuns_FadeLengthFixedAtStart`: a tempo change during the fade does not change its length.
  - `TestRuns_ZeroBpmFade`: `CrossfadeSeconds(2, 0, …)` = 3.0, with no NaN.
- [ ] **Step 2:** Run and expect FAIL. **Step 3:** Implement. **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`.
- [ ] **Step 5:** Commit `feat(dance): crossfades and the frozen-pose retarget`.

### Task 5: Planner (§10, §13.2)

**Files:**
- Create: `code/vis_milk2/dance/planner.h/.cpp`
- Create: `code/tests/dance/test_planner.cpp` (add it to the test project)
- Modify: `code/vis_milk2/dance/bind.cpp` (built-in descriptor fallback, per the ruling)

**Interfaces:**
- Consumes: `Registry`, `Style`, `Phrase`, `BoundCharacter.phraseUsable/motionUsable`, `SeededRandom`, `RunPlan` (Task 3).
- Produces:

```cpp
float Fit(float x, float lo, float hi);                                       // 10.2
struct BpmFit { float value; float countRate; };
BpmFit PhraseBpmFit(const Style& s, float bpmS);                              // bpmS<=0 -> {0.5, 1}
float EnergyFit(float energy, float target, float width);
float ActivityFit(float phraseIntensity, float activity);
class RunHistory { public: void Push(int phrase); float Novelty(int phrase) const; void Clear(); };  // ring of 8
float PhraseScore(const Phrase& p, float poolWeight, float bpmFit, float energy, float activity, float novelty);
// draws from the pool (only usable phrases, optionally only those with `tag`); returns false when sum is 0
bool PickPhrase(const Registry& reg, const BoundCharacter& bc, int style, const char* tag, float bpmS, float energy,
                float activity, const RunHistory& h, SeededRandom* rng, RunPlan* out);
float StyleScore(const Style& s, float bpmS, float energy, float confidence);   // 10.3
// best dance style; at start (current < 0) no hysteresis
int ChooseStyle(const Registry& reg, int current, double countsInStyle, double secondsInStyle, float bpmS, float energy,
                float confidence, const Tuning& t);
bool ShouldSwitchStyle(float sBest, float sCurrent, double countsInStyle, double secondsInStyle, const Tuning& t);
// 13.2: style pool -> fallbackStyle chain -> safe motion (one-layer, 8 counts) -> neutral (returns false; NO_ELIGIBLE_CONTENT)
enum class PlanSource { Pool, FallbackStyle, SafeMotion, Neutral };
PlanSource PlanRun(/* the PickPhrase inputs */, RunPlan* out, int* safeMotion);
```

- The safe motion plays as a synthetic one-layer, 8-count primary phrase. `RunPlan` gets `phrase = -1`, and `RunPlayer` accepts a `safeMotion` index for that case; add `RunPlayer::StartSafe(int motion, double startBeat, double nowSec)` in this task.
- Ties in `ChooseStyle` go to the earlier style in content order.

- [ ] **Step 1: Write the failing tests:**
  - `TestPlanner_PL1_Formulas`: hand-computed values to 1e-6:
    - `Fit(135,115,130) = exp(-0.25)`;
    - Hip-Hop at bpmS 180 → r = 0.5, 90 in range, value 0.8;
    - `EnergyFit(0.9,0.6,0.5) = exp(-0.36)`;
    - `ActivityFit(0.6,0.65) = 0.96`, and `ActivityFit(0, 1) = 0.2`;
    - novelty 0.3, 0.6 and 1;
    - one full `PhraseScore`.
  - `TestPlanner_PL3_Novelty`: 50 runs with 3 equal phrases (in-memory registry), seed 1..20: no phrase plays three runs in a row.
  - `TestPlanner_PL4_Hysteresis`: `ShouldSwitchStyle(1.2, 1.0, 16, 8, t)` is false; `(1.31, 1.0, 16, 8, t)` is true; `(1.31, 1.0, 15, 8, t)` is false; `(1.31, 1.0, 16, 7.9, t)` is false. The test uses 1.31, not 1.3, because at exactly 1.3 the bound `1.0 · 1.25 + 0.05` is a float-equality case. Note that `S ≤ 1` for real styles, so the `+ 0.05` makes a switch from a style whose S is below 1 need more than 1.3×.
  - `TestPlanner_StyleAtStart`: at 124 BPM and energy 0.6, House is chosen; at 90 BPM, Hip-Hop.
  - `TestPlanner_E2_Chain`: an empty pool → the `fallbackStyle` pool; nothing usable → the safe motion; no safe motion → `Neutral`. No exception.
  - `TestPlanner_DogFallsBackToSafeMotion` (Review Focus 3): the dog fixture with House → `SafeMotion` with `core.head-nod`.
  - `TestPlanner_ZeroBpm` (Review Focus 4).
  - `TestPlanner_Deterministic`: the same seed gives the same 30-run sequence; another seed gives a different one.
- [ ] **Step 2:** Run and expect FAIL. **Step 3:** Implement. **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`.
- [ ] **Step 5:** Commit `feat(dance): planner scores, style choice and the fallback chain`.

### Task 6: DanceEngine (§3, §8.5, §12, §13.1)

**Files:**
- Create: `code/vis_milk2/dance/engine.h/.cpp`
- Create: `code/tests/dance/test_engine.cpp` (add it to the test project) and `code/tests/dance/fixtures/snapshots/engine-120s.txt`
- Modify: `code/tests/` main or `mini_test` entry for `--write-golden` (follow how `--dance-preview` is wired)
- Modify: `docs/dance/architecture.md` (the M4 section: frame order, runs, fades, planner)

**Interfaces:**
- Consumes: everything above, plus `MusicalClock`, `DanceStateMachine`, `ChooseDescriptor`/`BindCharacter`, `LoadContent`.
- Produces:

```cpp
struct SessionConfig { std::string styleId; uint64_t seed; float activity = 0.65f; };
struct EngineStatus {
    DanceState state; TimingMode mode; float bpm;            // bpm = SmoothedBpm
    const char* styleId; const char* styleName; const char* phraseId;   // "" when none; point into the registry
    bool styleLocked; bool fading;
    const char* status;                                        // "OK" | "NO_ELIGIBLE_CONTENT" | "RIG_UNSUPPORTED" | "NOT_STARTED"
    int nonFinite;
};
class DanceEngine {
public:
    bool LoadContent(const std::wstring& root, Diagnostics* diag);       // only while stopped in M4
    CompatibilityReport RegisterCharacter(const RigModel& rig, const Character* sidecar, const std::string& modelFileName);
    void Start(const SessionConfig& s);
    void Update(const MusicSnapshot& m, float dtSec, Pose* out);
    void SetStyle(const std::string& styleId);   // "" = Auto; applied at the next run end; unknown id -> Auto
    void SetActivity(float a);                   // clamped 0..1; affects the next run's plays and the intensities now
    void Stop();
    EngineStatus Status() const;
    double BeatPosition() const;                 // tests
};
```

**Update, per frame:**
1. `SanitizeDt`.
2. `clock.Update(m, dt)` and `state.Update(m, dt)`.
3. **On a state change:**
   - pick the state's phrase (Task 5 ruling), or the planner's when returning to `Normal`;
   - start a new run on the grid (ruling);
   - the fade uses `stateFadeSec`, via `Retarget` if a fade is active.
4. **Else, in Normal, when the run is at its end:**
   - choose the style, unless it is locked (Silence, WarmUp and Peak still apply, S5);
   - plan a run, starting at the outgoing run's `EndBeat`;
   - start the fade with `CrossfadeSeconds` of the incoming phrase.
5. **In free-run in Normal:** plan only `free-run` phrases of `core`.
   - **Returning to `Normal`:** the planner runs at once. The current style is kept if it still has a usable phrase; otherwise `ChooseStyle` runs with `current = -1`, with no hysteresis (§12).
6. **Compose:**
   - the outgoing (or frozen) raw pose and the incoming raw pose → `BlendPoses` → `PostProcess` → `out`;
   - without a fade, the incoming one alone.
   - The outgoing run keeps advancing during the fade.

- [ ] **Step 1: Write the failing tests:**
  - `TestEngine_T1_BoundariesOnBeat`: a synthetic onset track at steady 120 BPM through `BeatTracker` → `Snapshot` → `Update` for 60 s at 60 fps. After 5 s every run boundary falls within 20 ms of a true beat.
  - `TestEngine_T2_TempoStep`: a step 100 → 128 BPM.
    - `BeatPosition` stays monotonic.
    - No boundary moves in counts.
    - No output joint turns faster than `maxJointSpeedDegPerSec` (+1 %) between frames.
  - `TestEngine_S5_LockKeepsSilence`: lock House, then 3 s of silence → `Silence`. When the music returns: `WarmUp`, then `Normal` with House.
  - `TestEngine_StatesPlayTaggedPhrases`: Silence plays `core.idle`, WarmUp `core.warmup`, a drop in Normal `core.peak`, and free-run `core.free-run`.
  - `TestEngine_PL2_Golden`: seed 42, a scripted 120 s snapshot sequence (fixed in the test: 20 s at 124 BPM with energy 0.6, then 90 BPM, then 3 s silence, a drop at 70 s, then confidence 0.3 for 6 s) → it matches `engine-120s.txt` line for line. Seed 43 gives a different phrase sequence.
  - `TestEngine_DoubleStateChangeNoJump` (Review Focus 2).
  - `TestEngine_LongSessionNoAllocation` (Review Focus 5).
  - `TestEngine_E1_BadInputs`: NaN or huge dt, bpm and energy give finite poses and no exception; dt 1.0 behaves like 0.25.
  - `TestEngine_NoContent`: a rig with nothing usable gives status `NO_ELIGIBLE_CONTENT` and the neutral pose.
- [ ] **Step 2:** Run and expect FAIL. **Step 3:** Implement, then write the golden with `--write-golden` once the other tests pass. **Step 4:** Run `.\build.ps1 -Test` and expect `0 failed`.
- [ ] **Step 5:** Commit `feat(dance): DanceEngine ties clock, states, runs, planner and composer`.

### Task 7: Engine preview and the user's combination review

**Files:**
- Modify: `code/tests/dance/dance_preview.cpp` (a new mode `--dance-preview-engine <out.json>`)
- Modify: `docs/dance/preview/index.html` and `tools/dance-preview.ps1`
- Possibly modify: `content/dance/**` (the tuning round)

**Interfaces:**
- Consumes: `DanceEngine` (Task 6).
- Produces: `preview.json` format 2, which is format 1 plus a `timeline` per clip: `[{"frame": f, "state": "...", "phrase": "...", "fading": bool}]`.

**The engine preview:**
- **Clips:** one 64-count clip per style, plus one "Auto" clip of 90 s.
- **Music:** each style's clip runs at the middle of the style's BPM range with energy 0.6. The Auto clip runs a scripted tempo walk: 124 BPM, then 90, then 70, with a 3 s silence and a drop.
- **Seed:** 1.
- **Viewer:** it shows the current phrase and state from `timeline` under the figure, and adds a Clip selector for these engine clips beside the existing phrase clips.

- [ ] **Step 1: Write the failing test** `TestPreview_EngineExport`: the export has one clip per dance style plus Auto, and each timeline's first entry is at frame 0. The phrases follow §10, so at least two different phrases appear in the House clip.
- [ ] **Step 2:** Implement; run `powershell -ExecutionPolicy Bypass -File tools\dance-preview.ps1` and expect the file list printed.
- [ ] **Step 3:** Run `.\build.ps1 -Test` (expect `0 failed`), then commit `feat(dance): engine preview with the phrase timeline`.
- [ ] **Step 4: User review (gate).** The controller publishes the preview and asks the user to judge:
  - the combinations and the transitions;
  - the busyness of the moves;
  - the timing after the lead/smoothing change.

  Their notes become one tuning round on `content/dance` and `tuning.json`, within the V1 and Calm bounds. Then republish. M4 is done when the user says the combinations are good enough to put into MilkDrop (M5).
