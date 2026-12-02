#include "SzRHI/SwapChain.h"

namespace sz::rhi {
SwapChain::SwapChain(Device& dev, HWND hwnd, UINT w, UINT h) : m_dev(dev), m_w(w ? w : 1), m_h(h ? h : 1) {
    m_tearing = dev.Info().allowTearing;
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = m_w; d.Height = m_h; d.Format = kFormat; d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = kBufferCount;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Scaling = DXGI_SCALING_STRETCH; d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    d.Flags = m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    ComPtr<IDXGISwapChain1> sc1;
    SZ_HR(dev.Factory()->CreateSwapChainForHwnd(dev.Queue(), hwnd, &d, nullptr, nullptr, &sc1));
    SZ_HR(dev.Factory()->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER));
    SZ_HR(sc1.As(&m_swap));
    CreateBuffers();
}
SwapChain::~SwapChain() { try { m_dev.WaitIdle(); } catch (...) {} ReleaseBuffers(); }

void SwapChain::CreateBuffers() {
    for (UINT i = 0; i < kBufferCount; ++i) {
        SZ_HR(m_swap->GetBuffer(i, IID_PPV_ARGS(&m_buffers[i])));
        m_buffers[i]->SetName(L"SzBackBuffer");
        m_rtvs[i] = m_dev.Rtv().Allocate();
        m_dev.Get()->CreateRenderTargetView(m_buffers[i].Get(), nullptr, m_rtvs[i].cpu);
        m_states[i] = D3D12_RESOURCE_STATE_PRESENT;
    }
}
void SwapChain::ReleaseBuffers() {
    for (UINT i = 0; i < kBufferCount; ++i) { m_buffers[i].Reset(); m_dev.Rtv().Free(m_rtvs[i]); m_rtvs[i] = {}; }
}

void SwapChain::Resize(UINT w, UINT h) {
    w = w ? w : 1; h = h ? h : 1;
    if (w == m_w && h == m_h) return;
    m_dev.WaitIdle();
    ReleaseBuffers();
    SZ_HR(m_swap->ResizeBuffers(kBufferCount, w, h, DXGI_FORMAT_UNKNOWN, m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0));
    m_w = w; m_h = h;
    CreateBuffers();
}

void SwapChain::Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES newState) {
    UINT i = m_swap->GetCurrentBackBufferIndex();
    if (m_states[i] == newState) return;
    D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {m_buffers[i].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, m_states[i], newState};
    cmd->ResourceBarrier(1, &b); m_states[i] = newState;
}
void SwapChain::Transition(ID3D12GraphicsCommandList* cmd, ResourceState newState) {
    Transition(cmd, ToD3D12State(newState));
}

void SwapChain::Present(bool vsync) {
    UINT flags = (!vsync && m_tearing) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    HRESULT hr = m_swap->Present(vsync ? 1 : 0, flags);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) { m_dev.CheckDeviceRemoved(); throw DeviceRemovedError("Present reported device removed"); }
    SZ_HR(hr);
}
} // namespace sz::rhi
