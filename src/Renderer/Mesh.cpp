#include "Renderer/Mesh.hpp"
#include <stdexcept>
#include <cstring>

namespace MyEngine
{

Mesh::~Mesh()
{
    // Destroy must be called explicitly with device
}

void Mesh::Destroy(VkDevice device)
{
    if (m_IndexBuffer  != VK_NULL_HANDLE) vkDestroyBuffer(device, m_IndexBuffer, nullptr);
    if (m_IndexMemory  != VK_NULL_HANDLE) vkFreeMemory(device, m_IndexMemory, nullptr);
    if (m_VertexBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, m_VertexBuffer, nullptr);
    if (m_VertexMemory != VK_NULL_HANDLE) vkFreeMemory(device, m_VertexMemory, nullptr);

    m_IndexBuffer = m_VertexBuffer = VK_NULL_HANDLE;
    m_IndexMemory = m_VertexMemory = VK_NULL_HANDLE;
    m_IndexCount = 0;
}

void Mesh::CreateBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkDeviceSize size,
                        VkBufferUsageFlags usage, VkMemoryPropertyFlags properties,
                        VkBuffer& buffer, VkDeviceMemory& memory)
{
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device, &bufferInfo, nullptr, &buffer) != VK_SUCCESS)
        throw std::runtime_error("Failed to create buffer");

    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(device, buffer, &memRequirements);

    VkPhysicalDeviceMemoryProperties memProperties;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties);

    uint32_t memoryTypeIndex = UINT32_MAX;
    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++)
    {
        if ((memRequirements.memoryTypeBits & (1 << i)) &&
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties)
        {
            memoryTypeIndex = i;
            break;
        }
    }
    if (memoryTypeIndex == UINT32_MAX)
        throw std::runtime_error("Failed to find suitable memory type");

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = memoryTypeIndex;

    if (vkAllocateMemory(device, &allocInfo, nullptr, &memory) != VK_SUCCESS)
        throw std::runtime_error("Failed to allocate buffer memory");

    vkBindBufferMemory(device, buffer, memory, 0);
}

void Mesh::CopyBuffer(VkDevice device, VkQueue graphicsQueue, VkCommandPool commandPool,
                      VkBuffer src, VkBuffer dst, VkDeviceSize size)
{
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandPool = commandPool;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device, &allocInfo, &cmd);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &beginInfo);

    VkBufferCopy copyRegion{};
    copyRegion.size = size;
    vkCmdCopyBuffer(cmd, src, dst, 1, &copyRegion);

    vkEndCommandBuffer(cmd);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;

    vkQueueSubmit(graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(graphicsQueue);

    vkFreeCommandBuffers(device, commandPool, 1, &cmd);
}

void Mesh::Create(VkDevice device, VkPhysicalDevice physicalDevice, VkQueue graphicsQueue, VkCommandPool commandPool,
                  const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices)
{
    m_IndexCount = static_cast<uint32_t>(indices.size());
    VkDeviceSize vertexSize = sizeof(vertices[0]) * vertices.size();
    VkDeviceSize indexSize  = sizeof(indices[0]) * indices.size();

    // Staging + vertex buffer
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingMemory;
    CreateBuffer(device, physicalDevice, vertexSize,
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 stagingBuffer, stagingMemory);

    void* data;
    vkMapMemory(device, stagingMemory, 0, vertexSize, 0, &data);
    memcpy(data, vertices.data(), (size_t)vertexSize);
    vkUnmapMemory(device, stagingMemory);

    CreateBuffer(device, physicalDevice, vertexSize,
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_VertexBuffer, m_VertexMemory);

    CopyBuffer(device, graphicsQueue, commandPool, stagingBuffer, m_VertexBuffer, vertexSize);

    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingMemory, nullptr);

    // Staging + index buffer
    CreateBuffer(device, physicalDevice, indexSize,
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 stagingBuffer, stagingMemory);

    vkMapMemory(device, stagingMemory, 0, indexSize, 0, &data);
    memcpy(data, indices.data(), (size_t)indexSize);
    vkUnmapMemory(device, stagingMemory);

    CreateBuffer(device, physicalDevice, indexSize,
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 m_IndexBuffer, m_IndexMemory);

    CopyBuffer(device, graphicsQueue, commandPool, stagingBuffer, m_IndexBuffer, indexSize);

    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingMemory, nullptr);
}

