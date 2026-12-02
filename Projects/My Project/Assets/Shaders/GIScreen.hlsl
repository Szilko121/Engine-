// ===========================================================================
// GIScreen.hlsl - screen-space global illumination gather.
//
// This is the SzEngine counterpart of Unreal's Lumen screen probes: after the
// surface pass wrote the G-buffer, every pixel gathers its short-range
// irradiance with uniform hemisphere rays against the TLAS (direct sun and
// local lights on each hit), blends it with the long-range irradiance probe
// volume, temporally denoises it using the motion vectors, and composites the
// result additively into the resolved scene colour.
//
// Bindings (see DX12DDGI::InitializeScreen):
//   t0  resolved scene colour    t1 geometry   t2 motion   t3 albedo
//   t4  GI history               t10/t11/t12 MSAA variants of t1/t2/t3
//   t5  TLAS, t6 materials, t9 lights (root SRVs), t20/t23 probes (DDGICommon)
//   b0  root constant buffer with view matrices and gather parameters
// ===========================================================================

// The screen pass evaluates hits with the GI material records only (no mesh
// texture fetch), so the space2 descriptor table is not required here.
#define GI_MATERIALS_REGISTER t6
#define GI_LIGHTS_REGISTER t9
#include "GITraceCommon.hlsli"
#include "DDGICommon.hlsli"

Texture2D<float4> ScreenColor : register(t0);

// GI_MSAA_READ is defined by the host (1 = multisampled G-buffer pass, 0 =
// single sample). The single-sample permutation leaves the MS resource slots
// undeclared so its root signature never requires MS descriptors.
#ifndef GI_MSAA_READ
#define GI_MSAA_READ 0
#endif
Texture2D<float4> GIHistory : register(t4);
#if GI_MSAA_READ
Texture2DMS<float4> ScreenGeometryMS : register(t13);
Texture2DMS<float4> ScreenMotionMS : register(t14);
Texture2DMS<float4> ScreenAlbedoMS : register(t15);
Texture2DMS<float4> GIForwardProbeMS : register(t27);
Texture2DMS<float4> GIDiffuseResponseMS : register(t28);
#else
Texture2D<float4> ScreenGeometry : register(t1);
Texture2D<float4> ScreenMotion : register(t2);
Texture2D<float4> ScreenAlbedo : register(t3);
Texture2D<float4> GIForwardProbe : register(t25);
Texture2D<float4> GIDiffuseResponse : register(t26);
#endif
Texture2D<float4> GINormalHistory : register(t16);

SamplerState LinearClamp : register(s0);

struct GatherCB
{
    float4x4 ClipToWorld;  // inverse view projection, depth -> world
    float4 Sun;            // xyz = direction toward the sun, w = jitter seed
    float4 SunColor;       // xyz = solar radiance, w = sky fill scale
    float4 Gather;         // x = short trace max, y = history blend, z = intensity, w = valid/reset
    float4 TexInfo;        // xy = full target size, zw = inverse
    float4 Camera;         // xyz = camera world position, w = MSAA sample count
    float4 ViewportInfo;   // xy = viewport min, zw = exclusive max in texture pixels
};
ConstantBuffer<GatherCB> GatherBuffer : register(b0);

struct ScreenOut
{
    float4 Position : SV_Position;
};

ScreenOut ScreenVS(uint id : SV_VertexID)
{
    ScreenOut o;
    const float2 uv = float2((id << 1) & 2u, id & 2u);
    o.Position = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    return o;
}

// Uniform hemisphere sample around a normal, matching the probe volume's
// uniform sphere directions so both passes report the same radiance units.
float3 GIUniformHemisphere(float3 normal, float index, float total)
{
    float u = (index + 0.5f) / total;
    float z = 1.0f - 2.0f * u;
    float angle = index * 2.39996323f;
    float radial = sqrt(max(0.0f, 1.0f - z * z));
    float3 sphere = float3(radial * cos(angle), z, radial * sin(angle));
    if (dot(sphere, normal) < 0.0f) sphere -= 2.0f * normal * dot(sphere, normal);
    return normalize(sphere);
}

