# Writing dance content for the MilkDrop figure

This guide is for people who add moves, dances and styles to the dancing figure, or who make a new character move.

You do not need to change any C++ code. Dance content is plain JSON under `content/dance/`. MilkDrop loads it when the figure is turned on, and **View → Figure → Reload dance content** loads it again while MilkDrop runs.

The full field rules are in the spec, `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md`, section 4. This guide explains how the pieces fit together and the rules that are easy to miss.

## 1. The pieces

| Piece | What it is | Folder |
|---|---|---|
| **Motion** | One move: keyframe tracks on joints, or an animation clip in the model | `motions/<namespace>/` |
| **Phrase** | A dance of 4 to 64 counts: one to four motions layered on body regions | `phrases/<namespace>/` |
| **Style** | A music style: a tempo band and a pool of phrases with weights | `styles/` |
| **Character** | How a model's bones map to the canonical joints (optional) | `characters/`, or `<model>.dance.json` next to the model |
| **Tuning** | Engine numbers: fades, smoothing, speed limit, timing | `tuning.json` |
| **Flow graph** | Recorded dances cut into 4-count pieces and the joins between them | `flow/graph.json` (built by a tool) |

**How a dance is chosen:**
- The engine picks a style from the music's tempo and energy.
- From that style's pool it picks a phrase and plays it.
- Then it plans the next phrase.

In **Flow** mode (the default), the engine walks the flow graph instead: the 4-count pieces are joined into one long dance. A style with no recordings in the graph plays its phrases (Classic) when it is locked.

## 2. The index

`index.json` lists every file, in content order. The order decides ties, the order of the Style menu and Ctrl+6, and the region priority.

**Every `.json` under `content/dance/` must be listed exactly once:**
- A file that is not listed gives `INDEX_MISMATCH`.
- A file listed twice gives `INDEX_MISMATCH`.
- A listed file that is missing gives `INDEX_MISMATCH`.
- Two folders are exceptions. `flow/` holds the flow graph, which is read by its fixed path. `local/` is local-only content with its own `local/index.json`.

**Paths:**
- They are relative and use `/`.
- They have no `..`, and they end in `.json`.

## 3. Common rules

- **Files:**
  - UTF-8 JSON, one entity per file, no comments.
  - `"schemaVersion": "3.1.0"` in every file.
  - A field the loader does not know is an error (`UNKNOWN_FIELD`), so a typo in a field name is caught.
- **IDs:**
  - The form is `namespace.slug`: lowercase letters, digits and dashes, for example `house.jack-and-wave`.
  - At most 64 characters.
  - Unique across every kind of file.
- **Units:**
  - Rotations are in **degrees**.
  - Distances are in **figure heights** (`H`): 0.01 is 1% of the figure's height, so content works on any model size.
  - Time is in **counts**, which are beats of the music, never seconds.
- **Joints:** use the 19 canonical names (spec section 5): `Hips`, `Spine`, `Chest`, `Neck`, `Head`, `LeftShoulder`, `LeftUpperArm`, `LeftLowerArm`, `LeftHand`, the same four for `Right…`, `LeftUpperLeg`, `LeftLowerLeg`, `LeftFoot`, and the same for `Right…`.
- **Regions:** `core`, `head`, `leftArm`, `rightArm`, `leftLeg`, `rightLeg`.

## 4. Motions

### Keyframe tracks (`"kind": "tracks"`)

**A track is one joint and one property:**
- `rotationDeg` is an `[x, y, z]` rotation in character space (spec 6.3). Each component is within ±180°.
- `translationH` moves the hips only, by `[x, y, z]` in figure heights. Each component is within ±1.

**Keys:**
- `count` goes from 0 to `durationCounts`, both included, strictly increasing.
- `interpolation` is `cubic` (the default), `linear` or `step`.
- A looping motion (`"loop": true`, the default) must end with the same values it started with.

**Joints:**
- List every joint the motion moves in `requiredJoints` or `optionalJoints`.
- A model that lacks a required joint cannot play the motion.
- A model that lacks an optional joint plays the motion without it.

