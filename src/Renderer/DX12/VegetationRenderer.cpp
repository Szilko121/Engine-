#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// VegetationRenderer.cpp  –  Növényzet és fű DX12 implementáció
// GPU instancing, LOD, szélanimáció
// ===========================================================================

#include "Renderer/DX12/VegetationRenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <cstring>
#include <algorithm>
#include <cmath>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// GPU Vegetation CB (megfelel a Vegetation.hlsl VegetationCB-nek)
struct VegCBData
{
    glm::mat4 VegViewProj;
    glm::vec4 WindParams;   // xy=irány, z=erő, w=idő
    glm::vec4 WindGusts;    // x=gust freq, y=erő, z=turb, w=sway
    glm::vec4 FoliageColor; // xyz=tint, w=SSS
    glm::vec4 FoliageLOD;   // x=lod0, y=lod1, z=billboard, w=alpha ref
};

// ---- Init ------------------------------------------------------------------
bool VegetationRenderer::Init(ID3D12Device* device,
                               ID3D12RootSignature* /*unused*/, UINT sampleCount)
{
    // Sajat root signature (space5)
    {
        D3D12_ROOT_PARAMETER params[4]{};
        params[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].Descriptor.RegisterSpace  = 5;
        params[0].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[1].Descriptor.ShaderRegister = 0;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2].Descriptor.ShaderRegister = 1;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[3].Descriptor.ShaderRegister = 6;
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samp{};
        samp.Filter = D3D12_FILTER_ANISOTROPIC; samp.MaxAnisotropy = 4;
        samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samp.ShaderRegister = 0; samp.RegisterSpace = 5;
        samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        const D3D12_ROOT_SIGNATURE_DESC rsDesc{4, params, 1, &samp,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        ComPtr<ID3DBlob> blob, err;
        if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)) ||
            FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_OwnRootSig))))
            return false;
        m_RootSig = m_OwnRootSig.Get();
    }

    // ---- Vegetation CB (upload heap) ----------------------------------------
    UINT64 cbSize = (sizeof(VegCBData) + 255) & ~255;
    D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
    D3D12_RESOURCE_DESC   rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = cbSize; rd.Height = 1; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_VegCB))))
        return false;
    m_VegCB->Map(0, nullptr, &m_MappedVegCB);

    // ---- PSO kompilálás -----------------------------------------------------

    std::wstring shaderPath = std::wstring(MYENGINE_SHADER_DIR) + L"/Vegetation.hlsl";

    auto vsBlob   = CompileShaderFile(shaderPath, L"VegetationVS", L"vs_6_0");
    auto psBlob   = CompileShaderFile(shaderPath, L"VegetationPS", L"ps_6_0");
    auto grassVS  = CompileShaderFile(shaderPath, L"GrassVS",       L"vs_6_0");
    auto grassPS  = CompileShaderFile(shaderPath, L"GrassPS",       L"ps_6_0");

    if (vsBlob && psBlob)
    {
        D3D12_INPUT_ELEMENT_DESC layout[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = m_RootSig;
        psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
        psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
        psoDesc.InputLayout = { layout, _countof(layout) };

        // Kétoldalas (levelek mindkét oldalból láthatók)
        psoDesc.RasterizerState   = DefaultRasterizer();
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;

        // Alpha blend / clip (alpha test a PS-ben)
        psoDesc.BlendState        = DefaultBlend();
        psoDesc.DepthStencilState = DefaultDepthStencil();
        psoDesc.SampleMask        = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets  = 2;
        psoDesc.RTVFormats[0]     = DX12Context::SceneColorFormat;
        psoDesc.RTVFormats[1]     = DXGI_FORMAT_R32G32B32A32_FLOAT;
        psoDesc.DSVFormat         = DXGI_FORMAT_D32_FLOAT;
        psoDesc.SampleDesc.Count  = sampleCount;
        psoDesc.SampleDesc.Quality= 0;

        if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_TreePSO))))
            return false;
    }

    if (grassVS && grassPS)
    {
        D3D12_INPUT_ELEMENT_DESC grassLayout[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },  // blade base
            { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT,    0, 32,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },  // blade dir
            { "TEXCOORD", 3, DXGI_FORMAT_R32_FLOAT,       0, 40,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },  // height
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC gDesc{};
        gDesc.pRootSignature = m_RootSig;
        gDesc.VS = { grassVS->GetBufferPointer(), grassVS->GetBufferSize() };
        gDesc.PS = { grassPS->GetBufferPointer(), grassPS->GetBufferSize() };
        gDesc.InputLayout = { grassLayout, _countof(grassLayout) };
        gDesc.RasterizerState   = DefaultRasterizer();
        gDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        gDesc.BlendState        = DefaultBlend();
        // Alpha-to-coverage (MSAA esetén szép fű élek)
        gDesc.BlendState.AlphaToCoverageEnable = (sampleCount > 1) ? TRUE : FALSE;
        gDesc.DepthStencilState = DefaultDepthStencil();
        gDesc.SampleMask        = UINT_MAX;
        gDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        gDesc.NumRenderTargets  = 1;
        gDesc.RTVFormats[0]     = DX12Context::SceneColorFormat;
        gDesc.DSVFormat         = DXGI_FORMAT_D32_FLOAT;
        gDesc.SampleDesc.Count  = sampleCount;
        gDesc.SampleDesc.Quality= 0;

        if (FAILED(device->CreateGraphicsPipelineState(&gDesc, IID_PPV_ARGS(&m_GrassPSO))))
            return false;
    }

    BuildTreeMesh(device);
    BuildGrassMesh(device);
    m_Initialized = true;
    return true;
}

