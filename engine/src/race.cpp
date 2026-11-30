#include "race.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

bool carInfo(const std::string& dataDir, int league, int index, std::string& anim, int& type, float* mass) {
    Ini cfg;
    if (!cfg.load(dataDir + "/Car_cfg.ini")) return false;
    auto p = splitCsv(cfg.get("league" + std::to_string(league), std::to_string(index)));
    if (p.size() < 6) return false;
    anim = lower(p[1]);
    type = std::stoi(p[5]);
    if (mass) *mass = std::stof(p[4]);
    return true;
}

// ---------------------------------------------------------------- Autopilot

void Autopilot::init(const World& world, const Vec3& start) {
    w = &world; path = world.roadCenters;
    float bd = 1e30f;  // rondes beginnen niet altijd bij chunk 0
    for (size_t k = 0; k < path.size(); k++)
        if (float d = length(path[k] - start); d < bd) { bd = d; next = k; }
    startChunk = next;
}

float Autopilot::exactProgress(const Vec3& pos) const {
    size_t n = path.size();
    if (n < 3) return progress();
    size_t c = next % n;
    const Vec3 &pc = path[c], &pa = path[(c + n - 1) % n], &pb = path[(c + 1) % n];
    Vec3 dir = pb - pa; dir.y = 0;
    float len = length(dir);
    if (len < 1e-3f) return progress();
    dir = dir * (1.f / len);
    Vec3 d = pos - pc; d.y = 0;
    float seg = std::max(1.f, len * 0.5f);  // halve afstand tussen de buren ≈ één chunk
    return progress() + std::clamp(dot(d, dir) / seg, -0.75f, 0.75f);
}

size_t Autopilot::chunksDriven() const {
    return next >= startChunk ? next - startChunk : path.size() - startChunk + next;
}

// Punt op afstand `dist` langs de rijbaanlijn, vanaf fractie t op het stuk node→volgende.
Vec3 Autopilot::along(int n, float t, float dist) const {
    for (int guard = 0; guard < 64; guard++) {
        int nx = w->laneStep(n);
        if (nx < 0) return w->lanes[n].pos;
        Vec3 a = w->lanes[n].pos, b = w->lanes[nx].pos;
        float len = length(b - a), rest = len * (1 - t);
        if (dist <= rest) return a + (b - a) * (t + dist / std::max(len, 1e-3f));
        dist -= rest; n = nx; t = 0;
    }
    return w->lanes[n].pos;
}

CarInput Autopilot::update(const CarState& s, float dt, const std::vector<const CarState*>& others) {
    CarInput in; in.throttle = 1;
    Vec3 f = s.forward(), right{-f.z, 0, f.x};
    if (!path.empty()) {  // voortgang: dichtstbijzijnde chunk binnen een venster vóór de huidige
        size_t best = next; float bd = length(path[next] - s.pos);
        for (size_t j = 1; j < 12; j++) {
            size_t k = (next + j) % path.size();
            if (float dd = length(path[k] - s.pos); dd < bd) { bd = dd; best = k; }
        }
        if (best < next) laps++;  // over het einde heen (rondes)
        next = best;
    }
    changeCooldown = std::max(0.f, changeCooldown - dt);

    // Auto vóór ons in dezelfde strook? (afstanden in meters)
    auto blocker = [&](const Vec3& from, const Vec3& dir, float& gap, float& speed) {
        Vec3 r{-dir.z, 0, dir.x};
        bool found = false;
        for (const CarState* o : others) {
            Vec3 d = (o->pos - from) * kMetersPerUnit;
            float ahead = dot(d, dir), lat = dot(d, r);
            if (ahead > 3.f && ahead < 8.f + std::fabs(s.speed) * 0.8f && std::fabs(lat) < 2.2f &&
                (!found || ahead < gap)) {
                found = true; gap = ahead; speed = dot(o->forward(), dir) * o->speed;
            }
        }
        return found;
    };

    Vec3 target, far;
    float limit = 1e9f;
    lastLimit = 1e9f;
    if (w && !w->lanes.empty()) {
        if (node >= 0 && length(w->lanes[node].pos - s.pos) > 900.f) node = -1;  // kwijt
        if (node < 0) node = w->nearestLane(s.pos, f);
        if (node < 0) return in;
        // Projecteer de auto op het huidige stuk; door naar het volgende stuk als hij er voorbij is.
        float t = 0;
        for (int guard = 0; guard < 8; guard++) {
            int nx = w->laneStep(node);
            if (nx < 0) break;
            Vec3 a = w->lanes[node].pos, b = w->lanes[nx].pos, ab = b - a, ap = s.pos - a;
            ab.y = ap.y = 0;
            t = std::clamp(dot(ap, ab) / std::max(dot(ab, ab), 1e-3f), 0.f, 1.f);
            if (t < 1.f) break;
            node = nx; nodesPassed++; t = 0;
        }
        // Inhalen: langzamere auto vóór ons → schuin naar een vrije buurstrook (richting 0/2).
        float gap = 0, ospeed = 0;
        if (blocker(s.pos, f, gap, ospeed)) {
            bool changed = false;
            if (changeCooldown <= 0 && ospeed < s.speed + 2.f) {
                const World::LaneNode& ln = w->lanes[node];
                for (int c : {ln.diagA, ln.diagB}) {
                    if (c < 0 || w->crossesWall(s.pos, w->lanes[c].pos)) continue;
                    // dezelfde plek op de buurstrook: verschuiving tussen de twee knopen van de volgende rij
                    int nx = w->laneStep(node);
                    Vec3 side = nx >= 0 ? s.pos + (w->lanes[c].pos - w->lanes[nx].pos) : w->lanes[c].pos;
                    float g2 = 0, s2 = 0;
                    if (blocker(side, f, g2, s2) && g2 < gap + 6.f) continue;
                    node = c; t = 0; changed = true; laneChanges++; changeCooldown = 2.5f;
                    break;
                }
            }
            // nooit helemaal stilstaan: samenkomende stroken zouden elkaar anders blijven blokkeren
            if (!changed) limit = std::max(3.f, ospeed + (gap - 7.f) * 0.6f);
            lastLimit = limit;
        } else if (block && changeCooldown <= 0 && s.speed > 5.f) {
            // dwarszitten: naar de buurstrook die zijwaarts dichter bij de speler ligt (> 1,5 m winst)
            int nx = w->laneStep(node);
            if (nx >= 0) {
                Vec3 dir = w->lanes[nx].pos - w->lanes[node].pos; dir.y = 0;
                Vec3 right = normalize(Vec3(-dir.z, 0, dir.x));
                float want = dot(blockPos - w->lanes[nx].pos, right);
                float bestErr = std::fabs(want);
                int best = -1;
                for (int c : {w->lanes[node].diagA, w->lanes[node].diagB}) {
                    if (c < 0 || w->crossesWall(s.pos, w->lanes[c].pos)) continue;
                    // niet naar een strook met een object vooruit (anders rijdt hij er vol tegenaan)
                    if (!w->obstaclesAhead(w->lanes[c].pos, normalize(dir), 450.f, halfWidth + 7.f, s.pos.y).empty()) continue;
                    float lat = dot(w->lanes[c].pos - w->lanes[nx].pos, right);
                    float err = std::fabs(want - lat);
                    if (err + 15.f < bestErr) { bestErr = err; best = c; }
                }
                if (best >= 0) { node = best; t = 0; laneChanges++; changeCooldown = 2.5f; }
            }
        }
        float look = 110.f + std::fabs(s.speed) * 4.f;  // ~0,4 s vooruit (1 m = 10 eenheden)
        target = along(node, t, look);
        far = along(node, t, look + 450.f);
        // Vaste objecten ontwijken (eigen logica; hoe het origineel dit doet is onbekend).
        // Kijkt langs de lijn die de auto echt rijdt: van de auto naar het stuurdoel (pure pursuit
        // snijdt bochten af, de rijlijn zelf zegt dan weinig). Een verschuiving c van het doel
        // verschuift de auto bij een object op afstand a met ongeveer c·a/afstand-tot-doel; daarom
        // worden de geblokkeerde zijposities per object met afstand-tot-doel/a geschaald.
        Vec3 dir = target - s.pos; dir.y = 0;
        float desired = 0;
        avoiding = false;
        static const bool noAvoid = std::getenv("VR_NOAVOID") != nullptr;  // test: ontwijken uit
        if (float dl = length(dir); dl > 1.f && !noAvoid) {
            dir = dir * (1.f / dl);
            Vec3 rr{-dir.z, 0, dir.x};
            // Max 7 m opzij bij het object; het doel zelf mag verder (16 m) als het object dichtbij is.
            // Alleen objecten tot net voorbij het doel: verderop rijdt de auto alweer naar een
            // nieuw doel, en die objecten zouden de keuze nu onnodig beperken.
            const float maxAtObstacle = 70.f, maxShift = 160.f;
            float len = dl + 20.f;
            float hw = halfWidth + 7.f;                            // halve autobreedte + 0,7 m speling
            auto spans = w->obstaclesAhead(s.pos, dir, len, maxAtObstacle + hw, s.pos.y);
            struct Iv { float lo, hi, ahead; };
            std::vector<Iv> iv;
            for (auto& sp : spans) {
                float k = dl / std::max(sp.ahead, std::min(dl, 15.f));  // ≥ 1 vóór het doel
                k = std::max(1.f, k);
                iv.push_back({(sp.latMin - hw) * k, (sp.latMax + hw) * k, sp.ahead});
            }
            auto freeAt = [&](float c) {
                for (auto& q : iv) if (c > q.lo && c < q.hi) return false;
                return true;
            };
            float nearest = 1e30f;  // dichtstbijzijnde object op de huidige lijn
            for (auto& q : iv) if (0 > q.lo && 0 < q.hi) nearest = std::min(nearest, q.ahead);
            std::vector<float> cand{0.f, avoidShift};
            for (auto& q : iv) { cand.push_back(q.lo - 0.5f); cand.push_back(q.hi + 0.5f); }
            Vec3 at = s.pos + dir * std::min(nearest, dl);
            auto wallFree = [&](float c) {
                return !w->crossesWall(s.pos, at + rr * (c * std::min(nearest, dl) / dl)) &&
                       !w->crossesWall(at + rr * (c * std::min(nearest, dl) / dl), target + rr * c);
            };
            float best = 0, bestCost = 1e30f;
            bool any = false;
            for (float c : cand) {
                if (std::fabs(c) > maxShift || !freeAt(c)) continue;
                if (std::fabs(c) > 0.5f && !wallFree(c)) continue;
                float cost = std::fabs(c) + 0.5f * std::fabs(c - avoidShift);  // klein en zonder heen-en-weer
                if (cost < bestCost) { bestCost = cost; best = c; any = true; }
            }
            if (const char* dbg = std::getenv("VR_NODE"); dbg && (node == std::atoi(dbg) || std::atoi(dbg) < 0)) {
                std::printf("knoop %d pos %.0f,%.0f v %.1f shift %.1f best %.1f any %d near %.0f dl %.0f |", node, s.pos.x,
                            s.pos.z, s.speed, avoidShift, best, (int)any, nearest, dl);
                for (auto& q : iv) std::printf(" [%.0f..%.0f @%.0f]", q.lo, q.hi, q.ahead);
                std::printf("\n");
            }
            if (any) {
                desired = best;
                avoiding = std::fabs(best) > 0.5f;
            } else if (nearest < 1e29f) {
                desired = avoidShift;  // geen vrije plek: rustig aan, de vastloopafhandeling doet de rest
                limit = std::min(limit, std::max(2.f, nearest * kMetersPerUnit * 0.5f));
            }
            // object op de huidige lijn en nog niet ver genoeg opzij: snelheid terug
            if (nearest < 1e29f) {
                float todo = std::fabs(desired - avoidShift) * kMetersPerUnit * std::min(nearest, dl) / dl;  // m bij het object
                if (todo > 0.3f) limit = std::min(limit, std::max(3.f, nearest * kMetersPerUnit * 0.8f / todo));
            }
            lastLimit = std::min(lastLimit, limit);
            float rate = avoiding ? 5.f : 1.5f;  // sneller opzij dan terug
            avoidShift += (desired - avoidShift) * std::min(1.f, rate * dt);
            if (avoiding && !wasAvoiding) avoidCount++;
            wasAvoiding = avoiding;
            target = target + rr * avoidShift;
        }
    } else {
        if (path.empty()) return in;
        target = path[std::min(path.size() - 1, next + 2)];
        far = path[std::min(path.size() - 1, next + 5)];
    }
    Vec3 d = target - s.pos; d.y = 0;
    float side = f.x * d.z - f.z * d.x;  // <0: doel ligt links
    float ang = std::atan2(side, dot(f, d));
    in.steer = std::clamp(ang * 2.5f, -1.f, 1.f);
    // Auto vlak naast ons: iets uitwijken (eigen toevoeging; voorkomt geschuur op samenkomende
    // stroken). Ligt de ander net iets voor, dan laten we hem voorgaan.
    float shift = 0;
    for (const CarState* o : others) {
        Vec3 dd = (o->pos - s.pos) * kMetersPerUnit;
        float ah = dot(dd, f), lat = dot(dd, right);
        if (std::fabs(ah) < 5.f && std::fabs(lat) < 3.2f && std::fabs(lat) > 0.1f) {
            float push = (lat > 0 ? -1.f : 1.f) * (3.2f - std::fabs(lat));
            in.steer = std::clamp(in.steer + push * 0.25f, -1.f, 1.f);
            shift += push;
        }
        if (ah > 0.5f && ah <= 3.f && std::fabs(lat) < 2.0f) {
            float os = dot(o->forward(), f) * o->speed;
            lastLimit = std::min(lastLimit, std::max(3.f, os - 1.f));
        }
    }
    lastTarget = target + right * (shift * 15.f);  // AI-model stuurt naar dit punt
    // Afremmen voor bochten: kijk hoe sterk de route verderop afbuigt.
    Vec3 d2 = far - s.pos; d2.y = 0;
    float ang2 = std::fabs(std::atan2(f.x * d2.z - f.z * d2.x, dot(f, d2)));
    float maxSpeed = (45.f - 55.f * std::max(std::fabs(ang), ang2)) * speedFactor;  // m/s
    maxSpeed = std::max(10.f * speedFactor, maxSpeed);
    maxSpeed = std::min(maxSpeed, std::min(limit, lastLimit));
    if (s.speed > maxSpeed + 1.5f) { in.throttle = 0; in.brake = s.speed > maxSpeed + 6.f ? 0.8f : 0.4f; }
    else if (s.speed > maxSpeed) in.throttle = 0;
    // Vastgelopen: even achteruit met tegengestelde stuurrichting.
    // (≥ 1,5: de objectontwijking remt tot 2 m/s als er geen vrije plek is; staat hij dan tegen het object,
    //  dan moet dat ook als vastlopen tellen — anders bleef hij eeuwig staan)
    bool wantsToMove = maxSpeed >= 1.5f;
    // (2 s onder 0,5 m/s: de AI-auto's uit CARS.DAT trekken traag op, bv. de Ami met ~2 m/s²)
    if (std::fabs(s.speed) < 0.5f && wantsToMove) stuck += dt; else if (reverse <= 0) stuck = 0;
    if (stuck > 2.f) { reverse = 1.2f; stuck = 0; stuckCount++; }
    if (reverse > 0) {
        reverse -= dt;
        in.throttle = 0; in.brake = 1; in.steer = -in.steer;
    }
    return in;
}

