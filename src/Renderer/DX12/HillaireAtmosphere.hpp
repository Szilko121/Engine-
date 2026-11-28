#pragma once

#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <d3d12.h>
#include <wrl.h>
#include <glm/glm.hpp>
#include <cstdint>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

// Hillaire (Bruneton precomputed atmospheric scattering) LUT generation and
// sky rendering integration for the legacy DX12 pipeline.
// LUT dimensions (pinned, match ThirdParty/UnrealEngineSkyAtmosphere):
//   Transmittance:   256 x 64
//   Irradiance:      64 x 16
//   Single scatter:  256 x 32 (nu*mu_s x r, stored as 2D)
//   Multiple scatter:32 x 32
//   Sky view:        192 x 108
//   Camera volumes:  32 x 32 x 32 (Texture3D)

class HillaireAtmosphere
{
public:
    HillaireAtmosphere() = default;
    ~HillaireAtmosphere() = default;

    // Initialize device, compile compute shaders, allocate LUT textures and
    // generate all LUTs. Call once after DX12 device creation.
    bool Init(ID3D12Device* device, ID3D12CommandQueue* cmdQueue);

    // Release all resources.
    void Shutdown();

    // Bind LUT textures and atmosphere constants for sky rendering.
    // Call from the sky pixel shader root signature binding point.
    void BindSky(ID3D12GraphicsCommandList* cmdList,
                 UINT transmittanceSlot,
                 UINT irradianceSlot,
                 UINT scatteringSlot,
                 UINT cbvSlot) const;

    // Update atmosphere constants (sun direction, parameters, etc.).
    // Call once per frame before BindSky.
    void UpdateConstants(const glm::vec3& sunDirection,
                         const glm::vec3& solarIrradiance,
                         float sunAngularRadius,
                         float bottomRadiusKm,
                         float topRadiusKm,
                         float rayleighScaleHeight,
                         float rayleighScattering,
                         float mieScaleHeight,
                         float mieScattering,
                         float mieExtinction,
                         float mieAbsorption,
                         float miePhaseG,
                         float groundAlbedo);

    // SRV handles for the LUT textures (for manual binding).
    ID3D12DescriptorHeap* GetSRVHeap() const { return m_SrvHeap.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE GetTransmittanceSRV() const { return m_TransmittanceSrvGpu; }
    D3D12_GPU_DESCRIPTOR_HANDLE GetIrradianceSRV() const { return m_IrradianceSrvGpu; }
    D3D12_GPU_DESCRIPTOR_HANDLE GetScatteringSRV() const { return m_ScatteringSrvGpu; }

    bool IsReady() const { return m_Ready; }

private:
    bool CreateLUTTextures(ID3D12Device* device);
    bool GenerateTransmittanceLUT(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);
    bool GenerateIrradianceLUT(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);
    bool GenerateSingleScatterLUT(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);
    bool GenerateMultipleScatterLUT(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);
    bool GenerateSkyViewLUT(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);
    bool GenerateCameraVolumes(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList);

    bool CompileComputeShader(ID3D12Device* device,
                              const char* shaderSource,
                              const wchar_t* entryPoint,
                              ComPtr<IDxcBlob>& outBlob);

    bool CreateComputePSO(ID3D12Device* device,
                          ID3DBlob* csBlob,
                          ID3D12RootSignature* rootSig,
                          ComPtr<ID3D12PipelineState>& outPSO);

    // LUT textures and views
    ComPtr<ID3D12Resource> m_TransmittanceTex;
    ComPtr<ID3D12Resource> m_IrradianceTex;
    ComPtr<ID3D12Resource> m_ScatteringTex;   // 2D: 256x32 (nu*mu_s x r)
    ComPtr<ID3D12Resource> m_MultipleScatterTex;
    ComPtr<ID3D12Resource> m_SkyViewTex;
    ComPtr<ID3D12Resource> m_CameraScatterVol; // Texture3D 32x32x32
    ComPtr<ID3D12Resource> m_CameraTransmitVol; // Texture3D 32x32x32

    ComPtr<ID3D12DescriptorHeap> m_SrvHeap;
    D3D12_GPU_DESCRIPTOR_HANDLE m_TransmittanceSrvGpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_IrradianceSrvGpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_ScatteringSrvGpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_MultipleScatterSrvGpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_SkyViewSrvGpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_CameraScatterVolSrvGpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE m_CameraTransmitVolSrvGpu{};

    // Compute shaders (IDxcBlob from DXC)
    ComPtr<IDxcBlob> m_CS_Transmittance;
    ComPtr<IDxcBlob> m_CS_Irradiance;
    ComPtr<IDxcBlob> m_CS_SingleScatter;
    ComPtr<IDxcBlob> m_CS_MultipleScatter;
    ComPtr<IDxcBlob> m_CS_SkyView;
    ComPtr<IDxcBlob> m_CS_CameraVolumes;

    ComPtr<ID3D12RootSignature> m_ComputeRootSig;
    ComPtr<ID3D12PipelineState> m_PSO_Transmittance;
    ComPtr<ID3D12PipelineState> m_PSO_Irradiance;
    ComPtr<ID3D12PipelineState> m_PSO_SingleScatter;
    ComPtr<ID3D12PipelineState> m_PSO_MultipleScatter;
    ComPtr<ID3D12PipelineState> m_PSO_SkyView;
    ComPtr<ID3D12PipelineState> m_PSO_CameraVolumes;

    // LUT dimensions
    static constexpr UINT kTransWidth = 256;
    static constexpr UINT kTransHeight = 64;
    static constexpr UINT kIrradWidth = 64;
    static constexpr UINT kIrradHeight = 16;
    static constexpr UINT kScatterWidth = 256; // nu(8) * mu_s(32)
    static constexpr UINT kScatterHeight = 32; // r
    static constexpr UINT kMultiScatterRes = 32;
    static constexpr UINT kSkyViewWidth = 192;
    static constexpr UINT kSkyViewHeight = 108;
    static constexpr UINT kCameraVolRes = 32;

    bool m_Ready = false;
};

} // namespace MyEngine
