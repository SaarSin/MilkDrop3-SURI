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


def piece(slug, index, start=0.0, end=0.0, foot0=0, foot1=0, energy=1.0):
    s = np.zeros((J, 3))
    e = np.zeros((J, 3))
    s[1, 0] = start      # Spine pitch: the pose distance between pieces is |end(A) - start(B)| on the Spine
    e[1, 0] = end
    return {"id": "%s-%02d" % (slug, index), "slug": slug, "index": index, "start_e": s, "end_e": e,
            "hips_y0": 0.0, "hips_y1": 0.0, "foot0": foot0, "foot1": foot1, "heading_deg": 0.0, "energy_raw": energy}


class GraphTests(unittest.TestCase):
    def test_graph_natural_edge_always(self):
        ps = [piece("a", 0, 0, 80), piece("a", 1, -80, 40), piece("a", 2, 160, 0)]
        kept, rep = fb.build_graph(ps, min_out=1)
        ids = {p["id"]: p for p in kept}
        e01 = [e for e in ids["a-00"]["edges"] if e["to"] == "a-01"]
        e12 = [e for e in ids["a-01"]["edges"] if e["to"] == "a-02"]
        self.assertTrue(e01 and e01[0]["natural"] and e01[0]["join"] == 1)
        self.assertTrue(e12 and e12[0]["natural"])

    def test_graph_respects_foot(self):
        ps = [piece("a", 0, 0, 0, foot1=0), piece("b", 0, 0, 0, foot0=1, foot1=1), piece("c", 0, 0, 0, foot0=0)]
        kept, _ = fb.build_graph(ps, min_out=1)
        a = next(p for p in kept if p["id"] == "a-00")
        self.assertNotIn("b-00", [e["to"] for e in a["edges"]])
        self.assertIn("c-00", [e["to"] for e in a["edges"]])

    def test_graph_drops_island(self):
        # x-00 starts on the right foot and nobody ends on it; it is the first piece of its recording: no way in
        ps = [piece("a", 0, 0, 5), piece("a", 1, 5, 0), piece("b", 0, 0, 5), piece("b", 1, 5, 0),
              piece("x", 0, 0, 0, foot0=1, foot1=0)]
        kept, rep = fb.build_graph(ps, min_out=1)
        self.assertNotIn("x-00", [p["id"] for p in kept])
        self.assertIn("x-00", rep["dropped"])
        for p in kept:
            for e in p["edges"]:
                self.assertIn(e["to"], [q["id"] for q in kept])

    def test_graph_join_classes(self):
        ps = [piece("a", i, 10.0 * i, 10.0 * i + 3) for i in range(6)]
        kept, rep = fb.build_graph(ps, min_out=2)
        joins = {e["join"] for p in kept for e in p["edges"]}
        self.assertTrue(joins <= {1, 2})
        for p in kept:
            self.assertGreaterEqual(len(p["edges"]), 1)
            self.assertLessEqual(len(p["edges"]), 12)

    def test_graph_json_shape(self):
        ps = [piece("a", 0, 0, 0, energy=1.0), piece("a", 1, 0, 0, energy=3.0), piece("b", 0, 0, 0, energy=2.0)]
        kept, _ = fb.build_graph(ps, min_out=1)
        g = fb.graph_json(kept, {"house.style": ["a"]}, 4)
        self.assertEqual(g["schemaVersion"], "flow-1")
        self.assertEqual(g["pieceCounts"], 4)
        self.assertEqual(g["styles"], {"house.style": ["a"]})
        en = [p["energy"] for p in g["pieces"]]
        self.assertAlmostEqual(min(en), 0.0)
        self.assertAlmostEqual(max(en), 1.0)
        p0 = g["pieces"][0]
        for k in ("id", "motion", "recording", "index", "energy", "foot0", "foot1", "headingDeg", "edges"):
            self.assertIn(k, p0)
        self.assertEqual(p0["motion"], "flow." + p0["id"])
        self.assertIn("loopDist", p0)   # the seam when the piece repeats: its end against its own start
        for e in p0["edges"]:
            self.assertEqual(set(e), {"to", "dist", "natural", "join"})

    def test_graph_json_loop_dist(self):
        ps = [piece("a", 0, 0, 30), piece("a", 1, 30, 30)]
        kept, _ = fb.build_graph(ps, min_out=1)
        g = fb.graph_json(kept, {}, 4)
        d = {p["id"]: p["loopDist"] for p in g["pieces"]}
        self.assertAlmostEqual(d["a-00"], 30.0, places=1)   # Spine 30 deg at the end, 0 at the start, weight 1
        self.assertAlmostEqual(d["a-01"], 0.0, places=3)


if __name__ == "__main__":
    unittest.main()
