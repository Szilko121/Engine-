#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// ParticleRenderer.cpp  –  GPU partikuláris rendszer DX12 implementáció
// Eső, füst, szikra, csobbanás — GTA VI atmoszferikus minőség
// ===========================================================================

#include "Renderer/DX12/ParticleRenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include "Renderer/DX12/DX12Context.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <random>
#include <iostream>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
bool ParticleRenderer::Init(ID3D12Device* device, UINT sampleCount)
{
    // ---- Instance buffer (upload heap, perzisztens map) --------------------
    {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC   rd{};
        rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width            = sizeof(ParticleInstance) * MaxParticles;
        rd.Height           = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_InstanceBuffer))))
            return false;
        m_InstanceBuffer->Map(0, nullptr, reinterpret_cast<void**>(&m_MappedInstances));
    }

    // ---- Constant buffer ---------------------------------------------------
    {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC   rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width     = (sizeof(ParticleCB) + 255) & ~255;
        rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_CB))))
            return false;
        m_CB->Map(0, nullptr, reinterpret_cast<void**>(&m_MappedCB));
    }

    if (!CreateRootSignatureAndPSOs(device, sampleCount))
        return false;

    m_Particles.reserve(MaxParticles);
    m_Initialized = true;
    std::cout << "[ParticleRenderer] Initialized — max " << MaxParticles << " particles\n";
    return true;
}

