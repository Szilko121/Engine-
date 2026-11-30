#pragma once

#include <d3d12.h>
#include <wrl.h>
#include <vector>
#include <filesystem>
#include <glm/glm.hpp>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

struct DX12Vertex
{
    glm::vec3 Position;
    glm::vec3 Normal;
    glm::vec2 UV;
    uint32_t Color = 0xffffffffu;
};
struct DX12MeshData {
    std::vector<DX12Vertex> vertices;
    std::vector<uint32_t> indices;
};

void ReadLegacyVertices(std::istream& input, std::vector<DX12Vertex>& vertices);

class DX12Mesh
{
public:
    bool Create(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList,
                const std::vector<DX12Vertex>& vertices,
                const std::vector<uint32_t>& indices);

    void Draw(ID3D12GraphicsCommandList* cmdList) const;
    void DrawInstanced(ID3D12GraphicsCommandList* cmdList,const D3D12_VERTEX_BUFFER_VIEW& instances,UINT count) const;

    const D3D12_VERTEX_BUFFER_VIEW& Vertices() const { return m_VBV; }
    const D3D12_INDEX_BUFFER_VIEW& Indices() const { return m_IBV; }
    UINT GetIndexCount() const { return m_IndexCount; }
    ID3D12Resource* VertexResource() const { return m_VertexBuffer.Get(); }
    ID3D12Resource* IndexResource() const { return m_IndexBuffer.Get(); }
    const glm::vec3& BoundsMin() const { return m_boundsMin; }
    const glm::vec3& BoundsMax() const { return m_boundsMax; }

private:
    glm::vec3 m_boundsMin{}, m_boundsMax{};
    ComPtr<ID3D12Resource> m_VertexBuffer;
    ComPtr<ID3D12Resource> m_IndexBuffer;
    D3D12_VERTEX_BUFFER_VIEW m_VBV{};
    D3D12_INDEX_BUFFER_VIEW  m_IBV{};
    UINT m_IndexCount = 0;
};

// Unit cube with normals
DX12Mesh CreateCubeMeshDX12(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);
DX12Mesh CreateSphereMeshDX12(ID3D12Device* device);
DX12Mesh LoadDemoMeshDX12(ID3D12Device* device, const std::filesystem::path& path,
                          std::vector<glm::vec3>* preview = nullptr, std::vector<glm::vec3>* picking = nullptr,
                          DX12MeshData* source = nullptr);

} // namespace MyEngine
