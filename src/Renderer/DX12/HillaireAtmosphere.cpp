#include "Renderer/DX12/HillaireAtmosphere.hpp"
#include "Core/PackagedPath.hpp"
#include <iostream>
#include <stdexcept>
#include <cstring>
#include <fstream>

namespace MyEngine
{

namespace
{
    constexpr float kBottomRadius = 6360.0f;
    constexpr float kTopRadius = 6420.0f;
    constexpr float kRayleighScaleHeight = 8.0f;
    constexpr float kMieScaleHeight = 1.2f;
    constexpr float kSunAngularRadius = 0.00935f;

    constexpr float kRayleighWidth0 = 1e30f;
    constexpr float kRayleighExpTerm0 = 1.0f;
    constexpr float kRayleighExpScale0 = -1.0f / kRayleighScaleHeight;
    constexpr float kRayleighLinearTerm0 = 0.0f;
    constexpr float kRayleighConstantTerm0 = 0.0f;
    constexpr float kRayleighWidth1 = 0.0f;
    constexpr float kRayleighExpTerm1 = 0.0f;
    constexpr float kRayleighExpScale1 = 0.0f;
    constexpr float kRayleighLinearTerm1 = 0.0f;
    constexpr float kRayleighConstantTerm1 = 0.0f;

    constexpr float kMieWidth0 = 1e30f;
    constexpr float kMieExpTerm0 = 1.0f;
    constexpr float kMieExpScale0 = -1.0f / kMieScaleHeight;
    constexpr float kMieLinearTerm0 = 0.0f;
    constexpr float kMieConstantTerm0 = 0.0f;
    constexpr float kMieWidth1 = 0.0f;
    constexpr float kMieExpTerm1 = 0.0f;
    constexpr float kMieExpScale1 = 0.0f;
    constexpr float kMieLinearTerm1 = 0.0f;
    constexpr float kMieConstantTerm1 = 0.0f;

    constexpr float kAbsWidth0 = 1e30f;
    constexpr float kAbsExpTerm0 = 1.0f;
    constexpr float kAbsExpScale0 = 0.0f;
    constexpr float kAbsLinearTerm0 = 0.0f;
    constexpr float kAbsConstantTerm0 = 0.0f;
    constexpr float kAbsWidth1 = 0.0f;
    constexpr float kAbsExpTerm1 = 0.0f;
    constexpr float kAbsExpScale1 = 0.0f;
    constexpr float kAbsLinearTerm1 = 0.0f;
    constexpr float kAbsConstantTerm1 = 0.0f;

    std::string ReadHlsl(const char* filename)
    {
        const auto path = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Shaders", MYENGINE_SHADER_DIR)) / filename;
        std::ifstream source(path, std::ios::binary);
        if (!source) throw std::runtime_error("Cannot open Hillaire shader: " + path.string());
        return {std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>()};
    }

