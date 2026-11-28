/**
 * @file Editor.cpp
 * @brief Unreal-style editor UI with proper docking layout
 */

#include "Editor/Editor.hpp"
#include "Editor/MaterialRegistry.hpp"
#include "Editor/MaterialInspector.hpp"
#include "Editor/AssetBrowser.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>
#include <GLFW/glfw3.h>

#include <iostream>
#include <cstring>

namespace MyEngine
{

Editor::Editor(Window& window, VulkanContext& vulkan)
    : m_Window(window)
    , m_Vulkan(vulkan)
{
    m_ImGuiLayer = std::make_unique<ImGuiLayer>(window, vulkan);

    m_SceneObjects = {
        { "Directional Light", true, -1 },
        { "Sky Atmosphere",    true, -1 },
        { "Floor",             true, -1 },
        { "Cube",              true, -1 },
        { "Camera",            true, -1 },
    };

    // Load all materials from disk
    MaterialRegistry::Get().Refresh("assets");

    std::cout << "[Editor] Initialized – Material system ready." << std::endl;
}

void Editor::OnUpdate(float deltaTime)
{
    ProcessInput(deltaTime);
    m_Camera.Update(deltaTime);

    auto extent = m_Vulkan.GetSwapchainExtent();
    if (extent.width > 0 && extent.height > 0)
        m_Camera.SetAspectRatio(static_cast<float>(extent.width) / static_cast<float>(extent.height));
}

void Editor::ProcessInput(float /*deltaTime*/)
{
    GLFWwindow* win = m_Window.GetNativeHandle();

    bool rightDown = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    m_Camera.SetRightMouseDown(rightDown);

    if (rightDown)
    {
        glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

        double xpos, ypos;
        glfwGetCursorPos(win, &xpos, &ypos);

        if (m_FirstMouse)
        {
            m_LastMouseX = static_cast<float>(xpos);
            m_LastMouseY = static_cast<float>(ypos);
            m_FirstMouse = false;
        }

        float xoffset = static_cast<float>(xpos) - m_LastMouseX;
        float yoffset = m_LastMouseY - static_cast<float>(ypos);

        m_LastMouseX = static_cast<float>(xpos);
        m_LastMouseY = static_cast<float>(ypos);

        m_Camera.OnMouseMove(xoffset, yoffset);
    }
    else
    {
        glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        m_FirstMouse = true;
    }

    m_Camera.SetMoveForward (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS);
    m_Camera.SetMoveBackward(glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS);
    m_Camera.SetMoveLeft    (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS);
    m_Camera.SetMoveRight   (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS);
    m_Camera.SetMoveUp      (glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS);
    m_Camera.SetMoveDown    (glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS);
}

void Editor::OnImGuiRender()
{
    m_ImGuiLayer->Begin();

    // ---- Default docking layout (only once) ----
    static bool dockspaceInitialized = false;
    ImGuiID dockspace_id = ImGui::GetID("MyEngineDockSpace");

    if (!dockspaceInitialized)
    {
        dockspaceInitialized = true;

        ImGui::DockBuilderRemoveNode(dockspace_id);
        ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->Size);

        ImGuiID dock_main_id = dockspace_id;
        ImGuiID dock_id_left     = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Left,  0.17f, nullptr, &dock_main_id);
        ImGuiID dock_id_right    = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.26f, nullptr, &dock_main_id);
        ImGuiID dock_id_bottom   = ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down,  0.28f, nullptr, &dock_main_id);
        // Split right panel: top = Details, bottom = Material Inspector
        ImGuiID dock_id_right_bottom = ImGui::DockBuilderSplitNode(dock_id_right, ImGuiDir_Down, 0.55f, nullptr, &dock_id_right);

        ImGui::DockBuilderDockWindow("Outliner",           dock_id_left);
        ImGui::DockBuilderDockWindow("Details",            dock_id_right);
        ImGui::DockBuilderDockWindow("Material Inspector", dock_id_right_bottom);
        ImGui::DockBuilderDockWindow("Asset Browser",      dock_id_bottom);
        ImGui::DockBuilderDockWindow("Viewport",           dock_main_id);

        ImGui::DockBuilderFinish(dockspace_id);
    }

    // Create the dockspace
    ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode);

    DrawMenuBar();
    DrawViewport();
    DrawOutliner();
    DrawDetails();
    DrawMaterialInspectorPanel();
    m_AssetBrowser.OnImGuiRender(m_MaterialInspector);

    if (m_ShowStats)
        DrawStatsOverlay();

    if (m_ShowDemoWindow)
        ImGui::ShowDemoWindow(&m_ShowDemoWindow);

    m_ImGuiLayer->End();
}

