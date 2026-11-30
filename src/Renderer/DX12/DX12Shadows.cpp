#include "Renderer/DX12/DX12Shadows.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <d3dcompiler.h>
#include <iostream>
#include <cstring>

namespace MyEngine
{



bool DX12Shadows::Create(ID3D12Device* device)
{
    // Shadow map texture
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC resDesc{};
    resDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resDesc.Width = ShadowMapSize;
    resDesc.Height = ShadowMapSize;
    resDesc.DepthOrArraySize = CascadeCount;
    resDesc.MipLevels = 1;
    resDesc.Format = DXGI_FORMAT_R32_TYPELESS;
    resDesc.SampleDesc.Count = 1;
    resDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clear{};
    clear.Format = DXGI_FORMAT_D32_FLOAT;
    clear.DepthStencil.Depth = 1.0f;

    if (FAILED(device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resDesc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&m_ShadowMap))))
        return false;

    // DSV heap
    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
    dsvDesc.NumDescriptors = CascadeCount;
    dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    if (FAILED(device->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&m_DsvHeap))))
        return false;

    D3D12_DEPTH_STENCIL_VIEW_DESC dsvView{};
    dsvView.Format = DXGI_FORMAT_D32_FLOAT;
    dsvView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
    dsvView.Texture2DArray.ArraySize = 1;
    auto dsv = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();
    const UINT dsvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    for (UINT i = 0; i < CascadeCount; ++i) {
        dsvView.Texture2DArray.FirstArraySlice = i;
        m_ShadowDsv[i] = dsv;
        device->CreateDepthStencilView(m_ShadowMap.Get(), &dsvView, dsv);
        dsv.ptr += dsvStride;
    }

    // SRV heap for sampling shadow map
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.NumDescriptors = 4;
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&m_SrvHeap))))
        return false;

    m_ShadowSrvCpu = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
    m_ShadowSrvGpu = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();

    D3D12_SHADER_RESOURCE_VIEW_DESC srvView{};
    srvView.Format = DXGI_FORMAT_R32_FLOAT;
    srvView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    srvView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvView.Texture2DArray.MipLevels = 1;
    srvView.Texture2DArray.ArraySize = CascadeCount;
    device->CreateShaderResourceView(m_ShadowMap.Get(), &srvView, m_ShadowSrvCpu);
    // Valid null DDGI texture bindings for disabled/unsupported hardware paths.
    auto nullHandle=m_ShadowSrvCpu;
    D3D12_SHADER_RESOURCE_VIEW_DESC nullView{};nullView.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    nullView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    nullView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullView.Texture2DArray.ArraySize=1;nullView.Texture2DArray.MipLevels=1;
    for(UINT i=0;i<3;++i){nullHandle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        device->CreateShaderResourceView(nullptr,&nullView,nullHandle);}

    // Vertex constants plus the material buffer/mask parameters used by foliage cutouts.
    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[1].Descriptor.ShaderRegister = 0;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[2].Constants = {1, 0, 5};
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = _countof(params);
    rsDesc.pParameters = params;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> sigBlob, errBlob;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob)))
        return false;
    if (FAILED(device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&m_ShadowRootSig))))
        return false;

    const auto shader = ReadShaderSource("Shadow.hlsl");
    const auto vsBlob = CompileShader(shader.c_str(), L"VSMain", L"vs_6_0");
    const auto psBlob = CompileShader(shader.c_str(), L"PSMain", L"ps_6_0");
    if (!vsBlob || !psBlob) return false;

    D3D12_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m_ShadowRootSig.Get();
    pso.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
    pso.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    pso.RasterizerState.FrontCounterClockwise = TRUE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    // Bound raster bias on nearly edge-on triangles; receiver-plane bias
    // and a texel-scaled normal offset are applied in Scene.hlsl.
    pso.RasterizerState.DepthBias = 16;
    pso.RasterizerState.DepthBiasClamp = 0.00008f;
    pso.RasterizerState.SlopeScaledDepthBias = 0.5f;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    pso.InputLayout = { layout, _countof(layout) };
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 0;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = 1;
    pso.SampleMask = UINT_MAX;

    if (FAILED(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_ShadowPSO))))
        return false;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    if (FAILED(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_ShadowTwoSidedPSO))))
        return false;

    const auto instanceVS=CompileShader(shader.c_str(),L"VSInstanced",L"vs_6_0");
    if(!instanceVS)return false;
    const D3D12_INPUT_ELEMENT_DESC instanceLayout[]={
        layout[0],layout[1],layout[2],layout[3],
        {"INSTANCE",0,DXGI_FORMAT_R32G32B32A32_FLOAT,1,0,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",1,DXGI_FORMAT_R32G32B32A32_FLOAT,1,16,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",2,DXGI_FORMAT_R32G32B32A32_FLOAT,1,32,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1},
        {"INSTANCE",3,DXGI_FORMAT_R32G32B32A32_FLOAT,1,48,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1}
    };
    pso.InputLayout={instanceLayout,_countof(instanceLayout)};
    pso.VS={instanceVS->GetBufferPointer(),instanceVS->GetBufferSize()};
    if(FAILED(device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&m_InstancedTwoSidedPSO))))return false;
    pso.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;
    if(FAILED(device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&m_InstancedPSO))))return false;

    std::cout << "[DX12] " << CascadeCount << " shadow cascades (" << ShadowMapSize << "x" << ShadowMapSize << ")\n";
    return true;
}

