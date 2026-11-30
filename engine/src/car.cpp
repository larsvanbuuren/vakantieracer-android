#include "car.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>

#include "assets.h"
#include "world.h"

// Constanten uit spel.dat
static const float kRpmRatios[7] = {8.7f, 4.9f, 3.7f, 2.5f, 2.0f, 1.6f, 1.6f};  // 0x4f37b4 (toerental)
static const float kFinalDrive = 3.07f, kRpmFactor = 0.666f, kIdleRpm = 800.f, kReverseRpm = 4000.f;
static const float kEngineScale = 0.0307f;   // FUN_00418d90
static const float kAirDrag = 0.456f, kRollV2 = 2.8f, kG = 9.8f;  // FUN_00418e80
static const float kTireScale = 0.25f;       // FUN_00418ac0
static const float kSteerScale = 0.01f;      // sturen −100..100 → fractie van max_stuurhoek
static const float kFullModelV2 = 100.f;     // v² vanaf waar het bandenmodel geldt (FUN_00419360)
static const float kSlowSteerV2 = 5.f, kSlowSteerFactor = 0.2f;
static const float kLowYawDamp = 3.f, kLowSteer = 0.05f, kLowLatDamp = 4.f;  // FUN_00418800
static const float kMaxReverse = -15.f;
static const float kRestitution = 0.05f;     // botsingscoëfficiënt spelersauto (FUN_00419900 → FUN_00473370)

bool loadPhys(const std::string& dataDir, int league, int index, PhysParams& p, int motor, int tires, int gearbox,
              int brakes) {
    motor = std::clamp(motor, 0, 2); tires = std::clamp(tires, 0, 2); gearbox = std::clamp(gearbox, 0, 2);
    Bytes d;
    if (!readFile(dataDir + "/Phys" + std::to_string(league) + ".dat", d) || d.size() < (index + 1) * 240u)
        return false;
    auto f = [&](int off) { float v; std::memcpy(&v, d.data() + index * 240 + off, 4); return v; };
    p.mass = f(0x00); p.shareFront = f(0x04); p.shareRear = f(0x08); p.wheelRadius = f(0x0c);
    p.distFront = f(0x10); p.distRear = f(0x14); p.frontArea = f(0x18); p.maxSteer = f(0x1c);
    p.maxBrake = f(0x20) * (brakes >= 2 ? 1.5f : brakes == 1 ? 1.2f : 1.f);
    p.engA = f(0x24 + motor * 4); p.engB = f(0x30 + motor * 4); p.engC = f(0x3c + motor * 4);
    for (int g = 0; g < 6; g++) p.gears[g] = f(0x48 + gearbox * 24 + g * 4);
    p.gearCount = gearbox > 0 ? 6 : 5;
    p.maxRpm = f(0x90);
    int t = tires * 4;
    p.tireR[0] = f(0x9c + t); p.tireR[1] = f(0xa8 + t); p.tireR[2] = f(0xb4 + t);   // achter (wiel 2/3)
    p.tireF[0] = f(0xc0 + t); p.tireF[1] = f(0xcc + t); p.tireF[2] = f(0xd8 + t);   // voor (wiel 0/1)
    p.friction = f(0xe4);
    return true;
}

Vec3 CarState::forward() const { return {-std::sin(yaw), 0, -std::cos(yaw)}; }

// FUN_00418ac0: zijkracht van één as
static float tireForce(const float t[3], float slip, float steerAngle, float load) {
    return std::cos(steerAngle) * (t[0] * slip + std::sin(t[2] * slip) * t[1]) * load * kTireScale;
}

// ---- Stampen en kantelen (eigen model op basis van het origineel) ----
// Origineel FUN_00416a00/b10 (AI, cosmetisch): per hoek ω += dt·(−3ω − 3θ), θ += dt·ω, plus elke
// frame een willekeurig zetje ±dt·v·4 (koers-eenheden, 4096/omw.). Hoe het origineel kantelt bij
// loskomen is onbekend; aanname: de auto neemt de draaiing van het wegdek mee (schansrand → neus
// omlaag, scheef wegdek → rollen), plus dwarsglijden/sturen en een willekeurig zetje; in de lucht
// draait hij vrij door, na het landen veert hij terug op zijn wielen.
static const float kStep = 6.2831853f / 4096.f;

static float frand() { return (float)std::rand() / (float)RAND_MAX * 2.f - 1.f; }  // −1..1

