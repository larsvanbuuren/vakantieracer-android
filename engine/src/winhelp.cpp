// WinHelp 3.1/4 (.HLP): interne bestanden via de B-boom-map, |SYSTEM (compressie/blokgrootte),
// |TOPIC (TOPICLINK-records, eventueel LZ77) en |CTXOMAP (contextnummer → TOPICOFFSET).
// Uitgezocht met tools/winhelp.py op VRACER.HLP (versie 1.33, ongecomprimeerd, blokken van 4 KB).
#include "winhelp.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "assets.h"

namespace {
uint32_t u32(const Bytes& d, size_t o) { return o + 4 <= d.size() ? d[o] | d[o + 1] << 8 | d[o + 2] << 16 | (uint32_t)d[o + 3] << 24 : 0; }
uint16_t u16(const Bytes& d, size_t o) { return o + 2 <= d.size() ? (uint16_t)(d[o] | d[o + 1] << 8) : 0; }

// interne map: naam → offset van het interne bestand
std::map<std::string, uint32_t> internalFiles(const Bytes& d) {
    std::map<std::string, uint32_t> out;
    size_t o = u32(d, 4) + 9;  // FILEHEADER van de map
    uint16_t pageSize = u16(d, o + 4), page = u16(d, o + 26), levels = u16(d, o + 32);
    size_t base = o + 38;
    if (!pageSize) return out;
    for (int l = 1; l < levels; l++) page = u16(d, base + (size_t)page * pageSize + 4);  // meest linkse kind
    for (int guard = 0; page != 0xffff && guard < 1000; guard++) {
        size_t po = base + (size_t)page * pageSize, p = po + 8;
        uint16_t n = u16(d, po + 2);
        for (int i = 0; i < n && p < d.size(); i++) {
            size_t e = p;
            while (e < d.size() && d[e]) e++;
            out[std::string(d.begin() + p, d.begin() + e)] = u32(d, e + 1);
            p = e + 5;
        }
        page = u16(d, po + 6);
    }
    return out;
}

Bytes sub(const Bytes& d, uint32_t off) {
    uint32_t used = u32(d, off + 4);
    if (off + 9 + (size_t)used > d.size()) return {};
    return Bytes(d.begin() + off + 9, d.begin() + off + 9 + used);
}

Bytes lz77(const uint8_t* b, size_t n) {
    Bytes out;
    size_t i = 0;
    while (i < n) {
        uint8_t flags = b[i++];
        for (int bit = 0; bit < 8 && i < n; bit++) {
            if (flags & (1 << bit)) {
                if (i + 2 > n) return out;
                uint16_t v = (uint16_t)(b[i] | b[i + 1] << 8); i += 2;
                size_t dist = (v & 0xfff) + 1, len = (v >> 12) + 3;
                if (dist > out.size()) return out;
                for (size_t k = 0; k < len; k++) out.push_back(out[out.size() - dist]);
            } else out.push_back(b[i++]);
        }
    }
    return out;
}

// Windows-1252 → Latin-1 (de menulettertypes hebben alleen 32..255)
std::string latin1(const uint8_t* s, size_t n) {
    std::string r;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = s[i];
        switch (c) {
            case 0x91: case 0x92: r += '\''; break;
            case 0x93: case 0x94: r += '"'; break;
            case 0x96: case 0x97: r += '-'; break;
            case 0x85: r += "..."; break;
            case '\t': r += ' '; break;
            default: if (c >= 32 && (c < 0x80 || c >= 0xa0)) r += (char)c; break;
        }
    }
    return r;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
}  // namespace

