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


def cut_motion(rig, chain, neu, win, f0, counts, per_f, mid, tags, loop=True, stance_counts=0.0, pin=True):
    """One track motion of `counts` counts starting at frame f0 -> (motion JSON text, segment dict).
    loop=True: build_segment's closed loop (end-vs-start mismatch spread over the motion).
    loop=False: the step as danced, played once per layer: keys solved from the raw targets (no yaw ramp, no
    closure), hips height not closed; "loop": false (the engine clamps the curve ends and holds the last key).
    build_segment/motion_json read the module-global SEG, so it is set to `counts` for the call."""
    old = a.SEG
    a.SEG = counts
    try:
        seg = a.build_segment(rig, chain, neu, win["G"], win["hips"], int(f0), per_f, "segment")
        if not loop:
            ff = np.round(f0 + seg["cs"] * per_f).astype(int)
            fwd = win["G"][int(f0), 0] @ a.FWD
            Ry = a.rot_y(-np.arctan2(fwd[0], fwd[2]))
            hk = (Ry @ (win["hips"][ff] - win["hips"][ff[0]]).T).T
            T = np.zeros((len(ff), 3))
            for ax in (0, 2):
                tr = hk[:, ax] - (hk[-1, ax] - hk[0, ax]) * seg["cs"] / counts
                T[:, ax] = (tr - tr.mean()) / neu.H
            T[:, 1] = (win["hips"][ff, 1] - neu.worldP[chain.bone[0]][1]) / neu.H
            # the floor per key: the section's anchor (prepare_window) drifts with GVHMR's root height, also within
            # a step; every key whose lowest foot point (ankle, toes, heel) is near the floor is put on it, hops keep
            # their height (ground_contact)
            pts = foot_points(seg["Wk_raw"], T, neu, chain, rig)
            low = (pts[..., 1].min(axis=(1, 2)) - foot_floor(neu, rig)) / neu.H
            T[:, 1] += ground_contact(low - low.min()) - low.min() + CONTACT_LIFT   # margin: the cubic dips between keys
            T = np.clip(T, -a.MAX_H, a.MAX_H)
            Wfix, T, feet = pin_feet(seg["Wk_raw"], T, neu, chain, cs=seg["cs"], stance_counts=stance_counts, rig=rig,
                                     pin=pin)
            _, E, _ = chain.solve(Wfix)
            seg = dict(seg, E=E, T=np.round(np.clip(T, -a.MAX_H, a.MAX_H), 4), loop=False, feet=feet)
        text = a.motion_json(mid, tags, seg["E"], seg["T"], seg["cs"])
        if not loop:
            text = text.replace('"loop": true', '"loop": false', 1)
    finally:
        a.SEG = old
    return text, seg


# ---------------------------------------------------------------- feet (no sliding on planted feet)
LEGS = [("LeftUpperLeg", "LeftLowerLeg", "LeftFoot"), ("RightUpperLeg", "RightLowerLeg", "RightFoot")]
STANCE_COUNTS = 0.5  # a step fades its lower body into the shared stance within this many counts of each end
PLANT_LIFT = 0.02    # a foot (ankle) less than this above its neutral (floor) height, in H, is planted
KNEE_STRAIGHT = (3.0, 10.0)   # deg: knee bend where the knee side blends from the thigh's forward axis (nearly
                              # straight: the captured knee direction is undefined) to the captured knee
FLOOR_MARGIN = 0.002 # in H: ankle targets stay this far above the neutral ankle height
REACH = 0.98         # of the full leg length: where a leg cannot reach its target the hips drop (knee slightly bent)


