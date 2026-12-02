// VakantieRacer – eigen engine (prototype).
// Leest de originele data van de cd (standaard /Volumes/VRACER/data).
//
// Gebruik:
//   vracer [--data DIR] [--etappe N] [--car N]
//   vracer --selftest [--seconds S]  rijdt zonder venster met autopiloot (60 s) en print meetwaarden
//   vracer --screenshot uit.bmp  [--seconds S]  rijdt S seconden met autopiloot, bewaart beeld
//
// Besturing: pijltjes/WASD, spatie = rem, C = camera wisselen, B (vasthouden) = achteruitkijken, R = terug naar start, Esc = stoppen.
// Gamepad: linker stick sturen, RT/A gas, LT/B rem, Y camera, LB achteruitkijken, Back = terug naar start.
//   --view dichtbij|ver|fp   startcamera;  --back  achteruitkijken (voor schermafdrukken)
#include <SDL.h>

#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "assets.h"
#include "car.h"
#include "gfx.h"
#include "hud.h"
#include "audio.h"
#include "menu.h"
#include "race.h"
#include "settings.h"
#include "records.h"
#include "effects.h"
#include "touch.h"
#include "world.h"

struct Options {
    std::string data = "/Volumes/VRACER/data";
    int etappe = 0, car = 5, league = 0;
    bool selftest = false, raceTest = false;
    float playerSpeed = 1;  // racetest: snelheidsfactor van de speler-autopiloot
    bool mute = false;
    bool forceWrongWay = false;
    bool fxTest = false;  // test: vonken en rook geforceerd bij de speler
    bool touchTest = false;  // test: aanraakknoppen altijd tonen
    std::string playerName;         // naam voor records (uit het menu)     // test: verkeerde-kant-op-melding altijd tonen (--wrongway)
    std::string wav;        // racetest: geluid offline naar WAV
    bool traffic = true;            // --traffic 0: geen verkeer
    bool police = true;             // --police 0: geen politie
    bool direct = false;            // --etappe gegeven: meteen racen, geen menu
    // Vakantie Race (vanuit het menu): upgrade-niveaus, schade en turbo bij de start
    bool vacation = false;
    int upMotor = 0, upTires = 0, upGearbox = 0, upBrakes = 0;
    float startDamage = 0, startTurbo = 0;
    int startSunnies = 0;
    int opponents = 4, skill = -1;  // intel.ini NrOpponents=4; skill = moeilijkheid 0..2 (−1: = league)
    std::string screenshot;
    float seconds = -1;  // -1: standaard (schermafdruk 6 s, selftest 60 s)
    int camMode = 0;      // 0 dichtbij, 1 ver, 2 eerste persoon
    bool lookBack = false;
    bool showWalls = false;
};

static void resetCar(CarState& s, const World& w) {
    s = CarState();
    s.pos = w.startPos;
    s.yaw = w.startYaw;
    float y;
    if (w.groundHeight(s.pos.x, s.pos.z, s.pos.y + 200, y)) s.pos.y = y;
}

static int selftest(const Options& o, const Archive& ar) {
    if (std::getenv("VR_CARSTATS")) {  // test: rechtuit per moeilijkheid (PHYS0..2) en auto, met/zonder turbo
        for (int lg = 0; lg < 3; lg++)
            for (int c = 0; c < 6; c++) {
                PhysParams p;
                if (!loadPhys(o.data, lg, c, p)) continue;
                float a, ta, b, tb;
                straightLineTest(p, false, a, ta); straightLineTest(p, true, b, tb);
                std::printf("PHYS%d auto %d: massa %4.0f, max tpm %4.0f, %d versn., rem %5.0f: 0-100 %4.1f s top %3.0f km/u | turbo: 0-100 %4.1f s top %3.0f km/u\n",
                            lg, c, p.mass, p.maxRpm, p.gearCount, p.maxBrake, a, ta, b, tb);
            }
        return 0;
    }
    World w; std::string err;
    if (!w.load(ar, o.data, o.etappe, err)) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s\n", err.c_str()); return 1; }
    PhysParams p;
    if (!loadPhys(o.data, o.league, o.car, p)) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "PHYS niet gelezen\n"); return 1; }
    std::printf("etappe %d: %d chunks, %d objecten, %d muurstukken; auto %d: massa %.0f, max rpm %.0f\n",
                o.etappe, w.chunkCount, w.objectCount, w.wallCount, o.car, p.mass, p.maxRpm);
    CarState s; resetCar(s, w);
    Autopilot ap; ap.init(w, w.startPos);
    float t = 0, t100 = -1, top = 0, dist = 0;
    const float dt = 1.f / 120.f;
    const int steps = 120 * (int)(o.seconds > 0 ? o.seconds : 60);
    for (int i = 0; i < steps; i++) {
        Vec3 before = s.pos;
        CarInput sin = ap.update(s, dt);
        if (std::getenv("VR_SELF_TURBO")) sin.turbo = true;  // test: turbo vasthouden
        stepCar(s, sin, p, w, dt, 25, 10);
        t += dt; dist += length(s.pos - before) * kMetersPerUnit;
        top = std::max(top, s.speed * 3.6f);
        if (t100 < 0 && s.speed * 3.6f >= 100) t100 = t;
        if (std::getenv("VR_TRACE") && i % (std::getenv("VR_FINE") ? 12 : 240) == 0) {
            size_t bc = 0; float bd = 1e30f;
            for (size_t k = 0; k < w.roadCenters.size(); k++) {
                float d = length(w.roadCenters[k] - s.pos); if (d < bd) { bd = d; bc = k; }
            }
            std::printf("  trace t=%.0f pos=(%.0f,%.0f,%.0f) v=%.0f node=%d type=%u chunk~%zu (%.0f) stuck=%.1f\n", t, s.pos.x,
                        s.pos.y, s.pos.z, s.speed * 3.6f, ap.node, ap.node >= 0 ? w.lanes[ap.node].type : 0, bc, bd, ap.stuck);
        }
        if (i % 1200 == 0)
            std::printf("t=%4.0fs  %5.1f km/u  versn. %d  %4.0f tpm  chunk %zu/%zu\n", t, s.speed * 3.6f,
                        s.gear, s.rpm, ap.next, ap.path.size());
    }
    // Uitrollen: optrekken tot 100 km/u, dan gas los (wel sturen) en meten.
    {
        CarState c; resetCar(c, w);
        Autopilot a2; a2.init(w, w.startPos);
        float tt = 0, t50 = -1, t20 = -1;
        bool coasting = false;
        for (int i = 0; i < 120 * 90 && t20 < 0; i++) {
            CarInput in = a2.update(c, dt);
            if (!coasting && c.speed * 3.6f >= 100) { coasting = true; tt = 0; }
            if (coasting) { in.throttle = 0; in.brake = 0; }
            stepCar(c, in, p, w, dt, 25, 10);
            tt += dt;
            if (coasting && t50 < 0 && c.speed * 3.6f <= 50) t50 = tt;
            if (coasting && t20 < 0 && c.speed * 3.6f <= 20) t20 = tt;
        }
        std::printf("uitrollen vanaf 100 km/u: naar 50 in %.1f s, naar 20 in %.1f s\n", t50, t20);
    }
    std::printf("0-100 km/u: %.1f s, topsnelheid %.0f km/u, afstand in %.0f s: %.0f m, %zu chunks verder (start %zu van %zu), "
                "%d rijbaanknopen gepasseerd, %d× vastgelopen\n",
                t100, top, t, dist, ap.chunksDriven(), ap.startChunk, ap.path.size(), ap.nodesPassed, ap.stuckCount);
    return 0;
}

