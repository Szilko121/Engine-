#include "Renderer/DX12/DX12TraceScene.hpp"
#include <cstring>
#include <stdexcept>

namespace MyEngine {
namespace {
void Buffer(ID3D12Device* device, ComPtr<ID3D12Resource>& buffer, UINT64 bytes,
            D3D12_RESOURCE_STATES state, bool upload = false)
{
    if (buffer && buffer->GetDesc().Width >= bytes) return;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = (bytes+255)&~255ull;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (!upload) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,
            IID_PPV_ARGS(buffer.ReleaseAndGetAddressOf())))) throw std::runtime_error("DXR buffer allocation failed");
}
}

UINT64 DX12TraceScene::Build(ID3D12Device* device, ID3D12GraphicsCommandList* commands,
    UINT frame, const std::vector<TraceInstance>& items, UINT viewId)
{
    if (items.empty()) return 0;
    ComPtr<ID3D12Device5> dxr;
    ComPtr<ID3D12GraphicsCommandList4> list;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxr))) ||
        FAILED(commands->QueryInterface(IID_PPV_ARGS(&list)))) return 0;
    auto build = [&](D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs,Buffers& dest) {
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes{};
        dxr->GetRaytracingAccelerationStructurePrebuildInfo(&inputs,&sizes);
        Buffer(device,dest.result,sizes.ResultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        const bool newScratch = !dest.scratch || dest.scratch->GetDesc().Width < sizes.ScratchDataSizeInBytes;
        Buffer(device,dest.scratch,sizes.ScratchDataSizeInBytes,D3D12_RESOURCE_STATE_COMMON);
        if (newScratch) {
            D3D12_RESOURCE_BARRIER transition{};
            transition.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            transition.Transition={dest.scratch.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
            list->ResourceBarrier(1,&transition);
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
        desc.Inputs = inputs;
        desc.DestAccelerationStructureData = dest.result->GetGPUVirtualAddress();
        desc.ScratchAccelerationStructureData = dest.scratch->GetGPUVirtualAddress();
        list->BuildRaytracingAccelerationStructure(&desc,0,nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = dest.result.Get();
        list->ResourceBarrier(1,&barrier);
    };
    auto& top = views[viewId][frame];
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances;
    instances.reserve(items.size());
    for (const auto& item : items) {
        if(!item.ValidGeometry())continue;
        const auto& vb = item.mesh->Vertices();
        auto& bottom = meshes[{vb.BufferLocation,item.mesh->Indices().BufferLocation}];
        if (!bottom.result) {
            bottom.vertices=item.mesh->VertexResource();bottom.indices=item.mesh->IndexResource();
            D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
            geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            // DDGI evaluates masked coverage; legacy reflection rays explicitly force opaque.
            geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
            auto& tris = geometry.Triangles;
            tris.VertexBuffer = {vb.BufferLocation,vb.StrideInBytes};
            tris.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
            tris.VertexCount = vb.SizeInBytes/vb.StrideInBytes;
            tris.IndexBuffer = item.mesh->Indices().BufferLocation;
            tris.IndexFormat = item.mesh->Indices().Format;
            tris.IndexCount = item.mesh->GetIndexCount();
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
            inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
            inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            inputs.NumDescs = 1;
            inputs.pGeometryDescs = &geometry;
            build(inputs,bottom);
        }
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        auto transform = glm::transpose(item.transform);
        std::memcpy(instance.Transform,&transform,48);
        glm::uvec3 rgb = glm::clamp(item.color,0.0f,1.0f)*255.0f;
        instance.InstanceID = rgb.r | (rgb.g<<8) | (rgb.b<<16);
        // Bit 0: alpha-aware GI; bit 1: legacy FORCE_OPAQUE reflection/contact queries.
        instance.InstanceMask = item.legacyVisible ? 3u : 1u;
        instance.AccelerationStructure = bottom.result->GetGPUVirtualAddress();
        instances.push_back(instance);
    }
    if (instances.empty()) return 0;
    const size_t bytes = instances.size()*sizeof(instances[0]);
    if (top.result && top.previous.size()==instances.size() &&
        std::memcmp(instances.data(),top.previous.data(),bytes)==0)
        return top.result->GetGPUVirtualAddress();
    Buffer(device,top.instances,bytes,D3D12_RESOURCE_STATE_GENERIC_READ,true);
    void* mapped = nullptr;
    if (FAILED(top.instances->Map(0,nullptr,&mapped))) throw std::runtime_error("DXR instance upload failed");
    std::memcpy(mapped,instances.data(),bytes);
    top.instances->Unmap(0,nullptr);
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.NumDescs = static_cast<UINT>(instances.size());
    inputs.InstanceDescs = top.instances->GetGPUVirtualAddress();
    build(inputs,top);
    top.previous=std::move(instances);
    return top.result->GetGPUVirtualAddress();
}
}
