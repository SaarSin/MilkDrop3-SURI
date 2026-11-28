# Phase 17 M6: Hardening

**Goal:** finish phase 17 with the last spec items: content reload while MilkDrop runs, the remaining negative tests, the per-frame performance check, and a guide for content authors.

**Branch:** `suri/p17-m6` (worktree `MilkDrop3-p17-combo`), from main `c5d44a7`.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md` v3.1, sections 13.5, 17, 18, 20 (E3, B1) and 21 (M6 gate: E3, B1, acceptance signed off).

**User decisions:**
- 2026-11-28: the user's full manual test (V2, V3) passed, so M5 is closed.
- The user asked for M6 to run start to finish without non-critical questions.

## Tasks

### Task 1: engine reload (spec 13.5, E3)

`DanceEngine::QueueContent(root, diag)` loads and validates `root` into a new registry, flow graph and character binding. It never touches the active content.

**When the load fails:**
- It returns false, and diag has the errors.
- A content error and a rig the new content cannot pose both count as failures.

**When the load succeeds:**
- If the engine is stopped, the new content is active at once.
- If the engine is running, the content is pending and swaps at the next run end, inside `Update`.

**At the swap:**
- The registry, flow graph and binding are moved in.
- The run players, composer and crossfade are bound again. This step allocates, which spec 13.5 step 5 allows at the swap point.
- The style lock, the phrase lock and the current style are looked up again by id.
- A locked style that is gone returns to Auto and sets a flag, `TakeLockLost()`.
- The new run starts at the boundary and fades from the frozen visible pose.
- The clock and the state machine keep running. Timing and state tuning from the new file apply at the next turn-on.
- A second `QueueContent` while one is pending replaces the pending one, so at most two registries exist.

**Tests:**
- An error keeps the old content and the old run plays on.
- A valid reload swaps at the run end, not before.
- A removed locked style returns to Auto and the flag is set once.
- The stopped engine swaps at once.
- No joint jumps over the speed limit at the swap.

### Task 2: "Reload dance content" in MilkDrop (spec 13.5, 17)

`FigureSession::Reload(contentDir)` returns a `FigureLoadResult`.

**When the reload fails:**
- The toast is "dance content has errors (see dance-errors.txt)".
- `errorsText` holds the errors.

**When the reload succeeds:**
- The toast is "dance content reloaded".
- After the swap, the session rebuilds its style list.
- `TakeContentToast()` gives "style X is gone, back to Auto" once.

A session that was never loaded does a full `Load`.

**Plugin:**
- A new item, View → Figure → "Reload dance content", with command `FigureReload` and a resource id.
- It writes `dance-errors.txt` next to `milk2.ini`, or deletes a stale one after a good reload.
- It shows the toasts.
- It sets the saved style lock to Auto when the session reports the lock was lost.
- The keys still do nothing while a prompt is open.

**Tests:**
- the session's reload paths;
- the command table;
- the Figure submenu, which now has 6 children.

### Task 3: curves prepared at load, and the benchmark (spec 18, B1)

**Curves:**
- At load, every track gets its property kind, its interpolation and its keys' quaternions.
- `EvaluateTracks` then does no string compares and no Euler conversions per frame.
- A motion built in memory without the cache (tests, tools) still evaluates the old way, with identical results.
- Test: the cached path and the uncached path give the same deltas within 1e-6 for every shipped motion.

**Benchmark B1:**
- A test runs the full `Update` for 60 s at 60 fps on the shipped model, in flow and in classic.
- It reports p50 and p95, and also skinning separately.
- It fails if p95 is 2 ms or more in Release. In Debug it only reports.

### Task 4: the remaining negative tests

**Validator range tests for the style and the character files:**
- bpm range;
- count rates;
- pool weights;
- `fallbackStyle`;
- descriptor joint names;
- rotation correction.

Each gives its error code at its JSON pointer.

`timing.freeRunAfterSec` must be greater than 0; it was 0..30. 0 now gives `OUT_OF_RANGE`.

**PL4 through the engine:** already covered. `TestEngine_PL4_StyleSwitchAtRunEnd` (M4) checks that a switch comes only at a run end, after 16 counts and 8 s. `TestPlanner_PL4_Hysteresis` checks the 1.2× and 1.3× boundary. No new test.

### Task 5: content authoring guide

`docs/dance/content-authoring.md` covers:
- the folders and index.json;
- motions (tracks and clips), phrases, styles, the character sidecar and the tuning file;
- units: degrees and figure heights;
- the 1% foot rule and how to check it;
- spins, which need keys less than 180 degrees apart;
- the mocap tag;
- flow pieces;
- `match.file`, which is case-sensitive;
- the schemas, which are looser than the loader;
- the limits and the error codes;
- the reload command and dance-errors.txt;
- licences: what may ship.

### Task 6: docs and close

**Docs:**
- `CHANGES.md`;
- the user guide (the new menu item);
- `docs/dance/architecture.md` (reload, prepared curves);
- the spec (M6 done, the 13.5 runtime notes);
- `PROJECT_STATUS.md`;
- the roadmap.

**Close:**
- The full test run, MilkDrop build and package.
- The user's short check of the reload item in MilkDrop. This is the M6 gate: acceptance signed off.

## Out of scope

- The old M3a minors that do not affect the user:
  - the viewer's camera framing;
  - the count readout frozen while paused;
  - the shortcuts that hold only for the first layer on a joint.
- The tracker limits that were already accepted (70 BPM triplets at 30 fps; 170-175 BPM).
- `core.step-and-roll` in no pool, which is a product decision.
