#include "menu.h"
#include "records.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// Origineel (Menu.exe, Delphi + Daviware-componenten):
//   - TfrmMainScreen: Vakantie Race (defVRBtn), Quick Race (defQRBtn), Opties/Speler/Einde (Data.defBtn);
//   - TfrmQuickRace: personage (imgChar = QR_<x>.bmp, imgBars = eigenschappen), etappe (imgTrack =
//     QR_TRC<n>.bmp, naam/type), Vorige/Volgende (Data.defPrev/NextYelBtn), Verder/Terug/Hoofd menu;
//   - TfrmDifficulty: Makkelijk/Normaal/Moeilijk (eigen knopplaatjes).
// Knoppen hebben per toestand een plaatje (Up/Down/Focused/Hovered/Disabled); het opschrift staat
// in het onderste lichte vlak (OnGetCaptionRect is code; hier uit het plaatje bepaald: aanname).
// Teksten: MenuCaps.ini (opschriften), menu.ini [MENUSTRINGS], static.ini (personages/etappes).
// AANNAMES: Vakantie Race, Opties en Speler zijn nog niet gebouwd (uitgeschakeld); lettergrootte
// in pt × 96/72 px; kleur/lettertype van MenuCaps [DEFAULT] (Font=1 → Impact, kleur 0x0E2862 BGR).

namespace {
Archive gNoArchive;  // updateDynamic wil een archief; voor eigen textures niet nodig

bool decodeBmp(const Bytes& b, Image& img) {
    SDL_RWops* rw = SDL_RWFromConstMem(b.data(), (int)b.size());
    SDL_Surface* s = rw ? SDL_LoadBMP_RW(rw, 1) : nullptr;
    if (!s) return false;
    SDL_Surface* c = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ABGR8888, 0);  // bytes R,G,B,A
    SDL_FreeSurface(s);
    if (!c) return false;
    img.w = c->w; img.h = c->h;
    img.rgba.resize((size_t)c->w * c->h * 4);
    for (int y = 0; y < c->h; y++)
        std::memcpy(&img.rgba[(size_t)y * c->w * 4], (uint8_t*)c->pixels + (size_t)y * c->pitch, (size_t)c->w * 4);
    SDL_FreeSurface(c);
    // (255,0,127) = doorzichtig (sleutelkleur, net als de speltextures; bv. portretten, positiekader)
    for (size_t i = 0; i + 3 < img.rgba.size(); i += 4) {
        bool key = img.rgba[i] > 245 && img.rgba[i + 1] < 12 && img.rgba[i + 2] > 110 && img.rgba[i + 2] < 145;
        img.rgba[i + 3] = key ? 0 : 255;
    }
    return true;
}

// Opschriftvlak: de onderste aaneengesloten band rijen waarin het grootste deel licht is.
void captionRect(const Image& img, int& x, int& y, int& w, int& h) {
    auto light = [&](int px, int py) {
        const uint8_t* p = &img.rgba[((size_t)py * img.w + px) * 4];
        return p[0] > 225 && p[1] > 215 && p[2] > 160;
    };
    int bottom = -1, top = -1, minx = img.w, maxx = 0;
    int stopRow = img.h > 40 ? img.h * 55 / 100 : 0;  // opschrift staat onderin (grote knoppen: onderste 45 %)
    for (int py = img.h - 1; py >= stopRow; py--) {
        int n = 0, l = img.w, r = 0;
        for (int px = 0; px < img.w; px++) if (light(px, py)) { n++; l = std::min(l, px); r = std::max(r, px); }
        bool band = n > img.w * (img.h > 40 ? 0.7f : 0.45f);  // grote knoppen: bijna hele rij licht
        if (band) {
            if (bottom < 0) bottom = py;
            top = py; minx = std::min(minx, l); maxx = std::max(maxx, r);
        } else if (bottom >= 0 && bottom - top > 3) {
            break;
        } else if (bottom >= 0) {
            bottom = top = -1; minx = img.w; maxx = 0;
        }
    }
    if (bottom < 0) { x = 0; y = 0; w = img.w; h = img.h; return; }
    x = minx; y = top; w = maxx - minx + 1; h = bottom - top + 1;
}

const uint8_t kBrown[3] = {0x62, 0x28, 0x0E};   // MenuCaps [DEFAULT] FontColor 0x000E2862 (BGR)
const uint8_t kWhite[3] = {255, 255, 255};
const uint8_t kGrey[3] = {0x63, 0x61, 0x4B};    // DisabledFontColor 0x004B6163

enum Action { None, GoQuickRace, GoVacRace, GoOptions, GoPlayer, Quit, CharPrev, CharNext, TrackPrev, TrackNext,
              QrOk, QrBack, ToMain, DiffEasy, DiffNormal, DiffHard, DiffBack,
              OptOk = 60, OptCancel, OptCtl0, OptCtl1, OptCtl2, OptCtl3, OptQ0, OptQ1, OptQ2, Opt3d, OptStartInfo,
              OptMusic, OptFx, OptVoice, OptControls, OptVideoAdv, OptTouch, OptStick, SiOk = 80, SiCancel, SiCheck, EasterEgg = 90, KsOk, KsCancel, KsDefault, KsSlot0 = 40, HelpBtn = 99 };
}  // namespace

bool Menu::load(const std::string& dataDir, Renderer& r, Audio& audio, std::string& err) {
    dir_ = dataDir + "/MenuData";
    audio_ = &audio;
    Bytes exe;
    if (!readFile(dir_ + "/Menu.exe", exe)) { err = "MenuData/Menu.exe niet gevonden"; return false; }
    if (!loadDfmForms(exe, forms_, err)) return false;
    const DfmComp* data = forms_.count("TDATA") ? &forms_["TDATA"] : nullptr;
    if (!data) { err = "TDATA ontbreekt"; return false; }
    for (int f = 0; f < 2; f++) {
        const DfmComp* c = data->find(f == 0 ? "MenuFont1" : "MenuFont2");
        const Bytes* b = c ? c->bin("Data") : nullptr;
        if (!b) { err = "menulettertype ontbreekt"; return false; }
        size_t start = 0;  // TrueType begint met 00 01 00 00 (er staat een korte kop voor)
        for (size_t i = 0; i + 4 <= std::min<size_t>(b->size(), 32); i++)
            if ((*b)[i] == 0 && (*b)[i + 1] == 1 && (*b)[i + 2] == 0 && (*b)[i + 3] == 0) { start = i; break; }
        if (!fonts_[f].ttf.load(Bytes(b->begin() + start, b->end()))) { err = "TrueType niet gelezen"; return false; }
    }
    menuIni_.load(dir_ + "/menu.ini");
    staticIni_.load(dir_ + "/static.ini");
    caps_.load(dir_ + "/MenuCaps.ini");
    if (const DfmComp* c = data->find("wavBtnDown"))
        if (const Bytes* b = c->bin("WavFileData"); b && b->size() > 8)
            clickSample_ = audio.loadBytes(Bytes(b->begin() + 4, b->end()));
    Bytes mus;
    if (readFile(dir_ + "/menumsc.wav", mus)) musicSample_ = audio.loadBytes(mus);
    numTracks_ = std::max(1, std::atoi(staticIni_.get("general", "trackcount", "6").c_str()));
    difficulty_ = std::clamp(std::atoi(staticIni_.get("defaultsettings", "difficulty", "1").c_str()), 0, 2);
    r_ = &r;
    buildScreen(Main);
    // geen stem bij het opstarten: het hoofdmenu (TfrmMainScreen.FormShow) speelt niets af; [WAVS] 0 SJAINTRO is
    // Jacques' welkom in de garage
    {   // effen wit (vlakken, pop-up-achtergrond)
        Image img; img.w = img.h = 1; img.rgba = {255, 255, 255, 255};
        white_.id = r.uploadImage(img); white_.w = white_.h = 1;
    }
    loadSaves();
    applyVolumes();
    // eerste start (nog geen spelers): pop-up "Nieuwe speler" (origineel na het introfilmpje)
    {
        bool any = false;
        for (auto& v : saves_) any = any || v.used;
        if (!any) { firstStart_ = true; slot_ = 0; nameEdit_ = "Speler 1"; buildScreen(PlayerName); }
    }
    // helpbestand staat in de hoofdmap van de cd (naast data/); op Android in data/
    for (const char* p : {"/VRACER.HLP", "/vracer.hlp", "/../VRACER.HLP", "/../vracer.hlp"})
        if (loadWinHelp(dataDir + p, help_)) break;
    if (const char* sc = std::getenv("VR_MENU_SCREEN")) {  // test: op een scherm beginnen (1 Quick Race, 2 moeilijkheid)
        buildScreen((Screen)std::atoi(sc));
        if (const char* c = std::getenv("VR_MENU_CHAR")) char_ = std::atoi(c);
        if (const char* t = std::getenv("VR_MENU_TRACK")) track_ = std::atoi(t);
        if (std::getenv("VR_MENU_FOCUS")) showFocus_ = true;
    }
    return true;
}

Menu::Tex Menu::bmp(const std::string& name) {
    std::string key = lower(name);
    auto it = bmps_.find(key);
    if (it != bmps_.end()) return it->second;
    Tex t;
    Bytes b; Image img;
    if (readFile(dir_ + "/" + name + ".bmp", b) && decodeBmp(b, img)) {
        t.id = r_->uploadImage(img); t.w = img.w; t.h = img.h;
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "menuplaatje niet gevonden: %s\n", name.c_str());
    }
    bmps_[key] = t;
    return t;
}

