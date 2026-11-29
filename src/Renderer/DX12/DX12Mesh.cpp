#include "Renderer/DX12/DX12Mesh.hpp"
#include <stdexcept>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <glm/gtc/constants.hpp>

namespace MyEngine
{
void ReadLegacyVertices(std::istream& input, std::vector<DX12Vertex>& vertices)
{
    static_assert(offsetof(DX12Vertex, Color) == 32);
    for (auto& vertex : vertices)
        input.read(reinterpret_cast<char*>(&vertex), offsetof(DX12Vertex, Color));
}

DX12Mesh LoadDemoMeshDX12(ID3D12Device* device, const std::filesystem::path& path, std::vector<glm::vec3>* preview, std::vector<glm::vec3>* picking, DX12MeshData* source)
{
    std::ifstream input(path, std::ios::binary);
    char magic[4]{};
    uint32_t vertexCount{}, indexCount{};
    input.read(magic, sizeof(magic));
    input.read(reinterpret_cast<char*>(&vertexCount), sizeof(vertexCount));
    input.read(reinterpret_cast<char*>(&indexCount), sizeof(indexCount));
    const bool withColor = std::memcmp(magic, "MEM2", 4) == 0;
    if (!input || (!withColor && std::memcmp(magic, "MEM1", 4) != 0) ||
        vertexCount == 0 || vertexCount > 1000000 || indexCount == 0 ||
        indexCount > 3000000 || indexCount % 3 != 0)
        throw std::runtime_error("Invalid demo mesh header: " + path.filename().string());

    static_assert(sizeof(DX12Vertex) == 36);
    std::vector<DX12Vertex> vertices(vertexCount);
    std::vector<uint32_t> indices(indexCount);
    if (withColor) input.read(reinterpret_cast<char*>(vertices.data()), vertices.size() * sizeof(DX12Vertex));
    else ReadLegacyVertices(input, vertices);
    input.read(reinterpret_cast<char*>(indices.data()), indices.size() * sizeof(uint32_t));
    if (!input || *std::max_element(indices.begin(), indices.end()) >= vertexCount)
        throw std::runtime_error("Invalid demo mesh data: " + path.filename().string());
    if (preview) {
        preview->clear();
        const size_t stride = 3 * std::max<size_t>(1, indices.size() / (3 * 1024));
        for (size_t face=0; face<indices.size(); face+=stride)
            for (size_t corner=0; corner<3; ++corner)
                preview->push_back(vertices[indices[face+corner]].Position);
    }

    if (picking) {
        picking->reserve(indices.size());
        for (auto index : indices) picking->push_back(vertices[index].Position);
    }
    DX12Mesh mesh;
    if (!mesh.Create(device, nullptr, vertices, indices))
        throw std::runtime_error("Could not upload demo mesh: " + path.filename().string());
    if (source) *source = {std::move(vertices),std::move(indices)};
    return mesh;
}

bool DX12Mesh::Create(ID3D12Device* device, ID3D12GraphicsCommandList* /*cmdList*/,
                      const std::vector<DX12Vertex>& vertices,
                      const std::vector<uint32_t>& indices)
{
    m_IndexCount = static_cast<UINT>(indices.size());
    if (!vertices.empty()) {
        m_boundsMin = m_boundsMax = vertices.front().Position;
        for (const auto& vertex : vertices) {
            m_boundsMin = glm::min(m_boundsMin, vertex.Position);
            m_boundsMax = glm::max(m_boundsMax, vertex.Position);
        }
    }
    const UINT vbSize = static_cast<UINT>(vertices.size() * sizeof(DX12Vertex));
    const UINT ibSize = static_cast<UINT>(indices.size() * sizeof(uint32_t));

    // Upload heap for simplicity (fine for static demo meshes)
    auto createUploadBuffer = [&](const void* data, UINT size, ComPtr<ID3D12Resource>& out)
    {
        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;

        D3D12_RESOURCE_DESC resDesc{};
        resDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        resDesc.Width = size;
        resDesc.Height = 1;
        resDesc.DepthOrArraySize = 1;
        resDesc.MipLevels = 1;
        resDesc.Format = DXGI_FORMAT_UNKNOWN;
        resDesc.SampleDesc.Count = 1;
        resDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&out))))
            return false;

        void* mapped = nullptr;
        D3D12_RANGE range{0, 0};
        out->Map(0, &range, &mapped);
        memcpy(mapped, data, size);
        out->Unmap(0, nullptr);
        return true;
    };

    if (!createUploadBuffer(vertices.data(), vbSize, m_VertexBuffer)) return false;
    if (!createUploadBuffer(indices.data(), ibSize, m_IndexBuffer)) return false;

    m_VBV.BufferLocation = m_VertexBuffer->GetGPUVirtualAddress();
    m_VBV.SizeInBytes = vbSize;
    m_VBV.StrideInBytes = sizeof(DX12Vertex);

    m_IBV.BufferLocation = m_IndexBuffer->GetGPUVirtualAddress();
    m_IBV.SizeInBytes = ibSize;
    m_IBV.Format = DXGI_FORMAT_R32_UINT;

    return true;
}