// ---------------------------------------------------------------------------
// Saját root signature (független a DX12Pipeline-tól)
// slot 0: CBV b0 (ParticleCB)
// slot 1: SRV t0 (instance buffer)
// ---------------------------------------------------------------------------
bool ParticleRenderer::CreateRootSignatureAndPSOs(ID3D12Device* device, UINT sampleCount)
{
    // Root signature
    D3D12_ROOT_PARAMETER params[2]{};

    // slot 0: CBV b0
    params[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.RegisterSpace  = 2; // space2 → elkülönített a fő RS-től
    params[0].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    // slot 1: SRV t0 (StructuredBuffer<ParticleInstance>)
    params[1].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[1].Descriptor.ShaderRegister = 0;
    params[1].Descriptor.RegisterSpace  = 2;
    params[1].ShaderVisibility          = D3D12_SHADER_VISIBILITY_VERTEX;

    D3D12_STATIC_SAMPLER_DESC samp{};
    samp.Filter         = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.AddressV       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.AddressW       = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.ShaderRegister = 0;
    samp.RegisterSpace  = 2;
    samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters     = 2;
    rsDesc.pParameters       = params;
    rsDesc.NumStaticSamplers = 1;
    rsDesc.pStaticSamplers   = &samp;
    rsDesc.Flags             = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &blob, &err)))
    {
        if (err) std::cerr << "[ParticleRenderer] RS error: "
                           << (char*)err->GetBufferPointer() << "\n";
        return false;
    }
    if (FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(),
            blob->GetBufferSize(), IID_PPV_ARGS(&m_RootSig))))
        return false;

    // PSO-k fordítása

    std::wstring path = std::wstring(MYENGINE_SHADER_DIR) + L"/Particles.hlsl";

    // ---- Eső PSO -----------------------------------------------------------
    {
        auto vs = CompileShaderFile(path, L"RainVS", L"vs_6_0");
        auto ps = CompileShaderFile(path, L"RainPS", L"ps_6_0");
        if (vs && ps)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_RootSig.Get();
            desc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
            desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            desc.RasterizerState    = DefaultRasterizer();
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;

            // Additív keverés (eső átlátszó)
            desc.BlendState = DefaultBlend();
            desc.BlendState.RenderTarget[0].BlendEnable    = TRUE;
            desc.BlendState.RenderTarget[0].SrcBlend       = D3D12_BLEND_SRC_ALPHA;
            desc.BlendState.RenderTarget[0].DestBlend      = D3D12_BLEND_INV_SRC_ALPHA;
            desc.BlendState.RenderTarget[0].BlendOp        = D3D12_BLEND_OP_ADD;
            desc.BlendState.RenderTarget[0].SrcBlendAlpha  = D3D12_BLEND_ONE;
            desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
            desc.BlendState.RenderTarget[0].BlendOpAlpha   = D3D12_BLEND_OP_ADD;
            desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

            desc.DepthStencilState = DefaultDepthStencil();
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; // ne írjon mélységet
            desc.SampleMask      = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.NumRenderTargets= 1;
            desc.RTVFormats[0]   = DX12Context::SceneColorFormat;
            desc.DSVFormat       = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count   = sampleCount;
            desc.SampleDesc.Quality = 0;

            device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_RainPSO));
        }
    }

    // ---- Füst PSO ----------------------------------------------------------
    {
        auto vs = CompileShaderFile(path, L"SmokeVS", L"vs_6_0");
        auto ps = CompileShaderFile(path, L"SmokePS", L"ps_6_0");
        if (vs && ps)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_RootSig.Get();
            desc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
            desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            desc.RasterizerState  = DefaultRasterizer();
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;

            desc.BlendState = DefaultBlend();
            desc.BlendState.RenderTarget[0].BlendEnable    = TRUE;
            desc.BlendState.RenderTarget[0].SrcBlend       = D3D12_BLEND_SRC_ALPHA;
            desc.BlendState.RenderTarget[0].DestBlend      = D3D12_BLEND_INV_SRC_ALPHA;
            desc.BlendState.RenderTarget[0].BlendOp        = D3D12_BLEND_OP_ADD;
            desc.BlendState.RenderTarget[0].SrcBlendAlpha  = D3D12_BLEND_ONE;
            desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
            desc.BlendState.RenderTarget[0].BlendOpAlpha   = D3D12_BLEND_OP_ADD;
            desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

            desc.DepthStencilState = DefaultDepthStencil();
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.SampleMask = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.NumRenderTargets = 1;
            desc.RTVFormats[0]    = DX12Context::SceneColorFormat;
            desc.DSVFormat        = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count = sampleCount;
            desc.SampleDesc.Quality = 0;

            device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_SmokePSO));
        }
    }

    // ---- Szikra PSO --------------------------------------------------------
    {
        auto vs = CompileShaderFile(path, L"SparkVS", L"vs_6_0");
        auto ps = CompileShaderFile(path, L"SparkPS", L"ps_6_0");
        if (vs && ps)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_RootSig.Get();
            desc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
            desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            desc.RasterizerState  = DefaultRasterizer();
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;

            // Additív (szikra = ragyogó)
            desc.BlendState = DefaultBlend();
            desc.BlendState.RenderTarget[0].BlendEnable    = TRUE;
            desc.BlendState.RenderTarget[0].SrcBlend       = D3D12_BLEND_SRC_ALPHA;
            desc.BlendState.RenderTarget[0].DestBlend      = D3D12_BLEND_ONE; // additív
            desc.BlendState.RenderTarget[0].BlendOp        = D3D12_BLEND_OP_ADD;
            desc.BlendState.RenderTarget[0].SrcBlendAlpha  = D3D12_BLEND_ONE;
            desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
            desc.BlendState.RenderTarget[0].BlendOpAlpha   = D3D12_BLEND_OP_ADD;
            desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

            desc.DepthStencilState = DefaultDepthStencil();
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.SampleMask = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.NumRenderTargets = 1;
            desc.RTVFormats[0]    = DX12Context::SceneColorFormat;
            desc.DSVFormat        = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count = sampleCount;
            desc.SampleDesc.Quality = 0;

            device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_SparkPSO));
        }
    }

    return true;
}

