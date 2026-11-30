#include "DDGICommon.hlsli"
#include "AtmosphereV2.hlsli"
#include "/RTXGI/shaders/ddgi/include/ProbeRayCommon.hlsl"
RaytracingAccelerationStructure DDGIScene : register(t5);
ByteAddressBuffer DDGIMeshes[] : register(t0,space2);
struct DDGIMaterial {float4 albedo;float4 emission;};
StructuredBuffer<DDGIMaterial> DDGIMaterials : register(t24);
ByteAddressBuffer DDGILights : register(t11);
RWTexture2DArray<float4> DDGIRays : register(u0);
cbuffer TraceLighting : register(b4) {float4 DDGISun;float4 DDGISunColor;float4 DDGISky;}
[numthreads(8,8,1)]
void ResetDDGI(uint3 tid:SV_DispatchThreadID)
{
    uint w,h,layers;DDGIRays.GetDimensions(w,h,layers);
    if(all(tid<uint3(w,h,layers)))DDGIRays[tid]=0;
}
bool DDGIShadow(float3 p,float3 d,float distance)
{
    RayDesc ray;ray.Origin=p;ray.Direction=d;ray.TMin=0.005f;ray.TMax=distance;
    RayQuery<RAY_FLAG_FORCE_OPAQUE|RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(DDGIScene,0,255,ray);
    while(q.Proceed()){}
    return q.CommittedStatus()!=COMMITTED_NOTHING;
}
[numthreads(32,1,1)]
void TraceDDGI(uint3 tid:SV_DispatchThreadID)
{
    DDGIVolumeDescGPU volume=UnpackDDGIVolumeDescGPU(SzDDGIVolume[0]);
    uint rayIndex=tid.x, probeIndex=tid.y;
    if(rayIndex>=volume.probeNumRays || probeIndex>=uint(volume.probeCounts.x*volume.probeCounts.y*volume.probeCounts.z))return;
    int3 coords=DDGIGetProbeCoords(probeIndex,volume);
    uint storageIndex=DDGIGetScrollingProbeIndex(coords,volume);
    if(DDGILoadProbeState(storageIndex,SzDDGIData,volume)==RTXGI_DDGI_PROBE_STATE_INACTIVE && rayIndex>=RTXGI_DDGI_NUM_FIXED_RAYS)return;
    float3 origin=DDGIGetProbeWorldPosition(coords,volume,SzDDGIData);
    float3 direction=DDGIGetProbeRayDirection(rayIndex,volume);
    uint3 output=DDGIGetRayDataTexelCoords(rayIndex,storageIndex,volume);
    RayDesc ray;ray.Origin=origin;ray.Direction=direction;ray.TMin=0;ray.TMax=volume.probeMaxRayDistance;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(DDGIScene,0,255,ray);
    while(q.Proceed()){}
    if(q.CommittedStatus()==COMMITTED_NOTHING){
        float3 sky=SzAtmoSpec(direction,0)*DDGISunColor.rgb*DDGISky.x;
        DDGIStoreProbeRayMiss(DDGIRays,output,volume,sky);return;
    }
    float distance=q.CommittedRayT();
    if(!q.CommittedTriangleFrontFace()){
        DDGIStoreProbeRayBackfaceHit(DDGIRays,output,volume,distance);return;
    }
    if(rayIndex<RTXGI_DDGI_NUM_FIXED_RAYS){
        DDGIStoreProbeRayFrontfaceHit(DDGIRays,output,volume,distance);return;
    }
    uint instance=q.CommittedInstanceIndex();
    uint3 indices=DDGIMeshes[NonUniformResourceIndex(instance*2+1)].Load3(q.CommittedPrimitiveIndex()*12);
    float3 a=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*2)].Load3(indices.x*36));
    float3 b=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*2)].Load3(indices.y*36));
    float3 c=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*2)].Load3(indices.z*36));
    float3 normal=normalize(mul(cross(b-a,c-a),(float3x3)q.CommittedWorldToObject3x4()));
    if(dot(normal,direction)>0)normal=-normal;
    float3 hit=origin+direction*distance;
    float3 offset=hit+normal*0.01f;
    DDGIMaterial mat=DDGIMaterials[instance];
    float3 incident=0;
    float ndl=saturate(dot(normal,DDGISun.xyz));
    if(ndl>0&&!DDGIShadow(offset,DDGISun.xyz,volume.probeMaxRayDistance))incident+=DDGISunColor.rgb*ndl;
    uint count=DDGILights.Load(0);
    for(uint i=0;i<count;++i){
        uint addr=32+i*64;
        float4 pos=asfloat(DDGILights.Load4(addr)),color=asfloat(DDGILights.Load4(addr+16));
        float4 axis=asfloat(DDGILights.Load4(addr+32)),spot=asfloat(DDGILights.Load4(addr+48));
        float3 delta=pos.xyz-hit;float d2=max(dot(delta,delta),0.0001f),d=sqrt(d2);float3 l=delta/d;
        float attenuation=pos.w/d2;
        if(color.w>0)attenuation*=pow(saturate(1-pow(d/color.w,4)),2);
        if(axis.w>0)attenuation*=smoothstep(spot.y,max(spot.x,spot.y+0.0001f),dot(-l,normalize(axis.xyz)));
        float cosine=saturate(dot(normal,l));
        if(attenuation*cosine>0&&!DDGIShadow(offset,l,max(0.006f,d-0.02f)))incident+=color.rgb*(attenuation*cosine);
    }
    float3 indirect=DDGIGetVolumeIrradiance(hit,DDGIGetSurfaceBias(normal,direction,volume),normal,volume,SzDDGIResources());
    float3 radiance=mat.emission.rgb+min(mat.albedo.rgb,0.95f)*(incident+indirect)/3.14159265359f;
    DDGIStoreProbeRayFrontfaceHit(DDGIRays,output,volume,radiance,distance);
}
