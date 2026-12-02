# RTXPT integration — stage 3: sampled layered opaque light transport

Baseline: a1a6c2ef5d7eae97eb2addc9c9a6326146771aaf (stage 2).
The changes below execute in the native DXR probe/screen GI shaders.
The upstream RTXPT 1.9.0 reference remains a separate executable.
Do not describe this branch as a complete upstream RTXPT integration.

## Layered material transport
- GIBSDF.hlsli implements an original linear-space isotropic GGX
  distribution, Smith G1 masking, Schlick Fresnel, diffuse base,
  metallic specular and dielectric clearcoat, including interface
  attenuation of the underlying layer. It evaluates f*cos(theta)
  and the full mixture PDF together.
- Sample one diffuse/specular/coat lobe; use all lobes in the evaluation
  and PDF. Invalid GGX reflection directions terminate (no biased
  resampling). Next-event estimation and continuation rays use the
  same sampled material and BSDF. This is NDF sampling, not VNDF.
- GITraceSurfaceRadiance runs an iterative bounded path with emissive
  hits, shadowed analytic lights, throughput and Russian roulette
  after the second hit. Delta analytic lights are sampled by NEE.
  Probe presets 64/128/256/512 directions allow 2/3/4/4 hit iterations.
  The screen gather uses one hit at 64 and two at 128+.
  Primary probe rays/frame and the two half-resolution screen rays
  remain unchanged; secondary rays and shading can increase GPU cost.
- Frame-dependent random seeds reduce repeated continuation patterns.
  Analytic sky remains a separate raster contribution (miss radiance
  remains zero in the GI passes); no double-counted environment was
  intentionally introduced. Emissive geometry is hit-sampled only,
  not explicitly importance sampled. Sun is still a delta approximation.
- Normal and geometric hemisphere constraints prevent the path from
  continuing through the wrong surface side. Shading-normal transport
  remains an approximation; no full adjoint correction is implemented.
- This is an opaque reflective layered model. It is not a full spectral
  or transmissive BSDF, and no new primary reflection pass is added.

## Texture and material ABI
- Native GPU material record grows from 96 to 128 bytes (eight 16-byte
  fields), with checked C++ size, mask/normal offsets, roughness channel,
  roughness contrast/floor and normal strength.
- Ray hits sample roughness and normal textures, plus existing sRGB
  base color and metallic maps. Supports standalone packed maps,
  hornbeam, pine/forest normal maps and the existing atlas normal table.
- Reconstruct a world-space triangle UV Jacobian using the instance
  transform; sample tangent-space normals with the raster -Y convention.
  Invalid/degenerate tangent frames and normals facing away from the
  geometric hemisphere fall back to the original interpolated normal.
- Approximate the ray footprint from hit distance, incidence and UV
  density, widen with roughness, choose and blend mip levels for packed
  chains when available. Atlas table and mip reads have bounds checks.
  This is a bounded ray-cone approximation, not full ray differentials.
  Alpha visibility still uses the base mip; no texture streaming or
  opacity micromap baking is implemented here.

## Verification
- tools/TestGIBSDF.py ran locally: 5/5 passing. Includes 120,000 seeded
  Monte Carlo samples across three materials, numerical quadrature,
  reciprocity, nonnegative PDF, mip layout and roulette expectation.
  The uploaded file matches the locally executed Git blob
  bfbd9a370fa12ce5d6a4bf230160d70a194987af.
- 11 static checks passed: four shader mirrors, BSDF call sites,
  bounded transport, bounce budgets, temporal seed, texture paths,
  removal of old diffuse core and alpha-aware query masks.
- tools/TestRTXPTIntegration.py updated to verify the 128-byte ABI.
  Its full suite was not executed in this session.
- tools/ValidateRTXPTShaders.ps1 compiles six native DXC permutations
  (probe CS, screen VS, screen PS 1x/MSAA, composite PS 1x/MSAA),
  verifies mirror hashes and produces diagnostics in Reports/RTXPT.
  Supply -Dxc if a compatible Windows SDK compiler is not discovered.
- .github/workflows/rtxpt-shaders.yml adds Windows CI for the equation,
  ABI and direct DXC checks on this branch. At commit 1405c893 no
  workflow run was returned by GitHub at the first status query.
- Windows/DXC, D3D12 PSO creation, DXR and final GPU rendering were
  not verified locally; treat this as an experimental branch until
  those checks pass. No FPS or image quality claims without captures.

## Next necessary integrations (not implemented by this stage)
1. Genuine SHaRC SDK cache update/resolve/query with compatible resources,
   camera-relative grid and reset handling; directional glossy transport
   cannot be replaced by an undirected diffuse cache without safeguards.
2. Upstream RTXPT device/scene bridge and NEE-AT/ReSTIR sampling.
3. Full primary indirect specular, refraction/IOR, layered water and
   foliage transport, emissive/area light sampling and occluded sky.
4. DLSS Ray Reconstruction or NRD guides, temporal reconstruction,
   native viewport/runtime output, performance budgets and GPU validation.

Preserve the current stable feature/renderer2 branch. Do not merge this
experimental branch before DXC/Windows and scene regression testing.
