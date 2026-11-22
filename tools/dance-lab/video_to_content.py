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


def load_gvhmr(path):
    """Read a GVHMR window .npz -> (poses (F,24,3), trans (F,3), fps)."""
    with np.load(path, allow_pickle=False) as d:
        poses = smplx_to_smpl24(d["global_orient"], d["body_pose"])
        trans = np.asarray(d["transl"], dtype=np.float64).reshape(-1, 3)
        fps = float(np.asarray(d["fps"]).reshape(-1)[0])
    return poses, trans, fps
