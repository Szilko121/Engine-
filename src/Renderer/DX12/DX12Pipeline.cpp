#include "Renderer/DX12/DX12Pipeline.hpp"
#include "Renderer/DX12/DX12Context.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include "Renderer/DX12/HillaireAtmosphere.hpp"
#include <stdexcept>
#include <iostream>
#include <cstring>
#include <utility>
#include <cmath>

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

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 caps{};
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
    SupportsTrace = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,&caps,sizeof(caps))) &&
        caps.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 &&
        SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&model,sizeof(model))) && model.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
    D3D12_ROOT_PARAMETER params[10]{};
    D3D12_DESCRIPTOR_RANGE ddgiRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,20,0,0};
    params[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[8].DescriptorTable={1,&ddgiRange};params[8].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    params[9].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[9].Descriptor.ShaderRegister=23;params[9].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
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

    params[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[6].Descriptor.ShaderRegister = 10;
    params[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    params[7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[7].Descriptor.ShaderRegister = 11;
    params[7].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samplers[3]{};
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
    samplers[2]=samplers[1];samplers[2].ShaderRegister=8;samplers[2].MaxLOD=D3D12_FLOAT32_MAX;
    rsDesc.NumParameters = 10;
    rsDesc.pParameters = params;
    rsDesc.NumStaticSamplers = 3;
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
    // Both sky and material shaders read the same per-view raw LUT buffer.
    D3D12_ROOT_PARAMETER atmo[2]{};
    atmo[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    atmo[0].Constants={0,0,12};
    atmo[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    atmo[1].Descriptor.ShaderRegister=0;
    D3D12_ROOT_SIGNATURE_DESC atmoDesc{2,atmo,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    if(FAILED(D3D12SerializeRootSignature(&atmoDesc,D3D_ROOT_SIGNATURE_VERSION_1,
        sigBlob.ReleaseAndGetAddressOf(),errBlob.ReleaseAndGetAddressOf())) ||
       FAILED(device->CreateRootSignature(0,sigBlob->GetBufferPointer(),sigBlob->GetBufferSize(),
        IID_PPV_ARGS(&m_AtmosphereComputeRoot)))) return false;
    const wchar_t* entries[]={L"CS_Trans",L"CS_Multi",L"CS_Sky",L"CS_Diffuse",L"CS_Spec",L"CS_Aerial"};
    for(UINT i=0;i<6;++i){
        const auto blob=CompileShader("#include \"/Project/AtmosphereV2Build.hlsl\"\n",entries[i],L"cs_6_0");
        if(!blob) return false;
        D3D12_COMPUTE_PIPELINE_STATE_DESC p{};
        p.pRootSignature=m_AtmosphereComputeRoot.Get();
        p.CS={blob->GetBufferPointer(),blob->GetBufferSize()};
        if(FAILED(device->CreateComputePipelineState(&p,IID_PPV_ARGS(&m_AtmosphereComputePSO[i])))) return false;
    }
    std::cout << "[Atmosphere] Six LUT compute pipelines ready\n";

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
    psoDesc.NumRenderTargets = 7;
    psoDesc.RTVFormats[5] = DXGI_FORMAT_R32G32B32A32_FLOAT;
    psoDesc.RTVFormats[6] = DX12Context::SceneColorFormat;
    psoDesc.RTVFormats[3] = DX12Context::SceneColorFormat;
    psoDesc.RTVFormats[4] = DXGI_FORMAT_R32G32B32A32_FLOAT;
    psoDesc.RTVFormats[1] = DXGI_FORMAT_R32G32B32A32_FLOAT;
    psoDesc.RTVFormats[2] = DX12Context::SceneColorFormat;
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
    const auto instanceVS=CompileShader(shader.c_str(),L"VSInstanced",L"vs_6_0");
    if(!instanceVS)return false;
    const D3D12_INPUT_ELEMENT_DESC instanceLayout[]={
        inputLayout[0],inputLayout[1],inputLayout[2],inputLayout[3],
        {"INSTANCE",0,DXGI_FORMAT_R32G32B32A32_FLOAT,1,0,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",1,DXGI_FORMAT_R32G32B32A32_FLOAT,1,16,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",2,DXGI_FORMAT_R32G32B32A32_FLOAT,1,32,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",3,DXGI_FORMAT_R32G32B32A32_FLOAT,1,48,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",4,DXGI_FORMAT_R32G32B32A32_FLOAT,1,64,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",5,DXGI_FORMAT_R32G32B32A32_FLOAT,1,80,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",6,DXGI_FORMAT_R32G32B32A32_FLOAT,1,96,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",7,DXGI_FORMAT_R32G32B32A32_FLOAT,1,112,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",8,DXGI_FORMAT_R32G32B32A32_FLOAT,1,128,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",9,DXGI_FORMAT_R32G32B32A32_FLOAT,1,144,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",10,DXGI_FORMAT_R32G32B32A32_FLOAT,1,160,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",11,DXGI_FORMAT_R32G32B32A32_FLOAT,1,176,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1}
    };
    psoDesc.InputLayout={instanceLayout,_countof(instanceLayout)};
    psoDesc.VS={instanceVS->GetBufferPointer(),instanceVS->GetBufferSize()};
    if(FAILED(device->CreateGraphicsPipelineState(&psoDesc,IID_PPV_ARGS(&m_InstancedPSO))))return false;
    psoDesc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    if(FAILED(device->CreateGraphicsPipelineState(&psoDesc,IID_PPV_ARGS(&m_InstancedTwoSidedPSO))))return false;
    psoDesc.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;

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
    psoDesc.RTVFormats[2] = DXGI_FORMAT_UNKNOWN;
    psoDesc.RTVFormats[3] = DXGI_FORMAT_UNKNOWN;
    psoDesc.RTVFormats[4] = DXGI_FORMAT_UNKNOWN;
    psoDesc.RTVFormats[5] = DXGI_FORMAT_UNKNOWN;
    psoDesc.RTVFormats[6] = DXGI_FORMAT_UNKNOWN;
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

    D3D12_DESCRIPTOR_RANGE postRanges[]{range, range,range,range,range};
    postRanges[0].BaseShaderRegister = 2;
    postRanges[1].BaseShaderRegister = m_SceneGeometryRegister;
    postRanges[1].OffsetInDescriptorsFromTableStart = 1;
    postRanges[2].BaseShaderRegister=sampleCount>1?13:12;
    postRanges[2].OffsetInDescriptorsFromTableStart=2;
    postRanges[3].BaseShaderRegister=sampleCount>1?15:14;
    postRanges[3].OffsetInDescriptorsFromTableStart=3;
    postRanges[4].BaseShaderRegister=sampleCount>1?17:16;
    postRanges[4].OffsetInDescriptorsFromTableStart=4;
    // 62 DWORDs: descriptor table 1 + b1 24 + b2 31 + three root descriptors 6.
    D3D12_ROOT_PARAMETER post[6]{};
    post[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    post[0].DescriptorTable = {5, postRanges};
    post[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    post[1].Constants = {1, 0, 24};
    post[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    post[2].Constants = {2, 0, 31};
    post[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
    post[3].Descriptor.ShaderRegister=0;
    post[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    post[4].Descriptor.ShaderRegister=1;
    post[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    post[5].Descriptor.ShaderRegister=10;
    for (auto& param : post) param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    const D3D12_ROOT_SIGNATURE_DESC postDesc{6, post, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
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

void DX12Pipeline::BindInstanced(ID3D12GraphicsCommandList* cmd,bool twoSided) const
{
    cmd->SetPipelineState(twoSided?m_InstancedTwoSidedPSO.Get():m_InstancedPSO.Get());
}

void DX12Pipeline::DrawToneMap(ID3D12GraphicsCommandList* cmd, ID3D12DescriptorHeap* scene,
                               const glm::mat4& viewProjection, glm::vec4 viewport, glm::vec4 options, glm::vec4 camera,
                               glm::vec4 sun,glm::vec4 sunColor,D3D12_GPU_VIRTUAL_ADDRESS environmentCB,
                               D3D12_GPU_VIRTUAL_ADDRESS materials,D3D12_GPU_VIRTUAL_ADDRESS atmosphere,glm::vec3 effects) const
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
    cmd->SetGraphicsRoot32BitConstants(1,4,&sun,16);
    cmd->SetGraphicsRoot32BitConstants(1,4,&sunColor,20);
    cmd->SetGraphicsRoot32BitConstants(2,3,&effects,28);
    cmd->SetGraphicsRootConstantBufferView(3,environmentCB);
    cmd->SetGraphicsRootShaderResourceView(4,materials);
    cmd->SetGraphicsRootShaderResourceView(5,atmosphere);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);
}

D3D12_GPU_VIRTUAL_ADDRESS DX12Pipeline::GenerateAtmosphere(ID3D12GraphicsCommandList* cmd,ID3D12Device* device,
    AtmosphereFrame& frame,glm::vec4 key,glm::vec4 medium,float cloudCoverage,float cloudTime) const
{
    // Match AtmosphereV2.hlsli: one float4 per LUT texel.
    constexpr UINT64 bytes=16ull*(256*64+32*32+512*288+32*16+64*32*4+2*32*16*24);
    // GPU-only LUT: one cache per view, all updates and reads are submitted
    // to the same direct queue. Do not maintain independently generated
    // copies for alternating CPU frame slots.
    // Keep the existing ~2 m altitude budget, but snap to a common grid.
    // Sun direction, medium and coverage are exact: no slot-local dead band.
    key.w=glm::clamp(std::round(key.w/0.002f)*0.002f,0.002f,99.9f);
    const bool rebuildMedium=!frame.initialized || !glm::all(glm::equal(medium,frame.medium));
    if(!rebuildMedium && glm::all(glm::equal(key,frame.key)) &&
       frame.cloudCoverage==cloudCoverage && frame.cloudTime==cloudTime)
        return frame.buffer->GetGPUVirtualAddress();
    if(!frame.buffer){
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=bytes;
        d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&frame.buffer))))
            throw std::runtime_error("Atmosphere LUT buffer allocation failed");
    }
    D3D12_RESOURCE_BARRIER transition{};transition.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    transition.Transition={frame.buffer.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        shaderRead,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
    // An explicit read-to-write barrier orders the previous sky/IBL/DDGI
    // readers before replacing the LUT on the same queue. Buffers can decay
    // to COMMON between executions; a promotable read state is a valid before
    // state in that case. The first allocation already starts in UAV state.
    if(frame.initialized)cmd->ResourceBarrier(1,&transition);
    cmd->SetComputeRootSignature(m_AtmosphereComputeRoot.Get());
    cmd->SetComputeRoot32BitConstants(0,4,&key,0);
    cmd->SetComputeRoot32BitConstants(0,4,&medium,4);
    const glm::vec4 cloud{cloudCoverage,cloudTime,0,0};
    cmd->SetComputeRoot32BitConstants(0,4,&cloud,8);
    cmd->SetComputeRootUnorderedAccessView(1,frame.buffer->GetGPUVirtualAddress());
    const UINT groups[6][3]={{32,8,1},{4,4,1},{64,36,1},{4,2,1},{8,4,4},{4,2,24}};
    D3D12_RESOURCE_BARRIER uav{};uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;uav.UAV.pResource=frame.buffer.Get();
    for(UINT i=rebuildMedium?0u:2u;i<6;++i){
        cmd->SetPipelineState(m_AtmosphereComputePSO[i].Get());
        cmd->Dispatch(groups[i][0],groups[i][1],groups[i][2]);
        cmd->ResourceBarrier(1,&uav);
    }
    std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);
    cmd->ResourceBarrier(1,&transition);
    if(!frame.initialized) std::cout << "[Atmosphere] View LUTs generated\n";
    frame.initialized=true;frame.key=key;frame.medium=medium;
    frame.cloudCoverage=cloudCoverage;frame.cloudTime=cloudTime;
    return frame.buffer->GetGPUVirtualAddress();
}

void DX12Pipeline::BindSun(ID3D12GraphicsCommandList* cmd,glm::vec4 towardSun,glm::vec4 color) const
{
    cmd->SetGraphicsRoot32BitConstants(2,4,&towardSun,16);
    cmd->SetGraphicsRoot32BitConstants(2,4,&color,20);
}

void DX12Pipeline::DrawSky(ID3D12GraphicsCommandList* cmd, const glm::mat4& inverseViewProjection,
                           glm::vec4 sunDirection, glm::vec4 sunColor, glm::vec4 observer, glm::vec4 renderOptions,
                           D3D12_GPU_VIRTUAL_ADDRESS materialTexels, glm::vec4 environmentSettings,
                           D3D12_GPU_VIRTUAL_ADDRESS atmosphere) const
{
    cmd->SetGraphicsRootSignature(m_SkyRootSignature.Get());
    cmd->SetPipelineState(m_SkyPSO.Get());
    cmd->SetGraphicsRoot32BitConstants(2, 16, &inverseViewProjection, 0);
    BindSun(cmd,sunDirection,sunColor);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &observer, 24);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &renderOptions, 28);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &environmentSettings, 32);
    cmd->SetGraphicsRootShaderResourceView(3, materialTexels);

    cmd->SetGraphicsRootShaderResourceView(kAtmosphereRootSlot,atmosphere);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->DrawInstanced(3, 1, 0, 0);
}

} // namespace MyEngine
