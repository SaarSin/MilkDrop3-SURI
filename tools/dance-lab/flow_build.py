"""Flow dance (spike): cuts the Rokoko recordings into beat-aligned pieces, computes each piece's start/end features
and a join graph, and writes them as dance-engine content (motions/flow/*.json + flow/graph.json).
Design: research-data/choreographer/2026-11-24-flow-dance-design.md (outside git).

The recordings are read through rokoko_to_content.load_recordings (the same retarget as the full dances), without the
64-beat cap and without the loop-back blend: every piece is recorded dancing."""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rokoko_to_content as rk  # noqa: E402

JOINTS = [c for c, _ in rk.CANON]
_W = {"Hips": 1.0, "Spine": 1.0, "Chest": 1.0, "Neck": 0.3, "Head": 0.3,
      "LeftShoulder": 0.5, "LeftUpperArm": 0.5, "LeftLowerArm": 0.5, "LeftHand": 0.2,
      "RightShoulder": 0.5, "RightUpperArm": 0.5, "RightLowerArm": 0.5, "RightHand": 0.2,
      "LeftUpperLeg": 1.0, "LeftLowerLeg": 1.0, "LeftFoot": 1.0,
      "RightUpperLeg": 1.0, "RightLowerLeg": 1.0, "RightFoot": 1.0}
JOINT_W = np.array([_W[j] for j in JOINTS])
KEY_STEP = 0.125     # counts between keys of a piece


def cut_pieces(n_frames, phase_sec, bpm, fps, piece_counts):
    """(first frame, frame count) of every whole piece on the beat grid, from the first beat; the partial tail is
    dropped."""
    per = fps * 60.0 / bpm
    f0 = phase_sec * fps
    out = []
    b = 0
    while True:
        s = int(round(f0 + b * per))
        e = int(round(f0 + (b + piece_counts) * per))
        if e > n_frames:
            return out
        out.append((s, e - s))
        b += piece_counts


def piece_frames(phase_sec, bpm, fps, piece_counts, n, keys):
    """Source frame of each key of piece n, from the EXACT beat-grid start (not cut_pieces' rounded frame): the last
    key of piece n is then the same frame as the first key of piece n + 1. A rounded start put them up to a frame
    apart - a visible jump of up to ~10 deg at natural joins."""
    per = fps * 60.0 / bpm
    f_exact = phase_sec * fps + n * piece_counts * per
    return np.round(f_exact + np.asarray(keys, float) * per).astype(int)


def piece_keys(piece_counts, key_step=KEY_STEP):
    n = int(round(piece_counts / key_step))
    return np.round(np.arange(n + 1) * key_step, 6)


def _no_hips_yaw(e):
    e = np.array(e, dtype=float, copy=True)
    e[..., 0, 1] = 0.0
    return e


def pose_distance(ea, eb, weights, ignore_hips_yaw=True):
    """Weighted sum over joints of the angle (deg) between two poses given as Euler deg (J,3) (spec 6.3 order). The
    Hips yaw is ignored by default: the engine re-heads every piece at its start."""
    if ignore_hips_yaw:
        ea, eb = _no_hips_yaw(ea), _no_hips_yaw(eb)
    Ra, Rb = rk.from_euler(np.asarray(ea, float)), rk.from_euler(np.asarray(eb, float))
    ang = rk.angle_deg(np.swapaxes(Ra, -1, -2) @ Rb)
    return float(np.sum(weights * ang))


def _wrap(a):
    return (a + 180.0) % 360.0 - 180.0


def rotvec_deg(R):
    """Rotation vectors (deg) of rotation matrices (..., 3, 3): axis * angle (the log map)."""
    R = np.asarray(R, float)
    c = np.clip((np.trace(R, axis1=-2, axis2=-1) - 1.0) / 2.0, -1.0, 1.0)
    th = np.arccos(c)
    v = np.stack([R[..., 2, 1] - R[..., 1, 2], R[..., 0, 2] - R[..., 2, 0], R[..., 1, 0] - R[..., 0, 1]], -1)
    s = np.sin(th)
    k = np.where(s > 1e-6, th / np.maximum(2.0 * s, 1e-12), 0.5)
    return np.degrees(v * k[..., None])


