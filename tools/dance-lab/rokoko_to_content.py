"""Spike: the six free Rokoko dance animations (Mixamo skeleton FBX) as phase-17 dance-engine CONTENT (a "Rokoko"
style), plus a raw-replay preview of the retargeted clips for comparison. No engine changes.

The FBX files are read by fbx_read.py (pure Python, numpy + zlib). They are downloaded data and are only parsed; only
the converted JSON goes into the repo, never the FBX files. Licence: Rokoko free resources, commercial use allowed.

Method (the AIST spike's converter, aistpp_to_content.py, with its code copied here):
- Retarget (world delta): D_j = W_anim_theirs(j) * W_rest_theirs(j)^-1 (their rest = the FBX's static T-pose), and our
  bone world = D_j * C_j * W_rest_ours(j). C_j corrects only the A-pose arms (arm, forearm, hand; the fingers inherit
  the hand's): the minimal rotation from our rest bone direction to theirs. Locals come from the parent's world. The
  hips translation is scaled by the height ratio (our HeadTop_End / theirs) and anchored so that the 5th percentile
  of the lowest toe sits at our rest toe height.
- Tempo: no BPM is given; it is estimated per clip from the autocorrelation of the detrended hips height and of the
  body's angular speed (70-140 BPM), refined over the first lag multiples. The beat phase is the lowest point of
  the period-folded hips height.
- Content: 8-count segments starting on a beat, keys every 0.25 count (cubic, loop), the end-vs-start mismatch spread
  over the whole segment, the residual of the net yaw (vs the nearest multiple of 360) removed by a linear ramp, each
  segment yawed to start facing front, glitch repair (> 45 deg per 30 fps frame), keys < 120 deg apart (a 0.125-count
  key where needed), Euler clamped to +-180, Hips translationH clamped to +-0.1 H.
- Dancing in place (the library's V1 and Calm rules, fix_feet): hips sway kept to +-0.03 H and never above neutral;
  each foot's retargeted pattern is shifted so it starts on its neutral spot and scaled into 0.06 H; a planted foot
  holds still and moves only while lifted (a "step" motion, lift <= 0.06 H; without steps both feet stay down); the
  hips drop where a leg cannot reach (97 % of its length); two-bone IK for thigh and shin with the knee along the
  thigh's forward axis and no shin twist. Around the loop point (2 counts) the hips fade to a shared pose (centred,
  -0.06 H, pelvis neutral) and step motions keep both feet down, so phrase switches between motions do not slide.
  Each segment gets the least Gaussian smoothing (of the joint globals, before the IK) that keeps every joint under
  330 deg/s at 135 BPM; a segment that cannot is skipped.
- The style has role "manual": never chosen automatically (the engine's ChooseStyle skips it), picked by locking it.

Usage (python -I):
  rokoko_to_content.py --src <rokoko/src/Dancing> --repo <worktree> [--preview <dir>] [--write]
"""
import argparse
import glob
import json
import os
import shutil
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fbx_read  # noqa: E402

FPS = 30
SEG = 8          # counts per segment
STEP = 0.25      # counts between keys
PFX = "mixamorig:"
FWD = np.array([0, 0, 1.0])


# ---------------------------------------------------------------- rotation math (copied from aistpp_to_content.py)
def axis_angle_to_mat(aa):
    aa = np.asarray(aa, dtype=np.float64)
    th = np.linalg.norm(aa, axis=-1, keepdims=True)
    k = aa / np.maximum(th, 1e-12)
    kx, ky, kz = k[..., 0], k[..., 1], k[..., 2]
    z = np.zeros_like(kx)
    K = np.stack([np.stack([z, -kz, ky], -1), np.stack([kz, z, -kx], -1), np.stack([-ky, kx, z], -1)], -2)
    th = th[..., None]
    I = np.broadcast_to(np.eye(3), K.shape)
    return I + np.sin(th) * K + (1 - np.cos(th)) * (K @ K)


def quat_to_mat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mat_to_quat(m):
    """Batched (...,3,3) -> (...,4) x,y,z,w, sign kept continuous over the first axis (frames)."""
    m = np.asarray(m)
    sh = m.shape[:-2]
    a = m.reshape(-1, 3, 3)
    q = np.empty((a.shape[0], 4))
    tr = a[:, 0, 0] + a[:, 1, 1] + a[:, 2, 2]
    c0 = tr > 0
    c1 = ~c0 & (a[:, 0, 0] > a[:, 1, 1]) & (a[:, 0, 0] > a[:, 2, 2])
    c2 = ~c0 & ~c1 & (a[:, 1, 1] > a[:, 2, 2])
    c3 = ~c0 & ~c1 & ~c2
    b = a[c0]; s = np.sqrt(tr[c0] + 1.0) * 2
    q[c0] = np.stack([(b[:, 2, 1] - b[:, 1, 2]) / s, (b[:, 0, 2] - b[:, 2, 0]) / s, (b[:, 1, 0] - b[:, 0, 1]) / s, 0.25 * s], 1)
    b = a[c1]; s = np.sqrt(1.0 + b[:, 0, 0] - b[:, 1, 1] - b[:, 2, 2]) * 2
    q[c1] = np.stack([0.25 * s, (b[:, 0, 1] + b[:, 1, 0]) / s, (b[:, 0, 2] + b[:, 2, 0]) / s, (b[:, 2, 1] - b[:, 1, 2]) / s], 1)
    b = a[c2]; s = np.sqrt(1.0 + b[:, 1, 1] - b[:, 0, 0] - b[:, 2, 2]) * 2
    q[c2] = np.stack([(b[:, 0, 1] + b[:, 1, 0]) / s, 0.25 * s, (b[:, 1, 2] + b[:, 2, 1]) / s, (b[:, 0, 2] - b[:, 2, 0]) / s], 1)
    b = a[c3]; s = np.sqrt(1.0 + b[:, 2, 2] - b[:, 0, 0] - b[:, 1, 1]) * 2
    q[c3] = np.stack([(b[:, 0, 2] + b[:, 2, 0]) / s, (b[:, 1, 2] + b[:, 2, 1]) / s, 0.25 * s, (b[:, 1, 0] - b[:, 0, 1]) / s], 1)
    q /= np.linalg.norm(q, axis=1, keepdims=True)
    q = q.reshape(sh + (4,))
    if q.ndim == 3:                                         # (frames, joints, 4): hemisphere continuity per joint
        q[0][q[0][:, 3] < 0] *= -1
        for f in range(1, q.shape[0]):
            flip = (q[f] * q[f - 1]).sum(-1) < 0
            q[f][flip] *= -1
    return q


def rot_between(a, b):
    """Minimal rotation matrix taking direction a to direction b."""
    a = a / np.linalg.norm(a)
    b = b / np.linalg.norm(b)
    v = np.cross(a, b)
    c = float(np.dot(a, b))
    if c < -0.999999:
        ax = np.cross(a, [1, 0, 0])
        if np.linalg.norm(ax) < 1e-6:
            ax = np.cross(a, [0, 1, 0])
        return axis_angle_to_mat(ax / np.linalg.norm(ax) * np.pi)
    K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + K + K @ K / (1 + c)


def rot_y(a):
    c, s = np.cos(a), np.sin(a)
    return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])


def rot_y_batch(a):
    c, s = np.cos(a), np.sin(a)
    o, l = np.zeros_like(a), np.ones_like(a)
    return np.stack([np.stack([c, o, s], -1), np.stack([o, l, o], -1), np.stack([-s, o, c], -1)], -2)


def angle_deg(R):
    return np.degrees(np.arccos(np.clip((np.trace(R, axis1=-2, axis2=-1) - 1) / 2, -1, 1)))


def from_euler(e):
    """Spec 6.3: [x,y,z] deg -> qY(y) qX(x) qZ(z), as matrices (batched, (...,3))."""
    r = np.radians(e)
    x, y, z = r[..., 0], r[..., 1], r[..., 2]
    o, l = np.zeros_like(x), np.ones_like(x)
    cx, sx, cy, sy, cz, sz = np.cos(x), np.sin(x), np.cos(y), np.sin(y), np.cos(z), np.sin(z)
    Rx = np.stack([np.stack([l, o, o], -1), np.stack([o, cx, -sx], -1), np.stack([o, sx, cx], -1)], -2)
    Ry = np.stack([np.stack([cy, o, sy], -1), np.stack([o, l, o], -1), np.stack([-sy, o, cy], -1)], -2)
    Rz = np.stack([np.stack([cz, -sz, o], -1), np.stack([sz, cz, o], -1), np.stack([o, o, l], -1)], -2)
    return Ry @ Rx @ Rz


def to_euler(R):
    """Inverse of from_euler (quat.cpp ToEulerDeg): x in [-90, 90]."""
    x = np.arctan2(-R[..., 1, 2], np.sqrt(R[..., 1, 0] ** 2 + R[..., 1, 1] ** 2))
    y = np.arctan2(R[..., 0, 2], R[..., 2, 2])
    z = np.arctan2(R[..., 1, 0], R[..., 1, 1])
    return np.degrees(np.stack([x, y, z], -1))


def quat_of(R):
    return mat_to_quat(np.asarray(R).reshape(-1, 3, 3)).reshape(np.asarray(R).shape[:-2] + (4,))


def mat_of(q):
    x, y, z, w = q[..., 0], q[..., 1], q[..., 2], q[..., 3]
    return np.stack([np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], -1),
                     np.stack([2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], -1),
                     np.stack([2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1)], -2)


def rot_power(R, s):
    """slerp(I, R, s) for batched R (...,3,3) and s (...)."""
    q = quat_of(R)
    q = np.where(q[..., 3:4] < 0, -q, q)
    ang = 2 * np.arccos(np.clip(q[..., 3], -1, 1))
    ax = q[..., :3] / np.maximum(np.sin(ang / 2), 1e-12)[..., None]
    return axis_angle_to_mat(ax * (ang * s)[..., None])


def smoothstep(x):
    x = np.clip(x, 0, 1)
    return x * x * (3 - 2 * x)


def steps_deg(W):
    """(N,B,3,3) -> (N-1,B) rotation step of each bone between consecutive frames (deg)."""
    return angle_deg(np.einsum("nkji,nkjl->nkil", W[:-1], W[1:]))


# ---------------------------------------------------------------- our model (GLB), copied from aistpp_to_content.py
def glb_read(path):
    with open(path, "rb") as f:
        b = f.read()
    if struct.unpack_from("<I", b, 0)[0] != 0x46546C67:
        raise ValueError("not a GLB")
    ln = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20:20 + ln])
    off = 20 + ln
    bl = struct.unpack_from("<I", b, off)[0]
    return j, b[off + 8:off + 8 + bl]


def accessor(j, binc, idx):
    a = j["accessors"][idx]
    bv = j["bufferViews"][a["bufferView"]]
    nc = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
    if a["componentType"] != 5126:
        raise ValueError("accessor %d is not float" % idx)
    start = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = bv.get("byteStride", 4 * nc)
    return np.array([struct.unpack_from("<%df" % nc, binc, start + i * stride) for i in range(a["count"])])


