# Phase 17 M0: Foundation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Lay the ground for the dance engine:
- the folders;
- the two vendored libraries, cgltf and nlohmann/json, with their licences;
- the test wiring;
- the deterministic PRNG;
- the quaternion and Euler maths that every later milestone builds on.

**Architecture:**
- **Pure code:** pure C++17 in `code/vis_milk2/dance/`, with no Win32 and no D3D (spec §3, §15).
- **Tests:** in `code/tests/dance/`, registered in `code/tests/unit_tests.vcxproj`, run by `.\build.ps1 -Test`.
- **Not in the program yet:** nothing is added to `plugin.vcxproj` in M0. The engine joins the program in M5.

**Tech Stack:** MSVC v143, C++17, Win32 x86, the existing `mini_test.h` runner.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` (v3.1). Read §2, §3, §6.2–§6.6, §10.2 (PRNG), §14, §15 and §21 first.

## Global Constraints

- **Language and platform:** C++17 (`stdcpp17`), Win32 x86, MSVC v143.
- **Pure core:** no `<windows.h>` and no D3D in `code/vis_milk2/dance/`.
- **Build check:** `.\build.ps1 -Test` must print `0 failed`, and `.\build.ps1` must print `Build OK`. The only warnings allowed are the two existing C4477 warnings.
- **Libraries:**
  - **cgltf v1.14** (MIT) goes in `third_party/cgltf/`: `cgltf.h`, `LICENSE`, `README.md`, from the upstream tag `v1.14`.
  - **nlohmann/json v3.11.3** (MIT) goes in `third_party/nlohmann/`: `json.hpp` (the single-header release asset) and `LICENSE.MIT`.

  No other dependency is allowed.
- **Quaternions** (spec §6.2): the layout is `[x,y,z,w]` (Hamilton), and they rotate column vectors, `v' = q v q*`. `Mul(a,b)` applies `b` first, then `a`.
- **Euler** (spec §6.3): `FromEulerDeg(x,y,z) = qY(y) · qX(x) · qZ(z)`, in degrees, about character axes. Character space is +Y up, +Z front, and +X is the figure's left.
- **PRNG** (spec §10.2): seeding with splitmix64, generating with xoshiro128**. `NextUnit() = Next32() / 2^32`.
- **Files and docs:**
  - Line endings: match each file. New files use LF.
  - Docs are in English. no references to the old upstream version number anywhere.
- **Commit trailer:** `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **The wrong cgltf version or a modified header** would break M1's loader silently. Task 1 checks the version string and records SHA-256 hashes.
2. **Quaternion `Mul` order reversed** turns every later pose upside down. Test `TestQuat_MulOrder` pins it with a concrete vector.
3. **`Slerp` near-identical inputs** (dot ≈ 1) must not divide by zero and give NaN. Test `TestQuat_SlerpNearlyEqual`.
4. **Euler round trip at the limits** (x near ±90°, gimbal lock). `ToEulerDeg` must stay finite and return a rotation equal to the input, even if the angles differ. Test `TestQuat_EulerGimbalFinite`.
5. **Seeding a PRNG with 0** must not give an all-zero xoshiro state, which would stick at 0 forever. Test `TestRandom_SeedZeroNotStuck`.

---

### Task 1: Folders, vendored libraries, test wiring

**Files:**
- Create: `third_party/cgltf/{cgltf.h,LICENSE,README.md}`, from https://github.com/jkuhlmann/cgltf at tag `v1.14`.
- Create: `third_party/nlohmann/json.hpp`, from https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp, and `third_party/nlohmann/LICENSE.MIT`, from the same tag's `LICENSE.MIT`.
- Create: `third_party/README.md`. It has one row per library: name, version, source URL, licence and the SHA-256 of each file.
- Create: `code/tests/dance/test_vendor.cpp`
- Create: `docs/dance/architecture.md`
- Modify: `code/tests/unit_tests.vcxproj`
  - add `$(RepoRoot)third_party;$(RepoRoot)code\vis_milk2` to `AdditionalIncludeDirectories`;
  - add `dance\test_vendor.cpp` to the `ClCompile` items.
- Modify: `LICENSE.txt`. Add one bullet for the two MIT libraries, naming `third_party/README.md`.

**Interfaces:**
- **Produces:** the include paths `#include <cgltf/cgltf.h>` and `#include <nlohmann/json.hpp>`, and the folder `code/tests/dance/`, which later tasks use.
- **Placement:** exactly one test translation unit defines `CGLTF_IMPLEMENTATION` in M0: `test_vendor.cpp`. In M1 that define moves to `figure/figure_model.cpp`, and `test_vendor.cpp` then drops it.