def leg_chains(neu, chain):
    """Per leg: canonical indices of thigh/shin and the neutral offsets hips->hip joint->knee->ankle in the parent
    bone's frame, bone lengths, the neutral knee relation and the thigh's forward axis."""
    names = [c for c, _ in a.CANON]
    hb = chain.bone[0]
    out = []
    for up, lo, ft in LEGS:
        cu, cl, cf = names.index(up), names.index(lo), names.index(ft)
        bu, bl, bf = chain.bone[cu], chain.bone[cl], chain.bone[cf]
        tl = neu.worldR[bu].T @ (neu.worldP[bl] - neu.worldP[bu])
        tf = neu.worldR[bl].T @ (neu.worldP[bf] - neu.worldP[bl])
        out.append(dict(cu=cu, cl=cl, tu=neu.worldR[hb].T @ (neu.worldP[bu] - neu.worldP[hb]), tl=tl, tf=tf,
                        a=float(np.linalg.norm(tl)), b=float(np.linalg.norm(tf)),
                        knee_n=neu.worldR[bu].T @ neu.worldR[bl], fwd=neu.worldR[bu].T @ a.FWD))
    return out


TOES = {"LeftFoot": ("LeftToeBase", "LeftToe_End"), "RightFoot": ("RightToeBase", "RightToe_End")}


def foot_floor(neu, rig):
    """The floor: the lowest foot point (ankle or toe) of the engine's neutral pose N - what the engine and its
    TestLibrary_CapturedSane measure feet against."""
    ix = rig.g["index"]
    names = [a.PFX + f for f in TOES] + [a.PFX + t for pair in TOES.values() for t in pair]
    return min(neu.worldP[ix[n]][1] for n in names)


def foot_offsets(neu, rig, chain, ft):
    """Contact points of a foot in its own frame (from the neutral pose): toe base, toe end and the heel - a point
    directly below the ankle at the neutral floor (the rig has no heel bone; standing on the heel, toes up, the ankle
    is ~5 cm above the floor while the heel touches it)."""
    ix = rig.g["index"]
    names = [c for c, _ in a.CANON]
    bf = chain.bone[names.index(ft)]
    ankle = neu.worldP[bf]
    toes = [neu.worldP[ix[a.PFX + t]] for t in TOES[ft]]
    floor = min(min(t[1] for t in toes), ankle[1])
    heel = np.array([ankle[0], floor, ankle[2]])
    return [neu.worldR[bf].T @ (q - ankle) for q in toes + [heel]]


def foot_points(Gk, T, neu, chain, rig):
    """World positions (N, 2 legs, 4 points: ankle, toe base, toe end, heel, 3) of key globals Gk (CANON order) and
    Hips translationH T. The toes and heel ride rigidly on the foot (foot_offsets)."""
    ix = rig.g["index"]
    names = [c for c, _ in a.CANON]
    hp = neu.worldP[chain.bone[0]] + np.asarray(T) * neu.H
    out = []
    for L, (_, _, ft) in zip(leg_chains(neu, chain), LEGS):
        bf = chain.bone[names.index(ft)]
        cf = names.index(ft)
        pu = hp + np.einsum("kij,j->ki", Gk[:, 0], L["tu"])
        pk = pu + np.einsum("kij,j->ki", Gk[:, L["cu"]], L["tl"])
        ank = pk + np.einsum("kij,j->ki", Gk[:, L["cl"]], L["tf"])
        pts = [ank]
        for off in foot_offsets(neu, rig, chain, ft):
            pts.append(ank + np.einsum("kij,j->ki", Gk[:, cf], off))
        out.append(np.stack(pts, 1))
    return np.stack(out, 1)


CONTACT_BAND = 0.05  # in H: a key whose lowest foot point is under this is in contact with the floor
CONTACT_LIFT = 0.004 # in H (7 mm): contact keys sit this far above the floor; fast steps dip below it between keys


def ground_contact(low, band=CONTACT_BAND):
    """Per-key vertical correction (H) from the lowest foot point per key (H above the floor): a key in contact
    (low < band) is put on the floor; a key above the band (a hop, both feet up) keeps its height above the contact
    baseline (its correction is interpolated between the neighbouring contact keys). GVHMR's root height drifts
    within a step (happy feet hovered 3-7 cm with one key on the floor); this grounds the step without flattening
    jumps. With no contact key at all the step is only shifted so its lowest key touches the floor."""
    low = np.asarray(low, dtype=np.float64)
    k = np.arange(len(low))
    contact = low < band
    if not contact.any():
        return np.full(len(low), -low.min())
    return np.interp(k, k[contact], -low[contact])


