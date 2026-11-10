# Phase 17 M2: Timing Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** From MilkDrop's live band levels, the dance core produces three things:
- a `MusicSnapshot` (§3, §11);
- a continuous, monotonic musical clock with timing modes (§8.1–§8.2);
- the Silence / Peak / WarmUp / Normal state machine (§12).

**Architecture:**
- **Pure code:** three modules, pure C++17, in `code/vis_milk2/dance/` (`namespace dance`). They do not depend on the content loader, except for reading `Tuning` values that are passed in.
- **Beat tracker:** re-implemented from the phase 16 feasibility study. The reference is `MilkDrop3-phase16/code/vis_milk2/features/beat_tracker.{h,cpp}` with its tests `MilkDrop3-phase16/code/tests/test_beat.cpp`; read them, do not copy blindly. On top of that it gains the v3.1 additions: energy, confidence, the octave guard and latency.
- **Not yet:** the planner (M4) and blending (M3a) do not exist yet. M2 only reports clock and state, and nothing poses a joint.

**Tech Stack:** MSVC v143, C++17, `mini_test.h`.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` v3.1. Read §3 (MusicSnapshot), §5 (terms), §8.1–§8.2, §11, §12 and §13.1. The tuning values come from `dance::Tuning` (`content.h`: `timing.{lockConf, softConf, freeRunAfterSec, recoverConf, recoverSec, freeRunBpm}`, `warmup.{seconds, lowEnergy, maxSeconds}`, `peakSeconds`, `stateFadeSec`, `latencyMs`).

## Global Constraints

- **Code rules:**
  - C++17, Win32 x86, MSVC v143.
  - Everything is in `namespace dance`.
  - No `<windows.h>` and no D3D in `dance/`.
  - Include style: `#include "dance/<file>.h"`.
- **Build check:** `.\build.ps1 -Test` must print `0 failed`, and `.\build.ps1` must print `Build OK`. The only warnings allowed are the two existing C4477 warnings.
- **Per frame:** no heap allocation, no exceptions and no file access in any per-frame function (§3). Every buffer is a fixed-size member.
- **Bad input** (§13.1), guarded at each module's entry:
  - `dt` NaN, Inf or ≤ 0 → 0;
  - `dt` > 0.25 → 0.25;
  - `bpm` NaN, Inf, < 0 or > 300 → 0;
  - `confidence` NaN → 0, then clamped to 0..1;
  - `beatPhase` NaN or outside 0..1 → no PLL correction that frame;
  - `energy` NaN → keep the last valid value.
- **Line endings:** new files use LF. Check the stored bytes with `git cat-file -p HEAD:<path> | tr -cd '\r' | wc -c`, which must print `0`. `grep -c $'\r'` is unreliable in this shell.
- **Docs:** in English; no references to the old upstream version number anywhere.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Rulings made while planning

- **T1 covers clock crossings only.** T1 ("run boundaries within 20 ms of a beat") needs runs from the planner (M4). M2 tests the clock part: after the lock, the times at which `beatPosition` crosses an integer fall within 20 ms of the true beats. M4 adds the run-boundary half.
- **T2's speed limit waits for M3a.** T2's "no joint exceeds the speed limit" needs poses, so it is M3a. M2 tests monotonic `beatPosition` and continuous phase across the BPM step.
- **S1 reports the fade, it does not play it.** S1's "with `stateFadeSec`" is a fade, which is M3a/M4. In M2 the state machine reports the change and the fade length to use.
- **S4's card text is M5.** S4's "the card text says `free`" belongs to M5. M2 tests the mode itself.
- **The octave guard lives in the beat tracker** (§11). The clock never sees a raw octave flip.

## Review Focus

1. **A long pause in the program** (the window dragged for 3 s, so one frame with `dt` = 3). Expected: everything behaves as if `dt` = 0.25. There is no jump in `beatPosition` beyond one clamped frame, and no false Silence. Test `TestClock_LongFrameClamped` (Task 2) and `TestState_LongFrameNoFalseSilence` (Task 3).
2. **Very quiet but steady music.** It must never read as silent, and energy is relative, so it stays near 1 while it is steady. Test `TestBeat_QuietSteadyNotSilentEnergyRelative` (Task 1).
3. **A tempo estimate that flickers between two values on every refresh**, such as 120 and 124. `bpmS` stays smooth, and its change per second is bounded by the τ = 2 s low-pass. Test `TestClock_FlickeringTempoSmooth` (Task 2).
4. **A drop right at the end of warm-up.** A drop during warm-up is ignored, and a drop one frame after Normal starts gives Peak. Test `TestState_DropAtWarmupEdge` (Task 3).
5. **Confidence that hovers around a threshold** (0.79 / 0.81 alternating). The mode must not chatter: `held` and `free-run` need their time conditions. Test `TestClock_NoModeChatter` (Task 2). `locked` and `soft` may switch per frame by the spec, so the test checks that the PLL gain stays bounded instead.

