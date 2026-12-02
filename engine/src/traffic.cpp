// Rondrijdend verkeer (zie TrafficCar in race.h).
//
// Origineel: traffic.ini [Traffic Track N] (soort,aantal; MAX_TRAFFIC_LEFT/RIGHT; de aantallen tellen
// op tot links + rechts), Car_cfg.ini [traffic] (VEHICLEnn, model VEH_nn in gen_anim.ini, massa),
// game.ini Traffic=1 / traffic_ai_model=1 ("M25"). De verkeers-AI zelf is niet ontcijferd.
// AANNAMES (eigen model):
//   - voertuigen rijden over de .dmp-rijbanen; rijrichting van een baan = teken van het inproduct
//     met de racerichting (roadCenters) bij de dichtstbijzijnde chunk;
//   - rechts (MAX_TRAFFIC_RIGHT) = zelfde richting als de racers, links = tegenliggers;
//   - kruissnelheid 11–16 m/s (40–58 km/u), optrekken 2,5 m/s², remmen 7 m/s²;
//   - ze verschijnen 150–400 m vóór de speler (bij de start 40–400 m) en verdwijnen ver achter hem;
//   - na een aanrijding glijden ze los uit (6 m/s² wrijving) en blijven staan.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "race.h"

float Race::rnd() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return (rng_ & 0xffffff) / (float)0x1000000;
}