const Menu::ButtonDef* Menu::def(const std::string& key) {
    auto it = defs_.find(key);
    if (it != defs_.end()) return &it->second;
    // "Data.defBtn" → formulier TDATA; anders het formulier zelf ("TFRMMAINSCREEN.defQRBtn")
    size_t dot = key.find('.');
    std::string form = key.substr(0, dot), comp = key.substr(dot + 1);
    if (lower(form) == "data") form = "TDATA";
    const DfmComp* c = forms_.count(form) ? forms_[form].find(comp) : nullptr;
    ButtonDef d;
    if (c) {
        const char* states[5] = {"UpLink.DIB", "DownLink.DIB", "FocusedLink.DIB", "HoveredLink.DIB", "DisabledLink.DIB"};
        Tex* dst[5] = {&d.up, &d.down, &d.focused, &d.hovered, &d.disabled};
        for (int s = 0; s < 5; s++) {
            const Bytes* b = c->bin(states[s]);
            Image img;
            if (!b || !decodeBmp(*b, img)) continue;
            dst[s]->id = r_->uploadImage(img); dst[s]->w = img.w; dst[s]->h = img.h;
            if (s == 0) captionRect(img, d.capX, d.capY, d.capW, d.capH);
        }
    }
    return &(defs_[key] = d);
}

std::string Menu::caption(const std::string& form, const std::string& comp, const std::string& def) const {
    std::string v = caps_.get(form, lower(comp) + ".caption");
    return v.empty() ? def : v;
}

void Menu::addButton(const DfmComp& form, const std::string& name, const std::string& cap, int action, bool enabled) {
    const DfmComp* c = form.find(name);
    if (!c) return;
    Button b;
    b.name = name; b.caption = cap; b.action = action; b.enabled = enabled;
    b.x = c->num("Left"); b.y = c->num("Top"); b.w = c->num("Width", 80); b.h = c->num("Height", 60);
    std::string d = c->str("Definition");
    if (!d.empty()) {
        std::string fk = form.cls;  // resourcenaam = klassenaam in hoofdletters (TFRMMAINSCREEN)
        for (auto& ch : fk) ch = (char)toupper((unsigned char)ch);
        b.def = def(d.find('.') == std::string::npos ? fk + "." + d : d);
    }
    buttons_.push_back(b);
}

void Menu::buildScreen(Screen s) {
    screen_ = s;
    buttons_.clear();
    pressed_ = hover_ = -1;
    // Help-knop uit het basisformulier TGameMenuScreen (alle schermen; de naam-pop-up heeft een eigen, niet gemaakt)
    auto addHelp = [&]() {
        if (s == PlayerName || s == StartInfo || s == KeySettings || s == TrackIntro) return;  // TrackIntro: btnHelp onzichtbaar  // pop-ups: eigen (niet gemaakte) helpknop
        addButton(forms_["TGAMEMENUSCREEN"], "btnHelp", caps_.get("tgamemenuscreen", "btnhelp.caption", "Help"), HelpBtn);
        if (!buttons_.empty() && buttons_.back().action == HelpBtn) buttons_.back().tabStop = false;
    };
    if (isVac(s)) { buildVac(s); addHelp(); if (focus_ >= (int)buttons_.size()) focus_ = 0; return; }
    SDL_StopTextInput();
    if (s == Main) {
        const DfmComp& f = forms_["TFRMMAINSCREEN"];
        const std::string fc = "tfrmmainscreen";
        addButton(f, "btnVacRace", caption(fc, "btnVacRace", "Vakantie Race"), GoVacRace);
        addButton(f, "btnQuickRace", caption(fc, "btnQuickRace", "Quick Race"), GoQuickRace);
        addButton(f, "btnOptions", caption(fc, "btnOptions", "Opties"), GoOptions);
        addButton(f, "btnPlayer", caption(fc, "btnPlayer", "Speler"), GoPlayer);
        addButton(f, "btnExit", caption(fc, "btnExit", "Einde"), Quit);
        // paasei: onzichtbaar TImage imgCar (754,27 10×11, OnClick imgCarClick 0x485b94)
        addButton(f, "imgCar", "", EasterEgg);
        if (!buttons_.empty() && buttons_.back().action == EasterEgg) { buttons_.back().kind = 3; buttons_.back().tabStop = false; }
        focus_ = 0;
    } else if (s == QuickRace) {
        const DfmComp& f = forms_["TFRMQUICKRACE"];
        const std::string fc = "tfrmquickrace";
        addButton(f, "btnOk", caption(fc, "btnOk", "Verder"), QrOk);
        addButton(f, "btnPrevChar", caption(fc, "btnPrevChar", "Vorige"), CharPrev);
        addButton(f, "btnNextChar", caption(fc, "btnNextChar", "Volgende"), CharNext);
        addButton(f, "btnPrevTrack", caption(fc, "btnPrevTrack", "Vorige"), TrackPrev);
        addButton(f, "btnNextTrack", caption(fc, "btnNextTrack", "Volgende"), TrackNext);
        addButton(f, "btnMain", caption(fc, "btnMain", "Hoofd menu"), ToMain);
        addButton(f, "btnCancel", caption(fc, "btnCancel", "Terug"), QrBack);
        focus_ = 0;
    } else if (s == StartInfo) {
        // TfrmStartInfo: btnOk 262,525 / btnCancel 93,525 (83×28), chkStartInfo 52,478 — t.o.v. de pop-up (172,20)
        const int px = 172, py = 20;
        auto add = [&](const std::string& d, int x, int y, int w, int h, const std::string& cap, int act, int kind, bool checked) {
            Button b; b.caption = cap; b.x = px + x; b.y = py + y; b.w = w; b.h = h; b.def = def(d); b.action = act;
            b.kind = kind; b.checked = checked; buttons_.push_back(b);
        };
        add("Data.defSmallBtn", 262, 525, 83, 28, caption("tfrmstartinfo", "btnOk", "Verder"), SiOk, 0, false);
        add("Data.defSmallBtn", 93, 525, 83, 28, caption("tfrmstartinfo", "btnCancel", "Terug"), SiCancel, 0, false);
        add("Data.defCheckBox", 52, 478, 270, 19, "", SiCheck, 1, gSettings.startInfo);
        focus_ = 0;
    } else if (s == KeySettings) {
        // TfrmKeySettings (pop-up 456×559 op 172,20, achtergrond POP_KEYS met de labels): toetsvakjes defKey 68×45,
        // Standaard 336,455, OK 235,525, Annuleer 135,525. Camera en terugzetten (eigen) naast Gas, achteruitkijken
        // (eigen) onder het onderste paneel, links naast Standaard.
        const int px = 172, py = 20;
        auto add = [&](const std::string& d, int x, int y, int w, int h, const std::string& cap, int act) {
            Button b; b.caption = cap; b.x = px + x; b.y = py + y; b.w = w; b.h = h; b.def = def(d); b.action = act;
            buttons_.push_back(b);
        };
        const int pos[Settings::CtlCount][2] = {{194, 116}, {126, 166}, {194, 166}, {262, 166}, {65, 294}, {65, 344},
                                                {65, 394}, {126, 116}, {262, 116}, {65, 458}};  // laatste: onder het paneel
        for (int c = 0; c < Settings::CtlCount; c++) add("TFRMKEYSETTINGS.defKey", pos[c][0], pos[c][1], 68, 45, "", KsSlot0 + c);
        add("Data.defSmallBtn", 336, 455, 83, 28, caption("tfrmkeysettings", "btnDefaults", "Standaard"), KsDefault);
        add("Data.defSmallBtn", 235, 525, 83, 28, caption("tfrmkeysettings", "btnOk", "OK"), KsOk);
        add("Data.defSmallBtn", 135, 525, 83, 28, caption("tfrmkeysettings", "btnCancel", "Annuleer"), KsCancel);
        focus_ = 0;
    } else if (s == Options) {
        // TfrmOptions: knoppen/rondjes/schuiven; ingesloten panelen besturing (200,177) en weergave (357,177)
        const DfmComp& f = forms_["TFRMOPTIONS"];
        const std::string fc = "tfrmoptions";
        addButton(f, "btnOk", caption(fc, "btnOk", "OK"), OptOk);
        auto add = [&](const std::string& d, int x, int y, int w, int h, const std::string& cap, int act, bool en, int kind,
                       bool checked = false, int value = 0) {
            Button b;
            b.caption = cap; b.x = x; b.y = y; b.w = w; b.h = h; b.def = def(d); b.action = act; b.enabled = en;
            b.kind = kind; b.checked = checked; b.value = value;
            buttons_.push_back(b);
        };
        // rondje 15×15; aanklikbaar tot en met het label ernaast (lblKeyboard e.d. hebben OnClick)
        // Android: Gamepad (aanraakknoppen automatisch) of Touch controls (aanraakknoppen altijd) in plaats van
        // Joystick; Keyboard en Stuur grijs (toetsenbord/gamepad werken altijd allebei, een stuur meldt zich als gamepad).
        for (int k = 0; k < 4; k++) {
            bool on = k == 1 ? !gSettings.touchAlways : k == 2 ? gSettings.touchAlways : false;
            add("Data.defRadio", 208, 306 + 25 * k, 104, 17, "", OptCtl0 + k, k == 1 || k == 2, 1, on);
        }
        add("Data.defSmallBtn", 218, 438, 83, 28, caption(fc, "btnControls", "Instellen"), OptControls, true, 0);
        // "3D kaart" (altijd 3D met OpenGL ES) is vervangen door "Beeld 4:3": race in de originele beeldverhouding
        add("Data.defCheckBox", 365, 305, 104, 19, "", Opt3d, true, 1, gSettings.aspect43);
        for (int k = 0; k < 3; k++) add("Data.defRadio", 365, 331 + 25 * k, 104, 17, "", OptQ0 + k, true, 1, gSettings.quality == k);
        add("Data.defSmallBtn", 373, 441, 83, 28, caption(fc, "btnVideoAdvanced", "Gevorderd"), OptVideoAdv, false, 0);
        add("Data.defSlider", 526, 244, 94, 17, "", OptMusic, true, 2, false, gSettings.music);
        add("Data.defSlider", 526, 338, 94, 17, "", OptFx, true, 2, false, gSettings.fx);
        add("Data.defSlider", 526, 432, 94, 17, "", OptVoice, true, 2, false, gSettings.voices);
        add("Data.defCheckBox", 273, 501, 300, 19, "", OptStartInfo, true, 1, gSettings.startInfo);
        addButton(f, "btnCancel", caption(fc, "btnCancel", "Annuleer"), OptCancel);
        // eigen: gevoeligheid van de analoge stick (origineel: schuif in TfrmJoystickSettings); alleen bij Gamepad.
        // Achteraan in de lijst zodat de vaste focusnummers (Instellen = 5) gelijk blijven.
        if (!gSettings.touchAlways)
            add("Data.defSlider", 213, 415, 94, 17, "", OptStick, true, 2, false, gSettings.stickSens);
        focus_ = 0;
    } else {
        const DfmComp& f = forms_["TFRMDIFFICULTY"];
        const std::string fc = "tfrmdifficulty";
        addButton(f, "btnEasy", caption(fc, "btnEasy", "Makkelijk"), DiffEasy);
        addButton(f, "btnMedium", caption(fc, "btnMedium", "Normaal"), DiffNormal);
        addButton(f, "btnDifficult", caption(fc, "btnDifficult", "Moeilijk"), DiffHard);
        addButton(f, "btnMain", caption(fc, "btnMain", "Hoofd menu"), ToMain);
        addButton(f, "btnCancel", caption(fc, "btnCancel", "Terug"), DiffBack);
        focus_ = std::clamp(difficulty_, 0, 2);
    }
    addHelp();
    if (focus_ >= (int)buttons_.size()) focus_ = 0;
}