**Rules that are easy to miss:**
- **Feet stay on the floor.**
  - The figure has no foot locking.
  - A motion that bends the knees must lower the hips (`translationH` y) to match, so no foot lifts or sinks more than **1% of the height**.
  - A motion tagged `step` may lift a foot up to 8%.
  - The test `TestLibrary_SpecV1` measures this for every motion. Run it after each change (section 10).
  - The two legs of a real model are rarely exact mirrors, so leave some margin.
- **Spins:** the interpolation takes the short way between two keys. A turn of more than 180° needs keys less than 180° apart (for example 0, 120, 240, 360).
- **Speed:** the engine limits each joint to `maxJointSpeedDegPerSec` and smooths it. A move faster than that is cut down, not played.

### Clips (`"kind": "clip"`)

A clip plays an animation stored in the model file.

**Fields:**
- `clip` is its name, case-sensitive.
- `clipBpm` is the tempo it was animated for. 0 means it plays at its own speed.

**Rules:**
- A clip can only be a primary layer, never an accent.
- A clip that the model does not have gives `MISSING_CLIP`. The motion is then unusable, and so is any phrase that uses it as its primary.

### Recorded dances (`"tags": ["mocap"]`)

**What the tag means:**
- It marks motion captured from a real dancer, such as the Rokoko and AIST++ dances.
- Recorded motions move at the dancer's own speed and may travel on the floor.
- They are exempt from the 1% foot rule and from the calm checks.

**Making them:** they are made by the converters in `tools/dance-lab/` (`rokoko_to_content.py`, `aistpp_to_content.py`), not by hand.

## 5. Phrases

**A phrase is a dance:**
- `lengthCounts` is 4 to 64.
- `layers` holds one to four layers.
- `name` (optional) is the dance's name in the Style menu.

**Each layer names a motion and a role:**
- **`primary` layers** move their regions.
  - Two primaries may not cover the same region at the same time (`LAYER_CONFLICT`).
  - A region may not lose its primary in the middle of the phrase.
- **`accent` layers** add a small move on top. The weight is at most 0.5, and the move is clamped to `accentMaxDeg`.

**Other fields:**
- **`start` / `end`** place a layer inside the phrase, in steps of 0.25 counts.
- **Cycle length:** a looping motion's cycle must divide the layer's length. The exception is `"stretch": true`, which stretches one cycle to fit.
- **`repeat {min, max}`:** how many times the phrase plays in a row. High activity plays fewer repeats.
- **`crossfadeCounts`:** the fade into this phrase, between 1.2 and 3 seconds.

**Reserved tags:** `idle`, `warmup` and `peak` belong to the `core` style's phrases (silence, warm-up, a drop).

## 6. Styles

**A style is a music style:**
- `name` is 1 to 32 characters, shown in the menu and the info card.
- `bpmRange` is the tempo band, with 40 ≤ min < max ≤ 220.

**Fields:**
- **`countRates`:** the counts per beat the style may dance at: 0.5 (half time), 1 or 2. Half time lets a 70-BPM style dance to 140-BPM music.
- **`energy {target, width}` and `minConfidence`:** these help Auto choose.
- **`phrasePool`:** 1 to 64 phrases with weights from 0.01 to 100.
  - `"menuOnly": true` keeps a phrase out of Auto. It still appears in View → Figure → Style.
- **`role`:**
  - `dance` (the default) is a normal style.
  - `manual` is never chosen by Auto, only from the menu.
  - `core` is the one style with the idle, warm-up and peak phrases.
- **`fallbackStyle`:** a style to borrow from when none of this style's phrases fit the model.

## 7. Characters

You need a character file only for a model whose bones the engine cannot map by itself. The built-in descriptor covers Mixamo-style names.

**Fields:**
- **`joints`:** maps each canonical joint to the model's exact bone name (case-sensitive). Each joint can also have `limitsDeg` and a `rotationCorrection`.
- **`match`:** picks the file automatically. `{"file": "dog.glb"}` matches the model file name, **case-sensitive**. `{"jointPrefix": "mixamorig:"}` matches the bone names.
- **Sidecar:** a `<model>.dance.json` next to the model wins over every other match.
- **`fallback`:** the motions to play when nothing else fits the model, for example a head nod for a model that is only a head.