void DX12Mesh::Draw(ID3D12GraphicsCommandList* cmdList) const
{
    cmdList->IASetVertexBuffers(0, 1, &m_VBV);
    cmdList->IASetIndexBuffer(&m_IBV);
    cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmdList->DrawIndexedInstanced(m_IndexCount, 1, 0, 0, 0);
}

void DX12Mesh::DrawInstanced(ID3D12GraphicsCommandList* cmd,const D3D12_VERTEX_BUFFER_VIEW& instances,UINT count) const
{
    if(!count||!m_IndexCount)return;
    const D3D12_VERTEX_BUFFER_VIEW views[]={m_VBV,instances};
    cmd->IASetVertexBuffers(0,2,views);
    cmd->IASetIndexBuffer(&m_IBV);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawIndexedInstanced(m_IndexCount,count,0,0,0);
}

DX12Mesh CreateCubeMeshDX12(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList)
{
    std::vector<DX12Vertex> vertices = {
        // Front
        {{-0.5f,-0.5f, 0.5f},{0,0,1},{0,0}}, {{0.5f,-0.5f, 0.5f},{0,0,1},{1,0}},
        {{0.5f, 0.5f, 0.5f},{0,0,1},{1,1}}, {{-0.5f, 0.5f, 0.5f},{0,0,1},{0,1}},
        // Back
        {{0.5f,-0.5f,-0.5f},{0,0,-1},{0,0}}, {{-0.5f,-0.5f,-0.5f},{0,0,-1},{1,0}},
        {{-0.5f, 0.5f,-0.5f},{0,0,-1},{1,1}}, {{0.5f, 0.5f,-0.5f},{0,0,-1},{0,1}},
        // Left
        {{-0.5f,-0.5f,-0.5f},{-1,0,0},{0,0}}, {{-0.5f,-0.5f, 0.5f},{-1,0,0},{1,0}},
        {{-0.5f, 0.5f, 0.5f},{-1,0,0},{1,1}}, {{-0.5f, 0.5f,-0.5f},{-1,0,0},{0,1}},
        // Right
        {{0.5f,-0.5f, 0.5f},{1,0,0},{0,0}}, {{0.5f,-0.5f,-0.5f},{1,0,0},{1,0}},
        {{0.5f, 0.5f,-0.5f},{1,0,0},{1,1}}, {{0.5f, 0.5f, 0.5f},{1,0,0},{0,1}},
        // Top
        {{-0.5f, 0.5f, 0.5f},{0,1,0},{0,0}}, {{0.5f, 0.5f, 0.5f},{0,1,0},{1,0}},
        {{0.5f, 0.5f,-0.5f},{0,1,0},{1,1}}, {{-0.5f, 0.5f,-0.5f},{0,1,0},{0,1}},
        // Bottom
        {{-0.5f,-0.5f,-0.5f},{0,-1,0},{0,0}}, {{0.5f,-0.5f,-0.5f},{0,-1,0},{1,0}},
        {{0.5f,-0.5f, 0.5f},{0,-1,0},{1,1}}, {{-0.5f,-0.5f, 0.5f},{0,-1,0},{0,1}},
    };

    std::vector<uint32_t> indices = {
        0,1,2, 2,3,0, 4,5,6, 6,7,4,
        8,9,10, 10,11,8, 12,13,14, 14,15,12,
        16,17,18, 18,19,16, 20,21,22, 22,23,20
    };

    DX12Mesh mesh;
    if (!mesh.Create(device, cmdList, vertices, indices))
        throw std::runtime_error("Failed to create cube mesh");
    return mesh;
}

DX12Mesh CreateSphereMeshDX12(ID3D12Device* device)
{
    constexpr uint32_t rings = 24;
    constexpr uint32_t segments = 48;
    constexpr uint32_t stride = segments + 1;
    std::vector<DX12Vertex> vertices;
    std::vector<uint32_t> indices;
    for (uint32_t ring = 0; ring <= rings; ++ring)
    {
        const float v = static_cast<float>(ring) / rings;
        const float latitude = v * glm::pi<float>();
        for (uint32_t segment = 0; segment <= segments; ++segment)
        {
            const float u = static_cast<float>(segment) / segments;
            const float longitude = u * glm::two_pi<float>();
            glm::vec3 normal{
                glm::sin(latitude) * glm::cos(longitude), glm::cos(latitude),
                glm::sin(latitude) * glm::sin(longitude)
            };
            if (ring == 0 || ring == rings)
                normal = {0.0f, ring == 0 ? 1.0f : -1.0f, 0.0f};
            vertices.push_back({0.5f * normal, normal, {u, v}});
        }
    }
    for (uint32_t ring = 0; ring < rings; ++ring)
    {
        for (uint32_t segment = 0; segment < segments; ++segment)
        {
            const uint32_t a = ring * stride + segment;
            const uint32_t b = a + stride;
            if (ring != 0)
                indices.insert(indices.end(), {a, a + 1, b});
            if (ring + 1 != rings)
                indices.insert(indices.end(), {a + 1, b + 1, b});
        }
    }

    DX12Mesh mesh;
    if (!mesh.Create(device, nullptr, vertices, indices))
        throw std::runtime_error("Failed to create sphere mesh");
    return mesh;
}

} // namespace MyEngine