---

### Task 1: Beat tracker and MusicSnapshot (§3, §11)

**Files:**
- Create: `code/vis_milk2/dance/music.h` (the `MusicSnapshot` struct only), `code/vis_milk2/dance/beat_tracker.h`, `code/vis_milk2/dance/beat_tracker.cpp`
- Create: `code/tests/dance/test_beat.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Produces:**
  ```cpp
  // music.h (§3)
  struct MusicSnapshot { float bpm; float confidence; float beatPhase; float energy; bool silent; bool drop; };
  // beat_tracker.h
  class BeatTracker {
  public:
      void Add(float bass, float mid, float treb, float dtSec);   // raw imm levels, any scale
      MusicSnapshot Snapshot(float latencyMs) const;               // beatPhase shifted by latencyMs*bpm/60000, wrapped to [0,1)
      void Reset();
      static const int kRate = 100, kRingLen = 800;                // 100 Hz grid, 8 s
  };
  ```
- **Behaviour** (§11, phase 16 values unless stated otherwise):
  - **Tempo:** autocorrelation over lags of 35–300 BPM, folded into 70–180 BPM, refreshed every 25 ticks.
  - **Confidence:** the normalised height of the autocorrelation peak, 0..1. It is 0 until about 2 s of history exist.
  - **Loudness:** time constant 1 s.
  - **Energy (new):** `loudness / peak30`, clamped to 0..1. `peak30` rises at once and decays with τ = 30 s. Energy is 0 while silent.
  - **Silence:** after at least 1.5 s at the adaptive noise floor, and at start-up until 1.5 s of history exist.
  - **Drop:** true for about 1 s after a loud return from a quiet passage.
  - **Octave guard (new):** a new tempo within ±5 % of 2× or 0.5× the reported one is accepted only after it persists for 4 s. Until then the old value is reported.

**Steps:**

- [ ] **Step 1: Port the phase 16 tests** into `test_beat.cpp`, renamed `TestBeat_*`, with their assertions unchanged except for the field names:
  - ClickTrains
  - ClickTrains60Hz
  - NotEnoughHistory
  - OctaveFolding
  - RegularityHighForClicksLowForNoise (now on `confidence`)
  - BeatPhaseTracksClicks
  - SilenceNeedsDuration
  - DropDetected
  - ShortDipIsNoDrop
  - RobustToBadDtAndReset
  - LongSteadySoftSignalNeverSilent
  - ScaleInvariant
- [ ] **Step 2: Add the new tests:**
  - `TestBeat_EnergyRelative`: a steady click train gives energy > 0.8 after 10 s. When the level then drops to 30 % for 5 s, energy reads 0.2–0.45. After 60 s at the new level, energy is back above 0.8 (the peak has decayed).
  - `TestBeat_QuietSteadyNotSilentEnergyRelative`: a click train at 1e-4 scale is never `silent` after 3 s, and its energy is > 0.8 after 10 s.
  - `TestBeat_OctaveGuard`:
    1. Clicks at 120 BPM for 10 s.
    2. Then a pattern the folding reads as 60 BPM (or 240 BPM) for 3 s: the reported BPM stays 120 ± 3.
    3. Continue that pattern for 5 s more: it is accepted at its folded value.
    4. A genuine change from 120 to 100 BPM, which is not an octave, is accepted with no 4 s delay, within the normal estimator latency (≤ 4 s).
  - `TestBeat_Latency`: `Snapshot(100)` at 120 BPM gives a `beatPhase` 0.2 ahead of `Snapshot(0)` (mod 1, ± 0.01).
  - `TestBeat_SnapshotFinite`: NaN and Inf band inputs and dt never produce a non-finite snapshot field.
- [ ] **Step 3: Run `.\build.ps1 -Test`.** Expected: a compile failure.
- [ ] **Step 4: Implement.**
- [ ] **Step 5: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 6: Commit** with the subject `feat(dance): beat tracker with energy, confidence and octave guard`.

### Task 2: Musical clock and timing modes (§8.1, §8.2, §13.1)

**Files:**
- Create: `code/vis_milk2/dance/musical_clock.h`, `code/vis_milk2/dance/musical_clock.cpp`
- Create: `code/tests/dance/test_clock.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Consumes:** `MusicSnapshot` (Task 1), `TimingTuning` (`content.h`).
- **Produces:**
  ```cpp
  enum class TimingMode : int { Locked, Soft, Held, FreeRun };
  const char* TimingModeName(TimingMode m);         // "locked","soft","held","free-run"
  class MusicalClock {
  public:
      explicit MusicalClock(const TimingTuning& t = TimingTuning());
      void Reset();                                 // beatPosition 0, bpmS 0, mode Held (no tempo yet)
      void Update(const MusicSnapshot& m, float dtSec);
      double BeatPosition() const;                  // monotonic
      float  SmoothedBpm() const;                   // bpmS (free-run: approaches freeRunBpm)
      TimingMode Mode() const;
      float  IntensityFactor() const;               // 1 locked, 0.8 soft, 0.8 held, 0.5 free-run (§10.4 modeFactor)
      float  PllGain() const;                       // 2.0 locked, 0.5 soft, 0 held/free-run
  };
  ```
