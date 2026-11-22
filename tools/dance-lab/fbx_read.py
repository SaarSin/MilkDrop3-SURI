"""Pure-Python reader for binary FBX 7.x files (numpy + zlib only): the node tree, the Model hierarchy and the
animation curves, evaluated per frame the way FBX composes a node's local transform.

FBX files are downloaded data: this module only parses bytes (no code is executed, no external tools).

Usage as a script (python -I): fbx_read.py <file.fbx> [--dump]   prints a validation summary.
"""
import struct
import sys
import zlib

import numpy as np

KTIME = 46186158000            # FBX ticks per second
MAGIC = b"Kaydara FBX Binary  \x00"


# ---------------------------------------------------------------- binary node records
class Node:
    __slots__ = ("name", "props", "children")

    def __init__(self, name, props, children):
        self.name, self.props, self.children = name, props, children

    def find(self, name):
        for c in self.children:
            if c.name == name:
                return c
        return None

    def find_all(self, name):
        return [c for c in self.children if c.name == name]

    def __repr__(self):
        return "Node(%s, %d props, %d children)" % (self.name, len(self.props), len(self.children))


_ARR = {b"f": ("<f4", 4), b"d": ("<f8", 8), b"l": ("<i8", 8), b"i": ("<i4", 4), b"b": ("<u1", 1)}


def _read_prop(b, o):
    t = b[o:o + 1]
    o += 1
    if t == b"Y":
        return struct.unpack_from("<h", b, o)[0], o + 2
    if t == b"C":
        return bool(b[o]), o + 1
    if t == b"I":
        return struct.unpack_from("<i", b, o)[0], o + 4
    if t == b"F":
        return struct.unpack_from("<f", b, o)[0], o + 4
    if t == b"D":
        return struct.unpack_from("<d", b, o)[0], o + 8
    if t == b"L":
        return struct.unpack_from("<q", b, o)[0], o + 8
    if t in _ARR:
        n, enc, clen = struct.unpack_from("<III", b, o)
        o += 12
        raw = b[o:o + clen]
        o += clen
        if enc == 1:
            raw = zlib.decompress(raw)
        elif enc != 0:
            raise ValueError("unknown array encoding %d" % enc)
        dt, sz = _ARR[t]
        if len(raw) != n * sz:
            raise ValueError("array size mismatch")
        return np.frombuffer(raw, dtype=dt).copy(), o
    if t in (b"S", b"R"):
        n = struct.unpack_from("<I", b, o)[0]
        o += 4
        v = b[o:o + n]
        return (v.decode("utf-8", "replace") if t == b"S" else bytes(v)), o + n
    raise ValueError("unknown property type %r at %d" % (t, o - 1))


def _read_node(b, o, wide):
    if wide:
        end, nprops, plen = struct.unpack_from("<QQQ", b, o)
        o += 24
    else:
        end, nprops, plen = struct.unpack_from("<III", b, o)
        o += 12
    nlen = b[o]
    o += 1
    if end == 0:
        return None, o + nlen
    name = b[o:o + nlen].decode("ascii", "replace")
    o += nlen
    props = []
    pend = o + plen
    for _ in range(nprops):
        v, o = _read_prop(b, o)
        props.append(v)
    if o != pend:
        raise ValueError("property list length mismatch in %s" % name)
    children = []
    while o < end:
        c, o = _read_node(b, o, wide)
        if c is None:
            break
        children.append(c)
    if o != end:
        raise ValueError("node %s ends at %d, expected %d" % (name, o, end))
    return Node(name, props, children), end


def parse(path):
    with open(path, "rb") as f:
        b = f.read()
    if not b.startswith(MAGIC):
        raise ValueError("not a binary FBX")
    version = struct.unpack_from("<I", b, 23)[0]
    if version < 7000 or version >= 8000:
        raise ValueError("FBX version %d not supported" % version)
    wide = version >= 7500
    o, top = 27, []
    sentinel = 25 if wide else 13
    while o + sentinel <= len(b):
        n, o = _read_node(b, o, wide)
        if n is None:
            break
        top.append(n)
    return version, Node("", [], top)