// getekende bovenkant: basis (wegdek of moment van loskomen) gedraaid over stamp- en kantelhoek
static Vec3 tiltedUp(const Vec3& base, const Vec3& fwd, float pitch, float roll) {
    Vec3 fb = normalize(fwd - base * dot(fwd, base));
    Vec3 rb = cross(fb, base);                                   // zijas
    Vec3 u1 = base * std::cos(pitch) - fb * std::sin(pitch);     // neus omhoog → bovenkant naar achter
    return normalize(u1 * std::cos(roll) + rb * std::sin(roll));
}

// bij landen: huidige stand uitdrukken t.o.v. het nieuwe wegdek (geen sprong in het beeld)
static void landOnto(CarState& s, const Vec3& n) {
    Vec3 f = s.forward();
    Vec3 cur = tiltedUp(s.groundUp, f, s.pitch, s.roll);
    s.groundUp = n;
    Vec3 fb = normalize(f - n * dot(f, n)), rb = cross(fb, n);
    s.pitch = std::asin(std::clamp(-dot(cur, fb), -1.f, 1.f));
    s.roll = std::asin(std::clamp(dot(cur, rb), -1.f, 1.f));
    // de lage kant raakt eerst: draaiing grotendeels weg, iets terugveren
    s.pitchRate *= -0.25f; s.rollRate *= -0.25f;
}

static void updateTilt(CarState& s, bool wasAirborne, float dt) {
    Vec3 f = s.forward();
    float v = std::fabs(s.vLong);
    if (!s.airborne) {
        // kanteling van het wegdek t.o.v. de auto meten (voor het moment van loskomen)
        Vec3 fb = normalize(f - Vec3(0, 1, 0) * f.y), rb{-fb.z, 0, fb.x};
        float gp = std::asin(std::clamp(-dot(s.groundUp, fb), -1.f, 1.f));  // + = wegdek loopt op
        float gr = std::asin(std::clamp(dot(s.groundUp, rb), -1.f, 1.f));
        float a = std::min(1.f, dt * 15.f);
        s.gPitchRate += ((gp - s.gPitch) / std::max(dt, 1e-4f) - s.gPitchRate) * a;
        s.gRollRate += ((gr - s.gRoll) / std::max(dt, 1e-4f) - s.gRollRate) * a;
        s.gPitch = gp; s.gRoll = gr;
        // veer terug naar het wegdek; zachter dan echte vering zodat een scheve landing zichtbaar
        // naveert (origineel cosmetisch: 3/3, dat is te traag na een sprong)
        const float k = 30.f, c = 7.f;
        s.pitchRate += dt * (-c * s.pitchRate - k * s.pitch);
        s.rollRate += dt * (-c * s.rollRate - k * s.roll);
        // origineel: willekeurig zetje ±dt·v·4 stappen per frame
        float jit = dt * v * 4.f * kStep;
        s.pitchRate += (frand() < 0 ? -jit : jit);
        s.rollRate += (frand() < 0 ? -jit : jit);
    } else {
        if (!wasAirborne && s.airTime <= dt * 1.5f) {
            // loskomen: draaiing van het wegdek meenemen (op de schansrand draait de neus omlaag),
            // plus dwarsglijden/sturen en wat toeval — sterker naarmate hij harder gaat
            float sp = std::min(1.f, v / 30.f);
            s.pitchRate += s.gPitchRate * 0.8f - (0.25f + 0.25f * frand()) * sp;
            s.rollRate += s.gRollRate * 0.8f + s.vLat * 0.12f - s.yawRate * v * 0.02f + 0.6f * frand() * sp;
        }
        s.pitchRate *= 1.f - 0.15f * dt;  // luchtweerstand (aanname)
        s.rollRate *= 1.f - 0.15f * dt;
    }
    s.pitch = std::clamp(s.pitch + s.pitchRate * dt, -1.1f, 1.1f);
    s.roll = std::clamp(s.roll + s.rollRate * dt, -1.1f, 1.1f);
    s.up = tiltedUp(s.groundUp, f, s.pitch, s.roll);
}

