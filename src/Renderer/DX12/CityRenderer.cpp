#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// CityRenderer.cpp  –  Városi jelenet DX12 implementáció
// Nedves aszfalt, utcai fények, épület ablakok, neon, GTA VI minőség
// ===========================================================================

#include "Renderer/DX12/CityRenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include "Renderer/DX12/DX12Context.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <cstring>
#include <cmath>
#include <iostream>
#include <vector>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
bool CityRenderer::Init(ID3D12Device* device, UINT sampleCount)
{
    // ---- Constant buffer ---------------------------------------------------
    {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC   rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width     = (sizeof(CityCB) + 255) & ~255;
        rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_CB))))
            return false;
        m_CB->Map(0, nullptr, reinterpret_cast<void**>(&m_MappedCB));
    }

    if (!CreateRootSignatureAndPSOs(device, sampleCount))
        return false;

    // Alap utcai fények
    StreetLights.push_back({ { 10.0f, 5.0f,  0.0f }, 15.0f, {1.0f, 0.85f, 0.6f}, 2.5f, false });
    StreetLights.push_back({ {-10.0f, 5.0f, 20.0f }, 15.0f, {1.0f, 0.85f, 0.6f}, 2.5f, false });
    StreetLights.push_back({ { 10.0f, 5.0f, 40.0f }, 15.0f, {1.0f, 0.85f, 0.6f}, 2.5f, true  });

    // Miami neon
    NeonSigns.push_back({ { 0.0f, 3.0f, 5.0f }, {0.9f, 0.1f, 0.4f}, 4.0f, 1.3f, 0.25f });
    NeonSigns.push_back({ {-5.0f, 2.5f, 15.0f}, {0.1f, 0.5f, 0.9f}, 3.5f, 2.1f, 0.18f });

    m_Initialized = true;
    std::cout << "[CityRenderer] Initialized\n";
    return true;
}

// ---------------------------------------------------------------------------
// CreateRootSignatureAndPSOs
// slot 0: CBV b0 (CityCB) — space3 elkülönítve
// ---------------------------------------------------------------------------
bool CityRenderer::CreateRootSignatureAndPSOs(ID3D12Device* device, UINT sampleCount)
{
    D3D12_ROOT_PARAMETER params[1]{};
    params[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.RegisterSpace  = 3; // space3
    params[0].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC samp{};
    samp.Filter         = D3D12_FILTER_ANISOTROPIC;
    samp.MaxAnisotropy  = 8;
    samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samp.ShaderRegister = 0;
    samp.RegisterSpace  = 3;
    samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters     = 1;
    rsDesc.pParameters       = params;
    rsDesc.NumStaticSamplers = 1;
    rsDesc.pStaticSamplers   = &samp;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &blob, &err)) ||
        FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(),
            blob->GetBufferSize(), IID_PPV_ARGS(&m_RootSig))))
        return false;


    std::wstring path = std::wstring(MYENGINE_SHADER_DIR) + L"/City.hlsl";

    D3D12_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    // ---- Aszfalt PSO -------------------------------------------------------
    {
        auto vs = CompileShaderFile(path, L"StreetVS", L"vs_6_0");
        auto ps = CompileShaderFile(path, L"StreetPS", L"ps_6_0");
        if (vs && ps)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_RootSig.Get();
            desc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
            desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            desc.InputLayout    = { layout, _countof(layout) };
            desc.RasterizerState    = DefaultRasterizer();
            desc.BlendState         = DefaultBlend();
            desc.DepthStencilState  = DefaultDepthStencil();
            desc.SampleMask      = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.NumRenderTargets = 2;
            desc.RTVFormats[0]    = DX12Context::SceneColorFormat;
            desc.RTVFormats[1]    = DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.DSVFormat        = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count = sampleCount;
            desc.SampleDesc.Quality = 0;

            device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_AsphaltPSO));
        }
    }

    // ---- Épület PSO -------------------------------------------------------
    {
        auto vs = CompileShaderFile(path, L"BuildingVS", L"vs_6_0");
        auto ps = CompileShaderFile(path, L"BuildingPS", L"ps_6_0");
        if (vs && ps)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_RootSig.Get();
            desc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
            desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            desc.InputLayout    = { layout, _countof(layout) };
            desc.RasterizerState    = DefaultRasterizer();
            desc.BlendState         = DefaultBlend();
            desc.DepthStencilState  = DefaultDepthStencil();
            desc.SampleMask      = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.NumRenderTargets = 2;
            desc.RTVFormats[0]    = DX12Context::SceneColorFormat;
            desc.RTVFormats[1]    = DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.DSVFormat        = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count = sampleCount;
            desc.SampleDesc.Quality = 0;

            device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_BuildingPSO));
        }
    }

    return true;
}

