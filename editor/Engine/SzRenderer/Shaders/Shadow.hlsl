
cbuffer ShadowCB : register(b0)
{
    float4x4 LightViewProj;
    float4x4 Model;
};

ByteAddressBuffer MaterialTexels : register(t0);
cbuffer ShadowMaterialCB : register(b1)
{
    float4 MaskParameters; // base byte offset / 4096, remainder, source size, cutoff
    uint VertexCoverage;
};

struct ShadowInput
{
    float4 Position : SV_POSITION;
    float2 UV : TEXCOORD0;
    float2 Blend : TEXCOORD1;
};

ShadowInput VSMain(float3 pos : POSITION, float2 uv : TEXCOORD0, float4 color : COLOR0)
{
    float4 world = mul(float4(pos, 1.0f), Model);
    ShadowInput output;
    output.Position = mul(world, LightViewProj);
    output.UV = uv;
    output.Blend = float2(pos.y, color.a);
    return output;
}

ShadowInput VSInstanced(float3 pos:POSITION,float2 uv:TEXCOORD0,float4 color:COLOR0,
    float4 m0:INSTANCE0,float4 m1:INSTANCE1,float4 m2:INSTANCE2,float4 m3:INSTANCE3)
{
    const float4 world=m0*pos.x+m1*pos.y+m2*pos.z+m3;
    ShadowInput output;
    output.Position=mul(world,LightViewProj);
    output.UV=uv;
    output.Blend=float2(pos.y,color.a);
    return output;
}
uint MipOffset(uint size, uint level)
{
    uint pixels = size * size;
    return 16u * (pixels - (pixels >> (2u * level))) / 3u;
}

float SampleMask(float2 uv, uint size, uint baseByte)
{
    float2 texel = frac(uv) * size - 0.5f;
    int2 corner = int2(floor(texel));
    float2 blend = frac(texel);
    float4 values;
    [unroll] for (uint i = 0; i < 4; ++i)
    {
        uint2 p = uint2(corner + int2(i & 1u, i >> 1u)) & (size - 1u);
        uint bgra = MaterialTexels.Load(baseByte + 4u * (p.y * size + p.x));
        values[i] = float((bgra >> 16u) & 255u) / 255.0f;
    }
    return lerp(lerp(values.x, values.y, blend.x), lerp(values.z, values.w, blend.x), blend.y);
}

void PSMain(ShadowInput input)
{
    if (VertexCoverage != 0) clip(input.Blend.y - 0.5f);
    if (MaskParameters.z <= 0.0f) return;
    uint baseByte = (uint)MaskParameters.x * 4096u + (uint)MaskParameters.y;
    uint baseSize = (uint)MaskParameters.z;
    float alphaCutoff = MaskParameters.w;
    if (baseSize == 512u)
    {
        clip(SampleMask(input.UV,512u,baseByte + 2u * 1048576u) - alphaCutoff);
        return;
    }
    uint levelCount = (uint)firstbithigh(baseSize);
    float lod = clamp(log2(max(length(ddx(input.UV)), length(ddy(input.UV))) * baseSize + 0.00001f), 0.0f, levelCount);
    uint level = (uint)floor(lod), next = min(level + 1u, levelCount);
    uint mapStride = baseSize == 1024u ? 5592448u :
        ((16u*(baseSize*baseSize-1u)/3u+19u)&~15u);
    uint maskByte = baseByte + 2u * mapStride;
    float coverage = lerp(
        SampleMask(input.UV, max(1u, baseSize >> level), maskByte + MipOffset(baseSize, level)),
        SampleMask(input.UV, max(1u, baseSize >> next), maskByte + MipOffset(baseSize, next)), frac(lod));
    clip(coverage - alphaCutoff);
}
