// Aanraakknoppen over het racebeeld (eigen toevoeging, niet in het origineel).
// Aan als de optie "Aanraakknoppen altijd" aan staat, of automatisch: als er geen gamepad is en het apparaat
// een aanraakscherm heeft, of zodra het scherm tijdens de race wordt aangeraakt. Een gamepadknop of toets
// zet de automatische stand weer uit.
// Indeling (in eenheden van schermhoogte/480): links sturen, rechts gas/rem/turbo/handrem, linksboven
// pauze/camera/toeter/terugzetten. Meerdere vingers tegelijk (SDL_FINGER*); sturen kan door van links naar rechts te schuiven.
#pragma once
#include <SDL.h>

#include <map>
#include <vector>

#include "gfx.h"

class TouchPad {
public:
    enum Btn { Left, Right, Gas, Brake, Turbo, Handbrake, Pause, Camera, Horn, Recover, Count };
    void handle(const SDL_Event& e, int w, int h);   // elk event doorgeven
    void update(bool alwaysOn, bool havePad);       // per frame: bepaalt active()
    bool active() const { return active_; }
    bool held(Btn b) const { return active_ && held_[b]; }
    bool pressed(Btn b);                            // ingedrukt sinds de vorige vraag (één keer waar)
    void draw(Renderer& r, const Archive& ar, int w, int h);
    void reset() { fingers_.clear(); for (bool& p : press_) p = false; for (bool& hb : held_) hb = false; }

private:
    struct Circle { float x, y, r; };
    Circle layout(Btn b, int w, int h) const;
    void recompute(int w, int h);
    std::map<SDL_FingerID, std::pair<float, float>> fingers_;  // pixels
    bool held_[Count] = {}, press_[Count] = {};
    bool active_ = false, touchedSince_ = false;
    int lastW_ = 1, lastH_ = 1;
    Renderer::GpuBatch g_;
    GLuint tex_ = 0;
};
