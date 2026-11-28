#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// SSAORenderer.cpp  –  HBAO+ stílusú SSAO implementáció DX12
// ===========================================================================

#include "Renderer/DX12/SSAORenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <cstring>
#include <cmath>
#include <random>
#include <algorithm>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// ---- Init ------------------------------------------------------------------
bool SSAORenderer::Init(ID3D12Device* device,
                        UINT width, UINT height,
                        DXGI_FORMAT /*depthFormat*/)
{
    m_Width  = width;
    m_Height = height;

    if (!CreateRootSignature(device)) return false;
    if (!CreateBuffers(device, width, height)) return false;
    if (!CreateNoiseTexture(device)) return false;
    if (!CreatePSOs(device)) return false;

    m_Initialized = true;
    return true;
}

// ---- Root Signature (space7) -----------------------------------------------
bool SSAORenderer::CreateRootSignature(ID3D12Device* device)
{
    // Paraméterek:
    //  [0] CBV  b0, space7
    //  [1] SRV tábla: t0–t3, space7 (Depth, Normal, Noise, AOHistory)
    D3D12_ROOT_PARAMETER params[2]{};

    // CBV
    params[0].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.RegisterSpace  = 7;
    params[0].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

    // SRV descriptor table (4 textúra)
    static D3D12_DESCRIPTOR_RANGE ranges[1]{};
    ranges[0].RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors     = 4;
    ranges[0].BaseShaderRegister = 0;
    ranges[0].RegisterSpace      = 7;
    ranges[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = ranges;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    // Statikus samplerék
    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    // LinearWrap s0,space7
    samplers[0].Filter   = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[0].ShaderRegister  = 0;
    samplers[0].RegisterSpace   = 7;
    samplers[0].ShaderVisibility= D3D12_SHADER_VISIBILITY_PIXEL;
    // PointClamp s1,space7
    samplers[1].Filter   = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].ShaderRegister  = 1;
    samplers[1].RegisterSpace   = 7;
    samplers[1].ShaderVisibility= D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters     = 2;
    rsDesc.pParameters       = params;
    rsDesc.NumStaticSamplers = 2;
    rsDesc.pStaticSamplers   = samplers;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
                   D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS    |
                   D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS  |
                   D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                                           &blob, &err)))
        return false;
    return SUCCEEDED(device->CreateRootSignature(0,
        blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_RS)));
}

// ---- PSO-k -----------------------------------------------------------------
bool SSAORenderer::CreatePSOs(ID3D12Device* device)
{
    // Shader fordítás
    auto vsBlob   = CompileShaderFile(
        MYENGINE_SHADER_DIR L"/SSAO.hlsl", L"SSAOFullscreenVS", L"vs_6_0");
    auto ssaoBlob = CompileShaderFile(
        MYENGINE_SHADER_DIR L"/SSAO.hlsl", L"SSAOPS",           L"ps_6_0");
    auto blurBlob = CompileShaderFile(
        MYENGINE_SHADER_DIR L"/SSAO.hlsl", L"SSAOBlurPS",       L"ps_6_0");

    if (!vsBlob || !ssaoBlob || !blurBlob) return false;

    auto MakePSO = [&](IDxcBlob* ps) -> ComPtr<ID3D12PipelineState>
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature        = m_RS.Get();
        desc.VS = { vsBlob->GetBufferPointer(),   vsBlob->GetBufferSize()   };
        desc.PS = { ps->GetBufferPointer(),        ps->GetBufferSize()       };
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets      = 1;
        desc.SampleMask            = UINT_MAX;
        desc.RTVFormats[0]         = DXGI_FORMAT_R8_UNORM;
        desc.SampleDesc.Count      = 1;
        desc.RasterizerState       = DefaultRasterizer();
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.BlendState            = DefaultBlend();
        desc.DepthStencilState     = DefaultDepthStencil();
        desc.DepthStencilState.DepthEnable = FALSE;

        ComPtr<ID3D12PipelineState> pso;
        device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso));
        return pso;
    };

    m_SSAO_PSO = MakePSO(ssaoBlob.Get());
    m_Blur_PSO = MakePSO(blurBlob.Get());
    return m_SSAO_PSO && m_Blur_PSO;
}

