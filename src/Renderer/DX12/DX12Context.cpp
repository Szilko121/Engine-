#include "Renderer/DX12/DX12Context.hpp"
#include <iostream>
#include <stdexcept>
#include <utility>
#include <fstream>
#include <vector>
#include <d3d12sdklayers.h>

#ifdef _WIN32

namespace MyEngine
{

namespace {
constexpr DXGI_FORMAT DisplayFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT SceneColorFormat = DX12Context::SceneColorFormat;
constexpr DXGI_FORMAT SceneGeometryFormat = DXGI_FORMAT_R32G32B32A32_FLOAT;
constexpr DXGI_FORMAT SceneDepthFormat = DXGI_FORMAT_D32_FLOAT;
constexpr float EditorClearColor[] = {0.10f, 0.10f, 0.12f, 1.0f};

UINT ChooseSceneSampleCount(ID3D12Device* device, UINT requested)
{
    D3D12_FEATURE_DATA_FORMAT_SUPPORT colorSupport{SceneColorFormat};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,
            &colorSupport, sizeof(colorSupport))) ||
        !(colorSupport.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RESOLVE))
        return 1;

    for (UINT count : {8u, 4u, 2u}) {
        if (count > requested) continue;
        bool supported = true;
        for (DXGI_FORMAT format : {SceneColorFormat, SceneGeometryFormat, SceneDepthFormat}) {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels{format, count,
                D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
            supported &= SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,
                &levels, sizeof(levels))) && levels.NumQualityLevels > 0;
        }
        if (supported) return count;
    }
    return 1;
}
}

DX12Context::~DX12Context()
{
    Shutdown();
}

bool DX12Context::Init(Window& window)
{
    m_Width  = window.GetWidth();
    m_Height = window.GetHeight();

    if (!CreateDevice())          return false;
    wchar_t aa[8]{};
    GetEnvironmentVariableW(L"MYENGINE_MSAA", aa, static_cast<DWORD>(std::size(aa)));
    const UINT requested = aa[0] == L'1' ? 1u : aa[0] == L'2' ? 2u : aa[0] == L'8' ? 8u : 4u;
    m_SceneSampleCount = GetSupportedSampleCount(requested);
    if (!CreateCommandObjects())  return false;
    if (!CreateSwapchain(window)) return false;
    if (!CreateDepthBuffer())     return false;
    if (!CreateFences())          return false;

    std::cout << "[DX12] Context initialized successfully" << std::endl;
    return true;
}

void DX12Context::Shutdown()
{
    if (m_FenceEvent)
    {
        WaitForGpu();
    }

    if (m_FenceEvent)
    {
        CloseHandle(m_FenceEvent);
        m_FenceEvent = nullptr;
    }

    for (int i = 0; i < FrameCount; ++i)
        m_RenderTargets[i].Reset();

    m_CommandList.Reset();
    for (int i = 0; i < FrameCount; ++i)
        m_CommandAllocators[i].Reset();

    m_offscreenViews.clear();
    for(auto& retired:m_retiredOffscreen)retired.clear();
    m_activeOffscreenView=m_lastOffscreenFrame=InvalidView;
    m_RtvHeap.Reset();
    m_DsvHeap.Reset();
    m_DepthBuffer.Reset();
    m_SceneColor.Reset();
    m_ResolvedSceneColor.Reset();
    m_SceneColorSrv.Reset();
    m_SceneGeometry.Reset();
    m_SceneMotion.Reset();
    m_SceneAlbedo.Reset();m_SceneMaterial.Reset();m_SceneGIProbe.Reset();m_SceneGIResponse.Reset();
    m_Swapchain.Reset();
    m_CommandQueue.Reset();
    m_Fence.Reset();
    m_Device.Reset();

    std::cout << "[DX12] Context shut down" << std::endl;
}

