// Etappe en auto opbouwen uit de originele data (zonder OpenGL).
// Assenstelsel: het spel is DirectX (linkshandig); bij het laden wordt z gespiegeld
// zodat alles in het rechtshandige OpenGL-stelsel staat (zelfde als de Python-export).
#pragma once
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "assets.h"
#include "mathx.h"

struct DrawVert { float x, y, z, u, v; uint8_t r = 255, g = 255, b = 255, a = 255; };
struct Batch {
    std::string texture;   // naam in rcs.IMG; leeg = egale kleur
    bool glass = false;    // getint, half doorzichtig glas
    bool translucent = false;  // doorschijnend met de alfa uit de vertexkleur (bonussen); als laatste tekenen
    bool additive = false;     // bij translucent: oplichtend optellen (lichtvlekjes, zwaailicht)
    std::vector<DrawVert> verts;  // losse driehoeken
    // Kijkafstand (game.ini visiblechunks): baanstuk per hoekpunt (−1 = altijd tekenen). Na het laden gesorteerd;
    // chunkStart[k] = eerste hoekpunt van sleutel k (0 = altijd, c + 1 = baanstuk c), laatste = verts.size().
    std::vector<int> vchunk;
    std::vector<uint8_t> nocam;  // per hoekpunt: 1 = niet voor de camerabotsing (bomen); korter = 0
    std::vector<uint32_t> chunkStart;
};

class World {
public:
    bool load(const Archive& ar, const std::string& dataDir, int etappe, std::string& err);