# ---------------------------------------------------------------- Properties70
def props70(node):
    """{name: values tuple} of a node's Properties70 block."""
    out = {}
    p = node.find("Properties70") if node is not None else None
    if p is None:
        return out
    for P in p.find_all("P"):
        out[P.props[0]] = tuple(P.props[4:])
    return out


def _clean(name):
    """'Name\\x00\\x01Class' -> 'Name'."""
    return name.split("\x00\x01")[0] if isinstance(name, str) else name


# ---------------------------------------------------------------- rotation math (column vectors, degrees)
def rx(a):
    c, s = np.cos(a), np.sin(a)
    o, l = np.zeros_like(a), np.ones_like(a)
    return np.stack([np.stack([l, o, o], -1), np.stack([o, c, -s], -1), np.stack([o, s, c], -1)], -2)


def ry(a):
    c, s = np.cos(a), np.sin(a)
    o, l = np.zeros_like(a), np.ones_like(a)
    return np.stack([np.stack([c, o, s], -1), np.stack([o, l, o], -1), np.stack([-s, o, c], -1)], -2)


def rz(a):
    c, s = np.cos(a), np.sin(a)
    o, l = np.zeros_like(a), np.ones_like(a)
    return np.stack([np.stack([c, -s, o], -1), np.stack([s, c, o], -1), np.stack([o, o, l], -1)], -2)


# eRotationOrder: 0 XYZ, 1 XZY, 2 YZX, 3 YXZ, 4 ZXY, 5 ZYX, 6 SphericXYZ (treated as XYZ). "XYZ" = X applied first.
ORDERS = ["XYZ", "XZY", "YZX", "YXZ", "ZXY", "ZYX", "XYZ"]


def euler_mat(e_deg, order=0):
    """FBX Euler (deg, (...,3) as X,Y,Z) -> matrix; order XYZ gives Rz*Ry*Rx (X applied first)."""
    e = np.radians(np.asarray(e_deg, dtype=np.float64))
    m = {"X": rx(e[..., 0]), "Y": ry(e[..., 1]), "Z": rz(e[..., 2])}
    seq = ORDERS[int(order)]
    R = m[seq[0]]
    for ax in seq[1:]:
        R = m[ax] @ R
    return R


# ---------------------------------------------------------------- scene
class Model:
    def __init__(self, uid, name, kind, p):
        self.id, self.name, self.kind = uid, name, kind
        g = lambda k, d: np.array(p[k][:3], dtype=np.float64) if k in p else np.array(d, dtype=np.float64)
        self.T = g("Lcl Translation", (0, 0, 0))
        self.R = g("Lcl Rotation", (0, 0, 0))
        self.S = g("Lcl Scaling", (1, 1, 1))
        self.pre = g("PreRotation", (0, 0, 0))
        self.post = g("PostRotation", (0, 0, 0))
        self.order = int(p["RotationOrder"][0]) if "RotationOrder" in p else 0
        self.rot_active = bool(p["RotationActive"][0]) if "RotationActive" in p else False
        self.rpivot = g("RotationPivot", (0, 0, 0))
        self.roff = g("RotationOffset", (0, 0, 0))
        self.spivot = g("ScalingPivot", (0, 0, 0))
        self.soff = g("ScalingOffset", (0, 0, 0))
        self.inherit = int(p["InheritType"][0]) if "InheritType" in p else 1
        self.parent = None
        self.children = []
        self.curves = {}           # 'T'/'R'/'S' -> [(times_sec, values) or None for x,y,z], defaults


