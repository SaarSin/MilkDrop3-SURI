"""Spike: express AIST++ dances as phase-17 dance-engine CONTENT (track motions, phrases, a style), no engine changes.

For each source dance it picks three energetic 8-count segments (starting on a beat), retargets the SMPL motion onto
content/models/skeleton/skeleton-30k-slim.glb (the method of the dance-lab aistpp_to_preview.py spike, copied here)
and writes one `"kind": "tracks"` motion per segment: a rotationDeg track for every mapped canonical joint and a Hips
translationH track, keys every 0.25 count, cubic, as deltas from the engine's neutral pose N (spec 6.1, 6.4).
It then writes three 16-count phrases and one style per source and adds them to content/dance/index.json, and reports
the Euler clamping (each component to +-180, spec 4.4 after suri/p17-free-facing) and a fidelity check (the motions composed by the engine's
rules in Python, against the raw retarget).

Licence: the AIST++ annotations are licensed by Google LLC under CC BY 4.0, so the generated content may be shipped
with attribution (see content/PROVENANCE.md). Only the motion data is used: no video, image or music from the AIST
Dance Video Database.

Usage (python -I):
  aistpp_to_content.py --motions <aistpp/motions> --repo <worktree> [--write] [--loose-only]
"""
import argparse
import io
import json
import os
import pickle
import struct

import numpy as np

# ---------------------------------------------------------------- restricted pickle loading
_NP_CORE = np._core.multiarray if hasattr(np, "_core") else np.core.multiarray
_ALLOWED = {
    ("numpy.core.multiarray", "_reconstruct"): _NP_CORE._reconstruct,
    ("numpy._core.multiarray", "_reconstruct"): _NP_CORE._reconstruct,
    ("numpy.core.multiarray", "scalar"): _NP_CORE.scalar,
    ("numpy._core.multiarray", "scalar"): _NP_CORE.scalar,
    ("numpy", "ndarray"): np.ndarray,
    ("numpy", "dtype"): np.dtype,
    ("builtins", "dict"): dict,
    ("builtins", "list"): list,
    ("builtins", "tuple"): tuple,
    ("builtins", "float"): float,
    ("builtins", "int"): int,
}


class _NumpyOnly(pickle.Unpickler):
    def find_class(self, module, name):
        try:
            return _ALLOWED[(module, name)]
        except KeyError:
            raise pickle.UnpicklingError("refused global %s.%s" % (module, name)) from None


def load_motion(path):
    with open(path, "rb") as f:
        d = _NumpyOnly(io.BytesIO(f.read())).load()
    poses = np.asarray(d["smpl_poses"], dtype=np.float64).reshape(-1, 24, 3)
    trans = np.asarray(d["smpl_trans"], dtype=np.float64).reshape(-1, 3)
    scale = float(np.asarray(d["smpl_scaling"]).reshape(-1)[0])
    return poses, trans, scale, d


# ---------------------------------------------------------------- rotation math (matrices; quaternions are x,y,z,w)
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


def angle_deg(R):
    return np.degrees(np.arccos(np.clip((np.trace(R, axis1=-2, axis2=-1) - 1) / 2, -1, 1)))


# ---------------------------------------------------------------- GLB (rest pose of the node hierarchy)
def load_glb_nodes(path):
    with open(path, "rb") as f:
        b = f.read()
    magic = struct.unpack_from("<I", b, 0)[0]
    if magic != 0x46546C67:
        raise ValueError("not a GLB")
    ln, typ = struct.unpack_from("<II", b, 12)
    if typ != 0x4E4F534A:
        raise ValueError("first GLB chunk is not JSON")
    j = json.loads(b[20:20 + ln])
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

    def solve(i):                                           # scales on this rig are ~1: kept for positions only
        if worldR[i] is not None:
            return
        p = parent.get(i)
        if p is None:
            worldR[i], worldP[i] = localR[i], localT[i]
        else:
            solve(p)
            worldR[i] = worldR[p] @ localR[i]
            worldP[i] = worldP[p] + worldR[p] @ (localS[p] * localT[i])
    for i in range(len(nodes)):
        solve(i)
    return dict(names=names, parent=parent, localR=localR, localT=localT, worldR=worldR, worldP=worldP,
                index={n: i for i, n in enumerate(names)})


# ---------------------------------------------------------------- SMPL -> Mixamo mapping
SMPL_PARENT = [-1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 12, 13, 14, 16, 17, 18, 19, 20, 21]
UP, DOWN = np.array([0, 1.0, 0]), np.array([0, -1.0, 0])
LEFT, RIGHT = np.array([1.0, 0, 0]), np.array([-1.0, 0, 0])   # SMPL and the model: +X is the figure's left
FWD = np.array([0, 0, 1.0])
# mixamo bone, SMPL joint, mixamo child that defines the bone direction (None: no correction), SMPL T-pose direction.
# Feet/toes: the SMPL T-pose foot is not exactly forward; the model's own rest foot direction is kept (None).
MAP = [
    ("Hips", 0, None, None),
    ("Spine", 3, "Spine1", UP), ("Spine1", 6, "Spine2", UP), ("Spine2", 9, "Neck", UP),
    ("Neck", 12, "Head", UP), ("Head", 15, "HeadTop_End", UP),
    ("LeftUpLeg", 1, "LeftLeg", DOWN), ("LeftLeg", 4, "LeftFoot", DOWN),
    ("LeftFoot", 7, None, None), ("LeftToeBase", 10, None, None),
    ("RightUpLeg", 2, "RightLeg", DOWN), ("RightLeg", 5, "RightFoot", DOWN),
    ("RightFoot", 8, None, None), ("RightToeBase", 11, None, None),
    ("LeftShoulder", 13, "LeftArm", LEFT), ("LeftArm", 16, "LeftForeArm", LEFT),
    ("LeftForeArm", 18, "LeftHand", LEFT), ("LeftHand", 20, "LeftHandMiddle1", LEFT),
    ("RightShoulder", 14, "RightArm", RIGHT), ("RightArm", 17, "RightForeArm", RIGHT),
    ("RightForeArm", 19, "RightHand", RIGHT), ("RightHand", 21, "RightHandMiddle1", RIGHT),
]
# Corrections are applied only where the model's rest differs from a T-pose by pose, not by skeleton definition: the
# A-pose arms. Spine, neck, head and legs of the model are upright like the SMPL T-pose (their few-degree differences
# match SMPL's own template geometry), and the Mixamo shoulder bone points backwards by definition.
CORRECTED = {"LeftArm", "LeftForeArm", "LeftHand", "RightArm", "RightForeArm", "RightHand"}
PFX = "mixamorig:"
SMPL_LEG = 0.80          # approx. SMPL neutral hip joint -> ankle length (m), scales the root motion to the model