// ---- Egyszerű fa quad-mesh (kétoldalas billboarded kereszt) ---------------
void VegetationRenderer::BuildTreeMesh(ID3D12Device* device)
{
    // Két egymást keresztező quad (X-billboard)
    struct Vert {
        glm::vec3 pos, norm; glm::vec2 uv; glm::vec4 color;
    };
    // Quad 1: XZ-síkban, Quad 2: ZX-ban forgatva 90°-kal
    std::vector<Vert> verts = {
        // Quad 1
        {{ -0.5f, 0.0f,  0.0f }, {0,0,1}, {0,1}, {0.6f,1,0.4f,0.9f}},
        {{  0.5f, 0.0f,  0.0f }, {0,0,1}, {1,1}, {0.6f,1,0.4f,0.9f}},
        {{ -0.5f, 1.0f,  0.0f }, {0,0,1}, {0,0}, {0.5f,0.9f,0.3f,0.9f}},
        {{  0.5f, 1.0f,  0.0f }, {0,0,1}, {1,0}, {0.5f,0.9f,0.3f,0.9f}},
        // Quad 2
        {{ 0.0f, 0.0f, -0.5f  }, {1,0,0}, {0,1}, {0.6f,1,0.4f,0.9f}},
        {{ 0.0f, 0.0f,  0.5f  }, {1,0,0}, {1,1}, {0.6f,1,0.4f,0.9f}},
        {{ 0.0f, 1.0f, -0.5f  }, {1,0,0}, {0,0}, {0.5f,0.9f,0.3f,0.9f}},
        {{ 0.0f, 1.0f,  0.5f  }, {1,0,0}, {1,0}, {0.5f,0.9f,0.3f,0.9f}},
    };

    std::vector<uint32_t> idx = {
        0,1,2, 1,3,2,   // Quad 1
        4,5,6, 5,7,6    // Quad 2
    };
    m_TreeIndexCount = (UINT)idx.size();

    auto Upload = [&](const void* data, UINT64 size, ComPtr<ID3D12Resource>& buf) {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = size; rd.Height = 1; rd.DepthOrArraySize = 1;
        rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buf));
        void* mapped;
        buf->Map(0, nullptr, &mapped);
        memcpy(mapped, data, size);
        buf->Unmap(0, nullptr);
    };

    Upload(verts.data(), verts.size() * sizeof(Vert), m_TreeVB);
    Upload(idx.data(),   idx.size()   * sizeof(uint32_t), m_TreeIB);

    m_TreeVBView = { m_TreeVB->GetGPUVirtualAddress(),
                     (UINT)(verts.size() * sizeof(Vert)), sizeof(Vert) };
    m_TreeIBView = { m_TreeIB->GetGPUVirtualAddress(),
                     (UINT)(idx.size() * sizeof(uint32_t)), DXGI_FORMAT_R32_UINT };
}

// ---- Fű penge mesh -------------------------------------------------------
void VegetationRenderer::BuildGrassMesh(ID3D12Device* device)
{
    // Egy fű penge = 3 quad egymást keresztező → 6 háromszög
    // A valódi implementáció instanced rendering-et használ,
    // ahol az összes fű penge egy bufferből olvasódik
    // Most placeholder mesh
    struct GVert { glm::vec3 pos; glm::vec2 uv; glm::vec3 base; glm::vec2 dir; float h; };
    std::vector<GVert> gv = {
        {{ -0.04f, 0, 0 }, {0, 1}, {0,0,0}, {1,0}, 0.4f},
        {{  0.04f, 0, 0 }, {1, 1}, {0,0,0}, {1,0}, 0.4f},
        {{  0.00f, 1, 0 }, {0.5f, 0}, {0,0,0}, {1,0}, 0.4f},
    };
    std::vector<uint32_t> gi = { 0,1,2 };
    m_GrassIndexCount = (UINT)gi.size();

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
    Upload(gv.data(), gv.size() * sizeof(GVert), m_GrassVB);
    Upload(gi.data(), gi.size() * sizeof(uint32_t), m_GrassIB);

    m_GrassVBView = { m_GrassVB->GetGPUVirtualAddress(),
                      (UINT)(gv.size() * sizeof(GVert)), sizeof(GVert) };
    m_GrassIBView = { m_GrassIB->GetGPUVirtualAddress(),
                      (UINT)(gi.size() * sizeof(uint32_t)), DXGI_FORMAT_R32_UINT };
}

