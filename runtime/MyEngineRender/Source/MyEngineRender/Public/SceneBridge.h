#pragma once
#include <stdint.h>

// Plain Win64 ABI shared by the editor executable and the monolithic runtime.
struct RenderEntity {
    float position[3], rotation[4], scale[3], color[3];
    float roughness, metallic, lightIntensity, sourceAngle;
    uint32_t kind, visible;
};
struct RenderCamera {
    float position[3], forward[3];
    float horizontalFov, orthoWidth;
};
