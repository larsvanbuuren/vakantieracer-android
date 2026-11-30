#include "touch.h"

#include <algorithm>
#include <cmath>

TouchPad::Circle TouchPad::layout(Btn b, int w, int h) const {
    float u = h / 480.f, W = (float)w;
    switch (b) {
        case Left:      return {80 * u, 330 * u, 52 * u};
        case Right:     return {205 * u, 330 * u, 52 * u};
        case Gas:       return {W - 85 * u, 245 * u, 56 * u};
        case Brake:     return {W - 210 * u, 315 * u, 48 * u};
        case Turbo:     return {W - 80 * u, 140 * u, 36 * u};
        case Handbrake: return {W - 200 * u, 200 * u, 36 * u};
        case Pause:     return {40 * u, 40 * u, 26 * u};
        case Camera:    return {105 * u, 40 * u, 26 * u};
        case Horn:      return {170 * u, 40 * u, 26 * u};
        case Recover:   return {235 * u, 40 * u, 26 * u};
        default:        return {0, 0, 0};
    }
}

void TouchPad::recompute(int w, int h) {
    bool now[Count] = {};
    Circle l = layout(Left, w, h), rr = layout(Right, w, h);
    for (auto& [id, p] : fingers_) {
        float x = p.first, y = p.second;
        // sturen: hele linkeronderhoek, links/rechts van het midden tussen de twee knoppen (schuiven kan)
        if (x < w * 0.35f && y > h * 0.25f) {
            if (x < (l.x + rr.x) * 0.5f) now[Left] = true; else now[Right] = true;
            continue;
        }
        for (int b = Gas; b < Count; b++) {
            Circle c = layout((Btn)b, w, h);
            float dx = x - c.x, dy = y - c.y;
            if (dx * dx + dy * dy <= c.r * c.r * 1.5f) { now[b] = true; break; }
        }
    }
    for (int b = 0; b < Count; b++) {
        if (now[b] && !held_[b]) press_[b] = true;
        held_[b] = now[b];
    }
}

void TouchPad::handle(const SDL_Event& e, int w, int h) {
    lastW_ = w; lastH_ = h;
    switch (e.type) {
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
            fingers_[e.tfinger.fingerId] = {e.tfinger.x * w, e.tfinger.y * h};
            if (e.type == SDL_FINGERDOWN) touchedSince_ = true;
            recompute(w, h);
            break;
        case SDL_FINGERUP:
            fingers_.erase(e.tfinger.fingerId);
            recompute(w, h);
            break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_KEYDOWN:
            touchedSince_ = false;  // weer met knoppen: automatische stand uit
            break;
        default: break;
    }
}

void TouchPad::update(bool alwaysOn, bool havePad) {
    // automatisch: aangeraakt sinds de laatste knop/toets, of geen gamepad op een apparaat met aanraakscherm
    bool autoOn = touchedSince_ || (!havePad && SDL_GetNumTouchDevices() > 0);
    active_ = alwaysOn || autoOn;
    if (!active_) for (bool& b : held_) b = false;
}

bool TouchPad::pressed(Btn b) {
    bool p = active_ && press_[b];
    press_[b] = false;
    return p;
}

