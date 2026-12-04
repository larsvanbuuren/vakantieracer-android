#include <algorithm>
#include "gfx.h"

#include <SDL.h>

#include <cstdio>

// Precisie (GLES): de vertex-shader rekent met wereldcoördinaten tot ~43000 → highp verplicht. Mali-GPU's
// (o.a. Dimensity 8200 / Mali-G610 in de 8849 Tank X) voeren mediump echt uit als 16 bit; daar verdween de
// weg. Adreno (Retroid) rekende in de vertex-shader toch al 32 bit. Fragment-shader blijft mediump, behalve
// de mistafstand (vDist, uFogRange; de lucht gebruikt 1e8 → in 16 bit oneindig).
#ifdef VR_GL_DESKTOP
static const char* kHeaderVs = "#version 330 core\n";
static const char* kHeaderFs = "#version 330 core\n";
#else
static const char* kHeaderVs = "#version 300 es\nprecision highp float;\n";
static const char* kHeaderFs = "#version 300 es\nprecision mediump float;\n";
#endif

static const char* kVs = R"(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;
uniform mat4 uMvp;
uniform mat4 uModel;
out vec2 vUv;
out vec4 vColor;
out float vDist;
void main() {
    vUv = aUv;
    vColor = aColor;
    gl_Position = uMvp * vec4(aPos, 1.0);
    vDist = gl_Position.w;
}
)";

static const char* kFs = R"(
in vec2 vUv;
in vec4 vColor;
in highp float vDist;
uniform sampler2D uTex;
uniform vec4 uTint;
uniform vec3 uFog;
uniform highp vec2 uFogRange;
uniform int uHud;
uniform int uVertAlpha;  // 1: doorschijnend, alfa uit de vertexkleur (bonussen)
out vec4 frag;
void main() {
    if (uHud != 0) {  // HUD: vertexkleur incl. alfa, geen mist
        vec4 h = texture(uTex, vUv) * vColor * uTint;
        if (h.a < 0.01) discard;
        frag = h;
        return;
    }
    vec4 t = texture(uTex, vUv);
    if (uVertAlpha == 0 && t.a * uTint.a < 0.5 && uTint.a > 0.99) discard;   // sleutelkleur = doorzichtig
    vec4 c = t * uTint * vec4(vColor.rgb, 1.0);  // vertexkleur = voorgebakken licht
    if (uVertAlpha != 0) { c.a = vColor.a * t.a; if (c.a < 0.01) discard; }  // zachte randen (rook)
    highp float f = clamp((vDist - uFogRange.x) / (uFogRange.y - uFogRange.x), 0.0, 1.0);
    frag = vec4(mix(c.rgb, uFog, f), c.a);
}
)";

static GLuint compile(GLenum type, const char* src, std::string& err) {
    GLuint s = glCreateShader(type);
    const char* parts[2] = {type == GL_VERTEX_SHADER ? kHeaderVs : kHeaderFs, src};
    glShaderSource(s, 2, parts, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(s, sizeof log, nullptr, log);
        err = std::string("shaderfout: ") + log;
    }
    return s;
}

bool Renderer::init(std::string& err) {
    GLuint vs = compile(GL_VERTEX_SHADER, kVs, err);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFs, err);
    if (!err.empty()) return false;
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs); glAttachShader(prog_, fs);
    glLinkProgram(prog_);
    GLint ok = 0; glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) { err = "shader link mislukt"; return false; }
    uMvp_ = glGetUniformLocation(prog_, "uMvp");
    uModel_ = glGetUniformLocation(prog_, "uModel");
    uTint_ = glGetUniformLocation(prog_, "uTint");
    uVertAlpha_ = glGetUniformLocation(prog_, "uVertAlpha");
    uFog_ = glGetUniformLocation(prog_, "uFog");
    uFogRange_ = glGetUniformLocation(prog_, "uFogRange");
    uHud_ = glGetUniformLocation(prog_, "uHud");
    uint8_t px[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_);
    glBindTexture(GL_TEXTURE_2D, white_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    return true;
}

