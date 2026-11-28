// ===========================================================================
// Terrain.hlsl  –  Nyílt világ terep shader
// - Virtuális textúra (megatexture-szerű)  
// - 4-rétegű splat map blending
// - Meso-detail normál  
// - Tesszellálás (Hull/Domain shader)
// - Makro kavicsok, kövek, iszap
// ===========================================================================



#include "SceneMaterial.hlsli"
SamplerState TerrSamp : register(s0, space4);

cbuffer TerrainCB : register(b0, space4)
{
    float4x4 TerrViewProj;   // kamera VP mátrix (hozzáadva)
    float4 TerrainSize;        // xy=méter, z=height scale, w=height offset
    float4 TerrainLOD;         // x=patch méter, y=max dist, z=tess factor, w=lod bias
    float4 TerrainLayer[4];    // per-layer: x=tiling, y=roughness, z=metallic, w=blend sharpness
    float4 TerrainBlend;       // x=cliff steepness, y=snow height, z=wet threshold, w=erosion
};

Texture2D<float4> HeightMap   : register(t10);   // R16_UNORM magasság
Texture2D<float4> SplatMap    : register(t11);   // RGBA – 4 layer weight
Texture2D<float4> TerrainAlb0 : register(t12);   // réteg 0 albedo
Texture2D<float4> TerrainAlb1 : register(t13);   // réteg 1
Texture2D<float4> TerrainAlb2 : register(t14);   // réteg 2
Texture2D<float4> TerrainAlb3 : register(t15);   // réteg 3
Texture2D<float4> TerrainNrm0 : register(t16);
Texture2D<float4> TerrainNrm1 : register(t17);
Texture2D<float4> TerrainNrm2 : register(t18);
Texture2D<float4> TerrainNrm3 : register(t19);
SamplerState      TerrainSamp : register(s3);

// ---- Vertex shader (patch corner-ek) ----------------------------------------
struct TerrVSIn  { float3 Position : POSITION; float2 UV : TEXCOORD0; };
struct TerrHSIn  { float3 WorldPos : POSITION; float2 UV : TEXCOORD0; float TessFactor : TEXCOORD1; };

float CalcTessFactor(float3 worldPos)
{
    float dist = length(worldPos - CameraPosition.xyz);
    float tf   = TerrainLOD.z * (1.0f - saturate((dist - 4.0f) / max(TerrainLOD.y - 4.0f, 1.0f)));
    return max(1.0f, tf);
}

TerrHSIn TerrainVS(TerrVSIn input)
{
    TerrHSIn o;
    float2 uv    = input.UV;
    float  h     = HeightMap.SampleLevel(TerrainSamp, uv, 0).r;
    float3 world = float3(input.Position.x, h * TerrainSize.z + TerrainSize.w, input.Position.z);
    o.WorldPos   = mul(float4(world, 1.0f), Model).xyz;
    o.UV         = uv;
    o.TessFactor = CalcTessFactor(o.WorldPos);
    return o;
}

// ---- Hull Shader -----------------------------------------------------------
struct PatchConst
{
    float EdgeTess[4]   : SV_TessFactor;
    float InsideTess[2] : SV_InsideTessFactor;
};

PatchConst TerrainPatchConst(InputPatch<TerrHSIn, 4> patch, uint patchId : SV_PrimitiveID)
{
    PatchConst pc;
    float tf = (patch[0].TessFactor + patch[1].TessFactor + patch[2].TessFactor + patch[3].TessFactor) * 0.25f;
    pc.EdgeTess[0] = tf; pc.EdgeTess[1] = tf; pc.EdgeTess[2] = tf; pc.EdgeTess[3] = tf;
    pc.InsideTess[0] = tf; pc.InsideTess[1] = tf;
    return pc;
}

[domain("quad")]
[partitioning("fractional_even")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("TerrainPatchConst")]
[maxtessfactor(64.0f)]
TerrHSIn TerrainHS(InputPatch<TerrHSIn, 4> patch, uint i : SV_OutputControlPointID)
{
    return patch[i];
}

// ---- Domain Shader ---------------------------------------------------------
struct TerrDSOut
{
    float4 ClipPos  : SV_POSITION;
    float3 WorldPos : TEXCOORD0;
    float2 UV       : TEXCOORD1;
    float3 Normal   : NORMAL;
    float4 Weights  : TEXCOORD2;   // splat weights
};

[domain("quad")]
TerrDSOut TerrainDS(PatchConst pc, float2 domainUV : SV_DomainLocation,
                    const OutputPatch<TerrHSIn, 4> patch)
{
    // Bilineáris interpoláció a 4 patch-corner között
    float2 uv = lerp(lerp(patch[0].UV, patch[1].UV, domainUV.x),
                     lerp(patch[2].UV, patch[3].UV, domainUV.x), domainUV.y);

    // Magasságtérkép mintavétel
    float  h      = HeightMap.SampleLevel(TerrainSamp, uv, 0).r;
    float3 world  = lerp(lerp(patch[0].WorldPos, patch[1].WorldPos, domainUV.x),
                         lerp(patch[2].WorldPos, patch[3].WorldPos, domainUV.x), domainUV.y);
    world.y = h * TerrainSize.z + TerrainSize.w;

    // Normál számítás (central differences)
    float2 texel = 1.0f / float2(1024.0f, 1024.0f);
    float hL = HeightMap.SampleLevel(TerrainSamp, uv + float2(-texel.x, 0), 0).r;
    float hR = HeightMap.SampleLevel(TerrainSamp, uv + float2( texel.x, 0), 0).r;
    float hD = HeightMap.SampleLevel(TerrainSamp, uv + float2(0, -texel.y), 0).r;
    float hU = HeightMap.SampleLevel(TerrainSamp, uv + float2(0,  texel.y), 0).r;
    float3 normal = normalize(float3((hL - hR) * TerrainSize.z * 0.5f / texel.x,
                                     1.0f,
                                     (hD - hU) * TerrainSize.z * 0.5f / texel.y));

    // Splat weights
    float4 weights = SplatMap.SampleLevel(TerrainSamp, uv, 0);
    // Meredekség alapján szikla-blending
    float steepness = 1.0f - saturate(normal.y);
    weights.b = max(weights.b, saturate((steepness - TerrainBlend.x) * 8.0f));
    // Renormalizálás
    float sumW = weights.r + weights.g + weights.b + weights.a;
    weights /= max(sumW, 0.001f);

    TerrDSOut o;
    o.ClipPos  = mul(float4(world, 1.0f), TerrViewProj);
    o.WorldPos = world;
    o.UV       = uv;
    o.Normal   = normal;
    o.Weights  = weights;
    return o;
}