def _runs(mask):
    """[(start, length)] of the True runs of a (non-cyclic) boolean array."""
    runs, k, n = [], 0, len(mask)
    while k < n:
        if mask[k]:
            ln = 1
            while k + ln < n and mask[k + ln]:
                ln += 1
            runs.append((k, ln))
            k += ln
        else:
            k += 1
    return runs


def close_pins(pins):
    """A foot's planted points in order -> the same points with its net travel (last - first) spread over the lifts
    between them, so the foot ends where it started: a step played again (the next layer) does not slide the feet
    back. The i-th point moves by -(last - first) * i / (n - 1)."""
    if len(pins) < 2:
        return [p.copy() for p in pins]
    d = pins[-1] - pins[0]
    n = len(pins) - 1
    return [p - d * i / n for i, p in enumerate(pins)]


def pin_feet(Wk, T, neu, chain, cs=None, stance_counts=0.0, rig=None, pin=True):
    """A planted foot holds still (spec V1's sliding rule), everything else is kept: on the key globals Wk (N,J,3,3,
    CANON order) and Hips translationH T (N,3) of a non-looping step. Per leg the ankle's planted runs (lift <
    PLANT_LIFT above the step's lowest ankle height) are pinned to their mean point; between two pins the lifted
    foot keeps its own path plus a correction fading from one pin's offset to the next. Two-bone IK (thigh, shin)
    reaches the targets: the knee along the thigh's forward axis, the shin with no twist of its own (a hinge).
    The hips drop (Hips translationH y) only where a leg cannot reach (REACH of its length); their rotation and the
    upper body are not changed. Returns (Wk, T, stats).
    With cs (key counts) and stance_counts > 0 the lower body fades into a shared stance within stance_counts of both
    ends - pelvis neutral (facing front), hips centred, feet on their neutral spots - so any two steps meet in the
    same stance and a layer switch between them does not slide the feet. The upper body is not changed."""
    do_pin = bool(pin)                        # (the planted-run loop below reuses the name "pin")
    H = neu.H
    Wk = Wk.copy()
    T = np.array(T, dtype=np.float64)
    N = len(Wk)
    hb = chain.bone[0]
    ws = np.zeros(N)
    if cs is not None and stance_counts > 0:
        cs = np.asarray(cs, dtype=np.float64)
        edge = np.minimum(cs - cs[0], cs[-1] - cs)
        ws = 1.0 - a.smoothstep(np.clip(edge / stance_counts, 0.0, 1.0))
        qn = a.quat_of(neu.worldR[hb])
        for k in range(N):
            if ws[k] > 0:
                Wk[k, 0] = a.mat_of(a.slerp_q(a.quat_of(Wk[k, 0]), qn, ws[k]))
        T *= (1.0 - ws)[:, None]
    names = [c for c, _ in a.CANON]
    nfeet = [neu.worldP[chain.bone[names.index(f)]] for _, _, f in LEGS]
    hp = neu.worldP[hb] + T * H
    err = 0.0
    slide_before = 0.0
    legs = leg_chains(neu, chain)
    targets = []
    for L in legs:
        pu = hp + np.einsum("kij,j->ki", Wk[:, 0], L["tu"])
        pk = pu + np.einsum("kij,j->ki", Wk[:, L["cu"]], L["tl"])
        P = pk + np.einsum("kij,j->ki", Wk[:, L["cl"]], L["tf"])
        planted = (P[:, 1] - nfeet[len(targets)][1]) / H < PLANT_LIFT     # from the floor, not the step minimum
        if not do_pin:                        # a drag/slide step: the floor-level foot path is the move itself
            planted[:] = False
        tgt = P.copy()
        pins = _runs(planted)
        points = []
        for s0, ln in pins:
            points.append(P[s0:s0 + ln].mean(0))
            slide_before = max(slide_before, float(np.ptp(P[s0:s0 + ln, [0, 2]], axis=0).max() / H))
        # a step that returns to a shared stance also returns each foot home (close_pins); otherwise the planted
        # points stay where they were captured (a step may end crossed, as loose legs does)
        for (s0, ln), pin in zip(pins, close_pins(points) if stance_counts > 0 else points):
            tgt[s0:s0 + ln] = pin
        for s0, ln in _runs(~planted):           # lifted runs: own path + a fading correction between the pins
            prev = [(ps, pl) for ps, pl in pins if ps + pl == s0]
            nxt = [(ps, pl) for ps, pl in pins if ps == s0 + ln]
            d0 = tgt[s0 - 1] - P[s0 - 1] if prev else None
            d1 = tgt[s0 + ln] - P[s0 + ln] if nxt else None
            for i in range(ln):
                w = a.smoothstep((i + 1) / (ln + 1))
                if d0 is not None and d1 is not None:
                    d = d0 * (1 - w) + d1 * w
                else:
                    d = d0 if d0 is not None else (d1 if d1 is not None else np.zeros(3))
                tgt[s0 + i] = P[s0 + i] + d
        nf = nfeet[len(targets)]
        tgt = tgt * (1.0 - ws)[:, None] + nf[None, :] * ws[:, None]      # the shared stance at the ends
        # no ankle or toe below the floor (a margin for the cubic between keys and the composer's smoothing)
        floor = foot_floor(neu, rig) if rig is not None else min(p[1] for p in nfeet)
        tgt[:, 1] = np.maximum(tgt[:, 1], floor + FLOOR_MARGIN * H)
        if rig is not None:                   # the toes too: the foot keeps its orientation, so the ankle rises
            ix = rig.g["index"]
            ft = LEGS[len(targets)][2]
            bf, cf = chain.bone[names.index(ft)], names.index(ft)
            offs = foot_offsets(neu, rig, chain, ft)
            low = np.min(np.stack([np.einsum("kij,j->ki", Wk[:, cf], o)[:, 1] for o in offs]), axis=0)
            tgt[:, 1] = np.maximum(tgt[:, 1], floor + FLOOR_MARGIN * H - low)
        targets.append((tgt, pk, P, pu))
    drop = np.zeros(N)
    for L, (tgt, pk, P, pu0) in zip(legs, targets):
        pu = hp + np.einsum("kij,j->ki", Wk[:, 0], L["tu"])
        for k in range(N):
            dv = tgt[k] - pu[k]
            # never more bend than the capture had: the margin only applies to a leg the target stretches further
            reach = max(REACH * (L["a"] + L["b"]), min(float(np.linalg.norm(P[k] - pu0[k])), L["a"] + L["b"] - 1e-6))
            h2 = dv[0] ** 2 + dv[2] ** 2
            if np.linalg.norm(dv) > reach and h2 < reach ** 2:
                drop[k] = max(drop[k], pu[k][1] - (tgt[k][1] + np.sqrt(reach ** 2 - h2)))
    T[:, 1] -= drop / H
    hp = neu.worldP[chain.bone[0]] + T * H
    for L, (tgt, pk, P, pu0) in zip(legs, targets):
        pu = hp + np.einsum("kij,j->ki", Wk[:, 0], L["tu"])
        for k in range(N):
            Gu, Gl = Wk[k, L["cu"]], Wk[k, L["cl"]]
            if np.linalg.norm(pu[k] - pu0[k]) < 1e-9 and np.linalg.norm(tgt[k] - P[k]) < 1e-9:
                continue                      # nothing to fix: the captured leg stays exactly as it was
            dv = tgt[k] - pu[k]
            d = float(np.clip(np.linalg.norm(dv), abs(L["a"] - L["b"]) + 1e-6, L["a"] + L["b"] - 1e-6))
            u = dv / np.linalg.norm(dv)
            x = (L["a"] ** 2 - L["b"] ** 2 + d * d) / (2 * d)
            r = np.sqrt(max(L["a"] ** 2 - x * x, 0.0))
            # the knee's side: the captured knee, blended to the thigh's forward axis only when the leg is nearly
            # straight (KNEE_STRAIGHT), where the captured knee direction is undefined and flips
            cap = pk[k] - pu[k]
            ank = pk[k] + Gl @ L["tf"]
            bend = np.degrees(np.arccos(np.clip(np.dot(cap / np.linalg.norm(cap), (ank - pk[k]) / L["b"]), -1, 1)))
            wk = a.smoothstep(np.clip((bend - KNEE_STRAIGHT[0]) / (KNEE_STRAIGHT[1] - KNEE_STRAIGHT[0]), 0.0, 1.0))
            fw = Gu @ L["fwd"]
            v = wk * cap / np.linalg.norm(cap) + (1.0 - wk) * fw / np.linalg.norm(fw)
            perp = v - np.dot(v, u) * u
            if np.linalg.norm(perp) < 1e-6:
                perp = Gu @ L["fwd"] - np.dot(Gu @ L["fwd"], u) * u
            perp /= np.linalg.norm(perp)
            knee = pu[k] + x * u + r * perp
            # the smallest rotations that carry the captured thigh and shin onto the solved knee and ankle: the
            # captured bone orientations (twist included) are kept as far as the target allows
            Gu2 = a.rot_between(Gu @ L["tl"], knee - pu[k]) @ Gu
            Gl1 = Gu2 @ (Gu.T @ Gl)
            Wk[k, L["cu"]] = Gu2
            Wk[k, L["cl"]] = a.rot_between(Gl1 @ L["tf"], pu[k] + u * d - knee) @ Gl1
            # the foot keeps its world orientation (its global is unchanged in Wk)
            reached = pu[k] + Wk[k, L["cu"]] @ L["tl"] + Wk[k, L["cl"]] @ L["tf"]
            err = max(err, float(np.linalg.norm(reached - tgt[k]) / H))
    return Wk, T, dict(ik_err=err, slide_before=slide_before, hips_drop=float(drop.max() / H))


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


