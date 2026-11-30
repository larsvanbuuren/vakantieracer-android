// Introfilmpje bij het opstarten (origineel: Menu.exe FormIntro met een TMediaPlayer, data/intro1.mpg).
// MPEG-1 video + MP2-geluid met pl_mpeg (MIT, third_party/pl_mpeg.h). Beeld als texture in het virtuele
// 800×600-vlak (zwarte randen zoals het menu), geluid als stroom via de mixer (groep muziek).
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#define PL_MPEG_IMPLEMENTATION
#include <pl_mpeg.h>

#include <cstring>

#include "menu.h"

namespace {
struct IntroState {
    Audio* audio = nullptr;
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    bool fresh = false;
};
void onVideo(plm_t*, plm_frame_t* f, void* user) {
    auto* s = static_cast<IntroState*>(user);
    s->w = (int)f->width; s->h = (int)f->height;
    // plm_frame_to_rgba laat de alfabyte ongemoeid: eenmalig op 255 (dekkend) zetten
    if (s->rgba.size() != (size_t)s->w * s->h * 4) s->rgba.assign((size_t)s->w * s->h * 4, 255);
    plm_frame_to_rgba(f, s->rgba.data(), s->w * 4);
    s->fresh = true;
}
void onAudio(plm_t* plm, plm_samples_t* smp, void* user) {
    auto* s = static_cast<IntroState*>(user);
    if (s->audio && s->audio->isOpen()) s->audio->streamPush(smp->interleaved, (int)smp->count, plm_get_samplerate(plm));
}
}  // namespace

bool Menu::playIntro(SDL_Window* win, Renderer& r, const std::string& path) {
    r_ = &r;
    // invoer van tijdens het laden (aanraking, Android-toetsenbord) mag de intro niet meteen overslaan
    SDL_FlushEvents(SDL_KEYDOWN, SDL_CONTROLLERBUTTONUP);
    SDL_FlushEvents(SDL_FINGERDOWN, SDL_FINGERMOTION);
    std::string p = resolvePath(path);
    plm_t* plm = plm_create_with_filename(p.c_str());
    if (!plm) { SDL_Log("intro: %s niet gevonden", path.c_str()); return true; }
    IntroState st;
    st.audio = audio_;
    plm_set_video_decode_callback(plm, onVideo, &st);
    plm_set_audio_decode_callback(plm, onAudio, &st);
    plm_set_audio_enabled(plm, audio_ && audio_->isOpen());
    plm_set_loop(plm, 0);
    if (audio_ && audio_->isOpen()) plm_set_audio_lead_time(plm, 0.1);
    Tex tex;
    float testSeconds = std::getenv("VR_INTRO_SECONDS") ? (float)std::atof(std::getenv("VR_INTRO_SECONDS")) : -1;
    float played = 0;
    bool quit = false, done = false;
    Uint64 last = SDL_GetPerformanceCounter();
    while (!done && !plm_has_ended(plm)) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) { quit = true; done = true; }
            else if ((e.type == SDL_KEYDOWN && !e.key.repeat) || e.type == SDL_CONTROLLERBUTTONDOWN ||
                     e.type == SDL_MOUSEBUTTONUP)
                done = true;  // overslaan
        }
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = std::min(0.1, (double)(now - last) / (double)SDL_GetPerformanceFrequency());
        last = now;
        if (testSeconds >= 0) dt = 1.0 / 30;  // test: vaste stappen
        plm_decode(plm, dt);
        played += (float)dt;
        if (st.fresh) {
            st.fresh = false;
            if (!tex.id || tex.w != st.w || tex.h != st.h) {
                Image img; img.w = st.w; img.h = st.h; img.rgba = st.rgba;
                if (tex.id) glDeleteTextures(1, &tex.id);
                tex.id = r.uploadImage(img); tex.w = st.w; tex.h = st.h;
            } else {
                glBindTexture(GL_TEXTURE_2D, tex.id);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, st.w, st.h, GL_RGBA, GL_UNSIGNED_BYTE, st.rgba.data());
            }
        }
        SDL_GL_GetDrawableSize(win, &w_, &h_);
        scale_ = std::min(w_ / 800.f, h_ / 600.f);
        ox_ = std::floor((w_ - 800 * scale_) / 2); oy_ = std::floor((h_ - 600 * scale_) / 2);
        glViewport(0, 0, w_, h_);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        r.beginHud();
        if (tex.id) {  // beeldverhouding van het filmpje behouden binnen 800×600
            float a = (float)tex.w / std::max(1, tex.h), vw = 800, vh = 800 / a;
            if (vh > 600) { vh = 600; vw = 600 * a; }
            const float white[4] = {1, 1, 1, 1};
            quad(tex, (800 - vw) / 2, (600 - vh) / 2, vw, vh, white);
        }
        r.endHud();
        SDL_GL_SwapWindow(win);
        if (testSeconds >= 0 && played >= testSeconds) {  // test: schermafdruk en stoppen
            if (const char* shot = std::getenv("VR_INTRO_SHOT")) {
                std::vector<uint8_t> px((size_t)w_ * h_ * 4), flip(px.size());
                glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                for (int y = 0; y < h_; y++) std::memcpy(&flip[(size_t)y * w_ * 4], &px[(size_t)(h_ - 1 - y) * w_ * 4], (size_t)w_ * 4);
                SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(flip.data(), w_, h_, 32, w_ * 4, SDL_PIXELFORMAT_ABGR8888);
                SDL_SaveBMP(s, shot);
                SDL_FreeSurface(s);
            }
            SDL_Log("intro: %dx%d, %.1f fps, %d Hz, %.1f s afgespeeld", tex.w, tex.h, plm_get_framerate(plm), plm_get_samplerate(plm), played);
            done = true;
        }
    }
    if (audio_) audio_->streamClear();
    if (tex.id) glDeleteTextures(1, &tex.id);
    plm_destroy(plm);
    return !quit;
}