class OurRig:
    def __init__(self, glb_path):
        j, _ = glb_read(glb_path)
        nodes = j["nodes"]
        parent = {}
        for i, n in enumerate(nodes):
            for c in n.get("children", []):
                parent[c] = i
        names = [n.get("name", "node%d" % i) for i, n in enumerate(nodes)]
        localR = [quat_to_mat(n.get("rotation", [0, 0, 0, 1])) for n in nodes]
        localT = [np.array(n.get("translation", [0, 0, 0]), dtype=np.float64) for n in nodes]
        localS = [np.array(n.get("scale", [1, 1, 1]), dtype=np.float64) for n in nodes]
        worldR, worldP = [None] * len(nodes), [None] * len(nodes)

        def depth(i):
            d = 0
            while i in parent:
                i = parent[i]
                d += 1
            return d
        order = sorted(range(len(nodes)), key=depth)
        for i in order:
            p = parent.get(i)
            if p is None:
                worldR[i], worldP[i] = localR[i], localT[i]
            else:
                worldR[i] = worldR[p] @ localR[i]
                worldP[i] = worldP[p] + worldR[p] @ (localS[p] * localT[i])
        self.g = dict(names=names, parent=parent, localR=localR, localT=localT, localS=localS, worldR=worldR,
                      worldP=worldP, index={n: i for i, n in enumerate(names)})
        self.order = order
        ix = self.g["index"]
        self.height = float(worldP[ix[PFX + "HeadTop_End"]][1])
        self.hips_rest = worldP[ix[PFX + "Hips"]].copy()
        toes = [ix[PFX + n] for n in ("LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End")]
        self.rest_toe = min(worldP[i][1] for i in toes)
        self.toes = toes


class Neutral:
    """The engine's neutral pose N for the built-in Mixamo descriptor (bind.cpp): the rest pose, then the Idle_02
    sample at t = 0 (its first key), no offsets. H = bind-pose mesh height (figure_model.cpp: POSITION bounds)."""

    def __init__(self, rig, glb):
        g = rig.g
        j, binc = glb_read(glb)
        R = [m.copy() for m in g["localR"]]
        T = [t.copy() for t in g["localT"]]
        an = [a for a in j.get("animations", []) if a.get("name") == "Idle_02"]
        self.clip = bool(an)
        if an:
            an = an[0]
            for ch in an["channels"]:
                node, path = ch["target"]["node"], ch["target"]["path"]
                v = accessor(j, binc, an["samplers"][ch["sampler"]]["output"])[0]
                if path == "rotation":
                    R[node] = quat_to_mat(v / np.linalg.norm(v))
                elif path == "translation":
                    T[node] = v
        n = len(g["names"])
        WR, WP = [None] * n, [None] * n
        for i in rig.order:
            p = g["parent"].get(i)
            if p is None:
                WR[i], WP[i] = R[i], T[i]
            else:
                WR[i] = WR[p] @ R[i]
                WP[i] = WP[p] + WR[p] @ T[i]
        self.localR, self.worldR, self.worldP = R, WR, WP
        lo, hi = np.inf, -np.inf
        for m in j["meshes"]:
            for pr in m["primitives"]:
                a = j["accessors"][pr["attributes"]["POSITION"]]
                lo, hi = min(lo, a["min"][1]), max(hi, a["max"][1])
        self.H = float(hi - lo)


# ---------------------------------------------------------------- retarget (world delta)
ARM_CORRECTED = ["LeftArm", "LeftForeArm", "LeftHand", "RightArm", "RightForeArm", "RightHand"]
BODY = ["Hips", "Spine", "Spine1", "Spine2", "Neck", "Head", "LeftShoulder", "LeftArm", "LeftForeArm", "LeftHand",
        "RightShoulder", "RightArm", "RightForeArm", "RightHand", "LeftUpLeg", "LeftLeg", "LeftFoot", "LeftToeBase",
        "RightUpLeg", "RightLeg", "RightFoot", "RightToeBase"]


DIR_CHILD = {"Arm": "ForeArm", "ForeArm": "Hand", "Hand": "HandMiddle1"}


def _dir_child(names_children, bone):
    """The child that defines an arm bone's direction (Middle1 for a hand)."""
    side = "Left" if bone[len(PFX):].startswith("Left") else "Right"
    return PFX + side + DIR_CHILD[bone[len(PFX) + len(side):]]


def load_clip(path):
    """Their animation, evaluated at the key times (24 fps) and resampled to 30 fps by slerp (rotations) and linear
    interpolation (positions). Returns the scene, time grid, world rotations, hips positions (cm) and rest worlds."""
    sc = fbx_read.Scene(path)
    tk = sc.key_times()
    tk = tk[1:] if len(tk) > 2 else tk                      # key 0 of these files is the T-pose (rest), not the dance
    Wr, Wp, _ = sc.world(tk)
    Rr, Rp, _ = sc.world()
    t = tk[0] + np.arange(0, tk[-1] - tk[0] + 1e-9, 1.0 / FPS)
    i = np.clip(np.searchsorted(tk, t, side="right") - 1, 0, len(tk) - 2)
    f = np.clip((t - tk[i]) / (tk[i + 1] - tk[i]), 0, 1)
    out = {}
    for name, R in Wr.items():
        D = np.einsum("nij,nkj->nik", R[i + 1], R[i])                     # R1 R0^T
        out[name] = rot_power(D, f) @ R[i]
    hp = Wp[PFX + "Hips"]
    hips = hp[i] * (1 - f)[:, None] + hp[i + 1] * f[:, None]
    return dict(scene=sc, tk=tk, t=t, W=out, hips=hips, restR={k: v[0] for k, v in Rr.items()},
                restP={k: v[0] for k, v in Rp.items()})


class Retarget:
    """Bones = our mixamorig nodes that exist in their skeleton as animated LimbNodes, parents first."""

    def __init__(self, rig, clip0):
        g = rig.g
        sc = clip0["scene"]
        theirs = {m.name for m in sc.models.values() if m.kind == "LimbNode"}
        self.bones = [g["names"][i] for i in rig.order if g["names"][i] in theirs]
        self.index = {b: k for k, b in enumerate(self.bones)}
        kids = {}
        for c, p in g["parent"].items():
            kids.setdefault(g["names"][p], []).append(g["names"][c])
        tkids = {}
        for m in sc.models.values():
            if m.parent is not None:
                tkids.setdefault(m.parent.name, []).append(m.name)
        ix = g["index"]
        self.corr, self.report = {}, []
        for b in ARM_CORRECTED:
            nb = PFX + b
            ch = _dir_child(kids, nb)
            do = g["worldP"][ix[ch]] - g["worldP"][ix[nb]]
            dt = clip0["restP"][ch] - clip0["restP"][nb]
            C = rot_between(do, dt)
            self.corr[nb] = C
            self.report.append((b, ch[len(PFX):], float(angle_deg(C))))
        self.C = []
        for b in self.bones:                                # fingers inherit their hand's correction
            c = np.eye(3)
            n = b
            while n is not None:
                if n in self.corr:
                    c = self.corr[n]
                    break
                p = g["parent"].get(ix[n])
                n = g["names"][p] if p is not None and g["names"][p].startswith(PFX) else None
            self.C.append(c)
        self.rest_ours = np.stack([g["worldR"][ix[b]] for b in self.bones])
        self.parent = []
        for b in self.bones:
            p = g["parent"].get(ix[b])
            self.parent.append(self.index.get(g["names"][p], -1) if p is not None else -1)
        hp = g["parent"].get(ix[PFX + "Hips"])
        self.hips_parent = (g["worldR"][hp], g["worldP"][hp]) if hp is not None else (np.eye(3), np.zeros(3))
        self.static_parent = []
        for b in self.bones:
            p = g["parent"].get(ix[b])
            self.static_parent.append(g["worldR"][p] if p is not None else np.eye(3))
        self.rig = rig

    def world(self, clip):
        """Our bones' world rotations (N,B,3,3) and the hips world positions (N,3, model units)."""
        N = len(clip["t"])
        W = np.empty((N, len(self.bones), 3, 3))
        for k, b in enumerate(self.bones):
            D = clip["W"][b] @ clip["restR"][b].T
            W[:, k] = D @ (self.C[k] @ self.rest_ours[k])
        sc = clip["scene"]
        rest_h = clip["restP"][PFX + "HeadTop_End"][1] - min(clip["restP"][PFX + n][1] for n in ("LeftToe_End", "RightToe_End"))
        k = self.rig.height / (rest_h * sc.unit_scale * 0.01) * sc.unit_scale * 0.01   # cm -> model units
        hips = np.empty((N, 3))
        h = clip["hips"]
        hips[:, 0] = k * (h[:, 0] - h[0, 0]) + self.rig.hips_rest[0]
        hips[:, 2] = k * (h[:, 2] - h[0, 2]) + self.rig.hips_rest[2]
        hips[:, 1] = k * h[:, 1]
        return W, hips, k

    def locals(self, W):
        L = np.empty_like(W)
        for k, p in enumerate(self.parent):
            L[:, k] = np.swapaxes(W[:, p], -1, -2) @ W[:, k] if p >= 0 else self.static_parent[k].T @ W[:, k]
        return L

    def from_locals(self, L):
        """World rotations from locals (the inverse of locals())."""
        W = np.empty_like(L)
        for k, p in enumerate(self.parent):
            W[:, k] = W[:, p] @ L[:, k] if p >= 0 else self.static_parent[k] @ L[:, k]
        return W

    def fk(self, W, hips):
        """World positions of the given node indices (our GLB) for bone worlds W and hips world positions."""
        g = self.rig.g
        N = W.shape[0]
        R, P = {}, {}
        for i in self.rig.order:
            nm = g["names"][i]
            p = g["parent"].get(i)
            if nm in self.index:
                R[i] = W[:, self.index[nm]]
            elif p is None:
                R[i] = np.broadcast_to(g["worldR"][i], (N, 3, 3))
            else:
                R[i] = R[p] @ g["localR"][i]
            if nm == PFX + "Hips":
                P[i] = hips
            elif p is None:
                P[i] = np.broadcast_to(g["worldP"][i], (N, 3))
            else:
                P[i] = P[p] + np.einsum("nij,j->ni", R[p], g["localT"][i])
        return P

    def hips_index(self):
        return self.index[PFX + "Hips"]


def pelvis_yaw(W, ret):
    """Unwrapped yaw (deg) of the pelvis forward: the hips world delta applied to +Z."""
    h = ret.hips_index()
    D = W[:, h] @ ret.rest_ours[h].T
    f = np.einsum("nij,j->ni", D, FWD)
    return np.degrees(np.unwrap(np.arctan2(f[:, 0], f[:, 2])))


# ---------------------------------------------------------------- glitch repair (adapted from aistpp_to_content.py)
GLITCH_DEG = 45.0       # a body bone rotating more than this between two 30 fps frames is a glitch
TREND_SEC = 0.2


