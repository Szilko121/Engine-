#pragma once

#include "Renderer/Common/RendererAPI.hpp"
#include "Core/Window.hpp"
#include <filesystem>
#include <map>
#include <vector>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#include <wrl.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using Microsoft::WRL::ComPtr;
#endif

namespace MyEngine
{

class DX12Context : public RendererAPI
{
public:
    static constexpr int FrameCount = 2;
    static constexpr DXGI_FORMAT SceneColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

    DX12Context() = default;
    ~DX12Context() override;

    bool Init(Window& window) override;
    void Shutdown() override;

    void BeginFrame() override;
    void EndFrame() override;
    void OnResize(uint32_t width, uint32_t height) override;

    RendererBackend GetBackend() const override { return RendererBackend::DirectX12; }
    const char* GetBackendName() const override { return "DirectX 12"; }

    void WaitForGpu();

#ifdef _WIN32
    ID3D12Device* GetDevice() const { return m_Device.Get(); }
    ID3D12GraphicsCommandList* GetCommandList() const { return m_CommandList.Get(); }
    ID3D12CommandQueue* GetCommandQueue() const { return m_CommandQueue.Get(); }
    ID3D12DescriptorHeap* GetRtvHeap() const { return m_RtvHeap.Get(); }
    UINT GetFrameIndex() const { return m_FrameIndex; }
    UINT GetSceneSampleCount() const { return m_SceneSampleCount; }
    UINT GetSupportedSampleCount(UINT requested) const;
    void SetSceneSampleCount(UINT count);
    bool InitOffscreen(ID3D12Device* device);
    void ResizeOffscreen(UINT width, UINT height);
    bool SelectOffscreenView(UINT viewId,UINT width,UINT height,UINT frame);
    void BeginOffscreen(ID3D12GraphicsCommandList* commands, UINT frame, D3D12_CPU_DESCRIPTOR_HANDLE output);
    void BindMainRenderTarget();
    void BindSceneSkyTarget();
    void BindSceneRenderTargets(bool motion=false, bool giTargets=true);
    void ResolveSceneColor();
    // Resource the tone mapper samples after the resolve (resolved MSAA target or
    // the single sample colour target).
    ID3D12Resource* GetSceneColorOutput() const {
        return m_ResolvedSceneColor ? m_ResolvedSceneColor.Get() : m_SceneColor.Get();
    }
    ID3D12Resource* GetSceneMotion() const { return m_SceneMotion.Get(); }
    ID3D12Resource* GetSceneGeometry() const { return m_SceneGeometry.Get(); }
    ID3D12Resource* GetSceneAlbedo() const { return m_SceneAlbedo.Get(); }
    ID3D12Resource* GetSceneGIProbe() const { return m_SceneGIProbe.Get(); }
    ID3D12Resource* GetSceneGIResponse() const { return m_SceneGIResponse.Get(); }
    // Replaces the scene colour with a post-processed image (e.g. TAA history).
    // Source must be a render target of the same size and format.
    void CopyIntoSceneOutput(ID3D12Resource* source);
    void EndSceneComposite();
    bool EnableGpuTiming();
    double GetGpuMilliseconds() const { return m_GpuMilliseconds; }
    ID3D12DescriptorHeap* GetSceneColorSrvHeap() const { return m_SceneColorSrv.Get(); }
    void CaptureFrame(const RECT& area, const std::filesystem::path& path);
    uint32_t GetWidth() const { return m_Width; }
    uint32_t GetHeight() const { return m_Height; }
    ID3D12CommandAllocator* GetCommandAllocator(UINT frameIndex = 0) const { return m_CommandAllocators[frameIndex].Get(); }
#endif

private:
#ifdef _WIN32
    bool CreateDevice();
    bool CreateSwapchain(Window& window);
    bool CreateDepthBuffer();
    bool CreateCommandObjects();
    bool CreateFences();
    void MoveToNextFrame();

    ComPtr<ID3D12Device>              m_Device;
    ComPtr<ID3D12CommandQueue>        m_CommandQueue;
    ComPtr<IDXGISwapChain3>           m_Swapchain;
    ComPtr<ID3D12DescriptorHeap>      m_RtvHeap;
    ComPtr<ID3D12DescriptorHeap>      m_DsvHeap;
    ComPtr<ID3D12Resource>            m_RenderTargets[FrameCount];
    ComPtr<ID3D12Resource>            m_DepthBuffer;
    ComPtr<ID3D12Resource>            m_SceneColor;
    ComPtr<ID3D12Resource>            m_ResolvedSceneColor;
    ComPtr<ID3D12DescriptorHeap>      m_SceneColorSrv;
    ComPtr<ID3D12Resource>            m_SceneGeometry,m_SceneMotion,m_SceneAlbedo,m_SceneMaterial,m_SceneGIProbe,m_SceneGIResponse;
    D3D12_CPU_DESCRIPTOR_HANDLE       m_SceneMotionRtv{},m_SceneAlbedoRtv{},m_SceneMaterialRtv{},m_SceneGIProbeRtv{},m_SceneGIResponseRtv{};
    D3D12_CPU_DESCRIPTOR_HANDLE       m_SceneGeometryRtv{};
    D3D12_CPU_DESCRIPTOR_HANDLE       m_SceneColorRtv{};
    ComPtr<ID3D12CommandAllocator>    m_CommandAllocators[FrameCount];
    ComPtr<ID3D12GraphicsCommandList> m_CommandList;
    ComPtr<ID3D12Fence>               m_Fence;
    ComPtr<ID3D12QueryHeap>           m_TimestampHeap;
    ComPtr<ID3D12Resource>            m_TimestampReadback;

    struct OffscreenTargets {
        ComPtr<ID3D12DescriptorHeap> rtv,dsv,srv;
        ComPtr<ID3D12Resource> depth,color,resolved,geometry,motion,albedo,material,giProbe,giResponse;
        D3D12_CPU_DESCRIPTOR_HANDLE geometryRtv{},colorRtv{},motionRtv{},albedoRtv{},materialRtv{},giProbeRtv{},giResponseRtv{};
        UINT width=0,height=0,samples=0;
    };
    OffscreenTargets TakeOffscreenTargets();
    void RestoreOffscreenTargets(OffscreenTargets&& set);
    static constexpr UINT InvalidView=std::numeric_limits<UINT>::max();
    UINT m_activeOffscreenView=InvalidView,m_activeOffscreenSamples=0,m_lastOffscreenFrame=InvalidView;
    std::map<UINT,OffscreenTargets> m_offscreenViews;
    std::vector<OffscreenTargets> m_retiredOffscreen[FrameCount];
    D3D12_CPU_DESCRIPTOR_HANDLE m_ExternalOutput{};
    UINT   m_RtvDescriptorSize = 0;
    UINT   m_SceneSampleCount = 1;
    UINT   m_FrameIndex = 0;
    UINT64 m_FenceValues[FrameCount] = {};
    UINT64 m_NextFenceValue = 0;
    HANDLE m_FenceEvent = nullptr;
    UINT64 m_TimestampFrequency = 0;
    bool m_TimestampValid[FrameCount]{};
    double m_GpuMilliseconds = 0.0;

    uint32_t m_Width  = 0;
    uint32_t m_Height = 0;
#endif
};

} // namespace MyEngine
