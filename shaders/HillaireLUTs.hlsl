// Copyright Epic Games, Inc. All Rights Reserved. (Bruneton/Hillaire atmospheric scattering)
// Unified Hillaire LUT generation compute shaders for SzEngine Next DX12.
// All entry points are compiled separately via DXC (cs_6_0).
// Licensed under MIT (see ThirdParty/UnrealEngineSkyAtmosphere/LICENSE).

// Compile-time LUT dimensions (must match C++ HillaireAtmosphere.cpp)
#define HILLAIRE_TRANS_WIDTH      256
#define HILLAIRE_TRANS_HEIGHT     64
#define HILLAIRE_IRRAD_WIDTH      64
#define HILLAIRE_IRRAD_HEIGHT     16
#define HILLAIRE_SCATTER_WIDTH    256  // nu(8) * mu_s(32)
#define HILLAIRE_SCATTER_HEIGHT   32   // r
#define HILLAIRE_MULTI_RES        32
#define HILLAIRE_SKYVIEW_WIDTH    192
#define HILLAIRE_SKYVIEW_HEIGHT   108
#define HILLAIRE_CAMVOL_RES       32

#include "HillaireCommon.hlsli"

// ========================================================================
// Constant buffer (register b0): atmosphere parameters
// Must match the C++ HillaireParamsCB struct layout
// Members are accessed directly by name (no cbuffer prefix) in DXC
// ========================================================================
cbuffer HillaireParams : register(b0)
{
    float3 solar_irradiance;
    float  sun_angular_radius;

    float3 rayleigh_scattering;
    float  pad0;

    float3 mie_scattering;
    float  bottom_radius;

    float3 mie_extinction;
    float  top_radius;

    float3 absorption_extinction;
    float  mie_phase_function_g;
    float  pad1;

    int TRANSMITTANCE_TEXTURE_WIDTH;
    int TRANSMITTANCE_TEXTURE_HEIGHT;
    int IRRADIANCE_TEXTURE_WIDTH;
    int IRRADIANCE_TEXTURE_HEIGHT;

    int SCATTERING_TEXTURE_R_SIZE;
    int SCATTERING_TEXTURE_MU_SIZE;
    int SCATTERING_TEXTURE_MU_S_SIZE;
    int SCATTERING_TEXTURE_NU_SIZE;

    float4 rayleigh_density[3];
    float4 mie_density[3];
    float4 absorption_density[3];
};

// ========================================================================
// Resources
// t0: Transmittance LUT (SRV input for irradiance, scatter, etc.)
// t1: Irradiance LUT (SRV)
// t2: Single scattering LUT (SRV)
// u0: Output UAV (one per dispatch)
// ========================================================================
Texture2D<float4> g_TransmittanceLUT : register(t0);
Texture2D<float4> g_IrradianceLUT     : register(t1);
Texture2D<float4> g_SingleScatterLUT  : register(t2);
RWTexture2D<float4> g_Output          : register(u0);

// ========================================================================
// CS_Transmittance: 256x64 -> transmittance from each (r,mu) to top boundary
// No SRV input, only UAV output
// ========================================================================
[numthreads(16, 16, 1)]
void CS_Transmittance(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint2 px = dispatchThreadID.xy;
    if (px.x >= (uint)TRANSMITTANCE_TEXTURE_WIDTH || px.y >= (uint)TRANSMITTANCE_TEXTURE_HEIGHT)
        return;

    float2 uv = (float2(px) + 0.5f) / float2(TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT);

    float r, mu;
    GetRMuFromTransmittanceTextureUv(bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        uv, r, mu);

    float3 t = ComputeTransmittanceToTopAtmosphereBoundary(
        rayleigh_scattering, mie_extinction, absorption_extinction,
        bottom_radius, top_radius,
        rayleigh_density[0], rayleigh_density[1], rayleigh_density[2],
        mie_density[0], mie_density[1], mie_density[2],
        absorption_density[0], absorption_density[1], absorption_density[2],
        r, mu);

    g_Output[px] = float4(t, 1.0f);
}

