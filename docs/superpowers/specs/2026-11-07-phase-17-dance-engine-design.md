# Phase 17: Dynamic Dance Engine (specification)

Version **3.1**, 2026-11-07. Branch `suri/phase-17`, from `main` 71569be.

This specification replaces `Dynamic_Dance_Engine_Plugin_Spec_v2_EN.docx` (v2.0, November 2026) for this project. It keeps v2's domain model:
- canonical rig;
- motions, phrases and styles as data;
- musical clock;
- seeded planner;
- capability matching.

It also keeps what phase 16 (the dancing-figure feasibility study on `suri/phase-16`, not merged) proved and learned. The generic plugin infrastructure that this host does not need is removed (section 2).

**v3.1** adds the architect's ten amendments to v3.0 (approved as the architectural baseline). Appendix A maps each amendment to its section.

**Keywords:** **must**, **must not** and **may** are binding. "My call" marks a decision made in this document that the user can still overturn.

---

## 1. Summary and boundaries

**What it is.** MilkDrop3 SURI gets a music-reactive, data-driven choreography engine. A rigged 3D character dances on top of the visualizer.
- **Content:** dance styles, moves, phrases and characters are versioned JSON content. Adding one needs no rebuild.
- **Engine:** the engine selects and evaluates choreographic phrases on a musical clock and produces joint poses.
- **Figure layer:** the program's figure layer (model loading, skinning, drawing) turns the poses into the image.
- **Rest of the program:** the rest of MilkDrop (audio capture, presets, UI, settings) stays as it is.

**Goals:**
- Add styles, moves, phrases and characters as content.
- Follow any tempo.
- Work with partial rigs (a head-and-neck dog).
- Same inputs and seed give the same poses (deterministic).
- Calm, flowing movement: one main move at a time, never a jumble of simultaneous moves.

**Supported:** playing **existing** motion-capture or authored animation clips embedded in the model file (clip motions, section 9).

**Out of scope:**
- recording, capturing, generating or learning motion (of any kind);
- recognising the music genre;
- physics and balance;
- several dancers;
- inverse kinematics and foot locking (every move dances in place);
- locomotion across the screen;
- automatic conversion of non-humanoid skeletons to human motion;
- a content editor UI.

## 2. Changes from the v2 document

The host is MilkDrop3: C++17 (MSVC v143), Win32 x86 and Direct3D 9.

| v2 | Here | Why |
|---|---|---|
| TypeScript, Promise, `package.json`, `plugin.manifest.json` | C++17 code inside the program. v2's logical module structure is kept (section 15) | One host, no plugin loader |
| Host ports and a lifecycle facade with events | **No host interfaces.** A plain C++ engine class (section 3) | User decision. There is one caller, and the pure core stays testable without D3D |
| Host audio time, beat grid, downbeats, seek, pause | The program's own beat tracker on live audio (section 11). No song timeline, seek or pause. Bars and phrases are counted from beats | MilkDrop hears live system audio |
| `confidence` from the host | Derived from beat regularity | Available here |
| Events and an error catalogue for listeners | One toast `Figure: <reason>` and an error log file | No listeners exist |
| Full JSON Schema Draft 2020-12 at run time | A hand-written validator for exactly the fields of section 4. Schema files are kept as documentation and are checked by tests | A Draft 2020-12 validator in C++ is a large dependency for a closed format |
| Motions are keyframe tracks only | **Two separate motion kinds:** `tracks` and `clip` | Existing capture-quality clips |
| Hand-calibrated `rotationCorrection` per joint | Automatic calibration through the parent's global rotation (section 6). The correction stays as an optional override | Rigs differ in their axes |
| Meters, radians in content | **Figure heights** (`h`) and **degrees** in content; radians in the run time | Models arrive at any scale; hand authoring |
| Free layering in phrases | One primary override per body region, at most one subtle additive accent, conflicts rejected at load (section 7) | The user's calm-movement preference |
| "Preset" entity | Renamed **tuning profile** | "Preset" already means a MilkDrop preset |
| Hot reload, editor | One "Reload dance content" command (M6); no editor | Useful while authoring |
| Multiple characters | One figure. The engine has no global mutable state | Out of scope |
| 20 motions and 5 styles at once | Delivered in two rounds, M3a and M3b | The look needs tuning with the user |

## 3. Engine interface (C++)

The pure core lives in `code/vis_milk2/dance/`. It has no Win32, no D3D and no file access, except in the content loader, which reads files through the C runtime (`_wfopen`). Strings are UTF-8 `std::string`; paths are `std::wstring`.

```cpp
struct MusicSnapshot {           // built each frame from BeatTracker (section 11)
    float bpm;                   // 0 = no estimate
    float confidence;            // 0..1
    float beatPhase;             // 0..1, 0 = last detected onset (raw; the clock smooths it)
    float energy;                // 0..1, loudness relative to its sliding 30 s peak
    bool  silent;
    bool  drop;                  // a level; the engine uses its rising edge
};

struct SessionConfig {
    std::string styleId;         // "" = Auto
    uint64_t    seed;            // default: from the system clock at turn-on, shown in the debug log
    float       activity;        // 0..1, default 0.65
};

class DanceEngine {
public:
    bool LoadContent(const std::wstring& root, Diagnostics* diag);   // section 13.5
    CompatibilityReport RegisterCharacter(const RigModel& rig, const CharacterDescriptor* desc);
    void Start(const SessionConfig& s);
    void Update(const MusicSnapshot& m, float dtSec, Pose* out);    // out: local T/R/S per model joint
    void SetStyle(const std::string& styleId);                       // "" = Auto; applied at the next run end
    void SetActivity(float a);                                       // clamped to 0..1
    void Stop();
    EngineStatus Status() const;   // state, style, phrase, motion, bpm, timing mode
};
```

**`RigModel`** is a read-only view of the loaded model:
- joints (name, parent, rest T/R/S, ancestors of the root);
- the bind-pose height H (section 6);
- clips (name, duration, tracks).

It is filled from `figure/figure_model.*`, which is pure code too.

**Rules for `Update`:**
- **No allocation, file access or exceptions in `Update`.** All buffers are sized in `RegisterCharacter`.
- **No global state.** Two engines do not share mutable state.

## 4. Content contracts (data dictionary)

### 4.1 Common rules

**Files and encoding:**
- **Encoding:** every file is UTF-8 JSON, one entity per file. Comments are not allowed.
- **Version:** every file has `"schemaVersion": "3.1.0"`. The engine accepts major version 3.
  - A minor version above 1, such as `3.2.0`, is rejected with `UNSUPPORTED_VERSION`.
  - A lower minor version loads as is.
  - Source files are never rewritten.
- **Unknown fields** are an error (`UNKNOWN_FIELD`). There is no `additionalProperties`.

**Value types:**
- **IDs:** `^[a-z0-9]+(-[a-z0-9]+)*\.[a-z0-9]+(-[a-z0-9]+)*$` (namespace.slug, for example `core.knee-bounce`), at most 64 characters, unique across all entity types.
- **Numbers:** must be finite. Integers are written without a fraction.
- **Joint names:** a canonical ID from section 5.
- **Regions:** `core`, `head`, `leftArm`, `rightArm`, `leftLeg`, `rightLeg` (section 7.1).
- **Tags:** `^[a-z0-9-]{1,32}$`, at most 16 per list.

**Content order:** the order of the lists in `index.json` is the content order. It is used for:
- tie-breaking;
- the Ctrl+6 cycle;
- the region priority (section 7.3).

### 4.2 Content index: `content/dance/index.json`

| Field | Type | Req | Default | Rule |
|---|---|---|---|---|
| `schemaVersion` | string | yes | — | `3.1.x` |
| `tuning` | string (path) | yes | — | A tuning-profile file |
| `styles` | array of paths | yes | — | 1–32 entries |
| `phrases` | array of paths | yes | — | 1–512 |
| `motions` | array of paths | yes | — | 1–512 |
| `characters` | array of paths | no | `[]` | 0–64 |

**Paths:**
- **Form:** paths are relative, use `/`, have no `..`, no drive and no leading `/`, and end in `.json`.
- **Location:** every path must resolve inside the content root.
- **Index must be complete:** a test checks that every `.json` under the content root, except the index itself, is listed exactly once.

### 4.3 Style

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `schemaVersion`, `id` | string | yes | — | — |
| `name` | string | yes | — | 1–32 characters; shown in the menu and card |
| `bpmRange` | `{min, max}` numbers | yes | — | 40 ≤ min < max ≤ 220 |
| `countRates` | array of numbers | no | `[1]` | Each one of 0.5, 1, 2. Unique |
| `energy` | `{target, width}` | no | `{0.5, 1.0}` | target 0..1, width 0.05..2 |
| `minConfidence` | number | no | 0 | 0..1 (section 10.3) |
| `phrasePool` | array of `{phrase, weight}` | yes | — | 1–64 entries, phrase = a phrase id (unique within the pool), weight 0.01..100 |
| `fallbackStyle` | string | no | none | The id of a `dance` style (never `core`). The fallback chain must not cycle |
| `role` | string | no | `"dance"` | `"dance"` or `"core"`. Exactly one style must have `"core"` (section 12) |

