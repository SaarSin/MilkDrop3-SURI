# Phase 17 M1: Rig and Content Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The dance core can do three things:
- load and validate all dance content (§4) atomically, with exact diagnostics;
- bind a model's skeleton to the canonical rig (§5);
- apply character-space joint deltas with the pose maths of §6.

**Architecture:**
- **Code:** pure C++17 in `code/vis_milk2/dance/`, inside `namespace dance`, on top of M0's `quat.*` and `seeded_random.*`.
- **Files:** content files are read only by `content.cpp`, through `std::filesystem` and the C runtime. Nothing in `dance/` includes `<windows.h>` or D3D.
- **Tests:** in `code/tests/dance/`, with fixtures under `code/tests/dance/fixtures/`.

**Tech Stack:** MSVC v143, C++17, nlohmann/json 3.11.3 (`<nlohmann/json.hpp>`), `mini_test.h`.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` v3.1. Each task names the sections it implements. The **exact field names, types, defaults, ranges and examples are in spec §4.1–§4.9, and every validator must use them verbatim**. Read the sections your task names before starting.

## Global Constraints

- **Code rules:**
  - C++17, Win32 x86, MSVC v143.
  - All new code lives in `namespace dance`.
  - No `<windows.h>` and no D3D in `dance/`.
  - Include style: `#include "dance/<file>.h"`.
- **Build check:** `.\build.ps1 -Test` must print `0 failed`, and `.\build.ps1` must print `Build OK`. The only warnings allowed are the two existing C4477 warnings.
- **Conventions:** spec §6.1–§6.4, unchanged from M0.
  - Quaternions are `[x,y,z,w]` (Hamilton), and `Mul(a,b)` applies b first.
  - `FromEulerDeg(x,y,z) = qY·qX·qZ`.
  - Character space: +Y up, +Z front, +X = the figure's left.
- **Rotation delta:** `R'_j = normalize(P⁻¹ · Δ · P · C_j · R_j · C_j⁻¹)` (§6.4).
- **Translation delta:** `T'_j = T_j + lin(G_p)⁻¹ · (d·H)`, and only on Hips.
- **Matrices** are column-major `float[16]`, as in glTF.
- **Diagnostics:**
  - **Line format:** one line per error, `CODE file#pointer message`. `file` is relative to the content root, uses `/`, and is empty for errors that are not about a file. `pointer` is an RFC 6901 JSON pointer (`""` = the whole document).
  - **Codes** are exactly those of §13.5: `PARSE_ERROR, UNSUPPORTED_VERSION, UNKNOWN_FIELD, MISSING_FIELD, WRONG_TYPE, OUT_OF_RANGE, NONFINITE, DUPLICATE_ID, UNKNOWN_REFERENCE, FALLBACK_CYCLE, BAD_KEYFRAMES, LAYER_CONFLICT, LAYER_RANGE, PATH_OUTSIDE_ROOT, INDEX_MISMATCH, TOO_LARGE`.
- **Content limits** (§13.5):
  - each file at most 1 MB;
  - JSON nesting depth at most 16;
  - at most 2,000 files;
  - at most 512 phrases and 512 motions.
- **Atomic load:** on any error `LoadContent` returns false and leaves the output registry unchanged.
- **Docs and files:**
  - Docs are in English; no "3.37" anywhere.
  - New files use LF. Edited files keep their own line endings.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Rulings made while planning (the controller records them in the ledger)

- **No clip-sampled neutral pose yet.** The neutral pose taken from a clip (`neutral.clip`) needs clip sampling, which is M3a. In M1 the bound neutral pose is the rest pose plus `neutral.offsets`. When a descriptor names a neutral clip, M1 stores the clip name and time in `BoundCharacter`, and M3a applies them.
- **P9 covers evaluation only in M1.** P9 ("skin and evaluate") is tested in M1 on the globals. The skinning half arrives with the figure layer in M5.
- **What C4 tests.** C4 ("schema agrees with validator") is implemented as an agreement test between `KnownFields(kind)` and the property and `required` sets of `docs/dance/schemas/*.schema.json`. There is no run-time JSON Schema engine (§2: no new dependency).
- **A listed file that does not exist** is reported as `INDEX_MISMATCH` at that index entry's pointer. §13.5 has no separate code for it.

## Review Focus

1. **A UTF-8 BOM** at the start of a file written with Notepad must load normally. Test `TestContent_BomAccepted` (Task 2).
2. **A Windows backslash path** in `index.json` (`"styles\\house.json"`) must be rejected with `PATH_OUTSIDE_ROOT` at that entry's pointer, not crash and not silently load. Test `TestContent_BackslashPathRejected` (Task 2).
3. **All errors are reported, in a stable order,** not just the first one. They are sorted by file, then pointer, then code. Test `TestContent_AllErrorsSorted` (Task 4).
4. **A descriptor `bone` that differs only in case** from the model joint (`mixamorig:hips`) is reported as missing, with the exact bone name in the warning, because bone names are case-sensitive (§4.7). Test `TestBind_BoneCaseSensitive` (Task 5).
5. **A non-ASCII or upper-case id** (`"House.Style"`, Hebrew letters) is rejected with `OUT_OF_RANGE` at `/id`. Test `TestContent_IdPattern` (Task 3).

