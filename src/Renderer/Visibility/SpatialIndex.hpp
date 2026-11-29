#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace MyEngine::Visibility {
using Point=std::array<float,3>;
using Plane=std::array<float,4>;
using Frustum=std::array<Plane,6>;
struct Bounds {
    Point min{},max{};
    bool alwaysVisible=false;
};
struct QueryStats {
    std::size_t testedNodes=0,testedObjects=0,visible=0;
};

// Conservative bounds: a malformed box is never silently culled.
inline bool Unbounded(const Bounds& b) {
    if(b.alwaysVisible)return true;
    for(unsigned i=0;i<3;++i)
        if(!std::isfinite(b.min[i])||!std::isfinite(b.max[i])||b.min[i]>b.max[i])return true;
    return false;
}
inline Bounds Merge(const Bounds& a,const Bounds& b) {
    Bounds out;
    for(unsigned i=0;i<3;++i){out.min[i]=std::min(a.min[i],b.min[i]);out.max[i]=std::max(a.max[i],b.max[i]);}
    return out;
}
inline float Center(const Bounds& b,unsigned axis){return b.min[axis]*0.5f+b.max[axis]*0.5f;}
inline double Area(const Bounds& b) {
    const double x=double(b.max[0])-b.min[0],y=double(b.max[1])-b.min[1],z=double(b.max[2])-b.min[2];
    return 2.0*(x*y+x*z+y*z);
}
// -1 outside; 0 intersecting; 1 entirely inside. D3D clip planes are supplied by the caller.
inline int Classify(const Bounds& b,const Frustum& planes) {
    if(Unbounded(b))return 0;
    bool inside=true;
    for(const auto& p:planes){
        double lo=p[3],hi=p[3];
        for(unsigned axis=0;axis<3;++axis){
            const double a=double(p[axis])*b.min[axis],c=double(p[axis])*b.max[axis];
            lo+=std::min(a,c);hi+=std::max(a,c);
        }
        if(hi < -0.001)return -1;
        inside &= lo>=0.001;
    }
    return inside?1:0;
}

// CPU spatial hierarchy shared by camera and shadow-cascade visibility.
// It contains indices, never pointers into a mutable scene. Refit on motion,
// rebuild when membership or measured hierarchy quality changes. Submission
// order is preserved so existing transparent and overlay draws do not reorder.
class SpatialIndex {
    static constexpr std::size_t LeafSize=16;
    static constexpr std::size_t Invalid=std::numeric_limits<std::size_t>::max();
    struct Node {Bounds bounds;std::size_t begin=0,end=0,left=Invalid,right=Invalid;};
    std::vector<Bounds> boxes_;
    std::vector<std::size_t> order_,unbounded_,visible_;
    std::vector<Node> nodes_;
    std::vector<std::uint8_t> marks_,membership_;
    double baseline_=0;
    QueryStats stats_{};
    std::size_t rebuilds_=0;
    std::size_t BuildNode(std::size_t begin,std::size_t end){
        const std::size_t id=nodes_.size();
        Node n;n.begin=begin;n.end=end;n.bounds=boxes_[order_[begin]];
        Point lo{},hi{};
        for(unsigned axis=0;axis<3;++axis)lo[axis]=hi[axis]=Center(n.bounds,axis);
        for(auto i=begin+1;i<end;++i){
            const auto& b=boxes_[order_[i]];n.bounds=Merge(n.bounds,b);
            for(unsigned a=0;a<3;++a){float c=Center(b,a);lo[a]=std::min(lo[a],c);hi[a]=std::max(hi[a],c);}
        }
        nodes_.push_back(n);
        if(end-begin<=LeafSize)return id;
        unsigned axis=0;
        for(unsigned a=1;a<3;++a)if(double(hi[a])-lo[a]>double(hi[axis])-lo[axis])axis=a;
        const std::size_t mid=begin+(end-begin)/2;
        std::nth_element(order_.begin()+begin,order_.begin()+mid,order_.begin()+end,[&](auto a,auto b){
            const float x=Center(boxes_[a],axis),y=Center(boxes_[b],axis);
            return x==y?a<b:x<y;
        });
        const auto left=BuildNode(begin,mid),right=BuildNode(mid,end);
        nodes_[id].left=left;nodes_[id].right=right;
        return id;
    }
    double Quality() const {
        if(nodes_.empty())return 0;
        const double root=std::max(Area(nodes_[0].bounds),1e-20);
        double sum=0;
        for(const auto& n:nodes_)sum+=Area(n.bounds)/root*(n.left==Invalid?double(n.end-n.begin):1.0);
        return sum;
    }
    void Rebuild(){
        nodes_.clear();order_.clear();unbounded_.clear();
        order_.reserve(boxes_.size());
        for(std::size_t i=0;i<boxes_.size();++i)
            (membership_[i]?unbounded_:order_).push_back(i);
        if(!order_.empty()){nodes_.reserve(order_.size()/4+2);BuildNode(0,order_.size());}
        baseline_=Quality();++rebuilds_;
    }
    void Refit(){
        for(std::size_t i=nodes_.size();i-->0;){
            auto& n=nodes_[i];
            if(n.left!=Invalid)n.bounds=Merge(nodes_[n.left].bounds,nodes_[n.right].bounds);
            else {
                n.bounds=boxes_[order_[n.begin]];
                for(auto j=n.begin+1;j<n.end;++j)n.bounds=Merge(n.bounds,boxes_[order_[j]]);
            }
        }
    }
    void Visit(std::size_t id,const Frustum& f){
        const auto& n=nodes_[id];++stats_.testedNodes;
        const int c=Classify(n.bounds,f);
        if(c<0)return;
        if(c>0){for(auto i=n.begin;i<n.end;++i)marks_[order_[i]]=1;return;}
        if(n.left!=Invalid){Visit(n.left,f);Visit(n.right,f);return;}
        for(auto i=n.begin;i<n.end;++i){
            ++stats_.testedObjects;
            if(Classify(boxes_[order_[i]],f)>=0)marks_[order_[i]]=1;
        }
    }
public:
    void Update(const std::vector<Bounds>& bounds){
        bool changed=membership_.size()!=bounds.size();
        membership_.resize(bounds.size());
        boxes_=bounds;
        for(std::size_t i=0;i<bounds.size();++i){
            const std::uint8_t m=Unbounded(bounds[i])?1:0;
            changed|=membership_[i]!=m;membership_[i]=m;
        }
        if(changed || (nodes_.empty() && unbounded_.size()!=bounds.size()))Rebuild();
        else {
            Refit();
            if(baseline_>0 && Quality()>baseline_*2.0)Rebuild();
        }
    }
    const std::vector<std::size_t>& Query(const Frustum& f){
        marks_.assign(boxes_.size(),0);visible_.clear();stats_={};
        for(auto i:unbounded_)marks_[i]=1;
        if(!nodes_.empty())Visit(0,f);
        // Retain the source draw order; no sort and no per-query allocation after warmup.
        for(std::size_t i=0;i<marks_.size();++i)if(marks_[i])visible_.push_back(i);
        stats_.visible=visible_.size();return visible_;
    }
    const QueryStats& Stats()const{return stats_;}
    std::size_t RebuildCount()const{return rebuilds_;}
};
}
