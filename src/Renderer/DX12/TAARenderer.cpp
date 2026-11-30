#include "Renderer/DX12/RendererPipelineDefaults.hpp"
// ===========================================================================
// TAARenderer.cpp  –  Temporal anti-aliasing accumulate pass (DX12)
// ===========================================================================

#include "Renderer/DX12/TAARenderer.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine
{

namespace
{
constexpr DXGI_FORMAT kHistoryFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr UINT kSrvSlotCount = 4;    // history x2 + scene colour + scene motion
}

// ---- Init ------------------------------------------------------------------
bool TAARenderer::Init(ID3D12Device* device, UINT width, UINT height)
{
    if (!device || !width || !height) return false;
    if (m_Initialized && m_Width == width && m_Height == height) return true;

    m_Device = device;
    if (!m_RootSignature && !CreateRootSignature(device)) return false;
    if (!m_Pipeline && !CreatePipeline(device)) return false;

    // A size change cannot free the previous generation here: frames already
    // submitted (and, in the editor, command lists still being recorded) may
    // reference it, and the offscreen context has no fence to wait on.
    RetireTargets();
    if (!CreateTargets(device, width, height)) return false;

    m_Width = width;
    m_Height = height;
    m_Write = 0;
    m_LastWritten = 0;
    // Both history targets must be written once before reprojection can read them.
    m_ResetFrames = 2;
    m_Initialized = true;
    return true;
}

// ---- Root signature --------------------------------------------------------
bool TAARenderer::CreateRootSignature(ID3D12Device* device)
{
    // Two ranges share one table: slot 0 -> t0 (scene colour), slot 1 -> t2
    // (motion). The gap keeps the register numbers identical to the scene shader.
    D3D12_DESCRIPTOR_RANGE sceneRanges[2]{};
    sceneRanges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    sceneRanges[0].NumDescriptors = 1;
    sceneRanges[0].BaseShaderRegister = 0;
    sceneRanges[0].OffsetInDescriptorsFromTableStart = 0;
    sceneRanges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    sceneRanges[1].NumDescriptors = 1;
    sceneRanges[1].BaseShaderRegister = 2;
    sceneRanges[1].OffsetInDescriptorsFromTableStart = 1;

    D3D12_DESCRIPTOR_RANGE historyRange{};
    historyRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    historyRange.NumDescriptors = 1;
    historyRange.BaseShaderRegister = 5;
    historyRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 2;
    params[1].DescriptorTable.pDescriptorRanges = sceneRanges;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable.NumDescriptorRanges = 1;
    params[2].DescriptorTable.pDescriptorRanges = &historyRange;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].ShaderRegister = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].ShaderRegister = 1;
    samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 3;
    desc.pParameters = params;
    desc.NumStaticSamplers = 2;
    desc.pStaticSamplers = samplers;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> blob, errors;
    if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors))) {
        std::cerr << "[TAA] Root signature serialization failed" << std::endl;
        return false;
    }
    return SUCCEEDED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
        IID_PPV_ARGS(&m_RootSignature)));
}

// ---- Pipeline --------------------------------------------------------------
bool TAARenderer::CreatePipeline(ID3D12Device* device)
{
    auto vs = CompileShaderFile(MYENGINE_SHADER_DIR L"/TAA.hlsl", L"TAAVS", L"vs_6_0");
    auto ps = CompileShaderFile(MYENGINE_SHADER_DIR L"/TAA.hlsl", L"TAAPS", L"ps_6_0");
    if (!vs || !ps) {
        std::cerr << "[TAA] Shader compilation failed" << std::endl;
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = m_RootSignature.Get();
    desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = kHistoryFormat;
    desc.SampleMask = UINT_MAX;
    desc.SampleDesc.Count = 1;
    desc.RasterizerState = DefaultRasterizer();
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = FALSE;
    desc.BlendState = DefaultBlend();
    desc.DepthStencilState = DefaultDepthStencil();
    desc.DepthStencilState.DepthEnable = FALSE;
    desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    if (FAILED(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_Pipeline)))) {
        std::cerr << "[TAA] Pipeline state creation failed" << std::endl;
        return false;
    }
    return true;
}

