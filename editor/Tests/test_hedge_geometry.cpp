#include "TestFramework.h"
#include "SzScene/Primitives.h"
#include <cmath>
using namespace sz;
SZ_TEST(HedgeMesh_UsesIndividualLeafSurfaces){
    const auto mesh=MakeBuiltinMesh(BuiltinMesh::Hedge);
    CHECK(mesh.indices.size()==180u*28u*6u*3u);
    CHECK(mesh.vertices.size()==mesh.indices.size());
    CHECK(mesh.bounds.max.x-mesh.bounds.min.x>9.0f);
    CHECK(mesh.bounds.max.y-mesh.bounds.min.y>1.0f);
    for(const auto& v:mesh.vertices){
        CHECK(std::isfinite(v.px)&&std::isfinite(v.py)&&std::isfinite(v.pz));
        CHECK(std::isfinite(v.nx)&&std::isfinite(v.ny)&&std::isfinite(v.nz));
    }
}
