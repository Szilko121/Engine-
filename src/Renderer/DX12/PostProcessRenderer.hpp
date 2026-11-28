#pragma once
// ===========================================================================
// PostProcessRenderer.hpp  –  GTA VI-szintű post-processing pipeline
// Bloom, DoF, Motion Blur, Chromatic Aberration, Film Grain, Color Grade
// ===========================================================================

#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <glm/glm.hpp>
#include <array>

namespace MyEngine
{

struct PostProcessSettings
{
    // Exposure
    float EV100         = 0.0f;   // Exposure Value
    float AutoExpSpeed  = 0.5f;
    float MinEV         = -4.0f;
    float MaxEV         =  8.0f;

    // Depth of Field (Bokeh)
    bool  DOFEnabled    = true;
    float FocusDistance = 8.0f;   // méter
    float FocusRange    = 3.5f;   // méter (élességi mélység)
    float MaxBlurRadius = 14.0f;  // pixel
    float BokehBlades   = 6.0f;   // 0=kör, 6=hatszög

    // Bloom
    bool  BloomEnabled  = true;
    float BloomIntensity= 0.08f;
    float BloomThreshold= 1.0f;   // HDR küszöb
    float BloomDirt     = 0.12f;
    float BloomKnee     = 0.5f;

    // Motion Blur
    bool  MotionBlurEnabled = true;
    float MotionBlurStrength= 0.65f;

    // Post-color grading
    float Saturation    = 1.10f;
    float Contrast      = 1.08f;
    float Lift          = 0.0f;
    float Gain          = 1.0f;

    // Lens effects
    float ChromaticAberration = 0.004f;
    float LensDistortion      = 0.03f;
    float VignettePower       = 1.8f;
    float VignetteSize        = 1.3f;

    // Film grain
    float GrainAmount   = 0.025f;
    float GrainSize     = 1.5f;
};

class PostProcessRenderer
{
public:
    PostProcessSettings Settings;

    bool Init(DX12Context& ctx, ID3D12Device* device,
              ID3D12RootSignature* postRootSig, UINT width, UINT height,
              UINT sampleCount);
    void Shutdown();
    void Resize(ID3D12Device* device, UINT width, UINT height);

    // Végrehajtja a teljes PP láncolatot
    // sceneHDRSrv = a már renderelt FP16 jelenet SRV-je
    // outputRTV   = a végső swap-chain RTV
    void Execute(ID3D12GraphicsCommandList* cmd,
                 ID3D12DescriptorHeap* sceneSrvHeap,
                 D3D12_CPU_DESCRIPTOR_HANDLE outputRTV,
                 D3D12_CPU_DESCRIPTOR_HANDLE depthRTV,
                 const glm::mat4& viewProj,
                 const glm::mat4& prevViewProj,
                 const glm::vec3& cameraPos,
                 float deltaTime,
                 float totalTime);

    bool WireframeEnabled = false;

private:
    void BuildPSOs(ID3D12Device* device, UINT sampleCount);
    void CreateRenderTargets(ID3D12Device* device, UINT width, UINT height);
    void UploadCB(const glm::mat4& viewProj, const glm::mat4& prevVP,
                  const glm::vec3& camPos, float totalTime);

    // PSO-k
    ComPtr<ID3D12PipelineState> m_PostPSO;         // Teljes PP (DoF, MB, CA, grain, vignette)
    ComPtr<ID3D12PipelineState> m_BloomExtractPSO; // Bloom threshold extract
    ComPtr<ID3D12PipelineState> m_BloomDownPSO;    // Kawase downsample
    ComPtr<ID3D12PipelineState> m_BloomUpPSO;      // Kawase upsample

    ComPtr<ID3D12RootSignature> m_OwnPostRootSig;  // saját root signature
    ID3D12RootSignature*        m_PostRootSig = nullptr;

    // Bloom intermediate targets (mip chain)
    static constexpr int kBloomMips = 5;
    ComPtr<ID3D12Resource>   m_BloomTargets[kBloomMips];
    D3D12_CPU_DESCRIPTOR_HANDLE m_BloomRTVs[kBloomMips]{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_BloomSRVs[kBloomMips]{};

    // Constant buffer
    ComPtr<ID3D12Resource>   m_PostCB;
    void*                    m_MappedPostCB = nullptr;

    // Descriptor heap (SRV)
    ComPtr<ID3D12DescriptorHeap> m_SrvHeap;
    UINT m_SrvDescSize = 0;

    // Lens dirt textúra (procedurális)
    ComPtr<ID3D12Resource> m_LensDirtTexture;

    UINT m_Width  = 0;
    UINT m_Height = 0;
    bool m_Initialized = false;
};

} // namespace MyEngine
