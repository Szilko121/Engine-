/**
 * @file ImGuiLayer.hpp
 * @brief Dear ImGui + Vulkan + GLFW integration layer
 */

#pragma once

#include "Renderer/VulkanContext.hpp"
#include "Core/Window.hpp"

#include <imgui.h>

namespace MyEngine
{

class ImGuiLayer
{
public:
    ImGuiLayer(Window& window, VulkanContext& vulkan);
    ~ImGuiLayer();

    void Begin();
    void End();

    // Call after BeginFrame of Vulkan, before EndFrame
    void Render(VkCommandBuffer commandBuffer);

private:
    void InitImGui();
    void ShutdownImGui();

    Window&        m_Window;
    VulkanContext& m_Vulkan;

    VkDescriptorPool m_DescriptorPool = VK_NULL_HANDLE;
};

} // namespace MyEngine