// ---------------------------------------------------------------- Race

static bool setupRacer(const Archive& ar, const std::string& dataDir, int league, int car, Racer& r,
                       std::string& err) {
    std::string anim; int type = 0; float mass = 800;
    if (!carInfo(dataDir, league, car, anim, type, &mass)) { err = "Car_cfg.ini: auto " + std::to_string(car); return false; }
    if (!loadCar(ar, dataDir, league, anim, type, r.model, err)) return false;
    loadPhys(dataDir, league, car, r.phys);
    // massa uit Car_cfg.ini (zoals FUN_00419900); traagheid = m/12·(l² + b²) (FUN_00473370),
    // met afmetingen van het model (aanname)
    r.phys.mass = mass;
    float len = 2 * r.model.halfLength * kMetersPerUnit, wid = 2 * r.model.halfWidth * kMetersPerUnit;
    r.phys.inertia = mass / 12.f * (len * len + wid * wid);
    Ini cfg;
    if (cfg.load(dataDir + "/Car_cfg.ini")) {
        auto p = splitCsv(cfg.get("league" + std::to_string(league), std::to_string(car)));
        if (p.size() > 2) r.name = p[2];
    }
    r.carIndex = car;
    return true;
}

bool Race::setup(const Archive& ar, const std::string& dataDir, int league, int etappe, int playerCar,
                 int opponents, int skillLevel, const World& world, std::string& err) {
    world_ = &world;
    racers.clear();
    {   // spiegeling op de ruiten: eNN_anim.ini [car_reflect] 0 = s_licht.d3d,skyrefNN.pcx (FUN_00424970 'CAR_REFLECT')
        Ini a; char fn[32]; std::snprintf(fn, sizeof fn, "/e%02d_anim.ini", etappe);
        gCarReflect.clear();
        if (a.load(dataDir + fn)) { auto p = splitCsv(a.get("car_reflect", "0")); if (p.size() >= 2) gCarReflect = p[1]; }
    }
    Racer pl; pl.player = true;
    if (!setupRacer(ar, dataDir, league, playerCar, pl, err)) return false;
    racers.push_back(std::move(pl));

    Ini opp;
    opp.load(dataDir + "/opponent.ini");
    level_ = std::clamp(skillLevel, 0, 2);
    {
        Ini intel;
        if (intel.load(dataDir + "/intel.ini")) {
            auto g = [&](const char* k, float def) {
                std::string v = intel.get("general", lower(k));
                return v.empty() ? def : std::stof(v);
            };
            closeEasy_ = g("CatchUpCloseEasy", 25) * 0.25f; closeNormal_ = g("CatchUpCloseNormal", 15) * 0.25f;
            farEasy_ = g("CatchUpFarEasy", 45) * 0.25f; farNormal_ = g("CatchUpFarNormal", 35) * 0.25f;
            closeChunkEasy_ = g("CatchUpCloseChunkEasy", 12); closeChunkNormal_ = g("CatchUpCloseChunkNormal", 17);
            farChunk_ = g("CatchUpFarChunk", 30); catchUpSpeed_ = g("CatchUpSpeed", 5) * 0.25f;
            slowDown_ = g("SlowDownFactor", 25) * 0.25f; speedUp_ = g("SpeedUpFactor", 30) * 0.25f;
        }
        for (int i = 0; i < 5; i++) {
            std::string v = opp.get("level " + std::to_string(level_),
                                    "distance" + std::to_string(i) + std::to_string(i + 1));
            if (!v.empty()) distance_[i] = std::stoi(v);
        }
        Ini game;
        int nr = 2;
        if (game.load(dataDir + "/game.ini")) {
            for (auto* sec : {"general", "game", "options"}) {
                std::string v = game.get(sec, "nrlaps");
                if (!v.empty()) { nr = std::stoi(v); break; }
            }
        }
        laps_ = (etappe == 0 || etappe == 2) ? 1 : nr;
    }
    static const float kSkill[3] = {15.f, 17.f, 19.f};  // _DAT_004e039c/03e8/03e4
    for (int car = 0, k = 0; car < 5 && k < opponents; car++) {
        if (car == playerCar) continue;
        Racer r;
        if (!setupRacer(ar, dataDir, league, car, r, err)) return false;
        r.arcade = loadAiCar(dataDir, league, car, r.aiCar);
        auto f = splitCsv(opp.get("racer " + std::to_string(k) + " level " + std::to_string(skillLevel),
                                  std::to_string(etappe)));
        r.skill = f.size() > 1 ? f[1] : "NORMAL";
        r.behavior = f.size() > 0 ? f[0] : "";
        float v = r.skill == "NOVICE" ? kSkill[0] : r.skill == "SKILLED" ? kSkill[2] : kSkill[1];
        r.skillValue = v;
        r.ai.speedFactor = r.arcade ? 1.f : v / kSkill[2];  // AI-model: snelheid komt uit CARS.DAT
        for (size_t q = 0; q + 1 < f.size(); q++)  // TARGETPOS + 10 getallen, opgeslagen als waarde − 1
            if (f[q] == "TARGETPOS")
                for (int z = 0; z < 10 && q + 1 + z < f.size(); z++) r.targetPos[z] = std::stoi(f[q + 1 + z]) - 1;
        racers.push_back(std::move(r));
        k++;
    }

    // Aanhangers en losse spullen
    {
        Ini cfg;
        cfg.load(dataDir + "/Car_cfg.ini");
        attachKinds.clear();
        std::vector<std::vector<float>> typeVals;
        int nt = std::atoi(cfg.get("connected object types", "count").c_str());
        for (int t = 0; t < nt; t++) {
            auto p = splitCsv(cfg.get("connected object types", std::to_string(t)));
            CarModel m; std::string e2;
            if (p.empty() || !loadCar(ar, dataDir, league, p[0], -1, m, e2, "gen_anim.ini")) m = CarModel();
            attachKinds.push_back(std::move(m));
            std::vector<float> v;
            for (size_t q = 1; q < p.size(); q++) v.push_back(std::stof(p[q]));
            typeVals.push_back(v);
        }
        int na = std::atoi(cfg.get("connected object assignments", "count").c_str());
        for (auto& r : racers) {
            r.trailer = Trailer();
            r.attached.clear();
            int tIdx = r.carIndex == 0 ? 10 : r.carIndex == 2 ? 11 : r.carIndex == 4 ? 12 : -1;
            std::string anim; int type = 0; float tMass = 300;
            if (tIdx > 0 && carInfo(dataDir, league, tIdx, anim, type, &tMass)) {
                std::string e2;
                if (loadCar(ar, dataDir, league, anim, type, r.trailer.model, e2)) {
                    r.trailer.on = true;
                    r.trailer.carType = type;
                    r.trailer.mass = tMass;
                    r.trailer.hitch = -r.model.minZ + 2.f;
                    r.trailer.tongue = r.trailer.model.maxZ + 4.f;
                }
            }
            auto ref = splitCsv(cfg.get("league" + std::to_string(league), std::to_string(r.carIndex)));
            for (int a = 0; a < na && !ref.empty(); a++) {
                auto p = splitCsv(cfg.get("connected object assignments", std::to_string(a)));
                if (p.empty() || lower(p[0]) != lower(ref[0])) continue;
                for (size_t q = 1; q < p.size(); q++) {
                    int t = std::atoi(p[q].c_str());
                    if (t < 0 || t >= (int)typeVals.size() || typeVals[t].size() < 4) continue;
                    Attached at; at.type = t;
                    at.local = Vec3(typeVals[t][0], typeVals[t][1], -typeVals[t][2]);
                    at.holdKnocks = typeVals[t][3];
                    r.attached.push_back(at);
                }
            }
        }
    }

    if (!setupTraffic(ar, dataDir, etappe, err)) return false;
    if (!setupPolice(ar, dataDir, league, etappe, err)) return false;

    // Startopstelling: rijen achter de startknoop, 2 kolommen als er een buurstrook is.
    grid_.clear();
    int n0 = world.startLane, side = -1;
    if (n0 >= 0) {
        const auto& L = world.lanes;
        Vec3 dir = normalize(L[L[n0].next].pos - L[n0].pos);
        for (int c : {L[n0].diagB, L[n0].diagA}) {  // buurstrook = schuin vooruit, dan één terug
            if (c < 0 || L[c].prev < 0) continue;
            int sn = L[c].prev;
            if (L[sn].next < 0 || dot(normalize(L[L[sn].next].pos - L[sn].pos), dir) < 0.7f) continue;
            if (world.crossesWall(L[n0].pos, L[sn].pos)) continue;
            side = sn; break;
        }
    }
    int cols = side >= 0 ? 2 : 1;
    for (size_t i = 0; i < racers.size(); i++) {
        // spelers achteraan: plek = laatste; tegenstanders vooraan in volgorde
        size_t slot = racers[i].player ? racers.size() - 1 : i - 1;
        int row = (int)slot / cols, col = (int)slot % cols;
        Vec3 pos = world.startPos; float yaw = world.startYaw;
        if (n0 >= 0) {
            int n = col == 0 ? n0 : side;
            for (int k = 0; k < row && world.lanes[n].prev >= 0; k++) n = world.lanes[n].prev;
            pos = world.lanes[n].pos;
            if (world.lanes[n].next >= 0) {
                Vec3 d = world.lanes[world.lanes[n].next].pos - pos;
                yaw = std::atan2(-d.x, -d.z);
            }
        }
        float gy;
        if (world.groundHeight(pos.x, pos.z, pos.y + 60.f, gy)) pos.y = gy;
        grid_.push_back({pos, yaw});
    }
    for (auto& r : racers) r.baseVmax5 = r.aiCar.vmax[5];
    reset();
    return true;
}