    void SetComputeRootParams(ID3D12GraphicsCommandList* cmd,
                              ID3D12RootSignature* rootSig,
                              ID3D12DescriptorHeap* srvHeap,
                              D3D12_GPU_DESCRIPTOR_HANDLE srvTableGpu,
                              D3D12_GPU_DESCRIPTOR_HANDLE uavTableGpu)
    {
        cmd->SetComputeRootSignature(rootSig);
        cmd->SetDescriptorHeaps(1, &srvHeap);
        // Root param 0: CBV (set separately via SetComputeRootConstantBufferView)
        // Root param 1: SRV table
        cmd->SetComputeRootDescriptorTable(1, srvTableGpu);
        // Root param 2: UAV table
        cmd->SetComputeRootDescriptorTable(2, uavTableGpu);
    }
}

bool HillaireAtmosphere::Init(ID3D12Device* device, ID3D12CommandQueue* cmdQueue)
{
    std::wcout << L"[Hillaire] Init starting..." << std::endl;

    // Create command allocator and command list for LUT generation
    ComPtr<ID3D12CommandAllocator> cmdAllocator;
    ComPtr<ID3D12GraphicsCommandList> localCmdList;
    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&cmdAllocator))))
    {
        std::cerr << "[Hillaire] Failed to create command allocator" << std::endl;
        return false;
    }
    if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, cmdAllocator.Get(), nullptr, IID_PPV_ARGS(&localCmdList))))
    {
        std::cerr << "[Hillaire] Failed to create command list" << std::endl;
        return false;
    }
    std::wcout << L"[Hillaire] Command objects created" << std::endl;

    // ---- Descriptor heap: UAVs first (7), then SRVs (7) ----
    {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = 14; // 7 UAV + 7 SRV
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_SrvHeap))))
            return false;
        m_SrvHeap->SetName(L"Hillaire LUT Descriptor Heap");
    }

    // ---- Compile compute shaders ----
    std::wcout << L"[Hillaire] Compiling compute shaders..." << std::endl;
    if (!CompileComputeShader(device, ReadHlsl("HillaireLUTs.hlsl").c_str(), L"CS_Transmittance", m_CS_Transmittance)) { std::cerr << "[Hillaire] Failed: CS_Transmittance" << std::endl; return false; }
    std::wcout << L"[Hillaire] CS_Transmittance compiled" << std::endl;
    if (!CompileComputeShader(device, ReadHlsl("HillaireLUTs.hlsl").c_str(), L"CS_Irradiance", m_CS_Irradiance)) { std::cerr << "[Hillaire] Failed: CS_Irradiance" << std::endl; return false; }
    std::wcout << L"[Hillaire] CS_Irradiance compiled" << std::endl;
    if (!CompileComputeShader(device, ReadHlsl("HillaireLUTs.hlsl").c_str(), L"CS_SingleScatter", m_CS_SingleScatter)) { std::cerr << "[Hillaire] Failed: CS_SingleScatter" << std::endl; return false; }
    std::wcout << L"[Hillaire] CS_SingleScatter compiled" << std::endl;
    if (!CompileComputeShader(device, ReadHlsl("HillaireLUTs.hlsl").c_str(), L"CS_MultipleScatter", m_CS_MultipleScatter)) { std::cerr << "[Hillaire] Failed: CS_MultipleScatter" << std::endl; return false; }
    std::wcout << L"[Hillaire] CS_MultipleScatter compiled" << std::endl;
    if (!CompileComputeShader(device, ReadHlsl("HillaireLUTs.hlsl").c_str(), L"CS_SkyView", m_CS_SkyView)) { std::cerr << "[Hillaire] Failed: CS_SkyView" << std::endl; return false; }
    std::wcout << L"[Hillaire] CS_SkyView compiled" << std::endl;
    if (!CompileComputeShader(device, ReadHlsl("HillaireLUTs.hlsl").c_str(), L"CS_CameraVolumes", m_CS_CameraVolumes)) { std::cerr << "[Hillaire] Failed: CS_CameraVolumes" << std::endl; return false; }
    std::wcout << L"[Hillaire] CS_CameraVolumes compiled" << std::endl;

    // ---- Create compute root signature: CBV(b0) + SRV table + UAV table ----
    {
        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 1;
        srvRange.BaseShaderRegister = 0;
        srvRange.OffsetInDescriptorsFromTableStart = 0;

        D3D12_DESCRIPTOR_RANGE uavRange{};
        uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        uavRange.NumDescriptors = 1;
        uavRange.BaseShaderRegister = 0;
        uavRange.OffsetInDescriptorsFromTableStart = 0;

        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1;
        params[1].DescriptorTable.pDescriptorRanges = &srvRange;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable.NumDescriptorRanges = 1;
        params[2].DescriptorTable.pDescriptorRanges = &uavRange;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 3;
        rsDesc.pParameters = params;
        rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        // Static sampler for sampler_linear_clamp at s7
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
        sampler.ShaderRegister = 7;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        rsDesc.NumStaticSamplers = 1;
        rsDesc.pStaticSamplers = &sampler;

        ComPtr<ID3DBlob> sigBlob, errBlob;
        if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob)))
        {
            if (errBlob) std::cerr << (const char*)errBlob->GetBufferPointer() << '\n';
            return false;
        }
        if (FAILED(device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                                               IID_PPV_ARGS(&m_ComputeRootSig)))) {
            std::cerr << "[Hillaire] Failed: root signature" << std::endl;
            return false;
        }
        m_ComputeRootSig->SetName(L"Hillaire Compute Root Signature");
        std::wcout << L"[Hillaire] Root signature created" << std::endl;
    }

    std::wcout << L"[Hillaire] Creating LUT textures..." << std::endl;
    if (!CreateLUTTextures(device)) { std::cerr << "[Hillaire] Failed: CreateLUTTextures" << std::endl; return false; }
    std::wcout << L"[Hillaire] LUT textures created" << std::endl;

    // ---- Create UAV descriptors (heap slots 0-6) ----
    UINT inc = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();

    auto MakeUAV2D = [&](ID3D12Resource* res, DXGI_FORMAT fmt) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{}; uav.Format = fmt;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uav.Texture2D.MipSlice = 0;
        device->CreateUnorderedAccessView(res, nullptr, &uav, cpu);
        cpu.ptr += inc;
    };
    auto MakeUAV3D = [&](ID3D12Resource* res, DXGI_FORMAT fmt) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{}; uav.Format = fmt;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
        uav.Texture3D.MipSlice = 0;
        device->CreateUnorderedAccessView(res, nullptr, &uav, cpu);
        cpu.ptr += inc;
    };

    MakeUAV2D(m_TransmittanceTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT);   // heap[0]
    MakeUAV2D(m_IrradianceTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT);      // heap[1]
    MakeUAV2D(m_ScatteringTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT);      // heap[2]
    MakeUAV2D(m_MultipleScatterTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT); // heap[3]
    MakeUAV2D(m_SkyViewTex.Get(), DXGI_FORMAT_R11G11B10_FLOAT);            // heap[4]
    MakeUAV2D(m_CameraScatterVol.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT);   // heap[5]
    MakeUAV2D(m_CameraTransmitVol.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT);  // heap[6]

    // ---- Create SRV descriptors (heap slots 7-13) ----
    m_TransmittanceSrvGpu = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();
    m_TransmittanceSrvGpu.ptr += 7 * inc; // SRVs start at slot 7

    auto MakeSRV2D = [&](ID3D12Resource* res, DXGI_FORMAT fmt, D3D12_CPU_DESCRIPTOR_HANDLE& h) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format = fmt;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        device->CreateShaderResourceView(res, &srv, h);
        h.ptr += inc;
    };
    auto MakeSRV3D = [&](ID3D12Resource* res, DXGI_FORMAT fmt, D3D12_CPU_DESCRIPTOR_HANDLE& h) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format = fmt;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        srv.Texture3D.MipLevels = 1;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        device->CreateShaderResourceView(res, &srv, h);
        h.ptr += inc;
    };

    D3D12_CPU_DESCRIPTOR_HANDLE srvCpu = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    srvCpu.ptr += 7 * inc;
    MakeSRV2D(m_TransmittanceTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, srvCpu);
    m_IrradianceSrvGpu = m_TransmittanceSrvGpu; m_IrradianceSrvGpu.ptr += inc;
    MakeSRV2D(m_IrradianceTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, srvCpu);
    m_ScatteringSrvGpu = m_IrradianceSrvGpu; m_ScatteringSrvGpu.ptr += inc;
    MakeSRV2D(m_ScatteringTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, srvCpu);
    m_MultipleScatterSrvGpu = m_ScatteringSrvGpu; m_MultipleScatterSrvGpu.ptr += inc;
    MakeSRV2D(m_MultipleScatterTex.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, srvCpu);
    m_SkyViewSrvGpu = m_MultipleScatterSrvGpu; m_SkyViewSrvGpu.ptr += inc;
    MakeSRV2D(m_SkyViewTex.Get(), DXGI_FORMAT_R11G11B10_FLOAT, srvCpu);
    m_CameraScatterVolSrvGpu = m_SkyViewSrvGpu; m_CameraScatterVolSrvGpu.ptr += inc;
    MakeSRV2D(m_CameraScatterVol.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, srvCpu);
    m_CameraTransmitVolSrvGpu = m_CameraScatterVolSrvGpu; m_CameraTransmitVolSrvGpu.ptr += inc;
    MakeSRV2D(m_CameraTransmitVol.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, srvCpu);

    // GPU handles for UAV table (heap slots 0-6)
    D3D12_GPU_DESCRIPTOR_HANDLE uavBase = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();

    // ---- Create compute PSOs ----
    auto makeComputePSO = [&](const ComPtr<IDxcBlob>& blob, ComPtr<ID3D12PipelineState>& outPSO, const char* label) -> bool {
        D3D12_COMPUTE_PIPELINE_STATE_DESC cpso{};
        cpso.pRootSignature = m_ComputeRootSig.Get();
        cpso.CS = { blob->GetBufferPointer(), blob->GetBufferSize() };
        cpso.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        if (FAILED(device->CreateComputePipelineState(&cpso, IID_PPV_ARGS(&outPSO)))) {
            std::cerr << "[Hillaire] Failed compute PSO: " << label << std::endl;
            return false;
        }
        return true;
    };
    if (!makeComputePSO(m_CS_Transmittance, m_PSO_Transmittance, "Transmittance") ||
        !makeComputePSO(m_CS_Irradiance, m_PSO_Irradiance, "Irradiance") ||
        !makeComputePSO(m_CS_SingleScatter, m_PSO_SingleScatter, "SingleScatter") ||
        !makeComputePSO(m_CS_MultipleScatter, m_PSO_MultipleScatter, "MultipleScatter") ||
        !makeComputePSO(m_CS_SkyView, m_PSO_SkyView, "SkyView") ||
        !makeComputePSO(m_CS_CameraVolumes, m_PSO_CameraVolumes, "CameraVolumes"))
        return false;

    // Upload constant buffer (b0) matching HillaireLUTs.hlsl HillaireParams
    struct HillaireLutCB {
        glm::vec3 solar_irradiance; float sun_angular_radius;
        glm::vec3 rayleigh_scattering; float pad0;
        glm::vec3 mie_scattering; float bottom_radius;
        glm::vec3 mie_extinction; float top_radius;
        glm::vec3 absorption_extinction; float mie_phase_function_g;
        float pad1[4];
        int transmittance_w, transmittance_h, irrad_w, irrad_h;
        int scatter_r, scatter_mu, scatter_mu_s, scatter_nu;
        glm::vec4 rayleigh_density[3];
        glm::vec4 mie_density[3];
        glm::vec4 absorption_density[3];
    } lutCB{};
    lutCB.solar_irradiance = { 1.78f, 1.78f, 1.78f };
    lutCB.sun_angular_radius = kSunAngularRadius;
    lutCB.rayleigh_scattering = { 0.005802f, 0.013558f, 0.033100f };
    lutCB.mie_scattering = { 0.003996f, 0.003996f, 0.003996f };
    lutCB.bottom_radius = kBottomRadius;
    lutCB.mie_extinction = { 0.004440f, 0.004440f, 0.004440f };
    lutCB.top_radius = kTopRadius;
    lutCB.absorption_extinction = { 0.000650f, 0.001881f, 0.000085f };
    lutCB.mie_phase_function_g = 0.8f;
    lutCB.transmittance_w = kTransWidth; lutCB.transmittance_h = kTransHeight;
    lutCB.irrad_w = kIrradWidth; lutCB.irrad_h = kIrradHeight;
    lutCB.scatter_r = kScatterHeight; lutCB.scatter_mu = 8;
    lutCB.scatter_mu_s = 32; lutCB.scatter_nu = 8;
    lutCB.rayleigh_density[0] = { 0.0f, 1.0f, -1.0f / kRayleighScaleHeight, 0.0f };
    lutCB.mie_density[0] = { 0.0f, 1.0f, -1.0f / kMieScaleHeight, 0.0f };
    lutCB.absorption_density[0] = { 25.0f, 0.0f, 0.0f, 1.0f / 15.0f };
    lutCB.absorption_density[1] = { -2.0f / 3.0f, 0.0f, -1.0f / 15.0f, 8.0f / 3.0f };

    ComPtr<ID3D12Resource> lutCbRes;
    {
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = (sizeof(lutCB) + 255) & ~255; rd.Height = 1; rd.DepthOrArraySize = 1;
        rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&lutCbRes))))
            return false;
        void* mapped = nullptr; D3D12_RANGE noRead{0, 0};
        if (FAILED(lutCbRes->Map(0, &noRead, &mapped))) return false;
        std::memcpy(mapped, &lutCB, sizeof(lutCB));
        lutCbRes->Unmap(0, nullptr);
    }

    std::wcout << L"[Hillaire] Generating LUTs..." << std::endl;
    // ---- Generate all LUTs (in dependency order) ----
    // UAV handles for each output texture
    D3D12_GPU_DESCRIPTOR_HANDLE uavTrans = uavBase;                      // heap[0]
    D3D12_GPU_DESCRIPTOR_HANDLE uavIrrad = uavBase; uavIrrad.ptr += inc; // heap[1]
    D3D12_GPU_DESCRIPTOR_HANDLE uavScatter = uavIrrad; uavScatter.ptr += inc; // heap[2]
    D3D12_GPU_DESCRIPTOR_HANDLE uavMulti = uavScatter; uavMulti.ptr += inc;   // heap[3]
    D3D12_GPU_DESCRIPTOR_HANDLE uavSkyView = uavMulti; uavSkyView.ptr += inc; // heap[4]
    D3D12_GPU_DESCRIPTOR_HANDLE uavCamScatter = uavSkyView; uavCamScatter.ptr += inc; // heap[5]
    D3D12_GPU_DESCRIPTOR_HANDLE uavCamTransmit = uavCamScatter; uavCamTransmit.ptr += inc; // heap[6]

    // SRV handle for transmittance LUT (heap slot 7)
    D3D12_GPU_DESCRIPTOR_HANDLE srvTrans = m_TransmittanceSrvGpu;

    // Generate transmittance LUT (no SRV input)
    {
        localCmdList->SetPipelineState(m_PSO_Transmittance.Get());
        SetComputeRootParams(localCmdList.Get(), m_ComputeRootSig.Get(), m_SrvHeap.Get(),
                             srvTrans, uavTrans);
        localCmdList->SetComputeRootConstantBufferView(0, lutCbRes->GetGPUVirtualAddress());
        localCmdList->Dispatch((kTransWidth + 15) / 16, (kTransHeight + 15) / 16, 1);

        // Barrier: UAV -> SRV for next shaders
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_TransmittanceTex.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);
    }

    // Generate irradiance LUT (reads transmittance)
    {
        localCmdList->SetPipelineState(m_PSO_Irradiance.Get());
        SetComputeRootParams(localCmdList.Get(), m_ComputeRootSig.Get(), m_SrvHeap.Get(),
                             srvTrans, uavIrrad);
        localCmdList->Dispatch((kIrradWidth + 15) / 16, (kIrradHeight + 15) / 16, 1);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_IrradianceTex.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);
    }

    // Generate single scatter LUT (reads transmittance)
    {
        localCmdList->SetPipelineState(m_PSO_SingleScatter.Get());
        SetComputeRootParams(localCmdList.Get(), m_ComputeRootSig.Get(), m_SrvHeap.Get(),
                             srvTrans, uavScatter);
        localCmdList->Dispatch((kScatterWidth + 15) / 16, (kScatterHeight + 15) / 16, 1);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_ScatteringTex.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);
    }

    // Generate multiple scatter LUT (reads transmittance)
    {
        localCmdList->SetPipelineState(m_PSO_MultipleScatter.Get());
        SetComputeRootParams(localCmdList.Get(), m_ComputeRootSig.Get(), m_SrvHeap.Get(),
                             srvTrans, uavMulti);
        localCmdList->Dispatch((kMultiScatterRes + 15) / 16, (kMultiScatterRes + 15) / 16, 1);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_MultipleScatterTex.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);
    }

    // Generate sky view LUT (reads transmittance)
    {
        localCmdList->SetPipelineState(m_PSO_SkyView.Get());
        SetComputeRootParams(localCmdList.Get(), m_ComputeRootSig.Get(), m_SrvHeap.Get(),
                             srvTrans, uavSkyView);
        localCmdList->Dispatch((kSkyViewWidth + 15) / 16, (kSkyViewHeight + 15) / 16, 1);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_SkyViewTex.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);
    }

    // Generate camera volumes (reads transmittance)
    {
        localCmdList->SetPipelineState(m_PSO_CameraVolumes.Get());
        SetComputeRootParams(localCmdList.Get(), m_ComputeRootSig.Get(), m_SrvHeap.Get(),
                             srvTrans, uavCamScatter);
        localCmdList->Dispatch((kCameraVolRes + 7) / 8, (kCameraVolRes + 7) / 8, (kCameraVolRes + 7) / 8);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_CameraScatterVol.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);

        barrier.Transition.pResource = m_CameraTransmitVol.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        localCmdList->ResourceBarrier(1, &barrier);
    }

    // Close and execute the command list to generate LUTs on the GPU
    localCmdList->Close();
    ID3D12CommandList* lists[] = { localCmdList.Get() };
    cmdQueue->ExecuteCommandLists(1, lists);

    // Wait for GPU to finish LUT generation
    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    UINT64 fenceValue = 1;
    device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    cmdQueue->Signal(fence.Get(), fenceValue);
    fence->SetEventOnCompletion(fenceValue, fenceEvent);
    WaitForSingleObject(fenceEvent, INFINITE);
    CloseHandle(fenceEvent);

    m_Ready = true;
    std::wcout << L"[Hillaire] Atmosphere LUTs generated (256x64 transmittance, 32x32 multi-scatter, "
               << L"192x108 sky view, 32x32x32 camera volumes)" << std::endl;
    return true;
}

