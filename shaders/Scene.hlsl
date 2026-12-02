#include "SceneMaterial.hlsli"
#include "HillaireCommon.hlsli"

#include "AtmosphereV2.hlsli"
#include "SunsetReference.hlsli"
#include "DDGICommon.hlsli"

// ============================ HANGOLHATÓ ÁLLANDÓK ============================
// Fotóhoz igazításkor ezeket állítsd (a fotó és a render mért foltjai alapján).
static const float kCloudFloor        = 0.10f; // felhőalj minimum sugárzás (eredetileg 0.78 -> lapos ég)

static const float kUnderCarSkyMin    = 0.16f; // ennyi ég-fény marad az autó alatt (0 = teljes sötét)
static const float kCoatVarianceCap   = 0.0045f; // lakk-specular aliasing szűrése clearcoat mellett
static const float kBaseSpecUnderCoat = 0.25f; // pigmentréteg tükröződése a lakk alatt (dupla tükör ellen)
static const float kPaintNormalMap    = 0.06f; // normálmap erő lakkon (narancshéj), kerék/gumi marad 0.55
static const float kToneSaturation    = 1.04f; // visszafogott, filmes SDR telítés
// ============================================================================

cbuffer SkyConstants : register(b1)
{
    float4x4 InverseViewProjection;
    // Shared view-level solar snapshot. Both the sky and surface PS consume
    // these command-list root constants, not mutable per-object light data.
    float4 SkySun; // xyz: surface-to-sun direction, w: sin(half angle)
    float4 SkyColor; // rgb: authored sRGB, a: light intensity
    float4 SkyObserver;
    float4 SkyOptions;
    float4 SkyEnvironment;
};





Texture2D<float4> SceneHDR : register(t2);
Texture2D<float4> SceneGeometry : register(t3);
Texture2DMS<float4> SceneGeometryMS : register(t4);
Texture2D<float4> SceneMotion : register(t12);
Texture2DMS<float4> SceneMotionMS : register(t13);
Texture2D<float4> SceneAlbedo : register(t14);
Texture2DMS<float4> SceneAlbedoMS : register(t15);
Texture2D<float4> SceneMaterial : register(t16);
Texture2DMS<float4> SceneMaterialMS : register(t17);
cbuffer DisplayConstants : register(b2)
{
    float4 DisplayViewport;
    float4 DisplayOptions;
    float4x4 DisplayViewProjection;
    float4 DisplayCamera;
    float3 DisplayEffects;
};


struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD0;
    float4 VertexColor : COLOR0;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float3 Normal   : NORMAL;
    float3 WorldPos : TEXCOORD0;
    float2 UV : TEXCOORD2;
    float3 ObjectPosition : TEXCOORD3;
    float BlendAlpha : TEXCOORD4;
    float3 VertexTint : COLOR0;
    float4 CurrentClip : TEXCOORD5;
    float4 OldClip : TEXCOORD6;
};

PSInput VSMain(VSInput input)
{
    PSInput o;
    float4 worldPos = mul(float4(input.Position, 1.0f), Model);
    o.Position = mul(worldPos, ViewProj);
    o.CurrentClip=o.Position;
    o.OldClip=mul(float4(input.Position,1),PreviousClip);
    o.Normal = mul(input.Normal, (float3x3)NormalMatrix);
    o.WorldPos = worldPos.xyz;
    o.UV = input.UV;
    o.ObjectPosition = input.Position;
    o.VertexTint = input.VertexColor.rgb;
    o.BlendAlpha = input.VertexColor.a;
    return o;
}

struct InstanceInput
{
    float4 M0 : INSTANCE0;
    float4 M1 : INSTANCE1;
    float4 M2 : INSTANCE2;
    float4 M3 : INSTANCE3;
    float4 N0 : INSTANCE4;
    float4 N1 : INSTANCE5;
    float4 N2 : INSTANCE6;
    float4 N3 : INSTANCE7;
    float4 P0 : INSTANCE8;
    float4 P1 : INSTANCE9;
    float4 P2 : INSTANCE10;
    float4 P3 : INSTANCE11;
};
PSInput VSInstanced(VSInput input,InstanceInput instance)
{
    PSInput o;
    // Explicit GLM columns avoid HLSL matrix packing ambiguity.
    float4 world=instance.M0*input.Position.x+instance.M1*input.Position.y+
        instance.M2*input.Position.z+instance.M3;
    o.Position=mul(world,ViewProj);
    o.CurrentClip=o.Position;
    o.OldClip=instance.P0*input.Position.x+instance.P1*input.Position.y+instance.P2*input.Position.z+instance.P3;
    o.Normal=instance.N0.xyz*input.Normal.x+instance.N1.xyz*input.Normal.y+instance.N2.xyz*input.Normal.z;
    o.WorldPos=world.xyz;
    o.UV=input.UV;
    o.ObjectPosition=input.Position;
    o.VertexTint=input.VertexColor.rgb;
    o.BlendAlpha=input.VertexColor.a;
    return o;
}

static const float Pi = 3.14159265f;

// AtmosphereControls.x: 0 legacy sky, 1 physical atmosphere, 2 sunset reference.
bool SzSunsetActive() { return AtmosphereControls.x > 1.5f; }
// Glossy lookups of the sunset reference use the full-resolution sky and ground;
// rough ones blend into the prefiltered LUT. Same units as SzAtmoSpec.
float3 SzSurfaceSpec(float3 ray, float roughness)
{
    if (!SzSunsetActive() || roughness >= 0.36f) return SzAtmoSpec(ray, roughness);
    float3 sharp = SzRefEnvironment(ray, SkySun.xyz, saturate(roughness * 1.8f), SkyOptions.z) / kSzRefSunIntensity;
    float blend = smoothstep(0.14f, 0.36f, roughness);
    return blend <= 0.0f ? sharp : lerp(sharp, SzAtmoSpec(ray, roughness), blend);
}

#include "SunShadow.hlsli"

float3 LinearToSrgb(float3 color)
{
    return lerp(color * 12.92f, 1.055f * pow(color, 1.0f / 2.4f) - 0.055f, step(0.0031308f, color));
}

// Filmic SDR fit. Per-channel curve keeps midtone saturation (like a camera
// rendering); a mild saturation lift compensates the highlight roll-off.
// Low two bits retain the old scene style. Higher bits carry the display
// transform mode without increasing the already full root signature.
float DisplayStyle() { return fmod(DisplayOptions.w,4.0f); }
uint DisplayToneMode() { return uint(DisplayOptions.w)/4u; }
#include "AgXToneMap.hlsli"

float3 FilmicDisplayColor(float3 radiance)
{
    radiance = max(radiance, 0.0f);
    float cinematic = DisplayStyle() > 2.5f ? 0.0f : saturate(DisplayStyle() - 1.0f);
    radiance *= lerp(1.0f.xxx, float3(1.025f, 1.0f, 0.975f), cinematic);
    float3 mapped = saturate(radiance * (2.51f * radiance + 0.03f) /
        (radiance * (2.43f * radiance + 0.59f) + 0.14f));
    float luma = dot(mapped, float3(0.2126f, 0.7152f, 0.0722f));
    float saturation = lerp(lerp(kToneSaturation, 1.20f, cinematic), 1.0f, smoothstep(0.78f, 1.0f, luma));
    mapped = saturate(lerp(luma.xxx, mapped, saturation));
    mapped = saturate((mapped - 0.18f) * lerp(1.0f, 1.11f, cinematic) + 0.18f);
    float warmHighlights = smoothstep(0.28f, 0.82f, luma) * cinematic;
    float coolShadows = (1.0f - smoothstep(0.08f, 0.38f, luma)) * cinematic;
    mapped *= lerp(float3(0.975f, 1.0f, 1.035f), 1.0f.xxx, coolShadows);
    mapped *= lerp(1.0f.xxx, float3(1.045f, 1.012f, 0.955f), warmHighlights);
    return LinearToSrgb(mapped);
}

float3 DisplayTransform(float3 radiance)
{
    // The reference colours are authored against this curve; it overrides the
    // editor tone-mapping selection for the sunset reference scene only.
    if(SzSunsetActive()) return LinearToSrgb(SzRefTonemapLinear(radiance));
    uint mode=DisplayToneMode();
    if(mode==0u) return FilmicDisplayColor(radiance);
    // UNORM backbuffer, not an sRGB RTV: encode exactly once.
    return LinearToSrgb(AgxToneMapLinear(radiance,mode));
}

float CloudCorner(int2 cell)
{
    uint2 coord = asuint(cell);
    uint bits = coord.x * 0x9e3779b9u + coord.y * 0x85ebca6bu;
    bits = (bits ^ (bits >> 16)) * 0x7feb352du;
    bits = (bits ^ (bits >> 15)) * 0x846ca68bu;
    return float((bits ^ (bits >> 16)) >> 8) * (1.0f / 16777216.0f);
}

float CloudNoise(float2 p)
{
    int2 cell = int2(floor(p));
    float2 f = frac(p);
    f = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    // Adjacent cells evaluate the same lattice points on their common edge.
    float bottom = lerp(CloudCorner(cell), CloudCorner(cell + int2(1, 0)), f.x);
    float top = lerp(CloudCorner(cell + int2(0, 1)), CloudCorner(cell + int2(1, 1)), f.x);
    return lerp(bottom, top, f.y);
}

float AtmosphereExit(float3 p, float3 dir)
{
    float b = dot(p, dir);
    float top = Atmosphere.TopRadiusKm;
    return max(0, -b + sqrt(max(0, b*b + top*top - dot(p,p))));
}

float3 SunTransmittance(float3 p, float3 sun)
{
    float closest = max(0, -dot(p,sun));
    float3 tangentPoint = p + closest*sun;
    if (dot(tangentPoint,tangentPoint) < Atmosphere.BottomRadiusKm*Atmosphere.BottomRadiusKm)
        return 0;
    float distance = AtmosphereExit(p,sun);
    float3 opticalDepth = 0;
    [loop] for (int i=0; i<8; ++i) {
        float a = i / 8.0, b = (i+1) / 8.0;
        float start = distance*a*a, end = distance*b*b;
        opticalDepth += SampleAtmosphereMediumRGB(p + sun*((start+end)*0.5)).Extinction*(end-start);
    }
    return exp(-opticalDepth);
}

float3 GetTransmittance(float zenithCos, float radius)
{
    float cosine = clamp(zenithCos,-1.0,1.0);
    return SunTransmittance(float3(0,radius,0),float3(sqrt(saturate(1-cosine*cosine)),cosine,0));
}

float3 ObserverInAtmosphere(float altitudeKm)
{
    return float3(0, Atmosphere.BottomRadiusKm + max(altitudeKm, 0.002f), 0);
}

float NoiseVolume(float3 p)
{
    int3 cell = int3(floor(p));
    float3 t = frac(p);
    t = t * t * (3.0f - 2.0f * t);
    int2 a = cell.xy + cell.z * int2(67, 131);
    int2 b = a + int2(67, 131);
    float lower = lerp(lerp(CloudCorner(a), CloudCorner(a + int2(1, 0)), t.x),
        lerp(CloudCorner(a + int2(0, 1)), CloudCorner(a + 1), t.x), t.y);
    float upper = lerp(lerp(CloudCorner(b), CloudCorner(b + int2(1, 0)), t.x),
        lerp(CloudCorner(b + int2(0, 1)), CloudCorner(b + 1), t.x), t.y);
    return lerp(lower, upper, t.z);
}

float CloudVolumeDensity(float3 samplePosition, float coverage, bool daylight)
{
    float layer = daylight ? saturate((samplePosition.y - 0.62f) / 2.5f) :
        saturate((samplePosition.y - 0.85f) / 1.15f);
    float vertical = smoothstep(0, 0.18f, layer) * (1.0f - smoothstep(0.65f, 1.0f, layer));
    if (daylight) {
        const float cellSize = 2.75f;
        int2 baseCell = int2(floor(samplePosition.xz / cellSize));
        float shape = -1.0f;
        [loop] for (int z = -1; z <= 1; ++z) {
            [loop] for (int x = -1; x <= 1; ++x) {
                int2 cell = baseCell + int2(x, z);
                float placement = CloudCorner(cell + int2(77, 135));
                if (placement < 1.0f - coverage) continue;
                float a = CloudCorner(cell + int2(19, 49));
                float b = CloudCorner(cell + int2(216, -53));
                float2 center = (float2(cell) + 0.5f + (float2(a, b) - 0.5f) * 0.37f) * cellSize;
                float3 p = float3(samplePosition.x - center.x, samplePosition.y - lerp(1.08f, 1.74f, b),
                    samplePosition.z - center.y);
                float radius = lerp(0.56f, 1.14f, placement);
                float mainBody = 1.0f - length(p / float3(radius, 0.67f + a * 0.68f, radius * 0.83f));
                float shoulder = 1.0f - length((p - float3(radius * 0.49f, -0.31f, -radius * 0.28f)) /
                    float3(radius * 0.76f, 0.66f, radius * 0.67f));
                shape = max(shape, max(mainBody, shoulder));
            }
        }
        if (shape <= -0.12f) return 0;
        float detail = NoiseVolume(samplePosition * 3.8f);
        float erosion = NoiseVolume(samplePosition * 9.2f + 13.4f);
        return smoothstep(-0.12f, 0.10f, shape) *
            smoothstep(-0.025f, 0.39f, shape + detail * 0.21f - erosion * 0.25f) * vertical;
    }
    float3 p = samplePosition * float3(1.22f, 2.7f, 1.22f);
    float base = CloudNoise(p.xz + p.y * float2(0.71f, -0.44f));
    float structure = CloudNoise(p.xz * 2.57f + p.y * float2(-1.13f, 0.82f) + 7.0f);
    float detail = CloudNoise(p.xz * 6.1f + p.y * float2(2.1f, 3.1f) + 13.0f);
    float weather = CloudNoise(samplePosition.xz * 0.25f + 21.7f);
    float threshold = lerp(0.69f, 0.29f, coverage);
    return smoothstep(threshold, threshold + 0.29f, base * 0.59f + structure * 0.22f + detail * 0.09f + weather * 0.17f) * vertical;
}

float4 IntegrateCloudLayer(float3 ray, float3 sun, float3 light, float blur, float4 settings, bool daylight)
{
    const float bottom = daylight ? 0.62f : 0.85f;
    const float top = daylight ? 3.12f : 2.0f;
    float inverseElevation = rcp(max(ray.y, 0.001f));
    float start = bottom * inverseElevation;
    float end = min(top * inverseElevation, 26.0f);
    int steps = settings.y < 0.5f ? 5 : settings.y < 1.5f ? 9 : 16;
    if (daylight) {
        const int limit = settings.y < 0.5f ? 36 : settings.y < 1.5f ? 88 : 120;
        const float stepLength = blur > 0.08f ? 0.40f : 0.19f;
        steps = clamp((int)ceil((end - start) / stepLength), 12, blur > 0.08f ? min(limit, 42) : limit);
    } else if (blur > 0.08f) {
        steps = max(3, (int)(steps * 0.68f));
    }
    float ds = max(end - start, 0.0f) / steps;
    if (ds <= 0.0f || settings.x <= 0.0f || blur > 0.58f) return 0;
    float3 result = 0;
    float remaining = 1.0f;
    float phase = 0.45f + 0.9f * pow(saturate(dot(ray, sun)), 11.0f);
    float sampleOffset = daylight ? lerp(0.06f, 0.94f, NoiseVolume(ray * 470.0f)) : 0.5f;
    [loop] for (int i = 0; i < steps && remaining > 0.012f; ++i) {
        float3 samplePosition = ray * (start + (i + sampleOffset) * ds);
        samplePosition.xz += float2(0.012f, 0.005f) * settings.z;
        float density = CloudVolumeDensity(samplePosition, settings.x, daylight);
        if (density < 0.001f) continue;
        float towardSun = CloudVolumeDensity(samplePosition + sun * 0.42f, settings.x, daylight);
        float shade = exp(-3.6f * (density * 0.38f + towardSun * 0.75f));
        float alpha = 1.0f - exp(-3.4f * density * ds);
        float3 ambient = daylight ? float3(0.13f, 0.18f, 0.26f) : float3(0.072f, 0.105f, 0.19f);
        float3 lit = ambient + light * (phase * shade * (daylight ? 0.55f : 0.44f));
        result += remaining * alpha * lit;
        remaining *= 1.0f - alpha;
    }
    float weight = (1.0f - smoothstep(0.16f, 0.58f, blur)) *
        (1.0f - smoothstep(11.0f, 25.0f, start));
    return float4(result, 1.0f - remaining) * weight;
}

float TwilightWeight(float solarElevation)
{
    // Retain diffuse twilight after the solar disc has crossed the horizon.
    return smoothstep(-0.208f, 0.14f, solarElevation);
}

float LeafScattering(float3 n, float3 v, float3 l)
{
    return saturate((-dot(n,l) + 0.5f) / 2.25f) * D_GGX(0.36f, saturate(-dot(v,l)));
}