void Race::reset() {
    time_ = 0; finishedCount_ = 0; hits.clear();
    bonusTaken.assign(world_->bonuses.size(), -1.f);
    movState.assign(world_->movables.size(), MovState());
    for (size_t i = 0; i < movState.size(); i++) { movState[i].pos = world_->movables[i].pos; movState[i].yaw = world_->movables[i].yaw; }
    movHits.clear();
    sunnies = 0; pickups.clear();
    damage = 0; turbo = 0; turboTick = 0; turboActive = false; wrecked = false;
    fastTime = freezeTime = invulnTime = 0;
    for (size_t i = 0; i < racers.size(); i++) {
        Racer& r = racers[i];
        r.s = CarState();
        r.s.pos = grid_[i].first; r.s.yaw = grid_[i].second;
        r.ai = Autopilot(); r.ai.speedFactor = r.arcade || r.player ? 1.f : r.skillValue / 19.f;
        r.ai.init(*world_, r.s.pos);
        r.aiIn = AiInput(); r.aiExtra = AiCarExtra();
        r.aiCar.vmax[5] = r.baseVmax5; r.catchState = 0;
        r.lapsDone = 0; r.armed = false; r.finished = false; r.finishOrder = 0;
        r.finishTime = 0; r.lapStart = 0; r.lastLap = 0; r.lastChunk = r.ai.next; r.collisions = 0; r.objHits = 0; r.jumps = 0; r.maxAir = r.maxLand = 0;
        r.knocks = 0; r.prevCollisions = 0;
        for (auto& a : r.attached) { a.loose = false; a.spin = 0; }
        placeTrailer(r);
    }
    resetTraffic();
    resetPolice();
    for (auto& r : racers) { r.held = 0; r.warnings = 0; }
}

// ---------------------------------------------------------------- aanhanger en losse spullen

void Race::placeTrailer(Racer& r) {
    Trailer& t = r.trailer;
    if (!t.on) return;
    Vec3 f = r.s.forward();
    t.pos = r.s.pos - f * (t.hitch + t.tongue);
    float gy;
    if (world_->groundHeight(t.pos.x, t.pos.z, t.pos.y + 60.f, gy)) t.pos.y = gy;
    t.fwd = f; t.up = Vec3(0, 1, 0); t.vY = 0; t.vel = Vec3(); t.hits = 0; t.contact = t.contactPrev = 0;
}

