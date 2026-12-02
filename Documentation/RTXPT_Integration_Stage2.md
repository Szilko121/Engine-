# RTXPT integration — stage 2: ray hit materials and light sampling

This stage extends the native DXR GI path. It does NOT activate the upstream
RTXPT backend; the pinned upstream sample remains a separate reference executable.
See RTXPT_Integration.md for the baseline, setup and remaining renderer bridge.

## Shared ray material ABI
- TraceInstance now captures roughness, reflectance, coat parameters, leaf
  transmission, map offsets and channel flags. The structured GPU material
  record is 96 bytes (six 16-byte vectors); C++ and the three shader copies
  share its layout.
- Keep linear base color separate from metalness. Raw BGRA textures are
  decoded to linear per tap and bilinearly filtered; alpha/ORM are not
  sRGB-decoded. Standalone maps, the existing albedo atlas, legacy forest
  ground, pine and hornbeam data are now available to secondary rays.
- Alpha coverage uses the corresponding red mask or alpha channel. The
  old legacy FORCE_OPAQUE reflection/contact path still excludes the
  same three legacy foliage layers via a separate instance mask.
- Metallic B-map sampling and conservative dielectric/clearcoat diffuse
  energy allowance reduce excessive diffuse bounce on metallic surfaces.
  Roughness and coat parameters are carried in the ABI for later specular
  BSDF integration, not yet evaluated as complete layered scattering.
- Derive outward geometric normal from triangle positions oriented with
  authored normals; use the inverse transpose for nonuniform scaling.
  Smooth interpolated normals shade direct light; geometric normals gate
  direct lighting and determine ray offsets and cosine-bounce hemisphere.
- Material records and mesh/texture resource identity changes invalidate
  screen GI history and shorten probe history. In-place texture updates
  using the same GPU address and continuous transform changes are not
  detected by this signature.
- TLAS and material descriptor loops share ValidGeometry(); BLAS cache
  identity includes both vertex and index buffer addresses. Old BLAS cache
  lifetime policy remains; dynamic skinned mesh refits are not implemented.

## Native light sampling
The previous first-64-light cutoff is replaced. Up to eight local lights
are evaluated at each ray hit. With <=8 lights the exact sum is retained;
larger sets use a Vose alias table with global power weights and a 10%
uniform mixture. Each sampled contribution is multiplied by inverse PMF
divided by the sample count. Every light remains eligible, including
off-screen lights. Sun evaluation is separate.

Raw buffer ABI: existing 32-byte header; 64 bytes per light; 16 bytes per
alias entry; then tile headers and light indices. Raster tile offsets
are still read from the original header. Alias table entries are
float threshold, uint alias, float inversePmf, uint reserved.

The estimator is a baseline next-event estimator, not ReSTIR or NEE-AT.
It is unbiased in the ideal sampling/weight arithmetic model; the
existing radiance clamping, finite precision, diffuse-only transport and
cache reconstruction remain approximations. Global power weights do not
guarantee low variance for many localized lights, and stochastic light
sampling can introduce visible noise until denoising is improved.

## Tests and verification
- LightAlias.hpp and TestLightAlias.cpp compiled under C++20 with
  -Wall -Wextra -Werror -pedantic. The executable passed 106 cases
  including empty/uniform, extreme weights, invalid weights, 10,000
  lights and 100 seeded random distributions. The GitHub blob SHAs
  match the locally compiled files.
- SzLightAliasTests is included in the editor CTest suite (assertions
  remain enabled in Release); SzTests depends on the test executable.
- TestRTXPTIntegration.py has extra source contracts for ABI, shader
  mirrors, instance masks and light buffer offsets.
- No Windows build, DXC or DXR GPU execution in this editing session.
  Run Debug and Release, GPU validation and compare Cornell/BMW/Palm
  captures. In particular test masked foliage, nonuniform transforms,
  rough vs metallic materials, material edits, many lights and camera
  motion. Do not infer frame rate or exact image quality from CPU tests.

## Remaining
Native RTXPT scene/device bridge; full BSDF and specular/refraction
paths; environment/emissive/area light sampling; SHaRC cache,
NEE-AT/ReSTIR and NRD/DLSS-RR integration, denoiser guides; material
serialization compatibility; GPU profiling. Existing analytic sky and
unsupported glass, procedural/wet material models remain approximations.