// Race zonder venster: speler op autopiloot tussen de tegenstanders; print stand en botsingen.
static int raceTest(const Options& o, const Archive& ar) {
    World w; std::string err;
    if (!w.load(ar, o.data, o.etappe, err)) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s\n", err.c_str()); return 1; }
    if (const char* g = std::getenv("VR_GRID")) {  // grondhoogte (m) rond x,z: "x,z" (test)
        float cx = 0, cz = 0; std::sscanf(g, "%f,%f", &cx, &cz);
        for (int j = -6; j <= 6; j++) {
            for (int i = -6; i <= 6; i++) {
                float gy = 0; int kind = -1;
                bool ok = w.groundHeight(cx + i * 40.f, cz + j * 40.f, 400.f, gy, nullptr, &kind);
                if (ok) std::printf("%5.1f%c", gy * 0.1f, "RLE?"[std::clamp(kind, 0, 3)]); else std::printf("    - ");
            }
            std::printf("   z=%.0f\n", cz + j * 40.f);
        }
        return 0;
    }
    if (std::getenv("VR_TRIG")) {  // triggers en politie per etappe (test)
        int cnt[64] = {0};
        for (auto& [a, b] : w.chunkTriggers) { if (a < 64) cnt[a]++; if (b < 64) cnt[b]++; }
        std::printf("chunks %zu, politie %zu:", w.chunkTriggers.size(), w.policeSpots.size());
        for (auto& p : w.policeSpots) std::printf(" chunk %d", p.chunk);
        std::printf("\ntriggers:");
        for (int i = 1; i < 64; i++) if (cnt[i]) std::printf(" %d×%d", i, cnt[i]);
        std::printf("\nzones:");
        int last = -1;
        for (size_t i = 0; i < w.speedZone.size(); i++) if (w.speedZone[i] != last) { last = w.speedZone[i]; std::printf(" %zu:%d", i, last); }
        std::printf("\nflitspalen:");
        for (size_t i = 0; i < w.chunkTriggers.size(); i++) if (w.chunkTriggers[i].first == 1 || w.chunkTriggers[i].second == 1) std::printf(" %zu", i);
        std::printf("\n");
        return 0;
    }
    if (std::getenv("VR_PROFILE")) {  // hoogteprofiel langs de rijbaan vanaf de start (test schansen)
        int n = w.startLane;
        for (int k = 0; k < 3000 && n >= 0; k++) {
            const auto& L = w.lanes[n];
            float gy = -9999;
            bool g = w.groundHeight(L.pos.x, L.pos.z, L.pos.y + 200.f, gy);
            std::printf("prof %4d knoop %5d type %3u trig %3u pos %7.0f %6.1f %7.0f grond %7.1f %s\n", k, n, L.type,
                        L.trigger, L.pos.x, L.pos.y, L.pos.z, gy, g ? "" : "GEEN");
            n = w.laneStep(n);
            if (n == w.startLane) break;
        }
        return 0;
    }
    Race race;
    if (!race.setup(ar, o.data, o.league, o.etappe, o.car, o.opponents, o.skill, w, err)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s\n", err.c_str()); return 1;
    }
    if (!o.traffic) { race.trafficOn = false; race.traffic.clear(); }
    if (!o.police) { race.policeOn = false; race.cops.clear(); }
    race.racers[0].ai.speedFactor = o.playerSpeed;
    Audio audio; SoundTypes sndTypes; EngineSound engineSnd; HitSounds hitSnd;
    std::vector<float> wavBuf;
    double wavDebt = 0;
    int hitCount = 0;
    if (!o.wav.empty() && sndTypes.load(o.data)) {
        engineSnd.load(ar, o.data, sndTypes, audio, o.car);
        hitSnd.load(ar, sndTypes, audio);
        engineSnd.start();
        std::string track;
        if (playEtappeMusic(ar, o.data, sndTypes, audio, o.etappe, &track) >= 0) std::printf("muziek: %s\n", track.c_str());
    }
    const float dt = 1.f / 120.f;
    const int steps = 120 * (int)(o.seconds > 0 ? o.seconds : 120);
    auto report = [&](float t) {
        std::printf("t=%4.0fs", t);
        for (size_t i = 0; i < race.racers.size(); i++) {
            const Racer& r = race.racers[i];
            std::printf("  %s%s P%d %3.0fkm/u %4.0f%s", r.player ? "*" : "", r.name.c_str(), race.position((int)i),
                        r.s.speed * 3.6f, r.ai.progress(),
                        r.player ? "" : r.catchState == 1 ? "+" : r.catchState == 2 ? "-" : "");
        }
        std::printf("\n");
    };
    if (std::getenv("VR_TRACE"))
        for (auto& r : race.racers) {
            Vec3 f = r.s.forward();
            std::printf("  start %-12s pos=(%.0f,%.0f,%.0f) richting=(%.2f,%.2f) knoop %d\n", r.name.c_str(), r.s.pos.x,
                        r.s.pos.y, r.s.pos.z, f.x, f.z, w.nearestLane(r.s.pos, f));
        }
    for (int i = 0; i <= steps; i++) {
        if (i % (120 * 20) == 0) report(i * dt);
        race.step(CarInput(), true, dt);
        if (const char* ca = std::getenv("VR_CHUNK_AT")) {  // test: wanneer komt de speler bij deze chunk
            static bool done = false;
            if (!done && (int)race.racers[0].ai.next == std::atoi(ca)) { done = true; std::printf("  speler bij chunk %s op t=%.1f s\n", ca, i * dt); }
        }
        if (std::getenv("VR_ACCEL")) {  // test: tijd tot 60 en 100 km/u voor de speler
            static bool d60 = false, d100 = false;
            float kmh = race.racers[0].s.speed * 3.6f;
            if (!d60 && kmh >= 60) { d60 = true; std::printf("  speler 0-60 km/u: %.1f s\n", i * dt); }
            if (!d100 && kmh >= 100) { d100 = true; std::printf("  speler 0-100 km/u: %.1f s\n", i * dt); }
            static float vmax = 0; vmax = std::max(vmax, kmh);
            if (i == steps) std::printf("  speler hoogste snelheid: %.0f km/u\n", vmax);
        }
        if (std::getenv("VR_SWAY")) {  // test: knik van de aanhanger t.o.v. de auto (graden, + = links) en draaisnelheid
            static float lastA = 0; static int cross = 0, straight = 0, crossStraight = 0;
            const Racer& R = race.racers[0];
            if (R.trailer.on) {
                Vec3 f = R.s.forward(), back{-f.x, 0, -f.z}, arm = R.trailer.pos - (R.s.pos - f * R.trailer.hitch); arm.y = 0;
                float al = length(arm);
                if (al > 1e-3f) {
                    float a = std::atan2(back.x * arm.z / al - back.z * arm.x / al, dot(back, arm) / al) * 57.3f;
                    bool carStraight = std::fabs(R.s.yawRate) < 0.05f && R.s.speed > 8.f;
                    if ((a > 1.f && lastA < -1.f) || (a < -1.f && lastA > 1.f)) { cross++; if (carStraight) crossStraight++; }
                    if (std::fabs(a) > 1.f) lastA = a;
                    if (i == steps) std::printf("  knik: %d keer door rechtuit gezwaaid, waarvan %d terwijl de auto rechtdoor reed\n", cross, crossStraight);
                }
            }
        }
        if (std::getenv("VR_TRAILER_COUNT") && i == steps) std::printf("  aanhanger van de auto af geduwd (normaal rijden): %d keer\n", race.trailerPushes);
        if (std::getenv("VR_BANK_TEST") && i > 0 && i % (120 * 10) == 0) {  // test: schuin tegen een steile flank
            Racer& R = race.racers[0];
            Vec3 f = R.s.forward(), rt{-f.z, 0, f.x};
            int found = 0; float side = 0; Vec3 at;
            for (int sgn : {1, -1}) {
                for (int m = 4; m <= 40 && !found; m++) {
                    Vec3 q = R.s.pos + rt * (float)(sgn * m * 10);
                    float gy; Vec3 nn;
                    if (w.groundHeight(q.x, q.z, R.s.pos.y + 300.f, gy, &nn) && nn.y > 0.45f && nn.y < 0.85f && gy > R.s.pos.y + 10.f) {
                        found = m; side = (float)sgn; at = q;
                    }
                }
                if (found) break;
            }
            if (found) {
                CarState save = R.s;
                // 6 m vóór de flank, schuin (45°) erop af, 25 m/s
                Vec3 start = at - rt * (side * 60.f);
                float gy0; if (w.groundHeight(start.x, start.z, start.y + 300.f, gy0)) start.y = gy0;
                R.s.pos = start;
                Vec3 dir = normalize(f + rt * side);
                R.s.yaw = std::atan2(-dir.x, -dir.z);
                R.s.vLong = R.s.speed = 25.f; R.s.vLat = 0; R.s.vY = 0; R.s.airborne = false;
                float maxGap = 0, airT = 0, maxVy = 0, y0 = R.s.pos.y, maxRise = 0;
                for (int k = 0; k < 360; k++) {
                    CarInput in; in.throttle = 1;
                    race.step(in, false, dt);
                    float gy;
                    if (w.groundHeight(R.s.pos.x, R.s.pos.z, R.s.pos.y + 30.f, gy) && R.s.vY > 0)
                        maxGap = std::max(maxGap, (R.s.pos.y - gy) * 0.1f);  // alleen stijgend boven de grond
                    maxVy = std::max(maxVy, R.s.vY);
                    maxRise = std::max(maxRise, (R.s.pos.y - y0) * 0.1f);
                    if (R.s.airborne) airT += dt;
                }
                std::printf("  flank t=%5.1f (helling op %d m): omhoog max %.1f m/s, stijgend boven grond max %.1f m, %.1f m boven start, lucht %.1f s\n",
                            i * dt, found, maxVy, maxGap, maxRise, airT);
                R.s = save;
            }
        }
        if (std::getenv("VR_CRASH_TEST") && i > 0 && i % (120 * 15) == 0) {  // test: harde klap (frontaal tegen een muur)
            Racer& R = race.racers[0];
            float v0 = R.s.vLong;
            R.s.vLong = -0.2f * R.s.vLong; R.s.speed = R.s.vLong;
            int before = race.trailerDetaches;
            for (int k = 0; k < 360; k++) race.step(CarInput(), true, dt);
            std::printf("  klap t=%5.1f bij %.0f km/u: aanhanger %s\n", i * dt, v0 * 3.6f,
                        race.trailerDetaches > before ? "losgeraakt en na 2 s weer vast" : "bleef vast");
        }
        if (std::getenv("VR_SPIN_TEST") && i > 0 && i % (120 * 10) == 0) {  // test: auto ineens 125° draaien (scharen)
            Racer& R = race.racers[0];
            int before = race.trailerPushes;
            R.s.yaw += (i % (240 * 10) == 0 ? 2.2f : -2.2f);
            float maxAng = 0;
            for (int k = 0; k < 120; k++) {
                race.step(CarInput(), true, dt);
                if (!R.trailer.on) break;
                Vec3 f = R.s.forward(), back{-f.x, 0, -f.z}, arm = R.trailer.pos - (R.s.pos - f * R.trailer.hitch); arm.y = 0;
                if (length(arm) > 1e-3f) maxAng = std::max(maxAng, std::acos(std::clamp(dot(normalize(back), normalize(arm)), -1.f, 1.f)) * 57.3f);
            }
            std::printf("  scharen t=%5.1f: grootste knik %.0f graden, %d keer van de auto af geduwd\n", i * dt, maxAng, race.trailerPushes - before);
        }
        if (std::getenv("VR_RECOVER_TEST") && i > 0 && i % (120 * 15) == 0) {  // test: naast de weg zetten en terugzetten
            CarState& c = race.racers[0].s;
            Vec3 before = c.pos, f = c.forward(), rt{-f.z, 0, f.x};
            size_t chBefore = race.racers[0].ai.next;
            c.pos = c.pos + rt * (i % (240 * 15) == 0 ? 250.f : -250.f) + Vec3(0, 40.f, 0);
            c.speed = c.vLong = c.vLat = 0;
            race.recoverPlayer();
            Vec3 nf = c.forward();
            float gy = 0; bool g = w.groundHeight(c.pos.x, c.pos.z, c.pos.y + 30.f, gy);
            std::printf("  terugzetten t=%5.1f: %.1f m van de oude plek, chunk %zu, richting t.o.v. oud %.0f graden, grond %s (%.1f m eronder)\n",
                        i * dt, length(c.pos - before) / 10.f, chBefore, std::acos(std::clamp(dot(nf, f), -1.f, 1.f)) * 57.3f,
                        g ? "ja" : "nee", g ? (c.pos.y - gy) / 10.f : 0.f);
        }
        if (std::getenv("VR_POSLOG")) {  // test: positiewissels speler + afstand langs de weg tot de gepasseerde auto
            static int lastPos = -1;
            int pp = race.position(0);
            if (lastPos > 0 && pp != lastPos && !race.racers[0].finished) {
                const Racer& me = race.racers[0];
                // de auto die nu op de oude plek staat (ingehaald of inhaler)
                int other = -1;
                for (size_t k = 1; k < race.racers.size(); k++) if (race.position((int)k) == lastPos) other = (int)k;
                if (other > 0) {
                    const Racer& ot = race.racers[other];
                    Vec3 f = me.s.forward(); f.y = 0; f = normalize(f);
                    Vec3 d = me.s.pos - ot.s.pos; d.y = 0;
                    std::printf("  wissel t=%6.2f P%d->P%d met %s: speler %.1f m %s (rijrichting), afstand %.0f m, verschil %.1f chunk, chunks %zu/%zu, hoek %.0f\n", i * dt, lastPos, pp,
                                ot.name.c_str(), std::fabs(dot(d, f)) / 10.f, dot(d, f) >= 0 ? "voor" : "achter", length(d) / 10.f,
                                race.rankProgress(0) - race.rankProgress(other), me.ai.next, ot.ai.next, std::acos(std::clamp(dot(f, normalize(Vec3(ot.s.forward().x, 0, ot.s.forward().z))), -1.f, 1.f)) * 57.3f);
                }
            }
            lastPos = pp;
            std::vector<int> seen(race.racers.size() + 1, 0);
            for (size_t k = 0; k < race.racers.size(); k++) seen[race.position((int)k)]++;
            for (size_t k = 1; k < seen.size(); k++) if (seen[k] != 1) { std::printf("  DUBBELE/ONTBREKENDE positie %zu t=%.2f\n", k, i * dt); break; }
        }
        if (std::getenv("VR_TUNNEL") && i % 30 == 0) {  // test: iets boven de speler (tunnel, brug)
            const Vec3& p = race.racers[0].s.pos; float fl, tp;
            if (w.groundHeight(p.x, p.z, p.y + 15, fl) && w.groundHeight(p.x, p.z, p.y + 2000, tp) && tp > fl + 15)
                std::printf("  boven t=%5.1f pos=(%.0f,%.0f) vloer %.0f boven %.0f (+%.0f)\n", i * dt, p.x, p.z, fl, tp, tp - fl);
        }
        for (int k : race.pickups)
            std::printf("  t=%5.1f s %-14s sunnies %3d  turbo %3.0f  schade %3.0f\n", race.time(), w.bonusKinds[k].anim.c_str(),
                        race.sunnies, race.turbo, race.damage);
        race.pickups.clear();
        for (auto& [p, t] : race.movHits)
            if (length(p - race.racers[0].s.pos) < 80.f) std::printf("  t=%5.1f s object (type %d) omvergereden door speler\n", race.time(), t);
        race.movHits.clear();
        if (race.allFinished() && std::getenv("VR_STOP_AT_FINISH")) break;
        if (!o.wav.empty()) {
            const CarState& c = race.racers[0].s;
            engineSnd.update(c.rpm, c.gear, 1.f, c.speed);
            for (auto& [p, v] : race.hits) { hitSnd.hit(p, v, c.pos); hitCount++; }
            wavDebt += dt * Audio::kRate;
            int n = (int)wavDebt; wavDebt -= n;
            size_t at = wavBuf.size();
            wavBuf.resize(at + n * 2);
            audio.mix(wavBuf.data() + at, n);
        }
        race.hits.clear();
    }
    if (!o.wav.empty()) {
        writeWav(o.wav, wavBuf, Audio::kRate);
        std::printf("geluid: %s (%.0f s, %d botsgeluiden aangeboden)\n", o.wav.c_str(), wavBuf.size() / 2.0 / Audio::kRate, hitCount);
    }
    int movHit = 0; for (auto& ms : race.movState) movHit += ms.hit;
    std::printf("objecten: %d vast, %zu om te rijden, %d omvergereden\n", w.obstacleCount(), w.movables.size(), movHit);
    std::printf("speler: sunnies %d, turbo %.0f, schade %.0f%s\n", race.sunnies, race.turbo, race.damage, race.wrecked ? " (TOTAL LOSS)" : "");
    std::printf("start chunk %d, finish %d, geldig %d, ronden %d\n", w.startChunk, w.finishChunk, w.finishValidChunk, race.laps());
    for (size_t i = 0; i < race.racers.size(); i++) {
        const Racer& r = race.racers[i];
        int cs = (int)(race.estimatedFinish((int)i) * 100);
        std::printf("  P%d %-12s ronden %d %s %d:%02d.%02d\n", race.position((int)i), r.name.c_str(), r.lapsDone,
                    r.finished ? "finish" : "geschat", cs / 6000, cs / 100 % 60, cs % 100);
    }
    for (auto& r : race.racers)
        std::printf("%-12s auto %d %-8s %-8s: %4.0f chunks, %2d inhaalacties, %2d botsingen, %d× vast, %2d× object geraakt, %2d× ontweken, %d sprongen (max %.2f s, landing %.1f m/s)\n",
                    r.name.c_str(), r.carIndex, r.player ? "speler" : r.skill.c_str(), r.arcade ? "AI-model" : "fysica",
                    r.ai.progress(), r.ai.laneChanges, r.collisions, r.ai.stuckCount, r.objHits, r.ai.avoidCount, r.jumps, r.maxAir, r.maxLand);
    for (auto& r : race.racers)
        if (!r.player) std::printf("%-12s gedrag %s: %d× begonnen met dwarszitten\n", r.name.c_str(), r.behavior.c_str(), r.blockCount);
    for (auto& r : race.racers) {
        int loose = 0;
        for (auto& a : r.attached) loose += a.loose;
        if (r.trailer.on || !r.attached.empty()) {
            float gap = r.trailer.on ? length(r.trailer.pos - (r.s.pos - r.s.forward() * r.trailer.hitch)) : 0.f;
            std::printf("%-12s aanhanger %s (type %d, %zu delen, trekhaak %.0f, dissel %.0f, afstand nu %.0f, as %.0f,%.0f,%.0f), "
                        "spullen %zu, los %d, klappen %.0f, aanhanger geraakt %d×\n", r.name.c_str(), r.trailer.on ? "ja" : "nee", r.trailer.carType,
                        r.trailer.model.parts.size(), r.trailer.hitch, r.trailer.tongue, gap, r.trailer.pos.x, r.trailer.pos.y,
                        r.trailer.pos.z, r.attached.size(), loose, r.knocks, r.trailer.hits);
        }
    }
    {
        int fr = 0, opp = 0;
        for (auto& tc : race.traffic) { fr += tc.free; opp += tc.oncoming; }
        if (std::getenv("VR_TRAFFIC")) {
            const CarState& p = race.racers[0].s;
            Vec3 f = p.forward(), rt{-f.z, 0, f.x};
            for (auto& tc : race.traffic) {
                Vec3 d = (tc.s.pos - p.pos) * 0.1f;
                std::printf("  verkeer soort %d %s vóór %.0f m opzij %.1f m, richting t.o.v. speler %.2f, %.0f km/u, model z %.0f..%.0f\n",
                            tc.kind, tc.oncoming ? "tegenligger" : "meerijder ", dot(d, f), dot(d, rt),
                            dot(tc.s.forward(), f), tc.s.speed * 3.6f, race.trafficKinds[tc.kind].minZ, race.trafficKinds[tc.kind].maxZ);
            }
        }
        std::printf("politie terug op hun plek: %d\n", race.copReturns);
        std::printf("aanhanger: max %.2f m boven het wegdek, %d stappen > 0,5 m\n", race.trailerMaxAir, race.trailerAirSteps);
        std::printf("verkeer: %zu soorten, nu %zu op de weg (%d tegenliggers, %d aangereden), %d verschenen, %d keer aangereden, %d ingevoegd (%d de strook op), %d onderlinge botsingen, %d kruisend, %d tegen aanhangers\n",
                    race.trafficKinds.size(), race.traffic.size(), opp, fr, race.trafficSpawned, race.trafficHits,
                    race.trafficInserted, race.trafficJoined, race.trafficPairHits, race.trafficCrossed, race.trafficTrailerHits);
    }
    {
        std::printf("politie: %zu agenten, %d achtervolgingen, %d aanhoudingen%s; waarschuwingen:", race.cops.size(), race.chases,
                    race.arrests, race.playerArrested ? ", SPELER GEARRESTEERD" : "");
        for (auto& r : race.racers) std::printf(" %s %d", r.name.c_str(), r.warnings);
        std::printf("\n");
    }
    for (size_t k = 0; k < race.attachKinds.size(); k++)
        std::printf("spullen-soort %zu: %zu delen, lengte %.0f..%.0f\n", k, race.attachKinds[k].parts.size(),
                    race.attachKinds[k].minZ, race.attachKinds[k].maxZ);
    return 0;
}

enum class RaceExit { Back, Quit };

