#include "effects.h"

#include <algorithm>
#include <cmath>

float Effects::rnd() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return (rng_ & 0xffffff) / (float)0x1000000;
}

void Effects::sparks(const Vec3& pos, float impulse, const Vec3& carVel) {
    if (impulse < 1500.f) return;
    int n = std::clamp((int)(impulse / 1500.f), 4, 24);
    for (int i = 0; i < n && parts_.size() < 600; i++) {
        P p;
        p.spark = true;
        p.pos = p.prev = pos + Vec3(0, 4.f, 0);
        float a = rnd() * 6.2831853f, up = 0.3f + rnd() * 0.9f, sp = (40.f + rnd() * 110.f);  // 4–15 m/s
        p.vel = Vec3(std::cos(a) * sp, up * sp, std::sin(a) * sp) + carVel * 0.5f;
        p.life = 0.3f + rnd() * 0.3f;
        parts_.push_back(p);
    }
}

void Effects::puff(const Vec3& pos, const Vec3& vel, bool dirt) {
    if (parts_.size() >= 600) return;
    P p;
    p.pos = p.prev = pos + Vec3((rnd() - 0.5f) * 4.f, 2.f, (rnd() - 0.5f) * 4.f);
    p.vel = vel * 0.2f + Vec3((rnd() - 0.5f) * 8.f, 5.f + rnd() * 5.f, (rnd() - 0.5f) * 8.f);
    p.life = 0.6f + rnd() * 0.4f;
    p.size = 5.f + rnd() * 3.f;  // halve breedte bij de start (0,5–0,8 m)
    uint8_t g = (uint8_t)(190 + rnd() * 40);
    if (dirt) { p.col[0] = (uint8_t)(g * 0.72f); p.col[1] = (uint8_t)(g * 0.58f); p.col[2] = (uint8_t)(g * 0.42f); }
    else { p.col[0] = p.col[1] = p.col[2] = g; }
    parts_.push_back(p);
}

// ---- Remsporen (gfx_skid.cpp FUN_004319a0 e.v.) ----
// Origineel: 20 sporen (0x14), elk ≤ 100 hoekpunten per wiel (2 per stap), wielen 2/3 (achter), ±2 eenheden
// (0,2 m) dwars, 1 eenheid boven het wiel. Kleur 0x404040, "alfa" = clamp(200 − 16·(intensiteit − 4)) met
// SRCBLEND = INVSRCALPHA → dekking 1 − alfa/255 (0,22 bij 4 … 0,59 bij 10). Textuur S_SFX.PCX u 0,453–0,539,
// v 0,156. fade_skmarks: alfa loopt per frame lineair naar 255 in 20/dt frames → weg na 20 s.
// Het origineel voegt elk frame een stap toe; hier vast 30 per seconde (aanname, ~1,6 s per spoor).
void Effects::skid(int intensity, const Vec3& wl, const Vec3& wr, const Vec3& right, float dt) {
    if (intensity <= 3) { skidPrev_ = intensity; curStrip_ = -1; return; }
    Vec3 w = right * 2.f;
    auto pt = [&]() {
        float a = (float)std::clamp(200 - 16 * (intensity - 4), 0, 255);
        SkidPt p;
        p.a[0] = wl - w; p.b[0] = wl + w; p.a[1] = wr - w; p.b[1] = wr + w;
        p.op = 1.f - a / 255.f;
        return p;
    };
    if (skidPrev_ <= 3 || curStrip_ < 0) {  // nieuw spoor (als er een vrij is)
        skidPrev_ = intensity;
        if (strips_.size() >= 20) { curStrip_ = -1; skidPrev_ = 3; return; }
        strips_.push_back({});
        curStrip_ = (int)strips_.size() - 1;
        SkidPt p = pt(); p.tAdd = 0;
        strips_.back().pts.push_back(p);
        skidTick_ = 0;
        return;
    }
    skidPrev_ = intensity;
    skidTick_ += dt;
    if (skidTick_ < 1.f / 30.f) return;
    skidTick_ = 0;
    Strip& s = strips_[curStrip_];
    if (s.pts.size() >= 50) return;  // vol: blijft staan tot de slip ophoudt
    SkidPt p = pt(); p.tAdd = s.age;
    s.pts.push_back(p);
}

