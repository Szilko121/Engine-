#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// OceanRenderer.cpp  –  GTA VI-szintű fotoreális óceán DX12 implementáció
// Saját root signature (space1), kamera-snap, Gerstner CB
// ===========================================================================

#include "Renderer/DX12/OceanRenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <vector>
#include <cmath>
#include <stdexcept>
#include <iostream>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// ---------------------------------------------------------------------------
// Saját root signature
// slot 0: CBV b0 space1  (OceanCB — hullám/idő adatok)
// slot 1: 32bit constants (kamera snap X, Z — model matrix eltolás)
// ---------------------------------------------------------------------------
bool OceanRenderer::CreateOwnRootSignature(ID3D12Device* device)
{
    D3D12_ROOT_PARAMETER params[3]{};

    // slot 0: CBV b0 space1
    params[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.RegisterSpace  = 1;
    params[0].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    // Same per-view atmosphere buffer (t10) as the opaque scene.
    params[1].ParameterType       = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[1].Descriptor.ShaderRegister=10;
    params[1].ShaderVisibility    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_DESCRIPTOR_RANGE shadowRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
    params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable={1,&shadowRange};
    params[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samp{};
    samp.Filter         = D3D12_FILTER_ANISOTROPIC;
    samp.MaxAnisotropy  = 4;
    samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samp.ShaderRegister = 0;
    samp.RegisterSpace  = 1;
    samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC shadowSampler{};
    shadowSampler.Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    shadowSampler.AddressU=shadowSampler.AddressV=shadowSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
    shadowSampler.BorderColor=D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    shadowSampler.ShaderRegister=0;
    shadowSampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    const D3D12_STATIC_SAMPLER_DESC samplers[]={samp,shadowSampler};
    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters     = 3;
    rsDesc.pParameters       = params;
    rsDesc.NumStaticSamplers = 2;
    rsDesc.pStaticSamplers   = samplers;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &blob, &err)))
    {
        if (err) std::cerr << "[OceanRenderer] RS error: "
                           << (char*)err->GetBufferPointer() << "\n";
        return false;
    }
    return SUCCEEDED(device->CreateRootSignature(0, blob->GetBufferPointer(),
        blob->GetBufferSize(), IID_PPV_ARGS(&m_OwnRootSig)));
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
bool OceanRenderer::Init(DX12Context& /*ctx*/, ID3D12Device* device,
                          ID3D12RootSignature* /*unused*/, UINT sampleCount)
{
    if (!CreateOwnRootSignature(device)) return false;

    // ---- Default hullámok (GTA VI-szerű Miami tengerpart) ------------------
    // Geometry carries long swell only. Short waves stay in the pixel normal
    // detail; sub-grid Gerstner waves caused severe aliasing on the water.
    Settings.Waves[0] = { { 1.00f,  0.40f }, 0.85f, 240.0f };
    Settings.Waves[1] = { { 0.80f, -0.60f }, 0.62f, 168.0f };
    Settings.Waves[2] = { {-0.50f,  0.87f }, 0.42f, 120.0f };
    Settings.Waves[3] = { { 0.30f,  0.95f }, 0.28f,  88.0f };
    Settings.Waves[4] = { { 0.70f,  0.71f }, 0.16f,  64.0f };
    Settings.Waves[5] = { {-0.90f,  0.44f }, 0.00f,  48.0f };
    Settings.Waves[6] = { { 0.42f, -0.91f }, 0.00f,  32.0f };
    Settings.Waves[7] = { { 0.95f,  0.31f }, 0.00f,  24.0f };

    m_Device=device;

    // ---- PSO kompilálás ----------------------------------------------------

    std::wstring shaderDir  = MYENGINE_SHADER_DIR;
    std::wstring shaderPath = shaderDir + L"/Ocean.hlsl";

    auto vsBlob = CompileShaderFile(shaderPath, L"OceanVS", L"vs_6_0");
    auto psBlob = CompileShaderFile(shaderPath, L"OceanPS", L"ps_6_0");
    if (!vsBlob || !psBlob)
    {
        std::cerr << "[OceanRenderer] Shader compile failed\n";
        return false;
    }

    D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature    = m_OwnRootSig.Get();  // <--- saját RS!
    psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
    psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
    psoDesc.InputLayout       = { inputLayout, _countof(inputLayout) };
    psoDesc.RasterizerState   = DefaultRasterizer();
    // The grid indices have upward (+Y) normals, matching the native renderer.
    psoDesc.RasterizerState.FrontCounterClockwise = TRUE;
    psoDesc.BlendState        = DefaultBlend();
    psoDesc.BlendState.IndependentBlendEnable=TRUE;
    // All five MRTs are written; never leave the submerged opaque surface's history behind.
    psoDesc.DepthStencilState = DefaultDepthStencil();
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.SampleMask        = UINT_MAX;
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.NumRenderTargets  = 5;
    psoDesc.RTVFormats[2]     = DX12Context::SceneColorFormat;
    psoDesc.RTVFormats[3]     = DX12Context::SceneColorFormat;
    psoDesc.RTVFormats[4]     = DXGI_FORMAT_R32G32B32A32_FLOAT;
    psoDesc.RTVFormats[0]     = DX12Context::SceneColorFormat;
    psoDesc.RTVFormats[1]     = DXGI_FORMAT_R32G32B32A32_FLOAT;
    psoDesc.DSVFormat         = DXGI_FORMAT_D32_FLOAT;
    psoDesc.SampleDesc.Count  = sampleCount;
    psoDesc.SampleDesc.Quality= 0;

    if (FAILED(m_OceanPSO.Create(device,psoDesc)))
        return false;

    BuildGrid(device);
    m_Initialized = true;
    std::cout << "[OceanRenderer] Ready — " << m_GridTiles << "x" << m_GridTiles
              << " grid, " << m_IndexCount << " triangles\n";
    return true;
}