// Integratie (FUN_004749e0, obj_main.cpp) + eigen botsing met vangrails en hoogte volgen.
// Krachten in N (snelheid += F/m·dt), koppel in N·m; positie += R(koers)·(vLat, vLong)·dt·10.
static void integrate(CarState& s, float fLat, float fLong, float torque, float mass, float inertia,
                      bool coasting, const World& w, float dt, float halfWidth) {
    s.impact = 0;
    s.objHit = false;
    // --- integratie (FUN_004749e0) ---
    float dYaw = s.yawRate * dt;
    Vec3 f = s.forward();
    Vec3 right{-f.z, 0, f.x};  // render: rechts van de rijrichting
    Vec3 move = (f * s.vLong + right * s.vLat) * (dt / kMetersPerUnit);
    s.yaw += dYaw;
    float c = std::cos(-dYaw), sn = std::sin(-dYaw);  // snelheid draait mee (tegengesteld)
    float vl = c * s.vLat - sn * s.vLong, vf = sn * s.vLat + c * s.vLong;
    s.vLat = vl + fLat / mass * dt;
    s.vLong = vf + fLong / mass * dt;
    s.yawRate += torque / inertia * dt;
    if (coasting && std::fabs(s.vLong) < 0.05f) s.vLong = 0;
    s.speed = s.vLong;

    // --- botsing met vangrails (eigen code): snelheid de rail in weg, terugkaatsing 0,05 ---
    float nx = s.pos.x + move.x, nz = s.pos.z + move.z;
    Vec3 wall;
    if (w.collideRails(nx, nz, halfWidth * 1.1f, s.pos.y, wall)) {
        Vec3 vw = f * s.vLong + right * s.vLat;
        float into = dot(vw, wall);
        if (into < 0) {
            s.impact = -into;
            vw = vw - wall * ((1.f + kRestitution) * into);
            s.vLong = dot(vw, f);
            s.vLat = dot(vw, right);
            s.yawRate *= 0.5f;
        }
    }
    // --- botsing met vaste objecten (.omp type 5/9/10/14/15/17), zelfde afhandeling ---
    if (w.collideObstacles(nx, nz, halfWidth * 1.1f, s.pos.y, wall)) {
        Vec3 vw = f * s.vLong + right * s.vLat;
        float into = dot(vw, wall);
        if (into < 0) {
            s.impact = std::max(s.impact, -into);
            s.objHit = -into > 1.f;
            vw = vw - wall * ((1.f + kRestitution) * into);
            s.vLong = dot(vw, f);
            s.vLat = dot(vw, right);
            s.yawRate *= 0.5f;
        }
    }
    // --- hoogte: wegdek volgen of vliegen (eigen model) ---
    // Op de grond volgt de auto het wegdek en onthoudt hij de verticale snelheid daarvan. Valt de
    // grond sneller weg dan de zwaartekracht hem kan laten volgen (rand van een schans, heuveltop
    // bij hoge snelheid), dan komt hij los. Zwaartekracht 10 m/s² zoals losse objecten in het
    // origineel (FUN_0041ab70: −100 eenheden/s²). Landen: neerwaartse snelheid weg, kleine
    // terugvering (origineel bij losse objecten ×0,5; een auto met vering veert minder: 0,15).
    s.landImpact = 0;
    float gy; Vec3 n;
    bool ground = w.groundHeight(nx, nz, s.pos.y + 30.f, gy, &n);
    if (!ground) {  // geen wegdek onder de auto gevonden: hoogte houden (zoals voorheen)
        s.pos = {nx, s.pos.y, nz};
        bool was = s.airborne;
        s.airborne = false; s.vY = 0;
        updateTilt(s, was, dt);
        return;
    }
    float y = s.pos.y;
    bool wasAirborne = s.airborne;
    // verticale snelheid die het wegdek de auto geeft: uit de helling (normaal), niet uit
    // hoogteverschillen per stap, zodat een stoeprand of driehoeksnaad geen lancering geeft
    Vec3 hv3 = f * s.vLong + right * s.vLat;                            // horizontale snelheid (m/s)
    float vgr = n.y > 0.2f ? -(n.x * hv3.x + n.z * hv3.z) / n.y : 0.f;
    vgr = std::clamp(vgr, -40.f, 30.f);
    // Steile flanken (bergwanden langs de weg, ~30° en steiler) geven geen omhoog-snelheid: in het origineel
    // (FUN_00416d50, voor speler en AI) volgt de hoogte het wegdek als gedempte veer (vY += dt·(−3·vY − 3·Δy)) en
    // geeft een flank hooguit een kleine duw (gemeten ≤ 4 m/s), geen lancering (Lars, Lyon–Marseille: veel te hoog
    // de lucht in). Gewone hellingen en schansen (~15°) houden hun lift. Overgang tussen n.y 0,92 en 0,85.
    if (vgr > 0.f) {
        float k = std::clamp((n.y - 0.85f) / 0.07f, 0.f, 1.f);
        vgr = std::min(vgr, 4.f + (vgr - 4.f) * k);
        if (vgr < 0.f) vgr = 0.f;
    }
    if (!s.airborne) {
        // Het wegdek kan de auto omhoog duwen, maar omlaag gaat hij hooguit met zwaartekracht plus
        // wat veerkracht (kStick). Valt de weg sneller weg (schansrand, heuveltop), dan vliegt hij.
        const float kStick = 8.f, kSlack = 0.6f;  // m/s², m/s speling
        float pred = y + (s.vY * dt - 0.5f * (kG + kStick) * dt * dt - kSlack * dt) / kMetersPerUnit;
        if (gy < pred) {
            s.airborne = true; s.airTime = 0;
        } else {
            s.vY += (vgr - s.vY) * std::min(1.f, dt * 20.f);
            s.pos = {nx, gy, nz};
            s.groundUp = normalize(s.groundUp * 0.8f + n * 0.2f);
        }
    }
    if (s.airborne) {
        s.vY -= kG * dt;
        s.airTime += dt;
        y += s.vY * dt / kMetersPerUnit;
        if (y <= gy) {  // geland
            // klap = snelheid de grond in, t.o.v. het wegdek (op een helling beweegt dat zelf ook)
            float rel = std::max(0.f, vgr - s.vY);
            s.landImpact = rel;
            y = gy;
            s.vY = vgr + (rel > 3.f ? rel * 0.15f : 0.f);
            s.airborne = rel > 3.f;   // kleine terugvering na een harde landing
            s.airTime = 0;
            landOnto(s, n);
        }
        s.pos = {nx, y, nz};
    }
    s.gap = s.airborne ? (s.pos.y - gy) * kMetersPerUnit : 0.f;
    updateTilt(s, wasAirborne, dt);
}

