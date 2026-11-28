// Filament surface_lighting.fs computeKernelRoughness / normalFiltering adaptation.
// Copyright (C) 2015 The Android Open Source Project, Apache-2.0.
// Pixel-filtered microfacet roughness. Add unresolved normal variance to the
// GGX slope distribution instead of clamping the final highlight brightness.
float FilterSurfaceRoughness(float perceptual, float3 normalDx, float3 normalDy, float varianceCap = 0.012f)
{
    float variance = 0.18f * (dot(normalDx, normalDx) + dot(normalDy, normalDy));
    float alpha = perceptual * perceptual;
    return sqrt(sqrt(saturate(alpha * alpha + min(2.0f * variance, varianceCap))));
}

// Integrate the energy left after the first GGX bounce using the split-sum fit.
float3 EnvironmentSpecularWeight(float3 f0, float2 splitSum)
{
    float single = saturate(splitSum.x + splitSum.y);
    float3 first = saturate(f0 * splitSum.x + splitSum.y);
    float3 average = f0 + (1.0f - f0) / 21.0f;
    return first + (1.0f-single) * first * average / max(0.001f, 1.0f-average*(1.0f-single));
}