**Steps:**

- [ ] **Step 1: Download and check.**
  1. Download the files listed above.
  2. Check that the `cgltf.h` header contains ` * Version: 1.14`.
  3. Check that `json.hpp` contains `NLOHMANN_JSON_VERSION_MAJOR 3`, `..._MINOR 11` and `..._PATCH 3`.
  4. Compute the SHA-256 of each file and write it into `third_party/README.md`.

  For reference, the cgltf v1.14 already vendored on `suri/phase-16` has `cgltf.h` SHA-256 `19db3bdf85f6aa991a3b9d056641bcb39a2ef11cd5211e7a9f6b6c307d9ebc64`. If the download differs, stop and report it; do not pick one.
- [ ] **Step 2: Write `test_vendor.cpp`** with two tests:
  - `TestVendor_JsonParses`: `nlohmann::json::parse(R"({"a":[1,2.5,"x"]})")` gives `j["a"][1] == 2.5`. Parsing `"{bad"` with `nlohmann::json::parse(s, nullptr, false)` gives `is_discarded()`, with no exception.
  - `TestVendor_CgltfParses`: `cgltf_parse` of the minimal glTF JSON `{"asset":{"version":"2.0"}}` from memory returns `cgltf_result_success`; then `cgltf_free`.
- [ ] **Step 3: Run `.\build.ps1 -Test`.** Expected: `0 failed`, with `PASS TestVendor_JsonParses` and `PASS TestVendor_CgltfParses` in the output.
- [ ] **Step 4: Write `docs/dance/architecture.md`.** It is one page:
  - the module list of spec §15, with one line of responsibility each;
  - the rule that `dance/` is pure;
  - the include paths;
  - where tests live;
  - that the engine joins `plugin.vcxproj` in M5.
- [ ] **Step 5: Run `.\build.ps1`.** Expected: `Build OK`, because nothing in the program changed.
- [ ] **Step 6: Commit** with the subject `build: vendor cgltf 1.14 and nlohmann/json 3.11.3; dance test folder`.

### Task 2: Seeded random

**Files:**
- Create: `code/vis_milk2/dance/seeded_random.h`, `code/vis_milk2/dance/seeded_random.cpp`
- Create: `code/tests/dance/test_random.cpp`
- Modify: `code/tests/unit_tests.vcxproj` (add both `.cpp` files)

**Interfaces:**
- Produces:
  ```cpp
  #include <stdint.h>
  uint64_t SplitMix64Next(uint64_t* state);          // advances *state, returns the next output
  class SeededRandom {
  public:
      explicit SeededRandom(uint64_t seed);          // state from two SplitMix64Next outputs (low word first)
      static SeededRandom FromState(uint32_t s0, uint32_t s1, uint32_t s2, uint32_t s3);  // tests
      uint32_t Next32();                             // xoshiro128**
      double   NextUnit();                           // Next32() / 4294967296.0, in [0, 1)
  private:
      uint32_t m_s[4];
  };
  ```
- **Seeding:** `a = SplitMix64Next(&st)` and `b = SplitMix64Next(&st)`, starting from `st = seed`. The state is `{lo32(a), hi32(a), lo32(b), hi32(b)}`. If all four words are 0, `m_s[0] = 1`.
- **No hidden state:** there are no globals and no static state.

**Steps:**