float3 SkyRadiance(float3 ray, float3 sun, float3 sunlight, float sunSinHalfAngle, float blur, float altitudeKm, float style, float4 settings, float rayFootprint)
{
    const bool sunset = style > 0.5f;
    const bool daylight = style > 1.5f;
    float elevation = saturate(ray.y);
    float2 cloudUV = sunset
        ? ray.xz / (0.38f + elevation) * float2(5.1f, 4.7f)
        : ray.xz / (0.16f + elevation) * float2(1.4f, 2.0f);
    // Legacy sky sampling also runs inside pixel-dependent reflection and
    // fog branches. Derivatives there are undefined. Estimate the projected
    // cloud footprint from explicitly supplied, quad-safe ray gradients.
    const float denominator=(sunset?.38f:.16f)+elevation;
    float footprint=max(rayFootprint,0.0f)*(sunset?5.1f:2.0f)
        *(1.0f+length(ray.xz)/denominator)/denominator;
    float3 observer = ObserverInAtmosphere(altitudeKm);
    float radiusRatio = Atmosphere.BottomRadiusKm / observer.y;
    float horizon = -sqrt(saturate(1.0f - radiusRatio * radiusRatio));
    float3 skyScale = saturate(sunlight) * TwilightWeight(sun.y);
    float3 ground = float3(0.036f, 0.026f, 0.019f) * skyScale;
    if (ray.y < horizon - 0.02f) return ground;
    SamplingSetup sampling = (SamplingSetup)0;
    sampling.VariableSampleCount = true;
    sampling.MinSampleCount = 16;
    sampling.MaxSampleCount = 32;
    sampling.DistanceToSampleCountMaxInv = 1.0/150.0;
    SingleScatteringResult atmosphere = IntegrateSingleScatteredLuminance(
        0, observer, ray, false, sampling, 0, true,
        sun, sun, sunlight, 0, 1.0);
    float3 sky = atmosphere.L;
    float2 warp = float2(CloudNoise(cloudUV * 0.55f), CloudNoise(cloudUV * 0.55f + float2(14.3f, 8.7f)));
    cloudUV += (warp - 0.5f) * 1.4f;
    float density = 0.0f, weight = 0.5f;
    [unroll] for(int octave=0; octave<5; ++octave) {
        float detail = 1.0f - max(smoothstep(0.2f, 0.7f, footprint), saturate(blur * octave));
        density += weight * lerp(0.5f, CloudNoise(cloudUV), detail);
        cloudUV = float2(cloudUV.x*1.84-cloudUV.y*0.76,cloudUV.x*0.76+cloudUV.y*1.84)+3.71;
        weight *= 0.5;
        footprint *= 2.0f;
    }
    float cloud = smoothstep(0.45f, 0.72f, density) * smoothstep(0.015f, 0.15f, elevation);
    float angularDistance = length(ray-sun);
    float3 cloudSun = sunlight * SunTransmittance(ObserverInAtmosphere(5.0f), sun);
    float forwardScatter = exp(-4.0f * angularDistance);
    float3 cloudRadiance = sky * 0.68f + cloudSun * (0.025f + 0.15f * forwardScatter);
    if (sunset) {
        float nearSun = exp(-2.9f * angularDistance);
        float horizonGlow = exp(-5.8f * elevation);
        float3 strength = skyScale;
        float3 blueSky = lerp(float3(0.13f, 0.19f, 0.31f), float3(0.063f, 0.12f, 0.23f), saturate(elevation * 3.0f));
        float warmHorizon = 1.0f - smoothstep(0.12f, 0.50f, sun.y);
        if (daylight) {
            float3 daylightSky = lerp(float3(0.29f, 0.43f, 0.65f), float3(0.065f, 0.18f, 0.40f), smoothstep(0, 0.36f, elevation));
            sky = lerp(sky, daylightSky * strength, 0.86f);
            // Keep the bright tropical sky, but let the low sun warm the
            // horizon and nearby cloud edges like the supplied sunset frame.
            float nearSun = exp(-2.9f * angularDistance);
            float horizonGlow = exp(-5.8f * elevation);
            float warmHorizon = 1.0f - smoothstep(0.12f, 0.50f, sun.y);
            sky += float3(0.93f, 0.40f, 0.16f) *
                (nearSun * horizonGlow * strength * warmHorizon);
        } else {
            sky = lerp(sky, blueSky * strength, 0.87f - 0.60f * nearSun * horizonGlow);
            sky += float3(0.93f, 0.34f, 0.075f) * (nearSun * horizonGlow * strength * warmHorizon);
        }
        float4 volume = IntegrateCloudLayer(ray, sun, cloudSun, blur, settings, daylight);
        cloud = volume.a;
        cloudRadiance = volume.rgb * strength / max(cloud, 0.001f);
    }
    sky = lerp(sky, cloudRadiance, cloud);
    if (settings.w > 0.5f) {
        // The demo keeps the low-sun golden hour without forcing the coarse
        // volumetric cloud presets on this physically integrated sky.
        float nearSun = exp(-2.9f * length(ray - sun));
        float horizonGlow = exp(-5.8f * elevation);
        float warmHorizon = 1.0f - smoothstep(0.12f, 0.50f, sun.y);
        sky += float3(0.93f, 0.38f, 0.13f) * nearSun * horizonGlow * warmHorizon;
    }
    // Match Unreal's illuminance-to-disk-luminance conversion and inner soft edge.
    if (sunSinHalfAngle > 0.0f) {
        float sinSquared = sunSinHalfAngle * sunSinHalfAngle;
        float oneMinusCos = sinSquared / (1.0f + sqrt(saturate(1.0f - sinSquared)));
        float radius = sqrt(2.0f * oneMinusCos);
        float distanceToSun = length(ray - sun);
        float feather = max(radius * 0.015f, 1e-7f);
        float disk = 1.0f - smoothstep(radius - feather, radius + feather, distanceToSun);
        if (disk > 0.0f) {
            float solidAngle = 2.0f * Pi * oneMinusCos;
            // The analytic sun disk retains its authored color, independently
            // of the daylight atmosphere and cloud illumination.
            float3 luminance = SrgbToLinear(saturate(SkyColor.rgb))*max(SkyColor.w,0.0f)
                * SunTransmittance(observer, ray) / solidAngle;
            sky += min(luminance * disk, 64000.0f) * (1.0f - cloud * 0.95f);
        }
    }
    return lerp(ground, sky, smoothstep(horizon - 0.02f, horizon + 0.003f, ray.y));
}


float3 EnvironmentDirection(float3 direction)
{
    // Rotate the panorama and its irradiance together around the scene up axis.
    const float c = -0.342020f, s = 0.939693f;
    return float3(c * direction.x - s * direction.z, direction.y, s * direction.x + c * direction.z);
}

float3 ReadPanorama(int2 pixel, uint width, uint height, uint baseByte)
{
    uint x = (uint)pixel.x & (width - 1u);
    uint y = (uint)clamp(pixel.y, 0, (int)height - 1);
    uint rgbe = MaterialTexels.Load(baseByte + 4u * (y * width + x));
    uint exponent = rgbe >> 24;
    return exponent > 0u ? float3(rgbe & 255u, (rgbe >> 8) & 255u, (rgbe >> 16) & 255u) *
        exp2((float)exponent - 136.0f) : 0.0f;
}

float3 SamplePanoramaMip(float2 uv, uint level, uint baseByte)
{
    uint width = 2048u >> level;
    uint height = 1024u >> level;
    // Prefix sum of 2048x1024, 1024x512, ..., at four bytes per texel.
    baseByte += (8388608u - width * height * 4u) * 4u / 3u;
    float2 pixel = uv * float2(width, height) - 0.5f;
    int2 i = int2(floor(pixel));
    float2 t = frac(pixel);
    return lerp(lerp(ReadPanorama(i, width, height, baseByte), ReadPanorama(i + int2(1, 0), width, height, baseByte), t.x),
        lerp(ReadPanorama(i + int2(0, 1), width, height, baseByte), ReadPanorama(i + 1, width, height, baseByte), t.x), t.y);
}

float3 WeatherTint(float altitude, float intensity)
{
    float day = smoothstep(-0.10f, 0.30f, altitude);
    float dusk = exp(-abs(altitude - 0.025f) * 12);
    return lerp(float3(0.005,0.009,0.022), float3(1,1,1), day)
        * lerp(saturate(intensity / 0.075f),min(1.8f, max(intensity,0) / 7.4f),day) * lerp(float3(1,1,1),float3(1.0,0.55,0.33),dusk);
}

// Sunset grade for the BMW palm showcase. The reference photo has a bright
// amber band at the horizon, dusty blue above it and warm bounce from the
// asphalt. Without it the polished chrome keeps the cool daylight zenith of
// the HDR panorama, and the filmic curve sends that saturated blue into
// magenta -- which is what the chrome trim, grille and rims showed.
float3 PalmShowcaseEnvironment(float3 direction, float3 sun, float shades, float clouds)
{
    const float3 horizon = float3(0.95f, 0.68f, 0.45f);
    const float3 mid     = float3(0.40f, 0.48f, 0.58f);
    const float3 zenith  = float3(0.25f, 0.35f, 0.50f);
    const float3 ground  = float3(0.11f, 0.09f, 0.075f);
    float3 gradient = lerp(horizon, mid, smoothstep(0.0f, 0.15f, direction.y));
    gradient = lerp(gradient, zenith, smoothstep(0.10f, 0.58f, direction.y));
    if (direction.y < 0.0f)
        gradient = lerp(horizon * 0.55f, ground, smoothstep(-0.28f, 0.0f, direction.y));
    // Keep the source cloud structure so the sky is not a flat ladder.
    gradient *= 0.22f + 0.62f * shades;
    gradient = lerp(gradient, gradient * 1.14f, clouds);
    // Sun-side scatter: the warm glow the reference shows around the disc.
    const float3 sunDir = normalize(sun + float3(0.0f, 0.0015f, 0.0f));
    const float sunDot = saturate(dot(normalize(direction + float3(0.0f, 0.05f, 0.0f)), sunDir));
    const float lowSun = smoothstep(0.30f, 0.0f, sunDir.y);
    float3 scattered = float3(1.05f, 0.48f, 0.22f) * pow(sunDot, 5.0f) * lowSun;
    scattered += float3(0.82f, 0.36f, 0.14f) * pow(sunDot, 26.0f) * lowSun * 0.65f;
    return gradient + scattered;
}

float3 WeatherEnvironment(float3 direction, float roughness, uint baseByte, float3 sun, float intensity, float4 weather, out float cloud, bool sunset)
{
    float height = smoothstep(-0.005f,0.14f,direction.y);
    float phase = weather.z * 0.0035f;
    float2 wind = float2(sin(phase), cos(phase)-1) * height;
    float3 ray = EnvironmentDirection(normalize(direction + float3(wind.x,0,wind.y)));
    float2 uv = float2(atan2(ray.x, ray.z) / (2.0f * Pi) + 0.5f, acos(clamp(ray.y, -1.0f, 1.0f)) / Pi);
    uv.y -= 0.045f * smoothstep(0.015f,0.25f,direction.y) * (1-smoothstep(0.75f,1.0f,direction.y));
    float mip = clamp(log2(max(1.0f, 128.0f * roughness * roughness)), 0.0f, 7.0f);
    uint level = (uint)mip;
    float3 radiance = lerp(SamplePanoramaMip(uv, level, baseByte),
        SamplePanoramaMip(uv, min(level + 1u, 7u), baseByte), frac(mip));
    // Distant terrain shares the same azimuth in the sky and reflection probes.
    float2 azimuth = ray.xz / max(0.001f,length(ray.xz));
    float ridge = 0.004f + 0.009f*CloudNoise(azimuth*17) + 0.003f*CloudNoise(azimuth*57);
    float terrain = smoothstep(-0.008f,0.001f,ray.y) *
        (1-smoothstep(ridge-0.002f-roughness*0.03f,ridge+0.002f+roughness*0.03f,ray.y));
    radiance = lerp(radiance,float3(0.195,0.225,0.255)*(0.85+0.3*CloudNoise(azimuth*42)),terrain);
    // Match reflective ground directions to the darker asphalt in this scene.
    float brightness = dot(radiance,float3(0.2126,0.7152,0.0722));
    cloud = smoothstep(0.30f,1.45f,brightness) * saturate(weather.x / 0.53f);
    float3 clear = lerp(float3(0.52,0.67,0.83),float3(0.09,0.24,0.53),sqrt(saturate(direction.y)));
    radiance = lerp(clear,radiance,lerp(1,saturate(weather.x/0.53f),height));
    radiance = lerp(radiance,max(radiance,kCloudFloor.xxx),saturate((weather.x-0.53f)/0.47f)*height);
    float glow = exp(-6*abs(direction.y)) * pow(saturate(0.5+0.5*dot(direction,sun)),8)
        * exp(-abs(sun.y-0.02f)*15) * smoothstep(-0.14f,0.0f,sun.y);
    float3 result = radiance * WeatherTint(sun.y,intensity) * lerp(0.54f,1.19f,smoothstep(-0.13f,0.08f,direction.y))
        + float3(1.25,0.32,0.075)*glow*saturate(intensity);
    if (sunset)
        result = PalmShowcaseEnvironment(direction, sun,
            dot(result, float3(0.2126f, 0.7152f, 0.0722f)), cloud);
    return result;
}

float3 FilamentEnvironmentDirection(float3 direction)
{
    float c=cos(EnvironmentControls.z),s=sin(EnvironmentControls.z);
    return EnvironmentDirection(float3(c*direction.x-s*direction.z,direction.y,s*direction.x+c*direction.z));
}float3 FilamentCubeDirection(uint face,float2 uv)
{
    if(face==0u)return float3(1,-uv.y,-uv.x);
    if(face==1u)return float3(-1,-uv.y,uv.x);
    if(face==2u)return float3(uv.x,1,uv.y);
    if(face==3u)return float3(uv.x,-1,-uv.y);
    if(face==4u)return float3(uv.x,-uv.y,1);
    return float3(-uv.x,-uv.y,-1);
}
void FilamentCubeCoordinates(float3 ray,out uint face,out float2 uv)
{
    float3 a=abs(ray);
    float major=max(max(a.x,a.y),max(a.z,1e-8f));
    if(a.x>=a.y && a.x>=a.z){face=ray.x>=0?0u:1u;uv=float2(ray.x>=0?-ray.z:ray.z,-ray.y)/major;}
    else if(a.y>=a.z){face=ray.y>=0?2u:3u;uv=float2(ray.x,ray.y>=0?ray.z:-ray.z)/major;}
    else {face=ray.z>=0?4u:5u;uv=float2(ray.z>=0?ray.x:-ray.x,-ray.y)/major;}
}
float3 FilamentEnvironmentTexel(int2 pixel,uint size,uint face,uint start)
{
    // Remap out-of-face bilinear taps to the adjacent cube face. Clamping
    // each face independently produces visible straight reflection seams.
    if(any(pixel<0)||any(pixel>=int(size))){
        float2 uv=(float2(pixel)+.5f)*2.0f/float(size)-1.0f;
        float3 ray=FilamentCubeDirection(face,uv);
        FilamentCubeCoordinates(ray,face,uv);
        pixel=int2(floor((uv*.5f+.5f)*size));
    }
    uint2 q=(uint2)clamp(pixel,0,(int)size-1);
    return asfloat(MaterialTexels.Load3(start+12*(face*size*size+q.y*size+q.x)));
}
float3 FilamentEnvironmentMip(float3 ray,uint level)
{
    uint face;float2 uv;
    FilamentCubeCoordinates(ray,face,uv);
    uint size=max(1u,256u>>level);
    uint start=(uint)EnvironmentControls.x;
    [loop] for(uint i=0;i<level;i++) { uint side=max(1u,256u>>i); start+=72u*side*side; }
    float2 p=(uv*.5+.5)*size-.5;
    int2 q=int2(floor(p));float2 t=frac(p);
    return lerp(lerp(FilamentEnvironmentTexel(q,size,face,start),FilamentEnvironmentTexel(q+int2(1,0),size,face,start),t.x),
        lerp(FilamentEnvironmentTexel(q+int2(0,1),size,face,start),FilamentEnvironmentTexel(q+1,size,face,start),t.x),t.y);
}float3 DaylightEnvironment(float3 direction,float roughness,uint baseByte)
{
    if (EnvironmentControls.x>0 && EnvironmentControls.w>=0) {
        float3 ray=FilamentEnvironmentDirection(direction);
        float2 uv=float2(atan2(ray.x,ray.z)/(2*Pi)+.5,acos(clamp(ray.y,-1,1))/Pi);
        float lod=saturate(roughness)*7;
        uint level=(uint)lod;
        return lerp(FilamentEnvironmentMip(ray,level),FilamentEnvironmentMip(ray,min(level+1u,7u)),frac(lod))
            * (EnvironmentControls.w>0.5f ? 1.0f.xxx : WeatherTint(SkySun.y,SkyColor.w)) * EnvironmentControls.y;
    }
    if (EnvironmentControls.w>0.5f) {
        float3 ray=FilamentEnvironmentDirection(direction);
        float2 uv=float2(atan2(ray.x,ray.z)/(2*Pi)+.5,acos(clamp(ray.y,-1,1))/Pi);
        float lod=saturate(roughness)*7;
        uint level=(uint)lod;
        return lerp(SamplePanoramaMip(uv,level,baseByte),SamplePanoramaMip(uv,min(level+1u,7u),baseByte),frac(lod))*EnvironmentControls.y;
    }
    float cloud;
    return WeatherEnvironment(direction,roughness,baseByte,SkySun.xyz,SkyColor.w,RenderOptions,cloud,
        Corrosion.y > 0.5f);
}