// ---------------------------------------------------------------- tekenen

void Menu::quad(const Tex& t, float x, float y, float w, float h, const float tint[4]) {
    if (!t.id) return;
    auto V = [&](float px, float py, float u, float v) {
        DrawVert d{ox_ + px * scale_, oy_ + py * scale_, 0, u, v};
        return d;
    };
    std::vector<DrawVert> v = {V(x, y, 0, 0), V(x + w, y, 1, 0), V(x + w, y + h, 1, 1),
                               V(x, y, 0, 0), V(x + w, y + h, 1, 1), V(x, y + h, 0, 1)};
    r_->updateDynamic(quad_, gNoArchive, "", v);
    quad_.tex = t.id;
    r_->drawHud({quad_}, Mat4::screen((float)w_, (float)h_), tint);
}

float Menu::textWidth(int font, float px, const std::string& s) {
    int key = std::max(6, (int)std::lround(px * scale_));
    auto& f = fonts_[font];
    if (!f.sizes.count(key)) {
        auto at = f.ttf.build((float)key);
        GLuint t = r_->uploadImage(at.img);
        f.sizes[key] = {std::move(at), t};
    }
    const auto& at = f.sizes[key].first;
    float wsum = 0;
    for (unsigned char c : s) { auto it = at.glyphs.find(c); if (it != at.glyphs.end()) wsum += it->second.advance; }
    return wsum / scale_;
}

std::vector<std::string> Menu::wrap(int font, float px, const std::string& s, float w) {
    std::vector<std::string> lines;
    std::string cur, word;
    auto flush = [&]() {
        std::string tryLine = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && textWidth(font, px, tryLine) > w) { lines.push_back(cur); cur = word; }
        else cur = tryLine;
        word.clear();
    };
    for (char c : s) { if (c == ' ') flush(); else word += c; }
    flush();
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

float Menu::lineHeight(int font, float px) {
    textWidth(font, px, "");
    int key = std::max(6, (int)std::lround(px * scale_));
    return fonts_[font].sizes[key].first.lineHeight / scale_;
}

void Menu::text(int font, float px, const uint8_t rgb[3], const std::string& s, float x, float y, float w, float h,
                int align, bool wrap) {
    if (s.empty()) return;
    textWidth(font, px, "");  // atlas zeker aanmaken
    int key = std::max(6, (int)std::lround(px * scale_));
    const auto& entry = fonts_[font].sizes[key];
    const auto& at = entry.first;
    // regels maken (woordomloop binnen de breedte)
    std::vector<std::string> lines = wrap ? this->wrap(font, px, s, w) : std::vector<std::string>{s};
    float lh = at.lineHeight / scale_;
    float total = lh * lines.size();
    float ty = wrap ? y : y + (h - total) / 2;  // enkele regel: verticaal gecentreerd
    std::vector<DrawVert> v;
    uint8_t col[4] = {rgb[0], rgb[1], rgb[2], 255};
    for (auto& line : lines) {
        float lw = textWidth(font, px, line);
        float tx = align == 1 ? x + (w - lw) / 2 : x;
        float pen = (ox_ + tx * scale_), base = oy_ + (ty * scale_) + at.ascent;
        pen = std::round(pen); base = std::round(base);
        for (unsigned char c : line) {
            auto it = at.glyphs.find(c);
            if (it == at.glyphs.end()) continue;
            const auto& g = it->second;
            if (g.w > 0) {
                float x0 = pen + g.xoff, y0 = base + g.yoff, x1 = x0 + g.w, y1 = y0 + g.h;
                float u0 = (float)g.x / at.img.w, v0 = (float)g.y / at.img.h;
                float u1 = (float)(g.x + g.w) / at.img.w, v1 = (float)(g.y + g.h) / at.img.h;
                DrawVert a{x0, y0, 0, u0, v0, col[0], col[1], col[2], col[3]}, b{x1, y0, 0, u1, v0, col[0], col[1], col[2], col[3]},
                         c2{x1, y1, 0, u1, v1, col[0], col[1], col[2], col[3]}, d{x0, y1, 0, u0, v1, col[0], col[1], col[2], col[3]};
                for (auto* p : {&a, &b, &c2, &a, &c2, &d}) v.push_back(*p);
            }
            pen += g.advance;
        }
        ty += lh;
    }
    if (v.empty()) return;
    r_->updateDynamic(text_, gNoArchive, "", v);
    text_.tex = entry.second;
    const float white[4] = {1, 1, 1, 1};
    r_->drawHud({text_}, Mat4::screen((float)w_, (float)h_), white);
}

