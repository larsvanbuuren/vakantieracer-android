// Effecten in de race: vonken bij botsingen en rook/stof onder de banden.
// Origineel (Par_Main.cpp, par_spark.cpp, gfx_skid.cpp): vonken worden als lijnstukjes getekend (vorige →
// huidige positie, kleur rood → geel, FUN_004492d0 DrawPrimitive lijnen); stof = par_dirt (p_earth*.d3d),
// brokstukken = Par_CarParts (Par_Damage P_DMG0..7.d3d), remsporen = gfx_skid.cpp (zie skid()).
// Engine (eigen uitwerking): vonken als gloeiende streepjes (optellend), rook/stof als ronde wolkjes die
// groeien, iets stijgen en vervagen. Hoeveelheden, levensduur en kleuren zijn aannames.
#pragma once
#include <vector>

#include "gfx.h"
#include "assets.h"
#include "mathx.h"

class Effects {
public:
    // pos/vel in wereldeenheden (1 m = 10), vel per seconde
    void sparks(const Vec3& pos, float impulse, const Vec3& carVel);
    void puff(const Vec3& pos, const Vec3& vel, bool dirt);
    // bandenrook origineel (gfx_wolk.cpp): klein, blauwwit, optellend; vel = 0,6 × autosnelheid
    void tireSmoke(const Vec3& pos, const Vec3& vel);
    void update(float dt);
    void draw(Renderer& r, const Archive& ar, const Vec3& camPos, const Vec3& camRight, const Vec3& camUp);
    void clear() { parts_.clear(); strips_.clear(); debris_.clear(); skidPrev_ = 0; }

    // Remsporen (gfx_skid.cpp): alleen de speler, één spoor per achterwiel. intensity = |vLat|·0,5 (0..10),
    // 10 bij handrem. > 3: spoor beginnen of verlengen. wl/wr = wielpunten op de grond, right = zijwaarts.
    void skid(int intensity, const Vec3& wl, const Vec3& wr, const Vec3& right, float dt);
    // Losse onderdelen (Par_CarParts): bij schade aan de speler. pos = auto, vel = autosnelheid (eenheden/s)
    void carParts(const Vec3& pos, const Vec3& vel, float groundY);
    bool loadParts(const Archive& ar);
    // Kranten (Par_Paper.cpp / gen_anim.ini [par_paper] p_paper1..4): pos = doos, carVel = snelheid van de auto
    void papers(const Vec3& pos, const Vec3& carVel, int count, int kind = 0);  // 0 kranten, 1 vogels, 2 blaadjes, 3 water, 4 modder

private:
    struct P { Vec3 pos, prev, vel; float age = 0, life = 1, size = 1; uint8_t col[3] = {255, 255, 255}; bool spark = false, glow = false; };
    std::vector<P> parts_;
    struct SkidPt { Vec3 a[2], b[2]; float op, tAdd; };  // per wiel: linker- en rechterrand
    struct Strip { std::vector<SkidPt> pts; float age = 0; };
    std::vector<Strip> strips_;
    int skidPrev_ = 0, curStrip_ = -1;
    float skidTick_ = 0;
    struct Debris { int model; Vec3 pos, vel, axis; float ang, spin, age = 0, life, groundY; bool paper = false; float phase = 0; int fly = 0; };
    std::vector<Debris> debris_;
    std::vector<Mesh> partMeshes_, paperMeshes_, birdMeshes_, leafMeshes_, waterMeshes_, mudMeshes_;
    bool partsTried_ = false;
    Renderer::GpuBatch skidG_, debrisG_;
    Renderer::GpuBatch sparkG_, smokeG_, glowG_;
    GLuint whiteTex_ = 0, puffTex_ = 0;
    unsigned rng_ = 12345;
    float rnd();
};
