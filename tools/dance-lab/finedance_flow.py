"""FineDance experiment (side branch, local only): cut FineDance dances into beat-aligned pieces, build the flow join
graph with the same rules as flow_build.py, walk it in Python and write a browser preview of the walk.

FineDance (Li et al., ICCV 2023) is licensed for non-commercial research only and must not be redistributed: never
commit the data or anything derived from it (graph, pieces, preview). Keep every output outside the repository.

Data: <root>/motion/NNN.npy (T, 315) = root translation (3) + 52 joints x 6D rotation (SMPL-X joint order: pelvis,
21 body joints, 15 left hand, 15 right hand; 6D = the first two rows of the rotation matrix, pytorch3d); 30 fps.
<root>/music_npy/NNN.npy (T, 35): the last column is librosa's beat one-hot. <root>/label_json/NNN.json: style2 = the
fine genre.

Usage (python -I):
  finedance_flow.py --root <finedance> --repo <worktree> [--genres ...] [--variants A,E] [--out <dir> --preview A,E]
"""
import argparse
import json
import os
import shutil
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import aistpp_to_preview as ap  # noqa: E402  (SMPL -> Mixamo retarget, preview clip writer)
import flow_build as fb  # noqa: E402  (graph rules, features)
import rokoko_to_content as rk  # noqa: E402  (engine rig: Neutral, Chain, Euler order)

FPS = 30
PIECE = 4                      # counts per piece
KEYS = fb.piece_keys(PIECE)    # 0 .. 4 step 0.125


# ---------------------------------------------------------------- reading
def sixd_to_mat(x):
    """(..., 6) pytorch3d 6D (first two rows) -> (..., 3, 3)."""
    a1, a2 = x[..., :3], x[..., 3:]
    b1 = a1 / np.linalg.norm(a1, axis=-1, keepdims=True)
    b2 = a2 - (b1 * a2).sum(-1, keepdims=True) * b1
    b2 /= np.linalg.norm(b2, axis=-1, keepdims=True)
    b3 = np.cross(b1, b2)
    return np.stack([b1, b2, b3], -2)


def load_seq(root, sid):
    m = np.load(os.path.join(root, "motion", sid + ".npy")).astype(np.float64)
    mus = np.load(os.path.join(root, "music_npy", sid + ".npy"))
    lab = json.load(open(os.path.join(root, "label_json", sid + ".json"), encoding="utf-8"))
    n = min(len(m), len(mus))
    m, mus = m[:n], mus[:n]
    Rl = sixd_to_mat(m[:, 3:].reshape(n, 52, 6))[:, :22]          # body only (fingers stay at rest)
    G = np.empty_like(Rl)
    for j, p in enumerate(ap.SMPL_PARENT[:22]):
        G[:, j] = Rl[:, j] if p < 0 else G[:, p] @ Rl[:, j]
    beats = np.nonzero(mus[:, -1] > 0.5)[0]
    return dict(sid=sid, name=lab.get("name", sid), genre=lab.get("style2", "?"), G=G, trans=m[:, :3], beats=beats)


def tempo_fix(beats, lo=70.0, hi=140.0):
    """Beat frames folded into [lo, hi) BPM: every second beat dropped while too fast; too slow is kept (rare)."""
    b = np.asarray(beats)
    while len(b) > 8 and 60.0 * FPS / np.median(np.diff(b)) >= hi:
        b = b[::2]
    return b


