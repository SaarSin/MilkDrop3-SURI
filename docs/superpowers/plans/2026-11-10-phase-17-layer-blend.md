# Phase 17: Layer Blend at Switches Inside a Phrase — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** When a layer ends or starts inside a phrase (for example a primary switching at count 4 or 8), blend it over a short time instead of cutting, so arms and feet no longer jump at the switch.

**Architecture:** `RunPlayer` (runs.cpp) gives every non-whole layer a blend ramp:
- **Incoming:** the layer ramps in over `b` counts from its `start`.
- **Outgoing:** it keeps playing for `b` counts past its `end` (a "tail").
- **Weight during the tail:**
  - full, when incoming primaries cover all of its regions — the composer then lands on the incoming move;
  - ramping down to 0 otherwise — it fades to neutral.

The composer applies outgoing layers before the others, so two primaries on one region during a tail give `slerp(outgoing, incoming, t)`. `b` is a new tuning value, `layerBlendCounts`.

**Tech Stack:** C++17, MSVC v143, Win32; JSON content and schemas.

**Spec:** `docs/superpowers/specs/2026-11-07-phase-17-dance-engine-design.md`: sections 4.2 (tuning), 7 (layering), 8.3 (runs). This plan adds a subsection 7.5 "Blend at layer switches".

**Decided by the user (2026-11-10):** add the blend before M5. Dance content ships in the release packages (M5 scope).

## Global Constraints

