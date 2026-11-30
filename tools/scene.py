#!/usr/bin/env python3
"""Bouw een complete etappe (weg + geplaatste objecten) als één OBJ-scène.

.omp (objectplaatsing, FUN_0047c0b0 in Rd_main.cpp):
  u32 aantal
  per object 68 bytes:
    u32 chunk, u32 type(?), f32 x, y, z, f32 rotX, rotY, rotZ (graden; in praktijk alleen Y),
    char[32] naam (= anim-id uit etappeN.ini [objects], kolom 5), u32 ?
Wegtextures: etappeN.ini [textures] 0=gras 1=weg 2=vang 3=gra2 (koppeling aan
vlaksoort is een aanname, zie ROAD_TEX).

Assenstelsel: het spel is DirectX (linkshandig). OBJ/three.js is rechtshandig, dus z
wordt gespiegeld en de driehoekvolgorde omgedraaid.

Gebruik: scene.py <rcs-raw-map> <cd-data-map> <etappenummer> <uitvoermap>
"""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import d3d
import track

# vlaksoort -> index in [textures]  (aanname, visueel te controleren)
ROAD_TEX = {'road': 1, 'land': 0, 'extra': 3, 'rail': 2}


def read_omp(data):
    n = struct.unpack_from('<I', data, 0)[0]
    out = []
    for i in range(n):
        b = 4 + i * 68
        chunk, typ, x, y, z, rx, ry, rz = struct.unpack_from('<II6f', data, b)
        name = data[b + 32:b + 64].split(b'\0')[0].decode('latin-1')
        out.append(dict(chunk=chunk, type=typ, pos=(x, y, z), rot=(rx, ry, rz), name=name))
    return out


def tex_png(rawdir, outdir, texname, cache):
    """Zet texture om naar PNG met sleutelkleur (255,0,127) als transparant; geeft materiaalnaam."""
    mtl = texname.lower().replace('.', '_')  # met extensie: .pcx en .tga kunnen verschillen
    if mtl in cache:
        return mtl
    src = d3d.find_texture(rawdir, texname)
    cache[mtl] = None
    if src:
        from PIL import Image
        im = Image.open(src).convert('RGBA')
        px = im.load()
        for yy in range(im.height):
            for xx in range(im.width):
                r, g, b, _ = px[xx, yy]
                if r > 240 and g < 16 and 110 < b < 145:
                    px[xx, yy] = (0, 0, 0, 0)
        os.makedirs(os.path.join(outdir, 'tex'), exist_ok=True)
        im.save(os.path.join(outdir, 'tex', mtl + '.png'))
        cache[mtl] = f'tex/{mtl}.png'
    return mtl


def main():
    rawdir, datadir, n, outdir = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
    os.makedirs(outdir, exist_ok=True)
    base = os.path.join(datadir, f'etappe{n}')
    ini = d3d.read_ini_sections(base + '.ini')
    texlist = {int(k): v.split('\\')[-1] for k, v in ini.get('textures', []) if k.isdigit()}

    # anim-id -> (mesh, texture)
    objdefs = {}
    for k, v in ini.get('objects', []):
        if not k.isdigit():
            continue
        p = [s.strip() for s in v.split(',')]
        if len(p) >= 5 and p[0]:
            objdefs[p[4].lower()] = (p[0].split('\\')[-1].lower(), p[1].split('\\')[-1])

    cache, meshes = {}, {}
    vi = 1
    lines = []

    last_mtl = [None]

    def emit(verts, tris, mtl):
        nonlocal vi
        if mtl != last_mtl[0]:  # alleen bij wissel, anders krijgt de viewer duizenden groepen
            lines.append(f'usemtl {mtl}\n')
            last_mtl[0] = mtl
        for x, y, z, u, v in verts:
            lines.append(f'v {x:.3f} {y:.3f} {-z:.3f}\nvt {u:.4f} {1 - v:.4f}\n')
        for a, b, c in tris:
            lines.append(f'f {vi+a}/{vi+a} {vi+c}/{vi+c} {vi+b}/{vi+b}\n')  # winding om
        vi += len(verts)

    # weg
    rmp = track.read_rmp(open(base + '.rmp', 'rb').read())
    lines.append('o weg\n')
    for kind in track.KINDS:
        mtl = tex_png(rawdir, outdir, texlist[ROAD_TEX[kind]], cache)
        for ch in rmp['chunks']:
            for verts, tris in ch[kind]:
                emit([v[:5] for v in verts], tris, mtl)

    # objecten
    placed, missing = 0, set()
    lines.append('o objecten\n')
    last_mtl[0] = None
    for ob in read_omp(open(base + '.omp', 'rb').read()):
        dfn = objdefs.get(ob['name'].lower())
        if not dfn:
            missing.add(ob['name'])
            continue
        meshfile, texname = dfn
        if meshfile not in meshes:
            p = os.path.join(rawdir, meshfile)
            meshes[meshfile] = d3d.parse(open(p, 'rb').read()) if os.path.exists(p) else None
        m = meshes[meshfile]
        if m is None:
            missing.add(meshfile)
            continue
        mtl = tex_png(rawdir, outdir, texname, cache)
        ang = math.radians(ob['rot'][1])
        ca, sa = math.cos(ang), math.sin(ang)
        px, py, pz = ob['pos']
        verts = []
        for (x, y, z), (u, v) in zip(m.pos, m.uv):
            # rotatie om Y (linkshandig, DirectX-conventie)
            wx = x * ca + z * sa
            wz = -x * sa + z * ca
            verts.append((wx + px, y + py, wz + pz, u, v))
        emit(verts, [f[:3] for f in m.faces], mtl)
        placed += 1

    with open(os.path.join(outdir, 'scene.obj'), 'w') as o:
        o.write('mtllib scene.mtl\n')
        o.writelines(lines)
    with open(os.path.join(outdir, 'scene.mtl'), 'w') as o:
        for mtl, png in cache.items():
            o.write(f'newmtl {mtl}\nKd 1 1 1\n')
            if png:
                o.write(f'map_Kd {png}\n')
            o.write('\n')
    print(f'etappe{n}: {placed} objecten geplaatst, {vi-1} vertices, '
          f'{len(missing)} onbekend: {sorted(missing)[:8]}')


if __name__ == '__main__':
    main()
