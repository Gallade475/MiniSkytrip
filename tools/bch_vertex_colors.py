#!/usr/bin/env python3
"""Build a .col vertex colour table for an OBJ from a CTR Studio glTF export.

MiniSkytrip's models are OBJ files (the 3DS has no room for a full glTF stack)
and the OBJ format has no vertex colour channel.  CTR Studio's glTF export
does: the game's BCH vertex colour attribute (PICAAttributeName.Color) lands
in COLOR_0.  This tool matches every OBJ face corner to the glTF vertex with
the same material, position and UV, and writes one RGBA byte quad per OBJ
`v` line, in file order:

    models/<name>.col        4 bytes (R, G, B, A) for every `v` in <name>.obj

The loader (loadObjModel in source/main.cpp, v25) reads that raw table next
to the OBJ and feeds it to the shader as vertex attribute 3 (v3, UBYTE4).

Why the matching is reliable: the glTF is exported from the same mesh as the
OBJ, so the positions agree to float precision; the only systematic
difference is the UV V axis, which glTF stores top-down and OBJ bottom-up
(glTF v = 1 - OBJ v), so the OBJ vt.v is flipped before comparing.  The
material of an OBJ `usemtl matN` section is inferred by trying every glTF
material on the section's first corners (the geometry decides), or can be
given explicitly with --slot N=material_name.

Usage:
    python3 tools/bch_vertex_colors.py <model.obj> <export.gltf|.glb> <out.col>
                                       [--slot N=material]... [--no-flip-v]

Exit status is 0 only when every face corner matched, every OBJ vertex got
a colour, and no vertex received two different colours.
"""
import argparse
import json
import math
import os
import struct
import sys

POS_TOL = 0.02      # world units (raw BCH units, same as the OBJ)
UV_TOL = 0.002
CELL = 1.0          # spatial hash cell, world units

COMPONENTS = {5120: ('b', 127.0), 5121: ('B', 255.0), 5122: ('h', 32767.0),
              5123: ('H', 65535.0), 5125: ('I', None), 5126: ('f', None)}
NCOMP = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


# --------------------------------------------------------------------------
# glTF / GLB reader
# --------------------------------------------------------------------------
def load_gltf(path):
    """Returns (json, [buffer bytes]) for a .gltf (external or data URI
    buffers) or a .glb file."""
    with open(path, 'rb') as f:
        raw = f.read()
    base = os.path.dirname(os.path.abspath(path))
    if raw[:4] == b'glTF':
        # GLB: 12-byte header, then length-prefixed chunks (JSON, then BIN).
        json_chunk = bin_chunk = None
        pos = 12
        while pos + 8 <= len(raw):
            clen, ctype = struct.unpack_from('<II', raw, pos)
            data = raw[pos + 8:pos + 8 + clen]
            if ctype == 0x4E4F534A:
                json_chunk = data
            elif ctype == 0x004E4942:
                bin_chunk = data
            pos += 8 + clen
        g = json.loads(json_chunk.decode('utf-8'))
        bufs = []
        for i, b in enumerate(g.get('buffers', [])):
            if b.get('uri') is None and i == 0 and bin_chunk is not None:
                bufs.append(bin_chunk)
            else:
                bufs.append(_buffer_from_uri(b['uri'], base))
        return g, bufs
    g = json.loads(raw.decode('utf-8'))
    return g, [_buffer_from_uri(b['uri'], base) for b in g.get('buffers', [])]


def _buffer_from_uri(uri, base):
    if uri.startswith('data:'):
        import base64
        return base64.b64decode(uri.split(',', 1)[1])
    with open(os.path.join(base, uri), 'rb') as f:
        return f.read()


def read_accessor(g, bufs, index):
    acc = g['accessors'][index]
    bv = g['bufferViews'][acc['bufferView']]
    fmt, norm = COMPONENTS[acc['componentType']]
    n = NCOMP[acc['type']]
    size = struct.calcsize('<' + fmt)
    stride = bv.get('byteStride') or n * size
    data = bufs[bv['buffer']]
    off = bv.get('byteOffset', 0) + acc.get('byteOffset', 0)
    out = []
    for i in range(acc['count']):
        vals = struct.unpack_from('<%d%s' % (n, fmt), data, off + i * stride)
        if acc.get('normalized') and norm:
            vals = tuple(v / norm for v in vals)
        out.append(vals)
    return out