// Knik begrenzen op 90° (origineel: jetski zichtbaar tot ~90° geknikt, schermafdruk Lars): verder draaien zou de
// aanhanger onder/door de eigen auto laten gaan. De as wordt dan om de trekhaak teruggezet.
void Race::clampTrailer(Racer& r) {
    Trailer& t = r.trailer;
    if (!t.on || t.loose) return;
    Vec3 f = r.s.forward();
    Vec3 hitch = r.s.pos - f * t.hitch;
    Vec3 back{-f.x, 0, -f.z}; back = normalize(back);
    Vec3 arm = t.pos - hitch; float ay = arm.y; arm.y = 0;
    float al = length(arm);
    if (al < 1e-3f) return;
    float ang = std::atan2(back.x * (arm.z / al) - back.z * (arm.x / al), dot(back, arm) / al);
    const float maxA = 90.f * 3.14159265f / 180.f;
    if (std::fabs(ang) <= maxA) return;
    float a2 = ang > 0 ? maxA : -maxA, c = std::cos(a2), sn = std::sin(a2);
    Vec3 dir{back.x * c - back.z * sn, 0, back.z * c + back.x * sn};
    t.pos = hitch + dir * al + Vec3(0, ay, 0);
    Vec3 fw = hitch - t.pos;
    if (length(fw) > 1e-3f) t.fwd = normalize(fw);
    trailerPushes++;
}

void Race::updateTrailer(Racer& r, float dt) {
    Trailer& t = r.trailer;
    if (!t.on) return;
    const World& w = *world_;
    Vec3 f = r.s.forward();
    Vec3 hitch = r.s.pos - f * t.hitch;
    t.blink = std::max(0.f, t.blink - dt);
    if (t.loose) {
        // los (origineel FUN_0041ef00): dwarssnelheid −2·v·dt, langs −v·dt, draaien −5·ω·dt; na 2 s weer vast
        Vec3 ax{t.fwd.x, 0, t.fwd.z};
        if (length(ax) < 1e-3f) ax = Vec3(0, 0, -1);
        ax = normalize(ax);
        Vec3 lat{-ax.z, 0, ax.x};
        float vl = dot(t.vel, ax), vt = dot(t.vel, lat);
        vl -= vl * dt; vt -= 2.f * vt * dt;
        t.vel = ax * vl + lat * vt;
        t.yawRate -= 5.f * t.yawRate * dt;
        t.pos.x += t.vel.x * dt / kMetersPerUnit;
        t.pos.z += t.vel.z * dt / kMetersPerUnit;
        float a = -t.yawRate * dt, c = std::cos(a), sn = std::sin(a);  // om de verticale as draaien
        t.fwd = normalize(Vec3(t.fwd.x * c - t.fwd.z * sn, t.fwd.y, t.fwd.z * c + t.fwd.x * sn));
        float gy;
        if (w.groundHeight(t.pos.x, t.pos.z, t.pos.y + 30.f, gy)) t.pos.y = gy;
        Vec3 wn;
        float hw = std::max(t.model.halfWidth, 6.f);
        if (w.collideRails(t.pos.x, t.pos.z, hw, t.pos.y, wn) || w.collideObstacles(t.pos.x, t.pos.z, hw, t.pos.y, wn)) {
            float into = dot(t.vel, wn);
            if (into < 0) t.vel = t.vel - wn * (1.3f * into);
        }
        t.looseTime += dt;
        if (t.looseTime > 2.f) {  // FUN_0041f720: weer aan de auto, achter de trekhaak, met de vaart van de auto
            t.loose = false;
            placeTrailer(r);
            Vec3 rt{-f.z, 0, f.x};
            t.vel = f * r.s.vLong + rt * r.s.vLat;
            t.blink = 1.5f;  // aanname: hoe lang hij knippert
        }
        return;
    }
    {   // Losbreken (origineel FUN_0041ef00: rek aan de trekhaak > 2,5 m). De verbinding is daar een veer met
        // hooguit 80 000 N in de lengte en 40 000 N dwars (FUN_0041faf0); op 300 kg haalt het snelheidsverschil
        // tussen trekhaak en aanhanger dan 2,5 m rek boven v²/(2·a): ~36,5 m/s langs, ~25,8 m/s dwars.
        Vec3 rt{-f.z, 0, f.x};
        Vec3 vHitch = f * r.s.vLong + rt * r.s.vLat;
        Vec3 ax = hitch - t.pos; ax.y = 0;
        if (length(ax) > 1e-3f) {
            ax = normalize(ax);
            Vec3 lat{-ax.z, 0, ax.x};
            Vec3 rel = t.vel - vHitch; rel.y = 0;
            float aLong = 80000.f / t.mass, aLat = 40000.f / t.mass, maxStretch = 2.5f;
            float rl = dot(rel, ax), rq = dot(rel, lat);
            if (rl * rl / (2.f * aLong) > maxStretch || rq * rq / (2.f * aLat) > maxStretch) {
                t.loose = true; t.looseTime = 0;
                t.yawRate = std::clamp(rq * 0.2f, -2.f, 2.f);
                if (std::fabs(t.yawRate) < 0.5f) t.yawRate = rq >= 0 ? 1.f : -1.f;
                trailerDetaches++;
                return;
            }
        }
    }
    // zwaartekracht op de as, dan de dissel stijf houden (as op afstand `tongue` van de trekhaak)
    Vec3 old = t.pos;
    // Nazwaaien (eigen uitwerking, Lars: in het origineel bungelt de aanhanger na bochten): de as houdt zijn
    // vaart (traagheid) en de banden halen de dwarssnelheid er maar geleidelijk af, i.p.v. dat de as precies het
    // spoor van de trekhaak volgt. Na de dissel-voorwaarde hieronder geeft dat een uitzwaai die uitdempt.
    if (t.vel.x == t.vel.x) {
        t.pos.x += t.vel.x * dt / kMetersPerUnit;
        t.pos.z += t.vel.z * dt / kMetersPerUnit;
    }
    t.vY -= 9.8f * dt;
    t.pos.y += t.vY * dt / kMetersPerUnit;
    Vec3 d = hitch - t.pos;
    float len = length(d);
    if (len > 1e-3f) t.pos = hitch - d * (t.tongue / len);
    clampTrailer(r);
    // wegdek: niet erdoorheen; vangrails en vaste objecten duwen de as opzij
    float gy; Vec3 n{0, 1, 0};
    bool onGround = false;
    if (w.groundHeight(t.pos.x, t.pos.z, t.pos.y + 30.f, gy, &n) && t.pos.y <= gy) { t.pos.y = gy; onGround = true; }
    Vec3 wn;
    float hw = std::max(t.model.halfWidth, 6.f);
    w.collideRails(t.pos.x, t.pos.z, hw, t.pos.y, wn);
    w.collideObstacles(t.pos.x, t.pos.z, hw, t.pos.y, wn);
    clampTrailer(r);  // ook na het opzij duwen door vangrail/object
    // Achterkant niet omhoog laten wippen (Lars: aanhanger schoot bij heuvels met het achterste de lucht in): de as
    // mag hooguit 20° boven de trekhaak uitkomen, tenzij het wegdek daar zelf hoger ligt.
    static const bool oldTr = std::getenv("VR_OLD_TRAILER") != nullptr;  // test: oude gedrag ter vergelijking
    if (!oldTr) {
        float maxUp = hitch.y + t.tongue * 0.342f;  // sin 20°
        if (onGround) maxUp = std::max(maxUp, gy);
        if (t.pos.y > maxUp) t.pos.y = maxUp;
    }
    t.vY = (t.pos.y - old.y) * kMetersPerUnit / std::max(dt, 1e-4f);
    // Het wegdek dat de as omhoog duwt (helling op, drempel, naad tussen vlakken) geeft geen lanceersnelheid: eerder
    // werd die duw tot 20 m/s omhoog meegenomen en vloog de aanhanger de stap erna weg.
    if (onGround && !oldTr) t.vY = std::min(t.vY, 1.f);
    t.vel = Vec3(t.pos.x - old.x, 0, t.pos.z - old.z) * (kMetersPerUnit / std::max(dt, 1e-4f));
    {   // banden: dwarssnelheid (loodrecht op de dissel) neemt af met ~2,5/s (aanname, laat hem 1–2 keer nazwaaien)
        Vec3 ax = hitch - t.pos; ax.y = 0;
        if (length(ax) > 1e-3f) {
            ax = normalize(ax);
            Vec3 lat{-ax.z, 0, ax.x};
            float vl = dot(t.vel, lat), vf = dot(t.vel, ax);
            t.vel = ax * vf + lat * (vl * std::exp(-2.5f * dt));
        }
    }
    t.vY = std::clamp(t.vY, -40.f, oldTr ? 20.f : 4.f);
    {   // test: hoe ver de as boven het wegdek komt
        float g2;
        if (w.groundHeight(t.pos.x, t.pos.z, t.pos.y + 30.f, g2)) {
            float air = (t.pos.y - g2) * kMetersPerUnit;
            trailerMaxAir = std::max(trailerMaxAir, air);
            if (air > 0.5f) trailerAirSteps++;
        }
    }
    // stand: voorkant wijst naar de trekhaak, bovenkant van het wegdek (of rechtop in de lucht)
    Vec3 fw = hitch - t.pos;
    if (length(fw) > 1e-3f) t.fwd = normalize(fw);
    Vec3 want = onGround ? n : Vec3(0, 1, 0);
    want = normalize(want - t.fwd * dot(want, t.fwd));
    t.up = normalize(t.up + (want - t.up) * std::min(1.f, dt * (onGround ? 12.f : 2.f)));
}

