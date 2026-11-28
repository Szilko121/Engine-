// Copyright (C) 2021 The Android Open Source Project
// Licensed under the Apache License, Version 2.0.
// https://www.apache.org/licenses/LICENSE-2.0
// Adapted from Filament v1.81.0 filament/src/ToneMapper.cpp (AgxToneMapper).
// Reference: ThirdParty/AgX/reference/ToneMapper.cpp and LICENSE.
// AgX design: Troy Sobotka. Rec.2020 matrices: Blender / Eary Chow.
// SzEngine changes: explicit Rec.709 conversion, bounded toe, SDR output.
#ifndef SZ_AGX_TONEMAP
#define SZ_AGX_TONEMAP
float3 AgxContrast(float3 x)
{
    // Filament's polynomial has a tiny reversal below 0.026.
    // Flatten that portion and subtract its black floor for stable blacks.
    x=max(saturate(x),0.026f);
    float3 y=((((((-17.86f*x+78.01f)*x-126.7f)*x+92.06f)*x-28.72f)*x+4.361f)*x-0.1718f)*x+0.002857f;
    return saturate((y-0.000874f)/(1.0f-0.000874f));
}
float3 AgxToneMapLinear(float3 rgb,uint look)
{
    // Matrices are written as rows: mul(matrix, column vector).
    const float3x3 to2020=float3x3(
        0.627404f,0.329283f,0.043313f,
        0.069097f,0.919540f,0.011362f,
        0.016391f,0.088013f,0.895595f);
    const float3x3 inset=float3x3(
        0.8566271533f,0.0951212405f,0.0482516061f,
        0.1373189729f,0.7612419906f,0.1014390365f,
        0.1118982130f,0.0767994186f,0.8113023684f);
    const float3x3 outset=float3x3(
        1.1271005818f,-0.1106066431f,-0.0164939387f,
       -0.1413297635f,1.1578237022f,-0.0164939387f,
       -0.1413297635f,-0.1106066431f,1.2519364066f);
    const float3x3 to709=float3x3(
        1.660491f,-0.587641f,-0.072850f,
       -0.124550f,1.132900f,-0.008349f,
       -0.018151f,-0.100579f,1.118730f);
    // Scene-linear Rec.709 / D65, after exposure and white balance.
    float3 v=mul(inset,mul(to2020,max(rgb,0.0f)));
    v=AgxContrast((log2(max(v,1e-10f))+12.47393f)/16.499999f);
    if(look==2u || look==3u) {
        float luma=dot(v,float3(0.2126f,0.7152f,0.0722f));
        float3 graded=look==2u ? pow(v,1.35f) : pow(v*float3(1,0.9f,0.5f),0.8f);
        v=luma+(look==2u ? 1.4f : 1.3f)*(graded-luma);
    }
    // Reference display EOTF, then return to linear Rec.709.
    v=pow(max(mul(outset,v),0.0f),2.2f);
    return saturate(mul(to709,v));
}
#endif
