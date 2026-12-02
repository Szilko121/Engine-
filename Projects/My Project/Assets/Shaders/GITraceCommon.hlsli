#ifndef SZ_GI_TRACE_COMMON
#define SZ_GI_TRACE_COMMON
// ---------------------------------------------------------------------------
// Shared low-level helpers for the SzEngine dynamic global illumination.
//
// Two passes consume this header:
//   * DDGITrace.hlsl  - irradiance probe volume tracing (camera-attached grid),
//   * GIScreen.hlsl   - Lumen-style screen-space gather around the viewsurfacePoint.
//
// The helpers only touch resources that exist in both passes:
//   t5                  - ray tracing TLAS (root SRV in the pass root signature)
//   t0, space2          - per-instance mesh vertex/index/albedo descriptor table
//   t24/t6              - per-instance GI material records
//   t11/t9              - raw light records (header, lights, tile lists)
// ---------------------------------------------------------------------------

#include "AtmosphereV2.hlsli"
#include "GIBSDF.hlsli"

#ifndef GI_MATERIALS_REGISTER
#define GI_MATERIALS_REGISTER t24
#endif
#ifndef GI_LIGHTS_REGISTER
#define GI_LIGHTS_REGISTER t11
#endif

// One material record per TLAS instance. Matches the layout uploaded by
// DX12DDGI::Update from src/Renderer/DX12/DX12DDGI.cpp.
struct ScreenGIMaterial
{
    float4 albedo;    // rgb = base colour, a = alpha cutoff
    float4 emission;  // rgb = emission,    w = two sided flag
    uint4  map;       // x = albedo byte offset, y = width, z = mask/table offset, w = flags
    float4 uv;        // xy = uv scale,     zw = uv offset
    float4 surface;   // metallic, roughness, reflectance, clear coat
    float4 extra;     // coat roughness, leaf transmission, atlas layer, reserved
};

RaytracingAccelerationStructure GITraceScene : register(t5);
ByteAddressBuffer GITraceMeshes[] : register(t0, space2);
StructuredBuffer<ScreenGIMaterial> GITraceMaterials : register(GI_MATERIALS_REGISTER);
ByteAddressBuffer GITraceLights : register(GI_LIGHTS_REGISTER);

// sRGB texture samples arrive as stored; the GI buffer needs linear values.
float3 GITraceLinear(float3 c)
{
    c = saturate(c);
    return lerp(c / 12.92f, pow((c + .055f) / 1.055f, 2.4f), step(.04045f, c));
}

