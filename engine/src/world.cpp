#include "world.h"

#include <algorithm>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char* kTexNames[4] = {"1", "0", "3", "2"};  // vlaksoort -> [textures]-index (zie NOTITIES.md)

void World::addToGrid(std::unordered_map<long long, std::vector<int>>& g, int id,
                      float minx, float minz, float maxx, float maxz) {
    int x0 = (int)std::floor(minx / cell_), x1 = (int)std::floor(maxx / cell_);
    int z0 = (int)std::floor(minz / cell_), z1 = (int)std::floor(maxz / cell_);
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++) g[key(cx, cz)].push_back(id);
}

bool World::load(const Archive& ar, const std::string& dataDir, int etappe, std::string& err) {
    std::string base = dataDir + "/etappe" + std::to_string(etappe);
    Ini ini;
    {   // omgevingslicht: raser.ini [MAPS] etappe = …,R,G,B (arg 11–13)
        Ini raser;
        if (raser.load(dataDir + "/raser.ini")) {
            auto p = splitCsv(raser.get("MAPS", std::to_string(etappe)));
            if (p.size() >= 14)
                for (int k = 0; k < 3; k++) ambient[k] = (float)std::atof(p[11 + k].c_str());
        }
    }
    if (!ini.load(base + ".ini")) { err = "kan " + base + ".ini niet lezen"; return false; }

    // ---- weg ----
    Bytes rmpData, pmpData, ompData;
    std::vector<Chunk> chunks;
    std::vector<ChunkInfo> info;
    if (!readFile(base + ".rmp", rmpData) || !parseRmp(rmpData, chunks)) { err = "rmp-fout"; return false; }
    if (!readFile(base + ".pmp", pmpData) || !parsePmp(pmpData, info)) { err = "pmp-fout"; return false; }
    chunkCount = (int)chunks.size();
    chunkPos.clear();
    for (auto& ci : info) chunkPos.push_back(Vec3(ci.x, ci.y, -ci.z));
    chunkTriggers.clear();
    for (auto& ci : info) chunkTriggers.push_back({ci.trigger[0], ci.trigger[1]});
    {   // snelheidszone per chunk (twee keer rond, zodat rondes vanaf het einde doorlopen)
        speedZone.assign(info.size(), 0);
        uint8_t z = 0;
        for (int pass = 0; pass < 2; pass++)
            for (size_t i = 0; i < info.size(); i++) {
                for (uint32_t t : info[i].trigger) if (t == 4 || t == 5 || t == 6 || t == 8) z = (uint8_t)t;
                speedZone[i] = z;
            }
    }
    for (int i = 0; i < (int)info.size(); i++)
        for (uint32_t t : info[i].trigger) {
            if (t == 13 && startChunk < 0) startChunk = i;
            if (t == 14 && finishChunk < 0) finishChunk = i;
            if (t == 15 && finishValidChunk < 0) finishValidChunk = i;
        }

    for (int kind = 0; kind < 4; kind++) {
        std::string tex = baseName(ini.get("textures", kTexNames[kind]));
        Batch& b = batches[lower(tex)];
        b.texture = tex;
        for (int ci = 0; ci < (int)chunks.size(); ci++)
            for (auto& p : chunks[ci].planes[kind])
                for (auto& t : p.tri) {
                    Vec3 v[3];
                    for (int k = 0; k < 3; k++) {
                        uint32_t i = t[k] & 3;
                        v[k] = {p.x[i], p.y[i], -p.z[i]};
                        b.verts.push_back({v[k].x, v[k].y, v[k].z, p.u[i], p.v[i], p.rgb[i][0], p.rgb[i][1], p.rgb[i][2], 255});
                        b.vchunk.push_back(ci);
                    }
                    Vec3 n = normalize(cross(v[1] - v[0], v[2] - v[0]));
                    if (kind != RAIL && std::fabs(n.y) < 0.45f) {
                        // steil vlak (berm/muur): geen grond; botsing komt uit .cmp
                    } else if (kind != RAIL) {
                        int id = (int)ground_.size();
                        ground_.push_back({v[0], v[1], v[2], kind, {p.rgb[t[0] & 3][0], p.rgb[t[0] & 3][1], p.rgb[t[0] & 3][2]}});
                        addToGrid(groundGrid_, id,
                                  std::min({v[0].x, v[1].x, v[2].x}), std::min({v[0].z, v[1].z, v[2].z}),
                                  std::max({v[0].x, v[1].x, v[2].x}), std::max({v[0].z, v[1].z, v[2].z}));
                    }
                }
    }

    // ---- botsingslijnen: .cmp (rd_rail.cpp, FUN_00481460) ----
    // u32 aantal; per lijn f32 x,y,z (begin) en f32 dx,dy,dz. Lijn in XZ van (x,z) naar (x+dx, z+dz);
    // dy is vermoedelijk de hoogte van de vangrail.
    {
        Bytes cmp;
        if (readFile(base + ".cmp", cmp) && cmp.size() >= 4) {
            uint32_t n; std::memcpy(&n, cmp.data(), 4);
            if (cmp.size() == 4 + n * 24u)
                for (uint32_t i = 0; i < n; i++) {
                    float f[6]; std::memcpy(f, cmp.data() + 4 + i * 24, 24);
                    Seg sg{f[0], -f[2], f[0] + f[3], -(f[2] + f[5]), f[1], f[1] + std::max(f[4], 10.f)};
                    int id = (int)rails_.size();
                    rails_.push_back(sg);
                    addToGrid(railGrid_, id, std::min(sg.ax, sg.bx), std::min(sg.az, sg.bz),
                              std::max(sg.ax, sg.bx), std::max(sg.az, sg.bz));
                    wallCount++;
                    uint8_t R = 255, G = 40, B = 40;
                    DrawVert q[4] = {{sg.ax, sg.y0, sg.az, 0, 0, R, G, B}, {sg.bx, sg.y0, sg.bz, 0, 0, R, G, B},
                                     {sg.bx, sg.y0 + 12, sg.bz, 0, 0, R, G, B}, {sg.ax, sg.y0 + 12, sg.az, 0, 0, R, G, B}};
                    for (int k : {0, 1, 2, 0, 2, 3}) debugWalls.verts.push_back(q[k]);
                }
        }
    }

    // ---- objecten ----
    std::map<std::string, std::pair<std::string, std::string>> defs;  // anim-id -> (mesh, texture)
    std::set<std::string> treeDefs;  // anim-id's van bomen/struiken (geen camerabotsing)
    if (auto* sec = ini.section("objects"))
        for (auto& [k, v] : *sec) {
            if (k.empty() || !std::isdigit((unsigned char)k[0])) continue;
            auto p = splitCsv(v);
            if (p.size() >= 5 && !p[0].empty()) {
                defs[lower(p[4])] = {lower(baseName(p[0])), baseName(p[1])};
                // bomen en struiken (naam in [objects]: Tree, Baum, Boom, Busch/Bush, Palm, bomen): de camera mag er
                // doorheen (Lars: onder de bomen in Lyon–Marseille schoot de camera steeds naar voren)
                std::string nm = lower(p[2]);
                bool tree = (nm.find("tree") != std::string::npos || nm.find("baum") != std::string::npos ||
                             nm.find("boom") != std::string::npos || nm.find("busch") != std::string::npos ||
                             nm.find("palm") != std::string::npos || nm.find("bomen") != std::string::npos ||
                             (nm.find("bush") != std::string::npos && nm.find("bushalte") == std::string::npos));
                if (tree) treeDefs.insert(lower(p[4]));
            }
        }
    std::vector<Placement> places;
    if (!readFile(base + ".omp", ompData) || !parseOmp(ompData, places)) { err = "omp-fout"; return false; }
    std::map<std::string, Mesh> meshes;
    std::map<std::string, int> movKindIndex;
    // startbord-frames uit eNN_anim.ini
    std::vector<std::pair<std::string, std::string>> boardFrames;  // (mesh, texture)
    {
        char nm[32]; std::snprintf(nm, sizeof nm, "/e%02d_anim.ini", etappe);
        Ini anim;
        if (anim.load(dataDir + nm))
            for (int k = 0; k < 16; k++) {
                auto p = splitCsv(anim.get("c_go1_anim", std::to_string(k)));
                if (p.size() < 2) break;
                boardFrames.push_back({lower(baseName(p[0])), baseName(p[1])});
            }
        startBoard.resize(boardFrames.size());
        for (size_t k = 0; k < boardFrames.size(); k++) startBoard[k].texture = boardFrames[k].second;
    }
    for (auto& pl : places) {
        if (pl.name.rfind("c_go", 0) == 0 && !boardFrames.empty()) {  // startbord: apart, per frame
            float a = pl.rotY * 3.14159265f / 180.f, ca = std::cos(a), sa = std::sin(a);
            for (size_t k = 0; k < boardFrames.size(); k++) {
                Bytes md; Mesh m;
                if (!ar.read(boardFrames[k].first, md) || !parseMesh(md, m)) continue;
                auto u8 = [](float f) { return (uint8_t)std::clamp(f * 255.f + 0.5f, 0.f, 255.f); };
                for (uint16_t i : m.idx) {
                    const auto& v = m.verts[i];
                    float wx = v.x * ca + v.z * sa, wz = -v.x * sa + v.z * ca;
                    startBoard[k].verts.push_back({wx + pl.x, v.y + pl.y, -(wz + pl.z), v.u, v.v, u8(v.r), u8(v.g), u8(v.b), 255});
                }
            }
            objectCount++;
            continue;
        }
        if (pl.type == 1) soundSpots.push_back({Vec3(pl.x, pl.y, -pl.z), (int)pl.extra});  // model blijft zichtbaar
        auto d = defs.find(pl.name);
        if (d == defs.end()) continue;
        if (pl.type == 25) {  // bonus: apart, draait en kan opgepakt worden
            int k = -1;
            for (size_t i = 0; i < bonusKinds.size(); i++) if (bonusKinds[i].anim == pl.name) k = (int)i;
            if (k < 0) {
                Bytes md; Mesh m;
                if (!ar.read(d->second.first, md) || !parseMesh(md, m)) continue;
                BonusKind bk; bk.anim = pl.name; bk.mesh.texture = d->second.second;
                bk.mesh.translucent = true;  // vertexalfa 0,75 in de modellen
                for (uint16_t i : m.idx) {
                    const auto& v = m.verts[i];
                    // vertexkleur meenemen: elke bonus heeft zijn eigen kleur (1 sunny oranje, 5 cyaan,
                    // 10 goud, reparatie groen, turbo cyaan/oranje, …) over een lichte textuur
                    auto c8 = [](float c) { return (uint8_t)std::clamp(c * 255.f + 0.5f, 0.f, 255.f); };
                    bk.mesh.verts.push_back({v.x, v.y, -v.z, v.u, v.v, c8(v.r), c8(v.g), c8(v.b), c8(v.a)});
                }
                bk.value = pl.name.rfind("pw_10pts", 0) == 0 ? 10 : pl.name.rfind("pw_5pts", 0) == 0 ? 5
                         : pl.name.rfind("pw_1pts", 0) == 0 ? 1 : 0;
                // Uit Bonus.dso (OnInit: respawntime; OnPickup: effect, tekst-id, geluid)
                struct Def { const char* prefix; Effect e; float amount, respawn; int text; const char* snd; };
                static const Def defs2[] = {
                    {"pw_1pts", Effect::Sunny, 1, -1, 59, "PW_1PT"},   {"pw_5pts", Effect::Sunny, 5, -1, 60, "PW_5PTS"},
                    {"pw_10pts", Effect::Sunny, 10, -1, 61, "PW_10PTS"},
                    {"pw_turbs", Effect::Turbo, 10, 15, 64, "PW_TURBS"}, {"pw_turbb", Effect::Turbo, 50, 15, 65, "PW_TURBB"},
                    {"pw_reps", Effect::Repair, 10, 15, 62, "PW_REPS"},  {"pw_repb", Effect::Repair, 30, 15, 63, "PW_REPB"},
                    {"pw_fastf", Effect::Fast, 4, 5, 57, "PW_FAST"},     {"pw_stop", Effect::Freeze, 6, 15, 56, "PW_FREEZ"},
                    {"pw_godm", Effect::Invuln, 20, 5, 58, "PW_INV"},
                };
                for (const Def& df : defs2)
                    if (pl.name.rfind(df.prefix, 0) == 0) {
                        bk.effect = df.e; bk.amount = df.amount; bk.respawn = df.respawn; bk.textId = df.text; bk.sound = df.snd;
                    }
                bonusKinds.push_back(std::move(bk));
                k = (int)bonusKinds.size() - 1;
            }
            bonuses.push_back({k, Vec3(pl.x, pl.y, -pl.z), pl.rotY * 3.14159265f / 180.f});
            continue;
        }
        auto& [meshName, texName] = d->second;
        if (!meshes.count(meshName)) {
            Bytes md; Mesh m;
            if (ar.read(meshName, md)) parseMesh(md, m);
            meshes[meshName] = std::move(m);
        }
        const Mesh& m = meshes[meshName];
        if (m.verts.empty()) continue;
        float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f, mnz = 1e9f, mxz = -1e9f;
        for (auto& v : m.verts) {
            mnx = std::min(mnx, v.x); mxx = std::max(mxx, v.x); mny = std::min(mny, v.y); mxy = std::max(mxy, v.y);
            mnz = std::min(mnz, v.z); mxz = std::max(mxz, v.z);
        }
        if (pl.type == 22 || pl.type == 23 || pl.type == 24 || pl.type == 26 || pl.type == 27)
            // kranten (22), vogels (23), blaadjes (24), water (26), modder (27): emitter, straal uit het model
            paperSpots.push_back({Vec3(pl.x, pl.y + 0.5f * (mny + mxy), -pl.z),
                                  std::max(pl.type == 22 ? 5.f : pl.type >= 26 ? 30.f : 40.f,
                                           0.5f * std::max(mxx - mnx, mxz - mnz)),
                                  pl.type == 26 ? 3 : pl.type == 27 ? 4 : (int)pl.type - 22});
        // Omver te rijden: 2 Pilon, 3 RoadWork Sign, 18 Lantaarnpaal, 21 Light obstacle
        if (pl.type == 9) {  // politieauto: wordt een rijdende agent (Race), niet statisch tekenen
            float a = pl.rotY * 3.14159265f / 180.f;
            policeSpots.push_back({Vec3(pl.x, pl.y, -pl.z), 3.14159265f - a, (int)pl.chunk});
            objectCount++;
            continue;
        }
        if (pl.type == 2 || pl.type == 3 || pl.type == 18 || pl.type == 21) {
            std::string mkey = meshName + "|" + texName + "|" + std::to_string(pl.type);
            int k = movKindIndex.count(mkey) ? movKindIndex[mkey] : -1;
            if (k < 0) {
                MovableKind mk; mk.type = (int)pl.type; mk.mesh.texture = texName;
                for (uint16_t i : m.idx) {
                    const auto& v = m.verts[i];
                    auto c8 = [](float c) { return (uint8_t)std::clamp(c * 255.f + 0.5f, 0.f, 255.f); };
                    mk.mesh.verts.push_back({v.x, v.y, -v.z, v.u, v.v, c8(v.r), c8(v.g), c8(v.b), 255});
                }
                mk.radius = std::max(2.f, 0.5f * std::max(mxx - mnx, mxz - mnz));
                mk.height = std::max(1.f, mxy);
                // massa's (aanname): pion 15, bord 30, licht obstakel 60, lantaarnpaal 120 kg
                mk.mass = pl.type == 2 ? 15.f : pl.type == 3 ? 30.f : pl.type == 21 ? 60.f : 120.f;
                movableKinds.push_back(std::move(mk));
                k = (int)movableKinds.size() - 1;
                movKindIndex[mkey] = k;
            }
            int id = (int)movables.size();
            movables.push_back({k, Vec3(pl.x, pl.y, -pl.z), pl.rotY * 3.14159265f / 180.f});
            addToGrid(movableGrid_, id, pl.x, -pl.z, pl.x, -pl.z);
            objectCount++;
            continue;
        }
        // Vast: 5 CollisionPhysics, 9 Police Car (voorlopig), 10 Police Blockade, 14/15/17 "+ collision"
        bool solid = pl.type == 5 || pl.type == 9 || pl.type == 10 || pl.type == 14 || pl.type == 15 || pl.type == 17;
        if (solid) {
            float a = pl.rotY * 3.14159265f / 180.f, ca = std::cos(a), sa = std::sin(a);
            float lcx = (mnx + mxx) * 0.5f, lcz = (mnz + mxz) * 0.5f;
            Obstacle o;
            o.ux = Vec3(ca, 0, sa); o.uz = Vec3(sa, 0, -ca);  // lokale x/z-as in render-coördinaten
            o.c = Vec3(pl.x, 0, -pl.z) + o.ux * lcx + o.uz * lcz;
            o.hx = std::max(1.f, (mxx - mnx) * 0.5f); o.hz = std::max(1.f, (mxz - mnz) * 0.5f);
            o.y0 = pl.y + std::min(0.f, mny) - 5.f; o.y1 = pl.y + std::max(mxy, 20.f);  // platte voetafdruk: ~2 m hoog
            int id = (int)obstacles_.size();
            obstacles_.push_back(o);
            float rr = std::sqrt(o.hx * o.hx + o.hz * o.hz);
            addToGrid(obstacleGrid_, id, o.c.x - rr, o.c.z - rr, o.c.x + rr, o.c.z + rr);
            // collision-hulpvormen (vierkantje van 4 hoekpunten) niet tekenen
            if (pl.type == 5 && m.verts.size() <= 4) { objectCount++; continue; }
        }
        Batch& b = batches[lower(texName)];
        b.texture = texName;
        bool isTree = treeDefs.count(pl.name) > 0;
        float a = pl.rotY * 3.14159265f / 180.f, ca = std::cos(a), sa = std::sin(a);
        for (uint16_t i : m.idx) {
            const auto& v = m.verts[i];
            float wx = v.x * ca + v.z * sa, wz = -v.x * sa + v.z * ca;  // linkshandige Y-rotatie
            // voorgebakken licht in de vertexkleur (D3DLVERTEX, belichting "off" in [objects]); 615 van de
            // 908 objectmodellen hebben schaduw/licht in hun kleuren (huizen, bruggen, bomen)
            auto c8 = [](float c) { return (uint8_t)std::clamp(c * 255.f + 0.5f, 0.f, 255.f); };
            b.verts.push_back({wx + pl.x, v.y + pl.y, -(wz + pl.z), v.u, v.v, c8(v.r), c8(v.g), c8(v.b), 255});
            b.vchunk.push_back(pl.chunk < (uint32_t)chunkCount ? (int)pl.chunk : -1);
            b.nocam.resize(b.verts.size() - 1, 0);
            b.nocam.push_back(isTree ? 1 : 0);
        }
        objectCount++;
    }

    buildCameraTris(ar);

    // ---- kijkafstand: wereldbatches op baanstuk sorteren (zie Batch::chunkStart) ----
    for (auto& [name, b] : batches) {
        b.vchunk.resize(b.verts.size(), -1);
        size_t nt = b.verts.size() / 3;
        std::vector<uint32_t> order(nt);
        for (size_t t = 0; t < nt; t++) order[t] = (uint32_t)t;
        std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t c) { return b.vchunk[a * 3] < b.vchunk[c * 3]; });
        std::vector<DrawVert> sorted; sorted.reserve(nt * 3);
        b.chunkStart.assign((size_t)chunkCount + 2, 0);
        std::vector<uint32_t> cnt((size_t)chunkCount + 1, 0);
        for (uint32_t t : order) {
            for (int k = 0; k < 3; k++) sorted.push_back(b.verts[t * 3 + k]);
            int key = std::clamp(b.vchunk[t * 3] + 1, 0, chunkCount);
            cnt[key] += 3;
        }
        for (int k = 0; k <= chunkCount; k++) b.chunkStart[k + 1] = b.chunkStart[k] + cnt[k];
        b.verts.swap(sorted);
        b.vchunk.clear(); b.vchunk.shrink_to_fit();
        b.nocam.clear(); b.nocam.shrink_to_fit();
    }

    // ---- lucht: eNN_anim.ini [sky] 0=skyboxNN.d3d,skyNN.pcx ----
    {
        char nm[32]; std::snprintf(nm, sizeof nm, "/e%02d_anim.ini", etappe);
        Ini anim;
        if (anim.load(dataDir + nm)) {
            auto p = splitCsv(anim.get("sky", "0"));
            Bytes md; Mesh m;
            if (p.size() >= 2 && ar.read(p[0], md) && parseMesh(md, m)) {
                sky.texture = p[1];
                for (uint16_t i : m.idx) {
                    const auto& v = m.verts[i];
                    sky.verts.push_back({v.x, v.y, -v.z, v.u, v.v});
                }
            }
        }
    }

    // ---- start: midden van het wegdek van chunk 0, kijkend naar het wegdek van chunk 3 ----
    // (de .pmp-positie van een chunk ligt aan de rand van de weg, niet in het midden)
    auto roadCenter = [&](int c, Vec3& out) {
        Vec3 sum; int n = 0;
        for (auto& p : chunks[c].planes[ROAD])
            for (int i = 0; i < 4; i++) { sum += Vec3(p.x[i], p.y[i], -p.z[i]); n++; }
        if (n) out = sum * (1.f / n);
        return n > 0;
    };
    for (int c = 0; c < (int)chunks.size(); c++) {
        Vec3 rc;
        if (roadCenter(c, rc)) roadCenters.push_back(rc);
    }
    // Rijlijn: per chunk het punt op het wegdek met de meeste ruimte tot botslijnen, zonder muur
    // tussen dit en het vorige punt (bij gelijke ruimte: rechts). Alleen nog voor voortgang/terugval; AI rijdt over .dmp-rijbanen.
    Vec3 prev;
    for (size_t i = 0; i < roadCenters.size(); i++) {
        size_t j = std::min(roadCenters.size() - 1, i + 1), k = i ? i - 1 : 0;
        Vec3 p = roadCenters[i], dir = roadCenters[j] - roadCenters[k];
        Vec3 right = normalize(Vec3(-dir.z, 0, dir.x)), best = p;
        float bestScore = -1e9f;
        for (float off = -240.f; off <= 240.f; off += 20.f) {
            Vec3 q = p + right * off;
            float gy; int kind = -1;
            if (!groundHeight(q.x, q.z, q.y + 30.f, gy, nullptr, &kind) || kind != ROAD) continue;
            q.y = gy;
            if (i > 0 && crossesWall(prev, q)) continue;
            float score = std::min(clearance(q.x, q.z, gy), 120.f) + off * 0.01f;
            if (score > bestScore) { bestScore = score; best = q; }
        }
        roadCenters[i] = prev = best;
    }
    if (roadCenters.size() > 3) {
        startPos = roadCenters[0];
        Vec3 d = roadCenters[3] - startPos;
        startYaw = std::atan2(-d.x, -d.z);
    }

    // ---- rijbaangraaf: .dmp (rd_drmap.cpp, FUN_00477a50) ----
    // u32 aantal; per knoop 36 B: u32 type, u32 trigger, f32 x,y,z, i32 volgende, i32 schuin A,
    // i32 schuin B, i32 vorige (-1 = geen). In het geheugen (stride 0x50): +0x14 volgende,
    // +0x1c A, +0x18 B, +0x20 vorige; ai_wmap.cpp FUN_004146e0 noemt ze richting 1, 2, 0, 3.
    {
        Bytes dmp;
        if (readFile(base + ".dmp", dmp) && dmp.size() >= 4) {
            uint32_t n; std::memcpy(&n, dmp.data(), 4);
            if (dmp.size() >= 4 + n * 36u) {
                lanes.resize(n);
                for (uint32_t i = 0; i < n; i++) {
                    const uint8_t* q = dmp.data() + 4 + i * 36;
                    uint32_t t[2]; float f[3]; int32_t l[4];
                    std::memcpy(t, q, 8); std::memcpy(f, q + 8, 12); std::memcpy(l, q + 20, 16);
                    auto ok = [&](int32_t v) { return v >= 0 && v < (int32_t)n ? v : -1; };
                    LaneNode& ln = lanes[i];
                    ln.type = t[0]; ln.trigger = t[1];
                    ln.pos = Vec3(f[0], f[1], -f[2]);
                    ln.next = ok(l[0]); ln.diagA = ok(l[1]); ln.diagB = ok(l[2]); ln.prev = ok(l[3]);
                }
                laneChunk.assign(n, -1); laneSide.assign(n, -1);
                for (size_t c = 0; c < info.size(); c++)
                    for (int side = 0; side < 2; side++)
                        for (int k : info[c].wp[side])
                            if (k >= 0 && k < (int)n) { laneChunk[k] = (int)c; laneSide[k] = (signed char)side; }
                // Debug (toets L): blauwe paaltjes op de knopen.
                for (auto& ln : lanes) {
                    if (ln.next < 0) continue;
                    Vec3 a = ln.pos, b = lanes[ln.next].pos;
                    Vec3 s = normalize(Vec3(-(b.z - a.z), 0, b.x - a.x)) * 3.f;
                    uint8_t R = 40, G = 120, B = 255;
                    DrawVert v[4] = {{a.x - s.x, a.y + 4, a.z - s.z, 0, 0, R, G, B}, {a.x + s.x, a.y + 4, a.z + s.z, 0, 0, R, G, B},
                                     {b.x + s.x, b.y + 4, b.z + s.z, 0, 0, R, G, B}, {b.x - s.x, b.y + 4, b.z - s.z, 0, 0, R, G, B}};
                    for (int k : {0, 1, 2, 0, 2, 3}) debugWalls.verts.push_back(v[k]);
                }
            }
        }
    }
    // Start: vlak vóór de startboog (object c_go1, objecttype 13 "start animation") met de laagste
    // chunk, op de dichtstbijzijnde rijbaan in rijrichting, 2 knopen (~26 m) terug. Aanname: waar het
    // origineel de startopstelling vandaan haalt is nog onbekend. Zonder boog: chunk 0.
    if (roadCenters.size() > 3 && !lanes.empty()) {
        const Placement* go = nullptr;
        for (auto& pl : places)
            if (pl.name.rfind("c_go", 0) == 0 && (!go || pl.chunk < go->chunk)) go = &pl;
        Vec3 at = roadCenters[0], dir = roadCenters[3] - roadCenters[0];
        if (go) {
            at = Vec3(go->x, go->y, -go->z);
            size_t c0 = std::min<size_t>(go->chunk, roadCenters.size() - 1);
            dir = roadCenters[std::min(roadCenters.size() - 1, c0 + 2)] - roadCenters[c0 >= 2 ? c0 - 2 : 0];
        }
        int li = nearestLane(at, dir, 800.f);
        if (li >= 0) {
            if (go)
                for (int k = 0; k < 2 && lanes[li].prev >= 0; k++) li = lanes[li].prev;
            startLane = li;
            startPos = lanes[li].pos;
            Vec3 d = lanes[lanes[li].next].pos - startPos;
            startYaw = std::atan2(-d.x, -d.z);
            float gy;
            if (groundHeight(startPos.x, startPos.z, startPos.y + 60.f, gy)) startPos.y = gy;
        }
    }
    return true;
}

