#pragma once
#include <cstdint>
#include <cstddef>
#include <functional>
#include <queue>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace MyEngine::RenderGraph {
// Graph resources identify a whole logical resource. Imports delegate state
// changes to the owning RHI; a transient must be supplied with backing storage
// by its owner. Graph callbacks run on one direct queue, in dependency order.
class FrameGraph {
public:
    using Resource=std::size_t;
    using Pass=std::size_t;
    using State=std::uint32_t;
    enum class Access {Read,Write,ReadWrite};
    struct Use {Resource resource;Access access;State state;};
    using Transition=std::function<void(State)>;
    using Execute=std::function<void()>;
    using Observer=std::function<void(const std::string&,bool)>;
    Resource Import(std::string name,Transition transition){return AddResource(std::move(name),std::move(transition),true);}
    Resource Declare(std::string name,Transition transition){return AddResource(std::move(name),std::move(transition),false);}
    Pass AddPass(std::string name,std::vector<Use> uses,Execute execute){
        if(!execute)throw std::invalid_argument("Render graph pass has no executor");
        for(std::size_t i=0;i<uses.size();++i){
            if(uses[i].resource>=resources_.size())throw std::out_of_range("Render graph resource");
            for(std::size_t j=0;j<i;++j)if(uses[i].resource==uses[j].resource)
                throw std::invalid_argument("Declare one combined access per pass/resource");
        }
        passes_.push_back({std::move(name),std::move(uses),std::move(execute),{}});
        return passes_.size()-1;
    }
    void After(Pass pass,Pass predecessor){
        if(pass>=passes_.size()||predecessor>=passes_.size()||pass==predecessor)
            throw std::invalid_argument("Invalid render graph dependency");
        passes_[pass].after.push_back(predecessor);
    }
    std::vector<Pass> Compile()const{
        const auto n=passes_.size(),invalid=n;
        std::vector<std::vector<Pass>> successors(n);
        std::vector<std::size_t> indegree(n,0);
        struct Hazard {Pass writer;std::vector<Pass> readers;bool initialized;};
        std::vector<Hazard> hazards;hazards.reserve(resources_.size());
        for(const auto& r:resources_)hazards.push_back({invalid,{},r.imported});
        auto edge=[&](Pass from,Pass to){
            if(from==invalid||from==to)return;
            // Duplicate edges are harmless if counted/decremented symmetrically.
            successors[from].push_back(to);++indegree[to];
        };
        for(Pass p=0;p<n;++p){
            for(auto d:passes_[p].after)edge(d,p);
            for(const auto& u:passes_[p].uses){
                auto& h=hazards[u.resource];
                if(u.access!=Access::Write&&!h.initialized)
                    throw std::logic_error("Read before first write: "+resources_[u.resource].name);
                edge(h.writer,p);
                if(u.access==Access::Read)h.readers.push_back(p);
                else {
                    for(auto reader:h.readers)edge(reader,p);
                    h.readers.clear();h.writer=p;h.initialized=true;
                }
            }
        }
        std::priority_queue<Pass,std::vector<Pass>,std::greater<Pass>> ready;
        for(Pass p=0;p<n;++p)if(!indegree[p])ready.push(p);
        std::vector<Pass> order;order.reserve(n);
        while(!ready.empty()){
            const auto p=ready.top();ready.pop();order.push_back(p);
            for(auto next:successors[p])if(--indegree[next]==0)ready.push(next);
        }
        if(order.size()!=n)throw std::logic_error("Render graph dependency cycle");
        return order;
    }
    void Run(const Observer& observer={})const{
        const auto order=Compile();
        for(const auto p:order){
            const auto& pass=passes_[p];
            if(observer)observer(pass.name,true);
            for(const auto& u:pass.uses)if(resources_[u.resource].transition)resources_[u.resource].transition(u.state);
            pass.execute();
            if(observer)observer(pass.name,false);
        }
    }
private:
    struct ResourceInfo {std::string name;Transition transition;bool imported;};
    struct PassInfo {std::string name;std::vector<Use> uses;Execute execute;std::vector<Pass> after;};
    Resource AddResource(std::string name,Transition transition,bool imported){
        resources_.push_back({std::move(name),std::move(transition),imported});return resources_.size()-1;
    }
    std::vector<ResourceInfo> resources_;
    std::vector<PassInfo> passes_;
};
}