// ---------------------------------------------------------------------------
// BuildAsphaltMesh  —  egyszerű nagy quad
// ---------------------------------------------------------------------------
void CityRenderer::BuildAsphaltMesh(ID3D12Device* device,
                                     const glm::vec3& origin, float size)
{
    struct V { glm::vec3 pos, norm; glm::vec2 uv; };
    float h = size * 0.5f;
    std::vector<V> verts = {
        { origin + glm::vec3(-h, 0, -h), {0,1,0}, {0,0} },
        { origin + glm::vec3( h, 0, -h), {0,1,0}, {1,0} },
        { origin + glm::vec3(-h, 0,  h), {0,1,0}, {0,1} },
        { origin + glm::vec3( h, 0,  h), {0,1,0}, {1,1} },
    };
    std::vector<uint32_t> idx = { 0,2,1, 1,2,3 };

    CityMeshSection sec;
    sec.MaterialType = 0;
    sec.IndexCount   = (UINT)idx.size();

    auto Upload = [&](const void* data, UINT64 sz, ComPtr<ID3D12Resource>& buf) {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = sz; rd.Height = 1; rd.DepthOrArraySize = 1;
        rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buf));
        void* m; buf->Map(0, nullptr, &m); memcpy(m, data, sz); buf->Unmap(0, nullptr);
    };

    Upload(verts.data(), verts.size() * sizeof(V),          sec.VertexBuffer);
    Upload(idx.data(),   idx.size()   * sizeof(uint32_t),   sec.IndexBuffer);

    sec.VBView = { sec.VertexBuffer->GetGPUVirtualAddress(),
                   (UINT)(verts.size() * sizeof(V)), sizeof(V) };
    sec.IBView = { sec.IndexBuffer->GetGPUVirtualAddress(),
                   (UINT)(idx.size() * sizeof(uint32_t)), DXGI_FORMAT_R32_UINT };

    m_Sections.push_back(std::move(sec));
}