def consensus_index(reps):
    """Index of the repetition closest to all the others: mean joint angle (deg) to every other rep, over the frames
    they share. reps: list of (frames, joints, 3, 3) rotation arrays. A rep with a capture glitch is far from the rest."""
    n = min(len(r) for r in reps)
    R = [r[:n] for r in reps]
    d = np.zeros((len(R), len(R)))
    for i in range(len(R)):
        for j in range(i + 1, len(R)):
            d[i, j] = d[j, i] = float(a.angle_deg(np.swapaxes(R[i], -1, -2) @ R[j]).mean())
    return int(np.argmin(d.sum(1)))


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


def catmull_once(cs, kq, c):
    """motion.cpp EvaluateTracks for a NON-looping cubic track: neighbours clamp at the ends (NeighbourIndex)."""
    n = len(cs)
    c = np.clip(c, cs[0], cs[-1])
    k = np.clip(np.searchsorted(cs, c, side="right") - 1, 0, n - 2)
    f = (c - cs[k]) / (cs[k + 1] - cs[k])
    q0, q1, q2, q3 = (kq[np.clip(k + o, 0, n - 1)] for o in (-1, 0, 1, 2))
    q1 = np.where(((q0 * q1).sum(-1) < 0)[..., None], -q1, q1)
    q2 = np.where(((q1 * q2).sum(-1) < 0)[..., None], -q2, q2)
    q3 = np.where(((q2 * q3).sum(-1) < 0)[..., None], -q3, q3)
    t = f[..., None]
    t2, t3 = t * t, t * t * t
    o = 0.5 * (2 * q1 + (-q0 + q2) * t + (2 * q0 - 5 * q1 + 4 * q2 - q3) * t2 + (-q0 + 3 * q1 - 3 * q2 + q3) * t3)
    return o / np.linalg.norm(o, axis=-1, keepdims=True)


