#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace MyEngine::Lighting {
// GPU ABI: four 32-bit words. Each column selects itself with threshold,
// otherwise selects alias. inversePmf belongs to this light, not its alias.
struct LightAliasEntry {
    float threshold=1.0f;
    uint32_t alias=0;
    float inversePmf=1.0f;
    uint32_t reserved=0;
};
static_assert(sizeof(LightAliasEntry)==16);

// Vose alias construction. A 10% uniform mixture guarantees nonzero support
// for every light, even when its global power estimate is zero. Normalize
// relative to the maximum to avoid overflow with extreme HDR intensities.
inline std::vector<LightAliasEntry> BuildLightAliasTable(const std::vector<double>& weights){
    const size_t count=weights.size();
    if(count==0)return {};
    if(count>std::numeric_limits<uint32_t>::max())throw std::invalid_argument("Too many lights");
    const auto valid=[](double w){return std::isfinite(w)&&w>0.0?w:0.0;};
    double maximum=0.0;
    for(double w:weights)maximum=std::max(maximum,valid(w));
    double total=0.0;
    if(maximum>0.0)for(double w:weights)total+=valid(w)/maximum;
    std::vector<LightAliasEntry> result(count);
    std::vector<double> scaled(count);
    std::vector<uint32_t> small,large;
    small.reserve(count);large.reserve(count);
    const double n=static_cast<double>(count);
    for(size_t i=0;i<count;++i){
        const double probability=total>0.0?.9*(valid(weights[i])/maximum)/total+.1/n:1.0/n;
        result[i].inversePmf=static_cast<float>(1.0/probability);
        result[i].alias=static_cast<uint32_t>(i);
        scaled[i]=probability*n;
        (scaled[i]<1.0?small:large).push_back(static_cast<uint32_t>(i));
    }
    while(!small.empty()&&!large.empty()){
        const uint32_t s=small.back();small.pop_back();
        const uint32_t l=large.back();large.pop_back();
        result[s].threshold=static_cast<float>(std::clamp(scaled[s],0.0,1.0));
        result[s].alias=l;
        scaled[l]=scaled[l]+scaled[s]-1.0;
        (scaled[l]<1.0?small:large).push_back(l);
    }
    for(uint32_t i:small){result[i].threshold=1.0f;result[i].alias=i;}
    for(uint32_t i:large){result[i].threshold=1.0f;result[i].alias=i;}
    return result;
}
}
