# Video House steps — catalogue

Source: https://youtu.be/dlXFl40qK34 (sections danced to the song, 124 BPM). Captured with GVHMR, retargeted by `tools/dance-lab/video_to_content.py`.

BPM max = the tempo where the step's fastest joint reaches the engine limit (720 deg/s), capped at 140; BPM min = 110 for double-time footwork, 100 otherwise; sweet = min(124, max).

| Package | Counts | Source | BPM min / sweet / max | Peak joint speed at 124 | Fidelity mean / max (deg) | Loop seam (deg) | Status |
|---|---|---|---|---|---|---|---|
| `vhouse.happy-feet` | 4 | 8-count 1, counts 4&-8 (section ch1, rep 0) | 110 / 122 / 122 | 730 deg/s | 0.0 / 0.1 | 50.4 | waiting for approval |
| `vhouse.hurdle` | 2 | 8-count 2, counts 3&4 (section ch2, rep 0) | 100 / 124 / 140 | 591 deg/s | 2.5 / 73.4 | 37.0 | waiting for approval |
| `vhouse.heel-stomp` | 2 | 8-count 3, counts 2&3 (section ch3, rep 1) | 110 / 124 / 140 | 573 deg/s | 0.3 / 4.0 | 110.0 | waiting for approval |
| `vhouse.pas-de-bourree` | 2 | 8-count 3, counts 5-6& (second pas de bourree) (section ch3, rep 2) | 110 / 118 / 118 | 751 deg/s | 0.0 / 0.1 | 64.5 | waiting for approval |
| `vhouse.pow` | 2 | 8-count 4, counts 5&6 (section ch4, rep 3) | 100 / 106 / 106 | 837 deg/s | 1.8 / 20.1 | 55.3 | waiting for approval |
| `vhouse.bicycle-kick` | 2 | 8-count 4, counts 7&8& (section ch4, rep 1) | 110 / 124 / 140 | 466 deg/s | 0.5 / 5.2 | 65.3 | waiting for approval |
| `vhouse.loose-legs` | 4 | 8-count 5, counts 1&-4& (section ch5, rep 1) | 110 / 124 / 140 | 573 deg/s | 1.0 / 13.9 | 54.8 | waiting for approval |
| `vhouse.grapevine` | 2 | 8-count 7, counts 5&6 (section ch7, rep 2) | 110 / 124 / 128 | 693 deg/s | 0.5 / 11.6 | 56.3 | waiting for approval |
| `vhouse.roger-rabbit` | 4 | 8-count 8, counts 1-2&3&4 (section ch8, rep 2) | 100 / 124 / 129 | 691 deg/s | 0.5 / 8.6 | 146.5 | waiting for approval |
| `vhouse.hop-hop-drag` | 4 | 8-count 8, counts 5&6 + hop-spin 7&8 (section ch8, rep 2) | 84 / 84 / 84 (too fast) | 1053 deg/s | 0.3 / 15.5 | 125.7 | waiting for approval |
