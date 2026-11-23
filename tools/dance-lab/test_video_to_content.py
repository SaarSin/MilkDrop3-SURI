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

    def test_cut_motion_once_keeps_end_pose(self):
        F = 400
        yaw = np.clip((np.arange(F) - 100) / (2 * PER_F), 0, 1) * 90.0   # a quarter turn across the 2-count cut
        win = v.prepare_window(yaw_poses(F, yaw), np.zeros((F, 3)), 60.0, self.rig)
        text, seg = v.cut_motion(self.rig, self.chain, self.neu, win, 100, 2, PER_F, "vhouse.q", ["t"], loop=False)
        m = json.loads(text)
        self.assertFalse(m["loop"])
        q = v.a.quat_of(v.a.from_euler(seg["E"][[0, -1], 0]))             # Hips first and last key
        turn = float(v.a.angle_deg(v.a.mat_of(q[0]).T @ v.a.mat_of(q[1])))
        self.assertAlmostEqual(turn, 90.0, delta=3.0)

    def feet_xz(self, Wk, T):
        """Ankle world positions (keys, 2 legs, 3) of key globals Wk (CANON order) and Hips translationH T."""
        out = []
        for L in v.leg_chains(self.neu, self.chain):
            hp = self.neu.worldP[self.chain.bone[0]] + T * self.neu.H
            pu = hp + np.einsum("kij,j->ki", Wk[:, 0], L["tu"])
            pk = pu + np.einsum("kij,j->ki", Wk[:, L["cu"]], L["tl"])
            out.append(pk + np.einsum("kij,j->ki", Wk[:, L["cl"]], L["tf"]))
        return np.stack(out, 1)

    def test_pin_feet_stops_sliding(self):
        # neutral globals at every key, hips swaying sideways 0.05 H: with straight legs both feet slide with the hips
        N = 17
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        T = np.zeros((N, 3))
        T[:, 0] = 0.05 * np.sin(np.linspace(0, 2 * np.pi, N))
        before = self.feet_xz(Wk, T)
        self.assertGreater(float(np.ptp(before[:, 0, 0])) / self.neu.H, 0.09)        # it slides
        W2, T2, stats = v.pin_feet(Wk, T, self.neu, self.chain)
        after = self.feet_xz(W2, T2)
        np.testing.assert_allclose(T2[:, [0, 2]], T[:, [0, 2]])                      # hips only drop
        self.assertTrue((T2[:, 1] <= T[:, 1] + 1e-12).all())
        for leg in range(2):
            self.assertLess(float(np.ptp(after[:, leg, 0])) / self.neu.H, 0.002)    # planted: still
            self.assertLess(float(np.ptp(after[:, leg, 2])) / self.neu.H, 0.002)
        np.testing.assert_allclose(W2[:, 0], Wk[:, 0])                               # hips untouched
        self.assertLess(stats["ik_err"], 0.002)

    def test_pin_feet_off_keeps_a_drag(self):
        # a drag/slide step: the foot moves along the floor on purpose; pin=False leaves the path as captured
        N = 17
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        T = np.zeros((N, 3)); T[:, 0] = 0.05 * np.sin(np.linspace(0, 2 * np.pi, N))
        before = self.feet_xz(Wk, T)
        W2, T2, _ = v.pin_feet(Wk, T, self.neu, self.chain, pin=False)
        after = self.feet_xz(W2, T2)
        np.testing.assert_allclose(after[:, :, [0, 2]], before[:, :, [0, 2]], atol=1e-6 * self.neu.H)

    def test_pin_feet_keeps_a_lifted_foot(self):
        # the left foot lifted for the middle keys (knee raised by rotating the thigh forward): the lift is kept
        N = 17
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        cu = [c for c, _ in v.a.CANON].index("LeftUpperLeg")
        for k in range(5, 12):
            Wk[k, cu] = v.a.axis_angle_to_mat(np.array([-np.radians(70), 0, 0])) @ Wk[k, cu]
        T = np.zeros((N, 3))
        before = self.feet_xz(Wk, T)
        W2, T2, _ = v.pin_feet(Wk, T, self.neu, self.chain)
        after = self.feet_xz(W2, T2)
        lift = lambda P: float((P[:, 0, 1].max() - P[:, 0, 1].min()) / self.neu.H)
        self.assertAlmostEqual(lift(after), lift(before), delta=0.01)


    def test_pin_feet_leaves_a_still_leg_alone(self):
        # both knees bent 10 deg (thigh forward, shin back), nothing moves: no sliding to fix, so the IK must return
        # the captured leg bones unchanged (a hard knee-direction switch would rebuild them)
        N = 9
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        names = [c for c, _ in v.a.CANON]
        for up, lo in (("LeftUpperLeg", "LeftLowerLeg"), ("RightUpperLeg", "RightLowerLeg")):
            cu, cl = names.index(up), names.index(lo)
            Wk[:, cu] = v.a.axis_angle_to_mat(np.array([-np.radians(5), 0, 0])) @ Wk[:, cu]
            Wk[:, cl] = v.a.axis_angle_to_mat(np.array([np.radians(5), 0, 0])) @ Wk[:, cl]
        W2, _, _ = v.pin_feet(Wk, np.zeros((N, 3)), self.neu, self.chain)
        err = v.a.angle_deg(np.einsum("nkji,nkjl->nkil", W2, Wk))
        self.assertLess(float(err.max()), 0.1)

    def test_pin_feet_keeps_feet_above_the_floor(self):
        # hips 0.03 H low with straight legs: both ankles would sink 0.03 H below the floor; the knees bend instead
        N = 9
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        T = np.zeros((N, 3)); T[:, 1] = -0.03
        before = self.feet_xz(Wk, T)
        names = [c for c, _ in v.a.CANON]
        floor = min(self.neu.worldP[self.chain.bone[names.index(f)]][1] for f in ("LeftFoot", "RightFoot"))
        self.assertLess(float(before[:, :, 1].min() - floor) / self.neu.H, -0.02)     # sinks
        W2, T2, _ = v.pin_feet(Wk, T, self.neu, self.chain)
        after = self.feet_xz(W2, T2)
        self.assertGreater(float(after[:, :, 1].min() - floor) / self.neu.H, -0.001)  # on the floor, not in it

    def test_pin_feet_keeps_toes_above_the_floor(self):
        # the left foot pitched 40 deg toes-down with the ankle at its neutral height: the toe tip goes into the floor;
        # the ankle is raised until the lowest toe point is on the floor
        N = 5
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        cf = [c for c, _ in v.a.CANON].index("LeftFoot")
        Wk[:, cf] = v.a.axis_angle_to_mat(np.array([np.radians(40), 0, 0])) @ Wk[:, cf]
        T = np.zeros((N, 3))
        floor = v.foot_floor(self.neu, self.rig)
        before = v.foot_points(Wk, T, self.neu, self.chain, self.rig)
        self.assertLess(float(before[:, 0, 1:, 1].min() - floor) / self.neu.H, -0.01)    # the toe sinks
        W2, T2, _ = v.pin_feet(Wk, T, self.neu, self.chain, rig=self.rig)
        after = v.foot_points(W2, T2, self.neu, self.chain, self.rig)
        self.assertGreater(float(after[..., 1].min() - floor) / self.neu.H, -0.001)

    def test_shared_stance_at_both_ends(self):
        # a step that ends turned 35 deg, with the hips shifted and the left knee raised in the middle
        N = 17
        cs = np.arange(N) * 0.25                                         # a 4-count step
        Wk = np.broadcast_to(np.stack([self.neu.worldR[b] for b in self.chain.bone]), (N, len(v.a.CANON), 3, 3)).copy()
        for k in range(N):
            Wk[k] = v.a.rot_y(np.radians(35.0 * k / (N - 1))) @ Wk[k]   # the whole body turns
        T = np.zeros((N, 3)); T[:, 0] = 0.04; T[:, 1] = 0.03
        W2, T2, _ = v.pin_feet(Wk, T, self.neu, self.chain, cs=cs, stance_counts=0.5)
        hb = self.chain.bone[0]
        for k in (0, N - 1):
            self.assertLess(float(v.a.angle_deg(W2[k, 0].T @ self.neu.worldR[hb])), 0.5)   # pelvis neutral, front
            np.testing.assert_allclose(T2[k, [0, 2]], 0.0, atol=1e-9)                      # hips centred
        # the same height at both ends (shared); the near-straight neutral legs exceed REACH, so a ~1 cm knee bend
        self.assertAlmostEqual(float(T2[0, 1]), float(T2[-1, 1]), places=6)
        self.assertGreater(float(T2[0, 1]), -0.01)
        feet = self.feet_xz(W2, T2)
        nf = [self.neu.worldP[self.chain.bone[[c for c, _ in v.a.CANON].index(f)]] for f in ("LeftFoot", "RightFoot")]
        for k in (0, N - 1):
            for leg in range(2):
                self.assertLess(float(np.linalg.norm(feet[k, leg] - nf[leg])) / self.neu.H, 0.003)  # neutral spot
        mid = N // 2                                                      # the middle keeps the capture
        self.assertLess(float(v.a.angle_deg(W2[mid, 0].T @ Wk[mid, 0])), 0.5)
        np.testing.assert_allclose(T2[mid, 0], 0.04)
        np.testing.assert_allclose(W2[:, 3:6], Wk[:, 3:6])               # neck, head, shoulder untouched

    def lowest_foot_point(self, seg):
        """Lowest of both feet's ankle and toe points over the keys of a cut motion, minus the rest toe height (H)."""
        Gk, _ = self.chain.compose(v.a.quat_of(v.a.from_euler(seg["E"])))
        pts = v.foot_points(Gk, seg["T"], self.neu, self.chain, self.rig)
        return float(pts[..., 1].min() - v.foot_floor(self.neu, self.rig)) / self.neu.H

    def test_cut_motion_puts_each_step_on_the_floor(self):
        # one section: feet on the floor for the first 200 frames, then the whole body 0.1 H higher (as GVHMR's root
        # drifts): the section's 5th-percentile anchor keeps the first part down; a step cut from the second part must
        # still stand on the floor
        F = 400
        tr = np.zeros((F, 3)); tr[200:, 1] = 0.1 * 1.75
        win = v.prepare_window(np.zeros((F, 24, 3)), tr, 60.0, self.rig)
        _, seg = v.cut_motion(self.rig, self.chain, self.neu, win, 260, 2, PER_F, "vhouse.f", ["t"], loop=False)
        self.assertAlmostEqual(self.lowest_foot_point(seg), 0.0, delta=0.006)

    def test_peak_joint_speed_of_a_spin(self):
        F = 400
        # evenly spaced keys, Hips yaw +45 deg per 0.25 count over a 2-count loop (two full turns): the cubic is
        # exactly linear, 180 deg per count = 372 deg/s at 124 BPM
        cs = np.arange(9) * 0.25
        E = np.zeros((9, len(v.a.CANON), 3))
        E[:, 0, 1] = (np.arange(9) * 45.0 + 180.0) % 360.0 - 180.0
        seg = {"cs": cs, "E": E}
        self.assertAlmostEqual(v.peak_joint_speed(self.chain, seg, 124.0), 372.0, delta=0.02 * 372)   # normalized-cubic speed ripple

    def test_peak_joint_speed_once_ignores_the_wrap(self):
        # a non-looping motion turning 90 deg over 2 counts (45 deg per count = 93 deg/s at 124 BPM): the jump from
        # the last key back to the first must not count (the engine clamps a non-looping curve's ends)
        cs = np.arange(9) * 0.25
        E = np.zeros((9, len(v.a.CANON), 3))
        E[:, 0, 1] = np.arange(9) * 11.25
        seg = {"cs": cs, "E": E, "loop": False}
        peak = v.peak_joint_speed(self.chain, seg, 124.0)
        self.assertGreater(peak, 0.97 * 93)
        self.assertLess(peak, 1.25 * 93)      # clamped ends: the end segments run up to ~1.17x (half tangent)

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


