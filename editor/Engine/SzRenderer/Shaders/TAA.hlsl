// ===========================================================================
// TAA.hlsl  –  Temporal anti-aliasing resolve for the HDR scene colour.
//
// Inputs
//   t0  resolved scene colour (the MSAA resolve or the single sample target)
//   t2  motion vectors   RG = previous minus current UV, B = valid flag
//   t5  accumulated history of the previous frame
//
// The pass runs inside the scene viewport, so motion is converted from
// viewport-relative UV into pixels before it is applied to the history lookup.
// The result is copied back into the scene colour resource by the context so
// the tone mapper keeps sampling a single, stable image.
// ===========================================================================

cbuffer TAACB : register(b0)
{
    float4 SceneRect;    // xy = viewport size in pixels, zw = inverse size
    float4 TextureSize;  // xy = full target size, zw = inverse
    float4 Params;       // x = minimum blend, y = hard reset, z = max velocity px
    float4 ViewportBounds; // min xy, exclusive max xy in texture pixels
};

Texture2D<float4> SceneColor  : register(t0);
Texture2D<float4> SceneMotion : register(t2);
Texture2DMS<float4> SceneMotionMS : register(t3);
Texture2DMS<float4> SceneGeometryMS : register(t4);
Texture2D<float4> History     : register(t5);

SamplerState LinearClamp : register(s0);
SamplerState PointClamp  : register(s1);

struct FullscreenOut
{
    float4 Position : SV_Position;
};

FullscreenOut TAAVS(uint id : SV_VertexID)
{
    FullscreenOut o;
    const float2 uv = float2((id << 1) & 2u, id & 2u);
    o.Position = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    return o;
}

float3 ToYCoCg(float3 c)
{
    return float3(0.25f * c.r + 0.5f * c.g + 0.25f * c.b,
                  0.5f * c.r - 0.5f * c.b,
                 -0.25f * c.r + 0.5f * c.g - 0.25f * c.b);
}

float3 FromYCoCg(float3 c)
{
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float Luminance(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

float3 LoadColor(int2 pixel, int2 maxPixel)
{
    return SceneColor.Load(int3(clamp(pixel, int2(ViewportBounds.xy), maxPixel), 0)).rgb;
}

// Nine-tap Catmull-Rom reconstruction keeps the history sharper than a plain
// bilinear lookup without the ringing of a full bicubic filter.
float3 SampleHistory(float2 uv)
{
    const float2 texSize = TextureSize.xy;
    const float2 samplePos = uv * texSize;
    const float2 texPos1 = floor(samplePos - 0.5f) + 0.5f;
    const float2 f = samplePos - texPos1;
    const float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
    const float2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
    const float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    const float2 w3 = f * f * (-0.5f + 0.5f * f);
    const float2 w12 = w1 + w2;
    const float2 texPos0 = (texPos1 - 1.0f) / texSize;
    const float2 texPos3 = (texPos1 + 2.0f) / texSize;
    const float2 texPos12 = (texPos1 + w2 / max(w12, 1e-5f)) / texSize;

    float3 result = 0.0f;
    result += History.SampleLevel(LinearClamp, float2(texPos0.x,  texPos0.y),  0).rgb * (w0.x  * w0.y);
    result += History.SampleLevel(LinearClamp, float2(texPos12.x, texPos0.y),  0).rgb * (w12.x * w0.y);
    result += History.SampleLevel(LinearClamp, float2(texPos3.x,  texPos0.y),  0).rgb * (w3.x  * w0.y);
    result += History.SampleLevel(LinearClamp, float2(texPos0.x,  texPos12.y), 0).rgb * (w0.x  * w12.y);
    result += History.SampleLevel(LinearClamp, float2(texPos12.x, texPos12.y), 0).rgb * (w12.x * w12.y);
    result += History.SampleLevel(LinearClamp, float2(texPos3.x,  texPos12.y), 0).rgb * (w3.x  * w12.y);
    result += History.SampleLevel(LinearClamp, float2(texPos0.x,  texPos3.y),  0).rgb * (w0.x  * w3.y);
    result += History.SampleLevel(LinearClamp, float2(texPos12.x, texPos3.y),  0).rgb * (w12.x * w3.y);
    result += History.SampleLevel(LinearClamp, float2(texPos3.x,  texPos3.y),  0).rgb * (w3.x  * w3.y);
    return result;
}

float4 LoadVelocity(int2 pixel)
{
    if(Params.w<.5f)return SceneMotion.Load(int3(pixel,0));
    uint width,height,samples;SceneGeometryMS.GetDimensions(width,height,samples);
    float depth=1;uint nearest=0;
    [loop]for(uint i=0;i<samples;++i){
        float z=SceneGeometryMS.Load(pixel,i).w;
        if(z<depth){depth=z;nearest=i;}
    }
    return depth<1?SceneMotionMS.Load(pixel,nearest):float4(0,0,0,0);
}
float4 TAAPS(FullscreenOut input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const int2 maxPixel = int2(ViewportBounds.zw) - 1;
    const float3 current = LoadColor(pixel, maxPixel);

    float3 result = current;
    if (Params.y < 0.5f)
    {
        const float4 motion = LoadVelocity(pixel);
        const bool validMotion = motion.z > 0.5f && all(isfinite(motion));
        // Surface shaders encode the projection delta; auxiliary passes leave the
        // target at its invalid clear, which is treated as a static surface.
        float2 velocity = validMotion ? motion.xy * SceneRect.xy : float2(0.0f, 0.0f);
        const float speed = length(velocity);
        if (speed > Params.z) velocity *= Params.z / speed;

        const float2 historyUv = (float2(pixel) + 0.5f + velocity) / TextureSize.xy;

        float3 low  = ToYCoCg(current);
        float3 high = low;
        [unroll] for (int y = -1; y <= 1; ++y)
        {
            [unroll] for (int x = -1; x <= 1; ++x)
            {
                const float3 sampleColor = ToYCoCg(LoadColor(pixel + int2(x, y), maxPixel));
                low  = min(low, sampleColor);
                high = max(high, sampleColor);
            }
        }
        // Slightly widened box keeps gradients from being clamped away while
        // still rejecting the stale pixels of a disocclusion.
        const float3 extent = (high - low) * 0.25f;
        low -= extent;
        high += extent;

        float3 history = FromYCoCg(clamp(ToYCoCg(SampleHistory(historyUv)), low, high));
        if (any(isnan(history)) || any(isinf(history))) history = current;

        float alpha = Params.x;
        alpha = lerp(alpha, 1.0f, saturate(speed / 16.0f));
        if (!validMotion) alpha = max(alpha, 0.5f);
        // Large lighting changes (sun, lamps, occlusion flips) must not ghost.
        const float lumNow = Luminance(current);
        const float lumWas = Luminance(history);
        if (abs(lumNow - lumWas) > 0.35f * max(lumNow, lumWas) + 0.02f) alpha = 1.0f;
        if (any(historyUv * TextureSize.xy < ViewportBounds.xy + 1.5f) ||
            any(historyUv * TextureSize.xy > ViewportBounds.zw - 1.5f)) alpha = 1.0f;

        result = lerp(history, current, alpha);
    }

    if (!all(isfinite(result))) result = current;
    return float4(max(result, 0.0f), 1.0f);
}
