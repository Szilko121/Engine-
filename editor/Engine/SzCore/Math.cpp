#include "SzCore/Math.h"

namespace sz {
bool Inverse(const Mat4& in, Mat4& out) {
    double a[4][8];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) { a[r][c] = in.at(r, c); a[r][4 + c] = (r == c) ? 1.0 : 0.0; }
    for (int i = 0; i < 4; ++i) {
        int piv = i;
        for (int r = i + 1; r < 4; ++r) if (std::fabs(a[r][i]) > std::fabs(a[piv][i])) piv = r;
        if (std::fabs(a[piv][i]) < 1e-14) return false;
        if (piv != i) for (int c = 0; c < 8; ++c) std::swap(a[i][c], a[piv][c]);
        double d = a[i][i];
        for (int c = 0; c < 8; ++c) a[i][c] /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == i) continue;
            double f = a[r][i];
            if (f != 0.0) for (int c = 0; c < 8; ++c) a[r][c] -= f * a[i][c];
        }
    }
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) out.at(r, c) = (float)a[r][4 + c];
    return true;
}

Mat4 Translation(Vec3 t) { Mat4 r = Mat4::Identity(); r.at(0, 3) = t.x; r.at(1, 3) = t.y; r.at(2, 3) = t.z; return r; }
Mat4 Scaling(Vec3 s) { Mat4 r = Mat4::Identity(); r.at(0, 0) = s.x; r.at(1, 1) = s.y; r.at(2, 2) = s.z; return r; }

Mat4 RotationEuler(Vec3 e) {
    float cx = std::cos(e.x * kDeg2Rad), sx = std::sin(e.x * kDeg2Rad);
    float cy = std::cos(e.y * kDeg2Rad), sy = std::sin(e.y * kDeg2Rad);
    float cz = std::cos(e.z * kDeg2Rad), sz = std::sin(e.z * kDeg2Rad);
    Mat4 r = Mat4::Identity();               // R = Ry * Rx * Rz
    r.at(0, 0) = cy * cz + sy * sx * sz;  r.at(0, 1) = -cy * sz + sy * sx * cz; r.at(0, 2) = sy * cx;
    r.at(1, 0) = cx * sz;                 r.at(1, 1) = cx * cz;                 r.at(1, 2) = -sx;
    r.at(2, 0) = -sy * cz + cy * sx * sz; r.at(2, 1) = sy * sz + cy * sx * cz;  r.at(2, 2) = cy * cx;
    return r;
}

Mat4 RotationAxisAngle(Vec3 axis, float a) {
    Vec3 k = Normalize(axis);
    float c = std::cos(a), s = std::sin(a), t = 1 - c;
    Mat4 r = Mat4::Identity();
    r.at(0, 0) = t * k.x * k.x + c;       r.at(0, 1) = t * k.x * k.y - s * k.z; r.at(0, 2) = t * k.x * k.z + s * k.y;
    r.at(1, 0) = t * k.x * k.y + s * k.z; r.at(1, 1) = t * k.y * k.y + c;       r.at(1, 2) = t * k.y * k.z - s * k.x;
    r.at(2, 0) = t * k.x * k.z - s * k.y; r.at(2, 1) = t * k.y * k.z + s * k.x; r.at(2, 2) = t * k.z * k.z + c;
    return r;
}

Mat4 TRS(Vec3 pos, Vec3 euler, Vec3 scale) {
    Mat4 r = RotationEuler(euler);
    for (int c = 0; c < 3; ++c) for (int rr = 0; rr < 3; ++rr) r.at(rr, c) *= scale[c];
    r.at(0, 3) = pos.x; r.at(1, 3) = pos.y; r.at(2, 3) = pos.z;
    return r;
}

Vec3 EulerFromRotation(const Mat4& R) {
    float x, y, z;
    float r12 = Clamp(R.at(1, 2), -1.0f, 1.0f);
    x = std::asin(-r12);
    if (std::fabs(r12) < 0.99999f) { y = std::atan2(R.at(0, 2), R.at(2, 2)); z = std::atan2(R.at(1, 0), R.at(1, 1)); }
    else { z = 0.0f; y = std::atan2(-R.at(2, 0), R.at(0, 0)); }   // gimbal lock
    return {x * kRad2Deg, y * kRad2Deg, z * kRad2Deg};
}

void Decompose(const Mat4& m, Vec3& pos, Vec3& euler, Vec3& scale) {
    pos = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    Vec3 c0 = m.Column(0), c1 = m.Column(1), c2 = m.Column(2);
    scale = {Length(c0), Length(c1), Length(c2)};
    if (Dot(Cross(c0, c1), c2) < 0) scale.x = -scale.x;       // mirrored
    Mat4 R = Mat4::Identity();
    for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) R.at(r, c) = std::fabs(scale[c]) > 1e-12f ? m.at(r, c) / scale[c] : (r == c ? 1.0f : 0.0f);
    euler = EulerFromRotation(R);
}

