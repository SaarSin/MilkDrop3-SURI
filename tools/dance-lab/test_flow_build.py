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

    def test_natural_pieces_share_the_boundary_frame(self):
        # the last key of piece n is the first key of piece n + 1 (same source frame) at awkward tempos / phases
        k = fb.piece_keys(4)
        for bpm in (97.3, 111.1, 127.5, 133.0):
            for phase in (0.013, 0.21, 0.377):
                for n in range(12):
                    a = fb.piece_frames(phase, bpm, 30.0, 4, n, k)
                    b = fb.piece_frames(phase, bpm, 30.0, 4, n + 1, k)
                    self.assertEqual(a[-1], b[0], "bpm %s phase %s piece %d" % (bpm, phase, n))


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
        for e in p0["edges"]:
            self.assertEqual(set(e), {"to", "dist", "natural", "join"})


class StillTests(unittest.TestCase):
    def test_still_pieces_dropped(self):
        # a take opening with the dancer standing (energy ~0) and a short pause in the middle
        en = [0.1, 0.2, 30.0, 28.0, 35.0, 3.0, 31.0, 29.0]
        ps, n = fb.drop_still([{"energy_raw": e, "i": i} for i, e in enumerate(en)])
        self.assertEqual(n, 3)
        self.assertEqual([p["i"] for p in ps], [2, 3, 4, 6, 7])

    def test_steady_dance_kept(self):
        ps, n = fb.drop_still([{"energy_raw": e} for e in (10.0, 12.0, 8.0, 11.0)])
        self.assertEqual(n, 0)


class TailTests(unittest.TestCase):
    def _rec(self, n, glitch_deg=0.0):
        k = fb.piece_keys(4)
        out = []
        knee = fb.JOINTS.index("LeftLowerLeg")
        for i in range(n):
            E = np.zeros((len(k), J, 3))
            E[:, knee, 0] = 20.0 * np.sin((i * 4 + k) * 1.3)      # a steady swing, ~3 deg per key
            if i == n - 1 and glitch_deg:
                E[-1, knee, 0] = E[-2, knee, 0] + glitch_deg   # one key at the very end jumps
            out.append({"E": E})
        return out

    def test_glitchy_tail_dropped(self):
        ps, why = fb.drop_glitchy_tail(self._rec(6, glitch_deg=37.0))
        self.assertEqual(len(ps), 5)
        self.assertIn("LeftLowerLeg", why)

    def test_clean_tail_kept(self):
        ps, why = fb.drop_glitchy_tail(self._rec(6))
        self.assertEqual(len(ps), 6)
        self.assertEqual(why, "")


class VelocityTests(unittest.TestCase):
    def test_rotvec_deg(self):
        R = fb.rk.from_euler(np.array([[0.0, 0.0, 0.0], [30.0, 0.0, 0.0], [0.0, -45.0, 0.0]]))
        v = fb.rotvec_deg(R)
        self.assertTrue(np.allclose(v[0], 0.0))
        self.assertAlmostEqual(np.linalg.norm(v[1]), 30.0, places=4)
        self.assertAlmostEqual(np.linalg.norm(v[2]), 45.0, places=4)

    def test_features_velocity(self):
        k = fb.piece_keys(4)
        E, T, A = still(33)
        arm = fb.JOINTS.index("LeftUpperArm")
        E[:, arm, 0] = 10.0 * k            # 10 deg per count: 2.5 deg over the first / last 2 keys (0.25 count)
        f = fb.features(E, T, A, k)
        self.assertAlmostEqual(np.linalg.norm(f["start_w"][arm]), 2.5, places=3)
        self.assertAlmostEqual(np.linalg.norm(f["end_w"][arm]), 2.5, places=3)
        self.assertAlmostEqual(np.linalg.norm(f["end_w"][0]), 0.0, places=6)

    def test_join_distance_sees_direction(self):
        # the same pose at the join, the arm rising in A and falling in B: pose distance 0, join distance > 0
        k = fb.piece_keys(4)
        arm = fb.JOINTS.index("LeftUpperArm")
        E, T, A = still(33)
        Ea, Eb, Ec = E.copy(), E.copy(), E.copy()
        Ea[:, arm, 0] = -40.0 + 10.0 * k   # ends at 0, rising
        Eb[:, arm, 0] = -10.0 * k          # starts at 0, falling
        Ec[:, arm, 0] = 10.0 * k           # starts at 0, rising on
        a, b, c = (fb.features(x, T, A, k) for x in (Ea, Eb, Ec))
        self.assertAlmostEqual(fb.pose_distance(a["end_e"], b["start_e"], fb.JOINT_W), 0.0, places=4)
        self.assertGreater(fb.join_distance(a, b), 2.0)
        self.assertAlmostEqual(fb.join_distance(a, c), 0.0, places=3)
        self.assertAlmostEqual(fb.join_distance(a, b, vel_w=0.0), 0.0, places=4)


if __name__ == "__main__":
    unittest.main()
