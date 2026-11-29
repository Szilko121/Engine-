#include "TestFramework.h"
#include "../../src/Renderer/Lighting/TileLights.hpp"
using namespace MyEngine::Lighting;
SZ_TEST(TileLights_Over64PreservedAndOrdered){
    std::vector<Rect> r(200,Rect{0,0,0,0,false});
    r.push_back({1,1,1,1,false});r.push_back({});
    const auto grid=BuildTileLists(64,64,r);
    CHECK(grid.tiles.size()==4);CHECK(grid.tiles[0].count==200);
    CHECK(grid.tiles[1].count==0);CHECK(grid.tiles[3].count==1);
    CHECK(grid.indices.size()==201);
    for(unsigned i=0;i<200;++i)CHECK(grid.indices[i]==i);
    CHECK(grid.indices.back()==200);
}
SZ_TEST(TileLights_BudgetNeverDropsLighting){
    const auto grid=BuildTileLists(128,128,std::vector<Rect>(20,FullRect(128,128)),10);
    CHECK(grid.fullScan);CHECK(grid.indices.empty());
    for(const auto& tile:grid.tiles)CHECK(tile.count==AllLights);
}
SZ_TEST(TileLights_ProjectionConservative){
    std::array<ClipPoint,8> c{};
    for(unsigned i=0;i<8;++i)c[i]={i&1?.2f:-.2f,i&2?.2f:-.2f,i&4?.7f:.3f,1};
    auto r=ProjectBounds(c,128,128);
    CHECK(!r.empty);CHECK(r.x0<=1&&r.x1>=2);CHECK(r.y0<=1&&r.y1>=2);
    for(auto& p:c)p.x=2;
    CHECK(ProjectBounds(c,128,128).empty);
    for(unsigned i=0;i<8;++i)c[i]={i&1?.2f:-.2f,i&2?.2f:-.2f,i&4?.3f:-.3f,i&4?1.f:-.1f};
    r=ProjectBounds(c,128,128);CHECK(!r.empty);CHECK(r.x0==0&&r.x1==3&&r.y0==0&&r.y1==3);
}