bool DX12Context::CreateDevice()
{
    UINT dxgiFactoryFlags = 0;

    const bool validationRequested = GetEnvironmentVariableW(L"MYENGINE_DX12_VALIDATION", nullptr, 0) != 0;
    bool debug = validationRequested;
#if defined(_DEBUG)
    debug = true;
#endif
    if (debug) {
        ComPtr<ID3D12Debug> debugController;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController))))
        {
            debugController->EnableDebugLayer();
            dxgiFactoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
            std::cout << "[DX12] Debug layer enabled\n";
        } else if (validationRequested) {
            std::cerr << "[DX12] Requested debug layer is unavailable\n";
            return false;
        }
    }

    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory2(dxgiFactoryFlags, IID_PPV_ARGS(&factory))))
    {
        std::cerr << "[DX12] Failed to create DXGI factory" << std::endl;
        return false;
    }

    // Find a suitable hardware adapter
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIAdapter1> bestAdapter;
    SIZE_T maxDedicatedVideoMemory = 0;

    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i)
    {
        DXGI_ADAPTER_DESC1 desc;
        adapter->GetDesc1(&desc);

        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            continue;

        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, _uuidof(ID3D12Device), nullptr)))
        {
            if (desc.DedicatedVideoMemory > maxDedicatedVideoMemory)
            {
                maxDedicatedVideoMemory = desc.DedicatedVideoMemory;
                bestAdapter = adapter;
            }
        }
    }

    if (!bestAdapter)
    {
        std::cerr << "[DX12] No suitable DX12 adapter found" << std::endl;
        return false;
    }

    if (FAILED(D3D12CreateDevice(bestAdapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_Device))))
    {
        std::cerr << "[DX12] Failed to create D3D12 device" << std::endl;
        return false;
    }

    DXGI_ADAPTER_DESC1 desc;
    bestAdapter->GetDesc1(&desc);
    std::wcout << L"[DX12] Using GPU: " << desc.Description << std::endl;

    // Command Queue
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

    if (FAILED(m_Device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_CommandQueue))))
    {
        std::cerr << "[DX12] Failed to create command queue" << std::endl;
        return false;
    }

    return true;
}

bool DX12Context::CreateSwapchain(Window& window)
{
    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return false;

    DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
    swapChainDesc.BufferCount = FrameCount;
    swapChainDesc.Width = m_Width;
    swapChainDesc.Height = m_Height;
    swapChainDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swapChainDesc.SampleDesc.Count = 1;

    HWND hwnd = window.GetWin32Handle();

    ComPtr<IDXGISwapChain1> swapChain;
    if (FAILED(factory->CreateSwapChainForHwnd(
        m_CommandQueue.Get(),
        hwnd,
        &swapChainDesc,
        nullptr,
        nullptr,
        &swapChain)))
    {
        std::cerr << "[DX12] Failed to create swapchain" << std::endl;
        return false;
    }

    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    swapChain.As(&m_Swapchain);
    m_FrameIndex = m_Swapchain->GetCurrentBackBufferIndex();

    // RTV Descriptor Heap
    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.NumDescriptors = FrameCount + 7;
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    if (FAILED(m_Device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_RtvHeap))))
        return false;

    m_RtvDescriptorSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    // Create RTVs
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < FrameCount; i++)
    {
        if (FAILED(m_Swapchain->GetBuffer(i, IID_PPV_ARGS(&m_RenderTargets[i])))) return false;
        m_Device->CreateRenderTargetView(m_RenderTargets[i].Get(), nullptr, rtvHandle);
        rtvHandle.ptr += m_RtvDescriptorSize;
    }

    return true;
}