VEL_KEYS = 2         # keys (0.25 count at KEY_STEP 0.125) over which a piece's start / end motion is measured
VEL_W = 1.0          # weight of the velocity term in the join distance (FineDance trains velocity ~4.7x the pose)


def velocity_distance(wa, wb, weights):
    """Joint-weighted sum of |w_a - w_b| (deg per VEL_KEYS keys): how differently the joints MOVE across a join (end
    motion of A vs start motion of B), not only where they are - a pose match where an arm was rising and now falls
    is a visible bounce. The Hips yaw rate is kept (a turn should not stop dead)."""
    d = np.linalg.norm(np.asarray(wa, float) - np.asarray(wb, float), axis=-1)
    return float(np.sum(weights * d))


def join_distance(a, b, weights=None, vel_w=None):
    """The graph's join distance: pose distance + vel_w * velocity distance (feature dicts without start_w / end_w
    use the pose only)."""
    weights = JOINT_W if weights is None else weights
    vel_w = VEL_W if vel_w is None else vel_w
    d = pose_distance(a["end_e"], b["start_e"], weights)
    if vel_w > 0 and "end_w" in a and "start_w" in b:
        d += vel_w * velocity_distance(a["end_w"], b["start_w"], weights)
    return d


def features(E, T, ankle_y, keys):
    """E (K,J,3) Euler deg per key, T (K,3) Hips translationH, ankle_y (K,2) left/right ankle height, keys (K,) counts.
    start_e / end_e: the poses at the first / last key; foot0 / foot1: the foot carrying the weight (0 left, 1 right:
    the lower ankle); heading_deg: Hips yaw end - start; energy_raw: joint-weighted mean angular speed (deg/count);
    start_w / end_w (J,3): each joint's local rotation over the first / last VEL_KEYS keys (rotation vector, deg)."""
    E = np.asarray(E, float)
    R = rk.from_euler(E)
    v = max(1, min(VEL_KEYS, len(E) - 1))
    step = rk.angle_deg(np.swapaxes(R[:-1], -1, -2) @ R[1:])            # (K-1, J)
    speed = step / np.diff(np.asarray(keys, float))[:, None]
    energy = float(np.sum(JOINT_W * speed.mean(axis=0)) / np.sum(JOINT_W))
    return {
        "start_e": E[0].copy(), "end_e": E[-1].copy(),
        "hips_y0": float(T[0, 1]), "hips_y1": float(T[-1, 1]),
        "foot0": 0 if ankle_y[0, 0] <= ankle_y[0, 1] else 1,
        "foot1": 0 if ankle_y[-1, 0] <= ankle_y[-1, 1] else 1,
        "heading_deg": float(_wrap(E[-1, 0, 1] - E[0, 0, 1])),
        "energy_raw": energy,
        "start_w": rotvec_deg(np.swapaxes(R[0], -1, -2) @ R[v]),
        "end_w": rotvec_deg(np.swapaxes(R[-1 - v], -1, -2) @ R[-1]),
    }


HIPS_DY_MAX = 0.03   # H: the largest Hips height step a join may hide


