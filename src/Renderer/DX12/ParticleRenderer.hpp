#pragma once
// ===========================================================================
// ParticleRenderer.hpp  –  GPU partikuláris rendszer (eső, füst, szikra)
// GTA VI-szintű atmoszferikus effektek DX12 implementáció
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

// Egy partikuláris adatai (GPU-ra feltöltött)
struct ParticleInstance
{
    glm::vec3 Position;
    float     LifeTime;     // maradék élettartam (sec)
    glm::vec3 Velocity;
    float     MaxLife;
    glm::vec4 Color;        // rgba, alpha fade-out
    float     Size;
    float     Rotation;
    int       Type;         // 0=rain, 1=smoke, 2=spark, 3=splash
    float     _pad;
};

struct ParticleCB
{
    glm::vec4 WindAndTime;    // xyz=wind dir*strength, w=time
    glm::vec4 GravityFade;    // xyz=gravity, w=global fade
    glm::vec4 RainParams;     // x=density, y=length, z=width, w=splashSize
    glm::vec4 SmokeParams;    // x=emit rate, y=radius, z=rise speed, w=fade
    glm::mat4 ViewProj;
    glm::vec4 CameraPos;
    glm::vec4 LightDir;
    glm::vec4 LightColor;
};

struct ParticleEmitter
{
    glm::vec3 Position;
    int       Type;           // 0=rain area, 1=smoke, 2=sparks
    float     EmitRate;       // particles/sec
    float     Radius;
    float     ParticleLife;
    float     ParticleSize;
    glm::vec3 InitVelocity;
    bool      Active = true;
};

struct ParticleSettings
{
    // Eső
    bool  RainEnabled    = false;
    float RainDensity    = 0.6f;
    float RainSpeed      = 8.0f;
    float RainLength     = 0.18f;
    float RainWidth      = 0.003f;
    float RainSplashSize = 0.12f;
    glm::vec3 RainColor  = { 0.75f, 0.80f, 0.90f };

    // Füst
    bool  SmokeEnabled   = false;
    float SmokeRiseSpeed = 0.5f;
    float SmokeDensity   = 0.4f;
    float SmokeFadeTime  = 3.0f;
    glm::vec3 SmokeColor = { 0.55f, 0.52f, 0.50f };

    // Szikra
    bool  SparkEnabled   = false;
    float SparkSpeed     = 3.5f;
    float SparkLife      = 0.8f;
    float SparkGravity   = 4.0f;
    glm::vec3 SparkColor = { 1.00f, 0.70f, 0.20f };

    // Globális
    glm::vec3 WindDirection  = { 1.0f, 0.0f, 0.1f };
    float     WindStrength   = 1.2f;
    float     GlobalFade     = 1.0f;
    int       MaxParticles   = 8192;
};

class ParticleRenderer
{
public:
    ParticleSettings Settings;

    bool Init(ID3D12Device* device, UINT sampleCount);
    void Update(float deltaTime, const glm::vec3& cameraPos);
    void Render(ID3D12GraphicsCommandList* cmd,
                const glm::mat4& viewProj,
                const glm::vec3& cameraPos,
                const glm::vec3& lightDir,
                const glm::vec3& lightColor);
    void Shutdown();
    void SelectSampleCount(UINT count) { m_RainPSO.Select(count); m_SmokePSO.Select(count); m_SparkPSO.Select(count); }

    void AddEmitter(const ParticleEmitter& emitter) { m_Emitters.push_back(emitter); }
    void ClearEmitters() { m_Emitters.clear(); }
    bool IsInitialized() const { return m_Initialized; }

private:
    bool CreateRootSignatureAndPSOs(ID3D12Device* device, UINT sampleCount);
    void SpawnParticles(float dt, const glm::vec3& camPos);
    void UploadParticles(ID3D12Device* device);
    void UploadCB();

    ComPtr<ID3D12RootSignature> m_RootSig;
    SampledGraphicsPipeline m_RainPSO;
    SampledGraphicsPipeline m_SmokePSO;
    SampledGraphicsPipeline m_SparkPSO;

    // Particle instance buffer (upload heap, double-buffered)
    static constexpr UINT MaxParticles = 16384;
    ComPtr<ID3D12Resource>      m_InstanceBuffer;
    ParticleInstance*           m_MappedInstances = nullptr;

    // Constant buffer
    ComPtr<ID3D12Resource>      m_CB;
    ParticleCB*                 m_MappedCB = nullptr;

    // CPU-oldali partikulák
    std::vector<ParticleInstance> m_Particles;
    std::vector<ParticleEmitter>  m_Emitters;

    // Futásidő
    float m_Time      = 0.0f;
    float m_EmitAccum = 0.0f;
    bool  m_Initialized = false;
};

} // namespace MyEngine
