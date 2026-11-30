// Politie (zie Cop in race.h).
//
// Origineel (ai_cops.cpp, intel.ini, cops.ini):
//   - FUN_00435ec0 leest intel.ini: StopSpeed (7), ChaseTimeEasy/Hard (30/60 s), GiveUpDist (50 chunks),
//     CopsPerPlayerEasy/Hard (1/1), CopsPerRacer (1), [VIOLATIONS] MaxSpeed60/80/120/NoMaxSpeed ×0,25.
//   - FUN_0040abe0 (per agent): racer op chunk agent − 2 en sneller dan de grens → FUN_004062a0
//     (achtervolging). FUN_00409780 zoekt terug naar een zone-trigger (4/5/6/8); in Vakantie Racer
//     staan die niet in de .pmp → standaard 8 = NoMaxSpeed = 12,5 m/s (45 km/u).
//   - cops.ini: tactieken = reeks (actie, getal); per etappe [Track N Tactics] Cop0/Cop1/Default.
//   - language.ini 49/50/42: EERSTE WAARSCHUWING / LAATSTE WAARSCHUWING / GEARRESTEERD;
//     sound.ini COPRADIO, MEGA_0..7, ARREST_*, POLITIE_SIRENE.
// AANNAMES (eigen invulling):
//   - het getal achter een actie = duur in seconden; de reeks begint opnieuw als hij klaar is;
//   - agent rijdt met de spelersfysica van PHYS-index 7 (= Ferrari-waarden; index 8+ is leeg) en de
//     massa uit Car_cfg [traffic] COP0 (1700 kg), navigeert met de rijbaan-AI en krijgt op meer dan
//     30 m afstand +6 m/s² extra tot 50 m/s (inhalen);
//   - aanhouding: racer langzamer dan StopSpeed (7 m/s) met de agent binnen 14 m, na ≥ 3 s achtervolgen;
//     speler 1e/2e keer waarschuwing (4 s stilstaan), 3e keer gearresteerd (race voorbij); AI 6 s stil;
//   - een agent achtervolgt maar één keer; daarna blijft hij staan.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "race.h"

namespace {
enum Action { Beside, Into, Front, Megaphone, Handbrake };
int actionId(const std::string& s) {
    std::string u = lower(s);
    if (u == "beside") return Beside;
    if (u == "into") return Into;
    if (u == "front") return Front;
    if (u == "megaphone") return Megaphone;
    if (u == "handbrake") return Handbrake;
    return -1;
}
}  // namespace

