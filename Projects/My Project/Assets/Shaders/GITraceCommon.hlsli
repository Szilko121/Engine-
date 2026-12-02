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
// Diffuse-only response at secondary hits, with metallic maps and a
// conservative dielectric/clearcoat energy allowance. This is not yet a
// full sampled layered BSDF; specular/transmission paths are future work.
float3 GITraceAlbedo(uint instance,uint primitive,float2 bary)
{
    ScreenGIMaterial mat=GITraceMaterials[instance];
    float3 rgb=mat.albedo.rgb;
    float metallic=mat.surface.x;
    if(mat.map.y>0){
        float2 uv=GIHitUV(instance,primitive,bary,mat);
        uint size,offset;GIResolveAlbedoMap(instance,mat,size,offset);
        rgb*=GISampleMap(instance,uv,size,offset,true).rgb;
        if((mat.map.w&GI_METALLIC_B)!=0)
            metallic=GISampleMap(instance,uv,mat.map.y,mat.map.z,false).b;
    }
    float dielectric=lerp(.16f*mat.surface.z*mat.surface.z,.025f,saturate(mat.extra.y*3.0f));
    return saturate(rgb)*(1-saturate(metallic))*(1-saturate(dielectric))*(1-.04f*mat.surface.w);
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
float3 GITraceIncident(float3 surfacePoint,float3 normal,float3 geometricNormal,float3 sunDir,float3 sunRadiance,bool shadows,uint sampleSeed)
{
    float3 incident = 0.0f;
    float ndl = saturate(dot(normal, sunDir));
    if (ndl > 0.0f && dot(geometricNormal,sunDir)>0.0f && (!shadows || !GITraceShadow(surfacePoint, sunDir, 150.0f)))
        incident += sunRadiance * ndl;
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
        if (attenuation * cosine > 0.0f && dot(geometricNormal,l)>0.0f && !GITraceShadow(surfacePoint, l, max(0.006f, d - 0.02f)))
            incident += GITraceLinear(color.rgb) * (attenuation * cosine * invPdf);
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

// Single ray evaluation. HLSL does not allow recursion, so the second bounce is
// expanded in GITraceSurfaceRadiance below. Outputs carry the hit data needed
// to continue the path. Misses report a zero normal.
float3 GITraceSurfaceRadianceCore(float3 origin, float3 direction, float3 sunDir, float3 sunRadiance,
    float3 missFill, float tMin, float tMax, bool shadows, out float3 surfacePoint, out float3 normal, out float3 albedo,out float hitDistance)
{
    hitDistance=tMax;
    surfacePoint = float3(0, 0, 0);
    normal = float3(0, 0, 0);
    albedo = float3(0, 0, 0);
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = tMin;
    ray.TMax = tMax;
    RayQuery<RAY_FLAG_NONE> q;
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
    if (q.CommittedStatus() == COMMITTED_NOTHING) return missFill;
    uint instance = q.CommittedInstanceIndex();
    ScreenGIMaterial mat = GITraceMaterials[instance];
    hitDistance=q.CommittedRayT();
    float3 shadingNormal;bool backFace;
    normal=GITraceHitNormal(instance,q.CommittedPrimitiveIndex(),q.CommittedTriangleBarycentrics(),
        q.CommittedWorldToObject3x4(),direction,shadingNormal,backFace);
    if(backFace&&mat.emission.w==0.0f){
        normal=0.0f;hitDistance=-max(hitDistance,.0001f);return missFill;
    }
    float3 hit = origin + direction * q.CommittedRayT();
    surfacePoint = hit + normal * 0.012f;
    albedo = GITraceAlbedo(instance,q.CommittedPrimitiveIndex(),q.CommittedTriangleBarycentrics());
    return max(0.0f, mat.emission.rgb + min(albedo, 0.95f) *
        GITraceIncident(surfacePoint,shadingNormal,normal,sunDir,sunRadiance,shadows,
            GIHash(asuint(surfacePoint.x)^GIHash(asuint(surfacePoint.y))^GIHash(asuint(surfacePoint.z))^
                   GIHash(asuint(direction.x))^GIHash(asuint(direction.y))^GIHash(asuint(direction.z)))) / 3.14159265359f);
}

// One short ray: returns the radiance a diffuse probe would observe. Misses
// return the caller supplied environment fill (sky), never black. With
// bounces > 1 one cosine weighted secondary ray adds the second bounce so
// light bleeding through doorways and corners is visible in the GI.
float3 GITraceSurfaceRadiance(float3 origin, float3 direction, float3 sunDir, float3 sunRadiance, float3 missFill,
    float tMin, float tMax, bool shadows, int bounces,out float hitDistance)
{
    float3 surfacePoint, normal, albedo;
    float3 radiance = GITraceSurfaceRadianceCore(origin, direction, sunDir, sunRadiance, missFill,
        tMin, tMax, shadows, surfacePoint, normal, albedo,hitDistance);
    if (bounces > 1 && dot(normal, normal) > 0.0f)
    {
        float seed = frac(dot(surfacePoint, float3(0.6181f, 0.7549f, 0.4397f)) + 17.0f);
        float2 xi = frac(float2(seed * 9.0f + 0.0131f, seed * 5.0f + 0.0173f));
        float3 bouncePoint, bounceNormal, bounceAlbedo;float bounceDistance;
        float3 bounce = GITraceSurfaceRadianceCore(surfacePoint, GICosineHemisphere(normal, xi),
            sunDir, sunRadiance, missFill, 0.03f, 40.0f, shadows, bouncePoint, bounceNormal, bounceAlbedo,bounceDistance);
        // Cosine PDF = cos(theta)/pi cancels the Lambert cos/pi factor.
        radiance += min(albedo, 0.95f) * bounce;
    }
    return radiance;
}

#endif // SZ_GI_TRACE_COMMON