# ---------------------------------------------------------------- one sequence -> model space
class Model:
    def __init__(self, repo):
        glb = os.path.join(repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
        self.arig = ap.Rig(glb)                         # MAP bones (22) for the preview and FK
        self.rig = rk.OurRig(glb)
        self.neu = rk.Neutral(self.rig, glb)
        self.chain = rk.Chain(self.rig, self.neu)
        ix = self.arig.g["index"]
        mapk = {m[0]: k for k, m in enumerate(ap.MAP)}
        self.canon_k = [mapk[b] for _, b in rk.CANON]   # canonical joint -> MAP row
        self.toes = [ix[ap.PFX + n] for n in ("LeftToeBase", "RightToeBase", "LeftToe_End", "RightToe_End")]
        self.ankles = [ix[ap.PFX + n] for n in ("LeftFoot", "RightFoot")]
        self.rest_toe = min(self.arig.g["worldP"][i][1] for i in self.toes)

    def worlds(self, G):
        """MAP bone world rotations (N, 22, 3, 3) = G_j C_b W_rest(b)."""
        g = self.arig.g
        W = np.empty((G.shape[0], len(ap.MAP), 3, 3))
        for k, (bi, sj, C) in enumerate(zip(self.arig.bones, self.arig.smpl, self.arig.corr)):
            W[:, k] = G[:, sj] @ (C @ g["worldR"][bi])
        return W

    def locals_from_worlds(self, W):
        L = np.empty_like(W)
        for k, p in enumerate(self.arig.mparent):
            L[:, k] = W[:, k] if p < 0 else np.swapaxes(W[:, p], -1, -2) @ W[:, k]
        return L

    def place(self, s):
        """Yaw the sequence to face +Z at frame 0, scale the root and anchor the feet: adds W, hips, ank to s."""
        G = s["G"]
        fwd = G[0, 0] @ ap.FWD
        Ry = ap.rot_y(-np.arctan2(fwd[0], fwd[2]))
        G = Ry @ G
        tr = (Ry @ s["trans"].T).T
        k = self.arig.leg_len / ap.SMPL_LEG
        hips = np.empty_like(tr)
        hips[:, 0] = k * (tr[:, 0] - tr[0, 0]) + self.arig.hips_rest[0]
        hips[:, 2] = k * (tr[:, 2] - tr[0, 2]) + self.arig.hips_rest[2]
        hips[:, 1] = k * tr[:, 1]
        W = self.worlds(G)
        L = self.locals_from_worlds(W)
        P = self.arig.fk(L, hips)
        low = np.min(np.stack([P[i][:, 1] for i in self.toes]), axis=0)
        hips[:, 1] += self.rest_toe - np.percentile(low, 5)
        P = self.arig.fk(L, hips)
        s.update(W=W, L=L, hips=hips, ank=np.stack([P[i][:, 1] for i in self.ankles], -1) / self.neu.H)


# ---------------------------------------------------------------- pieces
def pieces_of(s, mdl, piece_counts=PIECE):
    """Pieces of `piece_counts` counts on the sequence's own beat frames (each count spans one beat interval, linear
    inside); features from flow_build.features (pose, weight foot, energy and the start / end motion)."""
    b = tempo_fix(s["beats"])
    keys = fb.piece_keys(piece_counts)
    out = []
    hb = mdl.neu.worldP[mdl.chain.bone[0]]
    for n, i in enumerate(range(0, len(b) - piece_counts, piece_counts)):
        bf = b[i:i + piece_counts + 1].astype(float)
        if np.max(np.diff(bf)) > 1.6 * np.min(np.diff(bf)):        # a beat-tracking hole: skip
            continue
        ff = np.interp(keys, np.arange(piece_counts + 1), bf)
        fi = np.clip(np.round(ff).astype(int), 0, len(s["W"]) - 1)
        _, E, _ = mdl.chain.solve(s["W"][fi][:, mdl.canon_k])
        H = s["hips"][fi]
        T = np.zeros((len(keys), 3))
        T[:, 0] = (H[:, 0] - H[0, 0]) / mdl.neu.H
        T[:, 2] = (H[:, 2] - H[0, 2]) / mdl.neu.H
        T[:, 1] = (H[:, 1] - hb[1]) / mdl.neu.H
        bpm = 60.0 * FPS * piece_counts / (bf[-1] - bf[0])
        p = {"id": "%s-%03d" % (s["sid"], n), "slug": s["sid"], "index": i // piece_counts, "genre": s["genre"],
             "bf": bf, "bpm": bpm, "counts": piece_counts,
             "E": E, "T": np.round(np.clip(T, -rk.RAW_MAX_H, rk.RAW_MAX_H), 4), "keys": keys}
        p.update(fb.features(E, T, s["ank"][fi], keys))
        out.append(p)
    return out


# ---------------------------------------------------------------- graph (flow_build rules, vectorised distance)
def pose_mats(E):
    return rk.from_euler(fb._no_hips_yaw(np.asarray(E, float)))


def all_dist(pieces, vel_w):
    """D[i, j] = flow_build.join_distance(i, j, vel_w) for all pairs (pose + vel_w * velocity distance)."""
    A = np.stack([pose_mats(p["end_e"]) for p in pieces])        # (n, J, 3, 3)
    B = np.stack([pose_mats(p["start_e"]) for p in pieces])
    tr = np.einsum("ajkl,bjkl->abj", A, B)                       # trace(A^T B)
    D = np.degrees(np.arccos(np.clip((tr - 1) / 2, -1, 1))) @ fb.JOINT_W
    if vel_w > 0:
        we = np.stack([p["end_w"] for p in pieces])               # (n, J, 3)
        ws = np.stack([p["start_w"] for p in pieces])
        for i in range(len(pieces)):
            D[i] += vel_w * (np.linalg.norm(we[i][None] - ws, axis=-1) @ fb.JOINT_W)
    return D


def build_graph(pieces, vel_w=fb.VEL_W, min_out=3, max_out=12):
    """Same edge rules as flow_build.build_graph (natural successor; same weight foot; Hips step <= 0.03 H; t1 from
    the 20th..60th percentile; join 2 up to 1.5 t1; max_out). Edges are (to, dist, natural, join); no pieces are
    dropped (the walk skips dead ends)."""
    n = len(pieces)
    D = all_dist(pieces, vel_w)
    by = {(p["slug"], p["index"]): i for i, p in enumerate(pieces)}
    nat = {i: by[(p["slug"], p["index"] + 1)] for i, p in enumerate(pieces) if (p["slug"], p["index"] + 1) in by}
    f1 = np.array([p["foot1"] for p in pieces])
    f0 = np.array([p["foot0"] for p in pieces])
    y1 = np.array([p["hips_y1"] for p in pieces])
    y0 = np.array([p["hips_y0"] for p in pieces])
    ok = (f1[:, None] == f0[None, :]) & (np.abs(y1[:, None] - y0[None, :]) <= fb.HIPS_DY_MAX)
    np.fill_diagonal(ok, False)
    for i, j in nat.items():
        ok[i, j] = False
    cross = D[ok]
    t1 = 0.0
    for pct in range(20, 61, 5):
        t1 = float(np.percentile(cross, pct))
        deg = (ok & (D <= t1)).sum(1) + np.array([1 if i in nat else 0 for i in range(n)])
        if deg.min() >= min_out:
            break
    edges = []
    for i in range(n):
        e = [(nat[i], float(D[i, nat[i]]), True, 1)] if i in nat else []
        js = np.nonzero(ok[i] & (D[i] <= 1.5 * t1))[0]
        js = js[np.argsort(D[i, js])]
        e += [(int(j), float(D[i, j]), False, 1 if D[i, j] <= t1 else 2) for j in js]
        edges.append(e[:max_out])
    outs = np.array([len(e) for e in edges])
    rep = dict(pieces=n, t1=t1, edges_min=int(outs.min()), edges_median=float(np.median(outs)),
               edges_max=int(outs.max()), dead_ends=int((outs == 0).sum()))
    return edges, rep


# ---------------------------------------------------------------- walk (Python stand-in for the engine walker)
def walk(pieces, edges, n_pieces, rng, genre_pref=None, top_k=None, novelty_counts=16):
    """The engine's score (flow.cpp, without the energy term): exp(-dist/scale) x natural 1.5 x genre (0.3 for other
    genres) x novelty (0.05 within novelty_counts, 0.5 within 2x). top_k None = the engine today (a weighted draw over
    every edge); top_k k = FineDance style: the draw only among the k best scores."""
    d1 = [d for e in edges for _, d, nt, jn in e if jn == 1 and d > 0]
    scale = float(np.median(d1)) if d1 else 1.0
    starts = [i for i, p in enumerate(pieces) if edges[i] and (genre_pref is None or p["genre"] == genre_pref)]
    cur = int(rng.choice(starts))
    pc = pieces[cur]["counts"]
    seq, last = [cur], {cur: 0}
    for step in range(1, n_pieces):
        cand = []
        for j, d, nt, jn in edges[cur]:
            if not edges[j]:
                continue
            s = np.exp(-d / scale) * (1.5 if nt else 1.0)
            if genre_pref is not None and pieces[j]["genre"] != genre_pref:
                s *= 0.3
            age = (step - last[j]) * pc if j in last else 1e9
            s *= 0.05 if age < novelty_counts else (0.5 if age < 2 * novelty_counts else 1.0)
            cand.append((s, j))
        if not cand:
            break
        cand.sort(reverse=True)
        if top_k:
            cand = cand[:top_k]
        w = np.array([c[0] for c in cand])
        cur = cand[int(rng.choice(len(cand), p=w / w.sum()))][1]
        seq.append(cur)
        last[cur] = step
    return seq


def _frames(s, bf, c):
    """Source frame (float) at counts c of a piece with beat frames bf; past the last beat it continues at the last
    beat interval (the recording goes on), clamped to the recording."""
    n = len(bf) - 1
    f = np.interp(c, np.arange(n + 1), bf)
    over = c > n
    f[over] = bf[-1] + (c[over] - n) * (bf[-1] - bf[-2])
    return np.clip(f, 0, len(s["W"]) - 1.001)


def _sample(s, f):
    i0 = np.floor(f).astype(int)
    t = (f - i0)
    W = s["W"][i0] + (s["W"][i0 + 1] - s["W"][i0]) * t[:, None, None, None]
    u, _, vt = np.linalg.svd(W)                                   # near-identical neighbours: lerp + re-orthonormalise
    H = s["hips"][i0] + (s["hips"][i0 + 1] - s["hips"][i0]) * t[:, None]
    return u @ vt, H


def _pelvis_yaw(mdl, W):
    fw = W[:, 0] @ mdl.arig.g["worldR"][mdl.arig.bones[0]].T @ ap.FWD
    return np.arctan2(fw[:, 0], fw[:, 2])


def _slerp_rows(A, B, a):
    """Per-frame slerp of MAP locals (F, J, 3, 3) by weights a (F,)."""
    Qa, Qb = ap.mat_to_quat(A), ap.mat_to_quat(B)
    flip = (Qa * Qb).sum(-1) < 0
    Qb[flip] *= -1
    q = Qa * (1 - a)[:, None, None] + Qb * a[:, None, None]       # nlerp (small angles at a join)
    q /= np.linalg.norm(q, axis=-1, keepdims=True)
    x, y, z, w = q[..., 0], q[..., 1], q[..., 2], q[..., 3]
    return np.stack([np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], -1),
                     np.stack([2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], -1),
                     np.stack([2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1)], -2)


