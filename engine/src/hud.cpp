#include "hud.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

// HUD-textures: het origineel gebruikt in de 3D-modus de .tga-versie (echte kleur; o.a. de
// meterframes zijn daar wit en worden door de vertexkleur oranje gekleurd, en het freeze-vlak is
// wit → lichtblauw). gen_anim.ini noemt de .pcx (256 kleuren) — die geeft te donkere kleuren.
static std::string hudTex(const std::string& name) {
    std::string l = lower(name);
    if (l.size() > 4 && l.compare(l.size() - 4, 4, ".pcx") == 0) l = l.substr(0, l.size() - 4) + ".tga";
    return l;
}

static std::vector<float> nums(const std::string& s) {
    std::vector<float> v;
    size_t a = 0;
    while (a <= s.size()) {
        size_t b = s.find(';', a);
        std::string t = s.substr(a, b == std::string::npos ? std::string::npos : b - a);
        if (!t.empty()) v.push_back(std::strtof(t.c_str(), nullptr));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return v;
}

bool Hud::loadElement(const Archive& ar, Renderer& r, const Ini& ovl, const Ini& anim, const std::string& name,
                      const std::string& animOverride) {
    Element e;
    std::string animName = animOverride.empty() ? ovl.get(name, "anim") : animOverride;
    auto p = nums(ovl.get(name, "position"));
    if (p.size() >= 2) { e.x = p[0]; e.y = p[1]; }
    if (p.size() >= 3) e.layer = p[2];
    auto sc = nums(ovl.get(name, "scale"));
    if (!sc.empty()) e.scale = sc[0];
    auto c = nums(ovl.get(name, "rgba"));
    if (c.size() == 4)
        for (int i = 0; i < 4; i++) e.tint[i] = c[i] / 255.f;
    e.anchor = lower(ovl.get(name, "parent")) == "portraits" ? 0 : 1;
    auto parts = splitCsv(anim.get(animName, "0"));
    if (parts.size() < 2) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "HUD: anim %s niet gevonden\n", animName.c_str()); return false; }
    Bytes md; Mesh m;
    if (!ar.read(lower(parts[0]), md) || !parseMesh(md, m)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "HUD: model %s niet gelezen\n", parts[0].c_str()); return false;
    }
    Batch b;
    b.texture = hudTex(parts[1]);
    auto u8 = [](float f) { return (uint8_t)std::clamp(f * 255.f + 0.5f, 0.f, 255.f); };
    for (uint16_t i : m.idx) {
        const auto& v = m.verts[i];
        b.verts.push_back({v.x, v.y, v.z, v.u, v.v, u8(v.r), u8(v.g), u8(v.b), u8(v.a)});  // z: diepte binnen het model
    }
    e.gpu = r.upload(ar, {&b});
    el_[name] = std::move(e);
    return true;
}