---

### Task 1: Rig basics and pose maths (carry-over fixes, §5.1, §6.1, §6.4, §6.5, §6.7)

**Files:**
- Modify: `docs/dance/architecture.md`. Line 40 has a stray 0x0B byte where `code\vis_milk2` belongs; fix it, then grep the whole `docs/dance/` for other control characters.
- Modify: `code/tests/dance/test_quat.cpp`. Move `using namespace dance;` below all the includes.
- Create: `code/vis_milk2/dance/mat4.h/.cpp`, `code/vis_milk2/dance/rig.h/.cpp`, `code/vis_milk2/dance/pose.h/.cpp`
- Create: `code/tests/dance/test_rig_pose.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Consumes:** `dance::Vec3`, `Quat`, `Mul`, `Conjugate`, `Normalize`, `Rotate`, `FromEulerDeg`, `ToEulerDeg`, `AngleBetweenDeg` (M0 `quat.h`).
- **Produces:**
  ```cpp
  // mat4.h — column-major float[16], like glTF
  struct Mat4 { float m[16]; };
  Mat4 Mat4Identity();
  Mat4 Mat4Mul(const Mat4& a, const Mat4& b);                 // a * b (b applied first)
  Mat4 Mat4FromTRS(const Vec3& t, const Quat& r, const Vec3& s);
  Vec3 Mat4TransformPoint(const Mat4& a, const Vec3& p);
  Vec3 Mat4TransformDir(const Mat4& a, const Vec3& v);         // upper 3x3 only
  bool Mat3Inverse(const Mat4& a, float out3x3[9]);            // inverse of the upper 3x3, row-major out; false if singular
  Quat Mat4Rotation(const Mat4& a);                            // columns normalised, then to a quaternion
  bool Mat4ScaleIsUniform(const Mat4& a, float tolerance);     // column lengths within tolerance (relative)

  // rig.h — canonical rig (§5.1)
  enum class Joint : int { Hips, Spine, Chest, Neck, Head,
      LeftShoulder, LeftUpperArm, LeftLowerArm, LeftHand,
      RightShoulder, RightUpperArm, RightLowerArm, RightHand,
      LeftUpperLeg, LeftLowerLeg, LeftFoot, RightUpperLeg, RightLowerLeg, RightFoot, Count };
  enum class Region : int { Core, Head, LeftArm, RightArm, LeftLeg, RightLeg, Count };
  const char* JointName(Joint j);                     // "Hips" ... ; nullptr for Count
  bool JointFromName(const std::string& s, Joint* out);   // exact, case-sensitive
  Region RegionOf(Joint j);                           // table of §5.1
  const char* RegionName(Region r);                   // "core","head","leftArm","rightArm","leftLeg","rightLeg"
  bool RegionFromName(const std::string& s, Region* out);

  struct RigJoint { std::string name; int parent; Vec3 restT; Quat restR; Vec3 restS; };
  struct RigClip  { std::string name; float duration; std::vector<int> animatedJoints; };  // keys come in M3a
  struct RigModel {
      std::vector<RigJoint> joints;   // skin order; a parent may come after its child
      Mat4 rootAncestors;             // A (§6.1); identity if none
      float height;                   // H (§6.1)
      std::vector<RigClip> clips;
  };
  std::vector<int> ParentFirstOrder(const RigModel& rig);   // every parent before its children; stable for ties

  // pose.h (§6.1, §6.4, §6.7)
  struct JointPose { Vec3 t; Quat r; Vec3 s; };
  struct Pose { std::vector<JointPose> local; };            // one per RigModel joint
  Pose RestPose(const RigModel& rig);
  // One parent-first sweep. rotDelta / transH are per model joint (nullptr = none; identity / zero = none).
  // correction: per model joint (nullptr = identity). globalsOut (optional) receives G_j for every joint.
  void ApplyCharacterDeltas(const RigModel& rig, const std::vector<int>& order,
                            const Quat* rotDelta, const Vec3* transH, const Quat* correction,
                            Pose* pose, std::vector<Mat4>* globalsOut);
  void ComputeGlobals(const RigModel& rig, const std::vector<int>& order, const Pose& pose, std::vector<Mat4>* out);
  struct LimitsDeg { float lo[3]; float hi[3]; };            // x, y, z in character-space Euler (§6.3)
  Quat LimitRelativeRotation(const Quat& relative, const LimitsDeg& lim);   // ToEulerDeg, clamp, FromEulerDeg
  Vec3 ClampAccentDeg(const Vec3& eulerDeg, float weight, float maxDeg);   // each component (v*weight) clamped to ±maxDeg
  ```
- **No Hips-only check here:** `ApplyCharacterDeltas` applies translation on any joint it is given. The Hips-only rule is checked by the content validator (§4.4).

**Steps:**

- [ ] **Step 1: Carry-over fixes.**
  1. Fix the control byte in `architecture.md`. `grep -P '[\x00-\x08\x0B\x0C\x0E-\x1F]' docs/dance/*` must find nothing afterwards.
  2. Move the using-directive in `test_quat.cpp` below the includes.
- [ ] **Step 2: Write the failing tests** in `test_rig_pose.cpp`. Each has a tolerance of 1e-4 unless stated otherwise.
  - `TestRig_JointNamesAndRegions`: all 19 names round-trip through `JointName` and `JointFromName`. `JointFromName("hips")` is false. The region sizes are 3, 2, 4, 4, 3, 3.
  - `TestRig_ParentFirstOrder`: joints given as [child, parent, root] (the child's parent is index 1, and index 1's parent is index 2) give an order where 2 comes before 1, and 1 before 0.
  - `TestPose_SpecP1`: a root joint with `A = I` and `R = I`, and a child at local `(0,−1,0)`. `rotDelta[root] = FromEulerDeg(90,0,0)` puts the child's world position at `(0,0,−1)`.
  - `TestPose_SpecP2`: the parent's global rotation is `qY(90°)`, achieved by making it a child of a root with rest R `qY(90°)`. The joint has `R = I` and its child is at local `(0,−1,0)`. A delta of `[90,0,0]` on the joint puts the child's world position at `(0,0,−1)`.
  - `TestPose_SpecP3`: `A = scale 0.01`, Hips local T `(0,100,0)`, `H = 1.8`, `transH[Hips] = (0,−0.03,0)`. The Hips world y is **0.946**.
  - `TestPose_SpecP7`: `ClampAccentDeg({40,0,0}, 0.5, 15)` is `{15,0,0}`, and `ClampAccentDeg({-10,20,0}, 0.5, 15)` is `{-5,10,0}`.
  - `TestPose_SpecP8`: with limits `x:[−10,10]`, the others `±180`, `LimitRelativeRotation(qX(25°))` equals `qX(10°)` (`AngleBetweenDeg < 0.01`). `qX(5°)` passes unchanged.
  - `TestPose_SpecP9`: a 2-joint chain listed child first gives the same `ComputeGlobals` result (each of the 16 floats within 1e-5) as the same chain listed parent first.
  - `TestPose_CorrectionApplied`: with `correction[j] = qY(90°)` and no delta, `R'_j` equals `C·R·C⁻¹`.
  - `TestPose_NoDeltaIsRest`: passing all-null delta arrays leaves `Pose` equal to `RestPose`, float for float.
  - `TestMat4_RotationAndUniform`: `Mat4Rotation(Mat4FromTRS(0, qX(30°), (2,2,2)))` equals `qX(30°)`. `Mat4ScaleIsUniform` is true for scale (2,2,2) and false for (1,1,1.05) with tolerance 0.01.
- [ ] **Step 3: Run `.\build.ps1 -Test`.** Expected: a compile failure, because the headers do not exist yet.
- [ ] **Step 4: Implement** `mat4.*`, `rig.*` and `pose.*`.
- [ ] **Step 5: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 6: Commit** with the subject `feat(dance): canonical rig and character-space pose maths`.

### Task 2: Content plumbing: diagnostics, field tables, files, index and tuning (§4.1, §4.2, §4.8, §13.5)

**Files:**
- Create: `code/vis_milk2/dance/content.h`, `code/vis_milk2/dance/content.cpp`. They grow in Tasks 3 and 4. `content.cpp` is the only translation unit that includes `<nlohmann/json.hpp>` in `dance/`. If it passes about 1,200 lines, split the entity parsers into `content_entities.cpp`, and note the split in the report.
- Create: `code/tests/dance/test_content.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Produces** (C++ member names equal the JSON field names of §4):
  ```cpp
  enum class EntityKind : int { Index, Tuning, Style, Motion, Phrase, Character };
  struct Diag { std::string code, file, pointer, message; };
  struct Diagnostics {
      std::vector<Diag> items;
      void Add(const char* code, const std::string& file, const std::string& pointer, const std::string& message);
      bool HasErrors() const;
      void Sort();                    // by file, then pointer, then code
      std::string ToText() const;     // one line per item: "CODE file#pointer message"
  };
  struct FieldSpec { const char* pointer; const char* type; bool required; };
      // pointer pattern with "*" for array items / object keys, e.g. "/tracks/*/keyframes/*/count";
      // type is one of "string","number","integer","bool","array","object"
  const std::vector<FieldSpec>& KnownFields(EntityKind k);   // the ONLY source the validator uses for UNKNOWN_FIELD / MISSING_FIELD / WRONG_TYPE
  // Parses text (UTF-8, optional BOM). PARSE_ERROR on bad JSON; TOO_LARGE if depth > 16 or text > 1 MB.
  bool ParseJsonText(const std::string& text, const std::string& file, nlohmann::json* out, Diagnostics* d);
  // rel must be relative, use '/', have no '..', no drive, no leading '/', end in ".json"; else PATH_OUTSIDE_ROOT.
  bool ReadContentFile(const std::filesystem::path& root, const std::string& rel, std::string* text, Diagnostics* d);
  struct ContentIndex { std::string schemaVersion, tuning; std::vector<std::string> styles, phrases, motions, characters; };
  struct Tuning { /* every field of §4.8 with its default */ };
  bool ParseIndex(const nlohmann::json& j, const std::string& file, ContentIndex* out, Diagnostics* d);
  bool ParseTuning(const nlohmann::json& j, const std::string& file, Tuning* out, Diagnostics* d);
  // Every *.json under root except index.json listed exactly once; INDEX_MISMATCH per offending path.
  void CheckIndexComplete(const std::filesystem::path& root, const ContentIndex& idx, Diagnostics* d);
  bool CheckSchemaVersion(const nlohmann::json& j, const std::string& file, Diagnostics* d);   // §4.1 rules
  ```
- **One header for nlohmann.** `content.h` may forward-declare nlohmann through `<nlohmann/json_fwd.hpp>` if it exists in the vendored copy. Otherwise it includes `<nlohmann/json.hpp>`. Say which in the report.

**Steps:**

- [ ] **Step 1: Write the failing tests.** Use in-memory JSON strings, and a temporary directory for the file tests (`std::filesystem::temp_directory_path() / "dance-test-<test name>"`, removed at the end):
  - `TestContent_SchemaVersion`:
    - `"3.1.0"` and `"3.0.4"` pass;
    - `"3.2.0"` gives `UNSUPPORTED_VERSION` at `/schemaVersion`;
    - `"2.9.0"` gives `UNSUPPORTED_VERSION`;
    - a missing value gives `MISSING_FIELD` at `/schemaVersion`;
    - `3.1` as a number gives `WRONG_TYPE`.
  - `TestContent_UnknownField`: an index with `"extra": 1` gives exactly one `UNKNOWN_FIELD` at `/extra`.
  - `TestContent_TuningDefaults`: `{"schemaVersion":"3.1.0"}` gives every default from §4.8 (check each one). `"fade":{"minSec":3,"maxSec":1}` gives `OUT_OF_RANGE` at `/fade`. `"smoothingSec":2` gives `OUT_OF_RANGE` at `/smoothingSec`.
  - `TestContent_ParseErrorAndDepth`: `"{bad"` gives `PARSE_ERROR` at pointer `""`. 17 nested arrays give `TOO_LARGE`. Text over 1 MB gives `TOO_LARGE`.
  - `TestContent_BomAccepted`: a file whose bytes start with `EF BB BF` before a valid index parses with no diagnostics.
  - `TestContent_BackslashPathRejected`: the index entries `"styles\\house.json"`, `"../x.json"`, `"/abs.json"`, `"C:/x.json"` and `"styles/house.txt"` each give `PATH_OUTSIDE_ROOT` at `/styles/<i>`.
  - `TestContent_IndexComplete`: in a temporary directory, an unlisted `extra.json` gives `INDEX_MISMATCH` (file `extra.json`). A file listed twice gives `INDEX_MISMATCH` at the second entry's pointer. A listed file that is missing gives `INDEX_MISMATCH` at its entry.
  - `TestContent_DiagText`: `Add("OUT_OF_RANGE","a/b.json","/x/0","too big")`, then `ToText()`, gives `OUT_OF_RANGE a/b.json#/x/0 too big\n`.
  - `TestContent_KnownFieldsTuning`: `KnownFields(EntityKind::Tuning)` contains `/timing/lockConf` (number, not required) and `/schemaVersion` (string, required).
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: a compile failure.
- [ ] **Step 3: Implement.** One generic walker checks every object member against `KnownFields`:
  - **unknown fields:** a member not listed → `UNKNOWN_FIELD`;
  - **missing fields:** a required member that is absent → `MISSING_FIELD`;
  - **type mismatches:** a member of the wrong type → `WRONG_TYPE`;
  - **non-finite numbers:** a number that is not finite → `NONFINITE`.

  The entity parsers only add the range and reference checks.
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): content diagnostics, field tables, index and tuning`.

### Task 3: Styles and characters (§4.3, §4.7)

**Files:**
- Modify: `code/vis_milk2/dance/content.h/.cpp`
- Modify: `code/tests/dance/test_content.cpp`

**Interfaces:**
- **Consumes:** Task 2's walker, `Diagnostics`, `KnownFields`, `CheckSchemaVersion`; `Joint`, `JointFromName`, `LimitsDeg` and `Vec3` from Task 1.
- **Produces:**
  ```cpp
  struct PoolEntry { std::string phrase; float weight; };
  struct Style { std::string id, name, fallbackStyle, role; float bpmMin, bpmMax; std::vector<float> countRates;
                 float energyTarget, energyWidth, minConfidence; std::vector<PoolEntry> phrasePool; };
  struct JointEntry { std::string bone; bool hasLimits; LimitsDeg limits; Quat rotationCorrection; };
  struct Character { std::string id, matchJointPrefix, matchFile; bool hasJoint[(int)Joint::Count];
                     JointEntry joints[(int)Joint::Count]; std::string neutralClip; float neutralTime;
                     bool hasNeutralOffset[(int)Joint::Count]; Vec3 neutralOffsetDeg[(int)Joint::Count];
                     std::vector<std::string> capabilities, fallback; };
  bool ParseStyle(const nlohmann::json& j, const std::string& file, Style* out, Diagnostics* d);
  bool ParseCharacter(const nlohmann::json& j, const std::string& file, Character* out, Diagnostics* d);
  bool IsValidId(const std::string& id);   // §4.1 pattern, at most 64 characters
  ```

**Steps:**

- [ ] **Step 1: Write the failing tests.** Every expected pointer is exact.
  - `TestContent_StyleExample`: the `styles/house.json` example of §4.9 parses with no diagnostics. The defaults are `countRates` `[1]` when omitted, and `role` `"dance"`.
  - `TestContent_StyleRanges`:
    - `bpmRange {min:130,max:120}` gives `OUT_OF_RANGE` at `/bpmRange`;
    - `countRates [1,3]` gives `OUT_OF_RANGE` at `/countRates/1`;
    - `countRates [1,1]` gives `OUT_OF_RANGE` at `/countRates/1` (not unique);
    - a pool weight of `0` gives `OUT_OF_RANGE` at `/phrasePool/0/weight`;
    - an empty `phrasePool` gives `OUT_OF_RANGE` at `/phrasePool`;
    - `role "x"` gives `OUT_OF_RANGE` at `/role`.
  - `TestContent_IdPattern`: `"House.Style"`, `"house"` (no dot), Hebrew text, and a 65-character id each give `OUT_OF_RANGE` at `/id`. `core.knee-bounce` is valid.
  - `TestContent_CharacterExample`: the `characters/dog-head.json` example of §4.9 parses. `hasJoint` is true for Neck and Head only, and the Neck limits are x `[−20,20]`.
  - `TestContent_CharacterRanges`:
    - an unknown joint key `"Tail"` gives `OUT_OF_RANGE` at `/joints/Tail`;
    - `limitsDeg.x [5,10]` (lo > 0) gives `OUT_OF_RANGE` at `/joints/Neck/limitsDeg/x`;
    - a non-unit `rotationCorrection [0,0,0,2]` gives `OUT_OF_RANGE` at `/joints/Neck/rotationCorrection`;
    - an empty `joints` gives `OUT_OF_RANGE` at `/joints`;
    - `neutral.time −1` gives `OUT_OF_RANGE` at `/neutral/time`.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement.** Add the fields of §4.3 and §4.7 to `KnownFields(Style)` and `KnownFields(Character)`.
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): style and character content`.

