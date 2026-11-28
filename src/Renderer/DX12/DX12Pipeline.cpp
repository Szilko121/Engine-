#include "Renderer/DX12/DX12Pipeline.hpp"
#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include "Renderer/DX12/HillaireAtmosphere.hpp"
#include <stdexcept>
#include <iostream>
#include <cstring>

namespace MyEngine
{

static const char* lightingSource =
#include "UnrealLighting.inc"
;

bool DX12Pipeline::Create(ID3D12Device* device, UINT sampleCount)
{
    // Root: CBV b0 + descriptor table (t0 shadow) + 32-bit consts (b1 sky) +
    // SRVs t1/t5/t6 + Hillaire LUT descriptor table (t7-t9) + Hillaire CBV (b2)
    D3D12_DESCRIPTOR_RANGE range{};
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors = 1;
    range.BaseShaderRegister = 0;
    range.RegisterSpace = 0;
    range.OffsetInDescriptorsFromTableStart = 0;

    m_SceneGeometryRegister = sampleCount > 1 ? 4 : 3;

    // Hillaire LUT SRV descriptor table: 3 SRVs at t7, t8, t9
    D3D12_DESCRIPTOR_RANGE hillaireRanges[3]{};
    hillaireRanges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    hillaireRanges[0].NumDescriptors = 1;
    hillaireRanges[0].BaseShaderRegister = 7;
    hillaireRanges[0].RegisterSpace = 0;
    hillaireRanges[0].OffsetInDescriptorsFromTableStart = 0;
    hillaireRanges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    hillaireRanges[1].NumDescriptors = 1;
    hillaireRanges[1].BaseShaderRegister = 8;
    hillaireRanges[1].RegisterSpace = 0;
    hillaireRanges[1].OffsetInDescriptorsFromTableStart = 1;
    hillaireRanges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    hillaireRanges[2].NumDescriptors = 1;
    hillaireRanges[2].BaseShaderRegister = 9;
    hillaireRanges[2].RegisterSpace = 0;
    hillaireRanges[2].OffsetInDescriptorsFromTableStart = 2;

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 caps{};
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
    SupportsTrace = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,&caps,sizeof(caps))) &&
        caps.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 &&
        SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&model,sizeof(model))) && model.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
    D3D12_ROOT_PARAMETER params[8]{};
    params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[4].Descriptor.ShaderRegister = 5;
    params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[5] = params[4];
    params[5].Descriptor.ShaderRegister = 6;
    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[3].Descriptor.ShaderRegister = 1;
    params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[2].Constants = {1, 0, 36};
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &range;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // Hillaire LUT descriptor table (root slot 6)
    params[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[6].DescriptorTable.NumDescriptorRanges = 3;
    params[6].DescriptorTable.pDescriptorRanges = hillaireRanges;
    params[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // Hillaire atmosphere constants CBV at b2 (root slot 7)
    params[7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[7].Descriptor.ShaderRegister = 2;
    params[7].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    samplers[0].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    samplers[0].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[0].ShaderRegister = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // Hillaire linear clamp sampler at register s7
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[1].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[1].ShaderRegister = 7;
    samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 8;
    rsDesc.pParameters = params;
    rsDesc.NumStaticSamplers = 2;
    rsDesc.pStaticSamplers = samplers;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> sigBlob, errBlob;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob))) {
        if (errBlob) std::cerr << (const char*)errBlob->GetBufferPointer() << '\n';
        return false;
    }
    if (FAILED(device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature)))) {
        std::cerr << "[DX12] Failed to create root signature" << std::endl;
        return false;
    }
    m_SkyRootSignature = m_RootSignature;
    // Geometry uses the shadow heap. Do not retain the sky LUT table there.
    rsDesc.NumParameters = 6;
    rsDesc.NumStaticSamplers = 1;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob)) ||
        FAILED(device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                                            IID_PPV_ARGS(&m_RootSignature)))) return false;
    std::cout << "[DX12] Root signature created" << std::endl;

    // Create HillaireParams constant buffer (register b2)
    {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = (sizeof(HillaireParamsCB) + 255) & ~255;
        rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&m_HillaireParamsCB))))
        {
            std::cerr << "[DX12] Failed to create HillaireParams CB" << std::endl;
            return false;
        }
        void* data = nullptr;
        const D3D12_RANGE readRange{0, 0};
        if (FAILED(m_HillaireParamsCB->Map(0, &readRange, &data)))
        {
            std::cerr << "[DX12] Failed to map HillaireParams CB" << std::endl;
            return false;
        }
        m_HillaireParamsCBMapped = static_cast<UINT8*>(data);
        std::cout << "[DX12] HillaireParams CB created (" << rd.Width << " bytes)" << std::endl;
    }

    const std::string shader = std::string(SupportsTrace ? "#define USE_INLINE_DXR 1\n" : "") + lightingSource + "\n#include \"/Project/SurfaceResponse.hlsli\"\n#include \"/Project/Scene.hlsl\"\n";
    auto vsBlob = CompileShader(shader.c_str(), L"VSMain", L"vs_6_0");
    auto psBlob = CompileShader(shader.c_str(), L"PSMain", SupportsTrace ? L"ps_6_5" : L"ps_6_0");
    if (!vsBlob || !psBlob) return false;

    D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = m_RootSignature.Get();
    psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
    psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
    psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    psoDesc.BlendState.AlphaToCoverageEnable = sampleCount > 1;
    psoDesc.SampleMask = UINT_MAX;
    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    psoDesc.RasterizerState.FrontCounterClockwise = TRUE;
    psoDesc.RasterizerState.DepthClipEnable = TRUE;
    // The restored BMW contains several nearly coincident panel shells. A small
    // depth bias prevents those duplicate surfaces from z-fighting into the
    // visible diagonal line pattern, without changing the actual silhouette.
    psoDesc.RasterizerState.DepthBias = 16;
    // Preserve the existing shell workaround, but prevent unbounded depth
    // shifts at grazing angles across all visible scene geometry.
    psoDesc.RasterizerState.DepthBiasClamp = 0.00005f;
    psoDesc.RasterizerState.SlopeScaledDepthBias = 2.5f;
    psoDesc.DepthStencilState.DepthEnable = TRUE;
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    psoDesc.InputLayout = { inputLayout, _countof(inputLayout) };
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.NumRenderTargets = 2;
    psoDesc.RTVFormats[1] = DXGI_FORMAT_R32G32B32A32_FLOAT;
    psoDesc.RTVFormats[0] = DX12Context::SceneColorFormat;
    psoDesc.RasterizerState.MultisampleEnable = sampleCount > 1;
    psoDesc.SampleDesc.Count = sampleCount;

    if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_PSO)))) {
        std::cerr << "[DX12] Failed to create main PSO" << std::endl;
        return false;
    }
    std::cout << "[DX12] Main PSO created" << std::endl;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_TwoSidedPSO)))) {
        std::cerr << "[DX12] Failed to create two-sided PSO" << std::endl;
        return false;
    }
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;

    psoDesc.pRootSignature = m_SkyRootSignature.Get();
    vsBlob = CompileShader(shader.c_str(), L"SkyVS", L"vs_6_0");
    psBlob = CompileShader(shader.c_str(), L"SkyPS", L"ps_6_0");
    if (!vsBlob || !psBlob) return false;
    psoDesc.InputLayout = {};
    psoDesc.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    psoDesc.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    // Reset blend state for single render target
    psoDesc.BlendState = {};
    psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    psoDesc.BlendState.AlphaToCoverageEnable = FALSE;
    psoDesc.NumRenderTargets = 1;
    psoDesc.RTVFormats[0] = DX12Context::SceneColorFormat;
    psoDesc.RTVFormats[1] = DXGI_FORMAT_UNKNOWN;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    psoDesc.RasterizerState.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
    psoDesc.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
    psoDesc.RasterizerState.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
    // The sky is rendered directly into the HDR scene target, so its pipeline
    // must use the same sample count as the scene color/depth targets.
    psoDesc.RasterizerState.MultisampleEnable = sampleCount > 1;
    psoDesc.SampleDesc.Count = sampleCount;
    psoDesc.SampleDesc.Quality = 0;
    psoDesc.DepthStencilState = {};
    psoDesc.DepthStencilState.DepthEnable = FALSE;
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
    if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_SkyPSO)))) {
        std::cerr << "[DX12] Failed to create sky PSO" << std::endl;
        return false;
    }
    std::cout << "[DX12] Sky PSO created" << std::endl;

    D3D12_DESCRIPTOR_RANGE postRanges[]{range, range};
    postRanges[0].BaseShaderRegister = 2;
    postRanges[1].BaseShaderRegister = m_SceneGeometryRegister;
    postRanges[1].OffsetInDescriptorsFromTableStart = 1;
    D3D12_ROOT_PARAMETER post[3]{};
    post[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    post[0].DescriptorTable = {2, postRanges};
    post[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    post[1].Constants = {1, 0, 16};
    post[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    post[2].Constants = {2, 0, 47};
    for (auto& param : post) param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    const D3D12_ROOT_SIGNATURE_DESC postDesc{3, post, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    if (FAILED(D3D12SerializeRootSignature(&postDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            sigBlob.ReleaseAndGetAddressOf(), errBlob.ReleaseAndGetAddressOf())) ||
        FAILED(device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
            IID_PPV_ARGS(&m_PostRootSignature)))) {
        std::cerr << "[DX12] Failed to create post root signature" << std::endl;
        return false;
    }
    psBlob = CompileShader(shader.c_str(), sampleCount > 1 ? L"ToneMapMSPS" : L"ToneMapPS", L"ps_6_0");
    if (!psBlob) return false;
    psoDesc.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    psoDesc.pRootSignature = m_PostRootSignature.Get();
    psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    psoDesc.SampleDesc.Count = 1;
    psoDesc.RasterizerState.MultisampleEnable = FALSE;
    if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_ToneMapPSO)))) {
        std::cerr << "[DX12] Failed to create tone map PSO" << std::endl;
        return false;
    }
    std::cout << "[DX12] Tone map PSO created" << std::endl;
    std::cout << "[DX12] DXC scene, sky and HDR pipelines ready; hardware inline DXR: " << (SupportsTrace ? "available" : "unavailable") << "\n";
    return true;
}