// ---- Pixel shader ----------------------------------------------------------

// Normál dekódolás DXT5nm-ből
float3 UnpackNormal(float4 packed)
{
    float3 n;
    n.xy = packed.wy * 2.0f - 1.0f;
    n.z  = sqrt(saturate(1.0f - dot(n.xy, n.xy)));
    return n;
}

// Magasság-alapú blending (éltetőbb határok)
float3 HeightBlend(float3 c0, float h0, float3 c1, float h1, float w0, float w1)
{
    float blend = max(w0 + h0, w1 + h1) - 0.2f;
    float a0    = max(w0 + h0 - blend, 0.0f);
    float a1    = max(w1 + h1 - blend, 0.0f);
    return (c0 * a0 + c1 * a1) / max(a0 + a1, 0.001f);
}

struct TerrOut { float4 Color : SV_Target0; float4 Geometry : SV_Target1; };

TerrOut TerrainPS(TerrDSOut input)
{
    float3 N = normalize(input.Normal);
    float3 L = normalize(-LightDir.xyz);
    float3 V = normalize(CameraPosition.xyz - input.WorldPos);

    // Rétegek UV-ja (eltérő tiling)
    float2 uv0 = input.UV * TerrainLayer[0].x;
    float2 uv1 = input.UV * TerrainLayer[1].x;
    float2 uv2 = input.UV * TerrainLayer[2].x;
    float2 uv3 = input.UV * TerrainLayer[3].x;

    // Meso detail UV (közel részlet)
    float2 mesoUV = input.WorldPos.xz * 0.4f;

    // Albedo mintavétel
    float3 alb0 = TerrainAlb0.Sample(TerrainSamp, uv0).rgb;
    float3 alb1 = TerrainAlb1.Sample(TerrainSamp, uv1).rgb;
    float3 alb2 = TerrainAlb2.Sample(TerrainSamp, uv2).rgb;
    float3 alb3 = TerrainAlb3.Sample(TerrainSamp, uv3).rgb;

    // Normál mintavétel
    float3 n0 = UnpackNormal(TerrainNrm0.Sample(TerrainSamp, uv0));
    float3 n1 = UnpackNormal(TerrainNrm1.Sample(TerrainSamp, uv1));
    float3 n2 = UnpackNormal(TerrainNrm2.Sample(TerrainSamp, uv2));
    float3 n3 = UnpackNormal(TerrainNrm3.Sample(TerrainSamp, uv3));

    // Összekevert albedo és normál
    float4 w = input.Weights;
    float3 albedo = alb0 * w.r + alb1 * w.g + alb2 * w.b + alb3 * w.a;
    float3 tn     = normalize(n0 * w.r + n1 * w.g + n2 * w.b + n3 * w.a);

    // TBN mátrix az objektum normálra
    float3 T  = normalize(cross(float3(0, 1, 0), N));
    float3 B  = cross(N, T);
    float3 worldN = normalize(T * tn.x + B * tn.z + N * tn.y);

    // Roughness / Metallic
    float roughness = TerrainLayer[0].y * w.r + TerrainLayer[1].y * w.g
                    + TerrainLayer[2].y * w.b + TerrainLayer[3].y * w.a;
    float metallic  = TerrainLayer[0].z * w.r + TerrainLayer[1].z * w.g
                    + TerrainLayer[2].z * w.b + TerrainLayer[3].z * w.a;

    // Nedvesség (eső után)
    float wet = saturate((TerrainBlend.z - 0.3f) * 3.0f);
    albedo   *= lerp(1.0f, 0.65f, wet);
    roughness = lerp(roughness, 0.08f, wet * 0.6f);

    // PBR diffúz + specular
    float NdotL  = saturate(dot(worldN, L));
    float3 F0    = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 diffuse  = albedo * (1.0f - metallic) * LightColor.rgb * LightColor.w * NdotL;
    float3 ambient  = albedo * float3(0.07f, 0.09f, 0.07f) * kSkyDiffuseScale;

    float3 H  = normalize(L + V);
    float alpha = roughness * roughness;
    float D = alpha * alpha / (3.14159f * pow(saturate(dot(worldN, H)) * (alpha * alpha - 1.0f) + 1.0f, 2.0f));
    float3 specular = F0 * D * LightColor.rgb * LightColor.w * NdotL * 0.25f;

    float3 color = diffuse + ambient + specular;

    TerrOut o;
    o.Color    = float4(color, 1.0f);
    o.Geometry = float4(worldN, input.ClipPos.z / input.ClipPos.w);
    return o;
}
