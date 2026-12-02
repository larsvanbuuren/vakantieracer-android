// Spelinstellingen uit het optiesmenu (origineel: TfrmOptions schrijft Game.ini/RASER.INI; standaardwaarden
// uit MenuData/static.ini [DEFAULTSETTINGS]). Hier opgeslagen in SDL_GetPrefPath(...)/opties.ini.
#pragma once
#include <string>

struct Settings {
    int music = 35, fx = 75, voices = 75;  // 0..100 (MUSICVOLUME / FXVOLUME / VOICESVOLUME)
    int control = 1;                       // 0 toetsenbord, 1 gamepad, 2 joystick, 3 stuur (CONTROLTYPE)
    int quality = 2;                       // weergave 0 laag, 1 normaal, 2 hoog = renderschaal 50/75/100 %
    bool startInfo = true;                 // SHOWSTARTINFO
    bool touchAlways = false;              // aanraakknoppen altijd tonen (eigen optie; uit = automatisch)
    bool aspect43 = false;
    int stickSens = 50;                    // gevoeligheid analoge stick 0..100 (eigen; origineel: joystickschuif)                 // race in 4:3 met zwarte balken, zoals het origineel (eigen optie)
    // Knoptoewijzing (TfrmKeySettings, game.ini [INPUT] UP/LEFT/DOWN/RIGHT/EXTRA1-3): per functie één toets
    // (SDL_Scancode) en één gamepadinvoer (SDL_GameControllerButton, of kPadAxis + as voor de triggers); −1 = geen.
    enum Ctl { Gas, Left, Brake, Right, Turbo, Handbrake, Horn, Camera, Recover, LookBack, CtlCount };  // laatste drie: eigen
    static constexpr int kPadAxis = 100;
    int keys[CtlCount], pads[CtlCount];
    Settings() { defaultControls(keys, pads); }
    static void defaultControls(int* k, int* p);

    void load(const std::string& dataDir);  // standaard uit static.ini, daarna opties.ini
    void save() const;
    float renderScale() const { return quality == 0 ? 0.5f : quality == 1 ? 0.75f : 1.f; }
    // versterking per groep: 75 (standaard effecten/stemmen) = 1
    static float gain(int v) { return v / 75.f; }
};

extern Settings gSettings;

struct _SDL_GameController;
// Korte namen voor in de vakjes ("Op", "Ctrl", "A", "R1", "<") en de huidige stand van een gamepadinvoer (0..1)
std::string keyLabel(int scancode);
std::string padLabel(int pad);
float padValue(_SDL_GameController* c, int pad);
