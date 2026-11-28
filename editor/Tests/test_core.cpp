#include "TestFramework.h"
#include "SzCore/Json.h"
#include "SzCore/Math.h"
#include "SzCore/Guid.h"
#include "SzCore/FileUtil.h"
#include "SzScene/Primitives.h"
using namespace sz;

SZ_TEST(Json_RoundTrip) {
    Json j = Json::MakeObject();
    j.Set("s", "árvíztűrő \"tükörfúrógép\"\n\t\\"); j.Set("n", 3); j.Set("f", 0.1f); j.Set("d", 1e300); j.Set("b", true); j.Set("z", Json());
    Json a = Json::MakeArray(); a.Push(1); a.Push(2.5f); a.Push("x"); j.Set("a", a);
    auto p = Json::Parse(j.Dump(2));
    CHECK(p.ok());
    CHECK(p.value().Get("s").AsString() == j.Get("s").AsString());
    CHECK(p.value().Get("n").AsInt() == 3);
    CHECK(p.value().Get("f").AsFloat() == 0.1f);
    CHECK(p.value().Get("a").Size() == 3);
    CHECK(p.value().Dump(2) == j.Dump(2));
    CHECK(j.Dump(0).find("0.1") != std::string::npos && j.Dump(0).find("0.10000") == std::string::npos);   // shortest float repr
}
SZ_TEST(Json_Errors) {
    for (const char* bad : {"", "{", "[1,", "{\"a\":}", "{\"a\" 1}", "[1 2]", "\"abc", "tru", "{\"a\":1} x", "[\"\\q\"]", "{1:2}", "-", "\"\\ud800\""}) CHECK(!Json::Parse(bad).ok());
    auto e = Json::Parse("{\n  \"a\": ?\n}");
    CHECK(!e.ok() && e.error().find("2:") != std::string::npos);                 // line number reported
    std::string deep(1000, '['); CHECK(!Json::Parse(deep).ok());                  // no stack overflow
    CHECK(Json::Parse("\"\\u00e1\\ud83d\\ude00\"").value().AsString() == "\xC3\xA1\xF0\x9F\x98\x80");
}
SZ_TEST(Guid_Basics) {
    Guid a = Guid::New(), b = Guid::New();
    CHECK(a.IsValid() && !(a == b));
    CHECK(Guid::Parse(a.ToString()).value() == a);
    CHECK(!Guid::Parse("xyz") && !Guid::Parse(std::string(32, 'g')) && !Guid::Parse(std::string(32, '0')));
}
SZ_TEST(Math_EulerRoundTrip) {
    for (Vec3 e : {Vec3{10, 20, 30}, Vec3{-45, 170, 5}, Vec3{80, -120, 60}, Vec3{0, 90, 0}}) {
        Mat4 R = RotationEuler(e); Vec3 back = EulerFromRotation(R); Mat4 R2 = RotationEuler(back);
        for (int i = 0; i < 16; ++i) CHECK_NEAR(R.m[i], R2.m[i], 1e-4);
    }
    // Unity convention: Y rotation +90 turns +Z (forward) into +X; X rotation +90 turns forward down (-Y).
    Vec3 f = TransformVector(RotationEuler({0, 90, 0}), {0, 0, 1}); CHECK(NearlyEqual(f, {1, 0, 0}));
    Vec3 d = TransformVector(RotationEuler({90, 0, 0}), {0, 0, 1}); CHECK(NearlyEqual(d, {0, -1, 0}));
}
SZ_TEST(Math_TRSDecomposeInverse) {
    Vec3 p{1, -2, 3}, e{15, 40, -25}, s{2, 0.5f, 3};
    Mat4 M = TRS(p, e, s); Vec3 p2, e2, s2; Decompose(M, p2, e2, s2);
    CHECK(NearlyEqual(p, p2) && NearlyEqual(e, e2, 1e-2f) && NearlyEqual(s, s2));
    Mat4 inv; CHECK(Inverse(M, inv));
    Mat4 I = M * inv; for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) CHECK_NEAR(I.at(r, c), r == c ? 1.0 : 0.0, 1e-4);
    Mat4 z{}; CHECK(!Inverse(z, inv));
}
SZ_TEST(Math_ProjectionAndRays) {
    Mat4 view = LookAtLH({0, 0, -5}, {0, 0, 0}, {0, 1, 0}), proj = PerspectiveLH(60 * kDeg2Rad, 1.0f, 0.1f, 100.0f), vp = proj * view;
    Vec2 s; CHECK(WorldToScreen(vp, {0, 0, 0}, {200, 200}, s)); CHECK_NEAR(s.x, 100, 1e-2); CHECK_NEAR(s.y, 100, 1e-2);
    CHECK(!WorldToScreen(vp, {0, 0, -10}, {200, 200}, s));                         // behind camera
    Vec3 c; float w; ProjectPoint(vp, {0, 0, 0}, c, w); CHECK(c.z > 0 && c.z < 1);   // D3D depth range
    Mat4 inv; Inverse(vp, inv);
    Ray r = ScreenToRay({100, 100}, {200, 200}, inv); CHECK(NearlyEqual(r.d, {0, 0, 1}, 1e-3f));
    AABB box; box.Encapsulate({-0.5f, -0.5f, -0.5f}); box.Encapsulate({0.5f, 0.5f, 0.5f});
    float t; CHECK(RayAABB(r, box, t)); CHECK_NEAR(t, 4.4, 1e-2);   // measured from the near-plane ray origin (z=-4.9) to the box face (z=-0.5)
    Ray miss{{3, 0, -5}, {0, 0, 1}}; CHECK(!RayAABB(miss, box, t));
    float lt; Ray ray{{2, 1, -3}, Normalize(Vec3{-2, -1, 3})};                      // line x-axis through origin
    CHECK(ClosestLineParamToRay({0, 0, 0}, {1, 0, 0}, ray, lt));
    CHECK(!ClosestLineParamToRay({0, 0, 0}, {1, 0, 0}, Ray{{0, 1, 0}, {1, 0, 0}}, lt));   // parallel
    float tt; Ray down{{0.2f, 5, 0.2f}, {0, -1, 0}};
    CHECK(RayTriangle(down, {0, 0, 0}, {1, 0, 0}, {0, 0, 1}, tt) && std::fabs(tt - 5.0f) < 1e-4f);
    CHECK(!RayTriangle(down, {2, 0, 0}, {3, 0, 0}, {2, 0, 1}, tt) && !RayTriangle(Ray{{0.2f, -5, 0.2f}, {0, -1, 0}}, {0, 0, 0}, {1, 0, 0}, {0, 0, 1}, tt));
    Mat4 ra = RotationAxisAngle({0, 1, 0}, kPi / 2); CHECK(NearlyEqual(TransformVector(ra, {0, 0, 1}), {1, 0, 0}));
}
SZ_TEST(Primitives_ValidAndOutwardWinding) {
    for (int t = 0; t < (int)BuiltinMesh::Count; ++t) {
        MeshData m = MakeBuiltinMesh((BuiltinMesh)t);
        CHECK(!m.vertices.empty() && !m.indices.empty() && m.indices.size() % 3 == 0 && m.bounds.IsValid());
        for (u32 i : m.indices) CHECK(i < m.vertices.size());
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            auto& a = m.vertices[m.indices[i]]; auto& b = m.vertices[m.indices[i + 1]]; auto& c = m.vertices[m.indices[i + 2]];
            Vec3 cr = Cross(Vec3{b.px - a.px, b.py - a.py, b.pz - a.pz}, Vec3{c.px - a.px, c.py - a.py, c.pz - a.pz});
            Vec3 n{a.nx + b.nx + c.nx, a.ny + b.ny + c.ny, a.nz + b.nz + c.nz};
            if (Dot(cr, n) <= 0) { CHECK(false); break; }
        }
    }
}
SZ_TEST(FileUtil_AtomicWriteUnicode) {
    fs::path dir = fs::current_path() / PathFromUtf8(".sz_test_árvíz");
    fs::remove_all(dir);
    fs::path f = dir / PathFromUtf8("fájl.txt");
    CHECK(WriteTextFileAtomic(f, "egy").ok()); CHECK(WriteTextFileAtomic(f, "kettő").ok());
    CHECK(ReadTextFile(f).value() == "kettő"); CHECK(!fs::exists(f.string() + ".tmp"));
    CHECK(!ReadTextFile(dir / "nincs.txt").ok());
    fs::remove_all(dir);
}
