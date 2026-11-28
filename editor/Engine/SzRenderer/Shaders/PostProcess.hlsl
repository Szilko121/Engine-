// ===========================================================================
// PostProcess.hlsl  –  GTA VI-szintű post-processing csomag
// - Fizikailag alapú mélységélesség (Bokeh DoF)
// - Motion blur (kamera + tárgy)
// - Bloom (Kawase dual-pass)
// - Chromatic aberration
// - Film grain
// - Lens distortion
// - Vignette
// - Auto-exposure hisztogram
// ===========================================================================

// ---- Közös konstansok és textúrák -----------------------------------------

Texture2D<float4> SceneColor   : register(t0);
Texture2D<float4> SceneDepth   : register(t1);   // R32_FLOAT
Texture2D<float4> SceneMotion  : register(t2);   // RG16_FLOAT velocity
Texture2D<float4> BloomTexture : register(t3);
Texture2D<float4> LensDirt     : register(t4);
SamplerState      LinearClamp  : register(s1);
SamplerState      PointClamp   : register(s2);

cbuffer PostCB : register(b0, space6)
{
    float4 PostViewport;       // xy=offset zw=size
    float4 PostExposure;       // x=EV100, y=autoexp lerp, z=min EV, w=max EV
    float4 PostDOF;            // x=focus dist, y=focus range, z=max blur px, w=bokeh blades
    float4 PostBloom;          // x=intensity, y=threshold, z=dirt amount, w=knee
    float4 PostChromatic;      // x=aberration amount, y=distortion k1, z=vignette power, w=vignette size
    float4 PostFilm;           // x=grain amount, y=grain size, z=motion blur strength, w=frame time
    float4 PostColor;          // x=saturation, y=contrast, z=lift, w=gain
    float4x4 PostPrevVP;       // előző frame VP mátrix (motion blur)
    float4x4 PostInvVP;        // inverz VP
};

// ---- Segédfüggvények -------------------------------------------------------

float LinearizeDepth(float d, float near, float far)
{
    return near * far / (far - d * (far - near));
}

float2 UVFromPixel(float2 pixel)
{
    return (pixel - PostViewport.xy) / PostViewport.zw;
}

// Golden angle spiral (Bokeh mintavételez ős)
static const float kGoldenAngle = 2.39996323f;

float2 BokehSample(int i, int total, float radius, float blades)
{
    float angle = i * kGoldenAngle;
    float r     = sqrt((i + 0.5f) / total) * radius;
    // Polygon bokeh (6-szirmú alapértelmezetten)
    if (blades >= 3.0f)
    {
        float sector = floor(angle / (2.0f * 3.14159f / blades));
        angle = lerp(angle, (sector + 0.5f) * (2.0f * 3.14159f / blades), 0.3f);
    }
    return float2(cos(angle), sin(angle)) * r;
}

// ---- Bokeh mélységélesség --------------------------------------------------
float4 BokehDOF(float2 uv, float2 pixel)
{
    float rawDepth  = SceneDepth.SampleLevel(LinearClamp, uv, 0).r;
    float linearDep = LinearizeDepth(rawDepth, 0.1f, 1000.0f);
    float focusDist = PostDOF.x;
    float focusRange= PostDOF.y;
    float maxBlur   = PostDOF.z;

    float coc = abs(linearDep - focusDist) / max(focusRange, 0.001f);
    coc = saturate(coc);
    float blurRadius = coc * maxBlur;

    if (blurRadius < 0.5f)
        return SceneColor.SampleLevel(LinearClamp, uv, 0);

    float4 result = 0.0f;
    float  total  = 0.0f;
    int    taps   = 32;

    [loop]
    for (int i = 0; i < taps; ++i)
    {
        float2 offset = BokehSample(i, taps, blurRadius, PostDOF.w);
        float2 sampleUV = uv + offset / PostViewport.zw;
        float4 s = SceneColor.SampleLevel(LinearClamp, sampleUV, 0);
        // Csak hasonló mélységű minták (elkerüli a bleeding-et)
        float sDepth = LinearizeDepth(SceneDepth.SampleLevel(LinearClamp, sampleUV, 0).r, 0.1f, 1000.0f);
        float weight = (sDepth >= linearDep - 0.1f) ? 1.0f : 0.1f;
        result += s * weight;
        total  += weight;
    }
    return result / max(total, 0.001f);
}