class Rig:
    def __init__(self, glb_path):
        g = self.g = load_glb_nodes(glb_path)
        ix = g["index"]
        self.bones = [ix[PFX + m[0]] for m in MAP]
        self.smpl = [m[1] for m in MAP]
        self.corr, self.report = [], []
        for (name, sj, child, tdir), bi in zip(MAP, self.bones):
            if child is None:
                self.corr.append(np.eye(3))
                d = None
                kids = [c for c, p in g["parent"].items() if p == bi and g["names"][c].startswith(PFX)]
                if len(kids) == 1:
                    d = g["worldP"][kids[0]] - g["worldP"][bi]
                    self.report.append((name, d / np.linalg.norm(d), 0.0))
                continue
            d = g["worldP"][ix[PFX + child]] - g["worldP"][bi]
            d /= np.linalg.norm(d)
            C = rot_between(d, tdir)
            self.report.append((name, d, float(angle_deg(C)) if name in CORRECTED else -float(angle_deg(C))))
            self.corr.append(C if name in CORRECTED else np.eye(3))
        self.mparent = []
        for bi in self.bones:
            p = g["parent"].get(bi)
            if p in self.bones:
                self.mparent.append(self.bones.index(p))
            else:
                assert np.allclose(g["worldR"][p], np.eye(3)), "unmapped parent with a rotation"
                self.mparent.append(-1)
        self.hips_rest = g["worldP"][ix[PFX + "Hips"]].copy()
        self.leg_len = (np.linalg.norm(g["worldP"][ix[PFX + "LeftLeg"]] - g["worldP"][ix[PFX + "LeftUpLeg"]]) +
                        np.linalg.norm(g["worldP"][ix[PFX + "LeftFoot"]] - g["worldP"][ix[PFX + "LeftLeg"]]))
        self.height = g["worldP"][ix[PFX + "HeadTop_End"]][1]
        n = len(g["names"])
        self.order = sorted(range(n), key=self._depth)

    def _depth(self, i):
        d = 0
        while i in self.g["parent"]:
            i = self.g["parent"][i]
            d += 1
        return d

    def retarget(self, G):
        """G: (N,24,3,3) SMPL global joint rotations (model world axes). Returns local rotations (N,len(MAP),3,3):
        world(bone) = G_j * C_b * W_rest(b); local = world(parent)^-1 * world(bone)."""
        g = self.g
        N = G.shape[0]
        W = np.empty((N, len(MAP), 3, 3))
        for k, (bi, sj, C) in enumerate(zip(self.bones, self.smpl, self.corr)):
            W[:, k] = G[:, sj] @ (C @ g["worldR"][bi])
        L = np.empty_like(W)
        for k, p in enumerate(self.mparent):
            L[:, k] = W[:, k] if p < 0 else np.swapaxes(W[:, p], -1, -2) @ W[:, k]
        return L

    def fk(self, L, hips):
        """World positions of every node for the mapped bones' local rotations L and the hips translations."""
        g = self.g
        N = L.shape[0]
        loc = {bi: k for k, bi in enumerate(self.bones)}
        R, P = {}, {}
        for i in self.order:
            p = g["parent"].get(i)
            lr = L[:, loc[i]] if i in loc else np.broadcast_to(g["localR"][i], (N, 3, 3))
            lt = hips if g["names"][i] == PFX + "Hips" else np.broadcast_to(g["localT"][i], (N, 3))
            if p is None:
                R[i], P[i] = lr, lt
            else:
                R[i] = R[p] @ lr
                P[i] = P[p] + np.einsum("nij,nj->ni", R[p], lt)
        return P


def smpl_globals(poses):
    R = axis_angle_to_mat(poses)                            # (N,24,3,3) local rotations, rest = identity (T-pose)
    G = np.empty_like(R)
    for j, p in enumerate(SMPL_PARENT):
        G[:, j] = R[:, j] if p < 0 else G[:, p] @ R[:, j]
    return G


# ---------------------------------------------------------------- tempo
GENRES = {"BR": "Break", "PO": "Pop", "LO": "Lock", "MH": "Middle hip-hop", "LH": "LA hip-hop", "HO": "House",
          "WA": "Waack", "KR": "Krump", "JS": "Street Jazz", "JB": "Ballet Jazz"}


def music_bpm(music):            # "mHO5" -> 135
    g, k = music[1:3], int(music[3:])
    return 110 + 5 * k if g == "HO" else 80 + 10 * k


def parse_name(fn):
    parts = os.path.basename(fn)[:-4].split("_")
    return dict(genre=parts[0][1:], sit=parts[1][1:], dancer=parts[3], music=parts[4], ch=parts[5])


def _detrend(y, fps):
    w = int(fps)
    return y - np.convolve(np.pad(y, w, mode="edge"), np.ones(w) / w, mode="same")[w:-w]


def tempo_estimate(y, fps, lo=60, hi=200):
    """Autocorrelation peaks of the detrended vertical root motion, as [(bpm, strength)], strongest first."""
    y = _detrend(y, fps)
    y = y - y.mean()
    n = len(y)
    f = np.fft.rfft(y, 2 * n)
    ac = np.fft.irfft(f * np.conj(f))[:n]
    ac /= ac[0] + 1e-12
    res = []
    for L in range(int(fps * 60 / hi), int(fps * 60 / lo) + 1):
        if 0 < L < n - 1 and ac[L] > ac[L - 1] and ac[L] >= ac[L + 1]:
            a, b, c = ac[L - 1], ac[L], ac[L + 1]
            den = a - 2 * b + c
            off = 0.5 * (a - c) / den if den != 0 else 0
            res.append((60 * fps / (L + off), float(b)))
    res.sort(key=lambda r: -r[1])
    return res


def beat_phase(y, fps, bpm):
    """Phase (s, in [0, period)) of the lowest point of the period-folded vertical root motion (the 'down')."""
    y = _detrend(y, fps)
    per = 60.0 / bpm
    t = np.arange(len(y)) / fps
    nb = 12
    bins = ((t % per) / per * nb).astype(int) % nb
    prof = np.array([y[bins == b].mean() if np.any(bins == b) else 0 for b in range(nb)])
    return (np.argmin(prof) + 0.5) / nb * per, float(prof.max() - prof.min())


# ---------------------------------------------------------------- one clip


# ---------------------------------------------------------------- GLB data (accessors) and the engine's neutral pose
def glb_read(path):
    with open(path, "rb") as f:
        b = f.read()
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
MAX_DEG, MAX_H = 180.0, 0.1   # rotationDeg up to +-180 since suri/p17-free-facing (any facing)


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
    q = mat_to_quat(np.asarray(R).reshape(-1, 3, 3)).reshape(np.asarray(R).shape[:-2] + (4,))
    return q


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