def peak_joint_speed(chain, seg, bpm, fps=a.FPS, pct=98.0):
    """Largest local joint angular speed (deg/s) of the motion as the engine evaluates it (cubic keys, final locals
    before the speed limit) when played at `bpm`. The engine's 720 deg/s limit acts on these locals.
    Per joint the pct-th percentile over the frames: a 2-3 frame snap (e.g. a knee whipped back) clipped by a few %
    is invisible after the engine's smoothing, so it should not set the step's tempo limit."""
    kq = a.quat_of(a.from_euler(seg["E"]))
    per_f = fps * 60.0 / bpm
    c = np.arange(int(round(seg["cs"][-1] * per_f)) + 1) / per_f
    ev = a.catmull_general if seg.get("loop", True) else catmull_once
    Qd = np.stack([ev(seg["cs"], kq[:, j], c) for j in range(kq.shape[1])], 1)
    _, Ld = chain.compose(Qd)
    step = a.angle_deg(np.einsum("nkji,nkjl->nkil", Ld[:-1], Ld[1:]))       # (frames-1, joints) deg per frame
    return float(np.percentile(step, pct, axis=0).max() * fps)


def tempo_tags(peak_deg_s, double_time):
    mn, sw, mx, fast = tempo_range(peak_deg_s, double_time)
    return ["bpm-%d-%d" % (mn, mx), "bpm-sweet-%d" % sw] + (["too-fast"] if fast else [])