bool Race::setupTraffic(const Archive& ar, const std::string& dataDir, int etappe, std::string& err) {
    trafficKinds.clear(); trafficMass.clear(); trafficPool_.clear(); traffic.clear();
    lanesSame_.clear(); lanesOpp_.clear(); laneDir_.clear();
    Ini game;
    if (game.load(dataDir + "/game.ini")) {
        for (auto* sec : {"general", "game", "options"}) {
            std::string v = game.get(sec, "traffic");
            if (!v.empty()) { if (std::atoi(v.c_str()) == 0) trafficOn = false; break; }
        }
    }
    Ini tr, cfg;
    if (!tr.load(dataDir + "/traffic.ini") || !cfg.load(dataDir + "/Car_cfg.ini")) { trafficOn = false; return true; }
    std::string sec = "traffic track " + std::to_string(etappe);
    int n = std::atoi(tr.get(sec, "count").c_str());
    maxLeft_ = std::atoi(tr.get(sec, "max_traffic_left").c_str());
    maxRight_ = std::atoi(tr.get(sec, "max_traffic_right").c_str());
    int nt = std::atoi(cfg.get("traffic", "count").c_str());
    for (int i = 0; i < n; i++) {
        auto p = splitCsv(tr.get(sec, std::to_string(i)));
        if (p.size() < 2) continue;
        for (int k = 0; k < nt; k++) {
            auto c = splitCsv(cfg.get("traffic", std::to_string(k)));
            if (c.size() < 6 || lower(c[0]) != lower(p[0])) continue;
            CarModel m; std::string e2;
            if (!loadCar(ar, dataDir, 0, lower(c[1]), std::atoi(c[5].c_str()), m, e2, "gen_anim.ini")) {
                err = "verkeer " + c[1] + ": " + e2;
                break;
            }
            int kind = (int)trafficKinds.size();
            trafficKinds.push_back(std::move(m));
            trafficMass.push_back(std::stof(c[4]));
            for (int q = 0; q < std::atoi(p[1].c_str()); q++) trafficPool_.push_back(kind);
            break;
        }
    }
    if (trafficKinds.empty()) { trafficOn = false; return true; }
    // rijrichting per rijbaanknoop
    const World& w = *world_;
    const auto& rc = w.roadCenters;
    laneDir_.assign(w.lanes.size(), 0);
    if (rc.size() > 2) {
        for (size_t i = 0; i < w.lanes.size(); i++) {
            int nx = w.lanes[i].next;
            if (nx < 0) continue;
            Vec3 d = w.lanes[nx].pos - w.lanes[i].pos;
            size_t best = 0; float bd = 1e30f;
            for (size_t c = 0; c < rc.size(); c++) {
                Vec3 e = rc[c] - w.lanes[i].pos; e.y = 0;
                float dd = dot(e, e);
                if (dd < bd) { bd = dd; best = c; }
            }
            if (bd > 600.f * 600.f) continue;  // ver van de route
            size_t c1 = best + 1 < rc.size() ? best + 1 : best, c0 = best + 1 < rc.size() ? best : best - 1;
            Vec3 rd = rc[c1] - rc[c0];
            float s = dot(normalize(Vec3(d.x, 0, d.z)), normalize(Vec3(rd.x, 0, rd.z)));
            if (s > 0.5f) laneDir_[i] = 1;
            else if (s < -0.5f) laneDir_[i] = -1;
        }
    }
    // Knopen op het wegdek: de .dmp heeft stroken zonder wegvlak eronder (etappe 0: linkerstroken van chunk
    // 0–48 lopen door de bebouwing; Parijs chunk 157–162 en 395–402). Verkeer rijdt alleen waar de knoop, het
    // midden en de volgende knoop op een ROAD- of EXTRA-vlak liggen (eigen regel, nagekeken met tools/rmp).
    laneOnRoad_.assign(w.lanes.size(), 0);
    auto onRoad = [&](const Vec3& q) {
        float gy; int kind = -1;
        return w.groundHeight(q.x, q.z, q.y + 40.f, gy, nullptr, &kind) && (kind == ROAD || kind == EXTRA) &&
               std::fabs(gy - q.y) < 60.f;
    };
    for (size_t i = 0; i < w.lanes.size(); i++) {
        int nx = w.laneStep((int)i);
        if (nx < 0) continue;
        const Vec3 &a = w.lanes[i].pos, &b = w.lanes[nx].pos;
        laneOnRoad_[i] = onRoad(a) && onRoad((a + b) * 0.5f) && onRoad(b);
    }
    // marge (Lars, Parijs: ze reden nog net te ver): ook de twee stukken daarna moeten op het wegdek liggen,
    // zodat het verkeer ±25 m vóór het punt waar de strook van de weg af gaat al stilstaat
    for (int pass = 0; pass < 2; pass++) {
        std::vector<char> ok = laneOnRoad_;
        for (size_t i = 0; i < w.lanes.size(); i++) {
            int nx = w.laneStep((int)i);
            if (ok[i] && nx >= 0 && !laneOnRoad_[nx]) ok[i] = 0;
        }
        laneOnRoad_ = ok;
    }
    // ---- .pth: afslagen (exit_traffic_always, type 12) en invoegingen (insert_traffic, type 10) ----
    // Bestand: i32 -1, u32 aantal; per route i32 beginchunk, i32 eindchunk, i32 type, 2 × i32, u32 n,
    // n × (u32, f32 x, y, z). Afslag: begint naast de racebaan bij de chunk en loopt van de baan af; al het
    // verkeer aan die kant slaat daar af (Parijs chunk 130: vóór het park bij de Eiffeltoren). Invoeging:
    // begint ver weg en eindigt op de baan; vanaf daar is er weer verkeer. Kant = die van de dichtstbijzijnde
    // knoop (.pmp-waypointlijst). Eigen invulling: tussen afslag en invoeging verschijnt geen verkeer.
    trafficExits_.clear();
    trafficInserts_.clear();
    crossRoutes_.clear();
    int nch = std::max(1, w.chunkCount);
    for (auto& a : trafficAllowed_) a.assign(nch, 1);
    {
        Bytes pth;
        auto nearestNode = [&](const Vec3& q) {
            int best = -1; float bd = 1e30f;
            for (size_t i = 0; i < w.lanes.size(); i++) {
                if (w.laneSide.empty() || w.laneSide[i] < 0) continue;
                Vec3 d = w.lanes[i].pos - q; d.y = 0;
                float dd = dot(d, d);
                if (dd < bd) { bd = dd; best = (int)i; }
            }
            return best;
        };
        std::vector<std::pair<int, int>> onAt[2], offAt[2];  // (chunk, 1) per kant
        if (readFile(dataDir + "/etappe" + std::to_string(etappe) + ".pth", pth) && pth.size() >= 8) {
            size_t o = 4;
            auto rd = [&](void* p, size_t n) { if (o + n <= pth.size()) std::memcpy(p, pth.data() + o, n); o += n; };
            uint32_t cnt = 0; rd(&cnt, 4);
            for (uint32_t r = 0; r < cnt && o < pth.size(); r++) {
                int32_t h[5]; uint32_t k = 0;
                rd(h, 20); rd(&k, 4);
                std::vector<Vec3> pts;
                for (uint32_t i = 0; i < k; i++) { uint32_t u; float f[3]; rd(&u, 4); rd(f, 12); pts.push_back(Vec3(f[0], f[1], -f[2])); }
                if (h[2] == 9 && pts.size() >= 2) {  // kruisend verkeer
                    CrossRoute cr; cr.begin = h[0]; cr.end = h[1]; cr.pts = pts;
                    cr.period = h[4] > 0 ? h[4] / 1000.f : 4.f;
                    for (size_t k = 1; k < pts.size(); k++) cr.length += length(pts[k] - pts[k - 1]) * kMetersPerUnit;
                    crossRoutes_.push_back(cr);
                    continue;
                }
                if (pts.empty() || (h[2] != 10 && h[2] != 12)) continue;
                if (h[2] == 10 && pts.size() >= 2) trafficInserts_.push_back({h[0], h[1], pts});
                int nd = nearestNode(h[2] == 12 ? pts.front() : pts.back());
                if (nd < 0) continue;
                int side = w.laneSide[nd], ch = w.laneChunk[nd];
                if (h[2] == 12) { trafficExits_.push_back({side, ch, pts}); offAt[side].push_back({ch, 1}); }
                else onAt[side].push_back({ch, 1});
            }
        }
        // rechts loopt het verkeer met de chunks op, links (tegenliggers) af; twee keer rond voor rondes
        for (int side = 0; side < 2; side++) {
            if (offAt[side].empty()) continue;
            std::vector<char> off(nch, 0), on(nch, 0);
            for (auto& e : offAt[side]) if (e.first >= 0 && e.first < nch) off[e.first] = 1;
            for (auto& e : onAt[side]) if (e.first >= 0 && e.first < nch) on[e.first] = 1;
            char state = 1;
            for (int pass = 0; pass < 2; pass++)
                for (int k = 0; k < nch; k++) {
                    int c = side == 1 ? k : nch - 1 - k;
                    if (on[c]) state = 1;
                    trafficAllowed_[side][c] = state;
                    if (off[c]) state = 0;
                }
        }
    }
    for (size_t i = 0; i < w.lanes.size(); i++) {
        if (!laneOnRoad_[i] || !laneAllowed((int)i)) continue;
        {
            if (laneDir_[i] > 0) lanesSame_.push_back((int)i);
            else if (laneDir_[i] < 0) lanesOpp_.push_back((int)i);
        }
    }
    if (std::getenv("VR_TRAFFIC")) {
        for (int side = 0; side < 2; side++) {
            std::printf("verkeer %s: geen verkeer in chunks", side ? "rechts" : "links");
            for (int c = 0; c < (int)trafficAllowed_[side].size(); c++)
                if (!trafficAllowed_[side][c] && (c == 0 || trafficAllowed_[side][c - 1])) {
                    int e = c; while (e + 1 < (int)trafficAllowed_[side].size() && !trafficAllowed_[side][e + 1]) e++;
                    std::printf(" %d-%d", c, e);
                }
            std::printf("\n");
        }
        std::printf("afslagen: %zu\n", trafficExits_.size());
        for (size_t k = 0; k < trafficKinds.size(); k++)
            std::printf("verkeersmodel %zu: %.1f × %.1f m, %.0f kg\n", k, 2 * trafficKinds[k].halfLength * kMetersPerUnit,
                        2 * trafficKinds[k].halfWidth * kMetersPerUnit, trafficMass[k]);
        int off = 0;
        for (size_t i = 0; i < w.lanes.size(); i++) if (!laneOnRoad_[i] && w.laneStep((int)i) >= 0) off++;
        std::printf("verkeersstroken: %zu mee, %zu tegen, %d knopen naast het wegdek\n", lanesSame_.size(), lanesOpp_.size(), off);
    }
    return true;
}