def build_graph(pieces, min_out=3, max_out=12):
    """Join graph over pieces (dicts with id, slug, index + features). Edge = {to, dist, natural, join}. The natural
    successor (same slug, index + 1) always joins (1 count). A cross edge needs the same weight foot and a Hips height
    step <= HIPS_DY_MAX; join 1 up to t1, join 2 up to 1.5 t1, where t1 rises from the 20th percentile of the cross
    distances (step 5) until every piece has min_out edges or t1 reaches the 60th percentile. At most max_out edges per
    piece (natural first, then the closest). Pieces with no way in or out are dropped until stable.
    Returns (kept pieces with an "edges" list, report)."""
    n = len(pieces)
    nat = {}
    by_key = {(p["slug"], p["index"]): i for i, p in enumerate(pieces)}
    for i, p in enumerate(pieces):
        j = by_key.get((p["slug"], p["index"] + 1))
        if j is not None:
            nat[i] = j
    cross = []
    for i, a in enumerate(pieces):
        for j, b in enumerate(pieces):
            if i == j or nat.get(i) == j:
                continue
            if a["foot1"] != b["foot0"] or abs(a["hips_y1"] - b["hips_y0"]) > HIPS_DY_MAX:
                continue
            cross.append((i, j, join_distance(a, b)))
    D = np.array([c[2] for c in cross]) if cross else np.zeros(0)
    t1 = 0.0
    if len(D):
        for pct in range(20, 61, 5):
            t1 = float(np.percentile(D, pct))
            deg = np.zeros(n, int)
            for i in nat:
                deg[i] += 1
            for i, j, d in cross:
                if d <= t1:
                    deg[i] += 1
            if deg.min() >= min_out:
                break
    edges = {i: [] for i in range(n)}
    for i, j in nat.items():
        edges[i].append({"to": j, "dist": join_distance(pieces[i], pieces[j]),
                         "natural": True, "join": 1})
    for i, j, d in cross:
        if d <= t1:
            edges[i].append({"to": j, "dist": d, "natural": False, "join": 1})
        elif d <= 1.5 * t1:
            edges[i].append({"to": j, "dist": d, "natural": False, "join": 2})
    for i in edges:
        edges[i].sort(key=lambda e: (not e["natural"], e["dist"]))
        del edges[i][max_out:]
    alive = set(range(n))
    while True:
        has_in = {e["to"] for i in alive for e in edges[i] if e["to"] in alive}
        dead = {i for i in alive if i not in has_in or not any(e["to"] in alive for e in edges[i])}
        if not dead:
            break
        alive -= dead
    kept = []
    for i in sorted(alive):
        p = dict(pieces[i])
        p["edges"] = [dict(e, to=pieces[e["to"]]["id"]) for e in edges[i] if e["to"] in alive]
        kept.append(p)
    outs = [len(p["edges"]) for p in kept] or [0]
    j1 = [e["dist"] for p in kept for e in p["edges"] if e["join"] == 1]
    j2 = [e["dist"] for p in kept for e in p["edges"] if e["join"] == 2]
    rep = {"pieces": n, "kept": len(kept), "t1": t1,
           "edges_min": min(outs), "edges_median": float(np.median(outs)), "edges_max": max(outs),
           "worst_join1": max(j1) if j1 else 0.0, "worst_join2": max(j2) if j2 else 0.0,
           "join2_edges": len(j2), "dropped": [pieces[i]["id"] for i in range(n) if i not in alive]}
    return kept, rep


def graph_json(pieces, style_map, piece_counts):
    """The engine's flow/graph.json (schema flow-1); energy normalised 0..1 over the given pieces."""
    en = np.array([p["energy_raw"] for p in pieces], float)
    lo, hi = (float(en.min()), float(en.max())) if len(en) else (0.0, 1.0)
    span = hi - lo if hi > lo else 1.0
    out = []
    for p, e in zip(pieces, en):
        out.append({"id": p["id"], "motion": "flow." + p["id"], "recording": p["slug"], "index": int(p["index"]),
                    "energy": round(float((e - lo) / span), 4), "foot0": int(p["foot0"]), "foot1": int(p["foot1"]),
                    "headingDeg": round(float(p["heading_deg"]), 2), "bpm": round(float(p.get("bpm", 0.0)), 1),
                    "edges": [{"to": x["to"], "dist": round(float(x["dist"]), 2), "natural": bool(x["natural"]),
                               "join": int(x["join"])} for x in p["edges"]]})
    return {"schemaVersion": "flow-1", "pieceCounts": int(piece_counts), "pieces": out,
            "styles": {k: list(v) for k, v in style_map.items()}}


