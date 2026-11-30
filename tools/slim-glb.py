"""slim-glb.py: shrink a skinned GLB for the dancing figure (run by hand, once per new model).

The figure is drawn as a neon silhouette, so it needs no textures. This tool writes a NEW file
(the input is not changed) that:
  - removes images, textures, samplers and texture coordinates;
  - welds vertices that differ only in texture coordinates;
  - drops animation channels whose every key equals the joint's rest value (no visible change).
It does not simplify the mesh and adds no compression (the loader supports neither Draco nor meshopt).

usage: python -I tools/slim-glb.py <in.glb> <out.glb> [--rename-clip OLD=NEW ...] [--rest-fingers CLIP ...]
  --rename-clip  renames an animation clip, e.g. Idle_03=Idle_02 (the content's idle clip and the neutral pose
                 use the clip named Idle_02; Meshy may give a new model another idle clip).
  --rest-fingers drops the finger channels of a clip (its name before or after --rename-clip), so the fingers keep
                 the model's own hand shape. The neutral pose samples every joint from the idle clip and the dance
                 never moves fingers, so a clip with clenched fingers freezes the hands into claws (the 2026-11-29
                 Meshy dancer: 30-60 degrees per knuckle, on a rig with three finger bones for four fingers).
Example (2026-11-07): the 31k-triangle Meshy skeleton went from 5.7 MB to 2.0 MB.
Standard library only.
"""
import sys, struct, json, re

args = sys.argv[1:]
renames = {}
rest_fingers = set()
while '--rest-fingers' in args:
    i = args.index('--rest-fingers')
    if i + 1 >= len(args): sys.exit('--rest-fingers needs a clip name')
    rest_fingers.add(args[i + 1])
    del args[i:i + 2]
FINGER = re.compile(r'Hand(Thumb|Index|Middle|Ring|Pinky)\d', re.I)
while '--rename-clip' in args:
    i = args.index('--rename-clip')
    old, _, new = args[i + 1].partition('=')
    if not old or not new: sys.exit('--rename-clip needs OLD=NEW')
    renames[old] = new
    del args[i:i + 2]
if len(args) != 2: sys.exit(__doc__)
src, dst = args
b = open(src, 'rb').read()
jl = struct.unpack_from('<I', b, 12)[0]
j = json.loads(b[20:20 + jl])
bin_off = 20 + jl + 8
binc = b[bin_off:bin_off + struct.unpack_from('<I', b, 20 + jl)[0]]

CT = {5120: ('b', 1), 5121: ('B', 1), 5122: ('h', 2), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}

def read(ai):
    a = j['accessors'][ai]; v = j['bufferViews'][a['bufferView']]
    fmt, sz = CT[a['componentType']]; n = NC[a['type']]
    stride = v.get('byteStride', sz * n); base = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    return [struct.unpack_from('<%d%s' % (n, fmt), binc, base + i * stride) for i in range(a['count'])]

new_bin = bytearray(); new_views = []; new_acc = []

def put(rows, ctype, atype, target=None, minmax=False):
    fmt, sz = CT[ctype]; n = NC[atype]
    while len(new_bin) % 4: new_bin.append(0)
    off = len(new_bin)
    for r in rows: new_bin.extend(struct.pack('<%d%s' % (n, fmt), *r))
    view = {'buffer': 0, 'byteOffset': off, 'byteLength': len(new_bin) - off}
    if target: view['target'] = target
    new_views.append(view)
    acc = {'bufferView': len(new_views) - 1, 'componentType': ctype, 'count': len(rows), 'type': atype}
    if minmax:
        acc['min'] = [min(r[k] for r in rows) for k in range(n)]
        acc['max'] = [max(r[k] for r in rows) for k in range(n)]
    new_acc.append(acc)
    return len(new_acc) - 1

