// ===========================================================================
// Ocean.hlsl  –  Fotoreális óceán/vízfelszín shader (GTA VI-stílusú)
// Önálló (Scene.hlsl-független), saját RS: b0 space1
// Gerstner-hullámok, FBM mikrorészlet, foam, SSS, PBR specular
// ===========================================================================

// ---- Hullám paraméterek ---------------------------------------------------
static const int   kWaveCount     = 8;
static const float kWaveGravity   = 9.81f;
static const float kFoamThreshold = 0.72f;

// ---- Constant buffer (b0, space1) -----------------------------------------
cbuffer OceanCB : register(b0, space1)
{
    float4   OceanColor;        // xyz=mélyvíz szín, w=átlátszóság mélység
    float4   OceanScatter;      // xyz=szórási szín, w=SSS intenzitás
    float4   OceanFoam;         // xyz=hab szín, w=hab borítottság
    float4   OceanWind;         // xy=szélirány, z=sebesség, w=idő
    float4   OceanLOD;          // x=közel részlet, y=messze részlet, z=max dist
    float4   WaveDir[8];        // xy=irány, z=amplitúdó, w=hullámhossz
    float4x4 OceanViewProj;     // kamera view-projection mátrix
    float4   OceanCameraPos;    // kamera világ-pozíció (xyz)
    float4   OceanLightDir;     // nap irány (xyz)
    float4   OceanLightColor;   // nap szín + intenzitás (xyz + w)
    float4   OceanSnapOffset;   // xy=kamera snap (cx, cz), zw=unused
};

SamplerState OceanSamp : register(s0, space1);

// ---- Segédfüggvények -------------------------------------------------------

float hash21(float2 p)
{
    p = frac(p * float2(127.1f, 311.7f));
    p += dot(p, p + 19.19f);
    return frac(p.x * p.y);
}

// FBM zaj vízfelszín részletességhez
float WaterFBM(float2 uv, float time, int octaves)
{
    float value = 0.0f, amplitude = 0.5f, frequency = 1.0f;
    float2 shift = float2(100.0f, 100.0f);
    float2x2 rot = float2x2(cos(0.5f), sin(0.5f), -sin(0.5f), cos(0.5f));
    [loop]
    for (int i = 0; i < octaves; ++i)
    {
        float2 p = uv * frequency + time * 0.1f * frequency;
        value += amplitude * (sin(p.x + sin(p.y + time * 0.3f)) * 0.5f + 0.5f);
        uv = mul(rot, uv) * 2.0f + shift;
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }
    return value;
}

// Gerstner-hullám: pozíció és normál módosítás
struct GerstnerResult { float3 displacement; float3 normal; float jacobian; };

GerstnerResult GerstnerWave(float2 pos, float4 wave, float time)
{
    GerstnerResult r = (GerstnerResult)0;
    float L  = max(wave.w, 0.01f);
    float k  = 2.0f * 3.14159265f / L;
    float c  = sqrt(kWaveGravity / k);
    float2 d = normalize(wave.xy);
    float A  = wave.z;
    float Q  = min(1.0f / max(k * A * kWaveCount, 0.0001f), 1.0f);

    float f  = k * (dot(d, pos) - c * time);
    float cs = cos(f), sn = sin(f);

    r.displacement.xz = Q * A * d * cs;
    r.displacement.y  = A * sn;
    r.normal.xz       = -k * A * d * cs;
    r.normal.y        = Q * k * A * sn;
    r.jacobian        = Q * k * A * sn;
    return r;
}

// ---- Vertex shader ---------------------------------------------------------

struct OceanVSIn  { float3 Position : POSITION; float2 UV : TEXCOORD0; };
struct OceanVSOut
{
    float4 ClipPos   : SV_POSITION;
    float3 WorldPos  : TEXCOORD0;
    float3 Normal    : NORMAL;
    float2 UV        : TEXCOORD1;
    float  FoamMask  : TEXCOORD2;
    float  WaterDepth: TEXCOORD3;
};

OceanVSOut OceanVS(OceanVSIn input)
{
    float time = OceanWind.w;

    // Kamera-snap alkalmazása (végtelen vizuális hatás)
    float3 pos = input.Position;
    pos.x += OceanSnapOffset.x;
    pos.z += OceanSnapOffset.y;
    pos.y += OceanSnapOffset.z;

    float3 disp = 0.0f;
    float3 norm = float3(0, 1, 0);
    float  jac  = 0.0f;

    // Gerstner hullámok összeadása
    [unroll]
    for (int i = 0; i < kWaveCount; ++i)
    {
        GerstnerResult g = GerstnerWave(pos.xz, WaveDir[i], time);
        disp += g.displacement;
        norm.xz += g.normal.xz;
        norm.y  -= g.normal.y;
        jac     += g.jacobian;
    }

    // FBM mikro-részletek
    float detail = WaterFBM(pos.xz * 0.08f, time, 4) * 0.15f;
    disp.y += detail;

    pos  += disp;
    norm  = normalize(norm);

    // LOD: messzebb kevesebb részlet
    float dist    = length(pos - OceanCameraPos.xyz);
    float lodFade = 1.0f - smoothstep(OceanLOD.x, OceanLOD.y, dist);

    OceanVSOut o;
    o.WorldPos   = pos;
    o.Normal     = norm;
    o.UV         = input.UV + float2(0.012f, 0.005f) * time;
    o.FoamMask   = saturate(-jac * lodFade);
    o.WaterDepth = pos.y;
    o.ClipPos    = mul(float4(pos, 1.0f), OceanViewProj);
    return o;
}