bool DX12Context::CreateDepthBuffer()
{
    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.NumDescriptors = 1;
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_Device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_DsvHeap))))
        return false;

    D3D12_HEAP_PROPERTIES heapProps = {};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC depthDesc = {};
    depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDesc.Width = m_Width;
    depthDesc.Height = m_Height;
    depthDesc.DepthOrArraySize = 1;
    depthDesc.MipLevels = 1;
    depthDesc.Format = SceneDepthFormat;
    depthDesc.SampleDesc.Count = m_SceneSampleCount;
    depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearValue = {};
    clearValue.Format = SceneDepthFormat;
    clearValue.DepthStencil.Depth = 1.0f;

    if (FAILED(m_Device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &depthDesc,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue, IID_PPV_ARGS(&m_DepthBuffer))))
        return false;

    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
    dsvDesc.Format = SceneDepthFormat;
    dsvDesc.ViewDimension = m_SceneSampleCount > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
    m_Device->CreateDepthStencilView(m_DepthBuffer.Get(), &dsvDesc, m_DsvHeap->GetCPUDescriptorHandleForHeapStart());

    // RGB stores the signed world normal. Alpha stores device depth.
    D3D12_RESOURCE_DESC geometry = depthDesc;
    geometry.Format = SceneGeometryFormat;
    geometry.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE background{};
    background.Format = geometry.Format;
    background.Color[3] = 1.0f;
    if (FAILED(m_Device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &geometry,
        D3D12_RESOURCE_STATE_RENDER_TARGET, &background, IID_PPV_ARGS(&m_SceneGeometry))))
        return false;
    m_SceneGeometryRtv = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    m_SceneGeometryRtv.ptr += FrameCount * m_RtvDescriptorSize;
    m_Device->CreateRenderTargetView(m_SceneGeometry.Get(), nullptr, m_SceneGeometryRtv);
    D3D12_DESCRIPTOR_HEAP_DESC srvHeap{};
    srvHeap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeap.NumDescriptors = 7;
    srvHeap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(m_Device->CreateDescriptorHeap(&srvHeap, IID_PPV_ARGS(&m_SceneColorSrv))))
        return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC geometrySrv{};
    geometrySrv.Format = geometry.Format;
    geometrySrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    geometrySrv.ViewDimension = m_SceneSampleCount > 1 ? D3D12_SRV_DIMENSION_TEXTURE2DMS : D3D12_SRV_DIMENSION_TEXTURE2D;
    if (m_SceneSampleCount == 1) geometrySrv.Texture2D.MipLevels = 1;
    auto geometryHandle = m_SceneColorSrv->GetCPUDescriptorHandleForHeapStart();
    geometryHandle.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    m_Device->CreateShaderResourceView(m_SceneGeometry.Get(), &geometrySrv, geometryHandle);
    // RG = previous minus current UV, B = valid history. Zero clear is invalid.
    auto motion=geometry;motion.Format=SceneColorFormat;
    D3D12_CLEAR_VALUE noMotion{};noMotion.Format=motion.Format;
    if(FAILED(m_Device->CreateCommittedResource(&heapProps,D3D12_HEAP_FLAG_NONE,&motion,
        D3D12_RESOURCE_STATE_RENDER_TARGET,&noMotion,IID_PPV_ARGS(&m_SceneMotion))))return false;
    m_SceneMotionRtv=m_SceneGeometryRtv;
    m_SceneMotionRtv.ptr+=2*m_RtvDescriptorSize;
    m_Device->CreateRenderTargetView(m_SceneMotion.Get(),nullptr,m_SceneMotionRtv);
    auto motionSrv=geometrySrv;motionSrv.Format=motion.Format;
    auto motionHandle=geometryHandle;
    motionHandle.ptr+=m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    m_Device->CreateShaderResourceView(m_SceneMotion.Get(),&motionSrv,motionHandle);
    // Surface data: linear base color/metalness; roughness/AO/coat/device depth.
    // Full precision depth tags reject stale data behind legacy auxiliary draws.
    auto createSurface=[&](DXGI_FORMAT format,float clearAlpha,UINT index,ComPtr<ID3D12Resource>& resource,D3D12_CPU_DESCRIPTOR_HANDLE& rtv){
        auto desc=geometry;desc.Format=format;
        D3D12_CLEAR_VALUE clear{};clear.Format=format;clear.Color[3]=clearAlpha;
        if(FAILED(m_Device->CreateCommittedResource(&heapProps,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(resource.ReleaseAndGetAddressOf()))))return false;
        rtv=m_SceneGeometryRtv;rtv.ptr+=index*m_RtvDescriptorSize;
        m_Device->CreateRenderTargetView(resource.Get(),nullptr,rtv);
        auto srv=geometrySrv;srv.Format=format;
        auto handle=motionHandle;handle.ptr+=(index-2)*m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        m_Device->CreateShaderResourceView(resource.Get(),&srv,handle);
        return true;
    };
    if(!createSurface(SceneColorFormat,0,3,m_SceneAlbedo,m_SceneAlbedoRtv) ||
       !createSurface(SceneGeometryFormat,1,4,m_SceneMaterial,m_SceneMaterialRtv) ||
       !createSurface(SceneGeometryFormat,1,5,m_SceneGIProbe,m_SceneGIProbeRtv) ||
       !createSurface(SceneColorFormat,0,6,m_SceneGIResponse,m_SceneGIResponseRtv))return false;

    D3D12_RESOURCE_DESC color = geometry;
    color.Format = SceneColorFormat;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = color.Format;
    clear.Color[3] = 1.0f;
    if (FAILED(m_Device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &color,
        D3D12_RESOURCE_STATE_RENDER_TARGET, &clear, IID_PPV_ARGS(&m_SceneColor))))
        return false;
    m_SceneColorRtv = m_SceneGeometryRtv;
    m_SceneColorRtv.ptr += m_RtvDescriptorSize;
    m_Device->CreateRenderTargetView(m_SceneColor.Get(), nullptr, m_SceneColorRtv);
    if (m_SceneSampleCount > 1) {
        color.SampleDesc.Count = 1;
        color.Flags = D3D12_RESOURCE_FLAG_NONE;
        if (FAILED(m_Device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &color,
            D3D12_RESOURCE_STATE_RESOLVE_DEST, nullptr, IID_PPV_ARGS(&m_ResolvedSceneColor))))
            return false;
    }
    m_Device->CreateShaderResourceView(m_ResolvedSceneColor ? m_ResolvedSceneColor.Get() : m_SceneColor.Get(),
        nullptr, m_SceneColorSrv->GetCPUDescriptorHandleForHeapStart());

    std::cout << "[DX12] Scene targets: " << m_SceneSampleCount << "x MSAA" << std::endl;
    return true;
}

