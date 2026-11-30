#pragma once
// ===========================================================================
// OceanRenderer.hpp  –  GTA VI-szintű fotoreális óceán DX12 renderelő
// Gerstner-hullámok, tesszellált végtelen mesh, foam, SSS, SSR
// ===========================================================================

#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12Shadows.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/glm.hpp>
#include "Renderer/DX12/SampledGraphicsPipeline.hpp"
#include <array>
#include <vector>

namespace MyEngine
{

struct OceanWave
{
    glm::vec2 Direction    = { 1.0f, 0.0f };
    float     Amplitude    = 0.3f;
    float     Wavelength   = 12.0f;
};

struct OceanSettings
{
    glm::vec3 DeepWaterColor   = { 0.02f, 0.11f, 0.18f };
    float     TransparencyDepth= 4.0f;
    glm::vec3 ScatterColor     = { 0.03f, 0.22f, 0.20f };
    float     ScatterIntensity = 1.4f;
    glm::vec3 FoamColor        = { 0.90f, 0.92f, 0.95f };
    float     FoamCoverage     = 0.35f;
    glm::vec2 WindDirection    = { 1.0f, 0.4f };
    float     WindSpeed        = 7.0f;
    float     Time             = 0.0f;
    float     SeaLevel         = -3.0f;
    float     WaveAmplitudeScale = 1.0f;
    bool      ShorelineEnabled = false;
    float     ShorelineZ = 14.1f;

    // 8 Gerstner hullám
    std::array<OceanWave, 8> Waves;

    // LOD
    float NearDetailDistance = 90.0f;
    float FarDetailDistance  = 1100.0f;
    float MaxDistance        = 1400.0f;
};

// GPU constant buffer layout (megfelel az Ocean.hlsl OceanCB-nek)
struct OceanCB
{
    glm::vec4 OceanColor;
    glm::vec4 OceanScatter;
    glm::vec4 OceanFoam;
    glm::vec4 OceanWind;
    glm::vec4 OceanLOD;
    glm::vec4 WaveDir[8];
    glm::mat4 OceanViewProj;
    glm::vec4 OceanCameraPos;
    glm::vec4 OceanLightDir;
    glm::vec4 OceanLightColor;
    glm::vec4 OceanSnapOffset;
    glm::vec4 OceanShore; // enabled, shoreline Z, geometry grid size, reserved
    glm::vec4 OceanEnvironment; // physical sky, altitude km, IBL intensity, sun angular radius
    std::array<glm::mat4,DX12Shadows::CascadeCount> LightViewProj;
    glm::vec4 ShadowCameraPosition;
};

class OceanRenderer
{
public:
    OceanSettings Settings;

    // rootSig paraméter meghagyva kompatibilitásból, de az OceanRenderer
    // saját root signature-t hoz létre (space1 regisztertérben)
    bool Init(DX12Context& ctx, ID3D12Device* device,
              ID3D12RootSignature* /*unused*/, UINT sampleCount);
    void Shutdown();
    void SelectSampleCount(UINT count) { m_OceanPSO.Select(count); }

    // Frissíti a hullám CPU animációt és feltölti a GPU-ra
    void Update(float deltaTime);
    void SetTime(float seconds) { Settings.Time=seconds; }

    // Rendereli az óceánt az aktuális frame-be
    void Render(ID3D12GraphicsCommandList* cmd,
                const glm::mat4& viewProj,
                const glm::vec3& cameraPos,
                D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr,
                const glm::vec3& lightDir,
                const glm::vec3& lightColor,
                float lightIntensity, UINT frameIndex, UINT viewId,
                D3D12_GPU_VIRTUAL_ADDRESS atmosphere, glm::vec4 environment,
                const DX12Shadows& shadows, const std::array<glm::mat4,DX12Shadows::CascadeCount>& lightMatrices,
                bool shadowsEnabled);

    void SetGridSize(UINT tiles, float tileSizeMeters)
    {
        m_GridTiles    = tiles;
        m_TileSize     = tileSizeMeters;
        m_NeedsRebuild = true;
    }

private:
    bool CreateOwnRootSignature(ID3D12Device* device);

    // Végtelen óceán grid generálás (kamera-centrált)
    void BuildGrid(ID3D12Device* device);
    void UploadConstants(ID3D12Device* device);

    // PSO, shader
    ComPtr<ID3D12RootSignature> m_OwnRootSig;
    SampledGraphicsPipeline m_OceanPSO;
    ComPtr<ID3D12PipelineState> m_OceanWireframePSO;

    // Mesh (ocean patch)
    ComPtr<ID3D12Resource> m_VertexBuffer;
    ComPtr<ID3D12Resource> m_IndexBuffer;
    ComPtr<ID3D12Resource> m_VertexUpload;
    ComPtr<ID3D12Resource> m_IndexUpload;
    D3D12_VERTEX_BUFFER_VIEW m_VBView{};
    D3D12_INDEX_BUFFER_VIEW  m_IBView{};
    UINT m_IndexCount = 0;

    struct ViewConstants {
        ComPtr<ID3D12Resource> buffer;
        OceanCB* mapped = nullptr;
    };
    // Separate allocation for every viewport and in-flight frame.
    std::array<std::array<ViewConstants, DX12Context::FrameCount>, 8> m_Constants;
    ComPtr<ID3D12Device> m_Device;

    // 128x128 cells at 16 m cover the ocean fade radius and sample swell
    // without the severe aliasing of the former coarse 32x32 mesh.
    UINT  m_GridTiles    = 128;
    float m_TileSize     = 16.0f;
    bool  m_NeedsRebuild = true;
    bool  m_Initialized  = false;

    // saját RS (space1)
    // m_RootSig nem kell, az OwnRootSig helyettesíti
};

} // namespace MyEngine