class BeatTests(unittest.TestCase):
    def test_beat_grid_click_track(self):
        sr, bpm = 11025, 124.0
        x = np.zeros(sr * 12)
        rng = np.random.default_rng(3)
        for t in np.arange(0.3, 11.5, 60.0 / bpm):                  # kick-like 60 Hz bursts on every beat
            i = int(t * sr)
            n = np.arange(int(0.08 * sr))
            x[i:i + len(n)] += np.sin(2 * np.pi * 60 * n / sr) * np.exp(-n / (0.02 * sr))
        x += 0.01 * rng.normal(size=len(x))
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "a.raw")
            (x / np.abs(x).max() * 20000).astype(np.int16).tofile(p)
            beats = v.beat_grid(p, sr, 124.0)
        sp = np.diff(beats)
        self.assertAlmostEqual(float(np.median(sp)), 60.0 / bpm, delta=0.005)
        self.assertAlmostEqual(float(beats[0] % (60.0 / bpm)), 0.3 % (60.0 / bpm), delta=0.03)

    def test_find_count1_folds_dance_block(self):
        rng = np.random.default_rng(5)
        speed = 60 + 10 * rng.random(70)          # rest: slow joints
        for s in (21, 37, 53):                    # 8 dancing beats every 16, starting on beat 21 (phase 5)
            speed[s:s + 8] = 180 + 20 * rng.random(8)
        speed[:6] = 250                           # walking back to the spot at the start: ignored
        self.assertEqual(v.find_count1(speed, skip=8), 5)

    def test_consensus_skips_the_outlier_rep(self):
        R0 = v.a.axis_angle_to_mat(yaw_poses(30, np.linspace(0, 40, 30)))[:, :22]
        reps = [R0, R0 @ v.a.rot_y(np.radians(3)), R0 @ v.a.rot_y(np.radians(-2)),
                R0 @ v.a.rot_y(np.radians(70))]                         # rep 3 has a capture glitch
        self.assertIn(v.consensus_index(reps), (0, 1, 2))
        self.assertEqual(v.consensus_index(reps[:3]), 0)                # the middle one of three

    def test_close_pins_returns_the_foot_home(self):
        pins = [np.array([0.0, 0.0, 0.0]), np.array([0.3, 0.0, 0.0]), np.array([0.6, 0.0, 0.2])]   # walks away
        out = v.close_pins(pins)
        np.testing.assert_allclose(out[0], pins[0])                  # starts where it started
        np.testing.assert_allclose(out[-1], pins[0])                 # ends there too: no slide on restart
        np.testing.assert_allclose(out[1], pins[1] - 0.5 * (pins[2] - pins[0]))   # the travel spread over the lifts
        self.assertEqual(len(v.close_pins(pins[:1])), 1)             # a foot planted once: unchanged

    def test_ground_contact_grounds_low_keys_and_keeps_a_hop(self):
        low = np.array([0.03, 0.05, 0.07, 0.04, 0.15, 0.16, 0.05, 0.0])     # lowest foot point per key (H)
        corr = v.ground_contact(low, band=0.08)
        out = low + corr
        for k in (0, 1, 2, 3, 6, 7):
            self.assertAlmostEqual(float(out[k]), 0.0, delta=0.012)        # in contact: on the floor (smoothed)
        self.assertGreater(float(out[4]), 0.08)                            # a hop keeps its height
        self.assertGreater(float(out[5]), 0.08)
        self.assertTrue((out > -0.012).all())                              # never pushed into the floor

    def test_snap_count1(self):
        beats = [0.5, 0.984, 1.468, 1.952]
        self.assertEqual(v.snap_count1(1.37, beats), 1.468)
        self.assertEqual(v.snap_count1(0.6, beats), 0.5)


