#include "SzScene/Primitives.h"
#include <random>

namespace sz {
namespace {
Vec3 P(const Vertex& v) { return {v.px, v.py, v.pz}; }
Vec3 N(const Vertex& v) { return {v.nx, v.ny, v.nz}; }

void Finish(MeshData& m) {
    std::vector<u32> out; out.reserve(m.indices.size());
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        u32 a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
        Vec3 pa = P(m.vertices[a]), pb = P(m.vertices[b]), pc = P(m.vertices[c]);
        Vec3 cr = Cross(pb - pa, pc - pa);
        if (Length(cr) < 1e-10f) continue;                       // drop degenerate (sphere poles)
        Vec3 n = N(m.vertices[a]) + N(m.vertices[b]) + N(m.vertices[c]);
        if (Dot(cr, n) < 0) std::swap(b, c);                     // cross(b-a,c-a) must face outward => CW in LH
        out.push_back(a); out.push_back(b); out.push_back(c);
    }
    m.indices = std::move(out);
    for (auto& v : m.vertices) m.bounds.Encapsulate(P(v));
}
void Quad(MeshData& m, Vec3 c, Vec3 u, Vec3 v, Vec3 n) {
    u32 b = (u32)m.vertices.size();
    Vec3 p[4] = {c - u * 0.5f - v * 0.5f, c + u * 0.5f - v * 0.5f, c + u * 0.5f + v * 0.5f, c - u * 0.5f + v * 0.5f};
    float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    for (int i = 0; i < 4; ++i) m.vertices.push_back({p[i].x, p[i].y, p[i].z, n.x, n.y, n.z, uv[i][0], uv[i][1]});
    for (u32 k : {0u, 1u, 2u, 0u, 2u, 3u}) m.indices.push_back(b + k);
}
MeshData Cube() {
    MeshData m;
    Quad(m, {0.5f, 0, 0}, {0, 0, 1}, {0, 1, 0}, {1, 0, 0});   Quad(m, {-0.5f, 0, 0}, {0, 0, 1}, {0, 1, 0}, {-1, 0, 0});
    Quad(m, {0, 0.5f, 0}, {1, 0, 0}, {0, 0, 1}, {0, 1, 0});   Quad(m, {0, -0.5f, 0}, {1, 0, 0}, {0, 0, 1}, {0, -1, 0});
    Quad(m, {0, 0, 0.5f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});   Quad(m, {0, 0, -0.5f}, {1, 0, 0}, {0, 1, 0}, {0, 0, -1});
    Finish(m); return m;
}
MeshData Sphere() {
    MeshData m; const int lat = 16, lon = 32;
    for (int i = 0; i <= lat; ++i)
        for (int j = 0; j <= lon; ++j) {
            float th = kPi * i / lat, ph = 2 * kPi * j / lon;
            Vec3 n = {std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)};
            m.vertices.push_back({n.x * 0.5f, n.y * 0.5f, n.z * 0.5f, n.x, n.y, n.z, (float)j / lon, (float)i / lat});
        }
    for (int i = 0; i < lat; ++i)
        for (int j = 0; j < lon; ++j) {
            u32 a = i * (lon + 1) + j, b = (i + 1) * (lon + 1) + j, c = b + 1, d = a + 1;
            for (u32 k : {a, b, c, a, c, d}) m.indices.push_back(k);
        }
    Finish(m); return m;
}
MeshData Plane() {
    MeshData m;
    Quad(m, {0, 0, 0}, {10, 0, 0}, {0, 0, 10}, {0, 1, 0});
    Finish(m); m.bounds.min.y -= 0.01f; m.bounds.max.y += 0.01f;   // padding so picking works on a flat mesh
    return m;
}
MeshData Cylinder() {
    MeshData m; const int seg = 32; const float r = 0.5f, h = 1.0f;
    for (int i = 0; i <= seg; ++i) {
        float a = 2 * kPi * i / seg, cx = std::cos(a), sz = std::sin(a);
        m.vertices.push_back({cx * r, h, sz * r, cx, 0, sz, (float)i / seg, 0});
        m.vertices.push_back({cx * r, -h, sz * r, cx, 0, sz, (float)i / seg, 1});
    }
    for (int i = 0; i < seg; ++i) { u32 a = i * 2, b = a + 1, c = a + 3, d = a + 2; for (u32 k : {a, b, c, a, c, d}) m.indices.push_back(k); }
    for (int cap = 0; cap < 2; ++cap) {
        float y = cap == 0 ? h : -h, ny = cap == 0 ? 1.0f : -1.0f; u32 base = (u32)m.vertices.size();
        m.vertices.push_back({0, y, 0, 0, ny, 0, 0.5f, 0.5f});
        for (int i = 0; i <= seg; ++i) { float a = 2 * kPi * i / seg; m.vertices.push_back({std::cos(a) * r, y, std::sin(a) * r, 0, ny, 0, 0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)}); }
        for (int i = 0; i < seg; ++i) { m.indices.push_back(base); m.indices.push_back(base + 1 + i); m.indices.push_back(base + 2 + i); }
    }
    Finish(m); return m;
}
void AddTriangle(MeshData& m, Vec3 a, Vec3 b, Vec3 c, Vec2 ua, Vec2 ub, Vec2 uc) {
    const Vec3 normal = Normalize(Cross(b - a, c - a));
    if (Length(normal) < 0.01f) return;
    const u32 base = static_cast<u32>(m.vertices.size());
    for (const auto& [p, uv] : {std::pair{a,ua}, std::pair{b,ub}, std::pair{c,uc}})
        m.vertices.push_back({p.x,p.y,p.z,normal.x,normal.y,normal.z,uv.x,uv.y});
    m.indices.insert(m.indices.end(), {base,base+1,base+2});
}
MeshData PalmTrunk() {
    MeshData m;
    constexpr int rings=18, sides=20;
    for (int ring=0; ring<=rings; ++ring) {
        const float t=static_cast<float>(ring)/rings;
        const float radius=0.205f*(1.0f-0.48f*t);
        const float centerX=0.045f*std::sin(t*3.2f), centerZ=0.03f*std::sin(t*4.1f+0.6f);
        for (int side=0; side<=sides; ++side) {
            const float a=2.0f*kPi*side/sides;
            const float ridge=1.0f+0.035f*std::sin(a*7.0f+ring*1.9f)+0.018f*std::sin(a*13.0f-ring*0.8f);
            const float r=radius*ridge;
            const Vec3 p{centerX+r*std::cos(a),t,centerZ+r*std::sin(a)};
            const Vec3 n=Normalize(Vec3{std::cos(a),0.12f,std::sin(a)});
            m.vertices.push_back({p.x,p.y,p.z,n.x,n.y,n.z,side/static_cast<float>(sides),t*9.0f});
        }
    }
    for (int ring=0; ring<rings; ++ring) for (int side=0; side<sides; ++side) {
        const u32 a=ring*(sides+1)+side, b=a+sides+1;
        m.indices.insert(m.indices.end(),{a,b,a+1,a+1,b,b+1});
    }
    Finish(m); return m;
}
MeshData PalmCrown() {
    MeshData m;
    constexpr int fronds=40, segments=36;
    for (int f=0; f<fronds; ++f) {
        const float angle=2.399963f*f+0.11f*std::sin(f*3.7f);
        const Vec3 radial{std::cos(angle),0,std::sin(angle)};
        const Vec3 side{-radial.z,0,radial.x};
        Vec3 previous{};
        for (int s=0; s<=segments; ++s) {
            const float t=static_cast<float>(s)/segments;
            const float length=1.0f-0.10f*std::sin(f*5.1f);
            const Vec3 center=radial*(t*length)+Vec3{0,(0.28f+0.40f*(f%3))*std::sin(kPi*t)-0.58f*t*t,0};
            if (s>0) {
                AddTriangle(m,previous+side*0.018f,previous-side*0.018f,center-side*0.012f,{t,0},{t,1},{t+1.0f/segments,1});
                AddTriangle(m,previous+side*0.018f,center-side*0.012f,center+side*0.012f,{t,0},{t+1.0f/segments,1},{t+1.0f/segments,0});
            }
            previous=center;
            if (s==0 || s==segments) continue;
            const float leafWidth=0.27f*(1.0f-t)+0.025f;
            const float back=0.19f*(1.0f-t)+0.025f;
            for (float sign : {-1.0f,1.0f}) {
                const Vec3 base=center+side*(sign*0.018f);
                const Vec3 tip=center+radial*back+side*(sign*leafWidth)+Vec3{0,-leafWidth,0};
                const Vec3 mid=(base+tip)*0.5f+Vec3{0,0.018f,0};
                AddTriangle(m,base,tip,mid-radial*0.024f,{t,0},{t+0.08f,1},{t+0.035f,0.5f});
                AddTriangle(m,base,mid+radial*0.024f,tip,{t,0},{t+0.035f,0.5f},{t+0.08f,1});
            }
        }
    }
    Finish(m); return m;
}
MeshData Hedge() {
    MeshData m;
    std::mt19937 rng(78123);
    std::uniform_real_distribution<float> unit(0.0f,1.0f);
    // Dense broadleaf foliage made of curved, individual leaf surfaces.
    // 180 clusters x 28 leaves x 6 triangles: 30,240 triangles, instancable.
    // Unlike the previous ellipsoid clusters, silhouettes have real leaf tips.
    constexpr int clusters=180, leaves=28;
    m.vertices.reserve(clusters*leaves*18);
    m.indices.reserve(clusters*leaves*18);
    for(int cluster=0;cluster<clusters;++cluster){
        const float x=-4.85f+9.7f*unit(rng);
        const float y=.20f+1.35f*unit(rng);
        const float z=-.34f+.68f*unit(rng);
        const Vec3 center{x,y,z};
        const float radius=.14f+.20f*unit(rng);
        for(int k=0;k<leaves;++k){
            const float angle=2.39996323f*k+2*kPi*unit(rng);
            const float h=-.45f+1.3f*unit(rng);
            const Vec3 outward=Normalize(Vec3{std::cos(angle),h,std::sin(angle)});
            const Vec3 side=Normalize(Cross(Vec3{0,1,0},outward));
            const Vec3 normal=Normalize(Cross(outward,side));
            const float length=.12f+.16f*unit(rng);
            const float width=length*(.20f+.15f*unit(rng));
            const Vec3 base=center+outward*(radius*(.18f+.65f*unit(rng)));
            const Vec3 tip=base+outward*length+normal*(length*.05f);
            const Vec3 vein=base+outward*(length*.52f)+normal*(length*.12f);
            const Vec3 l1=base+outward*(length*.28f)+side*(width*.70f);
            const Vec3 l2=base+outward*(length*.65f)+side*(width*.88f);
            const Vec3 r1=base+outward*(length*.28f)-side*(width*.70f);
            const Vec3 r2=base+outward*(length*.65f)-side*(width*.88f);
            // Material is double-sided. Normals follow the curved leaf, with
            // a raised central vein and a pointed silhouette.
            AddTriangle(m,base,l1,vein,{.5f,0},{.08f,.28f},{.5f,.52f});
            AddTriangle(m,l1,l2,vein,{.08f,.28f},{.02f,.65f},{.5f,.52f});
            AddTriangle(m,l2,tip,vein,{.02f,.65f},{.5f,1},{.5f,.52f});
            AddTriangle(m,tip,r2,vein,{.5f,1},{.98f,.65f},{.5f,.52f});
            AddTriangle(m,r2,r1,vein,{.98f,.65f},{.92f,.28f},{.5f,.52f});
            AddTriangle(m,r1,base,vein,{.92f,.28f},{.5f,0},{.5f,.52f});
        }
    }
    Finish(m);return m;
}
}

MeshData MakeBuiltinMesh(BuiltinMesh t) {
    switch (t) { case BuiltinMesh::Sphere: return Sphere(); case BuiltinMesh::Plane: return Plane(); case BuiltinMesh::Cylinder: return Cylinder(); case BuiltinMesh::PalmTrunk: return PalmTrunk(); case BuiltinMesh::PalmCrown: return PalmCrown(); case BuiltinMesh::Hedge: return Hedge(); default: return Cube(); }
}
const char* BuiltinMeshName(BuiltinMesh t) {
    switch (t) { case BuiltinMesh::Sphere: return "Sphere"; case BuiltinMesh::Plane: return "Plane"; case BuiltinMesh::Cylinder: return "Cylinder"; case BuiltinMesh::PalmTrunk: return "Palm Trunk"; case BuiltinMesh::PalmCrown: return "Palm Crown"; case BuiltinMesh::Hedge: return "Hedge Cluster"; default: return "Cube"; }
}
} // namespace sz
