#pragma once

#include <vulkan/vulkan.h>
#include <vector>
#include <glm/glm.hpp>

namespace MyEngine
{

struct Vertex
{
    glm::vec3 Position;
    glm::vec3 Normal;
    glm::vec2 UV;
};

class Mesh
{
public:
    Mesh() = default;
    ~Mesh();

    void Create(VkDevice device, VkPhysicalDevice physicalDevice, VkQueue graphicsQueue, VkCommandPool commandPool,
                const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices);

    void Destroy(VkDevice device);

    void Bind(VkCommandBuffer cmd) const;
    void Draw(VkCommandBuffer cmd) const;

    uint32_t GetIndexCount() const { return m_IndexCount; }

private:
    void CreateBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkDeviceSize size,
                      VkBufferUsageFlags usage, VkMemoryPropertyFlags properties,
                      VkBuffer& buffer, VkDeviceMemory& memory);

    void CopyBuffer(VkDevice device, VkQueue graphicsQueue, VkCommandPool commandPool,
                    VkBuffer src, VkBuffer dst, VkDeviceSize size);

    VkBuffer       m_VertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_VertexMemory = VK_NULL_HANDLE;
    VkBuffer       m_IndexBuffer  = VK_NULL_HANDLE;
    VkDeviceMemory m_IndexMemory  = VK_NULL_HANDLE;
    uint32_t       m_IndexCount   = 0;
};

// Helper: creates a simple unit cube
Mesh CreateCubeMesh(VkDevice device, VkPhysicalDevice physicalDevice, VkQueue graphicsQueue, VkCommandPool commandPool);

} // namespace MyEngine
