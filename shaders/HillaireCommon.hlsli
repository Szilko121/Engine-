// Copyright Epic Games, Inc. All Rights Reserved. (Bruneton/Hillaire atmospheric scattering)
// Ported to SzEngine Next HLSL for DX12 compute LUT generation.
// Licensed under MIT (see ThirdParty/UnrealEngineSkyAtmosphere/LICENSE).
// Pure function library: no cbuffer. All atmosphere parameters passed explicitly
// so this can be included alongside FrameCB (register b0) in graphics shaders.

#ifndef HILLAIRE_COMMON_HLSLI
#define HILLAIRE_COMMON_HLSLI

static const float kPi = 3.1415926535897932384626433832795f;

SamplerState sampler_linear_clamp : register(s7);

float ClampCosine(float mu) { return clamp(mu, -1.0f, 1.0f); }
float ClampDistance(float d) { return max(d, 0.0f); }
float ClampRadius(float r, float bottom, float top) { return clamp(r, bottom, top); }
float SafeSqrt(float a) { return sqrt(max(a, 0.0f)); }

float GetLayerDensity(float expTerm, float expScale, float linearTerm, float constantTerm, float altitude)
{
    float density = expTerm * exp(expScale * altitude) + linearTerm * altitude + constantTerm;
    return clamp(density, 0.0f, 1.0f);
}

// Get density from individual cbuffer density parameters
// cbuffer layout: density[0]=(w0,e0,s0,l0), density[1]=(c0,w1,e1,s1), density[2]=(l1,c1,0,0)
float GetProfileDensity(
    float w0, float e0, float s0, float l0, float c0,
    float w1, float e1, float s1, float l1, float c1,
    float altitude)
{
    if (altitude < w0)
        return GetLayerDensity(e0, s0, l0, c0, altitude);
    return GetLayerDensity(e1, s1, l1, c1, altitude);
}

float DistanceToTopAtmosphereBoundary(float topRadius, float bottomRadius, float r, float mu)
{
    float discriminant = r * r * (mu * mu - 1.0f) + topRadius * topRadius;
    return ClampDistance(-r * mu + SafeSqrt(discriminant));
}

float DistanceToBottomAtmosphereBoundary(float bottomRadius, float r, float mu)
{
    float discriminant = r * r * (mu * mu - 1.0f) + bottomRadius * bottomRadius;
    return ClampDistance(-r * mu - SafeSqrt(discriminant));
}

bool RayIntersectsGround(float bottomRadius, float r, float mu)
{
    return mu < 0.0f && r * r * (mu * mu - 1.0f) + bottomRadius * bottomRadius >= 0.0f;
}

float ComputeOpticalLengthToTopAtmosphereBoundary(
    float bottomRadius, float topRadius,
    float4 r0, float4 r1, float4 r2,
    float4 m0, float4 m1, float4 m2,
    float4 a0, float4 a1, float4 a2,
    float r, float mu)
{
    const int SAMPLE_COUNT = 500;
    float dx = DistanceToTopAtmosphereBoundary(topRadius, bottomRadius, r, mu) / float(SAMPLE_COUNT);
    float result = 0.0f;
    for (int i = 0; i <= SAMPLE_COUNT; ++i)
    {
        float d_i = float(i) * dx;
        float r_i = sqrt(d_i * d_i + 2.0f * r * mu * d_i + r * r);
        float altitude = r_i - bottomRadius;
        float yi_r = GetProfileDensity(r0.x, r0.y, r0.z, r0.w, r1.x, r1.y, r1.z, r1.w, r2.x, r2.y, altitude);
        float yi_m = GetProfileDensity(m0.x, m0.y, m0.z, m0.w, m1.x, m1.y, m1.z, m1.w, m2.x, m2.y, altitude);
        float yi_a = GetProfileDensity(a0.x, a0.y, a0.z, a0.w, a1.x, a1.y, a1.z, a1.w, a2.x, a2.y, altitude);
        float weight_i = (i == 0 || i == SAMPLE_COUNT) ? 0.5f : 1.0f;
        result += (yi_r + yi_m + yi_a) * weight_i * dx;
    }
    return result;
}

