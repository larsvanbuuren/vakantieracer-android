// Menu (origineel: MenuData/Menu.exe, Delphi). Lay-out, knopplaatjes en lettertypes komen uit de
// formulieren in Menu.exe (dfm.h), achtergronden/plaatjes uit MenuData/*.bmp, teksten uit menu.ini,
// static.ini en MenuCaps.ini. Getekend op een virtueel 800×600-scherm, met zwarte randen opzij.
// Bediening: aanraken/muis, of d-pad/pijltjes om te kiezen + A/Enter om te kiezen, B/Esc = terug.
#pragma once
#include <SDL.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "assets.h"
#include "audio.h"
#include "avi.h"
#include "dfm.h"
#include "gfx.h"
#include "ttf.h"
#include "settings.h"
#include "winhelp.h"

struct MenuChoice {
    bool quit = false;
    int etappe = 0, car = 0, difficulty = 1;
    std::string playerName;  // voor records (huidige speler; leeg = "Speler")
    // Vakantie Race: tune-ups (upgrade-niveaus 0..2 voor één race), schade/turbo bij de start
    bool vacation = false;
    int motor = 0, tires = 0, gearbox = 0, brakes = 0;
    float damage = 0, turbo = 0;
    int sunnies = 0;         // Vakantie Race: saldo waarmee de race begint (teller op de HUD)
};

// Uitslag van een race, terug naar het menu (Vakantie Race: resultaten, presentator, prijzenwiel)
struct RaceResult {
    bool valid = false;      // race is uitgereden (anders afgebroken)
    bool aborted = false, wrecked = false, arrested = false;
    int playerPos = 0;       // 1 = eerste
    struct Row { int car = 0; float time = 0; bool finished = false; bool player = false; };
    std::vector<Row> order;  // op eindpositie
    int sunnies = 0;         // in deze race opgepakt (Vakantie Race: bij het saldo opgeteld)
    float damage = 0, turbo = 0;
};

class Menu {
public:
    bool load(const std::string& dataDir, Renderer& r, Audio& audio, std::string& err);
    // Toont het menu tot er een race gekozen is (of afsluiten). Begint bij het laatst getoonde scherm.
    MenuChoice run(SDL_Window* win, Renderer& r);
    // introfilmpje (data/intro1.mpg, MPEG-1) afspelen; elke knop/tik slaat over. false = venster gesloten
    bool playIntro(SDL_Window* win, Renderer& r, const std::string& path);
    void setResult(const RaceResult& r) { result_ = r; haveResult_ = true; }