void Editor::Render(VkCommandBuffer cmd)
{
    m_ImGuiLayer->Render(cmd);
}

// -----------------------------------------------------------------------------
// Menu Bar
// -----------------------------------------------------------------------------
void Editor::DrawMenuBar()
{
    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItem("New Level", "Ctrl+N")) {}
            if (ImGui::MenuItem("Open Level...", "Ctrl+O")) {}
            if (ImGui::MenuItem("Save", "Ctrl+S")) {}
            ImGui::Separator();
            if (ImGui::MenuItem("Exit", "Alt+F4"))
                glfwSetWindowShouldClose(m_Window.GetNativeHandle(), true);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit"))
        {
            if (ImGui::MenuItem("Undo", "Ctrl+Z")) {}
            if (ImGui::MenuItem("Redo", "Ctrl+Y")) {}
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window"))
        {
            ImGui::MenuItem("Stats Overlay", nullptr, &m_ShowStats);
            ImGui::MenuItem("ImGui Demo", nullptr, &m_ShowDemoWindow);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help"))
        {
            if (ImGui::MenuItem("About MyEngine")) {}
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }
}

// -----------------------------------------------------------------------------
// Viewport
// -----------------------------------------------------------------------------
void Editor::DrawViewport()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::Begin("Viewport");

    m_ViewportFocused = ImGui::IsWindowFocused();
    m_ViewportHovered = ImGui::IsWindowHovered();
    m_ViewportSize = ImGui::GetContentRegionAvail();

    // Background info
    ImGui::SetCursorPos(ImVec2(12, 12));
    ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.75f, 1.0f), "Viewport  %.0f x %.0f", m_ViewportSize.x, m_ViewportSize.y);
    
    ImGui::SetCursorPos(ImVec2(12, 32));
    ImGui::TextDisabled("Right Mouse + WASD to fly around");

    auto pos = m_Camera.GetPosition();
    ImGui::SetCursorPos(ImVec2(12, 52));
    ImGui::Text("Camera: %.1f, %.1f, %.1f", pos.x, pos.y, pos.z);

    ImGui::End();
    ImGui::PopStyleVar();
}

// -----------------------------------------------------------------------------
// Outliner
// -----------------------------------------------------------------------------
void Editor::DrawOutliner()
{
    ImGui::Begin("Outliner");

    for (int i = 0; i < static_cast<int>(m_SceneObjects.size()); ++i)
    {
        auto& obj = m_SceneObjects[i];

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (m_SelectedObject == i)
            flags |= ImGuiTreeNodeFlags_Selected;

        bool opened = ImGui::TreeNodeEx((void*)(intptr_t)i, flags, "%s", obj.Name.c_str());
        
        if (ImGui::IsItemClicked())
            m_SelectedObject = i;

        // Visibility checkbox
        float checkboxWidth = 20.0f;
        ImGui::SameLine(ImGui::GetWindowWidth() - checkboxWidth - 12.0f);
        ImGui::PushID(i);
        ImGui::Checkbox("##vis", &obj.Visible);
        ImGui::PopID();
    }

    ImGui::End();
}

