#!/usr/bin/env python3
"""Convert the supplied ship.gltf into MiniSkytrip's ship OBJ + .col.

Usage: v18_gltf_ship.py <models-dir> <MiniSkytrip-sd-dir>

ship.gltf holds the ferry model (Mesh0 = hull/cabin, material Comb2 ->
ship_01.png; Mesh1 = flat wake/foam plane at y=0, material Comb3 ->
ship_a_01.png, the material ship.json scrolls).  Map coordinates are in raw
map units, the same units as the land OBJ, so the engine loads it with the
land's scale (0.005 * LAND_SCALE) and places it on the sea with the same
raw -> world mapping.

OBJ conventions match tools/v18_gltf_land.py: vt = 1 - glTF v (the engine
samples the land and sky with the OBJ v as authored), vertex colours from
COLOR_0 into <name>.col (4 bytes R,G,B,A per OBJ vertex).
"""
import json, os, shutil, struct, sys

MD, SD = sys.argv[1], sys.argv[2]
g = json.load(open(os.path.join(MD, 'ship.gltf')))
binbuf = open(os.path.join(MD, 'ship.bin'), 'rb').read()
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
        out.append(v if n > 1 else v[0])
    return out


# material name -> project slot (0 = ship_01.png, 1 = ship_a_01.png/wake)
SLOT = {'Comb2': 0, 'Comb3': 1}
lines = ['# MiniSkytrip v1.8: skytrip ferry (ship.gltf), raw map units, 2 material slots', 'o ship']
vlines, vtlines = [], []
fslots = [[], []]
cols = bytearray()
vcount = 0
for mi, mesh in enumerate(g['meshes']):
    p = mesh['primitives'][0]
    sl = SLOT[g['materials'][p['material']]['name']]
    P = acc(p['attributes']['POSITION'])
    UV = acc(p['attributes']['TEXCOORD_0'])
    C = acc(p['attributes']['COLOR_0']) if 'COLOR_0' in p['attributes'] else None
    I = acc(p['indices'])
    base = vcount
    for k in range(len(P)):
        x, y, z = P[k]
        u, v = UV[k]
        vlines.append('v %.4f %.4f %.4f' % (x, y, z))
        vtlines.append('vt %.6f %.6f' % (u, 1.0 - v))
        c = C[k] if C else (1.0, 1.0, 1.0, 1.0)
        cols += bytes((max(0, min(255, int(round(c[0] * 255)))), max(0, min(255, int(round(c[1] * 255)))),
                       max(0, min(255, int(round(c[2] * 255)))), 255))
    vcount += len(P)
    for k in range(0, len(I) - 2, 3):
        a, b, c = I[k] + base + 1, I[k + 1] + base + 1, I[k + 2] + base + 1
        fslots[sl].append('f %d/%d %d/%d %d/%d' % (a, a, b, b, c, c))
out = lines + vlines + vtlines
for sl in range(2):
    if not fslots[sl]:
        continue
    out.append('usemtl mat%d' % sl)
    out += fslots[sl]
open(os.path.join(SD, 'models/ship.obj'), 'w').write('\n'.join(out) + '\n')
open(os.path.join(SD, 'models/ship.col'), 'wb').write(bytes(cols))
shutil.copyfile(os.path.join(MD, 'ship_0.png'), os.path.join(SD, 'gfx/ship_01.png'))
shutil.copyfile(os.path.join(MD, 'ship_1.png'), os.path.join(SD, 'gfx/ship_a_01.png'))
print('ship.obj verts', vcount, 'faces', [len(f) for f in fslots], 'col bytes', len(cols))
