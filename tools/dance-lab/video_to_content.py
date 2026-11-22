"""Side branch: house steps captured from a video (GVHMR, world-grounded SMPL-X) as phase-17 dance-engine content.

GVHMR runs outside the repo (research-data/gvhmr) and writes one .npz per step window with `global_orient` (F,3),
`body_pose` (F,63, SMPL-X body joints 1..21, axis-angle), `transl` (F,3, metres, y-up) and `fps`. This script maps
them to the SMPL 24-joint layout and reuses the retarget, key and fidelity code of aistpp_to_content.py.

Usage (python -I):
  video_to_content.py --steps <steps.json> --gvhmr-dir <dir> --repo <worktree> [--write]
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import aistpp_to_content as a  # noqa: E402,F401  (retarget/key/fidelity code, imported unchanged)


def smplx_to_smpl24(global_orient, body_pose):
    """SMPL-X root + 21 body joints -> SMPL 24-joint axis-angle (F,24,3). Joints 1..21 share the SMPL order;
    SMPL's hand joints 22/23 have no SMPL-X body counterpart and stay at identity."""
    go = np.asarray(global_orient, dtype=np.float64).reshape(-1, 3)
    bp = np.asarray(body_pose, dtype=np.float64).reshape(len(go), 21, 3)
    poses = np.zeros((len(go), 24, 3))
    poses[:, 0] = go
    poses[:, 1:22] = bp
    return poses


def resample_rot(R, fps_in, fps_out=a.FPS):
    """Rotations (F,...,3,3) sampled at fps_in -> the same span at fps_out, slerp between neighbouring frames."""
    F = R.shape[0]
    t = np.arange(int(round((F - 1) * fps_out / fps_in)) + 1) * fps_in / fps_out
    i = np.minimum(np.floor(t).astype(int), F - 2)
    q = a.quat_of(R)
    w = (t - i).reshape((-1,) + (1,) * (q.ndim - 2))
    return a.mat_of(a.slerp_q(q[i], q[i + 1], w))


def resample_vec(x, fps_in, fps_out=a.FPS):
    F = x.shape[0]
    t = np.arange(int(round((F - 1) * fps_out / fps_in)) + 1) * fps_in / fps_out
    return np.stack([np.interp(t, np.arange(F), x[:, k]) for k in range(x.shape[1])], 1)


def prepare_window(poses, trans, fps, rig):
    """aistpp_to_content.prepare for a GVHMR window: 60 fps, glitch repair and filters, yawed to face +Z at frame 0,
    the root scaled by leg length, and the floor anchored per window (5th percentile of the lowest toe at rest toe
    height). trans is in metres (no AIST scale)."""
    R = a.axis_angle_to_mat(poses)
    if fps != a.FPS:
        R, trans = resample_rot(R, fps), resample_vec(trans, fps)
    R = a.repair_glitches(R)
    R = a.filter_spikes(a.filter_arm_twist(R))
    G = a.globals_from_locals(R)
    fwd = G[0, 0] @ a.FWD
    Ry = a.rot_y(-np.arctan2(fwd[0], fwd[2]))
    G = Ry @ G
    tr = (Ry @ np.asarray(trans).T).T
    k = rig.leg_len / a.SMPL_LEG
    hips = np.empty((len(G), 3))
    hips[:, 0] = k * (tr[:, 0] - tr[0, 0]) + rig.hips_rest[0]
    hips[:, 2] = k * (tr[:, 2] - tr[0, 2]) + rig.hips_rest[2]
    hips[:, 1] = k * tr[:, 1]
    ix = rig.g["index"]
    toes = [ix[a.PFX + n] for n in ("LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End")]
    rest_toe = min(rig.g["worldP"][i][1] for i in toes)
    P = rig.fk(rig.retarget(G), hips)
    low = np.min(np.stack([P[i][:, 1] for i in toes]), axis=0)
    hips[:, 1] += rest_toe - np.percentile(low, 5)
    return {"G": G, "hips": hips}


def retarget_window(npz_path, rig):
    poses, trans, fps = load_gvhmr(npz_path)
    return prepare_window(poses, trans, fps, rig)


def cut_motion(rig, chain, neu, win, f0, counts, per_f, mid, tags):
    """One looping track motion of `counts` counts starting at frame f0 -> (motion JSON text, segment dict).
    build_segment/motion_json read the module-global SEG, so it is set to `counts` for the call."""
    old = a.SEG
    a.SEG = counts
    try:
        seg = a.build_segment(rig, chain, neu, win["G"], win["hips"], int(f0), per_f, "segment")
        text = a.motion_json(mid, tags, seg["E"], seg["T"], seg["cs"])
    finally:
        a.SEG = old
    return text, seg


# ---------------------------------------------------------------- beats (audio of a window, mono int16)
def _kick_flux(audio_raw, sr, hop=128, n=512):
    x = np.fromfile(audio_raw, dtype=np.int16).astype(np.float64)
    fr = np.lib.stride_tricks.sliding_window_view(x, n)[::hop] * np.hanning(n)
    nb = max(2, int(round(1300.0 * n / sr)))                # kick band, below ~1.3 kHz
    S = np.log1p(np.abs(np.fft.rfft(fr, axis=1))[:, :nb])
    flux = np.maximum(0.0, np.diff(S, axis=0)).sum(1)
    t = (np.arange(1, len(S)) * hop + n / 2) / sr           # time of the flux value = centre of the later frame
    return flux, t, sr / hop


