// Eenvoudige OpenGL-renderer: statische batches per texture, alpha-test, mist.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "assets.h"
#include "mathx.h"
#include "world.h"

#ifdef VR_GL_DESKTOP
#include <OpenGL/gl3.h>
#else
#include <GLES3/gl3.h>
#endif

class Renderer {
public:
    bool init(std::string& err);
    // Zet batches over naar de GPU. Geeft een handle-lijst terug voor tekenen.
    struct GpuBatch { GLuint vao = 0, vbo = 0, tex = 0; GLsizei count = 0; bool glass = false, translucent = false, additive = false;
                      std::vector<uint32_t> chunkStart; };  // leeg = alles tekenen (zie Batch::chunkStart)
    // Kijkafstand: alleen baanstukken a0..a1 en b0..b1 (b0 > b1 = geen tweede stuk) tekenen; off() = alles
    void setChunkWindow(int a0, int a1, int b0, int b1) { win_[0] = a0; win_[1] = a1; win_[2] = b0; win_[3] = b1; winOn_ = true; }
    void clearChunkWindow() { winOn_ = false; }
    std::vector<GpuBatch> upload(const Archive& ar, const std::vector<const Batch*>& batches);
    void begin(int w, int h, const Mat4& viewProj, const Vec3& fogColor, float fogStart, float fogEnd);
    void draw(const std::vector<GpuBatch>& list, const Mat4& model, const float* tint = nullptr);  // tint: rgba-vermenigvuldiging
    void scissor(int x, int y, int w, int h);  // in pixels, y vanaf onder; w <= 0 = uit
    void drawSky(const std::vector<GpuBatch>& sky, const Vec3& camPos);
    // HUD: zonder diepte, met alfa uit de vertexkleur (overlay.pcx-meshes)
    void beginHud();
    void drawHud(const std::vector<GpuBatch>& list, const Mat4& mvp, const float tint[4]);
    void endHud();
    void hudDepth(bool on);  // dieptebuffer voor HUD-modellen (wist hem bij aanzetten)
    // Eén batch die elk frame opnieuw gevuld wordt (tekst)
    void updateDynamic(GpuBatch& g, const Archive& ar, const std::string& tex, const std::vector<DrawVert>& verts);
    GLuint texture(const Archive& ar, const std::string& name);
    GLuint uploadImage(const Image& img, bool nearest = false);  // eigen RGBA-plaatje (radarkaart, vlag)
    void release(std::vector<GpuBatch>& list);  // GPU-buffers vrijgeven (textures blijven in de cache)
    void deleteTexture(GLuint t);
private:
    int win_[4] = {0, -1, 0, -1};
    bool winOn_ = false;
    GLuint prog_ = 0, white_ = 0;
    GLint uHud_ = -1;
    GLint uMvp_ = -1, uModel_ = -1, uTint_ = -1, uFog_ = -1, uFogRange_ = -1, uVertAlpha_ = -1;
    Mat4 viewProj_;
    float fogStart_ = 0, fogEnd_ = 1;
    std::map<std::string, GLuint> texCache_;
};