class Chain:
    """For each canonical joint: the nearest canonical ancestor and the neutral locals of the bones between."""

    def __init__(self, rig, neu):
        g = rig.g
        ix = g["index"]
        self.bone = [ix[PFX + b] for _, b in CANON]
        self.mapk = [[m[0] for m in MAP].index(b) for _, b in CANON]
        self.par, self.M, self.RN = [], [], []
        for c, (name, b) in enumerate(CANON):
            bi = self.bone[c]
            p = g["parent"].get(bi)
            M = np.eye(3)
            while p is not None and p not in self.bone:
                M = neu.localR[p] @ M
                p = g["parent"].get(p)
            if p is None:
                self.par.append(-1)
            else:
                self.par.append(self.bone.index(p))
            self.M.append(M)
            self.RN.append(neu.localR[bi])

    def parent_rot(self, c, Gach):
        p = self.par[c]
        return self.M[c] if p < 0 else Gach[p] @ self.M[c]

    def solve(self, Wdes, clamp=True):
        """Deltas for desired globals Wdes (N,J,3,3), with each parent's FINAL (achieved) global (spec 6.4):
        global_j = D P R_N, so D = W P^-1... = W (P R_N)^-1. Returns raw Euler, clamped Euler, achieved globals."""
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
        """Globals for per-joint delta quaternions Q (N,J,4); also the model locals of the canonical bones."""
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


# ---------------------------------------------------------------- engine evaluation (motion.cpp, quat.cpp, compose.cpp)
def catmull_quats(keys_q, c):
    """Cubic track evaluation of a looping motion: keys every 0.25 count (n keys, first == last), counts c (M,)."""
    n = keys_q.shape[0]
    u = n - 1
    dur = u * 0.25
    c = np.mod(c, dur)
    k = np.minimum((c / 0.25).astype(int), u - 1)
    f = (c - k * 0.25) / 0.25
    q0, q1, q2, q3 = (keys_q[np.mod(k + o, u)] for o in (-1, 0, 1, 2))
    q1 = np.where(((q0 * q1).sum(-1) < 0)[..., None], -q1, q1)
    q2 = np.where(((q1 * q2).sum(-1) < 0)[..., None], -q2, q2)
    q3 = np.where(((q2 * q3).sum(-1) < 0)[..., None], -q3, q3)
    t = f[..., None]
    t2, t3 = t * t, t * t * t
    o = 0.5 * (2 * q1 + (-q0 + q2) * t + (2 * q0 - 5 * q1 + 4 * q2 - q3) * t2 + (-q0 + 3 * q1 - 3 * q2 + q3) * t3)
    return o / np.linalg.norm(o, axis=-1, keepdims=True)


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
            # slerp(L, tgt, s)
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


# ---------------------------------------------------------------- the sources and their segments
SOURCES = [
# bpmRange is the tempo the counts play at (the engine fits bpmS * countRate into it). User 2026-11-28 (AIST House "too
# fast" at 135): AIST House plays in half time - a count lasts two beats of 125-140 music, so its moves run at half the
# recorded speed; AIST Pop plays at its own tempo (80-100) and in half time on 160-200 music.
    dict(file="gPO_sFM_cAll_d10_mPO1_ch02.pkl", ns="aistpop", slug="hit", name="AIST Pop", bpm=90,
         bpmRange=(80, 100), rates=[1, 0.5], genre="pop", phrase="hits"),
    dict(file="gHO_sFM_cAll_d19_mHO5_ch06.pkl", ns="aisthouse", slug="groove", name="AIST House", bpm=135,
         bpmRange=(62.5, 70), rates=[0.5], genre="house", phrase="grooves"),
]
FPS = 60
SEG = 8          # counts per segment
STEP = 0.25      # counts between keys


GLITCH_DEG = 45.0       # a joint rotating more than this between two 60 fps frames is a fitting glitch (a spin is ~13)
TREND_SEC = 0.2


def yaw_of_R(R):
    f = np.einsum("...ij,j->...i", R, FWD)
    return np.arctan2(f[..., 0], f[..., 2])


def repair_glitches(R, fps=FPS, log=None, seq=""):
    """R: (N,24,3,3) SMPL local rotations (the pelvis local = its global). A glitch is a frame step where any joint's
    GLOBAL rotation turns more than GLITCH_DEG (a real spin is ~13 deg per 60 fps frame). Each glitch span (steps at
    most 2 frames apart), padded by a few good frames on each side, is replaced by an interpolation of ALL joints'
    local rotations between the good frame before and the good frame after it, so the globals stay smooth: the short
    slerp for every joint except the pelvis, whose yaw is interpolated linearly with the turn (short way or +-360k)
    closest to the yaw trend of the good frames within +-TREND_SEC around the span, and the rest of its rotation (yaw
    removed) by the short slerp. The padding grows on every pass until no glitch is left."""
    R = R.copy()
    N = R.shape[0]
    w = int(round(TREND_SEC * fps))
    final = {}
    for npass in range(10):
        G = globals_from_locals(R)
        st = angle_deg(np.einsum("nkji,nkjl->nkil", G[:-1], G[1:]))           # (N-1, 24): step f -> f+1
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
            t = np.arange(1, n) / n
            yu = np.degrees(np.unwrap(yaw_of_R(R[:, 0])))
            a0, a1 = max(0, g0 - w), min(N - 1, g1 + w)
            vb = (yu[g0] - yu[a0]) / max(1, g0 - a0)
            va = (yu[a1] - yu[g1]) / max(1, a1 - g1)
            expect = 0.5 * (vb + va) * n
            short = (np.degrees(yaw_of_R(R[g1, 0]) - yaw_of_R(R[g0, 0])) + 180) % 360 - 180
            dyaw = min([short + 360 * k for k in (-2, -1, 0, 1, 2)], key=lambda c: abs(c - expect))
            y0 = np.degrees(yaw_of_R(R[g0, 0]))
            Q0 = rot_y(-np.radians(y0)) @ R[g0, 0]
            Q1 = rot_y(-np.radians(y0 + dyaw)) @ R[g1, 0]
            rest = rot_power(np.broadcast_to(Q1 @ Q0.T, (n - 1, 3, 3)), t) @ Q0
            R[g0 + 1:g1, 0] = rot_y_batch(np.radians(y0 + dyaw * t)) @ rest
            for j in range(1, 24):
                D = R[g1, j] @ R[g0, j].T
                R[g0 + 1:g1, j] = rot_power(np.broadcast_to(D, (n - 1, 3, 3)), t) @ R[g0, j]
            jw = int(st[s0:s1 + 1].max(0).argmax())
            key = int(s0) // 30
            first = final.get(key, (None, float(st[s0:s1 + 1, jw].max()), SMPL_NAMES[jw]))
            final[key] = ("%s  t=%.3f..%.3f s (frames %d..%d, pass %d)  worst %-10s %3.0f deg/frame  -> pelvis yaw %+.0f deg "
                          "(short way %+.0f, trend %+.0f)" % (seq, g0 / fps, g1 / fps, g0, g1, npass + 1, first[2], first[1],
                                                              dyaw, short, expect), first[1], first[2])
    if log is not None:
        log.extend(v[0] for _, v in sorted(final.items()))
        G = globals_from_locals(R)
        st = angle_deg(np.einsum("nkji,nkjl->nkil", G[:-1], G[1:]))
        log.append("%s  after repair: max global step of any joint %.1f deg/frame" % (seq, float(st.max())))
    return R