void straightLineTest(const PhysParams& p, bool turbo, float& t100, float& top) {
    float v = 0, t = 0; t100 = -1; top = 0;
    const float dt = 1.f / 120.f;
    for (int i = 0; i < 120 * 120; i++) {
        float base = v * 60.f / (2.f * 3.14159265f * p.wheelRadius) * kFinalDrive * kRpmFactor;
        int g = 0, nG = std::clamp(p.gearCount, 1, 6);
        while (g < nG && base * kRpmRatios[g] > p.maxRpm) g++;
        if (g == nG) g = nG - 1;
        float rpm = std::max(kIdleRpm, base * kRpmRatios[g]);
        float engine = (p.engA * rpm + p.engB) * rpm + p.engC;
        float f = engine * p.gears[g] * 100.f * kEngineScale + (turbo ? 4000.f : 0.f);
        f += (v > 1e-5f ? p.friction * p.mass * -kG - v * v * p.friction * kRollV2 : 0) - v * v * p.frontArea * kAirDrag;
        v = std::max(0.f, v + f / p.mass * dt); t += dt;
        top = std::max(top, v * 3.6f);
        if (t100 < 0 && v * 3.6f >= 100) t100 = t;
    }
}

void stepCar(CarState& s, const CarInput& in, const PhysParams& p, const World& w, float dt,
             float halfLength, float halfWidth) {
    float throttle = (in.turbo ? 1.f : in.throttle) * 100.f, brake = in.brake * 100.f, steer = in.steer * 100.f;
    float fLat = 0, fLong = 0, torque = 0;

    // --- sturen / zijkrachten (FUN_00419360) ---
    float v2 = s.vLong * s.vLong + s.vLat * s.vLat;
    if (v2 >= kFullModelV2) {
        float steerAngle = steer * p.maxSteer * kSteerScale;
        float slipF = 0, slipR = 0;
        if (s.vLong != 0) {  // FUN_00418980
            slipF = steerAngle - std::atan((s.vLat - p.distFront * s.yawRate) / s.vLong);
            slipR = -std::atan((s.yawRate * p.distRear + s.vLat) / s.vLong);
            if (s.vLong < 0) { slipF = -slipF; slipR = -slipR; }
        }
        float loadF = p.mass * p.shareFront * kG, loadR = p.mass * p.shareRear * kG;  // FUN_00418a50
        if (in.handbrake) loadR *= 0.6f;  // handrem (DAT_0054cfb8): achterwielen ×0,6 (_DAT_004e0490)
        float Ff = tireForce(p.tireF, slipF, steerAngle, loadF);
        float Fr = tireForce(p.tireR, slipR, steerAngle, loadR);
        // FUN_00418bd0 → FUN_00474cf0: kracht op vooras (arm +a) en achteras (arm −b)
        fLat += Ff + Fr;
        torque += -Ff * p.distFront + Fr * p.distRear;
    } else {
        if (v2 < kSlowSteerV2) steer *= v2 * kSlowSteerFactor;
        // FUN_00418800: direct op draaisnelheid en dwarssnelheid
        s.yawRate -= dt * s.yawRate * kLowYawDamp;
        s.yawRate -= dt * steer * (s.vLong >= 0 ? kLowSteer : -kLowSteer);
        s.vLat -= dt * s.vLat * kLowLatDamp;
    }

    // --- lengterichting (FUN_00419010) ---
    float rpm = s.vLong < 0 ? kReverseRpm : s.rpm;
    float engine = (p.engA * rpm + p.engB) * rpm + p.engC;                       // FUN_00418d50
    float drive = engine * p.gears[s.gear - 1] * throttle * kEngineScale         // FUN_00418d90
                  - brake * p.maxBrake * kSteerScale;
    if (in.turbo && s.vLong >= 0) drive += 4000.f;                                // turbo (FUN_00418d90)
    // handrem (FUN_00419010): |v| ≥ 10 m/s → 30000 N tegen de rijrichting, daaronder 1000·v (tot stilstand)
    if (in.handbrake) drive -= std::clamp(s.vLong * 1000.f, -30000.f, 30000.f);
    drive += in.boost * p.mass;
    float v = s.vLong, res = 0;                                                  // FUN_00418e80
    if (v > 1e-5f) res = p.friction * p.mass * -kG - v * v * p.friction * kRollV2;
    else if (v < -1e-5f) res = (p.mass * kG + v * v * kRollV2) * p.friction;
    res += v * v * p.frontArea * -kAirDrag;
    fLong += drive + res;

    // --- automaat (FUN_00419190) ---
    float base = s.vLong * 60.f / (2.f * 3.14159265f * p.wheelRadius) * kFinalDrive * kRpmFactor;
    if (s.vLong < 0) { s.rpm = kIdleRpm; s.gear = 1; }
    else {
        int g = 0;
        int nG = std::clamp(p.gearCount, 1, 6);
        while (g < nG && base * kRpmRatios[g] > p.maxRpm) g++;
        if (g == nG) g = nG - 1;
        s.gear = g + 1;
        s.rpm = std::max(kIdleRpm, base * kRpmRatios[g]);
    }

    if (!s.traction()) {  // FUN_00419360: < 2 wielen op de grond → geen banden- en motorkrachten
        float vv = s.vLong;
        fLat = 0; torque = 0;
        fLong = vv * std::fabs(vv) * p.frontArea * -kAirDrag;  // alleen luchtweerstand (aanname)
    }
    integrate(s, fLat, fLong, torque, p.mass, p.inertia, in.throttle == 0 && in.brake == 0 && s.traction(), w, dt,
              halfWidth);
    if (s.vLong < kMaxReverse) s.vLong = s.speed = kMaxReverse;
    (void)halfLength;
}


