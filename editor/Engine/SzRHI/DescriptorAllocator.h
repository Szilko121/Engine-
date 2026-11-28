#pragma once
#include "SzRHI/D3D12Common.h"

namespace sz::rhi {
struct DescriptorHandle {
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};   // valid only for shader-visible heaps
    UINT index = UINT_MAX;
    bool IsValid() const { return index != UINT_MAX; }
};

// Fixed-capacity heap with a free list. Single-threaded (render thread).
class DescriptorAllocator {
public:
    void Init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT capacity, bool shaderVisible, const wchar_t* name);
    DescriptorHandle Allocate();           // throws RhiError when the heap is exhausted
    void Free(const DescriptorHandle& h);
    ID3D12DescriptorHeap* Heap() const { return m_heap.Get(); }
    UINT InUse() const { return m_next - (UINT)m_free.size(); }
    UINT Capacity() const { return m_capacity; }
private:
    ComPtr<ID3D12DescriptorHeap> m_heap;
    D3D12_CPU_DESCRIPTOR_HANDLE m_cpuStart{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_gpuStart{};
    UINT m_inc = 0, m_capacity = 0, m_next = 0;
    bool m_shaderVisible = false;
    std::vector<UINT> m_free;
};
} // namespace sz::rhi
