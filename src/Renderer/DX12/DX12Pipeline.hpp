#pragma once

#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl.h>
#include <glm/glm.hpp>
#include <array>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

class HillaireAtmosphere;

struct FrameCB
{
    glm::mat4 Model;
    glm::mat4 ViewProj;
    std::array<glm::mat4, 3> LightViewProj;
    glm::mat4 NormalMatrix;
    glm::vec4 Color;
    glm::vec4 LightDir;
    glm::vec4 LightColor;
    glm::vec4 CameraPosition;
    glm::vec4 Material;
    glm::vec4 SurfaceControls;
    glm::vec4 Emission;
    glm::vec4 TextureTransform;
    glm::vec4 Finish;
    glm::vec4 RenderOptions;
    glm::vec4 HeadlightLeft;
    glm::vec4 HeadlightRight;
    glm::vec4 HeadlightDirection;
    glm::vec4 ShadowCameraPosition;
    glm::vec4 ShadowCameraForward;
    glm::mat4 ReflectionCarInverse;
    glm::uvec4 MaterialAtlas;
    glm::vec4 Foliage{};
    glm::vec4 MaterialFlags{};
    glm::vec4 SurfaceMapControls{1,1,0.06f,0};
    glm::vec4 Corrosion{};
    glm::vec4 PbrControls{0.5f,1.0f,10000.0f,0.0f};
    glm::vec4 DetailControls{4.0f,1.0f,1.0f,1.0f};
    glm::vec4 AnisotropyControls{};
    glm::vec4 EnvironmentControls{};
    glm::vec4 AtmosphereControls{};
    glm::mat4 PreviousClip{0};
    // Per-draw GI controls, always initialized. x=intensity, y=explicit debug mode, z=active.
    glm::vec4 DDGIControls{0.0f};
    // x = temporal jitter phase (0..15), y = temporal accumulation enabled.
    // Used to rotate ordered alpha-test masks so the resolve pass can converge.
    glm::vec4 TemporalControls{0.0f};
};

// 64-byte raw light record; shader reads four float4 values at t11.
struct SceneLightRecord {
    glm::vec4 position{},color{},direction{},spot{};
};
static_assert(sizeof(SceneLightRecord)==64);
static_assert(sizeof(FrameCB)<1024);

// Hillaire atmosphere constants (register b2) - must match cbuffer HillaireParams in Scene.hlsl
struct HillaireParamsCB
{
    glm::vec4 solar_irradiance_sunAngular;  // xyz = irradiance, w = sun_angular_radius
    glm::vec4 rayleigh_scattering_pad0;     // xyz = scattering, w = pad0
    glm::vec4 mie_scattering_bottom_radius; // xyz = scattering, w = bottom_radius
    glm::vec4 mie_extinction_top_radius;    // xyz = extinction, w = top_radius
    glm::vec4 absorption_phase_g;           // xyz = absorption, w = mie_phase_function_g
    glm::vec4 pad1_dims;                    // x = pad1, y = transWidth, z = transHeight, w = scatterRSize
    glm::vec4 scatter_dims_pad;             // x = scatterMuSize, y = scatterMuSSize, z = scatterNuSize, w = pad
};

class DX12Pipeline
{
public:
    bool SupportsTrace = false;
    bool Create(ID3D12Device* device, UINT sampleCount);
    void Bind(ID3D12GraphicsCommandList* cmdList) const;
    void BindTwoSided(ID3D12GraphicsCommandList* cmdList) const;
    void BindInstanced(ID3D12GraphicsCommandList* cmdList,bool twoSided) const;
    struct AtmosphereFrame {
        ComPtr<ID3D12Resource> buffer;
        glm::vec4 key{0};
        glm::vec4 medium{0};
        float cloudCoverage=-1.0f;
        float cloudTime=-1.0f;
        bool initialized=false;
    };
    D3D12_GPU_VIRTUAL_ADDRESS GenerateAtmosphere(ID3D12GraphicsCommandList* cmd, ID3D12Device* device,
        AtmosphereFrame& frame, glm::vec4 sunAndAltitude, glm::vec4 medium,float cloudCoverage=0.0f,
        float cloudTime=0.0f) const;
    static constexpr UINT kAtmosphereRootSlot=6;
    static constexpr UINT kSceneLightsRootSlot=7;
    // Same b1 slots used by DrawSky and the surface pixel shaders.
    void BindSun(ID3D12GraphicsCommandList* cmd,glm::vec4 towardSun,glm::vec4 color) const;
    void DrawSky(ID3D12GraphicsCommandList* cmd, const glm::mat4& inverseViewProjection,
                 glm::vec4 sunDirection, glm::vec4 sunColor, glm::vec4 observer, glm::vec4 renderOptions,
                 D3D12_GPU_VIRTUAL_ADDRESS materialTexels, glm::vec4 environmentSettings,
                 D3D12_GPU_VIRTUAL_ADDRESS atmosphere) const;
    void DrawToneMap(ID3D12GraphicsCommandList* cmd, ID3D12DescriptorHeap* scene,
                     const glm::mat4& viewProjection, glm::vec4 viewport, glm::vec4 options, glm::vec4 camera,
                     glm::vec4 sun,glm::vec4 sunColor,D3D12_GPU_VIRTUAL_ADDRESS environmentCB,
                     D3D12_GPU_VIRTUAL_ADDRESS materials,D3D12_GPU_VIRTUAL_ADDRESS atmosphere,glm::vec3 effects) const;

    // Update Hillaire atmosphere constants (register b2)


    ID3D12RootSignature* GetRootSignature() const { return m_RootSignature.Get(); }
    ID3D12PipelineState* GetPSO() const { return m_PSO.Get(); }

    // Hillaire LUT descriptor table slot in the root signature
    static constexpr UINT kHillaireLUTRootSlot = 6;   // descriptor table: 3 SRVs (t7-t9)
    static constexpr UINT kHillaireCBRootSlot = 7;    // CBV b2: Hillaire atmosphere constants

private:
    ComPtr<ID3D12RootSignature> m_RootSignature;
    ComPtr<ID3D12RootSignature> m_SkyRootSignature;
    ComPtr<ID3D12RootSignature> m_PostRootSignature;
    ComPtr<ID3D12RootSignature> m_AtmosphereComputeRoot;
    std::array<ComPtr<ID3D12PipelineState>,6> m_AtmosphereComputePSO;
    UINT m_SceneGeometryRegister = 3;
    ComPtr<ID3D12PipelineState> m_PSO;
    ComPtr<ID3D12PipelineState> m_TwoSidedPSO;
    ComPtr<ID3D12PipelineState> m_InstancedPSO,m_InstancedTwoSidedPSO;
    ComPtr<ID3D12PipelineState> m_SkyPSO;
    ComPtr<ID3D12PipelineState> m_ToneMapPSO;

    // HillaireParams constant buffer (register b2)
    ComPtr<ID3D12Resource> m_HillaireParamsCB;
    UINT8* m_HillaireParamsCBMapped = nullptr;
    HillaireParamsCB m_HillaireParamsData{};
};

} // namespace MyEngine
