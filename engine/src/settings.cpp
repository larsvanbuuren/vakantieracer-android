#include "settings.h"

#include <SDL.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>

#include "assets.h"

Settings gSettings;

namespace {
std::string prefFile() {
    char* p = SDL_GetPrefPath("Davilex", "VakantieRacer");
    if (!p) return "";
    std::string s = std::string(p) + "opties.ini";
    SDL_free(p);
    return s;
}
}  // namespace

void Settings::load(const std::string& dataDir) {
    Ini def;
    def.load(dataDir + "/MenuData/static.ini");
    auto gi = [](const Ini& ini, const char* sec, const char* key, int d) {
        std::string v = ini.get(sec, key);
        return v.empty() ? d : std::atoi(v.c_str());
    };
    music = gi(def, "defaultsettings", "musicvolume", music);
    fx = gi(def, "defaultsettings", "fxvolume", fx);
    voices = gi(def, "defaultsettings", "voicesvolume", voices);
    control = gi(def, "defaultsettings", "controltype", control);
    startInfo = gi(def, "defaultsettings", "showstartinfo", startInfo) != 0;
    std::string f = prefFile();
    Ini ini;
    if (!f.empty() && ini.load(f)) {
        music = gi(ini, "opties", "music", music);
        fx = gi(ini, "opties", "fx", fx);
        voices = gi(ini, "opties", "voices", voices);
        control = gi(ini, "opties", "control", control);
        quality = gi(ini, "opties", "quality", quality);
        startInfo = gi(ini, "opties", "startinfo", startInfo) != 0;
        touchAlways = gi(ini, "opties", "touch", touchAlways) != 0;
        aspect43 = gi(ini, "opties", "beeld43", aspect43) != 0;
        stickSens = std::clamp(gi(ini, "opties", "stick", stickSens), 0, 100);
        for (int c = 0; c < CtlCount; c++) {
            keys[c] = gi(ini, "toetsen", ("key" + std::to_string(c)).c_str(), keys[c]);
            pads[c] = gi(ini, "toetsen", ("pad" + std::to_string(c)).c_str(), pads[c]);
        }
    }
    music = std::clamp(music, 0, 100); fx = std::clamp(fx, 0, 100); voices = std::clamp(voices, 0, 100);
    control = 1;  // Android: alleen gamepad (zie optiesmenu)
    quality = std::clamp(quality, 0, 2);
}

void Settings::save() const {
    std::string f = prefFile();
    if (f.empty()) return;
    std::ofstream o(f);
    o << "[opties]\nmusic=" << music << "\nfx=" << fx << "\nvoices=" << voices << "\ncontrol=" << control
      << "\nquality=" << quality << "\nstartinfo=" << (startInfo ? 1 : 0) << "\ntouch=" << (touchAlways ? 1 : 0)
      << "\nbeeld43=" << (aspect43 ? 1 : 0) << "\nstick=" << stickSens << "\n";
    o << "[toetsen]\n";
    for (int c = 0; c < CtlCount; c++) o << "key" << c << "=" << keys[c] << "\npad" << c << "=" << pads[c] << "\n";
}

// Standaard: game.ini [INPUT] UP=38 (pijl omhoog), LEFT=37, DOWN=40, RIGHT=39, EXTRA1=17 (Ctrl), EXTRA2=18 (Alt),
// EXTRA3=72 (H). Gamepad (eigen, keuze Lars): A gas, X rem/achteruit, B turbo, d-pad links/rechts, R1 handrem,
// d-pad omhoog toeter. Camera (C / Y), terugzetten (R / Select) en achteruitkijken (B / L1) zijn eigen toevoegingen.
void Settings::defaultControls(int* k, int* p) {
    const int dk[CtlCount] = {SDL_SCANCODE_UP, SDL_SCANCODE_LEFT, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT,
                              SDL_SCANCODE_LCTRL, SDL_SCANCODE_LALT, SDL_SCANCODE_H, SDL_SCANCODE_C, SDL_SCANCODE_R,
                              SDL_SCANCODE_B};
    const int dp[CtlCount] = {SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_X,
                              SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_B,
                              SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_DPAD_UP,
                              SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_LEFTSHOULDER};
    for (int c = 0; c < CtlCount; c++) { k[c] = dk[c]; p[c] = dp[c]; }
}

std::string keyLabel(int sc) {
    switch (sc) {
        case -1: return "-";
        case SDL_SCANCODE_UP: return "Op";
        case SDL_SCANCODE_DOWN: return "Neer";
        case SDL_SCANCODE_LEFT: return "Links";
        case SDL_SCANCODE_RIGHT: return "Rechts";
        case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return "Ctrl";
        case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return "Alt";
        case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return "Shift";
        case SDL_SCANCODE_SPACE: return "Spatie";
        case SDL_SCANCODE_RETURN: return "Enter";
        default: break;
    }
    const char* n = SDL_GetScancodeName((SDL_Scancode)sc);
    return n && *n ? n : "?";
}

std::string padLabel(int p) {
    if (p == Settings::kPadAxis + SDL_CONTROLLER_AXIS_TRIGGERLEFT) return "L2";
    if (p == Settings::kPadAxis + SDL_CONTROLLER_AXIS_TRIGGERRIGHT) return "R2";
    switch (p) {
        case SDL_CONTROLLER_BUTTON_A: return "A";
        case SDL_CONTROLLER_BUTTON_B: return "B";
        case SDL_CONTROLLER_BUTTON_X: return "X";
        case SDL_CONTROLLER_BUTTON_Y: return "Y";
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "L1";
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "R1";
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "L3";
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "R3";
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return "^";
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "v";
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "<";
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return ">";
        case SDL_CONTROLLER_BUTTON_BACK: return "Select";
        case -1: return "-";
        default: return "?";
    }
}

float padValue(_SDL_GameController* c, int p) {
    if (!c || p < 0) return 0.f;
    if (p >= Settings::kPadAxis) return std::max(0.f, SDL_GameControllerGetAxis(c, (SDL_GameControllerAxis)(p - Settings::kPadAxis)) / 32767.f);
    return SDL_GameControllerGetButton(c, (SDL_GameControllerButton)p) ? 1.f : 0.f;
}
