#include "SzRHI/Device.h"
#include "D3D12MemAlloc.h"
#include <cstring>

namespace sz::rhi {
D3D12_RESOURCE_STATES ToD3D12State(ResourceState state) {
    switch (state) {
    case ResourceState::Kozos: return D3D12_RESOURCE_STATE_COMMON;
    case ResourceState::RenderCel: return D3D12_RESOURCE_STATE_RENDER_TARGET;
    case ResourceState::MelysegIras: return D3D12_RESOURCE_STATE_DEPTH_WRITE;
    case ResourceState::PixelShaderOlvasas: return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    case ResourceState::ComputeShaderOlvasas: return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case ResourceState::NemRaszterIras: return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case ResourceState::MasolasiForras: return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case ResourceState::MasolasiCel: return D3D12_RESOURCE_STATE_COPY_DEST;
    case ResourceState::Megjelenites: return D3D12_RESOURCE_STATE_PRESENT;
    }
    throw std::invalid_argument("Unsupported RHI resource state");
}

void ThrowHr(HRESULT hr, const char* expr, const char* file, int line) {
    std::string msg = std::format("{} failed: HRESULT 0x{:08X} at {}:{}", expr, (unsigned)hr, file, line);
    SZ_ERROR("RHI", "{}", msg);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG) throw DeviceRemovedError(msg);
    throw RhiError(msg);
}

namespace {
std::string Narrow(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER bar{};
    bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; bar.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    bar.Transition.pResource = r; bar.Transition.StateBefore = a; bar.Transition.StateAfter = b; bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    return bar;
}
D3D12_RESOURCE_DESC BufferDesc(u64 size) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = size; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1;
    d.Format = DXGI_FORMAT_UNKNOWN; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = D3D12_RESOURCE_FLAG_NONE;
    return d;
}
}

std::unique_ptr<Device> Device::Create(const DeviceDesc& desc) {
    std::unique_ptr<Device> d(new Device());
    d->Init(desc);
    return d;
}

