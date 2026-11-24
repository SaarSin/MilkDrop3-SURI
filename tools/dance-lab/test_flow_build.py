"""Unit tests for flow_build.py (synthetic arrays only; no FBX). Run:
research-data\\venv\\Scripts\\python.exe -I tools\\dance-lab\\test_flow_build.py"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flow_build as fb  # noqa: E402

J = len(fb.JOINTS)


def still(K):
    return np.zeros((K, J, 3)), np.zeros((K, 3)), np.zeros((K, 2))


class CutTests(unittest.TestCase):
    def test_cut_pieces_whole_only(self):
        p = fb.cut_pieces(200, 0.1, 120.0, 30.0, 4)
        self.assertEqual(len(p), 3)
        self.assertEqual(p[0][0], 3)
        for f0, n in p:
            self.assertEqual(n, 60)
            self.assertLessEqual(f0 + n, 200)

    def test_piece_keys(self):
        k = fb.piece_keys(4)
        self.assertEqual(len(k), 33)
        self.assertEqual(k[0], 0)
        self.assertEqual(k[-1], 4)


class DistanceTests(unittest.TestCase):
    def test_pose_distance_zero_and_yaw(self):
        a = np.zeros((J, 3))
        self.assertAlmostEqual(fb.pose_distance(a, a, fb.JOINT_W), 0.0, places=6)
        b = a.copy()
        b[0, 1] = 90.0   # Hips yaw only
        self.assertAlmostEqual(fb.pose_distance(a, b, fb.JOINT_W, ignore_hips_yaw=True), 0.0, places=4)
        self.assertAlmostEqual(fb.pose_distance(a, b, fb.JOINT_W, ignore_hips_yaw=False), 90.0, places=3)
        c = a.copy()
        arm = fb.JOINTS.index("LeftUpperArm")
        c[arm, 0] = 30.0
        self.assertAlmostEqual(fb.pose_distance(a, c, fb.JOINT_W), 15.0, places=3)


class FeatureTests(unittest.TestCase):
    def test_features_weight_foot(self):
        E, T, A = still(33)
        A[:, 0] = np.linspace(0.0, 0.1, 33)   # left ankle: low at the start, high at the end
        A[:, 1] = 0.05
        f = fb.features(E, T, A, fb.piece_keys(4))
        self.assertEqual(f["foot0"], 0)
        self.assertEqual(f["foot1"], 1)

    def test_features_energy_scales(self):
        k = fb.piece_keys(4)
        E1, T, A = still(33)
        E2 = E1.copy()
        arm = fb.JOINTS.index("RightUpperArm")
        E1[:, arm, 0] = 10.0 * k          # 10 deg per count
        E2[:, arm, 0] = 20.0 * k          # the same move twice as fast
        e1 = fb.features(E1, T, A, k)["energy_raw"]
        e2 = fb.features(E2, T, A, k)["energy_raw"]
        self.assertGreater(e1, 0)
        self.assertAlmostEqual(e2 / e1, 2.0, delta=0.02)

    def test_features_heading(self):
        k = fb.piece_keys(4)
        E, T, A = still(33)
        E[:, 0, 1] = 5.0 * k              # Hips yaw 0 -> 20 deg
        f = fb.features(E, T, A, k)
        self.assertAlmostEqual(f["heading_deg"], 20.0, places=3)
        self.assertAlmostEqual(f["start_e"][0, 1], 0.0, places=6)


if __name__ == "__main__":
    unittest.main()
