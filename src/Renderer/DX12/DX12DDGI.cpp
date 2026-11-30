#include "Renderer/DX12/DX12DDGI.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"
#include <rtxgi/ddgi/gfx/DDGIVolume_D3D12.h>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <algorithm>

namespace MyEngine {
namespace {
using Volume=rtxgi::d3d12::DDGIVolume;
constexpr UINT MeshDescriptors=32768, HeapSize=32+MeshDescriptors*DX12Context::FrameCount;
void Check(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(what);}
void CheckSDK(rtxgi::ERTXGIStatus result,const char* what){
    if(result!=rtxgi::OK)throw std::runtime_error(std::string(what)+" (SDK status "+std::to_string(result)+")");
}
void Barrier(ID3D12GraphicsCommandList* cmd,ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};cmd->ResourceBarrier(1,&barrier);
}
ComPtr<ID3D12Resource> Buffer(ID3D12Device* d,UINT64 size,bool upload){
    D3D12_HEAP_PROPERTIES h{};h.Type=upload?D3D12_HEAP_TYPE_UPLOAD:D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC r{};r.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;r.Width=(size+255)&~255ull;
    r.Height=1;r.DepthOrArraySize=1;r.MipLevels=1;r.SampleDesc.Count=1;r.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> result;
    Check(d->CreateCommittedResource(&h,D3D12_HEAP_FLAG_NONE,&r,upload?D3D12_RESOURCE_STATE_GENERIC_READ:D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        nullptr,IID_PPV_ARGS(&result)),"DDGI buffer allocation failed");return result;
}
void Upload(ID3D12Resource* r,const void* data,size_t bytes,size_t offset=0){
    void* mapped=nullptr;D3D12_RANGE range{0,0};Check(r->Map(0,&range,&mapped),"DDGI upload failed");
    std::memcpy(static_cast<char*>(mapped)+offset,data,bytes);r->Unmap(0,nullptr);
}
std::string Defines(int rays){return
    "#define HLSL 1\n"
    "#define RTXGI_COORDINATE_SYSTEM 2\n#define RTXGI_DDGI_RESOURCE_MANAGEMENT 1\n"
    "#define RTXGI_DDGI_SHADER_REFLECTION 0\n#define RTXGI_DDGI_BINDLESS_RESOURCES 0\n"
    "#define RTXGI_DDGI_USE_SHADER_CONFIG_FILE 0\n#define RTXGI_DDGI_BLEND_SHARED_MEMORY "+std::to_string(rays<=128?1:0)+"\n"+
    "#define RTXGI_DDGI_BLEND_RAYS_PER_PROBE "+std::to_string(rays)+"\n#define RTXGI_DDGI_BLEND_SCROLL_SHARED_MEMORY 0\n"+
    "#define RTXGI_DDGI_WAVE_LANE_COUNT 32\n";
}
}
struct DX12DDGI::Impl {
    struct View {
        Volume volume;
        ComPtr<ID3D12DescriptorHeap> heap;
        ComPtr<ID3D12Resource> constants,upload;
        std::array<ComPtr<ID3D12Resource>,DX12Context::FrameCount> materials;
        std::array<std::vector<ComPtr<ID3D12Resource>>,DX12Context::FrameCount> meshLifetime;
        UINT stride=0;unsigned revision=~0u,updates=0;
        bool ready=false,gather=false,lastRelocation=true,lastClassification=true;
        float spacing=0;glm::vec3 center{};
        glm::vec4 historySun{},historySunColor{};
        float historySkyIntensity=-1.0f;
        ~View(){volume.Destroy();}
        D3D12_CPU_DESCRIPTOR_HANDLE CPU(UINT i)const{auto h=heap->GetCPUDescriptorHandleForHeapStart();h.ptr+=SIZE_T(i)*stride;return h;}
        D3D12_GPU_DESCRIPTOR_HANDLE GPU(UINT i)const{auto h=heap->GetGPUDescriptorHandleForHeapStart();h.ptr+=UINT64(i)*stride;return h;}
    };
    std::unordered_map<UINT64,std::unique_ptr<View>> views;
    static UINT64 Key(UINT view,int rays){return (UINT64(view)<<32)|UINT(rays);}
    std::unordered_map<int,std::array<ComPtr<IDxcBlob>,8>> shaderVariants;
    ComPtr<ID3D12RootSignature> traceRoot;
    ComPtr<ID3D12PipelineState> tracePSO;
    ComPtr<ID3D12PipelineState> resetPSO;
    void Initialize(ID3D12Device* device,int rays){
        auto& shaders=shaderVariants[rays];
        if(!shaders[7]){
        const char* files[]={"ProbeBlendingCS.hlsl","ProbeBlendingCS.hlsl","ProbeRelocationCS.hlsl","ProbeRelocationCS.hlsl",
            "ProbeClassificationCS.hlsl","ProbeClassificationCS.hlsl","ReductionCS.hlsl","ReductionCS.hlsl"};
        const wchar_t* entries[]={L"DDGIProbeBlendingCS",L"DDGIProbeBlendingCS",L"DDGIProbeRelocationCS",L"DDGIProbeRelocationResetCS",
            L"DDGIProbeClassificationCS",L"DDGIProbeClassificationResetCS",L"DDGIReductionCS",L"DDGIExtraReductionCS"};
        for(UINT i=0;i<8;++i){
            auto source=Defines(rays)+"#define RTXGI_DDGI_BLEND_RADIANCE "+std::to_string(i==0?1:0)+"\n"+
                "#define RTXGI_DDGI_PROBE_NUM_TEXELS "+std::to_string(i==1?16:8)+"\n"+
                "#define RTXGI_DDGI_PROBE_NUM_INTERIOR_TEXELS "+std::to_string(i==1?14:6)+"\n"+
                "#include \"/RTXGI/shaders/ddgi/"+files[i]+"\"\n";
            shaders[i]=CompileShader(source.c_str(),entries[i],L"cs_6_5");
            if(!shaders[i])throw std::runtime_error("RTXGI SDK shader compilation failed");
        }
        }
        if(tracePSO)return;
        D3D12_DESCRIPTOR_RANGE ranges[3]{};
        ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,20,0,0};
        ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,0};
        ranges[2]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,MeshDescriptors,0,2,0};
        D3D12_ROOT_PARAMETER p[9]{};
        const UINT registers[]={5,23,0,0,0,24,10,11};
        for(UINT i=0;i<8;++i){p[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;p[i].Descriptor.ShaderRegister=registers[i];}
        for(UINT i=0;i<3;++i){p[2+i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;p[2+i].DescriptorTable={1,&ranges[i]};}
        p[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;p[8].Constants={4,0,12};
        D3D12_STATIC_SAMPLER_DESC s{};s.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;s.ShaderRegister=8;s.MaxLOD=D3D12_FLOAT32_MAX;
        D3D12_ROOT_SIGNATURE_DESC desc{9,p,1,&s,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> sig,error;
        Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&sig,&error),"DDGI trace root serialization failed");
        Check(device->CreateRootSignature(0,sig->GetBufferPointer(),sig->GetBufferSize(),IID_PPV_ARGS(&traceRoot)),"DDGI trace root creation failed");
        auto trace=CompileShader("#include \"/Project/DDGITrace.hlsl\"\n",L"TraceDDGI",L"cs_6_5");
        if(!trace)throw std::runtime_error("DDGI trace shader compilation failed");
        D3D12_COMPUTE_PIPELINE_STATE_DESC ps{};ps.pRootSignature=traceRoot.Get();ps.CS={trace->GetBufferPointer(),trace->GetBufferSize()};
        Check(device->CreateComputePipelineState(&ps,IID_PPV_ARGS(&tracePSO)),"DDGI trace PSO creation failed");
        auto reset=CompileShader("#include \"/Project/DDGITrace.hlsl\"\n",L"ResetDDGI",L"cs_6_5");
        if(!reset)throw std::runtime_error("DDGI reset shader compilation failed");
        ps.CS={reset->GetBufferPointer(),reset->GetBufferSize()};
        Check(device->CreateComputePipelineState(&ps,IID_PPV_ARGS(&resetPSO)),"DDGI reset PSO creation failed");
    }
    void Create(ID3D12Device* d,View& v,ID3D12Resource* shadow,int rays){
        const auto& shaders=shaderVariants.at(rays);
        D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.NumDescriptors=HeapSize;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Check(d->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&v.heap)),"DDGI heap creation failed");
        v.stride=d->GetDescriptorHandleIncrementSize(heap.Type);
        v.constants=Buffer(d,sizeof(rtxgi::DDGIVolumeDescGPUPacked),false);
        v.upload=Buffer(d,256*DX12Context::FrameCount,true);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=DXGI_FORMAT_UNKNOWN;srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.NumElements=1;srv.Buffer.StructureByteStride=sizeof(rtxgi::DDGIVolumeDescGPUPacked);
        d->CreateShaderResourceView(v.constants.Get(),&srv,v.CPU(1));
        srv={};srv.Format=DXGI_FORMAT_R32_FLOAT;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2DArray.ArraySize=3;srv.Texture2DArray.MipLevels=1;
        d->CreateShaderResourceView(shadow,&srv,v.CPU(0));
        rtxgi::DDGIVolumeDesc desc{};desc.name=const_cast<char*>("SzEngine RTXGI DDGI");desc.rngSeed=731;
        desc.probeCounts={16,8,16};desc.probeSpacing={2,2,2};desc.probeNumRays=rays;
        desc.movementType=rtxgi::EDDGIVolumeMovementType::Scrolling;
        desc.probeNumIrradianceTexels=8;desc.probeNumIrradianceInteriorTexels=6;
        desc.probeNumDistanceTexels=16;desc.probeNumDistanceInteriorTexels=14;
        desc.probeMaxRayDistance=150;desc.probeNormalBias=.06f;desc.probeViewBias=.04f;
        desc.probeMinFrontfaceDistance=.2f;desc.probeRelocationEnabled=true;desc.probeClassificationEnabled=true;
        desc.probeRelocationNeedsReset=true;desc.probeClassificationNeedsReset=true;
        desc.probeRayDataFormat=rtxgi::EDDGIVolumeTextureFormat::F32x4;
        desc.probeIrradianceFormat=rtxgi::EDDGIVolumeTextureFormat::F16x4;
        desc.probeDistanceFormat=rtxgi::EDDGIVolumeTextureFormat::F16x2;
        desc.probeDataFormat=rtxgi::EDDGIVolumeTextureFormat::F16x4;
        desc.probeVariabilityFormat=rtxgi::EDDGIVolumeTextureFormat::F16;
        rtxgi::d3d12::DDGIVolumeResources r{};
        r.descriptorHeap.resources=v.heap.Get();r.descriptorHeap.entrySize=v.stride;r.descriptorHeap.constantsIndex=1;
        r.descriptorHeap.resourceIndices={2,8,3,9,4,10,5,11,6,12,7,13};
        r.constantsBuffer=v.constants.Get();r.managed.enabled=true;r.managed.device=d;
        auto byte=[&](UINT i){return rtxgi::ShaderBytecode{shaders[i]->GetBufferPointer(),shaders[i]->GetBufferSize()};};
        r.managed.probeBlendingIrradianceCS=byte(0);r.managed.probeBlendingDistanceCS=byte(1);
        r.managed.probeRelocation={byte(2),byte(3)};r.managed.probeClassification={byte(4),byte(5)};
        r.managed.probeVariability={byte(6),byte(7)};
        CheckSDK(v.volume.Create(desc,r),"DDGI volume creation failed");v.ready=true;
        std::cout<<"[RTXGI] SDK volume ready: 16x8x16 probes, "<<rays<<" rays/probe, "<<v.volume.GetGPUMemoryUsedInBytes()<<" bytes\n";
    }
};
DX12DDGI::DX12DDGI():impl(std::make_unique<Impl>()){}
DX12DDGI::~DX12DDGI()=default;
bool DX12DDGI::Update(ID3D12Device* d,ID3D12GraphicsCommandList* cmd,UINT frame,UINT view,UINT64 tlas,
    const std::vector<TraceInstance>& instances,glm::vec3 center,glm::vec4 sun,glm::vec4 sunColor,float skyIntensity,
    UINT64 atmosphere,UINT64 lights,ID3D12Resource* shadow)
{
    if(!settings.enabled||!tlas){for(auto& [key,v]:impl->views)if((key>>32)==view)v->revision=~0u;status=settings.enabled?"DXR unavailable or empty scene":"Disabled";return false;}
    if(instances.size()>MeshDescriptors/3){status="DDGI instance descriptor limit exceeded";return false;}
    const int rays=NormalizeRays(settings.rays);
    impl->Initialize(d,rays);
    auto& ptr=impl->views[Impl::Key(view,rays)];if(!ptr)ptr=std::make_unique<Impl::View>();auto& v=*ptr;
    if(!v.ready)impl->Create(d,v,shadow,rays);
    const float spacing=std::clamp(settings.spacing,.25f,20.0f);
    // SDK scrolling preserves overlapping probes and clears only newly exposed planes.
    // History is invalid after a significant change of the illumination.
    // Compare against the last reset snapshot, not against the immediately
    // preceding frame: slow edits must also eventually invalidate old GI.
    const bool lightChanged=v.updates>0&&(
        glm::dot(glm::vec3(v.historySun),glm::vec3(sun))<0.99939f ||
        glm::length(glm::vec3(v.historySunColor-sunColor))>0.08f ||
        std::abs(v.historySunColor.w-sunColor.w)>.15f*std::max(std::max(v.historySunColor.w,sunColor.w),.01f) ||
        std::abs(v.historySkyIntensity-skyIntensity)>.15f*std::max(std::max(v.historySkyIntensity,skyIntensity),.01f));
    const bool move=v.revision!=revision||v.spacing!=spacing||v.lastRelocation!=settings.relocation||v.lastClassification!=settings.classification||lightChanged;
    v.lastRelocation=settings.relocation;v.lastClassification=settings.classification;
    if(move){
        v.center=glm::floor(center/spacing)*spacing;v.spacing=spacing;v.revision=revision;v.updates=0;
        v.historySun=sun;v.historySunColor=sunColor;v.historySkyIntensity=skyIntensity;
        v.volume.SetOrigin({v.center.x,v.center.y,v.center.z});v.volume.SetProbeSpacing({spacing,spacing,spacing});
        v.volume.SetProbeRelocationNeedsReset(false);v.volume.SetProbeClassificationNeedsReset(false);
        CheckSDK(v.volume.ClearProbes(cmd),"DDGI probe clear failed");
    }
    v.volume.SetProbeRelocationEnabled(settings.relocation);v.volume.SetProbeClassificationEnabled(settings.classification);
    v.volume.SetScrollAnchor({center.x,center.y,center.z});
    v.volume.SetProbeHysteresis(v.updates==0?0.0f:std::clamp(settings.hysteresis,0.0f,.99f));v.volume.Update();
    const auto packed=v.volume.GetDescGPUPacked();Upload(v.upload.Get(),&packed,sizeof(packed),frame*256);
    Barrier(cmd,v.constants.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
    cmd->CopyBufferRegion(v.constants.Get(),0,v.upload.Get(),frame*256,sizeof(packed));
    Barrier(cmd,v.constants.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    struct Material{glm::vec4 albedo,emission;glm::uvec4 map;glm::vec4 uv;};std::vector<Material> materials;
    auto& retained=v.meshLifetime[frame];retained.clear();
    UINT descriptor=32+frame*MeshDescriptors;
    for(const auto& item:instances){
        if(!item.mesh->Vertices().BufferLocation||!item.mesh->GetIndexCount())continue;
        for(auto* resource:{item.mesh->VertexResource(),item.mesh->IndexResource(),item.albedoMap}){
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=DXGI_FORMAT_R32_TYPELESS;srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
            srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;srv.Buffer.NumElements=resource?UINT(resource->GetDesc().Width/4):1;
            d->CreateShaderResourceView(resource,&srv,v.CPU(descriptor++));if(resource)retained.emplace_back(resource);
        }
        glm::vec3 color=glm::clamp(item.color,0.0f,1.0f);
        for(int c=0;c<3;++c)color[c]=color[c]<=.04045f?color[c]/12.92f:std::pow((color[c]+.055f)/1.055f,2.4f);
        color*=1-std::clamp(item.metallic,0.0f,1.0f);
        materials.push_back({glm::vec4(color,item.alphaCutoff),glm::vec4(item.emission,item.twoSided?1.0f:0.0f),
            {item.albedoOffset,item.albedoSize,0,0},item.uvTransform});
    }
    const size_t bytes=std::max<size_t>(32,materials.size()*sizeof(Material));
    if(!v.materials[frame]||v.materials[frame]->GetDesc().Width<bytes)v.materials[frame]=Buffer(d,bytes,true);
    if(!materials.empty())Upload(v.materials[frame].Get(),materials.data(),materials.size()*sizeof(Material));
    auto* heap=v.heap.Get();cmd->SetDescriptorHeaps(1,&heap);cmd->SetComputeRootSignature(impl->traceRoot.Get());cmd->SetPipelineState(impl->tracePSO.Get());
    cmd->SetComputeRootShaderResourceView(0,tlas);cmd->SetComputeRootShaderResourceView(1,v.constants->GetGPUVirtualAddress());
    cmd->SetComputeRootDescriptorTable(2,v.GPU(9));cmd->SetComputeRootDescriptorTable(3,v.GPU(2));
    cmd->SetComputeRootDescriptorTable(4,v.GPU(32+frame*MeshDescriptors));
    cmd->SetComputeRootShaderResourceView(5,v.materials[frame]->GetGPUVirtualAddress());
    cmd->SetComputeRootShaderResourceView(6,atmosphere);cmd->SetComputeRootShaderResourceView(7,lights);
    const glm::vec4 lighting[]={sun,sunColor,{skyIntensity,0,0,0}};cmd->SetComputeRoot32BitConstants(8,12,lighting,0);
    if(move){
        auto* data=v.volume.GetProbeData();auto desc=data->GetDesc();
        Barrier(cmd,data,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cmd->SetPipelineState(impl->resetPSO.Get());cmd->SetComputeRootDescriptorTable(3,v.GPU(5));
        cmd->Dispatch(UINT((desc.Width+7)/8),(desc.Height+7)/8,desc.DepthOrArraySize);
        Barrier(cmd,data,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cmd->SetPipelineState(impl->tracePSO.Get());cmd->SetComputeRootDescriptorTable(3,v.GPU(2));
    }
    cmd->Dispatch(UINT(rays/32),2048,1);
    D3D12_RESOURCE_BARRIER uav{};uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;uav.UAV.pResource=v.volume.GetProbeRayData();cmd->ResourceBarrier(1,&uav);
    v.volume.TransitionResources(cmd,rtxgi::d3d12::EDDGIExecutionStage::POST_PROBE_TRACE);
    auto* volume=&v.volume;
    CheckSDK(rtxgi::d3d12::UpdateDDGIVolumeProbes(cmd,1,&volume),"DDGI blend failed");
    CheckSDK(rtxgi::d3d12::RelocateDDGIVolumeProbes(cmd,1,&volume),"DDGI relocation failed");
    CheckSDK(rtxgi::d3d12::ClassifyDDGIVolumeProbes(cmd,1,&volume),"DDGI classification failed");
    v.volume.TransitionResources(cmd,rtxgi::d3d12::EDDGIExecutionStage::PRE_GATHER_PS);
    Barrier(cmd,v.constants.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    v.gather=true;++v.updates;status="Active: 2048 probes / "+std::to_string(2048*rays)+" rays per update / "+std::to_string(v.volume.GetGPUMemoryUsedInBytes())+" SDK bytes";return true;
}
float DX12DDGI::HistoryConfidence(UINT view) const{
    auto it=impl->views.find(Impl::Key(view,NormalizeRays(settings.rays)));
    if(it==impl->views.end()||!it->second->gather)return 0.0f;
    // Fade in the probe estimate while the volume converges, rather than
    // replacing all sky lighting with incomplete irradiance on frame one.
    return std::clamp(float(it->second->updates)/48.0f,0.0f,1.0f);
}
void DX12DDGI::Bind(ID3D12GraphicsCommandList* cmd,UINT view)const{
    auto it=impl->views.find(Impl::Key(view,NormalizeRays(settings.rays)));if(it==impl->views.end()||!it->second->gather)return;
    const auto& v=*it->second;auto* heap=v.heap.Get();cmd->SetDescriptorHeaps(1,&heap);
    cmd->SetGraphicsRootDescriptorTable(1,v.GPU(0));cmd->SetGraphicsRootDescriptorTable(8,v.GPU(9));
    cmd->SetGraphicsRootShaderResourceView(9,v.constants->GetGPUVirtualAddress());
}
void DX12DDGI::End(ID3D12GraphicsCommandList* cmd,UINT view)const{
    auto it=impl->views.find(Impl::Key(view,NormalizeRays(settings.rays)));if(it==impl->views.end()||!it->second->gather)return;
    auto& v=*it->second;v.volume.TransitionResources(cmd,rtxgi::d3d12::EDDGIExecutionStage::POST_GATHER_PS);
    Barrier(cmd,v.constants.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);v.gather=false;
}
}