void TouchPad::draw(Renderer& r, const Archive& ar, int w, int h) {
    if (!active_) return;
    if (!tex_) {  // rondje: lichte vulling met een stevigere rand, zachte buitenkant
        Image c; c.w = c.h = 64; c.rgba.assign(64 * 64 * 4, 255);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                float dx = (x + 0.5f) / 32.f - 1.f, dy = (y + 0.5f) / 32.f - 1.f, d = std::sqrt(dx * dx + dy * dy);
                float a = d > 1.f ? 0.f : d > 0.86f ? 0.9f * std::min(1.f, (1.f - d) / 0.04f) : 0.35f;
                c.rgba[(y * 64 + x) * 4 + 3] = (uint8_t)(255 * a);
            }
        tex_ = r.uploadImage(c);
    }
    std::vector<DrawVert> disc, icon;
    auto quad = [&](std::vector<DrawVert>& v, float x0, float y0, float x1, float y1, uint8_t a, bool uv) {
        DrawVert q[4] = {{x0, y0, 0, uv ? 0.f : 0.5f, uv ? 0.f : 0.5f, 255, 255, 255, a},
                         {x1, y0, 0, uv ? 1.f : 0.5f, uv ? 0.f : 0.5f, 255, 255, 255, a},
                         {x1, y1, 0, uv ? 1.f : 0.5f, uv ? 1.f : 0.5f, 255, 255, 255, a},
                         {x0, y1, 0, uv ? 0.f : 0.5f, uv ? 1.f : 0.5f, 255, 255, 255, a}};
        for (int k : {0, 1, 2, 0, 2, 3}) v.push_back(q[k]);
    };
    for (int b = 0; b < Count; b++) {
        Circle c = layout((Btn)b, w, h);
        uint8_t a = held_[b] ? 255 : 150;
        quad(disc, c.x - c.r, c.y - c.r, c.x + c.r, c.y + c.r, a, true);
        // pictogram in eenheden van de straal (y omlaag), wit
        float s = c.r * 0.5f;
        uint8_t ia = held_[b] ? 255 : 200;
        auto tri = [&](float ax, float ay, float bx, float by, float cx, float cy) {
            for (auto [px, py] : {std::pair{ax, ay}, std::pair{bx, by}, std::pair{cx, cy}})
                icon.push_back({c.x + px * s, c.y + py * s, 0, 0.5f, 0.5f, 255, 255, 255, ia});
        };
        auto rect = [&](float x0, float y0, float x1, float y1) {
            tri(x0, y0, x1, y0, x1, y1); tri(x0, y0, x1, y1, x0, y1);
        };
        switch (b) {
            case Left:      tri(-0.9f, 0, 0.6f, -0.8f, 0.6f, 0.8f); break;
            case Right:     tri(0.9f, 0, -0.6f, -0.8f, -0.6f, 0.8f); break;
            case Gas:       tri(0, -0.9f, 0.8f, 0.6f, -0.8f, 0.6f); break;
            case Brake:     tri(0, 0.9f, 0.8f, -0.6f, -0.8f, -0.6f); break;
            case Turbo:     tri(0, -1.f, 0.7f, -0.1f, -0.7f, -0.1f); tri(0, -0.2f, 0.7f, 0.7f, -0.7f, 0.7f); break;
            case Handbrake: rect(-0.8f, 0.35f, 0.8f, 0.7f); rect(-0.15f, -0.9f, 0.15f, 0.35f); break;
            case Pause:     rect(-0.6f, -0.7f, -0.15f, 0.7f); rect(0.15f, -0.7f, 0.6f, 0.7f); break;
            case Camera:    rect(-0.8f, -0.45f, 0.3f, 0.5f); tri(0.3f, 0, 0.85f, -0.5f, 0.85f, 0.5f); break;
            case Horn:      rect(-0.8f, -0.3f, -0.3f, 0.3f); tri(-0.3f, -0.3f, 0.8f, -0.8f, 0.8f, 0.8f);
                            tri(-0.3f, -0.3f, 0.8f, 0.8f, -0.3f, 0.3f); break;
            case Recover:   // terugzetten: pijl omhoog op een streep (auto terug op de weg)
                tri(0, -0.9f, 0.6f, -0.2f, -0.6f, -0.2f); rect(-0.2f, -0.2f, 0.2f, 0.35f); rect(-0.8f, 0.5f, 0.8f, 0.75f); break;
            default: break;
        }
    }
    Mat4 screen = Mat4::screen((float)w, (float)h);
    const float white[4] = {1, 1, 1, 1};
    r.beginHud();
    r.updateDynamic(g_, ar, "", disc);
    g_.tex = tex_;
    r.drawHud({g_}, screen, white);
    static Renderer::GpuBatch ig;
    r.updateDynamic(ig, ar, "", icon);
    r.drawHud({ig}, screen, white);
    r.endHud();
}