bool DX12Context::CreateCommandObjects()
{
    for (UINT i = 0; i < FrameCount; i++)
    {
        if (FAILED(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_CommandAllocators[i]))))
            return false;
    }

    if (FAILED(m_Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        m_CommandAllocators[0].Get(), nullptr, IID_PPV_ARGS(&m_CommandList))))
        return false;

    // Command lists are created in the recording state, close it for now
    m_CommandList->Close();
    return true;
}

bool DX12Context::CreateFences()
{
    if (FAILED(m_Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_Fence))))
        return false;

    m_FenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!m_FenceEvent)
        return false;

    return true;
}

void DX12Context::WaitForGpu()
{
    if (!m_Fence || !m_FenceEvent || !m_CommandQueue) return;
    const UINT64 fenceValue = ++m_NextFenceValue;
    if (FAILED(m_CommandQueue->Signal(m_Fence.Get(), fenceValue))) return;

    if (m_Fence->GetCompletedValue() < fenceValue)
    {
        m_Fence->SetEventOnCompletion(fenceValue, m_FenceEvent);
        WaitForSingleObject(m_FenceEvent, INFINITE);
    }
}

void DX12Context::MoveToNextFrame()
{
    const UINT64 currentFenceValue = ++m_NextFenceValue;
    if (FAILED(m_CommandQueue->Signal(m_Fence.Get(), currentFenceValue)))
        throw std::runtime_error("DX12 frame fence signal failed");
    m_FenceValues[m_FrameIndex] = currentFenceValue;

    m_FrameIndex = m_Swapchain->GetCurrentBackBufferIndex();

    if (m_Fence->GetCompletedValue() < m_FenceValues[m_FrameIndex])
    {
        m_Fence->SetEventOnCompletion(m_FenceValues[m_FrameIndex], m_FenceEvent);
        WaitForSingleObject(m_FenceEvent, INFINITE);
    }

}

UINT DX12Context::GetSupportedSampleCount(UINT requested) const
{
    return ChooseSceneSampleCount(m_Device.Get(), requested);
}

void DX12Context::SetSceneSampleCount(UINT count)
{
    if (count == m_SceneSampleCount) return;
    // External editor owns the queue/fences. Its targets are rebuilt lazily
    // for each view instead of destroying recorded resources here.
    if(!m_Swapchain){m_SceneSampleCount=count;return;}
    WaitForGpu();
    m_SceneSampleCount = count;
    m_ResolvedSceneColor.Reset();
    if (!CreateDepthBuffer()) throw std::runtime_error("Could not recreate scene targets for MSAA.");
}

void DX12Context::BeginFrame()
{
    if (m_TimestampHeap && m_TimestampValid[m_FrameIndex]) {
        const size_t offset = m_FrameIndex * 2 * sizeof(UINT64);
        D3D12_RANGE range{offset, offset + 2 * sizeof(UINT64)};
        void* data = nullptr;
        if (SUCCEEDED(m_TimestampReadback->Map(0, &range, &data))) {
            const auto* counts = static_cast<const UINT64*>(data) + m_FrameIndex * 2;
            m_GpuMilliseconds = 1000.0 * static_cast<double>(counts[1] - counts[0]) / m_TimestampFrequency;
            const D3D12_RANGE written{0, 0};
            m_TimestampReadback->Unmap(0, &written);
        }
    }
    m_CommandAllocators[m_FrameIndex]->Reset();
    m_CommandList->Reset(m_CommandAllocators[m_FrameIndex].Get(), nullptr);
    if (m_TimestampHeap) m_CommandList->EndQuery(m_TimestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_FrameIndex * 2);

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_RenderTargets[m_FrameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_CommandList->ResourceBarrier(1, &barrier);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += m_FrameIndex * m_RtvDescriptorSize;
    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();

    m_CommandList->ClearRenderTargetView(rtvHandle, EditorClearColor, 0, nullptr);
    const float emptyGeometry[] = {0, 0, 0, 1};
    m_CommandList->ClearRenderTargetView(m_SceneGeometryRtv, emptyGeometry, 0, nullptr);
    const float noMotion[4]={};
    m_CommandList->ClearRenderTargetView(m_SceneMotionRtv,noMotion,0,nullptr);
    m_CommandList->ClearRenderTargetView(m_SceneAlbedoRtv,noMotion,0,nullptr);
    const float noMaterial[4]={0,0,0,1};m_CommandList->ClearRenderTargetView(m_SceneMaterialRtv,noMaterial,0,nullptr);
    m_CommandList->ClearRenderTargetView(m_SceneGIProbeRtv,noMaterial,0,nullptr);
    m_CommandList->ClearRenderTargetView(m_SceneGIResponseRtv,noMotion,0,nullptr);
    m_CommandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
}

bool DX12Context::EnableGpuTiming()
{
    if (FAILED(m_CommandQueue->GetTimestampFrequency(&m_TimestampFrequency)) || !m_TimestampFrequency)
        return false;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = FrameCount * 2 * sizeof(UINT64);
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_TimestampReadback))))
        return false;
    const D3D12_QUERY_HEAP_DESC queries{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, FrameCount * 2, 0};
    return SUCCEEDED(m_Device->CreateQueryHeap(&queries, IID_PPV_ARGS(&m_TimestampHeap)));
}