void HillaireAtmosphere::Shutdown()
{
    m_TransmittanceTex.Reset();
    m_IrradianceTex.Reset();
    m_ScatteringTex.Reset();
    m_MultipleScatterTex.Reset();
    m_SkyViewTex.Reset();
    m_CameraScatterVol.Reset();
    m_CameraTransmitVol.Reset();
    m_SrvHeap.Reset();
    m_CS_Transmittance.Reset();
    m_CS_Irradiance.Reset();
    m_CS_SingleScatter.Reset();
    m_CS_MultipleScatter.Reset();
    m_CS_SkyView.Reset();
    m_CS_CameraVolumes.Reset();
    m_ComputeRootSig.Reset();
    m_PSO_Transmittance.Reset();
    m_PSO_Irradiance.Reset();
    m_PSO_SingleScatter.Reset();
    m_PSO_MultipleScatter.Reset();
    m_PSO_SkyView.Reset();
    m_PSO_CameraVolumes.Reset();
    m_Ready = false;
}

bool HillaireAtmosphere::CreateLUTTextures(ID3D12Device* device)
{
    auto CreateTex2D = [&](UINT w, UINT h, DXGI_FORMAT fmt, ComPtr<ID3D12Resource>& out) -> bool
    {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = w; desc.Height = h;
        desc.DepthOrArraySize = 1; desc.MipLevels = 1;
        desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Format = fmt; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_CLEAR_VALUE clear{}; clear.Format = fmt; clear.Color[0] = 0; clear.Color[1] = 0; clear.Color[2] = 0; clear.Color[3] = 1;
        HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&out));
        if (FAILED(hr)) { std::cerr << "[Hillaire] CreateTex2D failed: 0x" << std::hex << hr << std::endl; return false; }
        return true;
    };

    auto CreateTex3D = [&](UINT w, UINT h, UINT d, DXGI_FORMAT fmt, ComPtr<ID3D12Resource>& out) -> bool
    {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        desc.Width = w; desc.Height = h; desc.DepthOrArraySize = (UINT16)d;
        desc.MipLevels = 1; desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Format = fmt; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_CLEAR_VALUE clear{}; clear.Format = fmt; clear.Color[0] = 0; clear.Color[1] = 0; clear.Color[2] = 0; clear.Color[3] = 1;
        HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&out));
        if (FAILED(hr)) { std::cerr << "[Hillaire] CreateTex3D failed: 0x" << std::hex << hr << std::endl; return false; }
        return true;
    };

    if (!CreateTex2D(kTransWidth, kTransHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, m_TransmittanceTex)) return false;
    if (!CreateTex2D(kIrradWidth, kIrradHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, m_IrradianceTex)) return false;
    if (!CreateTex2D(kScatterWidth, kScatterHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, m_ScatteringTex)) return false;
    if (!CreateTex2D(kMultiScatterRes, kMultiScatterRes, DXGI_FORMAT_R32G32B32A32_FLOAT, m_MultipleScatterTex)) return false;
    if (!CreateTex2D(kSkyViewWidth, kSkyViewHeight, DXGI_FORMAT_R11G11B10_FLOAT, m_SkyViewTex)) return false;
    if (!CreateTex2D(kCameraVolRes, kCameraVolRes, DXGI_FORMAT_R32G32B32A32_FLOAT, m_CameraScatterVol)) return false;
    if (!CreateTex2D(kCameraVolRes, kCameraVolRes, DXGI_FORMAT_R32G32B32A32_FLOAT, m_CameraTransmitVol)) return false;

    m_TransmittanceTex->SetName(L"Hillaire Transmittance LUT");
    m_IrradianceTex->SetName(L"Hillaire Irradiance LUT");
    m_ScatteringTex->SetName(L"Hillaire Scattering LUT");
    m_MultipleScatterTex->SetName(L"Hillaire Multiple Scatter LUT");
    m_SkyViewTex->SetName(L"Hillaire Sky View LUT");
    m_CameraScatterVol->SetName(L"Hillaire Camera Scatter Volume");
    m_CameraTransmitVol->SetName(L"Hillaire Camera Transmit Volume");

    return true;
}

