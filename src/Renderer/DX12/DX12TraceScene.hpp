#pragma once
#include "Renderer/DX12/DX12Mesh.hpp"
#include "Renderer/DX12/DX12Context.hpp"
#include <unordered_map>
#include <array>
#include <map>
#include <utility>

namespace MyEngine {
struct TraceInstance {
    const DX12Mesh* mesh;
    glm::mat4 transform;
    glm::vec3 color;
    glm::vec3 emission{};
    float metallic=0;
    ID3D12Resource* albedoMap=nullptr;
    UINT albedoOffset=0,albedoSize=0;
    glm::vec4 uvTransform{1,1,0,0};
    float alphaCutoff=0;
    bool twoSided=false;
    // Material records shared by ray tracing passes (legacy reflection ID stays unchanged).
    enum MapFlag : UINT { AlphaA=1u, AlphaR=2u, MetallicB=4u, AtlasTable=8u,
        RoughnessMap=16u, NormalMap=32u, MipChain=64u, NormalAtlas=128u };
    UINT maskOffset=0, mapFlags=0, atlasLayer=0;
    float roughness=.55f, reflectance=.5f, clearCoat=0, coatRoughness=.16f, leafTransmission=0;
    UINT normalOffset=0,roughnessChannel=0;
    float roughnessContrast=1,roughnessFloor=.06f,normalStrength=1;
    bool legacyVisible=true;
    // Raw GI fetches require the canonical 36-byte vertex/32-bit index ABI.
    bool ValidGeometry() const {
        return mesh&&mesh->Vertices().BufferLocation&&mesh->Indices().BufferLocation&&
            mesh->Vertices().StrideInBytes==sizeof(DX12Vertex)&&
            mesh->Indices().Format==DXGI_FORMAT_R32_UINT&&mesh->GetIndexCount()>=3&&
            mesh->VertexResource()&&mesh->IndexResource();
    }
};
class DX12TraceScene {
    struct Buffers {
        ComPtr<ID3D12Resource> result, scratch, instances;
    };
    struct BottomLevel : Buffers { ComPtr<ID3D12Resource> vertices, indices; };
    std::map<std::pair<UINT64,UINT64>,BottomLevel> meshes;
    struct TopLevel : Buffers { std::vector<D3D12_RAYTRACING_INSTANCE_DESC> previous; };
    std::unordered_map<UINT,std::array<TopLevel,DX12Context::FrameCount>> views;
public:
    UINT64 Build(ID3D12Device* device, ID3D12GraphicsCommandList* commands, UINT frame,
                 const std::vector<TraceInstance>& items, UINT viewId = 0);
};
}
