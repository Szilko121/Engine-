#ifndef SZ_DDGI_COMMON
#define SZ_DDGI_COMMON
#define HLSL 1
#define RTXGI_COORDINATE_SYSTEM 2
#include "/RTXGI/shaders/ddgi/Irradiance.hlsl"
StructuredBuffer<DDGIVolumeDescGPUPacked> SzDDGIVolume : register(t23);
Texture2DArray<float4> SzDDGIIrradiance : register(t20);
Texture2DArray<float4> SzDDGIDistance : register(t21);
Texture2DArray<float4> SzDDGIData : register(t22);
SamplerState SzDDGISampler : register(s8);
DDGIVolumeResources SzDDGIResources()
{
    DDGIVolumeResources r;
    r.probeIrradiance=SzDDGIIrradiance;
    r.probeDistance=SzDDGIDistance;
    r.probeData=SzDDGIData;
    r.bilinearSampler=SzDDGISampler;
    return r;
}
float3 SzDDGIBlendDiffuse(float3 position,float3 normal,float3 view,float3 fallback,float3 diffuseBRDF,float intensity,float confidence)
{
    if(intensity<=0) return fallback;
    DDGIVolumeDescGPU volume=UnpackDDGIVolumeDescGPU(SzDDGIVolume[0]);
    float weight=DDGIGetVolumeBlendWeight(position,volume);
    if(weight<=0) return fallback;
    float3 bias=DDGIGetSurfaceBias(normal,-view,volume);
    float3 irradiance=DDGIGetVolumeIrradiance(position,bias,normal,volume,SzDDGIResources());
    if(!all(isfinite(irradiance)))return fallback;
    return lerp(fallback,diffuseBRDF*max(irradiance,0)*(intensity/3.14159265359f),weight*saturate(confidence));
}
// Surface diagnostics use the actual SDK volume and textures, not screen-space AO.
float3 SzDDGIDebug(float3 position,float3 normal,float3 view,float3 diffuseBRDF,int mode,float intensity)
{
    DDGIVolumeDescGPU volume=UnpackDDGIVolumeDescGPU(SzDDGIVolume[0]);
    float weight=DDGIGetVolumeBlendWeight(position,volume);
    if(weight<=0) return 0;
    float3 irradiance=DDGIGetVolumeIrradiance(position,DDGIGetSurfaceBias(normal,-view,volume),normal,volume,SzDDGIResources());
    if(mode==1)return diffuseBRDF*irradiance*(intensity/3.14159265359f)*weight;
    if(mode==2)return irradiance*weight;
    int3 base=DDGIGetBaseProbeGridCoords(position,volume);
    float closest=1e20f;int nearest=0;float3 probePos=0;
    [unroll] for(int i=0;i<8;i++){
        int3 coords=clamp(base+(int3(i,i>>1,i>>2)&1),int3(0,0,0),volume.probeCounts-1);
        int idx=DDGIGetScrollingProbeIndex(coords,volume);
        float3 p=DDGIGetProbeWorldPosition(coords,volume,SzDDGIData);
        float d=length(position-p);
        if(d<closest){closest=d;nearest=idx;probePos=p;}
    }
    if(mode==3){
        float3 direction=closest>.0001f?(position-probePos)/closest:normal;
        float3 uv=DDGIGetProbeUV(nearest,DDGIGetOctahedralCoordinates(direction),volume.probeNumDistanceInteriorTexels,volume);
        float mean=2.0f*SzDDGIDistance.SampleLevel(SzDDGISampler,uv,0).r;
        float shade=saturate(mean/max(volume.probeSpacing.x*4.0f,.01f));return shade.xxx*weight;
    }
    if(mode!=4)return 0;
    bool inactive=DDGILoadProbeState(nearest,SzDDGIData,volume)==RTXGI_DDGI_PROBE_STATE_INACTIVE;
    return (inactive?float3(1,.08,.04):float3(.08,1,.22))*weight*(1-saturate(closest/max(volume.probeSpacing.x,.01f)));
}
#endif
