#pragma once
// ===========================================================================
// VegetationRenderer.hpp  –  Növényzet és fű rendszer
// GPU instancing, LOD átmenet, szélanimáció, billboardok
// ===========================================================================

#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/glm.hpp>
#include "Renderer/DX12/SampledGraphicsPipeline.hpp"
#include <vector>
#include <string>

namespace MyEngine
{

struct TreeInstance
{
    glm::vec3 Position  = { 0.0f, 0.0f, 0.0f };
    float     Rotation  = 0.0f;   // Y-tengely, radián
    float     Scale     = 1.0f;
    float     ScaleVar  = 0.1f;   // véletlen szórás
    int       Type      = 0;      // fa típus (textures index)
};

struct GrassInstance
{
    glm::vec3 Position  = { 0.0f, 0.0f, 0.0f };
    float     Height    = 0.4f;
    float     Width     = 0.08f;
    int       Type      = 0;
};

struct VegetationSettings
{
    // Szél
    glm::vec2 WindDirection  = { 1.0f, 0.3f };
    float     WindStrength   = 0.6f;
    float     GustFrequency  = 0.4f;
    float     GustStrength   = 1.2f;
    float     Turbulence     = 0.5f;
    float     SwayAmount     = 0.3f;

    // Foliage szín tinta
    glm::vec3 FoliageTint    = { 0.9f, 1.0f, 0.85f };
    float     SSSIntensity   = 0.8f;

    // LOD
    float LOD0Distance = 20.0f;
    float LOD1Distance = 60.0f;
    float BillboardDistance = 150.0f;
    float AlphaRef = 0.33f;
};

class VegetationRenderer
{
public:
    VegetationSettings Settings;

    bool Init(ID3D12Device* device, ID3D12RootSignature* /*rootSig_unused*/, UINT sampleCount);
    void Shutdown();
    void SelectSampleCount(UINT count) { m_TreePSO.Select(count); m_GrassPSO.Select(count); }

    void AddTree(const TreeInstance& tree) { m_Trees.push_back(tree); m_Dirty = true; }
    void AddGrass(const GrassInstance& g)  { m_Grass.push_back(g);   m_Dirty = true; }
    void ClearAll() { m_Trees.clear(); m_Grass.clear(); m_Dirty = true; }

    // Frissíti az instance buffereket (ha Dirty)
    void Update(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, float time,
                const glm::mat4& viewProj = glm::mat4(1.0f));

    // Fa renderelés (LOD 0+1 + billboard)
    void RenderTrees(ID3D12GraphicsCommandList* cmd,
                     const glm::vec3& cameraPos,
                     D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr);

    // Fű renderelés
    void RenderGrass(ID3D12GraphicsCommandList* cmd,
                     const glm::vec3& cameraPos,
                     D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr);

    int GetTreeCount()  const { return (int)m_Trees.size(); }
    int GetGrassCount() const { return (int)m_Grass.size(); }

private:
    void BuildTreeMesh(ID3D12Device* device);
    void BuildGrassMesh(ID3D12Device* device);
    void UploadInstances(ID3D12Device* device, ID3D12GraphicsCommandList* cmd);
    void UploadVegCB(float time, const glm::mat4& viewProj = glm::mat4(1.0f));

    // PSO
    SampledGraphicsPipeline m_TreePSO;
    SampledGraphicsPipeline m_GrassPSO;
    ComPtr<ID3D12PipelineState> m_BillboardPSO;

    // Tree quad LOD0 mesh
    ComPtr<ID3D12Resource> m_TreeVB;
    ComPtr<ID3D12Resource> m_TreeIB;
    D3D12_VERTEX_BUFFER_VIEW m_TreeVBView{};
    D3D12_INDEX_BUFFER_VIEW  m_TreeIBView{};
    UINT m_TreeIndexCount = 0;

    // Grass blade mesh
    ComPtr<ID3D12Resource> m_GrassVB;
    ComPtr<ID3D12Resource> m_GrassIB;
    D3D12_VERTEX_BUFFER_VIEW m_GrassVBView{};
    D3D12_INDEX_BUFFER_VIEW  m_GrassIBView{};
    UINT m_GrassIndexCount = 0;

    // Instance bufferek
    ComPtr<ID3D12Resource> m_TreeInstanceBuf;
    ComPtr<ID3D12Resource> m_GrassInstanceBuf;

    // Vegetation CB
    ComPtr<ID3D12Resource> m_VegCB;
    void*                  m_MappedVegCB = nullptr;

    std::vector<TreeInstance>  m_Trees;
    std::vector<GrassInstance> m_Grass;
    bool m_Dirty = false;
    bool m_Initialized = false;
    ComPtr<ID3D12RootSignature> m_OwnRootSig;
    ID3D12RootSignature* m_RootSig = nullptr;
};

} // namespace MyEngine
