// Kleine vector/matrix-hulp. Matrices kolom-major (zoals OpenGL).
#pragma once
#include <cmath>

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3() = default;
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
};
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(const Vec3& a) { float l = length(a); return l > 1e-6f ? a * (1.0f / l) : Vec3(0, 0, 0); }

struct Mat4 {
    float m[16];
    static Mat4 identity() {
        Mat4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r;
    }
    Mat4 operator*(const Mat4& b) const {
        Mat4 r{};
        for (int c = 0; c < 4; c++)
            for (int rr = 0; rr < 4; rr++) {
                float s = 0;
                for (int k = 0; k < 4; k++) s += m[k * 4 + rr] * b.m[c * 4 + k];
                r.m[c * 4 + rr] = s;
            }
        return r;
    }
    static Mat4 perspective(float fovy, float aspect, float n, float f) {
        Mat4 r{}; float t = 1.0f / std::tan(fovy / 2);
        r.m[0] = t / aspect; r.m[5] = t; r.m[10] = (f + n) / (n - f); r.m[11] = -1;
        r.m[14] = 2 * f * n / (n - f); return r;
    }
    static Mat4 lookAt(const Vec3& eye, const Vec3& at, const Vec3& up) {
        Vec3 f = normalize(at - eye), s = normalize(cross(f, up)), u = cross(s, f);
        Mat4 r = identity();
        r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z;
        r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z;
        r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
        r.m[12] = -dot(s, eye); r.m[13] = -dot(u, eye); r.m[14] = dot(f, eye);
        return r;
    }
    // Basis uit drie assen (kolommen) plus translatie.
    // Orthografisch: x 0..w naar rechts, y 0..h naar beneden (schermpixels); z 0..64 → diepte
    // (kleiner = dichterbij, zoals de HUD-diepte in overlay.ini)
    static Mat4 screen(float w, float h) {
        Mat4 r{}; r.m[0] = 2 / w; r.m[5] = -2 / h; r.m[10] = 1.f / 32.f; r.m[12] = -1; r.m[13] = 1; r.m[14] = -1;
        r.m[15] = 1; return r;
    }
    static Mat4 basis(const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& t) {
        Mat4 r = identity();
        r.m[0] = x.x; r.m[1] = x.y; r.m[2] = x.z;
        r.m[4] = y.x; r.m[5] = y.y; r.m[6] = y.z;
        r.m[8] = z.x; r.m[9] = z.y; r.m[10] = z.z;
        r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
        return r;
    }
};
