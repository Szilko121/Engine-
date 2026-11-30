#pragma once
#include "Renderer/DX12/DX12Context.hpp"
#include <glm/glm.hpp>
#include <array>
#include <vector>

namespace MyEngine {
class TAARenderer {
public:
    bool Init(ID3D12Device* device,UINT width,UINT height,UINT frame,
              ID3D12Resource* color,ID3D12Resource* motion,ID3D12Resource* geometry);
    void Shutdown();
    bool IsInitialized() const{return m_Initialized;}
    UINT Width()const{return m_Width;}
    UINT Height()const{return m_Height;}
    bool Render(ID3D12GraphicsCommandList* cmd,const glm::vec2& sceneOrigin,
                const glm::vec2& sceneSize,bool reset,bool stationaryView,float blendFloor=.08f);
    // Render leaves the output in RT state; CopyIntoSceneOutput returns it to PS SRV.
    ID3D12Resource* Output()const{return m_History[m_LastWritten].Get();}
    void RequestReset(){m_ResetFrames=2;m_Write=0;}
private:
    bool CreateRootSignature(ID3D12Device* device);
    bool CreatePipeline(ID3D12Device* device);
    bool CreateTargets(ID3D12Device* device,UINT width,UINT height);
    void ReleaseTargets();
    void RetireTargets(UINT frame);
    struct Constants{glm::vec4 sceneRect{},textureSize{},params{},viewportBounds{},historyControls{};};
    static_assert(sizeof(Constants)==80);
    ComPtr<ID3D12Device> m_Device;
    ComPtr<ID3D12RootSignature> m_RootSignature;
    ComPtr<ID3D12PipelineState> m_Pipeline;
    ComPtr<ID3D12Resource> m_History[2];
    std::array<ComPtr<ID3D12Resource>,3> m_Scene;
    ComPtr<ID3D12DescriptorHeap> m_RtvHeap,m_SrvHeap;
    struct RetiredTargets{
        ComPtr<ID3D12Resource> history[2];
        std::array<ComPtr<ID3D12Resource>,3> scene;
        ComPtr<ID3D12DescriptorHeap> rtv,srv;
    };
    // A slot is recycled only after the owning queue's frame fence completed.
    std::array<std::vector<RetiredTargets>,DX12Context::FrameCount> m_Retired;
    UINT m_LastFrame=UINT_MAX;
    static constexpr UINT kHistorySlot=0,kSceneColorSlot=2;
    UINT m_RtvStride=0,m_SrvStride=0,m_Width=0,m_Height=0,m_Write=0,m_LastWritten=0;
    int m_ResetFrames=0;
    bool m_Initialized=false;
};
}