// ---- Losse onderdelen (Par_CarParts.cpp FUN_00442cc0 / FUN_00442ba0) ----
// Origineel: bij een botsing van de speler (FUN_0043bea0, impuls boven een drempel) een systeem met
// willekeurige Par_Damage-modellen; snelheid = autosnelheid ±~9° gedraaid, min 0–3 m/s, plus 2–4 m/s omhoog.
// Aantal, levensduur, draaien en stuiteren zijn aannames.
bool Effects::loadParts(const Archive& ar) {
    if (partsTried_) return !partMeshes_.empty();
    partsTried_ = true;
    for (int i = 0; i < 8; i++) {
        Bytes d; Mesh m;
        if (ar.read("p_dmg" + std::to_string(i) + ".d3d", d) && parseMesh(d, m)) partMeshes_.push_back(std::move(m));
    }
    for (int i = 1; i <= 4; i++) {
        Bytes d; Mesh m;
        if (ar.read("p_paper" + std::to_string(i) + ".d3d", d) && parseMesh(d, m)) paperMeshes_.push_back(std::move(m));
    }
    for (int i = 0; i < 5; i++) {  // gen_anim.ini [par_bird]: vijf standen van de vleugelslag (aanname)
        Bytes d; Mesh m;
        if (ar.read("p_duif" + std::to_string(i) + ".d3d", d) && parseMesh(d, m)) birdMeshes_.push_back(std::move(m));
    }
    for (const char* nm : {"p_water1", "p_water2", "p_water3", "p_drop1", "p_drop2", "p_drop3", "p_drop4"}) {  // [par_water] + [par_waterdrops]
        Bytes d; Mesh m;
        if (ar.read(std::string(nm) + ".d3d", d) && parseMesh(d, m)) waterMeshes_.push_back(std::move(m));
    }
    for (int i = 1; i <= 3; i++) {  // [par_dirt] p_earth1..3
        Bytes d; Mesh m;
        if (ar.read("p_earth" + std::to_string(i) + ".d3d", d) && parseMesh(d, m)) mudMeshes_.push_back(std::move(m));
    }
    for (int i = 0; i < 3; i++) {  // [par_leaf]
        Bytes d; Mesh m;
        if (ar.read("p_leaf" + std::to_string(i) + ".d3d", d) && parseMesh(d, m)) leafMeshes_.push_back(std::move(m));
    }
    return !partMeshes_.empty();
}

// Kranten (origineel FUN_00447eb0/FUN_00447ff0, Par_Paper.cpp): per vel een willekeurig p_paperN-model, plek
// verspreid rond de doos, snelheid zijwaarts 4× die afstand en 20–30 eenheden/s (2–3 m/s) omhoog, levensduur
// 4–8 s; de hele wolk krijgt de snelheid van de auto ×1,1 mee (0x4e06b8 = 11 per m/s) en remt af. Aantal,
// spreiding (1 m), dwarrelen en afremmen zijn aannames.
// Vogels (FUN_004423f0/FUN_00442520): zijwaarts ±20·4 eenheden/s, 20–30 omhoog, 4–8 s; blaadjes (FUN_00445150/
// FUN_004452a0): 2× de spreiding zijwaarts, 5–10 omhoog, 4–8 s. Beide met de vaart van de auto mee (zoals kranten).
void Effects::papers(const Vec3& pos, const Vec3& carVel, int count, int kind) {
    const auto& set = kind == 1 ? birdMeshes_ : kind == 2 ? leafMeshes_ : kind == 3 ? waterMeshes_ : kind == 4 ? mudMeshes_ : paperMeshes_;
    if (set.empty() || debris_.size() > 160) return;
    for (int i = 0; i < count; i++) {
        Debris d;
        d.paper = true; d.fly = kind;
        d.model = std::min((int)(rnd() * set.size()), (int)set.size() - 1);
        float ox = (rnd() - 0.5f) * 20.f, oz = (rnd() - 0.5f) * 20.f;
        d.pos = pos + Vec3(ox, 1.2f, oz);
        // water/modder (FUN_0044a460/FUN_004434e0 → FUN_0044a5f0/FUN_00443670): systeem met 0,6× de autosnelheid,
        // zijwaarts 2× de spreiding; omhoog en levensduur hier korter/hoger zodat het als een spat oogt (aanname)
        if (kind == 3 || kind == 4) {
            d.vel = carVel * 0.6f + Vec3(ox * 3.f, 25.f + rnd() * 25.f, oz * 3.f);
            d.life = 0.6f + rnd() * 0.5f;
            d.spin = 3.f + rnd() * 6.f;
        }
        else if (kind == 1) d.vel = carVel * 0.3f + Vec3((rnd() - 0.5f) * 160.f, 20.f + rnd() * 10.f, (rnd() - 0.5f) * 160.f);
        else if (kind == 2) d.vel = carVel * 0.8f + Vec3(ox * 2.f, 5.f + rnd() * 5.f, oz * 2.f);
        else d.vel = carVel * 1.1f + Vec3(ox * 4.f, 20.f + rnd() * 10.f, oz * 4.f);
        d.axis = normalize(Vec3(rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f) + Vec3(0, 0, 0.01f));
        d.ang = rnd() * 6.28f; d.spin = 2.f + rnd() * 4.f;
        if (kind != 3 && kind != 4) d.life = 4.f + rnd() * 4.f;
        d.groundY = pos.y - 5.f;  // ongeveer de grond onder de doos
        d.phase = rnd() * 6.28f;
        debris_.push_back(d);
    }
}