void Menu::draw() {
    const float white[4] = {1, 1, 1, 1};
    const char* bg = screen_ == Main ? "MAINSCRE" : screen_ == QuickRace ? "QUICKRAC" : screen_ == Options ? "OPTIONS" : "DIFFICUL";
    if (isVac(screen_)) drawVac();
    else if (screen_ == StartInfo) {
        // pop-up op zwart; in de vakjes de knoppen die in deze versie werken (gamepad of toetsenbord)
        const int px = 172, py = 20;
        quad(bmp("POP_STRT"), px, py, 456, 559, white);
        bool pad = false;
        for (int j = 0; j < SDL_NumJoysticks(); j++) pad = pad || SDL_IsGameController(j);
        // lblSetGas 202,124 · Left 134,174 · Brake 203,174 · Right 271,174 · Turbo 72,302 · Handrem 72,353 · Toeter 72,402
        // (volgorde Settings::Ctl); tekst = de huidige knoptoewijzing
        const int ls[7][2] = {{202, 124}, {134, 174}, {203, 174}, {271, 174}, {72, 302}, {72, 353}, {72, 402}};
        for (int c = 0; c < 7; c++)
            text(0, 12 * 96 / 72.f, kBrown, pad ? padLabel(gSettings.pads[c]) : keyLabel(gSettings.keys[c]),
                 px + ls[c][0], py + ls[c][1], 55, 22, 1, false);
    } else if (screen_ == KeySettings) {  // boven het (gedimde) optiescherm
        const float dimc[4] = {0.45f, 0.45f, 0.45f, 1};
        quad(bmp("OPTIONS"), 0, 0, 800, 600, dimc);
        quad(bmp("POP_KEYS"), 172, 20, 456, 559, white);
        // labels voor de eigen vakjes, in de stijl van het "Gas"-label (grijze rand, geel vlak, witte tekst)
        const float rim[4] = {0.62f, 0.62f, 0.66f, 1}, fill[4] = {1.f, 0.85f, 0.f, 1};
        const uint8_t edge[3] = {120, 60, 10}, wit[3] = {255, 255, 255};
        struct P { int x; const char* t; };
        {   // label achteruitkijken: geel strookje (paneelkleur 255,222,0) met een balk zoals Turbo/Handrem/Toeter
            const float panel[4] = {1.f, 222 / 255.f, 0.f, 1};
            quad(white_, 172.f + 60, 20.f + 455, 270, 51, panel);
            float x = 172.f + 145, y = 20.f + 470, w = 180;
            quad(white_, x, y, w, 22, rim);
            quad(white_, x + 2, y + 2, w - 4, 18, fill);
            text(0, 10 * 96 / 72.f, edge, "Achteruitkijken", x + 11.5f, y + 2.5f, w - 10, 18, 0, false);
            text(0, 10 * 96 / 72.f, wit, "Achteruitkijken", x + 10, y + 1, w - 10, 18, 0, false);
        }
        for (P l : {P{128, "Camera"}, P{268, "Reset"}}) {  // tussen de rand van het paneel en het Gas-label
            float x = 172.f + l.x, y = 20.f + 88, w = 60;
            quad(white_, x, y, w, 22, rim);
            quad(white_, x + 2, y + 2, w - 4, 18, fill);
            text(0, 10 * 96 / 72.f, edge, l.t, x + 1.5f, y + 2.5f, w, 18, 1, false);
            text(0, 10 * 96 / 72.f, wit, l.t, x, y + 1, w, 18, 1, false);
        }
    } else quad(bmp(bg), 0, 0, 800, 600, white);
    if (isVac(screen_)) {
    } else if (screen_ == Options) {
        // gekozen besturing en weergave als plaatje bovenin het paneel; luidspreker met symbool als het geluid aan staat
        const char* ctl[4] = {"imgKeyboard", "imgJoypad", "imgJoystick", "imgWheel"};
        const char* vid[3] = {"imgVideoLow", "imgVideoMedium", "imgVideoHigh"};
        Tex c = formTex("TFRMOPTIONS", ctl[gSettings.control], "LinkedDIB.DIB");
        quad(c, 200, 177, (float)c.w, (float)c.h, white);
        Tex v = formTex("TFRMOPTIONS", vid[gSettings.quality], "LinkedDIB.DIB");
        quad(v, 357, 177, (float)v.w, (float)v.h, white);
        if (gSettings.music > 0) { Tex t = bmp("OPT_MUZ1"); quad(t, 569, 177, (float)t.w, (float)t.h, white); }
        if (gSettings.fx > 0) { Tex t = bmp("OPT_SFX1"); quad(t, 569, 270, (float)t.w, (float)t.h, white); }
        if (gSettings.voices > 0) { Tex t = bmp("OPT_STE1"); quad(t, 569, 364, (float)t.w, (float)t.h, white); }
        // Joystick-label (in OPTIONS.bmp) overschilderen met "Touch controls": rij-oranje 255,165,0, room 255,255,204
        // met donkerbruine rand zoals de andere labels; Keyboard en Stuur vervaagd (niet te kiezen)
        {
            const float orange[4] = {1.f, 165 / 255.f, 0.f, 1.f}, fade[4] = {1.f, 165 / 255.f, 0.f, 0.62f};
            quad(white_, 226, 354, 87, 18, orange);
            const uint8_t edge[3] = {120, 60, 10}, cream[3] = {255, 255, 204};
            text(0, 10 * 96 / 72.f, edge, "Touch controls", 230.5f, 355.f, 84, 18, 0, false);  // schaduw
            text(0, 10 * 96 / 72.f, cream, "Touch controls", 229, 353.5f, 84, 18, 0, false);
            quad(white_, 226, 304, 87, 18, fade);  // Keyboard
            quad(white_, 226, 379, 87, 18, fade);  // Stuur
            // label boven de stickschuif
            if (!gSettings.touchAlways) {
                text(0, 9 * 96 / 72.f, edge, "Stick gevoeligheid", 211.5f, 400.5f, 98, 14, 1, false);
                text(0, 9 * 96 / 72.f, cream, "Stick gevoeligheid", 210, 399.f, 98, 14, 1, false);
            }
            // "3D kaart" → "Beeld 4:3" (zelfde stijl)
            quad(white_, 383, 304, 87, 18, orange);
            text(0, 10 * 96 / 72.f, edge, "Beeld 4:3", 387.5f, 305.f, 84, 18, 0, false);
            text(0, 10 * 96 / 72.f, cream, "Beeld 4:3", 386, 303.5f, 84, 18, 0, false);
        }
    } else if (screen_ == Main) {
        std::string t = menuIni_.get("menustrings", "9", "Welkom %s!");
        size_t p = t.find("%s");
        if (p != std::string::npos)  // origineel: naam van de huidige speler (TfrmMainScreen.FormShow)
            t = t.substr(0, p) + (slot_ >= 0 && saves_[slot_].used ? saves_[slot_].name : "racer") + t.substr(p + 2);
        text(0, 14 * 96 / 72.f, kBrown, t, 170, 434, 390, 33, 0, false);
        text(0, 12 * 96 / 72.f, kBrown, menuIni_.get("menustrings", "10"), 170, 474, 390, 65, 0, true);
    } else if (screen_ == QuickRace) {
        std::string cs = "char" + std::to_string(char_);
        // ware grootte (215×161 = het vak in de achtergrond); opgerekt naar de formuliermaat liep het
        // plaatje over de presentator heen
        Tex ch = bmp(staticIni_.get(cs, "qrbmp", "qr_joh"));
        quad(ch, 419, 125, (float)ch.w, (float)ch.h, white);
        // eigenschappen: 1 bolletje per punt (static.ini speed/accell/handling/brakes 1..5) op een rij van 12,
        // zoals het origineel (schermafdrukken: Sjonnie en Anita 5/1/2/1, Smaksie 3/4/3/3)
        Tex dot = bmp(menuIni_.get("bitmaps", "0", "l_blue"));
        const char* keys[4] = {"speed", "accell", "handling", "brakes"};
        for (int row = 0; row < 4; row++) {
            int n = std::clamp(std::atoi(staticIni_.get(cs, keys[row], "0").c_str()), 0, 12);
            for (int i = 0; i < n; i++) quad(dot, 268 + i * 12.9f, 175 + row * 27.8f, 7, 7, white);
        }
        std::string ts = "track" + std::to_string(track_);
        Tex tr = bmp("QR_TRC" + std::to_string(track_));
        quad(tr, 419, 351, (float)tr.w, (float)tr.h, white);
        {   // etappenaam: 18 pt, kleiner als hij niet in het vak past
            std::string nm = staticIni_.get(ts, "name");
            float pt = 18;
            while (pt > 10 && textWidth(0, pt * 96 / 72.f, nm) > 182) pt -= 1;
            text(0, pt * 96 / 72.f, kBrown, nm, 168, 360, 190, 29, 0, false);
        }
        text(0, 12 * 96 / 72.f, kBrown, staticIni_.get(ts, "type"), 272, 405, 90, 20, 0, false);
        // kwalificatie: plaats die nodig is (static.ini QUALIFYPOSITION per moeilijkheid, menu.ini 1e/2e/…)
        auto q = splitCsv(staticIni_.get(ts, "qualifyposition"));
        if (!q.empty()) {
            std::string pos = std::to_string(std::atoi(q[std::min<size_t>(difficulty_, q.size() - 1)].c_str()) + 1);  // vanaf 0
            text(0, 12 * 96 / 72.f, kBrown, menuIni_.get("ordinalnumbers", pos, pos), 272, 431, 90, 20, 0, false);
        }
        {   // record (TFRMQUICKRACE lblTime 272,457 en lblRecName 272,480; records.h)
            int ri = std::atoi(staticIni_.get(ts, "indexingame", std::to_string(track_)).c_str());
            if (ri >= 0 && ri < Records::kTracks && gRecords.hsTime[ri] > 0) {
                text(0, 12 * 96 / 72.f, kBrown, fmtTime(gRecords.hsTime[ri]), 272, 457, 90, 20, 0, false);
                text(0, 12 * 96 / 72.f, kBrown, gRecords.hsName[ri], 272, 480, 90, 20, 0, false);
            }
        }
    } else if (screen_ == Difficulty) {
        text(0, 14 * 96 / 72.f, kBrown, caps_.get("tfrmdifficulty", "lbltitle.caption"), 170, 434, 420, 33, 0, false);
        int msg = 12;  // TfrmDifficulty.FormShow: Quick Race (spelsoort 1) = tekst 12, Vakantie Race = 11
        text(0, 12 * 96 / 72.f, kBrown, menuIni_.get("menustrings", std::to_string(msg)), 170, 470, 420, 80, 0, true);
    }
    // knoppen
    for (int i = 0; i < (int)buttons_.size(); i++) {
        const Button& b = buttons_[i];
        if (b.kind == 3) continue;  // onzichtbaar klikvlak
        Tex t;
        if (b.def) {
            t = b.def->up;
            if (!b.enabled && b.def->disabled.id) t = b.def->disabled;
            else if (b.enabled && i == pressed_ && b.def->down.id) t = b.def->down;
            else if (b.enabled && showFocus_ && i == focus_ && b.def->focused.id) t = b.def->focused;
            else if (b.enabled && i == hover_ && b.def->hovered.id) t = b.def->hovered;
        }
        float dim[4] = {0.55f, 0.55f, 0.55f, 1};
        bool greyed = !b.enabled && !(b.def && b.def->disabled.id);
        if (b.kind != 0 && b.def) {  // rondje/vinkje/schuif: plaatje op ware grootte, focus als licht vlak
            if (showFocus_ && i == focus_) {  // groen kader (zoals de Focused-gloed van de knoppen)
                const float g[4] = {0.35f, 1.f, 0.35f, 0.95f};
                float x0 = b.x - 4.f, y0 = b.y - 4.f, w0 = b.w + 8.f, h0 = b.h + 8.f;
                quad(white_, x0, y0, w0, 2, g); quad(white_, x0, y0 + h0 - 2, w0, 2, g);
                quad(white_, x0, y0, 2, h0, g); quad(white_, x0 + w0 - 2, y0, 2, h0, g);
            }
            const float half[4] = {0.5f, 0.5f, 0.5f, 0.6f};  // uitgeschakeld: duidelijk grijs
            if (b.kind == 1) {
                Tex t2 = b.checked && b.def->down.id ? b.def->down : b.def->up;
                quad(t2, (float)b.x, (float)b.y, (float)t2.w, (float)t2.h, b.enabled ? white : half);
            } else {
                Tex back = formTex("TFRMOPTIONS", b.action == OptMusic ? "sldrMusic" : (b.action == OptFx || b.action == OptStick) ? "sldrSound" : "sldrVoice",
                                   "BackImage.Data", 4);
                if (back.id) quad(back, (float)b.x, (float)b.y, (float)b.w, (float)b.h, white);
                Tex th = b.def->up;
                float tx = b.x + (b.w - th.w) * (b.value / 100.f), ty = b.y + (b.h - th.h) / 2.f;
                quad(th, tx, ty, (float)th.w, (float)th.h, white);
            }
            continue;
        }
        if (!b.def) {  // knop zonder plaatje (spelerlijst): licht vlak, gekozen/focus groenig
            bool sel = (screen_ == Player && i < 5 && i == slot_) || (showFocus_ && i == focus_) || i == pressed_;
            float panel[4] = {1.f, 0.97f, 0.8f, 0.9f}, selc[4] = {0.8f, 1.f, 0.75f, 0.95f};
            quad(white_, (float)b.x, (float)b.y, (float)b.w, (float)b.h, sel ? selc : panel);
            text(0, 13 * 96 / 72.f, kBrown, b.caption, (float)b.x, (float)b.y + 30, (float)b.w, 30, 1, false);
            continue;
        }
        quad(t, (float)b.x, (float)b.y, (float)b.w, (float)b.h, greyed ? dim : white);
        if (!b.caption.empty() && b.def) {
            float cx = b.x + b.def->capX, cy = b.y + b.def->capY, cw = (float)b.def->capW, ch = (float)b.def->capH;
            float pt = b.w > 150 ? 16 : 11;  // MenuCaps BtnFontSize=11, grote knoppen 16
            text(0, pt * 96 / 72.f, b.enabled ? kBrown : kGrey, b.caption, cx, cy - 1, cw, ch, 1, false);
        }
    }
    if (screen_ == KeySettings) drawKeyLabels();
}