bool Race::setupPolice(const Archive& ar, const std::string& dataDir, int league, int etappe, std::string& err) {
    cops.clear(); copTactics_.clear(); trackTactics_.clear();
    Ini game;
    if (game.load(dataDir + "/game.ini"))
        for (auto* sec : {"general", "game", "options"}) {
            std::string v = game.get(sec, "police");
            if (!v.empty()) { if (std::atoi(v.c_str()) == 0) policeOn = false; break; }
        }
    Ini intel;
    if (intel.load(dataDir + "/intel.ini")) {
        auto g = [&](const char* sec, const char* k, float def) {
            std::string v = intel.get(sec, lower(k));
            return v.empty() ? def : std::stof(v);
        };
        stopSpeed_ = g("general", "StopSpeed", 7);
        chaseTimeEasy_ = g("general", "ChaseTimeEasy", 30);
        chaseTimeHard_ = g("general", "ChaseTimeHard", 60);
        giveUpDist_ = (int)g("general", "GiveUpDist", 50);
        copsPerPlayer_ = (int)g("general", level_ == 0 ? "CopsPerPlayerEasy" : "CopsPerPlayerHard", 1);
        copsPerRacer_ = (int)g("general", "CopsPerRacer", 1);
        noMaxSpeed_ = g("violations", "NoMaxSpeed", 50) * 0.25f;
    }
    Ini ci;
    if (ci.load(dataDir + "/cops.ini")) {
        int n = std::atoi(ci.get("cop tactics", "count").c_str());
        for (int i = 0; i < n; i++) {
            auto p = splitCsv(ci.get("cop tactics", std::to_string(i)));
            std::vector<std::pair<int, float>> t;
            for (size_t q = 0; q + 1 < p.size(); q += 2) {
                int a = actionId(p[q]);
                if (a >= 0) t.push_back({a, std::stof(p[q + 1])});
            }
            copTactics_.push_back(t);
        }
        auto list = splitCsv(ci.get("track " + std::to_string(etappe) + " tactics", "cop0"));
        if (list.empty()) list = splitCsv(ci.get("track " + std::to_string(etappe) + " tactics", "default"));
        for (auto& s : list) {
            int t = std::atoi(s.c_str());
            if (t >= 0 && t < (int)copTactics_.size()) trackTactics_.push_back(t);
        }
    }
    if (copTactics_.empty()) copTactics_.push_back({{Beside, 2}, {Into, 4}});
    if (trackTactics_.empty()) trackTactics_.push_back(0);
    // model en fysica
    Ini cfg;
    float mass = 1700;
    if (cfg.load(dataDir + "/Car_cfg.ini")) {
        auto c = splitCsv(cfg.get("traffic", "0"));  // COP0,MPOLIZEI,…,massa,type
        if (c.size() >= 6) mass = std::stof(c[4]);
    }
    std::string e2;
    if (!loadCar(ar, dataDir, league, "mpolizei", 7, copModel, e2, "gen_anim.ini")) {
        err = "politiemodel: " + e2; return false;
    }
    // zwaailicht: twee platte blauwe lichtvlekjes (FUN_00424440), oplichtend getekend
    if (loadCar(ar, dataDir, league, "coplights", -1, copLights, e2, "gen_anim.ini"))
        for (auto& b : copLights.parts) { b.translucent = true; b.additive = true; }
    loadPhys(dataDir, league, 7, copPhys);
    copPhys.mass = mass;
    float len = 2 * copModel.halfLength * kMetersPerUnit, wid = 2 * copModel.halfWidth * kMetersPerUnit;
    copPhys.inertia = mass / 12.f * (len * len + wid * wid);
    return true;
}

void Race::resetPolice() {
    cops.clear();
    copEvents.clear();
    playerArrested = false;
    chases = arrests = 0;
    copReturns = 0;
    if (!policeOn) return;
    for (size_t i = 0; i < world_->policeSpots.size(); i++) {
        const auto& sp = world_->policeSpots[i];
        Cop c;
        c.spot = (int)i;
        c.s.pos = sp.pos; c.s.yaw = sp.yaw;
        float gy;
        if (world_->groundHeight(c.s.pos.x, c.s.pos.z, c.s.pos.y + 60.f, gy)) c.s.pos.y = gy;
        cops.push_back(c);
    }
}

