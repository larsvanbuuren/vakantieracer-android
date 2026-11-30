#include "avi.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#include "assets.h"

namespace {
uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint8_t clamp8(int v) { return (uint8_t)std::clamp(v, 0, 255); }
}  // namespace

bool CinepakAvi::load(const std::string& path) {
    Bytes b;  // readFile zoekt hoofdletterongevoelig (static.ini: sjonnie.avi, op de cd: Sjonnie.avi)
    if (!readFile(path, b)) return false;
    file_.assign(b.begin(), b.end());
    const uint8_t* d = file_.data();
    size_t n = file_.size();
    if (n < 12 || std::memcmp(d, "RIFF", 4) || std::memcmp(d + 8, "AVI ", 4)) return false;
    chunks_.clear();
    // lijsten doorlopen: avih (grootte, beeldtijd) en movi (beeldchunks ##dc / ##db)
    auto walk = [&](auto& self, size_t p, size_t end) -> void {
        while (p + 8 <= end) {
            const uint8_t* c = d + p;
            uint32_t sz = le32(c + 4);
            if (p + 8 + sz > n) break;
            if (!std::memcmp(c, "LIST", 4) && sz >= 4) self(self, p + 12, p + 8 + sz);
            else if (!std::memcmp(c, "avih", 4) && sz >= 40) {
                uint32_t us = le32(c + 8);
                if (us) fps_ = 1e6 / us;
                w_ = (int)le32(c + 8 + 32); h_ = (int)le32(c + 8 + 36);
            } else if ((c[2] == 'd' && (c[3] == 'c' || c[3] == 'b')) && c[0] >= '0' && c[0] <= '9')
                chunks_.push_back({p + 8, sz});
            p += 8 + sz + (sz & 1);
        }
    };
    walk(walk, 12, n);
    if (w_ <= 0 || h_ <= 0 || chunks_.empty()) return false;
    rgba_.assign((size_t)w_ * h_ * 4, 255);
    cur_ = -1;
    return true;
}

const std::vector<uint8_t>& CinepakAvi::frame(int n) {
    n = std::clamp(n, 0, frames() - 1);
    if (n < cur_) cur_ = -1;  // terug: opnieuw vanaf het begin (beelden bouwen op elkaar voort)
    while (cur_ < n) {
        cur_++;
        auto [off, sz] = chunks_[cur_];
        if (sz) decode(file_.data() + off, sz);  // lege chunk = beeld herhalen
    }
    return rgba_;
}

// 4×4-blok tekenen: v1 = één codeboekregel, elke Y vult 2×2 pixels; v4 = vier regels, één per 2×2-deel.
// Een regel = Y0 Y1 Y2 Y3 U V (U/V met teken); R = Y + 2V, G = Y − U/2 − V, B = Y + 2U.
void CinepakAvi::block(int x, int y, const uint8_t* e[4], bool v1) {
    for (int dy = 0; dy < 4; dy++)
        for (int dx = 0; dx < 4; dx++) {
            int px = x + dx, py = y + dy;
            if (px >= w_ || py >= h_) continue;
            int q = (dy >> 1) * 2 + (dx >> 1);  // welk 2×2-deel
            const uint8_t* c;
            int yi;
            if (v1) { c = e[0]; yi = q; }
            else { c = e[q]; yi = (dy & 1) * 2 + (dx & 1); }
            int Y = c[yi], U = (int8_t)c[4], V = (int8_t)c[5];
            uint8_t* o = &rgba_[((size_t)py * w_ + px) * 4];
            o[0] = clamp8(Y + 2 * V); o[1] = clamp8(Y - (U >> 1) - V); o[2] = clamp8(Y + 2 * U); o[3] = 255;
        }
}

void CinepakAvi::decode(const uint8_t* d, size_t n) {
    if (n < 10) return;
    uint8_t flags = d[0];
    int nStrips = be16(d + 8);
    if ((int)strips_.size() < nStrips) strips_.resize(nStrips);
    size_t p = 10;
    int y0 = 0;
    for (int s = 0; s < nStrips && p + 12 <= n; s++) {
        Strip& st = strips_[s];
        if (s > 0 && !(flags & 1)) st = strips_[s - 1];  // codeboeken van de vorige strook overnemen
        size_t ssz = be16(d + p + 2);
        int sh = be16(d + p + 8);  // hoogte van de strook (strook ligt onder de vorige)
        size_t end = std::min(n, p + ssz);
        size_t q = p + 12;
        while (q + 4 <= end) {
            int id = be16(d + q);
            size_t csz = be16(d + q + 2);
            if (csz < 4 || q + csz > end) break;
            const uint8_t* c = d + q + 4;
            size_t cl = csz - 4;
            int kind = id & 0xff00;
            if (kind == 0x2000 || kind == 0x2100 || kind == 0x2200 || kind == 0x2300 ||
                kind == 0x2400 || kind == 0x2500 || kind == 0x2600 || kind == 0x2700) {
                // codeboek: 2x00/2x01 v4, 2x02/2x03 v1; 0x04 in het id = grijs (alleen Y); oneven = gedeeltelijk
                bool v1 = (kind & 0x0200) != 0, partial = (kind & 0x0100) != 0, gray = (kind & 0x0400) != 0;
                auto& cb = v1 ? st.v1 : st.v4;
                int esz = gray ? 4 : 6;
                size_t i = 0;
                uint32_t mask = 0; int bits = 0;
                for (int k = 0; k < 256; k++) {
                    if (partial) {
                        if (bits == 0) { if (i + 4 > cl) break; mask = be32(c + i); i += 4; bits = 32; }
                        bool upd = mask & 0x80000000u; mask <<= 1; bits--;
                        if (!upd) continue;
                    }
                    if (i + esz > cl) break;
                    for (int b = 0; b < 4; b++) cb[k][b] = c[i + b];
                    cb[k][4] = gray ? 0 : c[i + 4]; cb[k][5] = gray ? 0 : c[i + 5];
                    i += esz;
                }
            } else if (kind == 0x3000 || kind == 0x3100 || kind == 0x3200) {
                size_t i = 0;
                uint32_t mask = 0; int bits = 0;
                auto bit = [&]() -> int {
                    if (bits == 0) { if (i + 4 > cl) return -1; mask = be32(c + i); i += 4; bits = 32; }
                    int b = (mask >> 31) & 1; mask <<= 1; bits--; return b;
                };
                for (int by = y0; by < y0 + sh && by < h_; by += 4)
                    for (int bx = 0; bx < w_; bx += 4) {
                        bool useV4;
                        if (kind == 0x3200) useV4 = false;
                        else if (kind == 0x3000) { int b = bit(); if (b < 0) goto done; useV4 = b; }
                        else {  // 0x3100: eerst "verandert", dan v4/v1
                            int b = bit(); if (b < 0) goto done;
                            if (!b) continue;
                            b = bit(); if (b < 0) goto done; useV4 = b;
                        }
                        if (useV4) {
                            if (i + 4 > cl) goto done;
                            const uint8_t* e[4] = {st.v4[c[i]], st.v4[c[i + 1]], st.v4[c[i + 2]], st.v4[c[i + 3]]};
                            i += 4;
                            block(bx, by, e, false);
                        } else {
                            if (i + 1 > cl) goto done;
                            const uint8_t* e[4] = {st.v1[c[i]], nullptr, nullptr, nullptr};
                            i += 1;
                            block(bx, by, e, true);
                        }
                    }
            done:;
            }
            q += csz;
        }
        y0 += sh;
        p += ssz ? ssz : 12;
    }
}