// ---------------------------------------------------------------------------
// Grid építés (kamera-centrált végtelen laposan)
// ---------------------------------------------------------------------------
void OceanRenderer::BuildGrid(ID3D12Device* device)
{
    struct Vertex { float x, y, z; float u, v; };
    std::vector<Vertex>   verts;
    std::vector<uint32_t> indices;

    UINT  N    = m_GridTiles;
    float half = N * m_TileSize * 0.5f;

    for (UINT z = 0; z <= N; ++z)
    for (UINT x = 0; x <= N; ++x)
    {
        float wx = x * m_TileSize - half;
        float wz = z * m_TileSize - half;
        verts.push_back({ wx, 0.0f, wz, (float)x / N, (float)z / N });
    }

    for (UINT z = 0; z < N; ++z)
    for (UINT x = 0; x < N; ++x)
    {
        uint32_t i0 = z * (N + 1) + x;
        uint32_t i1 = i0 + 1;
        uint32_t i2 = (z + 1) * (N + 1) + x;
        uint32_t i3 = i2 + 1;
        indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
        indices.push_back(i1); indices.push_back(i2); indices.push_back(i3);
    }

    m_IndexCount = (UINT)indices.size();

    auto CreateBuffer = [&](const void* data, UINT64 size, ComPtr<ID3D12Resource>& buf) {
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
        D3D12_RESOURCE_DESC   rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = size; rd.Height = 1; rd.DepthOrArraySize = 1;
        rd.MipLevels = 1; rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buf));
        void* mapped;
        buf->Map(0, nullptr, &mapped);
        memcpy(mapped, data, size);
        buf->Unmap(0, nullptr);
    };

    CreateBuffer(verts.data(),   verts.size()   * sizeof(Vertex),   m_VertexBuffer);
    CreateBuffer(indices.data(), indices.size() * sizeof(uint32_t), m_IndexBuffer);

    m_VBView.BufferLocation = m_VertexBuffer->GetGPUVirtualAddress();
    m_VBView.SizeInBytes    = (UINT)(verts.size() * sizeof(Vertex));
    m_VBView.StrideInBytes  = sizeof(Vertex);

    m_IBView.BufferLocation = m_IndexBuffer->GetGPUVirtualAddress();
    m_IBView.SizeInBytes    = (UINT)(indices.size() * sizeof(uint32_t));
    m_IBView.Format         = DXGI_FORMAT_R32_UINT;

    m_NeedsRebuild = false;
}

