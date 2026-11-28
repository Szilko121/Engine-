
cbuffer ShadowCB : register(b0)
{
    float4x4 LightViewProj;
    float4x4 Model;
};

float4 VSMain(float3 pos : POSITION) : SV_POSITION
{
    float4 world = mul(float4(pos, 1.0f), Model);
    return mul(world, LightViewProj);
}
