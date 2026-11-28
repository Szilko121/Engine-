#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// PostProcessRenderer.cpp  –  GTA VI-szintű post-processing DX12 implementáció
// ===========================================================================

#include "Renderer/DX12/PostProcessRenderer.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <array>
#include <cstring>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

// GPU-oldali PostCB layout (megfelel a PostProcess.hlsl PostCB-nek)
struct PostCBData
{
    glm::vec4   PostViewport;
    glm::vec4   PostExposure;
    glm::vec4   PostDOF;
    glm::vec4   PostBloom;
    glm::vec4   PostChromatic;
    glm::vec4   PostFilm;
    glm::vec4   PostColor;
    glm::mat4   PostPrevVP;
    glm::mat4   PostInvVP;
};

// ---- Init ------------------------------------------------------------------
bool PostProcessRenderer::Init(DX12Context& ctx, ID3D12Device* device,
                               ID3D12RootSignature* postRootSig,
                               UINT width, UINT height, UINT sampleCount)
{
    m_Width  = width;
    m_Height = height;
    // Sajat root signature letrehozasa (space6, elkuonitve)
    {
        D3D12_ROOT_PARAMETER params[2]{};
        // slot 0: CBV b0 (PostCB)
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].Descriptor.RegisterSpace  = 6;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        // slot 1: descriptor table (SRV t0: scene color)
        D3D12_DESCRIPTOR_RANGE rng{};
        rng.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        rng.NumDescriptors = 5;
        rng.BaseShaderRegister = 0;
        rng.RegisterSpace = 0;
        rng.OffsetInDescriptorsFromTableStart = 0;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable = {1, &rng};
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        for (UINT i=0;i<2;++i) {
            auto& sampler=samplers[i];
            sampler.Filter=i==0 ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
            sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.MaxLOD=D3D12_FLOAT32_MAX;
            sampler.ShaderRegister=1+i;
            sampler.RegisterSpace=0;
            sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        const D3D12_ROOT_SIGNATURE_DESC rsDesc{2, params, 2, samplers, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob, err;
        if (FAILED(D3D12SerializeRootSignature(&rsDesc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&err)) ||
            FAILED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&m_OwnPostRootSig))))
            return false;
        m_PostRootSig=m_OwnPostRootSig.Get();
    }

    // ---- SRV Descriptor Heap -----------------------------------------------
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
    heapDesc.NumDescriptors = 32;
    heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_SrvHeap))))
        return false;
    m_SrvDescSize = device->GetDescriptorHandleIncrementSize(
                        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // ---- Constant buffer ---------------------------------------------------
    UINT64 cbSize = (sizeof(PostCBData) + 255) & ~255;
    D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_UPLOAD };
    D3D12_RESOURCE_DESC   rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = cbSize; rd.Height = 1; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_PostCB))))
        return false;
    m_PostCB->Map(0, nullptr, &m_MappedPostCB);

    // ---- Render targets (Bloom mip chain) ----------------------------------
    CreateRenderTargets(device, width, height);

    // ---- PSO-k -------------------------------------------------------------
    BuildPSOs(device, sampleCount);

    m_Initialized=m_PostPSO && m_BloomExtractPSO && m_BloomDownPSO && m_BloomUpPSO;
    return m_Initialized;
}

// ---- CreateRenderTargets ---------------------------------------------------
void PostProcessRenderer::CreateRenderTargets(ID3D12Device* device, UINT w, UINT h)
{
    // A bloom target-eket le kell osztani minden mip szintnél
    // (egyszerűsítve: állandó méret feles osztással)
    // Valós implementáció: RTV heap kellene, de itt a DX12Context RTV heap-ét bővítenénk
    // Ez a rész a teljes integrációhoz a CMakeLists és DX12Context módosítást igényli.
    // Placeholder a teljes implementációhoz:
    for (int i = 0; i < kBloomMips; ++i)
    {
        UINT mw = std::max(1u, w >> (i + 1));
        UINT mh = std::max(1u, h >> (i + 1));
        D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_DEFAULT };
        D3D12_RESOURCE_DESC td{};
        td.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width            = mw;
        td.Height           = mh;
        td.DepthOrArraySize = 1;
        td.MipLevels        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE clr{ DXGI_FORMAT_R16G16B16A16_FLOAT };
        clr.Color[0] = clr.Color[1] = clr.Color[2] = clr.Color[3] = 0.0f;
        device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clr,
            IID_PPV_ARGS(&m_BloomTargets[i]));
    }
}