void DX12Pipeline::Bind(ID3D12GraphicsCommandList* cmdList) const
{
    cmdList->SetGraphicsRootSignature(m_RootSignature.Get());
    cmdList->SetPipelineState(m_PSO.Get());
}

void DX12Pipeline::BindTwoSided(ID3D12GraphicsCommandList* cmdList) const
{
    cmdList->SetPipelineState(m_TwoSidedPSO.Get());
}

void DX12Pipeline::DrawToneMap(ID3D12GraphicsCommandList* cmd, ID3D12Device* device, ID3D12DescriptorHeap* scene,
                               const glm::mat4& viewProjection, glm::vec4 viewport, glm::vec4 options, glm::vec4 camera,
                               const glm::mat4& previous, glm::vec3 effects) const
{
    cmd->SetGraphicsRootSignature(m_PostRootSignature.Get());
    cmd->SetPipelineState(m_ToneMapPSO.Get());
    cmd->SetDescriptorHeaps(1, &scene);
    cmd->SetGraphicsRootDescriptorTable(0, scene->GetGPUDescriptorHandleForHeapStart());
    const auto inverse = glm::inverse(viewProjection);
    cmd->SetGraphicsRoot32BitConstants(1, 16, &inverse, 0);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &viewport, 0);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &options, 4);
    cmd->SetGraphicsRoot32BitConstants(2, 16, &viewProjection, 8);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &camera, 24);
    cmd->SetGraphicsRoot32BitConstants(2, 16, &previous, 28);
    cmd->SetGraphicsRoot32BitConstants(2, 3, &effects, 44);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);
}