### Task 4: Motions, phrases, layer rules, cross-references and the atomic loader (§4.4–§4.6, §7.2, §13.5)

**Files:**
- Modify: `code/vis_milk2/dance/content.h/.cpp`, or the split `content_entities.cpp`
- Modify: `code/tests/dance/test_content.cpp`
- Create: `code/tests/dance/fixtures/content-good/` holding every example file of §4.9, plus the files its `index.json` names that §4.9 does not show. These are minimal but valid:
  - `styles/core.json`: role `core`, a pool with `core.idle-breathe`;
  - `phrases/core/idle-breathe.json`: tagged `idle`, one primary `core.idle-clip`;
  - `motions/core/sway.json` (Hips/Spine), `motions/core/head-nod.json` (tracks on Neck and Head only, `requiredJoints ["Head"]`, `optionalJoints ["Neck"]`, `durationCounts` 1) and `motions/house/jacking.json` (Hips/Spine/Chest): each a valid looping motion. Task 5's dog test relies on head-nod using only Neck and Head.

**Interfaces:**
- **Produces:**
  ```cpp
  struct Key { float count; Vec3 value; };
  struct Track { Joint joint; std::string property;   /* "rotationDeg" | "translationH" */
                 std::string interpolation; std::vector<Key> keyframes; };
  struct Motion { std::string id, kind /* "tracks"|"clip" */, category; std::vector<std::string> tags, fallback;
                  float intensityMin, intensityMax;
                  // tracks
                  float durationCounts; bool loop; std::vector<Joint> requiredJoints, optionalJoints; std::vector<Track> tracks;
                  // clip
                  std::string clip; float clipBpm, rateMin, rateMax; std::vector<Region> regions; bool inPlace; };
  struct Layer { std::string motion, role; float start, end, weight; std::vector<Region> regions; bool stretch; };
  struct Phrase { std::string id; int lengthCounts; std::vector<std::string> tags; float intensity, energyTarget,
                  energyWidth; int repeatMin, repeatMax; float crossfadeCounts; std::vector<Layer> layers; };
  struct Registry {
      ContentIndex index; Tuning tuning;
      std::vector<Style> styles; std::vector<Phrase> phrases; std::vector<Motion> motions; std::vector<Character> characters;
      int FindStyle(const std::string& id) const;  int FindPhrase(const std::string& id) const;
      int FindMotion(const std::string& id) const; int FindCharacter(const std::string& id) const;   // -1 if absent
  };
  bool ParseMotion(const nlohmann::json& j, const std::string& file, Motion* out, Diagnostics* d);
  bool ParsePhrase(const nlohmann::json& j, const std::string& file, Phrase* out, Diagnostics* d);
  std::vector<Region> MotionRegions(const Motion& m);   // tracks: the regions of its track joints; clip: its regions
  // Reads index.json, every listed file, validates all (per file + cross-file), sorts diagnostics.
  // On any error: returns false, *out untouched. Lists stay in index order (= content order, §4.1).
  bool LoadContent(const std::filesystem::path& root, Registry* out, Diagnostics* d);
  ```