// Map flags mirror TraceInstance::MapFlag in DX12TraceScene.hpp.
static const uint GI_ALPHA_A=1u,GI_ALPHA_R=2u,GI_METALLIC_B=4u,GI_ATLAS_TABLE=8u;
float2 GIHitUV(uint instance,uint primitive,float2 bary,ScreenGIMaterial mat)
{
    uint3 idx=GITraceMeshes[NonUniformResourceIndex(instance*3+1)].Load3(primitive*12);
    float2 a=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load2(idx.x*36+24));
    float2 b=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load2(idx.y*36+24));
    float2 c=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load2(idx.z*36+24));
    return (a*(1-bary.x-bary.y)+b*bary.x+c*bary.y)*mat.uv.xy+mat.uv.zw;
}
float4 GIMapTexel(uint instance,int2 pixel,uint size,uint offset,bool srgb)
{
    uint2 wrapped=uint2(pixel)&(size-1u);
    uint packed=GITraceMeshes[NonUniformResourceIndex(instance*3+2)].Load(offset+4u*(wrapped.y*size+wrapped.x));
    float4 rgba=float4((packed>>16)&255u,(packed>>8)&255u,packed&255u,(packed>>24)&255u)/255.0f;
    if(srgb)rgba.rgb=GITraceLinear(rgba.rgb);
    return rgba;
}
float4 GISampleMap(uint instance,float2 uv,uint size,uint offset,bool srgb)
{
    float2 pos=frac(uv)*size-.5f;
    int2 corner=int2(floor(pos));float2 t=frac(pos);
    return lerp(lerp(GIMapTexel(instance,corner,size,offset,srgb),
                     GIMapTexel(instance,corner+int2(1,0),size,offset,srgb),t.x),
                lerp(GIMapTexel(instance,corner+int2(0,1),size,offset,srgb),
                     GIMapTexel(instance,corner+1,size,offset,srgb),t.x),t.y);
}
void GIResolveAlbedoMap(uint instance,ScreenGIMaterial mat,out uint size,out uint offset)
{
    size=mat.map.y;offset=mat.map.x;
    if((mat.map.w&GI_ATLAS_TABLE)!=0){
        uint capacity;
        GITraceMeshes[NonUniformResourceIndex(instance*3+2)].GetDimensions(capacity);
        uint2 entry=GITraceMeshes[NonUniformResourceIndex(instance*3+2)].Load2(mat.map.z+8u*(uint)mat.extra.z);
        uint base=mat.map.z+entry.x;
        if(entry.y>0&&entry.y<=4096&&(entry.y&(entry.y-1u))==0&&
            base>=mat.map.z&&base<=capacity&&4u*entry.y*entry.y<=capacity-base){
            size=entry.y;offset=base;
        }
    }
}
// Alpha is sampled from the same channel as the primary material.
float GITraceAlpha(uint instance,uint primitive,float2 bary)
{
    ScreenGIMaterial mat=GITraceMaterials[instance];
    if(mat.map.y==0||mat.albedo.a<=0.0f||
       (mat.map.w&(GI_ALPHA_A|GI_ALPHA_R))==0)return 1.0f;
    float2 uv=GIHitUV(instance,primitive,bary,mat);
    if((mat.map.w&GI_ALPHA_R)!=0)
        return GISampleMap(instance,uv,mat.map.y,mat.map.z,false).r;
    return GISampleMap(instance,uv,mat.map.y,mat.map.x,false).a;
}
// Construct one linear material for both direct and continuation BSDFs.
GIBSDF GITraceMaterial(uint instance,uint primitive,float2 bary)
{
    ScreenGIMaterial mat=GITraceMaterials[instance];
    GIBSDF m;
    m.baseColor=mat.albedo.rgb;
    m.metallic=mat.surface.x;
    m.roughness=mat.surface.y;
    m.coat=mat.surface.w;
    m.coatRoughness=mat.extra.x;
    if(mat.map.y>0){
        float2 uv=GIHitUV(instance,primitive,bary,mat);
        uint size,offset;GIResolveAlbedoMap(instance,mat,size,offset);
        m.baseColor*=GISampleMap(instance,uv,size,offset,true).rgb;
        if((mat.map.w&GI_METALLIC_B)!=0)
            m.metallic=GISampleMap(instance,uv,mat.map.y,mat.map.z,false).b;
    }
    m.baseColor=saturate(m.baseColor);
    m.metallic=saturate(m.metallic);
    float dielectric=lerp(.16f*mat.surface.z*mat.surface.z,.025f,saturate(mat.extra.y*3.0f));
    m.f0=lerp(dielectric.xxx,m.baseColor,m.metallic);
    float3 coated=saturate(m.f0*(m.f0*(.941892f-.263008f*m.f0)+.346479f)-.0285998f);
    m.f0=lerp(m.f0,coated,m.coat);
    return m;
}

// Derive the outward geometric normal from triangle positions, oriented by
// the authored vertex normals rather than assuming a DXR winding convention.
// Use geometric normals for ray origins/hemisphere sampling, smooth normals
// for direct shading only. Inverse transpose handles non-uniform transforms.
float3 GITraceHitNormal(uint instance,uint primitive,float2 bary,float3x4 worldToObject,
    float3 direction,out float3 shadingNormal,out bool backFace)
{
    uint3 idx=GITraceMeshes[NonUniformResourceIndex(instance*3+1)].Load3(primitive*12);
    float3 a=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load3(idx.x*36));
    float3 b=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load3(idx.y*36));
    float3 c=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load3(idx.z*36));
    float3 na=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load3(idx.x*36+12));
    float3 nb=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load3(idx.y*36+12));
    float3 nc=asfloat(GITraceMeshes[NonUniformResourceIndex(instance*3)].Load3(idx.z*36+12));
    float3 face=cross(b-a,c-a);
    float3 reference=na+nb+nc;
    if(all(isfinite(reference))&&dot(face,reference)<0.0f)face=-face;
    float3 n=mul(face,(float3x3)worldToObject);
    float len2=dot(n,n);
    if(!isfinite(len2)||len2<1e-16f){shadingNormal=-direction;backFace=false;return -direction;}
    n*=rsqrt(len2);
    backFace=dot(n,direction)>0.0f;
    if(backFace)n=-n;
    float3 sn=mul(na*(1-bary.x-bary.y)+nb*bary.x+nc*bary.y,(float3x3)worldToObject);
    float sn2=dot(sn,sn);
    shadingNormal=n;
    if(isfinite(sn2)&&sn2>1e-16f){
        sn*=rsqrt(sn2);
        if(backFace)sn=-sn;
        if(dot(sn,n)>.01f&&dot(sn,direction)<0.0f)shadingNormal=sn;
    }
    return n;
}