bool loadWinHelp(const std::string& path, std::map<int, HelpTopic>& out) {
    Bytes d;
    if (!readFile(path, d) || d.size() < 16 || u32(d, 0) != 0x00035F3F) return false;
    auto files = internalFiles(d);
    if (!files.count("|SYSTEM") || !files.count("|TOPIC") || !files.count("|CTXOMAP")) return false;
    Bytes sys = sub(d, files["|SYSTEM"]), tp = sub(d, files["|TOPIC"]), cm = sub(d, files["|CTXOMAP"]);
    uint16_t minor = u16(sys, 2), flags = u16(sys, 10);
    bool comp = minor > 16 && (flags == 4 || flags == 8);
    size_t bs = (minor <= 16 || flags == 8) ? 2048 : 4096;
    size_t blkData = comp ? 16384 : bs - 12;  // bruikbare bytes per blok (na de 12 byte kop)
    Bytes data;
    for (size_t bo = 0; bo < tp.size(); bo += bs) {
        size_t end = std::min(tp.size(), bo + bs);
        Bytes blk = bo + 12 < end ? Bytes(tp.begin() + bo + 12, tp.begin() + end) : Bytes();
        if (comp) blk = lz77(blk.data(), blk.size());
        blk.resize(blkData, 0);
        data.insert(data.end(), blk.begin(), blk.end());
    }
    auto lin = [&](uint32_t pos) -> int64_t { return (int64_t)(pos >> 14) * blkData + (pos & 0x3fff) - 12; };
    // records doorlopen; TOPICOFFSET = blok × 0x8000 + tekens sinds het begin van het blok
    struct Head { uint32_t off; HelpTopic t; };
    std::vector<Head> heads;
    uint32_t pos = u32(tp, 4), off = 0;
    int64_t cur = -1;
    for (int guard = 0; guard < 100000; guard++) {
        int64_t p = lin(pos);
        if (p < 0 || p + 21 > (int64_t)data.size()) break;
        uint32_t blockSize = u32(data, p), len2 = u32(data, p + 4), next = u32(data, p + 12), len1 = u32(data, p + 16);
        uint8_t type = data[p + 20];
        if (len1 < 21 || len1 > blockSize || p + blockSize > data.size()) break;
        if ((int64_t)(pos >> 14) != cur) { cur = pos >> 14; off = (uint32_t)cur * 0x8000; }
        const uint8_t* l2 = &data[p + len1];
        size_t n2 = blockSize - len1;
        if (type == 2) {  // onderwerpkop: titel = eerste string van LinkData2
            Head h; h.off = off;
            size_t e = 0;
            while (e < n2 && l2[e]) e++;
            h.t.title = latin1(l2, e);
            heads.push_back(h);
        } else if ((type == 0x20 || type == 0x23) && !heads.empty()) {
            // tekststukken (gescheiden door \0 = een opmaakcode); een nieuwe zin na een afgesloten zin = nieuwe alinea
            std::vector<std::string> segs;
            size_t s = 0;
            for (size_t i = 0; i <= n2; i++)
                if (i == n2 || !l2[i]) { segs.push_back(latin1(l2 + s, i - s)); s = i + 1; }
            std::string para;
            auto flush = [&]() {
                std::string t = trim(para);
                // dubbele spaties weg
                std::string r;
                for (char c : t) if (!(c == ' ' && !r.empty() && r.back() == ' ')) r += c;
                if (!r.empty() && !(heads.back().t.paras.empty() && r == heads.back().t.title))
                    heads.back().t.paras.push_back(r);
                para.clear();
            };
            for (auto& sg : segs) {
                std::string tp2 = trim(para);
                char last = tp2.empty() ? 0 : tp2.back();
                unsigned char first = sg.empty() ? 0 : (unsigned char)trim(sg)[0];
                bool newPara = (last == '.' || last == ':' || last == '!' || last == '?') && first >= 'A' && first <= 'Z';
                if (newPara) flush();
                para += sg;
            }
            flush();
            off += len2;
        }
        if ((int32_t)next <= 0 || lin(next) <= p) break;
        pos = next;
    }
    uint16_t n = u16(cm, 0);
    for (int i = 0; i < n; i++) {
        int32_t id = (int32_t)u32(cm, 2 + 8 * i);
        uint32_t to = u32(cm, 6 + 8 * i);
        const Head* best = nullptr;
        for (auto& h : heads) if (h.off <= to && (!best || h.off >= best->off)) best = &h;
        if (best) out[id] = best->t;
    }
    return !out.empty();
}