GLuint Renderer::uploadImage(const Image& img, bool nearest) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.w, img.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

GLuint Renderer::texture(const Archive& ar, const std::string& name) {
    std::string key = lower(name);
    auto it = texCache_.find(key);
    if (it != texCache_.end()) return it->second;
    Image img;
    GLuint t = white_;
    // "<naam>#glow": gloeimasker voor lichtjes (zwarte achtergrond in s_sfx): wit, alfa = helderheid van de pixel
    bool glow = key.size() > 5 && key.compare(key.size() - 5, 5, "#glow") == 0;
    std::string file = glow ? name.substr(0, name.size() - 5) : name;
    if (loadImage(ar, file, img)) {
        if (glow)
            for (size_t i = 0; i < img.rgba.size(); i += 4) {
                uint8_t m = std::max({img.rgba[i], img.rgba[i + 1], img.rgba[i + 2]});
                img.rgba[i] = img.rgba[i + 1] = img.rgba[i + 2] = 255;
                img.rgba[i + 3] = m;
            }
        // Kleur van doorzichtige pixels vervangen door gemiddelde buurkleur is netter;
        // voor nu: zwart, zodat randen bij mipmaps niet roze worden.
        if (!glow)
            for (size_t i = 0; i < img.rgba.size(); i += 4)
                if (img.rgba[i + 3] == 0) img.rgba[i] = img.rgba[i + 1] = img.rgba[i + 2] = 0;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.w, img.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "texture niet gevonden: %s\n", name.c_str());
    }
    texCache_[key] = t;
    return t;
}

std::vector<Renderer::GpuBatch> Renderer::upload(const Archive& ar, const std::vector<const Batch*>& batches) {
    std::vector<GpuBatch> out;
    for (const Batch* b : batches) {
        if (b->verts.empty()) continue;
        GpuBatch g;
        g.glass = b->glass;
        g.translucent = b->translucent;
        g.additive = b->additive;
        g.tex = b->texture.empty() ? white_ : texture(ar, b->texture);
        g.count = (GLsizei)b->verts.size();
        g.chunkStart = b->chunkStart;
        glGenVertexArrays(1, &g.vao);
        glBindVertexArray(g.vao);
        glGenBuffers(1, &g.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
        glBufferData(GL_ARRAY_BUFFER, b->verts.size() * sizeof(DrawVert), b->verts.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(DrawVert), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(DrawVert), (void*)(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(DrawVert), (void*)(5 * sizeof(float)));
        out.push_back(g);
    }
    glBindVertexArray(0);
    return out;
}

void Renderer::begin(int w, int h, const Mat4& viewProj, const Vec3& fog, float fogStart, float fogEnd) {
    viewProj_ = viewProj;
    glViewport(0, 0, w, h);
    glClearColor(fog.x, fog.y, fog.z, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);  // originele modellen zijn niet consequent qua draairichting
    glUseProgram(prog_);
    glUniform3f(uFog_, fog.x, fog.y, fog.z);
    glUniform2f(uFogRange_, fogStart, fogEnd);
    glUniform1i(uHud_, 0);
    fogStart_ = fogStart; fogEnd_ = fogEnd;
}

void Renderer::beginHud() {
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog_);
    glUniform1i(uHud_, 1);
}

void Renderer::drawHud(const std::vector<GpuBatch>& list, const Mat4& mvp, const float tint[4]) {
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp.m);
    glUniformMatrix4fv(uModel_, 1, GL_FALSE, mvp.m);
    glUniform4f(uTint_, tint[0], tint[1], tint[2], tint[3]);
    for (const auto& g : list) {
        glBindTexture(GL_TEXTURE_2D, g.tex);
        glBindVertexArray(g.vao);
        glDrawArrays(GL_TRIANGLES, 0, g.count);
    }
    glBindVertexArray(0);
}

void Renderer::hudDepth(bool on) {
    if (on) {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        glClear(GL_DEPTH_BUFFER_BIT);
    } else {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LESS);
    }
}