// ---- Targets ---------------------------------------------------------------
bool TAARenderer::CreateTargets(ID3D12Device* device, UINT width, UINT height)
{
    D3D12_RESOURCE_DESC texture{};
    texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width = width;
    texture.Height = height;
    texture.DepthOrArraySize = 1;
    texture.MipLevels = 1;
    texture.Format = kHistoryFormat;
    texture.SampleDesc.Count = 1;
    texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
    const float clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    D3D12_CLEAR_VALUE clearValue{};
    clearValue.Format = kHistoryFormat;
    std::memcpy(clearValue.Color, clear, sizeof(clear));

    for (auto& history : m_History) {
        // Sampling an untouched target is legal, but the reset frames never use it.
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &texture,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clearValue,
            IID_PPV_ARGS(&history))))
            return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = 2;
    if (FAILED(device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&m_RtvHeap)))) return false;

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = kSrvSlotCount;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&m_SrvHeap)))) return false;

    m_RtvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    m_SrvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    auto rtv = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    auto srv = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    srv.ptr += kHistorySlot * m_SrvStride;
    for (UINT i = 0; i < 2; ++i) {
        device->CreateRenderTargetView(m_History[i].Get(), nullptr, rtv);
        device->CreateShaderResourceView(m_History[i].Get(), nullptr, srv);
        rtv.ptr += m_RtvStride;
        srv.ptr += m_SrvStride;
    }

    D3D12_RESOURCE_DESC cbDesc{};
    cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    cbDesc.Width = (sizeof(Constants) + 255) & ~255ull;
    cbDesc.Height = cbDesc.DepthOrArraySize = cbDesc.MipLevels = 1;
    cbDesc.Format = DXGI_FORMAT_UNKNOWN;
    cbDesc.SampleDesc.Count = 1;
    cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES upload{D3D12_HEAP_TYPE_UPLOAD};
    if (FAILED(device->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &cbDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_ConstantsUpload))))
        return false;
    return SUCCEEDED(m_ConstantsUpload->Map(0, nullptr, reinterpret_cast<void**>(&m_Mapped)));
}