    struct Tex { GLuint id = 0; int w = 0, h = 0; };
    struct ButtonDef { Tex up, down, focused, hovered, disabled; int capX = 0, capY = 0, capW = 0, capH = 0; };
    struct Button {
        std::string name, caption;
        int x = 0, y = 0, w = 0, h = 0;
        const ButtonDef* def = nullptr;
        bool enabled = true;
        int action = 0;
        int kind = 0;          // 0 knop, 1 rondje/vinkje (Down-plaatje = aan), 2 schuif (value 0..100)
        bool checked = false;
        int value = 0;
        bool tabStop = true;   // false: niet met d-pad/pijltjes te bereiken (btnHelp: TabStop = False)
    };
    enum Screen { Main, QuickRace, Difficulty, Options, StartInfo,
                  // Vakantie Race (vacation.cpp)
                  Player, PlayerName, Character, VacDifficulty, Track, Garage, Results, Host, Wheel, TrackWinner,
                  WinRace,
                  KeySettings,
                  TrackIntro };  // "Gefeliciteerd! Op naar de volgende ronde." (TfrmTrackIntro, TRACKINT.bmp)  // pop-up "Toetsen" boven Opties (TfrmKeySettings); geen Vakantie Race-scherm
    static bool isVac(Screen s) { return s >= Player && s != KeySettings; }
    // Spelersprofiel (5 plekken, opgeslagen in SDL_GetPrefPath/spelers.ini)
    struct Save {
        bool used = false;
        std::string name;
        int character = -1, difficulty = 1, etappe = 0, sunnies = 0;
        float damage = 0, turbo = 0;
        int motor = 0, tires = 0, gearbox = 0, brakes = 0;  // tune-ups voor de volgende race
        int done = 0;                                         // bits: gereden etappes in deze Vakantie Race
        int won = 0;                                          // bits: personages waarmee gewonnen
    };

private:
    std::string dir_;
    Audio* audio_ = nullptr;
    std::map<std::string, DfmComp> forms_;
    std::map<std::string, ButtonDef> defs_;    // "Data.defBtn", "TFRMMAINSCREEN.defQRBtn", …
    std::map<std::string, Tex> bmps_;          // MenuData/*.bmp (kleine letters)
    struct Font { TtfFont ttf; std::map<int, std::pair<TtfFont::Atlas, GLuint>> sizes; };
    Font fonts_[2];                            // 0 = MenuFont1 (Impact), 1 = MenuFont2 (Arial)
    Ini menuIni_, staticIni_, caps_;
    int clickSample_ = -1, musicSample_ = -1, musicVoice_ = -1;
    // stemmen (MenuData/*.wav): presentator (sja*, printr*) en personages (rac<n>s<k>)
    std::map<std::string, int> voiceSamples_;
    int talkVoice_ = -1;
    void say(const std::string& wav);
    Renderer::GpuBatch quad_, text_;
    // toestand
    Screen screen_ = Main;
    std::vector<Button> buttons_;
    int focus_ = 0, pressed_ = -1, hover_ = -1;
    bool showFocus_ = false;
    int char_ = 0, track_ = 0, difficulty_ = 1, numChars_ = 5, numTracks_ = 6;
    // tekenen (per frame gezet)
    float scale_ = 1, ox_ = 0, oy_ = 0;
    int w_ = 800, h_ = 600;
    Renderer* r_ = nullptr;
    RaceResult result_;
    bool haveResult_ = false;
    // Vakantie Race (vacation.cpp)
    Save saves_[5];
    int slot_ = -1;                // gekozen (huidige) speler, bewaard in spelers.ini [algemeen] huidig
    bool firstStart_ = false;      // nog geen spelers: pop-up "Nieuwe speler" op zwart, alleen OK
    bool playerFromMain_ = false;  // spelerlijst via de Speler-knop (TfrmPlayer): alleen speler kiezen
    int slotBackup_ = -1;
    std::string nameEdit_;         // naam invoeren
    int wheelPrize_ = -1;          // prijzenwiel: uitkomst
    int wheelLight_ = 0;           // prijzenwiel: oplichtend lampje 0..19
    float wheelInterval_ = 250, wheelFactor_ = 1, wheelTimer_ = 0;  // ms per stap, factor per stap
    bool wheelSpinning_ = false, wheelDone_ = false;
    int garageSel_ = -1;           // geselecteerde tune-up/dienst in de garage
    std::string garageMsg_;        // melding in de garage (te weinig sunnies)
    std::string savePath_;
    // Start info (TfrmStartInfo, POP_STRT 456×559): besturingsoverzicht vlak voor de race als SHOWSTARTINFO aan staat
    MenuChoice pendingChoice_;
    bool pendingVac_ = false;
    Screen startReturn_ = Main;
    bool beginRace(MenuChoice& out, const MenuChoice& c, bool vac, Screen back);
    // Opties (TfrmOptions)
    Settings optBackup_;
    int sliderDrag_ = -1, testSfx_ = -1, testSfxVoice_ = -1;
    Tex formTex(const std::string& form, const std::string& comp, const std::string& key, size_t skip = 0);
    void setSlider(int i, int value);
    void applyVolumes();
    // Help (TGameMenuScreen.btnHelp, 717,68): Jacques zegt jac_hlp0..2 en het onderwerp uit VRACER.HLP verschijnt
    std::map<int, HelpTopic> help_;
    int helpTopic_ = -1;
    float helpScroll_ = 0, helpMax_ = 0, helpDownY_ = -1, helpDownScroll_ = 0;
    bool helpDragged_ = false;
    int helpContext() const;
    void openHelp();
    void drawHelp();
    std::string msgTitle_, msgText_;  // meldingsvenster (paasei)
    void drawMessage();
    // knoptoewijzing (TfrmKeySettings): bewerkte kopie, vakje dat op een toets/knop wacht
    int keysEdit_[Settings::CtlCount] = {}, padsEdit_[Settings::CtlCount] = {};
    int waitSlot_ = -1;
    bool running_ = false;  // Menu::run is bezig (tekstinvoer pas dan aanzetten)
    int testClicksLeft_ = 1;  // test: VR_MENU_CLICK nog niet afgehandeld
    bool captureBinding(const SDL_Event& e);  // true = event gebruikt
    void drawKeyLabels();
    void scrollHelp(float dy) { helpScroll_ = std::clamp(helpScroll_ + dy, 0.f, helpMax_); }
    std::vector<std::string> wrap(int font, float px, const std::string& s, float w);
    float lineHeight(int font, float px);
    bool vacPending_ = false;      // race van een Vakantie Race loopt: uitslag verwerken bij terugkomst
    int hostKind_ = 3, hostTrack_ = 0;  // presentator: 1 gewonnen, 2 gekwalificeerd, 3 eruit
    int lastRaceGood_ = -1;        // vorige Vakantie Race-etappe: -1 geen, 0 eruit, 1 gekwalificeerd (garagestem)
    int wheelTick_ = -1;
    void applyVacResult();
    void updateWheel(float dt);
    float introTimer_ = 0;  // TfrmTrackIntro.timClose (3000 ms)
    void loadSaves();
    void writeSaves();
    void buildVac(Screen s);
    void drawVac();
    bool activateVac(int action, MenuChoice& out);
    bool backVac();
    int charOfCar(int car) const;
    std::string fmtTime(float t) const;
    Tex white_;
    // filmpje op het WinRace-scherm (avi.h)
    CinepakAvi winVideo_;
    std::string winVideoFile_;
    Tex winTex_;
    int winFrame_ = -1;
    Uint32 winStart_ = 0;

    const ButtonDef* def(const std::string& key);
    Tex bmp(const std::string& name);
    void buildScreen(Screen s);
    void addButton(const DfmComp& form, const std::string& name, const std::string& caption, int action,
                   bool enabled = true);
    std::string caption(const std::string& form, const std::string& comp, const std::string& def) const;
    void quad(const Tex& t, float x, float y, float w, float h, const float tint[4]);
    float textWidth(int font, float px, const std::string& s);
    void text(int font, float px, const uint8_t rgb[3], const std::string& s, float x, float y, float w, float h,
              int align, bool wrap);  // align: 0 links, 1 midden
    void draw();
    bool activate(int i, MenuChoice& out);  // true = menu klaar
    bool back(MenuChoice& out);
    void moveFocus(int dx, int dy);
    int hit(float vx, float vy) const;
    void toVirtual(int px, int py, SDL_Window* win, float& vx, float& vy) const;
};