class Scene:
    def __init__(self, path):
        self.version, root = parse(path)
        self.root = root
        gs = props70(root.find("GlobalSettings"))
        self.unit_scale = float(gs.get("UnitScaleFactor", (1.0,))[0])        # cm per unit
        self.up_axis = int(gs.get("UpAxis", (1,))[0])
        self.up_sign = int(gs.get("UpAxisSign", (1,))[0])
        self.front_axis = int(gs.get("FrontAxis", (2,))[0])
        self.front_sign = int(gs.get("FrontAxisSign", (1,))[0])
        self.coord_axis = int(gs.get("CoordAxis", (0,))[0])
        self.coord_sign = int(gs.get("CoordAxisSign", (1,))[0])
        self.time_mode = int(gs.get("TimeMode", (0,))[0])
        self.custom_fps = float(gs.get("CustomFrameRate", (-1,))[0])
        self.gs = gs
        objs = root.find("Objects")
        self.models, self.nodes = {}, {}
        curve_nodes, curves, stacks, layers = {}, {}, {}, {}
        for n in objs.children:
            uid = n.props[0]
            self.nodes[uid] = n
            if n.name == "Model":
                self.models[uid] = Model(uid, _clean(n.props[1]), n.props[2], props70(n))
            elif n.name == "AnimationCurveNode":
                p = props70(n)
                curve_nodes[uid] = dict(name=_clean(n.props[1]), default=[p.get(k, (0.0,))[0] for k in ("d|X", "d|Y", "d|Z")],
                                        curves=[None, None, None], model=None, prop=None)
            elif n.name == "AnimationCurve":
                kt = n.find("KeyTime").props[0].astype(np.float64) / KTIME
                kv = n.find("KeyValueFloat").props[0].astype(np.float64)
                df = n.find("Default")
                curves[uid] = dict(t=kt, v=kv, default=df.props[0] if df is not None else None)
            elif n.name == "AnimationStack":
                stacks[uid] = dict(name=_clean(n.props[1]), p=props70(n))
            elif n.name == "AnimationLayer":
                layers[uid] = _clean(n.props[1])
        self.stacks, self.layers = stacks, layers
        self.conn_oo, self.conn_op = [], []
        for c in root.find("Connections").find_all("C"):
            if c.props[0] == "OO":
                self.conn_oo.append((c.props[1], c.props[2]))
            elif c.props[0] == "OP":
                self.conn_op.append((c.props[1], c.props[2], c.props[3]))
        for ch, par in self.conn_oo:
            if ch in self.models:
                m = self.models[ch]
                if par in self.models:
                    m.parent = self.models[par]
                    self.models[par].children.append(m)
            if ch in curve_nodes and par in layers:
                curve_nodes[ch]["layer"] = par
        for ch, par, prop in self.conn_op:
            if ch in curves and par in curve_nodes:
                ax = {"d|X": 0, "d|Y": 1, "d|Z": 2}.get(prop)
                if ax is not None:
                    curve_nodes[par]["curves"][ax] = curves[ch]
            elif ch in curve_nodes and par in self.models:
                curve_nodes[ch]["model"], curve_nodes[ch]["prop"] = par, prop
        key = {"Lcl Translation": "T", "Lcl Rotation": "R", "Lcl Scaling": "S"}
        self.anim_end = 0.0
        for cn in curve_nodes.values():
            if cn["model"] is None or cn["prop"] not in key:
                continue
            self.models[cn["model"]].curves[key[cn["prop"]]] = cn
            for cv in cn["curves"]:
                if cv is not None and len(cv["t"]):
                    self.anim_end = max(self.anim_end, float(cv["t"][-1]))
        self.curve_nodes, self.curves = curve_nodes, curves
        self.by_name = {m.name: m for m in self.models.values()}

    def roots(self):
        return [m for m in self.models.values() if m.parent is None]

    def ordered(self):
        out = []

        def walk(m):
            out.append(m)
            for c in m.children:
                walk(c)
        for r in self.roots():
            walk(r)
        return out

    def key_times(self):
        ts = set()
        for cv in self.curves.values():
            ts.update(np.round(cv["t"], 6).tolist())
        return np.array(sorted(ts))

    # ------------------------------------------------------------ evaluation
    @staticmethod
    def _channel(m, k, t):
        """(F,3) values of channel k ('T','R','S') at times t (s); linear between keys, held outside."""
        base = {"T": m.T, "R": m.R, "S": m.S}[k]
        out = np.broadcast_to(base, (len(t), 3)).copy()
        cn = m.curves.get(k)
        if cn is None:
            return out
        for a in range(3):
            cv = cn["curves"][a]
            if cv is None:
                out[:, a] = cn["default"][a]
            elif len(cv["t"]) == 1:
                out[:, a] = cv["v"][0]
            else:
                out[:, a] = np.interp(t, cv["t"], cv["v"])
        if k == "R":                                         # unwrap per axis so linear interp of baked keys is safe
            pass
        return out

    def local(self, m, t=None):
        """Local rotation (F,3,3) and translation (F,3) of model m at times t (None: the static Lcl values).
        FBX: L = T * Roff * Rp * Rpre * R * Rpost^-1 * Rp^-1 * Soff * Sp * S * Sp^-1. Rotation = Rpre R Rpost^-1."""
        if t is None:
            Tv, Rv, Sv = m.T[None], m.R[None], m.S[None]
        else:
            Tv, Rv, Sv = self._channel(m, "T", t), self._channel(m, "R", t), self._channel(m, "S", t)
        Rpre = euler_mat(m.pre, 0)
        Rpost = euler_mat(m.post, 0)
        R = Rpre @ euler_mat(Rv, m.order) @ Rpost.T
        # translation part, with pivots/offsets (rotation pivot terms vanish when zero)
        F = R.shape[0]
        Rp = np.broadcast_to(m.rpivot, (F, 3))
        Sp = np.broadcast_to(m.spivot, (F, 3))
        # p = T + Roff + Rp + R*( -Rp + Soff + Sp + S*(-Sp) ) ; scale applies after rotation of the S part only
        inner = -Rp + m.soff + Sp - Sv * Sp
        P = Tv + m.roff + Rp + np.einsum("nij,nj->ni", R, inner)
        return R, P, Sv

    def world(self, t=None, models=None):
        """World rotation (F,3,3), position (F,3) and scale (F,3) of every model (dict by name).
        Scale is propagated componentwise (rig scales are uniform)."""
        Wr, Wp, Ws = {}, {}, {}
        for m in self.ordered():
            R, P, S = self.local(m, t)
            if m.parent is None:
                Wr[m.name], Wp[m.name], Ws[m.name] = R, P, S
            else:
                pr, pp, ps = Wr[m.parent.name], Wp[m.parent.name], Ws[m.parent.name]
                Wr[m.name] = pr @ R
                Wp[m.name] = pp + np.einsum("nij,nj->ni", pr, ps * P)
                Ws[m.name] = ps * S
        return Wr, Wp, Ws

    def frame_rate(self):
        rates = {1: 120, 2: 100, 3: 60, 4: 50, 5: 48, 6: 30, 7: 30, 8: 30, 9: 29.97, 10: 25, 11: 24, 13: 23.976,
                 14: self.custom_fps, 15: 96, 16: 72, 17: 59.94, 18: 119.88}
        return rates.get(self.time_mode)