void Effects::carParts(const Vec3& pos, const Vec3& vel, float groundY) {
    if (partMeshes_.empty() || debris_.size() > 40) return;
    int n = 3 + (int)(rnd() * 3);  // aanname: 3–5 stuks
    for (int i = 0; i < n; i++) {
        Debris d;
        d.model = std::min((int)(rnd() * partMeshes_.size()), (int)partMeshes_.size() - 1);
        float a = (rnd() - 0.5f) * 0.3f, c = std::cos(a), sn = std::sin(a);
        Vec3 v(vel.x * c - vel.z * sn, 0, vel.z * c + vel.x * sn);
        d.vel = v + Vec3((rnd() - 0.5f) * 30.f, 20.f + rnd() * 20.f, (rnd() - 0.5f) * 30.f);
        d.pos = pos + Vec3((rnd() - 0.5f) * 10.f, 5.f, (rnd() - 0.5f) * 10.f);
        d.axis = normalize(Vec3(rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f) + Vec3(0, 0, 0.01f));
        d.ang = rnd() * 6.28f; d.spin = 6.f + rnd() * 10.f;
        d.life = 1.5f + rnd() * 1.f;
        d.groundY = groundY;
        debris_.push_back(d);
    }
}

// gfx_wolk.cpp (FUN_004333e0/FUN_00433770): 70 wolkjes, trianglefan met midden 0x80a0a0c8 (alfa 0,5;
// 160,160,200) en randen alfa 16, ±1,5 eenheden, schaal 3, SRCALPHA/ONE (optellend), levensduur in frames,
// snelheid = autosnelheid·0,6 (horizontaal, iets willekeurig) + omhoog. Grootte/levensduur hier aanname.
void Effects::tireSmoke(const Vec3& pos, const Vec3& vel) {
    if (parts_.size() >= 600) return;
    P p;
    p.glow = true;
    p.pos = p.prev = pos + Vec3(0, 1.5f, 0);
    p.vel = Vec3(vel.x * (0.7f + rnd() * 0.6f), 4.f + rnd() * 3.5f, vel.z * (0.7f + rnd() * 0.6f));
    p.life = 0.5f + rnd() * 0.4f;
    p.size = 2.5f + rnd() * 1.f;
    p.col[0] = 160; p.col[1] = 160; p.col[2] = 200;
    parts_.push_back(p);
}