bool Race::laneAllowed(int n) const {
    const World& w = *world_;
    if (n < 0 || w.laneSide.empty() || w.laneSide[n] < 0 || w.laneChunk[n] < 0) return true;
    const auto& a = trafficAllowed_[w.laneSide[n]];
    return w.laneChunk[n] >= (int)a.size() || a[w.laneChunk[n]];
}

bool Race::spawnTraffic(bool oncoming, float minAhead, float maxAhead) {
    const auto& pool = oncoming ? lanesOpp_ : lanesSame_;
    if (pool.empty() || trafficPool_.empty() || racers.empty()) return false;
    const World& w = *world_;
    const CarState& p = racers[0].s;
    Vec3 f = p.forward();
    for (int tries = 0; tries < 40; tries++) {
        int n = pool[(size_t)(rnd() * pool.size()) % pool.size()];
        if (w.laneStep(n) < 0 || !laneOnRoad_[n] || !laneAllowed(n)) continue;
        Vec3 d = (w.lanes[n].pos - p.pos) * kMetersPerUnit;
        float ahead = dot(d, f), dist = length(d);
        if (ahead < minAhead || ahead > maxAhead || dist > maxAhead * 1.2f) continue;
        bool clear = true;
        for (auto& o : traffic) if (length(o.s.pos - w.lanes[n].pos) < 250.f) { clear = false; break; }
        for (auto& r : racers) if (clear && length(r.s.pos - w.lanes[n].pos) < 250.f) clear = false;
        if (!clear) continue;
        TrafficCar c;
        c.kind = trafficPool_[(size_t)(rnd() * trafficPool_.size()) % trafficPool_.size()];
        c.node = n; c.t = 0;
        c.oncoming = oncoming;
        c.cruise = 11.f + 5.f * rnd();
        c.s.pos = w.lanes[n].pos;
        float gy;
        if (w.groundHeight(c.s.pos.x, c.s.pos.z, c.s.pos.y + 60.f, gy)) c.s.pos.y = gy;
        Vec3 dir = w.lanes[w.laneStep(n)].pos - w.lanes[n].pos;
        c.s.yaw = std::atan2(-dir.x, -dir.z);
        c.s.vLong = c.s.speed = c.cruise;
        traffic.push_back(c);
        trafficSpawned++;
        return true;
    }
    return false;
}

void Race::resetTraffic() {
    traffic.clear();
    for (auto& in : trafficInserts_) in.active = false;
    trafficSpawned = trafficHits = 0;
    if (!trafficOn) return;
    for (int i = 0; i < maxRight_ * 3 && (int)traffic.size() < maxRight_; i++) spawnTraffic(false, 40.f, 400.f);
    int sameCount = (int)traffic.size();
    for (int i = 0; i < maxLeft_ * 3 && (int)traffic.size() - sameCount < maxLeft_; i++) spawnTraffic(true, 60.f, 400.f);
}