float3 ComputeTransmittanceToTopAtmosphereBoundary(
    float3 rayleighScattering, float3 mieExtinction, float3 absorptionExtinction,
    float bottomRadius, float topRadius,
    float4 r0, float4 r1, float4 r2,
    float4 m0, float4 m1, float4 m2,
    float4 a0, float4 a1, float4 a2,
    float r, float mu)
{
    float rl = ComputeOpticalLengthToTopAtmosphereBoundary(
        bottomRadius, topRadius, r0, r1, r2, m0, m1, m2, a0, a1, a2, r, mu);
    float ml = ComputeOpticalLengthToTopAtmosphereBoundary(
        bottomRadius, topRadius, r0, r1, r2, m0, m1, m2, a0, a1, a2, r, mu);
    float al = ComputeOpticalLengthToTopAtmosphereBoundary(
        bottomRadius, topRadius, r0, r1, r2, m0, m1, m2, a0, a1, a2, r, mu);
    return exp(-(rayleighScattering * rl + mieExtinction * ml + absorptionExtinction * al));
}

float GetTextureCoordFromUnitRange(float x, int textureSize)
{
    return 0.5f / float(textureSize) + x * (1.0f - 1.0f / float(textureSize));
}
float GetUnitRangeFromTextureCoord(float u, int textureSize)
{
    return (u - 0.5f / float(textureSize)) / (1.0f - 1.0f / float(textureSize));
}

float2 GetTransmittanceTextureUvFromRMu(
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float r, float mu)
{
    float H = sqrt(topRadius * topRadius - bottomRadius * bottomRadius);
    float rho = SafeSqrt(r * r - bottomRadius * bottomRadius);
    float d = DistanceToTopAtmosphereBoundary(topRadius, bottomRadius, r, mu);
    float dMin = topRadius - r;
    float dMax = rho + H;
    float xMu = (d - dMin) / (dMax - dMin);
    float xR = rho / H;
    return float2(
        GetTextureCoordFromUnitRange(xMu, transWidth),
        GetTextureCoordFromUnitRange(xR, transHeight));
}

void GetRMuFromTransmittanceTextureUv(
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float2 uv, out float r, out float mu)
{
    float xMu = GetUnitRangeFromTextureCoord(uv.x, transWidth);
    float xR = GetUnitRangeFromTextureCoord(uv.y, transHeight);
    float H = sqrt(topRadius * topRadius - bottomRadius * bottomRadius);
    float rho = H * xR;
    r = sqrt(rho * rho + bottomRadius * bottomRadius);
    float dMin = topRadius - r;
    float dMax = rho + H;
    float d = dMin + xMu * (dMax - dMin);
    mu = (d == 0.0f) ? 1.0f : (H * H - rho * rho - d * d) / (2.0f * r * d);
    mu = ClampCosine(mu);
}

float3 GetTransmittanceToTopAtmosphereBoundaryLUT(
    Texture2D<float4> transmittanceLUT,
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float r, float mu)
{
    float2 uv = GetTransmittanceTextureUvFromRMu(bottomRadius, topRadius, transWidth, transHeight, r, mu);
    return transmittanceLUT.SampleLevel(sampler_linear_clamp, uv, 0).rgb;
}

float3 GetTransmittance(
    Texture2D<float4> transmittanceLUT,
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float r, float mu, float d, bool rayIntersectsGround)
{
    float r_d = ClampRadius(sqrt(d * d + 2.0f * r * mu * d + r * r), bottomRadius, topRadius);
    float mu_d = ClampCosine((r * mu + d) / r_d);
    float3 t1, t2;
    if (rayIntersectsGround)
    {
        t1 = GetTransmittanceToTopAtmosphereBoundaryLUT(transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight, r_d, -mu_d);
        t2 = GetTransmittanceToTopAtmosphereBoundaryLUT(transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight, r, -mu);
    }
    else
    {
        t1 = GetTransmittanceToTopAtmosphereBoundaryLUT(transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight, r, mu);
        t2 = GetTransmittanceToTopAtmosphereBoundaryLUT(transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight, r_d, mu_d);
    }
    return min(t1 / t2, float3(1.0f, 1.0f, 1.0f));
}

float3 GetTransmittanceToSun(
    Texture2D<float4> transmittanceLUT,
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float r, float mu_s, float sunAngularRadius)
{
    float sinThetaH = bottomRadius / r;
    float cosThetaH = -sqrt(max(1.0f - sinThetaH * sinThetaH, 0.0f));
    float3 t = GetTransmittanceToTopAtmosphereBoundaryLUT(transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight, r, mu_s);
    return t * smoothstep(-sinThetaH * sunAngularRadius / kPi, sinThetaH * sunAngularRadius / kPi, mu_s - cosThetaH);
}

// Single scattering phase functions
float RayleighPhaseFunction(float nu) { return (3.0f / (16.0f * kPi)) * (1.0f + nu * nu); }
float MiePhaseFunction(float g, float nu)
{
    float k = (3.0f / (8.0f * kPi)) * (1.0f - g * g) / (2.0f + g * g);
    return k * (1.0f + nu * nu) / pow(1.0f + g * g - 2.0f * g * nu, 1.5f);
}