def render_walk(seqs, pieces, order, mdl, bpm, join_counts=1.0, join_mode="freeze", pull=0.25):
    """Frames of the walk at a fixed tempo. Each piece is time-warped from its own beats to `bpm`, continues the last
    heading and spot exactly, and drifts back toward the centre / front by `pull` of the offset over the piece
    (continuous, like the engine's re-centre). Joins over `join_counts`:
      freeze - from the frozen last pose of the outgoing piece (the engine today);
      moving - the outgoing piece keeps playing its recording past its end while it fades out (FineDance's long-mode
               stitching: both sides move during the overlap);
      none   - a hard cut."""
    per = FPS * 60.0 / bpm
    centre = mdl.arig.hips_rest.copy()
    outL, outH, names, joins = [], [], [], []
    base, yaw = centre.copy(), 0.0
    tail = None                                                   # (L, H) of the outgoing piece past its end
    for pi in order:
        p = pieces[pi]
        s = seqs[p["slug"]]
        nf = int(round(p["counts"] * per))
        m = int(round(join_counts * per))
        c = np.arange(nf + m) / per
        W, H = _sample(s, _frames(s, p["bf"], c))
        y_src = _pelvis_yaw(mdl, W[:1])[0]
        u = np.minimum(np.arange(nf + m) / nf, 1.0)              # 0..1 over the piece, held in the tail
        yaw_t = (yaw - y_src) - pull * yaw * u                   # heading offset, drifting toward the front
        Ry = np.stack([ap.rot_y(a) for a in yaw_t])
        W = Ry[:, None] @ W
        d = np.einsum("nij,nj->ni", Ry, H - H[0])
        Hn = np.empty_like(H)
        Hn[:, [0, 2]] = base[[0, 2]] + d[:, [0, 2]] - pull * (base[[0, 2]] - centre[[0, 2]]) * u[:, None]
        Hn[:, 1] = H[:, 1]
        L = mdl.locals_from_worlds(W)
        body, bodyH = L[:nf].copy(), Hn[:nf].copy()
        if outL and join_mode != "none" and m > 0:
            k = min(m, nf)
            a = (np.arange(k) + 1) / (k + 1)
            a = a * a * (3 - 2 * a)
            if join_mode == "freeze":
                fromL = np.repeat(outL[-1][-1:], k, 0)
                fromH = np.repeat(outH[-1][-1:], k, 0)
            else:
                fromL, fromH = tail[0][:k], tail[1][:k]
            body[:k] = _slerp_rows(fromL, body[:k], a)
            bodyH[:k, 1] = fromH[:, 1] * (1 - a) + bodyH[:k, 1] * a
            if join_mode == "moving":                            # the outgoing root keeps travelling too
                bodyH[:k, [0, 2]] = fromH[:, [0, 2]] * (1 - a)[:, None] + bodyH[:k, [0, 2]] * a[:, None]
        if outL:
            joins.append(sum(len(x) for x in outL))
        outL.append(body)
        outH.append(bodyH)
        names.append(p["id"] + " " + p["genre"])
        tail = (L[nf:], Hn[nf:])
        base = Hn[nf - 1].copy() if m == 0 else Hn[nf].copy()
        yaw = float(_pelvis_yaw(mdl, W[nf - 1:nf])[0]) if m == 0 else float(_pelvis_yaw(mdl, W[nf:nf + 1])[0])
    return np.concatenate(outL), np.concatenate(outH), names, joins