// ---------------------------------------------------------------------------
// SpawnParticles  —  CPU szimulációs lépés
// ---------------------------------------------------------------------------
void ParticleRenderer::SpawnParticles(float dt, const glm::vec3& camPos)
{
    static std::mt19937 rng(42);
    auto frand = [&](float lo, float hi) {
        return lo + (hi - lo) * (rng() / float(0xFFFFFFFFu));
    };

    // Öregítés / törlés
    for (auto& p : m_Particles) p.LifeTime -= dt;
    m_Particles.erase(std::remove_if(m_Particles.begin(), m_Particles.end(),
        [](const ParticleInstance& p) { return p.LifeTime <= 0.0f; }), m_Particles.end());

    int remaining = (int)(MaxParticles - m_Particles.size());

    // Eső
    if (Settings.RainEnabled && remaining > 0)
    {
        float emitRate = Settings.RainDensity * 1200.0f;
        m_EmitAccum   += emitRate * dt;
        int   toEmit   = std::min((int)m_EmitAccum, remaining);
        m_EmitAccum   -= toEmit;

        for (int i = 0; i < toEmit; ++i)
        {
            ParticleInstance p{};
            p.Position  = camPos + glm::vec3(frand(-25,25), frand(10,20), frand(-25,25));
            p.Velocity  = glm::vec3(Settings.WindDirection.x * Settings.WindStrength * 0.5f,
                                    -Settings.RainSpeed, 0.0f);
            p.LifeTime  = p.MaxLife = frand(0.8f, 1.6f);
            p.Color     = glm::vec4(Settings.RainColor, 0.4f);
            p.Size      = Settings.RainWidth;
            p.Type      = 0;
            m_Particles.push_back(p);
        }
    }

    // Emitter-alapú füst / szikra
    for (auto& e : m_Emitters)
    {
        if (!e.Active) continue;
        m_EmitAccum += e.EmitRate * dt;
        int toEmit   = std::min((int)m_EmitAccum, remaining);
        m_EmitAccum -= toEmit;

        for (int i = 0; i < toEmit; ++i)
        {
            ParticleInstance p{};
            p.Position = e.Position + glm::vec3(frand(-e.Radius, e.Radius),
                                                frand(0, 0.2f),
                                                frand(-e.Radius, e.Radius));
            p.Velocity = e.InitVelocity + glm::vec3(frand(-0.2f,0.2f), frand(0.1f,0.4f), frand(-0.2f,0.2f));
            p.LifeTime = p.MaxLife = e.ParticleLife;
            p.Size     = e.ParticleSize;
            p.Type     = e.Type;

            if (e.Type == 1) // füst
                p.Color = glm::vec4(Settings.SmokeColor, 0.6f);
            else             // szikra
                p.Color = glm::vec4(Settings.SparkColor, 1.0f);

            m_Particles.push_back(p);
        }
    }

    // Mozgatás
    for (auto& p : m_Particles)
    {
        if (p.Type == 2) // szikra: gravitáció
            p.Velocity.y -= Settings.SparkGravity * dt;
        p.Position += p.Velocity * dt;
    }
}

// ---------------------------------------------------------------------------
// UploadParticles
// ---------------------------------------------------------------------------
void ParticleRenderer::UploadParticles(ID3D12Device*)
{
    if (!m_MappedInstances) return;
    UINT count = std::min((UINT)m_Particles.size(), MaxParticles);
    if (count > 0)
        memcpy(m_MappedInstances, m_Particles.data(), count * sizeof(ParticleInstance));
}

