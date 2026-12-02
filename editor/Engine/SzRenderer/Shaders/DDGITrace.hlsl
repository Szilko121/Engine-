// ===========================================================================
// DDGITrace.hlsl - irradiance probe volume ray tracing for the dynamic GI.
//
// The volume is a camera-attached grid of second order spherical-harmonic
// irradiance probes (L0..L3). Every frame each probe:
//   * is laid on the nearest surface below it (surface alignment) so the grid
//     never leaks light through floors and never hangs in the air,
//   * traces a fixed hemisphere sample set against the TLAS,
//   * evaluates direct sun and local lights on every hit plus one secondary
//     cosine weighted bounce for visible colour bleeding,
//   * blends with the previous frame via hysteresis for temporal stability.
//
// Bindings follow the pass root signature in DX12DDGI::Initialize:
//   u0        - output probe buffer (RW)
//   t21       - previous probe buffer (SRV)
//   b4        - root 32-bit constants: sun, sun colour, sky/gather controls
//   t0 space2 - mesh vertex/index/albedo descriptor table (shared)
//   t5        - TLAS, t24 materials, t11 lights (shared, GITraceCommon)
// ===========================================================================

#include "GITraceCommon.hlsli"
#include "DDGICommon.hlsli"

StructuredBuffer<float4> PreviousProbes : register(t21);
RWStructuredBuffer<float4> OutputProbes : register(u0);
cbuffer GILighting : register(b4) { float4 GISun; float4 GISunColor; float4 GISky; }

// Lay the probe on the first surface hit below the grid cell, biased above the
// found surface. Returns the aligned origin and whether a surface was hit;
// probes over open sky keep their grid position.
float3 GIAlignProbe(float3 origin, float spacing, out bool layout)
{
    layout = false;
    RayDesc ray;
    ray.Origin = origin + float3(0, 0.008f, 0);
    ray.Direction = float3(0, -1, 0);
    ray.TMin = 0.001f;
    ray.TMax = spacing * 1.5f + 0.05f;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(GITraceScene, 0, 255, ray);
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
    if (q.CommittedStatus() == COMMITTED_NOTHING) return origin;
    float3x3 toWorld=(float3x3)q.CommittedWorldToObject3x4();
    float3 normal=-normalize(mul(cross(toWorld[0],toWorld[1]),toWorld[2]));
    if (dot(normal, ray.Direction) > 0.0f) normal = -normal;
    float3 hit = ray.Origin + ray.Direction * q.CommittedRayT();
    layout = true;
    return hit + normal * 0.03f;
}

// Sun radiance that reaches this altitude after atmosphere transmittance.
float3 GISunRadiance(float3 origin)
{
    float3 transmittance = SzAtmoSunT(SZ_R + max(0.002f, origin.y * 0.001f), GISun.y);
    return GITraceLinear(GISunColor.rgb) * max(GISunColor.w, 0.0f) * transmittance;
}

groupshared float3 alignedOrigin;
groupshared uint alignedLayout;
groupshared float3 sharedL0[32], sharedLx[32], sharedLy[32], sharedLz[32];

[numthreads(32, 1, 1)]
void TraceLocalGI(uint3 group : SV_GroupID, uint lane : SV_GroupIndex)
{
    SzGIVolume volume = SzGIMetadata[0];
    uint probe = group.x;
    uint3 p = uint3(probe % volume.counts.x, (probe / volume.counts.x) % volume.counts.y,
        probe / (volume.counts.x * volume.counts.y));
    float3 origin = volume.originSpacing.xyz + float3(p) * volume.originSpacing.w;
    bool layout = false;
    if (lane == 0)
    {
        alignedOrigin = GIAlignProbe(origin, volume.originSpacing.w, layout);
        alignedLayout = layout;
    }
    GroupMemoryBarrierWithGroupSync();
    origin = alignedOrigin;
    layout = alignedLayout != 0;

    float3 sunDir = GISun.xyz;
    float3 sunRadiance = GISunRadiance(origin);
    // The scene shader already supplies analytic sky fill, so only bounced
    // surface light is accumulated here.
    const float3 missFill = 0.0f;
    uint rays = (uint)GISky.y;

    float3 l0 = 0, lx = 0, ly = 0, lz = 0;
    // Interleave the full sphere across frames, one primary sample per lane.
    uint i = lane * (rays / 32) + (uint)GISky.w;
    {
        float u = (i + .5f) / rays;
        float z = 1.0f - 2.0f * u;
        float angle = i * 2.39996323f;
        float radial = sqrt(max(0, 1.0f - z * z));
        float3 d = float3(radial * cos(angle), z, radial * sin(angle));
        float3 value = min(GITraceSurfaceRadiance(origin, d, sunDir, sunRadiance, missFill,
            0.03f, 150.0f, true, 2), 30.0f) / 32.0f;
        l0 += value; lx += value * d.x; ly += value * d.y; lz += value * d.z;
    }
    sharedL0[lane] = l0; sharedLx[lane] = lx; sharedLy[lane] = ly; sharedLz[lane] = lz;
    GroupMemoryBarrierWithGroupSync();
    for (uint width = 16; width > 0; width /= 2)
    {
        if (lane < width)
        {
            sharedL0[lane] += sharedL0[lane + width]; sharedLx[lane] += sharedLx[lane + width];
            sharedLy[lane] += sharedLy[lane + width]; sharedLz[lane] += sharedLz[lane + width];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane == 0)
    {
        float history = saturate(GISky.z);
        OutputProbes[probe * 4] = history > 0 ? lerp(float4(sharedL0[0], layout), PreviousProbes[probe * 4], history)
                                              : float4(sharedL0[0], layout);
        OutputProbes[probe * 4 + 1] = history > 0 ? lerp(float4(sharedLx[0], 0), PreviousProbes[probe * 4 + 1], history)
                                                  : float4(sharedLx[0], 0);
        OutputProbes[probe * 4 + 2] = history > 0 ? lerp(float4(sharedLy[0], 0), PreviousProbes[probe * 4 + 2], history)
                                                  : float4(sharedLy[0], 0);
        OutputProbes[probe * 4 + 3] = history > 0 ? lerp(float4(sharedLz[0], 0), PreviousProbes[probe * 4 + 3], history)
                                                  : float4(sharedLz[0], 0);
    }
}