# ---------------------------------------------------------------- smoothness numbers
MAP_W = np.array([{"Hips": 1.0, "Spine": 1.0, "Spine1": 1.0, "Spine2": 1.0, "Neck": 0.3, "Head": 0.3,
                   "LeftShoulder": 0.5, "LeftArm": 0.5, "LeftForeArm": 0.5, "LeftHand": 0.2,
                   "RightShoulder": 0.5, "RightArm": 0.5, "RightForeArm": 0.5, "RightHand": 0.2}.get(m[0], 1.0)
                  for m in ap.MAP])


def smoothness(L, H, joins, per, mdl):
    """Numbers for one rendered walk (all relative: join window = +-0.5 count around each join, 'inside' = the rest):
      jerk  - p95 of the worst joint's angular acceleration at joins / inside (1.0 = joins look like the dance);
      dip   - mean weighted joint speed at joins / inside (< 1: the figure slows down / stalls at joins);
      slide - mean horizontal speed of a planted foot at joins / inside (foot skating, FineDance's foot loss)."""
    w = fb.rotvec_deg(np.einsum("nkji,nkjl->nkil", L[:-1], L[1:])) * per     # deg/count per joint (F-1, J, 3)
    acc = np.linalg.norm(w[1:] - w[:-1], axis=-1) * per                       # deg/count^2 (F-2, J)
    jerk = acc.max(1)
    speed = np.linalg.norm(w, axis=-1) @ MAP_W / MAP_W.sum()
    near = np.zeros(len(L), bool)
    h = int(per * 0.5)
    for j in joins:
        near[max(0, j - h):j + h] = True
    P = mdl.arig.fk(L, H)
    slide_j, slide_i = [], []
    for i in mdl.ankles:
        y = P[i][:, 1]
        v = np.linalg.norm(np.diff(P[i][:, [0, 2]], axis=0), axis=1) * per / mdl.arig.height   # H per count
        planted = (y[:-1] < np.percentile(y, 30))
        slide_j += list(v[planted & near[:-1]])
        slide_i += list(v[planted & ~near[:-1]])
    return dict(jerk=float(np.percentile(jerk[near[1:-1]], 95) / np.percentile(jerk[~near[1:-1]], 95)),
                dip=float(speed[near[:-1]].mean() / speed[~near[:-1]].mean()),
                slide=float(np.mean(slide_j) / max(np.mean(slide_i), 1e-9)),
                worst=float(jerk[near[1:-1]].max()))