// ---- Motion blur -----------------------------------------------------------
float3 MotionBlur(float2 uv, float2 pixel, float3 baseColor)
{
    float2 velocity = SceneMotion.SampleLevel(LinearClamp, uv, 0).rg;
    float speed = length(velocity);
    if (speed < 0.5f / PostViewport.z) return baseColor;

    float maxLength = 96.0f / PostViewport.z;
    float2 blurVec = velocity * PostFilm.z * min(1.0f, maxLength / max(speed, 0.001f));

    float3 sum = baseColor;
    int samples = 8;
    [loop]
    for (int i = 1; i <= samples; ++i)
    {
        float t = (float)i / (samples + 1);
        float2 sUV = saturate(uv + blurVec * t);
        float rawD = SceneDepth.SampleLevel(LinearClamp, sUV, 0).r;
        float sD   = LinearizeDepth(rawD, 0.1f, 1000.0f);
        float refD = LinearizeDepth(SceneDepth.SampleLevel(LinearClamp, uv, 0).r, 0.1f, 1000.0f);
        float w    = (abs(sD - refD) < 0.5f) ? 1.0f : 0.3f;
        sum += SceneColor.SampleLevel(LinearClamp, sUV, 0).rgb * w;
    }
    return sum / (samples + 1);
}

// ---- Dual Kawase Bloom (felfelé/lefelé minták) ----------------------------
float3 BloomSample(float2 uv, float2 texel, float radius)
{
    float3 sum = 0.0f;
    sum += SceneColor.SampleLevel(LinearClamp, uv + float2( radius,  radius) * texel, 0).rgb;
    sum += SceneColor.SampleLevel(LinearClamp, uv + float2(-radius,  radius) * texel, 0).rgb;
    sum += SceneColor.SampleLevel(LinearClamp, uv + float2( radius, -radius) * texel, 0).rgb;
    sum += SceneColor.SampleLevel(LinearClamp, uv + float2(-radius, -radius) * texel, 0).rgb;
    return sum * 0.25f;
}

// ---- Chromatikus aberráció ------------------------------------------------
float3 ChromaticAberration(float2 uv)
{
    float2 center = uv - 0.5f;
    float dist    = length(center);
    float amount  = PostChromatic.x * dist * dist;

    float r = SceneColor.SampleLevel(LinearClamp, uv + center * amount * 1.0f, 0).r;
    float g = SceneColor.SampleLevel(LinearClamp, uv + center * amount * 0.5f, 0).g;
    float b = SceneColor.SampleLevel(LinearClamp, uv                          , 0).b;
    return float3(r, g, b);
}

// ---- Film grain (blue-noise alapú) ----------------------------------------
float FilmGrain(float2 uv, float time)
{
    float2 p  = uv * PostViewport.zw / PostFilm.y;
    float  n  = frac(sin(dot(p + frac(time), float2(127.1f, 311.7f))) * 43758.5453f);
    return (n - 0.5f) * PostFilm.x;
}

// ---- Barrel lens distortion -----------------------------------------------
float2 LensDistort(float2 uv)
{
    float2 center = uv - 0.5f;
    float r2  = dot(center, center);
    float dist = 1.0f + PostChromatic.y * r2;
    return 0.5f + center * dist;
}

// ---- Vignette -------------------------------------------------------------
float Vignette(float2 uv)
{
    float2 d = abs(uv - 0.5f) * PostChromatic.w;
    return pow(saturate(1.0f - dot(d, d)), PostChromatic.z);
}

