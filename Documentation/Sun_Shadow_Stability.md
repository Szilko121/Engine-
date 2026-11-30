# Sun shadow stability
The 8x MSAA report implicates directional shadows, which use a separate single-sample depth texture. MSAA alone cannot fix their temporal instability.
- Replace sparse blocker-driven PCF radius with deterministic 5x5 tent PCF.
- Use triangle-plane analytical receiver depth correction with a grazing-angle bound, not camera derivatives or bump-mapped normals.
- Snap light-space depth as well as XY; use matching 8% guard bands in CPU and shader; bound raster slope bias.
- Sun shadow disable now bypasses CSM shading. Keep CSM enabled by default; the experimental FORCE_OPAQUE DXR sun contact pass is independently opt-in, because it can self-occlude and shadow masked leaf holes. GI, direct CSM shadows and other DXR paths are not removed.
- Validate 1/2/4/8x, DDGI off/on, sun shadows off and contact pass separately. Run tools/ValidateSunShadows.ps1. Captures are separate runs, not a continuous sequence or proof of flicker elimination. No Windows, DXC or GPU run performed here. Fixed PCF trades adaptive sun penumbra for stability.


## Continuous sunlight follow-up
- Atmosphere frame slots now use a canonical 2 m observer altitude key and exact sun, medium and cloud inputs. This avoids alternating stale sky/IBL LUTs due to independent relative tolerance caches. A moving sun can require more LUT rebuilds; measure GPU timings rather than assuming a speedup.
- CSM uses a continuous orthonormal basis for the visible sun hemisphere, removing the old abs(y)>0.99 axis discontinuity. The light-space view is assembled from snapped coordinates directly. Regression tests cover the former switch and sub-texel translation.
- Sky projection does not use Halton jitter: the analytic solar disk has no sky motion-vector reprojection. Geometry jitter and TAA remain enabled as configured. Significant changes in sunlight angle, intensity, color, disk size or shadow enable state invalidate TAA color history, not geometric motion history.
- These are source-level corrections, not proof of the reported symptom's sole cause. Validate on Windows using ValidateSunShadows.ps1 and ValidateTemporalSpeckle.ps1, with the sun stationary, then rotating through 8 degrees from zenith; test GI on/off and TAA on/off, camera motion, resize and material previews. No Windows, DXC or GPU test performed in this edit environment. NRD and post-AO/SSR temporal reconstruction remain separate work.


## Red sunlight whole-frame color flash (BMW Daylight)
User video 2026-11-30: fixed camera, Inspector RGB 1,0,0 in both frames, entire lit asphalt and vehicle alternate red and neutral for isolated frames. The sky and scene geometry stay largely unchanged. This is different from CSM edge shimmer. Surface lighting now reads the same explicit view-level root constants as the sky; the renderer rebinds them after DDGI and before any geometry draws. Existing b0 layout is retained for compatibility; no exposure or material changes. This isolates sun direction, angle, RGB and intensity from per-draw upload data, but the video alone does not establish whether the underlying flash came from those uploads, TAA, GPU execution or presentation.
Run tools/ValidateTemporalSpeckle.ps1 -RedSun to load the actual BMW Daylight scene, set its directional light to red in memory only, and capture the final 120 of 1200 frames for each GI/TAA combination. The legacy atmosphere reproduces a neutral sky environment with colored direct sunlight. Capture readback serializes the GPU and cannot rule out in-flight or presentation races; additionally observe a live unsynchronized recording. No Windows, DXC or GPU execution in this edit environment. The project's older standalone Scene.hlsl asset is not the native shader mirror and is unchanged.