// ============================================================================================
// Rijmodel van de AI-tegenstanders (ai_racer.cpp e.a.), zie car.h.

bool loadAiCar(const std::string& dataDir, int league, int index, AiCarParams& p) {
    Bytes d;
    if (!readFile(dataDir + "/cars" + std::to_string(league) + ".dat", d) || d.size() < (index + 1) * 0x7cu)
        return false;
    auto f = [&](int off) { float v; std::memcpy(&v, d.data() + index * 0x7c + off, 4); return v; };
    for (int g = 0; g < 6; g++) { p.accel[g] = f(0x18 + g * 4); p.vmax[g] = f(0x48 + g * 4); }
    p.shiftUp = f(0x60); p.brake = f(0x6c); p.friction = f(0x70); p.steerSpeed = f(0x78);
    p.valid = p.vmax[5] > 0;
    return p.valid;
}

// FUN_00417d70 + FUN_00401150: stuur naar (tx,tz). Koers in 4096 stappen per omwenteling;
// stuur = 0,5 × koersverschil, ±100 vanaf 200 stappen (17,6°). + = links (koers neemt toe).
int aiHeadingError(const CarState& s, const Vec3& target) {
    // In spelcoördinaten (z gespiegeld): richting (-sin θ, cos θ) bij koers θ = s.yaw.
    float dx = target.x - s.pos.x, dz = -(target.z - s.pos.z);
    if (dx == 0) dx = 0;  // origineel: deling door 0 → atan(±inf) = ±90°
    else if (dx > 0 && dx < 0.1f) dx = 0.1f;
    else if (dx < 0 && dx > -0.1f) dx = -0.1f;
    float a = (dx == 0 ? (dz >= 0 ? 1.5707964f : -1.5707964f) : std::atan(dz / dx)) * 0.15915494f * 4096.f;
    a += dx > 0 ? 3072.f : 1024.f;
    float heading = std::fmod(s.yaw * 4096.f / 6.2831853f, 4096.f);
    if (heading < 0) heading += 4096.f;
    a -= heading;
    if (a > 2048.f) a -= 4096.f;
    if (a < -2048.f) a += 4096.f;
    return (int)a;  // __ftol: afkappen
}

