// ============================ HANGOLHATÓ ÁLLANDÓK ============================
// Fotóhoz igazításkor ezeket állítsd (a fotó és a render mért foltjai alapján).
static const float kCloudFloor        = 0.10f; // felhőalj minimum sugárzás (eredetileg 0.78 -> lapos ég)
static const float kSkyDiffuseScale   = 0.62f; // ambiens diffúz szorzó
static const float kUnderCarSkyMin    = 0.12f; // ennyi ég-fény marad az autó alatt (0 = teljes sötét)
static const float kCoatVarianceCap   = 0.0015f; // lakk roughness-szűrő plafon (eredetileg 0.012 -> tejes)
static const float kBaseSpecUnderCoat = 0.25f; // pigmentréteg tükröződése a lakk alatt (dupla tükör ellen)
static const float kPaintNormalMap    = 0.06f; // normálmap erő lakkon (narancshéj), kerék/gumi marad 0.55
static const float kToneSaturation    = 1.10f; // tonemap utáni telítés
// ============================================================================

cbuffer SkyConstants : register(b1)
{
    float4x4 InverseViewProjection;
    float4 SkySun;
    float4 SkyColor;
    float4 SkyObserver;
    float4 SkyOptions;
};
cbuffer FrameCB : register(b0)
{
    float4x4 Model;
    float4x4 ViewProj;
    float4x4 LightViewProj[3];
    float4x4 NormalMatrix;
    float4   Color;
    float4   LightDir;
    float4   LightColor;
    float4   CameraPosition;
    float4   Material;
    float4   SurfaceControls;
    float4   Emission;
    float4   TextureTransform;
    float4   Finish;
    float4   RenderOptions;
    float4   HeadlightLeft;
    float4   HeadlightRight;
    float4   HeadlightDirection;
    float4   ShadowCameraPosition;
    float4   ShadowCameraForward;
    float4x4 ReflectionCarInverse;
    uint4 MaterialAtlas;
    float4 PointPositions[64];
    float4 PointColors[64];
};

Texture2DArray<float> ShadowMap : register(t0);
ByteAddressBuffer MaterialTexels : register(t1);
Texture2D<float4> SceneHDR : register(t2);
Texture2D<float4> SceneGeometry : register(t3);
Texture2DMS<float4> SceneGeometryMS : register(t4);
cbuffer DisplayConstants : register(b2)
{
    float4 DisplayViewport;
    float4 DisplayOptions;
    float4x4 DisplayViewProjection;
    float4 DisplayCamera;
    float4x4 PreviousViewProjection;
    float3 DisplayEffects;
};
SamplerComparisonState ShadowSampler : register(s0);

struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD0;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float3 Normal   : NORMAL;
    float3 WorldPos : TEXCOORD0;
    float2 UV : TEXCOORD2;
    float3 ObjectPosition : TEXCOORD3;
};

PSInput VSMain(VSInput input)
{
    PSInput o;
    float4 worldPos = mul(float4(input.Position, 1.0f), Model);
    o.Position = mul(worldPos, ViewProj);
    o.Normal = mul(input.Normal, (float3x3)NormalMatrix);
    o.WorldPos = worldPos.xyz;
    o.UV = input.UV;
    o.ObjectPosition = input.Position;
    return o;
}

static const float Pi = 3.14159265f;

float SampleShadowCascade(float3 world, float3 worldDx, float3 worldDy, float nDotL, uint cascade)
{
    float4x4 light = LightViewProj[cascade];
    float3 proj = mul(float4(world, 1), light).xyz;
    float2 uv = proj.xy * float2(0.5f, -0.5f) + 0.5f;
    // Predict receiver depth at each PCF tap, including on grazing surfaces.
    float3 dx = mul(float4(worldDx, 0), light).xyz * float3(0.5f, -0.5f, 1.0f);
    float3 dy = mul(float4(worldDy, 0), light).xyz * float3(0.5f, -0.5f, 1.0f);
    float determinant = dx.x * dy.y - dx.y * dy.x;
    float2 depthGradient = 0.0f;
    if (abs(determinant) > 1e-12f)
        depthGradient = float2(dy.y * dx.z - dx.y * dy.z, dx.x * dy.z - dy.x * dx.z) / determinant;
    if (nDotL <= 0.0f) return 0.0f;
    if (any(uv < 0.0f) || any(uv > 1.0f) || proj.z < 0.0f || proj.z > 1.0f)
        return 1.0f;

    uint width, height, slices;
    ShadowMap.GetDimensions(width, height, slices);
    float2 texel = 1.0f / float2(width, height);
    float2 depthPerTexel = clamp(depthGradient * texel, -0.006f, 0.006f);
    float depth = proj.z - 0.00010f - dot(abs(depthPerTexel), 0.75f.xx);
    float visibility = 0.0f;
    float filterWeight = 0.0f;
    int filterRadius = (int)RenderOptions.y;
    [loop]
    for (int y = -filterRadius; y <= filterRadius; ++y)
    {
        [loop]
        for (int x = -filterRadius; x <= filterRadius; ++x) {
            float2 tap = float2(x, y);
            float weight = exp(-dot(tap,tap) / max(1.0f,(float)(filterRadius*filterRadius)));
            filterWeight += weight;
            visibility += weight * ShadowMap.SampleCmpLevelZero(ShadowSampler, float3(uv + tap * texel, cascade),
                depth + dot(depthPerTexel, tap));
        }
    }
    return visibility / filterWeight;
}

