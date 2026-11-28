#include "SzRHI/DescriptorAllocator.h"

namespace sz::rhi {
void DescriptorAllocator::Init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT capacity, bool shaderVisible, const wchar_t* name) {
    D3D12_DESCRIPTOR_HEAP_DESC d{};
    d.Type = type; d.NumDescriptors = capacity; d.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    SZ_HR(device->CreateDescriptorHeap(&d, IID_PPV_ARGS(&m_heap)));
    m_heap->SetName(name);
    m_cpuStart = m_heap->GetCPUDescriptorHandleForHeapStart();
    if (shaderVisible) m_gpuStart = m_heap->GetGPUDescriptorHandleForHeapStart();
    m_inc = device->GetDescriptorHandleIncrementSize(type);
    m_capacity = capacity; m_shaderVisible = shaderVisible; m_next = 0; m_free.clear();
}

DescriptorHandle DescriptorAllocator::Allocate() {
    UINT idx;
    if (!m_free.empty()) { idx = m_free.back(); m_free.pop_back(); }
    else if (m_next < m_capacity) idx = m_next++;
    else throw RhiError("Descriptor heap exhausted");
    DescriptorHandle h;
    h.index = idx; h.cpu.ptr = m_cpuStart.ptr + (SIZE_T)idx * m_inc;
    if (m_shaderVisible) h.gpu.ptr = m_gpuStart.ptr + (UINT64)idx * m_inc;
    return h;
}
void DescriptorAllocator::Free(const DescriptorHandle& h) { if (h.IsValid()) m_free.push_back(h.index); }
} // namespace sz::rhi