void Race::updateAttached(Racer& r, float dt) {
    // klappen optellen: vangrail/object, harde landing, botsing met een auto
    if (r.s.impact > 3.f) r.knocks += r.s.impact * dt * 10.f;
    if (r.s.landImpact > 5.f) r.knocks += r.s.landImpact;
    if (r.collisions > r.prevCollisions) r.knocks += 5.f * (r.collisions - r.prevCollisions);
    r.prevCollisions = r.collisions;
    Vec3 f = r.s.forward(), up = r.s.up;
    Vec3 fw = normalize(f - up * dot(f, up)), right = cross(fw, up);
    for (auto& a : r.attached) {
        if (!a.loose) {
            // vast: plek met de auto mee (render-lokaal: x rechts, y omhoog, −z voor)
            a.pos = r.s.pos + right * a.local.x + up * a.local.y - fw * a.local.z;
            a.fwd = fw; a.up = up;
            if (r.knocks > a.holdKnocks) {  // loslaten (FUN_0041ab70: vaart van de auto mee)
                a.loose = true;
                Vec3 rt{-f.z, 0, f.x};
                a.vel = f * (r.s.vLong * 0.8f) + rt * r.s.vLat + Vec3(0, 2.f + 0.05f * std::fabs(r.s.vLong), 0);
                a.spin = 4.f + 0.2f * std::fabs(r.s.vLong);
                a.spinAxis = normalize(rt + Vec3(0, 0.3f, 0));
            }
            continue;
        }
        // los: vallen, stuiteren (vY ×−0,5, horizontaal ×0,7), tuimelen tot hij stilligt
        a.vel.y -= 10.f * dt;
        a.pos = a.pos + a.vel * (dt / kMetersPerUnit);
        float gy;
        if (world_->groundHeight(a.pos.x, a.pos.z, a.pos.y + 30.f, gy) && a.pos.y <= gy) {
            a.pos.y = gy;
            if (a.vel.y < 0) a.vel.y = -0.5f * a.vel.y;
            if (a.vel.y < 0.8f) a.vel.y = 0;
            a.vel.x *= 0.7f; a.vel.z *= 0.7f;
            a.spin *= 0.6f;
        }
        Vec3 wn;
        if (world_->collideRails(a.pos.x, a.pos.z, 3.f, a.pos.y, wn)) {
            float into = dot(a.vel, wn);
            if (into < 0) a.vel = a.vel - wn * (1.5f * into);
        }
        if (a.spin > 0.05f) {  // draai fwd/up om de tuimelas
            float ang = a.spin * dt, c = std::cos(ang), sn = std::sin(ang);
            auto rot = [&](const Vec3& v) {
                const Vec3& k = a.spinAxis;
                return v * c + cross(k, v) * sn + k * (dot(k, v) * (1 - c));
            };
            a.fwd = normalize(rot(a.fwd)); a.up = normalize(rot(a.up));
        }
    }
}

bool Race::allFinished() const {
    for (auto& r : racers) if (!r.finished) return false;
    return true;
}

float Race::raceLength() const {
    const World& w = *world_;
    size_t n = std::max<size_t>(1, racers[0].ai.path.size());
    if (laps_ <= 1 && w.finishChunk >= 0) {  // A→B: van de startplek tot de finish
        float len = (float)w.finishChunk - (float)racers[0].ai.startChunk;
        return len > 0 ? len : (float)n;
    }
    return (float)n * laps_;
}

float Race::estimatedFinish(int i) const {
    const Racer& r = racers[i];
    if (r.finished) return r.finishTime;
    float done = std::max(1.f, r.ai.progress());
    return time_ * raceLength() / done;
}

// Finish passeren (vanaf de vorige naar de huidige dichtstbijzijnde chunk, met wrap).
void Race::checkFinish(Racer& r) {
    const World& w = *world_;
    size_t cur = r.ai.next, prev = r.lastChunk;
    r.lastChunk = cur;
    if (cur == prev || w.finishChunk < 0) return;
    auto crossed = [&](int c) {
        if (c < 0) return false;
        size_t t = (size_t)c;
        if (cur > prev) return prev < t && t <= cur;
        return (cur + r.ai.path.size() - prev) < r.ai.path.size() / 2 && (t > prev || t <= cur);  // over het einde
    };
    if (w.finishValidChunk < 0 || crossed(w.finishValidChunk)) r.armed = true;
    if (r.armed && crossed(w.finishChunk) && !r.finished) {
        r.armed = false;
        r.lapsDone++;
        r.lastLap = time_ - r.lapStart;
        r.lapStart = time_;
        if (r.lapsDone >= laps_ && !r.finished) {
            r.finished = true;
            r.finishTime = time_;
            r.finishOrder = ++finishedCount_;
        }
    }
}

void Race::resetPlayer() {  // terug naar de start (R): ronden blijven staan
    Racer& p = racers[0];
    p.s = CarState();
    p.s.pos = grid_[0].first; p.s.yaw = grid_[0].second;
    p.ai = Autopilot(); p.ai.init(*world_, p.s.pos);
    p.lastChunk = p.ai.next; p.armed = false;
    placeTrailer(p);
}

// Terugzetten (eigen toevoeging, niet in het origineel): speler op de dichtstbijzijnde rijbaanknoop in
// rijrichting zetten, binnen een paar chunks van waar hij nu is (dus niet op een ander stuk van het circuit dat
// toevallig dichtbij ligt). Stilstaand, schade/turbo/ronden blijven. Lukt dat niet: terug naar de start.
void Race::recoverPlayer() {
    Racer& p = racers[0];
    const World& w = *world_;
    const auto& path = p.ai.path;
    size_t n = path.size();
    Vec3 roadDir = p.s.forward();
    int cur = -1;
    if (n >= 3) {
        cur = (int)(p.ai.next % n);
        Vec3 d = path[(cur + 1) % n] - path[(cur + n - 1) % n]; d.y = 0;
        if (length(d) > 1e-3f) roadDir = normalize(d);
    }
    int best = -1; float bestD = 1e30f;
    for (int i = 0; i < (int)w.lanes.size(); i++) {
        const auto& ln = w.lanes[i];
        if (ln.next < 0) continue;
        Vec3 ld = w.lanes[ln.next].pos - ln.pos; ld.y = 0;
        if (length(ld) < 1e-3f || dot(normalize(ld), roadDir) < 0.7f) continue;  // rijrichting
        if (cur >= 0 && i < (int)w.laneChunk.size() && w.laneChunk[i] >= 0) {
            int dc = std::abs(w.laneChunk[i] - cur);
            dc = std::min(dc, (int)n - dc);
            if (dc > 4) continue;  // ander stuk van de baan
        }
        if (w.crossesWall(ln.pos, w.lanes[ln.next].pos)) continue;
        Vec3 dd = ln.pos - p.s.pos;
        float d = dd.x * dd.x + dd.z * dd.z + 4.f * dd.y * dd.y;  // hoogteverschil telt zwaarder
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best < 0) { resetPlayer(); return; }
    const auto& ln = w.lanes[best];
    Vec3 d = w.lanes[ln.next].pos - ln.pos;
    CarState ns;
    ns.pos = ln.pos;
    float gy;
    if (w.groundHeight(ns.pos.x, ns.pos.z, ns.pos.y + 30.f, gy)) ns.pos.y = gy;
    ns.yaw = std::atan2(-d.x, -d.z);
    p.s = ns;
    p.ai.node = best;  // voortgang (ronden, startchunk) blijft
    placeTrailer(p);
    recoveries++;
}

int Race::damageFromImpulse(float j) {
    if (j < 8000.f) return 0;
    j = std::min(j, 35000.f);
    int pct = (int)(j * 0.0028571428f);  // /350 → 22..100
    return std::clamp((int)(6.f * 0.01f * pct), 0, 6);
}

