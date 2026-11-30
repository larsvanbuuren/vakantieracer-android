#include "dfm.h"

#include <cstdint>
#include <cstring>
#include <functional>

namespace {

template <class T> T rd(const Bytes& b, size_t off) {
    T v{};
    if (off + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + off, sizeof(T));
    return v;
}

struct Reader {
    const Bytes& b;
    size_t p = 0;
    bool ok = true;
    uint8_t u8() { if (p >= b.size()) { ok = false; return 0; } return b[p++]; }
    std::string s() {
        size_t n = u8();
        if (p + n > b.size()) { ok = false; return {}; }
        std::string v(reinterpret_cast<const char*>(b.data() + p), n);
        p += n;
        return v;
    }
    template <class T> T num() { T v = rd<T>(b, p); p += sizeof(T); if (p > b.size()) ok = false; return v; }
};

// Eén waarde lezen; geeft tekst terug of vult `bin` bij binaire data.
std::string value(Reader& r, Bytes* bin) {
    int t = r.u8();
    switch (t) {
        case 0: return "";
        case 1: {  // lijst
            std::string out = "(";
            while (r.ok && r.p < r.b.size() && r.b[r.p] != 0) out += value(r, nullptr) + " ";
            r.p++;
            return out + ")";
        }
        case 2: return std::to_string(r.num<int8_t>());
        case 3: return std::to_string(r.num<int16_t>());
        case 4: return std::to_string(r.num<int32_t>());
        case 5: r.p += 10; return "<extended>";
        case 6: case 7: case 20: return r.s();
        case 8: return "False";
        case 9: return "True";
        case 10: {
            uint32_t n = r.num<uint32_t>();
            if (r.p + n > r.b.size()) { r.ok = false; return ""; }
            if (bin) bin->assign(r.b.begin() + r.p, r.b.begin() + r.p + n);
            r.p += n;
            return "<binary>";
        }
        case 11: {
            std::string out = "[";
            for (;;) { std::string x = r.s(); if (x.empty() || !r.ok) break; out += x + ","; }
            return out + "]";
        }
        case 12: {
            uint32_t n = r.num<uint32_t>();
            if (r.p + n > r.b.size()) { r.ok = false; return ""; }
            std::string v(reinterpret_cast<const char*>(r.b.data() + r.p), n);
            r.p += n;
            return v;
        }
        case 13: return "nil";
        case 14: {  // collectie
            while (r.ok && r.p < r.b.size() && r.b[r.p] != 0) {
                if (r.b[r.p] == 2 || r.b[r.p] == 3 || r.b[r.p] == 4) value(r, nullptr);
                for (;;) { std::string k = r.s(); if (k.empty() || !r.ok) break; value(r, nullptr); }
            }
            r.p++;
            return "<collection>";
        }
        case 15: return std::to_string(r.num<float>());
        case 18: { uint32_t n = r.num<uint32_t>(); r.p += n * 2; return "<wstring>"; }
        case 19: return std::to_string(r.num<int64_t>());
        default: r.ok = false; return "";
    }
}

bool component(Reader& r, DfmComp& c) {
    if (r.p < r.b.size() && (r.b[r.p] & 0xf0) == 0xf0) {
        int flags = r.u8() & 0x0f;
        if (flags & 2) value(r, nullptr);
    }
    c.cls = r.s();
    c.name = r.s();
    while (r.ok) {
        std::string k = r.s();
        if (k.empty()) break;
        Bytes bin;
        std::string v = value(r, &bin);
        if (!bin.empty()) c.bins[k] = std::move(bin);
        else c.props[k] = v;
    }
    while (r.ok && r.p < r.b.size() && r.b[r.p] != 0) {
        c.kids.emplace_back();
        if (!component(r, c.kids.back())) return false;
    }
    r.p++;
    return r.ok;
}

}  // namespace

const DfmComp* DfmComp::find(const std::string& n) const {
    if (name == n) return this;
    for (auto& k : kids) if (const DfmComp* f = k.find(n)) return f;
    return nullptr;
}