void Effects::update(float dt) {
    for (auto& p : parts_) {
        p.prev = p.pos;
        p.age += dt;
        if (p.spark) p.vel.y -= 98.f * dt;  // zwaartekracht 9,8 m/s²
        else if (!p.glow) p.vel = p.vel * std::max(0.f, 1.f - 2.f * dt);
        p.pos += p.vel * dt;
    }
    parts_.erase(std::remove_if(parts_.begin(), parts_.end(), [](const P& p) { return p.age >= p.life; }), parts_.end());
    for (auto& s : strips_) s.age += dt;
    for (size_t i = 0; i < strips_.size();)
        if (strips_[i].age >= 20.f) {
            strips_.erase(strips_.begin() + i);
            if (curStrip_ == (int)i) curStrip_ = -1; else if (curStrip_ > (int)i) curStrip_--;
        } else i++;
    for (auto& d : debris_) {
        d.age += dt;
        if (d.paper && d.fly == 1) {  // vogel: wegvliegen en klimmen, vleugelslag via de vijf modellen, kijkt waar hij heen gaat
            d.vel.y = std::min(d.vel.y + 15.f * dt, 45.f);
            d.pos += d.vel * dt;
            d.model = (int)(d.age * 12.f + d.phase) % std::max(1, (int)birdMeshes_.size());
            d.axis = Vec3(0, 1, 0);
            d.ang = std::atan2(-d.vel.x, d.vel.z);
            continue;
        }
        if (d.paper && (d.fly == 3 || d.fly == 4)) {  // spat: zwaartekracht, op de grond weg
            d.vel.y -= 98.f * dt;
            d.pos += d.vel * dt;
            d.ang += d.spin * dt;
            if (d.pos.y <= d.groundY) d.age = d.life;
            continue;
        }
        if (d.paper) {  // dwarrelen: afremmen in de lucht, langzaam zakken, zijwaarts wiebelen, plat blijven liggen
            float k = std::exp(-1.2f * dt);
            d.vel.x *= k; d.vel.z *= k;
            d.vel.y = std::max(d.vel.y - 30.f * dt, -12.f);
            float wob = std::sin(d.age * 3.f + d.phase) * 6.f;
            d.pos += (d.vel + Vec3(wob, 0, std::cos(d.age * 2.3f + d.phase) * 6.f)) * dt;
            if (d.pos.y <= d.groundY + 0.3f) { d.pos.y = d.groundY + 0.3f; d.vel = Vec3(0, 0, 0); d.spin = 0; }
            d.ang += d.spin * dt;
            continue;
        }
        d.vel.y -= 98.f * dt;
        d.pos += d.vel * dt;
        d.ang += d.spin * dt;
        if (d.pos.y < d.groundY + 1.f && d.vel.y < 0) {  // stuiteren (aanname)
            d.pos.y = d.groundY + 1.f;
            d.vel = Vec3(d.vel.x * 0.6f, -d.vel.y * 0.35f, d.vel.z * 0.6f);
            d.spin *= 0.6f;
        }
    }
    debris_.erase(std::remove_if(debris_.begin(), debris_.end(), [](const Debris& d) { return d.age >= d.life; }), debris_.end());
}