def repair_glitches(W, ret, body, log, seq):
    """Spans of frame steps > GLITCH_DEG on any body bone (steps at most 2 frames apart), padded by good frames (the
    padding grows each pass), are replaced by the short slerp of every bone's world rotation between the good frame
    before and after; the pelvis yaw is interpolated linearly with the turn (+-360k) closest to the trend."""
    W = W.copy()
    N = W.shape[0]
    h = ret.hips_index()
    w = int(round(TREND_SEC * FPS))
    before = float(steps_deg(W[:, body]).max())
    nspans = 0
    for npass in range(10):
        st = steps_deg(W[:, body])
        bad = np.where(st.max(1) > GLITCH_DEG)[0]
        if len(bad) == 0:
            break
        pad = 1 + 2 * npass
        spans, s0, s1 = [], bad[0], bad[0]
        for i in bad[1:]:
            if i <= s1 + 2:
                s1 = i
            else:
                spans.append((s0, s1)); s0 = s1 = i
        spans.append((s0, s1))
        for s0, s1 in spans:
            g0, g1 = max(0, int(s0) - pad), min(N - 1, int(s1 + 1) + pad)
            n = g1 - g0
            if n < 2:
                continue
            nspans += 1
            t = np.arange(1, n) / n
            yu = pelvis_yaw(W, ret)
            a0, a1 = max(0, g0 - w), min(N - 1, g1 + w)
            expect = 0.5 * ((yu[g0] - yu[a0]) / max(1, g0 - a0) + (yu[a1] - yu[g1]) / max(1, a1 - g1)) * n
            short = (yu[g1] - yu[g0] + 180) % 360 - 180
            dyaw = min([short + 360 * k for k in (-2, -1, 0, 1, 2)], key=lambda c: abs(c - expect))
            for j in range(W.shape[1]):
                if j == h:
                    D0 = W[g0, h] @ ret.rest_ours[h].T
                    D1 = W[g1, h] @ ret.rest_ours[h].T
                    y0 = np.radians(yu[g0])
                    Q0 = rot_y(-y0) @ D0
                    Q1 = rot_y(-(y0 + np.radians(dyaw))) @ D1
                    rest = rot_power(np.broadcast_to(Q1 @ Q0.T, (n - 1, 3, 3)), t) @ Q0
                    W[g0 + 1:g1, h] = rot_y_batch(y0 + np.radians(dyaw) * t) @ rest @ ret.rest_ours[h]
                else:
                    D = W[g1, j] @ W[g0, j].T
                    W[g0 + 1:g1, j] = rot_power(np.broadcast_to(D, (n - 1, 3, 3)), t) @ W[g0, j]
            log.append("%s  t=%.2f..%.2f s (pass %d): max step %.0f deg/frame -> pelvis yaw %+.0f deg (short %+.0f, trend %+.0f)" % (
                seq, g0 / FPS, g1 / FPS, npass + 1, float(st[s0:s1 + 1].max()), dyaw, short, expect))
    after = float(steps_deg(W[:, body]).max())
    return W, dict(spans=nspans, before=before, after=after)


# ---------------------------------------------------------------- tempo
def _detrend(y, fps):
    w = int(fps)
    return y - np.convolve(np.pad(y, w, mode="edge"), np.ones(w) / w, mode="same")[w:-w]


def _autocorr(y):
    y = y - y.mean()
    n = len(y)
    f = np.fft.rfft(y, 2 * n)
    ac = np.fft.irfft(f * np.conj(f))[:n]
    ac /= ac[0] + 1e-12
    return ac * n / (n - np.arange(n))                       # unbiased


def _peak(ac, L0, rel=0.15):
    lo, hi = int(np.floor(L0 * (1 - rel))), int(np.ceil(L0 * (1 + rel)))
    lo, hi = max(lo, 1), min(hi, len(ac) - 2)
    L = lo + int(np.argmax(ac[lo:hi + 1]))
    a, b, c = ac[L - 1], ac[L], ac[L + 1]
    den = a - 2 * b + c
    off = 0.5 * (a - c) / den if den != 0 else 0.0
    return L + float(np.clip(off, -1, 1)), float(b)


def _peaks(ac, lo_bpm, hi_bpm):
    Lmin, Lmax = int(np.floor(FPS * 60 / hi_bpm)), int(np.ceil(FPS * 60 / lo_bpm))
    out = []
    for L in range(max(Lmin, 1), min(Lmax, len(ac) - 2) + 1):
        if ac[L] > ac[L - 1] and ac[L] >= ac[L + 1]:
            out.append((float(ac[L]), L))
    return sorted(out, reverse=True)


def _fold(bpm, lo, hi):
    n = 0
    while bpm < lo:
        bpm *= 2; n += 1
    while bpm > hi:
        bpm /= 2; n -= 1
    return bpm, n


def tempo(hips_y, W, body, lo=70, hi=140):
    """The dancer's dominant motion period, folded by octaves into [lo, hi] BPM. Signals: the detrended hips height
    (the bounce) and the body's mean angular speed (motion energy, 5-frame smoothed), each autocorrelated and
    normalised, then averaged. The strongest peak over 40-200 BPM is refined by the peaks at its lag multiples
    1..3. Confidence = the combined autocorrelation at that lag (0..1). Also returns each signal's own strongest
    peak and the runner-up of the combined one."""
    y = _detrend(hips_y, 2 * FPS)
    sp = steps_deg(W[:, body]).mean(1)
    sp = np.convolve(np.concatenate([[sp[0]], sp]), np.ones(5) / 5, mode="same")
    e = _detrend(sp, 2 * FPS)
    ah, ae = _autocorr(y), _autocorr(e)
    ac = 0.5 * (ah + ae)
    cands = _peaks(ac, 40, 200)
    best = cands[0][1]
    ests, ws = [], []
    for k in range(1, 4):
        if k * best * 1.15 >= len(ac) - 2:
            break
        Lk, v = _peak(ac, k * best, 0.1 / k + 0.03)
        if v > 0:
            ests.append(Lk / k); ws.append(v)
    per = float(np.average(ests, weights=ws)) if ests else float(best)
    raw = 60.0 * FPS / per
    bpm, octs = _fold(raw, lo, hi)
    top = lambda a: (60.0 * FPS / _peaks(a, 40, 200)[0][1], _peaks(a, 40, 200)[0][0]) if _peaks(a, 40, 200) else (float("nan"), 0.0)
    alt = (60.0 * FPS / cands[1][1], cands[1][0]) if len(cands) > 1 else (float("nan"), 0.0)
    return dict(bpm=bpm, raw=raw, octaves=octs, conf=float(_peak(ac, per, 0.05)[1]), hips=top(ah), energy=top(ae),
                alt=alt)


def beat_phase(y, fps, bpm):
    """Phase (s, in [0, period)) of the lowest point of the period-folded vertical hips motion (the 'down')."""
    y = _detrend(y, fps)
    per = 60.0 / bpm
    t = np.arange(len(y)) / fps
    nb = 12
    bins = ((t % per) / per * nb).astype(int) % nb
    prof = np.array([y[bins == b].mean() if np.any(bins == b) else 0 for b in range(nb)])
    return (np.argmin(prof) + 0.5) / nb * per, float(prof.max() - prof.min())


# ---------------------------------------------------------------- canonical joints (spec 5.1, bind.cpp MixamoName)
CANON = [("Hips", "Hips"), ("Spine", "Spine"), ("Chest", "Spine2"), ("Neck", "Neck"), ("Head", "Head"),
         ("LeftShoulder", "LeftShoulder"), ("LeftUpperArm", "LeftArm"), ("LeftLowerArm", "LeftForeArm"),
         ("LeftHand", "LeftHand"),
         ("RightShoulder", "RightShoulder"), ("RightUpperArm", "RightArm"), ("RightLowerArm", "RightForeArm"),
         ("RightHand", "RightHand"),
         ("LeftUpperLeg", "LeftUpLeg"), ("LeftLowerLeg", "LeftLeg"), ("LeftFoot", "LeftFoot"),
         ("RightUpperLeg", "RightUpLeg"), ("RightLowerLeg", "RightLeg"), ("RightFoot", "RightFoot")]
REQUIRED = ["Hips", "Spine", "Chest", "LeftUpperArm", "LeftLowerArm", "RightUpperArm", "RightLowerArm",
            "LeftUpperLeg", "LeftLowerLeg", "RightUpperLeg", "RightLowerLeg"]
OPTIONAL = [c for c, _ in CANON if c not in REQUIRED]
MAX_DEG, MAX_H = 180.0, 0.1
RAW_MAX_H = 1.0      # the spike's Hips translationH limit (recorded dances travel)


class Chain:
    """For each canonical joint: the nearest canonical ancestor and the neutral locals of the bones between."""

    def __init__(self, rig, neu):
        g = rig.g
        ix = g["index"]
        self.bone = [ix[PFX + b] for _, b in CANON]
        self.par, self.M, self.RN = [], [], []
        for c, (name, b) in enumerate(CANON):
            bi = self.bone[c]
            p = g["parent"].get(bi)
            M = np.eye(3)
            while p is not None and p not in self.bone:
                M = neu.localR[p] @ M
                p = g["parent"].get(p)
            self.par.append(-1 if p is None else self.bone.index(p))
            self.M.append(M)
            self.RN.append(neu.localR[bi])

    def parent_rot(self, c, Gach):
        p = self.par[c]
        return self.M[c] if p < 0 else Gach[p] @ self.M[c]

    def solve(self, Wdes, clamp=True):
        """Deltas for desired globals Wdes (N,J,3,3), with each parent's FINAL (achieved) global (spec 6.4):
        global_j = D P R_N, so D = W (P R_N)^-1. Returns raw Euler, clamped Euler, achieved globals."""
        N, J = Wdes.shape[:2]
        Eraw, E = np.zeros((N, J, 3)), np.zeros((N, J, 3))
        Gach = [None] * J
        for c in range(J):
            PR = self.parent_rot(c, Gach) @ self.RN[c]
            D = Wdes[:, c] @ np.swapaxes(PR, -1, -2)
            Eraw[:, c] = to_euler(D)
            E[:, c] = np.clip(Eraw[:, c], -MAX_DEG, MAX_DEG) if clamp else Eraw[:, c]
            E[:, c] = np.round(E[:, c], 1)
            Gach[c] = from_euler(E[:, c]) @ PR
        return Eraw, E, np.stack(Gach, 1)

    def compose(self, Q):
        J = Q.shape[1]
        Gach, Loc = [None] * J, [None] * J
        for c in range(J):
            P = self.parent_rot(c, Gach)
            Loc[c] = np.swapaxes(P, -1, -2) @ mat_of(Q[:, c]) @ P @ self.RN[c]
            Gach[c] = P @ Loc[c]
        return np.stack(Gach, 1), np.stack(Loc, 1)

    def from_locals(self, Loc):
        J = Loc.shape[1]
        G = [None] * J
        for c in range(J):
            G[c] = self.parent_rot(c, G) @ Loc[:, c]
        return np.stack(G, 1)


