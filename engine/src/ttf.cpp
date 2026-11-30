#include "ttf.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
uint16_t be16(const Bytes& d, size_t o) { return o + 2 <= d.size() ? (uint16_t)(d[o] << 8 | d[o + 1]) : 0; }
int16_t bs16(const Bytes& d, size_t o) { return (int16_t)be16(d, o); }
uint32_t be32(const Bytes& d, size_t o) {
    return o + 4 <= d.size() ? (uint32_t)d[o] << 24 | (uint32_t)d[o + 1] << 16 | (uint32_t)d[o + 2] << 8 | d[o + 3] : 0;
}
}  // namespace

bool TtfFont::load(const Bytes& ttf) {
    d_ = ttf;
    int n = be16(d_, 4);
    for (int i = 0; i < n; i++) {
        size_t r = 12 + i * 16;
        if (r + 16 > d_.size()) return false;
        std::string tag(reinterpret_cast<const char*>(d_.data() + r), 4);
        uint32_t off = be32(d_, r + 8);
        if (tag == "cmap") cmap_ = off;
        else if (tag == "loca") loca_ = off;
        else if (tag == "glyf") glyf_ = off;
        else if (tag == "hmtx") hmtx_ = off;
        else if (tag == "head") head_ = off;
        else if (tag == "hhea") hhea_ = off;
    }
    if (!cmap_ || !loca_ || !glyf_ || !hmtx_ || !head_ || !hhea_) return false;
    unitsPerEm_ = be16(d_, head_ + 18);
    locaLong_ = bs16(d_, head_ + 50);
    ascender_ = bs16(d_, hhea_ + 4);
    descender_ = bs16(d_, hhea_ + 6);
    lineGap_ = bs16(d_, hhea_ + 8);
    numHMetrics_ = be16(d_, hhea_ + 34);
    // cmap: Windows Unicode BMP (3,1) of symbool (3,0), formaat 4
    int nt = be16(d_, cmap_ + 2);
    uint32_t best = 0;
    for (int i = 0; i < nt; i++) {
        int pid = be16(d_, cmap_ + 4 + i * 8), eid = be16(d_, cmap_ + 6 + i * 8);
        uint32_t off = cmap_ + be32(d_, cmap_ + 8 + i * 8);
        if (be16(d_, off) != 4) continue;
        if (pid == 3 && (eid == 1 || eid == 0)) { best = off; if (eid == 1) break; }
        if (!best && pid == 0) best = off;
    }
    cmap_ = best;
    return cmap_ != 0 && unitsPerEm_ > 0;
}

int TtfFont::glyphIndex(int c) const {
    uint32_t t = cmap_;
    int segX2 = be16(d_, t + 6);
    uint32_t ends = t + 14, starts = ends + segX2 + 2, deltas = starts + segX2, ranges = deltas + segX2;
    for (int s = 0; s < segX2 / 2; s++) {
        int end = be16(d_, ends + s * 2);
        if (end < c) continue;
        int start = be16(d_, starts + s * 2);
        if (start > c) return 0;
        int delta = bs16(d_, deltas + s * 2), ro = be16(d_, ranges + s * 2);
        if (ro == 0) return (c + delta) & 0xffff;
        int g = be16(d_, ranges + s * 2 + ro + 2 * (c - start));
        return g ? (g + delta) & 0xffff : 0;
    }
    return 0;
}

int TtfFont::advance(int g) const {
    int i = std::min(g, numHMetrics_ - 1);
    return be16(d_, hmtx_ + i * 4);
}

