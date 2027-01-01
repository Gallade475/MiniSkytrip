#!/usr/bin/env python3
"""Rebuild the skytrip land OBJ/.col from the glTF converted map model.

Usage:
  v18_gltf_land.py diag  <models-dir> <MiniSkytrip-sd-dir>
  v18_gltf_land.py build <models-dir> <MiniSkytrip-sd-dir>

The glTF export holds every map object baked into map world space (positions
match the old ImageToStl OBJ byte for byte for the objects it did contain).
The old OBJ was missing several objects and had polySurface47_DUP (the
Mossdeep Space Center) at a wrong location, so the land model is rebuilt
from the glTF with the project's material slots and conventions.
"""
import json, struct, sys, os

MODE, MD, SD = sys.argv[1], sys.argv[2], sys.argv[3]
g = json.load(open(os.path.join(MD, 'sky_trip_map.gltf')))
binbuf = open(os.path.join(MD, 'sky_trip_map.bin'), 'rb').read()
CT = {5120: ('b', 1), 5121: ('B', 1), 5122: ('h', 2), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def acc(i):
    a = g['accessors'][i]
    bv = g['bufferViews'][a['bufferView']]
    fmt, sz = CT[a['componentType']]
    n = NC[a['type']]
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride', sz * n)
    out = []
    for k in range(a['count']):
        v = struct.unpack_from('<' + fmt * n, binbuf, off + k * stride)
        if a.get('normalized'):
            if fmt == 'B': v = tuple(c / 255.0 for c in v)
            elif fmt == 'H': v = tuple(c / 65535.0 for c in v)
            elif fmt == 'b': v = tuple(max(c / 127.0, -1.0) for c in v)
            elif fmt == 'h': v = tuple(max(c / 32767.0, -1.0) for c in v)
        out.append(v if n > 1 else v[0])
    return out


# material index -> project slot (None = sky/effect layer handled elsewhere)
SLOT = {'Comb2': 0, 'Comb3': 1, 'house': 2, 'worldmap_sea': 3, 'skytrip_alpha': 4, 'Comb4': 5}
matslot = []
for m in g['materials']:
    matslot.append(SLOT.get(m['name']))

models = []   # (mesh index, slot, P, UV, COL, idx)
for mi, mesh in enumerate(g['meshes']):
    p = mesh['primitives'][0]
    sl = matslot[p['material']]
    if sl is None:
        continue
    P = acc(p['attributes']['POSITION'])
    UV = acc(p['attributes']['TEXCOORD_0'])
    C = acc(p['attributes']['COLOR_0']) if 'COLOR_0' in p['attributes'] else None
    I = acc(p['indices'])
    models.append((mi, sl, P, UV, C, I))

if MODE == 'diag':
    objp = os.path.join(SD, 'models/ad45_rs_flight_lati_map_hiru.obj')
    V = []; VT = []; fv = {}
    for l in open(objp):
        if l.startswith('v '):
            a = l.split(); V.append((float(a[1]), float(a[2]), float(a[3])))
        elif l.startswith('vt '):
            a = l.split(); VT.append((float(a[1]), float(a[2])))
        elif l.startswith('f '):
            for t in l.split()[1:]:
                a = t.split('/'); fv[int(a[0]) - 1] = int(a[1]) - 1
    col = open(os.path.join(SD, 'models/ad45_rs_flight_lati_map_hiru.col'), 'rb').read()
    grid = {}
    for i, v in enumerate(V):
        grid.setdefault((round(v[0]), round(v[1]), round(v[2])), []).append(i)
    def find(p):
        k = (round(p[0]), round(p[1]), round(p[2]))
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for i in grid.get((k[0] + dx, k[1] + dy, k[2] + dz), ()):
                        q = V[i]
                        if abs(q[0] - p[0]) < 0.3 and abs(q[1] - p[1]) < 0.3 and abs(q[2] - p[2]) < 0.3:
                            return i
        return None
    tot = hit = 0
    uvok = uvflip = colok = colinv = 0
    samples = []
    for mi, sl, P, UV, C, I in models:
        h = 0
        for vi in range(len(P)):
            i = find(P[vi])
            if i is None: continue
            h += 1
            if i in fv:
                ou, ov = VT[fv[i]]
                u, v = UV[vi]
                if abs(ou - u) < 2e-3 and abs(ov - v) < 2e-3: uvok += 1
                elif abs(ou - u) < 2e-3 and abs(ov - (1 - v)) < 2e-3: uvflip += 1
                if C:
                    r = col[i * 4:i * 4 + 3]
                    if all(abs(r[k] - C[vi][k] * 255) <= 3 for k in range(3)): colok += 1
                    if all(abs(r[k] - C[vi][3 - k] * 255) <= 3 for k in range(3)): colinv += 1
        tot += len(P); hit += h
        print('mesh %2d slot %d verts %5d present-in-old %5d' % (mi, sl, len(P), h))
    print('total verts', tot, 'in old OBJ', hit, 'uv same', uvok, 'uv flipv', uvflip, 'col same', colok, 'col bgr', colinv)
    sys.exit(0)

# ---- build ----
# No coordinate shift: the engine's loadObjModel is given the old export's
# bounding-box centre (kLandCentre in source/main.cpp: raw 2394.35,
# -441.7) instead of recentring on the new OBJ's own bounding box (which is
# dominated by the much larger worldmap_sea sheet in the glTF).  That keeps
# every shared object at exactly the world position the old OBJ gave it.
delta = (0.0, 0.0, 0.0)
out = ['# MiniSkytrip v1.8: skytrip map (sky_trip_map.gltf), map world units, 6 material slots', 'o skytrip_map']
vt = []
cols = bytearray()
vcount = 0
fslots = [[] for _ in range(6)]
for sl in range(6):
    for mi, msl, P, UV, C, I in models:
        if msl != sl: continue
        base = vcount
        for k in range(len(P)):
            p = P[k]; u = UV[k]
            out.append('v %.4f %.4f %.4f' % (p[0], p[1], p[2]))
            vt.append('vt %.6f %.6f' % (u[0], 1.0 - u[1]))
            c = C[k] if C else (1.0, 1.0, 1.0, 1.0)
            cols += bytes((max(0, min(255, int(round(c[0] * 255)))), max(0, min(255, int(round(c[1] * 255)))),
                           max(0, min(255, int(round(c[2] * 255)))), 255))
        vcount += len(P)
        for k in range(0, len(I) - 2, 3):
            a, b, c = I[k] + base + 1, I[k + 1] + base + 1, I[k + 2] + base + 1
            fslots[sl].append('f %d/%d %d/%d %d/%d' % (a, a, b, b, c, c))
lines = out + vt
for sl in range(6):
    if not fslots[sl]: continue
    lines.append('usemtl mat%d' % sl)
    lines += fslots[sl]
open(os.path.join(SD, 'models/ad45_rs_flight_lati_map_hiru.obj'), 'w').write('\n'.join(lines) + '\n')
open(os.path.join(SD, 'models/ad45_rs_flight_lati_map_hiru.col'), 'wb').write(bytes(cols))
print('verts', vcount, 'faces', sum(len(f) for f in fslots), [len(f) for f in fslots], 'col bytes', len(cols))
