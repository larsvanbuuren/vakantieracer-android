#!/usr/bin/env python3
"""Lezer voor VakantieRacer-etappes: .rmp (wegmesh) en .pmp (chunkposities/verbindingen).

Afgeleid uit spel.dat (Ghidra):
  FUN_0047bb80  Rd_main.cpp  laadt rmp + pmp
  FUN_00478680  Rd_chunk.cpp pmp-chunk
  FUN_004789e0  Rd_chunk.cpp rmp-chunk
  FUN_00481070               vlak (plane)

.rmp:
  i32 versie (-1 = nieuw, met vertexkleuren; anders is dit al het chunkaantal)
  [i32 onbekend (bv. 14982), alleen als versie == -1]
  u32 chunkaantal
  per chunk: 4 lijsten (road <=16, land <=24, extra <=12, rail <=12), elk:
      u32 n, n x vlak
  vlak: 4 x (f32 x, y, z, u, v [, u32 kleur BGR als versie -1]), dan 2 x 3 u32 indices
.pmp:
  u32 chunkaantal
  per chunk: f32 pos[3], 2 x u32 (?), u32 n + n x i32 (buurchunks?),
             u32 nL (<=12) + nL x u32 (waypoints links), u32 nR (<=12) + nR x u32 (rechts)
"""
import struct
import sys

KINDS = ('road', 'land', 'extra', 'rail')


class Reader:
    def __init__(self, data):
        self.d, self.o = data, 0

    def i32(self):
        v = struct.unpack_from('<i', self.d, self.o)[0]; self.o += 4; return v

    def u32(self):
        v = struct.unpack_from('<I', self.d, self.o)[0]; self.o += 4; return v

    def f32(self):
        v = struct.unpack_from('<f', self.d, self.o)[0]; self.o += 4; return v


def read_rmp(data):
    r = Reader(data)
    first = r.i32()
    color = first == -1
    extra_header = r.i32() if color else None
    nchunks = r.u32() if color else first
    chunks = []
    for _ in range(nchunks):
        ch = {}
        for kind in KINDS:
            planes = []
            for _ in range(r.u32()):
                verts = []
                for _ in range(4):
                    x, y, z, u, v = (r.f32() for _ in range(5))
                    c = r.u32() if color else 0xFFFFFF
                    rgb = ((c >> 16) & 255, (c >> 8) & 255, c & 255)  # opgeslagen als BGR? zie loader
                    verts.append((x, y, z, u, v, rgb))
                tris = [(r.u32(), r.u32(), r.u32()) for _ in range(2)]
                planes.append((verts, tris))
            ch[kind] = planes
        chunks.append(ch)
    return {'header': extra_header, 'chunks': chunks, 'rest': len(data) - r.o}


def read_pmp(data):
    r = Reader(data)
    out = []
    for _ in range(r.u32()):
        pos = (r.f32(), r.f32(), r.f32())
        a, b = r.u32(), r.u32()
        links = [r.i32() for _ in range(r.u32())]
        left = [r.u32() for _ in range(r.u32())]
        right = [r.u32() for _ in range(r.u32())]
        out.append({'pos': pos, 'ab': (a, b), 'links': links, 'left': left, 'right': right})
    return out, len(data) - r.o


def write_obj(rmp, path, kinds=KINDS):
    """Schrijf de wegmesh als OBJ, met een groep per soort vlak."""
    with open(path, 'w') as o:
        o.write('mtllib track.mtl\n')
        vi = 1
        for kind in kinds:
            o.write(f'g {kind}\nusemtl {kind}\n')
            for ch in rmp['chunks']:
                for verts, tris in ch[kind]:
                    for x, y, z, u, v, _ in verts:
                        o.write(f'v {x:.3f} {y:.3f} {z:.3f}\nvt {u:.4f} {1 - v:.4f}\n')
                    for t in tris:
                        a, b, c = (vi + i for i in t)
                        o.write(f'f {a}/{a} {b}/{b} {c}/{c}\n')
                    vi += 4


if __name__ == '__main__':
    base = sys.argv[1]  # bv. /Volumes/VRACER/data/etappe0
    rmp = read_rmp(open(base + '.rmp', 'rb').read())
    pmp, prest = read_pmp(open(base + '.pmp', 'rb').read())
    counts = {k: sum(len(c[k]) for c in rmp['chunks']) for k in KINDS}
    print(f"chunks {len(rmp['chunks'])}, header {rmp['header']}, vlakken {counts}, "
          f"totaal {sum(counts.values())}, rmp-rest {rmp['rest']} bytes, pmp {len(pmp)} chunks rest {prest}")
    if len(sys.argv) > 2:
        write_obj(rmp, sys.argv[2])
