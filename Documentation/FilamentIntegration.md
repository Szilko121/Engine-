# Filament integration

The local upstream checkout is v1.81.0, commit 22c5385ad79d62893d2c49b8fa9b2c0f9112b1cc. The source is under ThirdParty/Filament/repo. The license is Apache 2.0.

The BMW Palm Showcase currently uses an adaptation of the direct lighting equations in surface_brdf.fs and surface_shading_model_standard.fs. The native Scene.hlsl evaluates GGX, correlated Smith visibility and Schlick Fresnel for the sun. The clear coat uses the geometric normal, GGX, Kelemen visibility and an IOR of 1.5. The native implementation uses a finite sun radius approximation for the base lobe. The existing HDR panorama and tone mapping supply the environment and display response.

The shared native shader library is shaders/FilamentPBR.hlsli. Sun, point lights and headlights call FilamentSurfaceLobe. Clear coat uses FilamentCoatLobe with geometric top normals.

tools/FilamentDfgGenerator.cs adapts CubemapIBL.cpp DFV_Multiscatter using 1024 GGX importance samples at every texel of a 32 by 32 table. The generated FilamentDFG.hlsli provides bilinear lookup. The table stores Fresnel bias and total visibility as in the upstream multiscatter layout. Direct specular and IBL both consume its energy compensation. The reduced table resolution is a local quality choice and needs reference image comparison.

Specular occlusion uses surface_ambient_occlusion.fs SpecularAO_Lagarde. Base AO and specular AO remain distinct through the clear coat composition. Top coat uses geometric normals for the direct lobe and panorama reflection direction. GLSL mix maps to HLSL lerp. The upstream float calculations use HLSL float precision.

Remaining Phase 01 work includes physically calibrated lights and exposure, full GGX panorama prefilter, material parameter expansion and persistence, editor preview, reference scenes, and matched A/B benchmarks.
