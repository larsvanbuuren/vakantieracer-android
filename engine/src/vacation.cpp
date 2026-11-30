// Vakantie Race in het menu (zie menu.h). Formulieren uit Menu.exe: TFRMPLAYER, TFRMPLAYERNAME,
// TFRMCHARACTER, TFRMDIFFICULTY, TFRMTRACK, TFRMGARAGE, TFRMRESULTS, TFRMHOST, TFRMWHEELOFFORTUNE,
// TFRMTRACKWINNER, TFRMWINRACE. Teksten en geluiden uit static.ini/menu.ini/MenuCaps.ini.
//
// Verloop (reconstructie; de Delphi-code is niet ontcijferd):
//   spelerlijst → (naam) → karakter → moeilijkheid → etappe → garage → race → resultaten →
//   presentator (win/kwalificatie/eruit, [TRACKn] WIN/QUALIFY/LOSETEXT, QUALIFYPOSITION per
//   moeilijkheid) → 1e: prijzenwiel / gekwalificeerd: etappewinnaar → volgende etappe; eruit:
//   dezelfde etappe opnieuw. Na de laatste etappe: WinRace.
// AANNAMES: 5 spelersplekken; nieuwe Vakantie Race begint met 0 sunnies, 0 schade, 0 turbo; turbo-olie
// 20 sunnies (+50 turbo), reparatie 1 sunny per procent schade; tune-ups = upgrade-niveaus in PHYS
// ([TUNEUPS] SPECS0–3 niveau 1, SPECS4–7 niveau 2) voor één race; prijzenwiel-segmenten in de volgorde
// van [wofprizes]; stemmen: presentator na de race prf1/2/3tr<n> (win/kwalificatie/eruit).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "menu.h"
#include "records.h"

namespace {
enum VacAction {
    VSlot0 = 100, VSlot4 = 104, VPlOk, VPlCancel, VPlDelete, VNameOk, VNameCancel,
    VCharPrev, VCharNext, VCharOk, VCharBack, VToMain,
    VDiffEasy, VDiffNormal, VDiffHard, VDiffBack,
    VTrackOk, VGarMotor, VGarGears, VGarABS, VGarTires, VGarOil, VGarRepair, VGarBuy, VGarOk, VGarBack,
    VResOk, VHostOk, VWheelStart, VWheelStop, VWheelOk, VWinnerOk, VWinRaceOk, VIntroOk
};
const uint8_t kW[3] = {255, 255, 255};
const uint8_t kDark[3] = {0x62, 0x28, 0x0E};
const float kPt = 96 / 72.f;
// Garage (Menu.exe 0x46d2xx, static.ini [GARAGE], standaardwaarden uit de code): prijs per 10 % reparatie,
// prijs per 10 % turbo-olie, schade waarboven Jacques over repareren begint, sunnies waaronder hij over geld begint
int garageInt(const Ini& ini, const char* key, int def) { return std::atoi(ini.get("garage", key, std::to_string(def)).c_str()); }
}  // namespace

// ---------------------------------------------------------------- opslag

void Menu::loadSaves() {
    if (char* p = SDL_GetPrefPath("Davilex", "VakantieRacer")) { savePath_ = std::string(p) + "spelers.ini"; SDL_free(p); }
    Ini ini;
    if (savePath_.empty() || !ini.load(savePath_)) return;
    for (int i = 0; i < 5; i++) {
        std::string s = "speler" + std::to_string(i);
        Save& v = saves_[i];
        v.used = ini.get(s, "used") == "1";
        v.name = ini.get(s, "name");
        auto gi = [&](const char* k, int d) { std::string x = ini.get(s, k); return x.empty() ? d : std::atoi(x.c_str()); };
        v.character = gi("character", -1); v.difficulty = gi("difficulty", 1); v.etappe = gi("etappe", 0);
        v.sunnies = gi("sunnies", 0); v.damage = std::min(99.f, (float)gi("damage", 0));  // 100 = meteen total loss v.turbo = (float)gi("turbo", 0);
        v.motor = gi("motor", 0); v.tires = gi("tires", 0); v.gearbox = gi("gearbox", 0); v.brakes = gi("brakes", 0);
        v.done = gi("done", 0); v.won = gi("won", 0);
    }
    std::string cur = ini.get("algemeen", "huidig");
    if (!cur.empty()) { int c = std::atoi(cur.c_str()); slot_ = c >= 0 && c < 5 && saves_[c].used ? c : -1; }
}

void Menu::writeSaves() {
    if (savePath_.empty()) return;
    std::ofstream f(savePath_);
    f << "[algemeen]\nhuidig=" << (slot_ >= 0 && saves_[slot_].used ? slot_ : -1) << "\n\n";
    for (int i = 0; i < 5; i++) {
        const Save& v = saves_[i];
        f << "[speler" << i << "]\nused=" << (v.used ? 1 : 0) << "\nname=" << v.name << "\ncharacter=" << v.character
          << "\ndifficulty=" << v.difficulty << "\netappe=" << v.etappe << "\nsunnies=" << v.sunnies
          << "\ndamage=" << (int)std::lround(v.damage) << "\nturbo=" << (int)std::lround(v.turbo) << "\nmotor=" << v.motor
          << "\ntires=" << v.tires << "\ngearbox=" << v.gearbox << "\nbrakes=" << v.brakes << "\ndone=" << v.done
          << "\nwon=" << v.won << "\n\n";
    }
}

int Menu::charOfCar(int car) const {
    for (int c = 0; c < numChars_; c++)
        if (std::atoi(staticIni_.get("char" + std::to_string(c), "indexingame", std::to_string(c)).c_str()) == car) return c;
    return -1;
}

std::string Menu::fmtTime(float t) const {
    int cs = (int)std::lround(t * 100);
    char b[32];
    std::snprintf(b, sizeof b, "%d:%02d:%02d", cs / 6000, cs / 100 % 60, cs % 100);  // menu.ini [FORMAT] TIME
    return b;
}

// ---------------------------------------------------------------- schermen opbouwen