void Device::Init(const DeviceDesc& desc) {
    UINT factoryFlags = 0;
    if (desc.enableDebugLayer) {
        ComPtr<ID3D12Debug> dbg;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) {
            dbg->EnableDebugLayer(); factoryFlags |= DXGI_CREATE_FACTORY_DEBUG; m_info.debugLayer = true;
            ComPtr<ID3D12Debug1> dbg1;
            if (desc.enableGpuValidation && SUCCEEDED(dbg.As(&dbg1))) { dbg1->SetEnableGPUBasedValidation(TRUE); SZ_WARN("RHI", "GPU-based validation enabled (slow)"); }
        } else SZ_WARN("RHI", "Debug layer requested but not available (install 'Graphics Tools' optional feature)");
    }
    // DRED settings must be applied BEFORE the D3D12 device is created.
    ComPtr<ID3D12DeviceRemovedExtendedDataSettings> dredSettings;
    if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dredSettings)))){
        dredSettings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        if(desc.enableDebugLayer)dredSettings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    }
    SZ_HR(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory)));

    BOOL tearing = FALSE;
    if (SUCCEEDED(m_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing)))) m_info.allowTearing = tearing;

    ComPtr<IDXGIAdapter4> chosen;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter4> a;
        if (m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC3 ad{}; a->GetDesc3(&ad);
        bool software = (ad.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE) != 0;
        bool dx12 = !software && SUCCEEDED(D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr));
        SZ_INFO("RHI", "Adapter {}: {} | VRAM {} MB | {}{}", i, Narrow(ad.Description), ad.DedicatedVideoMemory >> 20, software ? "software " : "", dx12 ? "D3D12 FL12_0 ok" : "not usable");
        if (dx12 && !chosen && (desc.adapterIndex < 0 || (int)i == desc.adapterIndex)) {
            chosen = a; m_info.name = Narrow(ad.Description); m_info.dedicatedVideoMemory = ad.DedicatedVideoMemory; m_info.vendorId = ad.VendorId;
        }
    }
    if (!chosen) throw RhiError("No DirectX 12 capable GPU found (need feature level 12_0)");
    SZ_HR(D3D12CreateDevice(chosen.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_device)));
    m_device->SetName(L"SzDevice");

    if (m_info.debugLayer) {
        ComPtr<ID3D12InfoQueue> iq;
        if (SUCCEEDED(m_device.As(&iq))) {
            iq->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
            if (IsDebuggerPresent()) iq->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
        }
    }

    D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_6};
    if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm)))) sm.HighestShaderModel = D3D_SHADER_MODEL_6_0;
    m_info.shaderModel = sm.HighestShaderModel;
    m_info.maxShaderModel = std::format("{}_{}", (int)(sm.HighestShaderModel >> 4) & 0xF, (int)sm.HighestShaderModel & 0xF);
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{}; if (SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5)))) m_info.raytracingTier = (int)o5.RaytracingTier / 10;
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7{}; if (SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &o7, sizeof(o7)))) m_info.meshShaderTier = (int)o7.MeshShaderTier / 10;
    SZ_INFO("RHI", "Using '{}' | shader model {} | ray tracing tier {} | mesh shader tier {} | tearing {} | debug layer {}",
            m_info.name, m_info.maxShaderModel, m_info.raytracingTier, m_info.meshShaderTier, m_info.allowTearing, m_info.debugLayer);

    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    SZ_HR(m_device->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_queue)));
    m_queue->SetName(L"SzDirectQueue");
    SZ_HR(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent) throw RhiError("CreateEvent failed");

    D3D12MA::ALLOCATOR_DESC ad{}; ad.pDevice = m_device.Get(); ad.pAdapter = chosen.Get();
    SZ_HR(D3D12MA::CreateAllocator(&ad, &m_allocator));

    m_rtv.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 256, false, L"SzRtvHeap");
    m_dsv.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 64, false, L"SzDsvHeap");
    m_srv.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4096, true, L"SzSrvHeap");

    for (UINT i = 0; i < kFramesInFlight; ++i) {
        Frame& f = m_frames[i];
        SZ_HR(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.allocator)));
        D3D12MA::ALLOCATION_DESC alloc{}; alloc.HeapType = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bd = BufferDesc(kUploadRingSize);
        SZ_HR(m_allocator->CreateResource(&alloc, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, &f.uploadAlloc, IID_PPV_ARGS(&f.uploadRes)));
        f.uploadRes->SetName(L"SzUploadRing");
        D3D12_RANGE none{0, 0}; void* p = nullptr;
        SZ_HR(f.uploadRes->Map(0, &none, &p));
        f.uploadCpu = static_cast<u8*>(p);
    }
    SZ_HR(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_frames[0].allocator.Get(), nullptr, IID_PPV_ARGS(&m_cmd)));
    SZ_HR(m_cmd->Close());

    // GPU frame timings: two timestamps per frame slot. Optional; failing here only disables the readout.
    if (SUCCEEDED(m_queue->GetTimestampFrequency(&m_tsFrequency)) && m_tsFrequency) {
        const D3D12_QUERY_HEAP_DESC queries{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, kFramesInFlight * kQueriesPerFrame, 0};
        const HRESULT heapResult = m_device->CreateQueryHeap(&queries, IID_PPV_ARGS(&m_tsHeap));
        if (FAILED(heapResult)) {
            SZ_WARN("RHI", "GPU timing query heap failed: 0x{:08X}", static_cast<unsigned>(heapResult));
        } else {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC ts = BufferDesc(kFramesInFlight * kQueriesPerFrame * sizeof(UINT64));
            const HRESULT bufferResult = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &ts,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_tsReadback));
            if (FAILED(bufferResult)) {
                SZ_WARN("RHI", "GPU timing readback buffer failed: 0x{:08X}", static_cast<unsigned>(bufferResult));
                m_tsHeap.Reset();
            } else {
                D3D12_RANGE none{0, 0};
                void* mapped = nullptr;
                const HRESULT mapResult = m_tsReadback->Map(0, &none, &mapped);
                if (FAILED(mapResult)) {
                    SZ_WARN("RHI", "GPU timing readback map failed: 0x{:08X}", static_cast<unsigned>(mapResult));
                    m_tsHeap.Reset();
                } else {
                    m_tsCpu = static_cast<u8*>(mapped);
                }
            }
        }
    }
    SZ_INFO("RHI", "GPU timing: {} Hz, heap {}", m_tsFrequency, m_tsHeap ? "on" : "off");
}

