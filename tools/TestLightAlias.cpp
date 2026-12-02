#include "LightAlias.hpp"
#include <cassert>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>

using namespace MyEngine::Lighting;
static void Verify(const std::vector<double>& weights){
    auto t=BuildLightAliasTable(weights);
    assert(t.size()==weights.size());
    if(t.empty())return;
    std::vector<double> pmf(t.size());
    const double n=static_cast<double>(t.size());
    for(size_t i=0;i<t.size();++i){
        assert(t[i].alias<t.size());
        assert(t[i].threshold>=0&&t[i].threshold<=1);
        pmf[i]+=double(t[i].threshold)/n;
        pmf[t[i].alias]+=(1.0-double(t[i].threshold))/n;
    }
    assert(std::abs(std::accumulate(pmf.begin(),pmf.end(),0.0)-1.0)<1e-10);
    for(size_t i=0;i<t.size();++i){
        assert(pmf[i]>0.0);
        assert(std::abs(pmf[i]*t[i].inversePmf-1.0)<2e-5);
    }
}
int main(){
    Verify({});Verify({1.0});Verify({0.0,0.0,0.0});
    Verify({1.0,2.0,3.0,10000.0});
    Verify({0.0,-1.0,std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::infinity(),1e308});
    std::vector<double> many(10000,1.0);many.back()=1e8;Verify(many);
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> ex(-12.0,12.0);
    for(int trial=0;trial<100;++trial){
        std::vector<double> w(2+trial*7);
        for(auto& x:w)x=std::pow(10.0,ex(rng));
        Verify(w);
    }
    std::cout<<"Light alias PMF checks passed\n";
}