// Toetsvakjes: bovenaan de toets, onderaan de gamepadknop; wachtend vakje = "?" (knipperend)
void Menu::drawKeyLabels() {
    const uint8_t blue[3] = {20, 60, 160};
    bool blink = (SDL_GetTicks() / 300) % 2 == 0;
    for (const Button& b : buttons_) {
        if (b.action < KsSlot0 || b.action >= KsSlot0 + Settings::CtlCount) continue;
        int c = b.action - KsSlot0;
        if (c == waitSlot_) {
            if (blink) text(0, 16 * 96 / 72.f, kBrown, "?", (float)b.x, b.y + 8.f, (float)b.w, 26, 1, false);
            continue;
        }
        text(0, 9 * 96 / 72.f, kBrown, keyLabel(keysEdit_[c]), (float)b.x + 2, b.y + 6.f, b.w - 4.f, 16, 1, false);
        text(0, 10 * 96 / 72.f, blue, padLabel(padsEdit_[c]), (float)b.x + 2, b.y + 22.f, b.w - 4.f, 17, 1, false);
    }
    if (waitSlot_ >= 0)
        text(1, 9 * 96 / 72.f, kBrown, "Druk op een toets of gamepadknop (Esc/Start: annuleren)", 172 + 20, 20 + 506, 300, 18, 0, false);
}

// Wachtend vakje: eerste toets / gamepadknop / trigger wordt de nieuwe toewijzing (tenzij al in gebruik). Esc, Android-terug en Start annuleren; Start/Guide zijn niet toe te wijzen (pauze).
bool Menu::captureBinding(const SDL_Event& e) {
    if (waitSlot_ < 0) return false;
    int c = waitSlot_;
    // al in gebruik bij een andere functie: melding menu.ini 6 "De toets %s wordt reeds gebruikt!" (zoals het
    // origineel) en niets veranderen
    auto taken = [&](const std::string& name) {
        std::string t = menuIni_.get("menustrings", "6", "De toets %s wordt reeds gebruikt!");
        size_t q = t.find("%s");
        if (q != std::string::npos) t = t.substr(0, q) + name + t.substr(q + 2);
        msgTitle_ = "Het Vakantie Racer Menu zegt:"; msgText_ = t;
        waitSlot_ = -1;
    };
    auto setKey = [&](int sc) {
        for (int i = 0; i < Settings::CtlCount; i++) if (i != c && keysEdit_[i] == sc) { taken(keyLabel(sc)); return; }
        keysEdit_[c] = sc; waitSlot_ = -1;
    };
    auto setPad = [&](int p) {
        for (int i = 0; i < Settings::CtlCount; i++) if (i != c && padsEdit_[i] == p) { taken(padLabel(p)); return; }
        padsEdit_[c] = p; waitSlot_ = -1;
    };
    switch (e.type) {
        case SDL_KEYDOWN:
            if (e.key.repeat) return true;
            if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_AC_BACK) { waitSlot_ = -1; return true; }
            if (e.key.keysym.scancode == SDL_SCANCODE_UNKNOWN) return true;  // onbekende toets: blijven wachten
            setKey(e.key.keysym.scancode);
            if (clickSample_ >= 0) audio_->play(clickSample_, 0.8f);
            return true;
        case SDL_CONTROLLERBUTTONDOWN:
            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_START || e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) { waitSlot_ = -1; return true; }
            setPad(e.cbutton.button);
            if (clickSample_ >= 0) audio_->play(clickSample_, 0.8f);
            return true;
        case SDL_CONTROLLERAXISMOTION:
            if ((e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) && e.caxis.value > 20000) {
                setPad(Settings::kPadAxis + e.caxis.axis);
                if (clickSample_ >= 0) audio_->play(clickSample_, 0.8f);
            }
            return true;
        case SDL_KEYUP: case SDL_CONTROLLERBUTTONUP: case SDL_TEXTINPUT: return true;
        case SDL_MOUSEBUTTONDOWN: waitSlot_ = -1; return false;  // ergens anders tikken = annuleren, en gewoon verwerken
        default: return false;
    }
}

// ---------------------------------------------------------------- stemmen
// Alleen waar Menu.exe zelf een stem afspeelt (NOTITIES 'Stemmen in het menu'): hoofdmenu, moeilijkheid en
// Quick Race zijn in het origineel stil (keuze Lars 29-11: net als het origineel).

void Menu::say(const std::string& wav) {
    if (wav.empty() || !audio_) return;
    std::string key = lower(wav);
    int s;
    auto it = voiceSamples_.find(key);
    if (it != voiceSamples_.end()) s = it->second;
    else {
        Bytes b;
        s = readFile(dir_ + "/" + wav + ".wav", b) ? audio_->loadBytes(b) : -1;
        voiceSamples_[key] = s;
    }
    SDL_Log("stem: %s (sample %d)", wav.c_str(), s);
    if (talkVoice_ >= 0) audio_->stop(talkVoice_);
    talkVoice_ = s >= 0 ? audio_->play(s, 1.f, 1.f, false, Audio::GroupVoice) : -1;
}

// ---------------------------------------------------------------- bediening

int Menu::hit(float vx, float vy) const {
    for (int i = (int)buttons_.size() - 1; i >= 0; i--) {
        const Button& b = buttons_[i];
        if (vx >= b.x && vx < b.x + b.w && vy >= b.y && vy < b.y + b.h) return i;
    }
    return -1;
}

void Menu::moveFocus(int dx, int dy) {
    if (buttons_.empty()) return;
    const Button& c = buttons_[focus_];
    float cx = c.x + c.w / 2.f, cy = c.y + c.h / 2.f;
    int best = -1; float bestScore = 1e9f;
    for (int i = 0; i < (int)buttons_.size(); i++) {
        if (i == focus_ || !buttons_[i].enabled || !buttons_[i].tabStop) continue;
        const Button& b = buttons_[i];
        float bx = b.x + b.w / 2.f - cx, by = b.y + b.h / 2.f - cy;
        float along = bx * dx + by * dy, across = std::fabs(bx * dy - by * dx);
        if (along <= 1.f) continue;
        // liefst recht in de richting (opties: strenger, anders springt links vanaf OK naar een schuif)
        float score = along + (screen_ == Options ? 3.f : 2.f) * across;
        if (score < bestScore) { bestScore = score; best = i; }
    }
    if (best >= 0) focus_ = best;
}

bool Menu::back(MenuChoice& out) {
    (void)out;
    if (isVac(screen_)) return backVac();
    if (screen_ == QuickRace) buildScreen(Difficulty);
    // Opties: B/Esc/Android-terug bewaart de keuzes (afwijking: in het origineel = Annuleer; op een handheld ging
    // een aangevinkte optie zo ongemerkt verloren). De knop Annuleer gooit wijzigingen nog steeds weg.
    else if (screen_ == Options) { gSettings.save(); buildScreen(Main); focus_ = 2; }
    else if (screen_ == StartInfo) buildScreen(startReturn_);
    else if (screen_ == KeySettings) { waitSlot_ = -1; buildScreen(Options); focus_ = 5; }
    else if (screen_ == Difficulty) buildScreen(Main);
    return false;
}