float3 DaylightIrradiance(float3 normal, uint baseByte, bool sunset)
{
    float3 n = FilamentEnvironmentDirection(normal);
    float basis[9] = {0.282095f, 0.488603f*n.y, 0.488603f*n.z, 0.488603f*n.x,
        1.092548f*n.x*n.y, 1.092548f*n.y*n.z, 0.315392f*(3*n.z*n.z-1),
        1.092548f*n.x*n.z, 0.546274f*(n.x*n.x-n.y*n.y)};
    float3 result = 0;
    [unroll] for (uint i = 0; i < 9u; ++i)
        result += basis[i] * asfloat(MaterialTexels.Load3(baseByte + 11184640u + 12u * i));
    result = max(0, result) * (EnvironmentControls.w>0.5f ? 1.0f.xxx : WeatherTint(SkySun.y,SkyColor.w));
    if (sunset && EnvironmentControls.w < 0.0f) {
        // Warm sunset ambient: lift the shadows toward the amber bounce of the
        // reference photo instead of the cold blue of the daylight sky.
        const float lum = dot(result, float3(0.2126f, 0.7152f, 0.0722f));
        const float3 warm = float3(0.62f, 0.49f, 0.38f) * (0.30f + lum * 1.45f);
        const float upward = 1.0f - saturate(n.y * 0.5f + 0.5f);
        result = lerp(result, warm * lerp(1.0f, 0.32f, upward), 0.38f);
    }
    return result * EnvironmentControls.y;
}

// Shared forward/post environment evaluation. The screen-space reflection
// pass replaces ONLY this coat contribution, never the lit pigment layer.
float3 AutomotiveCoatEnvironment(float3 ray,float roughness,float3 world)
{
    const float3 environmentRadiance=max(SkyColor.w,0.0f).xxx;
    if(AtmosphereControls.x>.5f) {
        float3 sampleRay=ray;
        if(SzSunsetActive()) {
            // The BMW mesh has almost planar doors. Its unmodified coat normal
            // sends the whole side into the asphalt hemisphere, so no cloud
            // structure can appear on the paint. Approximate the broad panel
            // curvature in the environment lookup while preserving the GGX
            // roughness, Fresnel and direct-light evaluation.
            float sidePanel=smoothstep(.35f,.52f,world.y)*(1.0f-smoothstep(1.05f,1.30f,world.y));
            // The panel curvature belongs to the car, not to the camera ray.
            // A view-angle fade made cloud reflections vanish when the editor
            // camera pitched slightly while the sun and material stayed fixed.
            float3 curvedRay=normalize(ray+float3(0.0f,.42f+.12f*sin(world.z*1.3f+world.y*2.0f),world.z*.10f));
            sampleRay=normalize(lerp(ray,curvedRay,sidePanel*.72f));
        }
        float3 environment=SzSurfaceSpec(sampleRay,roughness)*environmentRadiance*EnvironmentControls.y;
        return SzSunsetActive() ? environment*1.85f : environment;
    }
    uint panorama=(uint)ShadowCameraForward.w;
    if(panorama){
        // Near-mirror varnish reflects the same rotated weather panorama
        // visible in SkyPS. Rougher coats use the prefiltered GGX cube.
        if(EnvironmentControls.w>.5f || roughness>=.32f)
            return DaylightEnvironment(ray,roughness,panorama);
        float c=cos(EnvironmentControls.z),s=sin(EnvironmentControls.z);
        float3 rotated=float3(c*ray.x-s*ray.z,ray.y,s*ray.x+c*ray.z);
        float cloud;
        float3 visibleSky=WeatherEnvironment(rotated,roughness,panorama,
            SkySun.xyz,SkyColor.w,RenderOptions,cloud,Corrosion.y>.5f)*EnvironmentControls.y;
        float blend=smoothstep(.08f,.32f,roughness);
        return blend<=0.0f?visibleSky:lerp(visibleSky,DaylightEnvironment(ray,roughness,panorama),blend);
    }
    return SkyRadiance(ray,SkySun.xyz,environmentRadiance,0,roughness,
        Material.z+world.y*.001f,Material.w,RenderOptions,roughness*.015f);
}
float CoatSpecularAO(float nv,float ao,float roughness)
{
    return saturate(pow(max(nv+ao,.0001f),exp2(-16*roughness*roughness-1))-1+ao);
}
struct SkyVertex { float4 position : SV_Position; float2 clip : TEXCOORD0; };
SkyVertex SkyVS(uint id : SV_VertexID)
{
    SkyVertex o;
    o.clip = float2((id<<1)&2,id&2)*2-1;
    o.position = float4(o.clip,0,1);
    return o;
}

float4 SkyPS(SkyVertex i) : SV_Target
{
    float4 a = mul(float4(i.clip,0,1), InverseViewProjection);
    float4 b = mul(float4(i.clip,0.9,1), InverseViewProjection);
    float3 ray = normalize(b.xyz/b.w-a.xyz/a.w);
    const float rayFootprint=max(length(ddx(ray)),length(ddy(ray)));
    float3 color;
    // Directional-light tint is an artist control, not a global color grade.
    // The daylight sky is an independent illuminant; atmospheric wavelength
    // scattering still determines its color and the sun's transmittance.
    const float3 environmentRadiance=max(SkyColor.w,0.0f).xxx;
    if (SkyEnvironment.z > 1.5f) {
        // The procedural cloud detail must be filtered to the pixel's angular
        // footprint. A zero-blur lookup aliases while the camera or clouds move.
        const float cloudBlur=saturate(rayFootprint*kSzRefFocal*0.055f);
        color = SzRefSky(ray, SkySun.xyz, cloudBlur, SkyOptions.z) * (max(SkyColor.w, 0.0f) / kSzRefSunIntensity);
    } else if (SkyEnvironment.z > 0.5f) {
        float3 solar=SrgbToLinear(saturate(SkyColor.rgb))*max(SkyColor.w,0.0f);
        color=SzAtmoSky(ray)*environmentRadiance;
        float r=SZ_R+SkyObserver.x;
        float radius=max(SkySun.w,0.0001f),angle=length(ray-SkySun.xyz);
        float edge=max(fwidth(angle),0.00002f);
        float disk=1.0f-smoothstep(max(radius-edge,0.0f),radius+edge,angle);
        if(SkySun.w>0.0f && disk>0 && SzAtmoGround(r,ray.y)>=SzAtmoTop(r,ray.y)) {
            float solidAngle=2.0f*SZ_PI*(radius*radius/(1.0f+sqrt(saturate(1.0f-radius*radius))));
            color+=disk*SzAtmoSunT(r,ray.y)*solar*SzAtmoCloudTransmission(ray)/max(solidAngle,1e-8f);
        }
    } else if (SkyObserver.z > 0) {
        float cloud;
        float c=cos(SkyEnvironment.y),s=sin(SkyEnvironment.y);
        float3 environmentRay=float3(c*ray.x-s*ray.z,ray.y,s*ray.x+c*ray.z);
        color = SkyEnvironment.x * WeatherEnvironment(environmentRay,0,(uint)SkyObserver.z,SkySun.xyz,SkyColor.w,SkyOptions,cloud,
            SkyObserver.w > 0.5f);
        float radius = max(0.0001f,SkySun.w);
        float angle = length(ray-SkySun.xyz);
        float edge = max(0.0001f,fwidth(angle));
        float disk = 1-smoothstep(radius-edge,radius+edge,angle);
        if (SkySun.w > 0 && disk > 0 && SkySun.y > -radius) {
            float3 transmission = SunTransmittance(ObserverInAtmosphere(SkyObserver.x),SkySun.xyz);
            color += disk * transmission * SrgbToLinear(SkyColor.rgb) * SkyColor.w *
                exp(-8*cloud) / (Pi*radius*radius);
        }
    } else {
        color = SkyRadiance(ray, SkySun.xyz, environmentRadiance,
            SkySun.w, 0.0f, SkyObserver.x, SkyObserver.y, SkyOptions,rayFootprint);
    }
    // The warm sunset grade lives inside WeatherEnvironment so the sky and the
    // reflections the car shows from the same panorama match exactly.
    return float4(min(color, 64000.0f), 1.0f);
}

float4 ReadGeometry(int2 pixel, bool multisampled)
{
    if (!multisampled) return SceneGeometry.Load(int3(pixel, 0));
    uint w, h, samples;
    SceneGeometryMS.GetDimensions(w, h, samples);
    float4 surface = float4(0, 0, 0, 1);
    [loop] for (uint i = 0; i < samples; ++i) {
        float4 candidate = SceneGeometryMS.Load(pixel, i);
        if (candidate.w < surface.w) surface = candidate;
    }
    return surface;
}

struct SurfaceSample {float4 geometry,motion,albedo,material;};
SurfaceSample ReadSurface(int2 pixel,bool multisampled)
{
    SurfaceSample result;
    result.geometry=float4(0,0,0,1);result.motion=0;result.albedo=0;result.material=float4(0,0,0,1);
    if(!multisampled){
        result.geometry=SceneGeometry.Load(int3(pixel,0));
        result.motion=SceneMotion.Load(int3(pixel,0));
        result.albedo=SceneAlbedo.Load(int3(pixel,0));
        result.material=SceneMaterial.Load(int3(pixel,0));
    }else{
        uint w,h,samples;SceneGeometryMS.GetDimensions(w,h,samples);
        [loop] for(uint i=0;i<samples;++i){
            const float4 g=SceneGeometryMS.Load(pixel,i);
            if(g.w<result.geometry.w){
                result.geometry=g;result.motion=SceneMotionMS.Load(pixel,i);
                result.albedo=SceneAlbedoMS.Load(pixel,i);result.material=SceneMaterialMS.Load(pixel,i);
            }
        }
    }
    // Aux geometry may have overwritten the original normal/depth attachment.
    if(result.geometry.w>=1.0f || abs(result.geometry.w-result.material.w)>1e-6f){
        result.motion=0;result.material.w=1;
    }
    return result;
}
float4 ReadMotion(int2 pixel,bool multisampled)
{
    // Motion blur is a hot path: do not fetch the albedo attachment.
    if(!multisampled){
        const float depth=SceneGeometry.Load(int3(pixel,0)).w;
        if(depth>=1 || abs(depth-SceneMaterial.Load(int3(pixel,0)).w)>1e-6f)return 0;
        return SceneMotion.Load(int3(pixel,0));
    }
    uint w,h,samples;SceneGeometryMS.GetDimensions(w,h,samples);
    float depth=1;uint nearest=0;
    [loop]for(uint i=0;i<samples;++i){
        const float z=SceneGeometryMS.Load(pixel,i).w;
        if(z<depth){depth=z;nearest=i;}
    }
    if(depth>=1 || abs(depth-SceneMaterialMS.Load(pixel,nearest).w)>1e-6f)return 0;
    return SceneMotionMS.Load(pixel,nearest);
}

// Resolve-aware confidence prevents the foreground geometry's AO/SSR from
// being applied at full strength to uncovered background samples.
float GeometryCoverage(int2 pixel, bool multisampled, float4 nearestSurface)
{
    if (!multisampled || nearestSurface.w>=1.0f) return 1.0f;
    if (dot(nearestSurface.xyz,nearestSurface.xyz)<0.1f) return 0.0f;
    uint w,h,samples;
    SceneGeometryMS.GetDimensions(w,h,samples);
    float3 normal = normalize(nearestSurface.xyz);
    float count = 0.0f;
    [loop] for(uint i=0;i<samples;++i) {
        float4 g=SceneGeometryMS.Load(pixel,i);
        if(g.w>=1.0f || dot(g.xyz,g.xyz)<0.1f) continue;
        if(abs(g.w-nearestSurface.w)<0.0005f && dot(normal,normalize(g.xyz))>0.7f) count+=1.0f;
    }
    return count/max(float(samples),1.0f);
}

float3 WorldFromDepth(float2 pixel, float depth)
{
    float2 ndc = ((pixel - DisplayViewport.xy) / DisplayViewport.zw) * float2(2, -2) + float2(-1, 1);
    float4 world = mul(float4(ndc, depth, 1), InverseViewProjection);
    return world.xyz / world.w;
}

float ContactOcclusion(float2 pixel, bool multisampled, out float3 bounce)
{
    bounce = 0;
    float4 geometry = ReadGeometry(int2(pixel), multisampled);
    if (geometry.w >= 1.0f || dot(geometry.xyz, geometry.xyz) < 0.1f) return 0;
    float3 center = WorldFromDepth(pixel, geometry.w);
    float3 normal = normalize(geometry.xyz);
    float radiusMeters = DisplayOptions.y < 0.5f ? 0.45f : 0.95f;
    float worldPerPixel = length(WorldFromDepth(pixel + float2(1, 0), geometry.w) - center);
    float radiusPixels = clamp(radiusMeters / max(worldPerPixel, 0.001f), 2.0f, 48.0f);
    int taps = DisplayOptions.y < 0.5f ? 6 : DisplayOptions.y < 1.5f ? 14 : 24;
    float obscurance = 0;
    [loop] for (int i = 0; i < taps; ++i) {
        float angle = i * 2.399963f;
        float2 offset = float2(cos(angle), sin(angle)) * radiusPixels * ((i + 0.5f) / taps);
        float2 neighbor = clamp(pixel + offset, DisplayViewport.xy + 0.5f, DisplayViewport.xy + DisplayViewport.zw - 0.5f);
        float4 sampleGeometry = ReadGeometry(int2(neighbor), multisampled);
        float depth = sampleGeometry.w;
        if (depth >= 1.0f) continue;
        float3 delta = WorldFromDepth(floor(neighbor) + 0.5f, depth) - center;
        float distance = length(delta);
        if (distance < 0.015f || distance >= radiusMeters) continue;
        float aboveSurface = saturate((dot(normal, delta) / distance - 0.08f) * 1.7f);
        float coupling = aboveSurface * (1.0f - distance / radiusMeters);
        float contact = aboveSurface * (1.0f - smoothstep(0.025f, 0.24f, distance));
        obscurance += contact * 0.65f;
        obscurance += coupling;
        if (dot(sampleGeometry.xyz,sampleGeometry.xyz) > 0.01f) {
            float facing = saturate(dot(normalize(sampleGeometry.xyz), -delta / distance));
            bounce += min(SceneHDR.Load(int3(int2(neighbor),0)).rgb, 4.0f) * (coupling * facing / taps);
        }
    }
    return saturate(obscurance * (2.3f / taps));
}

// Packed normal length: low bytes hold weight and roughness; the high
// bits identify surfaces whose environment coat contribution can be replaced.
static const uint SSRCoatAutomotive = 16384u;
static const uint SSRCoatPhysical = 32768u;

float3 PhysicalCoatEnvironment(float3 ray, float roughness)
{
    return SzSurfaceSpec(ray, roughness) * max(SkyColor.w, 0.0f) * EnvironmentControls.y;
}

struct GlossyHit
{
    int2 pixel;
    float2 uv;
    float4 geometry;
    float3 world;
    float viewDepth;
    float gap;
};

// Return -1 outside the viewport, 0 on empty pixels, 1 on scene geometry.
int SampleGlossyRay(float3 position, bool multisampled, out GlossyHit sampleHit)
{
    sampleHit = (GlossyHit)0;
    float4 clip = mul(float4(position, 1), DisplayViewProjection);
    if (clip.w <= 0.0f) return -1;
    sampleHit.uv = clip.xy / clip.w * float2(0.5f, -0.5f) + 0.5f;
    if (any(sampleHit.uv < 0.0f) || any(sampleHit.uv >= 1.0f)) return -1;
    sampleHit.pixel = int2(DisplayViewport.xy + sampleHit.uv * DisplayViewport.zw);
    sampleHit.geometry = ReadGeometry(sampleHit.pixel, multisampled);
    if (sampleHit.geometry.w >= 1.0f || dot(sampleHit.geometry.xyz, sampleHit.geometry.xyz) < 0.1f) return 0;
    sampleHit.world = WorldFromDepth(float2(sampleHit.pixel) + 0.5f, sampleHit.geometry.w);
    sampleHit.viewDepth = clip.w;
    sampleHit.gap = dot(position - sampleHit.world, normalize(position - DisplayCamera.xyz));
    return all(isfinite(sampleHit.world)) && isfinite(sampleHit.gap) ? 1 : 0;
}