// ---- Bufferek / textúrák ---------------------------------------------------
bool SSAORenderer::CreateBuffers(ID3D12Device* device, UINT width, UINT height)
{
    // AO rendertarget (R8_UNORM, full res)
    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Width            = width;
    texDesc.Height           = height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels        = 1;
    texDesc.Format           = DXGI_FORMAT_R8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_HEAP_PROPERTIES heap{ D3D12_HEAP_TYPE_DEFAULT };
    float clearColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    D3D12_CLEAR_VALUE cv{ DXGI_FORMAT_R8_UNORM };
    memcpy(cv.Color, clearColor, sizeof(clearColor));

    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &texDesc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        &cv, IID_PPV_ARGS(&m_AOTex))))
        return false;

    // History textúra
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &texDesc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        &cv, IID_PPV_ARGS(&m_AOTexHistory))))
        return false;

    // Constant buffer
    D3D12_RESOURCE_DESC cbDesc{};
    cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    cbDesc.Width     = (sizeof(SSAOCB) + 255) & ~255;
    cbDesc.Height = cbDesc.DepthOrArraySize = cbDesc.MipLevels = 1;
    cbDesc.Format    = DXGI_FORMAT_UNKNOWN;
    cbDesc.SampleDesc.Count = 1;
    cbDesc.Layout    = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    D3D12_HEAP_PROPERTIES upload{ D3D12_HEAP_TYPE_UPLOAD };
    if (FAILED(device->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE,
        &cbDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_CB))))
        return false;
    m_CB->Map(0, nullptr, reinterpret_cast<void**>(&m_MappedCB));

    // SRV heap (4 SRV slot: Depth,Normal,Noise,AOHistory)
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 4;
    srvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&m_SrvHeap))))
        return false;

    // RTV heap (AO result)
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = 1;
    if (FAILED(device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&m_RtvHeap))))
        return false;

    // RTV létrehozás
    device->CreateRenderTargetView(m_AOTex.Get(), nullptr,
        m_RtvHeap->GetCPUDescriptorHandleForHeapStart());

    // AOHistory SRV (slot 3)
    UINT stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE srvBase = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_SHADER_RESOURCE_VIEW_DESC srvD{};
    srvD.Format                  = DXGI_FORMAT_R8_UNORM;
    srvD.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvD.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvD.Texture2D.MipLevels     = 1;
    // slot 3 = AOHistory
    D3D12_CPU_DESCRIPTOR_HANDLE histCpu = { srvBase.ptr + 3 * stride };
    device->CreateShaderResourceView(m_AOTexHistory.Get(), &srvD, histCpu);

    // m_AOSrv: a kész AO textúra SRV — slot 0 of m_SrvHeap (felülírjuk renderkor)
    m_AOSrv = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();

    return true;
}

