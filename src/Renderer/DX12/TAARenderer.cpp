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
constexpr UINT kSrvSlotCount = 7; // history x2, color, 1x motion, MS motion, MS geometry, 1x geometry
}

// ---- Init ------------------------------------------------------------------
bool TAARenderer::Init(ID3D12Device* device,UINT width,UINT height,UINT frame,
                       ID3D12Resource* color,ID3D12Resource* motion,ID3D12Resource* geometry)
{
    if(!device||!width||!height||frame>=DX12Context::FrameCount||!color||!motion||!geometry)return false;
    if(m_LastFrame!=frame){m_Retired[frame].clear();m_LastFrame=frame;}
    if(m_Initialized&&m_Width==width&&m_Height==height&&m_Scene[0].Get()==color&&
       m_Scene[1].Get()==motion&&m_Scene[2].Get()==geometry)return true;
    m_Initialized=false;
    m_Device=device;
    if(!m_RootSignature&&!CreateRootSignature(device))return false;
    if(!m_Pipeline&&!CreatePipeline(device))return false;
    RetireTargets(frame);
    m_Scene[0]=color;m_Scene[1]=motion;m_Scene[2]=geometry;
    if(!CreateTargets(device,width,height)){ReleaseTargets();return false;}
    m_Width=width;m_Height=height;m_Write=0;m_LastWritten=0;m_ResetFrames=2;m_Initialized=true;
    std::cout << "[TAA] Active: " << width << "x" << height << ", " << motion->GetDesc().SampleDesc.Count << "x motion samples\n";
    return true;
}

// ---- Root signature --------------------------------------------------------
bool TAARenderer::CreateRootSignature(ID3D12Device* device)
{
    // Two ranges share one table: slot 0 -> t0 (scene colour), slot 1 -> t2
    // (motion). The gap keeps the register numbers identical to the scene shader.
    D3D12_DESCRIPTOR_RANGE sceneRanges[3]{};
    sceneRanges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    sceneRanges[0].NumDescriptors = 1;
    sceneRanges[0].BaseShaderRegister = 0;
    sceneRanges[0].OffsetInDescriptorsFromTableStart = 0;
    sceneRanges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    sceneRanges[1].NumDescriptors = 3;
    sceneRanges[1].BaseShaderRegister = 2;
    sceneRanges[1].OffsetInDescriptorsFromTableStart = 1;
    sceneRanges[2].RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    sceneRanges[2].NumDescriptors=1;
    sceneRanges[2].BaseShaderRegister=6;
    sceneRanges[2].OffsetInDescriptorsFromTableStart=4;

    D3D12_DESCRIPTOR_RANGE historyRange{};
    historyRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    historyRange.NumDescriptors = 1;
    historyRange.BaseShaderRegister = 5;
    historyRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants = {0,0,20};
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 3;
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
    samplers[0].ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    samplers[0].MaxLOD=D3D12_FLOAT32_MAX;
    samplers[0].MaxAnisotropy=1;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].ShaderRegister = 1;
    samplers[1].ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    samplers[1].MaxLOD=D3D12_FLOAT32_MAX;
    samplers[1].MaxAnisotropy=1;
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

    // Never copy FROM a shader-visible descriptor heap. Build immutable SRVs
    // directly from the resources and retain their references for the GPU.
    auto handle=m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr+=kSceneColorSlot*m_SrvStride;
    auto createSrv=[&](ID3D12Resource* resource,DXGI_FORMAT format,bool ms){
        D3D12_SHADER_RESOURCE_VIEW_DESC d{};
        d.Format=format;d.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        d.ViewDimension=ms?D3D12_SRV_DIMENSION_TEXTURE2DMS:D3D12_SRV_DIMENSION_TEXTURE2D;
        if(!ms)d.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(resource,&d,handle);
        handle.ptr+=m_SrvStride;
    };
    const bool ms=m_Scene[1]->GetDesc().SampleDesc.Count>1;
    createSrv(m_Scene[0].Get(),kHistoryFormat,false);
    createSrv(ms?nullptr:m_Scene[1].Get(),kHistoryFormat,false);
    createSrv(ms?m_Scene[1].Get():nullptr,kHistoryFormat,true);
    createSrv(ms?m_Scene[2].Get():nullptr,DXGI_FORMAT_R32G32B32A32_FLOAT,true);
    createSrv(ms?nullptr:m_Scene[2].Get(),DXGI_FORMAT_R32G32B32A32_FLOAT,false);
    m_RtvHeap->SetName(L"TAA history RTV");
    m_SrvHeap->SetName(L"TAA immutable scene/history SRV");
    for(UINT i=0;i<2;++i)m_History[i]->SetName(i?L"TAA history B":L"TAA history A");
    return true;
}

