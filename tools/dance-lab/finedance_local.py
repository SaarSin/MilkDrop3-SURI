"""FineDance as LOCAL-ONLY flow content for a worktree's content/dance/local (git-ignored, never packaged).

FineDance is licensed for non-commercial research only and may not be redistributed without written permission.
This tool writes into <dest>/content/dance/local only, which the engine loads on this machine (local/index.json adds
the piece motions, local/flow/graph.json replaces the shipped flow graph) and which build.ps1 drops from packages.

The local graph joins the Rokoko pieces (the shipped flow content, motions flow.<id>) and the FineDance pieces
(motions finedance.<genre>-<seq>-<nn>) with the same rules as flow_build (velocity in the join distance), so the walk
can move between them.

Usage (python -I):
  finedance_local.py --root <finedance> --rokoko <rokoko/src/Dancing> --dest <worktree> [--genres ...] [--max-seqs 8]
  finedance_local.py --dest <worktree> --remove
"""
import argparse
import json
import os
import shutil
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import finedance_flow as ff  # noqa: E402
import flow_build as fb  # noqa: E402
import rokoko_to_content as rk  # noqa: E402

# FineDance genre -> the engine's music styles (Rokoko keeps rk.STYLE_MAP)
GENRE_STYLES = {
    "Hiphop": ["hiphop.style"],
    "Popping": ["hiphop.style", "house.style", "trance.style"],
    "Jazz": ["house.style", "deephouse.style", "chillout.style"],
}
NOTE = """Local-only dance content (never commit, never package).

local/motions/finedance and local/flow/graph.json are derived from FineDance (Li et al., ICCV 2023), licensed
for non-commercial research only; it may not be redistributed without Prof. Xiu Li's written permission.
Written by tools/dance-lab/finedance_local.py (branch suri/p17-finedance). Delete this folder to go back to the
shipped flow graph.
"""


def prune(pieces, edges):
    """Drops pieces with no way in or out until stable (as flow_build.build_graph); returns kept pieces with an
    "edges" list of {to (id), dist, natural, join}."""
    alive = set(range(len(pieces)))
    while True:
        has_in = {j for i in alive for j, _, _, _ in edges[i] if j in alive}
        dead = {i for i in alive if i not in has_in or not any(j in alive for j, _, _, _ in edges[i])}
        if not dead:
            break
        alive -= dead
    kept = []
    for i in sorted(alive):
        p = dict(pieces[i])
        p["edges"] = [{"to": pieces[j]["id"], "dist": d, "natural": nt, "join": jn}
                      for j, d, nt, jn in edges[i] if j in alive]
        kept.append(p)
    return kept


def _edge(x):
    """An edge with the loader's defaults left out (natural false, join 1): the graph must stay under the content
    loader's 1 MB per file."""
    e = {"to": x["to"], "dist": round(float(x["dist"]), 1)}
    if x["natural"]:
        e["natural"] = True
    if int(x["join"]) != 1:
        e["join"] = int(x["join"])
    return e


