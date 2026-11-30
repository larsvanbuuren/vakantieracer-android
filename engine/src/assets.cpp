#include "assets.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

#include <dirent.h>
#include <sys/stat.h>

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string resolvePath(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return path;
    // per onderdeel case-insensitief zoeken
    std::string cur = path.size() && path[0] == '/' ? "/" : "";
    size_t i = cur.size();
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        std::string part = path.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (!part.empty()) {
            std::string base = cur.empty() ? "." : cur;
            std::string cand = (cur.empty() || cur == "/") ? cur + part : cur + "/" + part;
            if (stat(cand.c_str(), &st) != 0) {
                if (DIR* d = opendir(base.c_str())) {
                    std::string want = lower(part);
                    while (dirent* e = readdir(d))
                        if (lower(e->d_name) == want) {
                            cand = (cur.empty() || cur == "/") ? cur + e->d_name : cur + "/" + e->d_name;
                            break;
                        }
                    closedir(d);
                }
            }
            cur = cand;
        }
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return stat(cur.c_str(), &st) == 0 ? cur : path;
}

bool readFile(const std::string& path, Bytes& out) {
    std::ifstream f(resolvePath(path), std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    out.resize((size_t)f.tellg());
    f.seekg(0);
    f.read((char*)out.data(), (std::streamsize)out.size());
    return (bool)f;
}

namespace {
struct Reader {
    const Bytes& d; size_t o = 0; bool ok = true;
    explicit Reader(const Bytes& b) : d(b) {}
    template <class T> T get() {
        T v{};
        if (o + sizeof(T) > d.size()) { ok = false; return v; }
        std::memcpy(&v, d.data() + o, sizeof(T)); o += sizeof(T); return v;
    }
    uint32_t u32() { return get<uint32_t>(); }
    int32_t i32() { return get<int32_t>(); }
    float f32() { return get<float>(); }
};
}  // namespace

// ---------------- archief ----------------
bool Archive::open(const std::string& dataDir) {
    Bytes ind;
    if (!readFile(dataDir + "/rcs.ind", ind) || ind.size() < 2) return false;
    imgPath_ = resolvePath(dataDir + "/rcs.IMG");
    std::ifstream img(imgPath_, std::ios::binary | std::ios::ate);
    if (!img) return false;
    uint32_t total = (uint32_t)img.tellg();
    uint16_t n; std::memcpy(&n, ind.data(), 2);
    if (ind.size() != 2u + n * 24u) return false;
    std::vector<std::pair<std::string, uint32_t>> list;
    std::vector<uint32_t> offs;
    for (int i = 0; i < n; i++) {
        const uint8_t* e = ind.data() + 2 + i * 24;
        std::string name((const char*)e, strnlen((const char*)e, 20));
        uint32_t off; std::memcpy(&off, e + 20, 4);
        list.push_back({lower(name), off});
        offs.push_back(off);
    }
    offs.push_back(total);
    std::sort(offs.begin(), offs.end());
    for (auto& [name, off] : list) {
        auto it = std::upper_bound(offs.begin(), offs.end(), off);
        uint32_t size = (it == offs.end() ? total : *it) - off;
        entries_.emplace(name, std::make_pair(off, size));  // eerste naam wint
    }
    return true;
}

bool Archive::has(const std::string& name) const { return entries_.count(lower(name)) > 0; }

bool Archive::read(const std::string& name, Bytes& out) const {
    auto it = entries_.find(lower(name));
    if (it == entries_.end()) return false;
    std::ifstream f(imgPath_, std::ios::binary);
    f.seekg(it->second.first);
    out.resize(it->second.second);
    f.read((char*)out.data(), (std::streamsize)out.size());
    return (bool)f;
}

// ---------------- plaatjes ----------------
static void applyKey(Image& img) {
    for (size_t i = 0; i + 3 < img.rgba.size(); i += 4) {
        uint8_t r = img.rgba[i], g = img.rgba[i + 1], b = img.rgba[i + 2];
        if (r > 240 && g < 16 && b > 110 && b < 145) img.rgba[i + 3] = 0;
    }
}

static bool decodePcx(const Bytes& d, Image& img) {
    // 8-bit, 1 vlak, RLE, palet (769 bytes, begint met 0x0C) aan het eind.
    if (d.size() < 128 + 769 || d[0] != 10 || d[3] != 8 || d[65] != 1) return false;
    auto u16 = [&](size_t o) { return (int)(d[o] | (d[o + 1] << 8)); };
    img.w = u16(8) - u16(4) + 1;
    img.h = u16(10) - u16(6) + 1;
    int bpl = u16(66);
    const uint8_t* pal = d.data() + d.size() - 768;
    std::vector<uint8_t> idx((size_t)bpl * img.h);
    size_t o = 128, p = 0;
    while (p < idx.size() && o < d.size() - 769) {
        uint8_t b = d[o++];
        if ((b & 0xC0) == 0xC0) {
            int cnt = b & 0x3F; uint8_t v = d[o++];
            while (cnt-- && p < idx.size()) idx[p++] = v;
        } else {
            idx[p++] = b;
        }
    }
    img.rgba.resize((size_t)img.w * img.h * 4);
    for (int y = 0; y < img.h; y++)
        for (int x = 0; x < img.w; x++) {
            uint8_t c = idx[(size_t)y * bpl + x];
            uint8_t* px = &img.rgba[((size_t)y * img.w + x) * 4];
            px[0] = pal[c * 3]; px[1] = pal[c * 3 + 1]; px[2] = pal[c * 3 + 2]; px[3] = 255;
        }
    return true;
}

static bool decodeTga(const Bytes& d, Image& img) {
    // Alleen ongecomprimeerd 24-bit (het enige dat in rcs.IMG voorkomt).
    if (d.size() < 18 || d[2] != 2 || d[16] != 24) return false;
    img.w = d[12] | (d[13] << 8);
    img.h = d[14] | (d[15] << 8);
    bool topFirst = (d[17] & 0x20) != 0;
    size_t o = 18 + d[0];
    if (d.size() < o + (size_t)img.w * img.h * 3) return false;
    img.rgba.resize((size_t)img.w * img.h * 4);
    for (int y = 0; y < img.h; y++) {
        int dy = topFirst ? y : img.h - 1 - y;
        for (int x = 0; x < img.w; x++) {
            const uint8_t* s = &d[o + ((size_t)y * img.w + x) * 3];
            uint8_t* px = &img.rgba[((size_t)dy * img.w + x) * 4];
            px[0] = s[2]; px[1] = s[1]; px[2] = s[0]; px[3] = 255;
        }
    }
    return true;
}

bool loadImage(const Archive& ar, const std::string& name, Image& img) {
    std::string n = lower(baseName(name));
    std::string stem = n, ext;
    size_t dot = n.rfind('.');
    if (dot != std::string::npos) { stem = n.substr(0, dot); ext = n.substr(dot); }
    std::vector<std::string> order;
    if (ext == ".pcx" || ext == ".tga") order.push_back(ext);
    for (const char* e : {".tga", ".pcx"})
        if (std::find(order.begin(), order.end(), e) == order.end()) order.push_back(e);
    for (auto& e : order) {
        Bytes d;
        if (!ar.read(stem + e, d)) continue;
        bool ok = e == ".pcx" ? decodePcx(d, img) : decodeTga(d, img);
        if (ok) { applyKey(img); return true; }
    }
    return false;
}

// ---------------- modellen ----------------
bool parseMesh(const Bytes& d, Mesh& m) {
    Reader r(d);
    int32_t first = r.i32();
    bool color = first == -1;
    uint32_t nv = color ? r.u32() : (uint32_t)first;
    uint32_t nf = r.u32();
    size_t vsize = color ? 49 : 33;
    size_t hdr = color ? 12 : 8;
    if (hdr + nv * vsize + nf * 9 != d.size()) return false;
    m.verts.resize(nv);
    for (uint32_t i = 0; i < nv; i++) {
        r.o = hdr + i * vsize;
        auto& v = m.verts[i];
        v.x = r.f32(); v.y = r.f32(); v.z = r.f32();
        v.nx = r.f32(); v.ny = r.f32(); v.nz = r.f32();
        v.u = r.f32(); v.v = r.f32();
        if (color) { v.r = r.f32(); v.g = r.f32(); v.b = r.f32(); v.a = r.f32(); }
    }
    r.o = hdr + nv * vsize;
    for (uint32_t i = 0; i < nf; i++) {
        uint16_t a = r.get<uint16_t>(), b = r.get<uint16_t>(), c = r.get<uint16_t>();
        r.get<uint16_t>(); r.get<uint8_t>();  // mat, flag: betekenis onbekend
        if (a < nv && b < nv && c < nv) { m.idx.push_back(a); m.idx.push_back(b); m.idx.push_back(c); }
    }
    return r.ok;
}

// ---------------- weg ----------------
bool parseRmp(const Bytes& d, std::vector<Chunk>& chunks) {
    Reader r(d);
    int32_t first = r.i32();
    bool color = first == -1;
    if (color) r.i32();  // onbekend (totaal?)
    uint32_t n = color ? r.u32() : (uint32_t)first;
    chunks.resize(n);
    for (auto& ch : chunks)
        for (int k = 0; k < 4; k++) {
            uint32_t np = r.u32();
            if (!r.ok || np > 64) return false;
            ch.planes[k].resize(np);
            for (auto& p : ch.planes[k]) {
                for (int i = 0; i < 4; i++) {
                    p.x[i] = r.f32(); p.y[i] = r.f32(); p.z[i] = r.f32();
                    p.u[i] = r.f32(); p.v[i] = r.f32();
                    p.rgb[i][0] = p.rgb[i][1] = p.rgb[i][2] = 255;
                    if (color) {  // vertexkleur: bytes R,G,B,0 (zie FUN_00481070)
                        uint32_t c = r.u32();
                        p.rgb[i][0] = c & 255; p.rgb[i][1] = (c >> 8) & 255; p.rgb[i][2] = (c >> 16) & 255;
                    }
                }
                for (auto& t : p.tri) { t[0] = r.u32(); t[1] = r.u32(); t[2] = r.u32(); }
            }
        }
    return r.ok && r.o == d.size();
}

bool parsePmp(const Bytes& d, std::vector<ChunkInfo>& info) {
    Reader r(d);
    uint32_t n = r.u32();
    info.resize(n);
    for (auto& c : info) {
        c.x = r.f32(); c.y = r.f32(); c.z = r.f32();
        c.trigger[0] = r.u32(); c.trigger[1] = r.u32();
        uint32_t nl = r.u32();
        for (uint32_t i = 0; i < nl && r.ok; i++) c.links.push_back(r.i32());
        for (int side = 0; side < 2; side++) {
            uint32_t nw = r.u32();
            for (uint32_t i = 0; i < nw && r.ok; i++) c.wp[side].push_back(r.i32());
        }
        if (!r.ok) return false;
    }
    return r.o == d.size();
}

bool parseOmp(const Bytes& d, std::vector<Placement>& out) {
    Reader r(d);
    uint32_t n = r.u32();
    if (d.size() < 4 + n * 68u) return false;  // etappe1.omp heeft 136 bytes extra aan het eind
    for (uint32_t i = 0; i < n; i++) {
        r.o = 4 + i * 68;
        Placement p;
        p.chunk = r.u32(); p.type = r.u32();
        p.x = r.f32(); p.y = r.f32(); p.z = r.f32();
        r.f32(); p.rotY = r.f32(); r.f32();
        const char* nm = (const char*)d.data() + 4 + i * 68 + 32;
        p.name = lower(std::string(nm, strnlen(nm, 32)));
        std::memcpy(&p.extra, d.data() + 4 + i * 68 + 64, 4);
        out.push_back(p);
    }
    return true;
}

// ---------------- ini ----------------
static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

bool Ini::load(const std::string& path, bool lineCommentsOnly) {
    std::ifstream f(resolvePath(path));
    if (!f) return false;
    std::string line, cur;
    while (std::getline(f, line)) {
        line = trim(lineCommentsOnly ? line : line.substr(0, line.find(';')));
        if (!line.empty() && line[0] == ';') continue;
        if (line.empty()) continue;
        if (line[0] == '[') {
            size_t e = line.find(']');
            cur = lower(line.substr(1, e == std::string::npos ? std::string::npos : e - 1));
            secs_[cur];
        } else if (!cur.empty()) {
            size_t eq = line.find('=');
            if (eq != std::string::npos)
                secs_[cur].push_back({lower(trim(line.substr(0, eq))), trim(line.substr(eq + 1))});
        }
    }
    return true;
}

const std::vector<std::pair<std::string, std::string>>* Ini::section(const std::string& s) const {
    auto it = secs_.find(lower(s));
    return it == secs_.end() ? nullptr : &it->second;
}

std::string Ini::get(const std::string& s, const std::string& key, const std::string& def) const {
    if (auto* sec = section(s))
        for (auto& [k, v] : *sec)
            if (k == lower(key)) return v;
    return def;
}

std::vector<std::string> splitCsv(const std::string& s) {
    std::vector<std::string> out;
    size_t a = 0;
    while (true) {
        size_t b = s.find(',', a);
        out.push_back(trim(s.substr(a, b == std::string::npos ? std::string::npos : b - a)));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return out;
}

std::string baseName(const std::string& path) {
    size_t p = path.find_last_of("\\/");
    return p == std::string::npos ? path : path.substr(p + 1);
}