**Cross-file rules** (they need the whole registry). Each is reported at the referring file and pointer:
- **Duplicate ids:** `DUPLICATE_ID` for ids that repeat across all entity types.
- **Unknown references:** `UNKNOWN_REFERENCE` for each of these:
  - pool phrases;
  - `fallbackStyle`, which must also be a `dance` style;
  - layer motions;
  - motion `fallback`;
  - character `fallback`.
- **Fallback cycles:** `FALLBACK_CYCLE` for a cycle in the `fallbackStyle` chain or in the motion `fallback` graph.
- **The `core` style:** exactly one style has `role: "core"`. Otherwise `OUT_OF_RANGE` at `index.json#/styles`.
- **Reserved tags:** a phrase tagged `idle`, `warmup`, `peak` or `free-run` that appears in the pool of a non-`core` style gives `OUT_OF_RANGE` at that pool entry.
- **Layer cycles:** `LAYER_RANGE` when a `tracks` motion's cycle does not divide `end − start` and `stretch` is false (§4.6 `stretch`).

**Layer rules** (§7.2) are checked per phrase at every quarter count. Each violation gives `LAYER_CONFLICT` at `/layers/<i>` of the second offending layer, or of the first count with no primary:
1. a region has at most one active `primary` layer;
2. at most one `accent` layer is active;
3. some primary layer is active at every count.

