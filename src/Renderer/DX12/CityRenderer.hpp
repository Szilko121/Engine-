#pragma once
// ===========================================================================
// CityRenderer.hpp  –  Városi jelenet renderelő
// Nedves aszfalt, utcai fények, épület ablakok, neon, GTA VI minőség
// ===========================================================================

#include <d3d12.h>
#include <wrl.h>
#include <glm/glm.hpp>
#include "Renderer/DX12/SampledGraphicsPipeline.hpp"
#include <vector>
#include <array>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

struct CityCB
{
    glm::vec4 WetParams;        // x=wetness, y=puddleScale, z=reflectiviy, w=time
    glm::vec4 RainIntensity;    // x=rain, y=splashFreq, z=rippleScale, w=fogAmount
    glm::vec4 LightColor0;      // streetlight 0 szín+intenzitás
    glm::vec4 LightPos0;        // streetlight 0 pozíció+sugár
    glm::vec4 LightColor1;
    glm::vec4 LightPos1;
    glm::vec4 LightColor2;
    glm::vec4 LightPos2;
    glm::vec4 LightColor3;
    glm::vec4 LightPos3;
    glm::vec4 NeonColor;        // neon fény szín
    glm::vec4 NeonParams;       // x=intenzitás, y=flicker freq, z=flicker amp, w=time
    glm::vec4 FogColor;
    glm::vec4 FogParams;        // x=near, y=far, z=height falloff, w=density
    glm::mat4 ViewProj;
    glm::vec4 CameraPos;
    glm::vec4 SunDir;
    glm::vec4 SunColor;
};

struct StreetLight
{
    glm::vec3 Position;
    float     Radius      = 15.0f;
    glm::vec3 Color       = { 1.00f, 0.85f, 0.60f }; // meleg fehér
    float     Intensity   = 2.5f;
    bool      Flicker     = false;
};

struct NeonSign
{
    glm::vec3 Position;
    glm::vec3 Color;
    float     Intensity   = 3.0f;
    float     FlickerFreq = 1.3f;
    float     FlickerAmp  = 0.25f;
};

struct CitySettings
{
    // Aszfalt
    float WetnessFactor      = 0.7f;    // 0=száraz, 1=tócsás
    float PuddleScale        = 2.5f;
    float AsphaltRoughness   = 0.35f;
    float PuddleReflectivity = 0.85f;

    // Eső hatás
    float RainIntensity      = 0.5f;
    float SplashFrequency    = 8.0f;
    float RippleScale        = 1.0f;

    // Köd
    bool  FogEnabled         = true;
    float FogNear            = 50.0f;
    float FogFar             = 400.0f;
    float FogHeightFalloff   = 0.08f;
    float FogDensity         = 0.015f;
    glm::vec3 FogColor       = { 0.65f, 0.68f, 0.75f };

    // Ablakok
    float WindowGlowIntensity = 1.8f;
    float WindowDensity       = 0.6f;   // bekapcsolt ablakok aránya

    // Neon
    bool  NeonEnabled         = true;
    glm::vec3 NeonColor       = { 0.9f, 0.1f, 0.4f }; // Miami pink-lila
    float NeonIntensity       = 4.0f;
};

// Mesh adat egy utcai szegmenshez
struct CityMeshSection
{
    ComPtr<ID3D12Resource> VertexBuffer;
    ComPtr<ID3D12Resource> IndexBuffer;
    D3D12_VERTEX_BUFFER_VIEW VBView{};
    D3D12_INDEX_BUFFER_VIEW  IBView{};
    UINT IndexCount = 0;
    int  MaterialType = 0; // 0=asphalt, 1=building, 2=sidewalk
};

class CityRenderer
{
public:
    CitySettings Settings;
    std::vector<StreetLight> StreetLights;
    std::vector<NeonSign>    NeonSigns;

    bool Init(ID3D12Device* device, UINT sampleCount);
    void Update(float totalTime);
    void Render(ID3D12GraphicsCommandList* cmd,
                const glm::mat4& viewProj,
                const glm::vec3& cameraPos,
                const glm::vec3& sunDir,
                const glm::vec3& sunColor);
    void Shutdown();
    void SelectSampleCount(UINT count) { m_AsphaltPSO.Select(count); m_BuildingPSO.Select(count); }

    bool IsInitialized() const { return m_Initialized; }

    // Egszerű teszt jelenet generálás
    void GenerateTestBlock(ID3D12Device* device, const glm::vec3& origin, float blockSize);

private:
    bool CreateRootSignatureAndPSOs(ID3D12Device* device, UINT sampleCount);
    void UploadCB(const glm::mat4& vp, const glm::vec3& camPos,
                  const glm::vec3& sunDir, const glm::vec3& sunColor);
    void BuildAsphaltMesh(ID3D12Device* device, const glm::vec3& origin, float size);
    void BuildBuildingMesh(ID3D12Device* device, const glm::vec3& pos,
                           float width, float depth, float height);

    ComPtr<ID3D12RootSignature> m_RootSig;
    SampledGraphicsPipeline m_AsphaltPSO;
    SampledGraphicsPipeline m_BuildingPSO;
    ComPtr<ID3D12PipelineState> m_NeonPSO;

    ComPtr<ID3D12Resource> m_CB;
    CityCB*                m_MappedCB = nullptr;

    std::vector<CityMeshSection> m_Sections;

    float m_Time      = 0.0f;
    bool  m_Initialized = false;
};

} // namespace MyEngine
