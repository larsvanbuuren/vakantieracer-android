// Race: spelersauto + tegenstanders op één etappe.
//
// Origineel (ai_racer.cpp, ai_fsm.cpp, ai_wmap.cpp): 4 tegenstanders (intel.ini NrOpponents=4),
// gedrag per racer/etappe uit OPPONENT.INI ("IRRITATING,NOVICE,TARGETPOS,...").
//
// Tegenstanders rijden met het nagebouwde AI-model (stepAiCar, CARS%d.DAT), sturen met de
// originele formule (aiSteerTowards) naar het doelpunt van onze rijbaan-AI.
// AANNAMES in deze versie:
//   - doelsnelheid zoals FUN_00401910: min(bochtsnelheid 70 − |koersfout naar knoop 6 verder|/
//     vaardigheid, catch-up FUN_00401230); daarboven rem +200/s, anders gas +75/s (de echte
//     opbouwsnelheid, racer +0xb0, is onbekend). TARGETPOS-versnellen/inhouden: FUN_00410740;
//   - stuurdoel, inhalen en remmen voor een voorligger zijn eigen logica;
//   - vaardigheid begint op 0 (+15/17/19); moeilijkheid (DAT_0054cc46) = league;
//   - ronden: etappe 0 en 2 = 1 (A→B), andere = game.ini Nrlaps (2);
//   - startopstelling: 2 kolommen op naburige rijstroken, rijen 1 rijbaanknoop (~13 m) uit
//     elkaar, speler achteraan;
//   - botsingen tussen auto's: twee cirkels per auto, impuls met restitutie 0,05 (zoals vangrails).
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "assets.h"
#include "car.h"
#include "world.h"

// Auto-info uit Car_cfg.ini [leagueN]: index -> (animnaam, autotype, massa)
bool carInfo(const std::string& dataDir, int league, int index, std::string& anim, int& type,
             float* mass = nullptr);

// Stuurt een auto over de rijbaangraaf uit .dmp (pure pursuit), zoals de AI van het origineel
// van knoop naar knoop rijdt. Zonder graaf: de rijlijn per chunk (roadCenters).
struct Autopilot {
    const World* w = nullptr;
    std::vector<Vec3> path;   // roadCenters: voortgang (chunk) en terugval
    size_t next = 0;          // dichtstbijzijnde chunk
    size_t startChunk = 0;
    int laps = 0;             // aantal keer rond het einde van de chunks gegaan
    int node = -1;            // huidige rijbaanknoop
    int nodesPassed = 0, stuckCount = 0, laneChanges = 0;
    float speedFactor = 1.f;  // vaardigheid (1 = snelst)
    float stuck = 0, reverse = 0, changeCooldown = 0;
    Vec3 lastTarget;          // doelpunt van de laatste update (voor het AI-stuurmodel)
    float lastLimit = 1e9f;   // snelheidsgrens door een voorligger (m/s; eigen logica)
    float halfWidth = 10.f;   // halve autobreedte (eenheden), gezet door Race
    float avoidShift = 0;     // huidige zijwaartse verschuiving om een object heen (eenheden, + = rechts)
    bool avoiding = false, wasAvoiding = false;
    int avoidCount = 0;       // aantal keer een object ontweken
    // Dwarszitten (opponent.ini IRRITATING, ai_racer FSM-toestand 0x14): strook kiezen die het dichtst bij
    // blockPos (de speler) ligt — origineel via de strookvoorkeur (l_lane_modifier) van de racer.
    bool block = false;
    Vec3 blockPos;

    void init(const World& world, const Vec3& start);
    size_t chunksDriven() const;
    float progress() const { return (float)laps * path.size() + (float)next - (float)startChunk; }
    // Doorlopende voortgang voor de stand: progress() + hoe ver de auto langs de weg voor/achter het midden van
    // zijn chunk zit (in chunks). Origineel (FUN_0040a650): gelijke chunkteller → FUN_00409f80 kijkt of de ander
    // langs de wegrichting vóór je zit; dit is daar het doorlopende equivalent van.
    float exactProgress(const Vec3& pos) const;
    Vec3 along(int n, float t, float dist) const;
    // others: posities/snelheden van andere auto's (om achterop te remmen of in te halen)
    CarInput update(const CarState& s, float dt, const std::vector<const CarState*>& others = {});
};