// ---- BuildPSOs -------------------------------------------------------------
void PostProcessRenderer::BuildPSOs(ID3D12Device* device, UINT sampleCount)
{

    std::wstring shaderPath = std::wstring(MYENGINE_SHADER_DIR) + L"/PostProcess.hlsl";

    auto CompilePS = [&](const wchar_t* entry) {
        return CompileShaderFile(shaderPath, entry, L"ps_6_0");
    };
    auto CompileVS = [&](const wchar_t* entry) {
        return CompileShaderFile(shaderPath, entry, L"vs_6_0");
    };

    auto vsBlob          = CompileVS(L"PostVS");
    auto psBlob          = CompilePS(L"PostPS");
    auto psBloomExtract  = CompilePS(L"BloomExtractPS");
    auto psBloomDown     = CompilePS(L"BloomDownPS");
    auto psBloomUp       = CompilePS(L"BloomUpPS");

    if (!vsBlob || !psBlob || !psBloomExtract || !psBloomDown || !psBloomUp)
        return;

    auto MakePSO = [&](IDxcBlob* ps, DXGI_FORMAT fmt, bool alpha = false)
        -> ComPtr<ID3D12PipelineState>
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = m_PostRootSig;
        desc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
        desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
        desc.RasterizerState    = DefaultRasterizer();
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.BlendState         = DefaultBlend();
        if (alpha)
        {
            desc.BlendState.RenderTarget[0].BlendEnable = TRUE;
            desc.BlendState.RenderTarget[0].SrcBlend    = D3D12_BLEND_ONE;
            desc.BlendState.RenderTarget[0].DestBlend   = D3D12_BLEND_ONE;
            desc.BlendState.RenderTarget[0].BlendOp     = D3D12_BLEND_OP_ADD;
        }
        desc.DepthStencilState  = DefaultDepthStencil();
        desc.DepthStencilState.DepthEnable = FALSE;
        desc.SampleMask         = UINT_MAX;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets   = 1;
        desc.RTVFormats[0]      = fmt;
        desc.DSVFormat          = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count   = 1;

        ComPtr<ID3D12PipelineState> pso;
        device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso));
        return pso;
    };

    m_PostPSO        = MakePSO(psBlob.Get(),         DXGI_FORMAT_R8G8B8A8_UNORM);
    m_BloomExtractPSO= MakePSO(psBloomExtract.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT);
    m_BloomDownPSO   = MakePSO(psBloomDown.Get(),    DXGI_FORMAT_R16G16B16A16_FLOAT);
    m_BloomUpPSO     = MakePSO(psBloomUp.Get(),      DXGI_FORMAT_R16G16B16A16_FLOAT, true);
}

