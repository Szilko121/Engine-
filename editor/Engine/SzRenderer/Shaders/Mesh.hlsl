// SzEngine Next - F0/F1 viewport shading: Lambert + hemisphere ambient.
// This is a placeholder for the scene view until the PBR/IBL pipeline of phase F3 replaces it.
// Matrices are column-major (default HLSL packing), uploaded straight from sz::Mat4.

cbuffer FrameCB : register(b0)
{
    float4x4 gViewProj;
    float4   gCameraPos;
    float4   gLightDir;       // xyz: direction TOWARD the light
    float4   gLightColor;     // linear rgb * intensity
    float4   gAmbientSky;     // linear
    float4   gAmbientGround;  // linear
};

cbuffer ObjectCB : register(b1)
{
    float4x4 gWorld;
    float4x4 gNormalMat;
    float4   gColor;          // sRGB base color (display-space for PSColor)
};

struct MeshVSIn  { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
struct MeshVSOut { float4 pos : SV_Position; float3 nrm : NORMAL; float3 wpos : TEXCOORD1; };

MeshVSOut VSMesh(MeshVSIn i)
{
    MeshVSOut o;
    float4 w = mul(gWorld, float4(i.pos, 1.0));
    o.pos  = mul(gViewProj, w);
    o.nrm  = mul((float3x3)gNormalMat, i.nrm);
    o.wpos = w.xyz;
    return o;
}

float3 SrgbToLinear(float3 c) { return pow(max(c, 0.0), 2.2); }
float3 LinearToSrgb(float3 c) { return pow(saturate(c), 1.0 / 2.2); }

float4 PSMesh(MeshVSOut i) : SV_Target
{
    float3 n      = normalize(i.nrm);
    float3 albedo = SrgbToLinear(gColor.rgb);
    float  ndl    = saturate(dot(n, gLightDir.xyz));
    float3 hemi   = lerp(gAmbientGround.rgb, gAmbientSky.rgb, n.y * 0.5 + 0.5);
    float3 col    = albedo * (hemi + gLightColor.rgb * ndl);
    return float4(LinearToSrgb(col), 1.0);
}

float4 PSColor(MeshVSOut i) : SV_Target { return float4(gColor.rgb, 1.0); }

struct LineVSIn  { float3 pos : POSITION; float4 col : COLOR; };
struct LineVSOut { float4 pos : SV_Position; float4 col : COLOR; };

LineVSOut VSLine(LineVSIn i)
{
    LineVSOut o;
    o.pos = mul(gViewProj, float4(i.pos, 1.0));
    o.col = i.col;
    return o;
}

float4 PSLine(LineVSOut i) : SV_Target { return i.col; }