Mat4 PerspectiveLH(float fov, float aspect, float zn, float zf) {
    float f = 1.0f / std::tan(fov * 0.5f);
    Mat4 r{};
    r.at(0, 0) = f / aspect; r.at(1, 1) = f;
    r.at(2, 2) = zf / (zf - zn); r.at(2, 3) = -zn * zf / (zf - zn); r.at(3, 2) = 1.0f;
    return r;
}
Mat4 OrthoLH(float w, float h, float zn, float zf) {
    Mat4 r = Mat4::Identity();
    r.at(0, 0) = 2.0f / w; r.at(1, 1) = 2.0f / h; r.at(2, 2) = 1.0f / (zf - zn); r.at(2, 3) = -zn / (zf - zn);
    return r;
}
Mat4 LookAtLH(Vec3 eye, Vec3 target, Vec3 up) {
    Vec3 z = Normalize(target - eye), x = Normalize(Cross(up, z)), y = Cross(z, x);
    Mat4 r = Mat4::Identity();
    r.at(0, 0) = x.x; r.at(0, 1) = x.y; r.at(0, 2) = x.z; r.at(0, 3) = -Dot(x, eye);
    r.at(1, 0) = y.x; r.at(1, 1) = y.y; r.at(1, 2) = y.z; r.at(1, 3) = -Dot(y, eye);
    r.at(2, 0) = z.x; r.at(2, 1) = z.y; r.at(2, 2) = z.z; r.at(2, 3) = -Dot(z, eye);
    return r;
}

Mat4 NormalMatrix(const Mat4& w) {
    Mat4 inv, r = Mat4::Identity(), upper = w;
    upper.at(0, 3) = upper.at(1, 3) = upper.at(2, 3) = 0;
    if (!Inverse(upper, inv)) return r;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.at(i, j) = inv.at(j, i);
    return r;
}

AABB TransformAABB(const AABB& b, const Mat4& m) {
    AABB o;
    if (!b.IsValid()) return o;
    for (int i = 0; i < 8; ++i)
        o.Encapsulate(TransformPoint(m, {(i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z}));
    return o;
}
Ray TransformRay(const Ray& r, const Mat4& m) { return {TransformPoint(m, r.o), TransformVector(m, r.d)}; }

bool RayAABB(const Ray& r, const AABB& b, float& tNear) {
    float t0 = 0.0f, t1 = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i) {
        float o = r.o[i], d = r.d[i];
        if (std::fabs(d) < 1e-12f) { if (o < b.min[i] || o > b.max[i]) return false; continue; }
        float inv = 1.0f / d, ta = (b.min[i] - o) * inv, tb = (b.max[i] - o) * inv;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta); t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    tNear = t0;
    return true;
}
bool RayPlane(const Ray& r, Vec3 p, Vec3 n, float& t) {
    float den = Dot(n, r.d);
    if (std::fabs(den) < 1e-9f) return false;
    t = Dot(n, p - r.o) / den;
    return true;
}
bool RayTriangle(const Ray& r, Vec3 a, Vec3 b, Vec3 c, float& t) {
    Vec3 e1 = b - a, e2 = c - a, p = Cross(r.d, e2);
    float det = Dot(e1, p);
    if (std::fabs(det) < 1e-12f) return false;
    float inv = 1.0f / det; Vec3 s = r.o - a;
    float u = Dot(s, p) * inv; if (u < 0.0f || u > 1.0f) return false;
    Vec3 q = Cross(s, e1);
    float v = Dot(r.d, q) * inv; if (v < 0.0f || u + v > 1.0f) return false;
    t = Dot(e2, q) * inv;
    return t > 0.0f;
}
bool ClosestLineParamToRay(Vec3 lo, Vec3 ld, const Ray& r, float& t) {
    Vec3 w0 = lo - r.o;
    float a = Dot(ld, ld), b = Dot(ld, r.d), c = Dot(r.d, r.d), d = Dot(ld, w0), e = Dot(r.d, w0);
    float den = a * c - b * b;
    if (std::fabs(den) < 1e-8f * a * c) return false;
    t = (b * e - c * d) / den;
    return true;
}
float DistancePointSegment2D(Vec2 p, Vec2 a, Vec2 b) {
    float vx = b.x - a.x, vy = b.y - a.y, wx = p.x - a.x, wy = p.y - a.y;
    float l2 = vx * vx + vy * vy;
    float t = l2 > 1e-12f ? Clamp((wx * vx + wy * vy) / l2, 0.0f, 1.0f) : 0.0f;
    float dx = p.x - (a.x + t * vx), dy = p.y - (a.y + t * vy);
    return std::sqrt(dx * dx + dy * dy);
}
Ray ScreenToRay(Vec2 px, Vec2 vp, const Mat4& invVP) {
    float nx = px.x / vp.x * 2.0f - 1.0f, ny = 1.0f - px.y / vp.y * 2.0f;
    Vec3 n, f; float w;
    ProjectPoint(invVP, {nx, ny, 0.0f}, n, w);
    ProjectPoint(invVP, {nx, ny, 1.0f}, f, w);
    return {n, Normalize(f - n)};
}
bool WorldToScreen(const Mat4& vp, Vec3 p, Vec2 size, Vec2& out) {
    Vec3 c; float w;
    if (!ProjectPoint(vp, p, c, w) || w <= 0.0f) return false;
    out = {(c.x * 0.5f + 0.5f) * size.x, (0.5f - c.y * 0.5f) * size.y};
    return true;
}
} // namespace sz