// ---- Kék-zaj tile (4×4, R8_UNORM) -----------------------------------------
bool SSAORenderer::CreateNoiseTexture(ID3D12Device* device)
{
    // Interleaved gradient noise (Jimenez 2014)
    static const UINT kSize = 4;
    uint8_t pixels[kSize * kSize];
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> dist(0, 255);
    for (auto& p : pixels) p = (uint8_t)dist(rng);

    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = kSize; td.Height = kSize;
    td.DepthOrArraySize = td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.SampleDesc.Count = 1;
    D3D12_HEAP_PROPERTIES defHeap{ D3D12_HEAP_TYPE_DEFAULT };
    if (FAILED(device->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE,
        &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_NoiseTex))))
        return false;

    UINT64 uploadSize = 0;
    device->GetCopyableFootprints(&td, 0, 1, 0, nullptr, nullptr, nullptr, &uploadSize);
    D3D12_RESOURCE_DESC upDesc{};
    upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upDesc.Width = uploadSize; upDesc.Height = upDesc.DepthOrArraySize = upDesc.MipLevels = 1;
    upDesc.Format = DXGI_FORMAT_UNKNOWN; upDesc.SampleDesc.Count = 1;
    upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES upHeap{ D3D12_HEAP_TYPE_UPLOAD };
    device->CreateCommittedResource(&upHeap, D3D12_HEAP_FLAG_NONE,
        &upDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_NoiseUpload));

    return true;  // A tényleges feltöltés a first Render hívásban, vagy Init cmd listán
}

// ---- CB feltöltés -----------------------------------------------------------
void SSAORenderer::UploadCB(const glm::mat4& proj, const glm::mat4& view, float time)
{
    if (!m_MappedCB) return;
    SSAOCB cb{};
    cb.Proj      = glm::transpose(proj);
    cb.InvProj   = glm::transpose(glm::inverse(proj));
    cb.ProjView  = glm::transpose(proj * view);
    cb.AOParams  = glm::vec4(Settings.Radius, Settings.Bias,
                              Settings.Intensity, (float)Settings.SampleCount);
    cb.NoiseParams = glm::vec4(Settings.NoiseScale, time, 0.0f, 0.0f);
    cb.Viewport  = glm::vec4((float)m_Width, (float)m_Height,
                              1.0f / m_Width, 1.0f / m_Height);
    *m_MappedCB = cb;
}

// ---- Render ----------------------------------------------------------------
void SSAORenderer::Render(ID3D12GraphicsCommandList* cmd,
                          const glm::mat4& proj,
                          const glm::mat4& view,
                          float totalTime)
{
    if (!m_Initialized) return;

    UploadCB(proj, view, totalTime);

    // Barrier: AO textúra → RTV
    D3D12_RESOURCE_BARRIER bar = TransitionResource(
        m_AOTex.Get(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->ResourceBarrier(1, &bar);

    // RTV set
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    float clearColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    cmd->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

    // Viewport/scissor
    D3D12_VIEWPORT vp{ 0.0f, 0.0f, (float)m_Width, (float)m_Height, 0.0f, 1.0f };
    D3D12_RECT sc{ 0, 0, (LONG)m_Width, (LONG)m_Height };
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &sc);

    // Descriptor heap
    ID3D12DescriptorHeap* heaps[] = { m_SrvHeap.Get() };
    cmd->SetDescriptorHeaps(1, heaps);

    // SSAO pass
    cmd->SetGraphicsRootSignature(m_RS.Get());
    cmd->SetPipelineState(m_SSAO_PSO.Get());
    cmd->SetGraphicsRootConstantBufferView(0, m_CB->GetGPUVirtualAddress());
    cmd->SetGraphicsRootDescriptorTable(1, m_SrvHeap->GetGPUDescriptorHandleForHeapStart());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);  // fullscreen triangle

    // Barrier: RTV → SRV
    bar = TransitionResource(
        m_AOTex.Get(),
        D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cmd->ResourceBarrier(1, &bar);
}

// ---- Shutdown --------------------------------------------------------------
void SSAORenderer::Shutdown()
{
    if (m_CB && m_MappedCB) m_CB->Unmap(0, nullptr);
    m_MappedCB = nullptr;
    m_RS.Reset();
    m_SSAO_PSO.Reset();
    m_Blur_PSO.Reset();
    m_AOTex.Reset();
    m_AOTexHistory.Reset();
    m_NoiseTex.Reset();
    m_NoiseUpload.Reset();
    m_CB.Reset();
    m_SrvHeap.Reset();
    m_RtvHeap.Reset();
    m_Initialized = false;
}

} // namespace MyEngine