def step_tags(ns, step, peak_deg_s, double_time):
    """Motion tags: namespace, genre, "captured" (real motion from video: outside the library's dance-in-place rules,
    see TestLibrary_CapturedSane), the step name and the tempo tags."""
    return [ns, "house", "captured", step] + tempo_tags(peak_deg_s, double_time)


# ---------------------------------------------------------------- phrases
NS = "vhouse"


def _phrase(pid, length, layers, tags):
    import json
    return json.dumps({"schemaVersion": "3.1.0", "id": pid, "lengthCounts": length, "tags": tags, "intensity": 0.8,
                       "energy": {"target": 0.7, "width": 1}, "repeat": {"min": 1, "max": 1}, "crossfadeCounts": 1,
                       "layers": [{"motion": m, "role": "primary", "start": s, "end": e} for m, s, e in layers]},
                      indent=2) + "\n"


MAX_LAYERS = 4          # phrase.schema.json: layers maxItems
LENGTHS = (4, 8, 16, 32)


def practice_phrase_json(step, counts):
    """8 counts of one step. The step motion does not loop (it plays once per layer), so each pass is its own layer;
    the engine blends layer switches (layerBlendCounts). A pass that does not fit is cut at count 8."""
    layers, s = [], 0
    while s < 8:
        layers.append(("%s.%s" % (NS, step), s, min(8, s + counts)))
        s += counts
    if len(layers) > MAX_LAYERS:
        raise ValueError("practice-%s needs %d layers (max %d)" % (step, len(layers), MAX_LAYERS))
    return _phrase("%s.practice-%s" % (NS, step), 8, layers, [NS, "practice"])


def showcase_phrases_json(steps):
    """Every step once, packed into phrases of 8 counts (first fit, longest steps first) with at most MAX_LAYERS
    layers; a last phrase may be 4 counts. Each phrase's steps fill it exactly (no held keys)."""
    bins = []
    for name, c in sorted(steps, key=lambda s: -s[1]):
        for b in bins:
            if sum(x[1] for x in b) + c <= 8 and len(b) < MAX_LAYERS:
                b.append((name, c))
                break
        else:
            bins.append([(name, c)])
    out = []
    for i, b in enumerate(bins):
        total = sum(c for _, c in b)
        if total not in LENGTHS:
            raise ValueError("showcase phrase %d has %d counts (must be one of %s): %s" % (i + 1, total, LENGTHS, b))
        layers, s = [], 0
        for name, c in b:
            layers.append(("%s.%s" % (NS, name), s, s + c))
            s += c
        out.append(_phrase("%s.showcase-%s" % (NS, "abcdefgh"[i]), total, layers, [NS, "showcase"]))
    return out


def load_gvhmr(path):
    """Read a GVHMR window .npz -> (poses (F,24,3), trans (F,3), fps)."""
    with np.load(path, allow_pickle=False) as d:
        poses = smplx_to_smpl24(d["global_orient"], d["body_pose"])
        trans = np.asarray(d["transl"], dtype=np.float64).reshape(-1, 3)
        fps = float(np.asarray(d["fps"]).reshape(-1)[0])
    return poses, trans, fps


