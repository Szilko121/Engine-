#pragma once
// ===========================================================================
// TerrainRenderer.hpp  –  Nyílt világ terep rendszer
// Virtual texture, tesszellálás, 4-réteg splat, LOD streaming
// ===========================================================================

#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/glm.hpp>
#include "Renderer/DX12/SampledGraphicsPipeline.hpp"
#include <vector>
#include <array>
#include <functional>

namespace MyEngine
{

struct TerrainLayer
{
    std::wstring AlbedoPath;
    std::wstring NormalPath;
    float Tiling    = 4.0f;   // UV tiling (1 méter / tiling)
    float Roughness = 0.80f;
    float Metallic  = 0.0f;
    float BlendSharpness = 1.0f;
};

struct TerrainSettings
{
    // Méret
    float WidthMeters  = 2048.0f;
    float HeightMeters = 2048.0f;
    float MaxHeightM   = 80.0f;    // maximális csúcsmagasság
    float HeightOffset = 0.0f;

    // LOD/tesszellálás
    float PatchSizeMeters = 16.0f;
    float MaxDistance     = 2000.0f;
    float MaxTessFactor   = 32.0f;
    float LODBias         = 0.5f;

    // Blending
    float CliffSteepness = 0.6f;   // normál.y alatt kő
    float SnowHeight     = 70.0f;  // ennél magasabbra hó
    float WetThreshold   = 0.3f;   // nedvesség blend-el
    float ErosionStrength= 0.4f;

    // 4 textúra réteg
    std::array<TerrainLayer, 4> Layers;
};

class TerrainRenderer
{
public:
    TerrainSettings Settings;

    bool Init(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList,
              ID3D12RootSignature* rootSig, UINT sampleCount);
    void Shutdown();
    void SelectSampleCount(UINT count) { m_TerrainPSO.Select(count); }

    // Procedurális heightmap generálás
    void GenerateHeightmap(UINT resolution = 1024,
                           float scale = 1.0f, float roughness = 0.6f,
                           unsigned seed = 42);

    // Vagy betölt meglévő RAW16 fájlból
    bool LoadHeightmap(const std::wstring& path, UINT resolution);

    // Splat map festés CPU-n
    void PaintSplat(glm::vec2 center, float radius, int layer, float strength);

    // Minden frame: a kamera körüli patcheket kiválasztja és renderi
    void Render(ID3D12GraphicsCommandList* cmd,
                const glm::vec3& cameraPos,
                const glm::mat4& viewProj,
                D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr);

    // Magasság lekérdezés CPU-n (játékos/NPC pozicionáláshoz)
    float SampleHeight(float x, float z) const;
    glm::vec3 SampleNormal(float x, float z) const;

    bool IsInitialized() const { return m_Initialized; }

private:
    void BuildPatchGrid(ID3D12Device* device);
    void UploadHeightmap(ID3D12Device* device, ID3D12GraphicsCommandList* cmd);
    void UploadSplatMap(ID3D12Device* device, ID3D12GraphicsCommandList* cmd);
    void UploadTerrainCB(const glm::mat4& viewProj = glm::mat4(1.0f));

    // PSO (Hull+Domain shader tesszellálással)
    SampledGraphicsPipeline m_TerrainPSO;
    ComPtr<ID3D12PipelineState> m_TerrainWirePSO;
    ComPtr<ID3D12PipelineState> m_TerrainShadowPSO;

    // Heightmap textúra (R16_UNORM)
    ComPtr<ID3D12Resource> m_HeightmapTex;
    ComPtr<ID3D12Resource> m_HeightmapUpload;

    // Splat map (R8G8B8A8)
    ComPtr<ID3D12Resource> m_SplatMapTex;
    ComPtr<ID3D12Resource> m_SplatMapUpload;

    // Layer textúrák (albedo + normal per layer)
    ComPtr<ID3D12Resource> m_LayerAlbedos[4];
    ComPtr<ID3D12Resource> m_LayerNormals[4];

    // Patch quad buffer (egyszerű quad, tesszellálás bővíti)
    ComPtr<ID3D12Resource> m_PatchVB;
    D3D12_VERTEX_BUFFER_VIEW m_PatchVBView{};

    // Terrain CB
    ComPtr<ID3D12Resource> m_TerrainCB;
    void*                  m_MappedTerrainCB = nullptr;

    // CPU heightmap adat (height lekérdezéshez)
    std::vector<float> m_HeightData;
    UINT m_HMResolution = 0;

    // Splat CPU adat
    std::vector<glm::u8vec4> m_SplatData;
    bool m_SplatDirty = false;

    // Patch grid leíró
    struct Patch { glm::vec3 center; float size; };
    std::vector<Patch> m_Patches;
    UINT m_PatchCount = 0;

    bool m_Initialized = false;
    ComPtr<ID3D12RootSignature> m_OwnRootSig;
    ID3D12RootSignature* m_RootSig = nullptr;
};

} // namespace MyEngine