int World::laneStep(int n) const {
    const LaneNode& ln = lanes[n];
    int fallback = -1;
    for (int c : {ln.next, ln.diagA, ln.diagB}) {
        if (c < 0) continue;
        if (fallback < 0) fallback = c;
        if (!crossesWall(ln.pos, lanes[c].pos)) return c;
    }
    return fallback;
}

int World::nearestLane(const Vec3& p, const Vec3& dir, float maxDist) const {
    int best = -1; float bestD = maxDist;
    Vec3 dn = normalize(Vec3(dir.x, 0, dir.z));
    for (int i = 0; i < (int)lanes.size(); i++) {
        const LaneNode& ln = lanes[i];
        if (ln.next < 0) continue;
        Vec3 ld = normalize(lanes[ln.next].pos - ln.pos);
        if (dot(Vec3(ld.x, 0, ld.z), dn) < 0.7f) continue;
        float d = length(ln.pos - p);
        if (std::fabs(ln.pos.y - p.y) > 150.f) continue;
        if (crossesWall(ln.pos, lanes[ln.next].pos)) continue;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

bool World::groundHeight(float x, float z, float maxY, float& y, Vec3* normal, int* kind, uint8_t* rgb) const {
    auto it = groundGrid_.find(key((int)std::floor(x / cell_), (int)std::floor(z / cell_)));
    if (it == groundGrid_.end()) return false;
    bool found = false;
    for (int id : it->second) {
        const Tri& t = ground_[id];
        // Barycentrisch in XZ
        float d = (t.b.z - t.c.z) * (t.a.x - t.c.x) + (t.c.x - t.b.x) * (t.a.z - t.c.z);
        if (std::fabs(d) < 1e-6f) continue;
        float l1 = ((t.b.z - t.c.z) * (x - t.c.x) + (t.c.x - t.b.x) * (z - t.c.z)) / d;
        float l2 = ((t.c.z - t.a.z) * (x - t.c.x) + (t.a.x - t.c.x) * (z - t.c.z)) / d;
        float l3 = 1 - l1 - l2;
        if (l1 < -0.001f || l2 < -0.001f || l3 < -0.001f) continue;
        float h = l1 * t.a.y + l2 * t.b.y + l3 * t.c.y;
        if (h > maxY) continue;
        if (!found || h > y) {
            y = h; found = true;
            if (kind) *kind = t.kind;
            if (rgb) { rgb[0] = t.rgb[0]; rgb[1] = t.rgb[1]; rgb[2] = t.rgb[2]; }
            if (normal) {
                Vec3 n = normalize(cross(t.b - t.a, t.c - t.a));
                *normal = n.y < 0 ? n * -1.f : n;
            }
        }
    }
    return found;
}

bool World::driveHeight(float x, float z, float refY, float& y, Vec3* normal) const {
    float gy = -1e30f;
    bool g = groundHeight(x, z, refY + 30.f, gy, normal);
    if (g && gy >= refY - 15.f) { y = gy; return true; }
    float f = cameraRay(Vec3(x, refY + 15.f, z), Vec3(x, refY - 40.f, z));
    if (f < 1.f) {
        float h = refY + 15.f - f * 55.f;
        if (!g || h > gy + 15.f) { y = h; if (normal) *normal = Vec3(0, 1, 0); return true; }
    }
    if (g) y = gy;
    return g;
}

bool World::crossesWall(const Vec3& a, const Vec3& b) const {
    auto cross2 = [](float ax, float az, float bx, float bz) { return ax * bz - az * bx; };
    int x0 = (int)std::floor(std::min(a.x, b.x) / cell_) - 1, x1 = (int)std::floor(std::max(a.x, b.x) / cell_) + 1;
    int z0 = (int)std::floor(std::min(a.z, b.z) / cell_) - 1, z1 = (int)std::floor(std::max(a.z, b.z) / cell_) + 1;
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++) {
            auto it = railGrid_.find(key(cx, cz));
            if (it == railGrid_.end()) continue;
            for (int id : it->second) {
                const Seg& s = rails_[id];
                if (a.y < s.y0 - 20 || a.y > s.y1 + 20) continue;
                float rx = b.x - a.x, rz = b.z - a.z, sx = s.bx - s.ax, sz = s.bz - s.az;
                float den = cross2(rx, rz, sx, sz);
                if (std::fabs(den) < 1e-6f) continue;
                float t = cross2(s.ax - a.x, s.az - a.z, sx, sz) / den;
                float u = cross2(s.ax - a.x, s.az - a.z, rx, rz) / den;
                if (t >= 0 && t <= 1 && u >= 0 && u <= 1) return true;
            }
        }
    return false;
}

float World::clearance(float x, float z, float y) const {
    float best = 1e9f;
    int cx = (int)std::floor(x / cell_), cz = (int)std::floor(z / cell_);
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            auto it = railGrid_.find(key(cx + dx, cz + dz));
            if (it == railGrid_.end()) continue;
            for (int id : it->second) {
                const Seg& s = rails_[id];
                if (y < s.y0 - 20 || y > s.y1 + 20) continue;
                float ex = s.bx - s.ax, ez = s.bz - s.az;
                float t = std::clamp(((x - s.ax) * ex + (z - s.az) * ez) / (ex * ex + ez * ez), 0.f, 1.f);
                best = std::min(best, std::hypot(x - (s.ax + ex * t), z - (s.az + ez * t)));
            }
        }
    return best;
}