// ---- Render ----------------------------------------------------------------
bool TAARenderer::Render(ID3D12GraphicsCommandList* cmd,const glm::vec2& sceneOrigin,
                         const glm::vec2& sceneSize,bool reset,bool stationaryView,float blendFloor)
{
    if(!m_Initialized||!cmd||sceneSize.x<1||sceneSize.y<1||
       sceneOrigin.x<0||sceneOrigin.y<0||sceneOrigin.x+sceneSize.x>m_Width||
       sceneOrigin.y+sceneSize.y>m_Height)return false;
    const bool hardReset=reset||m_ResetFrames>0;
    Constants constants{};
    constants.sceneRect={sceneSize.x,sceneSize.y,1.f/sceneSize.x,1.f/sceneSize.y};
    constants.textureSize={float(m_Width),float(m_Height),1.f/m_Width,1.f/m_Height};
    constants.params={std::clamp(blendFloor,.01f,1.f),hardReset?1.f:0.f,64.f,
        m_Scene[1]->GetDesc().SampleDesc.Count>1?1.f:0.f};
    constants.viewportBounds={sceneOrigin.x,sceneOrigin.y,sceneOrigin.x+sceneSize.x,sceneOrigin.y+sceneSize.y};
    constants.historyControls={stationaryView?1.0f:0.0f,0,0,0};
    const UINT write = m_Write;
    const UINT read = m_Write ^ 1u;

    const auto toTarget = TransitionResource(m_History[write].Get(),
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->ResourceBarrier(1, &toTarget);

    auto rtv = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += write * m_RtvStride;
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    // The full-size copy must not read unwritten pixels outside an inset viewport.
    const float clear[4]={0,0,0,1};
    if(sceneOrigin.x!=0||sceneOrigin.y!=0||sceneSize.x!=m_Width||sceneSize.y!=m_Height)
        cmd->ClearRenderTargetView(rtv,clear,0,nullptr);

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
    // Root constants are recorded in the command list, not overwritten by the CPU.
    cmd->SetGraphicsRoot32BitConstants(0,20,&constants,0);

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
    return true;
}

// ---- Shutdown --------------------------------------------------------------
void TAARenderer::ReleaseTargets(){
    for(auto& h:m_History)h.Reset();
    for(auto& r:m_Scene)r.Reset();
    m_RtvHeap.Reset();m_SrvHeap.Reset();
}
void TAARenderer::RetireTargets(UINT frame){
    if(!m_History[0]&&!m_History[1]&&!m_RtvHeap&&!m_SrvHeap)return;
    RetiredTargets r;
    r.history[0]=std::move(m_History[0]);r.history[1]=std::move(m_History[1]);
    r.scene=std::move(m_Scene);r.rtv=std::move(m_RtvHeap);r.srv=std::move(m_SrvHeap);
    m_Retired[frame].push_back(std::move(r));
}
void TAARenderer::Shutdown(){
    ReleaseTargets();for(auto& r:m_Retired)r.clear();
    m_Pipeline.Reset();m_RootSignature.Reset();m_Device.Reset();
    m_Width=m_Height=0;m_Initialized=false;m_LastFrame=UINT_MAX;
}
}
