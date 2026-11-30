#include "DDGICommon.hlsli"
#include "AtmosphereV2.hlsli"
#include "/RTXGI/shaders/ddgi/include/ProbeRayCommon.hlsl"
RaytracingAccelerationStructure DDGIScene : register(t5);
ByteAddressBuffer DDGIMeshes[] : register(t0,space2);
struct DDGIMaterial {float4 albedo;float4 emission;uint4 map;float4 uv;};
StructuredBuffer<DDGIMaterial> DDGIMaterials : register(t24);
ByteAddressBuffer DDGILights : register(t11);
RWTexture2DArray<float4> DDGIRays : register(u0);
cbuffer TraceLighting : register(b4) {float4 DDGISun;float4 DDGISunColor;float4 DDGISky;}
float3 DDGILinear(float3 color){color=saturate(color);return lerp(color/12.92f,pow((color+.055f)/1.055f,2.4f),step(.04045f,color));}
float4 DDGIAlbedo(uint instance,uint primitive,float2 bary)
{
    DDGIMaterial mat=DDGIMaterials[instance];
    if(mat.map.y==0)return 1;
    uint3 indices=DDGIMeshes[NonUniformResourceIndex(instance*3+1)].Load3(primitive*12);
    float2 a=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*3)].Load2(indices.x*36+24));
    float2 b=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*3)].Load2(indices.y*36+24));
    float2 c=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*3)].Load2(indices.z*36+24));
    float2 uv=(a*(1-bary.x-bary.y)+b*bary.x+c*bary.y)*mat.uv.xy+mat.uv.zw;
    uint2 p=uint2(frac(uv)*mat.map.y);
    uint packed=DDGIMeshes[NonUniformResourceIndex(instance*3+2)].Load(mat.map.x+4*(p.y*mat.map.y+p.x));
    float4 color=float4((packed>>16)&255,(packed>>8)&255,packed&255,packed>>24)/255.0f;
    color.rgb=lerp(color.rgb/12.92f,pow((color.rgb+.055f)/1.055f,2.4f),step(.04045f,color.rgb));
    return color;
}
[numthreads(8,8,1)]
void ResetDDGI(uint3 tid:SV_DispatchThreadID)
{
    uint w,h,layers;DDGIRays.GetDimensions(w,h,layers);
    if(all(tid<uint3(w,h,layers)))DDGIRays[tid]=0;
}
bool DDGIShadow(float3 p,float3 d,float distance)
{
    RayDesc ray;ray.Origin=p;ray.Direction=d;ray.TMin=0.005f;ray.TMax=distance;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(DDGIScene,0,255,ray);
    while(q.Proceed()){
        if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE &&
            DDGIAlbedo(q.CandidateInstanceIndex(),q.CandidatePrimitiveIndex(),q.CandidateTriangleBarycentrics()).a>=DDGIMaterials[q.CandidateInstanceIndex()].albedo.a)
            q.CommitNonOpaqueTriangleHit();
    }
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
    if(volume.probeClassificationEnabled && DDGILoadProbeState(storageIndex,SzDDGIData,volume)==RTXGI_DDGI_PROBE_STATE_INACTIVE && rayIndex>=RTXGI_DDGI_NUM_FIXED_RAYS)return;
    float3 origin=DDGIGetProbeWorldPosition(coords,volume,SzDDGIData);
    float3 direction=DDGIGetProbeRayDirection(rayIndex,volume);
    uint3 output=DDGIGetRayDataTexelCoords(rayIndex,storageIndex,volume);
    RayDesc ray;ray.Origin=origin;ray.Direction=direction;ray.TMin=0;ray.TMax=volume.probeMaxRayDistance;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(DDGIScene,0,255,ray);
    while(q.Proceed()){
        if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE &&
            DDGIAlbedo(q.CandidateInstanceIndex(),q.CandidatePrimitiveIndex(),q.CandidateTriangleBarycentrics()).a>=DDGIMaterials[q.CandidateInstanceIndex()].albedo.a)
            q.CommitNonOpaqueTriangleHit();
    }
    if(q.CommittedStatus()==COMMITTED_NOTHING){
        // A miss samples the independent sky, not the directional-light tint.
        // Actual hits still bounce the colored solar radiance below.
        float3 sky=SzAtmoSky(direction)*max(DDGISunColor.w,0.0f)*max(DDGISky.x,0.0f);
        DDGIStoreProbeRayMiss(DDGIRays,output,volume,sky);return;
    }
    float distance=q.CommittedRayT();
    uint instance=q.CommittedInstanceIndex();
    DDGIMaterial mat=DDGIMaterials[instance];
    if(!q.CommittedTriangleFrontFace()&&mat.emission.w==0){
        DDGIStoreProbeRayBackfaceHit(DDGIRays,output,volume,distance);return;
    }
    if((volume.probeRelocationEnabled||volume.probeClassificationEnabled)&&rayIndex<RTXGI_DDGI_NUM_FIXED_RAYS){
        DDGIStoreProbeRayFrontfaceHit(DDGIRays,output,volume,distance);return;
    }
    uint3 indices=DDGIMeshes[NonUniformResourceIndex(instance*3+1)].Load3(q.CommittedPrimitiveIndex()*12);
    float3 a=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*3)].Load3(indices.x*36));
    float3 b=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*3)].Load3(indices.y*36));
    float3 c=asfloat(DDGIMeshes[NonUniformResourceIndex(instance*3)].Load3(indices.z*36));
    float3 normal=normalize(mul(cross(b-a,c-a),(float3x3)q.CommittedWorldToObject3x4()));
    if(dot(normal,direction)>0)normal=-normal;
    float3 hit=origin+direction*distance;
    float3 offset=hit+normal*0.01f;
    mat.albedo.rgb*=DDGIAlbedo(instance,q.CommittedPrimitiveIndex(),q.CommittedTriangleBarycentrics()).rgb;
    float3 incident=0;
    float ndl=saturate(dot(normal,DDGISun.xyz));
    if(ndl>0&&!DDGIShadow(offset,DDGISun.xyz,volume.probeMaxRayDistance))
        incident+=DDGILinear(DDGISunColor.rgb)*DDGISunColor.w*SzAtmoSunT(SZ_R+max(.002f,hit.y*.001f),DDGISun.y)*ndl;
    uint count=DDGILights.Load(0);
    for(uint i=0;i<count;++i){
        uint addr=32+i*64;
        float4 pos=asfloat(DDGILights.Load4(addr)),color=asfloat(DDGILights.Load4(addr+16));
        float4 axis=asfloat(DDGILights.Load4(addr+32)),spot=asfloat(DDGILights.Load4(addr+48));
        float3 delta=pos.xyz-hit;float d2=max(dot(delta,delta),0.0001f),d=sqrt(d2);float3 l=delta/d;
        float attenuation=pos.w/max(d2,.04f);
        if(color.w>0)attenuation*=pow(saturate(1-pow(d/color.w,4)),2);
        if(axis.w>0)attenuation*=pow(saturate((dot(-l,axis.xyz)-spot.y)/max(spot.x-spot.y,.0001f)),2);
        float cosine=saturate(dot(normal,l));
        if(attenuation*cosine>0&&!DDGIShadow(offset,l,max(0.006f,d-0.02f)))incident+=DDGILinear(color.rgb)*(attenuation*cosine);
    }
    float weight=DDGIGetVolumeBlendWeight(hit,volume);
    float3 indirect=0;
    if(weight>0)indirect=max(0,DDGIGetVolumeIrradiance(hit,DDGIGetSurfaceBias(normal,direction,volume),normal,volume,SzDDGIResources()))*weight;
    if(!all(isfinite(indirect)))indirect=0;
    float3 radiance=max(0,mat.emission.rgb+min(mat.albedo.rgb,0.95f)*(incident+indirect)/3.14159265359f);
    if(!all(isfinite(radiance)))radiance=0;
    DDGIStoreProbeRayFrontfaceHit(DDGIRays,output,volume,radiance,distance);
}