void DX12Pipeline::UpdateHillaireParams(const HillaireParamsCB& params)
{
    m_HillaireParamsData = params;
    memcpy(m_HillaireParamsCBMapped, &m_HillaireParamsData, sizeof(HillaireParamsCB));
}

void DX12Pipeline::DrawSky(ID3D12GraphicsCommandList* cmd, const glm::mat4& inverseViewProjection,
                           glm::vec4 sunDirection, glm::vec4 sunColor, glm::vec4 observer, glm::vec4 renderOptions,
                           D3D12_GPU_VIRTUAL_ADDRESS materialTexels, glm::vec4 environmentSettings,
                           const HillaireAtmosphere* hillaire) const
{
    cmd->SetGraphicsRootSignature(m_SkyRootSignature.Get());
    cmd->SetPipelineState(m_SkyPSO.Get());
    cmd->SetGraphicsRoot32BitConstants(2, 16, &inverseViewProjection, 0);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &sunDirection, 16);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &sunColor, 20);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &observer, 24);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &renderOptions, 28);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &environmentSettings, 32);
    cmd->SetGraphicsRootShaderResourceView(3, materialTexels);

    // Bind HillaireParams constant buffer (register b2)
    if (m_HillaireParamsCB) {
        cmd->SetGraphicsRootConstantBufferView(kHillaireCBRootSlot,
            m_HillaireParamsCB->GetGPUVirtualAddress());
    }

    // Bind Hillaire LUT SRVs if available; otherwise encode analytic sky fallback in observer.y.
    if (hillaire && hillaire->IsReady()) {
        ID3D12DescriptorHeap* heaps[] = { hillaire->GetSRVHeap() };
        cmd->SetDescriptorHeaps(1, heaps);
        cmd->SetGraphicsRootDescriptorTable(kHillaireLUTRootSlot, hillaire->GetTransmittanceSRV());
    } else {
        observer.y = -1.0f - observer.y;
    }
    cmd->SetGraphicsRoot32BitConstants(2, 4, &observer, 24);

    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);
}

} // namespace MyEngine
