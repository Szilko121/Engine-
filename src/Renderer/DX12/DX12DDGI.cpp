#include "Renderer/DX12/DX12DDGI.hpp"
#include "Renderer/DX12/RendererPipelineDefaults.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include "Renderer/Temporal/ProbeHistory.hpp"
#include <d3d12.h>
#include <d3d12sdklayers.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unordered_map>

#ifndef MYENGINE_SHADER_DIR
#  define MYENGINE_SHADER_DIR L"shaders"
#endif

namespace MyEngine {
namespace {
constexpr UINT ProbeX=16,ProbeY=8,ProbeZ=16,ProbeCount=ProbeX*ProbeY*ProbeZ;
constexpr UINT MeshDescriptors=32768,ProbeStride=10;
constexpr UINT ScreenSrvCount=12,ScreenRtvCount=5;
constexpr UINT ScreenBase=32+MeshDescriptors*DX12Context::FrameCount;
constexpr UINT HeapSize=ScreenBase+2*ScreenSrvCount*DX12Context::FrameCount;
constexpr UINT ScreenTable(UINT frame,UINT pass){return ScreenBase+(frame*2+pass)*ScreenSrvCount;}
void Check(HRESULT hr,const char* text){if(FAILED(hr))throw std::runtime_error(text);}
void Barrier(ID3D12GraphicsCommandList* cmd,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
    if(before==after)return;
    D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};cmd->ResourceBarrier(1,&b);
}
ComPtr<ID3D12Resource> Buffer(ID3D12Device* device,UINT64 bytes,bool upload,bool writable=false){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=upload?D3D12_HEAP_TYPE_UPLOAD:D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=(bytes+255)&~255ull;
    desc.Height=1;desc.DepthOrArraySize=1;desc.MipLevels=1;desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if(writable)desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> result;
    Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        upload?D3D12_RESOURCE_STATE_GENERIC_READ:D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        nullptr,IID_PPV_ARGS(&result)),"GI buffer allocation failed");
    return result;
}
void Upload(ID3D12Resource* resource,const void* source,size_t size){
    void* dest=nullptr;D3D12_RANGE read{0,0};Check(resource->Map(0,&read,&dest),"GI upload map failed");
    std::memcpy(dest,source,size);resource->Unmap(0,nullptr);
}
struct GIVolume {glm::vec4 originSpacing;glm::uvec4 counts;glm::ivec4 previousOffset;};
struct GIMaterial {glm::vec4 albedo,emission;glm::uvec4 map;glm::vec4 uv,surface,extra;glm::uvec4 detailMap;glm::vec4 mapControls;};
static_assert(sizeof(GIMaterial)==128,"GI material GPU ABI mismatch");
// Must match GatherCB in shaders/GIScreen.hlsl.
struct ScreenGather {
    glm::mat4 clipToWorld;
    glm::vec4 sun,sunColor,gather,texInfo,camera,viewportInfo;
};
}
struct DX12DDGI::Impl {
    struct View {
        // Probe volume pass state.
        ComPtr<ID3D12DescriptorHeap> heap;
        std::array<ComPtr<ID3D12Resource>,2> probes;
        std::array<D3D12_RESOURCE_STATES,2> probeStates{
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        std::array<ComPtr<ID3D12Resource>,DX12Context::FrameCount> metadata,materials;
        std::array<std::vector<ComPtr<ID3D12Resource>>,DX12Context::FrameCount> meshLifetime;
        UINT stride=0,front=0,updates=0,lastFrame=0;
        unsigned revision=~0u;
        float spacing=0;
        glm::vec3 origin{};
        bool gather=false,screenValid=false;
        int lastRays=0;
        bool lastClassification=true;
        glm::vec4 historySun{},historySunColor{};
        float historySky=-1.0f;
        UINT64 lightSignature=0,materialSignature=0;
        UINT lastScreenUpdate=0;
        struct RetiredScreen {
            std::array<ComPtr<ID3D12Resource>,6> resources;
            ComPtr<ID3D12DescriptorHeap> rtv;
        };
        std::array<std::vector<RetiredScreen>,DX12Context::FrameCount> retiredScreen;
        D3D12_CPU_DESCRIPTOR_HANDLE CPU(UINT index)const{
            auto h=heap->GetCPUDescriptorHandleForHeapStart();h.ptr+=SIZE_T(index)*stride;return h;}
        D3D12_GPU_DESCRIPTOR_HANDLE GPU(UINT index)const{
            auto h=heap->GetGPUDescriptorHandleForHeapStart();h.ptr+=UINT64(index)*stride;return h;}
        // Screen-space gather state.
        ComPtr<ID3D12Resource> history[2],normalHistory[2],colour;
        ComPtr<ID3D12DescriptorHeap> rtv;
        ComPtr<ID3D12Resource> ubo;
        UINT8* uboMapped=nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE colourRtv{},historyRtv[2]{},normalRtv[2]{};
        UINT screenWrite=0,screenWidth=0,screenHeight=0,screenSamples=0;
    };
    std::unordered_map<UINT,std::unique_ptr<View>> views;
    ComPtr<ID3D12RootSignature> root,screenRoot,screenRootMs;
    ComPtr<ID3D12PipelineState> pso,screenPso,screenPsoMs,compositePso,compositePsoMs;
    bool screenTried=false;
    void InitializeProbePass(ID3D12Device* device){
        if(pso)return;
        D3D12_DESCRIPTOR_RANGE ranges[3]{};
        ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,0};
        ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,21,0,0};
        ranges[2]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,MeshDescriptors,0,2,0};
        D3D12_ROOT_PARAMETER p[9]{};
        const UINT registers[]={5,23,0,0,0,24,10,11};
        for(UINT i=0;i<8;i++){p[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;p[i].Descriptor.ShaderRegister=registers[i];}
        for(UINT i=0;i<3;i++){p[i+2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;p[i+2].DescriptorTable={1,&ranges[i]};}
        p[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;p[8].Constants={4,0,12};
        D3D12_STATIC_SAMPLER_DESC sampler{};sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ShaderRegister=8;sampler.MaxLOD=D3D12_FLOAT32_MAX;
        D3D12_ROOT_SIGNATURE_DESC desc{9,p,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> signature,error;
        Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error),
            "GI root signature serialization failed");
        Check(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),
            IID_PPV_ARGS(&root)),"GI root signature creation failed");
        auto shader=CompileShader("#include \"/Project/DDGITrace.hlsl\"\n",L"TraceLocalGI",L"cs_6_5");
        if(!shader)throw std::runtime_error("GI probe shader compilation failed");
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=root.Get();
        pipeline.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
        Check(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&pso)),"GI probe PSO creation failed");
    }
    void CreateProbeVolume(ID3D12Device* device,View& v,ID3D12Resource* shadow){
        D3D12_DESCRIPTOR_HEAP_DESC desc{};desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors=HeapSize;desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Check(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&v.heap)),"GI heap creation failed");
        v.stride=device->GetDescriptorHandleIncrementSize(desc.Type);
        for(auto& probe:v.probes)probe=Buffer(device,ProbeCount*ProbeStride*16,false,true);
        for(auto& metadata:v.metadata)metadata=Buffer(device,sizeof(GIVolume),true);
        D3D12_SHADER_RESOURCE_VIEW_DESC shadowView{};shadowView.Format=DXGI_FORMAT_R32_FLOAT;
        shadowView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        shadowView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        shadowView.Texture2DArray.ArraySize=3;shadowView.Texture2DArray.MipLevels=1;
        device->CreateShaderResourceView(shadow,&shadowView,v.CPU(0));
        std::cout<<"[Local GI] 2048 ray-traced probes initialized\n";
    }
    bool InitializeScreenPass(ID3D12Device* device){
        if(screenPso&&screenPsoMs&&compositePso&&compositePsoMs)return true;
        if(screenTried)return false;
        screenTried=true;
        auto vs=CompileShaderFile(MYENGINE_SHADER_DIR L"/GIScreen.hlsl",L"ScreenVS",L"vs_6_5");
        auto loadPixelShader=[&](int mode,const wchar_t* entry){
            std::string source=ReadShaderSource("GIScreen.hlsl");
            source="#define GI_MSAA_READ "+std::to_string(mode)+"\n"+source;
            return CompileShader(source.c_str(),entry,L"ps_6_5");
        };
        auto ps=loadPixelShader(0,L"ScreenPS");
        auto psMs=loadPixelShader(1,L"ScreenPS");
        auto composite=loadPixelShader(0,L"CompositePS");
        auto compositeMs=loadPixelShader(1,L"CompositePS");
        if(!vs||!ps||!psMs||!composite||!compositeMs){std::cerr<<"[GI] Screen gather shader compilation failed\n";return false;}
        D3D12_DESCRIPTOR_RANGE ranges[5]{};
        ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,5,0,0,0};
        ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,20,0,5};
        ranges[2]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,16,0,9};
        ranges[3]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,25,0,10};
        ranges[4]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,13,0,6};
        D3D12_DESCRIPTOR_RANGE meshRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,MeshDescriptors,0,2,0};
        const UINT registers[]={5,6,9,10,23};
        // The single-sample permutation does not declare the MS registers, so
        // it binds a table without the third range; the MSAA permutation needs
        // all three ranges. A matching root signature pair is created below.
        auto buildSignature=[&](bool msaa,ComPtr<ID3D12RootSignature>& out)->bool{
            const UINT rangeCount=msaa?5u:4u;
            ranges[3].BaseShaderRegister=msaa?27u:25u;
            D3D12_ROOT_PARAMETER p[8]{};
            p[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            p[0].DescriptorTable={rangeCount,ranges};
            p[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            for(UINT i=1;i<6;i++){p[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
                p[i].Descriptor.ShaderRegister=registers[i-1];p[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
            p[6].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;p[6].Descriptor.ShaderRegister=0;
            p[6].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_STATIC_SAMPLER_DESC sampler{};sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.ShaderRegister=0;sampler.MaxLOD=D3D12_FLOAT32_MAX;
            p[7].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            p[7].DescriptorTable={1,&meshRange};p[7].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_ROOT_SIGNATURE_DESC desc{8,p,1,&sampler,
                D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS|
                D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS|
                D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS|
                D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS};
            ComPtr<ID3DBlob> signature,error;
            const HRESULT ser=D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error);
            if(FAILED(ser)){std::cerr<<"[GI] Screen root signature failed\n";return false;}
            if(FAILED(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),
                IID_PPV_ARGS(&out)))){std::cerr<<"[GI] Screen root signature creation failed\n";return false;}
            return true;
        };
        if(!buildSignature(false,screenRoot)||!buildSignature(true,screenRootMs))return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.NumRenderTargets=2;
        pipeline.RTVFormats[0]=DX12Context::SceneColorFormat;
        pipeline.RTVFormats[1]=DX12Context::SceneColorFormat;
        pipeline.SampleMask=UINT_MAX;
        pipeline.SampleDesc.Count=1;
        pipeline.BlendState=DefaultBlend();
        pipeline.RasterizerState=DefaultRasterizer();
        pipeline.DepthStencilState=DefaultDepthStencil();
        pipeline.DepthStencilState.DepthEnable=FALSE;
        pipeline.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        pipeline.pRootSignature=screenRoot.Get();
        pipeline.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        if(FAILED(device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&screenPso)))){
            std::cerr<<"[GI] Screen gather PSO failed\n";return false;}
        pipeline.pRootSignature=screenRootMs.Get();
        pipeline.PS={psMs->GetBufferPointer(),psMs->GetBufferSize()};
        if(FAILED(device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&screenPsoMs)))){
            std::cerr<<"[GI] Screen gather MSAA PSO failed\n";return false;}
        pipeline.NumRenderTargets=1;
        pipeline.RTVFormats[1]=DXGI_FORMAT_UNKNOWN;
        pipeline.pRootSignature=screenRoot.Get();
        pipeline.PS={composite->GetBufferPointer(),composite->GetBufferSize()};
        if(FAILED(device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&compositePso))))return false;
        pipeline.pRootSignature=screenRootMs.Get();
        pipeline.PS={compositeMs->GetBufferPointer(),compositeMs->GetBufferSize()};
        if(FAILED(device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&compositePsoMs))))return false;
        std::cout<<"[GI] Screen-space gather pipeline ready (half-resolution trace + bilateral resolve)\n";
        return true;
    }
    void CreateScreenResources(ID3D12Device* device,View& v,UINT width,UINT height){
        v.screenWidth=width;v.screenHeight=height;v.screenValid=false;v.screenWrite=0;
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heapDesc.NumDescriptors=ScreenRtvCount;heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Check(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&v.rtv)),"GI screen RTV heap failed");
        D3D12_RESOURCE_DESC texture{};texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texture.Width=(width+1)/2;texture.Height=(height+1)/2;texture.DepthOrArraySize=1;texture.MipLevels=1;
        texture.Format=DX12Context::SceneColorFormat;texture.SampleDesc.Count=1;
        texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES memory{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_CLEAR_VALUE clear{};clear.Format=DX12Context::SceneColorFormat;
        for(auto& history:v.history)
            Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&texture,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&clear,IID_PPV_ARGS(&history)),
                "GI history allocation failed");
        for(auto& normal:v.normalHistory)
            Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&texture,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&clear,IID_PPV_ARGS(&normal)),"GI normal history allocation failed");
        texture.Width=width;texture.Height=height;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&texture,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&clear,IID_PPV_ARGS(&v.colour)),
            "GI screen output allocation failed");
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        v.colourRtv=v.rtv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(v.colour.Get(),nullptr,v.colourRtv);
        for(UINT i=0;i<2;i++){
            v.historyRtv[i]=v.colourRtv;v.historyRtv[i].ptr+=SIZE_T(i+1)*stride;
            device->CreateRenderTargetView(v.history[i].Get(),nullptr,v.historyRtv[i]);
            v.normalRtv[i]=v.colourRtv;v.normalRtv[i].ptr+=SIZE_T(i+3)*stride;
            device->CreateRenderTargetView(v.normalHistory[i].Get(),nullptr,v.normalRtv[i]);
        }
        static_assert(sizeof(ScreenGather) <= 256);
        v.ubo=Buffer(device,256*DX12Context::FrameCount,true);
        v.uboMapped=nullptr;
        const D3D12_RANGE noRead{0,0};
        Check(v.ubo->Map(0,&noRead,reinterpret_cast<void**>(&v.uboMapped)),"GI screen upload map failed");
        std::cout<<"[GI] Screen-space gather targets "<<width<<"x"<<height<<"\n";
    }
    static constexpr DXGI_FORMAT ScreenGeometryFormat = DXGI_FORMAT_R32G32B32A32_FLOAT;
    void RefreshScreenSources(ID3D12Device* device,View& v,UINT frame,UINT pass,const DX12DDGI::ScreenInputs& in){
        v.screenSamples=in.msaaSamples;
        auto cpu=[&](UINT slot){return v.CPU(ScreenTable(frame,pass)+slot);};
        const bool ms=in.msaaSamples>1;
        auto create=[&](ID3D12Resource* resource,DXGI_FORMAT format,UINT slot,bool multisample){
            D3D12_SHADER_RESOURCE_VIEW_DESC d{};d.Format=format;
            d.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            d.ViewDimension=multisample?D3D12_SRV_DIMENSION_TEXTURE2DMS:D3D12_SRV_DIMENSION_TEXTURE2D;
            if(!multisample)d.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(resource,&d,cpu(slot));
        };
        create(in.color,DX12Context::SceneColorFormat,0,false);
        create(in.probeContribution,ScreenGeometryFormat,10,ms);
        create(in.diffuseResponse,DX12Context::SceneColorFormat,11,ms);
        // MSAA permutation declares only t13..15, not Texture2D t1..3.
        // Leave typed null descriptors in those unused 2D slots.
        create(ms?nullptr:in.geometry,ScreenGeometryFormat,1,false);
        create(ms?nullptr:in.motion,DX12Context::SceneColorFormat,2,false);
        create(ms?nullptr:in.albedo,DX12Context::SceneColorFormat,3,false);
        if(in.msaaSamples>1){
            create(in.geometry,ScreenGeometryFormat,6,true);
            create(in.motion,DX12Context::SceneColorFormat,7,true);
            create(in.albedo,DX12Context::SceneColorFormat,8,true);
        }
    }
    View& ViewFor(UINT view){
        auto& ptr=views[view];
        if(!ptr)ptr=std::make_unique<View>();
        return *ptr;
    }
};
// ---- Probe volume pass ----------------------------------------------------
bool DX12DDGI::Update(ID3D12Device* device,ID3D12GraphicsCommandList* cmd,UINT frame,UINT view,UINT64 tlas,
    const std::vector<TraceInstance>& instances,glm::vec3 center,glm::vec4 sun,glm::vec4 sunColor,
    float skyIntensity,UINT64 atmosphere,UINT64 lights,ID3D12Resource* shadow,UINT64 lightSignature)
{
    if(!settings.enabled||!tlas){
        auto it=impl->views.find(view);
        if(it!=impl->views.end()){it->second->revision=~0u;it->second->screenValid=false;}
        status=settings.enabled?"DXR unavailable or empty scene":"Disabled";return false;
    }
    if(!atmosphere||!lights){status="GI lighting buffers unavailable";return false;}
    if(instances.size()>MeshDescriptors/3){status="GI instance descriptor limit exceeded";return false;}
    impl->InitializeProbePass(device);
    auto& v=impl->ViewFor(view);
    if(!v.heap)impl->CreateProbeVolume(device,v,shadow);
    const float spacing=std::clamp(settings.spacing,.25f,20.0f);
    const glm::vec3 origin=glm::round(center/spacing)*spacing-
        glm::vec3((ProbeX-1)*.5f,(ProbeY-1)*.5f,(ProbeZ-1)*.5f)*spacing;
    const int directions=NormalizeRays(settings.rays);
    const float lightingHistoryCap=v.updates>0?MyEngine::Temporal::ProbeLightingHistoryCap(
        glm::length(glm::vec3(v.historySun-sun)),
        glm::length(glm::vec3(v.historySunColor-sunColor)),
        MyEngine::Temporal::RelativeProbeLightDelta(v.historySunColor.w,sunColor.w),
        MyEngine::Temporal::RelativeProbeLightDelta(v.historySky,skyIntensity)):.99f;
    glm::ivec3 offset(0);
    if(v.spacing==spacing)offset=glm::ivec3(glm::round((origin-v.origin)/spacing));
    const bool noOverlap=glm::any(glm::greaterThanEqual(glm::abs(offset),glm::ivec3(ProbeX,ProbeY,ProbeZ)));
    const bool reset=v.revision!=revision||v.spacing!=spacing||v.lastRays!=directions||
        v.lastClassification!=settings.classification||noOverlap;
    const bool localLightsChanged=v.updates>0&&v.lightSignature!=lightSignature;
    if(localLightsChanged)v.screenValid=false;
    v.lightSignature=lightSignature;
    if(reset){
        v.updates=0;offset=glm::ivec3(0);v.screenValid=false;
    }
    v.historySun=sun;v.historySunColor=sunColor;v.historySky=skyIntensity;
    v.origin=origin;v.spacing=spacing;v.revision=revision;v.lastRays=directions;
    v.lastClassification=settings.classification;
    GIVolume volume{{origin,spacing},{ProbeX,ProbeY,ProbeZ,settings.classification?1u:0u},glm::ivec4(offset,0)};
    Upload(v.metadata[frame].Get(),&volume,sizeof(volume));
    std::vector<GIMaterial> materials;materials.reserve(instances.size());
    auto& retained=v.meshLifetime[frame];retained.clear();
    UINT descriptor=32+frame*MeshDescriptors;
    for(const auto& item:instances){
        if(!item.ValidGeometry())continue;
        for(auto* resource:{item.mesh->VertexResource(),item.mesh->IndexResource(),item.albedoMap}){
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=DXGI_FORMAT_R32_TYPELESS;
            srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;srv.Buffer.NumElements=resource?UINT(resource->GetDesc().Width/4):1;
            device->CreateShaderResourceView(resource,&srv,v.CPU(descriptor++));
            if(resource)retained.emplace_back(resource);
        }
        glm::vec3 color=glm::clamp(item.color,0.0f,1.0f);
        for(int c=0;c<3;c++)color[c]=color[c]<=.04045f?color[c]/12.92f:std::pow((color[c]+.055f)/1.055f,2.4f);
        // Keep base color and metalness separate, so sampled metallic maps
        // change diffuse energy at the hit rather than multiplying twice.
        UINT size=item.albedoSize,flags=item.mapFlags;
        const UINT64 capacity=item.albedoMap?item.albedoMap->GetDesc().Width:0;
        if(!size||size>4096||(size&(size-1u))||UINT64(item.albedoOffset)+4ull*size*size>capacity){
            size=0;flags=0;
        }
        if((flags&(TraceInstance::AlphaR|TraceInstance::MetallicB|TraceInstance::RoughnessMap))&&
            UINT64(item.maskOffset)+4ull*size*size>capacity)
            flags&=~(TraceInstance::AlphaR|TraceInstance::MetallicB|TraceInstance::RoughnessMap);
        if((flags&TraceInstance::AtlasTable)&&UINT64(item.maskOffset)+8ull*(item.atlasLayer+1ull)>capacity)
            flags&=~TraceInstance::AtlasTable;
        if((flags&TraceInstance::NormalMap)&&UINT64(item.normalOffset)+4ull*size*size>capacity)
            flags&=~TraceInstance::NormalMap;
        if((flags&TraceInstance::NormalAtlas)&&UINT64(item.normalOffset)+8ull*(item.atlasLayer+1ull)>capacity)
            flags&=~TraceInstance::NormalAtlas;
        materials.push_back({glm::vec4(color,std::clamp(item.alphaCutoff,0.0f,1.0f)),
            glm::vec4(glm::max(item.emission,glm::vec3(0)),item.twoSided?1.0f:0.0f),
            {item.albedoOffset,size,item.maskOffset,flags},item.uvTransform,
            {std::clamp(item.metallic,0.0f,1.0f),std::clamp(item.roughness,.035f,1.0f),
             std::clamp(item.reflectance,0.0f,1.0f),std::clamp(item.clearCoat,0.0f,1.0f)},
            {std::clamp(item.coatRoughness,.035f,1.0f),std::clamp(item.leafTransmission,0.0f,1.0f),
             float(item.atlasLayer),0.0f},
            {item.normalOffset,item.roughnessChannel,0u,0u},
            {std::clamp(item.roughnessContrast,0.0f,4.0f),std::clamp(item.roughnessFloor,.035f,1.0f),
             std::clamp(item.normalStrength,0.0f,4.0f),0.0f}});
    }
    // Invalidate material edits, topology changes and texture replacement;
    // do not hash transforms here (animated objects would reset every frame).
    UINT64 signature=14695981039346656037ull;
    auto hashBytes=[&](const void* ptr,size_t count){
        const auto* p=static_cast<const unsigned char*>(ptr);
        for(size_t i=0;i<count;++i){signature^=p[i];signature*=1099511628211ull;}
    };
    hashBytes(materials.data(),materials.size()*sizeof(GIMaterial));
    for(const auto& item:instances){
        if(!item.ValidGeometry())continue;
        const UINT64 identity[]={item.mesh->Vertices().BufferLocation,item.mesh->Indices().BufferLocation,
            item.albedoMap?item.albedoMap->GetGPUVirtualAddress():0ull};
        hashBytes(identity,sizeof(identity));
    }
    const bool materialsChanged=v.updates>0&&v.materialSignature!=signature;
    v.materialSignature=signature;
    if(materialsChanged)v.screenValid=false;
    const size_t bytes=std::max<size_t>(sizeof(GIMaterial),materials.size()*sizeof(GIMaterial));
    if(!v.materials[frame]||v.materials[frame]->GetDesc().Width<bytes)v.materials[frame]=Buffer(device,bytes,true);
    if(!materials.empty())Upload(v.materials[frame].Get(),materials.data(),materials.size()*sizeof(GIMaterial));
const UINT back=1-v.front;
    Barrier(cmd,v.probes[v.front].Get(),v.probeStates[v.front],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    v.probeStates[v.front]=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    Barrier(cmd,v.probes[back].Get(),v.probeStates[back],D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    v.probeStates[back]=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=DXGI_FORMAT_UNKNOWN;
    srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Buffer.NumElements=ProbeCount*ProbeStride;srv.Buffer.StructureByteStride=16;
    device->CreateShaderResourceView(v.probes[v.front].Get(),&srv,v.CPU(16+frame));
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.Format=DXGI_FORMAT_UNKNOWN;
    uav.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;uav.Buffer.NumElements=ProbeCount*ProbeStride;uav.Buffer.StructureByteStride=16;
    device->CreateUnorderedAccessView(v.probes[back].Get(),nullptr,&uav,v.CPU(20+frame));
    auto* heap=v.heap.Get();cmd->SetDescriptorHeaps(1,&heap);
    cmd->SetComputeRootSignature(impl->root.Get());cmd->SetPipelineState(impl->pso.Get());
    cmd->SetComputeRootShaderResourceView(0,tlas);
    cmd->SetComputeRootShaderResourceView(1,v.metadata[frame]->GetGPUVirtualAddress());
    cmd->SetComputeRootDescriptorTable(2,v.GPU(20+frame));
    cmd->SetComputeRootDescriptorTable(3,v.GPU(16+frame));
    cmd->SetComputeRootDescriptorTable(4,v.GPU(32+frame*MeshDescriptors));
    cmd->SetComputeRootShaderResourceView(5,v.materials[frame]->GetGPUVirtualAddress());
    cmd->SetComputeRootShaderResourceView(6,atmosphere);
    cmd->SetComputeRootShaderResourceView(7,lights);
    constexpr UINT raysPerProbePerFrame = 32;
    const UINT phase=v.updates%(UINT(directions)/raysPerProbePerFrame);
    const float history=reset?0.0f:std::min(
        std::min(std::clamp(settings.hysteresis,0.0f,.99f),(localLightsChanged||materialsChanged)?.35f:lightingHistoryCap),
        float(v.updates)/float(v.updates+1u));
    sun.w=float(v.updates&0x00ffffffu);
    const glm::vec4 lighting[]={sun,sunColor,{skyIntensity,float(directions),history,float(phase)}};
    cmd->SetComputeRoot32BitConstants(8,12,lighting,0);
    cmd->Dispatch(ProbeCount,1,1);
    Barrier(cmd,v.probes[back].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    v.probeStates[back]=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    for(UINT i=0;i<3;i++)device->CreateShaderResourceView(v.probes[back].Get(),&srv,v.CPU(8+frame*3+i));
    v.front=back;v.lastFrame=frame;v.gather=true;++v.updates;
    status="Active: 2048 GI probes / "+std::to_string(ProbeCount*raysPerProbePerFrame)+" primary rays/frame / "+std::to_string(directions)+" directions per probe";
    return true;
}
float DX12DDGI::HistoryConfidence(UINT view)const{
    auto it=impl->views.find(view);return it!=impl->views.end()&&it->second->gather?
        std::clamp(float(it->second->updates)/16.0f,0.0f,1.0f):0.0f;
}
D3D12_GPU_VIRTUAL_ADDRESS DX12DDGI::MaterialsAddress(UINT view)const{
    auto it=impl->views.find(view);
    if(it==impl->views.end()||it->second->lastFrame==UINT_MAX)return 0;
    const auto& buffer=it->second->materials[it->second->lastFrame];
    return buffer?buffer->GetGPUVirtualAddress():0;
}
void DX12DDGI::Bind(ID3D12GraphicsCommandList* cmd,UINT view)const{
    auto it=impl->views.find(view);if(it==impl->views.end()||!it->second->gather)return;
    const auto& v=*it->second;auto* heap=v.heap.Get();cmd->SetDescriptorHeaps(1,&heap);
    cmd->SetGraphicsRootDescriptorTable(1,v.GPU(0));
    cmd->SetGraphicsRootDescriptorTable(8,v.GPU(8+v.lastFrame*3));
    cmd->SetGraphicsRootShaderResourceView(9,v.metadata[v.lastFrame]->GetGPUVirtualAddress());
}
void DX12DDGI::End(ID3D12GraphicsCommandList*,UINT view)const{
    auto it=impl->views.find(view);if(it!=impl->views.end())it->second->gather=false;
}
// ---- Screen-space gather pass ----------------------------------------------
bool DX12DDGI::CompositeGI(ID3D12Device* device,ID3D12GraphicsCommandList* cmd,UINT frame,UINT view,
    const ScreenInputs& in)
{

    if(!settings.enabled)return false;
    if(screenFailed||!in.tlas||!in.materials||!in.lights||!in.atmosphere)return false;
    if(!in.color||!in.geometry||!in.motion||!in.albedo||!in.probeContribution||!in.diffuseResponse||!in.width||!in.height)return false;
    auto& v=impl->ViewFor(view);
    if(!impl->InitializeScreenPass(device)){screenFailed=true;return false;}
    // The screen gather samples the volume written by the probe pass.
    if(!v.heap||!v.probes[0]||v.lastFrame==UINT_MAX)return false;
    const auto target=in.color->GetDesc();
    const UINT targetWidth=UINT(target.Width),targetHeight=target.Height;
    if(!targetWidth||!targetHeight||in.left<0||in.top<0||
       UINT(in.left)+in.width>targetWidth||UINT(in.top)+in.height>targetHeight)return false;
    // A frame slot is reusable only after its fence completed. Retire
    // old resize resources to this slot instead of destroying in-flight data.
    v.retiredScreen[frame].clear();
    if(!v.colour||v.screenWidth!=targetWidth||v.screenHeight!=targetHeight){
        if(v.colour){
            Impl::View::RetiredScreen old{};
            old.resources={v.history[0],v.history[1],v.normalHistory[0],v.normalHistory[1],v.colour,v.ubo};
            old.rtv=v.rtv;v.retiredScreen[frame].push_back(std::move(old));
            for(auto& h:v.history)h.Reset();
            for(auto& h:v.normalHistory)h.Reset();
            v.colour.Reset();v.ubo.Reset();v.rtv.Reset();
        }
        impl->CreateScreenResources(device,v,targetWidth,targetHeight);
    }
    const bool resetHistory=!v.screenValid||v.lastScreenUpdate+1!=v.updates||v.screenSamples!=in.msaaSamples||in.reset>.5f;
    impl->RefreshScreenSources(device,v,frame,0,in);
    impl->RefreshScreenSources(device,v,frame,1,in);
    auto srvCpu=[&](UINT pass,UINT slot){return v.CPU(ScreenTable(frame,pass)+slot);};
    const UINT read=v.screenWrite,write=1-v.screenWrite;
    D3D12_SHADER_RESOURCE_VIEW_DESC hd{};
    hd.Format=DX12Context::SceneColorFormat;
    hd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    hd.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;hd.Texture2D.MipLevels=1;
    device->CreateShaderResourceView(v.history[read].Get(),&hd,srvCpu(0,4));
    device->CreateShaderResourceView(v.normalHistory[read].Get(),&hd,srvCpu(0,9));
    device->CreateShaderResourceView(v.history[write].Get(),&hd,srvCpu(1,4));
    device->CreateShaderResourceView(v.normalHistory[write].Get(),&hd,srvCpu(1,9));
    D3D12_SHADER_RESOURCE_VIEW_DESC pd{};
    pd.Format=DXGI_FORMAT_UNKNOWN;
    pd.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
    pd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    pd.Buffer.NumElements=ProbeCount*ProbeStride;pd.Buffer.StructureByteStride=16;
    device->CreateShaderResourceView(v.probes[v.front].Get(),&pd,srvCpu(0,5));
    device->CreateShaderResourceView(v.probes[v.front].Get(),&pd,srvCpu(1,5));

    ScreenGather gather{};
    gather.clipToWorld=in.clipToWorld;
    gather.sun=in.sun;
    gather.sunColor=in.sunColor;
    gather.gather={in.traceMax,resetHistory?1.0f:0.0f,in.intensity,1.0f};
    gather.texInfo={float(targetWidth),float(targetHeight),1.0f/float(targetWidth),1.0f/float(targetHeight)};
    gather.camera={float(v.updates&0x00ffffffu),NormalizeRays(settings.rays)>=128?2.0f:1.0f,0,float(in.msaaSamples)};
    gather.viewportInfo={float(in.left),float(in.top),float(in.left+in.width),float(in.top+in.height)};
    if(v.uboMapped)std::memcpy(v.uboMapped+frame*256,&gather,sizeof(gather));

    auto bind=[&](UINT pass){
        auto* heap=v.heap.Get();cmd->SetDescriptorHeaps(1,&heap);
        cmd->SetGraphicsRootSignature(in.msaaSamples>1?impl->screenRootMs.Get():impl->screenRoot.Get());
        cmd->SetGraphicsRootDescriptorTable(0,v.GPU(ScreenTable(frame,pass)));
        cmd->SetGraphicsRootDescriptorTable(7,v.GPU(32+v.lastFrame*MeshDescriptors));
        cmd->SetGraphicsRootShaderResourceView(1,in.tlas);
        cmd->SetGraphicsRootShaderResourceView(2,in.materials);
        cmd->SetGraphicsRootShaderResourceView(3,in.lights);
        cmd->SetGraphicsRootShaderResourceView(4,in.atmosphere);
        cmd->SetGraphicsRootShaderResourceView(5,v.metadata[v.lastFrame]->GetGPUVirtualAddress());
        cmd->SetGraphicsRootConstantBufferView(6,v.ubo->GetGPUVirtualAddress()+frame*256);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    };
    Barrier(cmd,v.history[write].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    Barrier(cmd,v.normalHistory[write].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE targets[]={v.historyRtv[write],v.normalRtv[write]};
    cmd->OMSetRenderTargets(2,targets,FALSE,nullptr);
    const UINT lowWidth=(targetWidth+1)/2,lowHeight=(targetHeight+1)/2;
    D3D12_VIEWPORT lowViewport{0,0,float(lowWidth),float(lowHeight),0,1};
    D3D12_RECT lowScissor{0,0,LONG(lowWidth),LONG(lowHeight)};
    cmd->RSSetViewports(1,&lowViewport);cmd->RSSetScissorRects(1,&lowScissor);
    cmd->SetPipelineState(in.msaaSamples>1?impl->screenPsoMs.Get():impl->screenPso.Get());
    bind(0);cmd->DrawInstanced(3,1,0,0);
    Barrier(cmd,v.history[write].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    Barrier(cmd,v.normalHistory[write].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    Barrier(cmd,v.colour.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->OMSetRenderTargets(1,&v.colourRtv,FALSE,nullptr);
    D3D12_VIEWPORT viewport{0,0,float(targetWidth),float(targetHeight),0,1};
    D3D12_RECT scissor{0,0,LONG(targetWidth),LONG(targetHeight)};
    cmd->RSSetViewports(1,&viewport);cmd->RSSetScissorRects(1,&scissor);
    cmd->SetPipelineState(in.msaaSamples>1?impl->compositePsoMs.Get():impl->compositePso.Get());
    bind(1);cmd->DrawInstanced(3,1,0,0);
    // CopyIntoSceneOutput consumes the full-resolution colour in RT state.
    v.screenWrite=write;v.screenValid=true;v.lastScreenUpdate=v.updates;
    return true;
}
ID3D12Resource* DX12DDGI::Output(UINT view)const{
    auto it=impl->views.find(view);
    return it!=impl->views.end()?it->second->colour.Get():nullptr;
}
DX12DDGI::DX12DDGI():impl(std::make_unique<Impl>()){}
DX12DDGI::~DX12DDGI()=default;
}