// ---------------------------------------------------------------------------
// UploadCB
// ---------------------------------------------------------------------------
void ParticleRenderer::UploadCB()
{
    if (!m_MappedCB) return;
    ParticleCB cb{};
    cb.WindAndTime  = glm::vec4(Settings.WindDirection * Settings.WindStrength, m_Time);
    cb.GravityFade  = glm::vec4(0.0f, -9.81f, 0.0f, Settings.GlobalFade);
    cb.RainParams   = glm::vec4(Settings.RainDensity, Settings.RainLength,
                                 Settings.RainWidth,   Settings.RainSplashSize);
    cb.SmokeParams  = glm::vec4(Settings.SmokeDensity, 0.5f,
                                 Settings.SmokeRiseSpeed, Settings.SmokeFadeTime);
    *m_MappedCB = cb;
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------
void ParticleRenderer::Update(float deltaTime, const glm::vec3& cameraPos)
{
    m_Time += deltaTime;
    SpawnParticles(deltaTime, cameraPos);
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
void ParticleRenderer::Render(ID3D12GraphicsCommandList* cmd,
                               const glm::mat4& viewProj,
                               const glm::vec3& cameraPos,
                               const glm::vec3& lightDir,
                               const glm::vec3& lightColor)
{
    if (!m_Initialized) return;

    bool anyActive = (Settings.RainEnabled || Settings.SmokeEnabled || Settings.SparkEnabled)
                     && !m_Particles.empty();
    if (!anyActive) return;

    // CB feltöltés (ViewProj hozzáadása)
    if (m_MappedCB)
    {
        m_MappedCB->ViewProj    = viewProj;
        m_MappedCB->CameraPos   = glm::vec4(cameraPos, 1.0f);
        m_MappedCB->LightDir    = glm::vec4(lightDir,  0.0f);
        m_MappedCB->LightColor  = glm::vec4(lightColor, 1.0f);
        m_MappedCB->WindAndTime = glm::vec4(Settings.WindDirection * Settings.WindStrength, m_Time);
        m_MappedCB->GravityFade = glm::vec4(0.0f, -9.81f, 0.0f, Settings.GlobalFade);
        m_MappedCB->RainParams  = glm::vec4(Settings.RainDensity, Settings.RainLength,
                                             Settings.RainWidth,   Settings.RainSplashSize);
        m_MappedCB->SmokeParams = glm::vec4(Settings.SmokeDensity, 0.5f,
                                             Settings.SmokeRiseSpeed, Settings.SmokeFadeTime);
    }

    // Instance buffer feltöltés
    UINT totalParticles = std::min((UINT)m_Particles.size(), MaxParticles);
    if (totalParticles == 0) return;
    if (m_MappedInstances)
        memcpy(m_MappedInstances, m_Particles.data(), totalParticles * sizeof(ParticleInstance));

    cmd->SetGraphicsRootSignature(m_RootSig.Get());
    cmd->SetGraphicsRootConstantBufferView(0, m_CB->GetGPUVirtualAddress());
    cmd->SetGraphicsRootShaderResourceView(1, m_InstanceBuffer->GetGPUVirtualAddress());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // Eső
    UINT rainCount = 0, smokeCount = 0, sparkCount = 0;
    for (auto& p : m_Particles)
    {
        if (p.Type == 0) ++rainCount;
        else if (p.Type == 1) ++smokeCount;
        else if (p.Type == 2) ++sparkCount;
    }

    if (Settings.RainEnabled && m_RainPSO && rainCount > 0)
    {
        cmd->SetPipelineState(m_RainPSO.Get());
        // 2 háromszög per csepp = 6 vertex, SV_VertexID alapú
        cmd->DrawInstanced(6, rainCount, 0, 0);
    }

    if (Settings.SmokeEnabled && m_SmokePSO && smokeCount > 0)
    {
        cmd->SetPipelineState(m_SmokePSO.Get());
        cmd->DrawInstanced(6, smokeCount, 0, 0);
    }

    if (Settings.SparkEnabled && m_SparkPSO && sparkCount > 0)
    {
        cmd->SetPipelineState(m_SparkPSO.Get());
        cmd->DrawInstanced(6, sparkCount, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void ParticleRenderer::Shutdown()
{
    if (m_InstanceBuffer && m_MappedInstances)
        m_InstanceBuffer->Unmap(0, nullptr);
    if (m_CB && m_MappedCB)
        m_CB->Unmap(0, nullptr);
    m_MappedInstances = nullptr;
    m_MappedCB        = nullptr;
    m_RainPSO.Reset(); m_SmokePSO.Reset(); m_SparkPSO.Reset();
    m_InstanceBuffer.Reset(); m_CB.Reset();
    m_RootSig.Reset();
    m_Particles.clear();
    m_Emitters.clear();
    m_Initialized = false;
}

} // namespace MyEngine