- [ ] **Step 1: Write the failing tests.** The values were computed with an independent Python reference:
  - `TestRandom_SplitMixVector`: with `st = 0`, `SplitMix64Next` returns `0xE220A8397B1DCDAFull`, then `0x6E789E6AA1B965F4ull`.
  - `TestRandom_XoshiroVector`: `FromState(1,2,3,4)` gives `Next32()` = `11520`, `0`, `5927040`, `70819200`.
  - `TestRandom_Seed42`: `SeededRandom(42)` gives the first three `Next32()` values `1776835114u`, `4165204688u`, `17111135u`.
  - `TestRandom_SeedZeroNotStuck`: `SeededRandom(0)` gives 8 outputs, and they are not all 0.
  - `TestRandom_UnitRange`: 100,000 values of `NextUnit()` are all in `[0,1)`, with mean 0.5 ± 0.01.
  - `TestRandom_Deterministic`: two `SeededRandom(7)` instances give identical sequences over 1,000 values, and `SeededRandom(8)` differs within the first 4 values.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: a compile failure, because `seeded_random.h` does not exist yet.
- [ ] **Step 3: Implement** `seeded_random.*`. Use the standard splitmix64 constants (`0x9E3779B97F4A7C15`, `0xBF58476D1CE4E5B9`, `0x94D049BB133111EB`, shifts 30/27/31) and xoshiro128** (`rotl(s1*5, 7)*9`, `t = s1 << 9`, rotation 11).
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Commit** with the subject `feat(dance): seeded random (splitmix64 + xoshiro128**)`.

### Task 3: Quaternion and Euler maths

**Files:**
- Create: `code/vis_milk2/dance/quat.h`, `code/vis_milk2/dance/quat.cpp`
- Create: `code/tests/dance/test_quat.cpp`
- Modify: `code/tests/unit_tests.vcxproj`

**Interfaces:**
- Produces:
  ```cpp
  struct Vec3 { float x, y, z; };
  struct Quat { float x, y, z, w; };                 // unit; identity = {0,0,0,1}
  Quat  QuatIdentity();
  Quat  Mul(const Quat& a, const Quat& b);           // apply b first, then a
  Quat  Conjugate(const Quat& q);                    // = inverse for unit q
  Quat  Normalize(const Quat& q);                    // zero-length or non-finite -> identity
  float Dot(const Quat& a, const Quat& b);
  Vec3  Rotate(const Quat& q, const Vec3& v);
  Quat  FromAxisAngle(const Vec3& unitAxis, float radians);
  Quat  FromEulerDeg(float x, float y, float z);     // qY(y) * qX(x) * qZ(z)
  Vec3  ToEulerDeg(const Quat& q);                   // inverse of FromEulerDeg; x in [-90, 90]
  Quat  Nlerp(const Quat& a, Quat b, float t);       // flips b when Dot < 0, then normalises
  Quat  Slerp(const Quat& a, Quat b, float t);       // flips b when Dot < 0; uses Nlerp when Dot > 0.9995
  Quat  CatmullRom(const Quat& q0, Quat q1, Quat q2, Quat q3, float t);
                                                      // q1..q3 flipped to q0's hemisphere in turn,
                                                      // component-wise Catmull-Rom, then Normalize
  float AngleBetweenDeg(const Quat& a, const Quat& b);  // 0..180, hemisphere-aware
  ```

**`ToEulerDeg` decomposition** (the signature does not determine it). For `R = Ry(y)·Rx(x)·Rz(z)`, with rows and columns as in column-vector convention:
- `x = asin(clamp(-R[1][2], -1, 1))`;
- `y = atan2(R[0][2], R[2][2])`;
- `z = atan2(R[1][0], R[1][1])`;
- when `|R[1][2]| > 0.9999` (gimbal lock), set `z = 0` and `y = atan2(-R[2][0], R[0][0])`.

The tests pin it, so use whichever derivation passes them.

**Steps:**