def variety(pieces, order):
    nat = sum(1 for x, y in zip(order, order[1:]) if pieces[y]["slug"] == pieces[x]["slug"]
              and pieces[y]["index"] == pieces[x]["index"] + 1)
    return dict(distinct=len(set(order)) / len(order), natural=nat / max(1, len(order) - 1),
                recordings=len({pieces[i]["slug"] for i in order}))


# ---------------------------------------------------------------- preview
def write_preview(out, repo, clips):
    os.makedirs(out, exist_ok=True)
    glb = os.path.join(repo, "content", "models", "skeleton", "skeleton-30k-slim.glb")
    shutil.copyfile(os.path.join(repo, "docs", "dance", "preview", "index.html"), os.path.join(out, "index.html"))
    shutil.copyfile(glb, os.path.join(out, "model.glb"))
    with open(os.path.join(out, "preview.json"), "w") as f:
        json.dump({"format": 2, "model": "skeleton-30k-slim.glb", "activity": 0.65, "clips": []}, f)
    files = []
    fmt = lambda a: ",".join("%g" % v for v in a)
    for n, (label, L, H, names, joins, bpm) in enumerate(clips):
        rot = np.round(ap.mat_to_quat(L).reshape(-1), 3) + 0.0
        hp = np.round(H.reshape(-1), 4) + 0.0
        beats = [round(float(t), 3) for t in np.arange(0, len(L) / FPS, 60.0 / bpm)]
        starts = [0] + list(joins)
        clip = {"kind": "engine", "style": "finedance", "styleName": label, "bpm": float(bpm), "counts": len(beats),
                "frames": int(len(L)), "fps": FPS, "joints": [ap.PFX + m[0] for m in ap.MAP], "rot": "@ROT@",
                "hipsJoint": ap.PFX + "Hips", "hips": "@HIPS@",
                "timeline": [{"frame": int(f), "state": "Normal", "phrase": nm, "fading": k > 0}
                             for k, (f, nm) in enumerate(zip(starts, names))], "beats": beats}
        s = json.dumps({"clips": [clip]}, separators=(",", ":"))
        s = s.replace('"@ROT@"', "[" + fmt(rot) + "]").replace('"@HIPS@"', "[" + fmt(hp) + "]")
        fn = "preview-engine-%d.json" % n
        with open(os.path.join(out, fn), "w") as f:
            f.write(s)
        files.append(fn)
    with open(os.path.join(out, "preview-engines.json"), "w") as f:
        json.dump({"files": files}, f)


