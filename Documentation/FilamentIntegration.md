# Filament integration

SzEngine Next adapts Google Filament v1.81.0 into its native C++20, DX12 and HLSL renderer. The audited local checkout is ThirdParty/Filament/repo at commit 22c5385ad79d62893d2c49b8fa9b2c0f9112b1cc. The checkout is clean and the exact tag matches v1.81.0.

## Source mapping

| Upstream source | Native implementation | Used by |
| --- | --- | --- |
| shaders/src/surface_brdf.fs | shaders/FilamentPBR.hlsli | GGX, correlated Smith visibility, Schlick Fresnel, Kelemen clear coat, anisotropic GGX |
| shaders/src/surface_shading_model_standard.fs | FilamentPBR.hlsli and Scene.hlsl | Layered base and clear coat lighting |
| shaders/src/surface_shading_lit.fs | FilamentPBR.hlsli | Multiscatter compensation from DFG visibility |
| shaders/src/surface_material.fs | Scene.hlsl | Perceptual roughness and coated-interface F0 conversion |
| shaders/src/surface_lighting.fs | SurfaceResponse.hlsli and FilamentPBR.hlsli | Normal variance filtering and anisotropic IBL reflection direction |
| shaders/src/surface_light_indirect.fs | Scene.hlsl | DFG split sum and clear coat environment attenuation |
| shaders/src/surface_ambient_occlusion.fs | FilamentPBR.hlsli | Lagarde specular occlusion |
| libs/ibl/src/CubemapIBL.cpp | tools/FilamentDfgGenerator.cs and tools/FilamentEnvironmentGenerator.cs | Offline GGX integration |
| filament/src/Exposure.cpp | src/Renderer/DX12/PhysicalLighting.hpp | EV100 and physical camera exposure |
| shaders/src/surface_light_punctual.fs | Scene.hlsl | Smooth inverse square range attenuation and squared spot cone |

The sun, point lights and headlights use the shared shader library. The editor Scene View, Game View, Play mode and GPU material sphere use the native Application renderer. The existing renderer uses forward shading with depth/normal output for screen-space effects. Its geometry and postprocess passes use explicit resource transitions.

## HDR and IBL

Lighting accumulates into the existing FP16 scene buffer. Exposure, white balance and the existing filmic SDR transform run at the final display stage.

The original DaylightSky.rgbe supplies visible HDR sky and diffuse spherical harmonics. FilamentEnvironmentGenerator converts its 2048 by 1024 equirectangular level into six cubemap faces and performs GGX importance sampling with 256 samples per output texel. The generated FilamentSpecular.cube stores RGB32F data at eight roughness levels, with 256 by 256 faces at level zero. Level zero samples the original HDR direction directly. The final level has 2 by 2 faces.

The DFG generator uses 1024 GGX samples per texel and the upstream DFV_Multiscatter layout. The 32 by 32 generated HLSL table has bilinear lookup. Its channels store the Fresnel contribution and total visibility. Both direct specular and IBL consume the resulting multiscatter compensation.

Camera components expose environment intensity and rotation. The native IBL rotates specular sampling and diffuse SH together. These controls affect the incident lighting. The visible HDR sky uses the same environment rotation and intensity.

## Materials

The existing MYENGINE_MATERIAL_3 prefix remains readable. Saved materials append FILAMENT_PBR_1 followed by reflectance, AO strength, emissive intensity, anisotropy, anisotropy direction, detail scale, detail strengths, coat normal strength and the three additional texture paths. Existing files use defaults.

The standalone map upload stores albedo, normal and ORM mip chains. Materials with additional maps also upload coat normal, detail normal and detail albedo. Color mip chains are averaged in linear light. Normal chains are renormalized. Missing maps use white albedo, flat normals and neutral ORM values.

The Inspector edits and saves the extension. The GPU preview sphere is rotatable with a left mouse drag and runs the same native shader implementation. Presets provide plastic, iron, aluminum, copper, gold, rubber, concrete, asphalt and clear coated car paint.

Base color and color textures are decoded from sRGB. Metallic, roughness, AO and normal maps remain data. UV derivatives reconstruct a tangent frame for mapped normals. The clear coat normal starts with the geometric normal and accepts its own map. Anisotropic orientation uses a stable surface frame plus the authored direction angle.

## Physical lights and camera

One world unit is one metre. Light components can enable physical units. Directional intensity is lux. Point and spot intensity is lumen. Point power is divided by 4 pi to obtain candela. Spot power is divided by its outer cone solid angle. The squared angular falloff smooths the inner and outer cone interval.

Physical values are pre-exposed by 1/10000 before native HDR accumulation. Physical camera exposure applies the matching factor of 10000, so both scales cancel. EV100 follows log2(aperture squared / shutter seconds * 100 / ISO). Exposure is 1 / (1.2 * 2 raised to EV100), adjusted by exposure compensation.

Temperature RGB and white balance use an approximate black-body RGB fit between 1000 and 15000 K. This conversion is a native approximation. Camera, light and environment properties use the existing scene reflection and serialization system.

## Scenes and verification

The project contains PBR Material Laboratory with an 11 by 11 metallic/roughness grid and named material examples, Physical Lighting Test with point and spot powers and a physical camera, and Cinematic Car Test derived from BMW 2002 Palm Showcase. The original Palm scene remains the primary car evaluation scene.

Run tools/ValidateFilament.ps1 to build Debug and Release, run CTest, capture GPU validation scenes, test material preview and Play mode, and record matched legacy/Filament captures and Release frame statistics. SZENGINE_LEGACY_PBR selects the previous direct BRDF and approximate environment response for the comparison. Scene objects, camera, textures, exposure and tone mapping stay identical between those runs.

The reports record actual results and measurement limits.

## License

Filament is Apache 2.0. Documentation/Filament-LICENSE.txt contains the upstream license. Adapted HLSL files identify the upstream authorship, version and local changes. The Filament renderer itself is not linked or run alongside the native renderer.