bool Hud::load(const Archive& ar, const std::string& dataDir, Renderer& r, std::string& err) {
    Ini ovl, anim;
    if (!ovl.load(dataDir + "/overlay.ini", true)) { err = "overlay.ini niet gelezen"; return false; }
    if (!anim.load(dataDir + "/gen_anim.ini")) { err = "gen_anim.ini niet gelezen"; return false; }
    for (const char* n : {"OVL_SPEED_BACKGROUND", "OVL_SPEED_BODY", "OVL_SPEED_BODY2", "OVL_SPEED_INDICATOR",
                          "OVL_SPEED_CIJFERS", "OVL_SPEED_DAMAGE", "OVL_SPEED_TURBO", "OVL_PLAYER_OUTLINE",
                          "PLAYER_0", "PLAYER_1", "PLAYER_2", "PLAYER_3", "PLAYER_4", "PLAYER_5",
                          "OVL_PLACE_ARROW", "OVL_REPAIR_ICON", "OVL_TURBO_ICON", "OVL_SUNNY_ICON", "OVL_FROZEN_FRAME",
                          "OVL_TURNAROUND_FRAME"})
        loadElement(ar, r, ovl, anim, n);
    if (el_.count("OVL_PLACE_ARROW")) el_["OVL_PLACE_ARROW"].anchor = 0;  // positiebalk boven de portretten
    // Eigen correctie naar videobeelden van het origineel: de iconen staan daar midden in hun wijzertje
    // (overlay.ini zegt 550 resp. 615, de schijven staan op 547 resp. 610).
    if (el_.count("OVL_REPAIR_ICON") && el_.count("OVL_SPEED_DAMAGE")) el_["OVL_REPAIR_ICON"].x = el_["OVL_SPEED_DAMAGE"].x;
    if (el_.count("OVL_TURBO_ICON") && el_.count("OVL_SPEED_TURBO")) el_["OVL_TURBO_ICON"].x = el_["OVL_SPEED_TURBO"].x;
    // sunnies-rollen: posities uit overlay.ini, model uit gen_anim.ini [OVL_SPEED_SUNNIES]
    for (int k = 0; k < 4; k++) {
        auto p = nums(ovl.get("OVL_SPEED_SUN_DIGIT_" + std::to_string(k + 1), "position"));
        if (p.size() >= 2) { drumX_[k] = p[0]; drumY_ = p[1]; }
    }
    {
        auto p = splitCsv(anim.get("OVL_SPEED_SUNNIES", "0"));
        Bytes md;
        if (p.size() >= 1 && ar.read(lower(p[0]), md)) parseMesh(md, sunDrum_);
    }
    // radarbolletjes: gen_anim.ini [RadarItems] 0 = yellow, 1 = red, 2 = blue (s_sfx.pcx)
    for (int k = 0; k < 3; k++) {
        auto p = splitCsv(anim.get("RadarItems", std::to_string(k)));
        if (p.size() >= 2) loadMeshElement(ar, r, "RADAR_" + std::to_string(k), lower(p[0]), p[1]);
    }
    // FONT1: teken = overlay;x;y;w;h (pixels in overlay.pcx)
    auto glyph = [&](const std::string& v, Glyph& g) {
        auto q = nums(v.substr(v.find(';') == std::string::npos ? v.size() : v.find(';') + 1));
        if (q.size() < 4) return false;
        g = {q[0], q[1], q[2], q[3]};
        return true;
    };
    if (auto* s = ovl.section("FONT1"))
        for (auto& [k, v] : *s) {
            Glyph g;
            if (!glyph(v, g)) continue;
            if (k.size() == 1) font_[std::toupper((unsigned char)k[0])] = g;
            else if (k == "space") font_[' '] = g;
            else if (k == "minus") font_['-'] = g;
            else if (k == "div") font_[':'] = g;  // aanname: DIV = dubbele punt (":" staat niet apart in de lijst)
            else if (k == "slash") font_['/'] = g;
        }
    if (auto* s = ovl.section("FONT1_ASCII"))
        for (auto& [k, v] : *s) {
            Glyph g;
            if (glyph(v, g) && !k.empty() && std::isdigit((unsigned char)k[0])) font_[std::atoi(k.c_str())] = g;
        }
    return true;
}

float Hud::sx(float x, int w, int h, int anchor) const {
    float s = h / 480.f;
    if (anchor < 0) return x * s;
    if (anchor > 0) return w - (640.f - x) * s;
    return w * 0.5f + (x - 320.f) * s;
}

void Hud::drawElement(Renderer& r, const Mat4& screen, int w, int h, const Element& e, float x, float y,
                      float angleDeg) const {
    float s = h / 480.f * e.scale;
    float a = angleDeg * 3.14159265f / 180.f, c = std::cos(a), sn = std::sin(a);
    // model: draaien om z (mesh y omhoog), y spiegelen naar scherm, schalen, verplaatsen
    Mat4 m = Mat4::identity();
    m.m[0] = c * s;  m.m[1] = -sn * s;
    m.m[4] = -sn * s; m.m[5] = -c * s;
    m.m[12] = sx(x, w, h, e.anchor); m.m[13] = y * h / 480.f;
    m.m[10] = 1.f; m.m[14] = e.layer;  // diepte = Position-z + model-z (alleen zichtbaar met hudDepth aan)
    r.drawHud(e.gpu, screen * m, e.tint);
}

