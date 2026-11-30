#include "TestFramework.h"
#if defined(_WIN32) && __has_include(<glm/glm.hpp>)
#include "../../src/Renderer/DX12/DX12Shadows.hpp"
#include <cmath>
using namespace MyEngine;
SZ_TEST(SunProjection_NearerToSunHasNearerDepth){
    DX12Shadows shadow;
    const auto sun=glm::normalize(glm::vec3(0.65f,0.65f,-0.4f));
    const glm::vec3 center(0,0,0);
    const auto corrected=shadow.GetLightViewProj(-sun,center,14.0f);
    const auto legacy=shadow.GetLightViewProj(-sun,center,14.0f,true);
    const auto depth=[](const glm::mat4& m,const glm::vec3& p){auto c=m*glm::vec4(p,1);return c.z/c.w;};
    CHECK(depth(corrected,sun*2.0f)<depth(corrected,center));
    CHECK(depth(legacy,sun*2.0f)>depth(legacy,center));
    CHECK(depth(corrected,center)>0.0f&&depth(corrected,center)<1.0f);
    // Overhead sun: a roof must occlude a point below it, not vice versa.
    const auto overhead=shadow.GetLightViewProj(glm::vec3(0,-1,0),center,14.0f);
    CHECK(depth(overhead,glm::vec3(0,3,0))<depth(overhead,glm::vec3(0,0,0)));
}
SZ_TEST(SunProjection_ContinuousAcrossFormerZenithSwitch){
    DX12Shadows shadow;
    const glm::vec3 center(0,0,0);
    const auto direction=[](float y){return glm::vec3(std::sqrt(1.0f-y*y),y,0);};
    const auto a=shadow.GetLightViewProj(direction(-.989f),center,14.0f);
    const auto b=shadow.GetLightViewProj(direction(-.991f),center,14.0f);
    const auto right=[](const glm::mat4& m){return glm::normalize(glm::vec3(m[0][0],m[1][0],m[2][0]));};
    CHECK(glm::dot(right(a),right(b))>.99f);
    const auto zenith=shadow.GetLightViewProj(glm::vec3(0,-1,0),center,14.0f);
    CHECK(glm::dot(right(b),right(zenith))>.98f);
}
SZ_TEST(SunProjection_StaticTexelSnap){
    DX12Shadows shadow;
    const auto dir=glm::vec3(0,-1,0);
    const auto a=shadow.GetLightViewProj(dir,glm::vec3(0),14.0f);
    const auto b=shadow.GetLightViewProj(dir,glm::vec3(.001f,.001f,.001f),14.0f);
    for(int col=0;col<4;++col)for(int row=0;row<4;++row)
        CHECK(std::abs(a[col][row]-b[col][row])<1e-6f);
}
#endif