# ---------------------------------------------------------------- variants
VARIANTS = [
    # name, vel_w, top_k, join_mode, join_counts, piece_counts
    ("A engine today (pose only, draw over all edges, freeze 1)", 0.0, None, "freeze", 1.0, 4),
    ("B + velocity in the join distance", 1.0, None, "freeze", 1.0, 4),
    ("C + top-4 draw", 0.0, 4, "freeze", 1.0, 4),
    ("D velocity + top-4", 1.0, 4, "freeze", 1.0, 4),
    ("D2 velocity x0.5 + top-4", 0.5, 4, "freeze", 1.0, 4),
    ("D3 velocity x2 + top-4", 2.0, 4, "freeze", 1.0, 4),
    ("E D + moving join 1", 1.0, 4, "moving", 1.0, 4),
    ("F D + moving join 2", 1.0, 4, "moving", 2.0, 4),
    ("G D + moving join 0.5", 1.0, 4, "moving", 0.5, 4),
    ("H D + freeze join 0.5", 1.0, 4, "freeze", 0.5, 4),
    ("I E with 8-count pieces", 1.0, 4, "moving", 1.0, 8),
    ("J hard cut (reference)", 1.0, 4, "none", 0.0, 4),
    ("J0 hard cut, pose only", 0.0, 4, "none", 0.0, 4),
    ("J2 hard cut, velocity x2", 2.0, 4, "none", 0.0, 4),
    ("F0 moving join 2, pose only + top-4", 0.0, 4, "moving", 2.0, 4),
    ("F2 moving join 2, velocity x2 + top-4", 2.0, 4, "moving", 2.0, 4),
]


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--root", required=True)
    a.add_argument("--repo", required=True)
    a.add_argument("--genres", nargs="+", default=["Hiphop", "Popping", "Jazz"])
    a.add_argument("--max-seqs", type=int, default=8, help="per genre")
    a.add_argument("--walk-counts", type=int, default=256)
    a.add_argument("--seeds", type=int, default=3)
    a.add_argument("--variants", default="", help="comma-separated variant letters (default: all)")
    a.add_argument("--out", help="preview folder: one walk per listed --preview variant and genre")
    a.add_argument("--preview", default="A,E")
    a = a.parse_args()
    mdl = Model(a.repo)
    labels = {f[:-5]: json.load(open(os.path.join(a.root, "label_json", f), encoding="utf-8"))
              for f in os.listdir(os.path.join(a.root, "label_json"))}
    have = {f[:-4] for f in os.listdir(os.path.join(a.root, "motion"))}
    seqs = {}
    for g in a.genres:
        for sid in sorted(k for k, v in labels.items() if v.get("style2") == g and k in have)[:a.max_seqs]:
            s = load_seq(a.root, sid)
            mdl.place(s)
            seqs[sid] = s
    print("%d dances (%s)" % (len(seqs), ", ".join(a.genres)))
    cache = {}

    def graph(vel_w, pc):
        if (vel_w, pc) not in cache:
            ps = [p for s in seqs.values() for p in pieces_of(s, mdl, pc)]
            ed, rep = build_graph(ps, vel_w)
            cache[(vel_w, pc)] = (ps, ed, rep)
            print("  graph vel %.1f, %d-count pieces: %d pieces, edges min %d median %.0f, dead ends %d" % (
                vel_w, pc, rep["pieces"], rep["edges_min"], rep["edges_median"], rep["dead_ends"]))
        return cache[(vel_w, pc)]

    want = set(x.strip() for x in a.variants.split(",") if x.strip())
    rows, keep = [], {}
    for name, vel_w, top_k, mode, jc, pc in VARIANTS:
        tag = name.split()[0]
        if want and tag not in want:
            continue
        ps, ed, _ = graph(vel_w, pc)
        acc = []
        for g in a.genres:
            gp = [p["bpm"] for p in ps if p["genre"] == g]
            bpm = float(np.round(np.median(gp)))
            per = FPS * 60.0 / bpm
            for seed in range(a.seeds):
                rng = np.random.default_rng(1000 + seed)
                order = walk(ps, ed, a.walk_counts // pc, rng, genre_pref=g, top_k=top_k)
                L, H, names, joins = render_walk(seqs, ps, order, mdl, bpm, jc, mode)
                m = smoothness(L, H, joins, per, mdl)
                m.update(variety(ps, order))
                acc.append(m)
                if seed == 0 and tag in a.preview.split(","):
                    keep[(tag, g)] = ("%s | %s %d BPM" % (name, g, bpm), L, H, names, joins, bpm)
        r = {k: float(np.mean([x[k] for x in acc])) for k in acc[0]}
        rows.append((name, r))
        print("%-58s jerk %.2f  dip %.2f  slide %.2f  | distinct %.2f natural %.2f recordings %.1f" % (
            name, r["jerk"], r["dip"], r["slide"], r["distinct"], r["natural"], r["recordings"]))
    if a.out and keep:
        clips = [keep[k] for k in sorted(keep, key=lambda k: (k[1], k[0]))]
        write_preview(a.out, a.repo, clips)
        print("preview: %d walks in %s" % (len(clips), a.out))


if __name__ == "__main__":
    main()