float Hud::textWidth(const std::string& str, bool fixed) const {
    float fixedW = 0, total = 0;
    if (fixed)
        for (char ch : str) { auto it = font_.find(std::toupper((unsigned char)ch)); if (it != font_.end()) fixedW = std::max(fixedW, it->second.w); }
    for (char ch : str) {
        auto it = font_.find(std::toupper((unsigned char)ch));
        total += it == font_.end() ? 7.f : (fixed ? fixedW : it->second.w) + 1.f;
    }
    return total;
}

void Hud::addRect(float x0, float y0, float x1, float y1, const uint8_t c[4], int w, int h) {
    float ax = sx(x0, w, h, 0), bx = sx(x1, w, h, 0), ay = y0 * h / 480.f, by = y1 * h / 480.f;
    DrawVert q[4] = {{ax, ay, 0, 0, 0, c[0], c[1], c[2], c[3]}, {bx, ay, 0, 0, 0, c[0], c[1], c[2], c[3]},
                     {bx, by, 0, 0, 0, c[0], c[1], c[2], c[3]}, {ax, by, 0, 0, 0, c[0], c[1], c[2], c[3]}};
    for (int k : {0, 1, 2, 0, 2, 3}) rectVerts_.push_back(q[k]);
}

void Hud::addText(const std::string& str, float x, float y, float scale, const uint8_t c[4], bool fixed, int w, int h,
                  int anchor, int align) {
    float s = h / 480.f * scale;
    if (align) x -= textWidth(str, fixed) * scale * (align == 1 ? 0.5f : 1.f);
    float px = sx(x, w, h, anchor), py = y * h / 480.f;
    float fixedW = 0;
    if (fixed)
        for (char ch : str) { auto it = font_.find(std::toupper((unsigned char)ch)); if (it != font_.end()) fixedW = std::max(fixedW, it->second.w); }
    for (char ch : str) {
        auto it = font_.find(std::toupper((unsigned char)ch));
        if (it == font_.end()) { px += 7 * s; continue; }
        const Glyph& g = it->second;
        // halve texel naar binnen: anders bloedt de buurletter mee (C leek een G)
        float u0 = (g.x + 0.5f) / texW_, v0 = (g.y + 0.5f) / texH_, u1 = (g.x + g.w - 0.5f) / texW_, v1 = (g.y + g.h - 0.5f) / texH_;
        float x0 = px, y0 = py, x1 = px + g.w * s, y1 = py + g.h * s;
        DrawVert q[4] = {{x0, y0, 0, u0, v0, c[0], c[1], c[2], c[3]}, {x1, y0, 0, u1, v0, c[0], c[1], c[2], c[3]},
                         {x1, y1, 0, u1, v1, c[0], c[1], c[2], c[3]}, {x0, y1, 0, u0, v1, c[0], c[1], c[2], c[3]}};
        for (int k : {0, 1, 2, 0, 2, 3}) textVerts_.push_back(q[k]);
        px += ((fixed ? fixedW : g.w) + 1) * s;
    }
}