SMPL_NAMES = ["pelvis", "l_hip", "r_hip", "spine1", "l_knee", "r_knee", "spine2", "l_ankle", "r_ankle", "spine3",
              "l_foot", "r_foot", "neck", "l_collar", "r_collar", "head", "l_shoulder", "r_shoulder", "l_elbow",
              "r_elbow", "l_wrist", "r_wrist", "l_hand", "r_hand"]


# arm twist: SMPL joint -> (bone axis in the joint's local frame at the T-pose rest, twist clamp deg)
ARM_TWIST = {13: (LEFT, 45.0), 14: (RIGHT, 45.0),           # collars
             16: (LEFT, 90.0), 17: (RIGHT, 90.0),           # shoulders (upper arm)
             18: (LEFT, 90.0), 19: (RIGHT, 90.0),           # elbows (forearm)
             20: (LEFT, 60.0), 21: (RIGHT, 60.0)}           # wrists (hand)
TWIST_LP_SEC = 0.05     # forward-backward one-pole, time constant (about a 0.1 s low-pass)


def _median5(x):
    p = np.pad(x, 2, mode="edge")
    return np.median(np.stack([p[i:i + len(x)] for i in range(5)]), 0)


def _lowpass_fb(x, fps, tau):
    a = 1 - np.exp(-1.0 / (fps * tau))
    y = x.copy()
    for i in range(1, len(y)):
        y[i] = y[i - 1] + a * (y[i] - y[i - 1])
    for i in range(len(y) - 2, -1, -1):
        y[i] = y[i + 1] + a * (y[i] - y[i + 1])
    return y


def filter_arm_twist(R, fps=FPS, log=None, seq=""):
    """Swing-twist split of each arm joint's local rotation about its bone axis: q = swing * twist. The twist angle is
    unwrapped, spikes removed (5-frame median), clamped to the joint's range and low-passed; the swing (the bone's
    direction) is kept as is."""
    R = R.copy()
    for j, (axis, lim) in ARM_TWIST.items():
        q = mat_to_quat(R[:, j])
        q[q[:, 3] < 0] *= -1
        tw = 2 * np.arctan2(q[:, :3] @ axis, q[:, 3])                       # twist angle (rad), (-2pi, 2pi)
        tw = np.degrees(np.unwrap(np.arctan2(np.sin(tw), np.cos(tw))))
        T0 = axis_angle_to_mat(np.radians(tw)[:, None] * axis)
        S = R[:, j] @ np.swapaxes(T0, -1, -2)                               # swing
        tm = _median5(tw)
        tc = np.clip(tm, -lim, lim)
        tl = _lowpass_fb(tc, fps, TWIST_LP_SEC)
        R[:, j] = S @ axis_angle_to_mat(np.radians(tl)[:, None] * axis)
        if log is not None:
            st0, st1 = np.abs(np.diff(tw)), np.abs(np.diff(tl))
            log.append("%s  %-10s twist raw %.0f..%.0f deg, clamped %d frames (+-%.0f), max twist step %.1f -> %.1f "
                       "deg/frame, max change %.1f deg" % (seq, SMPL_NAMES[j], tw.min(), tw.max(), int((np.abs(tm) > lim).sum()),
                                                           lim, st0.max(), st1.max(), np.abs(tl - tw).max()))
    return R


def filter_spikes(R, log=None, seq="", min_dev=5.0, ratio=4.0):
    """One-frame spikes only: a frame whose rotation is far from the midpoint of its two neighbours (more than min_dev
    and more than ratio x the joint's median deviation) is replaced by that midpoint. Not a general blur."""
    R = R.copy()
    total = 0
    for j in range(R.shape[1]):
        Rj = R[:, j]
        mid = rot_power(Rj[2:] @ np.swapaxes(Rj[:-2], -1, -2), np.full(len(Rj) - 2, 0.5)) @ Rj[:-2]
        dev = angle_deg(np.einsum("nji,njl->nil", mid, Rj[1:-1]))
        thr = max(min_dev, ratio * float(np.median(dev)))
        idx = np.where(dev > thr)[0]
        R[idx + 1, j] = mid[idx]
        total += len(idx)
        if log is not None and len(idx):
            log.append("%s  %-10s %d one-frame spikes replaced (threshold %.1f deg, max %.1f deg)" % (
                seq, SMPL_NAMES[j], len(idx), thr, float(dev[idx].max())))
    return R


def globals_from_locals(R):
    G = np.empty_like(R)
    for j, p in enumerate(SMPL_PARENT):
        G[:, j] = R[:, j] if p < 0 else G[:, p] @ R[:, j]
    return G


def prepare(path, rig, log=None, filt=True):
    """The whole dance at 60 fps: SMPL globals G (yawed to face +Z at frame 0) and the hips world positions, as in
    aistpp_to_preview.build_clip."""
    poses, trans, scale, _ = load_motion(path)
    seq = os.path.basename(path)[:-4]
    R = repair_glitches(axis_angle_to_mat(poses), log=log, seq=seq)
    if filt:
        R = filter_spikes(filter_arm_twist(R, log=log, seq=seq), log=log, seq=seq)
    G = globals_from_locals(R)
    fwd = G[0, 0] @ FWD
    Ry = rot_y(-np.arctan2(fwd[0], fwd[2]))
    G = Ry @ G
    tr = (Ry @ (trans / scale).T).T
    k = rig.leg_len / SMPL_LEG
    L = rig.retarget(G)
    N = len(G)
    hips = np.empty((N, 3))
    hips[:, 0] = k * (tr[:, 0] - tr[0, 0]) + rig.hips_rest[0]
    hips[:, 2] = k * (tr[:, 2] - tr[0, 2]) + rig.hips_rest[2]
    hips[:, 1] = k * tr[:, 1]
    ix = rig.g["index"]
    toes = [ix[PFX + n] for n in ("LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End")]
    rest_toe = min(rig.g["worldP"][i][1] for i in toes)
    P = rig.fk(L, hips)
    low = np.min(np.stack([P[i][:, 1] for i in toes]), axis=0)
    hips[:, 1] += rest_toe - np.percentile(low, 5)
    return G, hips


def world_targets(rig, chain, G):
    """Desired model globals of the canonical bones: W = G_smpl * C_b * W_rest(b) (the dance-lab retarget)."""
    out = np.empty((G.shape[0], len(CANON), 3, 3))
    for c, k in enumerate(chain.mapk):
        bi, sj, C = rig.bones[k], rig.smpl[k], rig.corr[k]
        out[:, c] = G[:, sj] @ (C @ rig.g["worldR"][bi])
    return out


