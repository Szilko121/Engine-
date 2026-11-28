// ===========================================================================
// SSR.hlsl  –  Screen Space Reflections (GTA VI stílusú)
// Hierarchikus ray-march + mipmap cone trace + temporal stabilizálás
// Saját cbuffer: b0, space8
// ===========================================================================

cbuffer SSRCB : register(b0, space8)
{
    float4x4 Proj;         // projekciós mátrix
    float4x4 InvProj;      // inverz projekció
    float4x4 View;         // view mátrix
    float4x4 InvView;      // inverz view
    float4x4 PrevVP;       // előző frame VP (TAA reprojekció)
    float4   SSRParams;    // x=maxSteps, y=stepSize, z=thickness, w=fadeEdge
    float4   SSRQuality;   // x=mipOffset, y=jitter, z=maxRoughness, w=temporal
    float4   Viewport;     // xy=size, zw=invSize
};

Texture2D<float4> SceneColor   : register(t0, space8);  // HDR scene
Texture2D<float>  DepthTex     : register(t1, space8);  // scene depth
Texture2D<float4> NormalRough  : register(t2, space8);  // xyz=normal, w=roughness
Texture2D<float4> PrevFrame    : register(t3, space8);  // előző frame szín (TAR)
SamplerState LinearClamp : register(s0, space8);
SamplerState PointClamp  : register(s1, space8);

// ---- Segédfüggvények -------------------------------------------------------

float3 ReconstructViewPos(float2 uv, float depth)
{
    float4 clip = float4(uv * 2.0f - 1.0f, depth, 1.0f);
    clip.y = -clip.y;
    float4 view = mul(clip, InvProj);
    return view.xyz / view.w;
}

float2 ViewToScreen(float3 viewPos)
{
    float4 clip = mul(float4(viewPos, 1.0f), Proj);
    float2 ndc  = clip.xy / clip.w;
    return ndc * float2(0.5f, -0.5f) + 0.5f;
}

// Interleaved gradient noise (Jimenez 2014)
float IGNoise(float2 pixel, float frame)
{
    float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(pixel + frame * float2(5.588238f, 3.5281f), magic.xy)));
}

// ---- SSR Ray March ---------------------------------------------------------

struct SSRResult
{
    float3 Color;    // visszavert szín
    float  Hit;      // 0..1 hit confidence
    float2 HitUV;    // hit UV koordináta
};

SSRResult RayMarch(float3 rayOriginV, float3 rayDirV, float2 uv, float2 pixel)
{
    SSRResult result;
    result.Color = 0.0f;
    result.Hit   = 0.0f;
    result.HitUV = uv;

    int   maxSteps    = (int)SSRParams.x;
    float stepSize    = SSRParams.y;
    float thickness   = SSRParams.z;

    // Jitter (kék zaj)
    float jitter = IGNoise(pixel, SSRQuality.y) * stepSize;
    float3 step  = rayDirV * stepSize;
    float3 pos   = rayOriginV + rayDirV * jitter;

    [loop]
    for (int i = 0; i < maxSteps; ++i)
    {
        pos += step;

        // Projekció UV-ra
        float2 sUV = ViewToScreen(pos);
        if (any(sUV < 0.0f) || any(sUV > 1.0f)) break;

        float sceneDepth = DepthTex.SampleLevel(PointClamp, sUV, 0).r;
        float3 scenePos  = ReconstructViewPos(sUV, sceneDepth);

        // Mélységösszehasonlítás
        float delta = pos.z - scenePos.z;
        if (delta > 0.0f && delta < thickness)
        {
            // Bináris keresés a pontosabb találatért
            float3 bestPos = pos;
            float3 backStep = step * 0.5f;
            [unroll]
            for (int j = 0; j < 4; ++j)
            {
                float2 bUV    = ViewToScreen(bestPos);
                float  bDepth = DepthTex.SampleLevel(PointClamp, bUV, 0).r;
                float3 bPos   = ReconstructViewPos(bUV, bDepth);
                if (bestPos.z > bPos.z)
                    bestPos -= backStep;
                else
                    bestPos += backStep;
                backStep *= 0.5f;
            }

            float2 hitUV = ViewToScreen(bestPos);
            // Mip-szint a távolság és simaság alapján
            float  mip   = SSRQuality.x + log2(1.0f + length(step) * (float)i * 0.5f);
            float3 refl  = SceneColor.SampleLevel(LinearClamp, hitUV, mip).rgb;

            // Élfágyás
            float2 fade  = abs(hitUV * 2.0f - 1.0f);
            float  edge  = 1.0f - smoothstep(1.0f - SSRParams.w, 1.0f, max(fade.x, fade.y));

            result.Color = refl;
            result.Hit   = edge;
            result.HitUV = hitUV;
            return result;
        }
    }
    return result;
}

// ---- SSR Pixel Shader ------------------------------------------------------

float4 SSRPS(float4 sv : SV_Position) : SV_Target
{
    float2 pixel = sv.xy;
    float2 uv    = pixel * Viewport.zw;

    float  depth   = DepthTex.SampleLevel(PointClamp, uv, 0).r;
    if (depth >= 0.9999f) return float4(0,0,0,0);

    float4 nr      = NormalRough.SampleLevel(PointClamp, uv, 0);
    float3 N_view  = normalize(nr.xyz * 2.0f - 1.0f);
    float  roughness = nr.w;

    // Csak sima felületek kapnak SSR (pl. aszfalt, üveg, óceán)
    if (roughness > SSRQuality.z) return float4(0,0,0,0);

    float3 P_view = ReconstructViewPos(uv, depth);
    float3 V_view = normalize(-P_view);  // view-tér nézeti irány

    // Tükrözési irány
    float3 R_view = normalize(reflect(-V_view, N_view));

    SSRResult hit = RayMarch(P_view, R_view, uv, pixel);

    // Roughness alapú elhalványítás (Fresnel közelítés)
    float fresnel  = pow(1.0f - saturate(dot(V_view, N_view)), 5.0f);
    float strength = hit.Hit * fresnel * (1.0f - roughness * roughness);

    // Temporal accumulation (reprojekció)
    if (SSRQuality.w > 0.0f && hit.Hit > 0.0f)
    {
        float4 worldPos   = mul(float4(P_view, 1.0f), InvView);
        float4 prevClip   = mul(worldPos, PrevVP);
        float2 prevUV     = (prevClip.xy / prevClip.w) * float2(0.5f, -0.5f) + 0.5f;
        if (all(prevUV >= 0.0f) && all(prevUV <= 1.0f))
        {
            float3 prevRefl = PrevFrame.SampleLevel(LinearClamp, prevUV, 0).rgb;
            hit.Color = lerp(prevRefl, hit.Color, 0.2f);
        }
    }

    return float4(hit.Color * strength, strength);
}

// ---- Fullscreen VS ---------------------------------------------------------

float4 SSRFullscreenVS(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id & 1u) ? 2.0f : 0.0f, (id & 2u) ? 2.0f : 0.0f);
    return float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
}