void Hud::draw(Renderer& r, const Archive& ar, int w, int h, const HudState& st) {
    buttonRects.clear();
    Mat4 screen = Mat4::screen((float)w, (float)h);
    r.beginHud();
    if (!st.results.empty()) {
        drawFlag(r, ar, screen, w, h, st.flagTime);
        drawResults(r, ar, screen, w, h, st);
        r.endHud();
        return;
    }
    // Freeze: OVL_FROZEN_FRAME (ovl_brrr.d3d, schermvullend vlak, RGBA 0;200;255; dekking door de code)
    if (st.freezeFlash > 0) {
        auto f = el_.find("OVL_FROZEN_FRAME");
        if (f != el_.end()) {
            Element e = f->second;
            e.anchor = 0;
            e.tint[3] = std::clamp(st.freezeFlash, 0.f, 1.f);
            float sxs = w / (640.f * h / 480.f);  // breedbeeld: vlak in de breedte oprekken
            Element wide = e; wide.scale = std::max(1.f, sxs);
            drawElement(r, screen, w, h, wide, 320, 240);
        }
    }
    // Verkeerde kant op: OVL_TURNAROUND_FRAME (overlay.ini: midden 320;240, schaal 0,5, RGBA 255;255;255;160).
    // Knipperen 0,5 s aan / 0,25 s uit is een aanname.
    if (st.wrongWay && std::fmod(SDL_GetTicks() / 1000.f, 0.75f) < 0.5f) {
        auto f = el_.find("OVL_TURNAROUND_FRAME");
        if (f != el_.end()) { Element e = f->second; e.anchor = 0; drawElement(r, screen, w, h, e, e.x, e.y); }
    }
    drawRadar(r, ar, screen, w, h, st);
    struct Item { const Element* e; float angle; };
    std::vector<Item> items;
    auto add = [&](const char* n, float ang) { auto it = el_.find(n); if (it != el_.end()) items.push_back({&it->second, ang}); };
    // Volgorde = overlay.ini [ELEMENTS] (5..14), met dieptebuffer zoals het origineel (Direct3D z-buffer).
    // Het half doorzichtige glas (BACKGROUND) komt vóór BODY2/DAMAGE/TURBO en schrijft diepte, dus de
    // delen van de wijzertjes achter de snelheidsmeter worden niet getekend.
    add("OVL_SPEED_CIJFERS", 0);
    add("OVL_SUNNY_ICON", 0);
    add("OVL_REPAIR_ICON", 0);
    add("OVL_TURBO_ICON", 0);
    add("OVL_SPEED_BODY", 0);
    add("OVL_SPEED_INDICATOR", -std::min(std::max(st.speedKmh, 0.f) / 200.f, 1.f) * 160.f);
    add("OVL_SPEED_BACKGROUND", 0);
    add("OVL_SPEED_BODY2", 0);
    // schijf (half blauw, half rood/geel) draait met de klok mee: de kleur komt links omhoog
    add("OVL_SPEED_DAMAGE", -std::clamp(st.damage, 0.f, 100.f) / 100.f * 180.f);
    add("OVL_SPEED_TURBO", -std::clamp(st.turbo, 0.f, 100.f) / 100.f * 180.f);
    // Diepte per hoekpunt = Position-z + model-z (de oranje ring van sp_body loopt van z 0 tot 6).
    static const char* only = std::getenv("VR_HUD_ONLY");  // debug: één element
    r.hudDepth(true);
    for (auto& it : items) {
        if (only) { auto f = el_.find(only); if (f == el_.end() || &f->second != it.e) continue; }
        drawElement(r, screen, w, h, *it.e, it.e->x, it.e->y, it.angle);
    }
    r.hudDepth(false);

    drawDrums(r, ar, screen, w, h, st);
    if (auto pa = el_.find("OVL_PLACE_ARROW"); pa != el_.end()) drawElement(r, screen, w, h, pa->second, pa->second.x, pa->second.y);
    // Portretten bovenin: plek k van links = k-de in de stand
    for (size_t k = 0; k < st.standings.size() && k < 5; k++) {
        auto slot = el_.find("PLAYER_" + std::to_string(k));
        auto face = el_.find("PLAYER_" + std::to_string(st.standings[k].portrait));
        if (slot == el_.end() || face == el_.end()) continue;
        drawElement(r, screen, w, h, face->second, slot->second.x, slot->second.y);
        if (st.standings[k].player) {
            auto o = el_.find("OVL_PLAYER_OUTLINE");
            if (o != el_.end()) {
                Element e = o->second;  // kader om het portret van de speler: zelfde verankering als de rij
                e.anchor = slot->second.anchor;
                drawElement(r, screen, w, h, e, slot->second.x, slot->second.y);
            }
        }
    }

    // Tekst (overlay.ini STRING_RACE_TIME e.d.: geel, 0,8×, rechtsboven)
    textVerts_.clear();
    const uint8_t yel[4] = {255, 255, 15, 210};
    char buf[64];
    addText("Ronde Tijd:", 515, 25, 0.8f, yel, false, w, h);
    int ds = (int)(st.lapTime * 10.f);  // origineel: mm:ss:t (tienden)
    std::snprintf(buf, sizeof buf, "%02d:%02d:%d", ds / 600, (ds / 10) % 60, ds % 10);
    addText(buf, 515, 55, 0.8f, yel, false, w, h);
    std::snprintf(buf, sizeof buf, "Ronde %d/%d", st.lap, st.laps);
    addText(buf, 515, 85, 0.8f, yel, false, w, h);
    if (!st.gameText.empty()) {  // STRING_GAME_TEXT: 330;122, geel, gecentreerd
        const uint8_t gy[4] = {255, 255, 15, 255};
        addText(st.gameText, 330, 122 - 12, 1.0f, gy, false, w, h, 0, 1);
    }
    if (!st.banner.empty()) {  // STRING_RACE_OVER: 320;260, 1,5×, geel, gecentreerd
        const uint8_t ry[4] = {255, 255, 15, 255};
        addText(st.banner, 320, 260 - 13, 1.5f, ry, false, w, h, 0, 1);
    }
    if (!st.pauseTitle.empty()) {
        // donkere laag over het hele beeld, daarna kop en regels (geel/wit, gecentreerd)
        std::vector<DrawVert> d;
        uint8_t c[4] = {0, 0, 0, 150};
        DrawVert q[4] = {{0, 0, 0, 0, 0, c[0], c[1], c[2], c[3]}, {(float)w, 0, 0, 0, 0, c[0], c[1], c[2], c[3]},
                         {(float)w, (float)h, 0, 0, 0, c[0], c[1], c[2], c[3]}, {0, (float)h, 0, 0, 0, c[0], c[1], c[2], c[3]}};
        for (int k : {0, 1, 2, 0, 2, 3}) d.push_back(q[k]);
        r.updateDynamic(dim_, ar, "", d);
        const float white[4] = {1, 1, 1, 1};
        r.drawHud({dim_}, screen, white);
        const uint8_t ry[4] = {255, 255, 15, 255}, wt[4] = {255, 255, 255, 255};
        addText(st.pauseTitle, 320, 190, 1.5f, ry, false, w, h, 0, 1);
        float y = 240;
        for (auto& l : st.pauseLines) { addText(l, 320, y, 0.75f, wt, false, w, h, 0, 1); y += 22; }
        if (!st.pauseButtons.empty()) {  // aanraakvakjes: licht gevuld met een dunne rand
            std::vector<DrawVert> bv;
            auto rect = [&](float x0, float y0, float x1, float y1, uint8_t a) {
                DrawVert q[4] = {{x0, y0, 0, 0, 0, 255, 255, 255, a}, {x1, y0, 0, 0, 0, 255, 255, 255, a},
                                 {x1, y1, 0, 0, 0, 255, 255, 255, a}, {x0, y1, 0, 0, 0, 255, 255, 255, a}};
                for (int k : {0, 1, 2, 0, 2, 3}) bv.push_back(q[k]);
            };
            const float pad = 14, gap = 30, bh = 26;
            float total = -gap;
            std::vector<float> bw;
            for (auto& b : st.pauseButtons) { bw.push_back(textWidth(b, false) * 0.75f + 2 * pad); total += bw.back() + gap; }
            float x = 320 - total / 2, top = y + 4;
            for (size_t i = 0; i < st.pauseButtons.size(); i++) {
                float px0 = sx(x, w, h, 0), px1 = sx(x + bw[i], w, h, 0);
                float py0 = top * h / 480.f, py1 = (top + bh) * h / 480.f, t = std::max(1.5f, h / 480.f * 1.2f);
                rect(px0, py0, px1, py1, 45);                                   // vulling
                rect(px0, py0, px1, py0 + t, 170); rect(px0, py1 - t, px1, py1, 170);  // rand
                rect(px0, py0, px0 + t, py1, 170); rect(px1 - t, py0, px1, py1, 170);
                buttonRects.push_back({px0, py0, px1, py1});
                addText(st.pauseButtons[i], x + bw[i] / 2, top + 6, 0.75f, wt, false, w, h, 0, 1);
                x += bw[i] + gap;
            }
            r.updateDynamic(box_, ar, "", bv);
            r.drawHud({box_}, screen, white);
        }
    }
    if (!textVerts_.empty()) {
        r.updateDynamic(text_, ar, "overlay.tga", textVerts_);
        const float white[4] = {1, 1, 1, 1};
        r.drawHud({text_}, screen, white);
    }
    r.endHud();
}