- [ ] **Step 1: Write the failing tests.** All of them use a tolerance of 1e-4 unless stated otherwise.
  - `TestQuat_MulOrder`: with `a = FromAxisAngle({0,1,0}, 90°)` and `b = FromAxisAngle({1,0,0}, 90°)`, `Rotate(Mul(a,b), {0,0,1}) == (0,-1,0)` (b first). `Rotate(Mul(b,a), {0,0,1}) == (1,0,0)`.
  - `TestQuat_SpecP4`: `Rotate(FromEulerDeg(90,90,0), {0,0,1}) == (0,-1,0)` (spec §6.5 P4).
  - `TestQuat_SpecP5`: `Nlerp(identity, qX90, 0.5)` and `Slerp(identity, qX90, 0.5)` both equal `FromAxisAngle({1,0,0}, 45°)`. Compare with `AngleBetweenDeg < 0.01`.
  - `TestQuat_SpecP6`: with `q = qX30`, `Nlerp(q, -q, 0.5)` and `Slerp(q, -q, 0.5)` equal `q` (`AngleBetweenDeg < 0.01`) (P6).
  - `TestQuat_SignRules` (spec §6.3 table):
    - `Rotate(FromEulerDeg(10,0,0), {0,1,0}).z > 0` (an upright segment tips forward);
    - `Rotate(FromEulerDeg(10,0,0), {0,-1,0}).z < 0` (a hanging segment swings back);
    - `Rotate(FromEulerDeg(0,10,0), {0,0,1}).x > 0` (the front turns toward +X);
    - `Rotate(FromEulerDeg(0,0,10), {0,1,0}).x < 0` (leans to the figure's right);
    - `Rotate(FromEulerDeg(0,0,10), {0,-1,0}).x > 0`.
  - `TestQuat_EulerRoundTrip`: for x in {−80, −30, 0, 45, 80}, y in {−170, −60, 0, 90, 170} and z in {−170, −45, 0, 30, 170} (125 cases), `ToEulerDeg(FromEulerDeg(x,y,z))` equals `(x,y,z)` within 0.01°.
  - `TestQuat_EulerGimbalFinite`: for x = ±90 and ±89.999, with y = 30 and z = 20, `ToEulerDeg` is finite, and `AngleBetweenDeg(FromEulerDeg(ToEulerDeg(q)), q) < 0.05`.
  - `TestQuat_SlerpEndpointsAndMid`: t = 0 gives a, t = 1 gives b, and for a 120° pair t = 0.5 gives 60° from each.
  - `TestQuat_SlerpNearlyEqual`: a and b 1e-6 rad apart give a finite result at t = 0.5, equal to a within 1e-5.
  - `TestQuat_CatmullRomEnds`: `CatmullRom(q0,q1,q2,q3,0) ≈ q1` and `(…,1) ≈ q2`. With `q0..q3 = qX(0), qX(10), qX(20), qX(30)`, t = 0.5 gives `qX(15)` within 0.01°.
  - `TestQuat_CatmullRomHemisphere`: passing `-q2` instead of `q2` gives the same result as above.
  - `TestQuat_NormalizeBad`: a zero quaternion and a NaN quaternion both give the identity.
  - `TestQuat_RotatePreservesLength`: 100 seeded-random unit quaternions (from `SeededRandom(1)`) applied to `(1,2,3)` keep its length within 1e-4.
- [ ] **Step 2: Run `.\build.ps1 -Test`.** Expected: a compile failure (no `quat.h`).
- [ ] **Step 3: Implement** `quat.*`. Use `float` and `<cmath>` only, with no D3DX.
- [ ] **Step 4: Run `.\build.ps1 -Test`.** Expected: `0 failed`.
- [ ] **Step 5: Run `.\build.ps1`.** Expected: `Build OK`.
- [ ] **Step 6: Commit** with the subject `feat(dance): quaternion and character-space Euler maths`.

---

**M0 gate (spec §21):**
- **Builds:** `.\build.ps1 -Test` prints `0 failed`, and `.\build.ps1` prints `Build OK`.
- **Green:** P4–P6 and the PRNG tests pass.
- **Review:** the whole-milestone review signs off before M1 is planned.
