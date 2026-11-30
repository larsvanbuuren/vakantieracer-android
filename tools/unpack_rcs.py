#!/usr/bin/env python3
"""Pak het VakantieRacer-archief rcs.IMG/rcs.ind uit.

Indexformaat (rcs.ind):
    u16  aantal entries
    per entry (24 bytes):
        char[20] bestandsnaam (NUL-gevuld, latin-1)
        u32      offset in rcs.IMG (little-endian)
Offsets zijn niet gesorteerd; de grootte van een bestand is de afstand
tot de eerstvolgende hogere offset (of het einde van rcs.IMG).

Gebruik:
    unpack_rcs.py <data-map van de cd> <uitvoermap> [--png]
--png zet daarnaast .pcx/.tga om naar PNG in <uitvoermap>/png.
"""
import argparse
import collections
import os
import struct
import sys


def read_index(path):
    d = open(path, 'rb').read()
    n = struct.unpack_from('<H', d, 0)[0]
    if len(d) != 2 + n * 24:
        sys.exit(f'onverwachte indexgrootte: {len(d)} bytes voor {n} entries')
    entries = []
    for i in range(n):
        base = 2 + i * 24
        name = d[base:base + 20].split(b'\0')[0].decode('latin-1')
        off = struct.unpack_from('<I', d, base + 20)[0]
        entries.append((name, off))
    return entries


def safe_name(name):
    # Geen paden of rare tekens in bestandsnamen toestaan.
    name = name.replace('/', '_').replace('\\', '_').strip()
    return name or 'naamloos'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('datadir')
    ap.add_argument('outdir')
    ap.add_argument('--png', action='store_true')
    a = ap.parse_args()

    idx = os.path.join(a.datadir, 'rcs.ind')
    img = os.path.join(a.datadir, 'rcs.IMG')
    entries = read_index(idx)
    total = os.path.getsize(img)

    offsets = sorted({off for _, off in entries} | {total})
    nxt = {offsets[i]: offsets[i + 1] for i in range(len(offsets) - 1)}

    rawdir = os.path.join(a.outdir, 'raw')
    os.makedirs(rawdir, exist_ok=True)
    seen = collections.Counter()
    written = []
    with open(img, 'rb') as f:
        for name, off in entries:
            size = nxt[off] - off
            f.seek(off)
            data = f.read(size)
            fn = safe_name(name)
            seen[fn.lower()] += 1
            if seen[fn.lower()] > 1:  # dubbele naam: nummer toevoegen
                stem, dot, ext = fn.rpartition('.')
                fn = f'{stem}__{seen[fn.lower()]}{dot}{ext}' if dot else f'{fn}__{seen[fn.lower()]}'
            out = os.path.join(rawdir, fn)
            with open(out, 'wb') as o:
                o.write(data)
            written.append((fn, off, size))

    with open(os.path.join(a.outdir, 'index.tsv'), 'w') as o:
        o.write('naam\toffset\tgrootte\n')
        for fn, off, size in written:
            o.write(f'{fn}\t{off}\t{size}\n')
    print(f'{len(written)} bestanden uitgepakt naar {rawdir}')

    if a.png:
        from PIL import Image
        pngdir = os.path.join(a.outdir, 'png')
        os.makedirs(pngdir, exist_ok=True)
        ok, fail = 0, []
        for fn, _, _ in written:
            if not fn.lower().endswith(('.pcx', '.tga')):
                continue
            try:
                im = Image.open(os.path.join(rawdir, fn))
                im.load()
                if im.mode == 'P':
                    im = im.convert('RGBA' if 'transparency' in im.info else 'RGB')
                im.save(os.path.join(pngdir, fn.rsplit('.', 1)[0] + '_' + fn.rsplit('.', 1)[1].lower() + '.png'))
                ok += 1
            except Exception as e:
                fail.append((fn, str(e)))
        print(f'{ok} plaatjes omgezet naar PNG in {pngdir}')
        for fn, e in fail:
            print(f'  mislukt: {fn}: {e}')


if __name__ == '__main__':
    main()