// ---------------------------------------------------------------------------
// BuildBuildingMesh  —  egyszerű box
// ---------------------------------------------------------------------------
void CityRenderer::BuildBuildingMesh(ID3D12Device* device,
                                      const glm::vec3& pos,
                                      float width, float depth, float height)
{
    struct V { glm::vec3 pos, norm; glm::vec2 uv; };
    std::vector<V> verts;
    std::vector<uint32_t> idx;

    auto AddFace = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 n,
                       glm::vec2 u0, glm::vec2 u1) {
        uint32_t base = (uint32_t)verts.size();
        verts.push_back({a, n, u0});
        verts.push_back({b, n, {u1.x, u0.y}});
        verts.push_back({c, n, {u0.x, u1.y}});
        verts.push_back({d, n, u1});
        idx.insert(idx.end(), {base, base+2, base+1, base+1, base+2, base+3});
    };

    float w2 = width*0.5f, d2 = depth*0.5f;
    glm::vec3 o = pos;
    // Elöl
    AddFace(o+glm::vec3(-w2,0,d2), o+glm::vec3(w2,0,d2),
            o+glm::vec3(-w2,height,d2), o+glm::vec3(w2,height,d2),
            {0,0,1}, {0,0},{width*0.5f, height*0.25f});
    // Hátul
    AddFace(o+glm::vec3(w2,0,-d2), o+glm::vec3(-w2,0,-d2),
            o+glm::vec3(w2,height,-d2), o+glm::vec3(-w2,height,-d2),
            {0,0,-1}, {0,0},{width*0.5f, height*0.25f});
    // Bal
    AddFace(o+glm::vec3(-w2,0,-d2), o+glm::vec3(-w2,0,d2),
            o+glm::vec3(-w2,height,-d2), o+glm::vec3(-w2,height,d2),
            {-1,0,0}, {0,0},{depth*0.5f, height*0.25f});
    // Jobb
    AddFace(o+glm::vec3(w2,0,d2), o+glm::vec3(w2,0,-d2),
            o+glm::vec3(w2,height,d2), o+glm::vec3(w2,height,-d2),
            {1,0,0}, {0,0},{depth*0.5f, height*0.25f});
    // Tető
    AddFace(o+glm::vec3(-w2,height,-d2), o+glm::vec3(w2,height,-d2),
            o+glm::vec3(-w2,height,d2),  o+glm::vec3(w2,height,d2),
            {0,1,0}, {0,0},{1,1});

    CityMeshSection sec;
    sec.MaterialType = 1;
    sec.IndexCount   = (UINT)idx.size();

    auto Upload = [&](const void* data, UINT64 sz, ComPtr<ID3D12Resource>& buf) {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = sz; rd.Height = 1; rd.DepthOrArraySize = 1;
        rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buf));
        void* m; buf->Map(0, nullptr, &m); memcpy(m, data, sz); buf->Unmap(0, nullptr);
    };

    Upload(verts.data(), verts.size() * sizeof(V),         sec.VertexBuffer);
    Upload(idx.data(),   idx.size()   * sizeof(uint32_t),  sec.IndexBuffer);

    sec.VBView = { sec.VertexBuffer->GetGPUVirtualAddress(),
                   (UINT)(verts.size() * sizeof(V)), sizeof(V) };
    sec.IBView = { sec.IndexBuffer->GetGPUVirtualAddress(),
                   (UINT)(idx.size() * sizeof(uint32_t)), DXGI_FORMAT_R32_UINT };

    m_Sections.push_back(std::move(sec));
}

// ---------------------------------------------------------------------------
// GenerateTestBlock  —  Miami-stílusú utcai blokk
// ---------------------------------------------------------------------------
void CityRenderer::GenerateTestBlock(ID3D12Device* device,
                                      const glm::vec3& origin, float blockSize)
{
    BuildAsphaltMesh(device, origin, blockSize);

    // 4 sarokház
    float b = blockSize * 0.5f - 8.0f;
    BuildBuildingMesh(device, origin + glm::vec3( b, 0,  b), 12.0f, 10.0f, 18.0f);
    BuildBuildingMesh(device, origin + glm::vec3(-b, 0,  b), 10.0f, 10.0f, 24.0f);
    BuildBuildingMesh(device, origin + glm::vec3( b, 0, -b),  8.0f, 12.0f, 15.0f);
    BuildBuildingMesh(device, origin + glm::vec3(-b, 0, -b), 14.0f,  9.0f, 20.0f);

    // Utcai fények
    for (float z = -b; z <= b; z += 15.0f)
    {
        StreetLights.push_back({ origin + glm::vec3( b+4.0f, 5.0f, z ), 15.0f,
                                  {1.0f, 0.85f, 0.6f}, 2.5f, (z > 0) });
        StreetLights.push_back({ origin + glm::vec3(-b-4.0f, 5.0f, z ), 15.0f,
                                  {1.0f, 0.85f, 0.6f}, 2.5f, false });
    }
}

