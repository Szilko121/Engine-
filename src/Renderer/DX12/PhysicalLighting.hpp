#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
namespace MyEngine {
// Filament v1.81.0 filament/src/Exposure.cpp, Apache-2.0.
// Copyright (C) 2015 The Android Open Source Project.
// Native HDR values are pre-exposed by 1/10000.
inline float PhysicalExposureEV(float aperture,float seconds,float iso,float compensation) {
    float ev100=std::log2(std::max(aperture,.5f)*std::max(aperture,.5f) /
        std::max(seconds,.00001f)*100/std::max(iso,1.0f));
    return std::log2(10000.0f/1.2f)-ev100+compensation;
}
inline glm::vec3 TemperatureRGB(float kelvin) {
    float t=std::clamp(kelvin,1000.0f,15000.0f)/100;
    float r=t<=66 ? 255 : 329.698727446f*std::pow(t-60,-.1332047592f);
    float g=t<=66 ? 99.4708025861f*std::log(t)-161.1195681661f : 288.1221695283f*std::pow(t-60,-.0755148492f);
    float b=t>=66 ? 255 : t<=19 ? 0 : 138.5177312231f*std::log(t-10)-305.0447927307f;
    return glm::clamp(glm::vec3(r,g,b)/255.0f,glm::vec3(.001f),glm::vec3(1));
}
}
