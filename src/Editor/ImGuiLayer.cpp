/**
 * @file ImGuiLayer.cpp
 * @brief ImGui + Vulkan backend (compatible with recent docking branch)
 */

#include "Editor/ImGuiLayer.hpp"

#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <stdexcept>
#include <iostream>
#include <array>

namespace MyEngine
{

static void CheckVkResult(VkResult err)
{
    if (err == 0) return;
    std::cerr << "[ImGui Vulkan] Error: VkResult = " << err << std::endl;
    if (err < 0) throw std::runtime_error("Vulkan error in ImGui");
}

ImGuiLayer::ImGuiLayer(Window& window, VulkanContext& vulkan)
    : m_Window(window)
    , m_Vulkan(vulkan)
{
    InitImGui();
}

ImGuiLayer::~ImGuiLayer()
{
    ShutdownImGui();
}

void ImGuiLayer::InitImGui()
{
    // Descriptor pool
    VkDescriptorPoolSize poolSizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 }
    };

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets       = 1000;
    poolInfo.poolSizeCount = static_cast<uint32_t>(std::size(poolSizes));
    poolInfo.pPoolSizes    = poolSizes;

    if (vkCreateDescriptorPool(m_Vulkan.GetDevice(), &poolInfo, nullptr, &m_DescriptorPool) != VK_SUCCESS)
        throw std::runtime_error("Failed to create ImGui descriptor pool");

    // ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    // Dark theme
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        style.WindowRounding = 0.0f;
        style.Colors[ImGuiCol_WindowBg].w = 1.0f;
    }

    style.Colors[ImGuiCol_WindowBg]      = ImVec4(0.11f, 0.11f, 0.12f, 1.00f);
    style.Colors[ImGuiCol_Header]        = ImVec4(0.20f, 0.20f, 0.22f, 1.00f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.28f, 0.28f, 0.30f, 1.00f);
    style.Colors[ImGuiCol_HeaderActive]  = ImVec4(0.24f, 0.24f, 0.26f, 1.00f);
    style.Colors[ImGuiCol_Button]        = ImVec4(0.20f, 0.20f, 0.22f, 1.00f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.28f, 0.28f, 0.30f, 1.00f);
    style.Colors[ImGuiCol_ButtonActive]  = ImVec4(0.24f, 0.24f, 0.26f, 1.00f);
    style.Colors[ImGuiCol_FrameBg]       = ImVec4(0.16f, 0.16f, 0.17f, 1.00f);
    style.Colors[ImGuiCol_TitleBg]       = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.12f, 0.13f, 1.00f);
    style.Colors[ImGuiCol_Tab]           = ImVec4(0.15f, 0.15f, 0.16f, 1.00f);
    style.Colors[ImGuiCol_TabHovered]    = ImVec4(0.28f, 0.28f, 0.30f, 1.00f);

    // Platform
    ImGui_ImplGlfw_InitForVulkan(m_Window.GetNativeHandle(), true);

    // Vulkan backend (current docking API)
    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.Instance       = m_Vulkan.GetInstance();
    initInfo.PhysicalDevice = m_Vulkan.GetPhysicalDevice();
    initInfo.Device         = m_Vulkan.GetDevice();
    initInfo.QueueFamily    = m_Vulkan.GetGraphicsQueueFamily();
    initInfo.Queue          = m_Vulkan.GetGraphicsQueue();
    initInfo.PipelineCache  = VK_NULL_HANDLE;
    initInfo.DescriptorPool = m_DescriptorPool;
    initInfo.MinImageCount  = m_Vulkan.GetMinImageCount();
    initInfo.ImageCount     = m_Vulkan.GetImageCount();
    initInfo.Allocator      = nullptr;
    initInfo.CheckVkResultFn = CheckVkResult;

    // Modern path (PipelineInfoMain)
    initInfo.PipelineInfoMain.RenderPass  = m_Vulkan.GetRenderPass();
    initInfo.PipelineInfoMain.Subpass     = 0;
    initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

    ImGui_ImplVulkan_Init(&initInfo);

    std::cout << "[ImGui] Initialized with Docking + Vulkan backend" << std::endl;
}

void ImGuiLayer::ShutdownImGui()
{
    vkDeviceWaitIdle(m_Vulkan.GetDevice());

    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    if (m_DescriptorPool != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(m_Vulkan.GetDevice(), m_DescriptorPool, nullptr);
        m_DescriptorPool = VK_NULL_HANDLE;
    }

    std::cout << "[ImGui] Shutdown" << std::endl;
}

void ImGuiLayer::Begin()
{
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    // DockSpace is now handled in Editor::OnImGuiRender()
}

void ImGuiLayer::End()
{
    ImGui::Render();
}

void ImGuiLayer::Render(VkCommandBuffer commandBuffer)
{
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);

    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
    }
}

} // namespace MyEngine
