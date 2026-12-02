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
    float4 HistoryControls; // x: camera unchanged, including projection
};

Texture2D<float4> SceneColor  : register(t0);
Texture2D<float4> SceneMotion : register(t2);
Texture2DMS<float4> SceneMotionMS : register(t3);
Texture2DMS<float4> SceneGeometryMS : register(t4);
Texture2D<float4> History     : register(t5);
Texture2D<float4> SceneGeometry : register(t6);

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
    float3 c=SceneColor.Load(int3(clamp(pixel, int2(ViewportBounds.xy), maxPixel), 0)).rgb;
    return all(isfinite(c))?clamp(c,0,64000):0.0f.xxx;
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

// History alpha carries sqrt(1-deviceDepth). This is more precise near the
// far plane in FP16 than storing deviceDepth directly. Scene motion.w carries
// the same encoding of the previous projected depth for the current surface.
float EncodeDepth(float depth){return sqrt(saturate(1.0f-depth));}
struct TemporalSurface {float depth;float4 motion;};
TemporalSurface ReadTemporalSurface(int2 pixel)
{
    TemporalSurface o;
    o.depth=1.0f;o.motion=0;
    if(Params.w<.5f){
        o.depth=SceneGeometry.Load(int3(pixel,0)).w;
        o.motion=SceneMotion.Load(int3(pixel,0));
    }else{
        uint width,height,samples;SceneGeometryMS.GetDimensions(width,height,samples);
        uint nearest=0;
        [loop]for(uint i=0;i<samples;++i){
            float z=SceneGeometryMS.Load(pixel,i).w;
            if(z<o.depth){o.depth=z;nearest=i;}
        }
        if(o.depth<1)o.motion=SceneMotionMS.Load(pixel,nearest);
    }
    if(!isfinite(o.depth)||o.depth<0||o.depth>1){o.depth=1;o.motion=0;}
    return o;
}
float4 TAAPS(FullscreenOut input) : SV_Target0
{
    const int2 pixel=int2(input.Position.xy);
    const int2 maxPixel=int2(ViewportBounds.zw)-1;
    const float3 current=LoadColor(pixel,maxPixel);
    const TemporalSurface surface=ReadTemporalSurface(pixel);
    const float encodedDepth=EncodeDepth(surface.depth);
    float3 result=current;
    if(Params.y>=.5f)return float4(result,encodedDepth);
    const bool validMotion=surface.depth<1 && surface.motion.z>.5f && all(isfinite(surface.motion));
    const bool stationary=HistoryControls.x>.5f;
    // Keep a short sky history only for an unchanged camera. It damps moving
    // cloud shimmer without projecting an old sky onto a rotated view.
    if(surface.depth>=1.0f && !stationary)return float4(result,encodedDepth);
    if(!validMotion&&!stationary)return float4(result,encodedDepth);
    const float2 velocity=validMotion?surface.motion.xy*SceneRect.xy:0.0f.xx;
    const float speed=length(velocity);
    if(!isfinite(speed)||speed>Params.z)return float4(result,encodedDepth);
    const float2 historyPixel=float2(pixel)+.5f+velocity;
    if(any(historyPixel<ViewportBounds.xy+1.5f)||any(historyPixel>ViewportBounds.zw-1.5f))
        return float4(result,encodedDepth);
    const float2 historyUv=historyPixel/TextureSize.xy;
    const float oldDepth=History.Load(int3(int2(historyPixel),0)).a;
    const float expected=validMotion?surface.motion.w:encodedDepth;
    const float tolerance=max(.00025f,.025f*max(oldDepth,expected));
    if(!isfinite(oldDepth)||abs(oldDepth-expected)>tolerance ||
       ((oldDepth<=0)!=(encodedDepth<=0)))return float4(result,encodedDepth);
    // Compare the same surface only. At a silhouette do not let an unrelated
    // bright background enter the history bounds of a dark foreground object.
    float3 mean=0,second=0,low=ToYCoCg(current),high=low;
    float count=0;
    [unroll]for(int y=-1;y<=1;++y){
        [unroll]for(int x=-1;x<=1;++x){
            int2 p=clamp(pixel+int2(x,y),int2(ViewportBounds.xy),maxPixel);
            // Depth neighborhood is sampled only in 1x mode; MSAA uses its
            // hardware resolve and the fixed raster grid, avoiding 72 loads.
            if(Params.w<.5f){
                float z=EncodeDepth(SceneGeometry.Load(int3(p,0)).w);
                if(abs(z-encodedDepth)>max(.0005f,.045f*encodedDepth))continue;
            }
            float3 v=ToYCoCg(LoadColor(p,maxPixel));
            mean+=v;second+=v*v;low=min(low,v);high=max(high,v);count++;
        }
    }
    mean/=max(count,1);second/=max(count,1);
    float3 sigma=sqrt(max(second-mean*mean,0));
    low=max(low,mean-1.5f*sigma);high=min(high,mean+1.5f*sigma);
    low=min(low,ToYCoCg(current));high=max(high,ToYCoCg(current));
    // Catmull-Rom only for valid reprojection. Stationary pixels use linear
    // history so a sharp reconstruction kernel cannot create ringing dots.
    float3 sampled=speed>.05f?SampleHistory(historyUv):History.SampleLevel(LinearClamp,historyUv,0).rgb;
    if(!all(isfinite(sampled)))return float4(result,encodedDepth);
    float3 history=max(FromYCoCg(clamp(ToYCoCg(sampled),low,high)),0);
    float alpha=lerp(Params.x,.65f,saturate(speed/24.0f));
    if(surface.depth>=1.0f)alpha=max(alpha,.35f);
    if(!validMotion&&surface.depth<1)alpha=max(alpha,.25f);
    float change=abs(Luminance(current)-Luminance(history))/max(max(Luminance(current),Luminance(history)),.05f);
    // A one-frame noisy sample must not immediately replace the history.
    // Moving surfaces converge faster; stationary light changes still settle.
    alpha=max(alpha,lerp(.08f,.30f,smoothstep(.35f,.85f,change)));
    result=lerp(history,current,saturate(alpha));
    return float4(all(isfinite(result))?max(result,0):current,encodedDepth);
}