Device::~Device() {
    if (!m_device) return;
    try { WaitIdle(); } catch (...) {}
    ProcessDeferred(true);
    for (auto& f : m_frames) { if (f.uploadRes) f.uploadRes->Unmap(0, nullptr); f.uploadRes.Reset(); if (f.uploadAlloc) f.uploadAlloc->Release(); }
    if (m_tsReadback) { if (m_tsCpu) m_tsReadback->Unmap(0, nullptr); m_tsReadback.Reset(); }
    if (m_allocator) m_allocator->Release();
    if (m_fenceEvent) CloseHandle(m_fenceEvent);
}

void Device::CheckDeviceRemoved() const {
    if(!m_device)return;
    const HRESULT r=m_device->GetDeviceRemovedReason();
    if(SUCCEEDED(r))return;
    if(!m_reportedRemoval){
        m_reportedRemoval=true;
        SZ_ERROR("DRED","Device removed: 0x{:08X}",(unsigned)r);
        ComPtr<ID3D12DeviceRemovedExtendedData> dred;
        if(SUCCEEDED(m_device.As(&dred))){
            D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT crumbs{};
            if(SUCCEEDED(dred->GetAutoBreadcrumbsOutput(&crumbs))){
                unsigned count=0;
                for(auto* n=crumbs.pHeadAutoBreadcrumbNode;n&&count<32;n=n->pNext,++count){
                    const UINT done=n->pLastBreadcrumbValue?*n->pLastBreadcrumbValue:0;
                    const int next=n->pCommandHistory&&done<n->BreadcrumbCount?int(n->pCommandHistory[done]):-1;
                    SZ_ERROR("DRED","Command list {}: completed {}/{}; next operation {}",n->pCommandListDebugNameA?n->pCommandListDebugNameA:"unnamed",done,n->BreadcrumbCount,next);
                }
            }
            D3D12_DRED_PAGE_FAULT_OUTPUT fault{};
            if(SUCCEEDED(dred->GetPageFaultAllocationOutput(&fault))){
                SZ_ERROR("DRED","Page fault GPU VA 0x{:X}",fault.PageFaultVA);
                auto report=[](const char* kind,const D3D12_DRED_ALLOCATION_NODE* n){
                    for(unsigned i=0;n&&i<32;n=n->pNext,++i)
                        SZ_ERROR("DRED","{} allocation {} type {}",kind,n->ObjectNameA?n->ObjectNameA:"unnamed",int(n->AllocationType));
                };
                report("Live",fault.pHeadExistingAllocationNode);
                report("Recently freed",fault.pHeadRecentFreedAllocationNode);
            }
        }
        ComPtr<ID3D12InfoQueue> iq;
        if(SUCCEEDED(m_device.As(&iq))){
            const auto count=iq->GetNumStoredMessages();
            const auto start=count>100?count-100:0;
            for(UINT64 i=start;i<count;++i){
                SIZE_T bytes=0;
                if(FAILED(iq->GetMessage(i,nullptr,&bytes))||!bytes)continue;
                std::vector<uint64_t> data((bytes+7)/8);
                auto* msg=reinterpret_cast<D3D12_MESSAGE*>(data.data());
                if(SUCCEEDED(iq->GetMessage(i,msg,&bytes))&&msg->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)
                    SZ_ERROR("DX12 validation","{}",msg->pDescription);
            }
        }
    }
    throw DeviceRemovedError(std::format("GPU device removed, reason 0x{:08X}",(unsigned)r));
}

void Device::WaitForFence(u64 value) {
    const auto completed=m_fence->GetCompletedValue();
    // UINT64_MAX denotes device removal, not a successfully completed fence.
    if(completed==UINT64_MAX)CheckDeviceRemoved();
    if(completed>=value)return;
    SZ_HR(m_fence->SetEventOnCompletion(value, m_fenceEvent));
    if(WaitForSingleObject(m_fenceEvent,INFINITE)!=WAIT_OBJECT_0)throw RhiError("GPU fence wait failed");
    CheckDeviceRemoved();
}

void Device::WaitIdle() {
    ++m_fenceCounter;
    SZ_HR(m_queue->Signal(m_fence.Get(), m_fenceCounter));
    WaitForFence(m_fenceCounter);
}

void Device::ProcessDeferred(bool all) {
    u64 done = all ? ~0ull : m_fence->GetCompletedValue();
    while (!m_deferred.empty() && m_deferred.front().fenceValue <= done) { auto fn = std::move(m_deferred.front().fn); m_deferred.pop_front(); fn(); }
}
void Device::DeferRelease(std::function<void()> fn) { m_deferred.push_back({m_fenceCounter + 1, std::move(fn)}); }