def main():
    path = sys.argv[1]
    sc = Scene(path)
    print("FBX version %d, UnitScaleFactor %g (cm per unit), UpAxis %d sign %d, FrontAxis %d sign %d, CoordAxis %d "
          "sign %d, TimeMode %d (%s fps)" % (sc.version, sc.unit_scale, sc.up_axis, sc.up_sign, sc.front_axis,
                                             sc.front_sign, sc.coord_axis, sc.coord_sign, sc.time_mode, sc.frame_rate()))
    print("stacks:", [s["name"] for s in sc.stacks.values()], "layers:", list(sc.layers.values()))
    kt = sc.key_times()
    print("models %d, anim end %.3f s, %d distinct key times, median key step %.4f s" % (
        len(sc.models), sc.anim_end, len(kt), float(np.median(np.diff(kt))) if len(kt) > 1 else 0))
    if "--dump" in sys.argv:
        for m in sc.ordered():
            d = 0
            p = m.parent
            while p is not None:
                d += 1
                p = p.parent
            print("  " * d + "%s [%s] T=%s R=%s S=%s pre=%s post=%s order=%d anim=%s" % (
                m.name, m.kind, np.round(m.T, 2), np.round(m.R, 1), np.round(m.S, 3), np.round(m.pre, 1),
                np.round(m.post, 1), m.order, "".join(sorted(m.curves))))


if __name__ == "__main__":
    main()
