# dance-lab: AIST++ dances as dance-engine content (spike)

`aistpp_to_content.py` turns two AIST++ dances into phase-17 dance-engine content, with no engine change:

| Source | Style | Motions | Phrases |
|---|---|---|---|
| `gPO_sFM_cAll_d10_mPO1_ch02` (Pop, 90 BPM) | `aistpop.style` (80–100 BPM) | `aistpop.hit-1..3` | `aistpop.hits-a` (hit-1, hit-2), `aistpop.hits-b` (hit-3, hit-1) |
| `gHO_sFM_cAll_d19_mHO5_ch06` (House, 135 BPM) | `aisthouse.style` (125–140 BPM) | `aisthouse.groove-1..3` | `aisthouse.grooves-a` (1, 2), `aisthouse.grooves-b` (3, 1) |

**Licence:** these motions are derived from the AIST++ annotations, which Google LLC licenses under CC BY 4.0. They
may be shipped with attribution; the credit is in `content/PROVENANCE.md`. Only the motion data is used: no video,
image or music from the AIST Dance Video Database. Preview output goes outside the repo.

## Run

The `.pkl` files are downloaded data. They are loaded with a restricted unpickler that accepts only numpy array
reconstruction and simple builtins. Run Python isolated (`-I`), with the script path as an argument:

```
python -I tools/dance-lab/aistpp_to_content.py --motions <aistpp/motions> --repo <worktree>          # report only
python -I tools/dance-lab/aistpp_to_content.py --motions <aistpp/motions> --repo <worktree> --write  # + content
```

`--write` writes `content/dance/{motions,phrases}/<ns>/`, `styles/<ns>.json` and appends them to `index.json`.
The report covers the chosen segments, the Euler clamping per joint and the fidelity check.

## Method

- **Retarget:** the same method as the dance-lab `aistpp_to_preview.py` spike, with the code copied here. SMPL global
  rotations `G_j`. Model bone world = `G_j * C_b * W_rest(b)`, where `C_b` corrects only the A-pose arms. The root is
  scaled by leg length and anchored so that the 5th percentile of the lowest toe sits at rest toe height. The beat
  phase is the lowest point of the period-folded hip height.
- **Segments:** three non-overlapping 8-count windows per dance, each starting on a beat. The script picks the most
  energetic windows (mean joint angular speed) among the loopable ones: start and end poses differ by at most 35°
  on average, and the pelvis yaw stays within ±75°. Both limits are relaxed ×1.5 steps when needed.
- **Yaw:** each segment is yawed so that the circular mean of the pelvis facing is +Z, which is the figure's front.
- **Deltas (spec 6.4):** the engine applies `target = P⁻¹·Δ·P·R_N`, with `P` the parent's final global. So
  `Δ = W_desired · (P·R_N)⁻¹`. The script solves the joints parents-first, and `P` is the parent's global as
  achieved after clamping, so a clamped parent is compensated by its children where possible. The neutral `N` is the
  built-in Mixamo descriptor's: rest pose plus the `Idle_02` sample at t = 0. `Spine1` is unmapped and stays
  neutral, so `Chest` (`Spine2`) absorbs it.
- **Euler (spec 6.3):** `Δ = qY(y)·qX(x)·qZ(z)`. Each component is clamped to ±90° and rounded to 0.1°.
- **Keys:** one key every 0.25 count (33 keys, cubic, `loop: true`). The loop is closed over the last 2 counts:
  `W' = slerp(I, W(0)·W(8)⁻¹, smoothstep)·W`.
- **Hips `translationH`:** the vertical value is the hips height minus the neutral hips height, in H (1.7 m model
  units). Horizontal travel is removed by subtracting the start-to-end trend and the mean, which keeps only the
  local sway. Every component is clamped to ±0.1.
- **Fidelity:** the motions are composed by the engine's rules in Python: Catmull-Rom on the key quaternions, `P` from
  the final parent, then the 7.6 speed limit and smoothing. The script reports the per-joint global angle error
  against the raw retarget. Each column comes in two forms, the whole cycle and counts 0–6 (`<6`), which leaves out
  the loop-closure blend.