class TempoTests(unittest.TestCase):
    def test_tempo_peak_half_limit(self):
        self.assertEqual(v.tempo_range(360.0, True)[:3], (110, 124, 140))

    def test_tempo_peak_over_limit(self):
        mn, sw, mx, flag = v.tempo_range(900.0, True)
        self.assertEqual((mn, sw, mx), (99, 99, 99))
        self.assertTrue(flag)

    def test_tempo_single_time_floor(self):
        self.assertEqual(v.tempo_range(360.0, False)[0], 100)

    def test_tags_written(self):
        tags = v.tempo_tags(697.0, True)
        self.assertIn("bpm-110-128", tags)
        self.assertIn("bpm-sweet-124", tags)

    def test_step_tags_mark_captured(self):
        tags = v.step_tags("vhouse", "hurdle", 591.0, False)
        self.assertEqual(tags[:4], ["vhouse", "house", "captured", "hurdle"])
        self.assertIn("bpm-100-140", tags)
        for t in tags:
            self.assertRegex(t, r"^[a-z0-9-]{1,32}$")

    def test_tags_match_engine_rule(self):
        import re
        for peak, dt in ((697.0, True), (900.0, True), (300.0, False)):
            for t in v.tempo_tags(peak, dt):
                self.assertRegex(t, r"^[a-z0-9-]{1,32}$")   # content.cpp tag rule


