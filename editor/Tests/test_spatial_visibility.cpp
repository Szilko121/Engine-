#include "TestFramework.h"
#include "../../src/Renderer/Visibility/SpatialIndex.hpp"
#include <algorithm>
#include <random>
using namespace MyEngine::Visibility;
namespace {
Frustum BoxFrustum(float lo,float hi) {
    return {{{1,0,0,-lo},{-1,0,0,hi},{0,1,0,-lo},{0,-1,0,hi},{0,0,1,-lo},{0,0,-1,hi}}};
}
std::vector<std::size_t> Brute(const std::vector<Bounds>& b,const Frustum& f){
    std::vector<std::size_t> out;
    for(std::size_t i=0;i<b.size();++i)if(Classify(b[i],f)>=0)out.push_back(i);
    return out;
}
}
SZ_TEST(SpatialIndex_ConservativeAndStableOrder){
    std::vector<Bounds> b={{{-1,-1,-1},{1,1,1}},{{20,20,20},{21,21,21}},{{0,0,0},{0,0,0}},{{1,1,1},{-1,-1,-1}}};
    SpatialIndex index;index.Update(b);
    CHECK(index.Query(BoxFrustum(-2,2))==Brute(b,BoxFrustum(-2,2)));
    CHECK(index.Stats().visible==3);
    b[1].alwaysVisible=true;index.Update(b);
    CHECK(index.Query(BoxFrustum(-2,2)).size()==4);
    b.clear();index.Update(b);CHECK(index.Query(BoxFrustum(-2,2)).empty());
}
SZ_TEST(SpatialIndex_LargeSceneRefitAndCull){
    std::mt19937 rng(1031);std::uniform_real_distribution<float> p(-5000,5000);
    std::vector<Bounds> b;
    for(int i=0;i<16000;++i){float x=p(rng),y=p(rng),z=p(rng);b.push_back({{x,y,z},{x+2,y+2,z+2}});}
    SpatialIndex index;index.Update(b);
    const auto builds=index.RebuildCount();
    auto f=BoxFrustum(-500,500);
    CHECK(index.Query(f)==Brute(b,f));
    CHECK(index.Stats().testedObjects<b.size()/4);
    index.Update(b);CHECK(index.RebuildCount()==builds);
    for(std::size_t i=0;i<b.size();i+=7){b[i].min={-1,-1,-1};b[i].max={1,1,1};}
    index.Update(b);CHECK(index.Query(f)==Brute(b,f));
    std::reverse(b.begin(),b.end());index.Update(b);CHECK(index.Query(f)==Brute(b,f));
}
SZ_TEST(SpatialIndex_BoundaryAndDegenerate){
    std::vector<Bounds> b(128,Bounds{{1,1,1},{1,1,1}});
    SpatialIndex index;index.Update(b);
    CHECK(index.Query(BoxFrustum(-1,1)).size()==b.size());
    CHECK(index.Query(BoxFrustum(-1,0)).empty());
    b[17].min[0]=std::numeric_limits<float>::quiet_NaN();
    index.Update(b);CHECK(index.Query(BoxFrustum(-1,0))==std::vector<std::size_t>{17});
}
