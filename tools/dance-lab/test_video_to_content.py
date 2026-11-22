"""Tests for video_to_content.py (run: python -I tools/dance-lab/test_video_to_content.py)."""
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


if __name__ == "__main__":
    unittest.main()