void Race::updatePolice(float dt) {
    if (!policeOn) return;
    const World& w = *world_;
    int nChunks = std::max(1, (int)w.chunkTriggers.size());
    // nieuwe achtervolgingen (FUN_0040abe0)
    for (auto& c : cops) {
        if (c.state != Cop::Parked) continue;
        for (size_t ri = 0; ri < racers.size(); ri++) {
            Racer& r = racers[ri];
            if (r.finished || r.held > 0) continue;
            // racer ~2 chunks (≈ 25 m) vóór de agent: de agent ligt 0–35 m vóór de racer, ≤ 30 m opzij
            // (de chunk van de .omp-plaatsing komt niet overeen met de routechunks, dus geometrisch)
            Vec3 d = (c.s.pos - r.s.pos) * kMetersPerUnit, fr = r.s.forward();
            float ahead = dot(d, fr), lat = std::fabs(d.x * fr.z - d.z * fr.x);
            if (ahead < 0.f || ahead > 35.f || lat > 30.f) continue;
            if (r.s.speed <= noMaxSpeed_) continue;        // niet te hard
            int chasing = 0;
            for (auto& o : cops) if (o.state == Cop::Chase && o.target == (int)ri) chasing++;
            if (chasing >= (r.player ? copsPerPlayer_ : copsPerRacer_)) continue;
            c.state = Cop::Chase;
            c.target = (int)ri;
            c.chaseTime = 0;
            c.ai = Autopilot(); c.ai.init(w, c.s.pos);
            // Origineel FUN_004062a0: de agent krijgt de kant (+0x4c) van de speler en rijdt vooruit over de
            // strook (FUN_00414db0(agent, 1)) — dus in de racerichting, nooit over een tegenliggersstrook.
            // Engine: strook in de rijrichting van de racer; staat de agent verkeerd om geparkeerd, dan meteen
            // in die richting gedraaid (aanname: hoe het origineel keert is niet nagegaan).
            {
                Vec3 fr2 = r.s.forward();
                c.ai.node = w.nearestLane(c.s.pos, fr2);
                if (dot(c.s.forward(), fr2) < 0.f) {
                    Vec3 ld = fr2;
                    if (c.ai.node >= 0 && w.laneStep(c.ai.node) >= 0) ld = w.lanes[w.laneStep(c.ai.node)].pos - w.lanes[c.ai.node].pos;
                    c.s.yaw = std::atan2(-ld.x, -ld.z);
                    c.s.vLong = c.s.vLat = c.s.speed = 0; c.s.yawRate = 0;
                }
            }
            c.tactic = copTactics_[trackTactics_[(size_t)(rnd() * trackTactics_.size()) % trackTactics_.size()]];
            c.step = 0; c.stepTime = 0;
            c.side = rnd() < 0.5f ? -1.f : 1.f;
            chases++;
            if (std::getenv("VR_COP"))
                std::printf("agent %d begint t=%.1f achter %s (%.0f km/u)\n", c.spot, time_, r.name.c_str(), r.s.speed * 3.6f);
            copEvents.push_back({CopEvent::ChaseStart, c.s.pos, (int)ri});
            break;
        }
    }
    // rijden
    std::vector<const CarState*> none;
    // Na een achtervolging (opgegeven of iemand aangehouden) terug naar de eigen parkeerplek (keuze Lars 30-11; wat
    // het origineel doet is niet gevonden): zodra zowel de agent als zijn plek uit beeld zijn (> 150 m van de speler),
    // staat hij weer geparkeerd en kan hij opnieuw achtervolgen. Zo blijft hij niet stil op een vreemde plek staan.
    if (!racers.empty())
        for (auto& c : cops) {
            if (c.state != Cop::Done) continue;
            const auto& sp = w.policeSpots[(size_t)c.spot];
            const Vec3& pp = racers[0].s.pos;
            float dc = length(c.s.pos - pp) * kMetersPerUnit, ds = length(sp.pos - pp) * kMetersPerUnit;
            if (dc < 150.f || ds < 150.f) continue;
            Cop fresh;
            fresh.spot = c.spot;
            fresh.s.pos = sp.pos; fresh.s.yaw = sp.yaw;
            float gy;
            if (w.groundHeight(fresh.s.pos.x, fresh.s.pos.z, fresh.s.pos.y + 60.f, gy)) fresh.s.pos.y = gy;
            c = fresh;
            copReturns++;
        }
    for (auto& c : cops) {
        CarInput in;
        if (c.state != Cop::Chase) {
            in.brake = 1;
            stepCar(c.s, in, copPhys, w, dt, copModel.halfLength, copModel.halfWidth);
            continue;
        }
        Racer& R = racers[c.target];
        c.chaseTime += dt;
        c.lightAngle += 2.f * 6.2831853f * dt;  // 2 omwentelingen/s (aanname)
        Vec3 f = c.s.forward(), fR = R.s.forward(), rR{-fR.z, 0, fR.x};
        float dist = length(R.s.pos - c.s.pos) * kMetersPerUnit;
        // opgeven: te lang, te ver achter, of de racer is binnen
        float limit = level_ == 0 ? chaseTimeEasy_ : chaseTimeHard_;
        // chunks achter de racer (zelfde chunknummering: dichtstbijzijnde routechunk van beiden)
        int behindI = ((int)R.ai.next - (int)c.ai.next) % nChunks;
        if (behindI > nChunks / 2) behindI -= nChunks;
        if (behindI < -nChunks / 2) behindI += nChunks;
        float behind = (float)behindI;
        c.minDist = std::min(c.minDist, dist);
        if (dist < 20.f) c.closeTime += dt;
        if (c.chaseTime > limit || behind > giveUpDist_ || R.finished) {
            if (std::getenv("VR_COP"))
                std::printf("agent %d stopt na %.1f s (%s) achter %s: dichtst %.1f m, %.1f s binnen 20 m\n", c.spot, c.chaseTime,
                            c.chaseTime > limit ? "tijd op" : behind > giveUpDist_ ? "te ver achter" : "racer binnen",
                            R.name.c_str(), c.minDist, c.closeTime);
            c.state = Cop::Done;
            continue;
        }
        // aanhouding
        if (c.chaseTime > 3.f && dist < 14.f && std::fabs(R.s.speed) < stopSpeed_ && R.held <= 0) {
            R.warnings++;
            arrests++;
            c.state = Cop::Done;
            if (R.player) {
                R.held = 4.f;
                if (R.warnings >= 3) { playerArrested = true; copEvents.push_back({CopEvent::Arrested, c.s.pos, c.target}); }
                else copEvents.push_back({R.warnings == 1 ? CopEvent::Warning1 : CopEvent::Warning2, c.s.pos, c.target});
            } else {
                R.held = 6.f;
                copEvents.push_back({CopEvent::AiArrested, c.s.pos, c.target});
            }
            continue;
        }
        // tactiek
        c.stepTime += dt;
        if (!c.tactic.empty() && c.stepTime > c.tactic[c.step].second) {
            c.stepTime = 0;
            c.step = (c.step + 1) % (int)c.tactic.size();
            if (c.tactic[c.step].first == Megaphone) copEvents.push_back({CopEvent::Megaphone, c.s.pos, c.target});
            if (c.tactic[c.step].first == Beside) c.side = -c.side;
        }
        in = c.ai.update(c.s, dt, none);  // navigeren over de rijbanen
        in.throttle = 1; in.brake = 0;
        if (dist > 30.f) {
            if (c.s.speed < 50.f) in.boost = 6.f;  // inhalen (aanname)
        } else {
            int act = c.tactic.empty() ? Into : c.tactic[c.step].first;
            Vec3 P = R.s.pos;
            float extra = 0;
            switch (act) {
                case Beside: P = R.s.pos + rR * (c.side * 35.f); break;
                case Into: P = R.s.pos; extra = 6.f; break;
                case Front: P = R.s.pos + fR * 120.f; break;
                case Handbrake: P = R.s.pos + fR * 100.f; break;
                case Megaphone: P = R.s.pos - fR * 60.f + rR * (c.side * 30.f); break;
            }
            Vec3 d = P - c.s.pos; d.y = 0;
            float side = f.x * d.z - f.z * d.x;
            float ang = std::atan2(side, dot(f, d));
            in.steer = std::clamp(ang * 2.5f, -1.f, 1.f);
            float along = dot(d, fR) * kMetersPerUnit;
            float vdes = R.s.speed + std::clamp(along * 0.8f, -8.f, 12.f) + extra;
            if (act == Handbrake && dot(c.s.pos - R.s.pos, fR) * kMetersPerUnit > 6.f) vdes = 0;  // ervoor: remmen
            if (c.s.speed > vdes + 1.f) { in.throttle = 0; in.brake = c.s.speed > vdes + 5.f ? 1.f : 0.5f; }
            else if (c.s.speed > vdes) in.throttle = 0;
        }
        stepCar(c.s, in, copPhys, w, dt, copModel.halfLength, copModel.halfWidth);
    }
}

