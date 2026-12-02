#include "TestFramework.h"
#include "../../src/Renderer/Graph/KepkockaGraf.hpp"
using MyEngine::Grafika::KepkockaGraf;
SZ_TEST(RenderGraph_HazardsAndTransitions){
    KepkockaGraf g;std::vector<int> calls;
    auto r=g.Nyilvantart("HDR",[&](auto s){calls.push_back(int(s));});
    g.MenetetHozzaad("opaque",{{r,KepkockaGraf::Hozzaferes::Iras,KepkockaGraf::Allapot::RenderCel}},[&]{calls.push_back(10);});
    g.MenetetHozzaad("composite",{{r,KepkockaGraf::Hozzaferes::Olvas,KepkockaGraf::Allapot::PixelShaderOlvasas}},[&]{calls.push_back(20);});
    g.MenetetHozzaad("overwrite",{{r,KepkockaGraf::Hozzaferes::Iras,KepkockaGraf::Allapot::RenderCel}},[&]{calls.push_back(30);});
    g.Futtat();CHECK(calls==std::vector<int>({1,10,3,20,1,30}));
}
SZ_TEST(RenderGraph_RejectUninitializedAndCycles){
    KepkockaGraf g;auto r=g.Nyilvantart("depth",{});
    g.MenetetHozzaad("read",{{r,KepkockaGraf::Hozzaferes::Olvas,KepkockaGraf::Allapot::PixelShaderOlvasas}},[]{});
    bool threw=false;try{g.Fordit();}catch(const std::logic_error&){threw=true;}CHECK(threw);
    KepkockaGraf c;auto a=c.MenetetHozzaad("A",{},[]{});auto b=c.MenetetHozzaad("B",{},[]{});
    c.Utan(a,b);c.Utan(b,a);threw=false;try{c.Fordit();}catch(const std::logic_error&){threw=true;}CHECK(threw);
}
SZ_TEST(RenderGraph_ExplicitOrderingAndReadWrite){
    KepkockaGraf g;auto r=g.Importal("history",{});
    auto a=g.MenetetHozzaad("sample",{{r,KepkockaGraf::Hozzaferes::OlvasIras,KepkockaGraf::Allapot::PixelShaderOlvasas}},[]{});
    auto b=g.MenetetHozzaad("independent",{},[]{});
    g.Utan(a,b);CHECK(g.Fordit()==std::vector<KepkockaGraf::Menet>({b,a}));
}
