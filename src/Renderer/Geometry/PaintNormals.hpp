#pragma once
#include <glm/glm.hpp>
#include <array>
#include <vector>
#include <map>
#include <cstdint>
#include <cmath>

namespace MyEngine::Geometry {
// Repair only paint-section shading normals. Geometry positions and UVs are
// untouched, and normal splits at creases remain independent.
template<class Vertex>
void RepairPaintNormals(std::vector<Vertex>& vertices,const std::vector<uint32_t>& indices){
    const auto valid=[](const glm::vec3& n){
        const float q=glm::dot(n,n);
        return std::isfinite(q)&&q>1e-14f;
    };
    std::vector<glm::vec3> faceSum(vertices.size(),glm::vec3(0));
    for(size_t i=0;i+2<indices.size();i+=3){
        const auto a=indices[i],b=indices[i+1],c=indices[i+2];
        if(a>=vertices.size()||b>=vertices.size()||c>=vertices.size())continue;
        const auto n=glm::cross(vertices[b].Position-vertices[a].Position,vertices[c].Position-vertices[a].Position);
        if(valid(n)){faceSum[a]+=n;faceSum[b]+=n;faceSum[c]+=n;}
    }
    using Key=std::array<int64_t,3>;
    std::map<Key,std::vector<size_t>> coincident;
    std::vector<glm::vec3> source;
    source.reserve(vertices.size());
    constexpr float scale=100000.0f; // 10 micrometre position buckets
    for(size_t i=0;i<vertices.size();++i){
        auto& v=vertices[i];
        v.Normal=valid(v.Normal)?glm::normalize(v.Normal):valid(faceSum[i])?glm::normalize(faceSum[i]):glm::vec3(0,1,0);
        source.push_back(v.Normal);
        const auto p=v.Position;
        if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||
           std::abs(p.x)>1e6f||std::abs(p.y)>1e6f||std::abs(p.z)>1e6f)continue;
        coincident[{std::llround(p.x*scale),std::llround(p.y*scale),std::llround(p.z*scale)}].push_back(i);
    }
    // Merge nearly parallel normals on duplicated UV vertices, but never
    // average across a sharp edge or an excessive coincident shell group.
    for(const auto& [key,group]:coincident){
        (void)key;
        if(group.size()<2||group.size()>64)continue;
        for(auto i:group){
            glm::vec3 sum(0);
            for(auto j:group){
                if(glm::dot(source[i],source[j])>=.9659258f &&
                   glm::length(vertices[i].Position-vertices[j].Position)<=.00001f)
                    sum+=source[j];
            }
            if(valid(sum))vertices[i].Normal=glm::normalize(sum);
        }
    }
}
}