// Shadow ray against the TLAS with masked-hit support.
bool GITraceShadow(float3 origin, float3 direction, float distance)
{
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = 0.005f;
    ray.TMax = distance;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(GITraceScene, 0, 1, ray);
    while (q.Proceed())
    {
        if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            uint instance = q.CandidateInstanceIndex();
            float alpha = GITraceAlpha(instance, q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics());
            if (alpha >= GITraceMaterials[instance].albedo.a)
                q.CommitNonOpaqueTriangleHit();
        }
    }
    return q.CommittedStatus() != COMMITTED_NOTHING;
}

// Direct illumination at a surface surfacePoint: sun (with shadows) plus surfacePoint and
// spot lights. sunColor carries the solar radiance in xyz. The shadows flag
// allows the second indirect bounce to skip the extra shadow rays.
uint GIHash(uint x)
{
    x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);
}
float3 GITraceIncident(float3 surfacePoint,float3 normal,float3 geometricNormal,float3 v,GIBSDF material,float3 sunDir,float3 sunRadiance,bool shadows,uint sampleSeed)
{
    float3 incident = 0.0f;
    float ndl = saturate(dot(normal, sunDir));
    if (ndl > 0.0f && dot(geometricNormal,sunDir)>0.0f && (!shadows || !GITraceShadow(surfacePoint, sunDir, 150.0f)))
    {
        float pdf;
        incident+=sunRadiance*GIEvalBSDF(material,normal,v,sunDir,pdf);
    }
    // All lights remain eligible. For many lights use a global power-weighted
    // alias table with 10% uniform support. This is a bounded baseline NEE
    // estimator, not ReSTIR/NEE-AT; the selected light's inverse PMF is used.
    uint count=GITraceLights.Load(0);
    uint budget=min(count,8u);
    uint aliasBase=32u+64u*count;
    for(uint s=0;s<budget;++s)
    {
        uint i=s;
        float invPdf=1.0f;
        if(count>budget){
            uint bits=GIHash(sampleSeed+s*0x9e3779b9u);
            uint coin=GIHash(bits^0x68bc21ebu);
            uint column=min(count-1u,(uint)((float(bits>>8)*(1.0f/16777216.0f))*float(count)));
            uint4 entry=GITraceLights.Load4(aliasBase+16u*column);
            i=(float(coin>>8)*(1.0f/16777216.0f))<asfloat(entry.x)?column:entry.y;
            invPdf=asfloat(GITraceLights.Load(aliasBase+16u*i+8u))/float(budget);
        }
        uint addr=32+i*64;
        float4 pos = asfloat(GITraceLights.Load4(addr));
        float4 color = asfloat(GITraceLights.Load4(addr + 16));
        float4 axis = asfloat(GITraceLights.Load4(addr + 32));
        float4 spot = asfloat(GITraceLights.Load4(addr + 48));
        float3 delta = pos.xyz - surfacePoint;
        float d2 = max(dot(delta, delta), 0.0001f);
        float d = sqrt(d2);
        float3 l = delta / d;
        float attenuation = pos.w / max(d2, 0.04f);
        if (color.w > 0.0f) attenuation *= pow(saturate(1 - pow(d / color.w, 4.0f)), 2.0f);
        if (axis.w > 0.0f) attenuation *= pow(saturate((dot(-l, axis.xyz) - spot.y) / max(spot.x - spot.y, 0.0001f)), 2.0f);
        float cosine = saturate(dot(normal, l));
        if(attenuation*cosine>0.0f&&dot(geometricNormal,l)>0.0f&&
           (!shadows||!GITraceShadow(surfacePoint,l,max(.006f,d-.02f))))
        {
            float pdf;
            incident+=GITraceLinear(color.rgb)*(attenuation*invPdf)*GIEvalBSDF(material,normal,v,l,pdf);
        }
    }
    return incident;
}

// Cosine-weighted direction around a normal, matching the Unreal
// Lumen/LightTracing cosine hemisphere sampling helpers.
float3 GICosineHemisphere(float3 normal, float2 xi)
{
    float a = 6.2831853f * xi.x;
    float r = sqrt(xi.y);
    float3 up = abs(normal.z) < 0.999f ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tx = normalize(cross(up, normal));
    float3 ty = cross(normal, tx);
    return normalize(normal*sqrt(max(0.0f,1.0f-xi.y)) + (tx * cos(a) + ty * sin(a)) * r);
}

