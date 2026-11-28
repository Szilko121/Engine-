#include "Renderer/DX12/LumenClearProbe.hpp"
#include "Renderer/DX12/DX12Context.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace MyEngine
{
namespace
{
constexpr UINT GroupSize = 8;
constexpr UINT AtlasSize = 16;
constexpr std::array Formats{DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R32_UINT};

void Check(HRESULT result, const char* action)
{
    if (FAILED(result))
        throw std::runtime_error(std::string(action) + " failed (HRESULT " + std::to_string(result) + ")");
}

std::string Read(const std::filesystem::path& file)
{
    std::ifstream stream(file, std::ios::binary);
    if (!stream)
        throw std::runtime_error("Missing Unreal Lumen file: " + file.filename().string());
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

std::string ExtractFunction(std::string_view source, std::string_view declaration)
{
    const auto start = source.find(declaration);
    const auto body = source.find('\x7b', start);
    const auto end = source.find("\n}", body);
    if (start == source.npos || body == source.npos || end == source.npos)
        throw std::runtime_error("Unsupported Lumen shader layout: " + std::string(declaration));
    return std::string(source.substr(start, end + 2 - start));
}

ComPtr<ID3DBlob> CompileClearShader(const std::filesystem::path& root)
{
    const auto directory = root / "Engine/Shaders/Private/Lumen";
    const auto common = Read(directory / "LumenScreenProbeCommon.ush");
    const auto tracing = Read(directory / "LumenScreenProbeTracing.usf");
    const auto entry = tracing.find("#ifdef ClearTracesCS");
    if (entry == tracing.npos)
        throw std::runtime_error("ClearTracesCS permutation was not found");

    // Supply only the bindings used by this permutation. The two shader bodies
    // are read verbatim from the local Unreal source tree.
    const std::string source =
        "RWTexture2D<float3> RWTraceRadiance : register(u0);\n"
        "RWTexture2D<uint> RWTraceHit : register(u1);\n" +
        ExtractFunction(common, "uint EncodeProbeRayDistance(") + "\n" +
        ExtractFunction(std::string_view(tracing).substr(entry), "[numthreads(");
    const auto groupSize = std::to_string(GroupSize);
    const D3D_SHADER_MACRO macros[] = {
        {"PROBE_THREADGROUP_SIZE_2D", groupSize.c_str()}, {nullptr, nullptr}
    };
    ComPtr<ID3DBlob> shader, errors;
    const HRESULT result = D3DCompile(source.data(), source.size(), "LumenClearProbe", macros, nullptr,
        "ClearTracesCS", "cs_5_0", 0, 0, &shader, &errors);
    if (FAILED(result) && errors)
        throw std::runtime_error(static_cast<const char*>(errors->GetBufferPointer()));
    Check(result, "ClearTracesCS compilation");
    return shader;
}

struct TraceTexture
{
    ComPtr<ID3D12Resource> Texture;
    ComPtr<ID3D12Resource> Readback;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT Layout{};
    UINT64 Bytes = 0;
};
}

void RunLumenClearProbe(const std::filesystem::path& unrealRoot)
{
    const auto shader = CompileClearShader(unrealRoot);
    ComPtr<ID3D12Device> device;
    Check(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12 device");

    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 0, 0, 0};
    D3D12_ROOT_PARAMETER table{};
    table.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    table.DescriptorTable = {1, &range};
    D3D12_ROOT_SIGNATURE_DESC signatureDesc{};
    signatureDesc.NumParameters = 1;
    signatureDesc.pParameters = &table;
    ComPtr<ID3DBlob> signature;
    Check(D3D12SerializeRootSignature(&signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, nullptr),
        "Compute root signature serialization");
    ComPtr<ID3D12RootSignature> rootSignature;
    Check(device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
        IID_PPV_ARGS(&rootSignature)), "Compute root signature");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineDesc{};
    pipelineDesc.pRootSignature = rootSignature.Get();
    pipelineDesc.CS = {shader->GetBufferPointer(), shader->GetBufferSize()};
    ComPtr<ID3D12PipelineState> pipeline;
    Check(device->CreateComputePipelineState(&pipelineDesc, IID_PPV_ARGS(&pipeline)), "ClearTracesCS pipeline");

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.NumDescriptors = 2;
    ComPtr<ID3D12DescriptorHeap> cpuHeap, gpuHeap;
    Check(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&cpuHeap)), "CPU UAV heap");
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&gpuHeap)), "GPU UAV heap");
    const auto increment = device->GetDescriptorHandleIncrementSize(heapDesc.Type);

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> cmd;
    Check(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue)), "Compute queue");
    Check(device->CreateCommandAllocator(queueDesc.Type, IID_PPV_ARGS(&allocator)), "Compute allocator");
    Check(device->CreateCommandList(0, queueDesc.Type, allocator.Get(), pipeline.Get(), IID_PPV_ARGS(&cmd)),
        "Compute command list");
    ID3D12DescriptorHeap* heaps[] = {gpuHeap.Get()};
    cmd->SetDescriptorHeaps(1, heaps);
    cmd->SetComputeRootSignature(rootSignature.Get());
    cmd->SetComputeRootDescriptorTable(0, gpuHeap->GetGPUDescriptorHandleForHeapStart());

    std::array<TraceTexture, Formats.size()> traces;
    for (UINT i = 0; i < traces.size(); ++i)
    {
        auto& trace = traces[i];
        D3D12_RESOURCE_DESC texture{};
        texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texture.Width = AtlasSize;
        texture.Height = AtlasSize;
        texture.DepthOrArraySize = 1;
        texture.MipLevels = 1;
        texture.Format = Formats[i];
        texture.SampleDesc.Count = 1;
        texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES memory{D3D12_HEAP_TYPE_DEFAULT};
        Check(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &texture,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&trace.Texture)), "Trace texture");
        device->GetCopyableFootprints(&texture, 0, 1, 0, &trace.Layout, nullptr, nullptr, &trace.Bytes);

        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = trace.Bytes;
        buffer.Height = 1;
        buffer.DepthOrArraySize = 1;
        buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        memory.Type = D3D12_HEAP_TYPE_READBACK;
        Check(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&trace.Readback)), "Readback buffer");

        auto cpu = cpuHeap->GetCPUDescriptorHandleForHeapStart();
        auto gpuCpu = gpuHeap->GetCPUDescriptorHandleForHeapStart();
        auto gpu = gpuHeap->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += i * increment;
        gpuCpu.ptr += i * increment;
        gpu.ptr += i * increment;
        device->CreateUnorderedAccessView(trace.Texture.Get(), nullptr, nullptr, cpu);
        device->CreateUnorderedAccessView(trace.Texture.Get(), nullptr, nullptr, gpuCpu);

        const FLOAT radiance[] = {1, 1, 1, 0};
        const UINT hit[] = {0xFFFFFFFFu, 0, 0, 0};
        if (i == 0)
            cmd->ClearUnorderedAccessViewFloat(gpu, cpu, trace.Texture.Get(), radiance, 0, nullptr);
        else
            cmd->ClearUnorderedAccessViewUint(gpu, cpu, trace.Texture.Get(), hit, 0, nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = trace.Texture.Get();
        cmd->ResourceBarrier(1, &barrier);
    }

    cmd->Dispatch(AtlasSize / GroupSize, AtlasSize / GroupSize, 1);
    for (const auto& trace : traces)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {trace.Texture.Get(), 0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_COPY_SOURCE};
        cmd->ResourceBarrier(1, &barrier);
        D3D12_TEXTURE_COPY_LOCATION src{trace.Texture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
        D3D12_TEXTURE_COPY_LOCATION dst{trace.Readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
        dst.PlacedFootprint = trace.Layout;
        cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }

    ComPtr<ID3D12Fence> fence;
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Compute fence");
    Check(cmd->Close(), "Compute command list close");
    ID3D12CommandList* lists[] = {cmd.Get()};
    queue->ExecuteCommandLists(1, lists);
    Check(queue->Signal(fence.Get(), 1), "Compute queue signal");
    Check(fence->SetEventOnCompletion(1, nullptr), "Compute queue wait");
    Check(device->GetDeviceRemovedReason(), "Compute device");

    for (const auto& trace : traces)
    {
        void* mapped = nullptr;
        const D3D12_RANGE rangeRead{0, static_cast<SIZE_T>(trace.Bytes)};
        Check(trace.Readback->Map(0, &rangeRead, &mapped), "Trace readback");
        bool zero = true;
        for (UINT y = 0; y < AtlasSize; ++y)
        {
            const auto* row = reinterpret_cast<const UINT*>(static_cast<const BYTE*>(mapped) +
                trace.Layout.Offset + y * trace.Layout.Footprint.RowPitch);
            for (UINT x = 0; x < AtlasSize; ++x)
                zero &= row[x] == 0;
        }
        const D3D12_RANGE unwritten{0, 0};
        trace.Readback->Unmap(0, &unwritten);
        if (!zero)
            throw std::runtime_error("ClearTracesCS returned nonzero trace data");
    }
    std::cout << "[Lumen] ClearTracesCS passed: 256 radiance texels and 256 hit texels cleared on D3D12.\n";
}
}
