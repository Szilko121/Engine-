#include "Editor/ImGuiLayerDX12.hpp"

#include <imgui_impl_glfw.h>
#include <imgui_impl_dx12.h>

#include <iostream>
#include <filesystem>
#include <cstdlib>
#include <stdexcept>

namespace MyEngine
{
namespace {
void ApplyStyle(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    ImVec4* c = s.Colors;
    auto rgb = [](int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    c[ImGuiCol_Text] = rgb(214, 214, 217);         c[ImGuiCol_TextDisabled] = rgb(120, 120, 126);
    c[ImGuiCol_WindowBg] = rgb(40, 40, 43);        c[ImGuiCol_ChildBg] = rgb(36, 36, 39);       c[ImGuiCol_PopupBg] = rgb(46, 46, 50);
    c[ImGuiCol_Border] = rgb(24, 24, 26);          c[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = rgb(30, 30, 33);         c[ImGuiCol_FrameBgHovered] = rgb(52, 52, 57); c[ImGuiCol_FrameBgActive] = rgb(60, 60, 66);
    c[ImGuiCol_TitleBg] = rgb(30, 30, 33);         c[ImGuiCol_TitleBgActive] = rgb(30, 30, 33);  c[ImGuiCol_TitleBgCollapsed] = rgb(30, 30, 33);
    c[ImGuiCol_MenuBarBg] = rgb(32, 32, 35);
    c[ImGuiCol_ScrollbarBg] = rgb(32, 32, 35);     c[ImGuiCol_ScrollbarGrab] = rgb(70, 70, 76);  c[ImGuiCol_ScrollbarGrabHovered] = rgb(90, 90, 98); c[ImGuiCol_ScrollbarGrabActive] = rgb(110, 110, 120);
    c[ImGuiCol_CheckMark] = rgb(90, 160, 235);     c[ImGuiCol_SliderGrab] = rgb(90, 140, 210);   c[ImGuiCol_SliderGrabActive] = rgb(110, 160, 230);
    c[ImGuiCol_Button] = rgb(62, 62, 68);          c[ImGuiCol_ButtonHovered] = rgb(78, 78, 86);  c[ImGuiCol_ButtonActive] = rgb(52, 98, 160);
    c[ImGuiCol_Header] = rgb(52, 52, 58);          c[ImGuiCol_HeaderHovered] = rgb(64, 64, 72);  c[ImGuiCol_HeaderActive] = rgb(46, 90, 150);
    c[ImGuiCol_Separator] = rgb(24, 24, 26);       c[ImGuiCol_SeparatorHovered] = rgb(90, 140, 210); c[ImGuiCol_SeparatorActive] = rgb(90, 140, 210);
    c[ImGuiCol_ResizeGrip] = rgb(70, 70, 76);      c[ImGuiCol_ResizeGripHovered] = rgb(90, 140, 210); c[ImGuiCol_ResizeGripActive] = rgb(110, 160, 230);
    c[ImGuiCol_Tab] = rgb(34, 34, 37);             c[ImGuiCol_TabHovered] = rgb(64, 64, 72);     c[ImGuiCol_TabSelected] = rgb(52, 52, 58);
    c[ImGuiCol_TabDimmed] = rgb(30, 30, 33);       c[ImGuiCol_TabDimmedSelected] = rgb(40, 40, 44);
    c[ImGuiCol_DockingPreview] = rgb(70, 120, 200, 0.45f); c[ImGuiCol_DockingEmptyBg] = rgb(24, 24, 26);
    c[ImGuiCol_TableHeaderBg] = rgb(34, 34, 37);   c[ImGuiCol_TableBorderStrong] = rgb(24, 24, 26); c[ImGuiCol_TableBorderLight] = rgb(30, 30, 33);
    c[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0);      c[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 0.03f);
    c[ImGuiCol_TextSelectedBg] = rgb(60, 110, 190, 0.5f); c[ImGuiCol_DragDropTarget] = rgb(240, 190, 60);
    c[ImGuiCol_NavCursor] = rgb(90, 140, 210);  c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.5f);
    s.WindowRounding = 0; s.ChildRounding = 0; s.FrameRounding = 2; s.PopupRounding = 3; s.TabRounding = 2; s.ScrollbarRounding = 2; s.GrabRounding = 2;
    s.WindowBorderSize = 1; s.FrameBorderSize = 0; s.PopupBorderSize = 1; s.TabBarBorderSize = 1;
    s.WindowPadding = ImVec2(6, 6); s.FramePadding = ImVec2(6, 3); s.ItemSpacing = ImVec2(6, 4); s.IndentSpacing = 14; s.ScrollbarSize = 12;
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.ScaleAllSizes(scale);
}
}

ImGuiLayerDX12::ImGuiLayerDX12(Window& window, DX12Context& dx12)
    : m_Window(window)
    , m_DX12(dx12)
{
    Init();
}

ImGuiLayerDX12::~ImGuiLayerDX12()
{
    Shutdown();
}

void ImGuiLayerDX12::Init()
{
    // Create a descriptor heap for ImGui (fonts + textures)
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = 64;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

    if (FAILED(m_DX12.GetDevice()->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_SrvHeap))))
    {
        throw std::runtime_error("Failed to create ImGui SRV descriptor heap");
    }

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // The previous layout predates the editor shell and has different dock ratios.
    io.IniFilename = "SzEngineNext-Editor.ini";
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // Viewports can be enabled later if needed
    // io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    io.ConfigWindowsMoveFromTitleBarOnly = true;
    float dpi = 1;
    glfwGetWindowContentScale(m_Window.GetNativeHandle(), &dpi, nullptr);
    ApplyStyle(dpi);
    static const ImWchar ranges[] = {0x20, 0x17F, 0};
    if (const char* windows = std::getenv("WINDIR")) {
        const auto font = std::string(windows) + "/Fonts/segoeui.ttf";
        if (std::filesystem::is_regular_file(font))
            io.Fonts->AddFontFromFileTTF(font.c_str(), 15 * dpi, nullptr, ranges);
    }
    // Platform + Renderer backends
    ImGui_ImplGlfw_InitForOther(m_Window.GetNativeHandle(), true);