## 8. Tuning

Every field of `tuning.json` is optional: a missing field takes its default (spec 4.8).

**Fields worth knowing:**
- **`smoothingSec` and `maxJointSpeedDegPerSec`:** the smoothing and the speed limit applied to every joint.
- **`activityLevels`:** the Low, Medium and High levels of View → Figure → Activity.
- **`timing`:** the beat-confidence levels for following, holding and losing the beat.
  - `freeRunAfterSec` must be at least 0.5 s.

**When changes apply:** after **Reload dance content**, the timing and state numbers apply the next time the figure is turned on. The rest apply at once.

## 9. Flow pieces

The flow graph is built from recordings by `tools/dance-lab/flow_build.py`. It writes three things:
- `motions/flow/*.json`, with 4-count pieces tagged `mocap`;
- their index entries;
- `flow/graph.json`, with the pieces and the joins between them, each join's distance and whether it is the recording's own next piece.

Rebuild the graph after you change the recordings. Do not edit `graph.json` by hand.

## 10. Checking your content

**Run the tests:** `.\build.ps1 -Test` must print `0 failed`. Useful tests:
- **`TestContent_LoadGood`, and every test of `test_content.cpp`:** the file rules.
- **`TestLibrary_SpecV1`, `TestLibrary_PhrasesV1`:** feet on the floor, per motion and per phrase, at every tempo the phrase plays at. They print each measurement.
- **`TestLibrary_Calm`:** no shaking at the top of a style's band.

To run only some tests, set `MINI_TEST_FILTER` to part of their name: `MINI_TEST_FILTER=TestLibrary_ build\tests\Release\unit_tests.exe`.

**Look at it:**
- `tools\dance-preview.ps1` builds a browser preview of every phrase and of the engine's runs into `build\dance-preview\`.
- Serve that folder over http to watch it.

**In MilkDrop:**
1. Edit the files in `plugins\Milkdrop2\dance\` next to `MilkDrop3.exe`.
2. Choose **View → Figure → Reload dance content**.
3. When there is an error, the old content keeps dancing, a toast says *dance content has errors*, and `dance-errors.txt` (next to `milk2.ini`) lists each error with its code, file and JSON pointer.
4. When the reload succeeds, the new content starts at the end of the current dance.
5. If a style you had locked is gone, the figure goes back to Auto and says so.

## 11. Limits and error codes

**Limits:**
- each file at most 1 MB;
- JSON nesting at most 16 levels;
- at most 2,000 files;
- at most 512 phrases and 512 motions.

**Error codes:**

| Code | Meaning |
|---|---|
| `PARSE_ERROR` | Not valid JSON |
| `UNSUPPORTED_VERSION` | `schemaVersion` is not 3.0 or 3.1 |
| `UNKNOWN_FIELD`, `MISSING_FIELD`, `WRONG_TYPE` | A field problem |
| `OUT_OF_RANGE`, `NONFINITE` | A value problem (the message gives the allowed range) |
| `DUPLICATE_ID`, `UNKNOWN_REFERENCE`, `FALLBACK_CYCLE` | A reference problem |
| `BAD_KEYFRAMES`, `LAYER_CONFLICT`, `LAYER_RANGE` | A motion or phrase structure problem |
| `PATH_OUTSIDE_ROOT`, `INDEX_MISMATCH`, `TOO_LARGE` | A file or index problem |

**The schemas** in `docs/dance/schemas/` are for editors. They help with completion, but they are looser than the loader: a file the schema accepts can still fail to load. For example, the cross-file references and the layer rules are checked only by the loader. The loader and the tests decide.

## 12. What may ship

Dance content ships in the MilkDrop package, so every motion needs a licence that allows it.

**Recording sources:**
- **Rokoko** free packs: allowed. Commercial use is allowed.
- **AIST++** motion data: Google, CC BY 4.0, allowed with the credit.
- **FineDance:** research-only. It stays in the git-ignored `content/dance/local/`, which is never committed or packaged.
- **Steps captured from tutorial videos:** they need the video owner's permission before they can ship.

**Where it is recorded:** `content/PROVENANCE.md` records the source and the licence of everything in `content/`. Add a line there for each new source.
