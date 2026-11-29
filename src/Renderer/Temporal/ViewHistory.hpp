#pragma once
#include <array>
#include <cmath>
namespace MyEngine::Temporal {
struct ViewStamp {
    std::array<long,4> rect{};
    float fov=0;
    bool orthographic=false;
};
// A history image's pixel coordinates and projection must remain comparable.
inline bool CanReuse(const ViewStamp& old,const ViewStamp& now,double age,float travel,float forwardDot){
    return old.rect==now.rect && old.rect[2]>old.rect[0] && old.rect[3]>old.rect[1] &&
        old.orthographic==now.orthographic &&
        std::isfinite(old.fov)&&std::isfinite(now.fov)&&std::abs(old.fov-now.fov)<0.5f &&
        std::isfinite(age)&&age>=0&&age<0.25 &&
        std::isfinite(travel)&&travel>=0&&travel<15.0f &&
        std::isfinite(forwardDot)&&forwardDot>0.65f;
}
}