bool Menu::activate(int i, MenuChoice& out) {
    if (i < 0 || i >= (int)buttons_.size() || !buttons_[i].enabled) return false;
    if (buttons_[i].action == EasterEgg) {
        // imgCarClick (0x485b94): Copy(naam huidige speler, 1, 18) = 'Frits' (hoofdlettergevoelig) →
        // meldingsvenster "Het Vakantie Racer Menu zegt:" / "Lang leve Michel en Hester!"; anders niets (ook geen klik)
        if (slot_ >= 0 && saves_[slot_].used && saves_[slot_].name.substr(0, 18) == "Frits") {
            msgTitle_ = "Het Vakantie Racer Menu zegt:"; msgText_ = "Lang leve Michel en Hester!";
        }
        return false;
    }
    if (clickSample_ >= 0) audio_->play(clickSample_, 0.8f);
    if (buttons_[i].action >= 100) return activateVac(buttons_[i].action, out);
    if (buttons_[i].action >= KsSlot0 && buttons_[i].action < KsSlot0 + Settings::CtlCount) {
        waitSlot_ = buttons_[i].action - KsSlot0;
        return false;
    }
    switch (buttons_[i].action) {
        // origineel (btnVacRaceClick/btnQuickRaceClick): beide eerst TfrmDifficulty; Vakantie Race met de huidige speler
        case GoVacRace:
            playerFromMain_ = false;
            if (slot_ >= 0 && saves_[slot_].used) { difficulty_ = saves_[slot_].difficulty; buildScreen(VacDifficulty); }
            else buildScreen(Player);  // nog geen speler: eerst kiezen/aanmaken (aanname)
            break;
        // Speler (TfrmMainScreen.btnPlayerClick → TfrmPlayer): huidige speler kiezen/aanmaken/verwijderen
        case GoPlayer: playerFromMain_ = true; slotBackup_ = slot_; buildScreen(Player); break;
        case GoQuickRace: buildScreen(Difficulty); break;
        case OptControls:  // Instellen → TfrmKeySettings
            std::copy(gSettings.keys, gSettings.keys + Settings::CtlCount, keysEdit_);
            std::copy(gSettings.pads, gSettings.pads + Settings::CtlCount, padsEdit_);
            waitSlot_ = -1; buildScreen(KeySettings); break;
        case KsDefault: Settings::defaultControls(keysEdit_, padsEdit_); waitSlot_ = -1; break;
        case KsOk:  // meteen opslaan (ook als Opties daarna met Annuleer sluit)
            std::copy(keysEdit_, keysEdit_ + Settings::CtlCount, gSettings.keys);
            std::copy(padsEdit_, padsEdit_ + Settings::CtlCount, gSettings.pads);
            std::copy(keysEdit_, keysEdit_ + Settings::CtlCount, optBackup_.keys);
            std::copy(padsEdit_, padsEdit_ + Settings::CtlCount, optBackup_.pads);
            gSettings.save();
            buildScreen(Options); focus_ = 5; break;
        case KsCancel: waitSlot_ = -1; buildScreen(Options); focus_ = 5; break;
        case Quit: out.quit = true; return true;
        case CharPrev: char_ = (char_ + numChars_ - 1) % numChars_; break;
        case CharNext: char_ = (char_ + 1) % numChars_; break;
        case TrackPrev: track_ = (track_ + numTracks_ - 1) % numTracks_; break;
        case TrackNext: track_ = (track_ + 1) % numTracks_; break;
        case QrBack: buildScreen(Difficulty); break;
        case ToMain: buildScreen(Main); break;
        case DiffBack: buildScreen(Main); break;
        case DiffEasy: case DiffNormal: case DiffHard:  // TfrmDifficulty → TfrmQuickRace (spelsoort 1)
            difficulty_ = buttons_[i].action == DiffEasy ? 0 : buttons_[i].action == DiffNormal ? 1 : 2;
            buildScreen(QuickRace);
            break;
        case HelpBtn: openHelp(); break;
        case GoOptions: optBackup_ = gSettings; buildScreen(Options); break;
        case OptOk: gSettings.save(); buildScreen(Main); focus_ = 2; break;
        case OptCancel: gSettings = optBackup_; applyVolumes(); buildScreen(Main); focus_ = 2; break;
        case OptCtl0: case OptCtl1: case OptCtl2: case OptCtl3: case OptQ0: case OptQ1: case OptQ2: case OptStartInfo: case OptTouch: case Opt3d: {
            int a = buttons_[i].action;
            if (a == OptStartInfo) gSettings.startInfo = !gSettings.startInfo;
            else if (a == Opt3d) gSettings.aspect43 = !gSettings.aspect43;
            else if (a == OptCtl1 || a == OptCtl2) gSettings.touchAlways = a == OptCtl2;  // Gamepad / Touch controls
            else if (a <= OptCtl3) {}  // Keyboard/Stuur: niet te kiezen
            else gSettings.quality = a - OptQ0;
            int f = focus_; buildScreen(Options); focus_ = f;
            break;
        }
        case OptMusic: case OptFx: case OptVoice: case OptStick: setSlider(i, buttons_[i].value >= 100 ? 0 : buttons_[i].value + 10); break;
        case QrOk: {  // TfrmQuickRace.btnOkClick: race starten
            std::string cs = "char" + std::to_string(char_), ts = "track" + std::to_string(track_);
            MenuChoice c;
            c.car = std::atoi(staticIni_.get(cs, "indexingame", std::to_string(char_)).c_str());
            c.etappe = std::atoi(staticIni_.get(ts, "indexingame", std::to_string(track_)).c_str());
            c.difficulty = difficulty_;
            c.playerName = slot_ >= 0 && saves_[slot_].used ? saves_[slot_].name : "";
            focus_ = 0;  // na de race terug op dit scherm (TfrmQuickRace)
            return beginRace(out, c, false, QuickRace);
        }
        case SiOk: {  // TfrmStartInfo Verder: race
            out = pendingChoice_;
            if (pendingVac_) vacPending_ = true;
            buildScreen(startReturn_);
            focus_ = 0;
            return true;
        }
        case SiCancel: buildScreen(startReturn_); break;
        case SiCheck: {
            gSettings.startInfo = !gSettings.startInfo;
            gSettings.save();
            int f = focus_; buildScreen(StartInfo); focus_ = f;
            break;
        }
        default: break;
    }
    return false;
}

// Race starten, eventueel eerst het startinfoscherm (SHOWSTARTINFO / opties-vinkje). true = race nu.
bool Menu::beginRace(MenuChoice& out, const MenuChoice& c, bool vac, Screen back) {
    if (gSettings.startInfo) {
        pendingChoice_ = c; pendingVac_ = vac; startReturn_ = back;
        buildScreen(StartInfo);
        return false;
    }
    out = c;
    if (vac) vacPending_ = true;
    return true;
}

void Menu::toVirtual(int px, int py, SDL_Window* win, float& vx, float& vy) const {
    int ww, wh;
    SDL_GetWindowSize(win, &ww, &wh);
    float fx = (float)px * w_ / std::max(1, ww), fy = (float)py * h_ / std::max(1, wh);  // venster → drawable
    vx = (fx - ox_) / scale_;
    vy = (fy - oy_) / scale_;
}

