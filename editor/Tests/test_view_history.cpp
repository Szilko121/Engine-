#include "TestFramework.h"
#include "../../src/Renderer/Temporal/ViewHistory.hpp"
#include <limits>
using namespace MyEngine::Temporal;
SZ_TEST(ViewHistory_RejectsDiscontinuities){
    const ViewStamp a{{0,0,1920,1080},60,false};
    CHECK(CanReuse(a,a,0.016,0.01f,1));
    CHECK(!CanReuse(a,a,0.25,0,1));
    CHECK(!CanReuse(a,a,0.016,16,1));
    CHECK(!CanReuse(a,a,0.016,0,0.3f));
    auto b=a;b.rect[2]=1280;CHECK(!CanReuse(a,b,0.016,0,1));
    b=a;b.rect[0]=20;CHECK(!CanReuse(a,b,0.016,0,1));
    b=a;b.orthographic=true;CHECK(!CanReuse(a,b,0.016,0,1));
    b=a;b.fov=75;CHECK(!CanReuse(a,b,0.016,0,1));
    b=a;b.fov=std::numeric_limits<float>::quiet_NaN();CHECK(!CanReuse(a,b,0.016,0,1));
    CHECK(!CanReuse(a,a,-0.1,0,1));
    CHECK(!CanReuse(a,a,0.016,0,std::numeric_limits<float>::quiet_NaN()));
}
