#include "Renderer/Common/RendererAPI.hpp"
#include "Renderer/DX12/DX12Context.hpp"
// #include "Renderer/Vulkan/VulkanContext.hpp" // later

namespace MyEngine
{

std::unique_ptr<RendererAPI> RendererAPI::Create(RendererBackend backend)
{
    switch (backend)
    {
#ifdef _WIN32
    case RendererBackend::DirectX12:
        return std::make_unique<DX12Context>();
#endif
    case RendererBackend::Vulkan:
        // return std::make_unique<VulkanContext>(); // TODO: adapt old VulkanContext
        break;
    default:
        break;
    }
    return nullptr;
}

} // namespace MyEngine