A layer's regions are its `regions` field when given, otherwise `MotionRegions` of its motion. `regions` must be a subset of `MotionRegions`; otherwise `LAYER_RANGE` at `/layers/<i>/regions`.

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestContent_MotionTracksExample`: `core.knee-bounce` from §4.9 parses. The defaults are interpolation `"cubic"` and intensity `{0.3,1.0}`.
  - `TestContent_MotionClipExample`: `core.idle-clip` parses. The defaults are `rateRange {0.8,1.25}`, all six regions, `requiredJoints ["Hips"]` and `inPlace` true.
  - `TestContent_Keyframes`: each of these gives `BAD_KEYFRAMES` at `/tracks/0/keyframes`:
    - counts that do not increase;
    - a first count that is not 0;
    - a last count that is not `durationCounts`;
    - a looping track whose first and last values differ by 1e-3;
    - a single key.
  - `TestContent_TrackRules`: each of these gives `OUT_OF_RANGE` at the exact pointer:
    - `translationH` on `LeftHand`;
    - a `rotationDeg` component of 95;
    - a `translationH` component of 0.2;
    - a joint that is neither required nor optional;
    - a joint that is both required and optional;
    - two tracks with the same joint and property.
  - `TestContent_PhraseExample`: `house.basic-eight` from §4.9 parses. The layer defaults are a primary weight of 1.0 and `start 0, end lengthCounts`.
  - `TestContent_LayerRules`, which uses the fixture motions:
    - two primaries that both cover `core` over counts 0–8 → `LAYER_CONFLICT`;
    - two accents that overlap at count 4 → `LAYER_CONFLICT`;
    - a primary only on 0–4 of an 8-count phrase → `LAYER_CONFLICT` (a gap at 4);
    - an accent with weight 0.6 → `OUT_OF_RANGE`;
    - a layer `end` of 9 in an 8-count phrase → `OUT_OF_RANGE`;
    - an accent on a region no primary covers is **valid**;
    - two primaries on disjoint regions are **valid**.
  - `TestContent_CrossRefs`: built in a temporary directory from `content-good`, each mutated in one place:
    - a pool phrase `"house.nope"` → `UNKNOWN_REFERENCE` at `styles/house.json#/phrasePool/0/phrase`;
    - a duplicate id → `DUPLICATE_ID`;
    - `a.fallback=[b]` and `b.fallback=[a]` → `FALLBACK_CYCLE`;
    - no `core` style → `OUT_OF_RANGE`;
    - an `idle` phrase in the house pool → `OUT_OF_RANGE`.
  - `TestContent_LoadGood`: `LoadContent(fixtures/content-good)` returns true with 0 diagnostics. The styles, phrases and motions come in index order.
  - `TestContent_LoadAtomic`: a registry already filled from `content-good` stays unchanged (same counts and ids) after a failed `LoadContent` on a broken copy.
  - `TestContent_AllErrorsSorted`: a broken copy with three errors in two files reports all three, sorted by file, then pointer.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement.** Find the fixture root in tests with a path built from `__FILE__` (the directory of `test_content.cpp`, then `fixtures/content-good`).
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): motions, phrases, layer rules and atomic content loading`.

### Task 5: Descriptors and character binding (§5.2, §5.3)

**Files:**
- Create: `code/vis_milk2/dance/bind.h`, `code/vis_milk2/dance/bind.cpp`
- Create: `code/tests/dance/test_bind.cpp`. It uses the fixture `code/tests/dance/fixtures/rigs/meshy-skeleton-67.json`, which already exists. It was extracted from the shipped model and has `joints[] {name,parent,t,r,s}`, `rootAncestors`, `height` 1.7 and `clips[] {name,duration,animatedJoints}`. Load it with nlohmann into a `RigModel`.
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- **Consumes:** `RigModel`, `ParentFirstOrder`, `RestPose`, `ApplyCharacterDeltas` and `Mat4ScaleIsUniform` (Task 1); `Registry`, `Character`, `Motion`, `MotionRegions` (Tasks 3–4).
- **Produces:**
  ```cpp
  struct DescriptorChoice { std::string source;   // "sidecar" | "match.file" | "match.jointPrefix" | "mixamo" | "generic"
                            Character desc; };
  // sidecar: the parsed <model>.dance.json or nullptr. modelFileName: file name only (e.g. "skeleton-30k-slim.glb").
  DescriptorChoice ChooseDescriptor(const RigModel& rig, const std::string& modelFileName,
                                    const Character* sidecar, const Registry& reg);
  Character MixamoDescriptor(const RigModel& rig);    // §5.2 step 4 (bones as found: with or without "mixamorig:")
  int  MixamoMatchCount(const RigModel& rig);         // canonical joints that resolve by the Mixamo table
  Character GenericDescriptor(const RigModel& rig);   // §5.2 step 5
  struct MotionCheck { std::string id; bool usable; std::string reason; };   // reason "" | "MISSING_JOINT <Joint>" | "MISSING_CLIP <name>" | "EMPTY_CLIP <name>"
  struct CompatibilityReport {
      std::string status;                             // "OK" | "RIG_UNSUPPORTED"
      std::vector<Joint> mapped, missing;
      std::vector<std::string> warnings;              // "MISSING_BONE <Joint> <bone>", "NONUNIFORM_SCALE <joint name>"
      std::vector<MotionCheck> motions;               // registry order
      std::vector<std::pair<std::string, std::vector<std::string>>> phrasesPerStyle;   // style id -> usable phrase ids (pool order)
  };
  struct BoundCharacter {
      int modelJoint[(int)Joint::Count];              // -1 = absent
      std::vector<int> order;                         // ParentFirstOrder
      std::vector<Region> modelRegion;                // per model joint: region of the nearest mapped ancestor-or-self, else Core
      std::vector<Quat> correction;                   // per model joint (identity default)
      std::vector<bool> hasLimits; std::vector<LimitsDeg> limits;   // per model joint
      Pose neutral;                                   // rest + neutral.offsets (M1); clip neutral is applied in M3a
      std::string neutralClip; float neutralTime;
      std::vector<int> motionClip;                    // per registry motion: model clip index, or -1
      std::vector<bool> motionUsable, phraseUsable;   // per registry motion / phrase
  };
  CompatibilityReport BindCharacter(const RigModel& rig, const Character& desc, const Registry& reg, BoundCharacter* out);
  ```
- **Rules:**
  - **Mixamo descriptor:** the built-in Mixamo descriptor is chosen when `MixamoMatchCount >= 15`. Its neutral pose uses `neutralClip = "Idle_02"` (time 0) when the rig has that clip. Otherwise it uses offsets of `LeftUpperArm [0,0,-75]` and `RightUpperArm [0,0,75]`.
  - **Usable phrase:** a phrase is usable when every `primary` layer's motion is usable.
  - **Clip binding:** a clip motion binds when the rig has a clip of exactly that name, with duration > 0, and at least one animated joint whose `modelRegion` is in the motion's regions. Its required joints must also be mapped.
  - **Unsupported rig:** the status is `RIG_UNSUPPORTED` only when the rig has no joints, or when it maps no canonical joint and binds no clip.

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestBind_SpecR1`: the 67-joint fixture gives `MixamoMatchCount == 19`. `ChooseDescriptor` with an empty registry gives source `"mixamo"`, all 19 mapped, `Chest → mixamorig:Spine2`, and no joint mapped to `mixamorig:Spine1`.
  - `TestBind_SpecR2`, for precedence:
    - a sidecar beats a registry character with `match.file` equal to the model name;
    - that beats a character whose `match.jointPrefix` is `"mixamorig:"`;
    - that beats mixamo;
    - mixamo beats generic.

    Check each step by removing the winner.
  - `TestBind_SpecR3`: a dog rig (joints `root`, `dog_neck_01`, `dog_head`) with the `dog-head` character from `content-good` maps Neck and Head. `core.head-nod` (Neck/Head tracks in the fixture) is usable. `core.knee-bounce` gives `MISSING_JOINT LeftUpperLeg`, the first missing required joint in canonical order.
  - `TestBind_SpecR4`: an empty rig, and a rig with joints named `a`, `b` and no clips, each give `RIG_UNSUPPORTED`.
  - `TestBind_ClipBinding`: on the 67-joint fixture, `core.idle-clip` (`Idle_02`) is usable with `motionClip` equal to the fixture's Idle_02 index. A motion whose clip is `"Nope"` gives `MISSING_CLIP Nope`. A clip motion with `regions ["head"]` whose clip animates no head joint gives `EMPTY_CLIP <name>`. Build that case with a test clip.
  - `TestBind_ModelRegions`: on the fixture, `mixamorig:LeftHandIndex1` is `LeftArm`, `mixamorig:Spine1` is `Core` (its nearest mapped ancestor is Spine), and `mixamorig:HeadTop_End` is `Head`.
  - `TestBind_BoneCaseSensitive`: a descriptor with `Hips.bone = "mixamorig:hips"` reports Hips missing, with the warning `MISSING_BONE Hips mixamorig:hips`.
  - `TestBind_NeutralOffsets`: with a rig that has no `Idle_02` clip, the Mixamo neutral rotates the T-pose left upper arm so its child (the forearm) ends up below the shoulder (world y lower than in the rest pose). The Mixamo descriptor of the fixture has `neutralClip == "Idle_02"`.
  - `TestBind_NonUniformScaleWarning`: a joint with rest scale (1,1,1.05) gives the warning `NONUNIFORM_SCALE <name>`.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Implement** `bind.*`.
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): descriptor choice and character binding`.

### Task 6: Schemas, shipped content and the error-code matrix (§4, §20 C1–C4)

**Files:**
- Create: `docs/dance/schemas/{index,tuning,style,motion,phrase,character}.schema.json`. These are JSON Schema Draft 2020-12 documentation, with `$schema`, `$id`, `required`, `enum`, numeric bounds and `additionalProperties: false`, mirroring §4.
- Create: `content/dance/`, with the same files as `code/tests/dance/fixtures/content-good/` (`index.json`, `tuning.json`, styles, phrases, motions, characters). They are byte-identical copies. They are not final choreography: M3a replaces them.
- Create: `code/tests/dance/fixtures/content-bad/<CODE>/`. Each is the smallest content root that yields that code. There is one per §13.5 code except `TOO_LARGE`; generate that one in the test instead of committing a 1 MB file. Each folder has an `expect.txt` with the single expected diagnostics line (`CODE file#pointer`; the message is not compared).
- Create: `code/tests/dance/test_content_files.cpp`
- Modify: `code/tests/unit_tests.vcxproj`
- Modify: `docs/dance/architecture.md`. Add a short "Content" section: the location, the index rule, how to read `dance-errors.txt` lines, and the fact that schemas are documentation checked by tests.