float SampleShadow(float3 world, float3 worldDx, float3 worldDy, float nDotL)
{
    if (nDotL <= 0.0f) return 0.0f;
    const float distance = dot(world - ShadowCameraPosition.xyz, ShadowCameraForward.xyz);
    if (distance > 125.0f) return 1.0f;
    const uint cascade = distance < 14.0f ? 0u : distance < 42.0f ? 1u : 2u;
    float visibility = SampleShadowCascade(world, worldDx, worldDy, nDotL, cascade);
    if (cascade < 2u) {
        const float edge = cascade == 0u ? 14.0f : 42.0f;
        const float blend = smoothstep(edge * 0.87f, edge, distance);
        if (blend > 0.0f)
            visibility = lerp(visibility, SampleShadowCascade(world, worldDx, worldDy, nDotL, cascade + 1u), blend);
    } else {
        visibility = lerp(visibility, 1.0f, smoothstep(108.0f, 125.0f, distance));
    }
    return visibility;
}


float3 SrgbToLinear(float3 color)
{
    return lerp(color / 12.92f, pow((color + 0.055f) / 1.055f, 2.4f), step(0.04045f, color));
}

float3 LinearToSrgb(float3 color)
{
    return lerp(color * 12.92f, 1.055f * pow(color, 1.0f / 2.4f) - 0.055f, step(0.0031308f, color));
}

