#pragma once

#include "Core/Window.hpp"
#include "Renderer/DX12/DX12Context.hpp"

#include <imgui.h>

#ifdef _WIN32
#include <wrl.h>
#include <d3d12.h>
using Microsoft::WRL::ComPtr;
#endif

namespace MyEngine
{

class ImGuiLayerDX12
{
public:
    ImGuiLayerDX12(Window& window, DX12Context& dx12);
    ~ImGuiLayerDX12();

    void Begin();
    void End();
    void Render(ID3D12GraphicsCommandList* cmdList);

private:
    void Init();
    void Shutdown();

    Window&      m_Window;
    DX12Context& m_DX12;

    ComPtr<ID3D12DescriptorHeap> m_SrvHeap;
    bool m_Initialized = false;
};

} // namespace MyEngine