# --------------------------------------------------------------------------
# Geometry sources
# --------------------------------------------------------------------------
def read_obj(path):
    """Returns (positions, texcoords, faces) where faces is a list of
    (material name, [(vi, ti), ...]) with 0-based indices."""
    v, vt, faces = [], [], []
    mat = ''
    with open(path, 'r', errors='replace') as f:
        for line in f:
            a = line.split()
            if not a:
                continue
            if a[0] == 'v':
                v.append((float(a[1]), float(a[2]), float(a[3])))
            elif a[0] == 'vt':
                vt.append((float(a[1]), float(a[2])))
            elif a[0] == 'usemtl':
                mat = a[1] if len(a) > 1 else ''
            elif a[0] == 'f':
                corners = []
                for tok in a[1:]:
                    s = tok.split('/')
                    vi = int(s[0])
                    ti = int(s[1]) if len(s) > 1 and s[1] else 0
                    corners.append((vi - 1 if vi > 0 else len(v) + vi,
                                    ti - 1 if ti > 0 else len(vt) + ti))
                # Fan-triangulate polygons exactly like the loader does.
                for k in range(1, len(corners) - 1):
                    faces.append((mat, [corners[0], corners[k], corners[k + 1]]))
    return v, vt, faces


def read_gltf_vertices(g, bufs):
    """material name -> list of (pos, (u, v), (r, g, b, a)).  Primitives of
    the same material are concatenated."""
    mats = [m.get('name', 'mat%d' % i) for i, m in enumerate(g.get('materials', []))]
    by_mat = {}
    for mesh in g.get('meshes', []):
        for prim in mesh.get('primitives', []):
            if prim.get('mode', 4) != 4:
                continue                       # only triangles carry colours
            at = prim['attributes']
            if 'POSITION' not in at or 'TEXCOORD_0' not in at:
                continue
            name = mats[prim['material']] if 'material' in prim else 'mat0'
            pos = read_accessor(g, bufs, at['POSITION'])
            uv = read_accessor(g, bufs, at['TEXCOORD_0'])
            col = (read_accessor(g, bufs, at['COLOR_0']) if 'COLOR_0' in at
                   else [(1.0, 1.0, 1.0, 1.0)] * len(pos))
            out = by_mat.setdefault(name, [])
            for i in range(len(pos)):
                c = col[i] if i < len(col) else (1.0, 1.0, 1.0, 1.0)
                if len(c) == 3:
                    c = (c[0], c[1], c[2], 1.0)
                out.append((pos[i], (uv[i][0], uv[i][1]), c))
    return by_mat


# --------------------------------------------------------------------------
# Matching
# --------------------------------------------------------------------------
class Matcher:
    def __init__(self, by_mat, flip_v=True):
        self.by_mat = by_mat
        self.flip_v = flip_v
        self.grid = {}
        for mat, verts in by_mat.items():
            for i, (p, _uv, _c) in enumerate(verts):
                key = (mat, int(math.floor(p[0] / CELL)),
                       int(math.floor(p[1] / CELL)), int(math.floor(p[2] / CELL)))
                self.grid.setdefault(key, []).append(i)

    def find(self, mat, p, u, v):
        """Index of the glTF vertex of `mat` at position p and UV (u, v), or
        None.  `v` is the raw OBJ vt.v; it is flipped when flip_v is set."""
        verts = self.by_mat.get(mat)
        if not verts:
            return None
        tv = (1.0 - v) if self.flip_v else v
        cx = int(math.floor(p[0] / CELL))
        cy = int(math.floor(p[1] / CELL))
        cz = int(math.floor(p[2] / CELL))
        best = None
        best_d = 1e30
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for i in self.grid.get((mat, cx + dx, cy + dy, cz + dz), ()):
                        q, uv, _c = verts[i]
                        dp = max(abs(p[0] - q[0]), abs(p[1] - q[1]), abs(p[2] - q[2]))
                        if dp >= POS_TOL:
                            continue
                        du = max(abs(u - uv[0]), abs(tv - uv[1]))
                        if du >= UV_TOL:
                            continue
                        d = dp + du * 100.0
                        if d < best_d:
                            best_d = d
                            best = i
        return best

    def guess_material(self, corners):
        """First glTF material under which every corner matches."""
        for mat in sorted(self.by_mat):
            if all(self.find(mat, *c) is not None for c in corners):
                return mat
        return None


