// ===========================================================================
// City.hlsl  -  GTA VI stilus varosi shader csomag  (standalone, space3)
// Aszfalt PBR, epulet, uveg/ablakok, neon, utcai feny
// Minden mezo a CityCB-bol jon – Scene.hlsl fueggoseg nincsen
// ===========================================================================

// ---- Cbuffer (space3, b0) --------------------------------------------------
cbuffer CityCB : register(b0, space3)
{
    float4   WetParams;      // x=wetness 0..1, y=puddleScale, z=reflectivity, w=time
    float4   RainIntensity;  // x=rain 0..1, y=splashFreq, z=rippleScale, w=fogAmount
    float4   LightColor0;    // rgb=color, w=radius
    float4   LightPos0;      // xyz=pos, w=intensity
    float4   LightColor1;
    float4   LightPos1;
    float4   LightColor2;
    float4   LightPos2;
    float4   LightColor3;
    float4   LightPos3;
    float4   NeonColor;      // rgb=neon tint, w=intensity
    float4   NeonParams;     // x=intens, y=flicker_freq, z=flicker_amp, w=anim_phase
    float4   FogColor;       // rgb=fog color, w=unused
    float4   FogParams;      // x=near, y=far, z=height_falloff, w=density
    float4x4 ViewProj;       // row-major
    float4   CameraPos;      // xyz=vilagterbeli kamera pozicio
    float4   SunDir;         // xyz=napfeny irany (normalizalt), w=sin(nap szog/2)
    float4   SunColor;       // rgb=nap szin, w=intenzitas
};

SamplerState CitySamp : register(s0, space3);

// ---- Kozos struct ----------------------------------------------------------
struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD;
};

// ---- Kozos segedo fuggvenyek -----------------------------------------------

// Egyszeru hash (ablak minta)
float hash21(float2 p)
{
    uint3 q = uint3(asuint(p.x), asuint(p.y), asuint(p.x) ^ asuint(p.y));
    q = (q ^ (q >> 13u)) * 1664525u;
    return float((q.x ^ q.y ^ q.z) & 0xFFFFu) / 65535.0f;
}

// GGX NDF
float GGX_D(float3 N, float3 H, float roughness)
{
    float a  = roughness * roughness;
    float a2 = a * a;
    float NH = saturate(dot(N, H));
    float d  = NH * NH * (a2 - 1.0f) + 1.0f;
    return a2 / (3.14159265f * d * d + 1e-6f);
}

// 4 pontfeny hozzajarulas
float3 PointLightContrib(float3 worldPos, float3 N)
{
    float3 result = 0;
    float4 lc[4] = { LightColor0, LightColor1, LightColor2, LightColor3 };
    float4 lp[4] = { LightPos0,   LightPos1,   LightPos2,   LightPos3   };
    for (int i = 0; i < 4; ++i)
    {
        if (lp[i].w <= 0.0f) continue;
        float3 delta = lp[i].xyz - worldPos;
        float  dist2 = dot(delta, delta);
        float  range = max(lc[i].w, 0.01f);
        if (dist2 >= range * range) continue;
        float  attn  = 1.0f - dist2 / (range * range);
        attn         = attn * attn;
        float  NdotL = saturate(dot(N, normalize(delta)));
        result      += lc[i].rgb * lp[i].w * attn * NdotL;
    }
    return result;
}

// Fogtenyezo (exponencialis magassagi)
float FogFactor(float dist, float worldY)
{
    float heightFog = exp(-max(worldY, 0.0f) * FogParams.z);
    return 1.0f - exp(-dist * FogParams.w * heightFog);
}

// ===========================================================================
// 1.  ASZFALT / JARDA
// ===========================================================================
struct StreetVSOut
{
    float4 ClipPos  : SV_POSITION;
    float3 WorldPos : TEXCOORD0;
    float3 Normal   : TEXCOORD1;
    float2 UV       : TEXCOORD2;
};

StreetVSOut StreetVS(VSInput input)
{
    StreetVSOut o;
    float4 world = float4(input.Position, 1.0f);
    o.ClipPos    = mul(world, ViewProj);
    o.WorldPos   = input.Position;
    o.Normal     = normalize(input.Normal);
    o.UV         = input.UV;
    return o;
}

