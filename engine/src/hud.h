// HUD zoals het origineel (overlay.ini + gen_anim.ini, Ovl_Dashboard.cpp / Ovl_Portraits.cpp).
//
// Elk element is een plat .d3d-model in pixels rond de oorsprong (y omhoog), getextureerd met
// overlay.pcx, met vertexkleur + alfa. overlay.ini geeft per element "Position = x;y;laag" in een
// 640×480-scherm (y omlaag), optioneel Scale en RGBA. Tekst: FONT1 = rechthoeken in overlay.pcx.
//
// Snelheidsmeter (FUN_0046c100): naald draait min(km/u / 200, 1) × 160° om z; schade- en
// turbometer (FUN_0046c170/1d0): waarde/100 × 180°.
//
// AANNAMES: draairichting van de naald en welke elementen tijdens de race zichtbaar zijn
// (overlay.ini zet ze op Visible=false; de code zet ze aan); portretten bovenin in volgorde van
// de stand; schermindeling 4:3 → breedbeeld: per groep verankerd (portretten midden, meter en
// teksten rechts), uniforme schaal.
#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

#include "assets.h"
#include "gfx.h"

struct HudRacer { int portrait; bool player; };  // in volgorde van de stand

struct HudState {
    float speedKmh = 0, damage = 0, turbo = 0;
    int position = 1, racers = 1;
    int lap = 1, laps = 1;
    float lapTime = 0;
    std::vector<HudRacer> standings;
    int sunnies = 0;                  // teller onder de meter (OVL_SPEED_SUN_DIGIT_1..4, rollen)
    std::string gameText;             // STRING_GAME_TEXT (330;122, geel), bv. "+1 Sunny"
    float dt = 0;                     // frametijd (voor het meedraaien van de rollen)
    float freezeFlash = 0;            // 0..1: dekking van OVL_FROZEN_FRAME (lichtblauw scherm bij freeze)
    bool wrongWay = false;            // OVL_TURNAROUND_FRAME (ovl_wrwy.d3d) tonen
    // Radar (minikaart linksonder): auto's; kind 0 = speler (geel), 1 = tegenstander (rood), 2 = politie (blauw)
    struct RadarDot { Vec3 pos; int kind; };
    std::vector<RadarDot> radar;
    // Einde race: grote tekst (bv. "RACE OVER", overlay.ini STRING_RACE_OVER)
    std::string banner;
    // Finishscherm (gfx_flag.cpp + portretten): niet leeg → golvende vlag + uitslag i.p.v. de gewone HUD
    struct ResultRow { int portrait; float time; bool finished, player; };
    std::vector<ResultRow> results;   // op volgorde van binnenkomst, daarna wie nog rijdt
    float flagTime = 0;               // voor de golf
    std::string hint;                 // regel onderaan (bv. "A: opnieuw")
    // Pauze (language.ini 24 PAUZE, 25/26 "druk op een toets…", 28/29 "weet je zeker… (J/N)"):
    // beeld donkerder, kop + regels in het midden
    std::string pauseTitle;
    std::vector<std::string> pauseLines;
    // Aanraakvakjes onder de pauzeregels (eigen toevoeging, alleen met aanraakknoppen): naast elkaar, gecentreerd;
    // hun plek in pixels komt na het tekenen in Hud::buttonRects (x0, y0, x1, y1)
    std::vector<std::string> pauseButtons;
};

class Hud {
public:
    bool load(const Archive& ar, const std::string& dataDir, Renderer& r, std::string& err);
    // Radarkaart (gfx_radr.cpp FUN_0042e820/0042ec90): punt per chunk in een 128×128-texture
    void setTrack(Renderer& r, const std::vector<Vec3>& chunkCenters);
    void draw(Renderer& r, const Archive& ar, int w, int h, const HudState& st);
    std::vector<std::array<float, 4>> buttonRects;  // HudState::pauseButtons, in pixels (na draw)

private:
    struct Element {
        std::vector<Renderer::GpuBatch> gpu;
        float x = 0, y = 0, layer = 0, scale = 1;
        int anchor = 0;  // −1 links, 0 midden, 1 rechts (per groep: Portraits midden, Speed rechts)
        float tint[4] = {1, 1, 1, 1};
    };
    struct Glyph { float x, y, w, h; };
    std::map<std::string, Element> el_;
    std::map<int, Glyph> font_;  // teken → rechthoek in overlay.pcx (pixels)
    float texW_ = 256, texH_ = 256;
    Renderer::GpuBatch text_;
    std::vector<DrawVert> textVerts_;

    bool loadElement(const Archive& ar, Renderer& r, const Ini& ovl, const Ini& anim, const std::string& name,
                     const std::string& animOverride = "");
    void drawElement(Renderer& r, const Mat4& screen, int w, int h, const Element& e, float x, float y,
                     float angleDeg = 0) const;
    // tekst in 640×480-coördinaten (linksboven), schaal t.o.v. het origineel;
    // anchor −1/0/1 = links/midden/rechts verankerd, align 0/1/2 = links/midden/rechts uitgelijnd
    void addText(const std::string& s, float x, float y, float scale, const uint8_t rgba[4], bool fixed, int w, int h,
                 int anchor = 1, int align = 0);
    float textWidth(const std::string& s, bool fixed) const;  // in overlay-pixels (schaal 1)
    void addRect(float x0, float y0, float x1, float y1, const uint8_t rgba[4], int w, int h);  // midden-verankerd
    Renderer::GpuBatch rects_;
    std::vector<DrawVert> rectVerts_;
    Renderer::GpuBatch box_;
    Renderer::GpuBatch dim_;          // donkere laag bij pauze
    float sx(float x, int w, int h, int anchor) const;
    void drawResults(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, const HudState& st);
    void drawRadar(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, const HudState& st);
    void drawFlag(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, float t);
    bool loadMeshElement(const Archive& ar, Renderer& r, const std::string& key, const std::string& mesh,
                         const std::string& tex);
    GLuint radarTex_ = 0, flagTex_ = 0;
    // Sunnies-rollen: sp_sun1.d3d = rol met 10 vlakken om de x-as; cijfer d staat op −90° + 36°·d
    Mesh sunDrum_;
    float drumAngle_[4] = {0, 0, 0, 0};   // huidige draaiing (graden) per rol
    float drumX_[4] = {557.5f, 572.5f, 587.5f, 602.5f}, drumY_ = 449;
    Renderer::GpuBatch drums_;
    void drawDrums(Renderer& r, const Archive& ar, const Mat4& screen, int w, int h, const HudState& st);
    float radarCx_ = 0, radarCz_ = 0, radarScale_ = 1;   // wereld → radarpixels (128)
    Renderer::GpuBatch radarQuad_, flag_;
    std::vector<DrawVert> tmpVerts_;  // 640-x → scherm-x (verankerd)
};