void Device::BeginFrame() {
    SZ_ASSERT(!m_inFrame, "BeginFrame called twice");
    Frame& f = m_frames[m_frameIndex];
    WaitForFence(f.fenceValue);
    ProcessDeferred(false);
    if (m_tsCpu && m_tsValid[m_frameIndex]) {
        const UINT64* stamps = reinterpret_cast<const UINT64*>(m_tsCpu) + m_frameIndex * kQueriesPerFrame;
        if (stamps[1] > stamps[0])
            m_gpuMs = 1000.0 * static_cast<double>(stamps[1] - stamps[0]) / static_cast<double>(m_tsFrequency);
        m_gpuPassTimings.clear();
        const auto& passes=m_recordedPasses[m_frameIndex];
        for(std::size_t i=0;i<passes.size();++i){
            const auto start=stamps[2+i*2],end=stamps[3+i*2];
            if(passes[i].ended && end>=start)
                m_gpuPassTimings.push_back({passes[i].name,1000.0*double(end-start)/double(m_tsFrequency)});
        }
    }
    m_recordedPasses[m_frameIndex].clear();    SZ_HR(f.allocator->Reset());
    SZ_HR(m_cmd->Reset(f.allocator.Get(), nullptr));
    if (m_tsHeap) m_cmd->EndQuery(m_tsHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * kQueriesPerFrame);
    f.uploadOffset = 0;
    ID3D12DescriptorHeap* heaps[] = {m_srv.Heap()};
    m_cmd->SetDescriptorHeaps(1, heaps);
    m_inFrame = true;
}
UINT Device::BeginGpuPass(std::string name) {
    auto& passes=m_recordedPasses[m_frameIndex];
    if(!m_inFrame||!m_tsHeap||passes.size()>=kMaxGpuPasses)return 0;
    const auto index=static_cast<UINT>(passes.size());
    passes.push_back({std::move(name),false});
    m_cmd->EndQuery(m_tsHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,m_frameIndex*kQueriesPerFrame+2+index*2);
    return index+1;
}
void Device::EndGpuPass(UINT token) {
    if(!token||!m_inFrame||!m_tsHeap)return;
    auto& passes=m_recordedPasses[m_frameIndex];
    const auto index=token-1;
    if(index>=passes.size()||passes[index].ended)return;
    m_cmd->EndQuery(m_tsHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,m_frameIndex*kQueriesPerFrame+3+index*2);
    passes[index].ended=true;
}
void Device::Submit() {
    SZ_ASSERT(m_inFrame, "Submit outside of a frame");
    if (m_tsHeap) {
        const UINT first = m_frameIndex * kQueriesPerFrame;
        auto& passes=m_recordedPasses[m_frameIndex];
        for(UINT i=0;i<passes.size();++i)if(!passes[i].ended){
            // Resolve only initialized queries even if a client forgot to end a scope.
            m_cmd->EndQuery(m_tsHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,first+3+i*2);
        }
        m_cmd->EndQuery(m_tsHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first + 1);
        m_cmd->ResolveQueryData(m_tsHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first, 2+2*static_cast<UINT>(passes.size()),
            m_tsReadback.Get(), UINT64(first) * sizeof(UINT64));
        m_tsValid[m_frameIndex] = true;
    }
    SZ_HR(m_cmd->Close());
    ID3D12CommandList* lists[] = {m_cmd.Get()};
    m_queue->ExecuteCommandLists(1, lists);
}
void Device::EndFrame() {
    ++m_fenceCounter;
    SZ_HR(m_queue->Signal(m_fence.Get(), m_fenceCounter));
    m_frames[m_frameIndex].fenceValue = m_fenceCounter;
    m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;
    ++m_frameCounter; m_inFrame = false;
    CheckDeviceRemoved();
}

UploadAllocation Device::AllocateUpload(u64 size, u64 alignment) {
    Frame& f = m_frames[m_frameIndex];
    u64 off = (f.uploadOffset + alignment - 1) & ~(alignment - 1);
    if (off + size > kUploadRingSize) throw RhiError(std::format("Per-frame upload ring exhausted ({} bytes requested)", size));
    f.uploadOffset = off + size;
    return {f.uploadCpu + off, f.uploadRes->GetGPUVirtualAddress() + off};
}

