#!/usr/bin/env python3
"""Rebuild MiniSkytrip's sky dome from the supplied sky_trip_map.gltf.

Usage: v19_gltf_sky.py <models-dir> <MiniSkytrip-sd-dir>

The old sky OBJ only carried three objects (two cloud rings + the gradient
backdrop).  The glTF has the full ORAS Skytrip sky set, which v1.9 uses:

  slot 0  kumo_yoko_a2        low side cloud puffs     -> gfx/kumo_yoko_a2.png
  slot 1  a1 (kumo_yoko_a1)   mid side cloud puffs     -> gfx/kumo_yoko_a1.png
  slot 2  kumo_top_M__Comb__  high wispy cloud streaks -> gfx/hare_kumo_ue.png
                               (the authored zenith cap; its rim is faded out
                               through the vertex alpha, see below)
  slot 3  Comb11              horizon glow band        -> gfx/horizon.png
  slot 4  skytrip_hoshi       star field               -> gfx/star.png
  slot 5  sky_test            opaque gradient backdrop -> theme gradient textures

Slots 0..4 are drawn alpha-blended by drawSkyClouds (overlay mask bits 0..4),
slot 5 is the opaque backdrop drawn by drawModel pass 0 and repointed at the
time-of-day gradient slot in renderScene.

Coordinates: the map is in raw map units; the engine recentres the land on
kLandCentre (2394.35, -441.7) and the sky dome is loaded with keepOrigin, so
the converter subtracts the same centre from x/z here (y stays authored).
UVs follow tools/v18_gltf_land.py: vt = 1 - glTF v.  Vertex colours from
COLOR_0 go into models/skytrip_sky.col (boosted by the engine on load).

Cirrus (slot 2, v2.0rc): the authored kumo_top mesh is a cap around the
zenith (radii 0..20448, rim y 9598, about 25 degrees above the horizon) and
the geometry stays exactly as authored.  v1.9 drew it with the rim ring at
full strength, so its circular boundary was plainly visible ("a disc of
wispy lines").  The converter now writes a radial fade into the .col alpha
of the slot 2 vertices: full alpha inside 0.55 * rim radius, falling
smoothly to 0 at the rim (0.98 * topR), so the streak layer dissolves into
the sky instead of ending on a circle.  The engine multiplies the shader
alpha by the vertex alpha for every mesh; all other .col tables keep alpha
255, so only this layer is affected.  Positions and UVs are unchanged.
"""
import json, os, shutil, struct, sys

MD, SD = sys.argv[1], sys.argv[2]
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


# material name -> (project slot, gfx file copied from the material's image)
SLOT = {
    'kumo_yoko_a2':       (0, 'kumo_yoko_a2.png'),
    'a1':                 (1, 'kumo_yoko_a1.png'),
    'kumo_top_M__Comb__': (2, 'hare_kumo_ue.png'),
    'Comb11':             (3, 'horizon.png'),
    'skytrip_hoshi':      (4, 'star.png'),
    'sky_test':           (5, None),              # backdrop: built from gfx/sky.png
}
NSLOT = 6
CENTER_X, CENTER_Z = 2394.35, -441.7               # kLandCentre in source/main.cpp

mats = g['materials']
images = g['images']
matslot, matpng = [], []
for m in mats:
    sl, png = SLOT.get(m['name'], (None, None))
    matslot.append(sl)
    matpng.append(png)

# v2.0rc: measure the cirrus cap (slot 2) for its radial alpha fade.  The
# positions stay as authored; only the vertex alpha changes (see the module
# docstring).
def _slot_positions(want):
    out = []
    for node in g['nodes']:
        if 'mesh' not in node:
            continue
        for p in g['meshes'][node['mesh']]['primitives']:
            if matslot[p['material']] == want:
                out += acc(p['attributes']['POSITION'])
    return out

topP = _slot_positions(2)
topR = max((q[0] ** 2 + q[2] ** 2) ** 0.5 for q in topP)
topRimY = min(q[1] for q in topP)
FADE_IN = 0.55 * topR        # full strength inside this radius
FADE_OUT = 0.98 * topR       # transparent at the rim


def cirrus_alpha(r):
    t = (r - FADE_IN) / (FADE_OUT - FADE_IN)
    t = 0.0 if t < 0.0 else 1.0 if t > 1.0 else t
    return int(round(255.0 * (1.0 - t * t * (3.0 - 2.0 * t))))

fslots = [[] for _ in range(NSLOT)]
vlines, vtlines = [], []
cols = bytearray()
vcount = 0
for node in g['nodes']:
    if 'mesh' not in node:
        continue
    mesh = g['meshes'][node['mesh']]
    for p in mesh['primitives']:
        sl = matslot[p['material']]
        if sl is None:
            continue
        P = acc(p['attributes']['POSITION'])
        UV = acc(p['attributes']['TEXCOORD_0'])
        C = acc(p['attributes']['COLOR_0']) if 'COLOR_0' in p['attributes'] else None
        I = acc(p['indices'])
        base = vcount
        for k in range(len(P)):
            x, y, z = P[k]
            u, v = UV[k]
            vlines.append('v %.4f %.4f %.4f' % (x - CENTER_X, y, z - CENTER_Z))
            vtlines.append('vt %.6f %.6f' % (u, 1.0 - v))
            c = C[k] if C else (1.0, 1.0, 1.0, 1.0)
            # Cirrus (slot 2): radial alpha fade so its rim dissolves into
            # the sky instead of ending on a hard circle.
            a = cirrus_alpha((x * x + z * z) ** 0.5) if sl == 2 else 255
            cols += bytes((max(0, min(255, int(round(c[0] * 255)))),
                           max(0, min(255, int(round(c[1] * 255)))),
                           max(0, min(255, int(round(c[2] * 255)))), a))
        vcount += len(P)
        for k in range(0, len(I) - 2, 3):
            a, b, c = I[k] + base + 1, I[k + 1] + base + 1, I[k + 2] + base + 1
            fslots[sl].append('f %d/%d %d/%d %d/%d' % (a, a, b, b, c, c))
        # copy the texture next to the OBJ material table
        png = matpng[p['material']]
        if png:
            src = images[g['textures'][mats[p['material']]['pbrMetallicRoughness']['baseColorTexture']['index']]['source']]['uri']
            shutil.copyfile(os.path.join(MD, src), os.path.join(SD, 'gfx', png))

out = ['# MiniSkytrip v2.0: Skytrip sky dome (sky_trip_map.gltf), 6 material slots',
       '# 0 kumo_yoko_a2, 1 kumo_yoko_a1, 2 kumo_top (hare_kumo_ue), 3 horizon, 4 stars, 5 backdrop',
       'o skytrip_sky'] + vlines + vtlines
for sl in range(NSLOT):
    if not fslots[sl]:
        continue
    out.append('usemtl mat%d' % sl)
    out += fslots[sl]
open(os.path.join(SD, 'models/skytrip_sky.obj'), 'w').write('\n'.join(out) + '\n')
open(os.path.join(SD, 'models/skytrip_sky.col'), 'wb').write(bytes(cols))
print('skytrip_sky.obj verts', vcount, 'faces', [len(f) for f in fslots], 'col bytes', len(cols))
print('cirrus: authored cap R %.0f rim y %.0f, alpha fade %.0f..%.0f' % (topR, topRimY, FADE_IN, FADE_OUT))