A `core` style is never chosen by Auto and never appears in the Ctrl+6 cycle. Its pool holds the phrases tagged `idle`, `warmup`, `peak` and `free-run`.

### 4.4 Motion: kind `tracks`

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `schemaVersion`, `id` | string | yes | — | — |
| `kind` | string | yes | — | `"tracks"` |
| `category` | string | yes | — | `groove`, `isolation`, `step`, `wave`, `accent`, `idle` |
| `tags` | array | no | `[]` | — |
| `durationCounts` | number | yes | — | One cycle: 0.25..64 |
| `loop` | bool | no | `true` | false = hold the last key until the layer ends |
| `requiredJoints` | array | yes | — | ≥ 1 canonical id; every joint of a track must be required or optional |
| `optionalJoints` | array | no | `[]` | Disjoint from `requiredJoints` |
| `intensity` | `{min, max}` | no | `{0.3, 1.0}` | 0 ≤ min ≤ max ≤ 1 (section 10.4) |
| `fallback` | array of motion ids | no | `[]` | At most 4 entries; no cycles |
| `tracks` | array | yes | — | 1–64 tracks |

**Track** fields:

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `joint` | string | yes | — | A canonical id |
| `property` | string | yes | — | `rotationDeg` (a `[x,y,z]` character-space Euler, section 6.3) or `translationH` (`[x,y,z]` figure heights; **only on `Hips`**) |
| `interpolation` | string | no | `"cubic"` | `step`, `linear`, `cubic` (section 6.6) |
| `keyframes` | array of `{count, value}` | yes | — | 2–256. `count` is strictly increasing, from 0 to `durationCounts`, both included. `value` is 3 numbers. For a looping motion the first and last values must be equal (within 1e-4) |

**Limits on values:**
- each `rotationDeg` component is within ±180° (was ±90°; changed 2026-11-10 so the Hips can turn the whole body. A spin needs successive keys less than 180° apart: interpolation takes the short way between neighbouring keys);
- each `translationH` component is within ±1 (was ±0.1; recorded dances travel on the floor).

At most one track per joint and property in a motion.

### 4.5 Motion: kind `clip`

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `schemaVersion`, `id` | string | yes | — | — |
| `kind` | string | yes | — | `"clip"` |
| `category`, `tags`, `fallback`, `intensity` | | | | As in 4.4 |
| `clip` | string | yes | — | The animation name in the model file, case-sensitive, 1–128 characters |
| `clipBpm` | number | yes | — | 0 = play at its own speed, else 40..220: the tempo it was animated for |
| `rateRange` | `{min, max}` | no | `{0.8, 1.25}` | 0.25 ≤ min ≤ 1 ≤ max ≤ 4 |
| `regions` | array of regions | no | all six | ≥ 1, unique |
| `requiredJoints` | array | no | `["Hips"]` | Canonical ids that the rig must map |
| `inPlace` | bool | no | `true` | Removes horizontal Hips travel (section 9.3) |

### 4.6 Phrase

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `schemaVersion`, `id` | string | yes | — | — |
| `lengthCounts` | integer | yes | — | 4..64 (was 4, 8, 16 or 32; recorded dances run up to 64 counts) |
| `tags` | array | no | `[]` | `idle`, `warmup`, `peak` and `free-run` are reserved for the `core` style |
| `intensity` | number | no | 0.5 | 0..1 (section 10.4) |
| `energy` | `{target, width}` | no | `{0.5, 1.0}` | As in 4.3 |
| `repeat` | `{min, max}` integers | no | `{1, 2}` | 1 ≤ min ≤ max ≤ 8 |
| `crossfadeCounts` | number | no | 2 | 0.5..8 (clamped in seconds, section 8.5) |
| `layers` | array | yes | — | 1–4 layers, rules in section 7 |

**Layer** fields:

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `motion` | string | yes | — | A motion id |
| `role` | string | yes | — | `primary` or `accent` |
| `start`, `end` | numbers | no | 0, `lengthCounts` | 0 ≤ start < end ≤ lengthCounts, in multiples of 0.25 |
| `weight` | number | no | primary 1.0, accent 0.3 | primary 0.1..1, accent 0.05..**0.5** |
| `regions` | array | no | all regions the motion touches | A subset of them, ≥ 1 |
| `stretch` | bool | no | `false` | A `tracks` motion cycle must divide `end − start` unless this is `true`, in which case one cycle is stretched to fit |

### 4.7 Character descriptor

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `schemaVersion`, `id` | string | yes | — | — |
| `match` | object | no | none | `{"jointPrefix": "mixamorig:"}` or `{"file": "<name>.glb"}`, used for automatic selection (section 5.2) |
| `joints` | object: canonical id → joint entry | yes | — | ≥ 1 entry |
| `neutral` | object | no | rest pose | `{"clip": name, "time": seconds ≥ 0}` and/or `{"offsets": {canonical id: [x,y,z] deg}}`. Offsets are applied after the clip |
| `capabilities` | array of tags | no | `[]` | — |
| `fallback` | array of motion ids | no | `[]` | Used when nothing else fits (section 13.2) |

**Joint entry:**

| Field | Type | Req | Default | Range / rule |
|---|---|---|---|---|
| `bone` | string | yes | — | The exact model joint name, case-sensitive |
| `limitsDeg` | `{x:[lo,hi], y:[lo,hi], z:[lo,hi]}` | no | ±180 | −180 ≤ lo ≤ 0 ≤ hi ≤ 180, in character-space Euler (section 6.7) |
| `rotationCorrection` | `[x,y,z,w]` | no | identity | A unit quaternion (±1e-3) |

### 4.8 Tuning profile

| Field | Type | Default | Range | Used in |
|---|---|---|---|---|
| `activityLevels` | `{low, medium, high}` | 0.35, 0.65, 0.9 | 0..1, increasing | Menu (section 17) |
| `fade` | `{minSec, maxSec}` | 1.2, 3.0 | 0.2 ≤ min ≤ max ≤ 10 | 8.5 |
| `stateFadeSec` | number | 2.0 | 0.2..10 | 12 |
| `minRunSec` | number | 8.0 | 0..60 | 8.4 |
| `styleHoldCounts` | integer | 16 | 4..256 | 10.3 |
| `styleSwitchRatio` | number | 1.25 | 1..4 | 10.3 |
| `timing` | `{lockConf, softConf, freeRunAfterSec, recoverConf, recoverSec, freeRunBpm}` | 0.8, 0.5, 4, 0.6, 2, 90 | conf 0..1, sec 0..30 (`freeRunAfterSec` 0.5..30), bpm 40..220 | 8.2 |
| `warmup` | `{seconds, lowEnergy, maxSeconds}` | 6, 0.35, 20 | — | 12 |
| `peakSeconds` | number | 6 | 1..30 | 12 |
| `smoothingSec` | number | 0.12 | 0..1 | 7.6 |
| `maxJointSpeedDegPerSec` | number | 720 | 30..3600 | 7.6 |
| `accentMaxDeg` | number | 15 | 0..45 | 7.4 |
| `accentMaxH` | number | 0.02 | 0..0.1 | 7.4 |
| `latencyMs` | number | 0 | −500..500 | 11 |
| `layerBlendCounts` | number | 0.5 | 0..2 | 7.5 |

Every field is optional and missing fields take the default. The file itself is required, and `{}` is valid.

### 4.9 Complete valid examples

`index.json`:
```json
{ "schemaVersion": "3.1.0", "tuning": "tuning.json",
  "styles": ["styles/core.json", "styles/house.json"],
  "phrases": ["phrases/core/idle-breathe.json", "phrases/house/basic-eight.json"],
  "motions": ["motions/core/knee-bounce.json", "motions/core/sway.json",
              "motions/core/head-nod.json", "motions/house/jacking.json", "motions/core/idle-clip.json"],
  "characters": ["characters/dog-head.json"] }
```

`styles/house.json`:
```json
{ "schemaVersion": "3.1.0", "id": "house.style", "name": "House",
  "bpmRange": { "min": 115, "max": 130 }, "countRates": [1, 0.5],
  "energy": { "target": 0.6, "width": 0.5 }, "minConfidence": 0.5,
  "phrasePool": [ { "phrase": "house.basic-eight", "weight": 4 } ] }
```