// ---------------------------------------------------------------------------
// UploadCB
// ---------------------------------------------------------------------------
void CityRenderer::UploadCB(const glm::mat4& vp, const glm::vec3& camPos,
                              const glm::vec3& sunDir, const glm::vec3& sunColor)
{
    if (!m_MappedCB) return;
    CityCB cb{};
    cb.WetParams     = glm::vec4(Settings.WetnessFactor, Settings.PuddleScale,
                                  Settings.PuddleReflectivity, m_Time);
    cb.RainIntensity = glm::vec4(Settings.RainIntensity, Settings.SplashFrequency,
                                  Settings.RippleScale, Settings.FogDensity);

    // Max 4 streetlight (HLSL korlát)
    for (int i = 0; i < 4 && i < (int)StreetLights.size(); ++i)
    {
        float flicker = StreetLights[i].Flicker
            ? (1.0f + 0.08f * std::sin(m_Time * 11.3f + i)) : 1.0f;
        glm::vec4 col = glm::vec4(StreetLights[i].Color *
                                   StreetLights[i].Intensity * flicker, 1.0f);
        glm::vec4 pos = glm::vec4(StreetLights[i].Position, StreetLights[i].Radius);
        switch(i)
        {
            case 0: cb.LightColor0=col; cb.LightPos0=pos; break;
            case 1: cb.LightColor1=col; cb.LightPos1=pos; break;
            case 2: cb.LightColor2=col; cb.LightPos2=pos; break;
            case 3: cb.LightColor3=col; cb.LightPos3=pos; break;
        }
    }

    if (!NeonSigns.empty())
    {
        cb.NeonColor  = glm::vec4(NeonSigns[0].Color, 1.0f);
        cb.NeonParams = glm::vec4(NeonSigns[0].Intensity,
                                   NeonSigns[0].FlickerFreq,
                                   NeonSigns[0].FlickerAmp, m_Time);
    }

    cb.FogColor  = glm::vec4(Settings.FogColor, 1.0f);
    cb.FogParams = glm::vec4(Settings.FogNear, Settings.FogFar,
                              Settings.FogHeightFalloff, Settings.FogDensity);
    cb.ViewProj  = vp;
    cb.CameraPos = glm::vec4(camPos, 1.0f);
    cb.SunDir    = glm::vec4(sunDir,  0.0f);
    cb.SunColor  = glm::vec4(sunColor, 1.0f);

    *m_MappedCB = cb;
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------
void CityRenderer::Update(float totalTime)
{
    m_Time = totalTime;
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
void CityRenderer::Render(ID3D12GraphicsCommandList* cmd,
                           const glm::mat4& viewProj,
                           const glm::vec3& cameraPos,
                           const glm::vec3& sunDir,
                           const glm::vec3& sunColor)
{
    if (!m_Initialized || m_Sections.empty()) return;

    UploadCB(viewProj, cameraPos, sunDir, sunColor);

    cmd->SetGraphicsRootSignature(m_RootSig.Get());
    cmd->SetGraphicsRootConstantBufferView(0, m_CB->GetGPUVirtualAddress());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    for (auto& sec : m_Sections)
    {
        if (sec.IndexCount == 0) continue;

        // PSO kiválasztás anyag típus alapján
        if (sec.MaterialType == 0 && m_AsphaltPSO)
            cmd->SetPipelineState(m_AsphaltPSO.Get());
        else if (sec.MaterialType == 1 && m_BuildingPSO)
            cmd->SetPipelineState(m_BuildingPSO.Get());
        else
            continue;

        cmd->IASetVertexBuffers(0, 1, &sec.VBView);
        cmd->IASetIndexBuffer(&sec.IBView);
        cmd->DrawIndexedInstanced(sec.IndexCount, 1, 0, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void CityRenderer::Shutdown()
{
    if (m_CB && m_MappedCB) m_CB->Unmap(0, nullptr);
    m_MappedCB = nullptr;
    m_AsphaltPSO.Reset(); m_BuildingPSO.Reset(); m_NeonPSO.Reset();
    m_CB.Reset(); m_RootSig.Reset();
    m_Sections.clear();
    m_Initialized = false;
}

} // namespace MyEngine