def pick_segments(G, Wall, beats_f, per_f, n=3, max_close=35.0, max_resid=30.0, max_frame_step=45.0, min_spins=2):
    """Three non-overlapping 8-count windows starting on a beat: the most energetic (mean joint angular speed) among
    the loopable ones: the end pose close to the start pose (mean joint difference <= max_close deg) and the unwrapped
    net pelvis yaw close to a multiple of 360 (residual <= max_resid deg), so full spins are allowed. The limits are
    relaxed step by step when fewer than n windows qualify. Windows with a source glitch (any mapped joint rotating more
    than max_frame_step deg in one 60 fps frame, e.g. a 170 deg pelvis flip) are never used: the direction of such a
    flip is ambiguous, and the keys turn it into a long spin the wrong way."""
    sp = angle_deg(np.einsum("nkji,nkjl->nkil", G[:-1, :22], G[1:, :22])).mean(1)
    fstep = angle_deg(np.einsum("nkji,nkjl->nkil", G[:-1], G[1:])).max(1)   # SMPL globals, as the repair
    yaw_all = np.degrees(np.unwrap(np.arctan2(*np.einsum("nij,j->ni", G[:, 0], FWD)[:, [0, 2]].T)))
    cand = []
    for b, f0 in enumerate(beats_f):
        f1 = f0 + int(round(SEG * per_f))
        if f0 < FPS or f1 + 2 >= len(G):        # skip the first second (start pose) and the end
            continue
        if fstep[f0:f1 + 1].max() > max_frame_step:
            continue
        net = yaw_all[f1] - yaw_all[f0]
        resid = float(abs(net - 360 * np.round(net / 360)))
        close = float(angle_deg(Wall[f0] @ np.swapaxes(Wall[f1], -1, -2)).mean())
        cand.append((float(sp[f0:f1].mean()), b, close, resid, float(net)))
    cand.sort(reverse=True)
    pick = lambda c: dict(beat=c[1], energy=c[0], close=c[2], resid=c[3], net=c[4], relax=relax)
    for want_spins in (min_spins, 0):
        for relax in (1.0, 1.5, 2.0, 3.0):
            ok = [c for c in cand if c[2] <= max_close * relax and c[3] <= max_resid * relax]
            chosen = []
            for c in [c for c in ok if round(c[4] / 360) != 0]:      # at least one full turn
                if len(chosen) < want_spins and all(abs(c[1] - d[1]) >= SEG + 2 for d in chosen):
                    chosen.append(c)
            if len(chosen) < want_spins:
                continue
            for c in ok:
                if len(chosen) < n and all(abs(c[1] - d[1]) >= SEG + 2 for d in chosen):
                    chosen.append(c)
            if len(chosen) == n:
                return [pick(c) for c in chosen]
    raise SystemExit("not enough segments")


def rot_y_batch(a):
    c, s = np.cos(a), np.sin(a)
    o, l = np.zeros_like(a), np.ones_like(a)
    return np.stack([np.stack([c, o, s], -1), np.stack([o, l, o], -1), np.stack([-s, o, c], -1)], -2)


KEY_FINE = 0.125     # a key between two 0.25-count keys where a joint would step >= MAX_KEY_STEP
MAX_KEY_STEP = 120.0


def build_segment(rig, chain, neu, G, hips, f0, per_f, facing):
    """Keys every 0.25 count (+ 0.125 where needed), Euler (clamped) + raw, Hips translationH keys, and the dense
    reference for the fidelity check.
    Loop closure over the whole segment: (a) the residual of the net pelvis yaw (net - nearest multiple of 360) is
    removed by a linear yaw ramp of the whole body; (b) each joint's remaining end-vs-start mismatch is spread over
    the 8 counts: W'(c) = slerp(I, W(0) W(8)^-1, smoothstep(c/8)) W(c)."""
    nf = int(round(SEG / KEY_FINE)) + 1
    cf = np.arange(nf) * KEY_FINE
    ff = np.round(f0 + cf * per_f).astype(int)
    fd = np.arange(f0, f0 + int(round(SEG * per_f)))      # dense frames of one cycle
    yaw_of = lambda GG: np.degrees(np.unwrap(np.arctan2(*np.einsum("nij,j->ni", GG[:, 0], FWD)[:, [0, 2]].T)))
    yd = yaw_of(G[fd])
    if facing == "segment":     # constant yaw so the pelvis faces front at count 0; turns inside the segment are kept
        Ry = rot_y(-np.radians(yd[0]))
    else:                       # front = the clip's first frame
        Ry = np.eye(3)
    Gs = Ry @ G
    yd = yaw_of(Gs[fd])
    yk = yaw_of(Gs[ff])
    net = float(yk[-1] - yk[0])
    resid = net - 360 * np.round(net / 360)
    W = world_targets(rig, chain, Gs[ff])
    Wd = world_targets(rig, chain, Gs[fd])
    ramp = rot_y_batch(np.radians(-resid * cf / SEG))[:, None]                # (nf,1,3,3)
    Wc = ramp @ W
    s = smoothstep(cf / SEG)
    err = Wc[0] @ np.swapaxes(Wc[-1], -1, -2)                                  # (J,3,3)
    Wc = rot_power(np.broadcast_to(err, Wc.shape), np.broadcast_to(s[:, None], Wc.shape[:2])) @ Wc
    Wc[-1] = Wc[0]
    closure = angle_deg(err)
    Eraw, E, _ = chain.solve(Wc)
    E[-1] = E[0]
    # keys: every 0.25 count, plus the 0.125 key of an interval where any joint would step >= MAX_KEY_STEP
    q = quat_of(from_euler(E))
    step = lambda i, j: float(np.degrees(2 * np.arccos(np.clip(np.abs((q[i] * q[j]).sum(-1)), 0, 1))).max())
    keep, fine = [0], 0
    for i in range(0, nf - 1, 2):
        if step(i, i + 2) >= MAX_KEY_STEP:
            keep.append(i + 1)
            fine += 1
        keep.append(i + 2)
    max_step = max(step(a, b) for a, b in zip(keep, keep[1:]))
    # hips translationH (character space, in H): vertical vs the neutral hips, horizontal travel removed
    hb = neu.worldP[chain.bone[0]]
    hk = (Ry @ (hips[ff] - hips[ff[0]]).T).T
    T = np.zeros((nf, 3))
    for a in (0, 2):
        v = hk[:, a] - (hk[-1, a] - hk[0, a]) * cf / SEG
        T[:, a] = (v - v[:-1].mean()) / neu.H
    y = (hips[ff, 1] - hb[1]) / neu.H
    T[:, 1] = y + s * (y[0] - y[-1])
    Traw = T.copy()
    T = np.round(np.clip(T, -MAX_H, MAX_H), 4)
    T[-1] = T[0]
    k = np.array(keep)
    return dict(cs=cf[k], E=E[k], Eraw=Eraw[k], Wk_raw=W[k], Wd=Wd, T=T[k], Traw=Traw[k], closure=closure,
                yaw=(float(yd.min()), float(yd.max())), net=net, resid=float(resid), fine=fine, max_step=max_step,
                fd=fd, per_f=per_f)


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