// ---- UploadCB --------------------------------------------------------------
void PostProcessRenderer::UploadCB(const glm::mat4& viewProj,
                                   const glm::mat4& prevVP,
                                   const glm::vec3& camPos,
                                   float totalTime)
{
    if (!m_MappedPostCB) return;

    PostCBData cb{};
    cb.PostViewport = glm::vec4(0.0f, 0.0f, (float)m_Width, (float)m_Height);
    cb.PostExposure = glm::vec4(Settings.EV100, Settings.AutoExpSpeed,
                                Settings.MinEV, Settings.MaxEV);
    cb.PostDOF      = glm::vec4(Settings.FocusDistance, Settings.FocusRange,
                                Settings.DOFEnabled ? Settings.MaxBlurRadius : 0.0f,
                                Settings.BokehBlades);
    cb.PostBloom    = glm::vec4(Settings.BloomEnabled ? Settings.BloomIntensity : 0.0f,
                                Settings.BloomThreshold,
                                Settings.BloomDirt, Settings.BloomKnee);
    cb.PostChromatic= glm::vec4(Settings.ChromaticAberration,
                                Settings.LensDistortion,
                                Settings.VignettePower, Settings.VignetteSize);
    cb.PostFilm     = glm::vec4(Settings.GrainAmount, Settings.GrainSize,
                                Settings.MotionBlurEnabled ? Settings.MotionBlurStrength : 0.0f,
                                totalTime);
    cb.PostColor    = glm::vec4(Settings.Saturation, Settings.Contrast,
                                Settings.Lift, Settings.Gain);
    cb.PostPrevVP   = prevVP;
    cb.PostInvVP    = glm::inverse(viewProj);

    memcpy(m_MappedPostCB, &cb, sizeof(cb));
}

// ---- Execute ---------------------------------------------------------------
void PostProcessRenderer::Execute(ID3D12GraphicsCommandList* cmd,
                                  ID3D12DescriptorHeap*     sceneSrvHeap,
                                  D3D12_CPU_DESCRIPTOR_HANDLE outputRTV,
                                  D3D12_CPU_DESCRIPTOR_HANDLE depthRTV,
                                  const glm::mat4& viewProj,
                                  const glm::mat4& prevViewProj,
                                  const glm::vec3& cameraPos,
                                  float deltaTime, float totalTime)
{
    if (!m_Initialized) return;

    UploadCB(viewProj, prevViewProj, cameraPos, totalTime);

    // ---- Bloom passes (extract → downsample × 4 → upsample × 4) ----------
    // (Teljes implementáció: barrier-ekkel + RTV/SRV váltásokkal)
    // Ez a rész a DX12Context integrációjával teljesedik ki.

    // ---- Teljes post-process pass -----------------------------------------
    cmd->OMSetRenderTargets(1, &outputRTV, FALSE, nullptr);

    D3D12_VIEWPORT vp{ 0.0f, 0.0f, (float)m_Width, (float)m_Height, 0.0f, 1.0f };
    D3D12_RECT     scissor{ 0, 0, (LONG)m_Width, (LONG)m_Height };
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &scissor);

    if (m_PostPSO)
    {
        cmd->SetPipelineState(m_PostPSO.Get());
        // A scene color SRV heap-et már be kell kötni a DX12Context rendszerben
        cmd->SetDescriptorHeaps(1, sceneSrvHeap ? &sceneSrvHeap : m_SrvHeap.GetAddressOf());
        if (m_PostRootSig) cmd->SetGraphicsRootSignature(m_PostRootSig);
        cmd->SetGraphicsRootConstantBufferView(0, m_PostCB->GetGPUVirtualAddress());
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->DrawInstanced(3, 1, 0, 0);  // Full-screen triangle
    }
}

// ---- Resize ----------------------------------------------------------------
void PostProcessRenderer::Resize(ID3D12Device* device, UINT width, UINT height)
{
    m_Width  = width;
    m_Height = height;
    for (int i = 0; i < kBloomMips; ++i)
        m_BloomTargets[i].Reset();
    CreateRenderTargets(device, width, height);
}

// ---- Shutdown --------------------------------------------------------------
void PostProcessRenderer::Shutdown()
{
    if (m_PostCB && m_MappedPostCB)
        m_PostCB->Unmap(0, nullptr);
    m_MappedPostCB = nullptr;
    m_PostPSO.Reset(); m_OwnPostRootSig.Reset();
    m_BloomExtractPSO.Reset();
    m_BloomDownPSO.Reset();
    m_BloomUpPSO.Reset();
    for (int i = 0; i < kBloomMips; ++i)
        m_BloomTargets[i].Reset();
    m_PostCB.Reset();
    m_SrvHeap.Reset();
    m_Initialized = false;
}

} // namespace MyEngine