std::unique_ptr<Texture> Device::CreateTexture(const TextureDesc& d) {
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = d.width; rd.Height = d.height; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = d.format; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    if (d.renderTarget) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if (d.depthStencil) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE cv{}; cv.Format = d.format;
    if (d.depthStencil) { cv.DepthStencil.Depth = d.clearDepth; } else for (int i = 0; i < 4; ++i) cv.Color[i] = d.clearColor[i];
    D3D12MA::ALLOCATION_DESC ad{}; ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;

    std::unique_ptr<Texture> t(new Texture());
    t->m_device = this; t->m_w = d.width; t->m_h = d.height; t->m_format = d.format; t->m_state = d.initialState;
    SZ_HR(m_allocator->CreateResource(&ad, &rd, d.initialState, (d.renderTarget || d.depthStencil) ? &cv : nullptr, &t->m_alloc, IID_PPV_ARGS(&t->m_res)));
    t->m_res->SetName(d.name);
    if (d.renderTarget) { t->rtv = m_rtv.Allocate(); m_device->CreateRenderTargetView(t->m_res.Get(), nullptr, t->rtv.cpu); }
    if (d.depthStencil) { t->dsv = m_dsv.Allocate(); m_device->CreateDepthStencilView(t->m_res.Get(), nullptr, t->dsv.cpu); }
    if (d.shaderResource && !d.depthStencil) { t->srv = m_srv.Allocate(); m_device->CreateShaderResourceView(t->m_res.Get(), nullptr, t->srv.cpu); }
    return t;
}

Texture::~Texture() {
    if (!m_device) return;
    Device* dev = m_device;
    dev->DeferRelease([dev, res = m_res, alloc = m_alloc, r = rtv, d = dsv, s = srv]() mutable {
        res.Reset(); if (alloc) alloc->Release();
        dev->Rtv().Free(r); dev->Dsv().Free(d); dev->Srv().Free(s);
    });
}
void Texture::Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES s) {
    if (s == m_state) return;
    D3D12_RESOURCE_BARRIER b = rhi::Transition(m_res.Get(), m_state, s);
    cmd->ResourceBarrier(1, &b);
    m_state = s;
}
void Texture::Transition(ID3D12GraphicsCommandList* cmd, ResourceState s) {
    Transition(cmd, ToD3D12State(s));
}

Buffer::~Buffer() {
    if (!m_device) return;
    m_device->DeferRelease([res = m_res, alloc = m_alloc]() mutable { res.Reset(); if (alloc) alloc->Release(); });
}

std::unique_ptr<Buffer> Device::CreateStaticBuffer(const void* data, u64 size, D3D12_RESOURCE_STATES finalState, const wchar_t* name) {
    SZ_ASSERT(m_inFrame, "CreateStaticBuffer must be called while recording a frame");
    D3D12_RESOURCE_DESC bd = BufferDesc(size);
    std::unique_ptr<Buffer> b(new Buffer());
    b->m_device = this; b->m_size = size;
    D3D12MA::ALLOCATION_DESC dst{}; dst.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    SZ_HR(m_allocator->CreateResource(&dst, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, &b->m_alloc, IID_PPV_ARGS(&b->m_res)));
    b->m_res->SetName(name);

    D3D12MA::ALLOCATION_DESC up{}; up.HeapType = D3D12_HEAP_TYPE_UPLOAD;
    ComPtr<ID3D12Resource> staging; D3D12MA::Allocation* stagingAlloc = nullptr;
    SZ_HR(m_allocator->CreateResource(&up, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, &stagingAlloc, IID_PPV_ARGS(&staging)));
    void* p = nullptr; D3D12_RANGE none{0, 0};
    SZ_HR(staging->Map(0, &none, &p));
    std::memcpy(p, data, (size_t)size);
    staging->Unmap(0, nullptr);
    m_cmd->CopyBufferRegion(b->m_res.Get(), 0, staging.Get(), 0, size);
    D3D12_RESOURCE_BARRIER bar = Transition(b->m_res.Get(), D3D12_RESOURCE_STATE_COPY_DEST, finalState);
    m_cmd->ResourceBarrier(1, &bar);
    DeferRelease([staging, stagingAlloc]() mutable { staging.Reset(); stagingAlloc->Release(); });
    return b;
}
} // namespace sz::rhi