# ---------------------------------------------------------------- engine evaluation (motion.cpp, compose.cpp)
def post_process(locq, dt, speed, tau, loops):
    """compose.cpp PostProcess on local quats (F,J,4), the sequence played `loops` times; returns the last loop."""
    F = locq.shape[0]
    L = locq[0].copy()
    O = locq[0].copy()
    k = 1 - np.exp(-dt / tau) if tau > 0 else 1.0
    maxstep = speed * dt
    out = np.empty_like(locq)
    for lp in range(loops):
        for f in range(F):
            tgt = locq[f]
            tgt = np.where(((tgt * L).sum(-1) < 0)[..., None], -tgt, tgt)
            d = np.clip(np.abs((tgt * L).sum(-1)), -1, 1)
            a = np.degrees(2 * np.arccos(d))
            s = np.where(a <= maxstep, 1.0, maxstep / np.maximum(a, 1e-9))
            th = np.arccos(d)
            sn = np.sin(th)
            w0 = np.where(sn > 1e-6, np.sin((1 - s) * th) / np.maximum(sn, 1e-12), 1 - s)
            w1 = np.where(sn > 1e-6, np.sin(s * th) / np.maximum(sn, 1e-12), s)
            L = w0[..., None] * L + w1[..., None] * tgt
            L /= np.linalg.norm(L, axis=-1, keepdims=True)
            Lh = np.where(((L * O).sum(-1) < 0)[..., None], -L, L)
            O = O + (Lh - O) * k
            O /= np.linalg.norm(O, axis=-1, keepdims=True)
            if lp == loops - 1:
                out[f] = O
    return out


def catmull_general(cs, kq, c):
    """motion.cpp EvaluateTracks for a looping cubic track: keys at counts cs (first == last value), counts c."""
    n = len(cs)
    u = n - 1
    c = np.mod(c, cs[-1])
    k = np.clip(np.searchsorted(cs, c, side="right") - 1, 0, n - 2)
    f = (c - cs[k]) / (cs[k + 1] - cs[k])
    q0, q1, q2, q3 = (kq[np.mod(k + o, u)] for o in (-1, 0, 1, 2))
    q1 = np.where(((q0 * q1).sum(-1) < 0)[..., None], -q1, q1)
    q2 = np.where(((q1 * q2).sum(-1) < 0)[..., None], -q2, q2)
    q3 = np.where(((q2 * q3).sum(-1) < 0)[..., None], -q3, q3)
    t = f[..., None]
    t2, t3 = t * t, t * t * t
    o = 0.5 * (2 * q1 + (-q0 + q2) * t + (2 * q0 - 5 * q1 + 4 * q2 - q3) * t2 + (-q0 + 3 * q1 - 3 * q2 + q3) * t3)
    return o / np.linalg.norm(o, axis=-1, keepdims=True)


# ---------------------------------------------------------------- segments
KEY_FINE = 0.125     # a key between two 0.25-count keys where a joint would step >= MAX_KEY_STEP
MAX_KEY_STEP = 120.0


def candidates(W, ret, canon, body, beats_f, per_f, max_frame_step=GLITCH_DEG):
    """Every 8-count window starting on a beat: (energy, beat, end-vs-start mismatch, yaw residual vs n*360, net)."""
    sp = steps_deg(W[:, body]).mean(1)
    fstep = steps_deg(W[:, body]).max(1)
    yaw_all = pelvis_yaw(W, ret)
    Wc = W[:, canon]
    out = []
    for b, f0 in enumerate(beats_f):
        f1 = f0 + int(round(SEG * per_f))
        if f0 < FPS or f1 + 2 >= len(W):        # skip the first second (start pose) and the end
            continue
        if fstep[f0:f1 + 1].max() > max_frame_step:
            continue
        net = yaw_all[f1] - yaw_all[f0]
        resid = float(abs(net - 360 * np.round(net / 360)))
        close = float(angle_deg(Wc[f0] @ np.swapaxes(Wc[f1], -1, -2)).mean())
        out.append((float(sp[f0:f1].mean()), b, close, resid, float(net)))
    return sorted(out, reverse=True)


def pick(cands, n, max_close=35.0, max_resid=30.0, energy_pct=40):
    """Non-overlapping loopable windows: among those at least as energetic as the clip's energy_pct percentile, the
    smallest end-vs-start mismatch first (freestyle dances are not loops: the mismatch is what the loop closure has
    to spread). Limits: close <= max_close, residual <= max_resid, relaxed x1.5, x2, x3 when fewer than n qualify.
    Returns [(cand, relax)]."""
    if not cands:
        return []
    floor = np.percentile([c[0] for c in cands], energy_pct)
    cands = sorted([c for c in cands if c[0] >= floor], key=lambda c: c[2])
    for relax in (1.0, 1.5, 2.0, 3.0):
        ok = [c for c in cands if c[2] <= max_close * relax and c[3] <= max_resid * relax]
        chosen = []
        for c in ok:
            if len(chosen) < n and all(abs(c[1] - d[1]) >= SEG + 2 for d in chosen):
                chosen.append(c)
        if len(chosen) == n:
            return [(c, relax) for c in chosen]
    return []


# ---------------------------------------------------------------- feet (spec V1: dancing in place)
HIPS_XZ = 0.03       # hips horizontal sway kept, in H (the rest of the travel is removed)
FOOT_R = 0.06        # foot horizontal offset from neutral, in H (V1 limit 0.08)
STEP_LIFT = 0.06     # a step lifts a foot at most this, in H (V1 step limit 0.08)
STEP_MIN = 0.02      # a raw lift above this somewhere makes the motion a step motion
LOW = 0.02           # a foot below this lift is planted: it does not move horizontally
BOUNDARY_Y = -0.06   # Hips translationH y at every motion's loop point, in H
BOUNDARY_COUNTS = 2  # the fade to the shared loop-point pose
PLANT_COUNTS = 0.5   # step motions keep both feet down this close to the loop point


def slerp_q(a, b, t):
    d = float(np.clip(np.dot(a, b), -1, 1))
    if d > 0.9995:
        q = a + (b - a) * t
        return q / np.linalg.norm(q)
    th = np.arccos(d)
    return (np.sin((1 - t) * th) * a + np.sin(t * th) * b) / np.sin(th)
REACH = 0.97         # of the full leg length: the knee stays bent (a straight knee turns fast for small changes)
CALM_BPM = 135.0     # the calm check's tempo (the style's top tempo; the engine's test uses 130 for motions)
CALM_MAX = 330.0     # deg/s, under the test's 360 for the cubic and rounding differences
SMOOTH_SIGMAS = [0, 0.5, 1, 1.5, 2, 3, 4, 6, 8]   # Gaussian sigma in 0.125-count keys, tried in order


def smooth_globals(Wc, sigma):
    """Cyclic Gaussian smoothing of every joint's global rotation over the keys (N, last == first)."""
    if sigma <= 0:
        return Wc
    N = len(Wc)
    U = N - 1
    q = quat_of(Wc[:U])                                   # (U, J, 4)
    r = int(np.ceil(3 * sigma))
    out = np.empty_like(q)
    for i in range(U):
        acc = np.zeros(q.shape[1:])
        for o in range(-r, r + 1):
            w = np.exp(-0.5 * (o / sigma) ** 2)
            qq = q[(i + o) % U]
            qq = np.where(((qq * q[i]).sum(-1) < 0)[..., None], -qq, qq)
            acc += w * qq
        out[i] = acc / np.linalg.norm(acc, axis=-1, keepdims=True)
    W = np.empty_like(Wc)
    W[:U] = mat_of(out)
    W[U] = W[0]
    return W


def calm_speed(E, cs, bpm=CALM_BPM, fps=240.0):
    """The engine's track evaluation (cubic on the delta quats) over one loop at `bpm`: max joint speed, deg/s."""
    kq = quat_of(from_euler(E))
    dc = bpm / 60.0 / fps
    c = np.arange(0, SEG + dc / 2, dc)
    best, where = 0.0, "-"
    for j in range(E.shape[1]):
        Q = catmull_general(cs, kq[:, j], c)
        d = np.clip(np.abs((Q[1:] * Q[:-1]).sum(-1)), 0, 1)
        sp = float(np.degrees(2 * np.arccos(d)).max() * fps)
        if sp > best:
            best, where = sp, CANON[j][0]
    return best, where
LEGS = [("LeftUpperLeg", "LeftLowerLeg", "LeftFoot"), ("RightUpperLeg", "RightLowerLeg", "RightFoot")]


def _cyclic_runs(mask):
    """Maximal runs of True in a cyclic boolean array: [(start, length)] (start < n; may wrap)."""
    n = len(mask)
    if mask.all():
        return [(0, n)]
    if not mask.any():
        return []
    s0 = int(np.argmin(mask))   # a False: runs never wrap past it
    runs, k = [], 0
    while k < n:
        i = (s0 + k) % n
        if mask[i]:
            ln = 0
            while k + ln < n and mask[(s0 + k + ln) % n]:
                ln += 1
            runs.append((i, ln))
            k += ln
        else:
            k += 1
    return runs