void Menu::buildVac(Screen s) {
    auto addF = [&](const char* form, const char* comp, const char* fc, const char* def, int act, bool en = true) {
        addButton(forms_[form], comp, caption(fc, comp, def), act, en);
    };
    Save* sv = slot_ >= 0 ? &saves_[slot_] : nullptr;
    switch (s) {
        case Player: {
            const DfmComp& f = forms_["TFRMPLAYER"];
            for (int k = 0; k < 5; k++) {
                addButton(f, "btn" + std::to_string(k), saves_[k].used ? saves_[k].name : "Nieuwe speler", VSlot0 + k);
            }
            addF("TFRMPLAYER", "btnDeletePlayer", "tfrmplayer", "Verwijderen", VPlDelete, slot_ >= 0 && saves_[slot_].used);
            addF("TFRMPLAYER", "btnOk", "tfrmplayer", "OK", VPlOk, slot_ >= 0 && saves_[slot_].used);
            addF("TFRMPLAYER", "btnCancel", "tfrmplayer", "Annuleer", VPlCancel);
            focus_ = slot_ >= 0 ? slot_ : 0;
            break;
        }
        case PlayerName: {
            // pop-up (TFRMPLAYERNAME, 456×206) midden op het scherm
            const int px = 172, py = 197;
            Button ok, cancel;
            ok.caption = caption("tfrmplayername", "btnOk", "OK"); ok.action = VNameOk;
            cancel.caption = caption("tfrmplayername", "btnCancel", "Terug"); cancel.action = VNameCancel;
            ok.def = cancel.def = def("Data.defSmallBtn");
            ok.w = cancel.w = 83; ok.h = cancel.h = 28;
            // TfrmPlayerName: knoppen op y 171; eerste start alleen OK (midden), anders OK en Terug naast elkaar
            ok.y = cancel.y = py + 171;
            if (firstStart_) { ok.x = px + (456 - 83) / 2; buttons_.push_back(ok); }
            else { ok.x = px + 130; cancel.x = px + 243; buttons_.push_back(ok); buttons_.push_back(cancel); }
            Button help;  // btnHelp 355,7 (Nieuwe speler = helponderwerp 20)
            help.caption = caption("tfrmplayername", "btnHelp", "Help"); help.action = 99; help.def = ok.def;
            help.x = px + 355; help.y = py + 7; help.w = 83; help.h = 28; help.tabStop = false;
            buttons_.push_back(help);
            focus_ = 0;
            // schermtoetsenbord pas als het menu draait (bij de eerste start wordt dit scherm al tijdens het laden
            // opgebouwd, vóór het introfilmpje; Menu::run zet het dan aan)
            if (running_) SDL_StartTextInput();
            break;
        }
        case Character:
            addF("TFRMCHARACTER", "btnOk", "tfrmcharacter", "Verder", VCharOk);
            addF("TFRMCHARACTER", "btnPrevChar", "tfrmcharacter", "Vorige", VCharPrev);
            addF("TFRMCHARACTER", "btnNextChar", "tfrmcharacter", "Volgende", VCharNext);
            addF("TFRMCHARACTER", "btnMain", "tfrmcharacter", "Hoofd menu", VToMain);
            addF("TFRMCHARACTER", "btnBack", "tfrmcharacter", "Terug", VCharBack);
            focus_ = 0;
            break;
        case VacDifficulty:
            addF("TFRMDIFFICULTY", "btnEasy", "tfrmdifficulty", "Makkelijk", VDiffEasy);
            addF("TFRMDIFFICULTY", "btnMedium", "tfrmdifficulty", "Normaal", VDiffNormal);
            addF("TFRMDIFFICULTY", "btnDifficult", "tfrmdifficulty", "Moeilijk", VDiffHard);
            addF("TFRMDIFFICULTY", "btnMain", "tfrmdifficulty", "Hoofd menu", VToMain);
            addF("TFRMDIFFICULTY", "btnCancel", "tfrmdifficulty", "Terug", VDiffBack);
            focus_ = std::clamp(difficulty_, 0, 2);
            break;
        case Track:
            addF("TFRMTRACK", "btnOk", "tfrmtrack", "Verder", VTrackOk);
            addF("TFRMTRACK", "btnMain", "tfrmtrack", "Hoofd menu", VToMain);
            focus_ = 0;
            break;
        case Garage:
            addF("TFRMGARAGE", "btnOk", "tfrmgarage", "Verder", VGarOk);
            // origineel: tune-up-knop grijs zodra gekocht (één keer per race), olie tot 100 %, repareren zolang er schade is
            addF("TFRMGARAGE", "btnTUMotor", "tfrmgarage", "Motor", VGarMotor, sv && sv->motor < 1);
            addF("TFRMGARAGE", "btnTUGears", "tfrmgarage", "Versnelling", VGarGears, sv && sv->gearbox < 1);
            addF("TFRMGARAGE", "btnTUABS", "tfrmgarage", "Remmen", VGarABS, sv && sv->brakes < 1);
            addF("TFRMGARAGE", "btnTUTires", "tfrmgarage", "Banden", VGarTires, sv && sv->tires < 1);
            addF("TFRMGARAGE", "btnOil", "tfrmgarage", "Turbo", VGarOil, sv && sv->turbo < 99.5f);
            addF("TFRMGARAGE", "btnRepair", "tfrmgarage", "Repareer", VGarRepair, sv && sv->damage >= 0.5f);
            addF("TFRMGARAGE", "btnBuyTuneUp", "tfrmgarage", "Kopen", VGarBuy, garageSel_ >= 0);
            addF("TFRMGARAGE", "btnMain", "tfrmgarage", "Hoofd menu", VToMain);
            addF("TFRMGARAGE", "btnCancel", "tfrmgarage", "Terug", VGarBack);
            focus_ = 0;
            break;
        case Results:
            addF("TFRMRESULTS", "btnOk", "tfrmresults", "OK", VResOk);
            focus_ = 0;
            break;
        case Host:
            addF("TFRMHOST", "btnOk", "tfrmhost", "Verder", VHostOk);
            focus_ = 0;
            break;
        case Wheel:
            addF("TFRMWHEELOFFORTUNE", "btnStartWheel", "tfrmwheeloffortune", "Start", VWheelStart, !wheelSpinning_ && !wheelDone_);
            addF("TFRMWHEELOFFORTUNE", "btnStopWheel", "tfrmwheeloffortune", "Stop", VWheelStop, wheelSpinning_);
            addF("TFRMWHEELOFFORTUNE", "btnOk", "tfrmwheeloffortune", "Verder", VWheelOk, wheelDone_);
            focus_ = wheelDone_ ? 2 : wheelSpinning_ ? 1 : 0;
            break;
        case TrackWinner:
            addF("TFRMTRACKWINNER", "btnOk", "tfrmtrackwinner", "Verder", VWinnerOk);
            focus_ = 0;
            break;
        case WinRace:
            addF("TFRMWINRACE", "btnOk", "tfrmwinrace", "Verder", VWinRaceOk);
            focus_ = 0;
            break;
        case TrackIntro: {  // klik op de achtergrond (imgBackGroundClick) of A/Enter = verder; onzichtbaar vlak
            Button b; b.x = 0; b.y = 0; b.w = 800; b.h = 600; b.action = VIntroOk; b.kind = 3;
            buttons_.push_back(b);
            focus_ = 0;
            break;
        }
        default: break;
    }
    if (s != PlayerName) SDL_StopTextInput();
}

// ---------------------------------------------------------------- tekenen

