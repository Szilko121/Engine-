#pragma once
#include "SzRHI/Device.h"

namespace sz::rhi {
class SwapChain {
public:
    static constexpr UINT kBufferCount = 3;
    SwapChain(Device& device, HWND hwnd, UINT width, UINT height);   // throws RhiError
    ~SwapChain();
    SwapChain(const SwapChain&) = delete; SwapChain& operator=(const SwapChain&) = delete;

    void Resize(UINT width, UINT height);          // waits for the GPU
    ID3D12Resource* BackBuffer() const { return m_buffers[m_swap->GetCurrentBackBufferIndex()].Get(); }
    D3D12_CPU_DESCRIPTOR_HANDLE BackBufferRtv() const { return m_rtvs[m_swap->GetCurrentBackBufferIndex()].cpu; }
    void Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES newState);   // tracks the state of the current back buffer
    void Transition(ID3D12GraphicsCommandList* cmd, ResourceState newState);
    void TransitionToRenderTarget(ID3D12GraphicsCommandList* cmd) { Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET); }
    void TransitionToPresent(ID3D12GraphicsCommandList* cmd) { Transition(cmd, D3D12_RESOURCE_STATE_PRESENT); }
    void Present(bool vsync);
    DXGI_FORMAT Format() const { return kFormat; }
    UINT Width() const { return m_w; }
    UINT Height() const { return m_h; }
    static constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
private:
    void CreateBuffers();
    void ReleaseBuffers();
    Device& m_dev;
    ComPtr<IDXGISwapChain3> m_swap;
    ComPtr<ID3D12Resource> m_buffers[kBufferCount];
    DescriptorHandle m_rtvs[kBufferCount];
    D3D12_RESOURCE_STATES m_states[kBufferCount];
    UINT m_w = 0, m_h = 0;
    bool m_tearing = false;
};
} // namespace sz::rhi