struct GIPathHit {
    float3 position;
    float3 geometricNormal;
    float3 shadingNormal;
    float3 emission;
    GIBSDF material;
    float distance;
    uint kind; // 0 miss; 1 usable hit; 2 backface of closed surface
};
GIPathHit GITracePathHit(float3 origin,float3 direction,float tMin,float tMax)
{
    GIPathHit h=(GIPathHit)0;
    h.distance=tMax;
    RayDesc ray;
    ray.Origin=origin;ray.Direction=direction;ray.TMin=tMin;ray.TMax=tMax;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(GITraceScene,0,1,ray);
    while(q.Proceed()){
        if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE){
            uint instance=q.CandidateInstanceIndex();
            if(GITraceAlpha(instance,q.CandidatePrimitiveIndex(),q.CandidateTriangleBarycentrics())>=
                GITraceMaterials[instance].albedo.a)q.CommitNonOpaqueTriangleHit();
        }
    }
    if(q.CommittedStatus()==COMMITTED_NOTHING)return h;
    uint instance=q.CommittedInstanceIndex(),primitive=q.CommittedPrimitiveIndex();
    float2 bary=q.CommittedTriangleBarycentrics();
    ScreenGIMaterial mat=GITraceMaterials[instance];
    h.distance=q.CommittedRayT();
    bool backFace;
    h.geometricNormal=GITraceHitNormal(instance,primitive,bary,q.CommittedWorldToObject3x4(),
        direction,h.shadingNormal,backFace);
    if(backFace&&mat.emission.w==0){
        h.kind=2;h.distance=-max(h.distance,.0001f);return h;
    }
    h.kind=1;
    h.position=origin+direction*h.distance;
    h.material=GITraceMaterial(instance,primitive,bary);
    h.emission=max(mat.emission.rgb,0.0f);
    return h;
}
float GINextRandom(inout uint seed){
    seed=GIHash(seed+0x9e3779b9u);
    return float(seed>>8)*(1.0f/16777216.0f);
}
// Iterative opaque-surface path transport. Point/spot and directional
// lights are sampled by NEE; their delta distributions cannot be hit by a
// BSDF sample. Emissive geometry is visible through path hits. Analytic sky
// is still composed by the raster renderer: callers pass zero on a miss.
float3 GITraceSurfaceRadiance(float3 origin,float3 direction,float3 sunDir,float3 sunRadiance,float3 missFill,
    float tMin,float tMax,bool shadows,int bounces,uint seed,out float hitDistance)
{
    float3 radiance=0,throughput=1;
    hitDistance=tMax;
    seed=GIHash(seed^asuint(origin.x)^GIHash(asuint(origin.y))^GIHash(asuint(origin.z)));
    [loop]for(int bounce=0;bounce<clamp(bounces,1,4);++bounce){
        GIPathHit h=GITracePathHit(origin,direction,tMin,tMax);
        if(bounce==0)hitDistance=h.distance;
        if(h.kind==0){radiance+=throughput*missFill;break;}
        if(h.kind==2)break;
        float3 v=-direction;
        float3 point=h.position+h.geometricNormal*.012f;
        radiance+=throughput*(h.emission+GITraceIncident(point,h.shadingNormal,h.geometricNormal,
            v,h.material,sunDir,sunRadiance,shadows,GIHash(seed+uint(bounce))));
        if(bounce+1>=bounces)break;
        float3 xi;
        xi.x=GINextRandom(seed);xi.y=GINextRandom(seed);xi.z=GINextRandom(seed);
        float3 nextDirection,weight;
        if(!GISampleBSDF(h.material,h.shadingNormal,v,xi,nextDirection,weight)||
           dot(nextDirection,h.geometricNormal)<=0.0f)break;
        throughput*=weight;
        if(!all(isfinite(throughput)))break;
        float peak=max(throughput.x,max(throughput.y,throughput.z));
        if(peak<=1e-6f)break;
        if(bounce>=1){
            float survival=clamp(peak,.05f,.95f);
            if(GINextRandom(seed)>=survival)break;
            throughput/=survival;
        }
        origin=point;direction=nextDirection;tMin=.005f;tMax=40.0f;
    }
    return all(isfinite(radiance))?max(radiance,0.0f):0.0f;
}
#endif // SZ_GI_TRACE_COMMON