void Menu::drawVac() {
    const float white[4] = {1, 1, 1, 1};
    Save* sv = slot_ >= 0 ? &saves_[slot_] : nullptr;
    auto dots = [&](int c, float x0, float y0) {  // eigenschappen: 1 bolletje per punt (rij van 12), zoals het origineel
        Tex dot = bmp(menuIni_.get("bitmaps", "0", "l_blue"));
        const char* keys[4] = {"speed", "accell", "handling", "brakes"};
        std::string cs = "char" + std::to_string(c);
        for (int row = 0; row < 4; row++) {
            int n = std::clamp(std::atoi(staticIni_.get(cs, keys[row], "0").c_str()), 0, 12);
            for (int i = 0; i < n; i++) quad(dot, x0 + i * 12.9f, y0 + row * 28.f, 7, 7, white);
        }
    };
    auto fill = [&](const std::string& s, const std::string& a) {
        size_t p = s.find("%s");
        return p == std::string::npos ? s : s.substr(0, p) + a + s.substr(p + 2);
    };
    int trackN = sv ? std::min(sv->etappe, numTracks_ - 1) : 0;
    std::string ts = "track" + std::to_string(trackN);
    // static.ini QUALIFYPOSITION telt vanaf 0 (0 = 1e plaats): Menu.exe FillRaceResultsVR 0x48e374 zet RR_QUALIFY
    // als playerpos (0 = eerste) ≤ QualifyPos. Dit geeft de benodigde plaats vanaf 1.
    auto qualifyPos = [&]() {
        auto q = splitCsv(staticIni_.get(ts, "qualifyposition"));
        int d = sv ? sv->difficulty : difficulty_;
        return q.empty() ? 1 : std::atoi(q[std::min<size_t>(d, q.size() - 1)].c_str()) + 1;
    };
    switch (screen_) {
        case Player:
        case PlayerName: {
            if (screen_ == PlayerName && firstStart_) {
                // eerste start: alleen de pop-up op zwart (origineel)
            } else {
            quad(bmp("PLAYER"), 0, 0, 800, 600, white);
            text(0, 14 * kPt, kDark, caps_.get("tfrmplayer", "lbltitle.caption"), 160, 428, 281, 30, 0, false);
            text(0, 12 * kPt, kDark, caps_.get("tfrmplayer", "lbltextblock.caption"), 160, 460, 281, 83, 0, true);
            // per plek onder de naam: personage en etappe
            const DfmComp& f = forms_["TFRMPLAYER"];
            for (int k = 0; k < 5; k++) {
                const Save& v = saves_[k];
                const DfmComp* c = f.find("btn" + std::to_string(k));
                if (!c || !v.used) continue;
                std::string info = v.character >= 0 ? staticIni_.get("char" + std::to_string(v.character), "name") +
                                                          " - etappe " + std::to_string(std::min(v.etappe + 1, numTracks_))
                                                    : "geen Vakantie Race bezig";
                text(0, 9 * kPt, kDark, info, (float)c->num("Left") + 4, (float)c->num("Top") + 78, (float)c->num("Width") - 8, 16, 1, false);
                text(0, 9 * kPt, kDark, std::to_string(v.sunnies) + " sunnies", (float)c->num("Left") + 4, (float)c->num("Top") + 96, (float)c->num("Width") - 8, 16, 1, false);
            }
            }
            if (screen_ == PlayerName) {
                if (!firstStart_) { const float dim[4] = {0, 0, 0, 0.5f}; quad(white_, 0, 0, 800, 600, dim); }
                const int px = 172, py = 197;
                // POP_SPLR bevat de titel "Nieuwe speler", Sjaak en het gele invoervak
                quad(bmp("POP_SPLR"), px, py, 456, 206, white);
                // lblEnterName 16,52 249×41: menu.ini 7 "Vul hier je naam in en druk op OK om verder te gaan"
                text(0, 12 * kPt, kDark, menuIni_.get("menustrings", "7", "Vul hier je naam in"), px + 16, py + 52, 249, 41, 0, true);
                bool caret = (SDL_GetTicks() / 500) % 2;
                const uint8_t kBlack[3] = {0, 0, 0};  // txtPlayerName 48,104: zwart op geel
                text(0, 12 * kPt, kBlack, nameEdit_ + (caret ? "_" : ""), px + 48, py + 103, 215, 23, 0, false);
            }
            break;
        }
        case Character: {
            quad(bmp("CHARACTE"), 0, 0, 800, 600, white);
            std::string cs = "char" + std::to_string(char_);
            Tex car = bmp(staticIni_.get(cs, "carbitmap", "car_joh"));
            quad(car, 413, 115, (float)car.w, (float)car.h, white);
            Tex pic = bmp(staticIni_.get(cs, "bitmap", "johnny"));
            quad(pic, 634, 99, (float)pic.w, (float)pic.h, white);
            dots(char_, 267.5f, 222.5f);
            // gereden etappes (zonnetjes over 1–6) als deze speler met dit personage bezig is
            if (sv && sv->character == char_)
                for (int e = 0; e < 6; e++) {
                    if (!(sv->done & (1 << e))) continue;
                    const DfmComp* c = forms_["TFRMCHARACTER"].find("imgSun" + std::to_string(e));
                    std::string key = "sun" + std::to_string(e);
                    if (!bmps_.count(key) && c && c->bin("Picture.Data")) {
                        const Bytes* b = c->bin("Picture.Data");
                        size_t i = 0;
                        while (i + 2 < b->size() && !((*b)[i] == 'B' && (*b)[i + 1] == 'M')) i++;
                        Image img;
                        SDL_RWops* rw = SDL_RWFromConstMem(b->data() + i, (int)(b->size() - i));
                        if (SDL_Surface* s0 = rw ? SDL_LoadBMP_RW(rw, 1) : nullptr) {
                            SDL_Surface* s1 = SDL_ConvertSurfaceFormat(s0, SDL_PIXELFORMAT_ABGR8888, 0);
                            SDL_FreeSurface(s0);
                            if (s1) {
                                img.w = s1->w; img.h = s1->h; img.rgba.resize((size_t)img.w * img.h * 4);
                                for (int y = 0; y < img.h; y++)
                                    std::memcpy(&img.rgba[(size_t)y * img.w * 4], (uint8_t*)s1->pixels + (size_t)y * s1->pitch, (size_t)img.w * 4);
                                for (size_t q = 3; q < img.rgba.size(); q += 4) img.rgba[q] = 255;
                                SDL_FreeSurface(s1);
                                Tex t; t.id = r_->uploadImage(img); t.w = img.w; t.h = img.h;
                                bmps_[key] = t;
                            }
                        }
                    }
                    if (bmps_.count(key)) quad(bmps_[key], 155 + e * 39.f, 158, 39, 45, white);
                }
            text(0, 14 * kPt, kDark, staticIni_.get(cs, "name"), 171, 365, 390, 26, 0, false);
            text(0, 12 * kPt, kDark, staticIni_.get(cs, "story"), 170, 393, 390, 120, 0, true);
            break;
        }
        case VacDifficulty:
            quad(bmp("DIFFICUL"), 0, 0, 800, 600, white);
            text(0, 14 * kPt, kDark, caps_.get("tfrmdifficulty", "lbltitle.caption"), 170, 434, 420, 33, 0, false);
            text(0, 12 * kPt, kDark, menuIni_.get("menustrings", "11"), 170, 470, 420, 80, 0, true);
            break;
        case Track: {
            quad(bmp("TRACK"), 0, 0, 800, 600, white);
            // etappeplaatjes wisselen (timCycler): track<n>_0..3, elke 2 s (aanname); Track<n>.bmp is
            // een "nog niet beschikbaar"-plaatje
            int k = (int)(SDL_GetTicks() / 2000) % 4;
            Tex t = bmp("track" + std::to_string(trackN) + "_" + std::to_string(k));
            quad(t, 381, 136, (float)t.w, (float)t.h, white);
            std::string nm = staticIni_.get(ts, "name");
            // naam in het lichte vak bovenaan het paneel (TRACK.bmp ~158..365 × 180..205), zoals het origineel
            float pt = 16;
            while (pt > 10 && textWidth(0, pt * kPt, nm) > 185) pt -= 1;
            text(0, pt * kPt, kDark, nm, 170, 179, 190, 26, 0, false);
            // rijen in TRACK.bmp (gemeten aan de labels): type midden y 238, kwalificatie 262, record 286
            text(0, 12 * kPt, kDark, staticIni_.get(ts, "type"), 271, 228, 100, 20, 0, false);
            std::string ord = menuIni_.get("ordinalnumbers", std::to_string(qualifyPos()), std::to_string(qualifyPos()));
            text(0, 12 * kPt, kDark, ord, 271, 252, 100, 20, 0, false);
            {   // record (TFRMTRACK lblTime 269,279 en lblRecName 269,301; records.h)
                int ri = std::atoi(staticIni_.get(ts, "indexingame", std::to_string(trackN)).c_str());
                if (ri >= 0 && ri < Records::kTracks && gRecords.hsTime[ri] > 0) {
                    text(0, 12 * kPt, kDark, fmtTime(gRecords.hsTime[ri]), 271, 278, 100, 20, 0, false);
                    text(0, 12 * kPt, kDark, gRecords.hsName[ri], 271, 300, 100, 20, 0, false);
                }
            }
            text(0, 14 * kPt, kDark, nm, 170, 358, 390, 26, 0, false);  // kop = etappenaam (origineel)
            text(0, 12 * kPt, kDark, fill(staticIni_.get(ts, "story"), ord), 170, 386, 390, 140, 0, true);
            break;
        }
        case Garage: {
            quad(bmp("GARAGE"), 0, 0, 800, 600, white);
            // lblPoints: 272,267 57×26, gecentreerd
            if (sv) text(0, 13 * kPt, kDark, std::to_string(sv->sunnies), 272, 267, 57, 26, 1, false);
            // turbo en schade (10 bolletjes, 10 % per bolletje)
            Tex blue = bmp(menuIni_.get("bitmaps", "0", "l_blue")), red = bmp(menuIni_.get("bitmaps", "1", "l_red"));
            if (sv) {
                int nt = (int)std::lround(sv->turbo / 10.f), nd = (int)std::lround(sv->damage / 10.f);
                for (int i = 0; i < 10; i++) {
                    if (i < nt) quad(blue, 288 + i * 12.6f, 314, 7, 7, white);
                    if (i < nd) quad(red, 288 + i * 12.6f, 341, 7, 7, white);
                }
            }
            std::string title = caps_.get("tfrmgarage", "lbltitle.caption", "Jacques Quick Service...");
            std::string body = caps_.get("tfrmgarage", "lbltextblock.caption"), price;
            if (garageSel_ >= 0 && sv) {
                int lvl = 0, spec = -1;
                if (garageSel_ == 0) lvl = sv->motor; else if (garageSel_ == 1) lvl = sv->gearbox;
                else if (garageSel_ == 2) lvl = sv->brakes; else if (garageSel_ == 3) lvl = sv->tires;
                const int specBase[4] = {0, 3, 2, 1};  // motor, versnelling, remmen, banden
                (void)lvl;
                if (garageSel_ <= 3) spec = specBase[garageSel_];  // de garage gebruikt alleen SPECS0–3
                if (spec >= 0) {
                    auto sp = splitCsv(staticIni_.get("tuneups", "specs" + std::to_string(spec)));
                    title = sp.empty() ? title : sp[0];
                    price = sp.size() > 1 ? sp[1] : "";
                    body = staticIni_.get("tuneups", "text" + std::to_string(spec));
                } else if (garageSel_ == 4) {
                    title = menuIni_.get("menustrings", "34", "Turbo olie kopen"); price = std::to_string(garageInt(staticIni_, "turbooilcost", 20));
                    body = menuIni_.get("menustrings", "19");
                } else {
                    title = menuIni_.get("menustrings", "35", "Schade repareren");
                    price = std::to_string(garageInt(staticIni_, "repaircost", 15));
                    body = menuIni_.get("menustrings", "20");
                }
            }
            text(0, 14 * kPt, kDark, title, 170, 384, 239, 26, 0, false);
            if (!price.empty()) text(0, 12 * kPt, kDark, fill(menuIni_.get("menustrings", "13", "Prijs: %s Sunnies."), price), 170, 410, 239, 20, 0, false);
            if (!garageMsg_.empty()) body = garageMsg_;  // origineel: een meldingsvenster
            text(0, 12 * kPt, kDark, body, 170, 434, 239, 110, 0, true);
            break;
        }
        case Results: {
            quad(bmp("RESULTS"), 0, 0, 800, 600, white);
            for (size_t k = 0; k < result_.order.size() && k < 5; k++) {
                const auto& row = result_.order[k];
                int c = charOfCar(row.car);
                Tex t = bmp(c >= 0 ? staticIni_.get("char" + std::to_string(c), "resultsbmp", "res_pre") : "res_pre");
                quad(t, 246, 215 + 60.f * k, 138, 53, white);
                if (row.player) quad(bmp("RES_POSF"), 186 + 3, 216 + 60.f * k, 59, 62, white);
                // tijdvakje in RESULTS.bmp: y 215 + 60k, 26 hoog (gemeten); tekst midden in het vakje
                text(0, 12 * kPt, kDark, row.finished ? fmtTime(row.time) : "--:--:--", 404, 219 + 60.f * k, 207, 26, 1, false);
            }
            break;
        }
        case Host: {
            quad(bmp("HOST"), 0, 0, 800, 600, white);
            int pos = result_.playerPos;
            bool lost = hostKind_ == 3;  // zelfde beslissing als bij het verwerken van de uitslag
            std::string cs = "char" + std::to_string(sv ? sv->character : 0);
            std::string hb = staticIni_.get(cs, pos == 1 && !lost ? "hostwinbmp" : lost ? "hostlosebmp" : "hostqualbmp");
            Tex t = bmp(hb);
            quad(t, 477, 96, (float)t.w, (float)t.h, white);
            // etappe van de uitslag (de save is al opgehoogd bij winst)
            int raced = sv ? (lost ? sv->etappe : sv->etappe - 1) : 0;
            // TfrmHost.FormShow (0x48a978): lblTrack (208,133) = naam van de etappe; lblPoints (280,168, achter het
            // label "Positie:" in HOST.bmp) = sunnies van de speler (charres+4 = game.ini [PLAYER] MONEY);
            // imgPosition = RES_POS<plaats>
            {
                std::string nm = staticIni_.get("track" + std::to_string(std::max(0, raced)), "name");
                float pt = 14;
                while (pt > 9 && textWidth(0, pt * kPt, nm) > 280) pt -= 1;
                text(0, pt * kPt, kDark, nm, 208, 128, 290, 26, 0, false);
            }
            text(0, 14 * kPt, kDark, std::to_string(sv ? sv->sunnies : 0), 280, 163, 70, 26, 0, false);
            if (pos >= 1 && pos <= 5) quad(bmp("RES_POS" + std::to_string(pos)), 340, 173, 56, 56, white);
            std::string rs = "track" + std::to_string(std::max(0, raced));
            std::string body = staticIni_.get(rs, pos == 1 && !lost ? "wintext" : lost ? "losetext" : "qualifytext");
            text(0, 14 * kPt, kDark, staticIni_.get(cs, "name"), 160, 264, 279, 26, 0, false);
            text(0, 12 * kPt, kDark, body, 160, 300, 279, 200, 0, true);
            break;
        }
        case Wheel: {
            quad(bmp("WHEELOFF"), 0, 0, 800, 600, white);
            Tex ch = bmp(staticIni_.get("char" + std::to_string(sv ? sv->character : 0), "wofbmp", "rad_joh"));
            quad(ch, 108, 212, (float)ch.w, (float)ch.h, white);
            // 20 lampjes op de rand (Menu.exe tabel 0x4950a0, linksboven van elk 7×7-plaatje); LightOn = huidig
            static const int kLights[20][2] = {{333, 147}, {365, 164}, {389, 189}, {404, 220}, {409, 255}, {404, 289},
                {389, 318}, {364, 343}, {334, 359}, {299, 365}, {265, 359}, {233, 343}, {209, 321}, {193, 288},
                {187, 255}, {192, 220}, {208, 188}, {231, 164}, {262, 148}, {298, 142}};
            Tex on = formTex("TFRMWHEELOFFORTUNE", "LightOn", "Picture.Data", 99),
                off = formTex("TFRMWHEELOFFORTUNE", "LightOff", "Picture.Data", 99);
            for (int i = 0; i < 20; i++)
                quad(i == wheelLight_ ? on : off, (float)kLights[i][0], (float)kLights[i][1], 7, 7, white);
            // zoals het origineel (schermafdruk Lars): lblTrack = naam van de gereden etappe; het positievak heeft de
            // grote 1 al in de achtergrond; lblTitle "Kom naar beneden %s!" (menu.ini 26, personage), lblTextBlock =
            // [TRACKn] WINTEXT, na het draaien de tekst van de prijs
            int raced = sv ? std::max(0, sv->etappe - 1) : 0;
            std::string rts = "track" + std::to_string(raced);
            text(0, 14 * kPt, kDark, staticIni_.get(rts, "name"), 451, 129, 190, 26, 0, false);
            std::string cname = staticIni_.get("char" + std::to_string(sv ? sv->character : 0), "name");
            text(0, 14 * kPt, kDark, fill(menuIni_.get("menustrings", "26", "Kom naar beneden %s!"), cname), 170, 432, 390, 26, 0, false);
            std::string body = staticIni_.get(rts, "wintext", caps_.get("tfrmwheeloffortune", "lbltextblock.caption"));
            if (wheelDone_ && wheelPrize_ >= 0) {
                std::string p = std::to_string(wheelPrize_);
                body = staticIni_.get("wofprizes", p + "wintext");
                std::string img = staticIni_.get("wofprizes", p + "imagefile");
                if (img.size() > 4) img = img.substr(0, img.size() - 4);
                Tex t = bmp(img);
                quad(t, 550, 288, (float)t.w, (float)t.h, white);
            }
            text(0, 12 * kPt, kDark, body, 170, 458, 390, 89, 0, true);
            break;
        }
        case TrackWinner: {
            quad(bmp("TRACKWIN"), 0, 0, 800, 600, white);
            int wc = result_.order.empty() ? 0 : charOfCar(result_.order[0].car);
            if (wc < 0) wc = 0;
            std::string cs = "char" + std::to_string(wc);
            Tex t = bmp(staticIni_.get(cs, "hostwinbmp"));
            quad(t, 477, 96, (float)t.w, (float)t.h, white);
            int raced = sv ? std::max(0, sv->etappe - 1) : 0;
            text(0, 18 * kPt, kDark, staticIni_.get("track" + std::to_string(raced), "name"), 208, 127, 260, 30, 0, false);
            text(0, 14 * kPt, kDark, fill(menuIni_.get("menustrings", "27", "Etappe winnaar: %s!"), staticIni_.get(cs, "name")), 170, 272, 276, 26, 0, false);
            text(0, 12 * kPt, kDark, caps_.get("tfrmtrackwinner", "lbltextblock.caption"), 170, 312, 276, 200, 0, true);
            break;
        }
        case TrackIntro:
            quad(bmp("TRACKINT"), 0, 0, 800, 600, white);
            break;
        case WinRace: {
            quad(bmp("WINRACE"), 0, 0, 800, 600, white);
            std::string cs = "char" + std::to_string(sv ? sv->character : char_);
            // filmpje van je personage (static.ini video, Cinepak-avi) in pnlMovie (224,144 308×233), herhalend
            // zoals medWinnerNotify (terugspoelen en opnieuw); lukt dat niet: het winnaarsplaatje
            std::string vf = staticIni_.get(cs, "video");
            if (vf != winVideoFile_) {
                winVideoFile_ = vf; winFrame_ = -1; winStart_ = SDL_GetTicks();
                if (vf.empty() || !winVideo_.load(dir_ + "/" + vf)) winVideo_ = CinepakAvi();
            }
            if (winVideo_.frames() > 0) {
                int f = (int)((SDL_GetTicks() - winStart_) / 1000.0 * winVideo_.fps()) % winVideo_.frames();
                if (const char* vt = std::getenv("VR_VIDEO_FRAME")) f = std::atoi(vt) % winVideo_.frames();  // test
                if (f != winFrame_) {
                    const auto& px = winVideo_.frame(f);
                    if (!winTex_.id) {
                        Image img; img.w = winVideo_.width(); img.h = winVideo_.height(); img.rgba = px;
                        winTex_.id = r_->uploadImage(img); winTex_.w = img.w; winTex_.h = img.h;
                    } else {
                        glBindTexture(GL_TEXTURE_2D, winTex_.id);
                        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, winTex_.w, winTex_.h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                    }
                    winFrame_ = f;
                }
                quad(winTex_, 224, 144, 308, 233, white);
            } else {
                Tex t = bmp(staticIni_.get(cs, "hostwinbmp"));
                float hh = 233, ww = t.h ? hh * t.w / t.h : 0;
                quad(t, 224 + (308 - ww) / 2, 144, ww, hh, white);
            }
            text(0, 14 * kPt, kDark, fill(menuIni_.get("menustrings", "28", "Winnaar: %s"), staticIni_.get(cs, "name")), 170, 428, 390, 26, 0, false);
            text(0, 12 * kPt, kDark, staticIni_.get(cs, "winracetext"), 170, 456, 390, 100, 0, true);
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------- knoppen

bool Menu::activateVac(int a, MenuChoice& out) {
    Save* sv = slot_ >= 0 ? &saves_[slot_] : nullptr;
    auto toChar = [&]() {
        if (sv && sv->character >= 0) char_ = sv->character;
        buildScreen(Character);
        say(staticIni_.get("char" + std::to_string(char_), "introwav"));
    };
    if (a >= VSlot0 && a <= VSlot4) {
        int k = a - VSlot0;
        slot_ = k;
        if (!saves_[k].used) {
            nameEdit_ = "Speler " + std::to_string(k + 1);
            buildScreen(PlayerName);
        } else {
            buildScreen(Player);
            focus_ = 6;  // OK
        }
        return false;
    }
    switch (a) {
        case VPlCancel:
            if (playerFromMain_) { slot_ = slotBackup_ >= 0 && saves_[slotBackup_].used ? slotBackup_ : -1; buildScreen(Main); focus_ = 3; }
            else buildScreen(Main);
            break;
        case VPlDelete:
            if (sv) { *sv = Save(); writeSaves(); }
            slot_ = -1;
            buildScreen(Player);
            break;
        case VPlOk:
            if (!sv || !sv->used) break;
            writeSaves();  // huidige speler
            if (playerFromMain_) { buildScreen(Main); focus_ = 3; break; }
            difficulty_ = sv->difficulty;
            buildScreen(VacDifficulty);
            break;
        case VNameOk:
            if (sv) {
                sv->used = true;
                sv->name = nameEdit_.empty() ? "Speler " + std::to_string(slot_ + 1) : nameEdit_;
                writeSaves();
            }
            if (firstStart_) { firstStart_ = false; writeSaves(); buildScreen(Main); break; }  // eerste speler = huidige
            if (playerFromMain_) { buildScreen(Player); focus_ = 6; break; }  // terug naar de lijst, OK = kiezen
            writeSaves();
            difficulty_ = sv ? sv->difficulty : 1;
            buildScreen(VacDifficulty);
            break;
        case VNameCancel: slot_ = -1; buildScreen(Player); break;
        case VCharPrev: char_ = (char_ + numChars_ - 1) % numChars_; say(staticIni_.get("char" + std::to_string(char_), "introwav")); break;
        case VCharNext: char_ = (char_ + 1) % numChars_; say(staticIni_.get("char" + std::to_string(char_), "introwav")); break;
        case VCharOk: {  // TfrmCharacter.btnOkClick (0x482c48): chosenwav + Random(3) (rac<n>s0..2; ontbreekt = stil)
            std::string base = staticIni_.get("char" + std::to_string(char_), "chosenwav");
            if (!base.empty()) say(base + std::to_string(std::rand() % 3));
        }
            if (sv) {
                // aanname: ander personage of afgelopen race = nieuwe Vakantie Race (origineel houdt voortgang per
                // personage bij); hetzelfde personage = verder waar je was
                if (sv->character != char_ || sv->etappe >= numTracks_) {
                    int won = sv->won, diff = sv->difficulty;
                    std::string nm = sv->name;
                    *sv = Save();
                    sv->used = true; sv->name = nm; sv->won = won; sv->difficulty = diff;
                    sv->character = char_;
                    lastRaceGood_ = -1;
                }
                writeSaves();
            }
            buildScreen(Track);
            break;
        case VCharBack: buildScreen(VacDifficulty); break;
        case VToMain: buildScreen(Main); break;
        case VDiffBack: buildScreen(Main); break;
        case VDiffEasy: case VDiffNormal: case VDiffHard:  // TfrmDifficulty (spelsoort 2) → TfrmCharacter
            difficulty_ = a == VDiffEasy ? 0 : a == VDiffNormal ? 1 : 2;
            if (sv) { sv->difficulty = difficulty_; writeSaves(); }
            toChar();
            break;
        case VTrackOk:
            garageSel_ = -1;
            garageMsg_.clear();
            buildScreen(Garage);
            // Jacques bij binnenkomst (Menu.exe FUN_004817a4, lijst = static.ini [WAVS]): 0 SJAINTRO (welkom),
            // 1 sjascha0 (schade > CriticalDamage), 2 sjasun (sunnies < LowPoints), anders 3 sjagoed / 4 sjabad + willekeurig
            // 0..3. Aannames: welkom = eerste garagebezoek van deze Vakantie Race; goed = vorige race gekwalificeerd.
            if (sv) {
                auto wav = [&](int i) { return staticIni_.get("wavs", std::to_string(i)); };
                bool first = sv->etappe == 0 && sv->done == 0 && lastRaceGood_ < 0;
                // onbekend (bv. na herstarten): verder dan etappe 1 = vorige etappe gehaald
                bool good = lastRaceGood_ >= 0 ? lastRaceGood_ == 1 : sv->etappe > 0;
                if (first) say(wav(0));
                else if (sv->damage > garageInt(staticIni_, "criticaldamage", 70)) say(wav(1));
                else if (sv->sunnies < garageInt(staticIni_, "lowpoints", 30)) say(wav(2));
                else say(wav(good ? 3 : 4) + std::to_string(std::rand() % 4));
            }
            break;
        case VGarMotor: case VGarGears: case VGarABS: case VGarTires: case VGarOil: case VGarRepair:
            garageSel_ = a - VGarMotor;
            garageMsg_.clear();
            { int f = focus_; buildScreen(Garage); focus_ = f; }
            break;
        case VGarBuy: {
            if (!sv || garageSel_ < 0) break;
            int price = 0;
            int* lvl = garageSel_ == 0 ? &sv->motor : garageSel_ == 1 ? &sv->gearbox : garageSel_ == 2 ? &sv->brakes
                     : garageSel_ == 3 ? &sv->tires : nullptr;
            const int specBase[4] = {0, 3, 2, 1};
            // Menu.exe btnBuyTuneUpClick (0x480ea4): al gekocht / vol / geen schade = niets
            if (lvl && *lvl >= 1) break;
            if (garageSel_ == 4 && sv->turbo >= 99.5f) break;
            if (lvl) {
                auto sp = splitCsv(staticIni_.get("tuneups", "specs" + std::to_string(specBase[garageSel_])));
                price = sp.size() > 1 ? std::atoi(sp[1].c_str()) : 0;
            } else price = garageInt(staticIni_, garageSel_ == 4 ? "turbooilcost" : "repaircost", garageSel_ == 4 ? 20 : 15);
            if (sv->sunnies < price) {
                garageMsg_ = menuIni_.get("menustrings", "5", "Je hebt niet genoeg Sunnies!");
                { int f = focus_; buildScreen(Garage); focus_ = f; }
                break;
            }
            if (garageSel_ == 5 && sv->damage < 0.5f) break;
            sv->sunnies -= price;
            if (lvl) *lvl = 1;
            else if (garageSel_ == 4) sv->turbo = std::min(100.f, sv->turbo + 10);
            else sv->damage = std::max(0.f, sv->damage - 10);
            writeSaves();
            Bytes b;
            if (readFile(dir_ + "/buy.wav", b)) { int s = audio_->loadBytes(b); if (s >= 0) audio_->play(s, 0.9f); }
            // selectie blijft staan (zoals het origineel), zodat je nog eens kunt repareren of olie bijkopen
            { int f = focus_; buildScreen(Garage); focus_ = f; }
            break;
        }
        case VGarBack: buildScreen(Track); break;
        case VGarOk: {
            if (!sv) break;
            MenuChoice c;
            c.vacation = true;
            c.car = std::atoi(staticIni_.get("char" + std::to_string(sv->character), "indexingame", std::to_string(sv->character)).c_str());
            c.etappe = std::atoi(staticIni_.get("track" + std::to_string(sv->etappe), "indexingame", std::to_string(sv->etappe)).c_str());
            c.difficulty = sv->difficulty;
            c.playerName = sv->name;
            c.motor = sv->motor; c.tires = sv->tires; c.gearbox = sv->gearbox; c.brakes = sv->brakes;
            c.damage = sv->damage; c.turbo = sv->turbo;
            c.sunnies = sv->sunnies;  // race begint met het saldo na de garage (teller loopt door)
            return beginRace(out, c, true, Garage);
        }
        // Volgorde na de uitslag (TfrmResults.btnOkClick 0x48ca24): hele Vakantie Race uit → TfrmWinRace;
        // etappe gewonnen → meteen het prijzenwiel (FormShow zegt prf1tr<n>); anders TfrmHost (prf2tr = door,
        // prf3tr = eruit) → TfrmTrackWinner → door: TfrmTrackIntro, eruit: TfrmTrack (dezelfde etappe opnieuw).
        // Prijzenwiel → TfrmTrackIntro → TfrmTrack.
        case VResOk:
            if (!sv) { buildScreen(Main); break; }
            if (hostKind_ != 3 && sv->etappe >= numTracks_) {
                buildScreen(WinRace); say(staticIni_.get("char" + std::to_string(sv->character), "outrowav"));
            } else if (hostKind_ == 1) {
                wheelSpinning_ = wheelDone_ = false; wheelPrize_ = -1;
                wheelInterval_ = 250; wheelFactor_ = 1; wheelTimer_ = 0; wheelLight_ = std::rand() % 20;  // stand 1
                buildScreen(Wheel);
                say("prf1tr" + std::to_string(std::max(0, hostTrack_)));
            } else {
                buildScreen(Host);
                say("prf" + std::to_string(hostKind_) + "tr" + std::to_string(std::max(0, hostTrack_)));
            }
            break;
        case VHostOk: {
            if (!sv) { buildScreen(Main); break; }
            buildScreen(TrackWinner);
            // TfrmTrackWinner.FormShow (0x48a32c): 'rac' + personage van de winnaar + 'f' + Random(5);
            // bestaat het fragment niet (rac3f0/rac3f4), dan blijft het stil, net als in het origineel
            int wc = result_.order.empty() ? 0 : charOfCar(result_.order[0].car);
            say("rac" + std::to_string(std::max(0, wc)) + "f" + std::to_string(std::rand() % 5));
            break;
        }
        case VWheelStart: {
            // btnStartWheelClick → 0x48bfd0: willekeurig beginlampje, 50 ms, factor 1,15
            wheelSpinning_ = true; wheelDone_ = false;
            wheelLight_ = std::rand() % 20; wheelInterval_ = 50; wheelFactor_ = 1.15f; wheelTimer_ = 0;
            Bytes b;
            if (readFile(dir_ + "/StartRad.wav", b)) { int s = audio_->loadBytes(b); if (s >= 0) audio_->play(s, 0.9f); }
            buildScreen(Wheel);
            break;
        }
        case VWheelStop: {  // btnStopWheelClick: stoprad, factor 1,5 (sneller uitlopen)
            if (wheelSpinning_) wheelFactor_ = 1.5f;
            Bytes b;
            if (readFile(dir_ + "/StopRad.wav", b)) { int s = audio_->loadBytes(b); if (s >= 0) audio_->play(s, 0.9f); }
            break;
        }
        case VWheelOk: case VWinnerOk:
            if (!sv) { buildScreen(Main); break; }
            if (a == VWinnerOk && hostKind_ == 3) {  // eruit: dezelfde etappe opnieuw
                buildScreen(Track); say(staticIni_.get("track" + std::to_string(sv->etappe), "introwav"));
            } else {  // TfrmTrackIntro.FormShow (0x489884): NextTrck, timClose 3000 ms
                buildScreen(TrackIntro); introTimer_ = 0; say("NextTrck");
            }
            break;
        case VIntroOk:  // imgBackGroundClick / timCloseTimer → TfrmTrack
            if (sv) { buildScreen(Track); say(staticIni_.get("track" + std::to_string(sv->etappe), "introwav")); }
            else buildScreen(Main);
            break;
        case VWinRaceOk:
            if (sv) { sv->won |= 1 << std::max(0, sv->character); sv->character = -1; sv->etappe = 0; sv->done = 0; writeSaves(); }
            buildScreen(Main);
            break;
        default: break;
    }
    return false;
}

bool Menu::backVac() {
    switch (screen_) {
        case TrackIntro: { MenuChoice d; activateVac(VIntroOk, d); break; }  // B/terug: ook verder (geen annuleer)
        case Player:
            if (playerFromMain_) { slot_ = slotBackup_ >= 0 && saves_[slotBackup_].used ? slotBackup_ : -1; focus_ = 3; }
            buildScreen(Main);
            if (playerFromMain_) focus_ = 3;
            break;
        case PlayerName: if (!firstStart_) { slot_ = -1; buildScreen(Player); } break;
        case Character: buildScreen(VacDifficulty); break;
        case VacDifficulty: buildScreen(Main); break;
        case Track: buildScreen(Character); break;
        case Garage: buildScreen(Track); break;
        default: break;  // resultaten/presentator/wiel: alleen met Verder
    }
    return false;
}

// Na een race (Vakantie Race): uitslag verwerken en naar Resultaten.
void Menu::applyVacResult() {
    Save* sv = slot_ >= 0 ? &saves_[slot_] : nullptr;
    vacPending_ = false;
    if (const char* fp = std::getenv("VR_FAKE_POS")) {  // test: doen alsof de race uitgereden is op plaats N
        int pos = std::clamp(std::atoi(fp), 1, (int)std::max<size_t>(1, result_.order.size()));
        result_.valid = true; result_.wrecked = result_.arrested = false;
        auto pl = std::find_if(result_.order.begin(), result_.order.end(), [](const RaceResult::Row& r) { return r.player; });
        if (pl != result_.order.end()) {
            RaceResult::Row me = *pl;
            result_.order.erase(pl);
            result_.order.insert(result_.order.begin() + (pos - 1), me);
        }
        for (size_t k = 0; k < result_.order.size(); k++) { result_.order[k].finished = true; result_.order[k].time = 180.f + 7.3f * k; }
        result_.playerPos = pos;
        result_.sunnies = 23;
    }
    if (!sv) { buildScreen(Main); return; }
    if (!result_.valid) { buildScreen(Track); return; }  // afgebroken: opnieuw
    int n = sv->etappe;
    auto q = splitCsv(staticIni_.get("track" + std::to_string(n), "qualifyposition"));
    int need = q.empty() ? 1 : std::atoi(q[std::min<size_t>(sv->difficulty, q.size() - 1)].c_str()) + 1;  // vanaf 0
    bool lost = result_.wrecked || result_.arrested || result_.playerPos > need;
    hostKind_ = lost ? 3 : result_.playerPos == 1 ? 1 : 2;
    lastRaceGood_ = lost ? 0 : 1;
    hostTrack_ = n;
    sv->sunnies += result_.sunnies;
    // na total loss niet met 100 schade verder (dan ben je bij de start meteen weer total loss): op 99 zetten
    // (keuze Lars 30-11), zodat je ook zonder sunnies voor reparatie de volgende race kunt rijden
    sv->damage = (result_.wrecked || result_.damage >= 100.f) ? 99.f : result_.damage;
    sv->turbo = result_.turbo;
    sv->motor = sv->tires = sv->gearbox = sv->brakes = 0;  // tune-ups gaan één race mee
    if (!lost) { sv->done |= 1 << n; sv->etappe = n + 1; }
    writeSaves();
    buildScreen(Results);
    say("applaus");  // TfrmResults.FormShow (0x48cdd4)
}

// Prijzenwiel per frame: draaien, langzaam stoppen, prijs toekennen.
void Menu::updateWheel(float dt) {
    if (screen_ == TrackIntro && (introTimer_ += dt) >= 3.f) {  // timClose (3000 ms)
        introTimer_ = 0;
        MenuChoice dummy;
        for (int k = 0; k < (int)buttons_.size(); k++)
            if (buttons_[k].action == VIntroOk) { activateVac(VIntroOk, dummy); break; }
        return;
    }
    // TfrmWheelOfFortune (Menu.exe 0x48c224, timer): 20 lampjes op de rand (tabel 0x4950a0). Stand 1 (wachten):
    // elke 250 ms een willekeurig lampje. Stand 2 (draaien, na Start): vanaf een willekeurig lampje steeds het
    // volgende, eerst elke 50 ms, en na elke stap wordt de wachttijd ×1,15 (Stop: ×1,5); bij meer dan 1000 ms
    // staat het rad stil (stand 3) en is de prijs [wofprizes] lampje/2.
    if (screen_ != Wheel || wheelDone_) return;
    wheelTimer_ += dt * 1000.f;
    while (wheelTimer_ >= wheelInterval_ && !wheelDone_) {
        wheelTimer_ -= wheelInterval_;
        if (wheelSpinning_ && wheelInterval_ > 1000.f) {  // stil: prijs
            wheelSpinning_ = false; wheelDone_ = true;
            wheelPrize_ = wheelLight_ / 2;
            Save* sv = slot_ >= 0 ? &saves_[slot_] : nullptr;
            std::string p = std::to_string(wheelPrize_);
            int value = std::atoi(staticIni_.get("wofprizes", p + "value").c_str());
            bool tune = staticIni_.get("wofprizes", p + "istuneup") == "1";
            bool nothing = false;
            if (sv) {
                if (tune) {  // 0 motor, 1 banden, 2 remmen (niveau 1 voor de volgende race)
                    int* lvl = value == 0 ? &sv->motor : value == 1 ? &sv->tires : &sv->brakes;
                    *lvl = std::max(*lvl, 1);
                } else if (value < 0) sv->turbo = 100;  // turbo
                else { sv->sunnies += value; nothing = value == 0; }
                writeSaves();
            }
            std::string cs = "char" + std::to_string(sv ? sv->character : 0);
            std::string base = staticIni_.get(cs, nothing ? "rndwinnothingwav" : "rndwinprizewav");
            // 0x48c43c: niets en turbo kiezen uit 4 fragmenten (Random(4)), sunnies en tune-up uit 3 (Random(3))
            if (!base.empty()) say(base + std::to_string(std::rand() % ((nothing || (!tune && value < 0)) ? 4 : 3)));
            buildScreen(Wheel);
            focus_ = 2;
            return;
        }
        wheelInterval_ *= wheelFactor_;
        if (!wheelSpinning_) wheelLight_ = std::rand() % 20;
        else {
            wheelLight_ = (wheelLight_ + 1) % 20;
            Bytes b;  // tik bij elke stap (wavWheel)
            if (wheelTick_ < 0 && readFile(dir_ + "/Wheel.wav", b)) wheelTick_ = audio_->loadBytes(b);
            if (wheelTick_ >= 0) audio_->play(wheelTick_, 0.6f);
        }
    }
}
