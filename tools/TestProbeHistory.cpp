#include "Renderer/Temporal/ProbeHistory.hpp"
#include <cstdlib>
#include <iostream>

using MyEngine::Temporal::ProbeLightingHistoryCap;
using MyEngine::Temporal::RelativeProbeLightDelta;

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

int main() {
    const auto near = [](float a, float b) { return std::abs(a-b) < 1e-5f; };
    Require(near(ProbeLightingHistoryCap(0,0,0,0), .99f), "stationary history cap");
    const auto mid = ProbeLightingHistoryCap(.000875f,0,0,0);
    Require(near(mid, .67f), "slow movement uses a continuous partial response");
    Require(near(ProbeLightingHistoryCap(.1f,0,0,0), .35f), "large move preserves bounded history");
    Require(near(ProbeLightingHistoryCap(0,.1f,0,0), .35f), "rapid tint response");
    Require(near(ProbeLightingHistoryCap(0,0,0,.1f), .35f), "rapid sky response");
    Require(near(RelativeProbeLightDelta(0,0),0), "dark-to-dark");
    Require(near(RelativeProbeLightDelta(.002f,0), .2f), "near-dark transition");
    Require(near(RelativeProbeLightDelta(0,.002f),.2f), "symmetric light change");
    float radiance = 1.0f;
    const auto night = ProbeLightingHistoryCap(0,0,RelativeProbeLightDelta(1,0),0);
    radiance *= night;
    Require(radiance > 0.0f && radiance < .4f, "brightness follows a sudden transition without a history reset");
}
