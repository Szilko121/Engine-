#pragma once
#include "SzRHI/Device.h"
#include "SzEditor/ImGuiInclude.h"
#include "SzCore/FileUtil.h"

namespace sz::editor {
// Owns the Dear ImGui context (docking branch, win32 + dx12 backends). Multi-viewport (windows leaving the
// main window) is intentionally not enabled in F1: floating/docked windows live inside the main window.
class ImGuiLayer {
public:
    void Init(HWND hwnd, rhi::Device& device, DXGI_FORMAT rtvFormat);
    void Shutdown();
    void NewFrame();
    void RenderDrawData(ID3D12GraphicsCommandList* cmd);     // call after ImGui::Render()
    bool HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    bool SaveIni(const fs::path& file);
    bool LoadIni(const fs::path& file);                      // call only between frames (before NewFrame)
    float DpiScale() const { return m_dpi; }
private:
    rhi::Device* m_device = nullptr;
    rhi::DescriptorHandle m_fontSrv;
    float m_dpi = 1.0f;
    bool m_initialized = false;
};
} // namespace sz::editor
