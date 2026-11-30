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
cbuffer SzDDGIControl : register(b3) { float4 SzDDGIOptions; }
DDGIVolumeResources SzDDGIResources()
{
    DDGIVolumeResources r;
    r.probeIrradiance=SzDDGIIrradiance;
    r.probeDistance=SzDDGIDistance;
    r.probeData=SzDDGIData;
    r.bilinearSampler=SzDDGISampler;
    return r;
}
float3 SzDDGIDiffuse(float3 position,float3 normal,float3 view,float3 fallback)
{
    if(SzDDGIOptions.x<=0) return fallback;
    DDGIVolumeDescGPU volume=UnpackDDGIVolumeDescGPU(SzDDGIVolume[0]);
    float weight=DDGIGetVolumeBlendWeight(position,volume);
    if(weight<=0) return fallback;
    float3 bias=DDGIGetSurfaceBias(normal,-view,volume);
    float3 irradiance=DDGIGetVolumeIrradiance(position,bias,normal,volume,SzDDGIResources());
    return lerp(fallback,irradiance*(SzDDGIOptions.x/3.14159265359f),weight);
}
#endif