def fidelity(chain, seg, tunings):
    """Angular error (deg) of each canonical joint's global vs the raw retarget: at keys, dense cubic, + post."""
    E = seg["E"]
    J = E.shape[1]
    kq = quat_of(from_euler(E))
    res = {}
    Gk, _ = chain.compose(kq)
    res["keys"] = angle_deg(np.einsum("nkji,nkjl->nkil", Gk, seg["Wk_raw"]))
    res["keys<6"] = res["keys"][seg["cs"] < SEG - 2]
    c = (seg["fd"] - seg["fd"][0]) / seg["per_f"]
    Qd = np.stack([catmull_general(seg["cs"], kq[:, j], c) for j in range(J)], 1)
    Gd, Ld = chain.compose(Qd)
    res["cubic"] = angle_deg(np.einsum("nkji,nkjl->nkil", Gd, seg["Wd"]))
    lq = quat_of(Ld)
    for name, (speed, tau) in tunings.items():
        pq = post_process(lq, 1.0 / FPS, speed, tau, loops=3)
        Gp = chain.from_locals(mat_of(pq))
        res[name] = angle_deg(np.einsum("nkji,nkjl->nkil", Gp, seg["Wd"]))
        res[name + "<6"] = res[name][c < SEG - 2]
    res["cubic<6"] = res["cubic"][c < SEG - 2]
    return res


# ---------------------------------------------------------------- jump measurement (engine semantics, from the JSON)
def load_track_motion(path):
    with open(path, encoding="utf-8") as f:
        m = json.load(f)
    tracks = {}
    for t in m["tracks"]:
        if t["property"] == "rotationDeg":
            cs = np.array([k["count"] for k in t["keyframes"]], dtype=np.float64)
            tracks[t["joint"]] = (cs, quat_of(from_euler(np.array([k["value"] for k in t["keyframes"]], dtype=np.float64))))
    return m["id"], tracks


def motion_deltas(tracks, c):
    Q = np.zeros((len(c), len(CANON), 4))
    Q[..., 3] = 1
    for j, (cn, _) in enumerate(CANON):
        if cn in tracks:
            Q[:, j] = catmull_general(tracks[cn][0], tracks[cn][1], c)
    return Q


def slerp_q(a, b, t):
    b = np.where(((a * b).sum(-1) < 0)[..., None], -b, b)
    d = np.clip((a * b).sum(-1), -1, 1)
    th = np.arccos(d)
    sn = np.sin(th)
    t = np.broadcast_to(t, d.shape)
    w0 = np.where(sn > 1e-6, np.sin((1 - t) * th) / np.maximum(sn, 1e-12), 1 - t)
    w1 = np.where(sn > 1e-6, np.sin(t * th) / np.maximum(sn, 1e-12), t)
    o = w0[..., None] * a + w1[..., None] * b
    return o / np.linalg.norm(o, axis=-1, keepdims=True)


def simulate(chain, layers, frames_c, tuning):
    """layers(c) -> (out_tracks, out_count, in_tracks, in_count, ramp) per frame (vectorised over frames_c): the
    composer's sweep (7.4/7.5: an outgoing tail at full weight on held regions, the incoming layer mixed in by its
    ramp, both under the parent's final global), then the 7.6 speed limit and smoothing. Returns the globals."""
    QA, QB, ramp = layers(frames_c)
    J = len(CANON)
    G, Loc = [None] * J, [None] * J
    for c in range(J):
        P = chain.parent_rot(c, G)
        PR = P @ chain.RN[c]
        rA = quat_of(np.swapaxes(P, -1, -2) @ mat_of(QA[:, c]) @ PR)
        rB = quat_of(np.swapaxes(P, -1, -2) @ mat_of(QB[:, c]) @ PR)
        r = slerp_q(rA, rB, ramp)
        Loc[c] = r
        G[c] = P @ mat_of(r)
    lq = np.stack(Loc, 1)
    pq = post_process(lq, 1.0 / FPS, tuning[0], tuning[1], loops=1)
    return chain.from_locals(mat_of(pq))


def steps(chain, G):
    """Per-frame steps (deg): the Hips facing yaw and the largest global rotation step of any canonical joint."""
    hipsN = chain.RN[0]                                     # Hips: parent = root (identity), so global N = R_N
    fwd = np.einsum("nij,j->ni", G[:, 0] @ hipsN.T, FWD)
    yaw = np.degrees(np.arctan2(fwd[:, 0], fwd[:, 2]))
    dy = np.abs((np.diff(yaw) + 180) % 360 - 180)
    dj = angle_deg(np.einsum("nkji,nkjl->nkil", G[:-1], G[1:])).max(1)
    return dy, dj, np.degrees(np.unwrap(np.radians(yaw)))


def half_turn(yu, cpf):
    """|facing change| over the next 0.5 count from each frame (deg): a sustained turn, not a one-frame step."""
    n = max(1, int(round(0.5 / cpf)))
    t = np.zeros(len(yu) - 1)
    t[:len(yu) - n] = np.abs(yu[n:] - yu[:-n])
    return t


def window_max(c, d, lo, hi, period):
    m = np.mod(c, period)
    sel = (m >= lo) & (m < hi) if lo >= 0 else (m >= period + lo) | (m < hi)
    return float(d[sel].max()) if sel.any() else 0.0