def check_write_scope(done_ids, all_ids):
    """--write rebuilds the style, its phrase pool and the catalogue from this run only: refuse a partial run (--only,
    or a step whose section has no confirmed count 1), which would silently drop the other steps."""
    missing = sorted(set(all_ids) - set(done_ids))
    if missing:
        raise ValueError("--write needs every step of steps.json; not processed: %s" % ", ".join(missing))


# ---------------------------------------------------------------- main
def _fidelity(chain, seg, counts):
    old = a.SEG
    a.SEG = counts
    try:
        return a.fidelity(chain, seg, {"post-default": (SPEED_LIMIT, 0.09)})
    finally:
        a.SEG = old


def catalogue_md(rows, video):
    L = ["# Video House steps — catalogue", "",
         "Source: https://youtu.be/%s (sections danced to the song, %d BPM). Captured with GVHMR, retargeted by "
         "`tools/dance-lab/video_to_content.py`." % (video, int(SRC_BPM)), "",
         "BPM max = the tempo where the step's fastest joint reaches the engine limit (%d deg/s), capped at %d; "
         "BPM min = 110 for double-time footwork, 100 otherwise; sweet = min(%d, max)." % (SPEED_LIMIT, BPM_CAP, SRC_BPM),
         "", "| Package | Counts | Source | BPM min / sweet / max | Peak joint speed at %d | Fidelity mean / max (deg) "
         "| Loop seam (deg) | Status |" % SRC_BPM, "|---|---|---|---|---|---|---|---|"]
    for r in rows:
        L.append("| `%s` | %s | %s (section %s, rep %d) | %d / %d / %d%s | %.0f deg/s | %.1f / %.1f | %.1f | %s |" % (
            r["id"], r["counts"], r["source"], r["section"], r["rep"], r["bpm"][0], r["bpm"][1], r["bpm"][2],
            " (too fast)" if r["bpm"][3] else "", r["peak"], r["fid"][0], r["fid"][1], r["seam"], r["status"]))
    return "\n".join(L) + "\n"