bool World::collideRails(float& x, float& z, float r, float y, Vec3& wallNormal) const {
    bool hit = false;
    // Onzichtbare muur (eigen toevoeging, op verzoek van Lars): een botslijn werkt naar boven onbeperkt door, zodat
    // je na een sprong niet over een hek of muur buiten de baan kunt vliegen. Alleen als de auto op een vlak rijdt dat
    // duidelijk hoger ligt dan de lijn (brugdek boven een weg) telt hij niet.
    float gy = -1e9f;
    bool haveGround = groundHeight(x, z, y + 5.f, gy);
    int cx = (int)std::floor(x / cell_), cz = (int)std::floor(z / cell_);
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            auto it = railGrid_.find(key(cx + dx, cz + dz));
            if (it == railGrid_.end()) continue;
            for (int id : it->second) {
                const Seg& s = rails_[id];
                // onder de lijn (lager wegdek) of op een hoger vlak (brugdek, ≥ 7,8 m hoger in de etappes): niet
                if (y < s.y0 - 20) continue;
                static const bool oldWalls = std::getenv("VR_OLDWALLS") != nullptr;  // test: oude regel (6 m)
                if (oldWalls ? y > s.y1 + 60 : (haveGround && gy > s.y1 + 20)) continue;
                float ex = s.bx - s.ax, ez = s.bz - s.az;
                float t = ((x - s.ax) * ex + (z - s.az) * ez) / (ex * ex + ez * ez);
                t = std::clamp(t, 0.f, 1.f);
                float px = s.ax + ex * t, pz = s.az + ez * t;
                float ddx = x - px, ddz = z - pz, dist = std::sqrt(ddx * ddx + ddz * ddz);
                if (dist < r && dist > 1e-4f) {
                    x = px + ddx / dist * r;
                    z = pz + ddz / dist * r;
                    wallNormal = {ddx / dist, 0, ddz / dist};
                    hit = true;
                }
            }
        }
    return hit;
}

