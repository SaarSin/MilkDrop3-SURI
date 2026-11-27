# Test music for the dance preview

Music for testing the dancing figure against real tracks: steady tempos per style, tempo ramps and switches,
breakdowns, silences and drops. The dance preview plays it (Beat = **Music**) in sync with an engine run computed from
the same audio, the way MilkDrop feeds the engine (`unit_tests --dance-music`).

## Provenance

- **01-09**: generated on 2026-11-23 with ElevenLabs Eleven Music (`music_v1`, instrumental) on the project owner's paid
  plan; the prompts are in `samples.json`. The output belongs to the project owner.
- **10-14**: built from 01, 03 and 05 by `tools/dance-lab/music/derive.py` (ffmpeg `atempo` time-stretch with the pitch
  kept, and 2 s crossfades). `<name>.plan.json` gives the exact tempo of every part.
- Eleven Music keeps one tempo per song: the ramp (06) and the genre switch (07) came out steady (100 and 124 BPM);
  10-14 are the real tempo-change tests.

## Files

| File | What it is |
|---|---|
| `NN-<name>.mp3` | the samples (44.1 kHz, 128 kbps) |
| `samples.json` | the generation list and prompts (01-09) |
| `NN-<name>.plan.json` | the parts and tempos of a built sample (10-14) |
| `EXPECTATIONS.md` | measured tempo, expected figure behaviour and the engine's result per sample |

## Tools (`tools/dance-lab/music/`)

| Script | What it does |
|---|---|
| `generate.py` | generates the samples in `samples.json` (ElevenLabs key in `~/.elevenlabs_key`, music permission) |
| `derive.py` | builds 10-14 from the steady samples |
| `tempo_curve.py <audio>` | independent tempo measurement over time (8 s windows) |
| `prepare.py` | runs the engine on every sample and adds the music runs to `build/dance-preview` |

ffmpeg is needed (`winget install ffmpeg`, or set `FFMPEG`), and Python with numpy.
