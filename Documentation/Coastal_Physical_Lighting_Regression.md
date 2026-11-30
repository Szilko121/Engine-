# Coastal physical lighting regression correction

Reference: user-supplied dark blue editor capture and warm after-rain BMW photograph. Reference corpus Engine_Code_Training (2)(1).zip: BRDF.ush, VolumetricCloud.usf, SkyAtmosphereCommon.ush, SingleLayerWaterShading.ush, ShadowPercentageCloserFiltering.ush. The changes are independent implementations, not copied Unreal source.

- Correct the incoming light direction contract at the CSM camera. Scene.hlsl uses L=-LightDir, DDGI receives -lightDir, and the sky receives -lightDir. The previous change reversed the projection due to an incorrect assumption. The old comparison captures retain their historical labels; future --legacy-sun-projection captures reproduce the reversed regression. Unit tests now pass incoming direction and check an overhead occluder.
- Physical sky keeps the authored solar spectrum, then applies atmospheric transmittance.
- Cached cloud volume integrated into sky radiance with exponential extinction, sun visibility and phase approximation. Diffuse and specular LUTs consume the same cloudy sky; sky solar disk is attenuated by cloud transmittance. This is a static procedural far-field layer, not a fully animated cloud system or cloud shadow map.
- Physical wet pavement now uses an actual dielectric water-film lobe with Fresnel, substrate attenuation, sun specular and sky reflections. SSR suppression is relaxed selectively for wet dielectric surfaces; local DXR remains approximate. Wetness comes from the material, not ocean geometry.
- DDGI warmup confidence prevents incomplete history from replacing all fallback environment lighting immediately. No artificial constant ambient term was added.

No Windows/DXC/GPU run was possible in the edit session. Verify the scene visually and use the existing DX12 validation tools.