bool Hud::loadMeshElement(const Archive& ar, Renderer& r, const std::string& key, const std::string& mesh,
                          const std::string& tex) {
    Bytes md; Mesh m;
    if (!ar.read(mesh, md) || !parseMesh(md, m)) return false;
    Batch b; b.texture = hudTex(tex);
    auto u8 = [](float f) { return (uint8_t)std::clamp(f * 255.f + 0.5f, 0.f, 255.f); };
    for (uint16_t i : m.idx) {
        const auto& v = m.verts[i];
        b.verts.push_back({v.x, v.y, 0, v.u, v.v, u8(v.r), u8(v.g), u8(v.b), u8(v.a)});
    }
    Element e;
    e.gpu = r.upload(ar, {&b});
    e.anchor = -1;
    el_[key] = std::move(e);
    return true;
}

// ---------------------------------------------------------------- radar
// Origineel (gfx_radr.cpp): bounding box van alle chunks, vierkant gemaakt, schaal = zijde/(128 − 10),
// midden op pixel 64; x naar rechts, noord (spel-z) naar boven. Eén punt per chunk. Het vlak staat
// in 640×480 op (30, 370)–(110, 450) en wordt half doorzichtig getekend (vertexkleur 0x80FFFFFF).
void Hud::setTrack(Renderer& r, const std::vector<Vec3>& pts) {
    if (pts.empty()) return;
    float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
    for (auto& p : pts) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); z0 = std::min(z0, p.z); z1 = std::max(z1, p.z); }
    float side = std::max(x1 - x0, z1 - z0);
    radarCx_ = (x0 + x1) * 0.5f; radarCz_ = (z0 + z1) * 0.5f;
    radarScale_ = side / (128.f - 10.f);
    Image img; img.w = img.h = 128; img.rgba.assign(128 * 128 * 4, 0);
    // puntjes (kleur in het origineel is een paletwaarde): donkergrijs, 5×5 texels zodat het een
    // lijntje van ~3 px op 640×480 wordt — afgestemd op een schermafdruk van het origineel
    for (auto& p : pts) {
        int u = (int)((p.x - radarCx_) / radarScale_ + 64.f), v = (int)((p.z - radarCz_) / radarScale_ + 64.f);
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                int x = u + dx, y = v + dy;
                if (x < 0 || y < 0 || x >= 128 || y >= 128) continue;
                uint8_t* px = &img.rgba[(y * 128 + x) * 4];
                px[0] = px[1] = px[2] = 40; px[3] = 255;
            }
    }
    radarTex_ = r.uploadImage(img);
}