// ---- Scene views -----------------------------------------------------------
void TAARenderer::SyncSceneViews(ID3D12DescriptorHeap* sceneHeap, ID3D12Resource* sceneColor)
{
    if (!m_Device || !m_SrvHeap || !sceneHeap) return;

    // Always re-copy: the editor reallocates the scene descriptor heap per view
    // and the allocator can hand back the same address, so a pointer-based cache
    // would keep sampling descriptors of a destroyed resource (GPU hang).
    const auto source = sceneHeap->GetCPUDescriptorHandleForHeapStart();
    auto target = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    target.ptr += kSceneColorSlot * m_SrvStride;
    m_Device->CopyDescriptorsSimple(1, target, source, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    auto motion = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    motion.ptr += kSceneMotionSlot * m_SrvStride;
    auto sceneMotion = source;
    sceneMotion.ptr += 2 * m_SrvStride;   // scene heap slot 2 = motion vectors
    m_Device->CopyDescriptorsSimple(1, motion, sceneMotion, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    m_SceneColor = sceneColor;
}

// ---- Render ----------------------------------------------------------------
void TAARenderer::Render(ID3D12GraphicsCommandList* cmd, ID3D12DescriptorHeap* sceneHeap,
                         ID3D12Resource* sceneColor,
                         const glm::vec2& sceneOrigin, const glm::vec2& sceneSize,
                         const glm::vec2& jitter, const glm::vec2& previousJitter,
                         bool reset, float blendFloor)
{
    if (!m_Initialized || !m_Mapped || !sceneHeap || sceneSize.x < 1.0f || sceneSize.y < 1.0f) return;

    // A different scene resource means a different view or a reallocated target:
    // the accumulated history does not belong to it any more.
    const bool resourceChanged = m_SceneColor && m_SceneColor != sceneColor;
    SyncSceneViews(sceneHeap, sceneColor);

    const bool hardReset = reset || resourceChanged || m_ResetFrames > 0;
    Constants constants{};
    constants.sceneRect = {sceneSize.x, sceneSize.y, 1.0f / sceneSize.x, 1.0f / sceneSize.y};
    constants.textureSize = {float(m_Width), float(m_Height), 1.0f / float(m_Width), 1.0f / float(m_Height)};
    constants.params = {std::clamp(blendFloor, 0.01f, 1.0f), hardReset ? 1.0f : 0.0f, 64.0f, 0.0f};
    constants.jitter = {jitter.x, jitter.y, previousJitter.x, previousJitter.y};
    *m_Mapped = constants;

    const UINT write = m_Write;
    const UINT read = m_Write ^ 1u;

    const auto toTarget = TransitionResource(m_History[write].Get(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->ResourceBarrier(1, &toTarget);

    auto rtv = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += write * m_RtvStride;
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

    const D3D12_VIEWPORT viewport{0.0f, 0.0f, float(m_Width), float(m_Height), 0.0f, 1.0f};
    const D3D12_RECT scissor{
        LONG(sceneOrigin.x), LONG(sceneOrigin.y),
        LONG(sceneOrigin.x + sceneSize.x), LONG(sceneOrigin.y + sceneSize.y)};
    cmd->RSSetViewports(1, &viewport);
    cmd->RSSetScissorRects(1, &scissor);

    ID3D12DescriptorHeap* heaps[] = {m_SrvHeap.Get()};
    cmd->SetDescriptorHeaps(1, heaps);
    cmd->SetGraphicsRootSignature(m_RootSignature.Get());
    cmd->SetPipelineState(m_Pipeline.Get());
    cmd->SetGraphicsRootConstantBufferView(0, m_ConstantsUpload->GetGPUVirtualAddress());

    auto sceneTable = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();
    sceneTable.ptr += kSceneColorSlot * m_SrvStride;
    cmd->SetGraphicsRootDescriptorTable(1, sceneTable);

    auto historyTable = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();
    historyTable.ptr += (kHistorySlot + read) * m_SrvStride;
    cmd->SetGraphicsRootDescriptorTable(2, historyTable);

    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);

    // The written target stays a render target; the caller's copy transitions it.
    m_LastWritten = write;
    m_Write = read;
    if (m_ResetFrames > 0) --m_ResetFrames;
}

// ---- Shutdown --------------------------------------------------------------
void TAARenderer::ReleaseTargets()
{
    if (m_ConstantsUpload && m_Mapped) m_ConstantsUpload->Unmap(0, nullptr);
    m_Mapped = nullptr;
    for (auto& history : m_History) history.Reset();
    m_ConstantsUpload.Reset();
    m_RtvHeap.Reset();
    m_SrvHeap.Reset();
    m_SceneHeap = nullptr;
    m_SceneColor = nullptr;
}

// Moves the current generation into the retire list instead of destroying it.
// Three generations cover the frames in flight plus one recorded-but-unsubmitted
// command list, which is the worst case the editor can produce.
void TAARenderer::RetireTargets()
{
    if (!m_History[0] && !m_History[1] && !m_RtvHeap) return;
    if (m_ConstantsUpload && m_Mapped) m_ConstantsUpload->Unmap(0, nullptr);
    m_Mapped = nullptr;

    RetiredTargets retired;
    retired.history[0] = std::move(m_History[0]);
    retired.history[1] = std::move(m_History[1]);
    retired.constants = std::move(m_ConstantsUpload);
    retired.rtv = std::move(m_RtvHeap);
    retired.srv = std::move(m_SrvHeap);
    m_Retired.push_back(std::move(retired));
    while (m_Retired.size() > 3) m_Retired.erase(m_Retired.begin());

    m_SceneHeap = nullptr;
    m_SceneColor = nullptr;
}

void TAARenderer::Shutdown()
{
    ReleaseTargets();
    m_Retired.clear();
    m_Pipeline.Reset();
    m_RootSignature.Reset();
    m_Device.Reset();
    m_Width = m_Height = 0;
    m_Initialized = false;
}

} // namespace MyEngine
