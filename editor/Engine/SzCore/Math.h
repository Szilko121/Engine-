#pragma once
// Conventions (match Unity): left-handed, Y up, +Z forward. Column-vector math (M * v),
// column-major storage m[col*4+row] -> uploads directly to HLSL float4x4 (column_major default).
// Euler angles in degrees, rotation order: Z, then X, then Y (R = Ry * Rx * Rz).
#include <cmath>
#include <algorithm>
#include <limits>

namespace sz {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;

struct Vec2 { float x = 0, y = 0; };
struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator+(Vec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(Vec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3& operator+=(Vec3 o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(Vec3 o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    bool operator==(const Vec3&) const = default;
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
};
inline Vec3 operator*(float s, Vec3 v) { return v * s; }
struct Vec4 { float x = 0, y = 0, z = 0, w = 0; bool operator==(const Vec4&) const = default; };

inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
inline Vec3 Normalize(Vec3 a) { float l = Length(a); return l > 1e-20f ? a / l : Vec3{}; }
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline Vec3 Lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline bool NearlyEqual(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
inline bool NearlyEqual(Vec3 a, Vec3 b, float eps = 1e-4f) { return NearlyEqual(a.x, b.x, eps) && NearlyEqual(a.y, b.y, eps) && NearlyEqual(a.z, b.z, eps); }

struct Mat4 {
    float m[16];
    static Mat4 Identity() { Mat4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f; return r; }
    float& at(int r, int c) { return m[c * 4 + r]; }
    float at(int r, int c) const { return m[c * 4 + r]; }
    Vec3 Column(int c) const { return {m[c * 4], m[c * 4 + 1], m[c * 4 + 2]}; }
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.at(rr, k) * b.at(k, c);
            r.at(rr, c) = s;
        }
    return r;
}
inline Vec3 TransformPoint(const Mat4& M, Vec3 p) {
    return {M.at(0, 0) * p.x + M.at(0, 1) * p.y + M.at(0, 2) * p.z + M.at(0, 3),
            M.at(1, 0) * p.x + M.at(1, 1) * p.y + M.at(1, 2) * p.z + M.at(1, 3),
            M.at(2, 0) * p.x + M.at(2, 1) * p.y + M.at(2, 2) * p.z + M.at(2, 3)};
}
inline Vec3 TransformVector(const Mat4& M, Vec3 v) {
    return {M.at(0, 0) * v.x + M.at(0, 1) * v.y + M.at(0, 2) * v.z,
            M.at(1, 0) * v.x + M.at(1, 1) * v.y + M.at(1, 2) * v.z,
            M.at(2, 0) * v.x + M.at(2, 1) * v.y + M.at(2, 2) * v.z};
}
// Projective transform with perspective divide. Returns false if w ~ 0.
inline bool ProjectPoint(const Mat4& M, Vec3 p, Vec3& out, float& w) {
    float x = M.at(0, 0) * p.x + M.at(0, 1) * p.y + M.at(0, 2) * p.z + M.at(0, 3);
    float y = M.at(1, 0) * p.x + M.at(1, 1) * p.y + M.at(1, 2) * p.z + M.at(1, 3);
    float z = M.at(2, 0) * p.x + M.at(2, 1) * p.y + M.at(2, 2) * p.z + M.at(2, 3);
    w = M.at(3, 0) * p.x + M.at(3, 1) * p.y + M.at(3, 2) * p.z + M.at(3, 3);
    if (std::fabs(w) < 1e-12f) return false;
    out = {x / w, y / w, z / w};
    return true;
}

// Gauss-Jordan with partial pivoting. Returns false if singular.
bool Inverse(const Mat4& in, Mat4& out);
Mat4 Translation(Vec3 t);
Mat4 Scaling(Vec3 s);
Mat4 RotationEuler(Vec3 eulerDeg);
Mat4 RotationAxisAngle(Vec3 axis, float radians);
Mat4 TRS(Vec3 pos, Vec3 eulerDeg, Vec3 scale);
Vec3 EulerFromRotation(const Mat4& pureRotation);
void Decompose(const Mat4& m, Vec3& pos, Vec3& eulerDeg, Vec3& scale);
Mat4 PerspectiveLH(float fovYRadians, float aspect, float zn, float zf);
Mat4 OrthoLH(float width, float height, float zn, float zf);
Mat4 LookAtLH(Vec3 eye, Vec3 target, Vec3 up);
// Inverse-transpose of the upper-left 3x3 block, padded to Mat4 (for normals).
Mat4 NormalMatrix(const Mat4& world);

struct Ray { Vec3 o, d; };
struct AABB {
    Vec3 min{1e30f, 1e30f, 1e30f}, max{-1e30f, -1e30f, -1e30f};
    bool IsValid() const { return min.x <= max.x; }
    void Encapsulate(Vec3 p) { min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)}; max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)}; }
    void Merge(const AABB& b) { if (b.IsValid()) { Encapsulate(b.min); Encapsulate(b.max); } }
    Vec3 Center() const { return (min + max) * 0.5f; }
    Vec3 Extents() const { return (max - min) * 0.5f; }
};
AABB TransformAABB(const AABB& b, const Mat4& m);
Ray TransformRay(const Ray& r, const Mat4& m);          // direction not normalized: t stays comparable
bool RayAABB(const Ray& r, const AABB& b, float& tNear); // slab test, tNear >= 0 (origin inside -> 0)
bool RayPlane(const Ray& r, Vec3 point, Vec3 normal, float& t);
bool RayTriangle(const Ray& r, Vec3 a, Vec3 b, Vec3 c, float& t);   // Moeller-Trumbore, double sided, t > 0
// Closest point on infinite line (lo + ld*t) to ray r; returns t on the line. False if parallel.
bool ClosestLineParamToRay(Vec3 lo, Vec3 ld, const Ray& r, float& t);
float DistancePointSegment2D(Vec2 p, Vec2 a, Vec2 b);
// Screen space (pixels, origin top-left of viewport) -> world ray.
Ray ScreenToRay(Vec2 px, Vec2 viewportSize, const Mat4& invViewProj);
bool WorldToScreen(const Mat4& viewProj, Vec3 world, Vec2 viewportSize, Vec2& out);
} // namespace sz