void Hud::drawRadar(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, const HudState& st) {
    if (!radarTex_) return;
    const float X0 = 30, Y0 = 370, S = 80;  // 640×480
    float s = h / 480.f;
    float ax = sx(X0, w, h, -1), ay = Y0 * s, bx = ax + S * s, by = ay + S * s;
    const uint8_t c[4] = {255, 255, 255, 150};  // half doorzichtig
    DrawVert q[4] = {{ax, ay, 0, 0, 0, c[0], c[1], c[2], c[3]}, {bx, ay, 0, 1, 0, c[0], c[1], c[2], c[3]},
                     {bx, by, 0, 1, 1, c[0], c[1], c[2], c[3]}, {ax, by, 0, 0, 1, c[0], c[1], c[2], c[3]}};
    tmpVerts_.clear();
    for (int k : {0, 1, 2, 0, 2, 3}) tmpVerts_.push_back(q[k]);
    r.updateDynamic(radarQuad_, ar, "", tmpVerts_);
    radarQuad_.tex = radarTex_;
    const float white[4] = {1, 1, 1, 1};
    r.drawHud({radarQuad_}, screen, white);
    // bolletjes: eerst tegenstanders, speler bovenop (aanname: ~7 px groot)
    for (int pass = 0; pass < 2; pass++)
        for (auto& d : st.radar) {
            if ((d.kind == 0) != (pass == 1)) continue;
            auto it = el_.find("RADAR_" + std::to_string(std::clamp(d.kind, 0, 2)));
            if (it == el_.end()) continue;
            float u = (d.pos.x - radarCx_) / radarScale_ + 64.f, v = (d.pos.z - radarCz_) / radarScale_ + 64.f;
            Element e = it->second;
            e.scale = 0.5f;  // ~10 px op 640×480, zoals in het origineel
            drawElement(r, screen, w, h, e, X0 + std::clamp(u, 0.f, 128.f) / 128.f * S, Y0 + std::clamp(v, 0.f, 128.f) / 128.f * S);
        }
}