def fix_feet(Wc, T, neu, chain):
    """Feet that stay in place (spec V1), on the key globals Wc (N,J,3,3, last == first) and Hips translationH T (N,3):
    hips sway limited to +-HIPS_XZ and never above neutral; each foot's target = its retargeted offset from neutral,
    horizontally scaled into FOOT_R; a planted foot (lift < LOW) holds still and moves only while lifted (step motions,
    lift <= STEP_LIFT) - without steps both feet stay on the floor; the hips drop where a leg cannot reach; two-bone IK
    for thigh and shin keeps the knee's plane and the foot's world orientation. Returns Wc, T, step, stats."""
    H = neu.H
    names = [c for c, _ in CANON]
    hb = chain.bone[0]
    Wc, T = Wc.copy(), T.copy()
    N = len(Wc)
    U = N - 1   # unique keys (the last repeats the first)
    T[:, 0] = np.clip(T[:, 0], -HIPS_XZ, HIPS_XZ)
    T[:, 2] = np.clip(T[:, 2], -HIPS_XZ, HIPS_XZ)
    T[:, 1] = np.minimum(T[:, 1], 0.0)
    legs = []
    for up, lo, ft in LEGS:
        cu, cl, cf_ = names.index(up), names.index(lo), names.index(ft)
        bu, bl, bf = chain.bone[cu], chain.bone[cl], chain.bone[cf_]
        tu = neu.worldR[hb].T @ (neu.worldP[bu] - neu.worldP[hb])
        tl = neu.worldR[bu].T @ (neu.worldP[bl] - neu.worldP[bu])
        tf = neu.worldR[bl].T @ (neu.worldP[bf] - neu.worldP[bl])
        legs.append(dict(cu=cu, cl=cl, tu=tu, tl=tl, tf=tf, a=np.linalg.norm(tl), b=np.linalg.norm(tf),
                         nf=neu.worldP[bf].copy(), knee_n=neu.worldR[bu].T @ neu.worldR[bl],
                         fwd=neu.worldR[bu].T @ FWD))

    def hips_pos(Tk):
        return neu.worldP[hb] + Tk * H

    c = np.arange(N) * KEY_FINE
    edge = np.minimum(c, SEG - c)
    wb = 1.0 - smoothstep(np.clip(edge / BOUNDARY_COUNTS, 0, 1))   # 1 at the loop point, 0 from 2 counts away
    near_edge = edge[:U] <= PLANT_COUNTS
    # raw feet and their targets
    raw_lift = 0.0
    for L in legs:
        P = np.empty((N, 3))
        for k in range(N):
            pu = hips_pos(T[k]) + Wc[k, 0] @ L["tu"]
            pk = pu + Wc[k, L["cu"]] @ L["tl"]
            P[k] = pk + Wc[k, L["cl"]] @ L["tf"]
        L["raw"] = P
        raw_lift = max(raw_lift, float(((P[:U, 1] - L["nf"][1]) / H).max()))
    step = raw_lift > STEP_MIN
    for L in legs:
        o = L["raw"][:U] - L["nf"]
        oxz = o[:, [0, 2]] / H
        m = np.linalg.norm(oxz, axis=1).max()
        if m > FOOT_R:
            oxz *= FOOT_R / m
        lift = np.clip(o[:, 1] / H, 0.0, STEP_LIFT) if step else np.zeros(U)
        # both feet planted for the count around the loop point (a switch between motions must not slide a foot)
        lift[near_edge] = 0.0
        low = lift < LOW
        # a lift of fewer than 3 keys cannot move the foot without sliding near the floor: keep it planted
        for s, ln in _cyclic_runs(~low):
            if ln < 3:
                for d in range(ln):
                    low[(s + d) % U] = True
        xz = np.empty_like(oxz)
        lows = _cyclic_runs(low)
        if not lows:                      # never planted: hold the mean (the foot only goes up and down)
            xz[:] = oxz.mean(0)
        elif len(lows) == 1 and lows[0][1] == U:
            xz[:] = oxz.mean(0)           # always planted
        else:
            pins = []
            for s, ln in lows:
                ids = [(s + d) % U for d in range(ln)]
                pin = oxz[ids].mean(0)
                xz[ids] = pin
                pins.append((s, ln, pin))
            for r, (s, ln, pin) in enumerate(pins):          # the lifted run after each planted run
                s2, _, pin2 = pins[(r + 1) % len(pins)]
                a0 = s + ln                                  # first lifted key (unwrapped)
                b0 = s2 if s2 > s else s2 + U               # next planted key (unwrapped)
                span = b0 - a0                               # lifted keys a0 .. b0-1
                for d in range(span):
                    # first and last lifted keys hold the pins: the foot moves only well above the floor
                    w = 0.0 if span <= 2 else smoothstep(np.clip((d) / (span - 1), 0, 1))
                    xz[(a0 + d) % U] = pin * (1 - w) + pin2 * w
                    lift[(a0 + d) % U] = max(lift[(a0 + d) % U], LOW if d in (0, span - 1) else 1.5 * LOW)
        # the loop point (count 0) puts the foot on its neutral spot, so that any two motions meet in the same leg
        # pose (phrase switches blend them): a constant shift of the whole pattern, which does not slide
        xz = xz - xz[0]
        m = np.linalg.norm(xz, axis=1).max()
        if m > FOOT_R:
            xz *= FOOT_R / m
        tgt = np.empty((N, 3))
        tgt[:U, 0] = L["nf"][0] + xz[:, 0] * H
        tgt[:U, 2] = L["nf"][2] + xz[:, 1] * H
        tgt[:U, 1] = L["nf"][1] + lift * H
        tgt[U] = tgt[0]
        L["tgt"] = tgt
    # around the loop point the hips fade to a shared pose: centred, at BOUNDARY_Y (the same knee bend in every motion),
    # the pelvis turned to its neutral orientation (only the Hips global changes: the spine's globals, and so the
    # upper body, stay as they are)
    qn = quat_of(neu.worldR[hb])
    for k in range(N):
        qk = quat_of(Wc[k, 0])
        if np.dot(qk, qn) < 0:
            qk = -qk
        Wc[k, 0] = mat_of(slerp_q(qk, qn, wb[k]))
    T[:, 0] *= 1 - wb
    T[:, 2] *= 1 - wb
    T[:, 1] = T[:, 1] * (1 - wb) + BOUNDARY_Y * wb
    # hips drop where a leg cannot reach
    for k in range(N):
        drop = 0.0
        for L in legs:
            pu = hips_pos(T[k]) + Wc[k, 0] @ L["tu"]
            d = L["tgt"][k] - pu
            reach = REACH * (L["a"] + L["b"])
            h2 = d[0] ** 2 + d[2] ** 2
            if np.linalg.norm(d) > reach and h2 < reach ** 2:
                need = L["tgt"][k][1] + np.sqrt(reach ** 2 - h2)   # highest hip-joint height that still reaches
                drop = max(drop, pu[1] - need)
        T[k, 1] -= drop / H
    # two-bone IK
    for L in legs:
        a, b = L["a"], L["b"]
        for k in range(N):
            pu = hips_pos(T[k]) + Wc[k, 0] @ L["tu"]
            Gu, Gl = Wc[k, L["cu"]], Wc[k, L["cl"]]
            knee0 = pu + Gu @ L["tl"]
            t = L["tgt"][k]
            dv = t - pu
            d = float(np.clip(np.linalg.norm(dv), abs(a - b) + 1e-6, (a + b) - 1e-6))
            u = dv / np.linalg.norm(dv)
            x = (a * a - b * b + d * d) / (2 * d)
            r = np.sqrt(max(a * a - x * x, 0.0))
            # the knee points along the thigh's forward axis (the neutral forward carried by the thigh's rotation):
            # stable when the mocap leg is straight, where the mocap knee's direction is undefined and flips
            v = Gu @ L["fwd"]
            perp = v - np.dot(v, u) * u
            if np.linalg.norm(perp) < 1e-6:
                perp = knee0 - pu
                perp = perp - np.dot(perp, u) * u
            perp /= np.linalg.norm(perp)
            knee = pu + x * u + r * perp
            R1 = rot_between(Gu @ L["tl"], knee - pu)
            Gu2 = R1 @ Gu
            # the shin: the thigh's frame with the neutral knee, then a swing only - no twist of its own (a knee is a
            # hinge; the mocap's shin twist made the knee delta spin)
            Gl1 = Gu2 @ L["knee_n"]
            R2 = rot_between(Gl1 @ L["tf"], pu + u * d - knee)
            Wc[k, L["cu"]] = Gu2
            Wc[k, L["cl"]] = R2 @ Gl1
    Wc[-1] = Wc[0]
    T[-1] = T[0]
    err = max(float(np.linalg.norm(L["tgt"][k] - (hips_pos(T[k]) + Wc[k, 0] @ L["tu"] + Wc[k, L["cu"]] @ L["tl"]
                                                      + Wc[k, L["cl"]] @ L["tf"])) / H)
              for L in legs for k in range(N))
    return Wc, T, step, dict(raw_lift=raw_lift, ik_err=err, hips_drop=float(-T[:, 1].min()))


def build_segment(W, hips, ret, canon, chain, neu, f0, per_f, raw=False):
    """Keys every 0.25 count (+ 0.125 where needed), Euler (clamped) + raw, Hips translationH keys, and the dense
    reference. Loop closure over the whole segment: (a) the residual of the net pelvis yaw is removed by a linear yaw
    ramp of the whole body; (b) each joint's remaining end-vs-start mismatch is spread over the 8 counts:
    W'(c) = slerp(I, W(0) W(8)^-1, smoothstep(c/8)) W(c). Constant yaw so the pelvis faces front at count 0."""
    nf = int(round(SEG / KEY_FINE)) + 1
    cf = np.arange(nf) * KEY_FINE
    ff = np.round(f0 + cf * per_f).astype(int)
    fd = np.arange(f0, f0 + int(round(SEG * per_f)))
    yd = pelvis_yaw(W[fd], ret)
    Ry = rot_y(-np.radians(yd[0]))
    Ws = Ry @ W
    yd = pelvis_yaw(Ws[fd], ret)
    yk = pelvis_yaw(Ws[ff], ret)
    net = float(yk[-1] - yk[0])
    resid = net - 360 * np.round(net / 360)
    Wk = Ws[ff][:, canon]
    Wd = Ws[fd][:, canon]
    ramp = rot_y_batch(np.radians(-resid * cf / SEG))[:, None]
    Wc = ramp @ Wk
    s = smoothstep(cf / SEG)
    err = Wc[0] @ np.swapaxes(Wc[-1], -1, -2)
    Wc = rot_power(np.broadcast_to(err, Wc.shape), np.broadcast_to(s[:, None], Wc.shape[:2])) @ Wc
    Wc[-1] = Wc[0]
    closure = angle_deg(err)
    hb = neu.worldP[chain.bone[0]]
    hk = (Ry @ (hips[ff] - hips[ff[0]]).T).T
    T = np.zeros((nf, 3))
    for a in (0, 2):
        v = hk[:, a] - (hk[-1, a] - hk[0, a]) * cf / SEG
        T[:, a] = (v - v[:-1].mean()) / neu.H
    y = (hips[ff, 1] - hb[1]) / neu.H
    T[:, 1] = y + s * (y[0] - y[-1])
    Traw = T.copy()
    lim = RAW_MAX_H if raw else MAX_H   # raw: the recorded travel (the spike's +-1 h), no feet fixes, no smoothing
    T = np.clip(T, -lim, lim)
    T[-1] = T[0]
    W0, T0 = Wc, T
    # the least smoothing that keeps every joint under the calm speed (spec: test_library Calm, 360 deg/s)
    for sigma in ([0] if raw else SMOOTH_SIGMAS):
        if raw:
            Wc, T, step_motion, feet = W0, T0.copy(), False, dict(raw_lift=0.0, ik_err=0.0, hips_drop=0.0)
        else:
            Wc, T, step_motion, feet = fix_feet(smooth_globals(W0, sigma), T0, neu, chain)
        T = np.round(np.clip(T, -lim, lim), 4)
        T[-1] = T[0]
        Eraw, E, _ = chain.solve(Wc)
        E[-1] = E[0]
        q = quat_of(from_euler(E))
        step = lambda i, j: float(np.degrees(2 * np.arccos(np.clip(np.abs((q[i] * q[j]).sum(-1)), 0, 1))).max())
        keep, fine = [0], 0
        for i in range(0, nf - 1, 2):
            if step(i, i + 2) >= MAX_KEY_STEP:
                keep.append(i + 1)
                fine += 1
            keep.append(i + 2)
        max_step = max(step(a, b) for a, b in zip(keep, keep[1:]))
        k = np.array(keep)
        speed, sjoint = calm_speed(E[k], cf[k])
        if speed <= CALM_MAX:
            break
    return dict(cs=cf[k], E=E[k], Eraw=Eraw[k], Wk_raw=Wk[k], Wd=Wd, T=T[k], Traw=Traw[k], closure=closure,
                yaw=(float(yd.min()), float(yd.max())), net=net, resid=float(resid), fine=fine, max_step=max_step,
                fd=fd, per_f=per_f, step=step_motion, feet=feet, sigma=sigma, speed=speed, sjoint=sjoint)