// ---- UploadVegCB -----------------------------------------------------------
void VegetationRenderer::UploadVegCB(float time, const glm::mat4& viewProj)
{
    if (!m_MappedVegCB) return;
    VegCBData cb{};
    cb.VegViewProj = viewProj;
    cb.WindParams   = glm::vec4(Settings.WindDirection, Settings.WindStrength, time);
    cb.WindGusts    = glm::vec4(Settings.GustFrequency, Settings.GustStrength,
                                Settings.Turbulence, Settings.SwayAmount);
    cb.FoliageColor = glm::vec4(Settings.FoliageTint, Settings.SSSIntensity);
    cb.FoliageLOD   = glm::vec4(Settings.LOD0Distance, Settings.LOD1Distance,
                                Settings.BillboardDistance, Settings.AlphaRef);
    memcpy(m_MappedVegCB, &cb, sizeof(cb));
}

// ---- Update ----------------------------------------------------------------
void VegetationRenderer::Update(ID3D12Device* device,
                                ID3D12GraphicsCommandList* cmd, float time, const glm::mat4& viewProj)
{
    UploadVegCB(time, viewProj);
    // Ha új fa/fű lett hozzáadva, instance buffereket fel kell tölteni
    // (teljes implementáció: GPU instance buffer + draw indirect)
}

// ---- RenderTrees -----------------------------------------------------------
void VegetationRenderer::RenderTrees(ID3D12GraphicsCommandList* cmd,
                                     const glm::vec3& cameraPos,
                                     D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr)
{
    if (!m_Initialized || !m_TreePSO || m_Trees.empty()) return;
    if (!m_TreeInstanceBuf) return;

    if (m_RootSig) cmd->SetGraphicsRootSignature(m_RootSig);
    cmd->SetPipelineState(m_TreePSO.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &m_TreeVBView);
    cmd->IASetIndexBuffer(&m_TreeIBView);
    cmd->SetGraphicsRootConstantBufferView(0, m_VegCB->GetGPUVirtualAddress());
    cmd->SetGraphicsRootConstantBufferView(1, frameCBAddr);

    // Instanced renderelés (1 draw call az összes fának)
    // A valódi implementációban ez GPU indirect + compute culling
    for (size_t i = 0; i < m_Trees.size(); ++i)
    {
        float dist = glm::length(m_Trees[i].Position - cameraPos);
        if (dist > Settings.BillboardDistance * 1.5f) continue;
        cmd->DrawIndexedInstanced(m_TreeIndexCount, 1, 0, 0, (UINT)i);
    }
}

// ---- RenderGrass -----------------------------------------------------------
void VegetationRenderer::RenderGrass(ID3D12GraphicsCommandList* cmd,
                                      const glm::vec3& cameraPos,
                                      D3D12_GPU_VIRTUAL_ADDRESS frameCBAddr)
{
    if (!m_Initialized || !m_GrassPSO || m_Grass.empty()) return;
    if (!m_GrassInstanceBuf) return;

    if (m_RootSig) cmd->SetGraphicsRootSignature(m_RootSig);
    cmd->SetPipelineState(m_GrassPSO.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &m_GrassVBView);
    cmd->IASetIndexBuffer(&m_GrassIBView);
    cmd->SetGraphicsRootConstantBufferView(0, m_VegCB->GetGPUVirtualAddress());

    // Csak közeli fű penge-k (LOD0 hatótávolságon belül)
    for (size_t i = 0; i < m_Grass.size(); ++i)
    {
        float dist = glm::length(m_Grass[i].Position - cameraPos);
        if (dist > Settings.LOD0Distance) continue;
        cmd->DrawIndexedInstanced(m_GrassIndexCount, 1, 0, 0, (UINT)i);
    }
}

// ---- Shutdown --------------------------------------------------------------
void VegetationRenderer::Shutdown()
{
    if (m_VegCB && m_MappedVegCB) m_VegCB->Unmap(0, nullptr);
    m_MappedVegCB = nullptr;
    m_TreePSO.Reset(); m_GrassPSO.Reset(); m_BillboardPSO.Reset();
    m_TreeVB.Reset(); m_TreeIB.Reset();
    m_GrassVB.Reset(); m_GrassIB.Reset();
    m_VegCB.Reset();
    m_Initialized = false;
}

} // namespace MyEngine
