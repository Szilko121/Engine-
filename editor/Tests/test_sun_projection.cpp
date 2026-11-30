#include "TestFramework.h"
#if defined(_WIN32) && __has_include(<glm/glm.hpp>)
#include "../../src/Renderer/DX12/DX12Shadows.hpp"
#include <cmath>
using namespace MyEngine;
SZ_TEST(SunProjection_NearerToSunHasNearerDepth){
    DX12Shadows shadow;
    const auto sun=glm::normalize(glm::vec3(0.65f,0.65f,-0.4f));
    const glm::vec3 center(0,0,0);
    const auto corrected=shadow.GetLightViewProj(sun,center,14.0f);
    const auto legacy=shadow.GetLightViewProj(sun,center,14.0f,true);
    const auto depth=[](const glm::mat4& m,const glm::vec3& p){auto c=m*glm::vec4(p,1);return c.z/c.w;};
    CHECK(depth(corrected,sun*2.0f)<depth(corrected,center));
    CHECK(depth(legacy,sun*2.0f)>depth(legacy,center));
    CHECK(depth(corrected,center)>0.0f&&depth(corrected,center)<1.0f);
}
#endif