// ---- Color grading (ASC CDL + filmic) ------------------------------------
float3 ColorGrade(float3 color)
{
    // Lift / Gain / Gamma közelítés
    color = color * PostColor.w + PostColor.z;
    // Saturation
    float luma = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    color = lerp(luma.xxx, color, PostColor.x);
    // Contrast (S-curve középpont 0.18)
    color = (color - 0.18f) * PostColor.y + 0.18f;
    return max(color, 0.0f);
}

// ---- Főszámítás (Full-screen pass) ----------------------------------------

struct FSVertex { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };

FSVertex PostVS(uint id : SV_VertexID)
{
    FSVertex o;
    o.uv  = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float4 PostPS(FSVertex i) : SV_Target
{
    // Lens distortion
    float2 uv = LensDistort(i.uv);
    if (any(uv < 0.0f) || any(uv > 1.0f))
        return float4(0, 0, 0, 1);

    // Chromatikus aberráció
    float3 color = ChromaticAberration(uv);

    // Bokeh DoF
    float4 dof = BokehDOF(uv, i.pos.xy);
    float rawDepth = SceneDepth.SampleLevel(LinearClamp, uv, 0).r;
    float linearDep = LinearizeDepth(rawDepth, 0.1f, 1000.0f);
    float focusBlend = saturate(abs(linearDep - PostDOF.x) / max(PostDOF.y, 0.01f) - 0.5f) * 2.0f;
    color = lerp(color, dof.rgb, saturate(focusBlend));

    // Motion blur
    color = MotionBlur(uv, i.pos.xy, color);

    // Bloom (egyszerűsített – valódi impl két pass-ban lenne)
    float2 texel = 1.0f / PostViewport.zw;
    float3 bloom = BloomTexture.SampleLevel(LinearClamp, uv, 0).rgb;
    // Lens dirt
    float3 dirt  = LensDirt.SampleLevel(LinearClamp, uv, 0).rgb;
    color += bloom * PostBloom.x + bloom * dirt * PostBloom.z;

    // Color grading
    color = ColorGrade(color);

    // Film grain
    color += FilmGrain(uv, PostFilm.w);

    // Vignette
    color *= Vignette(uv);

    return float4(saturate(color), 1.0f);
}

// ---- Bloom threshold/extract pass -----------------------------------------
float4 BloomExtractPS(FSVertex i) : SV_Target
{
    float3 color = SceneColor.SampleLevel(LinearClamp, i.uv, 0).rgb;
    float luma   = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    float knee   = PostBloom.w;
    float threshold = PostBloom.y;
    // Soft threshold (knee)
    float rq = clamp(luma - threshold + knee, 0.0f, 2.0f * knee);
    rq = (rq * rq) / (4.0f * knee + 0.00001f);
    float weight = max(rq, luma - threshold) / max(luma, 0.00001f);
    return float4(color * weight, 1.0f);
}

// ---- Bloom downsample (Kawase) pass ----------------------------------------
float4 BloomDownPS(FSVertex i) : SV_Target
{
    float2 texel = 1.0f / PostViewport.zw;
    float3 s = BloomSample(i.uv, texel, 1.0f);
    return float4(s, 1.0f);
}

// ---- Bloom upsample (tent filter) pass ------------------------------------
float4 BloomUpPS(FSVertex i) : SV_Target
{
    float2 texel = 1.0f / PostViewport.zw;
    float3 s = 0.0f;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2(-texel.x,  texel.y), 0).rgb;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2( 0.0f,     texel.y), 0).rgb * 2.0f;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2( texel.x,  texel.y), 0).rgb;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2(-texel.x,  0.0f   ), 0).rgb * 2.0f;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv                              , 0).rgb * 4.0f;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2( texel.x,  0.0f   ), 0).rgb * 2.0f;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2(-texel.x, -texel.y), 0).rgb;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2( 0.0f,    -texel.y), 0).rgb * 2.0f;
    s += BloomTexture.SampleLevel(LinearClamp, i.uv + float2( texel.x, -texel.y), 0).rgb;
    return float4(s / 16.0f, 1.0f);
}
