// ===========================================================================
// SSAO.hlsl  –  Screen Space Ambient Occlusion (GTA VI minőségű)
// HBAO+ közelítés: félkör-mintavételezés normál-orientált kernellel,
// kék zaj rotáció, bilaterális blur, temporal stabilizálás
// Saját RS: b0, space7
// ===========================================================================

cbuffer SSAOCB : register(b0, space7)
{
    float4x4 Proj;         // projekciós mátrix
    float4x4 InvProj;      // inverz projekció (view-space pozíció)
    float4x4 ProjView;     // teljes VP (világ-tér újrakonstruáláshoz)
    float4   AOParams;     // x=radius(view), y=bias, z=intensity, w=sampleCount
    float4   NoiseParams;  // x=noiseScale, y=time (temporal), z=unused, w=unused
    float4   Viewport;     // xy=size(px), zw=invSize
};

Texture2D<float>  DepthTex   : register(t0, space7);  // scene depth R32
Texture2D<float4> NormalTex  : register(t1, space7);  // view-space normals GBuf
Texture2D<float4> NoiseTex   : register(t2, space7);  // 4x4 kék-zaj tile
Texture2D<float>  AOHistory  : register(t3, space7);  // előző frame AO (TAO)
SamplerState LinearWrap  : register(s0, space7);
SamplerState PointClamp  : register(s1, space7);

// ---- Segédfüggvények -------------------------------------------------------

float3 ReconstructViewPos(float2 uv, float depth)
{
    float4 clip = float4(uv * 2.0f - 1.0f, depth, 1.0f);
    clip.y = -clip.y;
    float4 view = mul(clip, InvProj);
    return view.xyz / view.w;
}

// Teljes kék-zajból vett véletlenszerű forgás (temporal jitter is)
float2x2 GetRotation(float2 uv)
{
    float2 noiseUV = uv * NoiseParams.x + float2(NoiseParams.y * 0.1f, 0.0f);
    float  angle   = NoiseTex.SampleLevel(LinearWrap, noiseUV, 0).r * 6.28318f;
    float  c = cos(angle), s = sin(angle);
    return float2x2(c, -s, s, c);
}

// Fibonacci spirál kernel (egyenletes félkör mintavételezés)
static const int kMaxSamples = 32;

float2 FibonacciDisk(int i, int n)
{
    float r   = sqrt((float)(i + 0.5f) / (float)n);
    float phi = 2.39996323f * (float)i;  // arany szög
    return float2(r * cos(phi), r * sin(phi));
}

// ---- SSAO fő pass ----------------------------------------------------------

float4 SSAOPS(float4 sv : SV_Position) : SV_Target
{
    float2 uv    = sv.xy * Viewport.zw;
    float  depth = DepthTex.SampleLevel(PointClamp, uv, 0).r;
    if (depth >= 0.9999f) return float4(1,1,1,1);  // ég: AO=1

    float3 P = ReconstructViewPos(uv, depth);  // view-space pozíció
    float3 N = NormalTex.SampleLevel(PointClamp, uv, 0).xyz * 2.0f - 1.0f;
    N        = normalize(N);

    float  radius     = AOParams.x;
    float  bias       = AOParams.y;
    int    nSamples   = (int)clamp(AOParams.w, 4.0f, (float)kMaxSamples);
    float2x2 rot      = GetRotation(uv);

    float occlusion = 0.0f;

    [loop]
    for (int i = 0; i < nSamples; ++i)
    {
        // Fibonacci mintavétel + forgatás
        float2 disk  = FibonacciDisk(i, nSamples);
        float2 rDisk = mul(disk, rot);

        // Félkör: mintavétel a normál felőli oldalon
        float3 sampleDir;
        sampleDir.xy = rDisk;
        sampleDir.z  = sqrt(max(0.0f, 1.0f - dot(sampleDir.xy, sampleDir.xy)));
        // Normál félkörbe forgatás
        float3 T    = normalize(float3(N.y, -N.x, 0.0f));
        float3 B    = cross(N, T);
        float3 sDir = sampleDir.x * T + sampleDir.y * B + sampleDir.z * N;

        float3 sampleP = P + sDir * radius;

        // Visszavetítés UV-ra
        float4 sClip   = mul(float4(sampleP, 1.0f), Proj);
        float2 sUV     = (sClip.xy / sClip.w) * 0.5f + 0.5f;
        sUV.y          = 1.0f - sUV.y;

        if (any(sUV < 0.0f) || any(sUV > 1.0f)) continue;

        float  sDepth  = DepthTex.SampleLevel(PointClamp, sUV, 0).r;
        float3 sPos    = ReconstructViewPos(sUV, sDepth);

        // Összehasonlítás: elzárja-e?
        float rangeCheck = smoothstep(0.0f, 1.0f, radius / max(abs(P.z - sPos.z), 1e-5f));
        float contrib    = step(sPos.z + bias, P.z) * rangeCheck;
        occlusion       += contrib;
    }

    occlusion = 1.0f - (occlusion / (float)nSamples) * AOParams.z;
    occlusion = saturate(occlusion);

    // Temporal blending (egyszerűsített TAO)
    float prevAO = AOHistory.SampleLevel(LinearWrap, uv, 0).r;
    occlusion    = lerp(prevAO, occlusion, 0.15f);  // alpha=0.15 → ~7 frame stabilizálás

    return float4(occlusion, occlusion, occlusion, 1.0f);
}

// ---- Bilaterális blur (depth-aware) ----------------------------------------

float4 SSAOBlurPS(float4 sv : SV_Position) : SV_Target
{
    float2 uv     = sv.xy * Viewport.zw;
    float  cDepth = DepthTex.SampleLevel(PointClamp, uv, 0).r;

    float  ao     = 0.0f;
    float  weight = 0.0f;

    static const int kBlurR = 3;
    [unroll]
    for (int x = -kBlurR; x <= kBlurR; ++x)
    [unroll]
    for (int y = -kBlurR; y <= kBlurR; ++y)
    {
        float2 offset  = float2(x, y) * Viewport.zw;
        float2 sUV     = uv + offset;
        float  sDepth  = DepthTex.SampleLevel(PointClamp, sUV, 0).r;
        float  sAO     = NoiseTex.SampleLevel(LinearWrap, sUV, 0).r; // AO-t temp-ként tároljuk
        float  depthW  = exp(-abs(sDepth - cDepth) * 200.0f);  // depth-aware súly
        float  spatialW= exp(-(x*x + y*y) * 0.5f);
        float  w       = depthW * spatialW;
        ao    += sAO * w;
        weight += w;
    }

    ao /= max(weight, 1e-6f);
    return float4(ao, ao, ao, 1.0f);
}

// ---- Triviális fullscreen VS -----------------------------------------------
float4 SSAOFullscreenVS(uint id : SV_VertexID) : SV_Position
{
    float2 uv  = float2((id & 1u) ? 2.0f : 0.0f, (id & 2u) ? 2.0f : 0.0f);
    return float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
}