void Race::step(const CarInput& playerIn, bool playerAuto, float dt) {
    time_ += dt;
    fastTime = std::max(0.f, fastTime - dt);
    freezeTime = std::max(0.f, freezeTime - dt);
    invulnTime = std::max(0.f, invulnTime - dt);
    // Turbo (FUN_0043a9d0): zolang ingedrukt en voorraad > 0: elke 100 ms 1 eraf
    turboActive = playerIn.turbo && turbo > 0 && !playerAuto && !wrecked;
    if (turboActive) {
        turboTick += dt;
        while (turboTick >= 0.1f && turbo > 0) { turbo -= 1; turboTick -= 0.1f; }
    } else {
        turboTick = 0;
    }
    std::vector<const CarState*> others;
    // aanhangers als "auto" voor de AI (remmen/inhalen/uitwijken): midden van de aanhanger, koers
    // en snelheid langs zijn lengte
    std::vector<CarState> trailerStates(racers.size());
    for (size_t j = 0; j < racers.size(); j++) {
        const Trailer& t = racers[j].trailer;
        if (!t.on) continue;
        CarState& ts = trailerStates[j];
        ts.pos = t.pos + t.fwd * (0.5f * (t.model.minZ + t.model.maxZ));
        ts.yaw = std::atan2(-t.fwd.x, -t.fwd.z);
        ts.vLong = ts.speed = dot(t.vel, normalize(Vec3(t.fwd.x, 0, t.fwd.z)));
    }
    for (size_t i = 0; i < racers.size(); i++) {
        Racer& r = racers[i];
        others.clear();
        for (size_t j = 0; j < racers.size(); j++) {
            if (j != i) others.push_back(&racers[j].s);
            if (j != i && racers[j].trailer.on) others.push_back(&trailerStates[j]);
        }
        for (auto& tc : traffic)  // verkeer in de buurt
            if (length(tc.s.pos - r.s.pos) < 1200.f) others.push_back(&tc.s);
        for (auto& cp : cops)     // politie
            if (length(cp.s.pos - r.s.pos) < 1200.f) others.push_back(&cp.s);
        r.ai.halfWidth = r.model.halfWidth;
        // Dwarszitten (FUN_00402c00/FUN_00402e40, FSM 0x14 via FUN_0040add0): begint als de racer 2 chunks
        // achter tot 8 vóór de speler zit en in de stand vóór hem staat; blijft zolang hij 1–5 chunks vóór de
        // speler zit en vóór hem staat. Gedrag: strook van de speler kiezen (eigen uitwerking van de strookvoorkeur).
        static const bool noBlock = std::getenv("VR_NO_BLOCK") != nullptr;  // test: dwarszitten uit
        if (!noBlock && !r.player && r.behavior == "IRRITATING" && !racers.empty() && racers[0].player) {
            const Racer& P = racers[0];
            float d = r.ai.progress() - P.ai.progress();
            bool ahead = position((int)i) < position(0);
            bool was = r.irritating;
            bool now = was ? (d > 0.5f && d < 6.f && ahead) : (d >= -2.f && d < 8.f && ahead);
            r.irrTime += dt;
            // demping (eigen): minstens 1,5 s volhouden, en na stoppen 1 s wachten
            if (now != was && r.irrTime >= (was ? 1.5f : 1.f)) { r.irritating = now; r.irrTime = 0; }
            if (r.irritating && !was) r.blockCount++;
            r.ai.block = r.irritating && !P.finished;
            r.ai.blockPos = P.s.pos;
        }
        CarInput in = r.ai.update(r.s, dt, others);  // ook voor de speler: voortgang bijhouden
        if (r.player && !playerAuto) { in = playerIn; in.turbo = turboActive; }
        if (r.player && fastTime > 0) in.boost = 4.f;   // fast-forward (eigen invulling: +4 m/s²)
        if (r.player && wrecked) in = CarInput{0, 1, 0};
        if (r.player && std::getenv("VR_TEST_STOP"))  // test: speler remt als een agent hem 4 s volgt
            for (auto& cp : cops)
                if (cp.state == Cop::Chase && cp.target == (int)i && cp.chaseTime > 4.f) in = CarInput{0, 1, 0};
        if (r.held > 0) {  // aangehouden door de politie: stilstaan
            r.held -= dt;
            in = CarInput{0, 1, 0};
            r.ai.stuck = 0; r.ai.reverse = 0;
        }
        if (!r.player && freezeTime > 0) {              // FreezeRacers: tegenstanders staan stil
            r.s.vLong = r.s.vLat = r.s.yawRate = r.s.speed = 0;
            r.aiIn = AiInput();
            r.ai.stuck = 0; r.ai.reverse = 0;           // stilstaan door bevriezen is geen vastlopen
            continue;
        }
        if (r.arcade && !r.player) {
            AiInput& a = r.aiIn;
            a.steer = aiSteerTowards(r.s, r.ai.lastTarget);
            updateTargetState((int)i);
            // FUN_00401910: doelsnelheid = min(bochtsnelheid, catch-up)
            int n6 = r.ai.node;
            for (int k = 0; k < 6 && n6 >= 0; k++) { int nx = world_->laneStep(n6); if (nx < 0) break; n6 = nx; }
            float target = 3.4e38f;
            if (n6 >= 0) {
                int err = std::min(500, std::abs(aiHeadingError(r.s, world_->lanes[n6].pos)));
                target = 70.f - err / std::max(r.skillValue, 1.f);  // FUN_00401200
            }
            target = std::min(target, catchUpLimit((int)i));
            target = std::min(target, r.ai.lastLimit);              // eigen: voorligger
            r.targetSpeed = target;
            if (r.ai.reverse > 0) {  // achteruit uit een vastloper (eigen): tegensturen, max 4 m/s
                a.steer = -a.steer;
                a.gas = 0;
                a.brake = r.s.vLong < -4.f ? 0.f : 100.f;
            } else if (r.s.vLong >= target) {
                a.brake = std::min(100.f, a.brake + 200.f * dt);
                a.gas = 0;
            } else {
                a.gas = std::min(100.f, a.gas + 75.f * dt);
                a.brake = 0;
            }
            if (r.held > 0) { a.gas = 0; a.brake = 100; }
            stepAiCar(r.s, r.aiExtra, a, r.aiCar, *world_, dt, r.model.halfWidth);
        } else {
            stepCar(r.s, in, r.phys, *world_, dt, r.model.halfLength, r.model.halfWidth);
        }
        if (r.s.impact > 1.f) {  // vangrail: impuls = m·(1+e)·v_in
            float j = r.phys.mass * 1.05f * r.s.impact;
            if (hits.size() < 64) hits.push_back({r.s.pos, j});
            if (sparkHits.size() < 32) sparkHits.push_back({r.s.pos, j});
            if (r.player && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(j));
        }
        if (r.s.airborne) r.maxAir = std::max(r.maxAir, r.s.airTime);
        if (std::getenv("VR_JUMP") && r.s.airborne && r.s.airTime <= dt * 1.5f)
            std::printf("los     %-12s t=%.1f pos %.0f,%.0f,%.0f v=%.1f vY %.1f knoop %d\n", r.name.c_str(), time_,
                        r.s.pos.x, r.s.pos.y, r.s.pos.z, r.s.speed, r.s.vY, r.ai.node);
        if (r.s.landImpact > 0) {
            r.maxLand = std::max(r.maxLand, r.s.landImpact);
            // Harde landing: alleen een klapgeluid (eigen invulling). Geen schade: het origineel had geen
            // valschade (Lars, 28-11).
            if (r.s.landImpact > 8.f && hits.size() < 64) hits.push_back({r.s.pos, r.phys.mass * r.s.landImpact});
            if (std::getenv("VR_JUMP") && r.s.landImpact > 2.f)
                std::printf("landing %-12s t=%.1f pos %.0f,%.0f,%.0f v=%.1f neer %.1f m/s stamp %.0f° kantel %.0f°\n",
                            r.name.c_str(), time_, r.s.pos.x, r.s.pos.y, r.s.pos.z, r.s.speed, r.s.landImpact,
                            r.s.pitch * 57.3f, r.s.roll * 57.3f);
        }
        if (r.s.airborne && r.s.airTime >= 0.25f && r.s.airTime - dt < 0.25f) r.jumps++;
        if (r.s.objHit && !r.objHitPrev) {
            r.objHits++;
            if (std::getenv("VR_OBJ"))
                std::printf("objhit %-12s t=%.1f pos %.0f,%.0f v=%.1f knoop %d shift %.1f ontwijkt %d grens %.1f\n",
                            r.name.c_str(), time_, r.s.pos.x, r.s.pos.z, r.s.speed, r.ai.node, r.ai.avoidShift,
                            (int)r.ai.avoiding, r.ai.lastLimit);
        }
        r.objHitPrev = r.s.objHit;
        checkFinish(r);
    }
    collideCars();
    for (auto& rc : racers) updateTrailer(rc, dt);
    // Aanhanger remt de speler af (origineel FUN_0041ef00, alleen de speler: DAT_0054cff0): zodra de aanhanger
    // > 1 m/s rijdt, kracht op de auto in de trekhaak = massa aanhanger (Car_cfg 300 kg) × (0,98·sin, −1,96·cos)
    // van de knikhoek: ~590 N naar achteren bij rechtuit, plus een dwarscomponent naar de kant van de aanhanger.
    // Achteruit (vLong < 0) gebruikt het origineel andere getallen; hier dan geen kracht (aanname).
    if (!std::getenv("VR_NO_TRAILER_DRAG"))
        for (auto& rc : racers) {
            if (!rc.player || !rc.trailer.on || rc.trailer.loose || rc.s.vLong < 0 || length(rc.trailer.vel) <= 1.f || rc.s.airborne) continue;
            const float mTrailer = rc.trailer.mass;
            Vec3 f = rc.s.forward(), back{-f.x, 0, -f.z}; back = normalize(back);
            Vec3 arm = rc.trailer.pos - (rc.s.pos - f * rc.trailer.hitch); arm.y = 0;
            float al = length(arm);
            if (al < 1e-3f) continue;
            float sa = (back.x * arm.z - back.z * arm.x) / al, ca = dot(back, arm) / al;  // knikhoek t.o.v. rechtuit
            float fLong = -1.96f * mTrailer * ca;           // N, langs de auto (− = naar achteren)
            float fLat = 0.98f * mTrailer * sa;             // N, dwars
            Vec3 rt{-f.z, 0, f.x};
            float side = dot(normalize(arm), rt) >= 0 ? 1.f : -1.f;
            rc.s.vLong += fLong / rc.phys.mass * dt;
            rc.s.vLat += side * std::fabs(fLat) / rc.phys.mass * dt;
            rc.s.speed = rc.s.vLong;
        }
    collideTrailers();
    updateTraffic(dt);
    collideTraffic();
    updatePolice(dt);
    collidePolice();
    for (auto& rc : racers) updateAttached(rc, dt);
    for (auto& rc : racers) clampTrailer(rc);  // na alle botsingen die de auto nog kunnen draaien
    // Omver te rijden objecten (eigen invulling van object_flyup): auto raakt object → object krijgt
    // de autosnelheid × 1,2 + 3 m/s omhoog en valt om; auto verliest impuls naar massaverhouding.
    for (auto& rc : racers) {
        for (int id : world_->movablesNear(rc.s.pos.x, rc.s.pos.z)) {
            MovState& ms = movState[id];
            if (ms.hit) continue;
            const auto& kind = world_->movableKinds[world_->movables[id].kind];
            Vec3 d = ms.pos - rc.s.pos; d.y = 0;
            float reach = kind.radius + rc.model.halfWidth * 1.1f;
            if (length(d) > reach || std::fabs(ms.pos.y - rc.s.pos.y) > 40.f) continue;
            Vec3 f = rc.s.forward(), rt{-f.z, 0, f.x};
            Vec3 v = f * rc.s.vLong + rt * rc.s.vLat;  // m/s
            float sp = length(v);
            if (sp < 1.f) continue;
            ms.hit = true;
            ms.vel = v * 1.2f + Vec3(0, 3.f, 0);
            ms.yaw = std::atan2(-v.x, v.z);
            ms.tiltRate = 4.f + sp * 0.2f;
            float mc = rc.phys.mass, mo = kind.mass;
            float keep = (mc - 0.5f * mo) / (mc + mo);  // aanname: deel van de snelheid gaat verloren
            rc.s.vLong *= std::max(0.5f, keep + 0.5f * mo / (mc + mo));
            rc.s.speed = rc.s.vLong;
            float j = mo * sp * 1.3f;
            if (rc.player && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(j));
            if (movHits.size() < 32) movHits.push_back({ms.pos, kind.type});
        }
    }
    for (auto& ms : movState) {
        if (!ms.hit) continue;
        ms.vel.y -= 9.8f * dt;
        ms.pos += ms.vel * (dt / kMetersPerUnit);
        ms.tilt = std::min(1.57f, ms.tilt + ms.tiltRate * dt);
        float gy;
        if (world_->groundHeight(ms.pos.x, ms.pos.z, ms.pos.y + 30.f, gy) && ms.pos.y < gy) {
            ms.pos.y = gy;
            ms.vel = ms.vel * 0.5f;
            ms.vel.y = std::fabs(ms.vel.y) * 0.3f;
            if (length(ms.vel) < 0.5f) ms.vel = Vec3();
        }
    }
    if (damage >= 100.f) wrecked = true;  // TOTAL LOSS
    // Bonussen oppakken (aanname: binnen 2,5 m in het platte vlak en 4 m in de hoogte); terugkomen na
    // respawntime (Bonus.dso; −1 = nooit)
    for (size_t b = 0; b < bonusTaken.size(); b++) {
        const auto& spot = world_->bonuses[b];
        const auto& kind = world_->bonusKinds[spot.kind];
        if (bonusTaken[b] >= 0) {
            bonusTaken[b] += dt;
            if (kind.respawn > 0 && bonusTaken[b] > kind.respawn) bonusTaken[b] = -1.f;
            continue;
        }
        if (kind.effect == World::Effect::None || wrecked) continue;
        Vec3 d = (racers[0].s.pos - spot.pos) * kMetersPerUnit;
        if (d.x * d.x + d.z * d.z < 2.5f * 2.5f && std::fabs(d.y) < 4.f) {
            bonusTaken[b] = 0;
            switch (kind.effect) {
                case World::Effect::Sunny: sunnies += (int)kind.amount; break;
                case World::Effect::Turbo: turbo = std::min(100.f, turbo + kind.amount); break;
                case World::Effect::Repair: damage = std::max(0.f, damage - kind.amount); break;
                case World::Effect::Fast: fastTime = kind.amount; break;
                case World::Effect::Freeze: freezeTime = kind.amount; break;
                case World::Effect::Invuln: invulnTime = kind.amount; break;
                default: break;
            }
            pickups.push_back(spot.kind);
        }
    }
}