int DfmComp::num(const std::string& key, int def) const {
    auto it = props.find(key);
    if (it == props.end() || it->second.empty()) return def;
    char* e = nullptr;
    long v = std::strtol(it->second.c_str(), &e, 10);
    return (e && *e == 0) ? (int)v : def;
}

std::string DfmComp::str(const std::string& key, const std::string& def) const {
    auto it = props.find(key);
    return it == props.end() ? def : it->second;
}

const Bytes* DfmComp::bin(const std::string& key) const {
    auto it = bins.find(key);
    return it == bins.end() || it->second.empty() ? nullptr : &it->second;
}

bool loadDfmForms(const Bytes& d, std::map<std::string, DfmComp>& forms, std::string& err) {
    if (d.size() < 0x40 || d[0] != 'M' || d[1] != 'Z') { err = "geen PE-bestand"; return false; }
    uint32_t pe = rd<uint32_t>(d, 0x3c);
    uint16_t nsec = rd<uint16_t>(d, pe + 6), opt = rd<uint16_t>(d, pe + 20);
    size_t sec = pe + 24 + opt;
    struct Sec { char name[9]; uint32_t va, vsize, raw, rsize; };
    std::vector<Sec> secs;
    for (int i = 0; i < nsec; i++) {
        Sec s{};
        std::memcpy(s.name, d.data() + sec + i * 40, 8);
        s.vsize = rd<uint32_t>(d, sec + i * 40 + 8); s.va = rd<uint32_t>(d, sec + i * 40 + 12);
        s.rsize = rd<uint32_t>(d, sec + i * 40 + 16); s.raw = rd<uint32_t>(d, sec + i * 40 + 20);
        secs.push_back(s);
    }
    const Sec* rs = nullptr;
    for (auto& s : secs) if (std::strncmp(s.name, ".rsrc", 5) == 0) rs = &s;
    if (!rs) { err = "geen .rsrc"; return false; }
    size_t base = rs->raw;
    auto va2off = [&](uint32_t va) -> size_t {
        for (auto& s : secs) if (va >= s.va && va < s.va + std::max(s.vsize, s.rsize)) return va - s.va + s.raw;
        return 0;
    };
    auto rstr = [&](uint32_t off) {
        uint16_t n = rd<uint16_t>(d, base + off);
        std::string s;
        for (int i = 0; i < n; i++) s += (char)rd<uint16_t>(d, base + off + 2 + i * 2);
        return s;
    };
    // type 10 (RCDATA) → naam → taal → data
    std::function<void(uint32_t, int, std::string)> walk = [&](uint32_t off, int depth, std::string name) {
        uint16_t nn = rd<uint16_t>(d, base + off + 12), ni = rd<uint16_t>(d, base + off + 14);
        for (int i = 0; i < nn + ni; i++) {
            uint32_t nm = rd<uint32_t>(d, base + off + 16 + i * 8), ent = rd<uint32_t>(d, base + off + 20 + i * 8);
            std::string key = (nm & 0x80000000u) ? rstr(nm & 0x7fffffff) : std::to_string(nm);
            if (depth == 0 && key != "10") continue;
            if (ent & 0x80000000u) {
                walk(ent & 0x7fffffff, depth + 1, depth == 1 ? key : name);
            } else {
                uint32_t dva = rd<uint32_t>(d, base + ent), size = rd<uint32_t>(d, base + ent + 4);
                size_t o = va2off(dva);
                if (!o || o + size > d.size() || size < 4 || std::memcmp(d.data() + o, "TPF0", 4) != 0) continue;
                Bytes blob(d.begin() + o, d.begin() + o + size);
                Reader r{blob, 4};
                DfmComp c;
                if (component(r, c)) forms[name] = std::move(c);
            }
        }
    };
    walk(0, 0, "");
    if (forms.empty()) { err = "geen formulieren gevonden"; return false; }
    return true;
}