// Aanhanger (origineel car_trailer.cpp, RK4 "TrailerCallback"; welke auto: FUN_0041cfc0, autonummer
// 0 → Caravan, 2 → Vouwwagen, 4 → Jetski = Car_cfg [leagueN] 10/11/12). Eigen model: stijve
// dissel van trekhaak naar as, de as volgt (sleept) erachteraan, met zwaartekracht; geen kracht
// terug op de auto (aanname).
struct Trailer {
    bool on = false;
    CarModel model;
    int carType = 0;
    float hitch = 0;    // trekhaak: afstand achter het midden van de auto (eenheden)
    float tongue = 0;   // dissel: van de as naar de trekhaak (eenheden)
    Vec3 pos;           // midden van de as, op de grond
    Vec3 fwd{0, 0, -1}, up{0, 1, 0};
    float vY = 0;       // m/s
    Vec3 vel;           // horizontale snelheid (m/s), uit de verplaatsing per stap
    float mass = 300;   // Car_cfg [leagueN] 10–12
    int hits = 0;       // aanrijdingen door andere auto's (test)
    unsigned contact = 0, contactPrev = 0;  // bit per racer: raakt de aanhanger nu / vorige stap
    // los (origineel FUN_0041ef00: rek > 2,5 m → los, draaien ±2, uitglijden; na 2 s FUN_0041f720 = weer vast)
    bool loose = false;
    float looseTime = 0, yawRate = 0;  // s, rad/s
    float blink = 0;                   // s: knipperen na het terugzetten (vlag 8, FUN_0041fa10)
};

// Losse spullen op/aan de auto (Car_cfg [Connected Object Types/Assignments]: koffers op het dak van
// RACER_3, fiets achterop RACER_1). Origineel FUN_0041ab70/FUN_00419de0: vast = transform van de
// auto + lokale plek; los = vallen met 100 eenheden/s², stuiteren vY ×−0,5, horizontaal ×0,7.
struct Attached {
    int type = 0;          // index in Race::attachKinds
    Vec3 local;            // plek t.o.v. de auto (render-assen: −z = voor)
    float holdKnocks = 0;  // 5e getal uit [Connected Object Types]; aanname: zoveel "klap" (m/s) tot hij loslaat
    bool loose = false;
    Vec3 pos, vel;         // los: wereldplek (eenheden), snelheid (m/s)
    Vec3 fwd{0, 0, -1}, up{0, 1, 0};
    float spin = 0;        // tuimelen (rad/s)
    Vec3 spinAxis{1, 0, 0};
};

// Rondrijdend verkeer (traffic.ini [Traffic Track N]: soorten met aantal, MAX_TRAFFIC_LEFT =
// tegenliggers, MAX_TRAFFIC_RIGHT = zelfde richting; Car_cfg [traffic]: VEHICLEnn → model VEH_nn uit
// gen_anim.ini, massa). Eigen model (de "M25"-verkeers-AI van het origineel is niet ontcijferd):
// voertuigen rijden over de .dmp-rijbanen rond de speler, houden afstand tot wie voor ze rijdt en
// worden na een aanrijding een los object dat uitglijdt.
// Botsvorm van een voertuig: een rij cirkels (straal r) langs de lengte, middelpunten van −o tot +o, hooguit
// r uit elkaar. Eerst waren het er twee (voor en achter): bij een bus (12 m) zat daartussen een gat van ~7 m
// waar je doorheen reed (Lars). Geeft het aantal (≤ 12).
inline int bodyOffsets(float o, float r, float* out) {
    int n = o <= 1e-3f ? 1 : std::min(12, (int)std::ceil(2.f * o / std::max(r, 1e-3f)) + 1);
    for (int i = 0; i < n; i++) out[i] = n == 1 ? 0.f : -o + 2.f * o * i / (n - 1);
    return n;
}

struct TrafficCar {
    int kind = 0;           // index in Race::trafficKinds
    CarState s;
    int node = -1;          // huidige rijbaanknoop
    float t = 0;            // fractie op het stuk node → volgende
    float cruise = 13.f;    // gewenste snelheid (m/s)
    bool oncoming = false;  // tegenligger (rijbaan tegen de racerichting in)
    bool free = false;      // aangereden: glijdt los, volgt geen rijbaan meer
    Vec3 vel;               // los: snelheid (m/s)
    float idle = 0;         // los: zo lang stil (s)
    std::vector<Vec3> path; // afslag (.pth exit_traffic_always): punten die nog gereden worden, daarna weg
    size_t pathIdx = 0;
    Vec3 pathFrom;          // begin van het huidige routestuk (voor de hoogte langs de route)
    bool inserting = false; // invoegen (.pth insert_traffic): na de laatste punt de rijbaan op i.p.v. verdwijnen
    int insertId = -1;
};