def fidelity(chain, seg, tunings):
    """Angular error (deg) of each canonical joint's global vs the raw retarget: at keys, dense cubic, + post."""
    E = seg["E"]
    J = E.shape[1]
    kq = quat_of(from_euler(E))
    res = {}
    Gk, _ = chain.compose(kq)
    res["keys"] = angle_deg(np.einsum("nkji,nkjl->nkil", Gk, seg["Wk_raw"]))
    c = (seg["fd"] - seg["fd"][0]) / seg["per_f"]
    Qd = np.stack([catmull_general(seg["cs"], kq[:, j], c) for j in range(J)], 1)
    Gd, Ld = chain.compose(Qd)
    res["cubic"] = angle_deg(np.einsum("nkji,nkjl->nkil", Gd, seg["Wd"]))
    lq = quat_of(Ld)
    for name, (speed, tau) in tunings.items():
        pq = post_process(lq, 1.0 / FPS, speed, tau, loops=3)
        Gp = chain.from_locals(mat_of(pq))
        res[name] = angle_deg(np.einsum("nkji,nkjl->nkil", Gp, seg["Wd"]))
    return res


# ---------------------------------------------------------------- seamless raw loop (preview)
LOOP_BLEND_BEATS = 4


def loop_clip(W, hips, phase, bpm, ret, max_beats=None):
    """The whole clip as a seamless loop on the beat grid: it starts on the first beat; over its last LOOP_BLEND_BEATS
    beats the dancer blends (rotations by slerp, hips position linearly, smoothstep weight) into the clip's start, so he
    returns to where he began and the loop restarts from the same pose and spot. Length = whole beats.
    Returns W (L,B,3,3), hips (L,3)."""
    per = FPS * 60.0 / bpm
    f0 = int(round(phase * FPS))
    beats_total = int((len(W) - f0 - 1) / per)
    nb = LOOP_BLEND_BEATS
    m = beats_total - nb                       # beats in the loop
    if max_beats is not None:
        m = min(m, max_beats)
    if m < nb + 2:
        return W[f0:], hips[f0:]
    L = int(round(m * per))
    B = int(round(nb * per))
    # blend the LOCAL rotations (each joint against its parent: smaller differences than the globals) with one path
    # per joint: both sequences kept continuous in time, the hemisphere of the start chosen once at the first blend
    # frame - a per-frame shortest path flips where the two poses are ~180 deg apart
    ql = quat_of(ret.locals(W))
    qa = ql[f0 + L:f0 + L + B].copy()
    qb = ql[f0:f0 + B].copy()
    for seq in (qa, qb):
        for i in range(1, B):
            seq[i] = np.where(((seq[i] * seq[i - 1]).sum(-1) < 0)[..., None], -seq[i], seq[i])
    flip = (qa[0] * qb[0]).sum(-1) < 0
    qb[:, flip] *= -1
    Lo = ret.locals(W[f0:f0 + L])
    Ho = hips[f0:f0 + L].copy()
    for i in range(B):
        w = smoothstep(i / (B - 1))
        qq = qa[i] * (1 - w) + qb[i] * w          # nlerp along a continuous pair: no per-frame path choice
        Lo[i] = mat_of(qq / np.linalg.norm(qq, axis=-1, keepdims=True))
        Ho[i] = hips[f0 + L + i] * (1 - w) + hips[f0 + i] * w
    Wo = ret.from_locals(Lo)
    # frames 0..B-1 now run from the clip's end pose into its start: rotate the array so the loop plays the dance
    # first and this return last (frame L-1 -> frame 0 stays continuous)
    return np.concatenate([Wo[B:], Wo[:B]]), np.concatenate([Ho[B:], Ho[:B]])


# ---------------------------------------------------------------- JSON writing (copied from aistpp_to_content.py)
def fnum(v, nd):
    r = round(float(v), nd)
    if r == 0:
        return "0"
    if r == int(r):
        return str(int(r))
    return ("%.*f" % (nd, r)).rstrip("0").rstrip(".")


def motion_json(mid, tags, E, T, cs, dur=SEG):
    L = ['{', '  "schemaVersion": "3.1.0",', '  "id": "%s",' % mid, '  "kind": "tracks",', '  "category": "groove",',
         '  "tags": [%s],' % ", ".join('"%s"' % t for t in tags), '  "durationCounts": %s,' % fnum(dur, 3), '  "loop": true,',
         '  "requiredJoints": [%s],' % ", ".join('"%s"' % j for j in REQUIRED),
         '  "optionalJoints": [%s],' % ", ".join('"%s"' % j for j in OPTIONAL),
         '  "intensity": {"min": 1, "max": 1},', '  "tracks": [']
    tracks = []
    for j, (cname, _) in enumerate(CANON):
        tracks.append((cname, "rotationDeg", [[fnum(x, 1) for x in E[k, j]] for k in range(len(cs))]))
    tracks.append(("Hips", "translationH", [[fnum(x, 4) for x in T[k]] for k in range(len(cs))]))
    for ti, (jn, prop, vals) in enumerate(tracks):
        L.append('    {')
        L.append('      "joint": "%s",' % jn)
        L.append('      "property": "%s",' % prop)
        L.append('      "interpolation": "cubic",')
        L.append('      "keyframes": [')
        for k, v in enumerate(vals):
            L.append('        {"count": %s, "value": [%s]}%s' % (fnum(cs[k], 3), ", ".join(v), "," if k < len(vals) - 1 else ""))
        L.append('      ]')
        L.append('    }' + ("," if ti < len(tracks) - 1 else ""))
    L += ['  ]', '}', '']
    return "\n".join(L)


def phrase_json(pid, a, b, tags):
    return json.dumps({"schemaVersion": "3.1.0", "id": pid, "lengthCounts": 16, "tags": tags, "intensity": 0.8,
                       "energy": {"target": 0.6, "width": 1}, "repeat": {"min": 1, "max": 2}, "crossfadeCounts": 2,
                       "layers": [{"motion": a, "role": "primary", "start": 0, "end": 8},
                                  {"motion": b, "role": "primary", "start": 8, "end": 16}]}, indent=2) + "\n"


def style_json(sid, name, bpm_range, rates, phrases):
    # role "manual": never chosen automatically (it would win over the hand-made styles at their tempos); picked by
    # locking it in the figure's style menu
    return json.dumps({"schemaVersion": "3.1.0", "id": sid, "name": name, "role": "manual",
                       "bpmRange": {"min": bpm_range[0], "max": bpm_range[1]}, "countRates": rates,
                       "energy": {"target": 0.6, "width": 1},
                       "phrasePool": [{"phrase": p, "weight": 1} for p in phrases]}, indent=2) + "\n"


def write_index(path, add):
    with open(path, encoding="utf-8") as f:
        idx = json.load(f)
    for key, items in add.items():
        idx[key] = [it for it in idx[key] if not it.startswith("%s/%s/" % (key, NS)) and it != "%s/%s.json" % (key, NS)]
        for it in items:
            if it not in idx[key]:
                idx[key].append(it)
    q = lambda xs: ", ".join('"%s"' % x for x in xs)
    lines = ['{', '  "schemaVersion": "%s",' % idx["schemaVersion"], '  "tuning": "%s",' % idx["tuning"],
             '  "styles": [%s],' % q(idx["styles"]), '  "phrases": [']
    lines += ['    "%s"%s' % (p, "," if i < len(idx["phrases"]) - 1 else "") for i, p in enumerate(idx["phrases"])]
    lines += ['  ],', '  "motions": [']
    lines += ['    "%s"%s' % (p, "," if i < len(idx["motions"]) - 1 else "") for i, p in enumerate(idx["motions"])]
    lines += ['  ],', '  "characters": [%s]' % q(idx.get("characters", [])), '}', '']
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


# ---------------------------------------------------------------- raw preview clip
def clip_json(ret, L, hips_local, bpm, beats, label, slug):
    q = mat_to_quat(L)
    rot = np.round(q.reshape(-1), 3) + 0.0
    hp = np.round(hips_local.reshape(-1), 4) + 0.0
    clip = {"kind": "engine", "style": "rokoko.raw." + slug, "styleName": label, "bpm": round(float(bpm), 2),
            "counts": len(beats), "frames": int(L.shape[0]), "fps": FPS, "joints": ret.bones,
            "rot": "@ROT@", "hipsJoint": PFX + "Hips", "hips": "@HIPS@",
            "timeline": [{"frame": 0, "state": "Normal", "phrase": slug, "fading": False}], "beats": beats}
    s = json.dumps({"clips": [clip]}, separators=(",", ":"))
    fmt = lambda a: ",".join("%g" % v for v in a)
    return s.replace('"@ROT@"', "[" + fmt(rot) + "]").replace('"@HIPS@"', "[" + fmt(hp) + "]")


# ---------------------------------------------------------------- main
SOURCES = [("DancingMedium_mixamo.fbx", "dancing-medium", "Dancing Medium"),
           ("DancingwithDrink_mixamo.fbx", "with-drink", "Dancing with Drink"),
           ("DoTheRobot_mixamo.fbx", "robot", "Do the Robot"),
           ("DoTheTwist_mixamo.fbx", "twist", "Do the Twist"),
           ("GentleSwayingDancing_mixamo.fbx", "gentle-sway", "Gentle Swaying"),
           ("NPC_DancingParty_mixamo.fbx", "party", "NPC Dancing Party")]
NS = "rokoko"
SECOND_SEGMENTS = 4      # the clips with the best second window get two motions (6 + 4 = 10)


FULL_MAX_BEATS = 64      # the engine's motion limit (durationCounts <= 64)
FULL_KEY = 0.125         # counts between keys (a count = a beat), wider where a track would pass FULL_MAX_KEYS
FULL_MAX_KEYS = 256


# the user's mapping (2026-11-23): each recording into the music styles that fit its tempo and character
STYLE_MAP = {
    "house.style": ["party", "dancing-medium"],
    "deephouse.style": ["dancing-medium"],
    "hiphop.style": ["robot", "with-drink", "twist"],
    "chillout.style": ["gentle-sway", "with-drink"],
}
STEPS_PER_DANCE = 2


def update_style_pool(path, entries):
    """Rewrites the phrasePool of a hand-written style file: drops this converter's earlier entries (the rokoko
    namespace) and appends `entries` [(phrase id, weight)], keeping every other line as it is."""
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    a = next(i for i, l in enumerate(lines) if '"phrasePool"' in l)
    b = next(i for i in range(a + 1, len(lines)) if lines[i].strip().startswith("]"))
    mark = '"%s.' % NS
    pool = [l.rstrip().rstrip(",") for l in lines[a + 1:b] if l.strip() and mark not in l]
    pool += ['    {"phrase": "%s", "weight": %s}' % (p, fnum(w, 2)) for p, w in entries]
    lines[a + 1:b] = [l + ("," if i < len(pool) - 1 else "") for i, l in enumerate(pool)]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


def write_index_styles(path, styles):
    """Sets the index's style list (the one-line "styles" entry), keeping the rest of the file as it is."""
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    for i, l in enumerate(lines):
        if l.strip().startswith('"styles"'):
            lines[i] = '  "styles": [%s],' % ", ".join('"%s"' % s for s in styles)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