// ---------------------------------------------------------------- finishvlag
// gfx_flag.cpp: 10 stroken × 17 kolommen in camera-ruimte, x = kolom·0,625 − 5, y = rij·0,75 − 3,75,
// z = 5 + sin(golf); golf-index = kolom·0x80 + rij·0x40 + frame·4096/n (sinustabel 4096);
// helderheid = clamp(256 − (sin + 1)·64, 128, 255), alfa 0x64; texture S_SFX.PCX:
// u = kolom/256 + 0,4453, v = 0,046875 − rij·0,0046875 (een ruitjesvlak van 8×6 px).
// Aanname: één golf-periode duurt 2 s (n hangt in het origineel af van de framerate).
void Hud::drawFlag(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, float t) {
    tmpVerts_.clear();
    float phase = t / 2.f * 4096.f;
    auto vert = [&](int col, int row) {
        float x = col * 0.625f - 5.f, y = row * 0.75f - 3.75f;
        float idx = col * 128.f + row * 64.f + phase;
        float sn = std::sin(idx * 6.2831853f / 4096.f);
        float z = 5.f + sn;
        int c = std::clamp(256 - (int)((sn + 1.f) * 64.f), 128, 255);
        float X = w * 0.5f + (x / z) * w * 0.5f, Y = h * 0.5f - (y / z) / 0.75f * h * 0.5f;
        float u = col * 0.0625f * 0.0625f + 0.445313f, v = 0.046875f - row * 0.046875f * 0.1f;
        static const bool dbg = std::getenv("VR_FLAG_OPAQUE") != nullptr;
        return DrawVert{X, Y, 0, u, v, (uint8_t)c, (uint8_t)c, (uint8_t)c, (uint8_t)(dbg ? 255 : 0x64)};
    };
    for (int row = 0; row < 10; row++)
        for (int col = 0; col < 16; col++) {
            DrawVert a = vert(col, row), b = vert(col + 1, row), c2 = vert(col + 1, row + 1), d = vert(col, row + 1);
            for (const DrawVert& v : {a, b, c2, a, c2, d}) tmpVerts_.push_back(v);
        }
    if (!flagTex_) {  // origineel zet voor de vlag de filter op 'nearest' (render state 0x11/0x12 = 1)
        Image img;
        if (loadImage(ar, "s_sfx.tga", img)) flagTex_ = r.uploadImage(img, true);
    }
    r.updateDynamic(flag_, ar, "s_sfx.tga", tmpVerts_);
    if (flagTex_) flag_.tex = flagTex_;
    const float white[4] = {1, 1, 1, 1};
    r.drawHud({flag_}, screen, white);
}