def main():
    import argparse
    import json
    ap = argparse.ArgumentParser()
    ap.add_argument("--steps", required=True, help="research-data/video-dances/steps.json")
    ap.add_argument("--data", required=True, help="research-data/video-dances (gvhmr/<section>.npz, windows/<section>.raw)")
    ap.add_argument("--repo", required=True)
    ap.add_argument("--only", nargs="*", help="step ids to process (default: all)")
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args()
    with open(args.steps, encoding="utf-8") as f:
        cfg = json.load(f)
    glb = os.path.join(args.repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
    rig = a.Rig(glb)
    neu = a.Neutral(rig, glb)
    chain = a.Chain(rig, neu)
    bpm, cyc = float(cfg["bpm"]), int(cfg["cycle_beats"])
    per_f = a.FPS * 60.0 / bpm
    steps = [s for s in cfg["steps"] if not args.only or s["id"] in args.only]
    if args.write:                            # refuse before anything is written
        check_write_scope([s["id"] for s in steps if cfg["sections"][s["section"]]["count1_beat"] is not None],
                          [s["id"] for s in cfg["steps"]])
    dance = os.path.join(args.repo, "content", "dance")
    cache, rows, add = {}, [], {"styles": [], "phrases": [], "motions": []}
    for st in steps:
        sec = st["section"]
        if sec not in cache:
            win = retarget_window(os.path.join(args.data, "gvhmr", sec + ".npz"), rig)
            beats = beat_grid(os.path.join(args.data, "windows", sec + ".raw"), 11025, bpm)
            cache[sec] = (win, beats)
        win, beats = cache[sec]
        c1 = cfg["sections"][sec]["count1_beat"]
        if c1 is None:
            print("%s: section %s has no confirmed count1_beat; skipped" % (st["id"], sec))
            continue
        cands = []
        for k in range(0, 8):
            b = c1 + k * cyc + st["offset"]
            if b >= len(beats):
                break
            f0 = int(round(beats[b] * a.FPS))
            if f0 + st["counts"] * per_f + 2 >= len(win["G"]):
                break
            _, seg = cut_motion(rig, chain, neu, win, f0, st["counts"], per_f, "tmp", ["tmp"], loop=False,
                                stance_counts=STANCE_COUNTS if st.get("stance") else 0.0, pin=st.get("pin", True))
            cands.append((k, b, f0, seg))
        if not cands:
            print("%s: no complete repetition in section %s" % (st["id"], sec))
            continue
        pick = consensus_index([c[3]["Wd"] for c in cands])
        for i, (k, b, f0, seg) in enumerate(cands):
            print("  %-15s rep %d: beat %d (t %.2f s)%s" % (st["id"], k, b, beats[b], "  <- consensus" if i == pick else ""))
        k, b, f0, seg = cands[pick]
        seam = float(a.angle_deg(seg["Wd"][0] @ np.swapaxes(seg["Wd"][-1], -1, -2)).mean())
        peak = peak_joint_speed(chain, seg, bpm)
        rng = tempo_range(peak, st["double_time"])
        Gk, _ = chain.compose(a.quat_of(a.from_euler(seg["E"])))
        fid = a.angle_deg(np.einsum("nkji,nkjl->nkil", Gk, seg["Wk_raw"]))      # key fidelity vs the raw retarget
        mid = "%s.%s" % (cfg["namespace"], st["id"])
        tags = step_tags(cfg["namespace"], st["id"], peak, st["double_time"])
        old = a.SEG
        a.SEG = st["counts"]
        try:
            text = a.motion_json(mid, tags, seg["E"], seg["T"], seg["cs"]).replace('"loop": true', '"loop": false', 1)
        finally:
            a.SEG = old
        rows.append(dict(id=mid, counts=st["counts"], source=st["source"], section=sec, rep=k, bpm=rng, peak=peak,
                         fid=(float(fid.mean()), float(fid.max())), seam=seam, status="waiting for approval"))
        print("%-15s -> rep %d, peak %.0f deg/s, BPM %d/%d/%d%s, fidelity %.1f/%.1f deg, seam %.1f deg, feet: slide "
              "before %.3f H, IK err %.4f H, hips drop %.3f H" % (
            st["id"], k, peak, rng[0], rng[1], rng[2], " TOO FAST" if rng[3] else "", fid.mean(), fid.max(), seam,
            seg["feet"]["slide_before"], seg["feet"]["ik_err"], seg["feet"]["hips_drop"]))
        if args.write:
            rel = "motions/%s/%s.json" % (cfg["namespace"], st["id"])
            os.makedirs(os.path.join(dance, "motions", cfg["namespace"]), exist_ok=True)
            with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            add["motions"].append(rel)
            rel = "phrases/%s/practice-%s.json" % (cfg["namespace"], st["id"])
            os.makedirs(os.path.join(dance, "phrases", cfg["namespace"]), exist_ok=True)
            with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                f.write(practice_phrase_json(st["id"], st["counts"]))
            add["phrases"].append(rel)
    if args.write:
        check_write_scope([r["id"].split(".", 1)[1] for r in rows], [st["id"] for st in cfg["steps"]])
    if args.write and rows:
        done = [(r["id"].split(".", 1)[1], r["counts"]) for r in rows]
        pids = ["%s.practice-%s" % (cfg["namespace"], s) for s, _ in done]
        if len(done) == len(cfg["steps"]):
            for text in showcase_phrases_json(done):          # every showcase, named by its own id
                pid = json.loads(text)["id"]
                rel = "phrases/%s/%s.json" % (cfg["namespace"], pid.split(".", 1)[1])
                with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                    f.write(text)
                add["phrases"].append(rel)
                pids.append(pid)
        rel = "styles/%s.json" % cfg["namespace"]
        with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
            f.write(a.style_json(cfg["namespace"] + ".style", "Video House", (115, 130), pids))
        add["styles"].append(rel)
        a.write_index(os.path.join(dance, "index.json"), add)
        with open(os.path.join(dance, "motions", cfg["namespace"], "CATALOGUE.md"), "w", encoding="utf-8",
                  newline="\n") as f:
            f.write(catalogue_md(rows, cfg["video"]))
        print("wrote %d files + index + catalogue" % sum(len(v) for v in add.values()))


if __name__ == "__main__":
    main()