// ========================================================================
// CS_Irradiance: 64x16 -> direct solar irradiance at ground vs mu_s
// Reads transmittance LUT at t0
// ========================================================================
[numthreads(16, 16, 1)]
void CS_Irradiance(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint2 px = dispatchThreadID.xy;
    if (px.x >= (uint)IRRADIANCE_TEXTURE_WIDTH || px.y >= (uint)IRRADIANCE_TEXTURE_HEIGHT)
        return;

    float2 uv = (float2(px) + 0.5f) / float2(IRRADIANCE_TEXTURE_WIDTH, IRRADIANCE_TEXTURE_HEIGHT);
    float mu_s = uv.x * 2.0f - 1.0f; // [-1, 1]

    float r = bottom_radius;
    float3 tToSun = GetTransmittanceToSun(g_TransmittanceLUT,
        bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        r, mu_s, sun_angular_radius);

    float3 irradiance = solar_irradiance * tToSun;
    g_Output[px] = float4(irradiance, 1.0f);
}

// ========================================================================
// CS_SingleScatter: 256x32 -> single scattering (nu*mu_s x r)
// Reads transmittance LUT at t0
// Layout: dispatchThreadID.x = nu*mu_s combined index, y = r index
// ========================================================================
[numthreads(16, 16, 1)]
void CS_SingleScatter(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint2 px = dispatchThreadID.xy;
    if (px.x >= (uint)(SCATTERING_TEXTURE_NU_SIZE * SCATTERING_TEXTURE_MU_S_SIZE) ||
        px.y >= (uint)SCATTERING_TEXTURE_R_SIZE)
        return;

    // Decompose px.x into nu and mu_s indices
    uint nuIdx = px.x % SCATTERING_TEXTURE_NU_SIZE;
    uint muSIdx = px.x / SCATTERING_TEXTURE_NU_SIZE;
    uint rIdx = px.y;

    // Map indices to parameter values
    float nu = float(nuIdx) / float(SCATTERING_TEXTURE_NU_SIZE - 1) * 2.0f - 1.0f;
    float mu_s = float(muSIdx) / float(SCATTERING_TEXTURE_MU_S_SIZE - 1) * 2.0f - 1.0f;

    // r from bottom_radius to top_radius (mapped via rho/H like transmittance)
    float H = sqrt(top_radius * top_radius - bottom_radius * bottom_radius);
    float xR = float(rIdx) / float(SCATTERING_TEXTURE_R_SIZE - 1);
    float rho = H * xR;
    float r = sqrt(rho * rho + bottom_radius * bottom_radius);

    // mu = 1 (looking straight up) for single scattering LUT
    float mu = 1.0f;

    float3 rayleigh, mie;
    ComputeSingleScattering(
        g_TransmittanceLUT,
        bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        solar_irradiance,
        rayleigh_scattering, mie_scattering,
        mie_extinction, absorption_extinction,
        rayleigh_density[0], rayleigh_density[1], rayleigh_density[2],
        mie_density[0], mie_density[1], mie_density[2],
        absorption_density[0], absorption_density[1], absorption_density[2],
        sun_angular_radius,
        r, mu, mu_s, nu,
        false, // ray does not intersect ground (looking up)
        rayleigh, mie);

    float3 scatter = rayleigh + mie;
    g_Output[px] = float4(scatter, 1.0f);
}

// ========================================================================
// CS_MultipleScatter: 32x32 -> multiple scattering approximation
// Reads transmittance LUT at t0
// ========================================================================
[numthreads(16, 16, 1)]
void CS_MultipleScatter(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint2 px = dispatchThreadID.xy;
    if (px.x >= (uint)HILLAIRE_MULTI_RES || px.y >= (uint)HILLAIRE_MULTI_RES)
        return;

    float mu_s = float(px.x) / float(HILLAIRE_MULTI_RES - 1) * 2.0f - 1.0f;
    float mu = float(px.y) / float(HILLAIRE_MULTI_RES - 1) * 2.0f - 1.0f;

    float r = bottom_radius;
    float3 tToSun = GetTransmittanceToSun(g_TransmittanceLUT,
        bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        r, mu_s, sun_angular_radius);

    float3 singleRayleigh, singleMie;
    ComputeSingleScattering(
        g_TransmittanceLUT,
        bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        solar_irradiance,
        rayleigh_scattering, mie_scattering,
        mie_extinction, absorption_extinction,
        rayleigh_density[0], rayleigh_density[1], rayleigh_density[2],
        mie_density[0], mie_density[1], mie_density[2],
        absorption_density[0], absorption_density[1], absorption_density[2],
        sun_angular_radius,
        r, mu, mu_s, 0.0f, // nu = 0 (back toward viewer)
        false,
        singleRayleigh, singleMie);

    float3 scatter = singleRayleigh + singleMie;
    float3 multiple = scatter * 0.15f * tToSun;
    g_Output[px] = float4(multiple, 1.0f);
}

