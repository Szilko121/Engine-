#include "SzEditor/ImGuiLayer.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx12.h"
#include "SzCore/FileUtil.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace sz::editor {
namespace {
void ApplyStyle(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    ImVec4* c = s.Colors;
    auto rgb = [](int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    c[ImGuiCol_Text] = rgb(224, 230, 240);         c[ImGuiCol_TextDisabled] = rgb(119, 132, 151);
    c[ImGuiCol_WindowBg] = rgb(18, 21, 27);        c[ImGuiCol_ChildBg] = rgb(15, 18, 24);       c[ImGuiCol_PopupBg] = rgb(25, 30, 39);
    c[ImGuiCol_Border] = rgb(8, 12, 18);           c[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = rgb(29, 35, 45);         c[ImGuiCol_FrameBgHovered] = rgb(42, 54, 69); c[ImGuiCol_FrameBgActive] = rgb(48, 69, 93);
    c[ImGuiCol_TitleBg] = rgb(15, 18, 24);         c[ImGuiCol_TitleBgActive] = rgb(20, 26, 35);  c[ImGuiCol_TitleBgCollapsed] = rgb(15, 18, 24);
    c[ImGuiCol_MenuBarBg] = rgb(14, 17, 23);
    c[ImGuiCol_ScrollbarBg] = rgb(17, 21, 28);     c[ImGuiCol_ScrollbarGrab] = rgb(47, 58, 74); c[ImGuiCol_ScrollbarGrabHovered] = rgb(63, 80, 101); c[ImGuiCol_ScrollbarGrabActive] = rgb(77, 111, 151);
    c[ImGuiCol_CheckMark] = rgb(82, 170, 239);     c[ImGuiCol_SliderGrab] = rgb(56, 142, 216);   c[ImGuiCol_SliderGrabActive] = rgb(95, 183, 255);
    c[ImGuiCol_Button] = rgb(29, 42, 57);          c[ImGuiCol_ButtonHovered] = rgb(40, 62, 85);  c[ImGuiCol_ButtonActive] = rgb(37, 102, 162);
    c[ImGuiCol_Header] = rgb(26, 41, 58);          c[ImGuiCol_HeaderHovered] = rgb(37, 58, 80); c[ImGuiCol_HeaderActive] = rgb(31, 88, 143);
    c[ImGuiCol_Separator] = rgb(11, 15, 21);       c[ImGuiCol_SeparatorHovered] = rgb(59, 132, 197); c[ImGuiCol_SeparatorActive] = rgb(72, 155, 224);
    c[ImGuiCol_ResizeGrip] = rgb(40, 59, 78);      c[ImGuiCol_ResizeGripHovered] = rgb(62, 129, 189); c[ImGuiCol_ResizeGripActive] = rgb(91, 170, 236);
    c[ImGuiCol_Tab] = rgb(19, 25, 33);             c[ImGuiCol_TabHovered] = rgb(38, 57, 77);     c[ImGuiCol_TabSelected] = rgb(29, 44, 61);
    c[ImGuiCol_TabDimmed] = rgb(16, 20, 27);       c[ImGuiCol_TabDimmedSelected] = rgb(23, 31, 42);
    c[ImGuiCol_DockingPreview] = rgb(54, 132, 201, 0.42f); c[ImGuiCol_DockingEmptyBg] = rgb(11, 14, 19);
    c[ImGuiCol_TableHeaderBg] = rgb(22, 28, 37);   c[ImGuiCol_TableBorderStrong] = rgb(12, 16, 23); c[ImGuiCol_TableBorderLight] = rgb(22, 28, 37);
    c[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0);      c[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 0.03f);
    c[ImGuiCol_TextSelectedBg] = rgb(60, 110, 190, 0.5f); c[ImGuiCol_DragDropTarget] = rgb(240, 190, 60);
    c[ImGuiCol_NavHighlight] = rgb(90, 140, 210);  c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.5f);
    s.WindowRounding = 0; s.ChildRounding = 0; s.FrameRounding = 2; s.PopupRounding = 3; s.TabRounding = 2; s.ScrollbarRounding = 2; s.GrabRounding = 2;
    s.WindowBorderSize = 1; s.FrameBorderSize = 0; s.PopupBorderSize = 1; s.TabBarBorderSize = 1;
    s.WindowPadding = ImVec2(6, 6); s.FramePadding = ImVec2(6, 3); s.ItemSpacing = ImVec2(6, 4); s.IndentSpacing = 14; s.ScrollbarSize = 12;
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.ScaleAllSizes(scale);
}
}

void ImGuiLayer::Init(HWND hwnd, rhi::Device& dev, DXGI_FORMAT rtvFormat) {
    m_device = &dev;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = nullptr; io.LogFilename = nullptr;           // layouts are managed explicitly (Window > Layouts)
    m_dpi = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);
    ApplyStyle(m_dpi);

    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0100, 0x017F, 0};      // Latin-1 + Latin Extended-A (Hungarian ő, ű)
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    fs::path font = fs::path(win) / "Fonts" / "segoeui.ttf";
    std::error_code ec;
    if (fs::exists(font, ec)) io.Fonts->AddFontFromFileTTF(PathToUtf8(font).c_str(), 15.0f * m_dpi, nullptr, ranges);
    else io.Fonts->AddFontDefault();

    ImGui_ImplWin32_Init(hwnd);
    m_fontSrv = dev.Srv().Allocate();
    ImGui_ImplDX12_Init(dev.Get(), (int)rhi::kFramesInFlight, rtvFormat, dev.Srv().Heap(), m_fontSrv.cpu, m_fontSrv.gpu);
    m_initialized = true;
}

void ImGuiLayer::Shutdown() {
    if (!m_initialized) return;
    m_device->WaitIdle();
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    m_device->Srv().Free(m_fontSrv);
    m_initialized = false;
}

void ImGuiLayer::NewFrame() { ImGui_ImplDX12_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame(); }
void ImGuiLayer::RenderDrawData(ID3D12GraphicsCommandList* cmd) { ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), cmd); }
bool ImGuiLayer::HandleMessage(HWND h, UINT m, WPARAM w, LPARAM l) { return ImGui_ImplWin32_WndProcHandler(h, m, w, l) != 0; }

bool ImGuiLayer::SaveIni(const fs::path& file) {
    size_t n = 0; const char* data = ImGui::SaveIniSettingsToMemory(&n);
    return WriteTextFileAtomic(file, std::string_view(data, n)).ok();
}
bool ImGuiLayer::LoadIni(const fs::path& file) {
    auto t = ReadTextFile(file);
    if (!t) return false;
    ImGui::LoadIniSettingsFromMemory(t.value().c_str(), t.value().size());
    return true;
}
} // namespace sz::editor