std::string gCarReflect;

bool loadCar(const Archive& ar, const std::string& dataDir, int league, const std::string& animName,
             int carType, CarModel& car, std::string& err, const std::string& iniFile) {
    Ini anim, cfg;
    if (!anim.load(dataDir + "/" + (iniFile.empty() ? "L" + std::to_string(league) + "_anim.ini" : iniFile)) ||
        !cfg.load(dataDir + "/Car_cfg.ini")) { err = "ini's van auto niet gevonden"; return false; }
    auto* parts = anim.section(animName);
    if (!parts) { err = "auto " + animName + " niet gevonden"; return false; }
    std::vector<float> wheel, light;
    if (carType >= 0) {
        for (auto& s : splitCsv(cfg.get("wheel_positions", std::to_string(carType))))
            if (!s.empty()) wheel.push_back(std::stof(s));
        // Car_cfg [light_positions]: voor (x,y,z), achter (x,y,z); links = −x (zoals de wielen)
        for (auto& s : splitCsv(cfg.get("light_positions", std::to_string(carType))))
            if (!s.empty()) light.push_back(std::stof(s));
    }

    float minz = 1e9, maxz = -1e9, maxx = 0;
    for (auto& [k, v] : *parts) {
        // 3 = koplampen (fr_light.d3d, geel), 4 = achterlichten (s_licht*.d3d, rood): platte gloeivlakjes uit
        // s_sfx met vertexalfa 0,75, op de lichtposities; altijd aan (zichtbaar in schermafdrukken van het origineel)
        if (k != "0" && k != "1" && k != "2" && k != "3" && k != "4") continue;
        if ((k == "3" || k == "4") && light.size() < 6) continue;
        if (k == "3" && carType >= 21 && carType <= 23) continue;  // aanhanger: alleen achterlichten (Lars)
        auto p = splitCsv(v);
        Bytes md; Mesh m;
        if (p.size() < 2 || !ar.read(p[0], md) || !parseMesh(md, m)) continue;
        Batch b;
        b.texture = p[1];
        if (k == "2") {
            // ramen (FUN_00424970): eigen subobject met de textuur CAR_REFLECT (skyrefNN.pcx van de etappe) in plaats
            // van de atlas; UV's gedeeld door de grootste u en v (0 → 1), dus een vaste spiegeling (de bewegende
            // omgevingskaart FUN_0043d790 wordt nergens aangeroepen). Doorschijnend met de vertexalfa (0,35–0,54),
            // render-vlag +0xa5 = 1 bij alpha blending.
            if (!gCarReflect.empty()) {
                float mu = 0, mv = 0;
                for (auto& vv : m.verts) { mu = std::max(mu, vv.u); mv = std::max(mv, vv.v); }
                if (mu == 0) mu = 1;
                if (mv == 0) mv = 1;
                for (auto& vv : m.verts) { vv.u /= mu; vv.v /= mv; }
                b.texture = gCarReflect;
                b.translucent = true;
            } else {  // geen etappe bekend (menu/test): getint glas
                b.glass = true; b.texture.clear();
            }
        }
        std::vector<Vec3> offsets = {{0, 0, 0}};
        if (k == "1") {
            if (wheel.size() < 6) continue;
            offsets = {{wheel[0], wheel[1], wheel[2]}, {-wheel[0], wheel[1], wheel[2]},
                       {wheel[3], wheel[4], wheel[5]}, {-wheel[3], wheel[4], wheel[5]}};
        }
        if (k == "3" || k == "4") {
            // Car_cfg [light_positions]: eerste drietal = voorkant (ligt bij elke auto precies aan het +z-einde van het
            // model, bij de voorwielen), tweede = achterkant (−z-einde). Koplampen (3) voor, achterlichten (4) achter,
            // zelfde assen als de carrosserie (eerdere spiegeling gaf de verkeerde diepte, Lars: lampen zweefden).
            int o = k == "3" ? 0 : 3;
            // ligt de lamp vóór/achter het model (veh_08: koplamp +23,3, neus +19,8 → zweefde), dan op de rand zetten
            float lz = light[o + 2];
            if (minz < maxz) lz = std::clamp(lz, minz, maxz);
            offsets = {{light[o], light[o + 1], lz}, {-light[o], light[o + 1], lz}};
            // s_sfx heeft een zwarte achtergrond rond het gloeivlekje: als masker gebruiken (alfa = helderheid) met
            // de kleur van het model (rood/geel, alfa 0,5–1), zodat rood ook op een lichte auto rood blijft
            b.translucent = true;
            b.texture += "#glow";
        }
        for (auto& o : offsets)
            for (uint16_t i : m.idx) {
                const auto& vv = m.verts[i];
                float x = (o.x < 0 ? -vv.x : vv.x) + o.x, y = vv.y + o.y, z = vv.z + o.z;
                // vertexkleur meenemen (koffers: grijze textuur, kleur per hoekpunt; auto's: wit)
                auto c8 = [](float c) { return (uint8_t)std::clamp(c * 255.f + 0.5f, 0.f, 255.f); };
                b.verts.push_back({x, y, -z, vv.u, vv.v, c8(vv.r), c8(vv.g), c8(vv.b), c8(vv.a)});
                if (k == "0") { minz = std::min(minz, z); maxz = std::max(maxz, z); maxx = std::max(maxx, std::fabs(x)); }
            }
        car.parts.push_back(std::move(b));
    }
    if (car.parts.empty()) { err = "auto zonder onderdelen"; return false; }
    car.halfLength = (maxz - minz) / 2;
    car.halfWidth = maxx;
    car.minZ = minz; car.maxZ = maxz;
    return true;
}