    std::map<std::string, Batch> batches;  // per texture
    Batch sky;                             // skybox, reist mee met de camera (eNN_anim.ini [sky])
    Batch debugWalls;                      // botslijnen als rode wandjes (toets L)
    // Startbord(en) boven de weg (object c_go1, eNN_anim.ini [c_go1_anim]: 8 frames c_go1..8.d3d,
    // lampen via vertexkleur). Frame k = één batch met alle borden van de etappe.
    std::vector<Batch> startBoard;
    // Bonussen (.omp objecttype 25; gedrag in Bonus.dso): model per soort rond de oorsprong + plekken.
    // value = sunnies bij oppakken (pw_1pts/5pts/10pts: OnPickup money += 1/5/10), 0 = andere bonus.
    // effect: Sunny, Turbo (+amount), Repair (−amount schade), Fast, Freeze, Invuln (amount = seconden)
    enum class Effect { None, Sunny, Turbo, Repair, Fast, Freeze, Invuln };
    struct BonusKind {
        Batch mesh; int value = 0; std::string anim;
        Effect effect = Effect::None; float amount = 0;
        float respawn = -1;   // s, −1 = nooit (Bonus.dso OnInit respawntime)
        int textId = 0;       // language.ini (Bonus.dso OnPickup)
        std::string sound;    // sound.ini-type (Bonus.dso OnPickup)
    };
    struct BonusSpot { int kind; Vec3 pos; float yaw; };
    std::vector<BonusKind> bonusKinds;
    std::vector<BonusSpot> bonuses;
    // Omver te rijden objecten (.omp objecttype 2 Pilon, 3 RoadWork Sign, 18 Lantaarnpaal, 21 Light
    // obstacle): model per soort rond de oorsprong + plekken; de toestand (weggeslagen) zit in Race.
    struct MovableKind { Batch mesh; int type = 0; float mass = 20, radius = 5, height = 10; };
    struct MovableSpot { int kind; Vec3 pos; float yaw; };
    std::vector<MovableKind> movableKinds;
    std::vector<MovableSpot> movables;
    std::vector<int> movablesNear(float x, float z) const;  // indices in movables (zelfde rastercel ± 1)
    int obstacleCount() const { return (int)obstacles_.size(); }
    Vec3 startPos;
    // Camerabotsing (eigen toevoeging, het origineel heeft er geen): eerste raakpunt van het lijnstuk van → naar
    // met weg/decor (ondoorzichtige driehoeken), als fractie 0..1; 1 = vrij zicht.
    float cameraRay(const Vec3& from, const Vec3& to) const;
    std::string cameraLastHit() const { return camLastHit_ >= 0 ? camTriTex_[camLastHit_] : std::string(); }
    std::vector<Vec3> chunkPos;     // .pmp-positie per chunk (render-assen), voor de richting van het baanstuk
    std::vector<Vec3> roadCenters;  // midden van het wegdek per chunk (voor autopiloot/AI)
    float startYaw = 0;
    // Rijbaangraaf uit .dmp (rd_drmap.cpp / ai_wmap.cpp): knopen ~13 m uit elkaar, per rijstrook.
    struct LaneNode {
        uint32_t type = 0, trigger = 0;  // type: bits nog grotendeels onbekend (4 = speciaal, 0x80 = ?)
        Vec3 pos;
        int next = -1, prev = -1;        // geheugen +0x14 / +0x20 (AI-richting 1 / 3)
        int diagA = -1, diagB = -1;      // schuin vooruit naar buurstrook (+0x1c richting 2 / +0x18 richting 0)
    };
    std::vector<LaneNode> lanes;
    // per knoop: chunk en kant uit de .pmp-waypointlijsten (0 links/tegenliggers, 1 rechts; -1 onbekend)
    std::vector<int> laneChunk;
    std::vector<signed char> laneSide;
    int startLane = -1;  // rijbaanknoop van de startplek (zie load)
    // Dichtstbijzijnde rijbaanknoop waarvan de rijrichting met `dir` overeenkomt (-1 = geen).
    int nearestLane(const Vec3& p, const Vec3& dir, float maxDist = 1500.f) const;
    // Volgende knoop vanaf n: 'volgende', of een schuine strookwissel als dat stuk door een
    // botslijn loopt (komt een paar keer voor, bv. bij de start van etappe 0). -1 = einde.
    int laneStep(int n) const;
    int chunkCount = 0, objectCount = 0, wallCount = 0;
    // Chunk-triggers uit .pmp: start (13), finish (14), finish geldig (15); −1 = niet gevonden.
    // A→B: finish ligt verderop; rondes: finish = start, 'geldig' er net achter.
    int startChunk = -1, finishChunk = -1, finishValidChunk = -1;
    // Alle chunk-triggers (2 per chunk, etappeN.ini [triggers]): 1 flitspaal, 4/5/6 60/80/120-zone,
    // 8 geen limiet, 10 verkeerslicht, … Snelheidszone per chunk: trigger 4/5/6/8 die het laatst
    // gepasseerd is (rondes: vanaf het einde doorgerekend), 0 = geen.
    std::vector<std::pair<uint32_t, uint32_t>> chunkTriggers;
    std::vector<uint8_t> speedZone;
    // Geparkeerde politieauto's (.omp objecttype 9): worden actief in de race (Race, police.cpp)
    struct PoliceSpot { Vec3 pos; float yaw; int chunk; };
    std::vector<PoliceSpot> policeSpots;
    // Omgevingsgeluiden: .omp-plaatsingen van objecttype 1 (PlaySample), +64 = geluidsnummer in sound.ini
    // (bv. Parijs 8 BIRD, 25 CLOCK, 34 WATER; FUN_0043f970/FUN_0043cbd0: 3D-geluidsbron op het object)
    struct SoundSpot { Vec3 pos; int sound; };
    std::vector<SoundSpot> soundSpots;
    // Krantendozen: .omp-plaatsingen van objecttype 22 (Particle Paper); de doos blijft gewoon staan
    struct PaperSpot { Vec3 pos; float radius; int kind = 0; };  // kind 0 kranten (22), 1 vogels (23), 2 blaadjes (24), 3 water (26), 4 modder (27)
    std::vector<PaperSpot> paperSpots;

