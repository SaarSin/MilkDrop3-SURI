"""Join report for one dance-preview engine run (MilkDrop3 SURI): where the motion stalls or jumps.

usage: python joins.py <site dir> "<run label>"      e.g.  python joins.py build/dance-preview "Flow: House"

Reads the run's clip (per-frame joint rotations, hips and timeline) straight from the preview files - no recording
needed. A join = a timeline entry whose phrase changes. For each join it prints, as multiples of the run's median
body speed:
  stall  - the lowest single-frame speed within 2 frames of the join (a freeze: < 0.25)
  during - the mean speed over the first count of the join (a slowdown: < 0.7)
  peak   - the highest speed within 4 frames after the join (a snap or morph: > 1.5)
and whether the join goes to the next piece of the same recording ("next", should be invisible) or elsewhere ("JUMP").
The run's last-frame -> frame-0 seam is the preview looping the clip: it does not exist in MilkDrop and is ignored.
"""
import json
import os
import re
import sys

import numpy as np

site, label = sys.argv[1], sys.argv[2]
files = json.load(open(os.path.join(site, 'preview-engines.json')))['files']
clip = None
for f in files:
    c = json.load(open(os.path.join(site, f)))['clips'][0]
    if c.get('kind') == 'engine' and c.get('styleName') == label:
        clip, src = c, f
        break
if clip is None:
    sys.exit('no engine run %r; runs: %s' % (label, ', '.join(
        json.load(open(os.path.join(site, f)))['clips'][0].get('styleName', '?') for f in files)))

F, J, fps = clip['frames'], len(clip['joints']), clip['fps']
q = np.array(clip['rot'], float).reshape(F, J, 4)
q /= np.linalg.norm(q, axis=-1, keepdims=True) + 1e-12
ang = np.degrees(2 * np.arccos(np.abs(np.sum(q[1:] * q[:-1], -1)).clip(0, 1)))   # (F-1, J) deg per step
names = clip['joints']
body = [i for i, n in enumerate(names)
        if any(k in n for k in ('Hips', 'Spine', 'Neck', 'Head', 'Arm', 'UpLeg', 'Leg', 'Foot', 'Shoulder'))
        and not any(k in n for k in ('Toe', 'Hand', 'End'))]
sp = np.concatenate([[np.nan], ang[:, body].mean(1) * fps])   # speed arriving at frame i, deg/s
med = np.nanmedian(sp)
count = int(round(fps * 60.0 / clip['bpm'])) if clip.get('bpm') else 15   # frames per count

tl = sorted(clip['timeline'], key=lambda e: e['frame'])
joins = []
for a, b in zip(tl, tl[1:]):
    if b['phrase'] and a['phrase'] and (b['phrase'] != a['phrase'] or b['state'] != a['state']):
        joins.append((b['frame'], a['phrase'], b['phrase'], a['state'], b['state']))


def nxt(a, b):
    ma, mb = re.match(r'(.*)-(\d+)$', a), re.match(r'(.*)-(\d+)$', b)
    return bool(ma and mb and ma.group(1) == mb.group(1) and int(mb.group(2)) == int(ma.group(2)) + 1)


print('%s (%s): %d frames, %.2f fps, %.1f BPM, %d frames per count; median body speed %.0f deg/s; %d joins' % (
    label, src, F, fps, clip.get('bpm', 0), count, med, len(joins)))
print('frame   time   kind  from -> to                                          stall  during  peak   verdict')
rows = []
for s, a, b, sa, sb in joins:
    stall = np.nanmin(sp[max(1, s - 2):s + 3]) / med
    during = np.nanmean(sp[s:s + count]) / med
    peak = np.nanmax(sp[s:s + 5]) / med
    kind = 'STATE' if sa != sb else ('next' if nxt(a, b) else 'JUMP')   # STATE: Normal <-> Peak / WarmUp / Silence
    bad = []
    if stall < 0.25: bad.append('freeze')
    if during < 0.7: bad.append('slowdown')
    if peak > 1.5: bad.append('snap/morph')
    rows.append((kind, stall, during, peak, bool(bad)))
    print('%5d  %5.1fs  %-5s %-24s -> %-24s  %5.2f  %5.2f  %5.2f   %s' % (
        s, s / fps, kind, a[:24], b[:24], stall, during, peak, ', '.join(bad) or 'ok'))
for kind in ('next', 'JUMP', 'STATE'):
    r = [x for x in rows if x[0] == kind]
    if r:
        a = np.array([x[1:4] for x in r])
        print('%-5s joins: %2d, flagged %2d; mean stall %.2f, during %.2f, peak %.2f' % (
            kind, len(r), sum(x[4] for x in r), *a.mean(0)))
recs = [re.sub(r'-\d+$', '', j[2]) for j in joins]
switch = sum(1 for x, y in zip(recs, recs[1:]) if x != y)
print('joins per minute %.1f; recording changes %d (%s)' % (len(joins) / (F / fps / 60.0), switch,
      ' > '.join(r.replace('flow.', '') for i, r in enumerate(recs) if i == 0 or r != recs[i - 1])))
# long stops: stretches >= 0.5 s whose smoothed body speed stays under 0.35 x median (what the eye reads as "it stopped")
k = max(1, int(round(fps * 0.25)))
sm = np.convolve(np.nan_to_num(sp, nan=med), np.ones(k) / k, mode='same')
low = sm < 0.35 * med
stops, i = [], 0
while i < F:
    if low[i]:
        j = i
        while j < F and low[j]: j += 1
        if (j - i) / fps >= 0.5: stops.append((i, j))
        i = j
    else:
        i += 1
state_at = lambda f: next((e for e in reversed(tl) if e['frame'] <= f), tl[0])
print('long stops (>= 0.5 s under 0.35x median speed): %d, total %.1f s of %.1f s' % (
    len(stops), sum(j - i for i, j in stops) / fps, F / fps))
for i, j in stops:
    e = state_at(i)
    print('  %5.1fs - %5.1fs (%.1f s)  %-7s %s  min %.2fx' % (i / fps, j / fps, (j - i) / fps, e['state'], e['phrase'],
                                                                np.nanmin(sp[i:j]) / med))
# a cut vs a beat inside a piece: pieces are cut on beats and dancers slow on a beat, so a dip at a cut is a fault
# only when it is deeper than at the inner beats (no cut)
beatf = [int(round(t * fps)) for t in clip.get('beats', [])]
cutf = [j[0] for j in joins if j[3] == j[4] == 'Normal']
innerf = [b for b in beatf if all(abs(b - x) > 3 for x in cutf) and 3 < b < F - 3]
if cutf and innerf:
    w = lambda f: np.nanmin(sp[max(1, f - 2):f + 3]) / med
    print('slowest frame near: a cut %.2f, a beat inside a piece %.2f (x median; a cut well below the beats = a join fault)' % (
        np.mean([w(f) for f in cutf]), np.mean([w(f) for f in innerf])))
h = np.array(clip['hips'], float).reshape(F, 3)
dh = np.linalg.norm(np.diff(h, axis=0), axis=1)
print('hips step per frame: median %.4f, p99 %.4f (loop seam ignored)' % (np.median(dh), np.percentile(dh, 99)))