float4 TraceGlossySurface(float2 pixel, bool multisampled, uint coating)
{
    if (DisplayCamera.w == 0.0f) return 0;
    float reflectionWeight = (coating & 255u) / 255.0f;
    if (reflectionWeight < 0.025f) return 0;
    float4 surface = ReadGeometry(int2(pixel), multisampled);
    if (surface.w >= 1.0f) return 0;
    const bool automotive = (coating & SSRCoatAutomotive) != 0;
    const bool physicalCoat = (coating & SSRCoatPhysical) != 0;
    float surfaceRoughness = ((coating >> 8u) & 63u) / 63.0f;
    float3 world = WorldFromDepth(pixel, surface.w);
    float3 normal = normalize(surface.xyz);
    if (!all(isfinite(normal)) || !all(isfinite(world))) return 0;
    float3 incident = normalize(world - DisplayCamera.xyz);
    float3 ray = reflect(incident, normal);
    float3 origin = world + normal * 0.020f;
    int steps = DisplayOptions.y < 0.5f ? 10 : DisplayOptions.y < 1.5f ? 18 : 26;
    float frontDistance = .03f;
    [loop] for (int i = 0; i < steps; ++i) {
        float fraction = (i + 1.0f) / steps;
        float back = 0.05f + 9.0f * fraction * fraction;
        GlossyHit hit;
        int state = SampleGlossyRay(origin + ray * back, multisampled, hit);
        if (state < 0) break;
        // Only a bracket with an in-front sample (or empty background)
        // can introduce a hit. Do not select arbitrary behind-wall texels.
        if (state == 0 || hit.gap < 0.0f || dot(hit.world - origin, normal) < .02f) {
            frontDistance = back;
            continue;
        }
        if (back - frontDistance > .05f + 18.0f / steps) break;
        float3 targetNormal = normalize(hit.geometry.xyz);
        if (dot(targetNormal, -ray) < .04f) break;
        float3 targetPlane = hit.world;
        float front = frontDistance;
        [unroll] for (int refine = 0; refine < 5; ++refine) {
            float t = (front + back) * 0.5f;
            GlossyHit candidate;
            int candidateState = SampleGlossyRay(origin + ray * t, multisampled, candidate);
            if (candidateState <= 0 || candidate.gap < 0.0f) {
                front = t;
            } else if (abs(dot(candidate.world - targetPlane, targetNormal)) < .07f &&
                       dot(normalize(candidate.geometry.xyz), targetNormal) > .85f) {
                back = t;
                hit = candidate;
            } else {
                // A foreground silhouette is not part of the target plane.
                front = t;
            }
        }
        float thickness = .018f + .009f * back + 2.0f * hit.viewDepth / max(DisplayViewport.w, 1.0f);
        float3 hitNormal = normalize(hit.geometry.xyz);
        if (hit.gap > thickness || dot(hit.world - origin, normal) < .02f ||
            dot(hitNormal, -ray) < .04f) break;

        float2 edge = min(hit.uv, 1.0f - hit.uv);
        float confidence = smoothstep(0.0f, .065f, min(edge.x, edge.y)) *
            (1.0f - smoothstep(6.5f, 9.1f, back)) * (1.0f - smoothstep(thickness*.45f, thickness, hit.gap));
        confidence *= GeometryCoverage(hit.pixel, multisampled, hit.geometry);
        confidence *= smoothstep(.04f, .22f, dot(hitNormal, -ray));
        float nv = saturate(dot(normal, -incident));
        float fresnel = F_Schlick((automotive || physicalCoat ? .04f : .02f).xxx, nv).r;
        float3 reflected = SceneHDR.Load(int3(hit.pixel, 0)).rgb;
        float total = 1.0f;
        float radius = clamp(surfaceRoughness * surfaceRoughness * back * DisplayViewport.w / max(hit.viewDepth, .1f), 0, 16);
        if (radius > .75f) {
            [unroll] for (int tap = 0; tap < 8; ++tap) {
                float angle = tap * 2.399963f;
                int2 p = hit.pixel + int2(round(radius * sqrt((tap + .5f) / 8) * float2(cos(angle), sin(angle))));
                p = clamp(p, int2(DisplayViewport.xy), int2(DisplayViewport.xy + DisplayViewport.zw) - 1);
                float4 geo = ReadGeometry(p, multisampled);
                if (geo.w >= 1 || dot(geo.xyz, geo.xyz) < .1f ||
                    dot(normalize(geo.xyz), hitNormal) < .85f) continue;
                float3 neighbor = WorldFromDepth(float2(p) + .5f, geo.w);
                // Only integrate the reflector's actual target plane, rather
                // than smearing nearby bright pixels across depth boundaries.
                float planeDistance = abs(dot(neighbor - hit.world, hitNormal));
                if (!isfinite(planeDistance) || planeDistance > thickness) continue;
                float weight = 1.0f - smoothstep(thickness * .35f, thickness, planeDistance);
                reflected += SceneHDR.Load(int3(p, 0)).rgb * weight;
                total += weight;
            }
        }
        float3 hitRadiance = reflected / total;
        if (!all(isfinite(hitRadiance))) return 0;
        if (automotive || physicalCoat) {
            const SurfaceSample ss = ReadSurface(int2(pixel), multisampled);
            if (ss.material.w >= 1.0f) return 0;
            float3 fallback = automotive ? AutomotiveCoatEnvironment(ray, surfaceRoughness, world)
                                         : PhysicalCoatEnvironment(ray, surfaceRoughness);
            float ao = CoatSpecularAO(max(nv, .0001f), ss.material.y, surfaceRoughness);
            float3 delta = hitRadiance - fallback;
            if (!all(isfinite(delta))) return 0;
            // Replace the matching environment term only. Keep the direct
            // light, diffuse bounce and pigment/wood shading underneath.
            return float4(delta, reflectionWeight * fresnel * ao * saturate(confidence));
        }
        return float4(hitRadiance, reflectionWeight * fresnel * saturate(confidence));
    }
    return 0;
}

// Spatial edge AA fallback for 1x rendering. Direction is estimated in
// compressed exposure-adjusted luminance, with bilinear HDR samples along
// the edge. MSAA modes retain their hardware color resolve.
float AALuminance(float3 hdr)
{
    float luma = max(0.0f,dot(hdr,float3(0.2126f,0.7152f,0.0722f)))*exp2(DisplayOptions.x);
    return luma/(1.0f+luma);
}
float3 AARead(int2 p,int2 first,int2 last)
{
    return SceneHDR.Load(int3(clamp(p,first,last),0)).rgb;
}
float3 AABilinear(float2 p,int2 first,int2 last)
{
    int2 q=int2(floor(p));
    float2 f=frac(p);
    return lerp(lerp(AARead(q,first,last),AARead(q+int2(1,0),first,last),f.x),
                lerp(AARead(q+int2(0,1),first,last),AARead(q+int2(1,1),first,last),f.x),f.y);
}
float3 SpatialEdgeAA(int2 p,float3 center,int2 first,int2 last)
{
    float nw=AALuminance(AARead(p+int2(-1,-1),first,last));
    float ne=AALuminance(AARead(p+int2(1,-1),first,last));
    float sw=AALuminance(AARead(p+int2(-1,1),first,last));
    float se=AALuminance(AARead(p+int2(1,1),first,last));
    float m=AALuminance(center);
    float lo=min(m,min(min(nw,ne),min(sw,se)));
    float hi=max(m,max(max(nw,ne),max(sw,se)));
    if(hi-lo<max(0.035f,hi*0.125f)) return center;
    float2 dir=float2(-((nw+ne)-(sw+se)),(nw+sw)-(ne+se));
    float reduce=max((nw+ne+sw+se)*0.03125f,0.008f);
    dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+reduce),-2.0f,2.0f);
    float3 a=AABilinear(float2(p)-dir*0.25f,first,last);
    float3 b=AABilinear(float2(p)+dir*0.25f,first,last);
    float3 filtered=(a+b)*0.5f;
    float l=AALuminance(filtered);
    return (l<lo || l>hi) ? center : lerp(center,filtered,0.75f);
}

float4 DisplayScene(SkyVertex input, bool multisampled)
{
    float3 hdr = SceneHDR.Load(int3(int2(input.position.xy), 0)).rgb;
    int2 first = int2(DisplayViewport.xy), last = first+int2(DisplayViewport.zw)-1;
    float4 surface = ReadGeometry(int2(input.position.xy),multisampled);
    if(DisplayEffects.y<-1.5f){
        const SurfaceSample g=ReadSurface(int2(input.position.xy),multisampled);
        if(g.geometry.w>=1)return float4(.04f,.04f,.04f,1);
        const int mode=(int)round(-DisplayEffects.y);
        if(mode==5)return float4(normalize(g.geometry.xyz)*.5f+.5f,1);
        if(mode==7){float depth=length(WorldFromDepth(input.position.xy,g.geometry.w)-DisplayCamera.xyz);return float4((log2(1+depth)/16.0f).xxx,1);}
        if(g.material.w>=1)return float4(.65f,0,.65f,1);
        if(mode==2)return float4(LinearToSrgb(saturate(g.albedo.rgb)),1);
        if(mode==3)return float4(g.material.xxx,1);
        if(mode==4)return float4(g.albedo.www,1);
        if(mode==6)return float4(g.material.yyy,1);
        return float4(g.material.zzz,1);
    }
    if(DisplayEffects.y<0){
        if(surface.w>=1.0f)return float4(0.04f,0.04f,0.04f,1);
        const float4 motion=ReadMotion(int2(input.position.xy),multisampled);
        if(motion.z<0.5f)return float4(.65f,0,.65f,1);
        // Valid stationary geometry is grey. RG indicate signed pixel motion.
        return float4(saturate(.5f+motion.xy*DisplayViewport.zw/64.0f),.5f,1);
    }
    float coverageConfidence = GeometryCoverage(int2(input.position.xy),multisampled,surface);
    if (!multisampled) hdr = SpatialEdgeAA(int2(input.position.xy),hdr,first,last);
    if (DisplayEffects.y>0 && surface.w<1) {
        const float4 motion=ReadMotion(int2(input.position.xy),multisampled);
        if(motion.z>0.5f){
            float2 velocity=motion.xy*DisplayViewport.zw;
            float speed = length(velocity);
            if(speed>0.01f) {
                velocity *= min(1.0f, 96.0f / speed);
                float3 sum = hdr; float count = 1;
                [unroll] for(int i=1;i<=5;i++) {
                    int2 p=clamp(int2(input.position.xy+velocity*(DisplayEffects.y*i/5)),first,last);
                    if(abs(ReadGeometry(p,multisampled).w-surface.w)<0.003) {
                        sum+=SceneHDR.Load(int3(p,0)).rgb; count++;
                    }
                }
                hdr=lerp(hdr, sum/count, smoothstep(0.0f, 1.0f, speed));
            }
        }
    }
    // The paint is already shaded by the scene shadow map and DDGI. This
    // screen-space AO runs after temporal resolve; depth samples from the
    // windows, trim and ground can jump between pixels as the camera moves.
    const uint surfaceTag=(uint)max(0.0f,round(length(surface.xyz))-1.0f);
    const bool sunsetPaint=SzSunsetActive() && (surfaceTag & SSRCoatAutomotive) != 0;
    float3 bounce=0;
    float occlusion=sunsetPaint?0.0f:ContactOcclusion(input.position.xy,multisampled,bounce);
    hdr = hdr * (1.0f - occlusion * DisplayOptions.z * coverageConfidence)
        + bounce * saturate(hdr) * (0.45f * coverageConfidence);
    if (DisplayStyle() > 0.5f) {
        const float4 reflection = TraceGlossySurface(input.position.xy, multisampled, surfaceTag);
        // The coastal preset previously suppressed every SSR contribution,
        // including wet pavement. Identify the low-roughness dielectric film.
        const SurfaceSample ss=ReadSurface(int2(input.position.xy),multisampled);
        const bool wetFilm=ss.material.w<1 && ss.albedo.w<.1f && ss.material.z<.1f && ss.material.x<.4f;
        float ssrStrength=DisplayStyle()>2.5f?(wetFilm?.65f:.20f):.85f;
        const bool coatReplacement = (surfaceTag & (SSRCoatAutomotive | SSRCoatPhysical)) != 0;
        if (coatReplacement)
            hdr = max(hdr + reflection.rgb * (reflection.a * coverageConfidence), 0);
        else hdr=lerp(hdr,reflection.rgb,reflection.a*coverageConfidence*ssrStrength);
    }
    if(DisplayEffects.x>0) {
        float3 glow=0;
        float totalWeight=0;
        float exposureScale=exp2(DisplayOptions.x);
        [unroll] for(int i=0;i<24;i++) {
            float angle=i*2.399963f;
            float radius=0.001f*DisplayViewport.w*(1+i*0.48f);
            int2 p=clamp(int2(input.position.xy+radius*float2(cos(angle),sin(angle))),first,last);
            float3 c=SceneHDR.Load(int3(p,0)).rgb;
            float luminance=dot(c,float3(0.2126,0.7152,0.0722));
            float exposedLuminance=luminance*exposureScale;
            float softKnee=clamp(exposedLuminance-1.25f+.65f,0.0f,1.3f);
            softKnee=softKnee*softKnee/(4.0f*.65f);
            float extraction=max(softKnee,exposedLuminance-1.25f)/max(exposedLuminance,.001f);
            float weight=exp2(-3.0f*(i+.5f)/24.0f);
            // Bound very bright emitters in exposed space, then return to
            // scene-linear HDR without clipping the actual source texel.
            glow+=max(c,0)*min(extraction,8.0f/max(exposedLuminance,.001f))*weight;
            totalWeight+=weight;
        }
        hdr+=glow*(DisplayEffects.x/max(totalWeight,.001f));
    }
    // Keep the target car sharp while giving distant parts of the camera view
    // a restrained optical defocus. Depth boundaries are excluded to prevent
    // foreground/background color bleeding at silhouettes.
    const bool palmShowcase = DisplayStyle() > 2.5f;
    bool cameraEffects = DisplayStyle() > 1.5f && !palmShowcase;
    const float focusDistance = palmShowcase ? 9.0f : 8.5f;
    const float focusRange = palmShowcase ? 24.0f : 12.0f;
    const float maximumDefocus = palmShowcase ? 2.0f : 4.5f;
    if (cameraEffects && surface.w < 1.0f) {
        float3 world = WorldFromDepth(input.position.xy, surface.w);
        float cameraDistance = length(world - DisplayCamera.xyz);
        float halfRange = max(focusRange * 0.5f, 0.5f);
        float defocus = saturate((abs(cameraDistance - focusDistance) - halfRange) / halfRange);
        float radius = maximumDefocus * defocus;
        if (radius > 0.5f) {
            float3 blur = 0.0f;
            float blurWeight = 0.0f;
            [unroll] for (int tap = 0; tap < 8; ++tap) {
                float angle = tap * 2.399963f;
                float ring = sqrt((tap + 0.5f) / 8.0f);
                int2 p = clamp(int2(input.position.xy + radius * ring * float2(cos(angle), sin(angle))), first, last);
                float4 neighbor = ReadGeometry(p, multisampled);
                if (neighbor.w >= 1.0f) continue;
                float3 neighborWorld = WorldFromDepth(float2(p), neighbor.w);
                float neighborDistance = length(neighborWorld - DisplayCamera.xyz);
                if (abs(neighborDistance - cameraDistance) > max(0.55f, cameraDistance * 0.055f)) continue;
                blur += SceneHDR.Load(int3(p, 0)).rgb;
                blurWeight += 1.0f;
            }
            if (blurWeight > 0.0f)
                hdr = lerp(hdr, blur / blurWeight, defocus * 0.72f);
        }
    }
    if (DisplayEffects.z > 0.001f && surface.w < 1.0f) {
        float3 normal = normalize(surface.xyz);
        if (normal.y > 0.86f) {
            float3 world = WorldFromDepth(input.position.xy, surface.w);
            // Unity-style editor grid lives on the world Y=0 plane and must not
            // bleed onto raised or recessed geometry.
            float groundFade = 1.0f - smoothstep(0.012f, 0.035f, abs(world.y));
            float spacing = DisplayEffects.z;
            float2 gridCenter = round(DisplayCamera.xz / spacing) * spacing;
            float2 focusPixel = DisplayViewport.xy + DisplayViewport.zw * 0.5f;
            float4 focusSurface = ReadGeometry(int2(focusPixel), multisampled);
            if (focusSurface.w < 1.0f) {
                float3 focusWorld = WorldFromDepth(focusPixel, focusSurface.w);
                gridCenter = round(focusWorld.xz / spacing) * spacing;
            }
            float2 grid = (world.xz - gridCenter) / spacing;
            float2 lineDistance = abs(frac(grid + 0.5f) - 0.5f);
            float2 aa = max(fwidth(grid), 0.0005f);
            float minorLine = 1.0f - smoothstep(0.003f, 0.003f + aa.x * 0.35f, min(lineDistance.x, lineDistance.y));
            float2 majorDistance = abs(frac(grid / 5.0f + 0.5f) - 0.5f);
            float majorLine = 1.0f - smoothstep(0.0015f, 0.0015f + max(aa.x, aa.y) * 0.25f / 5.0f,
                min(majorDistance.x, majorDistance.y));
            float edgeFade = 1.0f - smoothstep(12.0f, 16.0f, max(abs(grid.x), abs(grid.y)));
            float gridAlpha = max(minorLine * 0.055f, majorLine * 0.10f) * edgeFade * groundFade;
            hdr = lerp(hdr, float3(0.32f, 0.35f, 0.39f), gridAlpha);
        }
    }
    float2 frameUV=(input.position.xy-DisplayViewport.xy)/DisplayViewport.zw;
    float2 lensOffset=(frameUV-.5f)*float2(DisplayViewport.z/DisplayViewport.w,1.0f);
    float lensFalloff=1.0f-.04f*(cameraEffects ? 1.0f : 0.0f)*smoothstep(.12f,.72f,dot(lensOffset,lensOffset));
    float exposure = exp2(DisplayOptions.x) * lensFalloff;
    float temperature=clamp(frac(DisplayOptions.y)*1000.0f,10.0f,150.0f);
    float red=temperature<=66 ? 255 : 329.698727446*pow(temperature-60,-.1332047592);
    float green=temperature<=66 ? 99.4708025861*log(temperature)-161.1195681661 : 288.1221695283*pow(temperature-60,-.0755148492);
    float blue=temperature>=66 ? 255 : temperature<=19 ? 0 : 138.5177312231*log(temperature-10)-305.0447927307;
    float3 illuminant=clamp(float3(red,green,blue)/255,.01,1);
    float3 neutral=float3(1,.9965,.9806);
    float3 balance=neutral/illuminant;
    balance/=max(dot(balance,float3(.2126,.7152,.0722)),.001);
    float3 color = DisplayTransform(hdr * balance * exposure);
    if (cameraEffects) {
        float edge = saturate(length(lensOffset) * 0.94f);
        float caPixels = 0.00006f * DisplayViewport.z * edge;
        if (caPixels > 0.15f) {
            float2 radial = normalize(lensOffset + 1e-5f) * caPixels;
            int2 redPixel = clamp(int2(input.position.xy + radial), first, last);
            int2 bluePixel = clamp(int2(input.position.xy - radial), first, last);
            color.r = lerp(color.r, DisplayTransform(SceneHDR.Load(int3(redPixel, 0)).rgb * balance * exposure).r, 0.50f);
            color.b = lerp(color.b, DisplayTransform(SceneHDR.Load(int3(bluePixel, 0)).rgb * balance * exposure).b, 0.50f);
        }
        float vignette = 1.0f - 0.08f * smoothstep(0.20f, 0.92f, dot(lensOffset, lensOffset));
        color *= vignette;
        float2 grainPixel = input.position.xy + floor((DisplayCamera.x + DisplayCamera.z) * 17.0f);
        float grain = frac(sin(dot(grainPixel, float2(12.9898f, 78.233f))) * 43758.5453f) - 0.5f;
        color += grain * 0.003f;
    }
    return float4(saturate(color), 1.0f);
}