NS = "flow"


def recording_pieces(c, ret, chain, neu, rig, piece_counts):
    """Pieces of one loaded recording (rokoko_to_content.load_recordings clip): per piece the motion data (keys E, T)
    and its features."""
    bpm = c["tm"]["bpm"]
    per = rk.FPS * 60.0 / bpm
    keys = piece_keys(piece_counts)
    hb = neu.worldP[chain.bone[0]]
    P = ret.fk(c["W"], c["hips"])
    ank = np.stack([P[rig.g["index"][rk.PFX + n]][:, 1] for n in ("LeftFoot", "RightFoot")], -1) / neu.H
    out = []
    for n, _ in enumerate(cut_pieces(len(c["W"]), c["phase"], bpm, rk.FPS, piece_counts)):
        ff = np.clip(piece_frames(c["phase"], bpm, rk.FPS, piece_counts, n, keys), 0, len(c["W"]) - 1)
        _, E, _ = chain.solve(c["W"][ff][:, c["canon"]])
        H = c["hips"][ff]
        T = np.zeros((len(keys), 3))
        T[:, 0] = (H[:, 0] - H[0, 0]) / neu.H
        T[:, 2] = (H[:, 2] - H[0, 2]) / neu.H
        T[:, 1] = (H[:, 1] - hb[1]) / neu.H
        T = np.round(np.clip(T, -rk.RAW_MAX_H, rk.RAW_MAX_H), 4)
        p = {"id": "%s-%02d" % (c["slug"], n), "slug": c["slug"], "index": n, "E": E, "T": T, "keys": keys,
             "bpm": bpm}
        p.update(features(E, T, ank[ff], keys))
        out.append(p)
    return out


