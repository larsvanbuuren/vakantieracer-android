// Lezen van de originele VakantieRacer-bestanden (formaten: zie NOTITIES.md).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

using Bytes = std::vector<uint8_t>;

std::string lower(std::string s);
bool readFile(const std::string& path, Bytes& out);
// Zoekt het pad ongeacht hoofd-/kleine letters (de ISO-namen zijn wisselend gespeld, bv. Car_cfg.ini,
// cars0.dat; op macOS maakt dat niet uit, op Android wel). Geeft het pad zelf terug als niets past.
std::string resolvePath(const std::string& path);

// rcs.IMG + rcs.ind: u16 aantal, per entry char[20] naam + u32 offset.
class Archive {
public:
    bool open(const std::string& dataDir);
    bool has(const std::string& name) const;
    bool read(const std::string& name, Bytes& out) const;
private:
    std::string imgPath_;
    std::map<std::string, std::pair<uint32_t, uint32_t>> entries_;  // naam -> (offset, grootte)
};

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;  // bovenste rij eerst
};
// Probeert eerst de gevraagde extensie (.pcx/.tga verschillen soms), dan de andere.
// Sleutelkleur (255,0,127) wordt doorzichtig.
bool loadImage(const Archive& ar, const std::string& name, Image& img);

// .d3d-model (twee varianten, met en zonder -1-marker)
struct Mesh {
    struct V { float x, y, z, nx, ny, nz, u, v; float r = 1, g = 1, b = 1, a = 1; };  // kleur: alleen nieuw formaat
    std::vector<V> verts;
    std::vector<uint16_t> idx;  // 3 per driehoek
};
bool parseMesh(const Bytes& d, Mesh& m);

// .rmp-vlak: vierhoek met 4 hoekpunten en 2 driehoeken
struct Plane {
    float x[4], y[4], z[4], u[4], v[4];
    uint8_t rgb[4][3];  // voorgebakken belichting (bytes R,G,B in bestand)
    uint32_t tri[2][3];
};
enum PlaneKind { ROAD = 0, LAND = 1, EXTRA = 2, RAIL = 3 };
struct Chunk { std::vector<Plane> planes[4]; };
// .pmp per chunk: positie, 2 triggers (etappeN.ini [triggers]: 9 zerochunkmarker, 13 StartPosition,
// 14 FinishPosition, 15 FinishValid, …; 0 = geen), links.
struct ChunkInfo { float x, y, z; uint32_t trigger[2] = {0, 0}; std::vector<int> links;
                   std::vector<int> wp[2]; };  // waypoints (.dmp-knopen) links (0) en rechts (1), Rd_chunk +0x124/+0x154
bool parseRmp(const Bytes& d, std::vector<Chunk>& chunks);
bool parsePmp(const Bytes& d, std::vector<ChunkInfo>& info);

struct Placement { uint32_t chunk, type; float x, y, z, rotY; std::string name; uint32_t extra = 0; };  // extra (+64): bij type 1 PlaySample het geluidsnummer (sound.ini)  // type: etappeN.ini [objecttypes] (25 = Bonus)
bool parseOmp(const Bytes& d, std::vector<Placement>& out);

// Eenvoudige ini: secties en sleutels in kleine letters, ';' = commentaar.
class Ini {
public:
    // lineCommentsOnly: ';' alleen aan het begin van een regel is commentaar (overlay.ini: "580;421;5")
    bool load(const std::string& path, bool lineCommentsOnly = false);
    const std::vector<std::pair<std::string, std::string>>* section(const std::string& s) const;
    std::string get(const std::string& s, const std::string& key, const std::string& def = "") const;
private:
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> secs_;
};
std::vector<std::string> splitCsv(const std::string& s);
std::string baseName(const std::string& path);  // "img\a\b.d3d" -> "b.d3d"