    ImGui_ImplDX12_InitInfo initInfo = {};
    initInfo.Device = m_DX12.GetDevice();
    initInfo.CommandQueue = m_DX12.GetCommandQueue();
    initInfo.NumFramesInFlight = 2;
    initInfo.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    initInfo.DSVFormat = DXGI_FORMAT_UNKNOWN;
    initInfo.SrvDescriptorHeap = m_SrvHeap.Get();

    // Modern callback-based descriptor allocation
    initInfo.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* out_cpu, D3D12_GPU_DESCRIPTOR_HANDLE* out_gpu)
    {
        // Simple linear allocator for now (single font texture is enough at start)
        static UINT offset = 0;
        UINT handleSize = info->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_CPU_DESCRIPTOR_HANDLE cpu = info->SrvDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_GPU_DESCRIPTOR_HANDLE gpu = info->SrvDescriptorHeap->GetGPUDescriptorHandleForHeapStart();

        cpu.ptr += offset * handleSize;
        gpu.ptr += offset * handleSize;
        offset++;

        *out_cpu = cpu;
        *out_gpu = gpu;
    };

    initInfo.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE)
    {
        // no-op for linear allocator
    };

    if (!ImGui_ImplDX12_Init(&initInfo))
    {
        throw std::runtime_error("Failed to initialize ImGui DX12 backend");
    }

    m_Initialized = true;
    std::cout << "[ImGui] DX12 backend initialized" << std::endl;
}

void ImGuiLayerDX12::Shutdown()
{
    if (!m_Initialized) return;

    ImGui_ImplDX12_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    m_SrvHeap.Reset();
    m_Initialized = false;

    std::cout << "[ImGui] Shutdown" << std::endl;
}

void ImGuiLayerDX12::Begin()
{
    ImGui_ImplDX12_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void ImGuiLayerDX12::End()
{
    ImGui::Render();
}

void ImGuiLayerDX12::Render(ID3D12GraphicsCommandList* cmdList)
{
    // Bind the descriptor heap
    ID3D12DescriptorHeap* heaps[] = { m_SrvHeap.Get() };
    cmdList->SetDescriptorHeaps(1, heaps);

    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), cmdList);
}

} // namespace MyEngine
