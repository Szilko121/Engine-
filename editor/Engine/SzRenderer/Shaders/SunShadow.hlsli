#ifndef SZ_SUN_SHADOW
#define SZ_SUN_SHADOW
Texture2DArray<float> ShadowMap : register(t0);
SamplerComparisonState ShadowSampler : register(s0);

// Directional CSM: fixed, symmetric world-space filter. Do not vary the
// kernel with a sparse blocker search or screen-space depth derivatives.
// Orthographic receiver-plane depth correction uses the actual triangle normal.
float SampleShadowCascade(float3 world, float3 receiverNormal, float nDotL, uint cascade)
{
    const float4x4 light=LightViewProj[cascade];
    uint width,height,slices;
    ShadowMap.GetDimensions(width,height,slices);
    const float radius=(cascade==0u?14.0f:cascade==1u?42.0f:125.0f)*1.08f;
    const float texelWorld=2.0f*radius/max(float(width),1.0f);
    const float2 texel=1.0f/float2(width,height);
    const float3 axisU=float3(light[0][0],light[1][0],light[2][0]);
    const float3 axisV=-float3(light[0][1],light[1][1],light[2][1]);
    const float3 axisD=float3(light[0][2],light[1][2],light[2][2]);
    const float depthScale=length(axisD);
    const float3 right=normalize(axisU),down=normalize(axisV),forward=normalize(axisD);
    // Keep shading normal maps and screen-space derivatives out of the depth test.
    const float incidence=max(saturate(nDotL),0.0f);
    const float normalBias=texelWorld*lerp(.65f,.16f,incidence);
    const float3 proj=mul(float4(world+receiverNormal*normalBias,1),light).xyz;
    const float2 uv=proj.xy*float2(.5f,-.5f)+.5f;
    if(any(uv<0.0f)||any(uv>1.0f)||proj.z<0.0f||proj.z>1.0f)return 1.0f;
    const float plane=dot(receiverNormal,forward);
    const float safePlane=(plane<0?-1.0f:1.0f)*max(abs(plane),.12f);
    float2 slope=-float2(dot(receiverNormal,right),dot(receiverNormal,down))/safePlane;
    slope*=smoothstep(.06f,.20f,abs(plane));
    slope=clamp(slope,-3.0f,3.0f);
    const float2 depthPerTexel=slope*(texelWorld*depthScale);
    const float receiverBias=(.30f*texelWorld)*depthScale+min(.75f*texelWorld*depthScale,dot(abs(depthPerTexel),.5f.xx));
    const float depth=proj.z-receiverBias;
    // Fixed 5x5 tent PCF, same taps at 1x through 8x MSAA. The larger
    // cascades keep a minimum footprint to suppress sub-texel popping.
    const float spacing=clamp(.035f/max(texelWorld,.0001f),.75f,1.75f);
    float visibility=0.0f;
    [unroll] for(int y=-2;y<=2;++y){
        [unroll] for(int x=-2;x<=2;++x){
            const float2 tap=float2(x,y)*spacing;
            const float weight=(3.0f-abs(float(x)))*(3.0f-abs(float(y)));
            visibility+=weight*ShadowMap.SampleCmpLevelZero(ShadowSampler,float3(uv+tap*texel,cascade),
                saturate(depth+dot(depthPerTexel,tap)));
        }
    }
    return saturate(visibility/81.0f);
}

float SampleShadow(float3 world, float3 receiverNormal, float nDotL)
{
    if (ShadowCameraPosition.w<0.5f) return 1.0f;
    if (nDotL <= 0.0f) return 1.0f;
    const float distance = length(world - ShadowCameraPosition.xyz);
    if (distance > 125.0f) return 1.0f;
    const uint cascade = distance < 14.0f ? 0u : distance < 42.0f ? 1u : 2u;
    float visibility = SampleShadowCascade(world, receiverNormal, nDotL, cascade);
    if (cascade < 2u) {
        const float edge = cascade == 0u ? 14.0f : 42.0f;
        const float blend = smoothstep(edge * 0.87f, edge, distance);
        if (blend > 0.0f)
            visibility = lerp(visibility, SampleShadowCascade(world, receiverNormal, nDotL, cascade + 1u), blend);
    } else {
        visibility = lerp(visibility, 1.0f, smoothstep(108.0f, 125.0f, distance));
    }
    return visibility;
}
#endif
