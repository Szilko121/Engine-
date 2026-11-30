static const float kSkyDiffuseScale   = 0.78f; // HDR környezeti irradiancia mérsékelt skálázása
cbuffer FrameCB : register(b0)
{
    float4x4 Model;
    float4x4 ViewProj;
    float4x4 LightViewProj[3];
    float4x4 NormalMatrix;
    float4   Color;
    float4   LightDir;
    float4   LightColor;
    float4   CameraPosition;
    float4   Material;
    float4   SurfaceControls;
    float4   Emission;
    float4   TextureTransform;
    float4   Finish;
    float4   RenderOptions;
    float4   HeadlightLeft;
    float4   HeadlightRight;
    float4   HeadlightDirection;
    float4   ShadowCameraPosition;
    float4   ShadowCameraForward;
    float4x4 ReflectionCarInverse;
    uint4 MaterialAtlas;
    float4 Foliage;
    float4 MaterialFlags;
    float4 SurfaceMapControls;
    float4 Corrosion;
    float4 PbrControls;
    float4 DetailControls;
    float4 AnisotropyControls;
    float4 EnvironmentControls;
    float4 AtmosphereControls;
    float4x4 PreviousClip;
    float4 DDGIControls;
    // x = temporal jitter phase, y = temporal accumulation enabled.
    float4 TemporalControls;
};
ByteAddressBuffer SceneLights : register(t11);
ByteAddressBuffer SurfaceMaps : register(t6);
ByteAddressBuffer MaterialTexels : register(t1);
float3 SrgbToLinear(float3 color)
{
    return lerp(color / 12.92f, pow((color + 0.055f) / 1.055f, 2.4f), step(0.04045f, color));
}
float3 MaterialColor(int2 pixel, uint size, uint baseByte, bool srgb, bool externalMap = false)
{
    uint2 wrapped = uint2(pixel) & (size - 1u);
    uint address = baseByte + 4u * (wrapped.y * size + wrapped.x);
    uint bgra = externalMap ? SurfaceMaps.Load(address) : MaterialTexels.Load(address);
    float3 packed = float3((bgra >> 16) & 255u, (bgra >> 8) & 255u, bgra & 255u) / 255.0f;
    return srgb ? SrgbToLinear(packed) : packed;
}
float3 SampleMaterial(float2 uv, uint size, uint baseByte, bool srgb = true, bool externalMap = false)
{
    float2 texel = frac(uv) * size - 0.5f;
    int2 corner = int2(floor(texel));
    float2 blend = frac(texel);
    return lerp(lerp(MaterialColor(corner, size, baseByte, srgb, externalMap), MaterialColor(corner + int2(1, 0), size, baseByte, srgb, externalMap), blend.x),
        lerp(MaterialColor(corner + int2(0, 1), size, baseByte, srgb, externalMap), MaterialColor(corner + 1, size, baseByte, srgb, externalMap), blend.x), blend.y);
}