bool World::collideObstacles(float& x, float& z, float r, float y, Vec3& normal) const {
    auto it = obstacleGrid_.find(key((int)std::floor(x / cell_), (int)std::floor(z / cell_)));
    if (it == obstacleGrid_.end()) return false;
    bool hit = false;
    for (int id : it->second) {
        const Obstacle& o = obstacles_[id];
        if (y < o.y0 || y > o.y1) continue;
        Vec3 d(x - o.c.x, 0, z - o.c.z);
        float lx = dot(d, o.ux), lz = dot(d, o.uz);
        float cx = std::clamp(lx, -o.hx, o.hx), cz = std::clamp(lz, -o.hz, o.hz);
        float dx = lx - cx, dz = lz - cz, dist2 = dx * dx + dz * dz;
        if (dist2 >= r * r) continue;
        Vec3 n;
        float push;
        if (dist2 > 1e-6f) {  // buiten de rechthoek: vanaf het dichtstbijzijnde punt
            float dist = std::sqrt(dist2);
            n = (o.ux * (dx / dist) + o.uz * (dz / dist));
            push = r - dist;
        } else {               // middelpunt erin: langs de kortste as eruit
            float px = o.hx - std::fabs(lx), pz = o.hz - std::fabs(lz);
            if (px < pz) { n = o.ux * (lx < 0 ? -1.f : 1.f); push = px + r; }
            else { n = o.uz * (lz < 0 ? -1.f : 1.f); push = pz + r; }
        }
        x += n.x * push; z += n.z * push;
        normal = n;
        hit = true;
    }
    return hit;
}