def write_full(a, clips, ret, chain, neu):
    """Per recording: the whole dance as one looping track motion (the seamless loop of the raw preview, count =
    beat) and its 1-2 most loopable 8-count steps (raw: no feet fixes, no smoothing), all tagged mocap. Phrases: the
    full dance, each step looped, and the two steps in turn. They join the pools of the music styles in STYLE_MAP
    (the user's mapping); there is no separate Rokoko style."""
    dance = os.path.join(a.repo, "content", "dance")
    for sub in ("motions", "phrases"):
        shutil.rmtree(os.path.join(dance, sub, NS), ignore_errors=True)
        os.makedirs(os.path.join(dance, sub, NS), exist_ok=True)
    old_style = os.path.join(dance, "styles", NS + ".json")
    if os.path.exists(old_style):
        os.remove(old_style)
    add = {"styles": [], "phrases": [], "motions": []}
    hb = neu.worldP[chain.bone[0]]
    phrases_of = {}

    def write_motion(rel, text):
        with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        add["motions"].append(rel)
        if len(text.encode()) > 1024 * 1024:
            raise SystemExit("motion file larger than 1 MB: " + rel)

    def write_phrase(pid, name, length, layers):
        ph = {"schemaVersion": "3.1.0", "id": pid, "name": name, "lengthCounts": length, "tags": ["rokoko", "mocap"],
              "intensity": 0.8, "energy": {"target": 0.6, "width": 1}, "repeat": {"min": 1, "max": 2},
              "crossfadeCounts": 2, "layers": layers}
        rel = "phrases/%s/%s.json" % (NS, pid.split(".", 1)[1])
        with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
            f.write(json.dumps(ph, indent=2) + "\n")
        add["phrases"].append(rel)

    print("\nRecorded dances (count = beat; full dance keys every %g count, at most %d per track):" % (
        FULL_KEY, FULL_MAX_KEYS))
    for c in clips:
        slug, label, bpm = c["slug"], c["label"], c["tm"]["bpm"]
        ids = []
        # the whole dance
        Wl, Hl = loop_clip(c["W"], c["hips"], c["phase"], bpm, ret, max_beats=FULL_MAX_BEATS)
        per = FPS * 60.0 / bpm
        m = int(round(len(Wl) / per))
        if m / FULL_KEY + 1 > FULL_MAX_KEYS:
            cs = np.round(np.arange(FULL_MAX_KEYS) * (m / (FULL_MAX_KEYS - 1)), 4)
        else:
            cs = np.arange(0, m + 1e-9, FULL_KEY)
        cs[-1] = m
        ff = np.clip(np.round(cs * per).astype(int), 0, len(Wl) - 1)
        ff[-1] = 0
        _, E, _ = chain.solve(Wl[ff][:, c["canon"]])
        E[-1] = E[0]
        T = np.zeros((len(cs), 3))
        T[:, 0] = (Hl[ff, 0] - Hl[0, 0]) / neu.H
        T[:, 2] = (Hl[ff, 2] - Hl[0, 2]) / neu.H
        T[:, 1] = (Hl[ff, 1] - hb[1]) / neu.H
        T = np.round(np.clip(T, -RAW_MAX_H, RAW_MAX_H), 4)
        T[-1] = T[0]
        mid = "%s.%s" % (NS, slug)
        write_motion("motions/%s/%s.json" % (NS, slug),
                     motion_json(mid, ["rokoko", "mocap", slug, "full-body"], E, T, cs, dur=m))
        pid = "%s.%s-full" % (NS, slug)
        write_phrase(pid, "%s (full dance)" % label, m, [{"motion": mid, "role": "primary", "start": 0, "end": m}])
        ids.append(pid)
        print("  %-26s %5.1f BPM  full dance %2d beats (%.1f s)" % (label, bpm, m, len(Wl) / FPS))
        # its steps: the most loopable 8-count windows of the recording
        beats_f = np.round(np.arange(c["phase"] * FPS, len(c["W"]) - 1, per)).astype(int)
        cands = candidates(c["W"], ret, c["canon"], c["body"], beats_f, per)
        chosen = pick(cands, STEPS_PER_DANCE) or pick(cands, 1)
        steps = []
        for n, (cd, relax) in enumerate(sorted(chosen, key=lambda x: x[0][1])):
            seg = build_segment(c["W"], c["hips"], ret, c["canon"], chain, neu, beats_f[cd[1]], per, raw=True)
            sid = "%s.%s-step-%d" % (NS, slug, n + 1)
            write_motion("motions/%s/%s-step-%d.json" % (NS, slug, n + 1),
                         motion_json(sid, ["rokoko", "mocap", slug, "full-body"], seg["E"], seg["T"], seg["cs"]))
            pid = "%s.%s-step-%d-loop" % (NS, slug, n + 1)
            write_phrase(pid, "%s step %d" % (label, n + 1), SEG,
                         [{"motion": sid, "role": "primary", "start": 0, "end": SEG}])
            ids.append(pid)
            steps.append(sid)
            print("    step %d: beat %d (%.2f s), loop mismatch mean %.1f deg" % (
                n + 1, cd[1], beats_f[cd[1]] / FPS, seg["closure"].mean()))
        if len(steps) == 2:
            pid = "%s.%s-steps" % (NS, slug)
            write_phrase(pid, "%s steps 1+2" % label, 2 * SEG,
                         [{"motion": steps[0], "role": "primary", "start": 0, "end": SEG},
                          {"motion": steps[1], "role": "primary", "start": SEG, "end": 2 * SEG}])
            ids.append(pid)
        phrases_of[slug] = ids
    for sid, slugs in STYLE_MAP.items():
        path = os.path.join(dance, "styles", sid.split(".")[0] + ".json")
        entries = [(p, 2) for sl in slugs for p in phrases_of.get(sl, [])]
        update_style_pool(path, entries)
        print("  %-16s + %d dances: %s" % (sid, len(entries), ", ".join(p for p, _ in entries)))
    index = os.path.join(dance, "index.json")
    write_index(index, add)
    with open(index, encoding="utf-8") as f:
        styles = [x for x in json.load(f)["styles"] if x != "styles/%s.json" % NS]
    write_index_styles(index, styles)
    print("wrote %d motions and %d phrases; updated %d style pools and index.json" % (
        len(add["motions"]), len(add["phrases"]), len(STYLE_MAP)))