`motions/core/knee-bounce.json` (down on every count; thigh forward and shin back by the sign rules of section 6.3):
```json
{ "schemaVersion": "3.1.0", "id": "core.knee-bounce", "kind": "tracks", "category": "groove",
  "tags": ["bounce", "lower-body"], "durationCounts": 1, "loop": true,
  "requiredJoints": ["LeftUpperLeg", "LeftLowerLeg", "RightUpperLeg", "RightLowerLeg"],
  "optionalJoints": ["Hips"], "intensity": { "min": 0.3, "max": 1.0 },
  "fallback": ["core.sway"],
  "tracks": [
    { "joint": "LeftUpperLeg",  "property": "rotationDeg",
      "keyframes": [ {"count": 0, "value": [-12,0,0]}, {"count": 0.5, "value": [0,0,0]}, {"count": 1, "value": [-12,0,0]} ] },
    { "joint": "LeftLowerLeg",  "property": "rotationDeg",
      "keyframes": [ {"count": 0, "value": [25,0,0]},  {"count": 0.5, "value": [0,0,0]}, {"count": 1, "value": [25,0,0]} ] },
    { "joint": "RightUpperLeg", "property": "rotationDeg",
      "keyframes": [ {"count": 0, "value": [-12,0,0]}, {"count": 0.5, "value": [0,0,0]}, {"count": 1, "value": [-12,0,0]} ] },
    { "joint": "RightLowerLeg", "property": "rotationDeg",
      "keyframes": [ {"count": 0, "value": [25,0,0]},  {"count": 0.5, "value": [0,0,0]}, {"count": 1, "value": [25,0,0]} ] },
    { "joint": "Hips", "property": "translationH",
      "keyframes": [ {"count": 0, "value": [0,-0.03,0]}, {"count": 0.5, "value": [0,0,0]}, {"count": 1, "value": [0,-0.03,0]} ] } ] }
```

`motions/core/idle-clip.json`:
```json
{ "schemaVersion": "3.1.0", "id": "core.idle-clip", "kind": "clip", "category": "idle",
  "clip": "Idle_02", "clipBpm": 0, "fallback": ["core.sway"] }
```

`phrases/house/basic-eight.json`, with one primary move and one subtle accent on a different region:
```json
{ "schemaVersion": "3.1.0", "id": "house.basic-eight", "lengthCounts": 8,
  "intensity": 0.6, "energy": { "target": 0.6, "width": 0.5 },
  "repeat": { "min": 2, "max": 4 }, "crossfadeCounts": 2,
  "layers": [
    { "motion": "house.jacking",  "role": "primary" },
    { "motion": "core.head-nod",  "role": "accent", "weight": 0.25, "start": 4, "end": 8 } ] }
```

`characters/dog-head.json`:
```json
{ "schemaVersion": "3.1.0", "id": "char.dog-head",
  "match": { "file": "dog.glb" },
  "joints": {
    "Neck": { "bone": "dog_neck_01", "limitsDeg": { "x": [-20, 20], "y": [-30, 30], "z": [-10, 10] } },
    "Head": { "bone": "dog_head",    "limitsDeg": { "x": [-18, 18], "y": [-25, 25], "z": [-12, 12] } } },
  "capabilities": ["head-isolation"], "fallback": ["core.head-nod"] }
```

`tuning.json` (all defaults, written out):
```json
{ "schemaVersion": "3.1.0", "activityLevels": { "low": 0.35, "medium": 0.65, "high": 0.9 },
  "fade": { "minSec": 1.2, "maxSec": 3.0 }, "stateFadeSec": 2.0, "minRunSec": 8.0,
  "styleHoldCounts": 16, "styleSwitchRatio": 1.25,
  "timing": { "lockConf": 0.8, "softConf": 0.5, "freeRunAfterSec": 4, "recoverConf": 0.6, "recoverSec": 2, "freeRunBpm": 90 },
  "warmup": { "seconds": 6, "lowEnergy": 0.35, "maxSeconds": 20 }, "peakSeconds": 6,
  "smoothingSec": 0.12, "maxJointSpeedDegPerSec": 720, "accentMaxDeg": 15, "accentMaxH": 0.02, "latencyMs": 0,
  "layerBlendCounts": 0.5 }
```

The shipped `content/dance/` must contain each of these examples, extended as needed (for example the `core.style` and `idle-breathe` files that the index names). The test suite loads all of it with zero errors.

## 5. Canonical rig and character binding

### 5.1 Canonical joints

| Region | Joints |
|---|---|
| `core` | `Hips, Spine, Chest` |
| `head` | `Neck, Head` |
| `leftArm` | `LeftShoulder, LeftUpperArm, LeftLowerArm, LeftHand` |
| `rightArm` | `RightShoulder, RightUpperArm, RightLowerArm, RightHand` |
| `leftLeg` | `LeftUpperLeg, LeftLowerLeg, LeftFoot` |
| `rightLeg` | `RightUpperLeg, RightLowerLeg, RightFoot` |

**Model joints outside the list** (fingers, toes, a second spine joint) belong to the region of their nearest mapped ancestor. Joints with no mapped ancestor belong to `core`. Clips animate them, and tracks never do.

### 5.2 Choosing a descriptor (in this order, first match wins)

1. A file `<model>.dance.json` next to the `.glb`.
2. A content character whose `match.file` equals the model's file name.
3. A content character whose `match.jointPrefix` is the prefix of the model's root joint.
4. The **built-in Mixamo descriptor**, when at least 15 of the 19 canonical joints resolve. It maps:
   - `Hips→Hips`, `Spine→Spine`, `Spine2→Chest`, `Neck`, `Head`;
   - `LeftShoulder`, `LeftArm→LeftUpperArm`, `LeftForeArm→LeftLowerArm`, `LeftHand`;
   - `LeftUpLeg→LeftUpperLeg`, `LeftLeg→LeftLowerLeg`, `LeftFoot`;
   - the same for Right.

   Each name is tried with the prefix `mixamorig:` and without it. `Spine1` is not mapped. Its neutral pose is `{"clip": "Idle_02", "time": 0}` when that clip exists, otherwise:
   - `LeftUpperArm [0,0,-75]` and `RightUpperArm [0,0,75]`;
   - which brings T-pose arms down by the sign rules of section 6.3.
5. The **generic descriptor**. It maps each joint whose name after the last `:` equals a canonical id, ignoring case. It uses the first joint in joint order.

Name matching is used only in steps 4–5, which v2 permits as named aliases. Steps 1–3 are explicit.

### 5.3 Registering a character

**`RegisterCharacter` binds:**
- **joints:** each descriptor joint whose `bone` is missing is reported, and that canonical joint counts as absent;
- **clips:** section 9.1.

It returns a `CompatibilityReport`:
- the mapped and missing canonical joints;
- the usable and unusable motions with a reason (`MISSING_JOINT <id>`, `MISSING_CLIP <name>`, `EMPTY_CLIP`);
- the usable phrases per style.

**A motion is usable** when every `requiredJoint` is mapped and, for a clip motion, its clip is bound.

**A phrase is usable** when its primary layers are usable. An unusable accent layer is dropped for this rig (section 13.2).

**The rig is rejected** (status `RIG_UNSUPPORTED`; the figure stays off with the toast `Figure: this model cannot be posed`) only when it has no joints, or when no canonical joint is mapped and no clip is bound.

## 6. Pose mathematics

### 6.1 Spaces

| Space | Definition |
|---|---|
| Joint local | The joint's T, R (unit quaternion) and S relative to its parent; matrix `M = T · R · S` |
| Root ancestors | `A`: the product of the non-joint nodes above the root joint (for example a Mixamo Armature, scale 0.01). Identity if there are none |
| Character space | glTF scene space = `A · …`. +Y up, +Z front (the figure faces +Z), right-handed, so +X is the figure's **left** |
| Rest pose | The local TRS stored in the file's nodes |
| Bind pose | Given by the inverse-bind matrices; used **only** for skinning |
| Neutral pose `N` | The rest pose, then the descriptor's neutral clip sample, then its neutral offsets (section 6.4). Track motions are deltas from `N` |
| Figure height `H` | `boundsMax.y − boundsMin.y` of the bind-pose mesh in character space. All `translationH` values are multiplied by `H` |

**Global transform:** `G_j = G_parent(j) · M_j`, and for a root joint `G_j = A · M_j`.

### 6.2 Quaternion convention

**Format:**
- **Layout:** quaternions are `[x, y, z, w]` (Hamilton), unit length, and rotate column vectors: `v' = q v q*`.
- **Composition:** `q1 · q2` means apply `q2` first, then `q1`. This matches `G = G_parent · M`.
- **Hemisphere:** two quaternions are treated as the same rotation when one is the negative of the other. Every blend first flips `b` when `dot(a, b) < 0`.

### 6.3 Character-space Euler (`rotationDeg`)

A value `[x, y, z]` in degrees means `Δ = qY(y) · qX(x) · qZ(z)`: the rotation about Z happens first, then X, then Y, all about **character** axes.

Sign rules, by the right-hand rule:

| Component | Axis | Positive value |
|---|---|---|
| `x` (pitch) | +X | An upright segment tips **forward** (+Z); a hanging segment swings **backward** (−Z) |
| `y` (yaw) | +Y | The front (+Z) turns toward +X (the figure's left) |
| `z` (roll) | +Z | An upright segment leans to the figure's **right** (−X); a hanging segment swings to the figure's **left** (+X) |

### 6.4 Applying a delta to a joint

**Rotation.** For a joint j with parent global `G_p` (or `A` for a root), let `P = rot(G_p)` be its rotation part: the columns of the upper 3×3 normalised, then turned into a quaternion. A character-space rotation `Δ` is applied as:

```
R'_j = normalize( P⁻¹ · Δ · P · C_j · R_j · C_j⁻¹ )        (C_j = rotationCorrection, default identity)
```

So the joint's global rotation becomes `Δ · rot(G_j)`, rotating about the joint's own origin. A rotation the rig already has is not double-counted: `Δ` is a delta from the current pose.

**Translation** (Hips only):

```
T'_j = T_j + lin(G_p)⁻¹ · (d · H)
```

`d` is the `translationH` vector and `lin` is the upper 3×3, scale included. This is why an Armature scale of 0.01 still gives a dip of 3 % of the figure's height.

**Scale** is never animated by tracks. Clips may animate it. If any joint's global scale is non-uniform by more than 1 % (column lengths differ), `RegisterCharacter` reports `NONUNIFORM_SCALE` as a warning: rotations stay correct for the joint's own axes, but `P` is approximate.

**Evaluation order:**
- **One pass, parents first.** Joints are visited in a parent-first order that is computed once in `RegisterCharacter`. The skin's joint order may list a child before its parent.
- **What each visit does.** It (a) takes its parent's final global, (b) applies the joint's deltas, (c) computes its own global.
- **Why one pass is enough.** Every delta sees its parent's final pose, so no second pass is needed and the result does not depend on the order of the tracks.

### 6.5 Numerical test cases (each must pass within 1e-4)

| # | Setup | Operation | Expected |
|---|---|---|---|
| P1 | Root joint, `A = I`, `R = I`, child at local `(0,−1,0)` | `rotationDeg [90,0,0]` on the root | Child world `(0, 0, −1)` |
| P2 | Same, but the parent global is rotated `qY(90°)`, joint `R = I`, child local `(0,−1,0)` | `rotationDeg [90,0,0]` | Child world `(0, 0, −1)`: the same as P1, independent of local axes |
| P3 | `A = scale 0.01`, Hips local T `(0,100,0)`, `H = 1.8` | `translationH [0,−0.03,0]` | Hips world y = 1.0 − 0.054 = **0.946** |
| P4 | Vector `(0,0,1)` | `Δ` from `[90,90,0]` | `(0,−1,0)`. The other order would give `(1,0,0)`, so this pins the Euler order |
| P5 | Blend `I` and `qX(90°)`, weight 0.5 (nlerp) | — | `qX(45°)` |
| P6 | Blend `qX(30°)` and `−qX(30°)`, weight 0.5 | — | `qX(30°)`: the hemisphere flip |
| P7 | Accent `[40,0,0]` with `accentMaxDeg` 15 and weight 0.5 | — | 15°: 40 × 0.5 = 20, clamped to 15 |
| P8 | Limits `x:[−10,10]`, a joint pose that is 25° about X from neutral | Apply limits | 10° about X |
| P9 | A 2-joint chain with the child listed **before** the parent in the skin | Skin and evaluate | The same globals as the parent-first listing |

### 6.6 Interpolation

**Methods:**
- **Rotations** between keys: the key values are turned into quaternions, then:
  - `linear`: slerp;
  - `cubic`: a Catmull-Rom spline on the quaternion components (with the hemisphere made consistent along the keys), then normalised;
  - `step`: holds the key value.
- **Translations:** component-wise, with the same three methods.

**Neighbours for the spline:**
- **Looping motions:** the neighbours wrap around the cycle.
- **Non-looping motions:** the end keys are repeated.

### 6.7 Joint limits

**How a joint is limited:**
- the joint's resulting rotation relative to neutral, `rot(G_j) · rot(G_j^N)⁻¹`, is expressed as a character-space Euler in the order of section 6.3;
- each component is clamped to `limitsDeg`;
- the result is turned back into a rotation.

**Where limits apply:** to tracks and to clips (a clip that already exceeds a limit is clamped too). Joints without limits are not changed.

## 7. Motion layering

### 7.1 Body regions

Each canonical joint belongs to exactly one of the six regions in 5.1. A motion **touches** a region when it has a track on a joint of that region; a clip touches the regions it declares.

### 7.2 Layer rules (checked at load, `LAYER_CONFLICT` otherwise)

At every count `c` of a phrase:
1. **One primary per region.** A region has at most one `primary` layer covering it. Several primary layers may be active only on **disjoint** regions.
2. **One accent in the phrase.** At most **one** `accent` layer is active in the whole phrase at count `c`.
3. **No gap without a primary.** At least one primary layer is active at every count: the phrase never falls back to bare neutral in the middle.

### 7.3 Resolution

**At run time:**
- **Uncovered regions:** a region that no primary covers keeps the neutral pose.
- **No overlap inside a phrase:** rules 1 and 2 make same-region conflicts inside a phrase impossible, so run-time resolution is only needed between phrases (cross-fade, section 8.5) and during the short blend at a layer switch inside a phrase (7.5).
- **Clip joints outside the regions:** a clip layer writes only the joints of its declared regions. The joints of the other regions are left to the other layers or to neutral.

**Order:** the region processing order is the fixed order of section 5.1 (`core, head, leftArm, rightArm, leftLeg, rightLeg`), and within a region parents come first. It is deterministic and does not depend on file order.

### 7.4 Per-joint composition

The order for each joint is:
1. **Start:** start from neutral `N`.
2. **Primary:**
   - **tracks:** `R ← slerp(R_N, Δ_tracks ⊗ R_N, weight)`, where `Δ ⊗` means "apply in character space" (section 6.4);
   - **clip:** `R ← slerp(R_N, R_clip, weight)`.
3. **Accent:** `Δ_acc` from the accent track, scaled by `weight`, with each Euler component clamped to ±`accentMaxDeg` (translations to ±`accentMaxH`). It is applied after the primary.
4. **Intensity:** scales the motion's deviation from neutral, `R ← slerp(R_N, R, i)`, with `i` from section 10.4.

### 7.5 Blend at layer switches

A layer that starts or ends inside a phrase (for example a primary that switches at count 4 or 8) blends in and out over a short time instead of cutting, so arms and feet do not jump at the switch. The blend is run time only: the layer rules of 7.2 apply to the authored windows `[start, end)`, and the blend never makes authored content invalid. `c` is the count in the phrase (8.1).

1. **Blend length:** `b = layerBlendCounts` (4.8), in counts, default 0.5, range 0..2. `b = 0` gives hard switches (no ramp and no tail).
2. **Exempt layers:** a whole-phrase layer (start 0, end `lengthCounts`, a looping tracks motion or a clip; it counts from the run start, 8.3) has no ramp and no tail.
3. **Ramp in:** while `start ≤ c < start + b`, the layer's ramp is `smoothstep((c − start) / b)`.
   - A layer whose `start` is 0 ramps in only on a later play of the run (play > 0) that the run continued into (rule 5). A layer that also played at the end of the previous play (`end = lengthCounts`) is not ramped. On a wrapped play the regions of a layer at count 0 are either held by a tail of the previous play or neutral, so the ramp blends from that tail or from neutral.
   - In the first play of a run, a layer at count 0 is not ramped: the run crossfade (8.5) already blends it.
4. **Tail:** while `end ≤ c < end + b`, the layer stays active and is **outgoing**. Its count and clip time continue.
   - **Per region:** its held regions (`holdMask`) are those of its own regions that the primaries active in this frame and not outgoing cover. On them it keeps its full weight, and the composer lands on the incoming move.
   - On its other regions its ramp is `1 − smoothstep((c − end) / b)`: it fades to neutral.
   - An accent's tail always ramps down, on every region.
   - **Joints a blending primary does not animate:** a primary that is outgoing or ramping in first forms its own pose at `weight · intensity` from neutral, with neutral on the joints of its regions that its motion does not animate. It then mixes that pose into the joint by its ramp (by 1 on a held region). At a ramp of 1 the joint is exactly the layer's own pose, so nothing that an outgoing layer left there snaps when its tail ends.
5. **Wrap:** a tail past `lengthCounts` continues in `[0, b)` of the next play, only when the run continues into that play: its planned plays, the minimum hold of 8.4, a run that carries on with the same phrase, or a run that keeps playing as the outgoing run of a crossfade (8.5). From the frame on which a fade away from a run starts (a run end into another run, or a state change), that run wraps as if it continued, so the layer that ended gets its tail and the layer at count 0 its ramp while the fade proceeds. A run that ends and is neither continued nor faded from plays no further.
6. **No double counting:** a layer is never in its tail and active again in the same frame. When its next activation starts before its tail ends, the tail stops.
7. **Effective weight:** the layer's weight is `weight · ramp`.
8. **Order:** the composer applies primaries before accents, and within each role the outgoing layers first, before the other keys of the canonical order (7.3). An outgoing primary at weight 1 and an incoming primary at weight `t` on one region then give `slerp(outgoing, incoming, t)` (at intensity 1).
9. **Layer cap:** at most 4 layers are active. A run keeps at most 4 layers, and by rule 6 each gives at most one active layer per frame, so tails can never exceed the cap.

### 7.6 Global post-processing (in this order)

After the per-joint composition, every frame:
1. **Joint limits** (6.7).
2. **Speed limit:** the angular change per frame of each joint is limited to `maxJointSpeedDegPerSec · dt`, and the Hips translation change to 1 h/s · dt.
3. **Smoothing:** a low-pass toward the result with τ = `smoothingSec`, `k = 1 − exp(−dt/τ)` (nlerp).

The smoothing runs last, so speed-limited steps are rounded too.

## 8. Timing: clock, cycles, phrases, runs, fades

### 8.1 Musical clock

**`beatPosition`** is a double that counts beats from `Start`.
- **Smoothed tempo:** `bpmS` low-pass of `bpm` with τ = 2 s. Zero and invalid values are ignored (section 13.3).
- **Advance:** `beatPosition += (bpmS / 60) · dt + k_pll · wrap(beatPhase − frac(beatPosition)) · dt`.
  - `wrap` gives a value in [−0.5, 0.5).
  - `k_pll` = 2.0 /s in `locked` mode and 0.5 /s in `soft` mode; there is no correction in `free-run`.
- **Monotonic:** the correction term is limited so `beatPosition` never decreases. Each frame adds at least 0.25 · `bpmS/60 · dt`.
- **Counts:** `count = (beatPosition − runStartBeat) · countRate`. All boundaries are in counts, so a tempo change never moves a boundary in count space.

### 8.2 Timing modes (from `confidence`, thresholds from the tuning profile)

| Mode | Enter | Leave | Effect |
|---|---|---|---|
| `locked` | conf ≥ `lockConf` | conf < `lockConf` | Full PLL, full intensity |
| `soft` | `softConf` ≤ conf < `lockConf` | either side | PLL 0.5 /s; intensity × 0.8 |
| `held` | conf < `softConf` | conf ≥ `softConf` | Keeps the last `bpmS`; no PLL; after `freeRunAfterSec` it goes to `free-run` |
| `free-run` | `held` for `freeRunAfterSec` | conf ≥ `recoverConf` for `recoverSec` | The clock runs at `freeRunBpm`, approached with τ = 2 s. The dance goes on: a locked dance keeps playing, otherwise the current style's pool, with no style change (changed 2026-11-23: there is no `core.free-run` phrase any more). Intensity × 0.5. In `held`, a tracker tempo that matches the remembered `bpmS`, or a musical ratio of it (1/2, 2/3, 3/4, 4/3, 3/2, 2, within ±4 %), does not count toward `free-run` |

The card shows `free` while in `free-run`.

### 8.3 Five different durations (all distinct)

| Term | Unit | Defined by | Meaning |
|---|---|---|---|
| Motion cycle | counts | `durationCounts` | One loop of a tracks motion; for a clip, one loop of the clip (seconds × rate) |
| Layer span | counts | `start..end` | When the layer plays inside the phrase. A looping motion repeats its cycle; a non-looping one holds the last key |
| Phrase length | counts | `lengthCounts` | One play of the phrase |
| Run | plays | `repeat` | The same phrase played `n` times in a row, with `n = min + round((max − min) · (1 − activity))` (lower activity gives longer runs and calmer changes) |
| Crossfade | seconds | `crossfadeCounts` | The overlap between two runs (8.5) |

### 8.4 Minimum hold

A run ends at its last phrase boundary, but no earlier than `minRunSec` after it started.
- **Too short:** if the run reaches its last boundary before `minRunSec`, it plays one more full phrase.
- **Interrupting a run:** only a state change (section 12) can interrupt a run. A style change and the planner wait for the run end.

### 8.5 Crossfades

**When and how long:**
- **Start:** at the boundary between runs.
- **Length:** `crossfadeCounts` of the **incoming** phrase, turned into seconds at the current `bpmS` and clamped to `fade.minSec..fade.maxSec`. A state change uses `stateFadeSec` instead.
- **Shape:** the weight follows smoothstep in time.

**During the fade:**
- the outgoing run keeps playing (its motions keep looping, and its layer tails wrap past its end as in a continuing run, 7.5 rule 5);
- the incoming run starts at count 0 on the boundary;
- per joint, the result is `slerp(outgoing, incoming, w)`.

**Retarget in the middle of a fade:** the current visible pose is copied into a preallocated **frozen pose**, and a new fade runs from the frozen pose to the new target. At most one fade is active, the visible pose never jumps, and no allocation happens. The frozen pose does not move, which is acceptable because the fade lasts at least 1.2 s and the smoothing applies.

## 9. Clip motions

### 9.1 Binding (in `RegisterCharacter`)

**A clip motion binds** to the model clip whose name equals `clip` exactly. It is **unusable** when:
- the clip is missing (`MISSING_CLIP`);
- its duration ≤ 0 (`EMPTY_CLIP`);
- it has no track on a joint inside the motion's regions (`EMPTY_CLIP`);
- a `requiredJoint` is unmapped (`MISSING_JOINT`).

**Model clips that no motion names** are ignored.

### 9.2 Sampling and timing

- **Clip time:** each active clip layer has its own clip time `t`, set to 0 when its layer starts.
- **Advance:** each frame `t += dt · rate`. `rate = 1` when `clipBpm` is 0; otherwise `rate` follows `clamp(bpmS / clipBpm, rateRange)` and changes by at most 0.5 per second.
- **Looping:** `t` wraps modulo the clip duration (`fmod`, exact over hours).
- **Speed:** the clip is **not** slowed by any extra speed factor. Phase 16's 0.75 factor is replaced by `clipBpm` and `rateRange`.
- **Sampling:** linear and step as in the file; cubic-spline samplers use their key values.
- **Joints written:** only model joints inside the layer's regions (section 5.1) are written.
- **No time base in free-run:** with no `bpmS` (free-run) the rate goes back to 1.
- **Not synced to the beat.** A clip's own beat is not tied to `beatPosition`. Clips are tempo-matched, not phase-locked. This is my call: aligning a capture clip's internal beats needs beat markers that the files do not have.

### 9.3 In place

With `inPlace: true` (the default), the X and Z components of the Hips translation are replaced by the neutral pose's values every frame. Y (up and down) is kept, so walking and running clips stay in place.

### 9.4 Fallback

**An unusable clip motion:**
- is skipped by the planner;
- its phrase is unusable if it is a primary layer. A clip motion is never an accent: the validator rejects a clip motion with role `accent` (`OUT_OF_RANGE` at `/layers/<i>/motion`), because an accent is an additive, clamped delta and a clip is an absolute pose (M3a ruling);
- `fallback` lists motions to try **only** where a single motion is needed (the character's safe motion and the free-run groove; section 13.2).

Phrases are never rewritten with fallback motions, because that would change the authored choreography.

## 10. Planner (deterministic)

### 10.1 When it runs

**Runs** at every run end (8.4) and when a state change returns to `Normal`.

**Inputs:**
- the style (fixed by the user's lock, or chosen by 10.3);
- `bpmS`, `energy` and `activity`;
- the history of the last 8 phrase runs;
- the PRNG.

### 10.2 Phrase score

For each usable phrase `p` in the style's pool, with pool weight `wp`:

```
fit(x, lo, hi) = 1                          if lo <= x <= hi
               = exp(-((d / 10)^2))         otherwise, d = BPM distance to the nearer edge
bpmFit(p)      = max over r in style.countRates of fit(bpmS * r, lo, hi) * (r == 1 ? 1 : 0.8)
                 (and that r becomes the run's countRate; bpmS = 0 gives 0.5 with r = 1)
energyFit(p)   = exp(-(((energy - p.energy.target) / p.energy.width)^2))
activityFit(p) = max(0.2, 1 - 0.8 * |p.intensity - activity|)
novelty(p)     = 0.3 if p is one of the last 2 runs, 0.6 if one of runs 3..8, else 1
score(p)       = wp * bpmFit * energyFit * activityFit * novelty
```

**The choice:**
- **Draw:** with `u = next32() / 2^32` from xoshiro128** (seeded from `SessionConfig.seed` by splitmix64), it picks the first phrase, in pool order, whose cumulative score exceeds `u · Σscore`.
- **Fallback:** if `Σscore` is 0 or the pool has no usable phrase, it uses the style fallback chain (section 13.2).

### 10.3 Auto style choice and hysteresis

For each `dance` style `s`:

```
styleBpm(s)  = max over r of fit(bpmS * r, s.bpmRange) * (r == 1 ? 1 : 0.8)
styleConf(s) = confidence >= s.minConfidence ? 1 : 0.5
S(s)         = styleBpm(s) * energyFit(s.energy) * styleConf(s)
```

**When it runs:** only at a run end. The best style `b` (ties go to the earlier one in content order) replaces the current style `c` only when **all** of these hold:
- `c` has been active for at least `styleHoldCounts` counts **and** `minRunSec`;
- `S(b) ≥ S(c) · styleSwitchRatio + 0.05`.

**At start**, the first style is the best one, with no ratio test. A locked style (Ctrl+6) skips 10.3.

### 10.4 Activity and intensity

**Intensity per layer:**

```
i = lerp(motion.intensity.min, motion.intensity.max, activity) * modeFactor
```

`modeFactor` is 1 in `locked`, 0.8 in `soft` and `held`, and 0.5 in `free-run`. `i` is used in step 4 of section 7.4.

**Other effects of activity:**
- the run length (8.3);
- `activityFit`.

## 11. Audio: the beat tracker

The tracker is re-implemented from phase 16, where the design was proven.

**Input:** the raw `imm` band levels of MilkDrop's per-frame bass, mid and treble, from the live capture.

**What it computes:**
- **Scale:** it is scale-invariant.
- **Onsets:** a 100 Hz onset grid in an 8 s ring buffer. There is no heap memory.
- **Tempo:** from autocorrelation over lags of 35–300 BPM, folded into 70–180 BPM and refreshed every 0.25 s.
- **Confidence:** the normalised height of the autocorrelation peak (the regularity).
- **Loudness:** with τ = 1 s. `energy` is the loudness divided by its sliding 30 s peak, clamped to 0..1.
- **Silence:** after at least 1.5 s at an adaptive noise floor, and also at start-up.
- **Drop:** a loud return after a quiet passage. Changed 2026-11-28 (false Peaks in rhythmic music, missed drops after a build-up): the quiet passage is the 1 s loudness under 0.5x the level before it for 2 s at a stretch, reaching 0.35x at least once; the drop is the loudness back at 0.7x that level, at most 16 s after the quiet passage ended (a build-up may come between).
- **Beat phase:** taken from the onset peaks.

**Latency:** `latencyMs` shifts `beatPhase` by `latencyMs · bpmS / 60000`.

**Octave guard:** a new tempo about 2× or 0.5× the current one (±5 %) is accepted only after it persists for 4 s. This stops the half- and double-time flips of the folded estimate.

## 12. States and precedence

**Four states, highest precedence first:**

| # | State | Enter | Leave | Plays |
|---|---|---|---|---|
| 1 | `Silence` | `silent` | `silent` ends → `WarmUp` | A `core` phrase tagged `idle` |
| 2 | `Peak` | Rising edge of `drop` in `Normal` | After `peakSeconds` → `Normal` | A `core` phrase tagged `peak` |
| 3 | `WarmUp` | Leaving `Silence`, and at `Start` | After `warmup.seconds`, extended while `energy < warmup.lowEnergy`, at most `warmup.maxSeconds` → `Normal` | A `core` phrase tagged `warmup` |
| 4 | `Normal` | As above | — | The planner (10) |

**Transition rules:**
- **Immediate, with a state fade.** A state change is immediate (it does not wait for a boundary), uses `stateFadeSec`, and starts a new run at count 0.
- **Interrupting a fade.** A change in the middle of a fade uses the frozen-pose rule (8.5).
- **Precedence.** A higher state interrupts a lower one at any time. `Silence` interrupts everything. A `drop` is ignored in `Silence`, in `WarmUp` and in `Peak` itself; a second drop does not restart the timer.
- **Leaving Peak and WarmUp.** They end on their timers, not at a phrase boundary.
- **Back to Normal.** Returning to `Normal` runs the planner at once. The style is kept if it is still valid; otherwise it is chosen again with no hysteresis.
- **Low confidence.** In `Normal`, `free-run` keeps the current style or locked dance on the free-running clock (8.2). In `WarmUp` and `Peak`, low confidence only changes the clock and intensity. Their phrases continue.
- **Style lock (Ctrl+6).** It affects `Normal` only; `Silence`, `WarmUp` and `Peak` still apply. This is my call: the figure should still rest in silence.
- **Missing core phrase.** If no usable `core` phrase exists for a state, the state plays the character's safe motion (13.2).

## 13. Robustness and edge cases

### 13.1 Invalid input values (guarded at the top of `Update`)

| Input | Rule |
|---|---|
| `dt` NaN, Inf or ≤ 0 | Treated as 0: the pose is held, but smoothing still converges on the next valid frame |
| `dt` > 0.25 s | Clamped to 0.25 s, so a window drag does not jump the dance |
| `bpm` NaN, Inf, < 0 or > 300 | Treated as 0 (no estimate) |
| `confidence` NaN or out of range | NaN becomes 0, then clamped to 0..1 |
| `beatPhase` NaN or out of 0..1 | No PLL correction this frame |
| `energy` NaN | The last valid value is kept |
| A non-finite value inside the pose (should not happen) | That joint reverts to neutral, and a debug counter increases |

### 13.2 Missing or unusable content

**Fallback chain, applied in order:**
1. **The style's pool:** its usable phrases.
2. **`fallbackStyle` chain:** the pools of the styles along it.
3. **The character's safe motion:** the first usable motion of `character.fallback`, then the `fallback` lists of those motions, played as a one-layer phrase of 8 counts.
4. **Neutral pose:** with status `NO_ELIGIBLE_CONTENT`. One toast `Figure: no dance fits this model` is shown per session.

**Missing pieces:**
- **Missing clip:** see 9.1 and 9.4.
- **An unusable accent** is dropped and the phrase still plays.
- **An unusable primary** makes the phrase unusable for this rig.

### 13.3 Tempo changes

**What happens on a change:**
- **Smoothing:** `bpmS` is smoothed with τ = 2 s, and the octave guard of section 11 applies.
- **Boundaries:** they live in counts, so they do not move.
- **Fade length:** a crossfade's length in seconds is fixed when the fade starts.
- **Clip rate:** clip rates change by at most 0.5 per second.
- **Style:** a sustained change can switch the style only at a run end, through the hysteresis of 10.3.

### 13.4 Rig problems

These are covered in 5.3 (rejection and partial joints) and 6.4 (non-uniform scale).

### 13.5 Content load and reload

**`LoadContent` is atomic:**
1. Parse and validate everything into a new registry.
2. On any error, nothing changes, the errors go to `dance-errors.txt` next to `milk2.ini`, and one toast `Figure: dance content has errors (see dance-errors.txt)` is shown.
3. On success, the new registry is **pending**. It becomes active at the next run end, or immediately if the engine is stopped.
4. The active run finishes with the old registry. At most two registries exist, and the old one is freed after the swap.
5. After the swap, `RegisterCharacter` binding is recomputed for the new registry. That step allocates, but it runs at the swap point, not inside the per-frame path.
6. If the locked style no longer exists, the lock returns to Auto with a toast.

**As built (M6, 2026-11-28):**
- Content that cannot pose the registered character counts as an error, like a content error.
- At the swap, the new run fades from the frozen visible pose, and the composer keeps its speed-limit and smoothing state.
- The clock and the state machine run on, so the new `timing` and state tuning apply at the next turn-on.
- A second reload while one is pending replaces it.

**Limits:**
- each file at most 1 MB;
- JSON nesting depth at most 16;
- at most 2,000 files;
- at most 512 phrases and 512 motions.

**Error format:** each error has a code, the file path and a JSON pointer, for example `UNKNOWN_REFERENCE motions/core/knee-bounce.json#/fallback/0 "core.swayy"`.

**Error codes:**

| Code | Meaning |
|---|---|
| `PARSE_ERROR` | The file is not valid JSON |
| `UNSUPPORTED_VERSION` | Section 4.1 |
| `UNKNOWN_FIELD`, `MISSING_FIELD`, `WRONG_TYPE` | A field problem |
| `OUT_OF_RANGE`, `NONFINITE` | A value problem |
| `DUPLICATE_ID`, `UNKNOWN_REFERENCE`, `FALLBACK_CYCLE` | A reference problem |
| `BAD_KEYFRAMES`, `LAYER_CONFLICT`, `LAYER_RANGE` | A motion or phrase structure problem |
| `PATH_OUTSIDE_ROOT`, `INDEX_MISMATCH`, `TOO_LARGE` | A file or index problem |

## 14. JSON parser

nlohmann/json v3.11.3 (MIT), vendored as a single header in `third_party/nlohmann/` with its licence. It is used only in `dance/content.cpp`. Exceptions are caught in the loader, and no exception leaves `LoadContent`. Each value's JSON pointer is tracked by the validator as it walks the tree.

## 15. Files

```
code/vis_milk2/dance/            pure core (no Win32, no D3D)
  seeded_random.*               splitmix64 seeding, xoshiro128**
  quat.*                        quaternion, Euler (6.3), slerp/nlerp, Catmull-Rom
  beat_tracker.*                section 11
  musical_clock.*               section 8.1-8.2
  rig.*                         canonical ids, regions, descriptors, binding, CompatibilityReport
  content.*                     loader, validator, registry, diagnostics (section 4, 13.5)
  motion.*                      tracks and clip evaluation (6, 9)
  blend.*                       layers, composition, limits, speed limit, smoothing (7)
  planner.*                     runs, scoring, style choice, states (8.3-8.5, 10, 12)
  engine.*                      DanceEngine
code/vis_milk2/figure/          figure layer
  figure_model.*                glTF/GLB loading (cgltf), RigModel, CPU skinning (pure)
  figure_render_win32.*         D3D9 drawing, model search
  figure_motion.*               facing (pure)
third_party/cgltf/  third_party/nlohmann/
content/dance/                  index.json, tuning.json, styles/, phrases/, motions/, characters/
docs/dance/                     architecture.md, content-authoring.md, schemas/*.schema.json
code/tests/dance/               tests; fixtures/{rigs,snapshots,content-good,content-bad}/
```

**Build:** the post-build step copies `content/dance/` to `plugins\Milkdrop2\dance\`.

**Integration in the existing program:** `plugin.h/.cpp`, `commands.*`, `context_menu.cpp`, `help_text.cpp`, `state.*`, `resource.h` and `plugin.rc`. The program reads the audio into `MusicSnapshot`, calls `Update`, skins and draws.

## 16. The figure layer (from phase 16, proven by the user's tests)

**Model:**
- **Format:** a glTF 2.0 binary (`.glb`) with one skin.
- **Search:** the first `.glb` in `plugins\Milkdrop2\models\` and its subfolders, in alphabetical order of the path.
- **Limits:**

  | Limit | Value |
  |---|---|
  | Joint influences per vertex | 4 |
  | Joints | 128 |
  | Triangles | 200,000 |
  | Vertices | 1,000,000 |
  | Keys per sampler | 100,000 |

- **Unsupported:** Draco and meshopt compression, and file URIs.
- **Bad files:** a crafted file must not crash the program. Use the caps and a `try/catch` around the loader.
- **Licence:** non-commercial use only. The slimmed model `content/models/skeleton/skeleton-30k-slim.glb` is **committed and shipped**. It is Meshy Pro output; its rig and animations are Meshy Service Assets, distributed only inside the model. The build copies `content/models/` to `plugins\Milkdrop2\models\`, and `-Package` includes it together with `content/MODELS-LICENSE.md`.

**Model preparation (manual, on request):**
- **Never in the build:** a new model is slimmed by hand with `tools/slim-glb.py <in.glb> <out.glb>`. The tool is standard-library Python and is never part of the build or of `-Package`.
- **What it does:**
  - removes textures and texture coordinates, which the neon figure does not use;
  - welds the vertices that only those coordinates kept apart;
  - drops animation channels that never leave the rest value.
- **What it keeps:** it does not simplify the mesh and adds no compression.
- **The current model:** the 31k-triangle Meshy skeleton of 2026-11-04, slimmed from 5.7 MB to 2.0 MB and stored locally as `content/models/skeleton/skeleton-30k-slim.glb`. The user chose it over a 10k-triangle export (2026-11-07), because the 10k version looked worse.
- **Next character:** the user asks for the slimming explicitly.
- **Reference size:** about 30k triangles, no textures, about 2 MB.

**Skinning:** CPU skinning in parent-first order, including the root's ancestors, with no allocation per frame.

**Drawing:** on top of the finished frame, after the preset is rendered (and after the calm-hold frame), before the UI.
- **Depth:** its own D16 depth surface.
- **Passes:**
  1. depth pre-pass;
  2. body pass, which darkens the frame behind the figure by 0.85 × glow (ZERO / INVSRCALPHA);
  3. neon pass, additive: colour × (0.15 + 1.2·rim²).
- **Colour:** the preset's wave colour at full brightness (cyan when it is dark), smoothed over 0.25 s. The hue turns with the bass, smoothed over 1.5 s.
- **Placement:** about 65 % of the image height, centred, with the feet at 12 % above the bottom edge.
- **Fade-in:** glow fades in over 0.5 s.

**Facing** (changed by the user 2026-11-10 and 2026-11-26): there is no automatic sway or turn; the figure faces the camera and turns only when the dance content turns the body. The shipped model's neutral pose (`Idle_02`, frame 0) stands turned (chest about −12°), so at bind time the engine computes one turn about the vertical (`BoundCharacter::facing`) that brings the neutral chest to the camera, and applies it to the Hips of every output pose (rotation and position, in the Hips' parent frame). The neutral pose and every motion stay as authored, so footwork and floor contact do not change.

**Shaking:** no pose or placement value may follow the raw bass. Phase 16's figure shook with the bass.

**Zero cost when off:**
- the model and content load lazily on the first turn-on;
- after a failure the figure stays off until it is toggled again.

## 17. Controls and display

**Keys:**

| Key | What it does |
|---|---|
| Ctrl+5 | The figure for this preset: follow the global setting, then on, then off. Saved as `nFigure` in the preset |
| Ctrl+Shift+5 | Global on or off (`bFigure` in `milk2.ini`) |
| Ctrl+6 | Locks a style: Auto, then each `dance` style in content order, then Auto (this session only) |

**Menu:** View → Figure has these items:
- the figure items (the same choices as the keys);
- Style (radio items);
- Activity: Low, Medium, High, from the tuning profile, saved in `milk2.ini`;
- Reload dance content (M6).

**The keys do nothing** while a text prompt, list, menu or K/Y prompt is open.

**No model:** the toast `Figure: no model`, and the menu items are greyed.

**Info card:** while the figure is on, `Figure: House · basic-eight · 124 BPM`.
- `(locked)` is added when the style is locked;
- `free` is added in free-run;
- in a state, the state's name replaces the style, for example `Figure: Silence`.

## 18. Performance

**Budget:**
- **`Update`:** at most 2 ms per frame for a 67-joint humanoid on the user's PC.
- **Measurement:** the benchmark test reports p50 and p95. Skinning and drawing are measured separately.

**Constraints:**
- **Per frame:** no JSON, files, allocations or exceptions. Curves are prepared at load.
- **Failure isolation:** a failure turns the figure off with one toast, and the visualizer keeps running.
- **Debug builds:** no static-initialisation-order dependencies (a phase 16 crash in the Debug build).

## 19. Library: 20 motions, 5 styles

**Styles** (default bands; not genre classifiers):
- **House:** 115–130 BPM.
- **Deep House:** 110–125 BPM.
- **Hip-Hop:** 70–110 BPM, half time.
- **Chillout:** 60–100 BPM.
- **Trance:** 125–145 BPM.
- **`core`:** plus `core` for the states.

**Motions:**

| Group | Motions |
|---|---|
| Core | `core.head-nod`, `core.head-isolation`, `core.sway`, `core.knee-bounce`, `core.body-wave`, `core.arm-wave`, `core.shoulder-roll`, `core.step-touch`, `core.two-step`, `core.arm-lift` |
| House | `house.jacking`, `house.shuffle`, `house.groove-step` |
| Hip-hop | `hiphop.bounce`, `hiphop.rock`, `hiphop.body-roll`, `hiphop.chest-pop` |
| Chillout | `chillout.slow-wave` |
| Trance | `trance.pulse-bounce`, `trance.reach` |

**Clip motions** wrap the current model's clips. These are existing clips; nothing is captured or generated:

| Clip | Use |
|---|---|
| `Hip_Hop_Dance` | Hip-hop |
| `Joyful_Dance_with_Hand_Sway` | House |
| `Boom_Dance` | Peak |
| `Walking` | Warm-up |
| `Idle_02` | Idle and neutral |
| `Running` | Trance, optional |

**Stepping moves** (step-touch, two-step, shuffle, groove-step) stay in place: each foot moves at most 0.08 h from neutral, with no foot locking (section 20, test V1).

**Delivery:**
- **M3a:** 8 motions and House, Hip-Hop and Chillout, plus `core`. The user reviews the look.
- **M3b:** the remaining 12 motions, Deep House and Trance.

## 20. Acceptance tests

All core tests run with `.\build.ps1 -Test` (it must print `0 failed`), without a window or D3D. Golden files are stored in `code/tests/dance/fixtures/snapshots/`.

| ID | Rule | Test and pass condition |
|---|---|---|
| C1 | 4.1–4.8 | Every shipped content file and the examples in 4.9 load with 0 errors |
| C2 | 4, 13.5 | One fixture per error code in `content-bad/`: each yields exactly that code, file and JSON pointer |
| C3 | 4.2 | Index completeness: an unlisted or duplicated file gives `INDEX_MISMATCH` |
| C4 | 4.1 | A schema file agrees with the validator for every shipped file, and a field the validator knows but the schema lacks fails the test |
| R1 | 5.2 | The 67-joint Meshy/Mixamo joint list maps all 19 joints, `Spine1` is unmapped, and the built-in descriptor is chosen |
| R2 | 5.2 | `<model>.dance.json` beats `match.file`, which beats `match.jointPrefix`, which beats Mixamo, which beats generic |
| R3 | 5.3 | The dog fixture maps Neck and Head; `core.head-nod` is usable and `core.knee-bounce` is `MISSING_JOINT` |
| R4 | 5.3 | A rig with no mapped joints and no clips gives `RIG_UNSUPPORTED` |
| P1–P9 | 6.5 | The numerical cases, within 1e-4 |
| L1 | 7.2 | Two primaries on one region, two accents at once, and a primary gap each give `LAYER_CONFLICT`. An accent on a region with no primary is valid and moves from neutral |
| L2 | 7.4 | Accent clamp: a 40° accent at weight 0.5 gives 15° (P7); `accentMaxH` clamps the Hips accent |
| L3 | 7.6 | A 180° step target at 60 fps moves at most 12° in one frame (720°/s) |
| L4 | 7.3 | Determinism of region order: shuffling the layer order in the file gives identical poses |
| K1 | 9.1 | Missing clip: `MISSING_CLIP`, the motion is unusable, its phrase as primary is unusable, and a clip motion as accent is rejected by the validator (9.4) |
| K2 | 9.2 | At bpmS 100 and `clipBpm` 95 the rate is 1.0526; at 160 it is 1.25 (clamped); the rate changes ≤ 0.5/s |
| K3 | 9.2 | A clip writes no joint outside its regions |
| K4 | 9.3 | `inPlace` keeps the Hips X/Z at neutral for `Walking`; Y varies |
| T1 | 8.1 | At steady 120 BPM with a synthetic onset track, run boundaries fall within 20 ms of a beat after 5 s |
| T2 | 8.1, 13.3 | A BPM step 100 → 128: `beatPosition` stays monotonic, no boundary moves in counts, and no joint exceeds the speed limit |
| T3 | 8.1 | `beatPhase` reset at random points: the per-frame change of `beatPosition` stays ≤ (bpmS/60)·dt + 0.04 |
| T4 | 8.3 | With `repeat {2,4}`, activity 0 gives 4 plays and activity 1 gives 2 |
| T5 | 8.4 | A run whose last boundary comes before `minRunSec` plays one more phrase |
| T6 | 8.5 | Crossfade seconds = `crossfadeCounts`·60/bpmS clamped to 1.2–3.0; the weight is smoothstep |
| T7 | 8.5 | A retarget in the middle of a fade: the visible pose is unchanged on that frame (≤ 1e-5) |
| T8 | 11 | A 2× tempo jump is ignored for < 4 s and accepted after 4 s |
| PL1 | 10.2 | The formulas: given fixed inputs, the scores equal hand-computed values (1e-6) |
| PL2 | 10.2 | Determinism: the same seed, snapshot sequence and content give byte-identical pose snapshots over 120 s (golden); a different seed gives a different phrase sequence |
| PL3 | 10.2 | Novelty: over 50 runs with 3 equal phrases, no phrase plays three runs in a row |
| PL4 | 10.3 | Hysteresis: a style whose score is 1.2× the current one does not switch; 1.3× switches at the next run end after 16 counts |
| S1 | 12 | Silence from each state → `Silence` at once with `stateFadeSec`; leaving it gives `WarmUp` |
| S2 | 12 | A drop in `Normal` → `Peak` for 6 s; drops in `WarmUp`, `Peak` or `Silence` are ignored |
| S3 | 12 | Warm-up extends while energy < 0.35, at most 20 s |
| S4 | 8.2 | Confidence 0.3 for 4 s → `free-run`; 0.65 for 2 s → back; the card text says `free` |
| S5 | 12 | A style lock does not block `Silence` |
| E1 | 13.1 | Every invalid input of the table gives finite poses and no exception; `dt` 1.0 behaves like 0.25 |
| E2 | 13.2 | An empty pool falls back to the style chain, then the character's safe motion, then neutral with `NO_ELIGIBLE_CONTENT`, with no exception |
| E3 | 13.5 | A reload with an error keeps the old content; a valid reload swaps at the run end; a removed locked style goes back to Auto |
| E4 | 16 | A crafted GLB (huge counts, bad accessors) and a JSON over 1 MB are rejected without a crash |
| V1 | 19 | Stepping without foot locking, measured on the human fixture: each foot's horizontal distance from neutral ≤ 0.08 h; while a foot is low (y within 0.01 h of its cycle minimum) its horizontal speed ≤ 0.15 h/s |
| V2 | Manual | Stepping without foot locking, viewed from the front at 100–130 BPM: no visible "ice skating"; the feet look planted or lightly tapping. The user signs off |
| V3 | Manual | The look: front-facing, calm, flowing, on the beat, one main move at a time, no shaking with the bass; fps (F5) unchanged |
| B1 | 18 | Benchmark: `Update` p50 and p95 reported, p95 < 2 ms |

## 21. Milestones

Each milestone gets its own plan and review. A milestone starts only after the previous one's tests pass.

| Milestone | Delivers | Gate |
|---|---|---|
| M0 Foundation | Folders; vendored cgltf and nlohmann/json with licences; `seeded_random`, `quat`; test wiring; `docs/dance/architecture.md` | Builds; P4–P6 and the PRNG tests green |
| M1 Rig + content | Section 4 (validator, registry, schemas, examples), section 5, section 6 (P1–P3, P7–P9) | C1–C4, R1–R4, P1–P9 |
| M2 Timing | Section 11, section 8.1–8.2, states (section 12) | T1–T3, T8, S1–S5, E1 (timing part) |
| M3a Motion | Sections 6.6–7 and 9; 8 motions and 3 styles | L1–L4, K1–K4, V1; user review of the look (debug build) |
| M4 Choreography | Sections 8.3–8.5, 10 and 13.2 | T4–T7, PL1–PL4, E2 |
| M5 Integration | Figure layer (16), controls (17), CHANGES.md | E4; user's manual test V2, V3 |
| M3b Library | The remaining 12 motions and 2 styles | C1, V1; user review |
| M6 Hardening | Reload (13.5), negative tests, benchmark, `docs/dance/content-authoring.md` | E3, B1; acceptance signed off. Built 2026-11-28 (E3 and B1 pass); waiting for the user's check of Reload |

## 22. Relation to phase 16

**Phase 16 status:** `suri/phase-16` stays as a reference and is not merged or deleted. Its plan for procedural dances is replaced by this specification.

**What carries over from phase 16:** phase 17 is written from scratch in the structure above. Phase 16 code may be read and its proven parts re-implemented, with their tests:
- the GLB loader and its caps;
- skinning;
- the beat tracker;
- the renderer;
- facing.

**Tuning values from the user's tests** (the starting points):

| Value | Setting |
|---|---|
| Minimum hold | 8 s |
| Fades | 1.2–3 s, smoothstep |
| Tempo low-pass | 2 s |
| Clip rate | 0.8–1.25, ≤ 0.5/s |
| Pose low-pass | 0.12 s |
| Body opacity | 0.85 |
| Hue smoothing | 1.5 s |
| Facing | ±17.5° over 10 s, a full turn every 75 s |

## 23. Decisions (answered by the user, 2026-11-07)

1. **Disjoint primaries: allowed.** Section 7.2 rule 1 stands: two primary moves may run at once on different body regions (for example a knee bounce on the legs while the right arm waves). The shipped phrases still keep to one main move unless a combination is authored on purpose.
2. **Style lock and the states: as specified.** A style lock (Ctrl+6) affects `Normal` only; `Silence`, `WarmUp` and `Peak` still take over (section 12).
3. **Clips: tempo-matched, not beat-locked.** As in section 9.2. There is no `beatOffsetSec` field.
4. **Model licence.** The rules are in `content/MODELS-LICENSE.md`:
   - **Non-commercial only:** the models and their clips are used for non-commercial, non-profit purposes only.
   - **Not ours to relicense:** they are not under the BSD terms.
   - **Shipped:** the terms were checked on 2026-11-07, so the slimmed model is committed and packaged. Its animations go only inside the model.
   - **Ours:** everything in `content/dance/` is our own content under `LICENSE.txt`.
5. **Open:** whether `-Package` ships `content/dance/`. Assumed yes: it is our own content and holds no model files.

---

## Appendix A: Amendments in v3.1

| # | Amendment | Where |
|---|---|---|
| 1 | Content contracts: full data dictionary, types, defaults, ranges, references, valid examples | Section 4 (4.1–4.9) |
| 2 | Layering: one primary per region, at most one accent, deterministic resolution | Section 7 |
| 3 | Clips: binding, sampling, timing, missing clips, compatibility, fallback; separate kind | Sections 4.5 and 9 |
| 4 | Pose maths: spaces, quaternion order, parent-child evaluation, scale, numerical cases | Section 6 (6.5 P1–P9) |
| 5 | Timing terms: cycle, span, phrase, run, minimum hold, crossfade | Sections 8.3–8.5 |
| 6 | Planner formulas and style hysteresis | Section 10 |
| 7 | States: precedence, transitions, interruption, low confidence | Sections 8.2 and 12 |
| 8 | Robustness: missing clips, incompatible rigs, invalid timing, tempo changes, reload | Section 13 |
| 9 | Terminology: existing capture clips supported; recording or generating is out of scope | Sections 1 and 19 |
| 10 | Measurable tests for every rule, including stepping without foot locking | Section 20 (V1, V2) |

**Other changes since v3.0:**
- "preset" was renamed to "tuning profile";
- the tuning profile holds every tunable value;
- `translationH` is limited to Hips;
- Euler order and signs are pinned;
- the frozen-pose rule handles retargets in the middle of a fade;
- clips lose phase 16's 0.75 speed factor;
- run length depends on activity;
- an octave guard was added for the tempo;
- M0 now includes `quat`.