std::vector<World::ObstacleSpan> World::obstaclesAhead(const Vec3& from, const Vec3& dir, float len,
                                                       float halfW, float y) const {
    std::vector<ObstacleSpan> out;
    Vec3 r(-dir.z, 0, dir.x);
    // alle rastercellen rond de gang (begrenzingskader van begin- en eindpunt + halve breedte)
    float ex = from.x + dir.x * len, ez = from.z + dir.z * len;
    int x0 = (int)std::floor((std::min(from.x, ex) - halfW) / cell_), x1 = (int)std::floor((std::max(from.x, ex) + halfW) / cell_);
    int z0 = (int)std::floor((std::min(from.z, ez) - halfW) / cell_), z1 = (int)std::floor((std::max(from.z, ez) + halfW) / cell_);
    std::vector<int> seen;
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++) {
            auto it = obstacleGrid_.find(key(cx, cz));
            if (it == obstacleGrid_.end()) continue;
            for (int id : it->second) {
                if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
                seen.push_back(id);
                const Obstacle& o = obstacles_[id];
                if (y < o.y0 - 20.f || y > o.y1 + 20.f) continue;
                float aMin = 1e30f, aMax = -1e30f, lMin = 1e30f, lMax = -1e30f;
                for (float sx : {-1.f, 1.f})
                    for (float sz : {-1.f, 1.f}) {
                        Vec3 c = o.c + o.ux * (sx * o.hx) + o.uz * (sz * o.hz) - from;
                        float a = c.x * dir.x + c.z * dir.z, l = c.x * r.x + c.z * r.z;
                        aMin = std::min(aMin, a); aMax = std::max(aMax, a);
                        lMin = std::min(lMin, l); lMax = std::max(lMax, l);
                    }
                if (aMax < 0 || aMin > len || lMax < -halfW || lMin > halfW) continue;
                out.push_back({std::max(0.f, aMin), lMin, lMax});
            }
        }
    return out;
}

