#include "TestFramework.h"
#if __has_include(<glm/glm.hpp>)
#include "../../src/Renderer/Geometry/PaintNormals.hpp"
#include <limits>
namespace {
struct PaintVertex { glm::vec3 Position,Normal; };
}
SZ_TEST(PaintNormals_CompatibleUVSplitsAreSmooth){
    std::vector<PaintVertex> v={{{0,0,0},{0,1,0}},{{0,0,0},{.1f,1,0}},{{0,0,0},{1,0,0}}};
    MyEngine::Geometry::RepairPaintNormals(v,{});
    CHECK(glm::dot(v[0].Normal,v[1].Normal)>.99999f);
    CHECK(glm::dot(v[2].Normal,glm::vec3(1,0,0))>.99999f);
    CHECK(glm::length(v[0].Position)<1e-8f);
}
SZ_TEST(PaintNormals_InvalidNormalsUseGeometry){
    const float nan=std::numeric_limits<float>::quiet_NaN();
    std::vector<PaintVertex> v={{{0,0,0},{nan,0,0}},{{1,0,0},{0,0,0}},{{0,1,0},{0,0,1}}};
    MyEngine::Geometry::RepairPaintNormals(v,{0,1,2});
    for(const auto& x:v)CHECK(glm::dot(x.Normal,glm::vec3(0,0,1))>.99999f);
}
#endif