// ========================================================================
// CS_SkyView: 192x108 -> sky view LUT for fast sky rendering
// Reads transmittance LUT at t0
// ========================================================================
[numthreads(16, 16, 1)]
void CS_SkyView(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint2 px = dispatchThreadID.xy;
    if (px.x >= (uint)HILLAIRE_SKYVIEW_WIDTH || px.y >= (uint)HILLAIRE_SKYVIEW_HEIGHT)
        return;

    float2 uv = (float2(px) + 0.5f) / float2(HILLAIRE_SKYVIEW_WIDTH, HILLAIRE_SKYVIEW_HEIGHT);

    // Sky view maps view direction (spherical) to sky radiance
    float theta = uv.y * kPi; // polar angle [0, pi]
    float phi = uv.x * 2.0f * kPi; // azimuth [0, 2pi]

    float3 viewDir = float3(sin(theta) * cos(phi), cos(theta), sin(theta) * sin(phi));
    float3 sunDir = float3(0.0f, 1.0f, 0.0f); // sun at zenith (simplified)

    float r = bottom_radius + 10.0f; // observer at 10km altitude
    float mu = dot(viewDir, float3(0.0f, 1.0f, 0.0f));
    float mu_s = dot(viewDir, sunDir);
    float nu = dot(sunDir, float3(0.0f, 1.0f, 0.0f));

    float3 rayleigh, mie;
    ComputeSingleScattering(
        g_TransmittanceLUT,
        bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        solar_irradiance,
        rayleigh_scattering, mie_scattering,
        mie_extinction, absorption_extinction,
        rayleigh_density[0], rayleigh_density[1], rayleigh_density[2],
        mie_density[0], mie_density[1], mie_density[2],
        absorption_density[0], absorption_density[1], absorption_density[2],
        sun_angular_radius,
        r, mu, mu_s, nu,
        RayIntersectsGround(bottom_radius, r, mu),
        rayleigh, mie);

    float3 skyRadiance = (rayleigh + mie) * solar_irradiance;
    g_Output[px] = float4(skyRadiance, 1.0f);
}

// ========================================================================
// CS_CameraVolumes: 32x32 -> camera scattering/transmittance volumes
// 2D output (3D volume handled via texture slices on C++ side)
// ========================================================================
[numthreads(16, 16, 1)]
void CS_CameraVolumes(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint2 px = dispatchThreadID.xy;
    if (px.x >= (uint)HILLAIRE_CAMVOL_RES || px.y >= (uint)HILLAIRE_CAMVOL_RES)
        return;

    // Write transmittance at ground level for each (mu, nu) pair
    float mu = float(px.x) / float(HILLAIRE_CAMVOL_RES - 1) * 2.0f - 1.0f;
    float nu = float(px.y) / float(HILLAIRE_CAMVOL_RES - 1) * 2.0f - 1.0f;

    float r = bottom_radius;
    float3 transmittance = GetTransmittanceToTopAtmosphereBoundaryLUT(
        g_TransmittanceLUT,
        bottom_radius, top_radius,
        TRANSMITTANCE_TEXTURE_WIDTH, TRANSMITTANCE_TEXTURE_HEIGHT,
        r, mu);

    float3 scatterEstimate = rayleigh_scattering + mie_scattering;
    g_Output[px] = float4(transmittance, dot(scatterEstimate, float3(0.33f, 0.34f, 0.33f)));
}