def beat_grid(audio_raw, sr, bpm_hint=124.0, span=3.0):
    """Beat times (s) of a steady-tempo window: the (tempo, phase) grid, tempo within bpm_hint +-span, whose beats
    land on the most kick-band flux (smoothed ~50 ms). A joint search: a one-lag autocorrelation at ~86 frames/s is
    ~1 BPM coarse, which shifts the phase by tens of ms over a 10 s window."""
    flux, t, fps = _kick_flux(audio_raw, sr)
    k = np.hanning(int(round(0.05 * fps)) | 1)
    sm = np.convolve(flux, k / k.sum(), "same")
    best = (-1.0, bpm_hint, 0.0)
    for bpm in np.arange(bpm_hint - span, bpm_hint + span + 1e-9, 0.05):
        period = 60.0 / bpm
        n = int((t[-1] - t[0]) / period)
        phases = np.arange(t[0], t[0] + period, 0.004)
        grid = phases[:, None] + np.arange(n)[None, :] * period
        sc = np.interp(grid, t, sm).sum(1)
        i = int(np.argmax(sc))
        if sc[i] > best[0]:
            best = (float(sc[i]), float(bpm), float(phases[i]))
    _, bpm, ph = best
    return np.arange(ph, t[-1], 60.0 / bpm)


def find_count1(speed_per_beat, cycle=16, dance=8, skip=8):
    """Phase (beat index mod `cycle`) of count 1 in a tutorial's "with music" section: the dancer repeats `dance`
    counts, then rests while counting the next lead-in, every `cycle` beats. Mean joint speed per beat is folded
    onto the cycle (the first `skip` beats - walking back to the spot - are ignored) and count 1 is the start of the
    `dance`-beat block with the most motion."""
    s = np.asarray(speed_per_beat, dtype=np.float64)
    idx = np.arange(skip, len(s))
    fold = np.array([s[idx[idx % cycle == p]].mean() for p in range(cycle)])
    block = [sum(fold[(p + k) % cycle] for k in range(dance)) for p in range(cycle)]
    return int(np.argmax(block))


def snap_count1(approx_sec, beats):
    beats = np.asarray(beats, dtype=np.float64)
    return float(beats[int(np.argmin(np.abs(beats - approx_sec)))])


# ---------------------------------------------------------------- tempo per package
SRC_BPM, SPEED_LIMIT, BPM_CAP = 124.0, 720.0, 140


def tempo_range(peak_deg_s, double_time, limit=SPEED_LIMIT, src_bpm=SRC_BPM):
    """(min, sweet, max, too_fast). Joint speed scales with tempo: max = the BPM where the step's peak joint speed
    reaches the engine limit (capped at BPM_CAP); min = 110 for double-time footwork, 100 otherwise."""
    mx = min(BPM_CAP, int(np.floor(src_bpm * limit / peak_deg_s)))
    mn = 110 if double_time else 100
    if mx < mn:
        return mx, mx, mx, True
    return mn, min(int(src_bpm), mx), mx, False


def tempo_tags(peak_deg_s, double_time):
    mn, sw, mx, fast = tempo_range(peak_deg_s, double_time)
    return ["bpm-range:%d-%d" % (mn, mx), "bpm-sweet:%d" % sw] + (["too-fast"] if fast else [])


# ---------------------------------------------------------------- phrases
NS = "vhouse"


def _phrase(pid, length, layers, tags):
    import json
    return json.dumps({"schemaVersion": "3.1.0", "id": pid, "lengthCounts": length, "tags": tags, "intensity": 0.8,
                       "energy": {"target": 0.7, "width": 1}, "repeat": {"min": 1, "max": 1}, "crossfadeCounts": 1,
                       "layers": [{"motion": m, "role": "primary", "start": s, "end": e} for m, s, e in layers]},
                      indent=2) + "\n"


def practice_phrase_json(step, counts):
    """8 counts of one step (the looping motion repeats inside the layer)."""
    return _phrase("%s.practice-%s" % (NS, step), 8, [("%s.%s" % (NS, step), 0, 8)], [NS, "practice"])


def showcase_phrases_json(steps):
    """Two 32-count phrases playing every step in order (first half of `steps`, then the second). Each step gets a
    whole number of its cycles; repeats are added round-robin until the phrase is full."""
    out = []
    half = (len(steps) + 1) // 2
    for name, part in (("a", steps[:half]), ("b", steps[half:])):
        slots = [c for _, c in part]
        grew = True
        while sum(slots) < 32 and grew:
            grew = False
            for i, (_, c) in enumerate(part):
                if sum(slots) + c <= 32:
                    slots[i] += c
                    grew = True
        if sum(slots) != 32:
            raise ValueError("showcase-%s cannot fill 32 counts with %s" % (name, part))
        layers, s = [], 0
        for (step, _), n in zip(part, slots):
            layers.append(("%s.%s" % (NS, step), s, s + n))
            s += n
        out.append(_phrase("%s.showcase-%s" % (NS, name), 32, layers, [NS, "showcase"]))
    return out


def load_gvhmr(path):
    """Read a GVHMR window .npz -> (poses (F,24,3), trans (F,3), fps)."""
    with np.load(path, allow_pickle=False) as d:
        poses = smplx_to_smpl24(d["global_orient"], d["body_pose"])
        trans = np.asarray(d["transl"], dtype=np.float64).reshape(-1, 3)
        fps = float(np.asarray(d["fps"]).reshape(-1)[0])
    return poses, trans, fps
