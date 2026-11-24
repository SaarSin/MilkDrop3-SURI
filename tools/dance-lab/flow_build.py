"""Flow dance (spike): cuts the Rokoko recordings into beat-aligned pieces, computes each piece's start/end features
and a join graph, and writes them as dance-engine content (motions/flow/*.json + flow/graph.json).
Design: research-data/choreographer/2026-11-24-flow-dance-design.md (outside git).

The recordings are read through rokoko_to_content.load_recordings (the same retarget as the full dances), without the
64-beat cap and without the loop-back blend: every piece is recorded dancing."""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rokoko_to_content as rk  # noqa: E402

JOINTS = [c for c, _ in rk.CANON]
_W = {"Hips": 1.0, "Spine": 1.0, "Chest": 1.0, "Neck": 0.3, "Head": 0.3,
      "LeftShoulder": 0.5, "LeftUpperArm": 0.5, "LeftLowerArm": 0.5, "LeftHand": 0.2,
      "RightShoulder": 0.5, "RightUpperArm": 0.5, "RightLowerArm": 0.5, "RightHand": 0.2,
      "LeftUpperLeg": 1.0, "LeftLowerLeg": 1.0, "LeftFoot": 1.0,
      "RightUpperLeg": 1.0, "RightLowerLeg": 1.0, "RightFoot": 1.0}
JOINT_W = np.array([_W[j] for j in JOINTS])
KEY_STEP = 0.125     # counts between keys of a piece


def cut_pieces(n_frames, phase_sec, bpm, fps, piece_counts):
    """(first frame, frame count) of every whole piece on the beat grid, from the first beat; the partial tail is
    dropped."""
    per = fps * 60.0 / bpm
    f0 = phase_sec * fps
    out = []
    b = 0
    while True:
        s = int(round(f0 + b * per))
        e = int(round(f0 + (b + piece_counts) * per))
        if e > n_frames:
            return out
        out.append((s, e - s))
        b += piece_counts


def piece_keys(piece_counts, key_step=KEY_STEP):
    n = int(round(piece_counts / key_step))
    return np.round(np.arange(n + 1) * key_step, 6)


def _no_hips_yaw(e):
    e = np.array(e, dtype=float, copy=True)
    e[..., 0, 1] = 0.0
    return e


def pose_distance(ea, eb, weights, ignore_hips_yaw=True):
    """Weighted sum over joints of the angle (deg) between two poses given as Euler deg (J,3) (spec 6.3 order). The
    Hips yaw is ignored by default: the engine re-heads every piece at its start."""
    if ignore_hips_yaw:
        ea, eb = _no_hips_yaw(ea), _no_hips_yaw(eb)
    Ra, Rb = rk.from_euler(np.asarray(ea, float)), rk.from_euler(np.asarray(eb, float))
    ang = rk.angle_deg(np.swapaxes(Ra, -1, -2) @ Rb)
    return float(np.sum(weights * ang))


def _wrap(a):
    return (a + 180.0) % 360.0 - 180.0


def features(E, T, ankle_y, keys):
    """E (K,J,3) Euler deg per key, T (K,3) Hips translationH, ankle_y (K,2) left/right ankle height, keys (K,) counts.
    start_e / end_e: the poses at the first / last key; foot0 / foot1: the foot carrying the weight (0 left, 1 right:
    the lower ankle); heading_deg: Hips yaw end - start; energy_raw: joint-weighted mean angular speed (deg/count)."""
    E = np.asarray(E, float)
    R = rk.from_euler(E)
    step = rk.angle_deg(np.swapaxes(R[:-1], -1, -2) @ R[1:])            # (K-1, J)
    speed = step / np.diff(np.asarray(keys, float))[:, None]
    energy = float(np.sum(JOINT_W * speed.mean(axis=0)) / np.sum(JOINT_W))
    return {
        "start_e": E[0].copy(), "end_e": E[-1].copy(),
        "hips_y0": float(T[0, 1]), "hips_y1": float(T[-1, 1]),
        "foot0": 0 if ankle_y[0, 0] <= ankle_y[0, 1] else 1,
        "foot1": 0 if ankle_y[-1, 0] <= ankle_y[-1, 1] else 1,
        "heading_deg": float(_wrap(E[-1, 0, 1] - E[0, 0, 1])),
        "energy_raw": energy,
    }