bool DX12Context::InitOffscreen(ID3D12Device* device)
{
    m_Device = device;
    // 4x is the editor default: 8x costs ~35% more GPU time and produces occasional
    // 8-16 ms frames that miss the 180 Hz vblank (measured with GPU timestamps).
    m_SceneSampleCount = GetSupportedSampleCount(4);
    m_RtvDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = FrameCount + 7;
    return SUCCEEDED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m_RtvHeap)));
}

void DX12Context::ResizeOffscreen(UINT width, UINT height)
{
    m_Width=width;
    m_Height=height;
    m_DepthBuffer.Reset();
    m_DsvHeap.Reset();
    m_SceneGeometry.Reset();
    m_SceneMotion.Reset();
    m_SceneAlbedo.Reset();m_SceneMaterial.Reset();m_SceneGIProbe.Reset();m_SceneGIResponse.Reset();
    m_SceneColor.Reset();
    m_ResolvedSceneColor.Reset();
    m_SceneColorSrv.Reset();
    if (!CreateDepthBuffer()) throw std::runtime_error("Could not allocate the editor HDR targets.");
}

DX12Context::OffscreenTargets DX12Context::TakeOffscreenTargets()
{
    OffscreenTargets set;
    set.rtv=std::move(m_RtvHeap);set.dsv=std::move(m_DsvHeap);set.srv=std::move(m_SceneColorSrv);
    set.depth=std::move(m_DepthBuffer);set.color=std::move(m_SceneColor);
    set.resolved=std::move(m_ResolvedSceneColor);set.geometry=std::move(m_SceneGeometry);set.motion=std::move(m_SceneMotion);set.albedo=std::move(m_SceneAlbedo);set.material=std::move(m_SceneMaterial);set.giProbe=std::move(m_SceneGIProbe);set.giResponse=std::move(m_SceneGIResponse);
    set.geometryRtv=m_SceneGeometryRtv;set.colorRtv=m_SceneColorRtv;set.motionRtv=m_SceneMotionRtv;set.albedoRtv=m_SceneAlbedoRtv;set.materialRtv=m_SceneMaterialRtv;set.giProbeRtv=m_SceneGIProbeRtv;set.giResponseRtv=m_SceneGIResponseRtv;
    set.width=m_Width;set.height=m_Height;set.samples=m_activeOffscreenSamples;
    return set;
}
void DX12Context::RestoreOffscreenTargets(OffscreenTargets&& set)
{
    m_RtvHeap=std::move(set.rtv);m_DsvHeap=std::move(set.dsv);m_SceneColorSrv=std::move(set.srv);
    m_DepthBuffer=std::move(set.depth);m_SceneColor=std::move(set.color);
    m_ResolvedSceneColor=std::move(set.resolved);m_SceneGeometry=std::move(set.geometry);m_SceneMotion=std::move(set.motion);m_SceneAlbedo=std::move(set.albedo);m_SceneMaterial=std::move(set.material);m_SceneGIProbe=std::move(set.giProbe);m_SceneGIResponse=std::move(set.giResponse);
    m_SceneGeometryRtv=set.geometryRtv;m_SceneColorRtv=set.colorRtv;m_SceneMotionRtv=set.motionRtv;m_SceneAlbedoRtv=set.albedoRtv;m_SceneMaterialRtv=set.materialRtv;m_SceneGIProbeRtv=set.giProbeRtv;m_SceneGIResponseRtv=set.giResponseRtv;
    m_Width=set.width;m_Height=set.height;m_activeOffscreenSamples=set.samples;
}
bool DX12Context::SelectOffscreenView(UINT viewId,UINT width,UINT height,UINT frame)
{
    if(m_Swapchain || frame>=FrameCount || !width || !height)
        throw std::invalid_argument("Invalid external view target");
    // Editor Device::BeginFrame already waited for this frame slot. Do not
    // release targets belonging to earlier passes recorded in the same list.
    if(m_lastOffscreenFrame!=frame){
        m_retiredOffscreen[frame].clear();
        m_lastOffscreenFrame=frame;
    }
    const UINT samples=m_SceneSampleCount;
    if(m_activeOffscreenView==viewId && m_SceneColor &&
       m_Width==width && m_Height==height && m_activeOffscreenSamples==samples)return false;
    if(m_activeOffscreenView!=InvalidView && m_SceneColor){
        auto old=TakeOffscreenTargets();
        if(m_activeOffscreenView==viewId)m_retiredOffscreen[frame].push_back(std::move(old));
        else m_offscreenViews.insert_or_assign(m_activeOffscreenView,std::move(old));
    }
    if(auto it=m_offscreenViews.find(viewId);it!=m_offscreenViews.end()){
        auto set=std::move(it->second);m_offscreenViews.erase(it);
        if(set.width==width && set.height==height && set.samples==samples){
            RestoreOffscreenTargets(std::move(set));m_activeOffscreenView=viewId;return false;
        }
        m_retiredOffscreen[frame].push_back(std::move(set));
    }
    // New descriptors belong to the new target set, never to an in-flight set.
    m_RtvHeap.Reset();
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=FrameCount+7;
    if(FAILED(m_Device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m_RtvHeap))))
        throw std::runtime_error("Offscreen RTV heap allocation failed");
    ResizeOffscreen(width,height);
    m_activeOffscreenView=viewId;m_activeOffscreenSamples=samples;
    return true;
}