std::vector<int> World::movablesNear(float x, float z) const {
    std::vector<int> out;
    int cx = (int)std::floor(x / cell_), cz = (int)std::floor(z / cell_);
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            auto it = movableGrid_.find(key(cx + dx, cz + dz));
            if (it != movableGrid_.end()) out.insert(out.end(), it->second.begin(), it->second.end());
        }
    return out;
}

// ---- camerabotsing (eigen toevoeging) ----
// Alle driehoeken van weg en vaste objecten, behalve doorzichtige batches en driehoeken waarvan de textuur in het
// midden doorzichtig is (bladeren, hekwerk: sleutelkleur), in een XZ-raster.
void World::buildCameraTris(const Archive& ar) {
    camTris_.clear(); camGrid_.clear(); camTriTex_.clear();
    for (auto& [name, b] : batches) {
        if (b.translucent || b.glass) continue;
        Image img;
        bool haveImg = !b.texture.empty() && loadImage(ar, b.texture, img) && img.w > 0 && img.h > 0;
        for (size_t t = 0; t + 2 < b.verts.size(); t += 3) {
            if (t < b.nocam.size() && b.nocam[t]) continue;  // boom/struik
            const DrawVert &p0 = b.verts[t], &p1 = b.verts[t + 1], &p2 = b.verts[t + 2];
            if (haveImg) {
                float u = (p0.u + p1.u + p2.u) / 3.f, v = (p0.v + p1.v + p2.v) / 3.f;
                u -= std::floor(u); v -= std::floor(v);
                int x = std::clamp((int)(u * img.w), 0, img.w - 1), y = std::clamp((int)(v * img.h), 0, img.h - 1);
                if (img.rgba[((size_t)y * img.w + x) * 4 + 3] < 128) continue;
            }
            Vec3 a(p0.x, p0.y, p0.z), bb(p1.x, p1.y, p1.z), c(p2.x, p2.y, p2.z);
            CamTri ct{a, bb - a, c - a};
            if (length(cross(ct.e1, ct.e2)) < 1e-3f) continue;
            int id = (int)camTris_.size();
            camTris_.push_back(ct);
            camTriTex_.push_back(name);
            addToGrid(camGrid_, id, std::min({a.x, bb.x, c.x}), std::min({a.z, bb.z, c.z}),
                      std::max({a.x, bb.x, c.x}), std::max({a.z, bb.z, c.z}));
        }
    }
    camStamp_.assign(camTris_.size(), 0);
    if (std::getenv("VR_CAMDBG")) {
        std::printf("camera-driehoeken: %zu, cellen %zu\n", camTris_.size(), camGrid_.size());
        if (!roadCenters.empty()) {
            Vec3 p = roadCenters[roadCenters.size() / 2];
            std::printf("test straal door de weg: %.3f\n", cameraRay(p + Vec3(0, 50, 0), p - Vec3(0, 50, 0)));
        }
        std::fflush(stdout);
    }
}