def load_recordings(src, repo):
    """Reads and retargets the SOURCES recordings (FBX in `src`) onto our model in `repo`: the whole clips, before any
    looping or cutting. Returns (clips, ret, chain, neu, rig); clips = dicts with fn, slug, label, W, hips, tm, phase,
    body, canon (as main() used them). Prints the per-clip summary."""
    glb = os.path.join(repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
    rig = OurRig(glb)
    neu = Neutral(rig, glb)
    chain = Chain(rig, neu)
    print("our model: HeadTop_End height %.4f, rest toe %.4f, hips rest %s; neutral Idle_02 %s, H = %.4f" % (
        rig.height, rig.rest_toe, np.round(rig.hips_rest, 4), neu.clip, neu.H))
    clips = []
    ret = None
    for fn, slug, label in SOURCES:
        clip = load_clip(os.path.join(src, fn))
        if ret is None:
            ret = Retarget(rig, clip)
            print("retarget: %d bones (%d body); arm corrections (our A-pose -> their T-pose): %s" % (
                len(ret.bones), len(BODY), ", ".join("%s %.1f" % (b, d) for b, _, d in ret.report)))
            sc = clip["scene"]
            theirs = {m.name for m in sc.models.values() if m.name.startswith(PFX)}
            ours = {n for n in rig.g["names"] if n.startswith(PFX)}
            print("bones: ours %d mixamorig, theirs %d; only theirs: %s; only ours: %s" % (
                len(ours), len(theirs), sorted(theirs - ours), sorted(ours - theirs)))
        body = [ret.index[PFX + b] for b in BODY]
        canon = [ret.index[PFX + b] for _, b in CANON]
        sc = clip["scene"]
        rp = clip["restP"]
        rest_h = rp[PFX + "HeadTop_End"][1] - min(rp[PFX + n][1] for n in ("LeftToe_End", "RightToe_End"))
        W, hips, k = ret.world(clip)
        # face front at frame 0 (yaw only), as the AIST preview
        y0 = pelvis_yaw(W[:1], ret)[0]
        Ry = rot_y(-np.radians(y0))
        W = Ry @ W
        hips = (Ry @ (hips - rig.hips_rest).T).T + rig.hips_rest
        log = []
        W, gl = repair_glitches(W, ret, body, log, slug)
        P = ret.fk(W, hips)
        low = np.min(np.stack([P[i][:, 1] for i in rig.toes]), axis=0)
        dy = rig.rest_toe - np.percentile(low, 5)
        hips[:, 1] += dy
        P = ret.fk(W, hips)
        head = P[rig.g["index"][PFX + "HeadTop_End"]][:, 1]
        tm = tempo(hips[:, 1], W, body)
        phase, depth = beat_phase(hips[:, 1], FPS, tm["bpm"])
        print("\n=== %s (%s): FBX %d, unit %g cm, %d keys at %.2f fps (TimeMode %d), %.2f s -> %d frames at %d fps" % (
            label, fn, sc.version, sc.unit_scale, len(clip["tk"]), 1.0 / float(np.median(np.diff(clip["tk"]))),
            sc.time_mode, clip["tk"][-1], len(W), FPS))
        print("  their rest height (HeadTop_End - toe end) %.1f cm; scale %.5f model units per cm; hips anchor %+.4f; "
              "our head top during the clip %.3f..%.3f (rest %.3f); start yaw %.1f deg" % (
                  rest_h, k, dy, head.min(), head.max(), rig.height, y0))
        print("  glitches: %d spans repaired, max body step %.1f -> %.1f deg/frame" % (gl["spans"], gl["before"], gl["after"]))
        for line in log:
            print("    " + line)
        print("  tempo %.1f BPM (motion period %.1f BPM x %g), confidence %.2f; own peaks: hips %.1f @%.2f, energy "
              "%.1f @%.2f; combined runner-up %.1f @%.2f; beat phase %.3f s (depth %.3f)" % (
                  tm["bpm"], tm["raw"], 2.0 ** tm["octaves"], tm["conf"], *tm["hips"], *tm["energy"], *tm["alt"],
                  phase, depth))
        clips.append(dict(fn=fn, slug=slug, label=label, W=W, hips=hips, tm=tm, phase=phase, body=body, canon=canon))
    return clips, ret, chain, neu, rig


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--preview", help="write the raw-replay preview into this folder")
    ap.add_argument("--write", action="store_true", help="write the content files and the index")
    ap.add_argument("--full", action="store_true",
                    help="with --write: each whole dance as one looping motion (the raw retarget, no feet or speed "
                         "fixes; tag mocap), one phrase per dance, instead of the 8-count segments")
    a = ap.parse_args()
    glb = os.path.join(a.repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
    tunings = {"post-default": (720.0, 0.09), "post-loose": (3600.0, 0.03)}
    clips, ret, chain, neu, rig = load_recordings(a.src, a.repo)

    # ---------------- raw preview
    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        shutil.copyfile(os.path.join(a.repo, "docs", "dance", "preview", "index.html"), os.path.join(a.preview, "index.html"))
        shutil.copyfile(glb, os.path.join(a.preview, "model.glb"))
        with open(os.path.join(a.preview, "preview.json"), "w") as f:
            json.dump({"format": 2, "model": "skeleton-30k-slim.glb", "activity": 0.65, "clips": []}, f)
        for old in glob.glob(os.path.join(a.preview, "preview-engine-*.json")):
            os.remove(old)
        files = []
        R0, T0 = ret.hips_parent
        for n, c in enumerate(clips):
            Wl, Hl = loop_clip(c["W"], c["hips"], c["phase"], c["tm"]["bpm"], ret)
            L = ret.locals(Wl)
            hl = (R0.T @ (Hl - T0).T).T
            dur = len(Wl) / FPS
            # the loop starts B frames after the first beat: the beat grid starts at -B (mod one beat)
            per_s = 60.0 / c["tm"]["bpm"]
            off = (-int(round(LOOP_BLEND_BEATS * FPS * per_s)) / FPS) % per_s
            beats = [round(float(t), 3) for t in np.arange(off, dur, per_s)]
            text = clip_json(ret, L, hl, c["tm"]["bpm"], beats, "Rokoko raw: %s %.0f" % (c["label"], c["tm"]["bpm"]), c["slug"])
            if len(text) >= 16000000:
                raise SystemExit("clip too large")
            out = "preview-engine-%d.json" % n
            with open(os.path.join(a.preview, out), "w") as f:
                f.write(text)
            files.append(out)
        with open(os.path.join(a.preview, "preview-engines.json"), "w") as f:
            json.dump({"files": files}, f)
        print("\nraw preview:", a.preview)
        for fn in sorted(os.listdir(a.preview)):
            print("%10d  %s" % (os.path.getsize(os.path.join(a.preview, fn)), fn))

    if a.write and a.full:
        write_full(a, clips, ret, chain, neu)
        return

    # ---------------- segments
    print("\nSegments (8 counts from a beat; selection: end-vs-start mismatch <= 35 deg mean, yaw residual <= 30 deg, "
          "relaxed x1.5/x2/x3):")
    plan = []
    for c in clips:
        per_f = FPS * 60.0 / c["tm"]["bpm"]
        beats_f = np.round(np.arange(c["phase"] * FPS, len(c["W"]) - 1, per_f)).astype(int)
        cands = candidates(c["W"], ret, c["canon"], c["body"], beats_f, per_f)
        two = pick(cands, 2)
        one = pick(cands, 1)
        c.update(per_f=per_f, beats_f=beats_f, two=two, one=one, ncand=len(cands))
        plan.append(c)
    ranked = sorted([c for c in plan if c["two"]], key=lambda c: (max(r for _, r in c["two"]), c["two"][1][0][2]))
    second = {c["slug"] for c in ranked[:SECOND_SEGMENTS]}
    dance = os.path.join(a.repo, "content", "dance")
    add = {"styles": [], "phrases": [], "motions": []}
    if a.write:   # this converter's earlier output only (the rokoko namespace); the index is rewritten below
        for sub in ("motions", "phrases"):
            shutil.rmtree(os.path.join(dance, sub, NS), ignore_errors=True)
        old_style = os.path.join(dance, "styles", NS + ".json")
        if os.path.exists(old_style):
            os.remove(old_style)
    allE, allEraw, allT, allTraw, fid, motions = [], [], [], [], [], []
    for c in plan:
        chosen = c["two"] if c["slug"] in second else c["one"]
        if not chosen:
            print("  %s: no loopable window" % c["slug"])
            continue
        ids = []
        for n, (cd, relax) in enumerate(sorted(chosen, key=lambda x: x[0][1])):
            b = cd[1]
            seg = build_segment(c["W"], c["hips"], ret, c["canon"], chain, neu, c["beats_f"][b], c["per_f"])
            mid = "%s.%s-%d" % (NS, c["slug"], n + 1)
            if seg["speed"] > CALM_MAX:
                print("  %s: SKIPPED - %.0f deg/s (%s) at %.0f BPM even with the strongest smoothing" % (
                    mid, seg["speed"], seg["sjoint"], CALM_BPM))
                continue
            ids.append(mid)
            print("  %s: beat %d (t = %.2f..%.2f s at %.1f BPM), mean joint speed %.0f deg/s, pelvis yaw %.0f..%.0f deg "
                  "(net %+.0f, full turns %d, residual removed %+.0f), mismatch spread over 8 counts: mean %.1f max %.1f deg, "
                  "%d keys (%d at 0.125), max key step %.1f deg (limits x%.1f, %d candidates)" % (
                      mid, b, c["beats_f"][b] / FPS, (c["beats_f"][b] + SEG * c["per_f"]) / FPS, c["tm"]["bpm"],
                      cd[0] * FPS, seg["yaw"][0], seg["yaw"][1], seg["net"], int(np.round(seg["net"] / 360)), seg["resid"],
                      seg["closure"].mean(), seg["closure"].max(), len(seg["cs"]), seg["fine"], seg["max_step"], relax,
                      c["ncand"]))
            print("    feet: %s (raw lift %.3f h), hips drop %.3f h, IK residual %.4f h; smoothing sigma %g keys, "
                  "max joint speed at %.0f BPM %.0f deg/s (%s)%s" % (
                      "step motion" if seg["step"] else "both feet planted", seg["feet"]["raw_lift"],
                      seg["feet"]["hips_drop"], seg["feet"]["ik_err"], seg["sigma"], CALM_BPM, seg["speed"],
                      seg["sjoint"], "" if seg["speed"] <= CALM_MAX else "  ** OVER THE CALM LIMIT **"))
            allE.append(seg["E"][:-1]); allEraw.append(seg["Eraw"][:-1])
            allT.append(seg["T"][:-1]); allTraw.append(seg["Traw"][:-1])
            fid.append(fidelity(chain, seg, tunings))
            motions.append((mid, c["slug"]))
            if a.write:
                rel = "motions/%s/%s-%d.json" % (NS, c["slug"], n + 1)
                os.makedirs(os.path.join(dance, "motions", NS), exist_ok=True)
                with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                    f.write(motion_json(mid, ["rokoko", c["slug"], "full-body"] + (["step"] if seg["step"] else []), seg["E"], seg["T"], seg["cs"]))
                add["motions"].append(rel)
        c["ids"] = ids

    # ---------------- clamping report
    Er, Ec = np.concatenate(allEraw), np.concatenate(allE)
    ex = np.maximum(np.abs(Er) - MAX_DEG, 0)
    print("\nEuler clamping (each component to +-%d; %d keys per joint over all motions, last key excluded):" % (MAX_DEG, Er.shape[0]))
    anyc = False
    for j, (cn, _) in enumerate(CANON):
        m = (ex[:, j] > 0.05).any(-1)
        if m.any():
            anyc = True
            print("  %-14s %5.1f%% keys, max over %.1f deg" % (cn, 100 * m.mean(), ex[:, j].max()))
    if not anyc:
        print("  no component clamped (Euler x is in [-90, 90] by construction, y and z in [-180, 180])")
    Tr = np.concatenate(allTraw)
    tex = np.maximum(np.abs(Tr) - MAX_H, 0)
    print("  Hips translationH clamped (+-0.1 H): x %d, y %d, z %d of %d keys; max over %.3f H; raw ranges x %.3f..%.3f "
          "y %.3f..%.3f z %.3f..%.3f H" % (*(int((tex[:, k] > 1e-4).sum()) for k in range(3)), len(Tr), tex.max(),
                                           Tr[:, 0].min(), Tr[:, 0].max(), Tr[:, 1].min(), Tr[:, 1].max(),
                                           Tr[:, 2].min(), Tr[:, 2].max()))
    # ---------------- fidelity
    cols = ["keys", "cubic"] + list(tunings)
    print("\nFidelity: per-joint global angle error vs the raw retarget, deg (mean / max over all motions):")
    print("  %-14s" % "joint" + "".join("%16s" % c for c in cols))
    for j, (cn, _) in enumerate(CANON):
        row = []
        for col in cols:
            v = np.concatenate([r[col][:, j] for r in fid])
            row.append("%6.1f /%6.1f" % (v.mean(), v.max()))
        print("  %-14s" % cn + "".join("%16s" % r for r in row))
    row = []
    for col in cols:
        v = np.concatenate([r[col].reshape(-1) for r in fid])
        row.append("%6.1f /%6.1f" % (v.mean(), v.max()))
    print("  %-14s" % "ALL" + "".join("%16s" % r for r in row))
    print("  per motion (ALL joints, cubic / post-loose mean, max):")
    for (mid, _), r in zip(motions, fid):
        print("    %-26s cubic %5.1f / %5.1f   post-loose %5.1f / %5.1f" % (
            mid, r["cubic"].mean(), r["cubic"].max(), r["post-loose"].mean(), r["post-loose"].max()))

    # ---------------- phrases and the style
    with_two = [c for c in plan if len(c.get("ids", [])) == 2]
    singles = [c["ids"][0] for c in plan if len(c.get("ids", [])) == 1]
    phrases = []
    for c in with_two:
        phrases.append(("%s-eight" % c["slug"], c["ids"][0], c["ids"][1]))
    for i in range(0, len(singles) - 1, 2):
        phrases.append(("%s-and-%s" % (singles[i].split(".")[1].rsplit("-", 1)[0], singles[i + 1].split(".")[1].rsplit("-", 1)[0]),
                        singles[i], singles[i + 1]))
    if len(singles) % 2:
        phrases.append(("%s-and-%s" % (singles[-1].split(".")[1].rsplit("-", 1)[0], with_two[0]["slug"]), singles[-1], with_two[0]["ids"][0]))
    bpms = [c["tm"]["bpm"] for c in plan]
    lo, hi = int(np.floor(min(bpms) / 5) * 5 - 5), int(np.ceil(max(bpms) / 5) * 5 + 5)
    rates = [1, 0.5] if max(bpms) / min(bpms) > 1.3 else [1]
    print("\nphrases:", ", ".join("%s.%s (%s, %s)" % (NS, p, x, y) for p, x, y in phrases))
    print("style %s.style \"Rokoko\": bpmRange %d-%d, countRates %s (measured %s)" % (
        NS, lo, hi, rates, ", ".join("%.1f" % b for b in bpms)))
    if a.write:
        os.makedirs(os.path.join(dance, "phrases", NS), exist_ok=True)
        pids = []
        for p, x, y in phrases:
            rel = "phrases/%s/%s.json" % (NS, p)
            pid = "%s.%s" % (NS, p)
            with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                f.write(phrase_json(pid, x, y, ["rokoko"]))
            add["phrases"].append(rel)
            pids.append(pid)
        rel = "styles/%s.json" % NS
        with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
            f.write(style_json(NS + ".style", "Rokoko", (lo, hi), rates, pids))
        add["styles"].append(rel)
        write_index(os.path.join(dance, "index.json"), add)
        print("wrote", sum(len(v) for v in add.values()), "files and updated index.json")


if __name__ == "__main__":
    main()