- **Behaviour** (§8.1, §8.2):
  - **Smoothed tempo:** `bpmS` low-passes the valid `bpm` (> 0) with τ = 2 s, starting at the first valid value. In `held` and `free-run`, `bpmS` is not updated from `bpm`; in `free-run` it approaches `freeRunBpm` with τ = 2 s.
  - **Advance:** `beatPosition += (bpmS/60)·dt + PllGain·wrap(beatPhase − frac(beatPosition))·dt`. `wrap` gives a value in [−0.5, 0.5). The correction is limited so each frame adds at least `0.25·(bpmS/60)·dt`. With `bpmS` = 0 the clock does not move.
  - **Modes:**
    - `locked`: confidence ≥ `lockConf`.
    - `soft`: `softConf` ≤ confidence < `lockConf`.
    - `held`: confidence < `softConf`. After `freeRunAfterSec` continuous seconds in `held`, the mode becomes `free-run`.
    - Leaving `free-run` needs confidence ≥ `recoverConf` for `recoverSec` continuous seconds; the mode then goes to `soft` or `locked` by the current value.
    - `silent` counts as confidence 0.

**Steps:**

- [ ] **Step 1: Write the failing tests.** Synthetic snapshots use a true beat time `tb`, `beatPhase = frac((t − t0)·bpm/60)` and confidence 0.9.
  - `TestClock_SpecT1Crossings`: at 120 BPM, starting at a phase offset of 0.3, after 5 s every integer crossing of `beatPosition` is within 20 ms of a true beat, over 20 s at 60 fps.
  - `TestClock_SpecT2TempoStep`: at 100 BPM for 10 s, then 128: `beatPosition` never decreases, the per-frame increment never exceeds `(bpmS/60)·dt + 0.5·PllGain·dt + 1e-9`, and within 8 s the crossings again align within 20 ms.
  - `TestClock_SpecT3OnsetJitter`: `beatPhase` is reset to 0 at a random point (from `SeededRandom(3)`) inside each beat. Each frame's increment stays ≤ `(bpmS/60)·dt + 0.04`.
  - `TestClock_ModesSpecS4`:
    - confidence 0.9 gives `locked`;
    - 0.6 gives `soft`;
    - 0.3 for 3.9 s gives `held`, and at 4.1 s gives `free-run`, where `SmoothedBpm` moves toward 90 (within 5 after 10 s);
    - then 0.65 for 1.9 s is still `free-run`, and at 2.1 s it is `soft`.
  - `TestClock_IntensityAndGain`: in each mode the values of `IntensityFactor` and `PllGain` are those listed above.
  - `TestClock_LongFrameClamped`: one `Update` with dt = 3.0 advances `beatPosition` by no more than one 0.25 s frame would.
  - `TestClock_BadInputs`: NaN or Inf in each snapshot field and in dt never produces a non-finite or decreasing `BeatPosition`. A NaN `beatPhase` gives no correction that frame (the increment equals `bpmS/60·dt` exactly). `bpm` 400 is treated as 0.
  - `TestClock_FlickeringTempoSmooth`: `bpm` alternates between 120 and 124 every 0.25 s for 20 s. `SmoothedBpm` stays within 120–124, and its frame-to-frame change is ≤ 4·dt/2 + 1e-4.
  - `TestClock_NoModeChatter`: confidence alternating 0.79 / 0.81 every frame for 10 s never enters `held` or `free-run`, and `PllGain` is always 0.5 or 2.0.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: a compile failure.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): musical clock with phase lock and timing modes`.

### Task 3: Dance states (§12)

**Files:**
- Create: `code/vis_milk2/dance/dance_state.h`, `code/vis_milk2/dance/dance_state.cpp`
- Create: `code/tests/dance/test_state.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Consumes:** `MusicSnapshot` (Task 1); `Tuning` (`warmup.*`, `peakSeconds`, `stateFadeSec`).
- **Produces:**
  ```cpp
  enum class DanceState : int { Silence, Peak, WarmUp, Normal };
  const char* DanceStateName(DanceState s);         // "Silence","Peak","Warm-up","Normal"
  struct StateChange { bool changed; DanceState from, to; float fadeSec; };   // fadeSec = stateFadeSec when changed
  class DanceStateMachine {
  public:
      explicit DanceStateMachine(const Tuning& t = Tuning());
      void Start();                                 // state WarmUp (§12: entered at Start), timers reset
      StateChange Update(const MusicSnapshot& m, float dtSec);
      DanceState State() const;
      float TimeInState() const;
  };
  ```
