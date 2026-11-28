/**
 * @file VulkanContext.hpp
 * @brief Core Vulkan context with full swapchain support (Phase 2)
 *
 * Now includes:
 *  - Swapchain + image views + framebuffers
 *  - Render pass
 *  - Command pool + command buffers
 *  - Synchronization (semaphores + fences)
 *  - Public API for ImGui integration
 */

#pragma once

#include <vulkan/vulkan.h>
#include <vector>
#include <optional>
#include <string>
#include <array>

#include "Core/Window.hpp"

namespace MyEngine
{

struct QueueFamilyIndices
{
    std::optional<uint32_t> GraphicsFamily;
    std::optional<uint32_t> PresentFamily;

    bool IsComplete() const
    {
        return GraphicsFamily.has_value() && PresentFamily.has_value();
    }
};

struct SwapChainSupportDetails
{
    VkSurfaceCapabilitiesKHR        Capabilities;
    std::vector<VkSurfaceFormatKHR> Formats;
    std::vector<VkPresentModeKHR>   PresentModes;
};

class VulkanContext
{
public:
    static constexpr int MAX_FRAMES_IN_FLIGHT = 2;

    explicit VulkanContext(Window& window);
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    // ---- Accessors used by ImGuiLayer and Editor ----
    VkInstance       GetInstance()       const { return m_Instance; }
    VkDevice         GetDevice()         const { return m_Device; }
    VkPhysicalDevice GetPhysicalDevice() const { return m_PhysicalDevice; }
    VkQueue          GetGraphicsQueue()  const { return m_GraphicsQueue; }
    VkQueue          GetPresentQueue()   const { return m_PresentQueue; }
    VkSurfaceKHR     GetSurface()        const { return m_Surface; }
    VkRenderPass     GetRenderPass()     const { return m_RenderPass; }
    VkCommandPool    GetCommandPool()    const { return m_CommandPool; }
    uint32_t         GetImageCount()     const { return static_cast<uint32_t>(m_SwapchainImages.size()); }
    uint32_t         GetMinImageCount()  const { return m_MinImageCount; }
    VkExtent2D       GetSwapchainExtent() const { return m_SwapchainExtent; }
    uint32_t         GetGraphicsQueueFamily() const { return m_GraphicsQueueFamily; }

    // Frame management
    bool BeginFrame();          // returns false if swapchain needs recreation
    void EndFrame();
    void RecreateSwapchain();

    // Current frame data
    VkCommandBuffer GetCurrentCommandBuffer() const { return m_CommandBuffers[m_CurrentFrame]; }
    uint32_t        GetCurrentFrameIndex()    const { return m_CurrentFrame; }
    uint32_t        GetCurrentImageIndex()    const { return m_CurrentImageIndex; }
    VkFramebuffer   GetCurrentFramebuffer()  const { return m_SwapchainFramebuffers[m_CurrentImageIndex]; }

private:
    void CreateInstance();
    void SetupDebugMessenger();
    void CreateSurface();
    void PickPhysicalDevice();
    void CreateLogicalDevice();
    void CreateSwapchain();
    void CreateImageViews();
    void CreateRenderPass();
    void CreateFramebuffers();
    void CreateCommandPool();
    void CreateCommandBuffers();
    void CreateSyncObjects();
    void CleanupSwapchain();

    // Helpers
    bool                     CheckValidationLayerSupport() const;
    std::vector<const char*> GetRequiredExtensions() const;
    QueueFamilyIndices       FindQueueFamilies(VkPhysicalDevice device) const;
    bool                     IsDeviceSuitable(VkPhysicalDevice device) const;
    SwapChainSupportDetails  QuerySwapChainSupport(VkPhysicalDevice device) const;
    VkSurfaceFormatKHR       ChooseSwapSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& available) const;
    VkPresentModeKHR         ChooseSwapPresentMode(const std::vector<VkPresentModeKHR>& available) const;
    VkExtent2D               ChooseSwapExtent(const VkSurfaceCapabilitiesKHR& capabilities) const;

    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
        VkDebugUtilsMessageTypeFlagsEXT messageType,
        const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
        void* pUserData);

private:
    Window& m_Window;

    // Core
    VkInstance               m_Instance       = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_DebugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR             m_Surface        = VK_NULL_HANDLE;
    VkPhysicalDevice         m_PhysicalDevice = VK_NULL_HANDLE;
    VkDevice                 m_Device         = VK_NULL_HANDLE;
    VkQueue                  m_GraphicsQueue  = VK_NULL_HANDLE;
    VkQueue                  m_PresentQueue   = VK_NULL_HANDLE;
    uint32_t                 m_GraphicsQueueFamily = 0;

    // Swapchain
    VkSwapchainKHR               m_Swapchain = VK_NULL_HANDLE;
    std::vector<VkImage>         m_SwapchainImages;
    std::vector<VkImageView>     m_SwapchainImageViews;
    std::vector<VkFramebuffer>   m_SwapchainFramebuffers;
    VkFormat                     m_SwapchainImageFormat{};
    VkExtent2D                   m_SwapchainExtent{};
    uint32_t                     m_MinImageCount = 0;

    // Render
    VkRenderPass   m_RenderPass   = VK_NULL_HANDLE;
    VkCommandPool  m_CommandPool  = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> m_CommandBuffers;

    // Sync
    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT> m_ImageAvailableSemaphores{};
    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT> m_RenderFinishedSemaphores{};
    std::array<VkFence, MAX_FRAMES_IN_FLIGHT>     m_InFlightFences{};
    uint32_t m_CurrentFrame = 0;
    uint32_t m_CurrentImageIndex = 0;

    // Validation
#ifdef NDEBUG
    const bool m_EnableValidationLayers = false;
#else
    const bool m_EnableValidationLayers = true;
#endif

    const std::vector<const char*> m_ValidationLayers = {
        "VK_LAYER_KHRONOS_validation"
    };

    const std::vector<const char*> m_DeviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };
};

} // namespace MyEngine