void TtfFont::outline(int g, std::vector<std::vector<Pt>>& contours, int depth) const {
    if (depth > 4) return;
    uint32_t o0 = locaLong_ ? be32(d_, loca_ + g * 4) : be16(d_, loca_ + g * 2) * 2u;
    uint32_t o1 = locaLong_ ? be32(d_, loca_ + g * 4 + 4) : be16(d_, loca_ + g * 2 + 2) * 2u;
    if (o1 <= o0) return;  // leeg (spatie)
    uint32_t p = glyf_ + o0;
    int nc = bs16(d_, p);
    if (nc >= 0) {
        std::vector<int> endPts(nc);
        for (int i = 0; i < nc; i++) endPts[i] = be16(d_, p + 10 + i * 2);
        int npts = nc ? endPts.back() + 1 : 0;
        uint32_t q = p + 10 + nc * 2;
        q += 2 + be16(d_, q);  // instructies overslaan
        std::vector<uint8_t> fl;
        while ((int)fl.size() < npts && q < d_.size()) {
            uint8_t f = d_[q++];
            fl.push_back(f);
            if (f & 8) { int rep = d_[q++]; for (int k = 0; k < rep; k++) fl.push_back(f); }
        }
        fl.resize(npts);
        std::vector<int> xs(npts), ys(npts);
        int v = 0;
        for (int i = 0; i < npts; i++) {
            if (fl[i] & 2) { int dx = d_[q++]; v += (fl[i] & 16) ? dx : -dx; }
            else if (!(fl[i] & 16)) { v += bs16(d_, q); q += 2; }
            xs[i] = v;
        }
        v = 0;
        for (int i = 0; i < npts; i++) {
            if (fl[i] & 4) { int dy = d_[q++]; v += (fl[i] & 32) ? dy : -dy; }
            else if (!(fl[i] & 32)) { v += bs16(d_, q); q += 2; }
            ys[i] = v;
        }
        int s = 0;
        for (int c = 0; c < nc; c++) {
            std::vector<Pt> ct;
            for (int i = s; i <= endPts[c]; i++) ct.push_back({(float)xs[i], (float)ys[i], (fl[i] & 1) != 0});
            s = endPts[c] + 1;
            if (!ct.empty()) contours.push_back(std::move(ct));
        }
    } else {  // samengesteld
        uint32_t q = p + 10;
        for (;;) {
            int flags = be16(d_, q), sub = be16(d_, q + 2);
            q += 4;
            float dx, dy;
            if (flags & 1) { dx = bs16(d_, q); dy = bs16(d_, q + 2); q += 4; }
            else { dx = (int8_t)d_[q]; dy = (int8_t)d_[q + 1]; q += 2; }
            float a = 1, b = 0, c = 0, dd = 1;
            if (flags & 8) { a = dd = bs16(d_, q) / 16384.f; q += 2; }
            else if (flags & 0x40) { a = bs16(d_, q) / 16384.f; dd = bs16(d_, q + 2) / 16384.f; q += 4; }
            else if (flags & 0x80) {
                a = bs16(d_, q) / 16384.f; b = bs16(d_, q + 2) / 16384.f;
                c = bs16(d_, q + 4) / 16384.f; dd = bs16(d_, q + 6) / 16384.f; q += 8;
            }
            std::vector<std::vector<Pt>> part;
            outline(sub, part, depth + 1);
            if (!(flags & 2)) dx = dy = 0;  // punt-uitlijning niet ondersteund
            for (auto& ct : part) {
                for (auto& pt : ct) {
                    float x = pt.x, y = pt.y;
                    pt.x = a * x + c * y + dx;
                    pt.y = b * x + dd * y + dy;
                }
                contours.push_back(std::move(ct));
            }
            if (!(flags & 0x20)) break;
        }
    }
}