- `.\build.ps1 -Test` prints `0 failed`. `.\build.ps1` prints `Build OK` with only the two known C4477 warnings.
- **Per frame:** no heap allocation and no exceptions (the alloc-count tests stay green).
- LF line endings, except the spec, which keeps CRLF: edit it byte-preservingly.
- English only. No references to the old upstream version number.
- Commit trailer: `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Implementers never merge or push, and never touch desktop windows. No git stash or reset.
- **Content limits stay** (V1, Calm, the 15° look rule, an accent weight of at most 0.5). The validator's one-primary-per-region rule still applies to the authored windows. The blend is runtime only and never makes authored content invalid.

## Rules (spec 7.5, to be added by Task 1)

1. **Blend length:** `b = tuning.layerBlendCounts`, default 0.5, range 0..2. `b = 0` means today's behaviour.
2. **Exempt layers:** a whole layer (one that covers the whole phrase and loops, `s.whole`) has no ramp and no tail.
3. **Ramp in:** for `cip` in `[start, start + b)`, `ramp = smoothstep((cip - start) / b)`.
   - A layer whose `start` is 0 ramps in only when the run has wrapped (play > 0, rule 5) and its `end` is before `length`. (Final review M1: the earlier extra condition "some layer of the previous play had a tail into it" is dropped; a layer at 0 whose regions are neutral at the wrap would otherwise snap in.)
   - In the first play of a run, a layer at count 0 is not ramped, because the run crossfade (8.5) already blends it.
4. **Tail:** for `cip` in `[end, end + b)`, the layer stays active.
   - Its count and clip time continue.
   - It is `outgoing = true`.
   - **Per region** (fix round 1, controller ruling): `holdMask = (union of the masks of the primaries that are active and not outgoing in this frame) & its own mask`. The composer applies the tail at its full weight on the regions of `holdMask`, and at `weight * (1 - smoothstep((cip - end) / b))` on its other regions.
   - A blending primary (outgoing, or ramping in) also acts on the joints of its regions that its motion does not animate: they are mixed toward neutral by its ramp, so a held tail never snaps at `end + b`.
   - Accents always ramp down.
5. **Wrap:** a tail past `length` wraps into `[0, b)` of the next play. It plays only when the run continues (planned plays, minimum hold, same-phrase carry-on) or keeps playing as the outgoing run of a crossfade (final review I1, controller ruling): the engine calls `RunPlayer::SetFadingOut()` before the boundary frame's `Update` of a run it fades away from, and from then on that run wraps as if it continued, so the layer that ended gets its tail and the count-0 layer its ramp while the run crossfade proceeds. `Start` clears the mark.
6. **No double-counting:** a layer is never both in its tail and active again in the same frame. If its next activation starts before its tail ends, the tail stops.
7. **Effective weight:** `ActiveLayer.weight = s.weight * ramp`.
8. **Order:** the composer's `Before()` puts outgoing primaries first (after the rule that orders primaries before accents and before any other key).
9. **Layer cap:** at most `kMaxComposeLayers` (4) layers are active. A run keeps at most 4 layers, and each gives at most one active layer per frame (rule 6), so tails can never exceed the cap.

---

### Task 1: Engine, tuning value and spec

**Files:**
- Modify: `code/vis_milk2/dance/runs.h`, `runs.cpp` (tails, ramps, the outgoing flag), `compose.h` (`ActiveLayer.outgoing`), `compose.cpp` (`Before`), and the tuning struct/loader/validator (`content.h` and the tuning loader, plus `content/schemas/tuning.schema.json` if one exists).
- Modify: `content/dance/tuning.json` (`"layerBlendCounts": 0.5`).
- Modify: the spec (new 7.5 with the rules above; a 4.2 tuning-table row: `layerBlendCounts` | number | no | 0.5 | 0..2).
- Tests: `code/tests/dance/test_runs.cpp`, `test_compose.cpp`, `test_content.cpp`.

**Interfaces:**
- `ActiveLayer` gains `bool outgoing;` (default false wherever `ActiveLayer`s are built).
- `Tuning` gains `float layerBlendCounts;` (default 0.5).
- `RunPlayer::Bind` reads it from the bound registry's tuning.

- [ ] **Step 1:** Write the failing tests:
  - `TestRuns_LayerRampIn`: a phrase with a primary on [0,4) and another on [4,8) on the same region; the incoming weight at counts 4.0, 4.25 and 4.5 is 0, `smoothstep(0.5) * w` and `w`.
  - `TestRuns_LayerTailHoldsWhenCovered`: the outgoing weight stays `w` through [4, 4.5), and is absent from 4.5 on.
  - `TestRuns_LayerTailFadesWhenUncovered`: an arm primary [0,4) with nothing after it on the arms; its weight goes `1 - smoothstep`.
  - `TestRuns_TailWrapsOnRepeat`: a layer on [4,8) with a layer on [0,4) in a 2-play run; the tail of the first play is present at count 8.0–8.5.
  - `TestRuns_BlendZeroIsOld`: with `layerBlendCounts = 0`, the output is identical to today's at 400 sample counts.
  - `TestCompose_OutgoingFirstGivesCrossfade`: with outgoing A at weight 1 and incoming B at weight t on one joint, the result equals `slerp(A, B, t)` within 1e-4, for both motion-index orders.
  - `TestContent_LayerBlendCountsRange`: -0.1 and 2.5 give `OUT_OF_RANGE`; values that are missing get 0.5.
  - `TestRuns_NoAllocWithBlend`: the alloc count is 0 over 2 plays.
- [ ] **Step 2:** Run the tests and expect them to FAIL.
- [ ] **Step 3:** Implement rules 1–9.
- [ ] **Step 4:** Edit the spec (CRLF preserved).
- [ ] **Step 5:** Run `.\build.ps1 -Test`. Expected: `0 failed`.
  - The PL2 golden changes, because hashes change at switches. Regenerate it with `--write-golden` and confirm that only the hash columns change at the switch rows.
  - Every library test (V1 and Calm per phrase) still passes. Report the before and after numbers of the phrase V1 low-foot speed for the phrases that have switches.
- [ ] **Step 6:** Commit: `feat(dance): blend layers at switches inside a phrase (spec 7.5)`.

### Task 2: Remove the content workarounds, preview, look review

The hard cuts forced several workarounds in M3b:
- the 0.2-count hold on `core.step-touch`;
- the 0.9 weight on step-touch in `house.step-and-jack`;
- body-wave and shoulder-roll demoted to 0.5-weight accents in `deephouse.roll-and-two-step` and `chillout.shoulder-float`;
- `deephouse.smooth-sway` without a step;
- `deephouse.groove-eight` without a shoulder-roll switch at count 4.

**Files:** the content files named above; `code/tests/dance/test_library.cpp` only if a limit needs a new case; the golden.

- [ ] **Step 1:** Try each reversal one at a time, with the blend from Task 1:
  - remove the step-touch hold;
  - step-and-jack weight back to 1.0;
  - body-wave and shoulder-roll back to primaries (on regions that keep one primary per region);
  - `smooth-sway` with sway on 0–4 and step-touch on 4–8;
  - `groove-eight` with a shoulder-roll switch at count 4.

  Keep each reversal only when `TestLibrary_PhrasesV1`, `TestLibrary_PhrasesCalm` and the other tests pass. Record the numbers for each.
- [ ] **Step 2:** Regenerate the golden, then run `.\build.ps1 -Test`. Expected: `0 failed`.
- [ ] **Step 3:** Commit: `content(dance): undo hard-cut workarounds now that layers blend (M3b+)`.
- [ ] **Step 4 (controller):** run `tools\dance-preview.ps1`, port the viewer if it changed, and publish a new version of the preview artifact. Ask the user to look at the switch points.

### Final

The whole-change review runs on the most capable model, then one fix wave. Then memory and the dashboard are updated, and M5 planning starts.
