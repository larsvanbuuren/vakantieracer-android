// Records per etappe.
//  - Highscore (menu: "Record:" in het etappe- en Quick Race-scherm): tijd + naam per etappe, beginwaarden uit
//    MenuData/menu.ini [HIGHSCORES] (i = ms, namei = naam; Menu.exe THighScore, FUN_0046ee6c → +4 tijd, +8 naam).
//  - Ronde- en racerecord per etappe en league (game.ini [BEST TIMES] LAP_RECORD_E%d_L%d / RACE_RECORD_E%d_L%d,
//    ms, "saved by game"); in de race: language.ini 31 NIEUW RONDE RECORD / 30 NIEUW RACE RECORD.
// Verbeteringen worden bewaard in SDL_GetPrefPath(...)/records.ini. Wanneer het origineel de highscore precies
// overschrijft is niet gevonden; hier: als de speler de etappe sneller uitrijdt (aanname).
#pragma once
#include <string>

struct Records {
    static constexpr int kTracks = 6, kLeagues = 3;
    float hsTime[kTracks] = {};          // s, 0 = geen
    std::string hsName[kTracks];
    float lap[kTracks][kLeagues] = {};   // s, 0 = geen
    float race[kTracks][kLeagues] = {};

    void load(const std::string& dataDir);
    void save() const;
};

extern Records gRecords;