// Filmic SDR fit. Per-channel curve keeps midtone saturation (like a camera
// rendering); a mild saturation lift compensates the highlight roll-off.
float3 FilmicDisplayColor(float3 radiance)
{
    radiance = max(radiance, 0.0f);
    float3 mapped = saturate(radiance * (2.51f * radiance + 0.03f) /
        (radiance * (2.43f * radiance + 0.59f) + 0.14f));
    float luma = dot(mapped, float3(0.2126f, 0.7152f, 0.0722f));
    float saturation = lerp(kToneSaturation, 1.0f, smoothstep(0.65f, 1.0f, luma));
    mapped = saturate(lerp(luma.xxx, mapped, saturation));
    return LinearToSrgb(mapped);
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

float3 SkyRadiance(float3 ray, float3 sun, float3 sunlight, float sunSinHalfAngle, float blur, float altitudeKm, float style, float4 settings)
{
    const bool sunset = style > 0.5f;
    const bool daylight = style > 1.5f;
    float elevation = saturate(ray.y);
    float2 cloudUV = sunset
        ? ray.xz / (0.38f + elevation) * float2(5.1f, 4.7f)
        : ray.xz / (0.16f + elevation) * float2(1.4f, 2.0f);
    float footprint = max(length(ddx(cloudUV)), length(ddy(cloudUV)));
    float3 observer = ObserverInAtmosphere(altitudeKm);
    float radiusRatio = Atmosphere.BottomRadiusKm / observer.y;
    float horizon = -sqrt(saturate(1.0f - radiusRatio * radiusRatio));
    float3 ground = float3(0.036f, 0.026f, 0.019f);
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
        float strength = saturate(max(sunlight.r, max(sunlight.g, sunlight.b)));
        float3 blueSky = lerp(float3(0.13f, 0.19f, 0.31f), float3(0.063f, 0.12f, 0.23f), saturate(elevation * 3.0f));
        float warmHorizon = 1.0f - smoothstep(0.12f, 0.50f, sun.y);
        if (daylight) {
            float3 daylightSky = lerp(float3(0.29f, 0.43f, 0.65f), float3(0.065f, 0.18f, 0.40f), smoothstep(0, 0.36f, elevation));
            sky = lerp(sky, daylightSky * strength, 0.86f);
        } else {
            sky = lerp(sky, blueSky * strength, 0.87f - 0.60f * nearSun * horizonGlow);
            sky += float3(0.93f, 0.34f, 0.075f) * (nearSun * horizonGlow * strength * warmHorizon);
        }
        float4 volume = IntegrateCloudLayer(ray, sun, cloudSun, blur, settings, daylight);
        cloud = volume.a;
        cloudRadiance = volume.rgb * strength / max(cloud, 0.001f);
    }
    sky = lerp(sky, cloudRadiance, cloud);
    // Match Unreal's illuminance-to-disk-luminance conversion and inner soft edge.
    if (sunSinHalfAngle > 0.0f) {
        float sinSquared = sunSinHalfAngle * sunSinHalfAngle;
        float oneMinusCos = sinSquared / (1.0f + sqrt(saturate(1.0f - sinSquared)));
        float disk = saturate(2.0f - dot(ray - sun, ray - sun) / oneMinusCos);
        if (disk > 0.0f) {
            float solidAngle = 2.0f * Pi * oneMinusCos;
            float3 luminance = sunlight * SunTransmittance(observer, ray) / solidAngle;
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

float3 WeatherEnvironment(float3 direction, float roughness, uint baseByte, float3 sun, float intensity, float4 weather, out float cloud)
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
    return radiance * WeatherTint(sun.y,intensity) * lerp(0.54f,1.19f,smoothstep(-0.13f,0.08f,direction.y))
        + float3(1.25,0.32,0.075)*glow*saturate(intensity);
}

float3 DaylightEnvironment(float3 direction,float roughness,uint baseByte)
{
    float cloud;
    return WeatherEnvironment(direction,roughness,baseByte,-LightDir.xyz,LightColor.w,RenderOptions,cloud);
}

float3 DaylightIrradiance(float3 normal, uint baseByte)
{
    float3 n = EnvironmentDirection(normal);
    float basis[9] = {0.282095f, 0.488603f*n.y, 0.488603f*n.z, 0.488603f*n.x,
        1.092548f*n.x*n.y, 1.092548f*n.y*n.z, 0.315392f*(3*n.z*n.z-1),
        1.092548f*n.x*n.z, 0.546274f*(n.x*n.x-n.y*n.y)};
    float3 result = 0;
    [unroll] for (uint i = 0; i < 9u; ++i)
        result += basis[i] * asfloat(MaterialTexels.Load3(baseByte + 11184640u + 12u * i));
    return max(0, result) * WeatherTint(-LightDir.y,LightColor.w);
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
    float3 color;
    if (SkyObserver.z > 0) {
        float cloud;
        color = WeatherEnvironment(ray,0,(uint)SkyObserver.z,SkySun.xyz,SkyColor.w,SkyOptions,cloud);
        float radius = max(0.0001f,SkySun.w);
        float angle = length(ray-SkySun.xyz);
        float edge = max(0.0001f,fwidth(angle));
        float disk = 1-smoothstep(radius-edge,radius+edge,angle);
        if (disk > 0 && SkySun.y > -radius) {
            float3 transmission = SunTransmittance(ObserverInAtmosphere(SkyObserver.x),SkySun.xyz);
            color += disk * transmission * SrgbToLinear(SkyColor.rgb) * SkyColor.w *
                exp(-8*cloud) / (Pi*radius*radius);
        }
    } else {
        color = SkyRadiance(ray,SkySun.xyz,SrgbToLinear(SkyColor.rgb)*SkyColor.w,
            SkySun.w,0,SkyObserver.x,SkyObserver.y,SkyOptions);
    }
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

float4 TraceGlossySurface(float2 pixel, bool multisampled)
{
    if (DisplayCamera.w == 0.0f) return 0;
    float4 surface = ReadGeometry(int2(pixel), multisampled);
    uint coating = (uint)max(0.0f, round(length(surface.xyz)) - 1.0f);
    float reflectionWeight = (coating & 255u) / 255.0f;
    float surfaceRoughness = (coating >> 8u) / 63.0f;
    if (reflectionWeight < 0.025f || surface.w >= 1.0f) return 0;
    float3 world = WorldFromDepth(pixel, surface.w);
    float3 normal = normalize(surface.xyz);
    float3 incident = normalize(world - DisplayCamera.xyz);
    float3 ray = reflect(incident, normal);
    float3 origin = world + normal * 0.020f;
    int steps = DisplayOptions.y < 0.5f ? 10 : DisplayOptions.y < 1.5f ? 18 : 26;
    [loop] for (int i = 0; i < steps; ++i) {
        float fraction = (i + 1.0f) / steps;
        float distance = 0.05f + 9.0f * fraction * fraction;
        float3 testPosition = origin + ray * distance;
        float4 clipPosition = mul(float4(testPosition, 1), DisplayViewProjection);
        if (clipPosition.w <= 0.0f) break;
        float2 uv = clipPosition.xy / clipPosition.w * float2(0.5f, -0.5f) + 0.5f;
        if (any(uv < 0.0f) || any(uv >= 1.0f)) break;
        int2 samplePixel = int2(DisplayViewport.xy + uv * DisplayViewport.zw);
        float4 hit = ReadGeometry(samplePixel, multisampled);
        if (hit.w >= 1.0f || dot(hit.xyz, hit.xyz) < 0.1f) continue;
        float3 hitWorld = WorldFromDepth(float2(samplePixel) + 0.5f, hit.w);
        if (dot(hitWorld - origin, normal) < 0.025f || dot(normalize(hit.xyz), -ray) < 0.05f) continue;
        float gap = dot(testPosition - hitWorld, normalize(testPosition - DisplayCamera.xyz));
        if (gap < 0.0f || gap > 0.10f + 0.10f * distance) continue;
        float previous = (float)i / steps;
        float front = 0.05f + 9.0f * previous * previous;
        float back = distance;
        [unroll] for (int refine=0;refine<4;++refine) {
            float t = (front+back)*0.5f;
            float3 candidate = origin + t*ray;
            float4 clip = mul(float4(candidate,1),DisplayViewProjection);
            float2 coords = clip.xy/clip.w*float2(0.5f,-0.5f)+0.5f;
            if (any(coords<0) || any(coords>=1)) break;
            int2 p = int2(DisplayViewport.xy+coords*DisplayViewport.zw);
            float4 geo = ReadGeometry(p,multisampled);
            float delta = clip.z/clip.w - geo.w;
            if (delta < 0 || geo.w>=1) front=t;
            else { back=t; samplePixel=p; hit=geo; }
        }
        float2 edge = min(uv, 1.0f - uv);
        float confidence = smoothstep(0.0f, 0.065f, min(edge.x, edge.y)) *
            (1.0f - smoothstep(6.5f, 9.1f, distance)) * (1.0f - smoothstep(0.035f, 0.10f + 0.10f * distance, gap));
        float fresnel = F_Schlick(0.02f.xxx, saturate(dot(normal, -incident))).r;
        float3 reflected = SceneHDR.Load(int3(samplePixel,0)).rgb;
        float total = 1;
        float radius = clamp(surfaceRoughness*surfaceRoughness * back * DisplayViewport.w / max(clipPosition.w,0.1f),0,16);
        if (radius > 0.75f) {
            [unroll] for (int tap=0;tap<8;++tap) {
                float angle = tap*2.399963f;
                int2 p = samplePixel + int2(round(radius*sqrt((tap+0.5f)/8)*float2(cos(angle),sin(angle))));
                p = clamp(p,int2(DisplayViewport.xy),int2(DisplayViewport.xy+DisplayViewport.zw)-1);
                float4 geo = ReadGeometry(p,multisampled);
                if (geo.w >= 1 || abs(geo.w-hit.w)>0.004f) continue;
                reflected += SceneHDR.Load(int3(p,0)).rgb;
                total++;
            }
        }
        return float4(reflected/total, reflectionWeight * fresnel * confidence);
    }
    return 0;
}

float4 DisplayScene(SkyVertex input, bool multisampled)
{
    float3 hdr = SceneHDR.Load(int3(int2(input.position.xy), 0)).rgb;
    float3 bounce;
    float occlusion = ContactOcclusion(input.position.xy, multisampled, bounce);
    hdr = hdr * (1.0f - occlusion * DisplayOptions.z) + bounce * saturate(hdr) * 0.45f;
    if (DisplayOptions.w > 0.5f) {
        const float4 reflection = TraceGlossySurface(input.position.xy, multisampled);
        hdr = lerp(hdr, reflection.rgb, reflection.a);
    }
    int2 first = int2(DisplayViewport.xy), last = first+int2(DisplayViewport.zw)-1;
    float4 surface = ReadGeometry(int2(input.position.xy),multisampled);
    if (DisplayEffects.y>0 && surface.w<1) {
        float3 world = WorldFromDepth(input.position.xy,surface.w);
        float4 previous = mul(float4(world,1),PreviousViewProjection);
        if (previous.w>0) {
            float2 oldPixel = DisplayViewport.xy+(previous.xy/previous.w*float2(0.5,-0.5)+0.5)*DisplayViewport.zw;
            float2 velocity = oldPixel-input.position.xy;
            float speed = length(velocity);
            if(speed>0.75 && speed<96) {
                float3 sum = hdr; float count = 1;
                [unroll] for(int i=1;i<=5;i++) {
                    int2 p=clamp(int2(input.position.xy+velocity*(DisplayEffects.y*i/5)),first,last);
                    if(abs(ReadGeometry(p,multisampled).w-surface.w)<0.003) {
                        sum+=SceneHDR.Load(int3(p,0)).rgb; count++;
                    }
                }
                hdr=sum/count;
            }
        }
    }
    if(DisplayEffects.x>0) {
        float3 glow=0;
        [unroll] for(int i=0;i<24;i++) {
            float angle=i*2.399963f;
            float radius=0.001f*DisplayViewport.w*(1+i*0.48f);
            int2 p=clamp(int2(input.position.xy+radius*float2(cos(angle),sin(angle))),first,last);
            float3 c=SceneHDR.Load(int3(p,0)).rgb;
            float luminance=dot(c,float3(0.2126,0.7152,0.0722));
            glow+=min(c,24)*saturate((luminance-1.6f)/max(luminance,0.001f));
        }
        hdr+=glow*(DisplayEffects.x/24);
    }
    return float4(FilmicDisplayColor(hdr * exp2(DisplayOptions.x)), 1.0f);
}

float4 ToneMapPS(SkyVertex input) : SV_Target { return DisplayScene(input, false); }
float4 ToneMapMSPS(SkyVertex input) : SV_Target { return DisplayScene(input, true); }
struct SceneOutput
{
    float4 Color : SV_Target0;
    float4 Geometry : SV_Target1;
};

float3 MaterialColor(int2 pixel, uint size, uint baseByte, bool srgb)
{
    uint2 wrapped = uint2(pixel) & (size - 1u);
    uint bgra = MaterialTexels.Load(baseByte + 4u * (wrapped.y * size + wrapped.x));
    float3 packed = float3((bgra >> 16) & 255u, (bgra >> 8) & 255u, bgra & 255u) / 255.0f;
    return srgb ? SrgbToLinear(packed) : packed;
}

float3 SampleMaterial(float2 uv, uint size, uint baseByte, bool srgb = true)
{
    float2 texel = frac(uv) * size - 0.5f;
    int2 corner = int2(floor(texel));
    float2 blend = frac(texel);
    return lerp(lerp(MaterialColor(corner, size, baseByte, srgb), MaterialColor(corner + int2(1, 0), size, baseByte, srgb), blend.x),
        lerp(MaterialColor(corner + int2(0, 1), size, baseByte, srgb), MaterialColor(corner + 1, size, baseByte, srgb), blend.x), blend.y);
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
    float3 light = DaylightIrradiance(float3(0,1,0), panorama) * 0.62f + radiance * saturate(sun.y) / Pi;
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

float3 HeadlightRadiance(float4 lamp, float3 worldPosition, float3 n, float3 v,
    float3 diffuse, float3 f0, float roughness)
{
    float3 toLamp = lamp.xyz - worldPosition;
    float distanceSquared = max(dot(toLamp, toLamp), 0.12f);
    float3 l = toLamp * rsqrt(distanceSquared);
    float alignment = dot(-l, HeadlightDirection.xyz);
    float cone = smoothstep(0.82f, 0.97f, alignment);
    return DirectionalDefaultLit(n, v, l, diffuse, f0, roughness, 0.015f)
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
    query.TraceRayInline(SceneAcceleration,0,255,ray);
    while (query.Proceed()) {}
    bool hit = query.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
    color=0; distance=limit;
    if(hit) { color=query.CommittedInstanceID(); distance=query.CommittedRayT(); }
    return hit;
}
#endif

SceneOutput PSMain(PSInput input)
{
    float3 baseColor = SrgbToLinear(saturate(Color.rgb));
    float2 materialUV = input.UV * TextureTransform.xy + TextureTransform.zw;
    float2 uvDx = ddx(materialUV), uvDy = ddy(materialUV);
    float3 worldDx = ddx(input.WorldPos), worldDy = ddy(input.WorldPos);
    float texelFootprint = max(length(uvDx), length(uvDy)) * 128.0f;
    float3 textureColor = 1.0f;
    if (Finish.x > 0.5f) {
        textureColor = FilterMaterialMap((uint)Finish.x,materialUV,uvDx,uvDy);
        baseColor *= textureColor;
    }
    float roughness = clamp(Material.x, 0.06f, 1.0f);
    float metallic = saturate(Material.y);
    float3 n = normalize(input.Normal);
    const float3 geometricNormal = n;
    float3 faceCross = cross(worldDx,worldDy);
    float3 faceNormal = dot(faceCross,faceCross)>1e-16f ? normalize(faceCross) : n;
    if(dot(faceNormal,n)<0) faceNormal=-faceNormal;
    float3 normalDx = ddx(n), normalDy = ddy(n);
    roughness = FilterSurfaceRoughness(roughness,normalDx,normalDy);
    roughness = max(roughness, lerp(0.06f, 0.105f, metallic));
    float puddleReflection = 0.0f;
    float tangentDeterminant = uvDx.x * uvDy.y - uvDx.y * uvDy.x;
    if (Finish.w > 0.5f && abs(tangentDeterminant) > 1e-9f) {
        uint normalOffset = 1048576u + ((uint)Finish.w - 1u) * 262144u;
        float3 mapped = SampleMaterial(materialUV, 256u, normalOffset, false) * 2.0f - 1.0f;
        float signDeterminant = sign(tangentDeterminant);
        float3 tangent = (worldDx * uvDy.y - worldDy * uvDx.y) * signDeterminant;
        float3 bitangent = (worldDy * uvDx.x - worldDx * uvDy.x) * signDeterminant;
        tangent -= n * dot(n, tangent);
        bitangent -= n * dot(n, bitangent);
        if (dot(tangent, tangent) > 1e-12f && dot(bitangent, bitangent) > 1e-12f) {
            float strength = lerp(0.55f, kPaintNormalMap, saturate(Finish.y)) * (1.0f - smoothstep(0.5f, 3.0f, texelFootprint));
            n = normalize(n + strength * (normalize(tangent) * mapped.x - normalize(bitangent) * mapped.y));
        }
    }
    float2 asphaltUV = input.WorldPos.xz * max(SurfaceControls.z, 0.01f) * 0.42f;
    float footprint = max(length(ddx(asphaltUV)), length(ddy(asphaltUV)));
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
        float damp = wetness * max(referenceLot ? localPool : 0, smoothstep(0.59f, 0.77f, puddleShape + 0.095f * (CloudNoise(input.WorldPos.xz * 17.0f) - 0.5f)));
        {
            float aggregate = SampleMaterial(asphaltUV, 256u, 786432u, false).r;
            float exposed = (aggregate - 0.5f) * (1 - smoothstep(0.006f,0.035f,footprint));
            puddleReflection = lerp(smoothstep(0.32f,0.74f,damp-exposed*0.48f),0.12f*wetness,unresolved);
            damp=lerp(damp,0.22f*wetness,unresolved);
        }
        float fine = 1.0f - smoothstep(0.004f, 0.045f, footprint);
        float3 dryAlbedo = SampleMaterial(asphaltUV, 256u, 262144u);
        float3 wetAlbedo = SampleMaterial(asphaltUV, 256u, 0u);
        float3 albedo = lerp(0.085f.xxx, lerp(dryAlbedo, wetAlbedo, damp), fine);
        if (Emission.w > 0) {
            float2 dx = ddx(asphaltUV), dy = ddy(asphaltUV);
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
        baseColor = albedo * baseColor * 7.0f * lerp(0.58f, 1.48f, broad);
        if (referenceLot) {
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
        float mappedRoughness = SampleMaterial(asphaltUV, 256u, 786432u, false).r;
        float dryRoughness = clamp(roughness + (mappedRoughness - 0.5f) * 0.42f * fine, 0.58f, 1.0f);
        roughness = lerp(dryRoughness, 0.14f, damp);
        float3 mappedNormal = SampleMaterial(asphaltUV, 256u, 524288u, false) * 2.0f - 1.0f;
        n = normalize(n + float3(mappedNormal.x, 0, mappedNormal.y) * (0.42f * fine * saturate(n.y) * (1.0f - puddleReflection)));
    }
    float3 v = normalize(CameraPosition.xyz - input.WorldPos * CameraPosition.w);
    float3 l = -LightDir.xyz;
    float nDotV = saturate(dot(n, v));
    float nDotL = saturate(dot(n, l));
    float3 f0 = lerp(0.04f.xxx, baseColor, metallic);
    float shadow = SampleShadow(input.WorldPos, worldDx, worldDy, saturate(dot(geometricNormal, l)));
#if USE_INLINE_DXR
    if (MaterialAtlas.y && nDotL>0) {
        uint blocker; float distance;
        if (TraceOpaque(TraceOrigin(input.WorldPos,faceNormal,l),l,120,blocker,distance))
            shadow *= smoothstep(0,0.45f,distance)*0.2f;
    }
#endif
    float3 radiance = SrgbToLinear(saturate(LightColor.rgb)) * LightColor.a;
    float altitudeKm = Material.z + input.WorldPos.y * 0.001f;
    float3 directLight = radiance * SunTransmittance(ObserverInAtmosphere(altitudeKm), l) * shadow;
    float3 direct = DirectionalDefaultLit(n, v, l, baseColor * (1.0f - metallic), f0, roughness, LightDir.w)
        * directLight;
    const float coatRoughness = FilterSurfaceRoughness(clamp(Finish.z,0.06f,1),normalDx,normalDy,kCoatVarianceCap);
    float3 localCoat = 0;
    [loop] for(uint k=0;k<MaterialAtlas.z;k++) {
        float3 offset=PointPositions[k].xyz-input.WorldPos;
        float d2=max(dot(offset,offset),0.001f);
        float attenuation=PointPositions[k].w/max(d2,0.04f);
        const float range = PointColors[k].w;
        if (range > 0.0f) attenuation *= 1.0f - smoothstep(0.64f, 1.0f, d2/(range*range));
        float3 toLight=offset*rsqrt(d2);
        if(attenuation<0.004f || dot(n,toLight)<=0) continue;
#if USE_INLINE_DXR
        uint blocker; float distance;
        if(MaterialAtlas.y && TraceOpaque(TraceOrigin(input.WorldPos,faceNormal,toLight),toLight,max(0.003f,sqrt(d2)-0.006f),blocker,distance)) continue;
#endif
        float3 pointRadiance = SrgbToLinear(PointColors[k].rgb)*attenuation;
        direct += DirectionalDefaultLit(n,v,toLight,baseColor*(1-metallic),f0,roughness,0.005f)*pointRadiance;
        if (Finish.y > 0)
            localCoat += DirectionalDefaultLit(n,v,toLight,0,0.04f.xxx,coatRoughness,0.005f)*pointRadiance;
    }
    if (HeadlightLeft.w > 0.0f) {
        float3 diffuse = baseColor * (1.0f - metallic);
        direct += HeadlightRadiance(HeadlightLeft, input.WorldPos, n, v, diffuse, f0, roughness);
        direct += HeadlightRadiance(HeadlightRight, input.WorldPos, n, v, diffuse, f0, roughness);
    }

    // Analytic sky and ground fill for the demo's untextured materials.
    float3 sky = float3(0.30f, 0.40f, 0.57f);
    float3 diffuseFill = GetSkySHDiffuse(n.xzy) * baseColor * (1.0f - metallic);
    // Direct specular already accounts for the solar disk.
    const bool sunset = Material.w > 0.5f;
    const uint panorama = (uint)ShadowCameraForward.w;
    const float3 reflection = reflect(-v, n);
    float3 reflectedSky = panorama
        ? DaylightEnvironment(reflection, roughness, panorama)
        : SkyRadiance(reflection, l, radiance, 0, roughness, altitudeKm, Material.w, RenderOptions);
    if (panorama && (Finish.y > 0 || metallic > 0.5f))
        reflectedSky = ParkingReflection(input.WorldPos, reflection, roughness, panorama, l, radiance, reflectedSky);
    float3 localReflection = 0;
    float localWeight = 0;
#if USE_INLINE_DXR
    if (MaterialAtlas.y && (Finish.y>0.1f || metallic>0.5f || puddleReflection>0.1f)) {
        float3 tangent=normalize(cross(reflection,abs(reflection.y)<0.9f ? float3(0,1,0) : float3(1,0,0)));
        float3 bitangent=cross(reflection,tangent);
        float cone=Finish.y>0.1f ? Finish.z*Finish.z : roughness*roughness;
        cone=clamp(cone,0.004f,0.18f);
        int taps=RenderOptions.y<0.5f ? 1 : RenderOptions.y<1.5f ? 4 : 8;
        float3 fill=panorama ? DaylightIrradiance(n,panorama) : sky*saturate(LightColor.a);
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
    diffuseFill *= skyTint / sky;
    // Rough surfaces have weaker grazing reflections than polished surfaces.
    float3 grazing = max((1.0f - roughness).xxx, f0);
    float3 environmentFresnel = lerp(f0, grazing, pow(1.0f - nDotV, 5.0f));
    diffuseFill *= 1.0f - environmentFresnel;
    float3 specularFill = lerp(reflectedSky,skyTint,roughness*roughness) * environmentFresnel;
    if (panorama) {
        diffuseFill = baseColor * (1.0f - metallic) * (1.0f - environmentFresnel)
            * DaylightIrradiance(n, panorama) * kSkyDiffuseScale;
        // Split-sum environment BRDF approximation for GGX (Lazarov).
        float4 fit = roughness * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04);
        float visibility = min(fit.x * fit.x, exp2(-9.28f * nDotV)) * fit.x + fit.y;
        float2 brdf = float2(-1.04, 1.04) * visibility + fit.zw;
        specularFill = reflectedSky * EnvironmentSpecularWeight(f0,brdf);
        if (Finish.y > 0.0f)
            specularFill *= lerp(1.0f, kBaseSpecUnderCoat, saturate(Finish.y) * (1.0f - metallic));
        if (SurfaceControls.x > 0.5f) {
            float underCar = lerp(kUnderCarSkyMin, 1.0f, WaterSkyVisibility(input.WorldPos, float3(0,1,0)));
            diffuseFill  *= underCar;
            specularFill *= underCar;
        }
    } else if (sunset && SurfaceControls.x < 0.5f) {
        // Low-intensity sky bounce keeps the backlit car readable.
        float daylight = saturate(LightColor.a);
        diffuseFill = diffuseFill * daylight + baseColor * (1.0f - metallic) * float3(0.105f, 0.13f, 0.17f) * daylight;
        specularFill = specularFill * daylight + environmentFresnel * float3(0.10f, 0.14f, 0.21f) * daylight;
    } else if (sunset) {
        diffuseFill *= saturate(LightColor.a);
        specularFill *= saturate(LightColor.a);
    }
    float lensPhase = input.ObjectPosition.x * 490.0f + 0.8f*sin(input.ObjectPosition.y*180.0f);
    float lensDetail = (0.5f + 0.5f * cos(lensPhase)) * (1.0f - saturate(fwidth(lensPhase) * 0.7f));
    float3 emission = Emission.rgb * lerp(1.0f, 0.38f + lensDetail * 0.76f, SurfaceControls.w)
        * lerp(0.30f.xxx, 1.0f.xxx, sqrt(saturate(textureColor)));
    if (SurfaceControls.w > 0) {
        // Concentrate reflector emission around the optical axis, retaining fluted lens detail.
        float alignment = pow(saturate(dot(n,v)),12);
        emission *= 0.86f + 1.25f * alignment;
    }
    float3 linearColor = direct + diffuseFill + specularFill;
    if (Finish.y > 0.0f) {
        float coatStrength = saturate(Finish.y);

        float coatFresnel = F_Schlick(0.04f.xxx, nDotV).r;
        float3 coatDirect = DirectionalDefaultLit(n, v, l, 0, 0.04f.xxx, coatRoughness, LightDir.w) * directLight;
        float3 coatEnvironment = (panorama ? DaylightEnvironment(reflection, coatRoughness, panorama) :
            SkyRadiance(reflection, l, radiance, 0, coatRoughness, altitudeKm, Material.w, RenderOptions));
        if (panorama) coatEnvironment = ParkingReflection(input.WorldPos, reflection, coatRoughness, panorama, l, radiance, coatEnvironment);
        coatEnvironment = lerp(coatEnvironment,localReflection,localWeight * 0.55f);
        // Keep partial local hits from replacing the entire narrow environment lobe.
        float3 coatIndirect = coatEnvironment * coatFresnel;
        float coatEntry = 1.0f - coatStrength * F_Schlick(0.04f.xxx, nDotL).r;
        linearColor = (direct * coatEntry + diffuseFill + specularFill) * (1.0f - coatStrength * coatFresnel)
            + (coatDirect + localCoat + coatIndirect) * coatStrength;
    }
    if (panorama && puddleReflection > 0) {
        float waterFresnel = F_Schlick(0.0204f.xxx, nDotV).r;
        float3 waterSky = DaylightEnvironment(reflect(-v,n), 0.045f, panorama);
        waterSky = lerp(waterSky,localReflection,localWeight);
        linearColor = lerp(linearColor, (direct + diffuseFill) * 0.60f * (1-waterFresnel)
            + waterSky * waterFresnel * lerp(0.018f, 1.0f, WaterSkyVisibility(input.WorldPos, reflection)), puddleReflection);
    }
    float coverage = Color.a;
    if (Color.a < 1 && metallic < 0.1f) {
        // Thin dielectric panes: preserve reflected energy under alpha-to-coverage.
        float fresnel = F_Schlick(0.043f.xxx, abs(dot(n,v))).r;
        coverage = saturate(Color.a + (1-Color.a)*fresnel);
        linearColor = (reflectedSky * fresnel + baseColor * diffuseFill * Color.a) / max(coverage,0.001f);
    }
    linearColor += emission;
    if (Color.a < 1.0f && RenderOptions.w <= 1.0f) {
        // Ordered coverage for alpha-tested glass when MSAA is disabled.
        uint2 pixel = uint2(input.Position.xy);
        uint threshold = ((pixel.x & 1u) ^ (pixel.y & 1u)) * 8u + (pixel.y & 1u) * 4u
            + (((pixel.x >> 1) ^ (pixel.y >> 1)) & 1u) * 2u + ((pixel.y >> 1) & 1u);
        clip(coverage - (threshold + 0.5f) / 16.0f);
    }
    SceneOutput output;
    output.Color = float4(min(linearColor, 64000.0f), coverage);
    float polish = saturate(Finish.y) * (1.0f - smoothstep(0.08f, 0.32f, Finish.z));
    float metalGloss = metallic * (1.0f-smoothstep(0.25f,0.65f,roughness));
    float reflectivity = max(max(polish,puddleReflection),metalGloss) * (1-localWeight);
    float rayRoughness = puddleReflection > polish && puddleReflection > metalGloss ? 0.045f :
        polish >= metalGloss ? Finish.z : roughness;
    uint packed = reflectivity > 0 ? ((uint)round(saturate(rayRoughness)*63) << 8u) |
        (uint)round(saturate(reflectivity)*255) : 0u;
    output.Geometry = float4(n * (1.0f+(float)packed),input.Position.z);
    return output;
}