// Politie (origineel ai_cops.cpp; cops.ini, intel.ini [GENERAL]/[VIOLATIONS]). Agenten staan
// geparkeerd op de .omp-plekken (objecttype 9). FUN_0040abe0: rijdt een racer 2 chunks vóór de agent
// harder dan de snelheidsgrens (FUN_00409780: geen zone-trigger gevonden → NOMAX, NoMaxSpeed ×0,25 =
// 12,5 m/s), dan start de achtervolging (FUN_004062a0; max CopsPerPlayer/CopsPerRacer). Tactiek =
// reeks acties uit cops.ini [Cop Tactics] (BESIDE/INTO/FRONT/MEGAPHONE/HANDBRAKE, duur in s, aanname).
struct Cop {
    enum State { Parked, Chase, Done } state = Parked;
    CarState s;
    Autopilot ai;
    int spot = 0;           // World::policeSpots
    int target = -1;        // gevolgde racer
    float chaseTime = 0;
    std::vector<std::pair<int, float>> tactic;  // (actie, duur)
    int step = 0;
    float stepTime = 0;
    float side = 1.f;       // BESIDE: links/rechts
    float lightAngle = 0;   // zwaailicht: draaihoek (rad), FUN_00424440
    float minDist = 1e9f, closeTime = 0;  // test: kleinste afstand (m), tijd binnen 20 m (s)
};
// Gebeurtenissen voor geluid/HUD (main)
struct CopEvent { enum Kind { ChaseStart, Megaphone, Warning1, Warning2, Arrested, AiArrested } kind; Vec3 pos; int racer; };

struct Racer {
    std::string name;       // bestuurder uit Car_cfg.ini
    int carIndex = 0;
    bool player = false;
    CarState s;
    PhysParams phys;
    CarModel model;
    Autopilot ai;
    std::string skill;      // NOVICE/NORMAL/SKILLED
    std::string behavior;   // IRRITATING/AGGRESSIVE/PUSHING (opponent.ini veld 1; in de data alleen IRRITATING)
    bool irritating = false;  // FSM-toestand 0x14 actief (zit de speler dwars)
    int blockCount = 0;       // aantal keer begonnen met dwarszitten (test)
    float irrTime = 0;        // zo lang in de huidige toestand (s; eigen demping tegen aan/uit-flapperen)
    int collisions = 0;
    int objHits = 0;        // aanrijdingen met vaste objecten (test)
    Trailer trailer;
    float held = 0;         // aangehouden door de politie: zolang staat hij stil (s)
    int warnings = 0;       // aanhoudingen (speler: 1 = eerste, 2 = laatste waarschuwing, 3 = gearresteerd)
    std::vector<Attached> attached;
    float knocks = 0;       // opgetelde klappen (m/s) voor het loslaten van spullen
    int prevCollisions = 0;
    int jumps = 0;          // sprongen langer dan 0,25 s (test)
    float maxAir = 0, maxLand = 0;  // langste sprong (s), hardste landing (m/s)
    bool objHitPrev = false;
    bool arcade = false;    // rijdt met het AI-model uit CARS.DAT i.p.v. de spelersfysica
    AiCarParams aiCar;
    AiCarExtra aiExtra;
    AiInput aiIn;           // gas/rem lopen op zoals in de FSM (FUN_00401910)
    // Origineel (ai_racer.cpp): racer +0xb4 vaardigheid (0 + 15/17/19), TARGETPOS (waarde − 1 per
    // voortgangsdeciel, −1 = geen doel), toestand +0x14 (0 normaal, 1 versnellen, 2 inhouden).
    float skillValue = 17.f;
    int targetPos[10] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int catchState = 0;
    float targetSpeed = 0;  // laatst berekende doelsnelheid (debug)
    // Ronden/finish (chunk-triggers uit .pmp)
    int lapsDone = 0;
    bool armed = false;      // FinishValid gepasseerd sinds de laatste finish
    bool finished = false;
    int finishOrder = 0;     // 1 = eerste over de finish
    float finishTime = 0, lapStart = 0, lastLap = 0;  // lastLap: tijd van de laatst voltooide ronde
    size_t lastChunk = 0;
    float baseVmax5 = 0;     // vmax[5] zonder TARGETPOS-boost (voor reset)
};

