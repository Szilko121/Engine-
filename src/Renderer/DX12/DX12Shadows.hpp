#pragma once

#include <d3d12.h>
#include <wrl.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

class DX12Shadows
{
public:
    static constexpr UINT ShadowMapSize = 2048;
    static constexpr UINT CascadeCount = 3;

    bool Create(ID3D12Device* device);
    void BeginShadowPass(ID3D12GraphicsCommandList* cmd);
    void BindMaterial(ID3D12GraphicsCommandList* cmd, D3D12_GPU_VIRTUAL_ADDRESS materialTexels,
                      glm::vec4 maskParameters, bool twoSided, bool vertexCoverage,bool instanced=false) const;
    void BindCascade(ID3D12GraphicsCommandList* cmd, UINT cascade);
    void EndShadowPass(ID3D12GraphicsCommandList* cmd);

    glm::mat4 GetLightViewProj(const glm::vec3& incomingLightDir, const glm::vec3& center, float radius, bool legacyProjection=false) const;

    D3D12_GPU_DESCRIPTOR_HANDLE GetShadowSrvGpu() const { return m_ShadowSrvGpu; }
    ID3D12DescriptorHeap* GetSrvHeap() const { return m_SrvHeap.Get(); }
    ID3D12Resource* GetShadowResource() const { return m_ShadowMap.Get(); }
    ID3D12PipelineState* GetShadowPSO() const { return m_ShadowPSO.Get(); }
    ID3D12RootSignature* GetShadowRootSig() const { return m_ShadowRootSig.Get(); }

private:
    ComPtr<ID3D12Resource>       m_ShadowMap;
    ComPtr<ID3D12DescriptorHeap> m_DsvHeap;
    ComPtr<ID3D12DescriptorHeap> m_SrvHeap;
    ComPtr<ID3D12RootSignature>  m_ShadowRootSig;
    ComPtr<ID3D12PipelineState>  m_ShadowPSO;
    ComPtr<ID3D12PipelineState>  m_ShadowTwoSidedPSO;
    ComPtr<ID3D12PipelineState>  m_InstancedPSO,m_InstancedTwoSidedPSO;

    D3D12_CPU_DESCRIPTOR_HANDLE m_ShadowDsv[CascadeCount]{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_ShadowSrvGpu{};
    D3D12_CPU_DESCRIPTOR_HANDLE m_ShadowSrvCpu{};
};

} // namespace MyEngine
