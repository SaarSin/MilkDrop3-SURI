# Phase 17: Dynamic Dance Engine (specification)

Version 3.0, 2026-11-07. Branch `suri/phase-17`, from `main` 71569be.

This specification replaces `Dynamic_Dance_Engine_Plugin_Spec_v2_EN.docx` (v2.0, November 2026) for this project. It keeps v2's domain model:
- canonical rig;
- motions, phrases and styles as data;
- musical clock;
- seeded planner;
- capability matching.

It also carries over what phase 16 (the dancing-figure feasibility study on `suri/phase-16`, not merged) proved and learned. The generic plugin infrastructure that this host does not need is removed (section 2).

---

## 1. Summary and boundaries

**What it is.** MilkDrop3 SURI gets a music-reactive, data-driven choreography engine. A rigged 3D character dances on top of the visualizer. The work splits into four parts:
- **Content:** dance styles, moves, phrases and characters are versioned JSON content. Adding one needs no rebuild.
- **Engine:** the engine selects and evaluates choreographic phrases on a musical clock and produces rig-neutral joint poses.
- **Figure layer:** the figure layer of the program (model loading, skinning, drawing) turns these poses into the image.
- **Rest of the program:** the rest of MilkDrop (audio capture, presets, UI, settings) stays as it is.

**Goals:**
- Add styles, moves, phrases and characters as content.
- Follow any tempo.
- Work with partial rigs (a head-and-neck dog).
- Same inputs and seed give the same poses (deterministic).
- Movement that looks calm and flowing, never jerky.

**Out of scope:**
- learned or generated choreography;
- motion capture;
- recognising the music genre;
- physics and balance;
- several dancers;
- inverse kinematics and foot locking (all moves dance in place);
- automatic conversion of non-humanoid skeletons to human motion;
- a content editor UI.

## 2. Changes from the v2 document

v2 describes a generic TypeScript plugin for an unknown host. Here the host is known: MilkDrop3, C++17 (MSVC v143), Win32 x86 and Direct3D 9. The changes:

| v2 | Here | Why |
|---|---|---|
| TypeScript, Promise, `package.json`, `plugin.manifest.json` | C++17 static code inside the program; v2's logical module structure kept (section 10) | v2 allows porting to the host language; there is one host and no plugin loader |
| Host ports (ClockPort, MusicPort, RigPort, PoseSink, AssetPort, EventPort, SettingsPort) and a lifecycle facade with `initialize`/`dispose`/`on(event)` | **No host interfaces.** A plain C++ engine class with plain inputs and outputs (section 3) | User decision: do not develop interfaces toward the system. There is one caller, and the pure core already stays testable without D3D |
| Host audio time, beat grid, downbeats, seek, pause | The program's own beat tracker on live audio (section 6). No song timeline, no seek; bars and phrases are counted from beats | MilkDrop hears live system audio; there is no track position or downbeat |
| `confidence` from the host | Derived from the tracker's beat regularity | Same idea, available here |
| Events and error catalogue for listeners | One toast `Figure: <reason>` on a failure, plus a diagnostics log file of content errors | No listeners exist; phase 16's toast proved enough |
| Full JSON Schema Draft 2020-12 validation at run time | A hand-written C++ validator for exactly the fields of section 7, with file + JSON-pointer messages. The schema files are kept in `docs/dance/schemas/` as documentation and are checked by the test suite against the shipped content | A Draft 2020-12 validator in C++ is a large dependency for a closed format |
| Motions are keyframe tracks only | **Two motion kinds:** keyframe tracks and **clips** (a named animation in the model file) | Clips from Mixamo/Meshy have capture-quality motion that hand keyframes will not reach soon |
| Per-joint `rotationCorrection` calibrated by hand | Automatic: rotations are authored in character space and turned into each joint's local frame through its parent's global rotation. The correction quaternion stays as an optional override | Phase 16 showed that model axes differ; automatic calibration works on any rig |
| Translations in meters | In **figure heights** (`h`, 1 = the character's bind-pose height) | Models arrive at any scale (Mixamo via Meshy: scale 0.01 in the Armature) |
| Angles in radians in content | Content uses **degrees** (`deg` fields), turned into radians at load. The run time uses radians | Hand authoring |
| Free layering in phrases | Layers are allowed, but **one override motion per body region at a time**, plus at most a bounded additive accent. Shipped phrases use one main move and at most one subtle accent | User feedback in phase 16: several moves at once must not look like a mess |
| Hot reload and editor | Hot reload is one menu command, "Reload dance content", which keeps the last valid content on failure (milestone M6). No editor | Cheap, useful while authoring |
| Multiple characters and instances | One figure. The engine has no global mutable state, so a second instance would work, but nothing uses it | Out of scope |
| 20 motions and 5 styles at once | The same targets, delivered in two content rounds (M3a: 8 motions and 3 styles, user review; M3b: the rest) | The look needs tuning rounds with the user |

## 3. Engine interface (C++)

The pure core lives in `code/vis_milk2/dance/`. It has no windows code, no D3D and no file-system calls except in the content loader. Strings are UTF-8 `std::string` and paths are `std::wstring`.

```cpp
struct MusicSnapshot {          // built each frame from BeatTracker (section 6)
    float bpm;                  // 0 = no estimate
    float confidence;           // 0..1
    float beatPhase;            // 0..1, 0 = last detected onset (raw; the clock smooths it)
    float energy;               // 0..1, loudness normalised over a sliding window
    bool  silent;
    bool  drop;                 // rising edge handled by the engine
};

struct SessionConfig {
    std::string styleId;        // "" = Auto (chosen by the music)
    uint64_t    seed;
    float       activity;       // 0..1, default 0.65
    float       transitionBeats;// default 2
};

class DanceEngine {
public:
    bool LoadContent(const std::wstring& root, Diagnostics* diag);  // atomic: keeps the old content on failure
    CompatibilityReport RegisterCharacter(const RigDescriptor& rig);
    void Start(const SessionConfig& s);
    void Update(const MusicSnapshot& m, float dtSec, Pose* out);   // out: local T/R/S per model joint
    void SetStyle(const std::string& styleId, float transitionBeats);  // "" = Auto
    void SetActivity(float a);
    void Stop();
    EngineStatus Status() const;  // style, phrase, motion ids, bpm, timing mode (info card)
};
```

**Rules for the engine class:**
- **No allocation, file access or exceptions in `Update`.** Everything is prepared in `LoadContent` and `RegisterCharacter`.
- **Clip motions.** The engine samples them through the model data it was given. Section 8 shows how a clip motion is sampled.
- **No global state.** Two engines do not share mutable state.
- **Seeded randomness.** The PRNG is seeded per session; section 9 covers replay.

## 4. Canonical rig

**Canonical joint IDs** are stable and independent of any engine:

| Group | IDs |
|---|---|
| Core | `Hips, Spine, Chest, Neck, Head` |
| Left arm | `LeftShoulder, LeftUpperArm, LeftLowerArm, LeftHand` |
| Right arm | `RightShoulder, RightUpperArm, RightLowerArm, RightHand` |
| Left leg | `LeftUpperLeg, LeftLowerLeg, LeftFoot` |
| Right leg | `RightUpperLeg, RightLowerLeg, RightFoot` |

**Character space** is glTF world space: +Y up, +Z front (the figure faces +Z), right-handed, so +X is the figure's left. Joint globals include the non-joint ancestors of the root, such as an exporter's Armature node.

**Character descriptor.** Each character has a descriptor, `content/dance/characters/<id>.json`. It lists:
- **joints:** each canonical joint maps to a model joint by **explicit name** (v2: never only by string matching);
- **limits:** optional `limitsDeg` per joint, `pitch`/`yaw`/`roll` ranges in character space;
- **rotation correction:** an optional `rotationCorrection` quaternion;
- **neutral pose:** a clip name and time, or per-joint offsets. For a T-pose Mixamo bind it brings the arms down;
- **capabilities:** tags, for example `head_isolation`;
- **fallbacks:** `fallbackMotionIds`.

**Which descriptor a model gets:**
1. A descriptor file next to the model (`<model>.dance.json`).
2. Otherwise, a built-in **Mixamo descriptor** chosen when the model's joints carry Mixamo names (`mixamorig:` or a bare Mixamo name). Its mapping table includes `Spine2→Chest`, `LeftArm→LeftUpperArm`, `LeftForeArm→LeftLowerArm`, `LeftUpLeg→LeftUpperLeg`, `LeftLeg→LeftLowerLeg`, the same for Right, and `Spine1` not mapped.
3. Otherwise, a **generic descriptor** that maps joints whose own name (after the last `:`) equals a canonical ID, ignoring case.

`RegisterCharacter` reports the joints it found, the joints it is missing and the motions this rig can do.

**Partial rigs.**
- **What a motion declares:** `requiredJoints` and `optionalJoints`.
- **Missing required joints:** the motion is never selected for this rig, and its fallback chain is used.
- **Missing optional joints:** those tracks are skipped, and the motion's weights are renormalised.
- **No borrowed body parts:** a dog with only `Neck` and `Head` never gets knees or shoulders.

## 5. Choreography terms and timing

**Terms** (as v2):

| Term | Meaning |
|---|---|
| Beat | One pulse |
| Count | A choreographic beat, `countRate` × beats (0.5 = half time, 2 = double time) |
| Bar | 4 counts by default |
| Phrase | 4, 8 or 16 counts |
| Move | A motion primitive |
| Combination | Layers within a phrase |
| Groove | Offset, accent, bounce, swing |
| Isolation | A move restricted to some joints |
| Transition | A cross-fade at a boundary |
| Subdivision | Half or quarter counts, with optional swing |

**The musical clock** has a continuous `beatPosition`, a double that counts beats.
- **It is not BPM integrated without correction.** It runs at the smoothed tempo:
  - bpm/60 per second;
  - low-pass with τ = 2 s (phase 16 value), so one wrong tempo estimate does not change the dance speed.
- **Correction.** A phase-locked loop nudges the clock toward the tracker's onsets: `beatPosition += k · wrap(beatPhase − frac(beatPosition)) · dt`, where wrap gives a value in [−0.5, 0.5).
- **Continuity.** The onset jumps in `beatPhase` never reach the pose. On a tempo change the clock keeps a continuous phase and recomputes the upcoming boundaries. Active poses never snap.
- **Bars and phrases.** They are counted from the beat where the clock first locked. There is no downbeat detection, which is a documented limit: phrase boundaries may sit off the musical bar.
- **Timing policy** by `confidence`; the thresholds are configurable and get calibrated in M2:

  | Confidence | Behaviour |
  |---|---|
  | ≥ 0.8 | Lock to the beat |
  | 0.5–0.8 | Softer accents and slower phase corrections |
  | < 0.5 | Keep the last tempo for 4 s, then a **free-run gentle groove** (a slow sway at 90 BPM, low intensity) |

  The info card shows the timing mode.
- **States outside styles** (carried over from phase 16):

  | State | When | What dances |
  |---|---|---|
  | Silence | `silent`, which needs at least 1.5 s at the noise floor | The figure eases to a calm idle phrase |
  | Warm-up | Music starts after silence | A warm-up phrase for 6 s; it is extended while the music is much quieter than its recent peak |
  | Peak | A drop | A peak phrase for 6 s; ignored during warm-up |

  The phrases for these states are content (style `core`).

## 6. Audio: the beat tracker

The program's audio is MilkDrop's per-frame bass, mid and treble levels from the live system capture. The tracker turns them into the `MusicSnapshot`. It is re-implemented from phase 16, where the design was proven:
- **Scale-invariant:** it takes the raw `imm` band levels at any volume.
- **Onset grid:** a 100 Hz onset grid in an 8 s ring buffer.
- **Tempo:** from autocorrelation (lags 35–300 BPM), folded into 70–180 BPM, refreshed every 0.25 s.
- **Regularity:** the normalised height of the autocorrelation peak, giving `confidence`.
- **Loudness:** τ = 1 s. `energy` is the loudness divided by its sliding 30 s peak, clamped to 0..1.
- **Silence:** after at least 1.5 s at an adaptive noise floor, and also at start-up until there are 1.5 s of history.
- **Drop:** a loud return after a quiet passage.
- **Beat phase:** from the onset peaks.
- **No heap memory.** All buffers are fixed-size.

A configurable **latency offset** (default 0 ms) shifts the clock against the capture delay.

## 7. Content: data model and validation

**Format:**
- **Location:** content is JSON in `content/dance/`. The build copies it to `plugins\Milkdrop2\dance\`, just as the models are copied to `plugins\Milkdrop2\models\`.
- **No code:** no executable expressions in content.
- **IDs:** stable IDs use `namespace.slug`.
- **Versions:** every file has `schemaVersion` (SemVer). The engine accepts major version 3. A minor version above the known one loads, and its unknown fields are reported as an error. Source files are never rewritten.

**Entities:**

| Entity | Fields |
|---|---|
| Content index | `content/dance/index.json`: `schemaVersion`, lists of style, phrase, motion, character and preset files (generated by a test helper, section 15) |
| Style | `id, bpmRange{min,max}, meter, countRates[], energyProfile, phrasePool[{id, weight}], transitionPolicy, fallbackStyleId` |
| Motion (keyframe) | `id, kind:"tracks", category, tags, durationCounts, requiredJoints, optionalJoints, tracks[], loop, intensityRange[min,max], fallbackIds` |
| Motion (clip) | `id, kind:"clip", clip (the animation name in the model), clipBpm, rateRange (default [0.8,1.25]), requiredJoints, tags, fallbackIds` |
| Phrase | `id, lengthCounts, layers[{motionId, startCount, endCount, weight, mode, region}], repeatPolicy{min,max}, entryTags, exitTags, transition{boundary, crossfadeCounts}` |
| Character | Section 4 |
| Preset | `activity`, `energy` and `transition` profiles: curves that map activity and energy to intensity, variety and fade length |

**Tracks:**
- **Fields:** `joint`, `property`, `space`, `mode`, `keyframes[{count, value}]` and `interpolation`.
  - `property` is `rotationDeg` (an `[x,y,z]` Euler triple in character space, applied in the order Y, X, Z) or `translationH` (`[x,y,z]` in figure heights).
  - `space` is `"character"`.
  - `mode` is `"override"` or `"additive"`.
  - `interpolation` is `step`, `linear` or `cubic`, where `cubic` is Catmull-Rom on the counts.
- **Interpolation of rotations:** they are interpolated as quaternions (slerp), never as Euler angles across a wrap.

**Validation at load** (all of it before anything is used):
- unknown fields;
- wrong types;
- missing required fields;
- duplicate IDs;
- unknown references;
- cycles in fallback chains;
- negative or zero durations;
- keyframes outside `0..durationCounts`;
- unknown joint IDs;
- non-finite numbers;
- layers outside `lengthCounts`;
- `repeatPolicy.min > max`;
- a motion whose duration does not divide the phrase layer, unless `stretch: true`.

**Load rules:**
- **Limits:** at most 1 MB per file, nesting depth at most 16, and at most 2,000 files.
- **Paths:** they must stay inside the content root.
- **Errors:** each message gives the file path plus a JSON pointer, for example `motions/core/knee-bounce.json#/tracks/0/keyframes/3/count: outside 0..2`.
- **Atomic load:** on any error nothing is activated. The previous content stays, one toast `Figure: dance content has errors (see dance-errors.txt)` is shown, and the log is written next to `milk2.ini`.

**JSON parser:** nlohmann/json v3.11.3 (MIT), vendored as a single header in `third_party/nlohmann/` with its licence. It is used only in the content loader.

## 8. Motion evaluation, blending, constraints

**The pipeline, per frame:**
1. **Neutral pose:** the character's neutral pose, or for a clip motion the clip sampled at its own time.
2. **Evaluate active layers:**
   - a tracks motion is evaluated at its local count;
   - a clip motion is sampled at its clip time.
3. **Per-region blend:** override layers replace the joint, as a normalised quaternion blend by weight in a stable priority order. Additive layers add a weighted delta, clamped per joint to `maxDeviationDeg` (default 25°) and `maxTranslationH` (default 0.05).
4. **Activity and energy modulation** of the intensity, between `intensityRange` min and max.
5. **Joint limits** from the descriptor.
6. **Velocity limit:** the angular speed of each joint is limited to 720°/s, and its displacement to 1 h/s.
7. **Pose smoothing:** a low-pass with τ = 0.12 s (phase 16 value).
8. **Output:** the result goes to the figure layer.

**Applying a rotation** (automatic calibration, from phase 16's design work):
- A character-space rotation Δ on joint j is applied as `localR_j = normalize(P⁻¹ · Δ · P · localR_j)`. P is the rotation part of the parent's current global rotation; for a root joint it is the root's ancestors.
- A translation adds `L⁻¹ · offset·height` to the local T. L is the linear part of the parent's global.
- The moves are applied parent first.

**Clip motions:**
- **Rate:** they play at `clamp(smoothed bpm / clipBpm, rateRange)`, changed by at most 0.5 per second (phase 16 values).
- **Body region:** a clip is a full-body override in its region. The default region is all joints.

**Transitions:**
- **Between phrases:** a smoothstep cross-fade over `crossfadeCounts`. The default is 2 counts, at least 1.2 s and at most 3 s.
- **A change in the middle of a fade** starts from the current visible mix, so it never jumps (a phase 16 bug that was fixed).

**Region conflicts:** when two override layers want the same region, the higher priority wins and the other is skipped for that region.

## 9. Planner and phrase state machine

**States:**

| From | To |
|---|---|
| `Stopped` | `Playing`, via `Start` |
| `Playing` | `Stopped`, via `Stop` |
| any | `Error`, then `Stopped` |

The `Error` state goes with a toast. Pause and seek do not exist, because the audio is live.

**The planner loop at each phrase boundary:**
1. **Filter** the style's phrase pool by:
   - rig compatibility;
   - BPM fit (countRate options: a phrase may run at half or double time to reach its preferred band);
   - entry and exit tags against the previous phrase.
2. **Repetition limits** (`repeatPolicy`) and a novelty penalty over the last 8 phrases.
3. **Weights** from the style weight × `energyFit` × `activityFit` × novelty.
4. **Choice** with the seeded PRNG (xoshiro128**).
5. **Schedule** the transition at the boundary.
6. **Fallback:** an empty pool falls back to the style's `fallbackStyleId`, then to the rig's `fallbackMotionIds`, then to the neutral pose. There is no error in this case.

**Auto style choice:**
- **When:** at phrase boundaries.
- **Score:** each style is scored by its `bpmRange`, including the half- and double-time count rates, by its `energyProfile`, and by beat regularity.
- **Hold:** the current style holds for at least 16 counts.
- **Never genre:** the styles are only defaults (v2 section 6).

**Activity:**
- 0 is restrained motion, not stopped.
- 1 is the full configured intensity and variety.

**Determinism:** the same seed, the same `MusicSnapshot` sequence and the same content give identical poses. Golden tests feed recorded snapshot sequences.

## 10. Files

```
code/vis_milk2/dance/            pure core (unit-tested, no D3D, no windows)
  musical_clock.*               beat position, PLL, timing policy
  beat_tracker.*                section 6
  rig.*                         canonical IDs, descriptors, mapping, compatibility
  content.*                     loader, registry, validator, diagnostics
  motion.*                      track evaluation, clip sampling hook, interpolation
  blend.*                       layer blend, additive clamps, limits, velocity limit, smoothing
  planner.*                     phrase state machine, selection, style choice
  seeded_random.*               xoshiro128**
  engine.*                      DanceEngine
code/vis_milk2/figure/          figure layer
  figure_model.*                glTF/GLB loading (cgltf), pose, CPU skinning (pure, tested)
  figure_render_win32.*         D3D9 drawing, model search
  figure_motion.*               facing and other pure motion helpers (tested)
third_party/cgltf/              cgltf v1.14 (MIT)
third_party/nlohmann/           nlohmann/json v3.11.3 (MIT)
content/dance/                  styles/, phrases/, motions/{core,house,hiphop,chillout,trance}/,
                                characters/{mixamo-human,dog-head}.json, presets/, index.json
docs/dance/                     architecture.md, content-authoring.md, schemas/*.schema.json
code/tests/dance/               unit, integration, golden tests; fixtures/{rigs,snapshots,content-bad}/
```

**Integration in the existing program:**
- **Files touched:** `plugin.h/.cpp`, `commands.*`, `context_menu.cpp`, `help_text.cpp`, `state.*`, `resource.h` and `plugin.rc`.
- **Thin integration:** the program reads the audio into `MusicSnapshot`, calls `Update`, skins and draws.

## 11. The figure layer (from phase 16, proven by the user's tests)

**Model:**
- **Format:** glTF 2.0 binary (`.glb`) with one skin, loaded with cgltf.
- **Search:** the first `.glb` in `plugins\Milkdrop2\models\` and its subfolders, in alphabetical order of the path.
- **Limits:**

  | Limit | Value |
  |---|---|
  | Joint influences per vertex | 4 |
  | Joints | 128 |
  | Triangles | 200,000 |
  | Vertices | 1,000,000 |
  | Keys per sampler | 100,000 |

- **Compression:** Draco and meshopt are not supported.
- **Bad files:** a crafted file must not crash the program. Use the caps and a `try/catch` around the loader. File URIs are rejected.
- **Licence:** models are local only (`content/models/` is ignored by git) until their licence is checked.

**Skinning:** CPU skinning with a parent-first joint order and the root's non-joint ancestors. There is no allocation per frame (a phase 16 review finding).

**Drawing:** on top of the finished frame, after the preset is rendered (and after the calm-hold frame), before the UI.
- **Why on top:** drawn inside the preset image, the figure got smeared and hidden by kaleidoscope presets.
- **Depth:** its own D16 depth surface at back-buffer size.
- **Passes:**
  1. depth pre-pass;
  2. body pass, which darkens the frame behind the figure by 0.85 × glow (ZERO / INVSRCALPHA blending);
  3. neon pass, additive, colour × (0.15 + 1.2·rim²).
- **Colour:** the preset's wave colour at full brightness (cyan when it is dark), smoothed over 0.25 s. Its hue turns with the bass, smoothed over 1.5 s so it does not flicker on beats.
- **Placement:** about 65 % of the image height, centred, with the feet at 12 % above the bottom edge.

**Facing:**
- **Front:** the figure faces front, with a ±17.5° sway over 10 s.
- **Turn:** one eased 5 s full turn every 75 s, which keeps it facing away less than 10 % of the time.
- **Clock:** this runs on the animation clock, so the calm-motion Speed setting applies.

**Shaking:** no part of the pose or the placement may follow the raw bass. Phase 16's user test found the figure shook with the bass.

**Zero cost when off:**
- the model and content load lazily on the first turn-on;
- after a load failure the figure stays off until it is toggled again.

## 12. Controls and display

**Keys:**

| Key | What it does |
|---|---|
| Ctrl+5 | The figure for this preset: follow the global setting, then on, then off. Saved as `nFigure` in the preset |
| Ctrl+Shift+5 | Global on or off (`bFigure` in `milk2.ini`) |
| Ctrl+6 | Locks a style: Auto, then each style in content order, then back to Auto (this session only) |

**Menu:** View → Figure has these items:
- the figure items (the same choices as the keys);
- Style (radio items);
- Activity (Low 0.35, Medium 0.65, High 0.9; saved in `milk2.ini`);
- Reload dance content (M6).

**The keys do nothing** while a text prompt, list, menu or K/Y prompt is open, as for the calm keys on main.

**No model:** the toast `Figure: no model`, and the menu items are greyed.

**Info card:** while the figure is on, the F4/F5/F6 card shows `Figure: House · basic-eight · 124 BPM`. It adds `(locked)` when the style is locked, and `free` when the timing is in free-run.

## 13. Performance and robustness

- **Time budget:** `Update` takes at most 2 ms per frame for a 67-joint humanoid on the user's PC. It is measured by a benchmark test that reports p50 and p95. Skinning and drawing are measured separately.
- **No work per frame** for JSON, files or allocations. Curves are prepared at load.
- **Failure isolation:**
  - a failure in the engine or the figure turns the figure off with one toast;
  - the visualizer keeps running;
  - NaN or Inf inputs never reach the pose (guards at every input).
- **Debug builds:** no static-initialisation-order dependencies (a phase 16 crash in the Debug build).

## 14. Library: 20 motions, 5 styles (v2 sections 6 and 7)

**Styles** (default bands; they are not genre classifiers):
- **House:** 115–130 BPM, straight 4/4.
- **Deep House:** 110–125 BPM, restrained.
- **Hip-Hop:** 70–110 BPM, half-time friendly.
- **Chillout:** 60–100 BPM, longer phrasing.
- **Trance:** 125–145 BPM, driving.
- **`core`:** plus a `core` style for the idle, warm-up and peak states.

**Motions:**

| Group | Motions |
|---|---|
| Core | `core.head-nod`, `core.head-isolation`, `core.sway`, `core.knee-bounce`, `core.body-wave`, `core.arm-wave`, `core.shoulder-roll`, `core.step-touch`, `core.two-step`, `core.arm-lift` |
| House | `house.jacking`, `house.shuffle`, `house.groove-step` |
| Hip-hop | `hiphop.bounce`, `hiphop.rock`, `hiphop.body-roll`, `hiphop.chest-pop` |
| Chillout | `chillout.slow-wave` |
| Trance | `trance.pulse-bounce`, `trance.reach` |

**Content rules:**
- **Every motion has:**
  - at least one valid track;
  - an explicit duration;
  - required and optional joints;
  - an intensity range;
  - a fallback.
- **Stepping moves** (step-touch, two-step, shuffle, groove-step) are in-place approximations with small foot travel, because there is no IK.
- **Clip motions:** the current Meshy model's clips are wrapped as clip motions and used by the styles where they fit: `Hip_Hop_Dance`, `Joyful_Dance_with_Hand_Sway`, `Boom_Dance` (peak), `Walking` (warm-up), `Idle_02` (silence/neutral) and `Running`.
- **The dog:** the `dog-head` fixture character (Neck and Head only) must run `core.head-nod`.

**Delivery:**
- **M3a:** 8 motions and 3 styles (House, Hip-Hop, Chillout, plus `core`). The user reviews the look.
- **M3b:** the remaining 12 motions and Deep House and Trance.

## 15. Tests and definition of done

All core tests run in `code/tests/` without a window or D3D (`.\build.ps1 -Test` prints `0 failed`).

| Test | Pass condition |
|---|---|
| Content validation | All shipped content is valid; each file in `fixtures/content-bad/` fails with the expected file + JSON pointer |
| Schema files | `docs/dance/schemas/*.json` agree with the validator: each shipped file passes both, and the test lists the fields the validator knows |
| Partial rig | The head-only dog runs `core.head-nod` and never writes an absent joint; a rig with no eligible motion gets the neutral pose, no exception |
| Mixamo mapping | The 67-joint Meshy/Mixamo joint list maps all 19 canonical joints, and `Spine1` is unmapped |
| Axes | A knee bend moves the knee forward on a rig whose leg joints have rotated local axes, and on a rig with an Armature scale of 0.01 |
| Timing | At a steady synthetic tempo, phrase boundaries fall within 20 ms of the beat after the lock |
| Tempo change | Pose and phase change continuously when the BPM steps 100 → 128 |
| Onset jitter | Jumps in `beatPhase` never move a joint more than the velocity limit allows |
| Determinism | The same seed, recorded snapshots and content give byte-identical pose snapshots (golden files) |
| Layer rules | Override priority, the additive clamps and the region conflict rule behave as in section 8 |
| Fallback | An empty pool goes to the fallback style, then the fallback motion, then the neutral pose |
| Mid-fade change | A retarget in the middle of a fade keeps the visible mix (no jump) |
| Robustness | NaN/Inf/zero inputs, a crafted GLB and a 1 MB+ JSON file do not crash the program |
| Performance | The benchmark reports `Update` p50/p95 under 2 ms |
| Manual (user) | The look: front-facing, calm, flowing, on the beat, no shaking with the bass; fps unchanged |

## 16. Milestones (each ends with a review; M3a and M5 end with a test by the user)

| Milestone | What it delivers | Gate |
|---|---|---|
| M0 Foundation | Folders; vendored cgltf and nlohmann/json with licences; `seeded_random`; test project wiring; `docs/dance/architecture.md` | Builds; empty tests green |
| M1 Rig + content | Canonical rig, descriptors (Mixamo, generic, dog fixture), mapping, compatibility; content loader, validator, diagnostics, schemas, `index.json` | Human and dog fixtures; bad-content fixtures |
| M2 Timing | Beat tracker, musical clock, timing policy, states (silence, warm-up, peak) | Timing, tempo-change and jitter tests |
| M3a Motion | Track evaluation, clip motions, blending, limits, velocity limit, smoothing; 8 motions, 3 styles | Golden poses; **user review of the look** in a minimal debug build |
| M4 Choreography | Phrase state machine, planner, repeat rules, auto style, activity | Seeded replay, fallback tests |
| M5 Integration | Figure layer (model, skinning, renderer, facing), keys, menu, card, settings, docs in CHANGES.md | **User's manual test** |
| M3b Library | The remaining 12 motions and 2 styles | Content tests; user review |
| M6 Hardening | Reload command, negative tests, benchmark report, `docs/dance/content-authoring.md` | Acceptance matrix signed off by the user |

**Working rules:**
- each milestone gets its own plan and goes milestone by milestone;
- tests come before content;
- illustrative JSON is never treated as finished content;
- every change carries focused tests and updated docs;
- an unavailable capability stops the work and is asked about, never invented.

## 17. Relation to phase 16

**Phase 16 status:** `suri/phase-16` stays as a reference and is not merged. Its plan for procedural dances (`2026-11-07-phase-16-procedural-dances.md`) is replaced by this specification.

**What carries over from phase 16:** phase 17 is written from scratch in the structure above. Phase 16 code may be read and its proven parts re-implemented:
- the GLB loader and its caps;
- skinning;
- the beat tracker;
- the renderer's passes;
- facing.

When a part is re-implemented, its phase 16 tests come with it.

**Tuning values from the user's tests:**

| Value | Setting |
|---|---|
| Minimum hold | 8 s |
| Fades | 1.2–2 s, smoothstep |
| Tempo low-pass | 2 s |
| Clip rate | 0.8–1.25, changed by at most 0.5/s |
| Pose low-pass | 0.12 s |
| Body opacity | 0.85 |
| Hue smoothing | 1.5 s |
| Facing | Front ±17.5° over 10 s, a full turn every 75 s |

These are the starting points, and the user's feedback stands:
- no shaking with the bass;
- facing front;
- soft transitions;
- calm and flowing rather than frantic.

## 18. Open items (need the user)

1. **Licence of the Meshy/Mixamo model and clips** before anything model-related is committed or packaged.
2. **Style list in the menu:** a fixed Ctrl+6 order (content order) is assumed.
3. **Whether `-Package` ships `content/dance/`:** assumed yes. It is our own content and holds no model files.