// Eén race (etappe o.etappe, auto o.car) in het venster; terug na de uitslag (menu) of Esc/Start.
static RaceExit runRace(const Options& o, const Archive& ar, SDL_Window* win, Renderer& r, Audio& audio, Hud& hud,
                        bool fromMenu, RaceResult* result = nullptr) {
    std::string err;
    int sampleBase = audio.sampleCount();
    World world;
    if (!world.load(ar, o.data, o.etappe, err)) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s\n", err.c_str()); return RaceExit::Back; }
    std::vector<const Batch*> wb;
    for (auto& [k, b] : world.batches) wb.push_back(&b);
    auto worldGpu = r.upload(ar, wb);
    // Bewegend object op een "boot"-route (.pth padtype 3; origineel pth_main FUN_0044de10/def0/dfa0): object
    // "e00_rond" uit eNN_anim.ini (etappe 4: E4_CRNE1.d3d = bovenkant van de graafmachine, commentaar in de ini:
    // "graafmachine op bootpath"). Onzichtbaar tot de route actief is (speler tussen begin- en eindchunk), dan langs
    // de routepunten, koers = richting van de route (atan2(dz,dx) − π/2); daarna opnieuw (a2 = 2000 ms).
    // Random verkeer (padtype 6; origineel FUN_0044e550/e750/e820): een verkeersauto zonder natuurkunde die de route
    // in a2 ms afrijdt (FUN_0044d7d0) en dan, met een nieuw willekeurig model, opnieuw begint, zolang de route actief
    // is. Koers = richting van de route.
    struct PathMover { std::vector<Vec3> pts; int begin = 0, end = 0; float period = 2.f; int type = 3; int model = 0; float runStart = -1; };
    std::vector<PathMover> movers;
    if (std::getenv("VR_PTH_SCAN")) {  // test: .pth-punten die (veel) hoger liggen dan het rijvlak eronder (brug?)
        Bytes pth;
        if (readFile(o.data + "/etappe" + std::to_string(o.etappe) + ".pth", pth) && pth.size() >= 8) {
            size_t q = 4;
            auto rd = [&](void* d, size_t n) { if (q + n <= pth.size()) std::memcpy(d, pth.data() + q, n); q += n; };
            uint32_t cnt = 0; rd(&cnt, 4);
            for (uint32_t i = 0; i < cnt && q < pth.size(); i++) {
                int32_t h[5]; uint32_t k = 0; rd(h, 20); rd(&k, 4);
                int bad = 0; float worst = 0; Vec3 wp;
                std::vector<Vec3> P;
                for (uint32_t j = 0; j < k; j++) { uint32_t u; float f[3]; rd(&u, 4); rd(f, 12); P.push_back(Vec3(f[0], f[1], -f[2])); }
                for (size_t j = 0; j + 1 < P.size(); j++) {  // langs het segment, elke 2 m
                    int n = std::max(1, (int)(length(P[j + 1] - P[j]) / 20.f));
                    for (int t = 0; t <= n; t++) {
                        Vec3 p = P[j] + (P[j + 1] - P[j]) * ((float)t / n); float gy = -1e9f;
                        if (!world.groundHeight(p.x, p.z, p.y + 40.f, gy)) continue;  // naast de mesh
                        float d = p.y - gy;
                        if (d > 20.f) { bad++; if (d > worst) { worst = d; wp = p; } }
                    }
                }
                std::printf("pth etappe %d route %u type %d chunk %d-%d punten %u: %d hoger dan rijvlak (max %.1f m bij %.0f,%.0f,%.0f)\n",
                            o.etappe, i, h[2], h[0], h[1], k, bad, worst * 0.1f, wp.x, wp.y, -wp.z);
                if (bad) {  // wat ligt er onder het routepunt (decor = brugmodel?)
                    float f = world.cameraRay(wp + Vec3(0, 20, 0), wp - Vec3(0, 400, 0));
                    std::printf("    eerste vlak onder het punt: %.1f m lager, textuur %s\n", (f * 420 - 20) * 0.1f,
                                f < 1 ? world.cameraLastHit().c_str() : "-");
                }
            }
        }
        int lb = 0;  // gewone verkeersbanen (.dmp): knopen en verbindingen
        for (size_t i = 0; i < world.lanes.size(); i++) {
            const auto& L = world.lanes[i];
            if (L.next < 0) continue;
            Vec3 A = L.pos, B = world.lanes[L.next].pos;
            int n = std::max(1, (int)(length(B - A) / 20.f));
            for (int t = 0; t <= n; t++) {
                Vec3 p = A + (B - A) * ((float)t / n); float gy;
                if (world.groundHeight(p.x, p.z, p.y + 40.f, gy) && p.y - gy > 20.f) {
                    if (lb++ < 15) std::printf("baan %zu->%d: %.1f m boven het rijvlak bij %.0f,%.0f,%.0f (chunk %d)\n", i, L.next, (p.y - gy) * 0.1f,
                                               p.x, p.y, -p.z, world.laneChunk.empty() ? -1 : world.laneChunk[i]);
                    break;
                }
            }
        }
        std::printf("banen etappe %d: %d verbindingen boven het rijvlak (van %zu)\n", o.etappe, lb, world.lanes.size());
        std::exit(0);
    }
    std::vector<Renderer::GpuBatch> moverGpu;
    {
        char nm[32]; std::snprintf(nm, sizeof nm, "/e%02d_anim.ini", o.etappe);
        Ini an; Bytes pth, md; Mesh m;
        auto parts = an.load(o.data + nm) ? splitCsv(an.get("e00_rond", "0")) : std::vector<std::string>();
        bool haveRond = parts.size() >= 2 && ar.read(lower(parts[0]), md) && parseMesh(md, m);
        if (readFile(o.data + "/etappe" + std::to_string(o.etappe) + ".pth", pth) && pth.size() >= 8) {
            size_t q = 4;
            auto rd = [&](void* d, size_t n) { if (q + n <= pth.size()) std::memcpy(d, pth.data() + q, n); q += n; };
            uint32_t cnt = 0; rd(&cnt, 4);
            for (uint32_t i = 0; i < cnt && q < pth.size(); i++) {
                int32_t h[5]; uint32_t k = 0; rd(h, 20); rd(&k, 4);
                PathMover pm; pm.begin = h[0]; pm.end = h[1]; pm.period = h[4] > 0 ? h[4] / 1000.f : 2.f;
                for (uint32_t j = 0; j < k; j++) { uint32_t u; float f[3]; rd(&u, 4); rd(f, 12); pm.pts.push_back(Vec3(f[0], f[1], f[2])); }
                if ((h[2] == 3 || h[2] == 6) && pm.pts.size() >= 2) { pm.type = h[2]; movers.push_back(pm); }
            }
            if (!haveRond)  // geen graafmachinemodel: alleen het random verkeer houden
                movers.erase(std::remove_if(movers.begin(), movers.end(), [](const PathMover& q) { return q.type == 3; }), movers.end());
            if (haveRond && !movers.empty()) {
                Batch b; b.texture = parts[1];
                auto c8 = [](float c) { return (uint8_t)std::clamp(c * 255.f + 0.5f, 0.f, 255.f); };
                for (uint16_t i : m.idx) {
                    const auto& v = m.verts[i];
                    b.verts.push_back({v.x, v.y, -v.z, v.u, v.v, c8(v.r), c8(v.g), c8(v.b), 255});
                }
                moverGpu = r.upload(ar, {&b});
                SDL_Log("bewegende objecten op routes: %zu", movers.size());
            }
        }
    }
    auto skyGpu = r.upload(ar, {&world.sky});
    auto wallGpu = r.upload(ar, {&world.debugWalls});
    std::vector<std::vector<Renderer::GpuBatch>> bonusGpu;  // per bonussoort
    for (auto& k : world.bonusKinds) bonusGpu.push_back(r.upload(ar, {&k.mesh}));
    std::vector<std::vector<Renderer::GpuBatch>> movableGpu;  // omver te rijden objecten, per soort
    for (auto& k : world.movableKinds) movableGpu.push_back(r.upload(ar, {&k.mesh}));
    std::vector<std::vector<Renderer::GpuBatch>> boardGpu;  // startbord, per frame
    for (auto& b : world.startBoard) boardGpu.push_back(r.upload(ar, {&b}));
    bool showWalls = o.showWalls;

    Race race;
    if (!race.setup(ar, o.data, o.league, o.etappe, o.car, o.opponents, o.skill, world, err)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "auto: %s\n", err.c_str()); return RaceExit::Back;
    }
    if (!o.traffic) { race.trafficOn = false; race.traffic.clear(); }
    if (!o.police) { race.policeOn = false; race.cops.clear(); }
    if (o.vacation) {  // garage-tune-ups (upgrade-niveaus), schade en turbo uit de vorige etappe
        PhysParams& pp = race.racers[0].phys;
        float mass = pp.mass, inertia = pp.inertia;
        loadPhys(o.data, o.league, o.car, pp, o.upMotor, o.upTires, o.upGearbox, o.upBrakes);
        pp.mass = mass; pp.inertia = inertia;
        race.damage = o.startDamage;
        race.turbo = o.startTurbo;
        race.sunnies = o.startSunnies;  // Vakantie Race: teller begint bij je saldo (Lars)
    }
    std::vector<std::vector<Renderer::GpuBatch>> carGpus;  // per racer
    for (auto& rc : race.racers) {
        std::vector<const Batch*> cb;
        for (auto& b : rc.model.parts) cb.push_back(&b);
        carGpus.push_back(r.upload(ar, cb));
    }
    std::vector<std::vector<Renderer::GpuBatch>> trafficGpus;  // verkeer, per soort
    for (auto& k : race.trafficKinds) {
        std::vector<const Batch*> cb;
        for (auto& b : k.parts) cb.push_back(&b);
        trafficGpus.push_back(r.upload(ar, cb));
    }
    std::vector<std::vector<Renderer::GpuBatch>> trailerGpus, attachGpus;  // per racer / per soort
    for (auto& rc : race.racers) {
        std::vector<const Batch*> cb;
        for (auto& b : rc.trailer.model.parts) cb.push_back(&b);
        trailerGpus.push_back(rc.trailer.on ? r.upload(ar, cb) : std::vector<Renderer::GpuBatch>());
    }
    for (auto& k : race.attachKinds) {
        std::vector<const Batch*> cb;
        for (auto& b : k.parts) cb.push_back(&b);
        attachGpus.push_back(r.upload(ar, cb));
    }
    const CarModel& carModel = race.racers[0].model;
    SDL_Log("camera: auto %d halfLength %.1f halfWidth %.1f", o.car, carModel.halfLength, carModel.halfWidth);
    hud.setTrack(r, world.roadCenters);
    // Verloop: rijden → finish ("RACE OVER", 4 s, autopiloot neemt over) → uitslag (A = opnieuw)
    // Verloop: aftellen → rijden → finish ("RACE OVER", 4 s, autopiloot neemt over) → uitslag (A = opnieuw)
    // Aftellen. Startbord-frames (c_go1..8): 0 uit, 1–4 pijlen > < groeien naar binnen, 5/6/7 = "1"/"2"/"3".
    // Timing is een reconstructie (niet uit de code): 0 s START_ENGINES, 0,5–2 s pijlen, 1 s motor
    // start, 2/3/4 s "3"/"2"/"1", 5 s GO + vrijgeven (pijlen knipperen 2 s, blijven daarna aan).
    enum class Phase { Countdown, Racing, Over, Results } phase = Phase::Countdown;
    const float kGoTime = 5.f;
    bool engineStarted = false;
    float phaseTime = 0;
    bool restartPressed = false;
    SoundTypes sndTypes;
    EngineSound engineSnd;
    std::vector<EngineSound> oppSnd;
    AmbientSounds ambient;  // omgevingsgeluiden (World::soundSpots)
    Effects effects;        // vonken en rook/stof (effects.h)
    TouchPad touch;         // aanraakknoppen (touch.h)
    int touchW = 1, touchH = 1;  // tekengrootte (voor vingerposities)
    std::vector<float> fxAcc;  // per racer: nog uit te stoten wolkjes
    // Stemmen van tegenstanders (car_snd.cpp, spreekwachtrij FUN_00412230 — één fragment tegelijk):
    // RAC<n>C*.WAV bij een botsing met de speler (FUN_004109d0, verzoek 6), RAC<n>P*.WAV als de speler
    // ingehaald wordt (de racer die nu net vóór hem zit, FUN_0040a650 verzoek 7), HORN<n+1> als de speler
    // inhaalt (de racer die nu net achter hem zit, verzoek 8). n = personage (static.ini [charN] indexingame).
    struct RacerVoice { std::vector<int> coll, pass; int horn = -1; };
    std::vector<RacerVoice> rvoice;
    float collVol = 1, passVol = 1, hornVol = 1, speechUntil = 0;
    int lastPlayerPos = -1;
    HitSounds hitSnd;
    int juichSample = -1; float juichVol = 0.8f;
    int startEnginesSample = -1, goSample = -1; float startEnginesVol = 0.95f, goVol = 0.95f;
    std::map<std::string, std::pair<int, float>> fx;  // geluidstype → (sample, volume), op aanvraag geladen
    auto playFx = [&](const std::string& type, bool loop = false, int group = Audio::GroupFx) {
        auto it = fx.find(type);
        if (it == fx.end()) {
            int s = -1; float v = 0.9f;
            if (const auto* t = sndTypes.find(type)) { s = audio.load(ar, t->file); v = t->volume / 100.f; }
            it = fx.emplace(type, std::make_pair(s, v)).first;
        }
        return audio.play(it->second.first, it->second.second, 1.f, loop, group);
    };
    Ini lang;  // language.ini [NEDERLANDS]: teksten voor meldingen (Bonus.dso OnPickup geeft het id)
    lang.load(o.data + "/language.ini");
    auto text = [&](int id) { std::string s = lang.get("nederlands", std::to_string(id)); while (!s.empty() && s.back() == ' ') s.pop_back(); return s; };
    std::string gameText; float gameTextTime = 0;
    int sirenVoice = -1;
    int turboVoice = -1;
    float freezeFlash = 0;  // aanname: lichtblauw scherm springt naar 60 % en vervaagt in 1 s
    float wrongWayTime = 0;  // zo lang rijdt de speler al tegen de route in (s)
    int lastLapsDone = 0;
    if (!o.mute && audio.isOpen() && sndTypes.load(o.data)) {
        engineSnd.load(ar, o.data, sndTypes, audio, o.car);
        // tegenstanders: eigen motorgeluid (car_snd.ini per auto), op afstand zachter (aanname: zo hoor je ze
        // bij het inhalen; het origineel heeft per auto een geluidsset, de mix voor anderen is niet nagekeken)
        oppSnd.resize(race.racers.size());
        for (size_t i = 0; i < race.racers.size(); i++)
            if (!race.racers[i].player) oppSnd[i].load(ar, o.data, sndTypes, audio, race.racers[i].carIndex);
        {
            Ini st;
            st.load(o.data + "/MenuData/static.ini");
            std::map<int, int> carVoice;
            for (int n = 0; n < 10; n++) {
                std::string v = st.get("char" + std::to_string(n), "indexingame");
                if (!v.empty()) carVoice[std::atoi(v.c_str())] = n;
            }
            if (const auto* t = sndTypes.find("RACER_COLLISION")) collVol = t->volume / 100.f;
            if (const auto* t = sndTypes.find("POSITION_SWITCH")) passVol = t->volume / 100.f;
            rvoice.assign(race.racers.size(), RacerVoice());
            for (size_t i = 0; i < race.racers.size(); i++) {
                if (race.racers[i].player) continue;
                int ci = race.racers[i].carIndex;
                int n = carVoice.count(ci) ? carVoice[ci] : ci;
                char nm[32];
                for (int k = 0; k < 10; k++) {
                    std::snprintf(nm, sizeof nm, "rac%dc%d.wav", n, k);
                    if (ar.has(nm)) rvoice[i].coll.push_back(audio.load(ar, nm));
                    std::snprintf(nm, sizeof nm, "rac%dp%d.wav", n, k);
                    if (ar.has(nm)) rvoice[i].pass.push_back(audio.load(ar, nm));
                }
                if (const auto* t = sndTypes.find("HORN" + std::to_string(n + 1))) {
                    rvoice[i].horn = audio.load(ar, t->file);
                    hornVol = t->volume / 100.f;
                }
            }
        }
        {
            std::vector<std::pair<Vec3, int>> spots;
            for (auto& sp : world.soundSpots) spots.push_back({sp.pos, sp.sound});
            ambient.load(ar, sndTypes, spots, audio);
            SDL_Log("omgevingsgeluiden: %zu", spots.size());
        }
        hitSnd.load(ar, sndTypes, audio);
        if (const auto* t = sndTypes.find("START_ENGINES")) { startEnginesSample = audio.load(ar, t->file); startEnginesVol = t->volume / 100.f; }
        if (const auto* t = sndTypes.find("GO")) { goSample = audio.load(ar, t->file); goVol = t->volume / 100.f; }
        if (const auto* t = sndTypes.find("FINISH_JUICHEN")) { juichSample = audio.load(ar, t->file); juichVol = t->volume / 100.f; }
        std::string track;
        if (playEtappeMusic(ar, o.data, sndTypes, audio, o.etappe, &track) >= 0) SDL_Log("muziek: %s", track.c_str());
    }
    CarState& car = race.racers[0].s;

    SDL_GameController* pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i)) { pad = SDL_GameControllerOpen(i); break; }

    bool autopilot = !o.screenshot.empty();
    float lastThrottle = 0;
    Vec3 camPos = car.pos - car.forward() * 120 + Vec3(0, 50, 0);
    Uint64 last = SDL_GetPerformanceCounter();
    float acc = 0, simTime = 0, titleTimer = 0;
    const float dt = 1.f / 120.f;
    bool running = true;
    int camMode = o.camMode;
    bool camSnap = true;

    bool wasBack = false;
    Vec3 camOffset;
    float fovMul = 1.f;
    std::vector<Renderer::GpuBatch> copGpu, lightGpu;
    RaceExit exitCode = RaceExit::Back;
    bool paused = false, confirmQuit = false;  // pauzemenu (Esc/Start)
    bool pauseShotDone = false; int pausedFrames = 0;
    const float masterVol = audio.master;
    const float testRaceSeconds = std::getenv("VR_RACE_SECONDS") ? std::atof(std::getenv("VR_RACE_SECONDS")) : 0.f;
    while (running) {
        if (testRaceSeconds > 0 && simTime > testRaceSeconds) break;  // test: race na zoveel s verlaten
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            touch.handle(e, touchW, touchH);
            if (e.type == SDL_QUIT) { running = false; exitCode = RaceExit::Quit; }
            bool escPress = (e.type == SDL_KEYDOWN && !e.key.repeat &&
                             (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_AC_BACK)) ||
                            (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_START);
            if (e.type == SDL_APP_WILLENTERBACKGROUND && phase != Phase::Results) paused = true;  // Android: naar achtergrond
            if (paused) {
                // Pauze: elke toets/tik = verder; Esc/Start nog eens = vraag "race beëindigen? (J/N)".
                bool yes = (e.type == SDL_KEYDOWN && !e.key.repeat &&
                            (e.key.keysym.sym == SDLK_j || e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE)) ||
                           (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_A);
                bool no = (e.type == SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym == SDLK_n || e.key.keysym.sym == SDLK_BACKSPACE)) ||
                          (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_B);
                bool tap = e.type == SDL_MOUSEBUTTONDOWN;
                int ww = 1, wh = 1;
                SDL_GetWindowSize(win, &ww, &wh);
                // aanraakvakjes (Hud::buttonRects, tekenpixels; muis/tik in vensterpunten)
                auto hit = [&](size_t i) {
                    if (!tap || i >= hud.buttonRects.size()) return false;
                    float x = e.button.x * (float)touchW / ww, y = e.button.y * (float)touchH / wh;
                    const auto& b = hud.buttonRects[i];
                    float m = touchH * 0.03f;  // iets ruimer dan het zichtbare vakje (vinger)
                    return x >= b[0] - m && x <= b[2] + m && y >= b[1] - m && y <= b[3] + m;
                };
                bool boxes = !hud.buttonRects.empty();
                if (confirmQuit) {
                    if (yes || hit(0) || (tap && !boxes && e.button.x < ww / 2)) running = false;   // ja: terug naar het menu
                    else if (no || escPress || hit(1) || (tap && !boxes && e.button.x >= ww / 2)) { confirmQuit = false; touch.reset(); }
                } else if (escPress || hit(0)) {
                    confirmQuit = true;
                } else if ((e.type == SDL_KEYDOWN && !e.key.repeat) || e.type == SDL_CONTROLLERBUTTONDOWN || tap) {
                    paused = false;  // verder racen
                }
                continue;
            }
            if (escPress) {
                if (phase == Phase::Results || phase == Phase::Over) running = false;  // na de race: terug
                else { paused = true; confirmQuit = false; }
                continue;
            }
            // terugzetten en camera: per beeld uit de knoptoewijzing (hieronder)
            if ((e.type == SDL_KEYDOWN && !e.key.repeat &&
                 (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE)) ||
                (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_A))
                restartPressed = true;
            // uitslag: ook tikken/klikken = verder (telefoon zonder knoppen bleef hier anders hangen)
            if (phase == Phase::Results && (e.type == SDL_FINGERDOWN || (e.type == SDL_MOUSEBUTTONDOWN && e.button.which != SDL_TOUCH_MOUSEID)))
                restartPressed = true;
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_l && !e.key.repeat) showWalls = !showWalls;
            if (e.type == SDL_CONTROLLERBUTTONDOWN) {  // diagnose: welke knop komt er binnen (logcat)
                SDL_Log("knop %s", SDL_GameControllerGetStringForButton((SDL_GameControllerButton)e.cbutton.button));
            }
            if (e.type == SDL_CONTROLLERDEVICEADDED && !pad) {
                pad = SDL_GameControllerOpen(e.cdevice.which);
                if (pad) SDL_Log("gamepad gevonden: %s", SDL_GameControllerName(pad));
            }
            if (e.type == SDL_CONTROLLERBUTTONDOWN) SDL_Log("knop %d", e.cbutton.button);
            if (e.type == SDL_KEYDOWN) SDL_Log("toets %s", SDL_GetKeyName(e.key.keysym.sym));
        }
        Uint64 now = SDL_GetPerformanceCounter();
        float frame = std::min(0.1f, (float)(now - last) / (float)SDL_GetPerformanceFrequency());
        last = now;
        if (autopilot) frame = 1.f / 60.f;  // deterministisch voor schermafdrukken

        CarInput in;
        const Uint8* k = SDL_GetKeyboardState(nullptr);
        // knoptoewijzing (opties → Instellen, TfrmKeySettings): één toets en één gamepadinvoer per functie
        const Settings& cs = gSettings;
        auto ctl = [&](int c) {
            float v = (cs.keys[c] > 0 && cs.keys[c] < SDL_NUM_SCANCODES && k[cs.keys[c]]) ? 1.f : 0.f;
            return std::max(v, padValue(pad, cs.pads[c]));
        };
        // ook de "andere" Ctrl/Alt/Shift tellen mee (game.ini kent alleen VK_CONTROL/VK_MENU)
        auto twin = [&](int c) {
            int sc = cs.keys[c];
            int t = sc == SDL_SCANCODE_LCTRL ? SDL_SCANCODE_RCTRL : sc == SDL_SCANCODE_RCTRL ? SDL_SCANCODE_LCTRL
                  : sc == SDL_SCANCODE_LALT ? SDL_SCANCODE_RALT : sc == SDL_SCANCODE_RALT ? SDL_SCANCODE_LALT
                  : sc == SDL_SCANCODE_LSHIFT ? SDL_SCANCODE_RSHIFT : sc == SDL_SCANCODE_RSHIFT ? SDL_SCANCODE_LSHIFT : -1;
            return t >= 0 && k[t];
        };
        auto on = [&](int c) { return ctl(c) > 0.5f || twin(c); };
        in.throttle = std::max(ctl(Settings::Gas), twin(Settings::Gas) ? 1.f : 0.f);
        in.brake = std::max(ctl(Settings::Brake), twin(Settings::Brake) ? 1.f : 0.f);
        in.turbo = on(Settings::Turbo);
        in.handbrake = on(Settings::Handbrake);
        bool hornDown = on(Settings::Horn);
        bool steerL = on(Settings::Left), steerR = on(Settings::Right);  // digitaal sturen (toetsen, knoppen, touch)
        float stick = 0;  // analoge linkerstick
        if (pad) {
            // linkerstick stuurt altijd analoog; R2/L2 geven analoog gas/rem zolang ze niet aan iets anders zijn toegewezen
            float sx = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.f;
            if (std::fabs(sx) > 0.15f) {
                // dode zone 0,15, daarna 0..1 met een curve (opties: Stick): 100 = lineair, 50 = kwadratisch,
                // 0 = derde macht; helemaal opzij blijft vol stuur
                float m = (std::fabs(sx) - 0.15f) / 0.85f;
                float pw = 1.f + 2.f * (1.f - gSettings.stickSens / 100.f);
                stick = std::copysign(std::pow(std::min(1.f, m), pw), sx);
            }
            auto freeAxis = [&](int ax) {
                for (int c = 0; c < Settings::CtlCount; c++) if (cs.pads[c] == Settings::kPadAxis + ax) return false;
                return true;
            };
            if (freeAxis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) in.throttle = std::max(in.throttle, padValue(pad, Settings::kPadAxis + SDL_CONTROLLER_AXIS_TRIGGERRIGHT));
            if (freeAxis(SDL_CONTROLLER_AXIS_TRIGGERLEFT)) in.brake = std::max(in.brake, padValue(pad, Settings::kPadAxis + SDL_CONTROLLER_AXIS_TRIGGERLEFT));
        }
        {   // camera en terugzetten: bij indrukken (flank), ook als ze op een trigger zitten
            static bool prevCam = false, prevRec = false;
            bool cam = !paused && on(Settings::Camera), rec = !paused && on(Settings::Recover);
            if (cam && !prevCam) { camMode = (camMode + 1) % 3; camSnap = true; }
            if (rec && !prevRec && phase == Phase::Racing) race.recoverPlayer();
            prevCam = cam; prevRec = rec;
        }
        touch.update(gSettings.touchAlways || o.touchTest, pad != nullptr);
        if (touch.active()) {  // aanraakknoppen (eigen toevoeging)
            steerL = steerL || touch.held(TouchPad::Left);
            steerR = steerR || touch.held(TouchPad::Right);
            if (touch.held(TouchPad::Gas)) in.throttle = 1;
            if (touch.held(TouchPad::Brake)) in.brake = 1;
            in.turbo = in.turbo || touch.held(TouchPad::Turbo);
            in.handbrake = in.handbrake || touch.held(TouchPad::Handbrake);
            hornDown = hornDown || touch.held(TouchPad::Horn);
            if (touch.pressed(TouchPad::Camera)) { camMode = (camMode + 1) % 3; camSnap = true; }
            if (touch.pressed(TouchPad::Recover) && phase == Phase::Racing) race.recoverPlayer();
            if (touch.pressed(TouchPad::Pause) && !paused) {
                if (phase == Phase::Results || phase == Phase::Over) running = false;
                else { paused = true; confirmQuit = false; touch.reset(); }
            }
        }
        {   // Digitaal sturen zoals het origineel (FUN_004566c0 + CInputDevice FUN_004b7d..): CarLeft/CarRight zijn
            // elk een waarde 0..1 die per seconde oploopt met 1,1 (|v| < 5 m/s) tot 0,5 (|v| > 75 m/s), lineair
            // daartussen, en na loslaten zakt met 1,1/s; stuur = (rechts − links). De stick stuurt direct (FUN_00456b60).
            static float rampL = 0, rampR = 0;
            static const bool instant = std::getenv("VR_STEER_INSTANT") != nullptr;  // oude gedrag, om te vergelijken
            float dtIn = paused ? 0.f : frame;
            float v = std::fabs(car.speed);
            float up = v < 5.f ? 1.1f : v > 75.f ? 0.5f : 1.1f - (v - 5.f) * (0.6f / 70.f);
            auto ramp = [&](float& r, bool held) {
                r = instant ? (held ? 1.f : 0.f) : held ? std::min(1.f, r + up * dtIn) : std::max(0.f, r - 1.1f * dtIn);
            };
            static float holdA = -1, holdB = -1;  // test: VR_TEST_STEER=a,b houdt rechts vast van a tot b s (racetijd)
            static bool holdInit = [&] { if (const char* e = std::getenv("VR_TEST_STEER")) std::sscanf(e, "%f,%f", &holdA, &holdB); return true; }();
            (void)holdInit;
            if (holdA >= 0 && simTime >= holdA && simTime < holdB) steerR = true;
            ramp(rampL, steerL); ramp(rampR, steerR);
            if (holdA >= 0 && dtIn > 0 && simTime >= holdA - 0.1f && simTime < holdB + 1.5f) {
                static float nextLog = 0;
                if (simTime >= nextLog) { nextLog = simTime + 0.1f; SDL_Log("stuurtest t=%.2f v=%.1f m/s stuur %.2f", simTime, v, rampR - rampL); }
            }
            in.steer = rampR - rampL;
            if (stick != 0 && !steerL && !steerR) { in.steer = stick; rampL = rampR = 0; }
            if (phase != Phase::Racing && phase != Phase::Countdown) rampL = rampR = 0;
        }
        {   // toeter (actie CarHorn → FUN_0043ca10("HORN2")): bij indrukken, niet over zichzelf heen
            static bool hornWas = false;
            static int hornSample = -2;
            static float hornUntil = 0;
            if (hornSample == -2) {
                hornSample = -1;
                if (const auto* t = sndTypes.find("HORN2")) hornSample = audio.load(ar, t->file);
            }
            float nowS = SDL_GetTicks() / 1000.f;
            if (hornDown && !hornWas && hornSample >= 0 && nowS >= hornUntil && phase == Phase::Racing) {
                audio.play(hornSample, 1.f);
                hornUntil = nowS + audio.sampleSeconds(hornSample) * 0.8f;
            }
            hornWas = hornDown;
        }

        if (const char* ca = std::getenv("VR_CRASH_AT")) {  // test: op dit moment een harde klap (auto stuitert terug)
            static bool crashed = false;
            if (!crashed && simTime > std::atof(ca)) { crashed = true; car.vLong = -1.0f * car.vLong; car.speed = car.vLong; }  // volledig terugstuiteren
        }
        if (const char* sp = std::getenv("VR_SPIN_AT")) {  // test: op dit moment de speler 125° draaien (scharen)
            static bool spun = false;
            if (!spun && simTime > std::atof(sp)) { spun = true; car.yaw += 2.2f; }
        }
        static const float testPause = std::getenv("VR_TEST_PAUSE") ? std::atof(std::getenv("VR_TEST_PAUSE")) : 0.f;
        if (testPause > 0 && simTime > testPause && !paused && !pauseShotDone) {  // test: pauzeren (+ vraag)
            paused = true; confirmQuit = std::getenv("VR_TEST_CONFIRM") != nullptr;
        }
        if (paused) frame = 0;  // pauze: tijd staat stil
        audio.master = paused ? 0.f : masterVol;  // en geluid uit
        acc += frame;
        while (acc >= dt) {
            if (phase != Phase::Countdown)  // FreezeRacers: tijdens het aftellen staat iedereen stil
                race.step(in, autopilot || race.playerFinished(), dt);
            lastThrottle = in.throttle;
            acc -= dt; simTime += dt;
        }

        // Camera's (afgestemd op schermafdrukken van het origineel):
        //   0 dichtbij: hoog en dicht achter de auto, schuin naar beneden
        //   1 ver: verder weg en hoger
        //   2 eerste persoon: op bumperhoogte, auto niet zichtbaar
        // Achteruitkijken (knoptoewijzing, standaard B / L1 ingedrukt): camera vóór de auto, kijkt terug naar de auto;
        // in eerste persoon: vanaf de achterkant naar achteren. Afstanden schalen mee (aanname).
        bool back = o.lookBack || on(Settings::LookBack);
        if (back != wasBack) camSnap = true;
        wasBack = back;
        Vec3 f = car.forward();
        Vec3 dir = back ? f * -1.f : f;  // kijkrichting
        float L = carModel.halfLength;
        Vec3 lookAt;
        if (camMode == 2) {
            camPos = car.pos + dir * (L * 0.8f) + car.up * 13.f;
            lookAt = camPos + dir * 100.f + car.up * -4.f;
        } else {
            // Origineel (FUN_004270b0, camera 5 + autonummer): positie vast t.o.v. de auto (x, hoogte, z) in
            // eenheden: Ami (0,38,−120), camper (0,45,−85), 2CV (0,38,−120), Volvo (0,30,−60), Jeep (0,38,−90),
            // Ferrari (0,30,−60); doel = auto + (0,10,0). Auto's met aanhanger (Ami, 2CV, Jeep) en de camper
            // hebben de camera dus verder weg. Het origineel kijkt met ~81° verticaal veel breder dan wij (57°),
            // daarom zijn onze afstanden afgestemd op schermafdrukken van de Ferrari en schalen de andere auto's
            // mee in de verhouding van het origineel (aanname: Z3/DeLorean als Ferrari).
            static const float origY[8] = {38, 45, 38, 30, 38, 30, 30, 30}, origZ[8] = {120, 85, 120, 60, 90, 60, 60, 60};
            // 29-11: nu met de originele getallen zelf (eenheden) en de originele beeldhoek (zie proj hieronder):
            // dichtbij = eigen camera van de auto, ver = camera 0 (0,38,−120) of 1,3× de eigen als die al zo ver is
            // (aanname), achteruit = camera 4 (0,23,+65). Doel = auto + (0,10,0) (FUN_0047f390).
            int ci = std::clamp(o.car, 0, 7);
            float d, hgt;
            if (back) { d = 65.f; hgt = 23.f; }
            else {
                d = origZ[ci]; hgt = origY[ci];
                if (camMode == 1) {
                    if (d < 120.f) { d = 120.f; hgt = 38.f; }
                    else { d *= 1.3f; hgt *= 1.2f; }
                }
            }
            Vec3 wantCam = car.pos - dir * d + Vec3(0, hgt, 0);
            // Vertraging t.o.v. de auto (niet de wereld): anders zakt een camera vóór
            // een rijdende auto naar de auto toe. Alleen draaien loopt iets achter.
            float a = camSnap ? 1.f : 1.f - std::exp(-frame * 8.f);
            camOffset = camOffset + ((wantCam - car.pos) - camOffset) * a;
            camPos = car.pos + camOffset;
            // Het origineel heeft geen botsing van de camera. Wij houden hem boven de grond, maar zoeken alleen
            // vlakken ónder de camera: anders telt het dak van een tunnel als grond en vliegt de camera erboven.
            float gy;
            if (world.groundHeight(camPos.x, camPos.z, camPos.y + 5.f, gy) && camPos.y < gy + 10) camPos.y = gy + 10;
            // Onder een dak (tunnel, viaduct: vlak boven de auto) blijft de camera eronder (dak ~1,5 m dik, aanname).
            float top;
            if (world.groundHeight(camPos.x, camPos.z, car.pos.y + 150.f, top) && top > car.pos.y + 25.f &&
                camPos.y > top - 15.f)
                camPos.y = std::max(car.pos.y + 10.f, top - 15.f);
            lookAt = car.pos + Vec3(0, 10.f, 0);  // origineel: doel = auto + 1 m omhoog
            // Camerabotsing met decor (eigen toevoeging, op verzoek van Lars; het origineel heeft er geen): straal van
            // net boven de auto naar de camera (+0,8 m speling). Raakt hij weg of decor, dan schuift de camera meteen
            // naar voren tot vóór het raakpunt; daarna glijdt hij rustig terug (~0,5 s). Niet dichter dan 1,5 m.
            static float camPull = 1.f;
            static const bool camCol = !std::getenv("VR_NO_CAMCOL");
            if (camCol) {
                Vec3 from = car.pos + Vec3(0, 12.f, 0), off = camPos - from;
                float len = length(off), want = 1.f;
                if (len > 1.f) {
                    Vec3 dn = off * (1.f / len);
                    float hit = world.cameraRay(from, camPos + dn * 8.f);  // fractie van len + 8
                    if (std::getenv("VR_CAMDBG")) {
                        static int k = 0;
                        if (k++ % 60 == 0) {
                            std::printf("cam len %.0f hit %.2f omlaag %.2f\n", len, hit, world.cameraRay(camPos, camPos - Vec3(0, 200, 0)));
                            std::fflush(stdout);
                        }
                    }
                    if (hit < 1.f) {
                        if (std::getenv("VR_CAMDBG")) { static int n = 0; if (n++ % 30 == 0) std::printf("camhit %.2f %s\n", hit, world.cameraLastHit().c_str()); std::fflush(stdout); }
                        float dist = hit * (len + 8.f) - 8.f;
                        want = std::clamp(dist / len, std::min(1.f, 15.f / len), 1.f);
                    }
                }
                if (camSnap || want < camPull) camPull = want;
                else camPull = std::min(want, camPull + frame * 2.f);
                camPos = from + off * camPull;
            }
        }
        camSnap = false;

        int w, h;
        SDL_GL_GetDrawableSize(win, &w, &h);
        // fovMul (per race): fast-forward: ChangeFOV(1,2) (Bonus.dso), vloeiend
        fovMul += ((race.fastTime > 0 ? 1.2f : 1.f) - fovMul) * std::min(1.f, frame * 4.f);
        // Beeldhoek origineel (FUN_00486250): fov π·0,45, half 40,5° (constante 0x4e0470 = 0,5) = 81° horizontaal op
        // 4:3; klopt met een schermafdruk (Jeep 12,8 % van de beeldbreedte bij camera (0,38,−90)). Wij houden de
        // horizontale beeldhoek gelijk: op 4:3 precies het origineel (65° verticaal), op breedbeeld iets minder hoog.
        // Beeld 4:3 (optiesmenu, eigen optie): de race in de originele beeldverhouding in het midden, zwarte balken
        // links en rechts; HUD binnen dat vlak, aanraakknoppen over het hele scherm (dus deels in de balken).
        static const bool force43 = std::getenv("VR_ASPECT43") != nullptr;
        int vx = 0, vw = w;
        if (((fromMenu && gSettings.aspect43) || force43) && (long)w * 3 > (long)h * 4) { vw = h * 4 / 3; vx = (w - vw) / 2; }
        float aspect = (float)vw / (float)std::max(h, 1);
        float fovY = 2.f * std::atan(0.8541f / std::max(aspect, 0.5f));
        Mat4 proj = Mat4::perspective(fovY * fovMul, aspect, 2.f, 20000.f);
        if (const char* vc = std::getenv("VR_CAM")) {  // test: camera op x,y,z kijkend naar tx,ty,tz (originele assen)
            float c[6] = {0, 0, 0, 0, 0, 0};
            if (std::sscanf(vc, "%f,%f,%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]) == 6) {
                camPos = Vec3(c[0], c[1], -c[2]); lookAt = Vec3(c[3], c[4], -c[5]);
            }
        }
        if (const char* bv = std::getenv("VR_BONUS_VIEW")) {  // test: camera bij de eerste bonus van elke soort
            // laat bonus van de soorten naast elkaar zien: kijk naar de eerste plek van soort N
            int want = std::atoi(bv);
            for (size_t b = 0; b < world.bonuses.size(); b++)
                if (world.bonuses[b].kind == want) {
                    Vec3 p = world.bonuses[b].pos;
                    camPos = p + Vec3(40.f, 25.f, 40.f); lookAt = p + Vec3(0, 8.f, 0);
                    static bool said = false;
                    if (!said) { said = true; std::printf("bonus %d = %s\n", want, world.bonusKinds[want].anim.c_str()); }
                    break;
                }
        }
        Mat4 view = Mat4::lookAt(camPos, lookAt, {0, 1, 0});
        // Weergave (optiesmenu): de wereld op 50/75/100 % van de schermresolutie tekenen en opschalen; de HUD
        // blijft op volle resolutie. Origineel: schermresolutie 320×200/640×480/800×600 (RASER.INI resolution).
        float rs = fromMenu ? gSettings.renderScale() : 1.f;
        if (const char* e = std::getenv("VR_RENDER_SCALE")) rs = (float)std::atof(e);
        rs = std::clamp(rs, 0.25f, 1.f);
        int sw = std::max(1, (int)std::lround(vw * rs)), sh = std::max(1, (int)std::lround(h * rs));
        static GLuint sceneFbo = 0, sceneColor = 0, sceneDepth = 0;
        static int fboW = 0, fboH = 0;
        bool scaled = rs < 0.999f || vx > 0;  // ook bij 4:3: via de framebuffer naar het middenvlak
        if (scaled) {
            if (!sceneFbo) { glGenFramebuffers(1, &sceneFbo); glGenRenderbuffers(1, &sceneColor); glGenRenderbuffers(1, &sceneDepth); }
            glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo);
            if (fboW != sw || fboH != sh) {
                fboW = sw; fboH = sh;
                glBindRenderbuffer(GL_RENDERBUFFER, sceneColor);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, sw, sh);
                glBindRenderbuffer(GL_RENDERBUFFER, sceneDepth);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, sw, sh);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sceneColor);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, sceneDepth);
            }
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                glBindFramebuffer(GL_FRAMEBUFFER, 0); scaled = false; sw = w; sh = h; vx = 0; vw = w;
            }
        }
        r.begin(sw, sh, proj * view, {0.55f, 0.7f, 0.85f}, 2500.f, 9000.f);
        r.drawSky(skyGpu, camPos);
        {   // Kijkafstand zoals het origineel (game.ini [OPTIONS] visiblechunks = 30, min. 10): weg en vaste objecten
            // alleen in een venster van visiblechunks baanstukken. Begin (FUN_00439c80): camera kijkt met de baan mee
            // (cos > 0,5736 = 55°) → 2 stukken achter de camera; dwars → de helft ervoor/erachter; terug → andersom.
            // Weg FUN_0047c230/FUN_0047caf0 en objecten FUN_00475100 tekenen begin..begin+visiblechunks (met omslag).
            static int vis = [&] {
                Ini g; int v = 30;
                if (g.load(o.data + "/game.ini")) { std::string t = g.get("options", "visiblechunks"); if (!t.empty()) v = std::atoi(t.c_str()); }
                if (const char* e = std::getenv("VR_VISIBLE_CHUNKS")) v = std::atoi(e);
                return std::max(10, v);
            }();
            int N = (int)world.chunkPos.size();
            if (N > 1 && vis < N) {
                int cc = 0; float best = 1e30f;  // camerachunk: dichtstbijzijnde .pmp-positie
                for (int c = 0; c < N; c++) {
                    Vec3 q = world.chunkPos[c] - camPos;
                    float dd = q.x * q.x + q.y * q.y + q.z * q.z;
                    if (dd < best) { best = dd; cc = c; }
                }
                Vec3 dir = world.chunkPos[(cc + 1) % N] - world.chunkPos[cc], fw = lookAt - camPos;
                float dl = length(dir), fl = length(fw);
                float dt = (dl > 0 && fl > 0) ? dot(dir, fw) / (dl * fl) : 1.f;
                int start = dt > 0.5736f ? cc - 2 : dt < -0.5736f ? cc - vis + 2 : cc - vis / 2;
                if (start < 0) start += N - 1;
                int end = start + vis;
                if (end >= N) r.setChunkWindow(start, N - 1, 0, end - N);
                else r.setChunkWindow(start, end, 0, -1);
            }
        }
        r.draw(worldGpu, Mat4::identity());
        r.clearChunkWindow();
        if (!movers.empty()) {  // bovenkant graafmachine (type 3) en random verkeer (type 6), zie PathMover
            int nch = std::max(1, world.chunkCount), pc = (int)(race.racers[0].ai.next % (size_t)nch);
            for (auto& pm : movers) {
                bool inside = pm.begin <= pm.end ? (pc >= pm.begin && pc <= pm.end) : (pc >= pm.begin || pc <= pm.end);
                if (pm.type == 6) {
                    // venster ±3 chunks ruimer (sommige vensters zijn één chunk); een lopende rit maakt hij af (aannames)
                    int b = pm.begin - 3, e = pm.end + 3;
                    bool act = b <= e ? (pc >= b && pc <= e) : (pc >= b || pc <= e);
                    if (pm.runStart >= 0 && simTime - pm.runStart >= pm.period) pm.runStart = -1;
                    if (pm.runStart < 0 && act && !trafficGpus.empty()) {
                        pm.runStart = simTime;
                        pm.model = std::rand() % (int)trafficGpus.size();
                    }
                    if (pm.runStart < 0 || pm.model >= (int)trafficGpus.size()) continue;
                    // positie langs de route op booglengte
                    float total = 0; std::vector<float> segL;
                    for (size_t k = 1; k < pm.pts.size(); k++) { segL.push_back(length(pm.pts[k] - pm.pts[k - 1])); total += segL.back(); }
                    float dist = std::clamp((simTime - pm.runStart) / pm.period, 0.f, 1.f) * total;
                    size_t sg = 0;
                    while (sg + 1 < segL.size() && dist > segL[sg]) { dist -= segL[sg]; sg++; }
                    Vec3 a = pm.pts[sg], b2 = pm.pts[sg + 1];
                    Vec3 p = a + (b2 - a) * (segL[sg] > 1e-3f ? dist / segL[sg] : 0.f);
                    Vec3 pr(p.x, p.y, -p.z), dr(b2.x - a.x, 0, -(b2.z - a.z));
                    float gy;
                    if (world.driveHeight(pr.x, pr.z, pr.y, gy)) pr.y = gy;  // ook over een brugdek
                    if (length(dr) < 1e-3f) continue;
                    Vec3 fw = normalize(dr), up{0, 1, 0}, rt = cross(fw, up);
                    r.draw(trafficGpus[pm.model], Mat4::basis(rt, up, fw * -1.f, pr));
                    continue;
                }
                if (moverGpu.empty() || !inside) continue;
                float u = std::fmod(simTime, pm.period) / pm.period * (float)(pm.pts.size() - 1);
                int sgm = std::min((int)u, (int)pm.pts.size() - 2);
                float fr = u - (float)sgm;
                Vec3 a = pm.pts[sgm], b = pm.pts[sgm + 1], p = a + (b - a) * fr;
                // koers zoals FUN_0044dfa0: atan2(dz, dx) − π/2 (originele assen), als rotY in graden; zelfde draaiing
                // als vaste objecten (world.cpp): x' = x·cos + z·sin, z' = −x·sin + z·cos, daarna z gespiegeld
                float ang = std::atan2(b.z - a.z, b.x - a.x) - 1.5707963f;
                float ca = std::cos(ang), sa = std::sin(ang);
                Mat4 mm = Mat4::basis(Vec3(ca, 0, sa), Vec3(0, 1, 0), Vec3(-sa, 0, ca), Vec3(p.x, p.y, -p.z));
                r.draw(moverGpu, mm);
            }
        }
        if (showWalls) r.draw(wallGpu, Mat4::identity());
        // Omver te rijden objecten: draaien (yaw) en omvallen (kanteling om de lokale x-as)
        for (size_t i = 0; i < world.movables.size() && i < race.movState.size(); i++) {
            const auto& ms = race.movState[i];
            float ca = std::cos(ms.yaw), sa = std::sin(ms.yaw), ct = std::cos(ms.tilt), st = std::sin(ms.tilt);
            r.draw(movableGpu[world.movables[i].kind],
                   Mat4::basis({ca, 0, sa}, {-st * sa, ct, st * ca}, {-ct * sa, -st, ct * ca}, ms.pos));
        }
        for (auto& [p, t] : race.movHits)  // sound.ini: PION_HIT_CAR (pionb1), PAAL_HIT_CAR (paal)
            if (length(p - car.pos) * 0.1f < 120.f) playFx(t == 2 ? "PION_HIT_CAR" : "PAAL_HIT_CAR");
        race.movHits.clear();
        if (!boardGpu.empty()) {  // startbord
            int f = 0;
            float t = phase == Phase::Countdown ? phaseTime : kGoTime + race.time();
            if (t >= 0.5f) f = 1 + std::min(3, (int)((t - 0.5f) / 0.375f));   // pijlen
            if (t >= 2.f && t < kGoTime) f = 7 - std::min(2, (int)(t - 2.f));  // 3, 2, 1
            if (t >= kGoTime) f = (t < kGoTime + 2.f && ((int)((t - kGoTime) / 0.25f) & 1)) ? 0 : 4;  // GO: knipperen
            if (const char* bf = std::getenv("VR_BOARD_FRAME")) f = std::atoi(bf);  // debug
            f = std::min(f, (int)boardGpu.size() - 1);
            r.draw(boardGpu[f], Mat4::identity());
        }
        // Belichting van voertuigen (origineel FUN_00473c00): kleur = voorgebakken licht van het wegvlak onder
        // de auto (rmp-vertexkleur), vloeiend gevolgd met snelheid dt·(|v|·0,1 + 1), plus het omgevingslicht van
        // de etappe (raser.ini [MAPS] 11–13), max 255. Geldt ook voor aanhanger/onderdelen.
        static std::unordered_map<const CarState*, Vec3> lightMem;
        auto carTint = [&](const CarState& s, float* out) {
            uint8_t c[3]; float gy;
            Vec3 tgt(255, 255, 255);
            if (world.groundHeight(s.pos.x, s.pos.z, s.pos.y + 15.f, gy, nullptr, nullptr, c)) tgt = Vec3(c[0], c[1], c[2]);
            auto it = lightMem.find(&s);
            if (it == lightMem.end()) it = lightMem.emplace(&s, tgt).first;
            else it->second = it->second + (tgt - it->second) * std::min(1.f, frame * (std::fabs(s.speed) * 0.1f + 1.f));
            const Vec3& v = it->second;
            out[0] = std::min(255.f, v.x + world.ambient[0]) / 255.f;
            out[1] = std::min(255.f, v.y + world.ambient[1]) / 255.f;
            out[2] = std::min(255.f, v.z + world.ambient[2]) / 255.f;
            out[3] = 1.f;
        };
        float tint[4];
        // Auto's: lokale -z = voorkant; kantel mee met de grond
        for (size_t i = 0; i < race.racers.size(); i++) {
            const CarState& cs = race.racers[i].s;
            carTint(cs, tint);
            if (i == 0 && camMode == 2) continue;
            Vec3 cf = cs.forward();
            Vec3 up = cs.up, fw = normalize(cf - up * dot(cf, up)), right = cross(fw, up);
            r.draw(carGpus[i], Mat4::basis(right, up, fw * -1.f, cs.pos), tint);
            const Trailer& t = race.racers[i].trailer;
            if (t.on && !(t.blink > 0 && std::fmod(t.blink, 0.2f) < 0.1f)) {  // knipperen na terugzetten
                Vec3 tu = t.up, tf = normalize(t.fwd - tu * dot(t.fwd, tu)), tr = cross(tf, tu);
                r.draw(trailerGpus[i], Mat4::basis(tr, tu, tf * -1.f, t.pos), tint);
            }
            for (auto& a : race.racers[i].attached) {
                if (a.type >= (int)attachGpus.size()) continue;
                Vec3 au = a.up, af = normalize(a.fwd - au * dot(a.fwd, au)), ar2 = cross(af, au);
                r.draw(attachGpus[a.type], Mat4::basis(ar2, au, af * -1.f, a.pos), tint);
            }
        }
        {   // politie
            if (copGpu.empty() && !race.copModel.parts.empty()) {
                std::vector<const Batch*> cb;
                for (auto& b : race.copModel.parts) cb.push_back(&b);
                copGpu = r.upload(ar, cb);
            }
            if (lightGpu.empty() && !race.copLights.parts.empty()) {
                std::vector<const Batch*> cb;
                for (auto& b : race.copLights.parts) cb.push_back(&b);
                lightGpu = r.upload(ar, cb);
            }
            for (auto& cp : race.cops) {
                Vec3 cf = cp.s.forward();
                Vec3 up = cp.s.up, fw = normalize(cf - up * dot(cf, up)), right = cross(fw, up);
                carTint(cp.s, tint);
                r.draw(copGpu, Mat4::basis(right, up, fw * -1.f, cp.s.pos), tint);
                // zwaailicht (FUN_00424440): twee vlekjes op het dak op (∓3,2; 15; −2,8), elk om de
                // verticale as draaiend, het tweede een halve slag verder; alleen tijdens achtervolging
                if (cp.state == Cop::Chase && !lightGpu.empty()) {
                    Vec3 zAx = fw * -1.f;
                    for (int k = 0; k < 2; k++) {
                        float x = k == 0 ? -3.2f : 3.2f, a = cp.lightAngle + (k == 0 ? 3.14159265f : 0.f);
                        Vec3 p = cp.s.pos + right * x + up * 15.f + zAx * 2.8f;
                        Vec3 bx = right * std::cos(a) + zAx * std::sin(a), bz = zAx * std::cos(a) - right * std::sin(a);
                        r.draw(lightGpu, Mat4::basis(bx, up, bz, p));
                    }
                }
            }
        }
        for (auto& tc : race.traffic) {  // verkeer
            if (tc.kind >= (int)trafficGpus.size()) continue;
            Vec3 cf = tc.s.forward();
            Vec3 up = tc.s.up, fw = normalize(cf - up * dot(cf, up)), right = cross(fw, up);
            carTint(tc.s, tint);
            r.draw(trafficGpus[tc.kind], Mat4::basis(right, up, fw * -1.f, tc.s.pos), tint);
        }
        // Bonussen (doorschijnend, dus na alle ondoorzichtige dingen): draaien om de verticale as (aanname: ~115°/s), krimpen 0,3 s na oppakken
        for (size_t b = 0; b < world.bonuses.size(); b++) {
            float taken = b < race.bonusTaken.size() ? race.bonusTaken[b] : -1.f;
            if (taken >= 0.3f) continue;
            float sc = taken < 0 ? 1.f : 1.f - taken / 0.3f;
            const auto& sp = world.bonuses[b];
            float a = simTime * 2.f + sp.yaw + b * 0.7f, ca = std::cos(a) * sc, sa = std::sin(a) * sc;
            // Kleur komt uit de vertexkleuren van het model (verschilt per waarde/soort). Sunnies
            // pulseren zacht in helderheid (aanname; Bonus.dso OnFramecall zet een kleur, waarvan de
            // werking onbekend is — als vaste tint maakte die alle sunnies even oranje).
            float pulse = 0.9f + 0.15f * std::sin(simTime * 6.f + b);
            float sunTint[4] = {pulse, pulse, pulse, 1};
            bool sunny = world.bonusKinds[sp.kind].value > 0;
            r.draw(bonusGpu[sp.kind], Mat4::basis({ca, 0, -sa}, {0, sc, 0}, {sa, 0, ca}, sp.pos), sunny ? sunTint : nullptr);
        }
        {   // effecten (doorschijnend, na de bonussen)
            Vec3 cf = normalize(lookAt - camPos), cr = normalize(cross(cf, Vec3(0, 1, 0))), cu = cross(cr, cf);
            effects.draw(r, ar, camPos, cr, cu);
        }
        // Verloop van de race
        if (phaseTime == 0 && phase == Phase::Countdown) { audio.play(startEnginesSample, startEnginesVol); engineStarted = false; }
        phaseTime += frame;
        if (phase == Phase::Countdown) {
            if (!engineStarted && phaseTime >= 1.f) {
                engineSnd.start(); engineStarted = true;
                for (size_t i = 0; i < oppSnd.size(); i++) if (!race.racers[i].player) oppSnd[i].start(false);
            }
            if (phaseTime >= kGoTime) { audio.play(goSample, goVol); phase = Phase::Racing; phaseTime = 0; }
        } else if (phase == Phase::Racing && race.playerArrested) {
            phase = Phase::Over; phaseTime = 0;  // GEARRESTEERD (language.ini 42), daarna de uitslag
        } else if (phase == Phase::Racing && race.wrecked) {
            phase = Phase::Over; phaseTime = 0;  // TOTAL LOSS (language.ini 40), daarna de uitslag
            playFx("HARD_CAR_HIT1");
        } else if (phase == Phase::Over && phaseTime > 3.f) {
            phase = Phase::Results; phaseTime = 0;
        } else if (phase == Phase::Racing && std::getenv("VR_TEST_FINISH") && phaseTime > std::atof(std::getenv("VR_TEST_FINISH")) &&
                   !race.racers[0].finished) {  // test: speler na S s als gefinisht (uitslagscherm testen)
            race.racers[0].finished = true; race.racers[0].finishTime = race.time();
        } else if (phase == Phase::Racing && race.playerFinished()) {
            // origineel: meteen de golvende vlag met de uitslag (gfx_flag.cpp), het spel loopt door
            phase = Phase::Results; phaseTime = 0;
            audio.play(juichSample, juichVol);
            SDL_Log("finish: positie %d, tijd %.2f s", race.position(0), race.racers[0].finishTime);
        } else if (phase == Phase::Results && restartPressed && phaseTime > 2.f) {
            SDL_Log("uitslag: verder (%s)", fromMenu ? "terug naar het menu" : "opnieuw");
            if (fromMenu) running = false;  // terug naar het menu
            else {
                race.reset(); phase = Phase::Countdown; phaseTime = 0; effects.clear();
                if (o.vacation) { race.damage = o.startDamage; race.turbo = o.startTurbo; race.sunnies = o.startSunnies; }
            }
        }
        restartPressed = false;
        // Geluid: motor van de speler, botsingen in de buurt
        engineSnd.update(car.rpm, car.gear, autopilot ? 1.f : lastThrottle, car.speed);
        for (size_t i = 0; i < oppSnd.size() && i < race.racers.size(); i++) {
            const Racer& R = race.racers[i];
            if (R.player) continue;
            float d = length(R.s.pos - car.pos) * kMetersPerUnit;
            float g = std::clamp(1.f - (d - 4.f) / 50.f, 0.f, 1.f);  // vol tot 4 m, stil vanaf 54 m (aanname)
            oppSnd[i].update(R.s.rpm, R.s.gear, 1.f, R.s.speed, engineStarted ? 0.7f * g * g : 0.f);
        }
        ambient.update(car.pos, frame);
        {   // stemmen en claxons van tegenstanders
            float nowS = SDL_GetTicks() / 1000.f;
            auto speak = [&](int s, float vol, int group) {
                if (s < 0 || nowS < speechUntil) return;  // spreekwachtrij: één tegelijk
                audio.play(s, vol, 1.f, false, group);
                speechUntil = nowS + audio.sampleSeconds(s) + 0.3f;
                SDL_Log("stem tegenstander: sample %d (%.1f s)", s, audio.sampleSeconds(s));
            };
            if (phase == Phase::Racing && !rvoice.empty()) {
                for (int ri : race.playerBumps)
                    if (ri >= 0 && ri < (int)rvoice.size() && !rvoice[ri].coll.empty())
                        speak(rvoice[ri].coll[(size_t)std::rand() % rvoice[ri].coll.size()], collVol, Audio::GroupVoice);
                int pos = race.position(0);
                if (lastPlayerPos > 0 && pos != lastPlayerPos)
                    for (size_t i = 0; i < race.racers.size() && i < rvoice.size(); i++) {
                        if (race.racers[i].player) continue;
                        int rp = race.position((int)i);
                        if (pos > lastPlayerPos && rp == pos - 1 && !rvoice[i].pass.empty())
                            speak(rvoice[i].pass[(size_t)std::rand() % rvoice[i].pass.size()], passVol, Audio::GroupVoice);
                        else if (pos < lastPlayerPos && rp == pos + 1)
                            speak(rvoice[i].horn, hornVol, Audio::GroupFx);
                    }
                lastPlayerPos = pos;
            }
            race.playerBumps.clear();
        }
        for (auto& [p, v] : race.hits) hitSnd.hit(p, v, car.pos);
        race.hits.clear();
        {   // vonken bij botsingen; rook bij slippen op het wegdek, stof op gras/zand (eigen uitwerking, effects.h)
            for (auto& [p, j] : race.sparkHits) if (length(p - car.pos) < 2000.f) effects.sparks(p, j, Vec3(0, 0, 0));
            race.sparkHits.clear();
            if (o.fxTest) {  // test: elke 0,7 s vonken, en steeds rook achter de speler
                static float t = 0; t += frame;
                if (t > 0.7f) { t = 0; effects.sparks(car.pos + car.forward() * 30.f, 20000.f, Vec3(0, 0, 0)); }
            }
            fxAcc.resize(race.racers.size(), 0.f);
            for (size_t i = 0; i < race.racers.size(); i++) {
                const Racer& R = race.racers[i];
                if (length(R.s.pos - car.pos) > 1500.f || R.s.airborne) continue;
                float gy; int kind = -1;
                world.groundHeight(R.s.pos.x, R.s.pos.z, R.s.pos.y + 30.f, gy, nullptr, &kind);
                float sp = std::fabs(R.s.speed);
                // bandenrook: origineel alleen de speler, zodra de slipwaarde > 0 (|vLat|·0,5 ≥ 1), elke 0,1 s een paar
                bool skid = i == 0 && ((std::fabs(R.s.vLat) * 0.5f >= 1.f && kind != LAND) || (o.fxTest && sp > 4.f));
                bool dirt = kind == LAND && sp > 6.f;
                if (!skid && !dirt) { fxAcc[i] = 0; continue; }
                fxAcc[i] += frame * (skid ? 20.f : 14.f);
                Vec3 f = R.s.forward(), rt{-f.z, 0, f.x};
                Vec3 vel = (f * R.s.vLong + rt * R.s.vLat) * 10.f;
                while (fxAcc[i] >= 1.f) {
                    fxAcc[i] -= 1.f;
                    float side = (std::rand() & 1) ? 1.f : -1.f;
                    Vec3 wheel = R.s.pos - f * (R.model.halfLength * 0.6f) + rt * (side * R.model.halfWidth * 0.8f);
                    if (skid) effects.tireSmoke(wheel, vel * 0.6f);
                    else effects.puff(wheel, vel, true);
                }
            }
            if (!paused && phase != Phase::Countdown) {
                // remsporen speler (gfx_skid.cpp): intensiteit = |vLat|·0,5 (max 10), handrem bij |v| > 1 m/s → 10
                const Racer& P = race.racers[0];
                int inten = std::min(10, (int)std::fabs(car.vLat * 0.5f));
                if (in.handbrake && std::fabs(car.vLong) > 1.f) inten = 10;
                if (car.airborne) inten = 0;
                if (o.fxTest) { static float ft = 0; ft = std::fmod(ft + frame, 1.6f); inten = ft < 1.2f ? 10 : 0; }  // test: aan/uit
                Vec3 f = car.forward(), rt{-f.z, 0, f.x};
                Vec3 back = car.pos - f * (P.model.halfLength * 0.6f);
                Vec3 wl = back - rt * (P.model.halfWidth * 0.8f), wr = back + rt * (P.model.halfWidth * 0.8f);
                for (Vec3* w : {&wl, &wr}) {
                    float gy;
                    if (world.groundHeight(w->x, w->z, car.pos.y + 30.f, gy)) w->y = gy + 0.6f;
                }
                effects.skid(inten, wl, wr, rt, frame);
                // losse onderdelen (Par_CarParts) zodra de speler schade oploopt
                static float prevDamage = 0;
                static float partTest = 0;
                bool burst = race.damage > prevDamage + 0.5f;
                if (o.fxTest && (partTest += frame) > 2.f) { partTest = 0; burst = true; }
                if (race.damage < prevDamage) prevDamage = race.damage;
                if (burst && effects.loadParts(ar)) {
                    float gy = car.pos.y;
                    world.groundHeight(car.pos.x, car.pos.z, car.pos.y + 30.f, gy);
                    effects.carParts(car.pos, (f * car.vLong + rt * car.vLat) * 10.f, gy);
                }
                prevDamage = race.damage;
            }
            if (o.fxTest) {  // test: elke 1,5 s kranten vlak vóór de speler
                static float pt = 0;
                static const float every = std::getenv("VR_FX_KIND") ? 0.3f : 1.5f;
                if ((pt += frame) > every) {
                    pt = 0; effects.loadParts(ar);
                    Vec3 fw = car.forward();
                    static int pk = 0; pk = (pk + 1) % 5;
                    if (const char* fk = std::getenv("VR_FX_KIND")) pk = std::atoi(fk);  // test: één soort
                    effects.papers(car.pos + fw * 60.f, fw * car.vLong * 10.f, 12, pk);
                }
            }
            {   // krantendozen (22), vogel- (23) en blademitters (24): rijdt een auto er met > 3 m/s doorheen of langs
                // (straal ≥ 4 m bij vogels/blaadjes), dan vliegen er kranten, vogels of blaadjes op
                // (welke aanroep het origineel precies gebruikt is niet gevonden; per doos 3 s pauze, aanname)
                static std::vector<float> paperCool;
                paperCool.resize(world.paperSpots.size(), 0.f);
                for (size_t k = 0; k < world.paperSpots.size(); k++) {
                    paperCool[k] = std::max(0.f, paperCool[k] - frame);
                    if (paperCool[k] > 0) continue;
                    const auto& sp = world.paperSpots[k];
                    for (auto& R : race.racers) {
                        Vec3 d = R.s.pos - sp.pos; d.y = 0;
                        if (length(d) > sp.radius + R.model.halfWidth || std::fabs(R.s.speed) < 3.f ||
                            std::fabs(R.s.pos.y - sp.pos.y) > 40.f) continue;
                        effects.loadParts(ar);
                        Vec3 fw = R.s.forward(), rtv{-fw.z, 0, fw.x};
                        int n = sp.kind == 1 ? 6 + (int)(std::rand() % 5) : std::clamp((int)(std::fabs(R.s.speed) * 0.6f), 6, 16);
                        Vec3 at = sp.pos;
                        if (sp.kind >= 3) {  // water/modder: spat bij de auto, op de grond (de emitter kan breed zijn)
                            at = R.s.pos; float gy;
                            if (world.groundHeight(at.x, at.z, at.y + 30.f, gy)) at.y = gy;
                        }
                        effects.papers(at, (fw * R.s.vLong + rtv * R.s.vLat) * 10.f, n, sp.kind);
                        // vogels komen niet meteen terug; water/modder spat steeds zolang je erdoor rijdt (aannames)
                        paperCool[k] = sp.kind == 1 ? 12.f : sp.kind >= 3 ? 0.25f : 3.f;
                        break;
                    }
                }
            }
            if (!paused) effects.update(frame);
        }
        for (int k : race.pickups) {  // Bonus.dso OnPickup: effect + geluid + tekst
            const auto& kind = world.bonusKinds[k];
            if (kind.effect == World::Effect::Freeze) freezeFlash = 1.f;
            playFx(kind.sound);
            gameText = text(kind.textId); gameTextTime = 2.f;
        }
        race.pickups.clear();
        // politie: radio bij start achtervolging, megafoon, aanhouding (language.ini 49/50/42)
        for (auto& ev : race.copEvents) {
            bool nearPlayer = ev.racer == 0 || length(ev.pos - car.pos) * 0.1f < 120.f;
            switch (ev.kind) {
                case CopEvent::ChaseStart: if (ev.racer == 0) { playFx("COPRADIO"); gameText = text(6); gameTextTime = 2.f; } break;
                case CopEvent::Megaphone: if (nearPlayer) playFx("MEGA_" + std::to_string(std::rand() % 8)); break;
                // geluid per keer zoals ev_cops.cpp (FUN_00428420): 1 → 1A/1B, 2 → 2A, 3 → 3A/3B
                case CopEvent::Warning1: playFx(std::rand() & 1 ? "ARREST_1B" : "ARREST_1A", false, Audio::GroupVoice); gameText = text(49); gameTextTime = 3.f; break;
                case CopEvent::Warning2: playFx("ARREST_2A", false, Audio::GroupVoice); gameText = text(50); gameTextTime = 3.f; break;
                case CopEvent::Arrested: playFx(std::rand() & 1 ? "ARREST_3B" : "ARREST_3A", false, Audio::GroupVoice); break;
                case CopEvent::AiArrested: if (nearPlayer) playFx("ARREST_1B", false, Audio::GroupVoice); break;
            }
        }
        race.copEvents.clear();
        {   // sirene van de dichtstbijzijnde achtervolgende agent (sound.ini POLITIE_SIRENE)
            float best = 1e9f;
            for (auto& cp : race.cops) if (cp.state == Cop::Chase) best = std::min(best, length(cp.s.pos - car.pos) * 0.1f);
            float vol = best < 200.f ? std::clamp(1.f - best / 200.f, 0.f, 1.f) : 0.f;
            if (vol > 0 && sirenVoice < 0) sirenVoice = playFx("POLITIE_SIRENE", true);
            if (sirenVoice >= 0) {
                if (vol <= 0) { audio.stop(sirenVoice); sirenVoice = -1; }
                else audio.set(sirenVoice, vol * 0.9f, 1.f);
            }
        }
        // turbo: geluid (sound.ini TURBO) zolang actief
        if (race.turboActive && turboVoice < 0) turboVoice = playFx("TURBO", true);
        if (!race.turboActive && turboVoice >= 0) { audio.stop(turboVoice); turboVoice = -1; }
        // laatste ronde (language.ini 45)
        if (race.racers[0].lapsDone != lastLapsDone) {
            lastLapsDone = race.racers[0].lapsDone;
            if (race.laps() > 1 && lastLapsDone == race.laps() - 1) { gameText = text(45); gameTextTime = 2.f; }
            // rondrecord (game.ini LAP_RECORD_E%d_L%d; language.ini 31). Bij één ronde telt alleen het racerecord.
            const Racer& P = race.racers[0];
            int et = o.etappe, lg = std::clamp(o.league, 0, Records::kLeagues - 1);
            if (race.laps() > 1 && lastLapsDone > 0 && et >= 0 && et < Records::kTracks && P.lastLap > 1.f &&
                (gRecords.lap[et][lg] <= 0 || P.lastLap < gRecords.lap[et][lg])) {
                gRecords.lap[et][lg] = P.lastLap; gRecords.save();
                gameText = text(31); gameTextTime = 3.f;  // NIEUW RONDE RECORD
            }
        }
        {   // racerecord en highscore bij de finish (language.ini 30)
            static bool wasFinished = false;
            const Racer& P = race.racers[0];
            if (P.finished && !wasFinished && !race.wrecked && !race.playerArrested) {
                int et = o.etappe, lg = std::clamp(o.league, 0, Records::kLeagues - 1);
                if (et >= 0 && et < Records::kTracks && P.finishTime > 1.f) {
                    bool rec = gRecords.race[et][lg] <= 0 || P.finishTime < gRecords.race[et][lg];
                    if (rec) { gRecords.race[et][lg] = P.finishTime; gameText = text(30); gameTextTime = 3.f; }  // NIEUW RACE RECORD
                    if (race.laps() == 1 && (gRecords.lap[et][lg] <= 0 || P.finishTime < gRecords.lap[et][lg])) gRecords.lap[et][lg] = P.finishTime;
                    if (gRecords.hsTime[et] <= 0 || P.finishTime < gRecords.hsTime[et]) {  // record in het menu
                        gRecords.hsTime[et] = P.finishTime;
                        gRecords.hsName[et] = o.playerName.empty() ? "Speler" : o.playerName;
                    }
                    gRecords.save();
                    SDL_Log("records etappe %d: race %.2f s (record %s), menurecord %.2f s %s", et, P.finishTime,
                            rec ? "nieuw" : "niet", gRecords.hsTime[et], gRecords.hsName[et].c_str());
                }
            }
            wasFinished = P.finished;
        }
        gameTextTime -= frame;
        if (scaled) {  // wereld opschalen naar het scherm
            glBindFramebuffer(GL_READ_FRAMEBUFFER, sceneFbo);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            if (vx > 0) {  // zwarte balken
                glViewport(0, 0, w, h);
                glClearColor(0, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            glBlitFramebuffer(0, 0, sw, sh, vx, 0, vx + vw, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(vx, 0, vw, h);
        }
        {   // HUD
            HudState hs;
            hs.speedKmh = std::fabs(car.vLong) * 3.6f;  // aanname: getoonde km/u = m/s × 3,6
            hs.position = race.position(0);
            hs.racers = (int)race.racers.size();
            const Racer& pl = race.racers[0];
            hs.laps = race.laps();
            hs.lap = std::min(hs.laps, pl.lapsDone + 1);
            hs.lapTime = pl.finished ? pl.lastLap : race.time() - pl.lapStart;
            hs.sunnies = race.sunnies;
            freezeFlash = std::max(0.f, freezeFlash - frame);
            {   // verkeerde kant op (aanname: > 3 m/s tegen de routerichting in, langer dan 1,5 s)
                const auto& rc = world.roadCenters;
                size_t nx = race.racers[0].ai.next;
                bool wrong = false;
                if (rc.size() > 2 && phase == Phase::Racing) {
                    size_t a = nx > 0 ? nx - 1 : 0, b = std::min(rc.size() - 1, a + 1);
                    Vec3 rd = rc[b] - rc[a]; rd.y = 0;
                    Vec3 mv = car.forward() * (car.vLong >= 0 ? 1.f : -1.f);
                    wrong = std::fabs(car.speed) > 3.f && dot(normalize(rd), Vec3(mv.x, 0, mv.z)) < -0.3f;
                }
                wrongWayTime = wrong ? wrongWayTime + frame : 0.f;
            }
            hs.freezeFlash = freezeFlash * 0.6f;
            hs.wrongWay = wrongWayTime > 1.5f || o.forceWrongWay || std::getenv("VR_WRONG_WAY");
            if (const char* ff = std::getenv("VR_FREEZE_FLASH")) hs.freezeFlash = std::stof(ff);  // debug
            hs.damage = race.damage;
            hs.turbo = race.turbo;
            if (const char* d = std::getenv("VR_HUD_DAMAGE")) hs.damage = std::stof(d);  // debug
            if (const char* t = std::getenv("VR_HUD_TURBO")) hs.turbo = std::stof(t);
            if (phase == Phase::Over) hs.banner = text(race.playerArrested ? 42 : 40);  // GEARRESTEERD / TOTAL LOSS
            if (paused) {
                if (!confirmQuit) {
                    hs.pauseTitle = text(24);                                  // PAUZE
                    hs.pauseLines = {text(25), text(26)};
                    std::string stop = pad ? "Start: race stoppen" : "Esc: race stoppen";
                    if (touch.active()) hs.pauseButtons = {stop}; else hs.pauseLines.push_back(stop);
                } else {
                    hs.pauseTitle = text(27);                                  // EINDE
                    hs.pauseLines = {text(28), text(29)};
                    // met aanraakknoppen: aantikbare vakjes om ja en nee (eigen toevoeging)
                    if (touch.active()) hs.pauseButtons = {pad ? "A: ja" : "J: ja", pad ? "B: nee" : "N: nee"};
                    else hs.pauseLines.push_back(pad ? "A: ja   B: nee" : "J: ja   N: nee");
                }
            }
            hs.dt = frame;
            if (gameTextTime > 0) hs.gameText = gameText;

            if (phase == Phase::Results) {
                // binnen: op finishvolgorde; nog onderweg: op huidige positie (tijd --:--:-)
                std::vector<int> order(race.racers.size());
                for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
                std::sort(order.begin(), order.end(), [&](int a, int b) { return race.position(a) < race.position(b); });
                for (int i : order) {
                    const Racer& rc = race.racers[i];
                    hs.results.push_back({rc.carIndex, rc.finishTime, rc.finished, rc.player});
                }
                hs.flagTime = phaseTime;
                if (phaseTime > 2.f) {
                    bool tapHint = touch.active() && !pad;  // telefoon: tikken
                    hs.hint = fromMenu ? (tapHint ? "Tik: verder" : pad ? "A: verder" : "Enter: verder")
                                       : (tapHint ? "Tik: opnieuw" : pad ? "A: opnieuw" : "Enter: opnieuw");
                }
            }
            for (auto& rc : race.racers) hs.radar.push_back({rc.s.pos, rc.player ? 0 : 1});
            for (auto& cp : race.cops) if (cp.state == Cop::Chase) hs.radar.push_back({cp.s.pos, 2});
            for (int p = 1; p <= (int)race.racers.size(); p++)
                for (size_t i = 0; i < race.racers.size(); i++)
                    if (race.position((int)i) == p) hs.standings.push_back({race.racers[i].carIndex, race.racers[i].player});
            hud.draw(r, ar, vw, h, hs);
            for (auto& b : hud.buttonRects) { b[0] += vx; b[2] += vx; }  // naar schermpixels
            glViewport(0, 0, w, h);
            if (!paused && phase != Phase::Results) touch.draw(r, ar, w, h);
        }
        touchW = w; touchH = h;
        SDL_GL_SwapWindow(win);

        {   // elke 5 s: beelden per seconde + invoer in de log (Android: adb logcat -s SDL/APP)
            static float fpsT = 0; static int fpsN = 0;
            fpsT += frame; fpsN++;
            if (fpsT >= 5.f) {
                SDL_Log("fps %.1f, %.0f km/u, gas %.2f rem %.2f stuur %.2f, gamepad: %s", fpsN / fpsT,
                        car.speed * 3.6f, in.throttle, in.brake, in.steer, pad ? SDL_GameControllerName(pad) : "geen");
                fpsT = 0; fpsN = 0;
            }
        }
        titleTimer += frame;
        if (titleTimer > 0.25f) {
            titleTimer = 0;
            char t[160];
            std::snprintf(t, sizeof t, "VakantieRacer – etappe %d – positie %d/%zu – %3.0f km/u – versnelling %d – %4.0f tpm%s",
                          o.etappe, race.position(0), race.racers.size(), car.speed * 3.6f, car.gear, car.rpm,
                          pad ? " – gamepad" : "");
            SDL_SetWindowTitle(win, t);
        }
        // VR_SHOT_AIR=s: schermafdruk zodra de speler s seconden in de lucht is (test sprongen)
        static const float shotAir = std::getenv("VR_SHOT_AIR") ? std::atof(std::getenv("VR_SHOT_AIR")) : 0.f;
        bool airShot = shotAir > 0 && car.airborne && car.airTime >= shotAir;
        if (std::getenv("VR_SHOT_COP"))  // test: schermafdruk als een agent de speler dicht volgt
            for (auto& cp : race.cops)
                if (cp.state == Cop::Chase && cp.target == 0 && cp.chaseTime > 3.f && length(cp.s.pos - car.pos) < 120.f) airShot = true;
        if (paused && std::getenv("VR_TEST_PAUSE") && ++pausedFrames > 3) { airShot = true; pauseShotDone = true; }
        if (autopilot && (airShot || simTime >= (o.seconds > 0 ? o.seconds : 6))) {
            if (airShot) std::printf("in de lucht: %.2f s, vY %.1f m/s\n", car.airTime, car.vY);
            std::vector<uint8_t> px((size_t)w * h * 4);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            std::vector<uint8_t> flip(px.size());
            for (int y = 0; y < h; y++) std::memcpy(&flip[(size_t)y * w * 4], &px[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);
            SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(flip.data(), w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888);
            SDL_SaveBMP(s, o.screenshot.c_str());
            SDL_FreeSurface(s);
            std::printf("schermafdruk %s (%.0f km/u, versn. %d)\n", o.screenshot.c_str(), car.speed * 3.6f, car.gear);
            running = false;
        }
    }
    audio.master = masterVol;
    if (result) {  // uitslag terug naar het menu
        RaceResult& rr = *result;
        rr = RaceResult();
        rr.wrecked = race.wrecked; rr.arrested = race.playerArrested;
        rr.valid = phase == Phase::Results || phase == Phase::Over;
        rr.aborted = !rr.valid;
        rr.playerPos = race.position(0);
        for (int p = 1; p <= (int)race.racers.size(); p++)
            for (size_t i = 0; i < race.racers.size(); i++)
                if (race.position((int)i) == p) {
                    const Racer& rc = race.racers[i];
                    rr.order.push_back({rc.carIndex, rc.finished ? rc.finishTime : race.estimatedFinish((int)i), rc.finished, rc.player});
                }
        rr.sunnies = race.sunnies - (o.vacation ? o.startSunnies : 0);  // alleen wat er deze race bij kwam
        rr.damage = race.damage; rr.turbo = race.turbo;
    }
    // opruimen: geluid stil en vrijgeven, GPU-buffers van deze etappe vrijgeven
    audio.stopAll();
    audio.trimSamples(sampleBase);
    r.release(worldGpu); r.release(skyGpu); r.release(wallGpu); r.release(copGpu); r.release(lightGpu);
    for (auto* v : {&bonusGpu, &movableGpu, &boardGpu, &carGpus, &trafficGpus, &trailerGpus, &attachGpus})
        for (auto& l : *v) r.release(l);
    if (pad) SDL_GameControllerClose(pad);
    return exitCode;
}

int main(int argc, char** argv) {
    Options o;
    std::vector<std::string> args(argv + 1, argv + argc);
#ifdef __ANDROID__
    // Android: data in de app-map op de opslag (adb push … /sdcard/Android/data/<app>/files/data),
    // opties optioneel in files/vracer_args.txt (bv. "--etappe 1 --car 5").
    if (const char* ext = SDL_AndroidGetExternalStoragePath()) {
        o.data = std::string(ext) + "/data";
        std::ifstream af(std::string(ext) + "/vracer_args.txt");
        for (std::string w; af >> w;) args.push_back(w);
    }
#endif
    for (size_t i = 0; i < args.size(); i++) {
        const std::string& a = args[i];
        auto next = [&]() { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (a == "--data") o.data = next();
        else if (a == "--etappe") { o.etappe = std::stoi(next()); o.direct = true; }
        else if (a == "--car") o.car = std::stoi(next());
        else if (a == "--selftest") o.selftest = true;
        else if (a == "--screenshot") o.screenshot = next();
        else if (a == "--seconds") o.seconds = std::stof(next());
        else if (a == "--view") { auto v = next(); o.camMode = v == "ver" ? 1 : v == "fp" ? 2 : 0; }
        else if (a == "--back") o.lookBack = true;
        else if (a == "--walls") o.showWalls = true;
        else if (a == "--opponents") o.opponents = std::stoi(next());
        else if (a == "--traffic") o.traffic = std::stoi(next()) != 0;
        else if (a == "--police") o.police = std::stoi(next()) != 0;
        else if (a == "--skill") o.skill = std::stoi(next());
        else if (a == "--league") o.league = std::stoi(next());
        else if (a == "--player-speed") o.playerSpeed = std::stof(next());
        else if (a == "--mute") o.mute = true;
        else if (a == "--wrongway") o.forceWrongWay = true;
        else if (a == "--fxtest") o.fxTest = true;
        else if (a == "--touch") o.touchTest = true;
        else if (a == "--env") {  // test: omgevingsvariabele zetten (Android heeft geen shell-omgeving), bv. VR_MENU_SCREEN=15
            std::string kv = next();
            size_t eq = kv.find('=');
            if (eq != std::string::npos) setenv(kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str(), 1);
        }
        else if (a == "--testpause") setenv("VR_TEST_PAUSE", next().c_str(), 1);  // test: na S s pauzeren + schermafdruk
        else if (a == "--testconfirm") setenv("VR_TEST_CONFIRM", "1", 1);         // test: met de stopvraag
        else if (a == "--wav") o.wav = next();
        else if (a == "--race") o.raceTest = true;
    }
    Archive ar;
    if (!ar.open(o.data)) {
        std::string msg = "Kan rcs.IMG/rcs.ind niet openen in " + o.data + " (is de ISO gekoppeld / de data gekopieerd?)";
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s\n", msg.c_str());
#ifdef __ANDROID__
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "VakantieRacer", msg.c_str(), nullptr);
#endif
        return 1;
    }
    if (o.skill < 0) o.skill = o.league;
    if (o.selftest && o.raceTest) return raceTest(o, ar);
    if (o.selftest) return selftest(o, ar);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL: %s\n", SDL_GetError()); return 1;
    }
#ifdef VR_GL_DESKTOP
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#ifdef __ANDROID__
    Uint32 winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI;
#else
    Uint32 winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
    SDL_Window* win = SDL_CreateWindow("VakantieRacer", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       1280, 720, winFlags);
    if (!win) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "venster: %s\n", SDL_GetError()); return 1; }
    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    if (!ctx) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "GL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetSwapInterval(1);

    std::string err;
    Renderer r;
    if (!r.init(err)) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s\n", err.c_str()); return 1; }
    Audio audio;
    if (!o.mute) audio.openDevice();
    gSettings.load(o.data);  // optiesmenu: volumes en weergave (renderschaal)
    gRecords.load(o.data);   // records per etappe (menu.ini [HIGHSCORES], game.ini [BEST TIMES], records.ini)
    audio.groupGain[Audio::GroupFx] = Settings::gain(gSettings.fx);
    audio.groupGain[Audio::GroupMusic] = Settings::gain(gSettings.music);
    audio.groupGain[Audio::GroupVoice] = Settings::gain(gSettings.voices);
    Hud hud;
    if (!hud.load(ar, o.data, r, err)) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "HUD: %s\n", err.c_str());
    // Menu (MenuData uit het origineel) tenzij een race direct gevraagd is (--etappe/--screenshot)
    bool useMenu = !o.direct && o.screenshot.empty();
    Menu menu;
    if (useMenu && !menu.load(o.data, r, audio, err)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "menu: %s (direct naar de race)\n", err.c_str());
        useMenu = false;
    }
    // introfilmpje bij het opstarten (data/intro1.mpg); niet bij menutests, tenzij VR_INTRO_SECONDS
    bool menuTest = std::getenv("VR_MENU_SHOT") || std::getenv("VR_MENU_KEYS") || std::getenv("VR_MENU_SCREEN");
    if (useMenu && !std::getenv("VR_NO_INTRO") && (!menuTest || std::getenv("VR_INTRO_SECONDS"))) {
        if (!menu.playIntro(win, r, o.data + "/intro1.mpg")) useMenu = false, o.direct = true;
        if (std::getenv("VR_INTRO_SECONDS")) useMenu = false;  // test: alleen het filmpje
    }
    for (;;) {
        if (useMenu) {
            MenuChoice c = menu.run(win, r);
            if (c.quit) break;
            o.etappe = c.etappe; o.car = c.car; o.league = c.difficulty; o.skill = c.difficulty;
            o.vacation = c.vacation;
            o.upMotor = c.motor; o.upTires = c.tires; o.upGearbox = c.gearbox; o.upBrakes = c.brakes;
            o.startDamage = c.damage; o.startTurbo = c.turbo; o.startSunnies = c.sunnies;
            o.playerName = c.playerName;
            SDL_Log("menu: etappe %d, auto %d, moeilijkheid %d", o.etappe, o.car, c.difficulty);
        }
        RaceResult res;
        RaceExit ex = runRace(o, ar, win, r, audio, hud, useMenu, &res);
        if (useMenu) menu.setResult(res);
        if (ex == RaceExit::Quit || !useMenu) break;
    }
    audio.close();
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