void Race::updateTraffic(float dt) {
    if (!trafficOn || racers.empty()) return;
    const World& w = *world_;
    const CarState& p = racers[0].s;
    Vec3 pf = p.forward();
    // Invoegend verkeer (origineel pth_trfc.cpp, padtype 10: aanmaken FUN_0044ec30 = willekeurig verkeerstype,
    // plaatsen FUN_0044efb0 = op het eerste routepunt, verkeers-AI volgt de route; opruimen FUN_0044ee80): de route
    // wordt actief zodra de speler tussen begin- en eindchunk zit; daarna weer opgeruimd als hij nog op de route rijdt.
    if (!crossRoutes_.empty() && !trafficPool_.empty()) {  // kruisend verkeer (origineel pth_trfc.cpp, type 9)
        int nch = std::max(1, w.chunkCount), pc = (int)(racers[0].ai.next % (size_t)nch);
        for (auto& cr : crossRoutes_) {
            // venster ±2 chunks ruimer: de data heeft hier vensters van één chunk (aanname, anders zie je ze nooit)
            int b = cr.begin - 2, e = cr.end + 2;
            bool inside = b <= e ? (pc >= b && pc <= e) : (pc >= b || pc <= e);
            if (!inside) { cr.timer = 0; continue; }
            cr.timer -= dt;
            if (cr.timer > 0) continue;
            cr.timer = cr.period;  // één auto tegelijk op de route
            bool clear = true;
            for (auto& o : traffic) if (length(o.s.pos - cr.pts[0]) < 60.f) clear = false;
            if (!clear) continue;
            TrafficCar c;
            c.kind = trafficPool_[(size_t)(rnd() * trafficPool_.size()) % trafficPool_.size()];
            c.cruise = std::max(3.f, cr.length / cr.period);
            c.s.pos = cr.pts[0];
            c.pathFrom = cr.pts[0];
            float gy;
            if (w.groundHeight(c.s.pos.x, c.s.pos.z, c.s.pos.y + 60.f, gy)) c.s.pos.y = gy;
            Vec3 dir = cr.pts[1] - cr.pts[0];
            c.s.yaw = std::atan2(-dir.x, -dir.z);
            c.s.vLong = c.s.speed = c.cruise;
            c.path.assign(cr.pts.begin() + 1, cr.pts.end());
            traffic.push_back(c);
            trafficCrossed++;
        }
    }
    if (!trafficInserts_.empty() && !trafficPool_.empty()) {
        int nch = std::max(1, w.chunkCount), pc = (int)(racers[0].ai.next % (size_t)nch);
        for (size_t k = 0; k < trafficInserts_.size(); k++) {
            TrafficInsert& in = trafficInserts_[k];
            bool inside = in.begin <= in.end ? (pc >= in.begin && pc <= in.end) : (pc >= in.begin || pc <= in.end);
            if (inside && !in.active) {
                in.active = true;
                bool clear = true;
                for (auto& o : traffic) if (length(o.s.pos - in.pts[0]) < 150.f) clear = false;
                if (!clear) continue;
                TrafficCar c;
                c.kind = trafficPool_[(size_t)(rnd() * trafficPool_.size()) % trafficPool_.size()];
                c.cruise = 11.f + 5.f * rnd();
                c.s.pos = in.pts[0];
                c.pathFrom = in.pts[0];
                float gy;
                if (w.groundHeight(c.s.pos.x, c.s.pos.z, c.s.pos.y + 60.f, gy)) c.s.pos.y = gy;
                Vec3 dir = in.pts[1] - in.pts[0];
                c.s.yaw = std::atan2(-dir.x, -dir.z);
                c.s.vLong = c.s.speed = c.cruise;
                c.path.assign(in.pts.begin() + 1, in.pts.end());
                c.inserting = true; c.insertId = (int)k;
                traffic.push_back(c);
                trafficInserted++;
            } else if (!inside && in.active) {
                in.active = false;
                for (auto& c : traffic) if (c.inserting && c.insertId == (int)k) c.idle = 1e9f;  // nog op de route: weg
            }
        }
    }
    for (auto& c : traffic) {
        Vec3 f = c.s.forward(), right{-f.z, 0, f.x};
        if (c.free) {
            // los: uitglijden met wrijving, afketsen op vangrails, draaien uitdempen
            float v = length(c.vel);
            if (v > 1e-3f) c.vel = c.vel * (std::max(0.f, v - 6.f * dt) / v);
            float nx = c.s.pos.x + c.vel.x * dt / kMetersPerUnit, nz = c.s.pos.z + c.vel.z * dt / kMetersPerUnit;
            Vec3 wn;
            const CarModel& m = trafficKinds[c.kind];
            if (w.collideRails(nx, nz, m.halfWidth * 1.1f, c.s.pos.y, wn) ||
                w.collideObstacles(nx, nz, m.halfWidth * 1.1f, c.s.pos.y, wn)) {
                float into = dot(c.vel, wn);
                if (into < 0) c.vel = c.vel - wn * (1.3f * into);
            }
            c.s.pos.x = nx; c.s.pos.z = nz;
            {   // op het wegdek blijven (zakte anders door de weg of zweefde, Lars): hoogte en stand van de grond
                float gy; Vec3 n{0, 1, 0};
                if (w.driveHeight(c.s.pos.x, c.s.pos.z, c.s.pos.y, gy, &n)) {
                    c.s.pos.y = gy;
                    c.s.groundUp = normalize(c.s.groundUp * 0.8f + n * 0.2f);
                    c.s.up = c.s.groundUp;
                }
            }
            c.s.yaw += c.s.yawRate * dt;
            c.s.yawRate *= std::max(0.f, 1.f - 2.5f * dt);
            c.s.vLong = dot(c.vel, f); c.s.vLat = dot(c.vel, right); c.s.speed = c.s.vLong;
            c.idle = length(c.vel) < 0.3f ? c.idle + dt : 0.f;
        } else if (!c.path.empty()) {
            // afslaan langs de .pth-route, aan het eind verdwijnen
            Vec3 tgt = c.path[c.pathIdx];
            Vec3 d = tgt - c.s.pos; d.y = 0;
            float dl = length(d), step = c.cruise * dt / kMetersPerUnit;
            if (dl <= step + 10.f) {
                c.pathFrom = tgt;
                if (++c.pathIdx >= c.path.size()) {
                    if (c.inserting) {  // invoeging klaar: verder als gewoon verkeer op de dichtstbijzijnde strook
                        Vec3 dir = c.s.forward();
                        int n = w.nearestLane(c.s.pos, dir, 600.f);
                        if (n >= 0 && w.laneStep(n) >= 0) {
                            c.node = n; c.t = 0; c.path.clear(); c.pathIdx = 0; c.inserting = false;
                            c.oncoming = laneDir_[n] < 0;
                            trafficJoined++;
                            continue;
                        }
                    }
                    c.idle = 1e9f; continue;
                }
            } else {
                float want = std::atan2(-d.x, -d.z);
                c.s.yaw += std::remainder(want - c.s.yaw, 6.2831853f) * std::min(1.f, dt * 4.f);
                c.s.pos = c.s.pos + d * (step / dl);
                // hoogte van de route op deze plek (lineair tussen de punten); daarmee ook over een brugdek
                Vec3 seg = tgt - c.pathFrom; seg.y = 0;
                float sl2 = dot(seg, seg);
                Vec3 rel = c.s.pos - c.pathFrom; rel.y = 0;
                float fr = sl2 > 1e-3f ? std::clamp(dot(rel, seg) / sl2, 0.f, 1.f) : 1.f;
                float routeY = c.pathFrom.y + (tgt.y - c.pathFrom.y) * fr;
                float gy;
                if (w.driveHeight(c.s.pos.x, c.s.pos.z, std::max(routeY, c.s.pos.y), gy)) c.s.pos.y = gy;
                if (std::getenv("VR_PATH_LOG")) {  // test: hoogte van verkeer op een route
                    static float nextT = 0;
                    if (time_ >= nextT) { nextT = time_ + 0.5f; float g0 = 0; w.groundHeight(c.s.pos.x, c.s.pos.z, routeY + 30.f, g0);
                        std::printf("route t=%.1f pos %.0f,%.0f,%.0f route-y %.0f wegdek %.0f\n", time_, c.s.pos.x, c.s.pos.y, -c.s.pos.z, routeY, g0); }
                }
            }
            c.s.vLong = c.s.speed = c.cruise; c.s.vLat = 0; c.s.yawRate = 0;
        } else {
            // afstand houden tot wie er vóór rijdt (racers en ander verkeer)
            float target = c.cruise;
            auto consider = [&](const CarState& o) {
                if (&o == &c.s) return;
                Vec3 d = (o.pos - c.s.pos) * kMetersPerUnit;
                float ahead = dot(d, f), lat = dot(d, right);
                if (ahead <= 0.5f || ahead > 45.f || std::fabs(lat) > 2.2f) return;
                float ov = std::max(0.f, dot(o.forward(), f) * o.speed);
                target = std::min(target, std::max(0.f, ov + (ahead - 9.f) * 0.6f));
            };
            for (auto& r : racers) {
                consider(r.s);
                if (r.trailer.on) {  // ook aanhangers (anders rijdt het verkeer er van achteren in)
                    const Trailer& t = r.trailer;
                    CarState ts;
                    ts.pos = t.pos + t.fwd * (0.5f * (t.model.minZ + t.model.maxZ));
                    ts.yaw = std::atan2(-t.fwd.x, -t.fwd.z);
                    ts.vLong = ts.speed = dot(t.vel, normalize(Vec3(t.fwd.x, 0, t.fwd.z)));
                    consider(ts);
                }
            }
            for (auto& o : traffic) consider(o.s);
            for (auto& o : cops) consider(o.s);
            float sp = c.s.speed;
            sp = sp > target ? std::max(target, sp - 7.f * dt) : std::min(target, sp + 2.5f * dt);
            // over de rijbaan vooruit
            float dist = sp * dt / kMetersPerUnit;
            bool end = false;
            for (int guard = 0; guard < 16 && dist > 0; guard++) {
                int nx = w.laneStep(c.node);
                if (nx >= 0 && !laneAllowed(nx)) {  // hier slaat al het verkeer van deze kant af
                    int side = w.laneSide.empty() ? -1 : w.laneSide[c.node], ch = w.laneChunk.empty() ? -1 : w.laneChunk[c.node];
                    const TrafficExit* best = nullptr;
                    for (auto& e : trafficExits_)
                        if (e.side == side && std::abs(e.chunk - ch) <= 12 &&
                            (!best || length(e.pts.front() - c.s.pos) < length(best->pts.front() - c.s.pos))) best = &e;
                    if (best) { c.path = best->pts; c.pathIdx = 0; c.pathFrom = c.s.pos; dist = 0; break; }
                    end = true; break;
                }
                if (nx < 0 || !laneOnRoad_[c.node]) { end = true; break; }  // strook houdt op / gaat van de weg af
                float len = std::max(1e-3f, length(w.lanes[nx].pos - w.lanes[c.node].pos));
                float rest = len * (1.f - c.t);
                if (dist < rest) { c.t += dist / len; dist = 0; }
                else { dist -= rest; c.node = nx; c.t = 0; }
            }
            if (end) {  // blijft staan op de laatste knoop op het wegdek; verdwijnt pas ver achter de speler
                c.t = 0;
                c.s.pos = w.lanes[c.node].pos;
                float gy;
                if (w.groundHeight(c.s.pos.x, c.s.pos.z, c.s.pos.y + 30.f, gy)) c.s.pos.y = gy;
                c.s.vLong = c.s.speed = 0; c.s.vLat = 0; c.s.yawRate = 0;
                continue;
            }
            int nx = w.laneStep(c.node);
            Vec3 a = w.lanes[c.node].pos, b = w.lanes[nx].pos;
            Vec3 pos = a + (b - a) * c.t;
            // koers: naar een punt ~8 m verderop (vloeiend door bochten)
            Vec3 look = b;
            { int n2 = nx; float rem = 80.f - length(b - pos);
              for (int g = 0; g < 8 && rem > 0; g++) { int n3 = w.laneStep(n2); if (n3 < 0) break;
                  float l = length(w.lanes[n3].pos - w.lanes[n2].pos);
                  if (l >= rem) { look = w.lanes[n2].pos + (w.lanes[n3].pos - w.lanes[n2].pos) * (rem / std::max(l, 1e-3f)); break; }
                  rem -= l; n2 = n3; look = w.lanes[n2].pos; } }
            Vec3 dl = look - pos;
            float want = std::atan2(-dl.x, -dl.z);
            float dyaw = std::remainder(want - c.s.yaw, 6.2831853f);
            c.s.yaw += dyaw * std::min(1.f, dt * 6.f);
            float gy; Vec3 n{0, 1, 0};
            pos.y = w.driveHeight(pos.x, pos.z, std::max(pos.y, c.s.pos.y), gy, &n) ? gy : c.s.pos.y;
            c.s.pos = pos;
            c.s.groundUp = normalize(c.s.groundUp * 0.8f + n * 0.2f);
            c.s.up = c.s.groundUp;
            c.s.vLong = c.s.speed = sp; c.s.vLat = 0; c.s.yawRate = 0;
        }
    }
    // weghalen: ver achter de speler, ver weg, of los en lang stil uit beeld
    traffic.erase(std::remove_if(traffic.begin(), traffic.end(), [&](const TrafficCar& c) {
        Vec3 d = (c.s.pos - p.pos) * kMetersPerUnit;
        float ahead = dot(d, pf), dist = length(d);
        return c.idle > 1e8f || dist > 550.f || (ahead < -90.f && dist > 120.f) || (c.free && c.idle > 10.f && dist > 80.f);
    }), traffic.end());
    // aanvullen (hooguit één per kant per stap)
    int same = 0, opp = 0;
    for (auto& c : traffic) (c.oncoming ? opp : same)++;
    if (same < maxRight_) spawnTraffic(false, 150.f, 380.f);
    if (opp < maxLeft_) spawnTraffic(true, 200.f, 420.f);
}