float4 ToneMapPS(SkyVertex input) : SV_Target { return DisplayScene(input, false); }
float4 ToneMapMSPS(SkyVertex input) : SV_Target { return DisplayScene(input, true); }
struct SceneOutput
{
    float4 Color : SV_Target0;
    float4 Geometry : SV_Target1;
    float4 Motion : SV_Target2;
    float4 Albedo : SV_Target3;
    float4 MaterialData : SV_Target4;
    float4 GIProbeContribution : SV_Target5; // exact forward probe contribution + device depth
    float4 GIDiffuseResponse : SV_Target6;   // response to E/pi, alpha marks valid surface
};





float MaterialAlpha(int2 pixel, uint size, uint baseByte, bool externalMap)
{
    uint2 wrapped = uint2(pixel) & (size - 1u);
    uint address = baseByte + 4u * (wrapped.y * size + wrapped.x);
    uint bgra = externalMap ? SurfaceMaps.Load(address) : MaterialTexels.Load(address);
    return float((bgra >> 24) & 255u) / 255.0f;
}

float SampleMaterialAlpha(float2 uv, uint size, uint baseByte, bool externalMap)
{
    float2 texel = frac(uv) * size - 0.5f;
    int2 corner = int2(floor(texel));
    float2 blend = frac(texel);
    float a = MaterialAlpha(corner, size, baseByte, externalMap);
    float b = MaterialAlpha(corner + int2(1, 0), size, baseByte, externalMap);
    float c = MaterialAlpha(corner + int2(0, 1), size, baseByte, externalMap);
    float d = MaterialAlpha(corner + 1, size, baseByte, externalMap);
    return lerp(lerp(a,b,blend.x),lerp(c,d,blend.x),blend.y);
}

uint HornbeamMipOffset(uint size, uint level)
{
    const uint pixels = size * size;
    return 16u * (pixels - (pixels >> (2u * level))) / 3u;
}
float3 SampleHornbeamMaterial(float2 uv, uint size, uint baseByte, uint mip, float mipBlend, bool srgb)
{
    const uint nextMip = min(mip + 1u, (uint)firstbithigh(size));
    const uint firstSize = max(1u, size >> mip);
    const uint nextSize = max(1u, size >> nextMip);
    const uint firstOffset = baseByte + HornbeamMipOffset(size,mip);
    const uint nextOffset = baseByte + HornbeamMipOffset(size,nextMip);
    return lerp(SampleMaterial(uv, firstSize, firstOffset, srgb, SurfaceMapControls.w > 0),
                SampleMaterial(uv, nextSize, nextOffset, srgb, SurfaceMapControls.w > 0), mipBlend);
}
float SampleCoverage(float2 uv, uint size, uint offset)
{
    const float2 texel = frac(uv)*size-0.5f;
    const int2 corner = int2(floor(texel));
    const float2 t = frac(texel);
    float4 alpha;
    [unroll] for (uint i=0; i<4; ++i) {
        const uint2 p = uint2(corner+int2(i&1u,i>>1u)) & (size-1u);
        alpha[i] = float(MaterialTexels.Load(offset+4u*(p.y*size+p.x)) >> 24) / 255.0f;
    }
    return lerp(lerp(alpha.x,alpha.y,t.x),lerp(alpha.z,alpha.w,t.x),t.y);
}

float3 AsphaltMip(float2 uv, uint level, uint startWord)
{
    uint size = 2048u >> level;
    uint offset = startWord + (2048u * 2048u - size * size) * 4u / 3u;
    return SampleMaterial(uv, size, offset * 4u);
}

// Local parking surface sampled by both the paint substrate and the outer varnish.
float3 ParkingReflection(float3 world, float3 ray, float roughness, uint panorama, float3 sun, float3 radiance, float3 environment)
{
    if (Emission.w <= 0 || ray.y >= -0.01f || world.y <= 0) return environment;
    float distance = -world.y / ray.y;
    float2 hit = world.xz + ray.xz * distance;
    float lod = clamp(log2(max(1, 2048 * 0.567f * distance * roughness * roughness)), 0, 11);
    uint level = (uint)lod;
    float3 pavement = lerp(AsphaltMip(hit * 0.567f, level, (uint)Emission.w),
        AsphaltMip(hit * 0.567f, min(level + 1u, 11u), (uint)Emission.w), frac(lod));
    float3 light = DaylightIrradiance(float3(0,1,0), panorama, false) * 0.62f + radiance * saturate(sun.y) / Pi;
    return lerp(environment, pavement * light * 0.54f, 1 - smoothstep(9, 22, distance));
}

// Approximate the body shell for water rays whose intersection is hidden from the camera.
float WaterSkyVisibility(float3 world, float3 ray)
{
    if (ReflectionCarInverse[3][3] == 0) return 1;
    float3 size = float3(0.89f,0.55f,2.14f);
    float3 origin = (mul(float4(world,1),ReflectionCarInverse).xyz - float3(0,0.63f,0)) / size;
    float3 direction = mul(float4(ray,0),ReflectionCarInverse).xyz / size;
    float closest = max(0, -dot(origin,direction) / max(dot(direction,direction), 1e-6f));
    return smoothstep(0.86f,1.06f,length(origin + closest * direction));
}

#include "FilamentPBR.hlsli"
// Attenuate the base at each light direction before adding the coat lobe.
float CoatLightTransmission(float3 v, float3 l, float strength)
{
    float3 sum = v + l;
    float3 h = sum * rsqrt(max(dot(sum,sum), 1e-8));
    return 1.0f - strength * F_Schlick(0.04f.xxx, saturate(dot(v,h))).r;
}
float3 LayeredDirectLight(float3 n, float3 coatNormal, float3 v, float3 l,
    float3 diffuse, float3 f0, float roughness, float coatRoughness, float strength, float radius)
{
    float3 base = FilamentSurfaceLobe(n,v,l,diffuse,f0,roughness,radius);
    if (strength <= 0.0f) return base;
    float fv=F_Schlick(.04f.xxx,saturate(dot(coatNormal,v))).r;
    float fl=F_Schlick(.04f.xxx,saturate(dot(coatNormal,l))).r;
    return base*(1-strength*(fv+fl-fv*fl))
         + strength * FilamentCoatLobe(coatNormal,v,l,coatRoughness,radius);
}
float3 HeadlightRadiance(float4 lamp, float3 worldPosition, float3 n, float3 coatNormal, float3 v,
    float3 diffuse, float3 f0, float roughness, float coatRoughness, float coatStrength)
{
    float3 toLamp = lamp.xyz - worldPosition;
    float rawDistanceSquared = dot(toLamp,toLamp);
    if (rawDistanceSquared <= 1e-8f) return 0;
    float distanceSquared = max(rawDistanceSquared, 0.12f);
    float3 l = toLamp * rsqrt(rawDistanceSquared);
    float alignment = dot(-l, HeadlightDirection.xyz);
    float cone = smoothstep(0.82f, 0.97f, alignment);
    return LayeredDirectLight(n,coatNormal,v,l,diffuse,f0,roughness,coatRoughness,coatStrength,0.015f)
        * float3(1.0f, 0.79f, 0.56f) * (lamp.w * cone / distanceSquared);
}


float3 AtlasMip(float2 uv,uint2 entry,uint level)
{
    uint side = entry.y >> level;
    uint offset = MaterialAtlas.x + entry.x + (entry.y*entry.y - side*side)*16u/3u;
    return SampleMaterial(uv,side,offset);
}

float3 FilterMaterialMap(uint layer,float2 uv,float2 dx,float2 dy)
{
    uint2 entry = MaterialAtlas.x ? MaterialTexels.Load2(MaterialAtlas.x + (layer-1)*8u) : 0;
    if (!entry.y) return SampleMaterial(uv,128u,1572864u + (layer-1)*65536u);
    float2 major = dot(dx,dx)>dot(dy,dy) ? dx : dy;
    float minor = min(length(dx),length(dy));
    float lod = clamp(log2(max(1.0f,entry.y*max(minor,length(major)*0.25f))),0,(float)firstbithigh(entry.y));
    uint level = (uint)lod, next = min(level+1,(uint)firstbithigh(entry.y));
    float3 color = 0;
    [unroll] for (int i=0;i<4;++i) {
        float2 tap = uv + major*((i+0.5f)*0.25f-0.5f);
        color += lerp(AtlasMip(tap,entry,level),AtlasMip(tap,entry,next),frac(lod));
    }
    return color * 0.25f;
}

// Per-layer tangent-space normal atlas built from the same source materials
// as the albedo atlas.  Entries use MaterialDetail's {byte offset, size} table
// layout; Corrosion.zw carries the atlas base address in 4K/byte halves.
float3 SampleAtlasNormal(uint layer, float2 uv, float2 dx, float2 dy, out bool valid)
{
    valid = false;
    const uint table = ((uint)Corrosion.z << 12u) | ((uint)Corrosion.w & 4095u);
    if (!table || layer == 0u) return float3(0.0f, 0.0f, 1.0f);
    const uint2 entry = MaterialTexels.Load2(table + (layer - 1u) * 8u);
    if (!entry.y) return float3(0.0f, 0.0f, 1.0f);
    float2 major = dot(dx,dx) > dot(dy,dy) ? dx : dy;
    float minor = min(length(dx), length(dy));
    float lod = clamp(log2(max(1.0f, entry.y * max(minor, length(major) * 0.25f))),
        0.0f, (float)firstbithigh(entry.y));
    uint level = (uint)lod, next = min(level + 1u, (uint)firstbithigh(entry.y));
    float3 a = SampleMaterial(uv, max(1u, entry.y >> level),
        table + entry.x + HornbeamMipOffset(entry.y, level), false);
    float3 b = SampleMaterial(uv, max(1u, entry.y >> next),
        table + entry.x + HornbeamMipOffset(entry.y, next), false);
    valid = true;
    return lerp(a, b, frac(lod)) * 2.0f - 1.0f;
}

#if USE_INLINE_DXR
RaytracingAccelerationStructure SceneAcceleration : register(t5);
float3 TraceOrigin(float3 position,float3 faceNormal,float3 ray)
{
    // Unreal uses centimetres; engine geometry is measured in metres.
    float3 offsetCm=0;
    ApplyPositionBias(offsetCm,ray,faceNormal,0.8f);
    return position + offsetCm*0.01f;
}
bool TraceOpaque(float3 origin,float3 direction,float limit,out uint color,out float distance)
{
    RayDesc ray;
    ray.Origin=origin; ray.Direction=direction; ray.TMin=0.002f; ray.TMax=limit;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(SceneAcceleration,0,2,ray);
    while (query.Proceed()) {}
    bool hit = query.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
    color=0; distance=limit;
    if(hit) { color=query.CommittedInstanceID(); distance=query.CommittedRayT(); }
    return hit;
}
#endif