MenuChoice Menu::run(SDL_Window* win, Renderer& r) {
    r_ = &r;
    MenuChoice out;
    running_ = true;
    if (screen_ == PlayerName) SDL_StartTextInput();  // eerste start: naam typen, pas na de intro
    if (haveResult_) {  // terug van een race
        haveResult_ = false;
        if (vacPending_) applyVacResult();
    }
    Uint64 lastTick = SDL_GetPerformanceCounter();
    if (musicSample_ >= 0 && musicVoice_ < 0) musicVoice_ = audio_->play(musicSample_, 0.7f, 1.f, true, Audio::GroupMusic);
    SDL_GameController* pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i)) { pad = SDL_GameControllerOpen(i); break; }
    bool done = false;
    static int runCount = 0;
    runCount++;
    std::vector<std::string> testKeys;  // test: VR_MENU_KEYS="return,right,…" één toets per frame (eerste keer)
    if (const char* k = std::getenv("VR_MENU_KEYS"); k && runCount == 1) testKeys = splitCsv(k);
    if (const char* k = std::getenv("VR_MENU_KEYS2"); k && runCount == 2) testKeys = splitCsv(k);
    int shotRun = std::getenv("VR_MENU_SHOT_RUN") ? std::atoi(std::getenv("VR_MENU_SHOT_RUN")) : 1;
    while (!done) {
        if (!testKeys.empty() && !(std::getenv("VR_MENU_CLICK") && runCount == 1 && testClicksLeft_ > 0)) {  // eerst de testklikken
            SDL_Event ev{};
            ev.type = SDL_KEYDOWN;
            ev.key.keysym.sym = SDL_GetKeyFromName(testKeys.front().c_str());
            ev.key.keysym.scancode = SDL_GetScancodeFromKey(ev.key.keysym.sym);
            SDL_PushEvent(&ev);
            testKeys.erase(testKeys.begin());
        }
        SDL_GetWindowSize(win, &w_, &h_);
        SDL_GL_GetDrawableSize(win, &w_, &h_);
        scale_ = std::min(w_ / 800.f, h_ / 600.f);
        ox_ = std::floor((w_ - 800 * scale_) / 2); oy_ = std::floor((h_ - 600 * scale_) / 2);
        Uint64 nowTick = SDL_GetPerformanceCounter();
        float fdt = std::min(0.1f, (float)(nowTick - lastTick) / (float)SDL_GetPerformanceFrequency());
        lastTick = nowTick;
        updateWheel(fdt);
        SDL_Event e;
        if (const char* c = std::getenv("VR_MENU_CLICK"); c && runCount == 1) {
            // test: klikken op x,y (800×600), meerdere gescheiden door ';', één per beeld
            static std::vector<std::string> clicks = [&] { std::vector<std::string> v; std::string t; for (const char* q = c;; q++) {
                if (*q == ';' || !*q) { if (!t.empty()) v.push_back(t); t.clear(); if (!*q) break; } else t += *q; } return v; }();
            static size_t next = 0;
            testClicksLeft_ = (int)(clicks.size() - next);
            float cx = 0, cy = 0;
            if (next < clicks.size() && std::sscanf(clicks[next++].c_str(), "%f,%f", &cx, &cy) == 2) {
                int i = hit(cx, cy);
                if (i >= 0) done = activate(i, out);
            }
        }
        while (SDL_PollEvent(&e)) {
            if (captureBinding(e)) continue;  // toetsvakje wacht op een toets/knop
            if (!msgText_.empty()) {  // meldingsvenster: OK = elke toets/knop/tik
                if (e.type == SDL_QUIT) { out.quit = true; done = true; break; }
                if ((e.type == SDL_KEYDOWN && !e.key.repeat) || e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
                    msgText_.clear();
                    if (clickSample_ >= 0) audio_->play(clickSample_, 0.8f);
                }
                continue;
            }
            if (helpTopic_ >= 0) {  // helpvenster open: omhoog/omlaag scrollt, verder sluit alles het
                const float step = 3 * lineHeight(1, 11 * 96 / 72.f);
                switch (e.type) {
                    case SDL_QUIT: out.quit = true; done = true; break;
                    case SDL_KEYDOWN:
                        if (e.key.keysym.sym == SDLK_UP) scrollHelp(-step);
                        else if (e.key.keysym.sym == SDLK_DOWN) scrollHelp(step);
                        else if (e.key.keysym.sym == SDLK_PAGEUP) scrollHelp(-300);
                        else if (e.key.keysym.sym == SDLK_PAGEDOWN) scrollHelp(300);
                        else if (!e.key.repeat) helpTopic_ = -1;
                        break;
                    case SDL_CONTROLLERBUTTONDOWN:
                        if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) scrollHelp(-step);
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) scrollHelp(step);
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_A || e.cbutton.button == SDL_CONTROLLER_BUTTON_B ||
                                 e.cbutton.button == SDL_CONTROLLER_BUTTON_START) helpTopic_ = -1;
                        break;
                    case SDL_MOUSEWHEEL: scrollHelp(-e.wheel.y * step); break;
                    case SDL_MOUSEBUTTONDOWN: {
                        float vx, vy; toVirtual(e.button.x, e.button.y, win, vx, vy);
                        helpDownY_ = vy; helpDownScroll_ = helpScroll_; helpDragged_ = false;
                        break;
                    }
                    case SDL_MOUSEMOTION:
                        if (helpDownY_ >= 0) {  // vegen / slepen = scrollen
                            float vx, vy; toVirtual(e.motion.x, e.motion.y, win, vx, vy);
                            if (std::fabs(vy - helpDownY_) > 8) helpDragged_ = true;
                            if (helpDragged_) { helpScroll_ = helpDownScroll_; scrollHelp(helpDownY_ - vy); }
                        }
                        break;
                    case SDL_MOUSEBUTTONUP:
                        if (helpDownY_ >= 0 && !helpDragged_) helpTopic_ = -1;  // tikken = sluiten
                        helpDownY_ = -1;
                        break;
                    default: break;
                }
                if (done) break;
                continue;
            }
            if (screen_ == PlayerName && e.type == SDL_MOUSEBUTTONUP) {
                // tik op het naamvenster (niet op een knop): schermtoetsenbord weer tonen, ook als je het hebt
                // weggeklikt om het venster te kunnen zien (Android houdt de tekstinvoer dan aan, maar zonder toetsenbord)
                float vx, vy;
                toVirtual(e.button.x, e.button.y, win, vx, vy);
                if (hit(vx, vy) < 0) SDL_StartTextInput();
            }
            if (screen_ == PlayerName) {  // naam typen (toetsenbord / Android-schermtoetsenbord)
                if (e.type == SDL_TEXTINPUT) {
                    for (const char* c = e.text.text; *c; c++)
                        if ((unsigned char)*c >= 32 && (unsigned char)*c < 128 && nameEdit_.size() < 20) nameEdit_ += *c;
                    continue;
                }
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_BACKSPACE) {
                    if (!nameEdit_.empty()) nameEdit_.pop_back();
                    continue;
                }
            }
            switch (e.type) {
                case SDL_QUIT: out.quit = true; done = true; break;
                case SDL_KEYDOWN:
                    showFocus_ = true;
                    switch (e.key.keysym.sym) {
                        case SDLK_LEFT: case SDLK_RIGHT: {
                            bool r = e.key.keysym.sym == SDLK_RIGHT;
                            if (focus_ >= 0 && focus_ < (int)buttons_.size() && buttons_[focus_].kind == 2)
                                setSlider(focus_, buttons_[focus_].value + (r ? 5 : -5));
                            else moveFocus(r ? 1 : -1, 0);
                            break;
                        }
                        case SDLK_UP: moveFocus(0, -1); break;
                        case SDLK_DOWN: moveFocus(0, 1); break;
                        case SDLK_F1: openHelp(); break;
                        case SDLK_RETURN: case SDLK_SPACE: if (!e.key.repeat) done = activate(focus_, out); break;
                        case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_AC_BACK:
                            if (screen_ == Main) { out.quit = true; done = true; } else back(out);
                            break;
                        default: break;
                    }
                    break;
                case SDL_CONTROLLERDEVICEADDED:
                    if (!pad) pad = SDL_GameControllerOpen(e.cdevice.which);
                    break;
                case SDL_CONTROLLERBUTTONDOWN:
                    showFocus_ = true;
                    switch (e.cbutton.button) {
                        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: {
                            bool r = e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
                            if (focus_ >= 0 && focus_ < (int)buttons_.size() && buttons_[focus_].kind == 2)
                                setSlider(focus_, buttons_[focus_].value + (r ? 5 : -5));
                            else moveFocus(r ? 1 : -1, 0);
                            break;
                        }
                        case SDL_CONTROLLER_BUTTON_DPAD_UP: moveFocus(0, -1); break;
                        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: moveFocus(0, 1); break;
                        case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START: done = activate(focus_, out); break;
                        case SDL_CONTROLLER_BUTTON_B: if (screen_ != Main) back(out); break;
                        case SDL_CONTROLLER_BUTTON_Y: openHelp(); break;  // Help (geen d-pad-stop)
                        default: break;
                    }
                    break;
                case SDL_MOUSEMOTION: {
                    float vx, vy;
                    toVirtual(e.motion.x, e.motion.y, win, vx, vy);
                    hover_ = e.motion.which == SDL_TOUCH_MOUSEID ? -1 : hit(vx, vy);
                    if (sliderDrag_ >= 0 && sliderDrag_ < (int)buttons_.size()) {
                        const Button& b = buttons_[sliderDrag_];
                        setSlider(sliderDrag_, (int)std::lround((vx - b.x - 8) / (b.w - 16) * 100));
                    }
                    break;
                }
                case SDL_MOUSEBUTTONDOWN: {
                    float vx, vy;
                    toVirtual(e.button.x, e.button.y, win, vx, vy);
                    pressed_ = hit(vx, vy);
                    showFocus_ = false;
                    if (pressed_ >= 0 && buttons_[pressed_].kind == 2) {  // schuif: meteen naar de vingerpositie
                        sliderDrag_ = pressed_; focus_ = pressed_;
                        const Button& b = buttons_[pressed_];
                        setSlider(pressed_, (int)std::lround((vx - b.x - 8) / (b.w - 16) * 100));
                    }
                    break;
                }
                case SDL_MOUSEBUTTONUP: {
                    float vx, vy;
                    toVirtual(e.button.x, e.button.y, win, vx, vy);
                    int h = hit(vx, vy);
                    if (sliderDrag_ >= 0) { sliderDrag_ = -1; pressed_ = -1; break; }
                    if (h >= 0 && h == pressed_) { focus_ = h; done = activate(h, out); }
                    pressed_ = -1;
                    break;
                }
                default: break;
            }
            if (done) break;
        }
        if (focus_ >= 0 && focus_ < (int)buttons_.size() && !buttons_[focus_].enabled) moveFocus(1, 0);
        glViewport(0, 0, w_, h_);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        r.beginHud();
        draw();
        if (helpTopic_ >= 0) drawHelp();
        if (!msgText_.empty()) drawMessage();
        r.endHud();
        SDL_GL_SwapWindow(win);
        if (const char* shot = std::getenv("VR_MENU_SHOT"); shot && runCount == shotRun) {  // test: schermafdruk en stoppen
            static int frames = 0;
            static int wantFrames = std::getenv("VR_MENU_SHOT_FRAMES") ? std::atoi(std::getenv("VR_MENU_SHOT_FRAMES")) : 4;
            if (testKeys.empty() && ++frames == wantFrames) {
                std::vector<uint8_t> px((size_t)w_ * h_ * 4), flip(px.size());
                glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                for (int y = 0; y < h_; y++) std::memcpy(&flip[(size_t)y * w_ * 4], &px[(size_t)(h_ - 1 - y) * w_ * 4], (size_t)w_ * 4);
                SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(flip.data(), w_, h_, 32, w_ * 4, SDL_PIXELFORMAT_ABGR8888);
                SDL_SaveBMP(s, shot);
                SDL_FreeSurface(s);
                out.quit = true; done = true;
            }
        }
    }
    if (musicVoice_ >= 0 && !out.quit) { audio_->stop(musicVoice_); musicVoice_ = -1; }
    // race start: presentator/personage niet doorlaten praten (Lars: uitleg liep door in de race)
    if (talkVoice_ >= 0 && !out.quit) { audio_->stop(talkVoice_); talkVoice_ = -1; }
    if (pad) SDL_GameControllerClose(pad);
    running_ = false;
    return out;
}

