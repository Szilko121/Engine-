#pragma once
// ===========================================================================
// SSAORenderer.hpp  –  Screen Space Ambient Occlusion renderer
// HBAO+ közelítés, Fibonacci-spirál kernel, bilaterális blur, TAO
// Saját RS: b0, space7
// ===========================================================================

#include <d3d12.h>
#include <wrl/client.h>
#include <glm/glm.hpp>
#include <array>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

struct SSAOSettings
{
    float Radius         = 0.6f;   // view-space sugarú (méter)
    float Bias           = 0.025f; // önelzárás-kerülés
    float Intensity      = 1.5f;   // AO erő szorzó
    int   SampleCount    = 24;     // mintavételek száma (4–32)
    float NoiseScale     = 4.0f;   // zaj tile méret (px)
    bool  BlurEnabled    = true;
    bool  TemporalBlend  = true;
    float TemporalAlpha  = 0.15f;  // 1.0=nincs blend, 0.1=erős stabilitás
};

class SSAORenderer
{
public:
    SSAOSettings Settings{};

    bool Init(ID3D12Device* device,
              UINT width, UINT height,
              DXGI_FORMAT depthFormat = DXGI_FORMAT_R32_FLOAT);

    // Render: AO pass. Hívd a G-buffer feltöltése után, forward pass előtt.
    // depthSrv, normalSrv: a scene depth/normal SRV GPU handle-jei
    void Render(ID3D12GraphicsCommandList* cmd,
                const glm::mat4& proj,
                const glm::mat4& view,
                float totalTime);

    // Az AO result textúra SRV handleje (utána lehet alkalmazni a lighting-ra)
    D3D12_GPU_DESCRIPTOR_HANDLE GetAOSrv() const { return m_AOSrv; }

    bool IsInitialized() const { return m_Initialized; }
    void Shutdown();

private:
    struct SSAOCB
    {
        glm::mat4 Proj;
        glm::mat4 InvProj;
        glm::mat4 ProjView;
        glm::vec4 AOParams;    // x=radius, y=bias, z=intensity, w=sampleCount
        glm::vec4 NoiseParams; // x=noiseScale, y=time, zw=unused
        glm::vec4 Viewport;    // xy=size, zw=invSize
    };

    bool CreateRootSignature(ID3D12Device* device);
    bool CreatePSOs(ID3D12Device* device);
    bool CreateBuffers(ID3D12Device* device, UINT width, UINT height);
    bool CreateNoiseTexture(ID3D12Device* device);
    void UploadCB(const glm::mat4& proj, const glm::mat4& view, float time);

    ComPtr<ID3D12RootSignature>  m_RS;
    ComPtr<ID3D12PipelineState>  m_SSAO_PSO;
    ComPtr<ID3D12PipelineState>  m_Blur_PSO;

    // AO result rendertarget
    ComPtr<ID3D12Resource>       m_AOTex;
    ComPtr<ID3D12Resource>       m_AOTexHistory;
    D3D12_GPU_DESCRIPTOR_HANDLE  m_AOSrv{};

    // Noise texture (4×4 kék-zaj tile, R8_UNORM)
    ComPtr<ID3D12Resource>       m_NoiseTex;
    ComPtr<ID3D12Resource>       m_NoiseUpload;

    // Constant buffer
    ComPtr<ID3D12Resource>       m_CB;
    SSAOCB*                      m_MappedCB = nullptr;

    // Descriptor heap (SRV+RTV)
    ComPtr<ID3D12DescriptorHeap> m_SrvHeap;
    ComPtr<ID3D12DescriptorHeap> m_RtvHeap;

    UINT  m_Width  = 0;
    UINT  m_Height = 0;
    bool  m_Initialized = false;
};

} // namespace MyEngine