// -----------------------------------------------------------------------------
// Details
// -----------------------------------------------------------------------------
void Editor::DrawDetails()
{
    ImGui::Begin("Details");

    if (m_SelectedObject >= 0 && m_SelectedObject < static_cast<int>(m_SceneObjects.size()))
    {
        auto& obj = m_SceneObjects[m_SelectedObject];

        ImGui::TextUnformatted("Name");
        char nameBuf[128];
        std::strncpy(nameBuf, obj.Name.c_str(), sizeof(nameBuf) - 1);
        nameBuf[sizeof(nameBuf) - 1] = '\0';
        if (ImGui::InputText("##Name", nameBuf, sizeof(nameBuf)))
            obj.Name = nameBuf;

        ImGui::Separator();
        ImGui::Checkbox("Visible", &obj.Visible);

        ImGui::Separator();
        ImGui::TextUnformatted("Transform");
        static float location[3] = { 0.0f, 0.0f, 0.0f };
        static float rotation[3] = { 0.0f, 0.0f, 0.0f };
        static float scale[3]    = { 1.0f, 1.0f, 1.0f };

        ImGui::DragFloat3("Location", location, 0.1f);
        ImGui::DragFloat3("Rotation", rotation, 0.5f);
        ImGui::DragFloat3("Scale",    scale,    0.01f);

        // ---- Material slot ------------------------------------------------
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f,0.75f,1.0f,1.0f));
        ImGui::TextUnformatted("Material");
        ImGui::PopStyleColor();

        ImGui::Spacing();

        // Show current material name or placeholder
        std::string matLabel = "None (drag a material here)";
        ImVec4 btnCol{0.16f,0.16f,0.19f,1.0f};
        if (obj.MaterialId >= 0)
        {
            if (auto* e = MaterialRegistry::Get().EntryAt(obj.MaterialId))
            {
                matLabel = e->Asset.Name;
                btnCol = ImVec4(e->Asset.Color.x*0.5f,
                                e->Asset.Color.y*0.5f,
                                e->Asset.Color.z*0.5f, 1.0f);
            }
        }

        ImGui::PushStyleColor(ImGuiCol_Button,        btnCol);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(btnCol.x+0.08f,btnCol.y+0.08f,btnCol.z+0.08f,1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(btnCol.x+0.14f,btnCol.y+0.14f,btnCol.z+0.14f,1.0f));

        float bw = ImGui::GetContentRegionAvail().x - 30.0f;
        if (ImGui::Button(matLabel.c_str(), ImVec2(bw, 28.0f)))
        {
            // Click → open in inspector
            if (obj.MaterialId >= 0)
                m_MaterialInspector.Open(obj.MaterialId);
        }
        ImGui::PopStyleColor(3);

        // ── Drag & Drop target ──────────────────────────────────────────────
        if (ImGui::BeginDragDropTarget())
        {
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload("MATERIAL_ID"))
            {
                int droppedId = *static_cast<const int*>(payload->Data);
                obj.MaterialId = droppedId;
                m_MaterialInspector.Open(droppedId);
            }
            ImGui::EndDragDropTarget();
        }

        // X button to clear
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.35f,0.14f,0.14f,1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f,0.20f,0.20f,1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.70f,0.10f,0.10f,1.0f));
        if (ImGui::Button("X##ClearMat", ImVec2(24, 28)))
            obj.MaterialId = -1;
        ImGui::PopStyleColor(3);

        // Tooltip
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Clear material assignment");
    }
    else
    {
        ImGui::TextDisabled("No object selected");
    }

    ImGui::End();
}

// -----------------------------------------------------------------------------
// Material Inspector Panel (docked)
// -----------------------------------------------------------------------------
void Editor::DrawMaterialInspectorPanel()
{
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.11f,0.11f,0.14f,1.0f));
    ImGui::Begin("Material Inspector");
    m_MaterialInspector.OnImGuiRender();
    ImGui::End();
    ImGui::PopStyleColor();
}


// -----------------------------------------------------------------------------
// Stats Overlay
// -----------------------------------------------------------------------------
void Editor::DrawStatsOverlay()
{
    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoDocking;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImVec2 workPos = viewport->WorkPos;
    ImGui::SetNextWindowPos(ImVec2(workPos.x + 12.0f, workPos.y + 40.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);

    if (ImGui::Begin("##StatsOverlay", &m_ShowStats, flags))
    {
        ImGui::Text("MyEngine - Phase 3");
        ImGui::Separator();
        ImGui::Text("FPS:  %.1f", ImGui::GetIO().Framerate);
        ImGui::Text("Frame: %.2f ms", 1000.0f / ImGui::GetIO().Framerate);
        ImGui::Text("Size: %ux%u", m_Vulkan.GetSwapchainExtent().width, m_Vulkan.GetSwapchainExtent().height);

        auto pos = m_Camera.GetPosition();
        ImGui::Text("Cam: %.1f  %.1f  %.1f", pos.x, pos.y, pos.z);
    }
    ImGui::End();
}

} // namespace MyEngine
