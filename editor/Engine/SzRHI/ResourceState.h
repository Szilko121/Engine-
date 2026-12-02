#pragma once
#include <cstdint>

namespace sz::rhi {
enum class ResourceState : std::uint8_t {
    Kozos,
    RenderCel,
    MelysegIras,
    PixelShaderOlvasas,
    ComputeShaderOlvasas,
    NemRaszterIras,
    MasolasiForras,
    MasolasiCel,
    Megjelenites
};
}