bool HillaireAtmosphere::CompileComputeShader(ID3D12Device* /*device*/,
                                              const char* shaderSource,
                                              const wchar_t* entryPoint,
                                              ComPtr<IDxcBlob>& outBlob)
{
    outBlob = CompileShader(shaderSource, entryPoint, L"cs_6_0");
    if (!outBlob)
    {
        std::wcerr << L"[Hillaire] Failed to compile compute shader: " << entryPoint << L'\n';
        return false;
    }
    std::wcout << L"[Hillaire] Compiled compute shader: " << entryPoint << std::endl;
    return true;
}

void HillaireAtmosphere::BindSky(ID3D12GraphicsCommandList* cmdList,
                                 UINT transmittanceSlot,
                                 UINT irradianceSlot,
                                 UINT scatteringSlot,
                                 UINT /*cbvSlot*/) const
{
    ID3D12DescriptorHeap* heaps[] = { m_SrvHeap.Get() };
    cmdList->SetDescriptorHeaps(1, heaps);
    cmdList->SetGraphicsRootDescriptorTable(transmittanceSlot, m_TransmittanceSrvGpu);
    cmdList->SetGraphicsRootDescriptorTable(irradianceSlot, m_IrradianceSrvGpu);
    cmdList->SetGraphicsRootDescriptorTable(scatteringSlot, m_ScatteringSrvGpu);
}

void HillaireAtmosphere::UpdateConstants(const glm::vec3& /*sunDirection*/,
                                         const glm::vec3& /*solarIrradiance*/,
                                         float /*sunAngularRadius*/,
                                         float /*bottomRadiusKm*/,
                                         float /*topRadiusKm*/,
                                         float /*rayleighScaleHeight*/,
                                         float /*rayleighScattering*/,
                                         float /*mieScaleHeight*/,
                                         float /*mieScattering*/,
                                         float /*mieExtinction*/,
                                         float /*mieAbsorption*/,
                                         float /*miePhaseG*/,
                                         float /*groundAlbedo*/)
{
    // Constant buffer updates are handled via the CBV in the calling code
    // The atmosphere parameters are set in the HillaireParams cbuffer
}

} // namespace MyEngine