// Twee cirkels per auto (voor- en achterkant). Duw uit elkaar naar massa en geef een impuls
// langs de normaal met restitutie 0,05.
void Race::collideCars() {
    const float e = 0.05f;
    for (size_t i = 0; i < racers.size(); i++)
        for (size_t j = i + 1; j < racers.size(); j++) {
            Racer& A = racers[i]; Racer& B = racers[j];
            if (std::fabs(A.s.pos.y - B.s.pos.y) > 40.f) continue;
            if (length(A.s.pos - B.s.pos) > (A.model.halfLength + B.model.halfLength) * 1.2f) continue;
            Vec3 fa = A.s.forward(), fb = B.s.forward();
            float ra = A.model.halfWidth * 1.05f, rb = B.model.halfWidth * 1.05f;
            float oa = std::max(0.f, A.model.halfLength - ra), ob = std::max(0.f, B.model.halfLength - rb);
            float best = 0; Vec3 normal;
            float offA[12], offB[12];
            int nA = bodyOffsets(oa, ra, offA), nB = bodyOffsets(ob, rb, offB);
            for (int ia = 0; ia < nA; ia++)
                for (int ib = 0; ib < nB; ib++) {
                    Vec3 ca = A.s.pos + fa * offA[ia], cb = B.s.pos + fb * offB[ib];
                    Vec3 d = ca - cb; d.y = 0;
                    float dist = length(d), pen = ra + rb - dist;
                    if (pen > best) { best = pen; normal = dist > 1e-3f ? d * (1.f / dist) : Vec3(1, 0, 0); }
                }
            if (best <= 0) continue;
            float ma = A.phys.mass, mb = B.phys.mass;
            A.s.pos += normal * (best * mb / (ma + mb));
            B.s.pos += normal * (-best * ma / (ma + mb));
            Vec3 rA{-fa.z, 0, fa.x}, rB{-fb.z, 0, fb.x};
            Vec3 va = fa * A.s.vLong + rA * A.s.vLat, vb = fb * B.s.vLong + rB * B.s.vLat;
            float vn = dot(va - vb, normal);
            if (vn < 0) {
                float jimp = -(1.f + e) * vn / (1.f / ma + 1.f / mb);
                va += normal * (jimp / ma);
                vb += normal * (-jimp / mb);
                A.s.vLong = dot(va, fa); A.s.vLat = dot(va, rA); A.s.speed = A.s.vLong;
                B.s.vLong = dot(vb, fb); B.s.vLat = dot(vb, rB); B.s.speed = B.s.vLong;
                if (-vn > 1.f) {
                    A.collisions++; B.collisions++;
                    if (hits.size() < 64) hits.push_back({(A.s.pos + B.s.pos) * 0.5f, jimp});
                    if (sparkHits.size() < 32) sparkHits.push_back({(A.s.pos + B.s.pos) * 0.5f, jimp});
                    // origineel FUN_004109d0: botst een racer met de speler → spreekverzoek 6 (botsingszin)
                    if (A.player != B.player && playerBumps.size() < 8)
                        playerBumps.push_back((int)((A.player ? &B : &A) - racers.data()));
                }
                if ((A.player || B.player) && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(jimp));
            }
        }
}