def measure(chain, dance, tuning, b_blend=0.5):
    rows = []
    for src in SOURCES:
        bpm = 0.5 * (src["bpmRange"][0] + src["bpmRange"][1])      # the preview plays the style's mid BPM
        cpf = bpm / 60.0 / FPS                                       # counts per frame
        mot = {}
        for n in range(1, 4):
            mid, tr = load_track_motion(os.path.join(dance, "motions", src["ns"], "%s-%d.json" % (src["slug"], n)))
            mot[mid] = tr
            kmax = 0.0
            for cs, kq in tr.values():
                kmax = max(kmax, float(np.degrees(2 * np.arccos(np.clip(np.abs((kq[:-1] * kq[1:]).sum(-1)), 0, 1))).max()))
            c = np.arange(int(3 * SEG / cpf)) * cpf                  # three cycles, the last two measured
            Q = motion_deltas(tr, c)
            G = simulate(chain, lambda cc, Q=Q: (Q, Q, np.zeros(len(cc))), c, tuning)
            dy, dj, yu = steps(chain, G)
            ht = half_turn(yu, cpf)
            cc, keep = c[1:], c[1:] >= SEG
            r = dict(kind="motion", id=mid, bpm=bpm, keystep=kmax)
            one = (c >= SEG) & (c < 2 * SEG)
            yc = yu[one] - yu[one][0]
            r["turn"] = (float(yc.max() - yc.min()), float(yu[np.argmax(c >= 2 * SEG)] - yu[np.argmax(c >= SEG)]))
            for name, lo, hi in (("last2", SEG - 2, SEG), ("wrap", -0.25, 0.25), ("other", 0.25, SEG - 2)):
                r[name] = (window_max(cc[keep], dy[keep], lo, hi, SEG), window_max(cc[keep], dj[keep], lo, hi, SEG),
                           window_max(cc[keep], ht[keep], lo, hi, SEG))
            rows.append(r)
        ids = list(mot)
        for pname, a, b in (("%s-a" % src["phrase"], ids[0], ids[1]), ("%s-b" % src["phrase"], ids[2], ids[0]),
                             ("%s-c" % src["phrase"], ids[1], ids[2])):
            c = np.arange(int(2 * 2 * SEG / cpf)) * cpf               # two plays of the 16-count phrase, the 2nd measured

            def layers(cc, A=mot[a], B=mot[b]):
                m = np.mod(cc, 2 * SEG)
                play = cc >= 2 * SEG
                inA = m < SEG
                # A plays [0, 8) and its tail [8, 8.5); B plays [8, 16) and its tail [0, 0.5) of the next play
                QA_ = motion_deltas(A, m)                                   # A's count = m (it starts at 0)
                QB_ = motion_deltas(B, m - SEG)                             # B's count = m - 8 (mod 8 by the loop)
                ramp = np.zeros(len(cc))
                out, inn = np.empty_like(QA_), np.empty_like(QA_)
                # default: the active layer alone (out = in)
                out[inA], inn[inA] = QA_[inA], QA_[inA]
                out[~inA], inn[~inA] = QB_[~inA], QB_[~inA]
                sw = (m >= SEG) & (m < SEG + b_blend)                      # A tail -> B ramp
                out[sw], inn[sw], ramp[sw] = QA_[sw], QB_[sw], smoothstep((m[sw] - SEG) / b_blend)
                wr = (m < b_blend) & play                                   # B tail -> A ramp (later play)
                out[wr], inn[wr], ramp[wr] = QB_[wr], QA_[wr], smoothstep(m[wr] / b_blend)
                return out, inn, ramp
            G = simulate(chain, layers, c, tuning)
            dy, dj, yu = steps(chain, G)
            ht = half_turn(yu, cpf)
            cc, keep = c[1:], (c[1:] >= 2 * SEG) & (c[1:] < 4 * SEG - 0.5)
            r = dict(kind="phrase", id="%s.%s" % (src["ns"], pname), bpm=bpm, keystep=float("nan"))
            P = 2 * SEG
            for name, lo, hi in (("switch8", SEG - 0.25, SEG + 0.75), ("wrap16", -0.25, 0.75),
                                 ("last2", SEG - 2, SEG - 0.25), ("other", 0.75, SEG - 2)):
                r[name] = tuple(window_max(cc[keep], d[keep], lo, hi, P) for d in (dy, dj, ht))
            l2b = tuple(window_max(cc[keep], d[keep], P - 2, P - 0.25, P) for d in (dy, dj, ht))
            r["last2"] = tuple(max(u, v) for u, v in zip(r["last2"], l2b))
            o2 = tuple(window_max(cc[keep], d[keep], SEG + 0.75, P - 2, P) for d in (dy, dj, ht))
            r["other"] = tuple(max(u, v) for u, v in zip(r["other"], o2))
            rows.append(r)
    return rows


def print_measure(rows, tuning):
    print("Jump measurement at 60 fps, engine semantics, tuning speed %g deg/s smoothing %g s; per-frame max step "
          "(deg) as hipsYaw/anyJoint, and | the Hips facing change within 0.5 count (deg)" % tuning)
    print("  %-22s %6s %8s %19s %19s %19s %19s" % ("id", "bpm", "keystep", "last2", "wrap/wrap16", "switch8", "other"))
    for r in rows:
        if "turn" in r:
            print("  %-22s engine Hips yaw over one cycle: range %.0f deg, net turn %+.0f deg" % (r["id"], *r["turn"]))
    for r in rows:
        f = lambda k: "%4.1f/%4.1f | %5.1f" % r[k] if k in r else "-"
        print("  %-22s %6.1f %8s %19s %19s %19s %19s" % (r["id"], r["bpm"], "%.1f" % r["keystep"] if r["keystep"] == r["keystep"] else "-",
                                                        f("last2"), f("wrap") if r["kind"] == "motion" else f("wrap16"),
                                                        f("switch8"), f("other")))


# ---------------------------------------------------------------- JSON writing
def fnum(v, nd):
    r = round(float(v), nd)
    if r == 0:
        return "0"
    if r == int(r):
        return str(int(r))
    return ("%.*f" % (nd, r)).rstrip("0").rstrip(".")


def motion_json(mid, tags, E, T, cs):
    L = ['{', '  "schemaVersion": "3.1.0",', '  "id": "%s",' % mid, '  "kind": "tracks",', '  "category": "groove",',
         '  "tags": [%s],' % ", ".join('"%s"' % t for t in tags), '  "durationCounts": %d,' % SEG, '  "loop": true,',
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
                       "energy": {"target": 0.7, "width": 1}, "repeat": {"min": 1, "max": 2}, "crossfadeCounts": 2,
                       "layers": [{"motion": a, "role": "primary", "start": 0, "end": 8},
                                  {"motion": b, "role": "primary", "start": 8, "end": 16}]}, indent=2) + "\n"


def style_json(sid, name, bpm_range, rates, phrases):
    return json.dumps({"schemaVersion": "3.1.0", "id": sid, "name": name,
                       "bpmRange": {"min": bpm_range[0], "max": bpm_range[1]}, "countRates": rates,
                       "energy": {"target": 0.7, "width": 1},
                       "phrasePool": [{"phrase": p, "weight": 1} for p in phrases]}, indent=2) + "\n"


def write_index(path, add):
    with open(path, encoding="utf-8") as f:
        idx = json.load(f)
    for key, items in add.items():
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


# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--motions", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--write", action="store_true", help="write the content files and the index")
    ap.add_argument("--facing", choices=["segment", "clip"], default="segment",
                    help="segment: each segment starts facing front (turns inside it kept); clip: front = clip start")
    ap.add_argument("--measure", action="store_true", help="only measure the jumps of the content in --repo")
    a = ap.parse_args()
    glb = os.path.join(a.repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
    rig = Rig(glb)
    neu = Neutral(rig, glb)
    chain = Chain(rig, neu)
    with open(os.path.join(a.repo, "content", "dance", "tuning.json"), encoding="utf-8") as f:
        tun = json.load(f)
    tunings = {"post-default": (720.0, 0.09),   # the shipped tuning.json (this branch commits a loose one)
               "post-loose": (3600.0, 0.03)}
    if a.measure:
        print_measure(measure(chain, os.path.join(a.repo, "content", "dance"), tunings["post-loose"]), tunings["post-loose"])
        return
    print("neutral: Idle_02 sample %s, H = %.4f, neutral hips world %s" % (neu.clip, neu.H, np.round(neu.worldP[chain.bone[0]], 4)))
    print("tunings (speed deg/s, smoothing s):", tunings)
    dance = os.path.join(a.repo, "content", "dance")
    add = {"styles": [], "phrases": [], "motions": []}
    for src in SOURCES:
        rlog = []
        G, hips = prepare(os.path.join(a.motions, src["file"]), rig, rlog)
        per_f = FPS * 60.0 / src["bpm"]
        phase, depth = beat_phase(hips[:, 1], FPS, src["bpm"])
        beats_f = np.round(np.arange(phase * FPS, len(G) - 1, per_f)).astype(int)
        segs = pick_segments(G, world_targets(rig, chain, G), beats_f, per_f)
        print("\n=== %s  %s  %d BPM  %.1f s  beat phase %.3f s (depth %.3f m)" % (
            src["name"], src["file"], src["bpm"], len(G) / FPS, phase, depth))
        print("  source repairs and filters (%d lines):" % len(rlog))
        for line in rlog:
            print("    " + line)
        ids, allE, allEraw, allT, allTraw, fid = [], [], [], [], [], []
        for n, sg in enumerate(segs):
            b, e, relax = sg["beat"], sg["energy"], sg["relax"]
            seg = build_segment(rig, chain, neu, G, hips, beats_f[b], per_f, a.facing)
            mid = "%s.%s-%d" % (src["ns"], src["slug"], n + 1)
            ids.append(mid)
            print("  %s: beat %d (t = %.2f..%.2f s), mean joint speed %.0f deg/s, pelvis yaw %.0f..%.0f deg (range %.0f, "
                  "net %.0f, residual vs n*360 %.0f), end-vs-start mismatch spread over 8 counts: mean %.1f max %.1f deg, "
                  "%d keys (%d at 0.125), max key step %.1f deg (selection limits x%.1f)" % (
                      mid, b, beats_f[b] / FPS, (beats_f[b] + SEG * per_f) / FPS, e * FPS, seg["yaw"][0], seg["yaw"][1],
                      seg["yaw"][1] - seg["yaw"][0], seg["net"], seg["resid"], seg["closure"].mean(), seg["closure"].max(),
                      len(seg["cs"]), seg["fine"], seg["max_step"], relax))
            allE.append(seg["E"][:-1]); allEraw.append(seg["Eraw"][:-1])
            allT.append(seg["T"][:-1]); allTraw.append(seg["Traw"][:-1])
            fid.append(fidelity(chain, seg, tunings))
            if a.write:
                rel = "motions/%s/%s-%d.json" % (src["ns"], src["slug"], n + 1)
                os.makedirs(os.path.join(dance, "motions", src["ns"]), exist_ok=True)
                with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                    f.write(motion_json(mid, ["aist", "mocap", src["genre"], "full-body"], seg["E"], seg["T"], seg["cs"]))
                add["motions"].append(rel)
        # clamping report
        Er, Ec = np.concatenate(allEraw), np.concatenate(allE)
        ex = np.maximum(np.abs(Er) - MAX_DEG, 0)                 # (keys, J, 3)
        print("  Euler clamping (each component to +-%d;" % MAX_DEG + " %d keys per joint, last key = first excluded):" % Er.shape[0])
        print("    %-14s %7s %9s %9s   %s" % ("joint", "clamped", "max over", "mean over", "per component x/y/z (keys)"))
        for j, (cn, _) in enumerate(CANON):
            any_ = (ex[:, j] > 0.05).any(-1)
            if any_.any():
                m = ex[:, j][ex[:, j] > 0.05]
                print("    %-14s %6.1f%% %8.1f    %8.1f      %s" % (cn, 100 * any_.mean(), ex[:, j].max(), m.mean(),
                                                           "/".join(str(int((ex[:, j, k] > 0.05).sum())) for k in range(3))))
        clean = [cn for j, (cn, _) in enumerate(CANON) if not (ex[:, j] > 0.05).any()]
        print("    never clamped: %s" % ", ".join(clean))
        Tr = np.concatenate(allTraw)
        tex = np.maximum(np.abs(Tr) - MAX_H, 0)
        print("    Hips translationH clamped (+-0.1 H): x %d, y %d, z %d keys; max over %.3f H; raw y range %.3f..%.3f H" % (
            *(int((tex[:, k] > 1e-4).sum()) for k in range(3)), tex.max(), Tr[:, 1].min(), Tr[:, 1].max()))
        # fidelity report
        print("  Fidelity: per-joint global angle error vs the raw retarget, deg (mean / max over the 3 segments):")
        cols = ["keys", "cubic"] + list(tunings) + ["keys<6", "cubic<6"] + [t + "<6" for t in tunings]
        print("    %-14s" % "joint" + "".join("%16s" % c[-16:] for c in cols))
        for j, (cn, _) in enumerate(CANON):
            row = []
            for c in cols:
                v = np.concatenate([r[c][:, j] for r in fid])
                row.append("%6.1f /%6.1f" % (v.mean(), v.max()))
            print("    %-14s" % cn + "".join("%16s" % r for r in row))
        row = []
        for c in cols:
            v = np.concatenate([r[c].reshape(-1) for r in fid])
            row.append("%6.1f /%6.1f" % (v.mean(), v.max()))
        print("    %-14s" % "ALL" + "".join("%16s" % r for r in row))
        if a.write:
            pa, pb, pc = ("%s.%s-%s" % (src["ns"], src["phrase"], k) for k in "abc")
            os.makedirs(os.path.join(dance, "phrases", src["ns"]), exist_ok=True)
            for pid, m1, m2 in ((pa, ids[0], ids[1]), (pb, ids[2], ids[0]), (pc, ids[1], ids[2])):
                rel = "phrases/%s/%s.json" % (src["ns"], pid.split(".")[1])
                with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                    f.write(phrase_json(pid, m1, m2, ["aist", "mocap", src["genre"]]))
                add["phrases"].append(rel)
            rel = "styles/%s.json" % src["ns"]
            with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
                f.write(style_json(src["ns"] + ".style", src["name"], src["bpmRange"], src["rates"], [pa, pb, pc]))
            add["styles"].append(rel)
    if a.write:
        write_index(os.path.join(dance, "index.json"), add)
        print("\nwrote", sum(len(v) for v in add.values()), "files and updated index.json")


if __name__ == "__main__":
    main()