float3 FieldTexel(int2 pixel,uint size,uint offset,uint layer,bool srgb)
{
    uint halfSize=size/2u;
    uint2 wrapped=uint2(pixel)&(halfSize-1u);
    wrapped.x+=layer*halfSize;
    return MaterialColor(int2(wrapped),size,offset,srgb,SurfaceMapControls.w>0);
}
float3 FieldBilinear(float2 uv,uint size,uint offset,uint layer,bool srgb)
{
    float2 texel=frac(uv)*(size/2u)-.5;
    int2 p=int2(floor(texel)); float2 f=frac(texel);
    return lerp(lerp(FieldTexel(p,size,offset,layer,srgb),FieldTexel(p+int2(1,0),size,offset,layer,srgb),f.x),
                lerp(FieldTexel(p+int2(0,1),size,offset,layer,srgb),FieldTexel(p+1,size,offset,layer,srgb),f.x),f.y);
}
float3 FieldLayer(float2 uv,uint size,uint offset,uint mip,float blend,uint layer,bool srgb)
{
    uint level=min(mip,(uint)firstbithigh(size)-1u);
    uint next=min(level+1u,(uint)firstbithigh(size)-1u);
    float3 a=FieldBilinear(uv,size>>level,offset+HornbeamMipOffset(size,level),layer,srgb);
    if(next==level || blend<.001) return a;
    return lerp(a,FieldBilinear(uv,size>>next,offset+HornbeamMipOffset(size,next),layer,srgb),blend);
}
float3 SampleFieldMap(float2 uv,float mixSoil,uint size,uint offset,uint mip,float blend,bool srgb)
{
    [branch] if(mixSoil<=.001) return FieldLayer(uv,size,offset,mip,blend,0u,srgb);
    [branch] if(mixSoil>=.999) return FieldLayer(uv,size,offset,mip,blend,1u,srgb);
    return lerp(FieldLayer(uv,size,offset,mip,blend,0u,srgb),FieldLayer(uv,size,offset,mip,blend,1u,srgb),mixSoil);
}
SceneOutput PSMain(PSInput input, bool frontFace : SV_IsFrontFace)
{
    float3 tint = ((uint)MaterialFlags.x & 16u) ? input.VertexTint : 1.0f.xxx;
    float3 baseColor = SrgbToLinear(saturate(Color.rgb * tint));
    float2 materialUV = input.UV * TextureTransform.xy + TextureTransform.zw;
    const bool terrainSurface = ((uint)MaterialFlags.x & 24u) == 24u;
    const bool automotive=((uint)MaterialFlags.x & 64u)!=0;
    if (terrainSurface) {
        float2 p = input.WorldPos.xz;
        float2 warp = float2(CloudNoise(p*.37+18.0),CloudNoise(p*.31+39.0))-.5;
        materialUV = materialUV + warp*.18;
    }
    if (Corrosion.y > 0.5f && SurfaceControls.x > 0.5f) materialUV = input.WorldPos.xz * 0.62f;
    float2 uvDx = ddx(materialUV), uvDy = ddy(materialUV);
    float3 worldDx = ddx(input.WorldPos), worldDy = ddy(input.WorldPos);
    const float3 objectDx=ddx(input.ObjectPosition),objectDy=ddy(input.ObjectPosition);
    float texelFootprint = max(length(uvDx), length(uvDy)) * 128.0f;
    const bool editorSurfaceMap = (((uint)MaterialFlags.x & 8u) != 0);
    const bool hornbeamMaterial = MaterialFlags.z > 0.5f && !editorSurfaceMap;
    const bool surfaceMapHD = MaterialFlags.z > 0.5f && max((uint)MaterialFlags.y,512u) >= 1024u;
    float surfaceCoverage = ((uint)MaterialFlags.x & 2u) != 0 ? input.BlendAlpha : 1.0f;
    const uint hornbeamResolution = max((uint)MaterialFlags.y,512u);
    const bool hornbeamHD = surfaceMapHD;
    const bool bakedMaterial = Finish.x < -0.5f && Finish.w < -1.0f && !hornbeamHD && !hornbeamMaterial;
    const float maxMip = hornbeamHD ? (float)firstbithigh(hornbeamResolution) : 0.0f;
    const float lod = clamp(log2(max(length(uvDx),length(uvDy))*hornbeamResolution*(terrainSurface?.5:1.0) + 0.00001f),0.0f,maxMip);
    const uint mip = hornbeamHD ? (uint)floor(lod) : 0u;
    const float mipBlend = hornbeamHD ? frac(lod) : 0.0f;
    const uint mapSize = hornbeamHD ? hornbeamResolution >> mip : 512u;
    const uint mipOffset = hornbeamHD ? HornbeamMipOffset(hornbeamResolution,mip) : 0u;
    const uint mapStride = hornbeamHD ? (hornbeamResolution == 1024u ? 5592448u :
        ((16u*(hornbeamResolution*hornbeamResolution-1u)/3u+19u)&~15u)) : 1048576u;
    const uint offset = SurfaceMapControls.w > 0 ? 0u : Finish.x < -0.5f
        ? (uint)(-Finish.x) * 4096u + (uint)MaterialFlags.w
        : 0u;
    float3 packedPbr = float3(1.0f, Material.x, Material.y);
    float turnover = terrainSurface ? saturate(input.BlendAlpha) : 0;
    [branch] if(terrainSurface && turnover>.001 && turnover<.999)
        turnover=smoothstep(.06,.94,turnover+(CloudNoise(input.WorldPos.xz*19.0)-.5)*.22);
    float3 textureColor = 1.0f;
    float textureAlpha = 1.0f;
    if (editorSurfaceMap && !terrainSurface && Foliage.x>0.0f) {
        const uint nextMip = min(mip + 1u, (uint)firstbithigh(hornbeamResolution));
        const uint firstSize = hornbeamHD ? max(1u,hornbeamResolution >> mip) : mapSize;
        const uint nextSize = hornbeamHD ? max(1u,hornbeamResolution >> nextMip) : firstSize;
        const uint firstOffset = offset + (hornbeamHD ? mipOffset : 0u);
        const uint nextOffset = offset + (hornbeamHD ? HornbeamMipOffset(hornbeamResolution,nextMip) : 0u);
        textureAlpha = hornbeamHD
            ? lerp(SampleMaterialAlpha(materialUV,firstSize,firstOffset,SurfaceMapControls.w>0),
                   SampleMaterialAlpha(materialUV,nextSize,nextOffset,SurfaceMapControls.w>0),mipBlend)
            : SampleMaterialAlpha(materialUV,mapSize,offset,SurfaceMapControls.w>0);
        if (Color.a >= 1.0f && Foliage.x > 0.0f) {
            const float transition = max(fwidth(textureAlpha), 1.0f / 255.0f);
            surfaceCoverage *= saturate((textureAlpha - Foliage.x) / transition + 0.5f);
        }
    }
    if (Finish.x > 0.5f) {
        textureColor = FilterMaterialMap((uint)Finish.x,materialUV,uvDx,uvDy);
        baseColor *= textureColor;
    }
    if (Finish.x < -0.5f) {
        if (Finish.w < 0.0f && (hornbeamMaterial || Finish.w > -1.0f)) {
            const float alphaCutoff = hornbeamMaterial ? Foliage.x : -Finish.w;
            if (alphaCutoff > 0.0f) {
                // The source Unreal materials put their opacity mask in Mask.R.
                const uint coverageOffset = hornbeamMaterial ? offset + 2u * mapStride : offset;
                const float coverage = hornbeamHD
                    ? SampleHornbeamMaterial(materialUV,hornbeamResolution,coverageOffset,mip,mipBlend,false).r
                    : hornbeamMaterial ? SampleMaterial(materialUV,512u,coverageOffset,false).r
                    : SampleCoverage(materialUV,mapSize,coverageOffset+mipOffset);
                float transition = max(fwidth(coverage), 1.0f / 255.0f);
                surfaceCoverage *= saturate((coverage - alphaCutoff) / transition + 0.5f);
            }
        }
        float3 photoColor;
        if (terrainSurface && hornbeamHD) {
            float2 p = input.WorldPos.xz;
            photoColor=SampleFieldMap(materialUV,turnover,hornbeamResolution,offset,mip,mipBlend,true)*(.92+.14*CloudNoise(p*.19+8.0));
        } else
            photoColor = hornbeamHD ? SampleHornbeamMaterial(materialUV,hornbeamResolution,offset,mip,mipBlend,true)
                                    : SampleMaterial(materialUV,mapSize,offset+mipOffset);
        baseColor *= photoColor;
        if (bakedMaterial) packedPbr = SampleMaterial(materialUV,512u,offset+2097152u,false);
        else if (Foliage.z > 0 || Foliage.w > 0 || (((uint)MaterialFlags.x & 4u) != 0) || editorSurfaceMap) {
            float3 rgb = terrainSurface ? SampleFieldMap(materialUV,turnover,hornbeamResolution,offset+2u*mapStride,mip,mipBlend,false) : hornbeamHD
                ? SampleHornbeamMaterial(materialUV,hornbeamResolution,offset+2u*mapStride,mip,mipBlend,false)
                : SampleMaterial(materialUV,mapSize,offset+2u*mapStride+mipOffset,false);
            float4 mask = float4(rgb, 1.0f);
            if (Foliage.z > 0) packedPbr.g = mask[(uint)Foliage.z - 1u];
            if (Foliage.w > 0) packedPbr.r = mask[(uint)Foliage.w - 1u];
            if (((uint)MaterialFlags.x & 4u) != 0) packedPbr.b = mask.b;
        }
    }
    float roughness = clamp(packedPbr.g, 0.06f, 1.0f);
    // Preserve the dry-bark material roughness at a neutral mask value.
    if ((hornbeamMaterial || editorSurfaceMap) && Foliage.z > 0)
        roughness = terrainSurface ? clamp(roughness,SurfaceMapControls.z,1.0f) : clamp(Material.x + (roughness - 0.5f) * SurfaceMapControls.y, SurfaceMapControls.z, 1.0f);
    float metallic = saturate(packedPbr.b);
    float rust = 0.0f;
    if (Corrosion.x > 0.0f) {
        float grain = CloudNoise(materialUV * 280.0f + 13.0f);
        float patches = CloudNoise(materialUV * 21.0f) * 0.73f
                      + CloudNoise(materialUV * 83.0f + 3.0f) * 0.20f + grain * 0.07f;
        float threshold = lerp(1.07f, -0.07f, Corrosion.x);
        rust = smoothstep(threshold - 0.045f, threshold + 0.045f, patches);
        baseColor = lerp(baseColor, lerp(float3(0.055,0.012,0.005),float3(0.29,0.080,0.018),grain),rust);
        roughness = lerp(roughness,lerp(0.76f,0.96f,grain),rust);
        metallic *= 1.0f-rust;
    }
    float3 n = normalize(input.Normal);
    const float3 originalVertexNormal=n;
    if (!terrainSurface && ((uint)MaterialFlags.x & 16u) && input.Normal.y > 0.35f) {
        // Band-limit the granular height signal independently at each physical scale.
        float2 p = input.WorldPos.xz;
        float pixel = max(length(worldDx.xz), length(worldDy.xz));
        float2 warp = float2(CloudNoise(p*3.1), CloudNoise(p*3.1+17.0));
        float2 q = p + 0.058 * warp;
        float broad = CloudNoise(q*6.5);
        float grains = CloudNoise(q*38.0);
        float grit = CloudNoise(q*145.0);
        float midFade = 1.0-smoothstep(.008,.032,pixel);
        float fineFade = 1.0-smoothstep(.002,.010,pixel);
        float3 dpdx = worldDx, dpdy = worldDy;
        float3 rx = cross(dpdy,n), ry = cross(n,dpdx);
        float det = dot(dpdx,rx);
        // Explicit finite differences with the already computed position
        // gradients. No ddx/ddy in the normal.y-dependent branch.
        float bump=.013*broad+.0035*grains*midFade+.00085*grit*fineFade;
        float2 px=p+worldDx.xz,py=p+worldDy.xz;
        float2 qx=px+.058*float2(CloudNoise(px*3.1),CloudNoise(px*3.1+17.0));
        float2 qy=py+.058*float2(CloudNoise(py*3.1),CloudNoise(py*3.1+17.0));
        float bx=.013*CloudNoise(qx*6.5)+.0035*CloudNoise(qx*38)*midFade+.00085*CloudNoise(qx*145)*fineFade;
        float by=.013*CloudNoise(qy*6.5)+.0035*CloudNoise(qy*38)*midFade+.00085*CloudNoise(qy*145)*fineFade;
        float3 gradient = (rx*(bx-bump)+ry*(by-bump)) * sign(det) / max(abs(det),1e-8);
        n = normalize(n - gradient * midFade * .58);
        baseColor *= .84 + .28*broad + .33*(grains-.5)*midFade + .32*(grit-.5)*fineFade;
    }
    const float side = (((uint)MaterialFlags.x & 1u) != 0 && !frontFace) ? -1.0f : 1.0f;
    // Hollow vehicle shells (bit 32) are drawn two-sided so their thin panel
    // gaps do not reveal the sky.  Shade the inside as a dark, rough substrate.
    if (!frontFace && (((uint)MaterialFlags.x & 33u) == 33u) && Foliage.y <= 0.0f) {
        baseColor *= 0.045f;
        roughness = 1.0f;
        metallic = 0.0f;
    }
    const float3 geometricNormal = side * originalVertexNormal;
    float3 faceCross = cross(worldDx,worldDy);
    float3 faceNormal = dot(faceCross,faceCross)>1e-16f ? normalize(faceCross) : n;
    if(dot(faceNormal,geometricNormal)<0) faceNormal=-faceNormal;
    float puddleReflection = 0.0f;
    // Ground of the sunset reference: shaded by SzRefGround further below.
    const bool sunsetGround = SzSunsetActive() && SurfaceControls.x > 0.5f;
    // Condition the UV Jacobian before testing it: zooming in reduces both
    // derivatives, but must not disable a valid normal map.
    float uvScale = max(max(length(uvDx), length(uvDy)), 1e-20f);
    float2 du = uvDx / uvScale, dv = uvDy / uvScale;
    float tangentDeterminant = du.x * dv.y - du.y * dv.x;
    // Atlas normals only exist for sections that sample a textured albedo
    // layer; untextured paint keeps its smooth clear-coat reflection.
    const bool atlasNormal = Corrosion.z > 0.0f && Finish.x > 0.5f;
    if ((Finish.w > 0.5f || Finish.x < -0.5f || atlasNormal) && abs(tangentDeterminant) > 1e-7f) {
        bool haveMapped = true;
        float3 mapped;
        if (Finish.w > 0.5f || Finish.x < -0.5f) {
            uint normalOffset = 1048576u + ((uint)Finish.w - 1u) * 262144u;
            mapped = terrainSurface ? SampleFieldMap(materialUV,turnover,hornbeamResolution,offset+mapStride,mip,mipBlend,false)*2.0-1.0 : Finish.x < -0.5f
                ? (hornbeamHD ? SampleHornbeamMaterial(materialUV,hornbeamResolution,offset+mapStride,mip,mipBlend,false)
                              : SampleMaterial(materialUV,mapSize,offset+mapStride+mipOffset,false)) * 2.0f - 1.0f
                : SampleMaterial(materialUV, 256u, normalOffset, false) * 2.0f - 1.0f;
        } else {
            mapped = SampleAtlasNormal((uint)Finish.x, materialUV, uvDx, uvDy, haveMapped);
        }
        float signDeterminant = sign(tangentDeterminant);
        float worldScale = max(max(length(worldDx), length(worldDy)), 1e-20f);
        float3 dx = worldDx / worldScale, dy = worldDy / worldScale;
        float3 tangent = (dx * dv.y - dy * du.y) * signDeterminant;
        float3 bitangent = (dy * du.x - dx * dv.x) * signDeterminant;
        tangent -= n * dot(n, tangent);
        float handedness = sign(dot(cross(n, tangent), bitangent));
        bitangent = cross(n, tangent) * handedness;
        if (haveMapped && dot(tangent, tangent) > 1e-12f && dot(bitangent, bitangent) > 1e-12f) {
            float strength = (Finish.w > 0.5f || Finish.x < -0.5f)
                ? lerp(0.55f, kPaintNormalMap, saturate(Finish.y))
                : 0.55f;
            strength *= 1.0f - smoothstep(0.5f, 3.0f, texelFootprint);
            if (hornbeamMaterial || editorSurfaceMap) {
                float normalZ = sqrt(saturate(1.0f - dot(mapped.xy, mapped.xy)));
                float normalStrength = SurfaceMapControls.x;
                n = normalize(n * normalZ + normalStrength * (normalize(tangent) * mapped.x - normalize(bitangent) * mapped.y));
            } else {
                n = normalize(n + strength * (normalize(tangent) * mapped.x - normalize(bitangent) * mapped.y));
            }
        }
    }
    n *= side;
    float3 coatNormal = geometricNormal;
    if (editorSurfaceMap && AnisotropyControls.y > 0) {
        float3 tangentRaw = worldDx * uvDy.y - worldDy * uvDx.y;
        float3 tangent = tangentRaw - geometricNormal * dot(tangentRaw,geometricNormal);
        if (dot(tangent,tangent)>1e-12) {
            tangent = normalize(tangent);
            float3 bitangent = normalize(cross(geometricNormal,tangent)) * sign(tangentDeterminant);
            uint extraFlags = (uint)AnisotropyControls.y;
            if ((extraFlags & 1u) != 0) {
                float3 m = SampleHornbeamMaterial(materialUV,hornbeamResolution,offset+3u*mapStride,mip,mipBlend,false)*2-1;
                coatNormal = normalize(geometricNormal * max(m.z,.001) + DetailControls.w*(tangent*m.x-bitangent*m.y));
            }
            if ((extraFlags & 2u) != 0) {
                float3 m = SampleHornbeamMaterial(materialUV*DetailControls.x,hornbeamResolution,offset+4u*mapStride,mip,mipBlend,false)*2-1;
                n = normalize(n * max(m.z,.001) + DetailControls.z*(tangent*m.x-bitangent*m.y));
            }
            if ((extraFlags & 4u) != 0) {
                float3 detail = SampleHornbeamMaterial(materialUV*DetailControls.x,hornbeamResolution,offset+5u*mapStride,mip,mipBlend,true);
                baseColor *= lerp(1.0f.xxx,detail / 0.21586, saturate(DetailControls.y));
            }
        }
    }
    // Object-space, band-limited orange peel: millimetre-scale varnish
    // waves, not a screen-locked noise texture. Apply to coat only.
    if(automotive && Finish.y>0.0f){
        float footprint=max(length(objectDx),length(objectDy));
        float3 q=input.ObjectPosition;
        const float3 a=normalize(float3(.71f,.49f,.31f));
        const float3 b=normalize(float3(-.29f,.83f,.48f));
        const float3 c=normalize(float3(.37f,-.21f,.90f));
        float3 micro=.012f*a*cos(dot(q,a)*1800.0f)*(1-smoothstep(.00045f,.0015f,footprint))
                   +.009f*b*cos(dot(q,b)*2900.0f)*(1-smoothstep(.0003f,.0010f,footprint))
                   +.005f*c*cos(dot(q,c)*4100.0f)*(1-smoothstep(.0002f,.00065f,footprint));
        micro=mul(micro,(float3x3)NormalMatrix);
        coatNormal=normalize(coatNormal+micro-coatNormal*dot(micro,coatNormal));
    }
    packedPbr.r *= saturate(PbrControls.y);
    // Filter the final shading normal after procedural surface perturbations.
    const float asphaltScale=max(SurfaceControls.z,0.01f)*.42f;
    float2 asphaltUV=input.WorldPos.xz*asphaltScale;
    const float2 asphaltDx=worldDx.xz*asphaltScale,asphaltDy=worldDy.xz*asphaltScale;
    float footprint=max(length(asphaltDx),length(asphaltDy));
    if (SurfaceControls.x < -1.5f) {
        float2 wall = float2(input.WorldPos.x, input.WorldPos.y);
        float staining = CloudNoise(wall * float2(4.1f, 1.3f)) * 0.65f + CloudNoise(wall * 19.0f) * 0.35f;
        baseColor *= lerp(0.62f, 1.65f, staining);
    } else if (SurfaceControls.x < -0.5f) {
        float2 ground = input.WorldPos.xz;
        float worldFootprint = max(length(worldDx.xz), length(worldDy.xz));
        float chips = 0.5f
            + 0.50f * (CloudNoise(ground * 88.0f) - 0.5f) * (1.0f - smoothstep(0.35f, 0.9f, worldFootprint * 88.0f))
            + 0.32f * (CloudNoise(ground * 29.0f) - 0.5f) * (1.0f - smoothstep(0.35f, 0.9f, worldFootprint * 29.0f))
            + 0.18f * (CloudNoise(ground * 4.8f) - 0.5f);
        float fade = 1.0f - smoothstep(0.003f, 0.035f, footprint);
        baseColor = lerp(float3(0.61f,0.62f,0.63f), float3(0.075f,0.072f,0.068f),
            lerp(0.26f, smoothstep(0.45f,0.66f,chips), fade));
    }
    if (SurfaceControls.x > 0.5f) {
        float wetness = saturate(SurfaceControls.y);
        float broad = CloudNoise(asphaltUV * 3.4f);
        const bool referenceLot = MaterialAtlas.w != 0;
        float unresolved=smoothstep(0.12f,1.5f,footprint);
        float puddleShape = CloudNoise(input.WorldPos.xz * 0.54f + 3.0f) * 0.72f + broad * 0.28f;
        
        float2 foreground = (input.WorldPos.xz - float2(0.25f, -0.55f)) / float2(1.0f, 1.35f);
        float localPool = 1.0f - smoothstep(0.58f, 1.0f, length(foreground) + 0.25f *
            CloudNoise(input.WorldPos.xz * 4.3f));
        const float carSky = WaterSkyVisibility(input.WorldPos, float3(0,1,0));
        localPool *= lerp(0.10f, 1.0f, carSky);
        float damp = wetness * max(referenceLot ? localPool : 0, smoothstep(0.59f, 0.77f, puddleShape + 0.095f * (CloudNoise(input.WorldPos.xz * 17.0f) - 0.5f) * (1.0f-smoothstep(.25f,1.0f,max(length(worldDx.xz),length(worldDy.xz))*17.0f))));
        {
            float aggregate = SampleMaterial(asphaltUV, 256u, 786432u, false).r;
            float exposed = (aggregate - 0.5f) * (1 - smoothstep(0.006f,0.035f,footprint));
            puddleReflection = lerp(smoothstep(0.32f,0.74f,damp-exposed*0.48f),0.12f*wetness,unresolved);
            damp=lerp(damp,0.22f*wetness,unresolved);
        }
        float fine = 1.0f - smoothstep(0.004f, 0.045f, footprint);
        const bool customAsphalt = editorSurfaceMap;
        float3 dryAlbedo = customAsphalt ? 1.0f.xxx : SampleMaterial(asphaltUV, 256u, 262144u);
        float3 wetAlbedo = customAsphalt ? 0.72f.xxx : SampleMaterial(asphaltUV, 256u, 0u);
        float3 albedo = customAsphalt ? lerp(1.0f.xxx, 0.62f.xxx, damp) :
            lerp(0.085f.xxx, lerp(dryAlbedo, wetAlbedo, damp), fine);
        if (!customAsphalt && Emission.w > 0) {
            float2 dx=asphaltDx,dy=asphaltDy;
            float2 major = dot(dx,dx) > dot(dy,dy) ? dx : dy;
            float minor = min(length(dx),length(dy));
            float lod = clamp(log2(max(1.0f,2048.0f*max(minor,length(major)*0.25f))),0,11);
            uint level = (uint)lod, next = min(level+1u,11u);
            uint start = (uint)Emission.w;
            float3 filtered = 0;
            [unroll] for(int tap=0;tap<4;++tap) {
                float2 uv = asphaltUV + major*((tap+0.5f)*0.25f-0.5f);
                filtered += lerp(AsphaltMip(uv,level,start),AsphaltMip(uv,next,start),frac(lod));
            }
            albedo = filtered*0.25f*lerp(1.0f,0.24f,damp);
        }
        const float asphaltVariation = customAsphalt
            ? lerp(0.84f, 1.16f, broad) : lerp(0.58f, 1.48f, broad);
        baseColor = albedo * baseColor * (customAsphalt ? 1.0f : 7.0f) * asphaltVariation;
        if (referenceLot && !customAsphalt) {
            float2 paving = input.WorldPos.xz;
            float warp = CloudNoise(paving * 2.3f) * 0.14f + CloudNoise(paving * 8.0f) * 0.035f;
            float seamX = abs(frac(dot(paving, float2(0.48f, 0.26f)) + warp) - 0.5f);
            float seamZ = abs(frac(dot(paving, float2(-0.16f, 0.73f)) - warp + 0.26f) - 0.5f);
            float seam = min(seamX, seamZ);
            float seamFilter = min(0.025f, footprint * 0.6f);
            float crack = (1.0f - smoothstep(max(0, 0.003f - seamFilter), 0.019f + seamFilter, seam)) *
                smoothstep(0.32f, 0.59f, CloudNoise(paving * 1.2f + 10.0f)) * (1.0f - damp);
            baseColor *= 1.0f - 0.82f * crack * (1.0f - smoothstep(0.015f,0.09f,footprint));
        }
        float mappedRoughness = customAsphalt ? roughness : SampleMaterial(asphaltUV, 256u, 786432u, false).r;
        float dryRoughness = customAsphalt ? roughness : clamp(roughness + (mappedRoughness - 0.5f) * 0.42f * fine, 0.58f, 1.0f);
        roughness = lerp(lerp(dryRoughness, 0.25f, damp),0.065f,puddleReflection);
        // A water film fills micro cavities; retain aggregate normals on the dry islands.
        n=normalize(lerp(n,faceNormal,puddleReflection*.82f));
        if (!customAsphalt) {
            float3 mappedNormal = SampleMaterial(asphaltUV, 256u, 524288u, false) * 2.0f - 1.0f;
            n = normalize(n + float3(mappedNormal.x, 0, mappedNormal.y) * (0.42f * fine * saturate(n.y) * (1.0f - puddleReflection)));
        }
    }
    float3 v = normalize(CameraPosition.xyz - input.WorldPos * CameraPosition.w);
    roughness = FilterSurfaceRoughness(roughness,ddx(n),ddy(n));
    float3 reflected = reflect(-v,n);
    float3 reflectedDx = ddx(reflected), reflectedDy = ddy(reflected);
    float specVariance = min(0.12f,0.12f*(dot(reflectedDx,reflectedDx)+dot(reflectedDy,reflectedDy)));
    roughness = max(0.035f,sqrt(saturate(roughness*roughness+specVariance)));
    float3 l = SkySun.xyz;
    float nDotV = saturate(dot(n, v));
    float nDotL = saturate(dot(n, l));
    float dielectric = lerp(0.16f * PbrControls.x * PbrControls.x,0.025f,saturate(Foliage.y*3.0f));
    float3 f0 = lerp(dielectric.xxx, baseColor, metallic);
    // Filament surface_material.fs f0ClearCoatToSurface, IOR 1.5 interface.
    float3 coatedF0=saturate(f0*(f0*(.941892-.263008*f0)+.346479)-.0285998);
    f0=lerp(f0,coatedF0,saturate(Finish.y));
    bool thinLeaf = Foliage.y > 0 && (((uint)MaterialFlags.x & 1u) != 0);
    float geometricNoL = dot(faceNormal,l);
    float3 receiverNormal = thinLeaf && geometricNoL<0.0f ? -faceNormal : faceNormal;
    float shadow = SampleShadow(input.WorldPos,receiverNormal,thinLeaf?abs(geometricNoL):saturate(geometricNoL));
#if USE_INLINE_DXR
    // CSM owns the long-distance sun visibility. DXR adds only short contact
    // occlusion and never multiplies two full-strength sun shadow solutions.
    if (AtmosphereControls.w>0.5f && ShadowCameraPosition.w>0.5f && MaterialAtlas.y && !thinLeaf && nDotL>0 && shadow>0.01f && dot(faceNormal,l)>.12f) {
        uint blocker; float distance;
        if (TraceOpaque(input.WorldPos+faceNormal*.015f+l*.004f,l,0.60f,blocker,distance)) {
            float contact = smoothstep(0.025f,0.065f,distance) * (1.0f-smoothstep(0.12f,0.60f,distance)) * smoothstep(.12f,.35f,dot(faceNormal,l));
            shadow = min(shadow, 1.0f-contact);
        }
    }
#endif
    // Linear RGB incident radiance of the directional source. Only direct
    // illumination and real bounced solar light use its authored chroma.
    float3 radiance = SrgbToLinear(saturate(SkyColor.rgb)) * max(SkyColor.a,0.0f);
    // Independent daylight illuminant: no RGB multiplication of sky LUTs,
    // diffuse IBL, reflections or aerial in-scattering by the light picker.
    const float3 environmentRadiance=max(SkyColor.a,0.0f).xxx;
    float altitudeKm = Material.z + input.WorldPos.y * 0.001f;
    const bool studio = EnvironmentControls.w > 0.5f;
    const bool physicalAtmosphere=AtmosphereControls.x>0.5f;
    float3 sunlight = studio ? 1.0f.xxx : physicalAtmosphere ?
        SzAtmoSunT(SZ_R+altitudeKm,l.y) : SunTransmittance(ObserverInAtmosphere(altitudeKm), l);
    // Keep golden-hour low-elevation sunbeams rich and luminous instead of crushing
    // blue/green channels at grazing horizon angles.
    if (!physicalAtmosphere && Corrosion.y > 0.5f && EnvironmentControls.w < 0.0f)
        sunlight = max(sunlight, float3(0.32f, 0.26f, 0.20f) * saturate(l.y * 6.0f + 0.45f));
    const float cloudSunVisibility = SzSunsetActive() ? SzAtmoCloudTransmission(l) : 1.0f;
    float3 directLight = radiance * sunlight * shadow * cloudSunVisibility;
    const float coatStrength = saturate(Finish.y) * (1.0f - saturate(rust));
    float coatRoughness = FilterSurfaceRoughness(clamp(Finish.z, 0.042f, 1.0f), ddx(coatNormal), ddy(coatNormal), kCoatVarianceCap);
    float3 coatRay = reflect(-v,coatNormal);
    float3 coatRayDx = ddx(coatRay), coatRayDy = ddy(coatRay);
    // Use normal variance for varnish filtering, not view-ray curvature
    // across a large close-up triangle. The latter erased narrow highlights.
    const float3 coatNormalDx=ddx(coatNormal),coatNormalDy=ddy(coatNormal);
    float coatVariance=automotive?min(.008f,.025f*(dot(coatNormalDx,coatNormalDx)+dot(coatNormalDy,coatNormalDy)))
        :min(0.035f,0.06f*(dot(coatRayDx,coatRayDx)+dot(coatRayDy,coatRayDy)));
    coatRoughness = sqrt(saturate(coatRoughness*coatRoughness+coatVariance));
    float3 direct = LayeredDirectLight(n,coatNormal,v,l,baseColor*(1.0f-metallic),f0,roughness,coatRoughness,coatStrength,SkySun.w) * directLight;
    const uint4 lightGrid=SceneLights.Load4(0); // total, columns, rows, tile size
    const uint4 lightOffsets=SceneLights.Load4(16); // viewport origin, tile headers, indices
    const uint2 localPixel=uint2(max(input.Position.xy-float2(lightOffsets.xy),0.0f));
    const uint2 tile=min(localPixel/lightGrid.w,lightGrid.yz-1u);
    const uint2 lightList=SceneLights.Load2(lightOffsets.z+8u*(tile.y*lightGrid.y+tile.x));
    const bool fullScan=lightList.y==0xffffffffu;
    const uint listCount=fullScan?lightGrid.x:lightList.y;
    [loop] for(uint listIndex=0;listIndex<listCount;listIndex++) {
        const uint k=fullScan?listIndex:SceneLights.Load(lightOffsets.w+4u*(lightList.x+listIndex));
        const uint lightAddress=32u+64u*k;
        const float4 lightPosition=asfloat(SceneLights.Load4(lightAddress));
        const float4 lightColor=asfloat(SceneLights.Load4(lightAddress+16u));
        const float4 lightDirection=asfloat(SceneLights.Load4(lightAddress+32u));
        const float4 lightSpot=asfloat(SceneLights.Load4(lightAddress+48u));
        float3 offset=lightPosition.xyz-input.WorldPos;
        float d2=max(dot(offset,offset),0.001f);
        float attenuation=lightPosition.w/max(d2,0.04f);
        const float range = lightColor.w;
        if (range > 0.0f) {
            float factor=d2/(range*range);
            float smoothFactor=saturate(1-factor*factor);
            attenuation*=smoothFactor*smoothFactor;
        }
        float3 toLight=offset*rsqrt(d2);
        if (lightDirection.w>0) {
            float angular=saturate((dot(-toLight,lightDirection.xyz)-lightSpot.y)/
                max(lightSpot.x-lightSpot.y,.0001));
            attenuation*=angular*angular;
        }
        if(attenuation <= 0 || (!thinLeaf && dot(n,toLight)<=0)) continue;
#if USE_INLINE_DXR
        uint blocker; float distance;
        if(ShadowCameraPosition.w>0.5f && MaterialAtlas.y && TraceOpaque(TraceOrigin(input.WorldPos,faceNormal,toLight),toLight,max(0.003f,sqrt(d2)-0.006f),blocker,distance)) continue;
#endif
        float3 pointRadiance = SrgbToLinear(lightColor.rgb)*attenuation;
        direct += LayeredDirectLight(n,coatNormal,v,toLight,baseColor*(1-metallic),f0,roughness,coatRoughness,coatStrength,0.005f)*pointRadiance;
        if (thinLeaf) direct += Foliage.y * baseColor * pointRadiance * LeafScattering(n,v,toLight) * CoatLightTransmission(v,toLight,coatStrength);
    }
    if (HeadlightLeft.w > 0.0f) {
        float3 diffuse = baseColor * (1.0f - metallic);
        direct += HeadlightRadiance(HeadlightLeft, input.WorldPos, n, coatNormal, v, diffuse, f0, roughness, coatRoughness, coatStrength);
        direct += HeadlightRadiance(HeadlightRight, input.WorldPos, n, coatNormal, v, diffuse, f0, roughness, coatRoughness, coatStrength);
    }

    // Analytic sky and ground fill for the demo's untextured materials.
    float3 sky = float3(0.30f, 0.40f, 0.57f);
    const bool softParkingLight = Corrosion.y > 0.5f;
    float3 diffuseFill = GetSkySHDiffuse(n.xzy) * baseColor * (1.0f - metallic);
    // Direct specular already accounts for the solar disk.
    const float3 skyScale = saturate(environmentRadiance) * TwilightWeight(l.y);
    const uint panorama = (uint)ShadowCameraForward.w;
    const float3 reflection = FilamentReflectedVector(n,v,roughness);
    // (the sunset ground evaluates its own reflection: skip the duplicate lookup)
    float3 reflectedSky = sunsetGround ? 0.0f.xxx : physicalAtmosphere ? SzSurfaceSpec(reflection,roughness)*environmentRadiance*EnvironmentControls.y :
        panorama ? DaylightEnvironment(reflection, roughness, panorama)
        : SkyRadiance(reflection, l, environmentRadiance, 0, roughness, altitudeKm, Material.w, RenderOptions,
            max(length(reflectedDx),length(reflectedDy)));
    if (!physicalAtmosphere && panorama && softParkingLight && EnvironmentControls.w < 0.0f && (Finish.y > 0 || metallic > 0.5f))
        reflectedSky = ParkingReflection(input.WorldPos, reflection, roughness, panorama, l, radiance, reflectedSky);
    float3 localReflection = 0;
    float localWeight = 0;
#if USE_INLINE_DXR
    // Packed instance ID contains only albedo, not reflected radiance.
    // Never use that approximation for automotive paint.
    if (!automotive && MaterialAtlas.y && (Finish.y>0.1f || metallic>0.5f || puddleReflection>0.1f)) {
        float3 tangent=normalize(cross(reflection,abs(reflection.y)<0.9f ? float3(0,1,0) : float3(1,0,0)));
        float3 bitangent=cross(reflection,tangent);
        float cone=Finish.y>0.1f ? Finish.z*Finish.z : roughness*roughness;
        cone=clamp(max(cone,sqrt(specVariance)),0.012f,0.22f);
        int taps=RenderOptions.y<0.5f ? 1 : RenderOptions.y<1.5f ? 4 : 8;
        float3 fill=physicalAtmosphere ? SzAtmoDiffuse(n)*environmentRadiance*EnvironmentControls.y :
            panorama ? DaylightIrradiance(n,panorama,Corrosion.y>0.5f) : sky*skyScale;
        [loop] for(int tap=0;tap<taps;tap++) {
            float angle=tap*2.399963f;
            float radius=taps==1 ? 0 : cone*sqrt((tap+0.5f)/taps);
            float3 ray=normalize(reflection+radius*(tangent*cos(angle)+bitangent*sin(angle)));
            uint packed; float distance;
            if(dot(ray,faceNormal)<=0 || !TraceOpaque(TraceOrigin(input.WorldPos,faceNormal,ray),ray,60,packed,distance)) continue;
            float weight=(1-smoothstep(20,60,distance))*smoothstep(0.008f,0.06f,distance);
            localReflection+=weight*SrgbToLinear(float3(packed&255,(packed>>8)&255,packed>>16)/255.0f);
            localWeight+=weight;
        }
        localReflection*=fill*0.75f/max(localWeight,0.001f);
        localWeight=(localWeight/taps)*(1-smoothstep(0.1f,0.65f,roughness))*0.80f;
        reflectedSky=lerp(reflectedSky,localReflection,localWeight);
    }
#endif
    float3 skyTint = lerp(float3(0.30,0.40,0.57),float3(0.43,0.26,0.105),1-smoothstep(0.06,0.45,l.y));
    skyTint *= skyScale;
    diffuseFill *= skyTint / sky;
    // Rough surfaces have weaker grazing reflections than polished surfaces.
    float3 grazing = max((1.0f - roughness).xxx, f0);
    float3 environmentFresnel = lerp(f0, grazing, pow(1.0f - nDotV, 5.0f));
    // The preintegrated GGX response defines the remaining diffuse energy in
    // both the atmosphere and the HDR environment, rather than a separate
    // grazing heuristic that could crush rough diffuse surfaces.
    if(physicalAtmosphere||panorama)
        environmentFresnel=saturate(FilamentEnvironmentWeight(f0,roughness,nDotV));
    diffuseFill *= 1.0f - environmentFresnel;
    float3 specularFill = lerp(reflectedSky,skyTint,roughness*roughness) * environmentFresnel;
    if (physicalAtmosphere) {
        diffuseFill=baseColor*(1.0f-metallic)*(1.0f-environmentFresnel)
            *SzAtmoDiffuse(n)*environmentRadiance*EnvironmentControls.y;
        if(automotive && SzSunsetActive()) {
            // The low sun leaves the camera-facing doors in shade. Keep the
            // roof's sky illumination while warming and dimming vertical paint.
            float sideShade=1.0f-smoothstep(.15f,.55f,n.y);
            diffuseFill*=lerp(1.0f.xxx,float3(.90f,.82f,.72f),sideShade);
        }
        specularFill=reflectedSky*FilamentEnvironmentWeight(f0,roughness,nDotV);
    } else if (panorama) {
        diffuseFill = baseColor * (1.0f - metallic) * (1.0f - environmentFresnel)
            * DaylightIrradiance(n, panorama, Corrosion.y>0.5f) * kSkyDiffuseScale;
        // Split-sum environment BRDF approximation for GGX (Lazarov).
        float4 fit = roughness * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04);
        float visibility = min(fit.x * fit.x, exp2(-9.28f * nDotV)) * fit.x + fit.y;
        float2 brdf = float2(-1.04, 1.04) * visibility + fit.zw;
        specularFill = reflectedSky * FilamentEnvironmentWeight(f0, roughness, nDotV);

        if (SurfaceControls.x > 0.5f) {
            float underCar = lerp(kUnderCarSkyMin, 1.0f, WaterSkyVisibility(input.WorldPos, float3(0,1,0)));
            diffuseFill  *= underCar;
            specularFill *= underCar;
        }
    }
    // The old hand-tuned parking fill is retained only for the legacy A/B mode.
    if (!physicalAtmosphere && softParkingLight && EnvironmentControls.w < 0.0f) {
        float skyExposure = saturate(n.y * 0.5f + 0.5f);
        float3 skylight = lerp(float3(.12,.099,.086),float3(.34,.35,.38),skyExposure);
        if (Corrosion.y > 0.5f) {
            // Warm sunset fill: bounce off the asphalt plus a soft sky lift. This
            // ambient reaches every material in the showcase, so it decides how
            // readable shadowed panels, vegetation and the tyres stay.
            skylight = lerp(float3(.24,.19,.15), float3(.52,.46,.39), skyExposure);
        }
        diffuseFill = lerp(diffuseFill, baseColor*(1-metallic)*skylight, .36f);
    }
    float lensPhase = input.ObjectPosition.x * 490.0f + 0.8f*sin(input.ObjectPosition.y*180.0f);
    float lensDetail = (0.5f + 0.5f * cos(lensPhase)) * (1.0f - saturate(fwidth(lensPhase) * 0.7f));
    float3 emission = Emission.rgb * (.0001f * max(PbrControls.z,0)) * lerp(1.0f, 0.38f + lensDetail * 0.76f, SurfaceControls.w)
        * lerp(0.30f.xxx, 1.0f.xxx, sqrt(saturate(textureColor)));
    if (SurfaceControls.w > 0) {
        // Concentrate reflector emission around the optical axis, retaining fluted lens detail.
        float alignment = pow(saturate(dot(n,v)),12);
        emission *= 0.86f + 1.25f * alignment;
    }
    const float backLight = saturate(-dot(geometricNormal, l));
    const float throughLeaf = pow(saturate(dot(-v, l)), 2.0f);
    float transmission = backLight * (0.25f + 0.75f * throughLeaf);
    if (thinLeaf) {
        // Unreal ShadingModels.ush, TwoSidedBxDF directional transmission.
        transmission = LeafScattering(n,v,l);
    }
    float3 transmitted = Foliage.y * baseColor * directLight * transmission;
    if (thinLeaf) {
        float3 oppositeSky = physicalAtmosphere ? SzAtmoDiffuse(-n)*environmentRadiance*EnvironmentControls.y :
            panorama ? DaylightIrradiance(-n, panorama, Corrosion.y>0.5f) * kSkyDiffuseScale
                                      : max(GetSkySHDiffuse(-n.xzy), 0.0f) * skyScale;
        transmitted += Foliage.y * baseColor * packedPbr.r * oppositeSky;
    }
    if (!physicalAtmosphere && ((uint)MaterialFlags.x & 16u) != 0) diffuseFill = max(diffuseFill, baseColor * float3(.25,.27,.30));
    float3 giProbeContribution=0.0f, giDiffuseResponse=0.0f;
    bool giReplaceable=DDGIControls.z==1.0f && DDGIControls.x>0 && !thinLeaf && !(automotive&&coatStrength>0);
    if(DDGIControls.z==1.0f && DDGIControls.x>0){
        float3 diffuseBRDF=baseColor*(1-metallic)*(1-environmentFresnel);
        // Blend radiance contributions directly. Dividing by a nearly black
        // diffuse BRDF corrupts the fallback on dark and metallic surfaces.
        float3 skyFallback=diffuseFill;
        diffuseFill=SzDDGIBlendDiffuse(input.WorldPos,faceNormal,v,diffuseFill,diffuseBRDF,DDGIControls.x,DDGIControls.w);
        // Exterior paint has an open view of the sky. A newly traced or
        // temporarily classified probe cannot make that stable sky fill black.
        if(automotive)diffuseFill=max(diffuseFill,skyFallback*0.70f);
        giProbeContribution=packedPbr.r*(diffuseFill-skyFallback);
        giDiffuseResponse=packedPbr.r*diffuseBRDF*max(DDGIControls.x,0.0f)*saturate(DDGIControls.w);
    }
    float3 linearColor = direct + transmitted + packedPbr.r * diffuseFill
        + specularFill * FilamentSpecularAO(nDotV, packedPbr.r, roughness);
    // Generic clear coating can share the depth/normal-matched HDR
    // replacement in the physical sky path. Leave metal-only and wet
    // materials on their existing reflection path.
    const bool physicalCoatSSR = !automotive && physicalAtmosphere && !sunsetGround &&
        puddleReflection < .001f && metallic < .1f && coatStrength > .025f && coatRoughness < .40f;
    if (coatStrength > 0.0f) {
        // Direct lighting is already layered per light. Evaluate the coat's
        // environment independently of the base normal and reflection ray.
        float coatNoV = max(saturate(dot(coatNormal,v)),0.0001);
        float coatFresnel = F_Schlick(0.04f.xxx, coatNoV).r;
        float3 coatReflection = reflect(-v,coatNormal);
        float3 coatEnvironment;
        // The post SSR pass uses the same quantized roughness, normal and
        // environment evaluation as the forward coat. Do not sample both
        // legacy and automotive environments when only one is required.
        if(automotive){
            float reflectionRoughness=round(saturate(coatRoughness)*63)/63.0f;
            coatEnvironment=AutomotiveCoatEnvironment(coatReflection,reflectionRoughness,input.WorldPos);
            coatRoughness=reflectionRoughness;
        } else if (physicalCoatSSR) {
            coatRoughness = round(saturate(coatRoughness) * 63.0f) / 63.0f;
            coatEnvironment = PhysicalCoatEnvironment(coatReflection, coatRoughness);
        } else {
            coatEnvironment=physicalAtmosphere?SzSurfaceSpec(coatReflection,coatRoughness)*environmentRadiance*EnvironmentControls.y:
                panorama?DaylightEnvironment(coatReflection,coatRoughness,panorama):
                SkyRadiance(coatReflection,l,environmentRadiance,0,coatRoughness,altitudeKm,Material.w,RenderOptions,
                    max(length(coatRayDx),length(coatRayDy)));
            if(!physicalAtmosphere && panorama && softParkingLight && EnvironmentControls.w<0.0f)
                coatEnvironment=ParkingReflection(input.WorldPos,coatReflection,coatRoughness,panorama,l,radiance,coatEnvironment);
        }
        float3 coatIndirect = coatEnvironment * coatFresnel * CoatSpecularAO(coatNoV,packedPbr.r,coatRoughness);
        float coatIndirectTransmit = 1.0f - coatStrength * coatFresnel;
        giProbeContribution*=coatIndirectTransmit;
        giDiffuseResponse*=coatIndirectTransmit;
        linearColor = direct + transmitted * CoatLightTransmission(v,l,coatStrength)
            + (packedPbr.r * diffuseFill + specularFill * FilamentSpecularAO(nDotV,packedPbr.r,roughness)) * coatIndirectTransmit
            + coatIndirect * coatStrength;
    }
    if(automotive && SzSunsetActive()) {
        // Match the warm, shaded vertical body panels without dimming the
        // sun-facing hood or the roof. Applied after both coat layers.
        float sideShade=1.0f-smoothstep(.15f,.55f,n.y);
        float3 panelTransmission=lerp(1.0f.xxx,float3(.88f,.82f,.75f),sideShade);
        linearColor*=panelTransmission;
        giProbeContribution*=panelTransmission;
        giDiffuseResponse*=panelTransmission;
    }
    if ((physicalAtmosphere||panorama) && puddleReflection > 0 && !sunsetGround) {
        const float3 waterNormal=normalize(lerp(n,faceNormal,.75f));
        const float3 waterRay=reflect(-v,waterNormal);
        const float waterFresnel=F_Schlick(0.0204f.xxx,saturate(dot(waterNormal,v))).r;
        const float skyVis=WaterSkyVisibility(input.WorldPos,waterRay);
        float3 waterSky=physicalAtmosphere?SzSurfaceSpec(waterRay,.045f)*environmentRadiance*EnvironmentControls.y:
            DaylightEnvironment(waterRay,.045f,panorama);
        waterSky=lerp(waterSky*skyVis,localReflection,saturate(localWeight*.6f));
        // Two dielectric interfaces: attenuate the substrate, then add water
        // reflection and direct sun specular. No arbitrary blue surface tint.
        // Reuse the precomputed quad-safe variance. Derivatives evaluated
        // inside a divergent puddle mask can produce undefined results.
        float waterRoughness=sqrt(saturate(.065f*.065f+specVariance*.65f));
        float3 waterSun=FilamentSurfaceLobe(waterNormal,v,l,0.0f.xxx,0.0204f.xxx,waterRoughness,SkySun.w)*directLight;
        float3 substrate=(direct+transmitted+packedPbr.r*diffuseFill)*(1-waterFresnel)*.78f;
        linearColor=lerp(linearColor,substrate+waterSky*waterFresnel+waterSun,puddleReflection);
        // Wet-film normal differs from the diffuse normal used by the gather.
        // Preserve the forward result until a separate layered BSDF is available.
        giReplaceable=false;
    }
    if (sunsetGround) {
        const float3 eyeDelta = input.WorldPos - ShadowCameraPosition.xyz;
        // geometric mean of the anisotropic pixel footprint on the ground plane
        const float groundFootprint = 0.8f * sqrt(max(length(worldDx.xz) * length(worldDy.xz), 1e-12f));
        const float underCar = lerp(0.25f, 1.0f, WaterSkyVisibility(input.WorldPos, float3(0,1,0)));
        float wetFilmAmount; float3 groundNormal;
        const float3 asphaltAlbedo = SampleMaterial(asphaltUV, 256u, 262144u);
        const float3 asphaltNormal = SampleMaterial(asphaltUV, 256u, 524288u, false) * 2.0f - 1.0f;
        const float3 ground = SzRefGround(input.WorldPos, v, l, groundFootprint, length(eyeDelta),
            shadow * cloudSunVisibility, underCar, SkyOptions.z, asphaltAlbedo, asphaltNormal, wetFilmAmount, groundNormal);
        linearColor = ground * (environmentRadiance / kSzRefSunIntensity);
        giReplaceable=false; // art-directed ground replaces the original lighting
        // hand the water film to the screen-space pass so the car reflects in it
        puddleReflection = wetFilmAmount * 0.12f;
        n = normalize(lerp(groundNormal, float3(0,1,0), wetFilmAmount * 0.8f));
        roughness = lerp(0.72f, 0.30f, wetFilmAmount);
    }
    float opacity = Color.a < 1.0f ? Color.a * textureAlpha : 1.0f;
    float coverage = opacity;
    if(opacity<1.0f || Color.a<1.0f)giReplaceable=false;
    if (opacity < 1 && metallic < 0.1f) {
        // Thin dielectric panes: preserve reflected energy under alpha-to-coverage.
        float fresnel = F_Schlick(0.043f.xxx, abs(dot(n,v))).r;
        coverage = saturate(opacity + (1-opacity)*fresnel);
        linearColor = (reflectedSky * fresnel + diffuseFill * opacity * (1.0f-fresnel)) / max(coverage,0.001f);
    }
    linearColor += emission;
    // Legacy HDR mode uses a clear-air, single-layer approximation instead
    // of the former 0.011/m artistic fog (roughly 91 m extinction length).
    // Apply atmospheric transport once, after the glass and emissive terms.
    if (!physicalAtmosphere && Corrosion.y > 0.5f && CameraPosition.w > 0.5f) {
        float3 delta=input.WorldPos-ShadowCameraPosition.xyz;
        float distance=length(delta);
        if(distance>0.01f) {
            // Sea-level Rayleigh plus aerosol extinction in inverse kilometres.
            float3 extinction=float3(0.010242f,0.017998f,0.037540f);
            float3 airT=exp(-extinction*(distance*0.001f));
            float3 airL=panorama ? DaylightEnvironment(delta/distance,0.25f,panorama) :
                SkyRadiance(delta/distance,l,environmentRadiance,0,0.25f,altitudeKm,Material.w,RenderOptions,
                    max(length(worldDx),length(worldDy))/max(distance,.01f));
            linearColor=linearColor*airT+max(airL,0.0f)*(1.0f-airT);
            giProbeContribution*=airT;
            giDiffuseResponse*=airT;
        }
    }
    // The sunset reference authors its own horizon haze.
    if(physicalAtmosphere && !SzSunsetActive()) {
        float3 delta=input.WorldPos-ShadowCameraPosition.xyz;
        float distance=length(delta);
        if(distance>0.01f){
            float3 inscatter,transmittance;
            SzAtmoAerial(delta/distance,distance*0.001f,inscatter,transmittance);
            linearColor=linearColor*transmittance+inscatter*environmentRadiance;
            giProbeContribution*=transmittance;
            giDiffuseResponse*=transmittance;
        }
    }
    if (Color.a < 1.0f && RenderOptions.w <= 1.0f) {
        // Ordered coverage for alpha-tested glass when MSAA is disabled.
        // The mask is rotated by the temporal jitter phase: a screen-locked
        // pattern cannot be averaged by the resolve pass, it only smears.
        uint2 pixel = uint2(input.Position.xy);
        if (TemporalControls.y > 0.5f) {
            const uint phase = (uint)TemporalControls.x;
            pixel += uint2(phase & 3u, (phase >> 2u) & 3u);
        }
        uint threshold = ((pixel.x & 1u) ^ (pixel.y & 1u)) * 8u + (pixel.y & 1u) * 4u
            + (((pixel.x >> 1) ^ (pixel.y >> 1)) & 1u) * 2u + ((pixel.y >> 1) & 1u);
        clip(coverage - (threshold + 0.5f) / 16.0f);
    }
    SceneOutput output;
    if (RenderOptions.w <= 1.0f) clip(surfaceCoverage - 0.5f);
    const int giDebug=(DDGIControls.z==1.0f && DDGIControls.y>=1.0f && DDGIControls.y<=4.0f && DDGIControls.y==floor(DDGIControls.y)) ? (int)DDGIControls.y : 0;
    if(giDebug!=0)
        linearColor=SzDDGIDebug(input.WorldPos,faceNormal,v,baseColor*(1-metallic)*(1-environmentFresnel),giDebug,DDGIControls.x);
    if(!all(isfinite(linearColor))){linearColor=0;giReplaceable=false;}
    output.Color = float4(clamp(linearColor,0.0f,64000.0f), coverage * surfaceCoverage);
    float polish = saturate(Finish.y) * (1.0f - smoothstep(0.08f, 0.32f, Finish.z));
    float metalGloss = metallic * (1.0f-smoothstep(0.25f,0.65f,roughness));
    float reflectivity = max(max(polish,metalGloss)*(1-localWeight),puddleReflection);
    if(giDebug!=0)reflectivity=0;
    float rayRoughness = puddleReflection > polish && puddleReflection > metalGloss ? max(.065f,roughness*.5f) :
        polish >= metalGloss ? coatRoughness : roughness;
    uint packed = reflectivity > 0 ? ((uint)round(saturate(rayRoughness)*63) << 8u) |
        (uint)round(saturate(reflectivity)*255) : 0u;
    const bool taggedCoat = (automotive && coatStrength > 0.0f) || physicalCoatSSR;
    if (taggedCoat && giDebug == 0) {
        packed=(automotive ? SSRCoatAutomotive : SSRCoatPhysical) | ((uint)round(saturate(coatRoughness)*63)<<8u) |
            (uint)round(coatStrength*255);
    }
    output.Geometry = float4((taggedCoat && giDebug == 0 ? coatNormal : n) * (1.0f+(float)packed),input.Position.z);
    output.Albedo=float4(max(baseColor,0.0f),saturate(metallic));
    output.MaterialData=float4(saturate(roughness),saturate(packedPbr.r),coatStrength,input.Position.z);
    giReplaceable=giReplaceable&&giDebug==0&&all(isfinite(giProbeContribution))&&all(isfinite(giDiffuseResponse));
    output.GIProbeContribution=float4(giReplaceable?max(giProbeContribution,0.0f):0.0f,input.Position.z);
    output.GIDiffuseResponse=float4(giReplaceable?max(giDiffuseResponse,0.0f):0.0f,giReplaceable?1.0f:0.0f);
    output.Motion=0;
    if(input.OldClip.w>0.00001f && input.CurrentClip.w>0.00001f){
        const float2 delta=(input.OldClip.xy/input.OldClip.w-input.CurrentClip.xy/input.CurrentClip.w)*float2(.5f,-.5f);
        const float previousDepth=input.OldClip.z/input.OldClip.w;
        if(all(isfinite(delta)) && all(abs(delta)<=2.0f) && isfinite(previousDepth) && previousDepth>=0 && previousDepth<=1)
            output.Motion=float4(delta,1,sqrt(saturate(1.0f-previousDepth)));
    }
    return output;
}
