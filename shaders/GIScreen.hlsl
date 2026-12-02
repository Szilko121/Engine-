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
#else
Texture2D<float4> ScreenGeometry : register(t1);
Texture2D<float4> ScreenMotion : register(t2);
Texture2D<float4> ScreenAlbedo : register(t3);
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

struct ScreenGIResult
{
    float4 colour : SV_Target0;
    float4 history : SV_Target1;
    float4 normalHistory : SV_Target2;
};

ScreenGIResult ScreenPS(ScreenOut input)
{
    ScreenGIResult result;
    const int2 pixel = int2(input.Position.xy);
    const int2 boundsMin = int2(GatherBuffer.ViewportInfo.xy);
    const int2 boundsMax = int2(GatherBuffer.ViewportInfo.zw) - 1;
    const int2 clamped = clamp(pixel, boundsMin, boundsMax);
    // Invalid (debug view or GI disabled) writes the untouched colour back.
    const bool screenValid = GatherBuffer.Gather.w >= 0.5f;
    result.colour=ScreenColor.Load(int3(pixel,0));
    result.history=0;result.normalHistory=0;
    if(!screenValid||any(pixel<boundsMin)||any(pixel>boundsMax))return result;

    const ScreenSurface surface = ReadScreenSurface(clamped);
    const bool sky = !all(isfinite(surface.depth)) || surface.depth >= 1.0f || surface.depth <= 0.0f;
    if (sky) return result;
    const float3 normal = normalize(surface.normal);
    if (!all(isfinite(normal)) || dot(normal, normal) < 0.5f) return result;
    const float3 world = ScreenWorld(surface.pixel, surface.depth);
    if (!all(isfinite(world))) return result;

    const float intensity=clamp(GatherBuffer.Gather.z,0.0f,4.0f);
    const float3 diffuse = surface.albedo.rgb * (1.0f - saturate(surface.albedo.a));

    // --- short-range screen probe tracing ---------------------------------
    const float3 sunDir = normalize(GatherBuffer.Sun.xyz);
    const float3 transmittance = SzAtmoSunT(SZ_R + max(0.002f, world.y * 0.001f), sunDir.y);
    const float3 sunRadiance = GITraceLinear(GatherBuffer.SunColor.rgb)*transmittance*max(GatherBuffer.SunColor.w,0.0f);
    const float traceMax = max(GatherBuffer.Gather.x, 0.25f);
    float3 radiance = 0.0f;
    const uint rays = 2;
    [loop] for (uint i = 0; i < rays; ++i)
    {
        uint phase = (uint(GatherBuffer.Camera.x) + uint(pixel.x) + 3u * uint(pixel.y)) % 6u;
        // Stratified cosine-weighted rays: average radiance is E/pi.
        float2 xi=float2(frac((phase*2u+i)*.61803398875f+.13f),
            (float(i*6u+phase)+.5f)/12.0f);
        float3 direction=GICosineHemisphere(normal,xi);
        float3 origin=world+normal*.015f;
        float hitDistance;
        float3 hit=GITraceSurfaceRadiance(origin,direction,sunDir,sunRadiance,0.0f,
            .02f,traceMax,true,1,hitDistance);
        // A short ray miss is not evidence that long-range illumination
        // is absent. Retain the directional probe estimate on misses.
        if(hitDistance>=traceMax-.001f)
            hit=SzGISample(world+normal*.08f,normal);
        radiance+=all(isfinite(hit))?clamp(hit,0.0f,30.0f)/rays:0;
    }

    // --- temporal denoise via the motion vector ---------------------------
    float3 filtered = radiance;
    const float speed = length(surface.velocity);
    float2 historyPixel = surface.pixel + 0.5f + surface.velocity;
    const bool insideHistory = all(historyPixel >= float2(boundsMin) + 1.5f) &&
        all(historyPixel <= float2(boundsMax) - 1.5f);
    const bool reset = GatherBuffer.Gather.y >= 0.5f;
    if (insideHistory && surface.motion.z > 0.5f && !reset && surface.depth < 1.0f)
    {
        const float4 previous = GIHistory.Load(int3(int2(historyPixel), 0));
        const float3 oldNormal=GINormalHistory.Load(int3(int2(historyPixel),0)).xyz;
        const float expected=surface.motion.w;
        const float depthTolerance=max(.00025f,.025f*max(previous.a,expected));
        if(previous.a>0&&all(isfinite(previous))&&abs(previous.a-expected)<=depthTolerance&&
            dot(oldNormal,normal)>.85f)
        {
            // Ghosting guard: clamp the history to a luminance range around
            // the current frame before blending.
            const float lumNow = ScreenLuminance(radiance);
            const float lumOld = ScreenLuminance(previous.rgb);
            const float lumLimit = lumNow * 3.0f + 0.15f;
            float3 history = previous.rgb;
            if (lumOld > lumLimit && lumOld > 1e-4f)
                history *= lumLimit / lumOld;
            const float currentWeight = saturate(0.04f + speed * 0.12f);
            filtered = lerp(history, radiance, currentWeight);
        }
    }

    // --- composite: replace the far probe irradiance with the screen one ----
    const float3 probeIrradiance = SzGISample(world + normal * 0.08f, normal);
    // Forward shading applies material Fresnel/AO and probe confidence.
    // A raw signed subtraction here could erase already-lit surfaces.
    // Use a conservative positive near-field residual until a dedicated
    // forward indirect-light target permits exact signed replacement.
    const float3 residual=max(filtered-probeIrradiance,0.0f);
    result.colour=float4(min(result.colour.rgb+diffuse*residual*intensity,64000.0f),result.colour.a);
    result.history=float4(filtered,sqrt(saturate(1.0f-surface.depth)));
    result.normalHistory=float4(normal,1);
    return result;
}