float World::cameraRay(const Vec3& from, const Vec3& to) const {
    Vec3 d = to - from;
    float best = 1.f;
    camLastHit_ = -1;
    if (++camStampNow_ == 0) { std::fill(camStamp_.begin(), camStamp_.end(), 0); camStampNow_ = 1; }
    int x0 = (int)std::floor(std::min(from.x, to.x) / cell_), x1 = (int)std::floor(std::max(from.x, to.x) / cell_);
    int z0 = (int)std::floor(std::min(from.z, to.z) / cell_), z1 = (int)std::floor(std::max(from.z, to.z) / cell_);
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++) {
            auto it = camGrid_.find(key(cx, cz));
            if (it == camGrid_.end()) continue;
            for (int id : it->second) {
                if (camStamp_[id] == camStampNow_) continue;
                camStamp_[id] = camStampNow_;
                const CamTri& t = camTris_[id];
                // Möller–Trumbore, beide kanten (modellen zijn niet consequent gedraaid)
                Vec3 pv = cross(d, t.e2);
                float det = dot(t.e1, pv);
                if (std::fabs(det) < 1e-6f) continue;
                float inv = 1.f / det;
                Vec3 tv = from - t.a;
                float u = dot(tv, pv) * inv;
                if (u < 0.f || u > 1.f) continue;
                Vec3 qv = cross(tv, t.e1);
                float v = dot(d, qv) * inv;
                if (v < 0.f || u + v > 1.f) continue;
                float tt = dot(t.e2, qv) * inv;
                if (tt > 0.f && tt < best) { best = tt; camLastHit_ = id; }
            }
        }
    return best;
}