void Effects::draw(Renderer& r, const Archive& ar, const Vec3& camPos, const Vec3& camRight, const Vec3& camUp) {
    if (!strips_.empty()) {  // remsporen eerst (liggen op de weg)
        std::vector<DrawVert> kv;
        for (auto& st : strips_) {
            for (size_t i = 1; i < st.pts.size(); i++) {
                const SkidPt &p = st.pts[i - 1], &q = st.pts[i];
                auto op = [&](const SkidPt& x) {
                    float f = (20.f - st.age) / std::max(0.01f, 20.f - x.tAdd);
                    return (uint8_t)(255 * std::clamp(x.op * f, 0.f, 1.f));
                };
                uint8_t ap = op(p), aq = op(q);
                for (int w = 0; w < 2; w++) {
                    DrawVert a{p.a[w].x, p.a[w].y, p.a[w].z, 0.453125f, 0.15625f, 64, 64, 64, ap},
                             b{p.b[w].x, p.b[w].y, p.b[w].z, 0.5390625f, 0.15625f, 64, 64, 64, ap},
                             c{q.a[w].x, q.a[w].y, q.a[w].z, 0.453125f, 0.15625f, 64, 64, 64, aq},
                             d{q.b[w].x, q.b[w].y, q.b[w].z, 0.5390625f, 0.15625f, 64, 64, 64, aq};
                    for (auto* v : {&a, &b, &d, &a, &d, &c}) kv.push_back(*v);
                }
            }
        }
        if (!kv.empty()) {
            r.updateDynamic(skidG_, ar, "s_sfx.tga", kv);
            skidG_.translucent = true; skidG_.additive = false;
            r.draw({skidG_}, Mat4::identity());
        }
    }
    if (!debris_.empty() && (!partMeshes_.empty() || !paperMeshes_.empty())) {  // onderdelen en kranten: ondoorzichtig
        std::vector<DrawVert> dv;
        for (auto& d : debris_) {
            const auto& set = !d.paper ? partMeshes_ : d.fly == 1 ? birdMeshes_ : d.fly == 2 ? leafMeshes_
                            : d.fly == 3 ? waterMeshes_ : d.fly == 4 ? mudMeshes_ : paperMeshes_;
            if (d.model >= (int)set.size()) continue;
            const Mesh& m = set[d.model];
            float c = std::cos(d.ang), sn = std::sin(d.ang);
            float sc = std::min(1.f, (d.life - d.age) / 0.3f);  // laatste 0,3 s krimpen
            auto rot = [&](Vec3 v) {  // Rodrigues
                return v * c + cross(d.axis, v) * sn + d.axis * (dot(d.axis, v) * (1 - c));
            };
            for (uint16_t i : m.idx) {
                const auto& v = m.verts[i];
                Vec3 q = rot(Vec3(v.x, v.y, -v.z)) * sc + d.pos;
                auto u8 = [](float f) { return (uint8_t)std::clamp(f * 230.f, 0.f, 255.f); };
                dv.push_back({q.x, q.y, q.z, v.u, v.v, u8(v.r), u8(v.g), u8(v.b), 255});
            }
        }
        if (!dv.empty()) {
            r.updateDynamic(debrisG_, ar, "s_sfx.tga", dv);
            debrisG_.translucent = false; debrisG_.additive = false;
            r.draw({debrisG_}, Mat4::identity());
        }
    }
    if (parts_.empty()) return;
    if (!whiteTex_) {  // effen wit en een rond masker (zacht verloop, de shader vermenigvuldigt met de vertexalfa)
        Image w; w.w = w.h = 2; w.rgba.assign(16, 255);
        whiteTex_ = r.uploadImage(w);
        Image c; c.w = c.h = 32; c.rgba.assign(32 * 32 * 4, 255);
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                float dx = (x + 0.5f) / 16.f - 1.f, dy = (y + 0.5f) / 16.f - 1.f;
                float rr = std::sqrt(dx * dx + dy * dy) + 0.06f * std::sin(x * 1.7f + y * 0.9f);  // iets rafelig
                float a = std::clamp(1.f - rr, 0.f, 1.f);
                c.rgba[(y * 32 + x) * 4 + 3] = (uint8_t)(255 * a * a * (3 - 2 * a));  // zacht verloop naar de rand
            }
        puffTex_ = r.uploadImage(c);
    }
    std::vector<DrawVert> sv, pv, gv;
    for (auto& p : parts_) {
        float f = p.age / std::max(p.life, 1e-3f);
        if (p.spark) {  // streepje van de staart (rood) naar de kop (geel), breedte dwars op de kijkrichting
            Vec3 tail = p.pos - p.vel * 0.035f;
            Vec3 d = p.pos - tail, view = p.pos - camPos;
            Vec3 side = cross(d, view);
            float l = length(side);
            side = l > 1e-4f ? side * (0.35f / l) : camRight * 0.35f;
            uint8_t a = (uint8_t)(255 * (1.f - f));
            DrawVert h1{p.pos.x + side.x, p.pos.y + side.y, p.pos.z + side.z, 0, 0, 255, 255, 170, a},
                     h2{p.pos.x - side.x, p.pos.y - side.y, p.pos.z - side.z, 1, 0, 255, 255, 170, a},
                     t1{tail.x + side.x, tail.y + side.y, tail.z + side.z, 0, 1, 255, 60, 0, a},
                     t2{tail.x - side.x, tail.y - side.y, tail.z - side.z, 1, 1, 255, 60, 0, a};
            for (auto* v : {&h1, &h2, &t2, &h1, &t2, &t1}) sv.push_back(*v);
        } else {  // wolkje: groeit tot ~3× en vervaagt
            float s = p.size * (1.f + 2.f * f);
            uint8_t a = p.glow ? (uint8_t)(128 * (1.f - f)) : (uint8_t)(170 * (1.f - f) * (1.f - f));
            Vec3 rx = camRight * s, uy = camUp * s;
            auto V = [&](const Vec3& q, float u, float v) {
                return DrawVert{q.x, q.y, q.z, u, v, p.col[0], p.col[1], p.col[2], a};
            };
            DrawVert a1 = V(p.pos - rx - uy, 0, 1), a2 = V(p.pos + rx - uy, 1, 1), a3 = V(p.pos + rx + uy, 1, 0),
                     a4 = V(p.pos - rx + uy, 0, 0);
            for (auto* v : {&a1, &a2, &a3, &a1, &a3, &a4}) (p.glow ? gv : pv).push_back(*v);
        }
    }
    if (!pv.empty()) {
        r.updateDynamic(smokeG_, ar, "", pv);
        smokeG_.tex = puffTex_; smokeG_.translucent = true; smokeG_.additive = false;
        r.draw({smokeG_}, Mat4::identity());
    }
    if (!gv.empty()) {
        r.updateDynamic(glowG_, ar, "", gv);
        glowG_.tex = puffTex_; glowG_.translucent = true; glowG_.additive = true;
        r.draw({glowG_}, Mat4::identity());
    }
    if (!sv.empty()) {
        r.updateDynamic(sparkG_, ar, "", sv);
        sparkG_.tex = whiteTex_; sparkG_.translucent = true; sparkG_.additive = true;
        r.draw({sparkG_}, Mat4::identity());
    }
}