TtfFont::Atlas TtfFont::build(float px, int atlasW) const {
    Atlas at;
    float sc = px / (float)unitsPerEm_;
    at.ascent = ascender_ * sc;
    at.lineHeight = (ascender_ - descender_ + lineGap_) * sc;
    struct G { int code; Glyph g; std::vector<float> cov; };
    std::vector<G> gs;
    for (int code = 32; code < 256; code++) {
        if (code >= 0x7f && code < 0xa0) continue;
        int gi = glyphIndex(code);
        if (!gi && code != 32) continue;
        G e; e.code = code;
        e.g.advance = advance(gi) * sc;
        std::vector<std::vector<TtfFont::Pt>> cts;
        outline(gi, cts);
        // krommen afvlakken tot lijnstukken (y omlaag in pixels)
        struct Edge { float x0, y0, x1, y1; };
        std::vector<Edge> edges;
        float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
        for (auto& ct : cts) {
            // begin op een punt op de kromme
            std::vector<Pt> pts;
            size_t n = ct.size();
            size_t st = 0;
            while (st < n && !ct[st].on) st++;
            Pt first = st < n ? ct[st] : Pt{(ct[0].x + ct[1 % n].x) / 2, (ct[0].y + ct[1 % n].y) / 2, true};
            std::vector<std::pair<float, float>> poly;
            auto emit = [&](float x, float y) {
                float X = x * sc, Y = -y * sc;
                poly.push_back({X, Y});
                minx = std::min(minx, X); maxx = std::max(maxx, X); miny = std::min(miny, Y); maxy = std::max(maxy, Y);
            };
            emit(first.x, first.y);
            Pt prev = first;
            bool haveCtrl = false; Pt ctrl{};
            for (size_t k = 1; k <= n; k++) {
                Pt pt = (st < n) ? ct[(st + k) % n] : ct[k % n];
                if (k == n) pt = first;
                if (pt.on) {
                    if (haveCtrl) {
                        for (int s = 1; s <= 6; s++) {
                            float t = s / 6.f, u = 1 - t;
                            emit(u * u * prev.x + 2 * u * t * ctrl.x + t * t * pt.x, u * u * prev.y + 2 * u * t * ctrl.y + t * t * pt.y);
                        }
                        haveCtrl = false;
                    } else emit(pt.x, pt.y);
                    prev = pt;
                } else {
                    if (haveCtrl) {  // twee controlepunten: impliciet punt ertussen
                        Pt mid{(ctrl.x + pt.x) / 2, (ctrl.y + pt.y) / 2, true};
                        for (int s = 1; s <= 6; s++) {
                            float t = s / 6.f, u = 1 - t;
                            emit(u * u * prev.x + 2 * u * t * ctrl.x + t * t * mid.x, u * u * prev.y + 2 * u * t * ctrl.y + t * t * mid.y);
                        }
                        prev = mid;
                    }
                    ctrl = pt; haveCtrl = true;
                }
            }
            for (size_t k = 0; k + 1 < poly.size(); k++)
                edges.push_back({poly[k].first, poly[k].second, poly[k + 1].first, poly[k + 1].second});
        }
        if (!edges.empty()) {
            int x0 = (int)std::floor(minx), y0 = (int)std::floor(miny);
            int w = (int)std::ceil(maxx) - x0 + 1, h = (int)std::ceil(maxy) - y0 + 1;
            e.g.w = w; e.g.h = h; e.g.xoff = (float)x0; e.g.yoff = (float)y0;
            e.cov.assign((size_t)w * h, 0.f);
            const int S = 5;
            std::vector<std::pair<float, int>> xs;
            for (int row = 0; row < h; row++)
                for (int s = 0; s < S; s++) {
                    float y = y0 + row + (s + 0.5f) / S;
                    xs.clear();
                    for (auto& ed : edges) {
                        if ((ed.y0 <= y) == (ed.y1 <= y)) continue;
                        float t = (y - ed.y0) / (ed.y1 - ed.y0);
                        xs.push_back({ed.x0 + t * (ed.x1 - ed.x0) - x0, ed.y1 > ed.y0 ? 1 : -1});
                    }
                    std::sort(xs.begin(), xs.end());
                    int wind = 0;
                    for (size_t k = 0; k + 1 < xs.size(); k++) {
                        wind += xs[k].second;
                        if (!wind) continue;
                        float a = std::max(0.f, xs[k].first), b = std::min((float)w, xs[k + 1].first);
                        for (int i = (int)a; i < w && i < b; i++) {
                            float ov = std::min(b, i + 1.f) - std::max(a, (float)i);
                            if (ov > 0) e.cov[(size_t)row * w + i] += ov / S;
                        }
                    }
                }
        }
        gs.push_back(std::move(e));
    }
    // inpakken in rijen
    int x = 1, y = 1, rowH = 0;
    for (auto& e : gs) {
        if (x + e.g.w + 1 > atlasW) { x = 1; y += rowH + 1; rowH = 0; }
        e.g.x = x; e.g.y = y;
        x += e.g.w + 1;
        rowH = std::max(rowH, e.g.h);
    }
    int H = 1;
    while (H < y + rowH + 1) H *= 2;
    at.img.w = atlasW; at.img.h = H;
    at.img.rgba.assign((size_t)atlasW * H * 4, 0);
    for (auto& e : gs) {
        for (int r = 0; r < e.g.h; r++)
            for (int c = 0; c < e.g.w; c++) {
                float v = std::min(1.f, e.cov[(size_t)r * e.g.w + c]);
                size_t o = ((size_t)(e.g.y + r) * atlasW + e.g.x + c) * 4;
                at.img.rgba[o] = at.img.rgba[o + 1] = at.img.rgba[o + 2] = 255;
                at.img.rgba[o + 3] = (uint8_t)(v * 255.f + 0.5f);
            }
        at.glyphs[e.code] = e.g;
    }
    return at;
}