- **Behaviour** (§12; precedence Silence > Peak > WarmUp > Normal):
  - **Silence:** `silent` enters `Silence` from any state at once. Leaving it, when `silent` turns false, goes to `WarmUp`.
  - **Warm-up:** `WarmUp` lasts `warmup.seconds`. It is extended while `energy < warmup.lowEnergy`, up to `warmup.maxSeconds` in total, and then goes to `Normal`.
  - **Peak:** a rising edge of `drop` while in `Normal` enters `Peak`, which lasts `peakSeconds` and then goes to `Normal`. A `drop` in `Silence`, in `WarmUp` and in `Peak` is ignored, and a second drop does not restart the timer.
  - **Fade length:** every change reports `fadeSec = stateFadeSec`.
  - **No style lock here:** the state machine has no input for the style lock. S5 holds by construction, and the test proves it through the API.

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestState_SpecS1`: from `Normal`, `Peak` and `WarmUp`, a `silent` snapshot gives `Silence` on that same `Update`, with `changed`, `from` and `fadeSec == 2.0`. Then `silent` false gives `WarmUp`.
  - `TestState_SpecS2`:
    - a rising `drop` in `Normal` gives `Peak`;
    - after 6.0 s of `Peak` the state is `Normal`;
    - a drop held true does not re-trigger (only the edge counts);
    - drops in `WarmUp`, `Peak` and `Silence` are ignored.
  - `TestState_SpecS3`:
    - at energy 0.9, `WarmUp` lasts 6 s ± 1 frame;
    - at energy 0.2, it lasts until 20 s ± 1 frame;
    - at energy 0.2 for 10 s and then 0.9, it ends at about 10 s (the minimum of 6 s has passed).
  - `TestState_SpecS5LockIndependent`: `DanceStateMachine` exposes no lock input, so silence is entered regardless. The test drives silence and checks `Silence`, as documentation that the lock is a planner concern.
  - `TestState_DropAtWarmupEdge`: a drop during `WarmUp` is ignored. The state turns `Normal`, and a drop edge one frame later gives `Peak`.
  - `TestState_LongFrameNoFalseSilence`: one dt = 3.0 frame with a non-silent snapshot does not enter `Silence`, and timers advance by at most 0.25 s.
  - `TestState_BadInputs`: NaN energy keeps the last valid energy for the warm-up rule, and NaN or negative dt does not advance the timers.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: a compile failure.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `.\build.ps1 -Test`** (`0 failed`) and `.\build.ps1` (`Build OK`).
- [ ] **Step 5: Commit** with the subject `feat(dance): silence, warm-up, peak and normal states`.

---

**M2 gate (spec §21):**
- **Tests:** T1–T3 (clock part), T8 (as `TestBeat_OctaveGuard`), S1–S5 and the timing part of E1 are green.
- **Builds:** `.\build.ps1 -Test` prints `0 failed`, and `.\build.ps1` prints `Build OK`.
- **Review:** the whole-milestone review signs off before M3a is planned.
