# Leest teksten uit een WinHelp 3.1/4-bestand (VRACER.HLP): |SYSTEM, |TOPIC (LZ77), |CTXOMAP.
# Gebruik: python3 tools/winhelp.py /Volumes/VRACER/VRACER.HLP [mapid]
import struct, sys

def files(d):
    magic, dirstart = struct.unpack_from('<II', d, 0)
    o = dirstart + 9
    pagesize, = struct.unpack_from('<H', d, o + 4)
    rootpage, = struct.unpack_from('<H', d, o + 26)
    nlevels, = struct.unpack_from('<H', d, o + 32)
    page = rootpage
    base = o + 38
    for _ in range(nlevels - 1):  # index-pagina's: eerste kind volgen
        page, = struct.unpack_from('<H', d, base + page * pagesize + 4)
    out = {}
    while page != 0xffff:
        po = base + page * pagesize
        unused, n, prev, nxt = struct.unpack_from('<HHhh', d, po); p = po + 8
        for _ in range(n):
            e = d.index(b'\0', p); out[d[p:e].decode('latin1')] = struct.unpack_from('<I', d, e + 1)[0]; p = e + 5
        page = nxt & 0xffff
    return out

def sub(d, off):
    rsv, used, fl = struct.unpack_from('<IIB', d, off)
    return d[off + 9: off + 9 + used]

def lz77(b):
    out = bytearray(); i = 0
    while i < len(b):
        flags = b[i]; i += 1
        for bit in range(8):
            if i >= len(b): break
            if flags & (1 << bit):
                v, = struct.unpack_from('<H', b, i); i += 2
                dist = (v & 0xfff) + 1; ln = (v >> 12) + 3
                for _ in range(ln): out.append(out[-dist])
            else:
                out.append(b[i]); i += 1
    return bytes(out)

def topics(d):
    f = files(d)
    sysf = sub(d, f['|SYSTEM'])
    magic, minor, major, gen, flags = struct.unpack_from('<HHHIH', sysf, 0)
    compressed = minor > 16 and flags in (4, 8)
    blocksize = 2048 if (minor <= 16 or flags == 0) else 4096
    if minor > 16 and flags == 8: blocksize = 2048
    tp = sub(d, f['|TOPIC'])
    # blokken: 12 byte kop + data (gedecomprimeerd 16 KB per blok)
    data = bytearray(); starts = []
    for bo in range(0, len(tp), blocksize):
        blk = tp[bo + 12: bo + blocksize]
        dec = lz77(blk) if compressed else blk
        starts.append(len(data)); data += dec.ljust(16384, b'\0')[:16384] if compressed else dec
    return f, tp, blocksize, compressed, bytes(data)

def text_records(d):
    f, tp, bs, comp, data = topics(d)
    # eerste TOPICLINK: uit kop van blok 0 (TopicLink offset = TOPICPOS)
    def pos2off(pos):  # TOPICPOS -> offset in gedecomprimeerde data
        blk = pos // 16384 if False else None
    first, = struct.unpack_from('<i', tp, 4)
    res = []
    # loop lineair door de gekoppelde lijst
    def topicpos_to_lin(pos):
        if comp: return (pos >> 14) * 16384 + (pos & 0x3fff) - 12 * 0 if False else ((pos >> 14) * 16384 + (pos & 0x3fff) - 12)
        return pos - 12 * (pos // bs + 1)
    p = topicpos_to_lin(first)
    while 0 <= p < len(data):
        blocksize, datalen2, prevb, nextb, datalen1, rtype = struct.unpack_from('<iiiiiB', data, p)
        link1 = data[p + 21: p + datalen1]
        l2len = blocksize - datalen1
        link2 = data[p + datalen1: p + datalen1 + l2len]
        res.append((p, rtype, link1, link2, datalen2))
        if nextb <= 0: break
        np_ = topicpos_to_lin(nextb)
        if np_ <= p: break
        p = np_
    return f, res

def clean(link2):
    # tekst = strings gescheiden door \0
    return [s.decode('cp1252') for s in link2.split(b'\0')]

if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    f, recs = text_records(d)
    for p, t, l1, l2, dl2 in recs:
        if t == 2:
            print('\n=== TOPIC @', p, clean(l2)[:1])
        elif t in (0x20, 0x23):
            s = ' '.join(x for x in clean(l2) if x.strip())
            if s.strip(): print('   ', s[:300])
