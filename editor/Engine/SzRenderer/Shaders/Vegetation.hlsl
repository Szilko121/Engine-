// ===========================================================================
// Vegetation.hlsl  –  Növényzet shader (fák, bokrok, fű)
// Alpha clip + kétoldalas, szélanimáció, subsurface scattering,
// LOD átmenet, ground contact árnyék
// ===========================================================================



#include "SceneMaterial.hlsli"
SamplerState VegSamp : register(s0, space5);

cbuffer VegetationCB : register(b0, space5)
{
    float4x4 VegViewProj;    // kamera VP mátrix (hozzáadva)
    float4 WindParams;    // xy=irány, z=erő, w=idő
    float4 WindGusts;     // x=gust frekvencia, y=gust erő, z=turbulencia, w=swaying
    float4 FoliageColor;  // xyz=tint szín, w=SSS intenzitás
    float4 FoliageLOD;    // x=lod0 dist, y=lod1 dist, z=billboard dist, w=alpha ref
};

// ---- Szélanimáció ---------------------------------------------------------

// Globális törzsrezgés
float3 TrunkSway(float3 worldPos, float3 objectCenter, float time)
{
    float2 wind    = WindParams.xy;
    float  strength= WindParams.z;
    float  gust    = sin(time * WindGusts.x + dot(objectCenter.xz, float2(0.73f, 0.37f)));
    gust           = gust * 0.5f + 0.5f;
    float  total   = strength * (1.0f + gust * WindGusts.y);

    float2 offset  = wind * total * WindGusts.w;
    float  height  = max(0.0f, worldPos.y - objectCenter.y);
    float  flex    = height * height * 0.03f;
    return float3(offset.x, 0.0f, offset.y) * flex;
}

// Levél fluttering (ágak/levelek)
float3 LeafFlutter(float3 localPos, float3 worldPos, float time)
{
    float phase  = dot(worldPos, float3(0.113f, 0.0f, 0.071f)) + time * 0.4f;
    float2 noise = float2(sin(phase * 1.3f + localPos.x), cos(phase * 1.7f + localPos.z));
    float flutter= (noise.x + noise.y) * 0.5f;
    float gust   = sin(time * WindGusts.x * 2.5f + phase) * WindGusts.z;
    float strength = WindParams.z * (0.3f + abs(flutter) * 0.7f + abs(gust) * 0.4f);
    return float3(WindParams.x, 0.0f, WindParams.y) * strength * 0.08f
           + localPos * (flutter * 0.012f);
}

// ---- Vertex struktúrák ----------------------------------------------------
struct VegVSIn
{
    float3 Position   : POSITION;
    float3 Normal     : NORMAL;
    float2 UV         : TEXCOORD0;
    float4 VertexColor: COLOR0;    // r=sway mask, g=flutter mask, b=subsurface, a=alpha
    float3 ObjectPos  : TEXCOORD1; // object space center (instance adat)
};

struct VegVSOut
{
    float4 ClipPos    : SV_POSITION;
    float3 WorldPos   : TEXCOORD0;
    float3 Normal     : NORMAL;
    float2 UV         : TEXCOORD1;
    float3 VertexColor: COLOR0;
    float  SubSurface : TEXCOORD2;
    float  Alpha      : TEXCOORD3;
    float  LodBlend   : TEXCOORD4;
};

// ---- Vertex shader ---------------------------------------------------------
VegVSOut VegetationVS(VegVSIn input)
{
    float time      = WindParams.w;
    float3 worldPos = mul(float4(input.Position, 1.0f), Model).xyz;

    // Levelek animációja
    float flutterMask = input.VertexColor.g;
    float swayMask    = input.VertexColor.r;
    float3 objectCenter = mul(float4(0.0f, 0.0f, 0.0f, 1.0f), Model).xyz;

    float3 sway    = TrunkSway(worldPos, objectCenter, time) * swayMask;
    float3 flutter = LeafFlutter(input.Position, worldPos, time) * flutterMask;
    worldPos      += sway + flutter;

    VegVSOut o;
    o.WorldPos   = worldPos;
    o.Normal     = mul(input.Normal, (float3x3)NormalMatrix);
    o.UV         = input.UV;
    o.VertexColor= input.VertexColor.rgb;
    o.SubSurface = input.VertexColor.b;
    o.Alpha      = input.VertexColor.a;
    o.ClipPos    = mul(float4(worldPos, 1.0f), VegViewProj);

    // LOD átmenet távolság alapján
    float dist  = length(worldPos - CameraPosition.xyz);
    o.LodBlend  = 1.0f - smoothstep(FoliageLOD.x, FoliageLOD.y, dist);
    return o;
}

// ---- Pixel shader ---------------------------------------------------------
// Fő növényzet PS (kétoldalas, alpha clip)
struct VegOutput
{
    float4 Color    : SV_Target0;
    float4 Geometry : SV_Target1;
};