float Race::collideBodies(CarState& a, float ma, const CarModel& A, CarState& b, float mb, const CarModel& B) {
    const float e = 0.05f;
    if (std::fabs(a.pos.y - b.pos.y) > 40.f) return 0;
    if (length(a.pos - b.pos) > (A.halfLength + B.halfLength) * 1.2f) return 0;
    Vec3 fa = a.forward(), fb = b.forward();
    float ra = A.halfWidth * 1.05f, rb = B.halfWidth * 1.05f;
    float oa = std::max(0.f, A.halfLength - ra), ob = std::max(0.f, B.halfLength - rb);
    float best = 0; Vec3 normal;
    float offA[12], offB[12];
    int nA = bodyOffsets(oa, ra, offA), nB = bodyOffsets(ob, rb, offB);
    for (int ia = 0; ia < nA; ia++)
        for (int ib = 0; ib < nB; ib++) {
            Vec3 d = (a.pos + fa * offA[ia]) - (b.pos + fb * offB[ib]); d.y = 0;
            float dist = length(d), pen = ra + rb - dist;
            if (pen > best) { best = pen; normal = dist > 1e-3f ? d * (1.f / dist) : Vec3(1, 0, 0); }
        }
    if (best <= 0) return 0;
    a.pos += normal * (best * mb / (ma + mb));
    b.pos += normal * (-best * ma / (ma + mb));
    Vec3 rA{-fa.z, 0, fa.x}, rB{-fb.z, 0, fb.x};
    Vec3 va = fa * a.vLong + rA * a.vLat, vb = fb * b.vLong + rB * b.vLat;
    float vn = dot(va - vb, normal);
    if (vn >= 0) return 0;
    float j = -(1.f + e) * vn / (1.f / ma + 1.f / mb);
    va += normal * (j / ma);
    vb += normal * (-j / mb);
    a.vLong = dot(va, fa); a.vLat = dot(va, rA); a.speed = a.vLong;
    b.vLong = dot(vb, fb); b.vLat = dot(vb, rB); b.speed = b.vLong;
    return -vn > 1.f ? j : 0.f;
}

