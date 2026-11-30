// Rijfysica van de spelersauto, nagebouwd uit spel.dat (zie NOTITIES.md, "Fysica-code").
//
// Per stap (FUN_00419360):
//   - snelheid >= 10 m/s: bandenmodel met slip-hoeken voor/achter (FUN_00418cb0/00418980/00418ac0)
//   - lager: eenvoudig stuurmodel met demping (FUN_00418800)
//   - lengterichting: motor·overbrenging·gas − rem + rol- en luchtweerstand (FUN_00419010/00418d90/00418e80)
//   - automaat (FUN_00419190), achteruit max 15 m/s
//   - integratie (FUN_004749e0): positie in eenheden = m × 10, snelheid draait mee met de auto
// Invoer zoals het origineel: gas/rem 0..100, sturen −100..100.
//
// AANNAMES (nog niet uit de code): traagheid gebruikt afmetingen van het automodel;
// wiel-op-de-grond-controle, ondergrond-afhankelijke weerstand en turbo ontbreken;
// hoogte volgen en botsen met vangrails zijn eigen code.
#pragma once
#include <string>

#include "mathx.h"

struct PhysParams {
    float mass = 800, shareFront = 0.5f, shareRear = 0.5f, wheelRadius = 0.27f;
    float distFront = 1.25f, distRear = 1.25f, frontArea = 1.8f, maxSteer = 0.3f, maxBrake = 1e4f;
    float engA = -2.2e-5f, engB = 0.17f, engC = 0, maxRpm = 5800, friction = 0.035f;
    float gears[6] = {6.8f, 5.7f, 4.3f, 3.6f, 3.1f, 2.2f};
    float tireF[3] = {30, 8, 4}, tireR[3] = {40, 4, 8};  // A (steilheid), B, C
    float inertia = 1500;
    int gearCount = 5;   // 6 met de versnellingsbak-upgrade
};
// Lees auto `index` uit PHYS{league}.DAT. Upgrade-niveaus 0..2 (garage-tune-ups in het menu): motor
// (engA/B/C[3]), banden (A/B/C[3] per as), versnellingsbak (gears[3][6]; niveau ≥ 1 = 6 versnellingen),
// remmen (×1, ×1,2, ×1,5 zoals FUN_00418d90 met de rem-upgrade).
bool loadPhys(const std::string& dataDir, int league, int index, PhysParams& p, int motor = 0, int tires = 0,
              int gearbox = 0, int brakes = 0);

// 0..1, 0..1, −1 (links)..1 (rechts). turbo: FUN_00417b50 zet gas op 100, FUN_00418d90 telt 4000 N op.
// boost: extra versnelling vooruit (m/s²), voor de fast-forward-bonus (eigen invulling).
struct CarInput { float throttle = 0, brake = 0, steer = 0; bool turbo = false; float boost = 0; bool handbrake = false; };
struct PhysParams;
// Test: rechtuit op vlak wegdek met vol gas (lengteformules van stepCar): tijd 0–100 km/u en topsnelheid (km/u).
void straightLineTest(const PhysParams& p, bool turbo, float& t100, float& topKmh);