def convert(obj_path, gltf_path, out_path, slot_map, flip_v=True):
    v, vt, faces = read_obj(obj_path)
    g, bufs = load_gltf(gltf_path)
    by_mat = read_gltf_vertices(g, bufs)
    m = Matcher(by_mat, flip_v)

    # Resolve the glTF material of every OBJ usemtl section once, from its
    # first few corners (the geometry decides; --slot overrides).
    section_mat = {}
    for mat, corners in faces:
        if mat in section_mat:
            continue
        if mat.startswith('mat') and mat[3:].isdigit() and int(mat[3:]) in slot_map:
            chosen = slot_map[int(mat[3:])]
            if chosen not in by_mat:
                raise SystemExit('slot %s: glTF has no material %r (has: %s)'
                                 % (mat, chosen, ', '.join(sorted(by_mat))))
        else:
            probes = [(v[vi], vt[ti][0], vt[ti][1])
                      for _m, cs in [(mat, corners)] for vi, ti in cs if ti >= 0]
            chosen = m.guess_material(probes[:3])
            if chosen is None:
                # The first face may be degenerate; try the section as a whole.
                sec = [(v[vi], vt[ti][0], vt[ti][1]) for fm, cs in faces if fm == mat
                       for vi, ti in cs if ti >= 0]
                for cand in sorted(by_mat):
                    if all(m.find(cand, *c) is not None for c in sec[::max(1, len(sec) // 37)]):
                        chosen = cand
                        break
            if chosen is None:
                raise SystemExit('usemtl %s: no glTF material matches its geometry '
                                 '(pass --slot %s=material)' % (mat, mat[3:]))
        section_mat[mat] = chosen
        print('  usemtl %-6s -> %s' % (mat, chosen))

    cols = [None] * len(v)
    corners_n = miss = conflict = 0
    for mat, cs in faces:
        gm = section_mat[mat]
        for vi, ti in cs:
            corners_n += 1
            if ti < 0:
                miss += 1
                continue
            p = v[vi]
            u, tv = vt[ti]
            gi = m.find(gm, p, u, tv)
            if gi is None:
                miss += 1
                continue
            c = by_mat[gm][gi][2]
            b = tuple(max(0, min(255, int(round(x * 255.0)))) for x in c[:4])
            if cols[vi] is None:
                cols[vi] = b
            elif cols[vi] != b:
                conflict += 1
                cols[vi] = tuple((cols[vi][k] + b[k]) // 2 for k in range(4))

    used = sum(1 for c in cols if c is not None)
    print('  OBJ vertices %d, coloured %d, face corners %d, unmatched %d, conflicts %d'
          % (len(v), used, corners_n, miss, conflict))
    if miss or used != len(v) or conflict:
        raise SystemExit('vertex colour conversion incomplete; no .col written')
    table = b''.join(bytes(c) for c in cols)
    with open(out_path, 'wb') as f:
        f.write(table)
    print('  wrote %s (%d bytes = %d x RGBA)' % (out_path, len(table), len(v)))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('obj', help='OBJ file the game loads (for example models/foo.obj)')
    ap.add_argument('gltf', help='CTR Studio glTF/GLB export of the same model')
    ap.add_argument('out', help='output .col path (next to the OBJ as <name>.col)')
    ap.add_argument('--slot', action='append', default=[], metavar='N=MATERIAL',
                    help='OBJ usemtl matN <- glTF material name (repeatable; '
                         'sections not listed are matched by geometry)')
    ap.add_argument('--no-flip-v', action='store_true',
                    help='do not apply glTF v = 1 - OBJ v when comparing UVs')
    args = ap.parse_args(argv)
    slot_map = {}
    for s in args.slot:
        k, _, name = s.partition('=')
        slot_map[int(k.replace('mat', ''))] = name
    convert(args.obj, args.gltf, args.out, slot_map, flip_v=not args.no_flip_v)


if __name__ == '__main__':
    main()
