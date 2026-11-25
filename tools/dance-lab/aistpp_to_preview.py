"""Throwaway spike: retarget AIST++ SMPL dances onto the MilkDrop3 Mixamo figure for the browser preview.

Reads AIST++ motion .pkl files (restricted unpickler: numpy arrays only), retargets SMPL joint rotations onto
content/models/skeleton/skeleton-30k-slim.glb and writes a self-contained preview folder (index.html, model.glb,
preview.json, preview-engine-<n>.json, preview-engines.json) OUTSIDE the repo. AIST data and anything derived from
it must never be committed (AIST Dance DB terms).

Usage (python -I):
  aistpp_to_preview.py --motions <dir> --repo <worktree> --inspect <name.pkl>
  aistpp_to_preview.py --motions <dir> --repo <worktree> --tempo [name.pkl ...]
  aistpp_to_preview.py --motions <dir> --repo <worktree> --out <dir> --clips a.pkl b.pkl ...
"""
import argparse
import io
import json
import os
import pickle
import shutil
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
def smpl_wrist_paths(G):
    """Approximate SMPL wrist positions relative to the pelvis (canonical T-pose offsets) for the left/right check."""
    off = {3: UP * 0.11, 6: UP * 0.13, 9: UP * 0.06, 13: UP * 0.12 + LEFT * 0.07, 16: LEFT * 0.12,
           18: LEFT * 0.26, 20: LEFT * 0.25, 14: UP * 0.12 + RIGHT * 0.07, 17: RIGHT * 0.12, 19: RIGHT * 0.26,
           21: RIGHT * 0.25}
    pos = {0: np.zeros((G.shape[0], 3))}
    for j in (3, 6, 9, 13, 16, 18, 20, 14, 17, 19, 21):
        pos[j] = pos[SMPL_PARENT[j]] + np.einsum("nij,j->ni", G[:, SMPL_PARENT[j]], off[j])
    return pos[20], pos[21]


def path_corr(a, b):
    a = a - a.mean(0)
    b = b - b.mean(0)
    return float((a * b).sum() / (np.sqrt((a * a).sum() * (b * b).sum()) + 1e-12))


def build_clip(path, rig, fps_out=30, max_sec=None):
    meta = parse_name(path)
    poses, trans, scale, _ = load_motion(path)
    step = 60 // fps_out
    poses, trans = poses[::step], trans[::step]
    if max_sec:
        poses, trans = poses[:int(max_sec * fps_out)], trans[:int(max_sec * fps_out)]
    N = len(poses)
    G = smpl_globals(poses)
    # jumps (source quality): max per-frame rotation change of any body joint, before any processing
    jump = float(angle_deg(np.einsum("nkji,nkjl->nkil", G[:-1, :22], G[1:, :22])).max())
    # face +Z at the start: yaw so the pelvis forward (+Z of its frame) projects onto +Z
    fwd = G[0, 0] @ FWD
    Ry = rot_y(-np.arctan2(fwd[0], fwd[2]))
    G = Ry @ G
    tr = (Ry @ (trans / scale).T).T
    k = rig.leg_len / SMPL_LEG
    L = rig.retarget(G)
    hips = np.empty((N, 3))
    hips[:, 0] = k * (tr[:, 0] - tr[0, 0]) + rig.hips_rest[0]
    hips[:, 2] = k * (tr[:, 2] - tr[0, 2]) + rig.hips_rest[2]
    hips[:, 1] = k * tr[:, 1]
    ix = rig.g["index"]
    toes = [ix[PFX + n] for n in ("LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End")]
    ankles = [ix[PFX + n] for n in ("LeftFoot", "RightFoot")]
    rest_toe = min(rig.g["worldP"][i][1] for i in toes)
    rest_ankle = min(rig.g["worldP"][i][1] for i in ankles)
    # vertical anchor: the 5th percentile of the per-frame lowest toe sits at the rest toe height
    P = rig.fk(L, hips)
    low = np.min(np.stack([P[i][:, 1] for i in toes]), axis=0)
    dy = rest_toe - np.percentile(low, 5)
    hips[:, 1] += dy
    P = rig.fk(L, hips)
    low = np.min(np.stack([P[i][:, 1] for i in toes]), axis=0)
    lowa = np.min(np.stack([P[i][:, 1] for i in ankles]), axis=0)
    pen = np.maximum(np.maximum(rest_toe - low, 0.5 * rest_ankle - lowa), 0) / rig.height * 100
    # left/right: SMPL left wrist path vs model LeftHand / RightHand paths (pelvis-relative)
    swl, _ = smpl_wrist_paths(G)
    hp = P[ix[PFX + "Hips"]]
    cl = path_corr(swl, P[ix[PFX + "LeftHand"]] - hp)
    cr = path_corr(swl, P[ix[PFX + "RightHand"]] - hp)
    # facing at frame 0: model hips forward and the toes' direction (left toe - left ankle)
    face0 = L[0, 0] @ FWD
    toe_dir = P[ix[PFX + "LeftToe_End"]][0] - P[ix[PFX + "LeftFoot"]][0]
    toe_dir = toe_dir / np.linalg.norm(toe_dir)
    bpm = music_bpm(meta["music"])
    peaks = tempo_estimate(hips[:, 1], fps_out)
    phase, depth = beat_phase(hips[:, 1], fps_out, bpm)
    dur = N / fps_out
    beats = [round(float(t), 3) for t in np.arange(phase, dur, 60.0 / bpm)]
    sanity = dict(frames=N, dur=dur, pen_max=float(pen.max()), pen_p99=float(np.percentile(pen, 99)),
                  pen_frames=float((pen > 2).mean() * 100), jump=jump, corr_left=cl, corr_right=cr,
                  face0=face0, toe0=toe_dir, travel=float(np.linalg.norm(hips[:, [0, 2]] - hips[0, [0, 2]], axis=1).max()),
                  head_min=float(P[ix[PFX + "HeadTop_End"]][:, 1].min()), peaks=peaks[:3], phase=phase, depth=depth,
                  k=k, dy=dy)
    return meta, L, hips, bpm, beats, sanity


