"""Tests for video_to_content.py (run: python -I tools/dance-lab/test_video_to_content.py)."""
import json
import os
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import video_to_content as v  # noqa: E402


class MappingTests(unittest.TestCase):
    def test_mapping_copies_body_joints(self):
        F = 3
        go = np.random.default_rng(1).normal(size=(F, 3))
        bp = np.random.default_rng(2).normal(size=(F, 63))
        poses = v.smplx_to_smpl24(go, bp)
        self.assertEqual(poses.shape, (F, 24, 3))
        np.testing.assert_allclose(poses[:, 0], go)
        for k in range(21):
            np.testing.assert_allclose(poses[:, k + 1], bp[:, 3 * k:3 * k + 3])

    def test_hand_joints_zero(self):
        poses = v.smplx_to_smpl24(np.ones((2, 3)), np.ones((2, 63)))
        np.testing.assert_array_equal(poses[:, 22:], 0.0)

    def test_load_gvhmr_roundtrip(self):
        F = 5
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "w.npz")
            np.savez(p, global_orient=np.zeros((F, 3)), body_pose=np.zeros((F, 63)),
                     transl=np.arange(F * 3, dtype=float).reshape(F, 3), fps=np.array(30.0))
            poses, trans, fps = v.load_gvhmr(p)
        self.assertEqual(poses.shape, (F, 24, 3))
        self.assertEqual(trans.shape, (F, 3))
        self.assertEqual(trans[1, 0], 3.0)
        self.assertEqual(fps, 30.0)


REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
GLB = os.path.join(REPO, "content", "models", "skeleton", "skeleton-30k-slim.glb")
PER_F = 60 * 60.0 / 124      # frames per count at 124 BPM, 60 fps


def yaw_poses(F, yaw_deg):
    """SMPL poses (F,24,3), all joints identity except the pelvis yawed by yaw_deg[f] about +Y."""
    p = np.zeros((F, 24, 3))
    p[:, 0, 1] = np.radians(yaw_deg)
    return p


class RetargetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rig = v.a.Rig(GLB)
        cls.neu = v.a.Neutral(cls.rig, GLB)
        cls.chain = v.a.Chain(cls.rig, cls.neu)

    def test_resample_to_60fps(self):
        R = v.a.axis_angle_to_mat(yaw_poses(11, np.linspace(0, 100, 11)))      # 30 fps, 10 deg per frame
        R60 = v.resample_rot(R, 30.0)
        self.assertEqual(R60.shape, (21, 24, 3, 3))
        self.assertAlmostEqual(float(v.a.angle_deg(R60[1, 0])), 5.0, places=3)  # halfway between frame 0 and 1

    def test_cut_motion_key_count(self):
        win = v.prepare_window(np.zeros((300, 24, 3)), np.zeros((300, 3)), 60.0, self.rig)
        text, seg = v.cut_motion(self.rig, self.chain, self.neu, win, 60, 4, PER_F, "vhouse.t", ["t"])
        m = json.loads(text)
        self.assertEqual(m["durationCounts"], 4)
        for t in m["tracks"]:
            self.assertEqual(len(t["keyframes"]), 17)
            self.assertEqual(t["keyframes"][-1]["count"], 4)

    def test_feet_above_floor(self):
        tr = np.zeros((300, 3))
        tr[:, 1] = 0.5 + 0.05 * np.sin(np.arange(300) / 10)        # floating, bobbing source root
        win = v.prepare_window(np.zeros((300, 24, 3)), tr, 60.0, self.rig)
        ix = self.rig.g["index"]
        toes = [ix[v.a.PFX + n] for n in ("LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End")]
        rest_toe = min(self.rig.g["worldP"][i][1] for i in toes)
        P = self.rig.fk(self.rig.retarget(win["G"]), win["hips"])
        low = np.min(np.stack([P[i][:, 1] for i in toes]), axis=0)
        self.assertGreaterEqual(float(low.min() - rest_toe), -0.01 * self.neu.H)

    def test_glitch_repaired(self):
        p = np.zeros((300, 24, 3))
        p[150, 4] = [np.radians(90), 0, 0]                          # one-frame 90 deg snap of the left knee
        win = v.prepare_window(p, np.zeros((300, 3)), 60.0, self.rig)
        G = win["G"]
        step = v.a.angle_deg(np.einsum("nji,njl->nil", G[:-1, 4], G[1:, 4]))
        self.assertLess(float(step.max()), 45.0)

    def test_spin_keys_under_180(self):
        F = 400
        yaw = np.clip((np.arange(F) - 100) / PER_F, 0, 1) * 360.0   # one full turn during count 0..1 from frame 100
        win = v.prepare_window(yaw_poses(F, yaw), np.zeros((F, 3)), 60.0, self.rig)
        text, seg = v.cut_motion(self.rig, self.chain, self.neu, win, 100, 2, PER_F, "vhouse.spin", ["t"])
        self.assertLess(seg["max_step"], 120.0)
        q = v.a.quat_of(v.a.from_euler(seg["E"][:, 0]))             # Hips key rotations
        f = np.einsum("nij,j->ni", v.a.mat_of(q), v.a.FWD)
        turned = np.degrees(np.unwrap(np.arctan2(f[:, 0], f[:, 2])))
        net = float(turned[-1] - turned[0])
        self.assertAlmostEqual(net - 360.0 * round(net / 360.0), 0.0, delta=1.0)   # loops: whole turns only
        self.assertGreater(float(np.max(np.abs(turned - turned[0]))), 300.0)   # the full turn is kept, not cancelled


if __name__ == "__main__":
    unittest.main()