float aiSteerTowards(const CarState& s, const Vec3& target) {
    int ia = aiHeadingError(s, target);
    if (ia > 200) return 100.f;
    if (ia < -200) return -100.f;
    return ia * 0.5f;
}

void stepAiCar(CarState& s, AiCarExtra& x, const AiInput& in, const AiCarParams& p, const World& w, float dt,
               float halfWidth) {
    const float kAngle = 6.2831853f / 4096.f;  // 0x4f37b0
    if (!s.traction()) {  // in de lucht (racer +0x94): geen gas, rem of sturen; vaart en draaiing blijven
        integrate(s, 0, 0, 0, 1, 1, false, w, dt, halfWidth);
        return;
    }
    // ---- lengterichting: FUN_00417e70 / FUN_004169a0 ----
    float v = s.vLong;
    if (in.gas == 0) {  // uitrollen met 'wrijving' (0 in alle CARS-bestanden)
        if (v >= 0) { v -= dt * p.friction; if (v < 0) v = 0; }
        else { v += dt * p.friction; if (v > 0) v = 0; }
    }
    if (in.gas > 0) x.held = false;
    int g = 5;
    for (int i = 0; i < 5; i++)
        if (v < p.vmax[i] * p.shiftUp) { g = i; break; }
    float acc = p.vmax[g] > 0 ? (1.f - v / p.vmax[g]) * p.accel[g] : 0.f;
    // Origineel neemt hier de remkracht van de auto van de *speler* (DAT_0054cff4); wij de eigen
    // (in alle bestanden −0,5 behalve index 6).
    float brakeK = -std::fabs(p.brake);
    v += (acc * in.gas + brakeK * in.brake) * dt;
    if (in.brake > 0 && std::fabs(v) < 0.4f && !x.held) { v = 0; x.held = true; }
    if (v < -13.333f) v = -13.333f;
    s.vLong = s.speed = v;
    s.gear = g + 1;

    // ---- sturen / dwars: FUN_00418150 (normale toestand, niet in de lucht of aan het tollen) ----
    float st = -in.steer;
    s.yawRate -= s.yawRate * 10.f * dt;
    float latLoss = s.vLat * 5.f;            // banden-upgrade (DAT_0054d0a4) zou 10 geven
    s.vLat -= latLoss * dt;
    float av = std::fabs(v);
    float k = (av < 2.f && std::fabs(s.vLat) < 2.f) ? std::fabs(std::sin(3.1415927f * v * 0.25f)) * p.steerSpeed
                                                   : p.steerSpeed;
    float dth = kAngle * dt * (st * k + 50.f * v * std::sin(st * 0.5f * 0.017453293f));
    float gg = std::max(2.5f, 10.f - 0.15f * av);
    if (gg < 6.2831853f) {                   // |v| > ~25 m/s
        s.yawRate += (v < 0 ? gg : -gg) * dth;
    } else {
        if (v < 0) s.yawRate += st * 0.004f;
        else s.yawRate -= gg * dth;
        s.vLong -= latLoss * dt * 0.5f;
        s.speed = s.vLong;
    }
    float rot = s.yawRate * dt;
    s.vLat = std::cos(rot) * s.vLat - std::sin(rot) * s.vLong;
    // ×0,8 per frame in het origineel; hier omgerekend naar tijd met aangenomen 30 beelden/s.
    s.vLat *= std::pow(0.8f, dt * 30.f);

    // ---- integratie: zelfde als voor de speler (FUN_004749e0), zonder krachten ----
    integrate(s, 0, 0, 0, 1, 1, false, w, dt, halfWidth);
}