struct CarState {
    Vec3 pos;            // wereld-eenheden (1 m = 10 eenheden), render-assenstelsel
    float yaw = 0;       // = koers in het spel; 0 = kijkt naar −z (render)
    float vLat = 0;      // lokale dwarssnelheid (m/s, + = rechts)
    float vLong = 0;     // lokale snelheid vooruit (m/s)
    float yawRate = 0;   // rad/s (koers verandert met + yawRate)
    float speed = 0;     // = vLong, voor HUD/autopiloot
    float rpm = 800;
    int gear = 1;
    Vec3 up{0, 1, 0};
    float impact = 0;    // inslagsnelheid tegen een vangrail in de laatste stap (m/s), voor geluid
    bool objHit = false; // in de laatste stap tegen een vast object gebotst (test/statistiek)
    // Verticaal (eigen model, zie integrate in car.cpp): snelheid omhoog in m/s; in de lucht werken
    // geen banden-/motorkrachten (origineel FUN_00419360: alleen met ≥ 2 wielen op de grond).
    float vY = 0;
    bool airborne = false;
    float airTime = 0;     // duur van de huidige sprong (s)
    float landImpact = 0;  // neerwaartse snelheid bij landen in de laatste stap (m/s), anders 0
    float gap = 0;         // hoogte boven het wegdek (m)
    // Grip: op de grond, of zo dicht erboven dat de uitgeveerde wielen het wegdek nog raken
    // (aanname: 0,3 m veerweg; origineel telt wielen op de grond, FUN_0041c960).
    bool traction() const { return !airborne || gap < 0.3f; }
    // Stampen en kantelen (rad, rad/s; zie updateTilt in car.cpp). Origineel: object +0x74/+0x7c
    // (hoeken) en +0xbc/+0xc4 (draaisnelheden), FUN_00416a00/b10. `up` = getekende bovenkant.
    Vec3 groundUp{0, 1, 0};     // afgevlakte normaal van het wegdek (op de grond) / bij loskomen
    float pitch = 0, roll = 0;  // + pitch = neus omhoog, + roll = naar rechts over
    float pitchRate = 0, rollRate = 0;
    float gPitch = 0, gRoll = 0, gPitchRate = 0, gRollRate = 0;  // kanteling van het wegdek en verandering
    Vec3 forward() const;
};

class World;
void stepCar(CarState& s, const CarInput& in, const PhysParams& p, const World& w, float dt,
             float halfLength, float halfWidth);

constexpr float kMetersPerUnit = 0.1f;  // integrator FUN_004749e0: positie += v·dt·10

// ---------------------------------------------------------------------------------------------
// Rijmodel van de AI-tegenstanders, nagebouwd uit spel.dat (eenvoudiger dan de spelersfysica):
//   - lengte (FUN_00417e70/FUN_004169a0): v += ((1 − v/vmax[g])·accel[g]·gas − |rem|·rem)·dt,
//     versnelling g = eerste met v < vmax[g]·schakel_omhoog (anders 6e); achteruit max 13,3 m/s
//   - sturen (FUN_00418150): draaisnelheid gedempt (10/s), dwarssnelheid gedempt (5/s en ×0,8 per
//     frame); stuurimpuls dθ = 2π/4096·dt·(s·stuursnelheid + 50·v·sin(s·0,5°)) maal
//     g = max(2,5; 10 − 0,15|v|); onder 2 m/s loopt de stuursnelheid op met sin(π v/4)
//   - integratie: dezelfde objectintegrator als de speler (FUN_004749e0)
// Waarden uit CARS{league}.DAT (stride 0x7c): accel[6] +0x18, vmax[6] +0x48, schakel_omhoog +0x60,
// rem +0x6c, wrijving +0x70, stuursnelheid +0x78. Gevuld voor auto 0..4 (+6), niet voor de Ferrari.
struct AiCarParams {
    float accel[6] = {}, vmax[6] = {}, shiftUp = 0.8f, brake = -0.5f, friction = 0, steerSpeed = 5;
    bool valid = false;
};
bool loadAiCar(const std::string& dataDir, int league, int index, AiCarParams& p);
struct AiInput { float gas = 0, brake = 0, steer = 0; };  // 0..100, 0..100, −100..100 (+ = links)
struct AiCarExtra { bool held = false; };                // racer +0xac: stilgezet met rem
// Stuurwaarde zoals FUN_00417d70/FUN_00401150 voor een doelpunt (render-coördinaten).
float aiSteerTowards(const CarState& s, const Vec3& target);
// Koersverschil naar het doel in 4096-stappen (FUN_00417d70), + = doel ligt links.
int aiHeadingError(const CarState& s, const Vec3& target);
void stepAiCar(CarState& s, AiCarExtra& x, const AiInput& in, const AiCarParams& p, const World& w, float dt,
               float halfWidth);