VegOutput VegetationPS(VegVSOut input, bool isFront : SV_IsFrontFace)
{
    // Alpha vágás
    float alpha = input.Alpha * SampleMaterial(input.UV,
                    MaterialAtlas.x, MaterialAtlas.y, false).r; // alpha textúra
    clip(alpha - FoliageLOD.w);  // alpha reference (pl. 0.33)

    float3 N = normalize(input.Normal);
    if (!isFront) N = -N;  // kétoldalas: hátsó felőli normál megfordítása

    float3 L = normalize(-LightDir.xyz);
    float3 V = normalize(CameraPosition.xyz - input.WorldPos);

    // Fő szín (albedo tinta)
    float3 albedo = SampleMaterial(input.UV, MaterialAtlas.x, MaterialAtlas.y, true).rgb;
    albedo *= input.VertexColor * FoliageColor.xyz;

    // Levél-szórás (Subsurface)
    float  wrapped   = max(0.0f, dot(-N, L) + 0.7f) / 1.7f;
    float3 sss       = albedo * LightColor.rgb * wrapped * input.SubSurface * FoliageColor.w;

    // Diffúz (wrap lighting levelekhez)
    float  wrapDiff  = saturate((dot(N, L) + 0.5f) / 1.5f);
    float3 diffuse   = albedo * LightColor.rgb * LightColor.w * wrapDiff;

    // Ambiens
    float3 ambient   = albedo * float3(0.1f, 0.14f, 0.09f) * kSkyDiffuseScale;

    // Specular (levelek fényes felülete)
    float3 H         = normalize(L + V);
    float  spec      = pow(saturate(dot(N, H)), 24.0f) * 0.08f;
    float3 specular  = LightColor.rgb * LightColor.w * spec;

    float3 color = diffuse + ambient + sss + specular;

    // LOD simítás (átmenet alacsonyabb részletezésbe)
    color = lerp(color * 0.5f, color, input.LodBlend);

    VegOutput o;
    o.Color    = float4(color, 1.0f);
    o.Geometry = float4(N, input.ClipPos.z / input.ClipPos.w);
    return o;
}

// ---- Fű billboard vertex shader ------------------------------------------
struct GrassVSIn
{
    float3 Position  : POSITION;
    float2 UV        : TEXCOORD0;
    float3 BladeBase : TEXCOORD1;   // fű tő pozíció
    float2 BladeDir  : TEXCOORD2;   // irányvektora
    float  Height    : TEXCOORD3;
};

struct GrassVSOut
{
    float4 ClipPos  : SV_POSITION;
    float3 WorldPos : TEXCOORD0;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD1;
    float  Mask     : TEXCOORD2;    // 0 = tő, 1 = csúcs (animáció súly)
};

GrassVSOut GrassVS(GrassVSIn input)
{
    float time     = WindParams.w;
    float3 base    = mul(float4(input.BladeBase, 1.0f), Model).xyz;

    // Fű hullámzás
    float phase    = dot(base.xz, float2(0.5f, 0.37f));
    float windX    = sin(time * 1.2f + phase) * 0.5f + sin(time * 2.3f + phase) * 0.25f;
    float windZ    = cos(time * 1.0f + phase) * 0.5f + cos(time * 1.9f + phase) * 0.25f;
    float2 windOff = float2(windX, windZ) * WindParams.z * input.UV.y; // csak a csúcs mozog

    float3 worldPos = base + float3(input.Position.x, input.Height * input.UV.y, input.Position.z)
                    + float3(windOff.x, 0.0f, windOff.y);

    // Fű normál felfelé mutat kissé a csúcs felé
    float3 N = normalize(float3(windOff.x * 0.5f, 1.0f, windOff.y * 0.5f));

    GrassVSOut o;
    o.WorldPos = worldPos;
    o.Normal   = N;
    o.UV       = input.UV;
    o.Mask     = input.UV.y;
    o.ClipPos  = mul(float4(worldPos, 1.0f), VegViewProj);
    return o;
}

float4 GrassPS(GrassVSOut input, bool isFront : SV_IsFrontFace) : SV_Target
{
    float3 N = normalize(input.Normal);
    if (!isFront) N = -N;

    float3 L  = normalize(-LightDir.xyz);
    float  wl = saturate((dot(N, L) + 0.6f) / 1.6f);
    float3 albedo = lerp(float3(0.09f, 0.14f, 0.04f), float3(0.17f, 0.26f, 0.07f), input.Mask);
    albedo *= Foliage.xyz;

    // SSS a napfénnyel szemben
    float sss = max(0.0f, dot(-N, L)) * 0.35f;
    float3 color = albedo * (LightColor.rgb * LightColor.w * wl + float3(0.05f, 0.09f, 0.03f))
                 + albedo * LightColor.rgb * sss;

    // Alpha at tő
    float a = input.Mask * 0.9f + 0.1f;
    clip(a - 0.12f);

    return float4(color, a);
}
