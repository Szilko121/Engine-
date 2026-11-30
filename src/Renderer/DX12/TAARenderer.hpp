#pragma once
// ===========================================================================
// TAARenderer.hpp  –  Temporal anti-aliasing accumulate pass
//
// Two ping-pong HDR history targets. Each frame the resolved scene colour is
// reprojected with the motion vectors and blended into the history; the caller
// then copies Output() back into the scene colour resource that the tone
// mapper samples.
//
// D3D12 allows a single CBV/SRV/UAV heap per draw, so this pass owns one heap
// holding both history targets and copies of the scene colour/motion views.
// One instance per view: history and descriptors must never be shared between
// the main camera and the editor previews.
// ===========================================================================

#include <d3d12.h>
#include <wrl/client.h>
#include <glm/glm.hpp>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

class TAARenderer
{
public:
    // (Re)creates the history targets when the size differs. Safe to call per frame.
    bool Init(ID3D12Device* device, UINT width, UINT height);
    void Shutdown();

    bool IsInitialized() const { return m_Initialized; }
    UINT Width() const { return m_Width; }
    UINT Height() const { return m_Height; }

    // sceneOrigin/sceneSize describe the rendered viewport inside the target so
    // viewport-relative motion vectors map back to texture pixels. sceneColor is
    // the resource behind descriptor 0 of sceneHeap (used for cache validation).
    void Render(ID3D12GraphicsCommandList* cmd, ID3D12DescriptorHeap* sceneHeap,
                ID3D12Resource* sceneColor,
                const glm::vec2& sceneOrigin, const glm::vec2& sceneSize,
                const glm::vec2& jitter, const glm::vec2& previousJitter,
                bool reset, float blendFloor = 0.08f);

    // Texture written by the last Render call (left in RENDER_TARGET state).
    ID3D12Resource* Output() const { return m_History[m_LastWritten].Get(); }

    // Drops the accumulated history without releasing any resource, so it is
    // safe to call while frames are in flight.
    void RequestReset() { m_ResetFrames = 2; m_Write = 0; }

private:
    bool CreateRootSignature(ID3D12Device* device);
    bool CreatePipeline(ID3D12Device* device);
    bool CreateTargets(ID3D12Device* device, UINT width, UINT height);
    void ReleaseTargets();
    void RetireTargets();
    void SyncSceneViews(ID3D12DescriptorHeap* sceneHeap, ID3D12Resource* sceneColor);

    struct Constants
    {
        glm::vec4 sceneRect{};
        glm::vec4 textureSize{};
        glm::vec4 params{};
        glm::vec4 jitter{};
    };

    ComPtr<ID3D12Device>          m_Device;
    ComPtr<ID3D12RootSignature>   m_RootSignature;
    ComPtr<ID3D12PipelineState>   m_Pipeline;
    ComPtr<ID3D12Resource>        m_History[2];
    ComPtr<ID3D12Resource>        m_ConstantsUpload;
    ComPtr<ID3D12DescriptorHeap>  m_RtvHeap;
    ComPtr<ID3D12DescriptorHeap>  m_SrvHeap;
    Constants*                    m_Mapped = nullptr;

    // Target generations that may still be referenced by command lists already
    // recorded but not retired by the device. Released only after later frames.
    struct RetiredTargets
    {
        ComPtr<ID3D12Resource>       history[2];
        ComPtr<ID3D12Resource>       constants;
        ComPtr<ID3D12DescriptorHeap> rtv;
        ComPtr<ID3D12DescriptorHeap> srv;
    };
    std::vector<RetiredTargets> m_Retired;

    // Descriptor slots inside m_SrvHeap.
    static constexpr UINT kHistorySlot = 0;   // history[0], history[1]
    static constexpr UINT kSceneColorSlot = 2;
    static constexpr UINT kSceneMotionSlot = 3;

    ID3D12DescriptorHeap* m_SceneHeap = nullptr;
    ID3D12Resource*       m_SceneColor = nullptr;
    UINT m_RtvStride = 0;
    UINT m_SrvStride = 0;
    UINT m_Width = 0;
    UINT m_Height = 0;
    UINT m_Write = 0;
    UINT m_LastWritten = 0;
    int  m_ResetFrames = 0;
    bool m_Initialized = false;
};

} // namespace MyEngine
