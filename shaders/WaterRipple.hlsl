// ===========================================================================
// WaterRipple.hlsl  –  Interaktív vízfelszín hullámkarikák (esőcseppek)
// GTA VI stílusú: normaltérkép alapú Gerstner + esőcsepp splash ring
// Standalone, saját RS: b0, space9
// ===========================================================================

cbuffer RippleCB : register(b0, space9)
{
    float4   RippleTime;        // x=totalTime, y=deltaTime, zw=unused
    float4   RainParams;        // x=intensity, y=dropRate, z=ringRadius, w=ringFade
    float4   ViewportParams;    // xy=size(px), zw=invSize
    float4   WaterColor;        // xyz=víz alap szín, w=mélység faktor
    float4x4 ViewProj;
    float4   CameraPos;
    float4   SunDir;
    float4   SunColor;
};

// Esőcseppek strukturált buffere (compute shader által frissítve)
struct RippleInstance
{
    float3 Position;   // világ-tér pozíció (y = víz szintje)
    float  StartTime;  // születési idő
    float  Lifetime;   // élettartam (s)
    float  Strength;   // amplitúdó
    float  Radius;     // max sugár
    float  Pad;
};

StructuredBuffer<RippleInstance> Ripples : register(t0, space9);
Texture2D<float4> WaterNormalMap : register(t1, space9);
SamplerState RippleSamp : register(s0, space9);

// ---- Egyszeru cseppkarika -----------------------------------------------
// Visszaadja a normál perturbációt egy adott világ-tér pontban
float3 RippleNormal(float3 worldPos, RippleInstance r)
{
    float  age    = RippleTime.x - r.StartTime;
    float  t      = age / r.Lifetime;
    if (t < 0.0f || t > 1.0f) return float3(0, 1, 0);

    float2 delta  = worldPos.xz - r.Position.xz;
    float  dist   = length(delta);
    float  ring   = r.Radius * t;
    float  width  = r.Radius * 0.08f;

    float  mask   = exp(-abs(dist - ring) / width);
    float  fade   = (1.0f - t) * (1.0f - t);  // kifakul az idő végén
    float  amp    = r.Strength * mask * fade;

    float2 dir    = dist > 0.001f ? normalize(delta) : float2(1, 0);
    float3 N      = float3(dir.x * amp, 1.0f, dir.y * amp);
    return normalize(N);
}

// ---- Vertex shader ---------------------------------------------------------
struct RippleVSIn
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD;
};

struct RippleVSOut
{
    float4 ClipPos  : SV_POSITION;
    float3 WorldPos : TEXCOORD0;
    float3 Normal   : TEXCOORD1;
    float2 UV       : TEXCOORD2;
};

RippleVSOut RippleVS(RippleVSIn input)
{
    RippleVSOut o;
    o.WorldPos = input.Position;
    o.ClipPos  = mul(float4(input.Position, 1.0f), ViewProj);
    o.Normal   = float3(0, 1, 0);
    o.UV       = input.UV;
    return o;
}

// ---- Pixel shader ----------------------------------------------------------

float4 RipplePS(RippleVSOut input) : SV_Target
{
    // Összes ripple normál összegzése (max 64 aktív csepp)
    float3 N = float3(0, 1, 0);
    uint   count, stride;
    Ripples.GetDimensions(count, stride);
    count = min(count, 64u);

    [loop]
    for (uint i = 0; i < count; ++i)
    {
        N += RippleNormal(input.WorldPos, Ripples[i]) - float3(0, 1, 0);
    }
    N = normalize(N);

    // Alap víztextúra (mozgó normalmapping)
    float2 uv1 = input.UV * 3.0f + RippleTime.x * float2(0.03f, 0.02f);
    float2 uv2 = input.UV * 5.0f - RippleTime.x * float2(0.02f, 0.04f);
    float3 Nt1 = WaterNormalMap.Sample(RippleSamp, uv1).xyz * 2.0f - 1.0f;
    float3 Nt2 = WaterNormalMap.Sample(RippleSamp, uv2).xyz * 2.0f - 1.0f;
    float3 baseN = normalize(N + Nt1 * 0.3f + Nt2 * 0.2f);

    // PBR (egyszerűsített)
    float3 V = normalize(CameraPos.xyz - input.WorldPos);
    float3 L = normalize(-SunDir.xyz);
    float3 H = normalize(L + V);

    float  NdotL  = saturate(dot(baseN, L));
    float  NdotH  = saturate(dot(baseN, H));
    float3 F0     = float3(0.02f, 0.02f, 0.02f);
    float3 F      = F0 + (1.0f - F0) * pow(1.0f - saturate(dot(H, V)), 5.0f);

    // GGX specular (nagyon sima = 0.02 roughness)
    float alpha   = 0.02f * 0.02f;
    float D       = alpha / (3.14159f * pow(NdotH * NdotH * (alpha - 1.0f) + 1.0f, 2.0f));
    float3 spec   = F * D * SunColor.rgb * SunColor.w * NdotL;

    // Alap víz szín
    float3 deep   = WaterColor.xyz;
    float3 diffuse= deep * SunColor.rgb * SunColor.w * NdotL * 0.1f;
    float3 ambient= deep * float3(0.03f, 0.05f, 0.08f);

    // Eső által kikavert hab (fehér pöttyök)
    float rainFoam = 0.0f;
    [loop]
    for (uint j = 0; j < count; ++j)
    {
        float  age  = RippleTime.x - Ripples[j].StartTime;
        float  t    = age / Ripples[j].Lifetime;
        float2 d    = input.WorldPos.xz - Ripples[j].Position.xz;
        float  dist = length(d);
        rainFoam   += exp(-dist * dist * 8.0f) * max(0.0f, 1.0f - t * 3.0f);
    }
    rainFoam = saturate(rainFoam * RainParams.x);

    float3 color  = diffuse + ambient + spec + rainFoam * 0.6f;
    return float4(color, 0.85f);  // vízfelszín átlátszó
}