void Mesh::Bind(VkCommandBuffer cmd) const
{
    VkBuffer vertexBuffers[] = { m_VertexBuffer };
    VkDeviceSize offsets[] = { 0 };
    vkCmdBindVertexBuffers(cmd, 0, 1, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, m_IndexBuffer, 0, VK_INDEX_TYPE_UINT32);
}

void Mesh::Draw(VkCommandBuffer cmd) const
{
    vkCmdDrawIndexed(cmd, m_IndexCount, 1, 0, 0, 0);
}

// Simple unit cube
Mesh CreateCubeMesh(VkDevice device, VkPhysicalDevice physicalDevice, VkQueue graphicsQueue, VkCommandPool commandPool)
{
    // 24 vertices (4 per face) for correct normals
    std::vector<Vertex> vertices = {
        // Front
        {{-0.5f,-0.5f, 0.5f}, {0,0,1}, {0,0}}, {{0.5f,-0.5f, 0.5f}, {0,0,1}, {1,0}},
        {{0.5f, 0.5f, 0.5f}, {0,0,1}, {1,1}}, {{-0.5f, 0.5f, 0.5f}, {0,0,1}, {0,1}},
        // Back
        {{0.5f,-0.5f,-0.5f}, {0,0,-1}, {0,0}}, {{-0.5f,-0.5f,-0.5f}, {0,0,-1}, {1,0}},
        {{-0.5f, 0.5f,-0.5f}, {0,0,-1}, {1,1}}, {{0.5f, 0.5f,-0.5f}, {0,0,-1}, {0,1}},
        // Left
        {{-0.5f,-0.5f,-0.5f}, {-1,0,0}, {0,0}}, {{-0.5f,-0.5f, 0.5f}, {-1,0,0}, {1,0}},
        {{-0.5f, 0.5f, 0.5f}, {-1,0,0}, {1,1}}, {{-0.5f, 0.5f,-0.5f}, {-1,0,0}, {0,1}},
        // Right
        {{0.5f,-0.5f, 0.5f}, {1,0,0}, {0,0}}, {{0.5f,-0.5f,-0.5f}, {1,0,0}, {1,0}},
        {{0.5f, 0.5f,-0.5f}, {1,0,0}, {1,1}}, {{0.5f, 0.5f, 0.5f}, {1,0,0}, {0,1}},
        // Top
        {{-0.5f, 0.5f, 0.5f}, {0,1,0}, {0,0}}, {{0.5f, 0.5f, 0.5f}, {0,1,0}, {1,0}},
        {{0.5f, 0.5f,-0.5f}, {0,1,0}, {1,1}}, {{-0.5f, 0.5f,-0.5f}, {0,1,0}, {0,1}},
        // Bottom
        {{-0.5f,-0.5f,-0.5f}, {0,-1,0}, {0,0}}, {{0.5f,-0.5f,-0.5f}, {0,-1,0}, {1,0}},
        {{0.5f,-0.5f, 0.5f}, {0,-1,0}, {1,1}}, {{-0.5f,-0.5f, 0.5f}, {0,-1,0}, {0,1}},
    };

    std::vector<uint32_t> indices = {
        0,1,2, 2,3,0,       // Front
        4,5,6, 6,7,4,       // Back
        8,9,10, 10,11,8,    // Left
        12,13,14, 14,15,12, // Right
        16,17,18, 18,19,16, // Top
        20,21,22, 22,23,20  // Bottom
    };

    Mesh mesh;
    mesh.Create(device, physicalDevice, graphicsQueue, commandPool, vertices, indices);
    return mesh;
}

} // namespace MyEngine