float DistanceToNearestAtmosphereBoundary(
    float bottomRadius, float topRadius,
    float r, float mu, bool rayIntersectsGround)
{
    if (rayIntersectsGround)
        return DistanceToBottomAtmosphereBoundary(bottomRadius, r, mu);
    return DistanceToTopAtmosphereBoundary(topRadius, bottomRadius, r, mu);
}

void ComputeSingleScatteringIntegrand(
    Texture2D<float4> transmittanceLUT,
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float3 rayleighScattering, float3 mieExtinction, float3 absorptionExtinction,
    float4 rayleighDensity0, float4 rayleighDensity1, float4 rayleighDensity2,
    float4 mieDensity0, float4 mieDensity1, float4 mieDensity2,
    float4 absorptionDensity0, float4 absorptionDensity1, float4 absorptionDensity2,
    float sunAngularRadius,
    float r, float mu, float mu_s, float nu, float d, bool rayIntersectsGround,
    out float3 rayleigh, out float3 mie)
{
    float r_d = ClampRadius(sqrt(d * d + 2.0f * r * mu * d + r * r), bottomRadius, topRadius);
    float mu_s_d = ClampCosine((r * mu_s + d * nu) / r_d);
    float3 transmittance = GetTransmittance(
        transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight,
        r, mu, d, rayIntersectsGround) *
        GetTransmittanceToSun(
        transmittanceLUT, bottomRadius, topRadius, transWidth, transHeight,
        r_d, mu_s_d, sunAngularRadius);

    float rl = GetProfileDensity(rayleighDensity0.x, rayleighDensity0.y, rayleighDensity0.z, rayleighDensity0.w,
        rayleighDensity1.x, rayleighDensity1.y, rayleighDensity1.z, rayleighDensity1.w,
        rayleighDensity2.x, rayleighDensity2.y, r_d - bottomRadius);
    float ml = GetProfileDensity(mieDensity0.x, mieDensity0.y, mieDensity0.z, mieDensity0.w,
        mieDensity1.x, mieDensity1.y, mieDensity1.z, mieDensity1.w,
        mieDensity2.x, mieDensity2.y, r_d - bottomRadius);

    rayleigh = transmittance * rl;
    mie = transmittance * ml;
}

void ComputeSingleScattering(
    Texture2D<float4> transmittanceLUT,
    float bottomRadius, float topRadius,
    int transWidth, int transHeight,
    float3 solarIrradiance,
    float3 rayleighScattering, float3 mieScattering,
    float3 mieExtinction, float3 absorptionExtinction,
    float4 rayleighDensity0, float4 rayleighDensity1, float4 rayleighDensity2,
    float4 mieDensity0, float4 mieDensity1, float4 mieDensity2,
    float4 absorptionDensity0, float4 absorptionDensity1, float4 absorptionDensity2,
    float sunAngularRadius,
    float r, float mu, float mu_s, float nu,
    bool rayIntersectsGround,
    out float3 rayleigh, out float3 mie)
{
    const int SAMPLE_COUNT = 50;
    float dx = DistanceToNearestAtmosphereBoundary(bottomRadius, topRadius, r, mu, rayIntersectsGround) / float(SAMPLE_COUNT);
    float3 rayleighSum = float3(0, 0, 0);
    float3 mieSum = float3(0, 0, 0);
    for (int i = 0; i <= SAMPLE_COUNT; ++i)
    {
        float d_i = float(i) * dx;
        float3 rayleigh_i, mie_i;
        ComputeSingleScatteringIntegrand(
            transmittanceLUT,
            bottomRadius, topRadius, transWidth, transHeight,
            rayleighScattering, mieExtinction, absorptionExtinction,
            rayleighDensity0, rayleighDensity1, rayleighDensity2,
            mieDensity0, mieDensity1, mieDensity2,
            absorptionDensity0, absorptionDensity1, absorptionDensity2,
            sunAngularRadius,
            r, mu, mu_s, nu, d_i, rayIntersectsGround, rayleigh_i, mie_i);
        float weight_i = (i == 0 || i == SAMPLE_COUNT) ? 0.5f : 1.0f;
        rayleighSum += rayleigh_i * weight_i;
        mieSum += mie_i * weight_i;
    }
    rayleigh = rayleighSum * dx * solarIrradiance * rayleighScattering;
    mie = mieSum * dx * solarIrradiance * mieScattering;
}

#endif // HILLAIRE_COMMON_HLSLI