// Racers tegen verkeer (zelfde aanpak als collideCars: twee cirkels per voertuig, restitutie 0,05).
// Het geraakte voertuig laat zijn rijbaan los en glijdt uit; schade voor de speler zoals bij auto's.
void Race::collideTraffic() {
    if (!trafficOn) return;
    const float e = 0.05f;
    // Verkeer onderling (eigen toevoeging, Lars: fysiek botsen, niet opzettelijk): zelfde cirkelmodel en impuls als
    // bij racers; bij een stevige klap (> 1 m/s) laten beide de rijbaan los en glijden uit.
    for (size_t i = 0; i < traffic.size(); i++)
        for (size_t j = i + 1; j < traffic.size(); j++) {
            TrafficCar &A = traffic[i], &B = traffic[j];
            if (std::fabs(A.s.pos.y - B.s.pos.y) > 40.f) continue;
            const CarModel &ma = trafficKinds[A.kind], &mb = trafficKinds[B.kind];
            if (length(A.s.pos - B.s.pos) > (ma.halfLength + mb.halfLength) * 1.2f) continue;
            Vec3 fa = A.s.forward(), fb = B.s.forward();
            float ra = ma.halfWidth * 1.05f, rb = mb.halfWidth * 1.05f;
            float oa = std::max(0.f, ma.halfLength - ra), ob = std::max(0.f, mb.halfLength - rb);
            float offA[12], offB[12];
            int nA = bodyOffsets(oa, ra, offA), nB = bodyOffsets(ob, rb, offB);
            float best = 0; Vec3 normal, at;
            for (int ia = 0; ia < nA; ia++)
                for (int ib = 0; ib < nB; ib++) {
                    Vec3 ca = A.s.pos + fa * offA[ia], cb = B.s.pos + fb * offB[ib];
                    Vec3 d = ca - cb; d.y = 0;
                    float dist = length(d), pen = ra + rb - dist;
                    if (pen > best) { best = pen; normal = dist > 1e-3f ? d * (1.f / dist) : Vec3(1, 0, 0); at = (ca + cb) * 0.5f; }
                }
            if (best <= 0) continue;
            float mA = trafficMass[A.kind], mB = trafficMass[B.kind];
            A.s.pos += normal * (best * mB / (mA + mB));
            B.s.pos += normal * (-best * mA / (mA + mB));
            Vec3 va = A.free ? A.vel : fa * A.s.speed, vb = B.free ? B.vel : fb * B.s.speed;
            float vn = dot(va - vb, normal);
            if (vn >= 0) continue;
            float jimp = -(1.f + e) * vn / (1.f / mA + 1.f / mB);
            va += normal * (jimp / mA);
            vb += normal * (-jimp / mB);
            if (-vn > 1.f) {
                trafficPairHits++;
                for (TrafficCar* c : {&A, &B}) {
                    if (!c->free) { c->free = true; c->path.clear(); c->inserting = false; }
                    const CarModel& m = trafficKinds[c->kind];
                    float mc = trafficMass[c->kind];
                    Vec3 arm = (at - c->s.pos) * kMetersPerUnit;
                    float len = 2.f * m.halfLength * kMetersPerUnit, wid = 2.f * m.halfWidth * kMetersPerUnit;
                    float inertia = mc / 12.f * (len * len + wid * wid);
                    Vec3 J = normal * (c == &A ? jimp : -jimp);
                    c->s.yawRate += (arm.x * J.z - arm.z * J.x) * -1.f / std::max(inertia, 1.f);
                }
                if (hits.size() < 64) hits.push_back({at, jimp});
                if (sparkHits.size() < 32) sparkHits.push_back({at, jimp});
            }
            if (A.free) A.vel = va; else A.s.speed = std::max(0.f, dot(va, fa));
            if (B.free) B.vel = vb; else B.s.speed = std::max(0.f, dot(vb, fb));
        }
    for (auto& c : traffic) {
        const CarModel& tm = trafficKinds[c.kind];
        float mt = trafficMass[c.kind];
        for (auto& R : racers) {
            if (std::fabs(R.s.pos.y - c.s.pos.y) > 40.f) continue;
            if (length(R.s.pos - c.s.pos) > (R.model.halfLength + tm.halfLength) * 1.2f) continue;
            Vec3 fa = R.s.forward(), fb = c.s.forward();
            float ra = R.model.halfWidth * 1.05f, rb = tm.halfWidth * 1.05f;
            float oa = std::max(0.f, R.model.halfLength - ra), ob = std::max(0.f, tm.halfLength - rb);
            float best = 0; Vec3 normal, at;
            float offA[12], offB[12];
            int nA = bodyOffsets(oa, ra, offA), nB = bodyOffsets(ob, rb, offB);
            for (int ia = 0; ia < nA; ia++)
                for (int ib = 0; ib < nB; ib++) {
                    Vec3 ca = R.s.pos + fa * offA[ia], cb = c.s.pos + fb * offB[ib];
                    Vec3 d = ca - cb; d.y = 0;
                    float dist = length(d), pen = ra + rb - dist;
                    if (pen > best) { best = pen; normal = dist > 1e-3f ? d * (1.f / dist) : Vec3(1, 0, 0); at = cb; }
                }
            if (best <= 0) continue;
            float ma = R.phys.mass;
            R.s.pos += normal * (best * mt / (ma + mt));
            c.s.pos += normal * (-best * ma / (ma + mt));
            Vec3 rA{-fa.z, 0, fa.x}, rB{-fb.z, 0, fb.x};
            Vec3 va = fa * R.s.vLong + rA * R.s.vLat;
            Vec3 vb = c.free ? c.vel : fb * c.s.speed;
            float vn = dot(va - vb, normal);
            if (vn >= 0) continue;
            float jimp = -(1.f + e) * vn / (1.f / ma + 1.f / mt);
            va += normal * (jimp / ma);
            vb += normal * (-jimp / mt);
            R.s.vLong = dot(va, fa); R.s.vLat = dot(va, rA); R.s.speed = R.s.vLong;
            if (-vn > 1.f) {
                if (!c.free) { c.free = true; trafficHits++; }
                // draai: stoot buiten het midden → spin (aanname: traagheid uit de afmetingen)
                Vec3 arm = (at - c.s.pos) * kMetersPerUnit;
                float len = 2.f * tm.halfLength * kMetersPerUnit, wid = 2.f * tm.halfWidth * kMetersPerUnit;
                float inertia = mt / 12.f * (len * len + wid * wid);
                Vec3 J = normal * (-jimp);
                c.s.yawRate += -(arm.x * J.z - arm.z * J.x) / std::max(inertia, 1.f);
                R.collisions++;
                if (hits.size() < 64) hits.push_back({(R.s.pos + c.s.pos) * 0.5f, jimp});
                if (sparkHits.size() < 32) sparkHits.push_back({(R.s.pos + c.s.pos) * 0.5f, jimp});
            }
            if (c.free) c.vel = vb;
            else c.s.speed = std::max(0.f, dot(vb, fb));
            if (R.player && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(jimp));
        }
        // Verkeer tegen aanhangers (eigen toevoeging, Lars): zelfde aanpak als Race::collideTrailers. Aanhanger =
        // twee cirkels langs zijn lengte; hij wordt opzij geduwd en de helft van de stoot gaat via de dissel naar de
        // trekkende auto (niet als de aanhanger los is). Een stevige klap (> 1 m/s): het verkeer laat de rijbaan los.
        for (auto& T : racers) {
            Trailer& t = T.trailer;
            if (!t.on) continue;
            float rt = std::max(t.model.halfWidth, 6.f) * 1.05f;
            float z0 = t.model.minZ + rt, z1 = std::max(z0, t.model.maxZ - rt);
            float tLen = 0.5f * (t.model.maxZ - t.model.minZ);
            if (std::fabs(c.s.pos.y - t.pos.y) > 40.f) continue;
            if (length(c.s.pos - t.pos) > (tm.halfLength + tLen + rt) * 1.3f) continue;
            Vec3 fc = c.s.forward();
            float rc = tm.halfWidth * 1.05f, oc = std::max(0.f, tm.halfLength - rc);
            float best = 0; Vec3 normal, at;
            float offC[12]; int nC = bodyOffsets(oc, rc, offC);
            for (int ic = 0; ic < nC; ic++)
                for (float zt : {z0, z1}) {
                    Vec3 cc = c.s.pos + fc * offC[ic], ct = t.pos + t.fwd * zt;
                    Vec3 d = cc - ct; d.y = 0;
                    float dist = length(d), pen = rc + rt - dist;
                    if (pen > best) { best = pen; normal = dist > 1e-3f ? d * (1.f / dist) : Vec3(1, 0, 0); at = ct; }
                }
            if (best <= 0) continue;
            float mtr = t.mass;
            c.s.pos += normal * (best * mtr / (mt + mtr));
            t.pos += normal * (-best * mt / (mt + mtr));
            Vec3 vc = c.free ? c.vel : fc * c.s.speed;
            float vn = dot(vc - t.vel, normal);
            if (vn >= 0) continue;
            float jimp = -(1.f + e) * vn / (1.f / mt + 1.f / mtr);
            vc += normal * (jimp / mt);
            t.vel += normal * (-jimp / mtr);
            if (!t.loose) {  // helft van de stoot naar de trekkende auto, met een draai (arm = trekhaak + dissel)
                Vec3 fT = T.s.forward(), rT{-fT.z, 0, fT.x};
                Vec3 vT = fT * T.s.vLong + rT * T.s.vLat + normal * (-0.5f * jimp / T.phys.mass);
                T.s.vLong = dot(vT, fT); T.s.vLat = dot(vT, rT); T.s.speed = T.s.vLong;
                float arm = (t.hitch + t.tongue) * kMetersPerUnit;
                T.s.yawRate += dot(normal * (-0.5f * jimp), rT) * arm / std::max(T.phys.inertia, 1.f);
            }
            if (-vn > 1.f) {
                if (!c.free) { c.free = true; c.path.clear(); c.inserting = false; trafficHits++; }
                Vec3 arm = (at - c.s.pos) * kMetersPerUnit;
                float len = 2.f * tm.halfLength * kMetersPerUnit, wid = 2.f * tm.halfWidth * kMetersPerUnit;
                float inertia = mt / 12.f * (len * len + wid * wid);
                Vec3 J = normal * jimp;
                c.s.yawRate += -(arm.x * J.z - arm.z * J.x) / std::max(inertia, 1.f);
                T.collisions++; t.hits++; trafficTrailerHits++;
                if (hits.size() < 64) hits.push_back({(c.s.pos + t.pos) * 0.5f, jimp});
                if (sparkHits.size() < 32) sparkHits.push_back({(c.s.pos + t.pos) * 0.5f, jimp});
            }
            if (c.free) c.vel = vc;
            else c.s.speed = std::max(0.f, dot(vc, fc));
            if (T.player && invulnTime <= 0) damage = std::min(100.f, damage + damageFromImpulse(jimp));
        }
    }
}
