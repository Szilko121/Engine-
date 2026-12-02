#pragma once
#include "SzRHI/D3D12Common.h"
#include "SzRHI/DescriptorAllocator.h"
#include "SzRHI/ResourceState.h"
#include <deque>
#include <string>
#include <vector>

namespace D3D12MA { class Allocator; class Allocation; }

namespace sz::rhi {
constexpr UINT kFramesInFlight = 2;
constexpr u64 kUploadRingSize = 16ull * 1024 * 1024;   // per frame, for constants and dynamic vertex data
D3D12_RESOURCE_STATES ToD3D12State(ResourceState state);

struct DeviceDesc {
    bool enableDebugLayer = false;
    bool enableGpuValidation = false;   // very slow; for hunting resource-state bugs
    int adapterIndex = -1;              // -1: best hardware adapter
};

struct AdapterInfo {
    std::string name, maxShaderModel;
    u64 dedicatedVideoMemory = 0;
    u32 vendorId = 0;
    int raytracingTier = 0, meshShaderTier = 0;
    bool allowTearing = false, debugLayer = false;
    D3D_SHADER_MODEL shaderModel = D3D_SHADER_MODEL_6_0;
};

struct UploadAllocation { void* cpu; D3D12_GPU_VIRTUAL_ADDRESS gpu; };

class Device;

struct TextureDesc {
    UINT width = 1, height = 1;
    DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
    bool renderTarget = false, depthStencil = false, shaderResource = true;
    D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;
    float clearColor[4] = {0, 0, 0, 1};
    float clearDepth = 1.0f;
    const wchar_t* name = L"Texture";
};

// GPU resources release themselves through the device's deferred queue: safe to destroy while frames are in flight.
// A Device must outlive every Texture/Buffer created from it.
class Texture {
public:
    ~Texture();
    Texture(const Texture&) = delete; Texture& operator=(const Texture&) = delete;
    ID3D12Resource* Resource() const { return m_res.Get(); }
    UINT Width() const { return m_w; }
    UINT Height() const { return m_h; }
    DXGI_FORMAT Format() const { return m_format; }
    D3D12_RESOURCE_STATES State() const { return m_state; }
    void Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES newState);
    void Transition(ID3D12GraphicsCommandList* cmd, ResourceState newState);
    DescriptorHandle rtv, dsv, srv;      // srv is in the shader-visible heap (usable as ImGui texture id: srv.gpu.ptr)
private:
    friend class Device;
    Texture() = default;
    Device* m_device = nullptr;
    ComPtr<ID3D12Resource> m_res;
    D3D12MA::Allocation* m_alloc = nullptr;
    UINT m_w = 0, m_h = 0;
    DXGI_FORMAT m_format = DXGI_FORMAT_UNKNOWN;
    D3D12_RESOURCE_STATES m_state = D3D12_RESOURCE_STATE_COMMON;
};

class Buffer {
public:
    ~Buffer();
    Buffer(const Buffer&) = delete; Buffer& operator=(const Buffer&) = delete;
    ID3D12Resource* Resource() const { return m_res.Get(); }
    D3D12_GPU_VIRTUAL_ADDRESS GpuAddress() const { return m_res->GetGPUVirtualAddress(); }
    u64 Size() const { return m_size; }
private:
    friend class Device;
    Buffer() = default;
    Device* m_device = nullptr;
    ComPtr<ID3D12Resource> m_res;
    D3D12MA::Allocation* m_alloc = nullptr;
    u64 m_size = 0;
};

class Device {
public:
    static std::unique_ptr<Device> Create(const DeviceDesc& desc);   // throws RhiError
    ~Device();
    Device(const Device&) = delete; Device& operator=(const Device&) = delete;

    ID3D12Device* Get() const { return m_device.Get(); }
    ID3D12CommandQueue* Queue() const { return m_queue.Get(); }
    IDXGIFactory6* Factory() const { return m_factory.Get(); }
    D3D12MA::Allocator* Allocator() const { return m_allocator; }
    const AdapterInfo& Info() const { return m_info; }
    DescriptorAllocator& Rtv() { return m_rtv; }
    DescriptorAllocator& Dsv() { return m_dsv; }
    DescriptorAllocator& Srv() { return m_srv; }     // shader visible
    ID3D12GraphicsCommandList* Cmd() const { return m_cmd.Get(); }   // valid between BeginFrame() and Submit()

    // Frame protocol:  BeginFrame(); ...record...; Submit(); swapchain.Present(); EndFrame();
    void BeginFrame();      // waits for this frame slot, recycles deferred resources, resets the command list
    void Submit();          // closes + executes the command list
    void EndFrame();        // signals the fence, advances to the next frame slot
    void WaitIdle();
    UINT FrameIndex() const { return m_frameIndex; }
    u64 FrameCount() const { return m_frameCounter; }
    double GpuFrameMs() const { return m_gpuMs; }   // last completed GPU frame interval
    struct GpuPassTiming {std::string name;double ms=0;};
    // Tokens are local to the currently recorded frame; zero means disabled.
    UINT BeginGpuPass(std::string name);
    void EndGpuPass(UINT token);
    const std::vector<GpuPassTiming>& GpuPassTimings()const{return m_gpuPassTimings;}
    void CheckDeviceRemoved() const;

    UploadAllocation AllocateUpload(u64 size, u64 alignment = 256);   // valid until this frame slot is reused
    std::unique_ptr<Texture> CreateTexture(const TextureDesc& desc);
    // Records an upload on the current command list; the buffer ends in `finalState`.
    std::unique_ptr<Buffer> CreateStaticBuffer(const void* data, u64 size, D3D12_RESOURCE_STATES finalState, const wchar_t* name);
    void DeferRelease(std::function<void()> fn);   // runs once the GPU finished the frame that may still use the resource

private:
    Device() = default;
    void Init(const DeviceDesc& desc);
    void WaitForFence(u64 value);
    mutable bool m_reportedRemoval=false;
    void ProcessDeferred(bool all);

    struct Frame {
        ComPtr<ID3D12CommandAllocator> allocator;
        u64 fenceValue = 0;
        ComPtr<ID3D12Resource> uploadRes;
        D3D12MA::Allocation* uploadAlloc = nullptr;
        u8* uploadCpu = nullptr;
        u64 uploadOffset = 0;
    };
    ComPtr<IDXGIFactory6> m_factory;
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_queue;
    ComPtr<ID3D12GraphicsCommandList> m_cmd;
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    u64 m_fenceCounter = 0, m_frameCounter = 0;
    Frame m_frames[kFramesInFlight];
    UINT m_frameIndex = 0;
    bool m_inFrame = false;
    D3D12MA::Allocator* m_allocator = nullptr;
    DescriptorAllocator m_rtv, m_dsv, m_srv;
    AdapterInfo m_info;
    ComPtr<ID3D12QueryHeap> m_tsHeap;
    ComPtr<ID3D12Resource> m_tsReadback;
    u8* m_tsCpu = nullptr;
    UINT64 m_tsFrequency = 0;
    static constexpr UINT kMaxGpuPasses=128;
    static constexpr UINT kQueriesPerFrame=2+2*kMaxGpuPasses;
    struct RecordedPass {std::string name;bool ended=false;};
    std::vector<RecordedPass> m_recordedPasses[kFramesInFlight];
    std::vector<GpuPassTiming> m_gpuPassTimings;
    bool m_tsValid[kFramesInFlight]{};
    double m_gpuMs = 0.0;
    struct Deferred { u64 fenceValue; std::function<void()> fn; };
    std::deque<Deferred> m_deferred;
};
} // namespace sz::rhi
