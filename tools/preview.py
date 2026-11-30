#!/usr/bin/env python3
"""Maak een voorbeeldplaat van .d3d-modellen (vlakken gekleurd vanuit de texture).
Gebruik: preview.py <rcs-raw-map> <uitvoer.png> model.d3d:texture ..."""
import os, sys
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
from PIL import Image
sys.path.insert(0, os.path.dirname(__file__))
import d3d

raw, out, items = sys.argv[1], sys.argv[2], sys.argv[3:]
fig = plt.figure(figsize=(4 * len(items), 4.5))
for k, it in enumerate(items):
    mf, tf = it.split(':')
    m = d3d.parse(open(os.path.join(raw, mf), 'rb').read())
    tex = np.asarray(Image.open(d3d.find_texture(raw, tf)).convert('RGB')) / 255.0
    h, w, _ = tex.shape
    P = np.array(m.pos); polys, cols = [], []
    for a, b, c, *_ in m.faces:
        polys.append(P[[a, b, c]])
        u = np.mean([m.uv[i][0] for i in (a, b, c)]) % 1.0
        v = np.mean([m.uv[i][1] for i in (a, b, c)]) % 1.0
        cols.append(tex[min(int(v * h), h - 1), min(int(u * w), w - 1)])
    ax = fig.add_subplot(1, len(items), k + 1, projection='3d')
    # spel gebruikt waarschijnlijk y omhoog; plot x, z, y
    pc = Poly3DCollection([p[:, [0, 2, 1]] for p in polys], facecolors=cols, edgecolors=(0, 0, 0, 0.15), linewidths=0.2)
    ax.add_collection3d(pc)
    mn, mx = P.min(0), P.max(0); c = (mn + mx) / 2; r = (mx - mn).max() / 2
    ax.set_xlim(c[0]-r, c[0]+r); ax.set_ylim(c[2]-r, c[2]+r); ax.set_zlim(c[1]-r, c[1]+r)
    ax.view_init(20, -60); ax.set_title(f'{mf} ({len(m.faces)} drieh.)', fontsize=9); ax.set_axis_off()
plt.tight_layout(); plt.savefig(out, dpi=90)