class PhraseTests(unittest.TestCase):
    STEPS = [("happy-feet", 4), ("hurdle", 2), ("pas-de-bourree", 2), ("heel-stomp", 2), ("pow", 2),
             ("bicycle-kick", 2), ("loose-legs", 4), ("grapevine", 2), ("roger-rabbit", 4), ("hop-hop-drag", 4)]

    def test_write_needs_every_step(self):
        # the style, its pool and the catalogue are rebuilt from one run: a partial run (--only, or a section without
        # count 1) would silently drop the other steps
        with self.assertRaises(ValueError):
            v.check_write_scope(["happy-feet"], ["happy-feet", "hurdle"])
        v.check_write_scope(["happy-feet", "hurdle"], ["hurdle", "happy-feet"])   # all of them: fine

    def check_phrase(self, p):
        """Engine limits (phrase.schema.json): 1-4 layers, lengthCounts in 4/8/16/32, primaries back to back."""
        self.assertIn(p["lengthCounts"], (4, 8, 16, 32))
        self.assertLessEqual(len(p["layers"]), 4)
        ends = 0
        for l in p["layers"]:
            self.assertEqual(l["start"], ends)
            self.assertEqual(l["role"], "primary")
            ends = l["end"]
        self.assertEqual(ends, p["lengthCounts"])

    def test_practice_phrase_one_layer_per_pass(self):
        p = json.loads(v.practice_phrase_json("hurdle", 2))
        self.check_phrase(p)
        self.assertEqual(p["lengthCounts"], 8)
        self.assertEqual([(l["start"], l["end"]) for l in p["layers"]], [(0, 2), (2, 4), (4, 6), (6, 8)])
        self.assertEqual({l["motion"] for l in p["layers"]}, {"vhouse.hurdle"})

    def test_practice_phrase_four_count_step(self):
        p = json.loads(v.practice_phrase_json("loose-legs", 4))
        self.check_phrase(p)
        self.assertEqual([(l["start"], l["end"]) for l in p["layers"]], [(0, 4), (4, 8)])

    def test_showcase_covers_all_steps(self):
        ps = [json.loads(t) for t in v.showcase_phrases_json(self.STEPS)]
        used = [l["motion"] for p in ps for l in p["layers"]]
        self.assertEqual(sorted(used), sorted("vhouse." + s for s, _ in self.STEPS))   # each step exactly once

    def test_showcase_phrases_within_engine_limits(self):
        ps = [json.loads(t) for t in v.showcase_phrases_json(self.STEPS)]
        for p in ps:
            self.check_phrase(p)
            for l in p["layers"]:
                counts = dict(self.STEPS)[l["motion"].split(".", 1)[1]]
                self.assertEqual(l["end"] - l["start"], counts)        # one pass, no hold
        self.assertEqual(len({p["id"] for p in ps}), len(ps))


if __name__ == "__main__":
    unittest.main()
