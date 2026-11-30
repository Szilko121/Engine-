// Copyright (C) 2015 The Android Open Source Project
// Licensed under the Apache License, Version 2.0.
// https://www.apache.org/licenses/LICENSE-2.0
// Adapted to HLSL for SzEngine Next. Upstream v1.81.0 commit
// 22c5385ad79d62893d2c49b8fa9b2c0f9112b1cc.
#ifndef SZ_FILAMENT_PBR
#define SZ_FILAMENT_PBR
#include "FilamentDFG.hlsli"
// HLSL adaptation of Google Filament v1.81.0 surface_brdf.fs and
// surface_shading_model_standard.fs (Apache-2.0). Fixed IOR 1.5 clear coat.
// Filament surface_brdf.fs, adapted to scene-linear HLSL with Lambert diffuse.
float3 FilamentSurfaceLobe(float3 n, float3 v, float3 l, float3 diffuse, float3 f0, float perceptual, float sunRadius)
{
    if (EnvironmentControls.w < -.5) return DirectionalDefaultLit(n,v,l,diffuse,f0,perceptual,sunRadius);
    float nl = saturate(dot(n,l));
    if (nl <= 0) return 0;
    float nv = max(saturate(dot(n,v)), 0.0001);
    float3 sum = v + l;
    float3 h = sum * rsqrt(max(dot(sum,sum), 1e-8));
    float nh = saturate(dot(n,h));
    float lh = saturate(dot(l,h));
    float alpha = max(perceptual * perceptual, 0.002025);
    // Broaden the lobe for the finite solar disc in the native renderer.
    float a2 = min(1.0, alpha * alpha + sunRadius * sunRadius);
    float k = sqrt(a2) / max(1e-8, (1-nh)*(1+nh) + nh*nh*a2);
    float visibility = 0.5 / max(0.0000077, nl * sqrt(lerp(nv*nv,1.0,a2))
                                           + nv * sqrt(lerp(nl*nl,1.0,a2)));
    if (abs(PbrControls.w)>0.001) {
        float3 axis = abs(n.y)<.99 ? float3(0,1,0) : float3(1,0,0);
        float3 t=normalize(cross(axis,n)), b=cross(n,t);
        float c=cos(AnisotropyControls.x), s=sin(AnisotropyControls.x);
        float3 rotated=t*c+b*s;
        b=cross(n,rotated); t=rotated;
        float at=max(alpha*(1+PbrControls.w),.002025);
        float ab=max(alpha*(1-PbrControls.w),.002025);
        float3 d=float3(ab*dot(t,h),at*dot(b,h),at*ab*nh);
        float d2=max(dot(d,d),1e-12);
        float distribution=at*ab*pow(at*ab/d2,2);
        k=sqrt(distribution);
        float lambdaV=nl*length(float3(at*dot(t,v),ab*dot(b,v),nv));
        float lambdaL=nv*length(float3(at*dot(t,l),ab*dot(b,l),nl));
        visibility=.5/max(lambdaV+lambdaL,.0000077);
    }
    float3 f = f0 + (1-f0) * pow(1-lh,5);
    float2 dfg = FilamentDFG(perceptual, nv);
    float3 compensation = 1.0 + f0 * (1.0 / max(dfg.y, 0.001) - 1.0);
    // Bounded rough diffuse response (Disney/Burley principle); avoid the
    // unbounded grazing gain of an artistic fill. Keep the existing Filament
    // GGX and multiscatter compensation.
    const float grazing=0.5f+2.0f*perceptual*lh*lh;
    const float viewScatter=1.0f+(grazing-1.0f)*pow(1.0f-nv,5.0f);
    const float lightScatter=1.0f+(grazing-1.0f)*pow(1.0f-nl,5.0f);
    const float roughDiffuse=min(viewScatter*lightScatter,1.0f);
    return nl * (diffuse * (1-f)*roughDiffuse + k*k*visibility*f*compensation) / Pi;
}
float FilamentCoatLobe(float3 normal, float3 view, float3 light, float perceptual,float sunRadius)
{
    float3 sum = light + view;
    float3 halfVector = sum * rsqrt(max(dot(sum,sum), 1e-8));
    float nl=saturate(dot(normal,light)),nv=saturate(dot(normal,view));
    if(nl<=0||nv<=0)return 0;
    float nh = saturate(dot(normal,halfVector));
    float lh = saturate(dot(light,halfVector));
    float alpha = max(perceptual * perceptual, 0.002025);
    float a2=min(1.0f,alpha*alpha+sunRadius*sunRadius);
    float k=sqrt(a2)/max(1e-8,(1-nh)*(1+nh)+nh*nh*a2);
    float visibility=.5f/max(.0000077f,nl*sqrt(lerp(nv*nv,1.0f,a2))+nv*sqrt(lerp(nl*nl,1.0f,a2)));
    float fresnel = 0.04 + 0.96 * pow(1-lh,5);
    return nl*(k*k/Pi)*fresnel*visibility;
}

float FilamentSpecularAO(float noV, float visibility, float perceptual)
{
    float roughness = perceptual * perceptual;
    return saturate(pow(max(noV + visibility, 0.0001), exp2(-16.0 * roughness - 1.0)) - 1.0 + visibility);
}
float3 FilamentEnvironmentWeight(float3 f0, float perceptual, float noV)
{
    if (EnvironmentControls.w < -.5) {
        float4 fit=perceptual*float4(-1,-.0275,-.572,.022)+float4(1,.0425,1.04,-.04);
        float vis=min(fit.x*fit.x,exp2(-9.28*noV))*fit.x+fit.y;
        return EnvironmentSpecularWeight(f0,float2(-1.04,1.04)*vis+fit.zw);
    }
    float2 dfg = FilamentDFG(perceptual, noV);
    float3 compensation = 1.0 + f0 * (1.0 / max(dfg.y, 0.001) - 1.0);
    return lerp(dfg.xxx, dfg.yyy, f0) * compensation;
}
float3 FilamentReflectedVector(float3 normal,float3 view,float perceptual)
{
    if(abs(PbrControls.w)<.001) return reflect(-view,normal);
    float3 axis=abs(normal.y)<.99 ? float3(0,1,0) : float3(1,0,0);
    float3 tangent=normalize(cross(axis,normal));
    float3 bitangent=cross(normal,tangent);
    float angle=AnisotropyControls.x;
    float3 rotated=tangent*cos(angle)+bitangent*sin(angle);
    float3 direction=PbrControls.w>=0 ? cross(normal,rotated) : rotated;
    float3 anisotropicNormal=cross(cross(direction,view),direction);
    float bend=abs(PbrControls.w)*saturate(5*perceptual);
    float3 blended=lerp(normal,anisotropicNormal,bend);
    return reflect(-view,blended*rsqrt(max(dot(blended,blended),1e-8)));
}
#endif
