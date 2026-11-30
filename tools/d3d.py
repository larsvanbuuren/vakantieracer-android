#!/usr/bin/env python3
"""Lezer voor VakantieRacer .d3d-modellen + export naar OBJ/MTL.

Formaat (little-endian):
  Nieuwe variant (1298 van 1371 bestanden):
    i32 -1, u32 nverts, u32 nfaces
    nverts x 49 bytes: f32 pos[3], f32 normal[3], f32 uv[2], f32 rgba[4], u8 flag
    nfaces x 9 bytes:  u16 a, u16 b, u16 c, u16 mat, u8 flag
  Oude variant (geen -1-marker):
    u32 nverts, u32 nfaces
    nverts x 33 bytes: f32 pos[3], f32 normal[3], f32 uv[2], u8 flag
    nfaces x 9 bytes (zelfde als hierboven)
De betekenis van mat/flag is nog onbekend. Welke texture bij een model hoort,
staat in data/etappeN.ini, sectie [objects].

Gebruik:
  d3d.py <rcs-raw-map> <etappeN.ini> <uitvoermap>
"""
import os
import struct
import sys
from dataclasses import dataclass, field


@dataclass
class Mesh:
    pos: list = field(default_factory=list)
    nrm: list = field(default_factory=list)
    uv: list = field(default_factory=list)
    rgba: list = field(default_factory=list)
    vflag: list = field(default_factory=list)
    faces: list = field(default_factory=list)  # (a, b, c, mat, flag)


def parse(data):
    m = Mesh()
    if data[:4] == b'\xff\xff\xff\xff':
        _, nv, nf = struct.unpack_from('<iII', data, 0)
        off, vsize, color = 12, 49, True
    else:
        nv, nf = struct.unpack_from('<II', data, 0)
        off, vsize, color = 8, 33, False
    if off + nv * vsize + nf * 9 != len(data):
        raise ValueError(f'grootte klopt niet ({nv} verts, {nf} faces, {len(data)} bytes)')
    for i in range(nv):
        b = off + i * vsize
        f = struct.unpack_from('<8f', data, b)
        m.pos.append(f[0:3])
        m.nrm.append(f[3:6])
        m.uv.append(f[6:8])
        if color:
            m.rgba.append(struct.unpack_from('<4f', data, b + 32))
            m.vflag.append(data[b + 48])
        else:
            m.rgba.append((1.0, 1.0, 1.0, 1.0))
            m.vflag.append(data[b + 32])
    b = off + nv * vsize
    for i in range(nf):
        a, bb, c, mat = struct.unpack_from('<4H', data, b + i * 9)
        m.faces.append((a, bb, c, mat, data[b + i * 9 + 8]))
    return m


def read_objects_ini(path):
    """Geeft lijst van (meshbestand, texturebestand, naam) uit [objects]."""
    out = []
    in_obj = False
    for line in open(path, encoding='latin-1'):
        line = line.split(';', 1)[0].strip()
        if line.startswith('['):
            in_obj = line.lower().startswith('[objects]')
            continue
        if not in_obj or '=' not in line:
            continue
        key, val = line.split('=', 1)
        if not key.strip().isdigit():
            continue
        parts = [p.strip() for p in val.split(',')]
        if len(parts) >= 3:
            out.append((parts[0].split('\\')[-1], parts[1].split('\\')[-1], parts[2]))
    return out


def read_ini_sections(path):
    """Eenvoudige ini-lezer: {sectie: [(sleutel, waarde), ...]} (sleutels lowercase)."""
    secs, cur = {}, None
    for line in open(path, encoding='latin-1'):
        line = line.split(';', 1)[0].strip()
        if line.startswith('[') and ']' in line:
            cur = line[1:line.index(']')].lower()
            secs.setdefault(cur, [])
        elif cur is not None and '=' in line:
            k, v = line.split('=', 1)
            secs[cur].append((k.strip().lower(), v.strip()))
    return secs


def find_texture(rawdir, name):
    """Zoek texture in het archief. Eerst de gevraagde extensie: van sommige atlassen
    (cars01-03, l1racer1/2) bestaan een .pcx én een .tga die van elkaar verschillen.
    Valt terug op de andere extensie omdat de ini's .tga/.pcx door elkaar gebruiken."""
    stem, _, ext0 = name.lower().rpartition('.')
    if not stem:
        stem, ext0 = ext0, ''
    order = ['.' + ext0] if ext0 in ('tga', 'pcx') else []
    order += [e for e in ('.tga', '.pcx') if e not in order]
    for ext in order:
        p = os.path.join(rawdir, stem + ext)
        if os.path.exists(p):
            return p
    return None


def write_obj(mesh, path, mtl_name=None, mtl_file=None):
    with open(path, 'w') as o:
        if mtl_file:
            o.write(f'mtllib {mtl_file}\nusemtl {mtl_name}\n')
        for p in mesh.pos:
            o.write('v %.5f %.5f %.5f\n' % p)
        for u, v in mesh.uv:
            o.write('vt %.5f %.5f\n' % (u, 1.0 - v))  # OBJ heeft v omhoog
        for n in mesh.nrm:
            o.write('vn %.5f %.5f %.5f\n' % n)
        for a, b, c, *_ in mesh.faces:
            o.write(f'f {a+1}/{a+1}/{a+1} {b+1}/{b+1}/{b+1} {c+1}/{c+1}/{c+1}\n')


def main():
    rawdir, ini, outdir = sys.argv[1:4]
    from PIL import Image
    os.makedirs(os.path.join(outdir, 'tex'), exist_ok=True)
    done, missing = set(), []
    mtl_lines = []
    for meshfile, texfile, name in read_objects_ini(ini):
        if not meshfile or meshfile in done:
            continue
        mp = os.path.join(rawdir, meshfile.lower())
        if not os.path.exists(mp):
            missing.append(meshfile)
            continue
        done.add(meshfile)
        mesh = parse(open(mp, 'rb').read())
        tp = find_texture(rawdir, texfile)
        mtl = texfile.rsplit('.', 1)[0].lower()
        png = f'tex/{mtl}.png'
        if tp and not os.path.exists(os.path.join(outdir, png)):
            im = Image.open(tp).convert('RGBA')
            px = im.load()  # sleutelkleur (255,0,127) = transparant
            for y in range(im.height):
                for x in range(im.width):
                    r, g, b, _ = px[x, y]
                    if r > 240 and g < 16 and 110 < b < 145:
                        px[x, y] = (0, 0, 0, 0)
            im.save(os.path.join(outdir, png))
            mtl_lines.append(f'newmtl {mtl}\nKd 1 1 1\nmap_Kd {png}\nmap_d {png}\n\n')
        write_obj(mesh, os.path.join(outdir, meshfile.rsplit('.', 1)[0].lower() + '.obj'),
                  mtl, 'materials.mtl')
    with open(os.path.join(outdir, 'materials.mtl'), 'a') as o:
        o.writelines(mtl_lines)
    print(f'{len(done)} modellen geschreven naar {outdir}')
    if missing:
        print(f'{len(missing)} niet gevonden: {missing[:10]}')


if __name__ == '__main__':
    main()