// ---------------------------------------------------------------- help
// Menu.exe: TGameMenuScreen.btnHelpClick (0x470954) speelt "jac_hlp" + willekeurig 0..2 af; elk scherm opent
// daarna in VRACER.HLP zijn eigen onderwerp (0x4569a8 met contextnummer, uit de btnHelpClick per formulier).
// Het origineel toont dat in het Windows-helpvenster; hier in een venster over het menu (alleen tekst).
int Menu::helpContext() const {
    switch (screen_) {
        case Main: return 2;
        case QuickRace: return 6;
        case Difficulty: case VacDifficulty: return 3;
        case Character: return 4;
        case Track: return 5;
        case Options: return 23;
        case StartInfo: return 1;
        case Garage: return 12;
        case Results: return 7;  // Vakantie Race (Quick Race-uitslag = 13)
        case Host: return 9;
        case Wheel: return 10;
        case TrackWinner: return 26;
        case WinRace: return 15;
        case Player: return 19;
        case PlayerName: return 20;
        case KeySettings: return 23;
        case TrackIntro: return -1;
    }
    return 2;
}

void Menu::openHelp() {
    if (screen_ == TrackIntro) return;  // geen helpknop op dit scherm
    if (screen_ != PlayerName) say("jac_hlp" + std::to_string(std::rand() % 3));  // naam-pop-up: alleen help
    int id = helpContext();
    if (!help_.count(id)) return;  // geen helpbestand: alleen Jacques
    helpTopic_ = id;
    helpScroll_ = 0;
    helpDownY_ = -1;
}

// Meldingsvenster (origineel 0x473210, Windows-achtig berichtvenster met OK): klein paneel in de stijl van het helpvenster
void Menu::drawMessage() {
    const float shade[4] = {0, 0, 0, 0.45f}, border[4] = {0x62 / 255.f, 0x28 / 255.f, 0x0E / 255.f, 1},
                panel[4] = {1.f, 0.97f, 0.8f, 0.98f}, bar[4] = {0x62 / 255.f, 0x28 / 255.f, 0x0E / 255.f, 0.9f};
    const uint8_t cream[3] = {255, 255, 204};
    quad(white_, 0, 0, 800, 600, shade);
    const float W = 380, H = 150, X = (800 - W) / 2, Y = (600 - H) / 2;
    quad(white_, X - 3, Y - 3, W + 6, H + 6, border);
    quad(white_, X, Y, W, H, panel);
    quad(white_, X, Y, W, 28, bar);
    text(1, 10 * 96 / 72.f, cream, msgTitle_, X + 10, Y + 3, W - 20, 22, 0, false);
    text(0, 14 * 96 / 72.f, kBrown, msgText_, X, Y + 50, W, 34, 1, false);
    quad(white_, X + W / 2 - 40, Y + H - 42, 80, 28, bar);
    text(0, 12 * 96 / 72.f, cream, "OK", X + W / 2 - 40, Y + H - 41, 80, 26, 1, false);
}

void Menu::drawHelp() {
    const auto it = help_.find(helpTopic_);
    if (it == help_.end()) { helpTopic_ = -1; return; }
    const HelpTopic& t = it->second;
    const float shade[4] = {0, 0, 0, 0.55f}, border[4] = {0x62 / 255.f, 0x28 / 255.f, 0x0E / 255.f, 1},
                panel[4] = {1.f, 0.97f, 0.8f, 0.98f}, white[4] = {1, 1, 1, 1};
    quad(white_, 0, 0, 800, 600, shade);
    const float X = 100, Y = 60, W = 600, H = 480;
    quad(white_, X - 4, Y - 4, W + 8, H + 8, border);
    quad(white_, X, Y, W, H, panel);
    text(0, 18 * 96 / 72.f, kBrown, t.title, X + 20, Y + 10, W - 40, 34, 0, false);
    // tekst: alinea's met een halve regel ertussen, alleen regels die helemaal in het vak passen
    const float px = 11 * 96 / 72.f, lh = lineHeight(1, px);
    const float top = Y + 52, bottom = Y + H - 34, textW = W - 56;
    struct L { std::string s; float y; };
    std::vector<L> lines;
    float y = 0;
    for (auto& p : t.paras) {
        for (auto& l : wrap(1, px, p, textW)) { lines.push_back({l, y}); y += lh; }
        y += lh * 0.5f;
    }
    helpMax_ = std::max(0.f, y - (bottom - top));
    helpScroll_ = std::clamp(helpScroll_, 0.f, helpMax_);
    for (auto& l : lines) {
        float ly = top + l.y - helpScroll_;
        if (ly < top - 0.5f || ly + lh > bottom + 0.5f) continue;
        text(1, px, kBrown, l.s, X + 20, ly, textW, lh, 0, false);
    }
    if (helpMax_ > 0) {  // schuifbalk
        float trackH = bottom - top, barH = std::max(30.f, trackH * (bottom - top) / (y));
        float barY = top + (trackH - barH) * (helpScroll_ / helpMax_);
        const float trackc[4] = {0.62f, 0.45f, 0.3f, 0.35f};
        quad(white_, X + W - 22, top, 6, trackH, trackc);
        quad(white_, X + W - 22, barY, 6, barH, border);
    }
    (void)white;
    text(1, 9 * 96 / 72.f, kGrey, helpMax_ > 0 ? "Omhoog/omlaag of vegen: scrollen.  A, B of tikken: sluiten."
                                               : "A, B of tikken: sluiten.", X, Y + H - 28, W, 22, 1, false);
}

// ---------------------------------------------------------------- opties
Menu::Tex Menu::formTex(const std::string& form, const std::string& comp, const std::string& key, size_t skip) {
    std::string k = lower(form + "." + comp + "." + key);
    auto it = bmps_.find(k);
    if (it != bmps_.end()) return it->second;
    Tex t;
    const DfmComp* c = forms_.count(form) ? forms_[form].find(comp) : nullptr;
    const Bytes* b = c ? c->bin(key) : nullptr;
    Image img;
    if (b && skip == 99)  // TPicture.Data: klassenaam ("TBitmap") + lengte voor de BMP; zoek "BM"
        for (size_t i = 0; i + 1 < std::min<size_t>(b->size(), 40); i++)
            if ((*b)[i] == 'B' && (*b)[i + 1] == 'M') { skip = i; break; }
    if (b && b->size() > skip && decodeBmp(Bytes(b->begin() + skip, b->end()), img)) {
        t.id = r_->uploadImage(img); t.w = img.w; t.h = img.h;
    }
    return bmps_[k] = t;
}

void Menu::applyVolumes() {
    if (!audio_) return;
    audio_->groupGain[Audio::GroupFx] = Settings::gain(gSettings.fx);
    audio_->groupGain[Audio::GroupMusic] = Settings::gain(gSettings.music);
    audio_->groupGain[Audio::GroupVoice] = Settings::gain(gSettings.voices);
}

void Menu::setSlider(int i, int value) {
    if (i < 0 || i >= (int)buttons_.size()) return;
    Button& b = buttons_[i];
    value = std::clamp(value, 0, 100);
    if (value == b.value) return;
    b.value = value;
    if (b.action == OptStick) { gSettings.stickSens = value; return; }
    int* dst = b.action == OptMusic ? &gSettings.music : b.action == OptFx ? &gSettings.fx : &gSettings.voices;
    *dst = value;
    applyVolumes();
    if (b.action == OptFx) {  // proefgeluid (TfrmOptions.wavIrritatingAsHell) bij het schuiven met effecten
        if (testSfx_ < 0) {
            const DfmComp* c = forms_.count("TFRMOPTIONS") ? forms_["TFRMOPTIONS"].find("wavIrritatingAsHell") : nullptr;
            const Bytes* w = c ? c->bin("WavFileData") : nullptr;
            if (w && w->size() > 8) testSfx_ = audio_->loadBytes(Bytes(w->begin() + 4, w->end()));
        }
        if (testSfx_ >= 0 && testSfxVoice_ >= 0) audio_->stop(testSfxVoice_);
        if (testSfx_ >= 0) testSfxVoice_ = audio_->play(testSfx_, 0.8f);
    } else if (b.action == OptVoice) {  // aanname: een stem van Jacques laten horen (hooguit elke 2 s)
        static Uint32 last = 0;
        if (SDL_GetTicks() - last > 2000) { last = SDL_GetTicks(); say("jac_hlp" + std::to_string(std::rand() % 3)); }
    }
}
