// Shader functions from Unreal Engine 5.8.4 BRDF.ush and ReflectionEnvironmentShared.ush.
// Copyright Epic Games, Inc. All Rights Reserved.
R"ue(
#define PI 3.14159265358979323846f
float Pow5(float x) { float x2 = x * x; return x2 * x2 * x; }
@D_GGX@
@Vis_SmithJointApprox@
@F_Schlick@
static const float4 SkyIrradianceEnvironmentMap[7] = {
    float4(0,0,0.085,0.215), float4(0,0,0.15,0.25), float4(0,0,0.2425,0.3275),
    float4(0,0,0,0), float4(0,0,0,0), float4(0,0,0,0), float4(0,0,0,0)
};
@GetSkySHDiffuse@
// Earth defaults from USkyAtmosphereComponent, in km and inverse km.
struct AtmosphereParameters {
    float BottomRadiusKm, MieDensityExpScale, RayleighDensityExpScale;
    float AbsorptionDensity0LayerWidth, AbsorptionDensity0LinearTerm, AbsorptionDensity0ConstantTerm;
    float AbsorptionDensity1LinearTerm, AbsorptionDensity1ConstantTerm;
    float3 MieScattering, MieAbsorption, MieExtinction, RayleighScattering, AbsorptionExtinction;
    float TopRadiusKm, MiePhaseG;
    float3 GroundAlbedo;
};
static const AtmosphereParameters Atmosphere = {
    6360, -1.0/1.2, -1.0/8, 25, 1.0/15, -10.0/15, -1.0/15, 40.0/15,
    float3(0.003996,0.003996,0.003996), float3(0.000444,0.000444,0.000444),
    float3(0.00444,0.00444,0.00444), float3(0.005802,0.013558,0.033100),
    float3(0.000650,0.001881,0.000085), 6420, 0.8, float3(0.4,0.4,0.4)
};
@MediumSampleRGB@;
@GetAlbedo@
@SampleAtmosphereMediumRGB@
#define FLATTEN [flatten]
#define PLANET_RADIUS_OFFSET 0.001f
#define PER_PIXEL_NOISE 0
#define DEFAULT_SAMPLE_OFFSET 0.3f
#define OutputPreExposure 1.0f
@RayIntersectSphere@
@RaySphereIntersectNearest@
@HGPhase@
@RayleighPhase@
@SkyAtmosphereNoise@
@SingleScatteringResult@;
@SamplingSetup@;
float3 GetTransmittance(float zenithCos, float radius);
)ue"
R"ue(
@IntegrateSky@
)ue"
R"ue(
// Directional-light specialization of legacy Default Lit (isotropic, energy tables disabled).
float Pow2(float x) { return x*x; }
float Pow4(float x) { return Pow2(Pow2(x)); }
#define sqrtFast sqrt
@BxDFContext@;
@InitBxDF@
@SphereMaxNoH@
@Diffuse_Lambert@
struct FAreaLight { float NoL; float SphereSinAlphaSoft; float SphereSinAlpha; float LineCosSubtended; };
@New_a2@
@EnergyNormalization@
@SpecularGGX@
@ApplyPositionBias@
float3 DirectionalDefaultLit(float3 n, float3 v, float3 l, float3 albedo, float3 specularColor, float roughness, float sinAlpha)
{
    FAreaLight light = (FAreaLight)0;
    light.NoL = saturate(dot(n, l));
    if (light.NoL <= 0) return 0;
    light.SphereSinAlpha = sinAlpha;
    light.LineCosSubtended = 1;
    BxDFContext context;
    Init(context, n, v, l);
    SphereMaxNoH(context, sinAlpha, true);
    context.NoV = saturate(abs(context.NoV) + 1e-5);
    return light.NoL * (Diffuse_Lambert(albedo) + SpecularGGX(roughness, specularColor, context, light));
}
)ue"
