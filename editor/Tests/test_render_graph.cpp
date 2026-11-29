#include "TestFramework.h"
#include "../../src/Renderer/Graph/FrameGraph.hpp"
using MyEngine::RenderGraph::FrameGraph;
SZ_TEST(RenderGraph_HazardsAndTransitions){
    FrameGraph g;std::vector<int> calls;
    auto r=g.Declare("HDR",[&](auto s){calls.push_back(int(s));});
    g.AddPass("opaque",{{r,FrameGraph::Access::Write,1}},[&]{calls.push_back(10);});
    g.AddPass("composite",{{r,FrameGraph::Access::Read,2}},[&]{calls.push_back(20);});
    g.AddPass("overwrite",{{r,FrameGraph::Access::Write,3}},[&]{calls.push_back(30);});
    g.Run();CHECK(calls==std::vector<int>({1,10,2,20,3,30}));
}
SZ_TEST(RenderGraph_RejectUninitializedAndCycles){
    FrameGraph g;auto r=g.Declare("depth",{});
    g.AddPass("read",{{r,FrameGraph::Access::Read,1}},[]{});
    bool threw=false;try{g.Compile();}catch(const std::logic_error&){threw=true;}CHECK(threw);
    FrameGraph c;auto a=c.AddPass("A",{},[]{});auto b=c.AddPass("B",{},[]{});
    c.After(a,b);c.After(b,a);threw=false;try{c.Compile();}catch(const std::logic_error&){threw=true;}CHECK(threw);
}
SZ_TEST(RenderGraph_ExplicitOrderingAndReadWrite){
    FrameGraph g;auto r=g.Import("history",{});
    auto a=g.AddPass("sample",{{r,FrameGraph::Access::ReadWrite,1}},[]{});
    auto b=g.AddPass("independent",{},[]{});
    g.After(a,b);CHECK(g.Compile()==std::vector<FrameGraph::Pass>({b,a}));
}