// Auto's tegen aanhangers van anderen (eigen code, zelfde aanpak als collideCars): aanhanger = twee
// cirkels langs zijn lengte, massa uit Car_cfg (300 kg). De aanhanger wordt opzij geduwd (de dissel
// trekt hem de volgende stap terug) en de helft van de stoot gaat door naar de trekkende auto, zodat
// die meeslingert.
void Race::collideTrailers() {
    const float e = 0.05f;
    for (size_t ti = 0; ti < racers.size(); ti++) {
        Racer& T = racers[ti];
        Trailer& t = T.trailer;
        if (!t.on) continue;
        float rt = std::max(t.model.halfWidth, 6.f) * 1.05f;
        float z0 = t.model.minZ + rt, z1 = std::max(z0, t.model.maxZ - rt);
        float tLen = 0.5f * (t.model.maxZ - t.model.minZ);
        t.contactPrev = t.contact; t.contact = 0;
        for (size_t ci = 0; ci < racers.size(); ci++) {
            if (ci == ti) continue;  // eigen aanhanger
            Racer& C = racers[ci];
            if (std::fabs(C.s.pos.y - t.pos.y) > 40.f) continue;
            if (length(C.s.pos - t.pos) > (C.model.halfLength + tLen + rt) * 1.3f) continue;
            Vec3 fc = C.s.forward();
            float rc = C.model.halfWidth * 1.05f, oc = std::max(0.f, C.model.halfLength - rc);
            float best = 0; Vec3 normal;
            float offC[12]; int nC = bodyOffsets(oc, rc, offC);
            for (int ic = 0; ic < nC; ic++)
                for (float zt : {z0, z1}) {
                    Vec3 cc = C.s.pos + fc * offC[ic], ct = t.pos + t.fwd * zt;
                    Vec3 d = cc - ct; d.y = 0;
                    float dist = length(d), pen = rc + rt - dist;
                    if (pen > best) { best = pen; normal = dist > 1e-3f ? d * (1.f / dist) : Vec3(1, 0, 0); }
                }
            if (best <= 0) continue;
            unsigned bit = 1u << (ci & 31);
            bool fresh = !(t.contactPrev & bit);  // langsschampen telt als één aanrijding
            t.contact |= bit;
            float mc = C.phys.mass, mt = t.mass;
            C.s.pos += normal * (best * mt / (mc + mt));
            t.pos += normal * (-best * mc / (mc + mt));
            Vec3 rC{-fc.z, 0, fc.x};
            Vec3 vc = fc * C.s.vLong + rC * C.s.vLat;
            float vn = dot(vc - t.vel, normal);
            if (vn >= 0) continue;
            float jimp = -(1.f + e) * vn / (1.f / mc + 1.f / mt);
            vc += normal * (jimp / mc);
            C.s.vLong = dot(vc, fc); C.s.vLat = dot(vc, rC); C.s.speed = C.s.vLong;
            t.vel += normal * (-jimp / mt);
            // helft van de stoot naar de trekkende auto (via de dissel)
            Vec3 fT = T.s.forward(), rT{-fT.z, 0, fT.x};
            Vec3 vT = fT * T.s.vLong + rT * T.s.vLat + normal * (-0.5f * jimp / T.phys.mass);
            T.s.vLong = dot(vT, fT); T.s.vLat = dot(vT, rT); T.s.speed = T.s.vLong;
            // en een draai: stoot achter de auto → koers verandert (arm = trekhaak + dissel)
            float arm = (t.hitch + t.tongue) * kMetersPerUnit;
            Vec3 lat = normal * (-0.5f * jimp);
            // + koers = linksom; stoot naar rechts op de achterkant draait de neus naar links
            T.s.yawRate += dot(lat, rT) * arm / std::max(T.phys.inertia, 1.f);
            if (-vn > 1.f && fresh) {
                C.collisions++; T.collisions++; t.hits++;
                if (std::getenv("VR_TRAILER"))
                    std::printf("aanhanger %-12s geraakt door %-12s t=%.1f pos %.0f,%.0f,%.0f vn %.1f vC %.1f vT %.1f lucht %d/%d\n",
                                T.name.c_str(), C.name.c_str(), time_, t.pos.x, t.pos.y, t.pos.z, -vn, C.s.speed,
                                T.s.speed, (int)C.s.airborne, (int)T.s.airborne);
                if (hits.size() < 64) hits.push_back({(C.s.pos + t.pos) * 0.5f, jimp});
                if (sparkHits.size() < 32) sparkHits.push_back({(C.s.pos + t.pos) * 0.5f, jimp});
            }
            if ((C.player || T.player) && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(jimp));
        }
    }
}

// Stand (origineel FUN_0040a650): chunkteller, bij gelijkheid FUN_00409f80 = ligt de ander langs de wegrichting
// vóór je. Hier:
//  - chunkteller = progress() + verschil in startchunk t.o.v. racer 0 (progress() telt vanaf de eigen startchunk;
//    zonder correctie staat een auto verder achteraan op de grid gelijk met de auto's vóór hem en "haalt" hij ze
//    te vroeg in); op een circuit naar (−n/2, n/2].
//  - onze chunk = dichtstbijzijnde chunkmidden (niet de chunk waar de auto echt in staat) en de chunkvolgorde loopt
//    niet overal netjes in een lijn → bij minder dan 3 chunks verschil beslist de vóór/achter-test langs de weg.
float Race::rankProgress(int i) const {
    const Racer& r = racers[i];
    int n = (int)r.ai.path.size();
    int off = (int)r.ai.startChunk - (int)racers[0].ai.startChunk;
    if (n > 0) { off %= n; if (off > n / 2) off -= n; if (off <= -n / 2) off += n; }
    return r.ai.progress() + (float)off;
}

bool Race::rankAhead(int o, int me) const {
    float d = rankProgress(o) - rankProgress(me);
    if (std::fabs(d) >= 3.f) return d > 0;
    // één gezamenlijke wegrichting per paar (die van de racer met het laagste nummer), zodat a-vóór-b en
    // b-vóór-a nooit allebei waar zijn
    const Racer& R = racers[std::min(o, me)];
    const auto& path = R.ai.path;
    size_t n = path.size();
    Vec3 dir;
    if (n >= 3) { size_t c = R.ai.next % n; dir = path[(c + 1) % n] - path[(c + n - 1) % n]; }
    dir.y = 0;
    Vec3 f = R.s.forward(); f.y = 0;
    if (length(dir) < 1e-3f || dot(normalize(dir), normalize(f)) < -0.3f) dir = f;  // wegrichting onbruikbaar → rijrichting
    else {
        // in bochten wijkt de lijn door de chunkmiddens af: rijrichting van beide auto's meewegen als ze ongeveer
        // dezelfde kant op rijden (gezamenlijk, dus nog steeds hetzelfde voor a/b en b/a)
        Vec3 fa = racers[o].s.forward(), fb = racers[me].s.forward(); fa.y = 0; fb.y = 0;
        fa = normalize(fa); fb = normalize(fb);
        Vec3 dn = normalize(dir);
        if (dot(fa, dn) > 0.7f && dot(fb, dn) > 0.7f) dir = dn + fa + fb;
    }
    Vec3 dp = racers[o].s.pos - racers[me].s.pos; dp.y = 0;
    return dot(dp, normalize(dir)) > 0;
}

int Race::position(int racer) const {
    // per racer: hoeveel anderen liggen vóór (gefinishten op finishvolgorde); daarna sorteren op dat aantal en de
    // chunkteller, zodat elke plek precies één keer voorkomt (de vóór/achter-test is niet altijd transitief)
    size_t n = racers.size();
    std::vector<std::pair<std::pair<int, float>, int>> key(n);
    for (size_t a = 0; a < n; a++) {
        const Racer& me = racers[a];
        int cnt = 0;
        for (size_t i = 0; i < n; i++) {
            if (i == a) continue;
            const Racer& o = racers[i];
            if (o.finished && (!me.finished || o.finishOrder < me.finishOrder)) cnt++;
            else if (!o.finished && !me.finished && rankAhead((int)i, (int)a)) cnt++;
        }
        key[a] = {{cnt, -rankProgress((int)a)}, (int)a};
    }
    std::sort(key.begin(), key.end());
    for (size_t k = 0; k < n; k++) if (key[k].second == racer) return (int)k + 1;
    return (int)n;
}

// ---------------------------------------------------------------- catch-up (ai_racer.cpp)

int Race::racerAtPosition(int pos0) const {
    for (size_t i = 0; i < racers.size(); i++)
        if (position((int)i) - 1 == pos0) return (int)i;
    return -1;
}

// FUN_00410740: TARGETPOS per voortgangsdeciel. Slechter dan doel → versnellen (vmax[5] +
// SpeedUpFactor), beter → inhouden. Letterlijk nagebouwd, ook het eigenaardige dat de
// versnelling blijft staan als de toestand van 1 naar 2 springt.
void Race::updateTargetState(int i) {
    Racer& r = racers[i];
    float total = (float)std::max<size_t>(1, r.ai.path.size()) * laps_;
    int dec = (int)(std::max(0.f, r.ai.progress()) * 100.f / total * 0.1f);
    dec = std::clamp(dec, 0, 9);
    int tgt = r.targetPos[dec];
    int pos = position(i) - 1;
    auto unboost = [&] { r.aiCar.vmax[5] -= speedUp_; r.catchState = 0; };
    if (tgt == -1) {
        if (r.catchState == 1) unboost(); else r.catchState = 0;
        return;
    }
    if (tgt < pos) {
        if (r.catchState != 1) { r.catchState = 1; r.aiCar.vmax[5] += speedUp_; }
        return;
    }
    if (tgt > pos) { r.catchState = 2; return; }
    if (r.catchState != 1) { r.catchState = 0; return; }
    if (pos == (int)racers.size() - 1) return;
    int j = racerAtPosition(pos + 1);
    if (j >= 0 && std::fabs(chunkDiff(i, j)) < 5.f) return;
    unboost();
}

// FUN_00401230: snelheidsgrens voor tegenstander i (3,4e38 = geen).
float Race::catchUpLimit(int i) const {
    const Racer& r = racers[i];
    float vp = racers[0].s.vLong;
    if (level_ != 2) {
        float closeChunk = level_ == 0 ? closeChunkEasy_ : closeChunkNormal_;
        float d = chunkDiff(i, 0);  // > 0: tegenstander ligt voor op de speler
        if (vp > catchUpSpeed_ && d > farChunk_)
            return std::max(10.f, vp - (level_ == 0 ? farEasy_ : farNormal_));
        if (vp > catchUpSpeed_ && d > closeChunk)
            return std::max(10.f, vp - (level_ == 0 ? closeEasy_ : closeNormal_));
    }
    if (r.catchState == 2) return r.aiCar.vmax[5] - slowDown_;
    int pos = position(i) - 1, ppos = position(0) - 1;
    if (r.catchState != 1 && pos < ppos) {
        // wacht op de racer direct achter je als die te ver achterblijft (opponent.ini DISTANCE)
        int j = racerAtPosition(pos + 1);
        if (j >= 0 && racers[j].s.vLong >= 20.f) {
            float dist = std::fabs(chunkDiff(i, j));
            int idx = std::min(pos + 1, 4);
            if (distance_[idx] < dist) return racers[j].s.vLong - 5.f;
        }
    }
    return 3.4e38f;
}
