/**
 * @file Editor.hpp
 * @brief High-level Editor – Unreal-style panels + camera integration
 */

#pragma once

#include "Editor/ImGuiLayer.hpp"
#include "Editor/MaterialInspector.hpp"
#include "Editor/AssetBrowser.hpp"
#include "Renderer/VulkanContext.hpp"
#include "Core/Window.hpp"
#include "Camera/Camera.hpp"

#include <memory>
#include <string>
#include <vector>

namespace MyEngine
{

struct EditorObject
{
    std::string Name;
    bool        Visible = true;
    int         MaterialId = -1;   ///< index into MaterialRegistry
};

class Editor
{
public:
    Editor(Window& window, VulkanContext& vulkan);
    ~Editor() = default;

    void OnUpdate(float deltaTime);
    void OnImGuiRender();
    void Render(VkCommandBuffer cmd);

    Camera& GetCamera() { return m_Camera; }

private:
    void DrawMenuBar();
    void DrawViewport();
    void DrawOutliner();
    void DrawDetails();
    void DrawMaterialInspectorPanel();
    void DrawStatsOverlay();
    void ProcessInput(float deltaTime);

private:
    Window&        m_Window;
    VulkanContext& m_Vulkan;
    std::unique_ptr<ImGuiLayer> m_ImGuiLayer;

    Camera m_Camera;

    std::vector<EditorObject> m_SceneObjects;
    int  m_SelectedObject = -1;
    bool m_ShowDemoWindow = false;
    bool m_ShowStats      = true;

    // Material system
    AssetBrowser      m_AssetBrowser;
    MaterialInspector m_MaterialInspector;

    ImVec2 m_ViewportSize{0, 0};
    bool   m_ViewportFocused = false;
    bool   m_ViewportHovered = false;

    // Mouse state for camera
    bool  m_FirstMouse = true;
    float m_LastMouseX = 0.0f;
    float m_LastMouseY = 0.0f;
};

} // namespace MyEngine