float ScreenLuminance(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

// Surface data read from the G-buffer; geometry.xyz is the world normal and
// geometry.w the device depth, albedo.a the metalness.
struct ScreenSurface
{
    float2 pixel;
    float3 normal;
    float depth;
    float4 motion;
    float4 albedo;
    float2 velocity;
};

ScreenSurface ReadScreenSurface(int2 pixel)
{
    ScreenSurface s;
    s.pixel = float2(pixel);
    s.depth = 1.0f;
    s.normal = 0.0f;
    s.motion = 0.0f;
    s.albedo = 0.0f;
    s.velocity = 0.0f;
#if GI_MSAA_READ
    uint width,height,samples;
    ScreenGeometryMS.GetDimensions(width,height,samples);
    uint nearest=0;
    [loop]for(uint i=0;i<samples;i++){
        float z=ScreenGeometryMS.Load(pixel,i).w;
        if(z<s.depth){s.depth=z;nearest=i;}
    }
    s.normal=ScreenGeometryMS.Load(pixel,nearest).xyz;
    s.motion=ScreenMotionMS.Load(pixel,nearest);
    s.albedo=ScreenAlbedoMS.Load(pixel,nearest);
#else
    float4 geometry=ScreenGeometry.Load(int3(pixel,0));
    s.normal=geometry.xyz;s.depth=geometry.w;
    s.motion=ScreenMotion.Load(int3(pixel,0));
    s.albedo=ScreenAlbedo.Load(int3(pixel,0));
#endif
    float2 viewportSize=GatherBuffer.ViewportInfo.zw-GatherBuffer.ViewportInfo.xy;
    s.velocity=s.motion.z>.5f&&all(isfinite(s.motion))?s.motion.xy*viewportSize:0;
    return s;
}

// World position from the G-buffer device depth through the inverse projection.
float3 ScreenWorld(float2 pixel, float depth)
{
    float2 size=GatherBuffer.ViewportInfo.zw-GatherBuffer.ViewportInfo.xy;
    float2 ndc=((pixel+.5f-GatherBuffer.ViewportInfo.xy)/size)*float2(2,-2)+float2(-1,1);
    float4 world=mul(float4(ndc,depth,1),GatherBuffer.ClipToWorld);
    return world.xyz / max(abs(world.w), 1e-6f) * sign(world.w);
}

// A 2x2 pixel tile shares one traced irradiance sample. History and
// geometric validation are in the same half-resolution space. The
// full-resolution resolve below filters only compatible surface samples.
struct GatherResult {
    float4 history:SV_Target0;
    float4 normalHistory:SV_Target1;
};
int2 FullSamplePixel(int2 lowPixel)
{
    return min(lowPixel*2+1,int2(GatherBuffer.TexInfo.xy)-1);
}
bool ValidSurface(ScreenSurface s)
{
    return isfinite(s.depth)&&s.depth>0&&s.depth<1&&
        all(isfinite(s.normal))&&dot(s.normal,s.normal)>1e-8f;
}
float3 StableNormal(float3 n){return n*rsqrt(max(dot(n,n),1e-8f));}
// Read the actual indirect term already applied by the forward pass and
// the matching material response, including confidence and transport.
// Depth tags reject stale MRT contents from legacy auxiliary geometry.
// Mixed MSAA edges keep the original resolved color instead of subtracting
// a single sample's lighting from a different surface's averaged color.
bool ReadGIReplacement(int2 pixel, ScreenSurface surface, out float3 oldProbe, out float3 response)
{
    oldProbe=0;response=0;
#if GI_MSAA_READ
    uint width,height,samples;
    ScreenGeometryMS.GetDimensions(width,height,samples);
    if(samples==0)return false;
    float3 n=StableNormal(surface.normal);
    [loop]for(uint i=0;i<samples;i++){
        float4 g=ScreenGeometryMS.Load(pixel,i);
        float4 p=GIForwardProbeMS.Load(pixel,i);
        float4 r=GIDiffuseResponseMS.Load(pixel,i);
        if(!all(isfinite(g))||!all(isfinite(p))||!all(isfinite(r))||
            g.w<=0||g.w>=1||abs(g.w-p.a)>1e-6f||
            abs(g.w-surface.depth)>0.001f||
            dot(StableNormal(g.xyz),n)<0.97f||r.a<0.5f)return false;
        oldProbe+=max(p.rgb,0.0f);
        response+=max(r.rgb,0.0f);
    }
    oldProbe/=float(samples);response/=float(samples);
#else
    float4 p=GIForwardProbe.Load(int3(pixel,0));
    float4 r=GIDiffuseResponse.Load(int3(pixel,0));
    if(!all(isfinite(p))||!all(isfinite(r))||
        abs(p.a-surface.depth)>1e-6f||r.a<0.5f)return false;
    oldProbe=max(p.rgb,0.0f);response=max(r.rgb,0.0f);
#endif
    return true;
}
GatherResult ScreenPS(ScreenOut input)
{
    GatherResult outp;outp.history=0;outp.normalHistory=0;
    int2 lowPixel=int2(input.Position.xy);
    int2 pixel=FullSamplePixel(lowPixel);
    int2 boundsMin=int2(GatherBuffer.ViewportInfo.xy);
    int2 boundsMax=int2(GatherBuffer.ViewportInfo.zw)-1;
    if(GatherBuffer.Gather.w<.5f||any(pixel<boundsMin)||any(pixel>boundsMax))return outp;
    ScreenSurface surface=ReadScreenSurface(pixel);
    if(!ValidSurface(surface))return outp;
    float3 normal=StableNormal(surface.normal);
    float3 world=ScreenWorld(float2(pixel),surface.depth);
    if(!all(isfinite(world)))return outp;
    float3 sunDir=normalize(GatherBuffer.Sun.xyz);
    float3 sunRadiance=GITraceLinear(GatherBuffer.SunColor.rgb)*
        SzAtmoSunT(SZ_R+max(.002f,world.y*.001f),sunDir.y)*max(GatherBuffer.SunColor.w,0);
    float traceMax=max(GatherBuffer.Gather.x,.25f);
    float3 farEstimate=SzGISample(world+normal*.08f,normal);
    float3 radiance=0;
    // Two stratified cosine directions per 2x2 tile, advanced over six frames.
    [unroll]for(uint i=0;i<2;i++){
        uint phase=(uint(GatherBuffer.Camera.x)+uint(lowPixel.x)+3u*uint(lowPixel.y))%6u;
        float2 xi=float2(frac((phase*2u+i)*.61803398875f+.13f),
            (float(i*6u+phase)+.5f)/12.0f);
        float3 direction=GICosineHemisphere(normal,xi);
        float hitDistance;
        float3 hit=GITraceSurfaceRadiance(world+normal*.015f,direction,sunDir,sunRadiance,
            0.0f,.02f,traceMax,true,(int)GatherBuffer.Camera.y,
            GIHash((uint)lowPixel.x)^GIHash((uint)lowPixel.y+0x17a3u)^GIHash((uint)GatherBuffer.Camera.x*2u+i),hitDistance);
        if(hitDistance>=traceMax-.001f)hit=farEstimate;
        radiance+=all(isfinite(hit))?clamp(hit,0.0f,30.0f)*.5f:0;
    }
    float3 filtered=radiance;
    float speed=length(surface.velocity);
    float2 historyPixel=float2(pixel)+.5f+surface.velocity;
    int2 lowHistory=int2(floor(historyPixel*.5f));
    int2 lowSize=(int2(GatherBuffer.TexInfo.xy)+1)/2;
    bool validMotion=surface.motion.z>.5f&&all(isfinite(surface.motion));
    bool validHistory=all(historyPixel>=float2(boundsMin)+.5f)&&
        all(historyPixel<=float2(boundsMax)+.5f)&&all(lowHistory>=0)&&all(lowHistory<lowSize);
    if(GatherBuffer.Gather.y<.5f&&validMotion&&validHistory&&isfinite(speed)&&speed<96.0f){
        float4 prev=GIHistory.Load(int3(lowHistory,0));
        float4 oldN=GINormalHistory.Load(int3(lowHistory,0));
        float expected=surface.motion.w;
        float tolerance=max(.0004f,.035f*max(prev.a,expected));
        if(prev.a>0&&oldN.w>.5f&&all(isfinite(prev))&&
            abs(prev.a-expected)<=tolerance&&dot(oldN.xyz,normal)>.85f){
            // Two-ray samples have high variance; reject large fireflies,
            // not every dark sample, so legitimate bounced light survives.
            float lum=ScreenLuminance(radiance),oldLum=ScreenLuminance(prev.rgb);
            float limit=lum*4.0f+.2f;
            float3 history=prev.rgb*min(1.0f,limit/max(oldLum,1e-5f));
            filtered=lerp(history,radiance,saturate(.08f+speed*.04f));
        }
    }
    outp.history=float4(filtered,sqrt(saturate(1.0f-surface.depth)));
    outp.normalHistory=float4(normal,1);
    return outp;
}

// Separate full-resolution bilateral resolve. GIHistory and GINormalHistory
// now bind the *current* half-resolution outputs. No ray query here.
// The depth is reconstructed at the sample's actual full-resolution position,
// and plane-distance filtering avoids bleeding through silhouettes and walls.
float4 CompositePS(ScreenOut input):SV_Target0
{
    int2 pixel=int2(input.Position.xy);
    float4 original=ScreenColor.Load(int3(pixel,0));
    int2 boundsMin=int2(GatherBuffer.ViewportInfo.xy);
    int2 boundsMax=int2(GatherBuffer.ViewportInfo.zw)-1;
    if(GatherBuffer.Gather.w<.5f||any(pixel<boundsMin)||any(pixel>boundsMax))return original;
    ScreenSurface surface=ReadScreenSurface(pixel);
    if(!ValidSurface(surface))return original;
    float3 normal=StableNormal(surface.normal);
    float3 world=ScreenWorld(float2(pixel),surface.depth);
    if(!all(isfinite(world)))return original;
    int2 lowSize=(int2(GatherBuffer.TexInfo.xy)+1)/2;
    int2 center=pixel/2;
    float3 sum=0;float total=0;
    float pixelWidth=length(ScreenWorld(float2(pixel)+float2(1,0),surface.depth)-world);
    float planeScale=max(.012f,pixelWidth*1.5f);
    [unroll]for(int y=-1;y<=1;y++)[unroll]for(int x=-1;x<=1;x++){
        int2 q=center+int2(x,y);
        if(any(q<0)||any(q>=lowSize))continue;
        float4 h=GIHistory.Load(int3(q,0));
        float4 n=GINormalHistory.Load(int3(q,0));
        if(h.a<=0||n.w<.5f||!all(isfinite(h))||!all(isfinite(n)))continue;
        float similarity=dot(normal,n.xyz);
        if(similarity<.8f)continue;
        int2 full=FullSamplePixel(q);
        if(any(full<boundsMin)||any(full>boundsMax))continue;
        float3 other=ScreenWorld(float2(full),1.0f-h.a*h.a);
        float3 diff=other-world;
        float plane=abs(dot(diff,normal));
        if(!all(isfinite(diff))||plane>planeScale*4.0f||
            length(diff)>max(.1f,pixelWidth*12.0f))continue;
        float2 screenDelta=float2(full-pixel)*.5f;
        float weight=exp2(-dot(screenDelta,screenDelta))*
            pow(saturate(similarity),16.0f)*exp2(-plane/planeScale*2.0f);
        sum+=h.rgb*weight;total+=weight;
    }
    if(total<1e-5f)return original;
    float3 oldProbe,response;
    if(!ReadGIReplacement(pixel,surface,oldProbe,response))return original;
    // Signed replacement: remove only the measured forward probe term.
    // The analytic sky, direct light, emission and specular remain intact.
    // A lower near-field estimate can now darken overestimated probe fill.
    float3 replacement=max(sum/total,0.0f)*response;
    if(!all(isfinite(replacement)))return original;
    return float4(clamp(original.rgb-oldProbe+replacement,0.0f,64000.0f),original.a);
}
