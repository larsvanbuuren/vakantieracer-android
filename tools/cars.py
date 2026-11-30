#!/usr/bin/env python3
"""Zet de raceauto's in elkaar (carrosserie + ramen + 4 wielen) als garage-scène.

Bronnen:
  Car_cfg.ini [leagueN]: index=RefName,AnimName,Driver,Sound,Mass,CarType,Price
  L{N}_anim.ini [AnimName]: 0=carrosserie, 1=wiel, 2=ramen (d3d, texture)
  Car_cfg.ini [wheel_positions] per CarType: vx,vy,vz, ax,ay,az (voor/achter, links = -x)

Gebruik: cars.py <rcs-raw-map> <cd-data-map> <league> <uitvoermap>
"""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
import d3d
import scene  # voor tex_png

# Bonusauto's (LEAGUE_BONUS = Z3, TOURNAMENT_BONUS = DeLorean): hun UV's passen op geen
# enkele atlas in rcs.IMG en de DeLorean gebruikt de wielposities van de politie (type 7).
# Vermoedelijk onafgemaakt in deze versie → zonder texture tonen.
UNFINISHED = {'z3.d3d', 'z3_ram.d3d', 'delorean.d3d', 'delo_ram.d3d'}


def main():
    rawdir, datadir, league, outdir = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
    os.makedirs(outdir, exist_ok=True)
    cfg = d3d.read_ini_sections(os.path.join(datadir, 'Car_cfg.ini'))
    anim = d3d.read_ini_sections(os.path.join(datadir, f'L{league}_anim.ini'))
    wheels = {int(k): [float(x) for x in v.split(',')[:6]]
              for k, v in cfg['wheel_positions'] if k.isdigit()}

    cache, lines, vi = {}, [], 1
    x_offset = 0.0
    placed = []
    for k, v in cfg[f'league{league}']:
        if not k.isdigit():
            continue
        p = [s.strip() for s in v.split(',')]
        ref, animname, driver, cartype = p[0], p[1].lower(), p[2], int(p[5])
        parts = dict(anim.get(animname, []))
        if '0' not in parts:
            continue
        body_file, body_tex = [s.strip() for s in parts['0'].split(',')]
        pieces = [(body_file, body_tex, None)]
        if '2' in parts:
            f, t = [s.strip() for s in parts['2'].split(',')]
            pieces.append((f, t, None))
        if '1' in parts and cartype in wheels:
            f, t = [s.strip() for s in parts['1'].split(',')]
            fx, fy, fz, rx, ry, rz = wheels[cartype]
            for wx, wy, wz, mirror in ((fx, fy, fz, False), (-fx, fy, fz, True),
                                       (rx, ry, rz, False), (-rx, ry, rz, True)):
                pieces.append((f, t, (wx, wy, wz, mirror)))

        lines.append(f'o {ref}_{driver}\n')
        for meshfile, tex, place in pieces:
            path = os.path.join(rawdir, meshfile.lower())
            if not os.path.exists(path):
                continue
            m = d3d.parse(open(path, 'rb').read())
            us = [u for u, _ in m.uv]; vs = [v for _, v in m.uv]
            spans_atlas = (max(us) - min(us)) > 0.3 and (max(vs) - min(vs)) > 0.3
            if meshfile.lower() in UNFINISHED:
                mtl = 'glas' if '_ram' in meshfile.lower() else 'lak'
            elif '_ram' in meshfile.lower() and spans_atlas:
                # ramen waarvan de UV's de hele atlas beslaan (bv. Ferrari): vermoedelijk
                # spiegeling/env-map in het origineel → getint glas
                mtl = 'glas'
            else:
                mtl = scene.tex_png(rawdir, outdir, tex, cache)
            lines.append(f'usemtl {mtl}\n')
            for (x, y, z), (u, vv) in zip(m.pos, m.uv):
                if place:
                    wx, wy, wz, mirror = place
                    x = (-x if mirror else x) + wx
                    y, z = y + wy, z + wz
                lines.append(f'v {x + x_offset:.3f} {y:.3f} {-z:.3f}\nvt {u:.4f} {1 - vv:.4f}\n')
            for a, b, c, *_ in m.faces:
                lines.append(f'f {vi+a}/{vi+a} {vi+c}/{vi+c} {vi+b}/{vi+b}\n')
            vi += len(m.pos)
        placed.append(f'{ref} ({driver}, {body_file}, type {cartype})')
        x_offset += 40.0

    with open(os.path.join(outdir, 'scene.obj'), 'w') as o:
        o.write('mtllib scene.mtl\n')
        o.writelines(lines)
    with open(os.path.join(outdir, 'scene.mtl'), 'w') as o:
        o.write('newmtl glas\nKd 0.12 0.16 0.2\nd 0.7\n\nnewmtl lak\nKd 0.55 0.57 0.6\n\n')
        for mtl, png in cache.items():
            o.write(f'newmtl {mtl}\nKd 1 1 1\n' + (f'map_Kd {png}\n' if png else '') + '\n')
    print('\n'.join(placed))


if __name__ == '__main__':
    main()