// ---------------------------------------------------------------------------
// Update (CPU oldali animáció és GPU CB feltöltés)
// ---------------------------------------------------------------------------
void OceanRenderer::Update(float deltaTime)
{
    Settings.Time += deltaTime;
    // A CB-t a Render()-ben töltjük fel, mert ott van ViewProj + camera info
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
void OceanRenderer::Render(ID3D12GraphicsCommandList* cmd,
                            const glm::mat4& viewProj,
                            const glm::vec3& cameraPos,
                            D3D12_GPU_VIRTUAL_ADDRESS /*frameCBAddr*/,
                            const glm::vec3& lightDir,
                            const glm::vec3& lightColor,
                            float            lightIntensity, UINT frameIndex, UINT viewId,
                            D3D12_GPU_VIRTUAL_ADDRESS atmosphere, glm::vec4 environment,
                            const DX12Shadows& shadows, const std::array<glm::mat4,DX12Shadows::CascadeCount>& lightMatrices,
                            bool shadowsEnabled)
{
    if (!m_Initialized || !m_OceanPSO || !m_OwnRootSig) return;

    if(frameIndex>=DX12Context::FrameCount || viewId>=m_Constants.size())
        throw std::out_of_range("Ocean viewport or frame index");
    auto& constants=m_Constants[viewId][frameIndex];
    if(!constants.buffer) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=(sizeof(OceanCB)+255)&~255;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(FAILED(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&constants.buffer))))
            throw std::runtime_error("Ocean constant allocation failed");
        D3D12_RANGE readRange{0,0};
        if(FAILED(constants.buffer->Map(0,&readRange,reinterpret_cast<void**>(&constants.mapped))))
            throw std::runtime_error("Ocean constant mapping failed");
    }

    // Kamera-snap
    float snap = m_TileSize;
    float cx   = std::floor(cameraPos.x / snap) * snap;
    float cz   = std::floor(cameraPos.z / snap) * snap;

    // CB feltöltés (minden frame)
    if (constants.mapped)
    {
        OceanCB cb{};
        cb.OceanColor   = glm::vec4(Settings.DeepWaterColor, Settings.TransparencyDepth);
        cb.OceanScatter = glm::vec4(Settings.ScatterColor, Settings.ScatterIntensity);
        cb.OceanFoam    = glm::vec4(Settings.FoamColor, Settings.FoamCoverage);
        cb.OceanWind    = glm::vec4(Settings.WindDirection, Settings.WindSpeed, Settings.Time);
        cb.OceanLOD     = glm::vec4(Settings.NearDetailDistance,
                                     Settings.FarDetailDistance,
                                     Settings.MaxDistance, 0.0f);
        for (int i = 0; i < 8; ++i)
        {
            glm::vec2 direction=Settings.Waves[i].Direction;
            float length=glm::length(direction);
            glm::vec2 d=length>0.0001f ? direction/length : glm::vec2(1,0);
            cb.WaveDir[i] = glm::vec4(d.x, d.y, std::max(0.0f,Settings.Waves[i].Amplitude)*std::max(0.0f,Settings.WaveAmplitudeScale),
                                       std::max(0.1f,Settings.Waves[i].Wavelength));
        }
        cb.OceanViewProj   = viewProj; // HLSL row-major
        cb.OceanCameraPos  = glm::vec4(cameraPos, 1.0f);
        cb.OceanLightDir   = glm::vec4(lightDir,  0.0f);
        cb.OceanLightColor = glm::vec4(lightColor, lightIntensity);
        cb.OceanSnapOffset = glm::vec4(cx, cz, Settings.SeaLevel, 0.0f);
        cb.OceanShore = glm::vec4(Settings.ShorelineEnabled?1.0f:0.0f,Settings.ShorelineZ,m_TileSize,0.0f);
        cb.OceanEnvironment=environment;
        cb.LightViewProj=lightMatrices;
        cb.ShadowCameraPosition=glm::vec4(cameraPos,shadowsEnabled?1.0f:0.0f);
        if(!atmosphere)cb.OceanEnvironment.x=0.0f;
        *constants.mapped = cb;
    }

    cmd->SetGraphicsRootSignature(m_OwnRootSig.Get());
    cmd->SetGraphicsRootConstantBufferView(0, constants.buffer->GetGPUVirtualAddress());
    cmd->SetGraphicsRootShaderResourceView(1,atmosphere);
    ID3D12DescriptorHeap* shadowHeap=shadows.GetSrvHeap();
    cmd->SetDescriptorHeaps(1,&shadowHeap);
    cmd->SetGraphicsRootDescriptorTable(2,shadows.GetShadowSrvGpu());

    cmd->SetPipelineState(m_OceanPSO.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &m_VBView);
    cmd->IASetIndexBuffer(&m_IBView);
    cmd->DrawIndexedInstanced(m_IndexCount, 1, 0, 0, 0);
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void OceanRenderer::Shutdown()
{
    for(auto& view:m_Constants) for(auto& constants:view) {
        if(constants.buffer && constants.mapped) constants.buffer->Unmap(0,nullptr);
        constants.mapped=nullptr;
        constants.buffer.Reset();
    }
    m_Device.Reset();
    m_OceanPSO.Reset();
    m_OwnRootSig.Reset();
    m_VertexBuffer.Reset();
    m_IndexBuffer.Reset();

    m_Initialized = false;
}

} // namespace MyEngine