void Race::collidePolice() {
    if (!policeOn) return;
    for (auto& c : cops) {
        for (auto& R : racers) {
            float j = collideBodies(R.s, R.phys.mass, R.model, c.s, copPhys.mass, copModel);
            if (j > 0) {
                R.collisions++;
                if (hits.size() < 64) hits.push_back({(R.s.pos + c.s.pos) * 0.5f, j});
                if (sparkHits.size() < 32) sparkHits.push_back({(R.s.pos + c.s.pos) * 0.5f, j});
                if (R.player && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(j));
            }
        }
        for (auto& t : traffic) {
            const CarModel& tm = trafficKinds[t.kind];
            if (!t.free) { t.s.vLong = t.s.speed; t.s.vLat = 0; }
            else { Vec3 f = t.s.forward(); t.s.vLong = dot(t.vel, f); t.s.vLat = dot(t.vel, Vec3(-f.z, 0, f.x)); }
            float j = collideBodies(c.s, copPhys.mass, copModel, t.s, trafficMass[t.kind], tm);
            if (j > 0) {
                Vec3 f = t.s.forward();
                if (!t.free) { t.free = true; trafficHits++; }
                t.vel = f * t.s.vLong + Vec3(-f.z, 0, f.x) * t.s.vLat;
                if (hits.size() < 64) hits.push_back({(c.s.pos + t.s.pos) * 0.5f, j});
                if (sparkHits.size() < 32) sparkHits.push_back({(c.s.pos + t.s.pos) * 0.5f, j});
            }
        }
    }
    for (size_t i = 0; i < cops.size(); i++)  // agenten onderling
        for (size_t k = i + 1; k < cops.size(); k++)
            collideBodies(cops[i].s, copPhys.mass, copModel, cops[k].s, copPhys.mass, copModel);
}