void Renderer::endHud() {
    glDepthFunc(GL_LESS);
    glUniform1i(uHud_, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::updateDynamic(GpuBatch& g, const Archive& ar, const std::string& tex, const std::vector<DrawVert>& verts) {
    if (!g.vao) {
        glGenVertexArrays(1, &g.vao);
        glBindVertexArray(g.vao);
        glGenBuffers(1, &g.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(DrawVert), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(DrawVert), (void*)(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(DrawVert), (void*)(5 * sizeof(float)));
        g.tex = tex.empty() ? white_ : texture(ar, tex);  // leeg = effen kleur
    }
    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(DrawVert), verts.data(), GL_DYNAMIC_DRAW);
    g.count = (GLsizei)verts.size();
    glBindVertexArray(0);
}

void Renderer::drawSky(const std::vector<GpuBatch>& sky, const Vec3& camPos) {
    // Lucht: reist mee met de camera, zonder diepte en zonder mist, als eerste getekend.
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glUniform2f(uFogRange_, 1e8f, 2e8f);
    draw(sky, Mat4::basis({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, camPos));
    glUniform2f(uFogRange_, fogStart_, fogEnd_);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::scissor(int x, int y, int w, int h) {
    if (w <= 0) { glDisable(GL_SCISSOR_TEST); return; }
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
}

void Renderer::draw(const std::vector<GpuBatch>& list, const Mat4& model, const float* tint) {
    Mat4 mvp = viewProj_ * model;
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp.m);
    glUniformMatrix4fv(uModel_, 1, GL_FALSE, model.m);
    for (int pass = 0; pass < 2; pass++)  // eerst ondoorzichtig, dan glas
        for (const auto& g : list) {
            bool late = g.glass || g.translucent;
            if (late != (pass == 1)) continue;
            if (g.translucent) {  // doorschijnend: menging, diepte wel testen maar niet schrijven
                glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, g.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_FALSE);
                glUniform1i(uVertAlpha_, 1);
                if (tint) glUniform4f(uTint_, tint[0], tint[1], tint[2], 1);
                else glUniform4f(uTint_, 1, 1, 1, 1);
            } else if (g.glass) {
                glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                glUniform4f(uTint_, 0.12f, 0.16f, 0.2f, 0.7f);
            } else {
                glDisable(GL_BLEND);
                if (tint) glUniform4f(uTint_, tint[0], tint[1], tint[2], 1);
                else glUniform4f(uTint_, 1, 1, 1, 1);
            }
            glBindTexture(GL_TEXTURE_2D, g.tex);
            glBindVertexArray(g.vao);
            if (winOn_ && g.chunkStart.size() >= 2) {
                const auto& cs = g.chunkStart;
                int n = (int)cs.size() - 2;  // aantal baanstukken
                auto range = [&](uint32_t from, uint32_t to) { if (to > from) glDrawArrays(GL_TRIANGLES, (GLint)from, (GLsizei)(to - from)); };
                range(cs[0], cs[1]);  // altijd
                for (int r = 0; r < 2; r++) {
                    int a = std::max(0, win_[r * 2]), b = std::min(n - 1, win_[r * 2 + 1]);
                    if (a <= b) range(cs[a + 1], cs[b + 2]);
                }
            } else glDrawArrays(GL_TRIANGLES, 0, g.count);
            if (g.translucent) { glUniform1i(uVertAlpha_, 0); glDepthMask(GL_TRUE); }
        }
    glDisable(GL_BLEND);
    glBindVertexArray(0);
}

void Renderer::release(std::vector<GpuBatch>& list) {
    for (auto& g : list) {
        if (g.vbo) glDeleteBuffers(1, &g.vbo);
        if (g.vao) glDeleteVertexArrays(1, &g.vao);
    }
    list.clear();
}

void Renderer::deleteTexture(GLuint t) {
    if (t && t != white_) glDeleteTextures(1, &t);
}
