#pragma once
#include <algorithm>
#include <cmath>

namespace MyEngine::Temporal {

// Keep deep history when lighting is stationary. Use recent radiance when
// the lighting changes, without restarting probe confidence or ray phases.
inline float ProbeLightingHistoryCap(float directionDelta, float tintDelta,
                                     float powerDelta, float skyDelta) {
    const float change = std::max({
        directionDelta / 0.00175f, // chord length, ~0.1 degree for unit vectors
        tintDelta / 0.025f,
        powerDelta / 0.035f,
        skyDelta / 0.035f,
    });
    const float response = std::clamp(change, 0.0f, 1.0f);
    return 0.99f - 0.64f * response;
}

inline float RelativeProbeLightDelta(float previous, float current) {
    return std::abs(previous - current) /
        std::max({std::abs(previous), std::abs(current), 0.01f});
}

} // namespace MyEngine::Temporal