class Race {
public:
    // playerCar: index in Car_cfg [leagueN]; tegenstanders krijgen de eerste andere auto's 0..4
    // (alleen die hebben AI-waarden in CARS.DAT).
    bool setup(const Archive& ar, const std::string& dataDir, int league, int etappe, int playerCar,
               int opponents, int skillLevel, const World& world, std::string& err);
    // Eén vaste tijdstap. playerAuto: speler ook door de autopiloot laten rijden.
    void step(const CarInput& playerIn, bool playerAuto, float dt);  // playerIn.turbo = turboknop ingedrukt
    void resetPlayer();
    void recoverPlayer();   // terug op de baan, zo dicht mogelijk bij waar je bent (eigen toevoeging)
    void clampTrailer(Racer& r);  // knik aanhanger max 90°
    int recoveries = 0;
    int trailerPushes = 0;  // keren dat een aanhanger van de eigen auto af is geduwd (test)
    void reset();                   // nieuwe race: alles terug naar de startopstelling
    int position(int racer) const;  // 1 = eerste (gefinishte auto's op finishvolgorde)
    float rankProgress(int racer) const;  // chunkteller vanaf een gezamenlijk startpunt (voor de stand)
    bool rankAhead(int other, int racer) const;  // ligt other vóór racer (stand)
    int laps() const { return laps_; }
    float time() const { return time_; }
    bool playerFinished() const { return racers[0].finished; }
    bool allFinished() const;
    // Geschatte eindtijd voor wie nog niet binnen is (huidige gemiddelde snelheid; aanname)
    float estimatedFinish(int racer) const;
    std::vector<Racer> racers;      // [0] = speler
    std::vector<std::pair<Vec3, float>> hits;  // botsingen (plek, impuls N·s) sinds de laatste keer leegmaken
    std::vector<std::pair<Vec3, float>> sparkHits;  // botsingen die vonken geven (geen landingen)
    std::vector<int> playerBumps;  // tegenstanders (racerindex) die tegen de speler botsten (stem RAC<n>C*)
    // Bonussen (World::bonuses): −1 = ligt er, ≥ 0 = sinds zoveel s opgepakt (verdwijnt, geen respawn:
    // Bonus.dso respawntime = −1). Alleen sunnies (value > 0) zijn al op te pakken, door de speler.
    std::vector<float> bonusTaken;
    int sunnies = 0;
    std::vector<int> pickups;       // opgepakte bonussoorten (World::bonusKinds-index) sinds leegmaken
    // Speler: schade 0..100 (FUN_0043c5b0/c5f0), turbo 0..100 (DAT_0054d00c; −1 per 100 ms ingedrukt),
    // timers van bonussen (s): fast-forward, tegenstanders bevroren, onkwetsbaar.
    // Omver te rijden objecten (World::movables): positie/snelheid (m/s)/kanteling na een aanrijding
    struct MovState { Vec3 pos, vel; float yaw = 0, tilt = 0, tiltRate = 0; bool hit = false; };
    std::vector<MovState> movState;
    std::vector<std::pair<Vec3, int>> movHits;  // (plek, objecttype) sinds leegmaken, voor geluid
    float damage = 0, turbo = 0, turboTick = 0;
    bool turboActive = false, wrecked = false;
    float fastTime = 0, freezeTime = 0, invulnTime = 0;
    // schade uit een botsimpuls j (N·s), FUN_0043be20: < 8000 → 0, anders min(6, 6·0,01·⌊min(j,35000)/350⌋)
    static int damageFromImpulse(float j);
    std::vector<CarModel> attachKinds;  // Koffer1..4, Fiets (gen_anim.ini)
    // Verkeer
    std::vector<CarModel> trafficKinds;
    std::vector<float> trafficMass;
    std::vector<TrafficCar> traffic;
    bool trafficOn = true;
    int trafficSpawned = 0, trafficHits = 0;  // test
    bool setupTraffic(const Archive& ar, const std::string& dataDir, int etappe, std::string& err);
    // Politie (police.cpp)
    std::vector<Cop> cops;
    CarModel copModel;
    CarModel copLights;     // gen_anim.ini [coplights]: bluelite.d3d (blauw lichtvlekje)
    PhysParams copPhys;
    bool policeOn = true, playerArrested = false;
    std::vector<CopEvent> copEvents;      // sinds leegmaken
    int chases = 0, arrests = 0;          // test
    bool setupPolice(const Archive& ar, const std::string& dataDir, int league, int etappe, std::string& err);
private:
    void placeTrailer(Racer& r);
    void updateTrailer(Racer& r, float dt);
    void updateAttached(Racer& r, float dt);
    void collideTrailers();
    // verkeer (traffic.cpp)
    std::vector<int> trafficPool_;         // soortindex per voertuig (aantallen uit traffic.ini)
    int maxLeft_ = 0, maxRight_ = 0;
    std::vector<signed char> laneDir_;     // per rijbaanknoop: +1 racerichting, −1 tegenrichting, 0 onbekend
    std::vector<int> lanesSame_, lanesOpp_;
    // per rijbaanknoop: knoop én het stuk naar de volgende knoop liggen op een weg-/extra-vlak (anders geen verkeer)
    std::vector<char> laneOnRoad_;
    // .pth (pth_*.cpp): per kant per chunk of er verkeer mag zijn (uit bij exit_traffic_always, weer aan waar
    // insert_traffic invoegt) en de afslagroutes
    std::vector<char> trafficAllowed_[2];
    struct TrafficExit { int side, chunk; std::vector<Vec3> pts; };
    std::vector<TrafficExit> trafficExits_;
    // invoegroutes (pth_trfc.cpp, padtype 10): actief zolang de speler tussen begin- en eindchunk zit
    struct TrafficInsert { int begin, end; std::vector<Vec3> pts; bool active = false; };
    std::vector<TrafficInsert> trafficInserts_;
    // kruisend verkeer (padtype 9): zolang de speler in het chunkvenster zit, steeds een verkeersauto die de route
    // in `period` s afrijdt (origineel a2 ms = rijtijd, FUN_0044d7d0) en dan verdwijnt
    struct CrossRoute { int begin, end; std::vector<Vec3> pts; float period = 4.f, timer = 0, length = 0; };
    std::vector<CrossRoute> crossRoutes_;
public:
    int trafficInserted = 0, trafficJoined = 0, trafficPairHits = 0, trailerDetaches = 0, trafficCrossed = 0, trafficTrailerHits = 0;  // test
    float trailerMaxAir = 0; int trailerAirSteps = 0;  // test: as boven het wegdek (m), stappen > 0,5 m
    int copReturns = 0;  // test: agenten na een achtervolging terug op hun plek
private:
    bool laneAllowed(int n) const;
    unsigned rng_ = 12345;
    float rnd();                           // 0..1
    void resetTraffic();
    bool spawnTraffic(bool oncoming, float minAhead, float maxAhead);
    void updateTraffic(float dt);
    void collideTraffic();
    // politie (police.cpp)
    float stopSpeed_ = 7, chaseTimeEasy_ = 30, chaseTimeHard_ = 60, noMaxSpeed_ = 12.5f;
    int giveUpDist_ = 50, copsPerPlayer_ = 1, copsPerRacer_ = 1;
    std::vector<std::vector<std::pair<int, float>>> copTactics_;
    std::vector<int> trackTactics_;
    void resetPolice();
    void updatePolice(float dt);
    void collidePolice();
    // botsing tussen twee auto's (twee cirkels elk), geeft de stoot (N·s) of 0
    float collideBodies(CarState& a, float ma, const CarModel& A, CarState& b, float mb, const CarModel& B);
    const World* world_ = nullptr;
    float time_ = 0;
    int finishedCount_ = 0;
    void checkFinish(Racer& r);
    float raceLength() const;       // in chunks, van start tot finish (× ronden)
    std::vector<std::pair<Vec3, float>> grid_;  // startplek + koers per racer
    // Catch-up (intel.ini [GENERAL], snelheden ×0,25 zoals FUN_00435ec0; opponent.ini [Level N])
    int level_ = 0, laps_ = 1;
    float closeEasy_ = 6.25f, closeNormal_ = 3.75f, farEasy_ = 11.25f, farNormal_ = 8.75f;
    float closeChunkEasy_ = 12, closeChunkNormal_ = 17, farChunk_ = 30, catchUpSpeed_ = 1.25f;
    float slowDown_ = 6.25f, speedUp_ = 7.5f;
    int distance_[5] = {14, 10, 10, 10, 10};
    void collideCars();
    void updateTargetState(int i);   // FUN_00410740
    float catchUpLimit(int i) const; // FUN_00401230
    int racerAtPosition(int pos0) const;  // 0-gebaseerd
    float chunkDiff(int a, int b) const { return racers[a].ai.progress() - racers[b].ai.progress(); }
};
