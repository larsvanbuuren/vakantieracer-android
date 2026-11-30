#!/usr/bin/env python3
"""Haal de Delphi-formulieren (RCDATA, binair DFM 'TPF0') uit Menu.exe en schrijf ze als tekst.

Gebruik: dfm.py <Menu.exe> <uitvoermap>
"""
import os
import struct
import sys


def pe_resources(data):
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    nsec = struct.unpack_from('<H', data, pe + 6)[0]
    opt = struct.unpack_from('<H', data, pe + 20)[0]
    sec = pe + 24 + opt
    secs = []
    for i in range(nsec):
        name, vsize, va, rsize, raw = struct.unpack_from('<8sIIII', data, sec + i * 40)
        secs.append((name.rstrip(b'\0'), va, vsize, raw, rsize))
    rsrc = [s for s in secs if s[0] == b'.rsrc'][0]
    base_va, base_raw = rsrc[1], rsrc[3]

    def va2off(va):
        for _, v, vs, r, rs in secs:
            if v <= va < v + max(vs, rs):
                return va - v + r
        return None

    def rstr(off):
        n = struct.unpack_from('<H', data, base_raw + off)[0]
        return data[base_raw + off + 2: base_raw + off + 2 + n * 2].decode('utf-16le')

    def walk(off, path):
        _, _, _, _, nn, ni = struct.unpack_from('<IIHHHH', data, base_raw + off)
        for i in range(nn + ni):
            name, ent = struct.unpack_from('<II', data, base_raw + off + 16 + i * 8)
            key = rstr(name & 0x7fffffff) if name & 0x80000000 else name
            if ent & 0x80000000:
                yield from walk(ent & 0x7fffffff, path + [key])
            else:
                dva, size = struct.unpack_from('<II', data, base_raw + ent)
                o = va2off(dva)
                yield path + [key], data[o:o + size]
    yield from walk(0, [])


class Bin(bytes):
    def __repr__(self):
        return "'<binary %d>'" % len(self)


class R:
    def __init__(self, b):
        self.b, self.p = b, 0

    def u8(self):
        v = self.b[self.p]; self.p += 1; return v

    def s(self):
        n = self.u8(); v = self.b[self.p:self.p + n].decode('latin-1'); self.p += n; return v

    def i(self, fmt, n):
        v = struct.unpack_from(fmt, self.b, self.p)[0]; self.p += n; return v


def value(r):
    t = r.u8()
    if t == 0: return None
    if t == 1:  # list
        out = []
        while r.b[r.p] != 0: out.append(value(r))
        r.p += 1; return out
    if t == 2: return r.i('<b', 1)
    if t == 3: return r.i('<h', 2)
    if t == 4: return r.i('<i', 4)
    if t == 5:
        r.p += 10; return '<extended>'
    if t in (6, 7, 20): return r.s()  # string, ident, utf8?
    if t == 8: return False
    if t == 9: return True
    if t == 10:  # binary
        n = r.i('<I', 4); v = r.b[r.p:r.p + n]; r.p += n; return Bin(v)
    if t == 11:  # set
        out = []
        while True:
            s = r.s()
            if not s: break
            out.append(s)
        return '[' + ','.join(out) + ']'
    if t == 12:  # lstring
        n = r.i('<I', 4); v = r.b[r.p:r.p + n].decode('latin-1'); r.p += n; return v
    if t == 13: return 'nil'
    if t == 14:  # collection
        out = []
        while r.b[r.p] != 0:
            if r.b[r.p] in (2, 3, 4): value(r)
            item = {}
            while True:
                k = r.s()
                if not k: break
                item[k] = value(r)
            out.append(item)
        r.p += 1; return out
    if t == 15: return r.i('<f', 4)
    if t == 18:  # wstring
        n = r.i('<I', 4); v = r.b[r.p:r.p + n * 2].decode('utf-16le'); r.p += n * 2; return v
    if t == 19: return r.i('<q', 8)
    raise ValueError('onbekend type %d op %d' % (t, r.p))


def save_bin(outdir, form, comp, key, v):
    """Binaire eigenschap bewaren: DIB → .bmp, TBitmap/TPicture → .bmp, lettertype → .ttf, rest .bin."""
    if not len(v):
        return
    base = os.path.join(outdir, 'bin', '%s.%s.%s' % (form, comp, key.replace('.', '_')))
    os.makedirs(os.path.dirname(base), exist_ok=True)
    b = bytes(v)
    if b[:2] == b'BM':
        open(base + '.bmp', 'wb').write(b); return
    if b[4:8] == b'RIFF':
        open(base + '.wav', 'wb').write(b[4:]); return
    if key.endswith('DIB') and len(b) > 40 and struct.unpack_from('<I', b, 0)[0] in (40, 108, 124):
        hdr, w, h, planes, bpp = struct.unpack_from('<IiiHH', b, 0)
        ncol = struct.unpack_from('<I', b, 32)[0] or (1 << bpp if bpp <= 8 else 0)
        off = 14 + hdr + ncol * 4
        open(base + '.bmp', 'wb').write(b'BM' + struct.pack('<IHHI', 14 + len(b), 0, 0, off) + b)
        return
    i = b.find(b'BM')
    if 0 <= i < 40 and (key.endswith('Picture.Data') or key.endswith('Bitmap') or key.endswith('Glyph.Data')):
        open(base + '.bmp', 'wb').write(b[i:]); return
    i = b.find(b'\x00\x01\x00\x00')
    if key == 'Data' and 0 <= i < 16:
        open(base + '.ttf', 'wb').write(b[i:]); return
    open(base + '.bin', 'wb').write(b)


def component(r, depth, out, ctx=None):
    flags = 0
    if r.b[r.p] & 0xf0 == 0xf0:
        flags = r.u8() & 0x0f
        if flags & 2: value(r)
    cls = r.s(); name = r.s()
    out.append('  ' * depth + 'object %s: %s' % (name, cls))
    while True:
        k = r.s()
        if not k: break
        v = value(r)
        out.append('  ' * (depth + 1) + '%s = %r' % (k, v))
        if ctx and isinstance(v, Bin):
            save_bin(ctx[0], ctx[1], name, k, v)
    while r.b[r.p] != 0:
        component(r, depth + 1, out, ctx)
    r.p += 1
    out.append('  ' * depth + 'end')


def main():
    data = open(sys.argv[1], 'rb').read()
    os.makedirs(sys.argv[2], exist_ok=True)
    n = 0
    for path, blob in pe_resources(data):
        if path[0] != 10 or not blob.startswith(b'TPF0'):
            continue
        r = R(blob); r.p = 4
        out = []
        component(r, 0, out, (sys.argv[2], path[1]))
        open(os.path.join(sys.argv[2], '%s.dfm.txt' % path[1]), 'w').write('\n'.join(out) + '\n')
        n += 1
    print('formulieren:', n)


if __name__ == '__main__':
    main()
