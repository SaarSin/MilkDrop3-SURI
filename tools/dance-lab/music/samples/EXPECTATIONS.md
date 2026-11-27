# Music test samples: tempo, expected figure behaviour, engine result

Generated 2026-11-23 (provenance: README.md). Samples 10-14 are cut and time-stretched from 01, 03 and 05.

- **Measured tempo**: `tools/dance-lab/music/tempo_curve.py` (spectral flux over all the audio, 8 s windows), not the tempo we
  asked for. Plans of the built samples: `<name>.plan.json`.
- **Engine result**: `unit_tests --dance-music` runs the real engine on the audio the way MilkDrop feeds it (576-sample
  window per 60 fps frame, 8-bit, MilkDrop's FFT, band sums -> BeatTracker -> DanceEngine), Auto style, seed 1.
  Per-second log: `build/dance-preview/music-logs/<name>.engine-log.csv`.
- **Demo**: `tools/dance-preview.ps1` (or `tools/dance-lab/music/prepare.py` after a build), then serve
  `build/dance-preview`: Engine run = `Music: <name>`, Beat = **Music**.

## What the figure should do in every sample

- 0-2 s **Silence** (idle clip) until the tracker hears music, then **Warm-up** (the walk clip) for 6-20 s.
- The first ~6-10 s may show `free` (the tracker needs ~8 s of history): a gentle sway at half intensity. Expected.
- **Normal**: the style that fits the tempo and character (ranges below), changing dance phrases every run (8-64
  counts); hand-made moves stay in place, the Rokoko full dances travel on the floor (Dancing Medium walks toward the
  viewer up to ~0.7 body heights, Robot and Party ~0.35).
- **Peak** (the peak clip, arms up, ~6 s) only on a real drop after a quieter part.
- Style ranges (BPM): Chillout 60-100, Hip-Hop 70-110, Deep House 110-125, House 115-130, Trance 125-145. Where
  ranges overlap, the character decides (energy, confidence).

## Per sample

| # | Sample | Measured tempo | Expected | Engine did (simulation) | Verdict |
|---|---|---|---|---|---|
| 01 | house-124 | 124.0 steady | House at 124; Peak only if the track has a drop (it has none) | tempo 124 OK; Peak at 16 s; style **Trance**, then Deep House | style wrong, false Peak |
| 02 | deephouse-118 | 117.5 steady | Deep House at 118 | tempo 118 OK; style **House** | style wrong (overlap) |
| 03 | hiphop-92 | 92 steady (hi-hats read as 184) | Hip-Hop at 92 | tempo 92 OK; style **Chillout**; **Peak every ~10 s** | style wrong, false Peaks |
| 04 | chillout-80 | 80 steady (sometimes 160) | Chillout at 80 | free-run until 23 s; tempo 80; style **Hip-Hop** | style wrong, slow start |
| 05 | trance-138 | 137.5 steady | Trance at 138 | tempo 138 OK; Peak at 15 s; Trance | OK (false Peak) |
| 06 | ramp-100-to-130 (asked) | **100 steady** - the model ignored the ramp | Hip-Hop at 100 | Hip-Hop at 100 | OK; not a ramp - use 10 |
| 07 | house124-to-hiphop90 (asked) | **124 steady** - the model ignored the switch | House at 124 | Trance at 124 | style wrong; not a switch - use 11 |
| 08 | breakdown-drop-128 | 128; breakdown ~30-42 s, build-up, drop ~50 s, fade-out from ~58 s | House; breakdown: held or Silence; Peak at the drop | Trance; Peak at 15 s; **Silence at 33 s** (breakdown), Warm-up; Deep House; Silence in the fade | breakdown read as silence; drop at 50 s missed |
| 09 | trap-140-halftime | 139.5 steady | Trance by tempo (or Hip-Hop at 70 if half time is heard) | tempo 140; Trance; Peak at 32 s | acceptable |
| 10 | ramp-steps-100-110-120-130 | 100 / 110 / 120 / 130, 20 s each | Hip-Hop at 100-110, then House at 120-130; the clock follows every step | 100 -> 110 -> 123; Hip-Hop, then House at 50 s | OK (switch ~10 s late: style hold) |
| 11 | switch-house124-to-hiphop92 | 124 until 30 s, then 92 | House, then Hip-Hop after the switch (style hold 16 counts) | 124 Trance; 93 at 44 s (14 s late), Peak at 44 s, Trance at 92, Hip-Hop only at 60 s | slow and wrong style |
| 12 | switch-house124-to-trance138 | 124 until 30 s, then 138 | House, then Trance | Trance from the start (124 and 137) | style wrong in the first half |
| 13 | breakdown-silence-drop-124 | 124; breakdown (no kick/bass) 24-38 s, 3 s silence 38-41 s, loud drop 41 s | House; breakdown: held; Silence at 38-41 s; Peak at 41 s | Trance; Peak at 42 s (drop OK); the 3 s silence not shown as Silence | drop OK; short silence missed |
| 14 | slowdown-130-to-90 | 130 / 115 / 100 / 90, 15 s each | House -> House/Deep House -> Hip-Hop -> Hip-Hop | 130 -> 121 -> 84 -> free-run at 39 s -> 100 -> 90; Trance, then Hip-Hop | tempo lag; free-run in the 100 part |

## Findings from the simulation (to fix, in order)

1. **Style choice is biased.** In steady music the tracker's `energy` (loudness against its own 30 s peak) sits at
   0.9-1.0, so the high-energy styles win the overlaps (Trance over House at 124, House over Deep House at 118), and
   a style with a higher `minConfidence` (Hip-Hop 0.5) loses to one with a lower one (Chillout 0.4) whenever
   confidence dips. Not yet verified by a test; next step.
2. **False Peaks.** Peak fires in steady tracks (every ~10 s in Hip-Hop). The drop detector reacts to normal bar
   accents.
3. **Breakdowns and short silences.** A quiet breakdown can read as Silence; a 3 s silence is not detected.
4. **Start-up**: ~6-10 s of free-run at the start of every track (the tracker's 8 s window). Chillout took 23 s.
5. **The music model keeps one tempo per song**: ramps and genre switches must be built (samples 10-14), not prompted.