    // Hoogste wegdek/land onder (x,z) dat niet hoger ligt dan maxY. Geeft false als er niets is.
    bool groundHeight(float x, float z, float maxY, float& y, Vec3* normal = nullptr, int* kind = nullptr,
                      uint8_t* rgb = nullptr) const;
    // Verkeer (eigen toevoeging): als groundHeight, maar ligt `refY` (hoogte van de route/rijbaan) > 1,5 m boven
    // het wegdek en zit er tot 4 m onder refY een zichtbaar vlak (brugdek: een .omp-object, geen .rmp-vlak), dan
    // telt dat vlak. Het origineel kent alleen .rmp-vlakken (0x41c9b0) en laat verkeer van zo'n brug zakken.
    bool driveHeight(float x, float z, float refY, float& y, Vec3* normal = nullptr) const;
    // Omgevingslicht per etappe (raser.ini [MAPS] arg 11–13; origineel FUN_004773f0 → auto-belichting)
    float ambient[3] = {128, 128, 128};
    // Duw een cirkel (x,z,r) uit vangrails; geeft de wandnormaal terug als er botsing was.
    bool collideRails(float& x, float& z, float r, float y, Vec3& wallNormal) const;
    // Duw een cirkel uit vaste objecten (.omp objecttype 5/9/10/14/15/17: gedraaide rechthoek uit de
    // modelafmetingen); geeft de normaal terug als er botsing was.
    bool collideObstacles(float& x, float& z, float r, float y, Vec3& normal) const;
    // Vaste objecten in een rechte gang vanaf `from` langs `dir` (genormaliseerd, XZ): lengte `len`,
    // halve breedte `halfW` (eenheden). Per object: afstand vooruit en zijbereik (lat langs
    // (−dir.z, 0, dir.x)). Voor de AI (eigen logica).
    struct ObstacleSpan { float ahead, latMin, latMax; };
    std::vector<ObstacleSpan> obstaclesAhead(const Vec3& from, const Vec3& dir, float len, float halfW,
                                             float y) const;
    // Afstand tot de dichtstbijzijnde botslijn (max ~2 cellen ver).
    float clearance(float x, float z, float y) const;
    // Kruist het lijnstuk a→b (XZ) een botslijn?
    bool crossesWall(const Vec3& a, const Vec3& b) const;

private:
    struct Tri { Vec3 a, b, c; int kind; uint8_t rgb[3]; };  // rgb = voorgebakken licht van hoekpunt 0
    struct Seg { float ax, az, bx, bz, y0, y1; };
    std::vector<Tri> ground_;
    std::vector<Seg> rails_;
    float cell_ = 400.f;
    std::unordered_map<long long, std::vector<int>> groundGrid_, railGrid_, obstacleGrid_, movableGrid_, camGrid_;
    struct CamTri { Vec3 a, e1, e2; };
    std::vector<CamTri> camTris_;
    std::vector<std::string> camTriTex_;  // debug: textuur per driehoek
    mutable int camLastHit_ = -1;
    mutable std::vector<uint32_t> camStamp_;
    mutable uint32_t camStampNow_ = 0;
    void buildCameraTris(const Archive& ar);
    struct Obstacle { Vec3 c, ux, uz; float hx, hz, y0, y1; };
    std::vector<Obstacle> obstacles_;
    long long key(int cx, int cz) const { return ((long long)cx << 32) ^ (unsigned int)cz; }
    void addToGrid(std::unordered_map<long long, std::vector<int>>& g, int id,
                   float minx, float minz, float maxx, float maxz);
};

struct CarModel {
    std::vector<Batch> parts;
    float halfLength = 25, halfWidth = 10;
    float minZ = -25, maxZ = 25;  // lengte-uitersten carrosserie in modelcoördinaten (+z = voor)
};
// Bouw raceauto `animName` (bv. "racer_6") uit league `league` met wielen van `carType`.
// iniFile: ander anim-bestand (bv. "gen_anim.ini" voor koffers), carType < 0: geen wielen.
// Textuur voor de ruitspiegeling (eNN_anim.ini [car_reflect]); gezet door Race::setup, leeg = getint glas
extern std::string gCarReflect;
bool loadCar(const Archive& ar, const std::string& dataDir, int league, const std::string& animName,
             int carType, CarModel& car, std::string& err, const std::string& iniFile = "");