def graph_json(kept, styles):
    en = np.array([p["energy_raw"] for p in kept], float)
    lo, hi = float(en.min()), float(en.max())
    span = hi - lo if hi > lo else 1.0
    out = []
    for p, e in zip(kept, en):
        out.append({"id": p["id"], "motion": p["motion"], "recording": p["slug"], "index": int(p["index"]),
                    "energy": round(float((e - lo) / span), 4), "foot0": int(p["foot0"]), "foot1": int(p["foot1"]),
                    "headingDeg": round(float(p["heading_deg"]), 2), "bpm": round(float(p.get("bpm", 0.0)), 1),
                    "edges": [_edge(x) for x in p["edges"]]})
    return {"schemaVersion": "flow-1", "pieceCounts": ff.PIECE, "pieces": out, "styles": styles}


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--root")
    a.add_argument("--rokoko")
    a.add_argument("--dest", required=True, help="the worktree whose content/dance/local is written")
    a.add_argument("--genres", nargs="+", default=["Hiphop", "Popping", "Jazz"])
    a.add_argument("--max-seqs", type=int, default=8, help="per genre")
    a.add_argument("--remove", action="store_true")
    a = a.parse_args()
    local = os.path.join(a.dest, "content", "dance", "local")
    if a.remove:
        shutil.rmtree(local, ignore_errors=True)
        print("removed", local)
        return
    if not (a.root and a.rokoko):
        raise SystemExit("--root and --rokoko are required")

    # Rokoko pieces (shipped motions flow.<id>), exactly as flow_build cuts them
    clips, ret, chain, neu, rig = rk.load_recordings(a.rokoko, a.dest)
    pieces = []
    for c in clips:
        ps, _ = fb.drop_glitchy_tail(fb.recording_pieces(c, ret, chain, neu, rig, ff.PIECE))   # as flow_build
        ps, _ = fb.drop_still(ps)
        for p in ps:
            p["motion"] = "flow." + p["id"]
            pieces.append(p)
    n_rk = len(pieces)

    # FineDance pieces
    mdl = ff.Model(a.dest)
    labels = {f[:-5]: json.load(open(os.path.join(a.root, "label_json", f), encoding="utf-8"))
              for f in os.listdir(os.path.join(a.root, "label_json"))}
    have = {f[:-4] for f in os.listdir(os.path.join(a.root, "motion"))}
    styles = {k: list(v) for k, v in fb.FLOW_STYLE_MAP.items()}
    for g in a.genres:
        for sid in sorted(k for k, v in labels.items() if v.get("style2") == g and k in have)[:a.max_seqs]:
            s = ff.load_seq(a.root, sid)
            mdl.place(s)
            slug = "fd-%s-%s" % (g.lower(), sid)
            ps, why = fb.drop_glitchy_tail(ff.pieces_of(s, mdl))
            ps, still = fb.drop_still(ps)
            if why or still:
                print("  %s: %s%s" % (slug, ("last piece dropped: " + why + "; ") if why else "",
                                       ("%d still pieces dropped" % still) if still else ""))
            for p in ps:
                p["slug"] = slug
                p["id"] = "%s-%s-%02d" % (g.lower(), sid, p["index"])
                p["motion"] = "finedance." + p["id"]
                pieces.append(p)
            for st in GENRE_STYLES.get(g, []):
                styles.setdefault(st, []).append(slug)
    print("pieces: %d Rokoko + %d FineDance" % (n_rk, len(pieces) - n_rk))

    edges, rep = ff.build_graph(pieces, fb.VEL_W)
    kept = prune(pieces, edges)
    outs = [len(p["edges"]) for p in kept]
    src = {p["id"]: p["motion"].startswith("flow.") for p in kept}
    mixed = sum(1 for p in kept for e in p["edges"] if src[p["id"]] != src[e["to"]])
    print("graph: %d kept of %d; edges per piece min %d median %.0f max %d; %d edges between Rokoko and FineDance" % (
        len(kept), len(pieces), min(outs), float(np.median(outs)), max(outs), mixed))

    shutil.rmtree(local, ignore_errors=True)
    mdir = os.path.join(local, "motions", "finedance")
    os.makedirs(mdir)
    os.makedirs(os.path.join(local, "flow"))
    rels = []
    for p in kept:
        if not p["motion"].startswith("finedance."):
            continue
        text = rk.motion_json(p["motion"], ["flow", "mocap", "finedance", "full-body"], p["E"], p["T"], p["keys"],
                              dur=ff.PIECE)
        text = text.replace('  "loop": true,', '  "loop": false,')
        text = json.dumps(json.loads(text), separators=(",", ":"))     # compact: ~1,400 files load at start-up
        rel = "local/motions/finedance/%s.json" % p["id"]
        with open(os.path.join(a.dest, "content", "dance", rel), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        rels.append(rel)
    with open(os.path.join(local, "index.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump({"motions": rels}, f, indent=1)
    with open(os.path.join(local, "flow", "graph.json"), "w", encoding="utf-8", newline="\n") as f:
        text = json.dumps(graph_json(kept, styles), separators=(",", ":")) + "\n"
        if len(text.encode("utf-8")) > 1000000:
            raise SystemExit("local/flow/graph.json would be %d bytes (> 1 MB): use fewer --max-seqs" % len(text))
        f.write(text)
    with open(os.path.join(local, "LOCAL-ONLY.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write(NOTE)
    for st in sorted(styles):
        print("  %-16s %s" % (st, ", ".join(styles[st])))
    print("wrote %d FineDance motions, local/index.json and local/flow/graph.json under %s" % (len(rels), local))


if __name__ == "__main__":
    main()
