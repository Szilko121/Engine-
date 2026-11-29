#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace MyEngine::Lighting {
inline constexpr uint32_t TileSize=32;
inline constexpr uint32_t AllLights=0xffffffffu;
inline constexpr uint64_t ReferenceBudget=2ull*1024*1024;
struct Rect {uint32_t x0=0,y0=0,x1=0,y1=0;bool empty=true;};
struct ClipPoint {float x,y,z,w;};
struct Tile {uint32_t offset=0,count=0;};
static_assert(sizeof(Tile)==8);
struct TileLists {
    uint32_t columns=0,rows=0;
    std::vector<Tile> tiles;
    std::vector<uint32_t> indices;
    bool fullScan=false;
};
inline uint32_t TileCount(uint32_t pixels){return pixels/TileSize+(pixels%TileSize!=0);}
inline Rect FullRect(uint32_t width,uint32_t height){
    if(!width||!height)return {};
    return {0,0,TileCount(width)-1,TileCount(height)-1,false};
}
// Project the eight corners of an enclosing world-space AABB. For any
// camera-plane intersection we deliberately use the whole screen. With
// positive w the projection of a convex box is enclosed by its projected
// vertices. Reject only when every corner lies outside the same clip plane.
inline Rect ProjectBounds(const std::array<ClipPoint,8>& corners,uint32_t width,uint32_t height){
    if(!width||!height)return {};
    for(const auto& p:corners)if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||!std::isfinite(p.w))
        return FullRect(width,height);
    for(unsigned plane=0;plane<6;++plane){
        bool outside=true;
        for(const auto& p:corners){
            const float d=plane==0?p.x+p.w:plane==1?p.w-p.x:plane==2?p.y+p.w:plane==3?p.w-p.y:plane==4?p.z:p.w-p.z;
            if(d>=-0.0001f){outside=false;break;}
        }
        if(outside)return {};
    }
    double loX=1e30,loY=1e30,hiX=-1e30,hiY=-1e30;
    for(const auto& p:corners){
        if(p.w<=0.0001f)return FullRect(width,height);
        const double x=(double(p.x)/p.w*.5+.5)*width,y=(.5-double(p.y)/p.w*.5)*height;
        loX=std::min(loX,x);hiX=std::max(hiX,x);loY=std::min(loY,y);hiY=std::max(hiY,y);
    }
    auto tile=[](double value,uint32_t pixels){
        return static_cast<uint32_t>(std::clamp(value,0.0,double(pixels-1)))/TileSize;
    };
    return {tile(std::floor(loX)-1,width),tile(std::floor(loY)-1,height),
            tile(std::ceil(hiX)+1,width),tile(std::ceil(hiY)+1,height),false};
}
// Bounded CPU construction; fallback preserves all contributions instead of
// silently dropping lights. Input index == packed GPU light index.
inline TileLists BuildTileLists(uint32_t width,uint32_t height,const std::vector<Rect>& rects,uint64_t budget=ReferenceBudget){
    if(!width||!height||width>16384||height>16384||rects.size()>uint64_t(AllLights)-1)
        throw std::invalid_argument("Invalid light grid extent/count");
    TileLists out;out.columns=TileCount(width);out.rows=TileCount(height);
    out.tiles.resize(size_t(out.columns)*out.rows);
    uint64_t refs=0;
    budget=std::min<uint64_t>(budget,ReferenceBudget);
    for(const auto& r:rects){
        if(r.empty)continue;
        if(r.x0>r.x1||r.y0>r.y1||r.x1>=out.columns||r.y1>=out.rows)
            throw std::out_of_range("Invalid light tile bounds");
        refs+=uint64_t(r.x1-r.x0+1)*(r.y1-r.y0+1);
        if(refs>budget){
            out.fullScan=true;
            for(auto& t:out.tiles)t.count=AllLights;
            return out;
        }
    }
    const auto visit=[&](const Rect& r,const auto& fn){
        if(r.empty)return;
        for(uint32_t y=r.y0;y<=r.y1;++y)for(uint32_t x=r.x0;x<=r.x1;++x)
            fn(out.tiles[size_t(y)*out.columns+x]);
    };
    for(const auto& r:rects)visit(r,[](Tile& t){++t.count;});
    uint32_t offset=0;
    for(auto& t:out.tiles){t.offset=offset;offset+=t.count;t.count=0;}
    out.indices.resize(offset);
    for(uint32_t i=0;i<rects.size();++i)visit(rects[i],[&](Tile& t){out.indices[t.offset+t.count++]=i;});
    return out;
}
}