// ---------------------------------------------------------------- uitslag (naar het origineel)
// Kolom portretten links (winnaar groter), rechts de tijden: winnaar mm:ss:t, anderen +verschil,
// nog onderweg --:--:-. Positie en maten afgemeten van een schermafdruk van het origineel (640×480).
void Hud::drawResults(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, const HudState& st) {
    textVerts_.clear();
    const uint8_t wit[4] = {255, 255, 255, 255};
    auto fmt = [](float t) {
        int ds = std::max(0, (int)(t * 10.f));
        char b[32]; std::snprintf(b, sizeof b, "%02d:%02d:%d", ds / 600, (ds / 10) % 60, ds % 10);
        return std::string(b);
    };
    float best = 0;
    for (auto& row : st.results) if (row.finished) { best = row.time; break; }
    for (size_t k = 0; k < st.results.size() && k < 5; k++) {
        const auto& row = st.results[k];
        float y = 120.f + k * 72.f;
        auto face = el_.find("PLAYER_" + std::to_string(row.portrait));
        if (face != el_.end()) {
            Element e = face->second;
            e.anchor = 0; e.scale = k == 0 ? 1.23f : 0.93f;
            drawElement(r, screen, w, h, e, 193, y);
            if (row.player) {
                auto o = el_.find("OVL_PLAYER_OUTLINE");
                if (o != el_.end()) { Element oe = o->second; oe.anchor = 0; oe.scale = e.scale * 0.92f; drawElement(r, screen, w, h, oe, 193, y); }
            }
        }
        std::string txt = !row.finished ? "--:--:-" : k == 0 ? fmt(row.time) : "+" + fmt(row.time - best);
        addText(txt, k == 0 || !row.finished ? 353 : 346, y - 12, 1.1f, wit, false, w, h, 0, 0);
    }
    if (!st.hint.empty()) addText(st.hint, 320, 452, 0.6f, wit, false, w, h, 0, 1);
    r.updateDynamic(text_, ar, "overlay.tga", textVerts_);
    const float white[4] = {1, 1, 1, 1};
    r.drawHud({text_}, screen, white);
}

// ---------------------------------------------------------------- sunnies-rollen
// Vier rollen (duizendtallen … eenheden). Elke rol draait naar −36°·cijfer en rolt er vloeiend
// heen (aanname: ~360°/s, altijd vooruit zoals een kilometerteller). Alleen de vlakken die naar
// de kijker wijzen (z < 0 na draaien) worden getekend, orthografisch.
void Hud::drawDrums(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, const HudState& st) {
    if (sunDrum_.verts.empty()) return;
    int val = std::clamp(st.sunnies, 0, 9999);
    int digits[4] = {val / 1000 % 10, val / 100 % 10, val / 10 % 10, val % 10};
    tmpVerts_.clear();
    float s = h / 480.f;
    for (int k = 0; k < 4; k++) {
        float target = 36.f * digits[k];
        float diff = std::fmod(target - drumAngle_[k] + 360.f, 360.f);  // vooruit rollen
        float step = std::min(diff, 360.f * st.dt);
        drumAngle_[k] = std::fmod(drumAngle_[k] + step, 360.f);
        float a = -drumAngle_[k] * 3.14159265f / 180.f, ca = std::cos(a), sa = std::sin(a);
        float ox = sx(drumX_[k], w, h, 1), oy = drumY_ * s;
        auto tr = [&](const Mesh::V& v, float& z) {
            float y = v.y * ca - v.z * sa; z = v.y * sa + v.z * ca;
            return DrawVert{ox + v.x * s, oy - y * s, 0, v.u, v.v, 255, 255, 255, 255};
        };
        for (size_t i = 0; i + 2 < sunDrum_.idx.size(); i += 3) {
            float z0, z1, z2;
            DrawVert a0 = tr(sunDrum_.verts[sunDrum_.idx[i]], z0), a1 = tr(sunDrum_.verts[sunDrum_.idx[i + 1]], z1),
                     a2 = tr(sunDrum_.verts[sunDrum_.idx[i + 2]], z2);
            if (z0 + z1 + z2 >= 0) continue;  // achterkant
            tmpVerts_.push_back(a0); tmpVerts_.push_back(a1); tmpVerts_.push_back(a2);
        }
    }
    r.updateDynamic(drums_, ar, "overlay.tga", tmpVerts_);
    const float white[4] = {1, 1, 1, 1};
    // alleen de middelste rij is zichtbaar (venster in de meter, ~15 px hoog op 480)
    int x0 = (int)(sx(drumX_[0], w, h, 1) - 9 * s), x1 = (int)(sx(drumX_[3], w, h, 1) + 9 * s);
    int yTop = (int)((drumY_ - 7.5f) * s), yBot = (int)((drumY_ + 7.5f) * s);
    r.scissor(x0, h - yBot, x1 - x0, yBot - yTop);
    r.drawHud({drums_}, screen, white);
    r.scissor(0, 0, 0, 0);
}