float4 StreetPS(StreetVSOut input) : SV_Target
{
    float3 N = normalize(input.Normal);
    float3 V = normalize(CameraPos.xyz - input.WorldPos);
    float3 L = normalize(-SunDir.xyz);
    float3 H = normalize(L + V);

    // Alap szin (sziirke aszfalt)
    float3 albedo = float3(0.14f, 0.13f, 0.12f);

    // Nedves aszfalt: sotetebb, simasabb
    float wet      = saturate(WetParams.x);
    float wetTime  = WetParams.w;
    albedo        *= lerp(1.0f, 0.60f, wet);
    float roughness= lerp(0.82f, 0.04f, wet * 0.9f);

    // Viztocsa normalmapping (egyszeru szinusz ripple)
    float2 puv    = input.WorldPos.xz * WetParams.y;
    float  ripple = sin(puv.x * 3.1f + wetTime * 2.0f)
                  * sin(puv.y * 2.7f + wetTime * 1.8f) * 0.5f + 0.5f;
    float  puddle = smoothstep(0.4f, 0.7f, ripple) * wet;
    N             = normalize(N + float3(puddle * 0.15f, 0.0f, puddle * 0.12f));

    // PBR napfeny
    float NdotL    = saturate(dot(N, L));
    float3 F0      = float3(0.04f, 0.04f, 0.04f);
    float D        = GGX_D(N, H, roughness);
    float3 F       = F0 + (1.0f - F0) * pow(1.0f - saturate(dot(H, V)), 5.0f);
    float3 diffuse = albedo * SunColor.rgb * SunColor.w * NdotL * (1.0f - F);
    float3 specular= F * D * SunColor.rgb * SunColor.w * NdotL;

    // Ambiens
    float3 ambient = albedo * float3(0.04f, 0.05f, 0.07f);

    // Pontfeny (utcai lampak)
    float3 ptLight = PointLightContrib(input.WorldPos, N) * albedo;

    // Viztocsa specular (erős tükrözodes nedves feluleten)
    specular *= lerp(1.0f, WetParams.z * 8.0f, puddle);

    // Neon visszaverodes a nedves feluleten
    float neonFlicker = saturate(sin(wetTime * NeonParams.y + NeonParams.w) * NeonParams.z + NeonParams.x);
    float3 neonRefl   = NeonColor.rgb * NeonColor.w * neonFlicker * puddle * 0.6f;

    float3 color = diffuse + ambient + specular + ptLight + neonRefl;

    // Fog
    float dist = length(CameraPos.xyz - input.WorldPos);
    float fog  = FogFactor(dist, input.WorldPos.y);
    color = lerp(color, FogColor.rgb, fog * RainIntensity.w);

    return float4(color, 1.0f);
}

// ===========================================================================
// 2.  EPULET / HOMLOKZAT
// ===========================================================================
struct BuildingVSOut
{
    float4 ClipPos   : SV_POSITION;
    float3 WorldPos  : TEXCOORD0;
    float3 Normal    : TEXCOORD1;
    float2 UV        : TEXCOORD2;
    float3 ObjPos    : TEXCOORD3;   // objektum-ter (ablak minta)
    float  Height    : TEXCOORD4;
};

BuildingVSOut BuildingVS(VSInput input)
{
    BuildingVSOut o;
    float4 world = float4(input.Position, 1.0f);
    o.ClipPos    = mul(world, ViewProj);
    o.WorldPos   = input.Position;
    o.Normal     = normalize(input.Normal);
    o.UV         = input.UV;
    o.ObjPos     = input.Position;
    o.Height     = input.Position.y;
    return o;
}

// Determinisztikus ablak minta (minden ablak egyedileg be/ki)
float WindowLit(float2 uv, float time)
{
    float2 cell = floor(uv * float2(6.0f, 12.0f));
    float  h    = hash21(cell);
    float  base = step(0.4f, h);           // ~60% ablak vilagos
    // Ritka villogas (1-2 ablak per epulet percenkent)
    float  flick = hash21(cell + float2(floor(time * 0.03f), 0.0f));
    return saturate(base + step(0.95f, flick) - step(0.98f, flick));
}

