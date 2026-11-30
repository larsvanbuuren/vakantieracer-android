#include "records.h"

#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "assets.h"

Records gRecords;

namespace {
std::string prefFile() {
    char* p = SDL_GetPrefPath("Davilex", "VakantieRacer");
    if (!p) return "";
    std::string s = std::string(p) + "records.ini";
    SDL_free(p);
    return s;
}
float ms(const std::string& v) { return v.empty() ? 0.f : (float)std::atof(v.c_str()) / 1000.f; }
}  // namespace

void Records::load(const std::string& dataDir) {
    Ini menu, game, own;
    menu.load(dataDir + "/MenuData/menu.ini");
    game.load(dataDir + "/game.ini");
    bool haveOwn = !prefFile().empty() && own.load(prefFile());
    char k[48];
    for (int t = 0; t < kTracks; t++) {
        hsTime[t] = ms(menu.get("highscores", std::to_string(t)));
        hsName[t] = menu.get("highscores", "name" + std::to_string(t));
        for (int l = 0; l < kLeagues; l++) {
            std::snprintf(k, sizeof k, "lap_record_e%d_l%d", t, l); lap[t][l] = ms(game.get("best times", k));
            std::snprintf(k, sizeof k, "race_record_e%d_l%d", t, l); race[t][l] = ms(game.get("best times", k));
        }
        if (!haveOwn) continue;
        std::string s = "etappe" + std::to_string(t);
        if (!own.get(s, "hstime").empty()) { hsTime[t] = ms(own.get(s, "hstime")); hsName[t] = own.get(s, "hsname"); }
        for (int l = 0; l < kLeagues; l++) {
            std::string a = own.get(s, "lap" + std::to_string(l)), b = own.get(s, "race" + std::to_string(l));
            if (!a.empty()) lap[t][l] = ms(a);
            if (!b.empty()) race[t][l] = ms(b);
        }
    }
}

void Records::save() const {
    std::string f = prefFile();
    if (f.empty()) return;
    std::ofstream o(f);
    for (int t = 0; t < kTracks; t++) {
        o << "[etappe" << t << "]\nhstime=" << (int)(hsTime[t] * 1000.f + 0.5f) << "\nhsname=" << hsName[t] << "\n";
        for (int l = 0; l < kLeagues; l++)
            o << "lap" << l << "=" << (int)(lap[t][l] * 1000.f + 0.5f) << "\nrace" << l << "=" << (int)(race[t][l] * 1000.f + 0.5f) << "\n";
        o << "\n";
    }
}