void DX12Context::BeginOffscreen(ID3D12GraphicsCommandList* commands, UINT frame, D3D12_CPU_DESCRIPTOR_HANDLE output)
{
    m_CommandList = commands;
    m_FrameIndex = frame;
    m_ExternalOutput = output;
    const float emptyGeometry[] = {0,0,0,1};
    commands->ClearRenderTargetView(m_SceneGeometryRtv,emptyGeometry,0,nullptr);
    const float noMotion[4]={};commands->ClearRenderTargetView(m_SceneMotionRtv,noMotion,0,nullptr);
    commands->ClearRenderTargetView(m_SceneAlbedoRtv,noMotion,0,nullptr);
    const float noMaterial[4]={0,0,0,1};commands->ClearRenderTargetView(m_SceneMaterialRtv,noMaterial,0,nullptr);
    commands->ClearRenderTargetView(m_SceneGIProbeRtv,noMaterial,0,nullptr);
    commands->ClearRenderTargetView(m_SceneGIResponseRtv,noMotion,0,nullptr);
    commands->ClearDepthStencilView(m_DsvHeap->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
}
void DX12Context::BindMainRenderTarget()
{
    if (m_ExternalOutput.ptr) {
        m_CommandList->OMSetRenderTargets(1,&m_ExternalOutput,FALSE,nullptr);
        return;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += m_FrameIndex * m_RtvDescriptorSize;
    m_CommandList->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);
}

void DX12Context::BindSceneSkyTarget()
{
    const float clear[] = {0, 0, 0, 1};
    m_CommandList->ClearRenderTargetView(m_SceneColorRtv, clear, 0, nullptr);
    m_CommandList->OMSetRenderTargets(1, &m_SceneColorRtv, FALSE, nullptr);
}

void DX12Context::BindSceneRenderTargets(bool motion,bool giTargets)
{
    const D3D12_CPU_DESCRIPTOR_HANDLE targets[] = {m_SceneColorRtv,m_SceneGeometryRtv,m_SceneMotionRtv,m_SceneAlbedoRtv,m_SceneMaterialRtv,m_SceneGIProbeRtv,m_SceneGIResponseRtv};
    const auto depth = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();
    m_CommandList->OMSetRenderTargets(motion?(giTargets?7:5):2, targets, FALSE, &depth);
}

void DX12Context::ResolveSceneColor()
{
    D3D12_RESOURCE_BARRIER geometry{};
    geometry.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    geometry.Transition = {m_SceneGeometry.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    D3D12_RESOURCE_BARRIER source{};
    source.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    source.Transition = {m_SceneColor.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, m_ResolvedSceneColor
            ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    auto motion=geometry;motion.Transition.pResource=m_SceneMotion.Get();
    auto albedo=geometry;albedo.Transition.pResource=m_SceneAlbedo.Get();
    auto material=geometry;material.Transition.pResource=m_SceneMaterial.Get();
    auto giProbe=geometry;giProbe.Transition.pResource=m_SceneGIProbe.Get();
    auto giResponse=geometry;giResponse.Transition.pResource=m_SceneGIResponse.Get();
    const D3D12_RESOURCE_BARRIER begin[]{geometry, source,motion,albedo,material,giProbe,giResponse};
    m_CommandList->ResourceBarrier(7, begin);
    if (m_ResolvedSceneColor) {
        m_CommandList->ResolveSubresource(m_ResolvedSceneColor.Get(), 0, m_SceneColor.Get(), 0, SceneColorFormat);
        std::swap(source.Transition.StateBefore, source.Transition.StateAfter);
        D3D12_RESOURCE_BARRIER resolved{};
        resolved.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        resolved.Transition = {m_ResolvedSceneColor.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        D3D12_RESOURCE_BARRIER barriers[]{source, resolved};
        m_CommandList->ResourceBarrier(2, barriers);
    }
}

void DX12Context::CopyIntoSceneOutput(ID3D12Resource* source)
{
    auto* output = GetSceneColorOutput();
    if (!source || !output || source == output) return;
    const auto sourceDesc = source->GetDesc();
    const auto outputDesc = output->GetDesc();
    if (sourceDesc.Width != outputDesc.Width || sourceDesc.Height != outputDesc.Height ||
        sourceDesc.Format != outputDesc.Format) return;

    // ResolveSceneColor leaves the scene colour in PIXEL_SHADER_RESOURCE, which is
    // also the state the tone mapper and the next resolve expect.
    D3D12_RESOURCE_BARRIER barriers[2]{};
    barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition = {source, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
    barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[1].Transition = {output, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST};
    m_CommandList->ResourceBarrier(2, barriers);
    m_CommandList->CopyResource(output, source);
    // Ping-pong history must be readable by the next frame and must start
    // its next write from PIXEL_SHADER_RESOURCE, not RENDER_TARGET.
    barriers[0].Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_SOURCE;
    barriers[0].Transition.StateAfter=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    std::swap(barriers[1].Transition.StateBefore, barriers[1].Transition.StateAfter);
    m_CommandList->ResourceBarrier(2, barriers);
}

void DX12Context::EndSceneComposite()
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {m_ResolvedSceneColor ? m_ResolvedSceneColor.Get() : m_SceneColor.Get(),
        D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        m_ResolvedSceneColor ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_RENDER_TARGET};
    auto geometry = barrier;
    geometry.Transition = {m_SceneGeometry.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
    auto motion=geometry;motion.Transition.pResource=m_SceneMotion.Get();
    auto albedo=geometry;albedo.Transition.pResource=m_SceneAlbedo.Get();
    auto material=geometry;material.Transition.pResource=m_SceneMaterial.Get();
    auto giProbe=geometry;giProbe.Transition.pResource=m_SceneGIProbe.Get();
    auto giResponse=geometry;giResponse.Transition.pResource=m_SceneGIResponse.Get();
    const D3D12_RESOURCE_BARRIER end[]{barrier, geometry,motion,albedo,material,giProbe,giResponse};
    m_CommandList->ResourceBarrier(7, end);
}
void DX12Context::CaptureFrame(const RECT& area, const std::filesystem::path& path)
{
    const UINT width = static_cast<UINT>(area.right - area.left);
    const UINT height = static_cast<UINT>(area.bottom - area.top);
    const UINT pitch = (width * 4 + 255) & ~255u;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = UINT64(pitch) * height;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    if (FAILED(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback))))
        throw std::runtime_error("Frame capture readback allocation failed");

    auto* backBuffer = m_RenderTargets[m_FrameIndex].Get();
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {backBuffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
    m_CommandList->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = backBuffer;
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION target{};
    target.pResource = readback.Get();
    target.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    target.PlacedFootprint.Footprint = {DisplayFormat, width, height, 1, pitch};
    const D3D12_BOX crop{UINT(area.left), UINT(area.top), 0, UINT(area.right), UINT(area.bottom), 1};
    m_CommandList->CopyTextureRegion(&target, 0, 0, 0, &source, &crop);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    m_CommandList->ResourceBarrier(1, &barrier);
    EndFrame();
    WaitForGpu();
    ComPtr<ID3D12InfoQueue> messages;
    if (SUCCEEDED(m_Device.As(&messages))) {
        UINT64 errors = 0;
        const UINT64 count = messages->GetNumStoredMessages();
        for (UINT64 i = 0; i < count; ++i) {
            SIZE_T size = 0;
            if (FAILED(messages->GetMessage(i, nullptr, &size)) || !size) continue;
            std::vector<uint64_t> storage((size + sizeof(uint64_t) - 1) / sizeof(uint64_t));
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            if (FAILED(messages->GetMessage(i, message, &size))) continue;
            if (message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR) {
                std::cerr << "[DX12 validation] " << message->pDescription << '\n';
                ++errors;
            }
        }
        std::cout << "[DX12 validation] " << errors << " errors in " << count << " stored messages\n";
        if (errors) throw std::runtime_error("DX12 validation reported errors during frame capture.");
    }

    const DWORD bytes = width * height * 4;
    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4d42;
    fileHeader.bfOffBits = sizeof(fileHeader) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = fileHeader.bfOffBits + bytes;
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = width;
    info.biHeight = -static_cast<LONG>(height);
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biSizeImage = bytes;
    std::vector<uint8_t> pixels(bytes);
    const D3D12_RANGE readRange{0, SIZE_T(pitch) * height};
    void* mapped = nullptr;
    if (FAILED(readback->Map(0, &readRange, &mapped)))
        throw std::runtime_error("Frame capture mapping failed");
    for (UINT y = 0; y < height; ++y) {
        const auto* row = static_cast<const uint8_t*>(mapped) + SIZE_T(y) * pitch;
        for (UINT x = 0; x < width * 4; x += 4) {
            const SIZE_T pixel = SIZE_T(y) * width * 4 + x;
            pixels[pixel] = row[x + 2];
            pixels[pixel + 1] = row[x + 1];
            pixels[pixel + 2] = row[x];
            pixels[pixel + 3] = 255;
        }
    }
    const D3D12_RANGE writeRange{0, 0};
    readback->Unmap(0, &writeRange);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&fileHeader), sizeof(fileHeader));
    out.write(reinterpret_cast<const char*>(&info), sizeof(info));
    out.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
    if (!out) throw std::runtime_error("Frame capture could not write the BMP");
}

void DX12Context::EndFrame()
{
    if (m_TimestampHeap) {
        const UINT first = m_FrameIndex * 2;
        m_CommandList->EndQuery(m_TimestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first + 1);
        m_CommandList->ResolveQueryData(m_TimestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
            first, 2, m_TimestampReadback.Get(), UINT64(first) * sizeof(UINT64));
        m_TimestampValid[m_FrameIndex] = true;
    }
    // Transition to present
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_RenderTargets[m_FrameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_CommandList->ResourceBarrier(1, &barrier);

    m_CommandList->Close();

    ID3D12CommandList* ppCommandLists[] = { m_CommandList.Get() };
    m_CommandQueue->ExecuteCommandLists(1, ppCommandLists);

    m_Swapchain->Present(m_TimestampHeap ? 0 : 1, 0);
    MoveToNextFrame();
}

void DX12Context::OnResize(uint32_t width, uint32_t height)
{
    if (width == 0 || height == 0) return;

    WaitForGpu();

    m_Width = width;
    m_Height = height;

    for (int i = 0; i < FrameCount; ++i)
        m_RenderTargets[i].Reset();

    if (FAILED(m_Swapchain->ResizeBuffers(FrameCount, width, height, DisplayFormat, 0)))
        throw std::runtime_error("DX12 swap chain resize failed");
    m_DepthBuffer.Reset();
    m_SceneColor.Reset();
    m_ResolvedSceneColor.Reset();
    m_SceneColorSrv.Reset();
    m_SceneGeometry.Reset();
    m_SceneMotion.Reset();
    m_SceneAlbedo.Reset();m_SceneMaterial.Reset();m_SceneGIProbe.Reset();m_SceneGIResponse.Reset();
    if (!CreateDepthBuffer())
        throw std::runtime_error("Failed to recreate scene geometry buffers");

    m_FrameIndex = m_Swapchain->GetCurrentBackBufferIndex();

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < FrameCount; i++)
    {
        if (FAILED(m_Swapchain->GetBuffer(i, IID_PPV_ARGS(&m_RenderTargets[i]))))
            throw std::runtime_error("DX12 resized back buffer is unavailable");
        m_Device->CreateRenderTargetView(m_RenderTargets[i].Get(), nullptr, rtvHandle);
        rtvHandle.ptr += m_RtvDescriptorSize;
    }
}

} // namespace MyEngine

#else // !_WIN32

namespace MyEngine
{
// Stub for non-Windows
DX12Context::~DX12Context() {}
bool DX12Context::Init(Window&) { return false; }
void DX12Context::Shutdown() {}
void DX12Context::BeginFrame() {}
    m_CommandAllocators[m_FrameIndex]->Reset();
    m_CommandList->Reset(m_CommandAllocators[m_FrameIndex].Get(), nullptr);

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_RenderTargets[m_FrameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_CommandList->ResourceBarrier(1, &barrier);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += m_FrameIndex * m_RtvDescriptorSize;
    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();

    m_CommandList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);

    const float clearColor[] = { 0.10f, 0.10f, 0.12f, 1.0f };
    m_CommandList->ClearRenderTargetView(rtvHandle, clearColor, 0, nullptr);
    m_CommandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
void DX12Context::BindMainRenderTarget()
{
    if (m_ExternalOutput.ptr) {
        m_CommandList->OMSetRenderTargets(1,&m_ExternalOutput,FALSE,nullptr);
        return;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += m_FrameIndex * m_RtvDescriptorSize;
    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();
    m_CommandList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
}

void DX12Context::EndFrame() {}
void DX12Context::OnResize(uint32_t, uint32_t) {}
}

#endif