**Interfaces:**
- **Consumes:** `LoadContent`, `KnownFields`, `EntityKind` and `Diagnostics` (Tasks 2–4).

**Steps:**

- [ ] **Step 1: Write the failing tests:**
  - `TestContentFiles_SpecC1`: `LoadContent(<repo>/content/dance)` and `LoadContent(fixtures/content-good)` each return true with 0 diagnostics. Every file in `content/dance/` equals its `content-good` twin, byte for byte.
  - `TestContentFiles_SpecC2`: for each `content-bad/<CODE>/` folder, `LoadContent` returns false and the diagnostics contain exactly one item. Its `code file#pointer` equals the first line of `expect.txt`. `TOO_LARGE` is checked with a generated 1.1 MB file in a temporary copy.
  - `TestContentFiles_SpecC3`: an unlisted and a duplicated file give `INDEX_MISMATCH`. This repeats Task 2's check through the files.
  - `TestContentFiles_SpecC4`: for each `EntityKind`, the set of property pointers in its schema file must equal the set of `KnownFields(kind)` pointers. Walk `properties`, `items` and `additionalProperties` objects, using `*` for items and keys. The schema's `required` lists must equal the `required` flags, and the types must match. The test prints the first difference.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: failures.
- [ ] **Step 3: Write** the schemas, the content and the fixtures. The repo root in tests comes from `__FILE__`.
- [ ] **Step 4: Run `.\build.ps1 -Test`** (`0 failed`) and `.\build.ps1` (`Build OK`).
- [ ] **Step 5: Commit** with the subject `feat(dance): content schemas, shipped content and error-code fixtures`.

---

**M1 gate (spec §21):**
- **Tests:** C1–C4, R1–R4 and P1–P9 are green.
- **Builds:** `.\build.ps1 -Test` prints `0 failed`, and `.\build.ps1` prints `Build OK`.
- **Review:** the whole-milestone review signs off before M2 is planned.