float4 BuildingPS(BuildingVSOut input) : SV_Target
{
    float3 N = normalize(input.Normal);
    float3 V = normalize(CameraPos.xyz - input.WorldPos);
    float3 L = normalize(-SunDir.xyz);
    float3 H = normalize(L + V);

    // Egyszeru beton / betapetas szin
    float3 albedo    = float3(0.55f, 0.52f, 0.48f);
    float  roughness = 0.75f;

    float NdotL    = saturate(dot(N, L));
    float3 F0      = float3(0.04f, 0.04f, 0.04f);
    float D        = GGX_D(N, H, roughness);
    float3 F       = F0 + (1.0f - F0) * pow(1.0f - saturate(dot(H, V)), 5.0f);
    float3 diffuse = albedo * SunColor.rgb * SunColor.w * NdotL;
    float3 ambient = albedo * float3(0.05f, 0.06f, 0.09f);
    float3 ptLight = PointLightContrib(input.WorldPos, N) * albedo;

    // Ablak glow (emissive)
    float2 facade = abs(N.z)>.5 ? input.WorldPos.xy : input.WorldPos.zy;
    float2 windowGrid=facade/float2(2.8,3.2);
    float2 local=frac(windowGrid);
    float2 footprint=max(fwidth(windowGrid),.001);
    float2 panes=smoothstep(.14-footprint,.14+footprint,local)
        *(1-smoothstep(.78-footprint,.78+footprint,local));
    float windowMask=panes.x*panes.y*(1-abs(N.y));
    float night=1-smoothstep(.02,.22,abs(SunDir.y));
    float lit=step(.42,hash21(floor(windowGrid)));
    float3 windowGlow=float3(1,.78,.48)*windowMask*lit*night*.65;
    diffuse=lerp(diffuse,diffuse*.18+float3(.035,.065,.085),windowMask);
    float3 neon=0;
    float3 color = diffuse + ambient + ptLight + windowGlow + neon;

    float dist = length(CameraPos.xyz - input.WorldPos);
    float fog  = FogFactor(dist, input.WorldPos.y);
    color = lerp(color, FogColor.rgb, fog * RainIntensity.w);

    return float4(color, 1.0f);
}

// ===========================================================================
// 3.  UVEG / ABLAK (atlatszó + SSR)
// ===========================================================================
struct GlassVSOut
{
    float4 ClipPos  : SV_POSITION;
    float3 WorldPos : TEXCOORD0;
    float3 Normal   : TEXCOORD1;
    float2 UV       : TEXCOORD2;
};

GlassVSOut GlassVS(VSInput input)
{
    GlassVSOut o;
    float4 world = float4(input.Position, 1.0f);
    o.ClipPos    = mul(world, ViewProj);
    o.WorldPos   = input.Position;
    o.Normal     = normalize(input.Normal);
    o.UV         = input.UV;
    return o;
}

struct GlassOutput
{
    float4 Color    : SV_Target0;
    float4 Geometry : SV_Target1;
};

GlassOutput GlassPS(GlassVSOut input)
{
    float3 N    = normalize(input.Normal);
    float3 V    = normalize(CameraPos.xyz - input.WorldPos);
    float  NdotV= saturate(dot(N, V));

    // Fresnel (Schlick)
    float3 F0 = float3(0.04f, 0.04f, 0.04f);
    float3 F  = F0 + (1.0f - F0) * pow(1.0f - NdotV, 5.0f);
    float  alpha = 0.07f + dot(F, float3(0.333f, 0.333f, 0.333f));

    // Specular napfeny
    float3 L = normalize(-SunDir.xyz);
    float3 H = normalize(L + V);
    float  D = pow(saturate(dot(N, H)), 256.0f) * 2.0f;
    float3 color = F * SunColor.rgb * SunColor.w * D;

    // Uveg kek arnyalat
    color += float3(0.05f, 0.07f, 0.14f) * (1.0f - alpha);

    GlassOutput o;
    o.Color    = float4(color, saturate(alpha));
    o.Geometry = float4(N, input.ClipPos.z / input.ClipPos.w);
    return o;
}