def write_content(repo, pieces, graph, piece_counts):
    dance = os.path.join(repo, "content", "dance")
    mdir = os.path.join(dance, "motions", NS)
    import shutil
    shutil.rmtree(mdir, ignore_errors=True)
    os.makedirs(mdir)
    os.makedirs(os.path.join(dance, "flow"), exist_ok=True)
    rels = []
    for p in pieces:
        text = rk.motion_json("%s.%s" % (NS, p["id"]), ["flow", "mocap", p["slug"], "full-body"], p["E"], p["T"],
                              p["keys"], dur=piece_counts)
        text = text.replace('  "loop": true,', '  "loop": false,')
        rel = "motions/%s/%s.json" % (NS, p["id"])
        with open(os.path.join(dance, rel), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        rels.append(rel)
    import json
    with open(os.path.join(dance, "flow", "graph.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps(graph, indent=1) + "\n")
    old_ns = rk.NS
    rk.NS = NS
    try:
        rk.write_index(os.path.join(dance, "index.json"), {"motions": rels})
    finally:
        rk.NS = old_ns


TAIL_KEYS = 4          # the last half count of a recording (KEY_STEP 0.125)
TAIL_RATIO = 1.5       # a joint stepping this much over its own p99.5 there is an end-of-take glitch


def drop_glitchy_tail(pieces):
    """One recording's pieces (in order, with "E" keys): drops the last piece when, in its last TAIL_KEYS keys, some
    joint steps more than TAIL_RATIO x that joint's p99.5 step over the rest of the recording - a capture glitch at
    the end of the take (with-drink's left knee turned 37 deg in one key, ~5x anything else it does). Returns
    (pieces, reason or "")."""
    if len(pieces) < 2:
        return pieces, ""
    steps = []
    for p in pieces:
        R = rk.from_euler(np.asarray(p["E"], float))
        steps.append(rk.angle_deg(np.swapaxes(R[:-1], -1, -2) @ R[1:]))   # (K-1, J)
    s = np.concatenate(steps)
    body, tail = s[:-TAIL_KEYS], s[-TAIL_KEYS:]
    ref = np.maximum(np.percentile(body, 99.5, axis=0), 1.0)
    ratio = tail.max(axis=0) / ref
    j = int(np.argmax(ratio))
    if ratio[j] > TAIL_RATIO:
        return pieces[:-1], "%s %.0f deg in one key (%.1f x its p99.5)" % (JOINTS[j], tail[:, j].max(), ratio[j])
    return pieces, ""


# the flow styles: the Rokoko map plus Trance (the fastest take) - a song read as Trance (128-140 BPM) walked with no
# style at all (08 music run: 14 recording changes a minute)
FLOW_STYLE_MAP = dict(rk.STYLE_MAP, **{"trance.style": ["party"]})

STILL_RATIO = 0.2      # a piece moving less than this x its recording's median energy is the dancer standing still


def drop_still(pieces):
    """One recording's pieces (with "energy_raw"): drops the pieces where the dancer barely moves - less than
    STILL_RATIO x the recording's median energy (FineDance takes open with the dancer standing still for several
    counts; the calm energy target walked straight into them: a 7-s stop in the 08 music run). Returns
    (pieces, number dropped)."""
    if len(pieces) < 3:
        return pieces, 0
    med = float(np.median([p["energy_raw"] for p in pieces]))
    # a hold: one whole count inside the piece where the body nearly stops (jazz holds of 1-2 s stopped the figure in
    # the 02 / 13 music runs) - the count's joint-weighted speed under HOLD_RATIO x the recording's median energy
    keep = [p for p in pieces if p["energy_raw"] >= STILL_RATIO * med and not _has_hold(p, HOLD_RATIO * med)]
    return keep, len(pieces) - len(keep)


HOLD_RATIO = 0.15


def _has_hold(p, floor):
    if "E" not in p:
        return False
    R = rk.from_euler(np.asarray(p["E"], float))
    step = rk.angle_deg(np.swapaxes(R[:-1], -1, -2) @ R[1:]) / KEY_STEP          # (K-1, J) deg per count
    speed = (step @ JOINT_W) / np.sum(JOINT_W)                                     # (K-1,)
    per = int(round(1.0 / KEY_STEP))                                               # keys per count
    if len(speed) < per:
        return False
    win = np.convolve(speed, np.ones(per) / per, mode="valid")
    return float(win.min()) < floor


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--piece-counts", type=int, default=4, choices=[4, 8])
    ap.add_argument("--write", action="store_true")
    a = ap.parse_args()
    clips, ret, chain, neu, rig = rk.load_recordings(a.src, a.repo)
    pieces = []
    for c in clips:
        ps = recording_pieces(c, ret, chain, neu, rig, a.piece_counts)
        ps, why = drop_glitchy_tail(ps)
        ps, still = drop_still(ps)
        print("  %-16s %5.1f BPM: %d pieces of %d counts%s%s" % (c["slug"], c["tm"]["bpm"], len(ps), a.piece_counts,
                                                                ("; last piece dropped: " + why) if why else "",
                                                                ("; %d still pieces dropped" % still) if still else ""))
        pieces += ps
    kept, rep = build_graph(pieces)
    print("\nflow graph: %(pieces)d pieces, %(kept)d kept; t1 %(t1).1f; edges per piece min %(edges_min)d median "
          "%(edges_median).1f max %(edges_max)d; worst join-1 %(worst_join1).1f, join-2 %(worst_join2).1f "
          "(%(join2_edges)d join-2 edges)" % rep)
    print("dropped: %s" % (", ".join(rep["dropped"]) or "none"))
    en = np.array([p["energy_raw"] for p in kept])
    print("energy (deg/count): min %.1f median %.1f max %.1f" % (en.min(), np.median(en), en.max()))
    if a.write:
        graph = graph_json(kept, FLOW_STYLE_MAP, a.piece_counts)
        write_content(a.repo, kept, graph, a.piece_counts)
        print("wrote %d piece motions, flow/graph.json and index.json" % len(kept))


if __name__ == "__main__":
    main()
