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


def load_gvhmr(path):
    """Read a GVHMR window .npz -> (poses (F,24,3), trans (F,3), fps)."""
    with np.load(path, allow_pickle=False) as d:
        poses = smplx_to_smpl24(d["global_orient"], d["body_pose"])
        trans = np.asarray(d["transl"], dtype=np.float64).reshape(-1, 3)
        fps = float(np.asarray(d["fps"]).reshape(-1)[0])
    return poses, trans, fps