// ---- Pixel shader ----------------------------------------------------------

float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(saturate(1.0f - cosTheta), 5.0f);
}

float3 WaterSSS(float3 L, float3 V, float3 N, float3 scatterColor, float intensity)
{
    float wrap      = max(0.0f, dot(-N, L) + 0.5f) / 1.5f;
    float backLight = pow(saturate(dot(V, -L)), 3.0f);
    float height    = saturate(dot(N, float3(0, 1, 0)));
    return scatterColor * (wrap * 0.4f + backLight * 0.6f) * height * intensity;
}

float4 OceanPS(OceanVSOut input) : SV_Target
{
    float3 N = normalize(input.Normal);
    float3 V = normalize(OceanCameraPos.xyz - input.WorldPos);
    float3 L = normalize(-OceanLightDir.xyz);

    // Mikro-hullám normál (FBM)
    float time = OceanWind.w;
    float2 uv1 = input.WorldPos.xz * 0.4f + float2( 0.02f,  0.01f) * time;
    float2 uv2 = input.WorldPos.xz * 1.1f + float2(-0.013f, 0.023f) * time;
    float3 microN1 = float3(WaterFBM(uv1, time, 3) - 0.5f, 1.0f,
                            WaterFBM(uv1 + 7.3f, time, 3) - 0.5f);
    float3 microN2 = float3(WaterFBM(uv2, time, 3) - 0.5f, 1.0f,
                            WaterFBM(uv2 + 2.1f, time, 3) - 0.5f);
    N = normalize(N + normalize(microN1 * 0.6f + microN2 * 0.4f) * 0.25f);

    // PBR
    float roughness  = 0.04f + input.FoamMask * 0.55f;
    float3 F0        = float3(0.02f, 0.02f, 0.02f);
    float3 F         = FresnelSchlick(saturate(dot(N, V)), F0);

    // Mélyvíz szín
    float depth      = saturate(input.WaterDepth * -0.08f + 1.0f);
    float3 deepColor = OceanColor.xyz;
    float3 shallowColor = deepColor * 1.6f + float3(0.0f, 0.05f, 0.08f);
    float3 baseColor    = lerp(shallowColor, deepColor, depth);

    // Specular (GGX)
    float3 H     = normalize(L + V);
    float  NdotH = saturate(dot(N, H));
    float  NdotL = saturate(dot(N, L));
    float  alpha = roughness * roughness;
    float  denom = NdotH * NdotH * (alpha * alpha - 1.0f) + 1.0f;
    float  D     = alpha * alpha / (3.14159265f * denom * denom);
    float3 Lc    = OceanLightColor.rgb * OceanLightColor.w;
    float3 specular = D * F * Lc * NdotL * 0.25f;

    // Approximate the reflected atmosphere from the live sun direction. This
    // gives the water the warm horizon and long sun glints visible in the
    // reference shots instead of leaving it as a flat, unlit teal surface.
    float3 reflectedRay = reflect(-V, N);
    float  sunElevation = saturate(L.y * 1.8f + 0.05f);
    float  skyHeight    = pow(saturate(reflectedRay.y * 0.5f + 0.5f), 0.58f);
    float3 horizonSky   = lerp(float3(0.24f, 0.095f, 0.045f),
                               float3(0.34f, 0.49f, 0.62f), sunElevation);
    float3 zenithSky    = lerp(float3(0.025f, 0.055f, 0.12f),
                               float3(0.075f, 0.20f, 0.42f), sunElevation);
    float3 reflectedSky = lerp(horizonSky, zenithSky, skyHeight);
    float  sunGlint     = pow(saturate(dot(reflectedRay, L)), 256.0f);
    reflectedSky += OceanLightColor.rgb * OceanLightColor.w * sunGlint * 1.8f;

    // SSS
    float3 sss = WaterSSS(L, V, N, OceanScatter.xyz, OceanScatter.w * NdotL);

    // Diffúz
    float3 ambient  = float3(0.02f, 0.05f, 0.09f);
    float3 diffuse  = baseColor * (ambient + Lc * NdotL * 0.08f);

    // Hab
    float foamAmount = smoothstep(0.4f, kFoamThreshold, input.FoamMask);
    foamAmount      += OceanFoam.w * WaterFBM(input.WorldPos.xz * 2.0f, time, 2) * 0.4f;
    foamAmount       = saturate(foamAmount);
    float3 foam      = OceanFoam.xyz * Lc * saturate(NdotL + 0.3f);
    diffuse          = lerp(diffuse, foam, foamAmount);
    specular        *= (1.0f - foamAmount * 0.8f);

    // Végeredmény
    float3 color = diffuse + specular + sss * (1.0f - foamAmount);
    color = lerp(color, reflectedSky, saturate(F.r * 0.9f) * (1.0f - foamAmount));

    // Golden-hour horizon aerial perspective so the ocean blends into the sunset sky.
    float dist2 = length(OceanCameraPos.xyz - input.WorldPos);
    float fog = 1.0f - exp(-max(0.0f, dist2 - 18.0f) * 0.0085f);
    color = lerp(color, horizonSky * 1.45f, saturate(fog) * 0.85f);

    return float4(color, 1.0f);
}