def clip_json(meta, L, hips, bpm, beats, fname):
    q = mat_to_quat(L)                                      # (N, joints, 4), x y z w
    rot = np.round(q.reshape(-1), 3) + 0.0                  # + 0.0 turns -0.0 into 0.0
    hp = np.round(hips.reshape(-1), 4) + 0.0
    sit = "adv" if meta["sit"] == "FM" else "basic"
    style = "AIST %s %d (%s, %s)" % (GENRES[meta["genre"]], bpm, sit, meta["dancer"])
    clip = {"kind": "engine", "style": "aist." + meta["genre"].lower(), "styleName": style, "bpm": float(bpm),
            "counts": len(beats), "frames": int(L.shape[0]), "fps": 30, "joints": [PFX + m[0] for m in MAP],
            "rot": "@ROT@", "hipsJoint": PFX + "Hips", "hips": "@HIPS@",
            "timeline": [{"frame": 0, "state": "Normal", "phrase": fname, "fading": False}], "beats": beats}
    s = json.dumps({"clips": [clip]}, separators=(",", ":"))
    fmt = lambda a: ",".join("%g" % v for v in a)
    return style, s.replace('"@ROT@"', "[" + fmt(rot) + "]").replace('"@HIPS@"', "[" + fmt(hp) + "]")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--motions", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--out")
    ap.add_argument("--clips", nargs="*", default=[])
    ap.add_argument("--inspect")
    ap.add_argument("--tempo", nargs="*")
    ap.add_argument("--check", nargs="*", help="sanity numbers only, no output")
    ap.add_argument("--max-sec", type=float, default=40.0)
    a = ap.parse_args()
    glb = os.path.join(a.repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
    rig = Rig(glb)
    if a.inspect:
        poses, trans, scale, d = load_motion(os.path.join(a.motions, a.inspect))
        print({k: (np.asarray(v).shape, str(np.asarray(v).dtype)) for k, v in d.items()}, "scale", scale)
        print("trans/scale min", (trans / scale).min(0), "max", (trans / scale).max(0), "first", trans[0] / scale)
        G = smpl_globals(poses)
        print("root up at frame 0:", G[0, 0] @ UP, "forward:", G[0, 0] @ FWD)
        print("model rest bone directions and the correction to the SMPL T-pose (deg):")
        for name, dvec, ang in rig.report:
            print("  %-14s dir=(%+.2f %+.2f %+.2f) %s %.1f" % (name, *dvec, "corrected" if ang > 0 else "off T-pose (kept)", abs(ang)))
        print("model hips rest", rig.hips_rest, "leg", rig.leg_len, "height", rig.height)
        return
    if a.tempo is not None:
        for fn in a.tempo or sorted(os.listdir(a.motions)):
            meta = parse_name(fn)
            poses, trans, scale, _ = load_motion(os.path.join(a.motions, fn))
            pk = tempo_estimate(trans[:, 1] / scale, 60)
            print("%-36s music %3d  ac peaks %s" % (fn, music_bpm(meta["music"]),
                                                    ", ".join("%.1f(%.2f)" % p for p in pk[:4])))
        return
    report = lambda tag, style, fn, s: print(
        "%-22s %-36s %-34s %4.1fs pen max %.2f%% p99 %.2f%% >2%%: %4.1f%%  jump %3.0fdeg  LwristCorr L %+.2f R %+.2f  "
        "face0 (%+.2f %+.2f %+.2f) toe0 (%+.2f %+.2f %+.2f)  travel %.2fm headmin %.2fm  ac %s  phase %.3fs" % (
            tag, style, fn, s["dur"], s["pen_max"], s["pen_p99"], s["pen_frames"], s["jump"], s["corr_left"],
            s["corr_right"], *s["face0"], *s["toe0"], s["travel"], s["head_min"],
            "/".join("%.0f" % p[0] for p in s["peaks"]), s["phase"]))
    if a.check is not None:
        for fn in a.check:
            meta, L, hips, bpm, beats, s = build_clip(os.path.join(a.motions, fn), rig, max_sec=a.max_sec)
            report("", "%s %d" % (meta["genre"], bpm), fn, s)
        return
    os.makedirs(a.out, exist_ok=True)
    shutil.copyfile(os.path.join(a.repo, "docs", "dance", "preview", "index.html"), os.path.join(a.out, "index.html"))
    shutil.copyfile(glb, os.path.join(a.out, "model.glb"))
    with open(os.path.join(a.out, "preview.json"), "w") as f:
        json.dump({"format": 2, "model": "skeleton-30k-slim.glb", "activity": 0.65, "clips": []}, f)
    files = []
    for n, fn in enumerate(a.clips):
        meta, L, hips, bpm, beats, s = build_clip(os.path.join(a.motions, fn), rig, max_sec=a.max_sec)
        out = "preview-engine-%d.json" % n
        style, text = clip_json(meta, L, hips, bpm, beats, fn[:-4])
        if len(text) >= 16000000:
            raise SystemExit("%s is too large" % out)
        with open(os.path.join(a.out, out), "w") as f:
            f.write(text)
        files.append(out)
        report(out, style, fn, s)
    with open(os.path.join(a.out, "preview-engines.json"), "w") as f:
        json.dump({"files": files}, f)
    for fn in sorted(os.listdir(a.out)):
        print("%10d  %s" % (os.path.getsize(os.path.join(a.out, fn)), fn))


if __name__ == "__main__":
    main()