# meshes: weld and drop UVs
stats = []
for m in j['meshes']:
    for p in m['primitives']:
        at = p['attributes']
        keep = [k for k in ('POSITION', 'NORMAL', 'JOINTS_0', 'WEIGHTS_0') if k in at]
        cols = {k: read(at[k]) for k in keep}
        idx = [r[0] for r in read(p['indices'])]
        nv = len(cols['POSITION'])
        remap, uniq = {}, []
        newidx = [0] * nv
        for i in range(nv):
            key = tuple(round(x, 6) for k in keep for x in cols[k][i])
            if key not in remap: remap[key] = len(uniq); uniq.append(i)
            newidx[i] = remap[key]
        tris = [newidx[i] for i in idx]
        na = {}
        for k in keep:
            a = j['accessors'][at[k]]
            na[k] = put([cols[k][i] for i in uniq], a['componentType'], a['type'], 34962, minmax=(k == 'POSITION'))
        ictype = 5123 if len(uniq) < 65536 else 5125
        p['indices'] = put([(t,) for t in tris], ictype, 'SCALAR', 34963)
        p['attributes'] = na
        stats.append((nv, len(uniq), len(tris) // 3))

# skin
for s in j['skins']:
    if 'inverseBindMatrices' in s:
        s['inverseBindMatrices'] = put(read(s['inverseBindMatrices']), 5126, 'MAT4')

# animations: drop channels equal to the rest value
nodes = j['nodes']; dropped = kept = fingers = 0
names = [an.get('name') for an in j.get('animations', [])]
for c in rest_fingers:
    if c not in names and c not in [renames.get(n) for n in names]:
        sys.exit('no clip named %s for --rest-fingers (clips: %s)' % (c, ', '.join(map(str, names))))
REST = {'translation': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]}
for an in j.get('animations', []):
    chans, samps, smap = [], [], {}
    open_hand = an.get('name') in rest_fingers or renames.get(an.get('name')) in rest_fingers
    for c in an['channels']:
        if open_hand and FINGER.search(nodes[c['target']['node']].get('name', '')):
            fingers += 1; continue
        sm = an['samplers'][c['sampler']]; path = c['target']['path']
        out = read(sm['output']); rest = nodes[c['target']['node']].get(path, REST.get(path))
        if rest is not None and path in REST and sm.get('interpolation', 'LINEAR') != 'CUBICSPLINE':
            tol = 1e-5 * max(1.0, max(abs(x) for x in rest))
            def same(r):
                if path == 'rotation':
                    d = abs(sum(a * b for a, b in zip(r, rest)))
                    return d > 1 - 1e-7
                return all(abs(a - b) <= tol for a, b in zip(r, rest))
            if all(same(r) for r in out):
                dropped += 1; continue
        kept += 1
        key = c['sampler']
        if key not in smap:
            inp = read(sm['input'])
            ia = put(inp, 5126, 'SCALAR', minmax=True)
            oa = put(out, 5126, j['accessors'][sm['output']]['type'])
            samps.append({'input': ia, 'output': oa, 'interpolation': sm.get('interpolation', 'LINEAR')})
            smap[key] = len(samps) - 1
        chans.append({'sampler': smap[key], 'target': c['target']})
    an['channels'], an['samplers'] = chans, samps

# clip names
names = [an.get('name') for an in j.get('animations', [])]
for old, new in renames.items():
    if old not in names: sys.exit('no clip named %s (clips: %s)' % (old, ', '.join(map(str, names))))
    if new in names and new != old: sys.exit('a clip named %s already exists' % new)
for an in j.get('animations', []):
    if an.get('name') in renames:
        print('clip %s -> %s' % (an['name'], renames[an['name']]))
        an['name'] = renames[an['name']]

# textures, images, UV-dependent material parts
for k in ('images', 'textures', 'samplers'):
    j.pop(k, None)
for mt in j.get('materials', []):
    pbr = mt.get('pbrMetallicRoughness', {})
    for k in ('baseColorTexture', 'metallicRoughnessTexture'):
        pbr.pop(k, None)
    for k in ('normalTexture', 'occlusionTexture', 'emissiveTexture'):
        mt.pop(k, None)

j['accessors'] = new_acc; j['bufferViews'] = new_views
while len(new_bin) % 4: new_bin.append(0)
j['buffers'] = [{'byteLength': len(new_bin)}]
js = json.dumps(j, separators=(',', ':')).encode()
js += b' ' * ((4 - len(js) % 4) % 4)
total = 12 + 8 + len(js) + 8 + len(new_bin)
with open(dst, 'wb') as f:
    f.write(struct.pack('<III', 0x46546C67, 2, total))
    f.write(struct.pack('<I4s', len(js), b'JSON')); f.write(js)
    f.write(struct.pack('<I4s', len(new_bin), b'BIN\x00')); f.write(new_bin)
print('in %.2f MB -> out %.2f MB' % (len(b) / 1e6, total / 1e6))
for nv, nu, nt in stats: print('vertices %d -> %d, triangles %d' % (nv, nu, nt))
print('animation channels kept %d, dropped %d (equal to rest)' % (kept, dropped))
if rest_fingers: print('finger channels dropped %d (--rest-fingers)' % fingers)