void DX12Shadows::BindMaterial(ID3D12GraphicsCommandList* cmd, D3D12_GPU_VIRTUAL_ADDRESS materialTexels,
                               glm::vec4 maskParameters, bool twoSided, bool vertexCoverage,bool instanced) const
{
    cmd->SetPipelineState(instanced?(twoSided?m_InstancedTwoSidedPSO.Get():m_InstancedPSO.Get()):(twoSided?m_ShadowTwoSidedPSO.Get():m_ShadowPSO.Get()));
    cmd->SetGraphicsRootShaderResourceView(1, materialTexels);
    cmd->SetGraphicsRoot32BitConstants(2, 4, &maskParameters, 0);
    cmd->SetGraphicsRoot32BitConstant(2, vertexCoverage ? 1u : 0u, 4);
}

void DX12Shadows::BeginShadowPass(ID3D12GraphicsCommandList* cmd)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_ShadowMap.Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmd->ResourceBarrier(1, &barrier);

    D3D12_VIEWPORT vp{};
    vp.Width = (float)ShadowMapSize;
    vp.Height = (float)ShadowMapSize;
    vp.MaxDepth = 1.0f;
    cmd->RSSetViewports(1, &vp);

    D3D12_RECT scissor{0, 0, (LONG)ShadowMapSize, (LONG)ShadowMapSize};
    cmd->RSSetScissorRects(1, &scissor);

    cmd->SetPipelineState(m_ShadowPSO.Get());
    cmd->SetGraphicsRootSignature(m_ShadowRootSig.Get());
}

void DX12Shadows::BindCascade(ID3D12GraphicsCommandList* cmd, UINT cascade)
{
    cmd->OMSetRenderTargets(0, nullptr, FALSE, &m_ShadowDsv[cascade]);
    cmd->ClearDepthStencilView(m_ShadowDsv[cascade], D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
}

void DX12Shadows::EndShadowPass(ID3D12GraphicsCommandList* cmd)
{
    // Transition shadow map to pixel shader resource
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_ShadowMap.Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmd->ResourceBarrier(1, &barrier);
}

glm::mat4 DX12Shadows::GetLightViewProj(const glm::vec3& incomingLightDir, const glm::vec3& center, float radius, bool legacyProjection) const
{
    // Application and Scene.hlsl agree: LightDir points FROM the sun TO the
    // scene, and -LightDir is the surface-to-sun vector. Look along LightDir.
    // Legacy capture mode now reproduces the reversed projection regression.
    const glm::vec3 dir = (legacyProjection?-1.0f:1.0f)*glm::normalize(incomingLightDir);
    // Continuous orthonormal basis transported from incoming -Y. Unlike
    // the old abs(y)>0.99 reference-axis switch, it does not rotate the
    // shadow grid abruptly as a visible sun approaches the zenith.
    // The only singularity is +Y (sun directly below the world).
    glm::vec3 right;
    if (dir.y < 0.99999f) {
        const float k=1.0f/(1.0f-dir.y);
        right=glm::normalize(glm::vec3(1.0f-dir.x*dir.x*k,dir.x,-dir.x*dir.z*k));
    } else {
        right=glm::normalize(glm::cross(dir,glm::vec3(0,0,1)));
    }
    const glm::vec3 vertical=glm::normalize(glm::cross(right,dir));
    const float texel = 2.0f * radius / ShadowMapSize;
    const float x = glm::dot(center, right);
    const float y = glm::dot(center, vertical);
    const float z=glm::dot(center,dir);
    const float sx=glm::round(x/texel)*texel;
    const float sy=glm::round(y/texel)*texel;
    const float sz=glm::round(z/texel)*texel;
    // Build the view directly in light space: avoid subtracting two
    // world-space positions to reconstruct the direction at large coordinates.
    glm::mat4 view(1.0f);
    view[0]=glm::vec4(right.x,vertical.x,-dir.x,0.0f);
    view[1]=glm::vec4(right.y,vertical.y,-dir.y,0.0f);
    view[2]=glm::vec4(right.z,vertical.z,-dir.z,0.0f);
    view[3]=glm::vec4(-sx,-sy,sz-radius*2.0f,1.0f);
    glm::mat4 proj = glm::orthoRH_ZO(-radius, radius, -radius, radius, 0.1f, radius * 4.0f);
    return proj * view;
}

} // namespace MyEngine
