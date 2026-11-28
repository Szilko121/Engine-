#pragma once
#include "SzScene/Component.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>

namespace MyEngine { class DX12Mesh; }
namespace sz {
class AgriculturalPlowComponent : public Component {
public:
    float depth = .25f, width = .72f;
    bool lowered = true;
};

class AgriculturalTerrain : public Component {
public:
    // A tile owns its lower and left edges. Adjacent meshes sample their common edge.
    static constexpr int tileSize = 16, samples = 256, tiles = 16;
    static constexpr int patchesPerTile=4, patchSamples=samples/patchesPerTile;
    static constexpr int patches=tiles*patchesPerTile;
    static constexpr float spacing = float(tileSize) / samples;
    float moisture = .32f, density = .6f, depth = .25f;
    float minHeight=.09f,maxHeight=.25f,strawAmount=.45f,clodDensity=1.f;
    bool referencePass=false;
    bool highResolutionTextures=false; // 4K atlas rather than the 2K runtime atlas.
    enum State { Untouched,WheatStubble,Plowed,Cultivated,Seeded,Growing,Harvested,Compacted,Muddy,Grass };
    struct Soil { float displacement{}, direction{}, water=-1; State state=Plowed; float compaction=.42f, rut=0, residue=.16f; bool operator==(const Soil&) const = default; };
    static int patch(int i) { return std::min(i/patchSamples,patches-1); }
    void invalidate(int i,int j) {
        for(int z=patch(std::max(0,j-1));z<=patch(j+1);++z)
            for(int x=patch(std::max(0,i-1));x<=patch(i+1);++x) ++patchRevisions[z*patches+x];
        for(int b=tile(std::max(0,j-1)); b<=tile(j+1); ++b)
            for(int a=tile(std::max(0,i-1)); a<=tile(i+1); ++a) ++revisions[b*tiles+a];
    }
    using Cells = std::map<int, Soil>;
    std::map<int, Cells> changes;
    unsigned revisions[tiles * tiles]{};
    struct MeshCache {
        std::array<std::shared_ptr<MyEngine::DX12Mesh>,3> meshes;
        unsigned revision{};
        int step{};
        float moisture{}, density{}, depth{},minHeight{},maxHeight{},strawAmount{},clodDensity{};
        bool referencePass{};
        std::array<int,4> edges{};
    };
    MeshCache cache[tiles * tiles];
    unsigned patchRevisions[patches*patches]{};
    std::map<int, MeshCache> patchCache;
    static int tile(int i) { return std::min(i / samples, tiles - 1); }
    static int chunk(int i,int j) { return tile(j)*tiles+tile(i); }
    static int cell(int i,int j) { return (j-tile(j)*samples)*(samples+1)+i-tile(i)*samples; }
    // Signed, asymmetric mouldboard profile: cut near the middle, rolled shoulder
    // on one side. The working depth is not the full visible relief height.
    static float smooth(float v) { v=std::clamp(v,0.f,1.f); return v*v*(3.f-2.f*v); }
    static float furrow(float side,float along,float cut) {
        const float u=std::clamp(side,-.5f,.5f);
        const float envelope=smooth((.5f-std::abs(u))/.115f);
        const float trough=std::exp(-((u+.065f)*(u+.065f))/.032f);
        const float ridge=std::exp(-((u-.255f)*(u-.255f))/.016f);
        const float variation=.89f+.08f*std::sin(along*3.1f+u*4.f)+.035f*std::sin(along*9.7f-u*9.f);
        const float crumbs=.032f*std::sin(along*19.1f+u*31.f)*std::sin(along*11.3f-u*47.f);
        return cut*envelope*((-.61f*trough+.49f*ridge)*variation+crumbs);
    }
    Soil soil(int i,int j) const {
        i=std::clamp(i,0,samples*tiles); j=std::clamp(j,0,samples*tiles);
        auto group=changes.find(chunk(i,j));
        if(group!=changes.end()) {
            auto value=group->second.find(cell(i,j));
            if(value!=group->second.end()) return value->second;
        }
        float x=i*spacing,z=j*spacing;
        if(x >= tiles*tileSize*.15f) {
            if(referencePass && z>=107.f && z<184.f) {
                const float center=50.f+7.2f*std::sin((z-121.f)*.064f);
                const float across=x-center;
                constexpr float width=.72f;
                const float coverage=smooth((1.5f*width-std::abs(across))/.15f)
                    *smooth((z-107.f)*2.f)*smooth((184.f-z)*2.f);
                if(coverage>0.f) {
                    const float side=across/width-std::floor(across/width+.5f);
                    const float heading=std::atan2(1.f,7.2f*.064f*std::cos((z-121.f)*.064f));
                    return {coverage*furrow(-side,z,depth),heading,-1.f,Plowed,.24f,0.f,1.f-.89f*coverage};
                }
            }
            return {0,0,-1,WheatStubble,.6f,0,1.f};
        }
        constexpr float width=.72f;
        const float across=(x+.028f*std::sin(z*.8f)+.012f*std::sin(z*3.1f))/width;
        const float border=smooth((tiles*tileSize*.15f-x)/.26f);
        return {furrow(-(across-std::floor(across+.5f)),z,depth)*border,1.5708f,-1.f,Plowed,.24f,0.f,1.f-.88f*border};
    }
    struct WheelResponse { float sink, slip, resistance, dust, adhesion; };
    WheelResponse wheel(const Soil& soil,float load,float drive) const {
        float water=soil.water<0?moisture:soil.water;
        float softness=(1-soil.compaction)*(.3f+.7f*water);
        float sink=std::clamp(load*softness*.085f,0.f,.18f);
        return {sink,std::clamp(drive*(.08f+.6f*softness),0.f,1.f),.035f+1.5f*sink,
            (1-water)*(1-water)*drive,water*softness};
    }
    void roll(float ax,float az,float bx,float bz,float load,float drive) {
        float dx=bx-ax,dz=bz-az,len=std::hypot(dx,dz);
        if(len<.0001f) return;
        dx/=len; dz/=len;
        constexpr float radius=.19f;
        for(int j=std::max(0,int((std::min(az,bz)-radius)/spacing)); j<=samples*tiles && j*spacing<=std::max(az,bz)+radius;++j)
        for(int i=std::max(0,int((std::min(ax,bx)-radius)/spacing)); i<=samples*tiles && i*spacing<=std::max(ax,bx)+radius;++i) {
            float x=i*spacing-ax,z=j*spacing-az,along=x*dx+z*dz,side=std::abs(z*dx-x*dz);
            if(along<0 || along>=len || side>=radius) continue;
            auto s=soil(i,j);
            auto response=wheel(s,load,drive);
            float sink=response.sink*(1-side*side/(radius*radius));
            s.displacement-=std::max(0.f,sink-s.rut);
            s.rut=std::max(s.rut,sink);
            s.compaction=std::min(.98f,s.compaction+load*.06f);
            s.residue*=.65f; s.state=Compacted;
            changes[chunk(i,j)][cell(i,j)]=s;
            invalidate(i,j);
        }
    }
    float height(int i,int j) const {
        i=std::clamp(i,0,samples*tiles); j=std::clamp(j,0,samples*tiles);
        float x=i*spacing,z=j*spacing;
        return .31f*std::sin(x*.065f)*std::cos(z*.049f)+.08f*std::sin(z*.19f+x*.12f)+soil(i,j).displacement;
    }
    float surface(float x,float z) const {
        float u=std::clamp(x/spacing,0.f,float(samples*tiles)),v=std::clamp(z/spacing,0.f,float(samples*tiles));
        int i=std::min(int(u),samples*tiles-1),j=std::min(int(v),samples*tiles-1);
        u-=i; v-=j;
        if(u+v<=1) return (1-u-v)*height(i,j)+u*height(i+1,j)+v*height(i,j+1);
        return (u+v-1)*height(i+1,j+1)+(1-v)*height(i+1,j)+(1-u)*height(i,j+1);
    }
    void turnPlow(float ax,float az,float bx,float bz,float previousHeading,float heading,float width,float cut) {
        constexpr float revolution=6.2831853f;
        const float turn=std::remainder(heading-previousHeading,revolution);
        const int segments=std::max(1,int(std::ceil(std::abs(turn)*width/(spacing*2.f))));
        for(int body=-1;body<=1;++body) {
            float offset=width*body;
            float x=ax-std::sin(previousHeading)*offset,z=az+std::cos(previousHeading)*offset;
            for(int k=1;k<=segments;++k) {
                float t=float(k)/segments,angle=previousHeading+turn*t;
                float nextX=std::lerp(ax,bx,t)-std::sin(angle)*offset;
                float nextZ=std::lerp(az,bz,t)+std::cos(angle)*offset;
                sweep(x,z,nextX,nextZ,width,cut);
                x=nextX; z=nextZ;
            }
        }
    }
    void sweep(float ax,float az,float bx,float bz,float width,float cut) {
        float dx=bx-ax,dz=bz-az,len=std::hypot(dx,dz);
        if(len<.0001f) return;
        dx/=len; dz/=len;
        const float radius=width*.5f;
        for(int j=std::max(0,int(std::floor((std::min(az,bz)-radius)/spacing))); j<=samples*tiles && j*spacing<=std::max(az,bz)+radius; ++j)
        for(int i=std::max(0,int(std::floor((std::min(ax,bx)-radius)/spacing))); i<=samples*tiles && i*spacing<=std::max(ax,bx)+radius; ++i) {
            float x=i*spacing-ax,z=j*spacing-az,along=x*dx+z*dz,side=z*dx-x*dz;
            float end=along-std::clamp(along,0.f,len);
            float distance=std::hypot(side,end);
            if(distance>=radius) continue;
            auto prior=soil(i,j);
            float water=prior.water;
            const float longitudinal=smooth((radius-std::abs(end))/std::max(radius,.001f));
            const float displacement=furrow(side/width,(i*spacing)*dx+(j*spacing)*dz,cut)*longitudinal;
            const float coverage=smooth((radius-distance)/(width*.20f));
            const float residue=1.f-.89f*coverage;
            const float direction=std::atan2(dz,dx);
            Soil next={displacement,direction,water,Plowed,.24f,0,residue};
            // Rounded successive stamps must not repeatedly erase the same ridge.
            // Preserve stronger coverage from this pass, but allow crossing plow passes.
            if(prior.state==Plowed && prior.rut==0 && std::abs(std::remainder(prior.direction-direction,6.2831853f))<.32f
                && prior.residue<=residue+.008f && std::abs(prior.displacement)>=std::abs(displacement)-.003f) continue;
            if(prior==next) continue;
            changes[chunk(i,j)][cell(i,j)]=next;
            invalidate(i,j);
        }
    }
};
}
