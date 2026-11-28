# SzEngine Next — Third-Party Dependency Manifest (F0)

All upstream sources below are pinned to exact stable tags/commits. No floating
`main`/`master` is used. All archives/submodules are vendored into `ThirdParty`
(junction → `E:\SzEngineNextThirdParty`) and are NOT fetched at build time.

| # | Project | Local path | Upstream | Pinned ref | SHA-1 | License | Purpose |
|---|---------|-----------|----------|------------|-------|---------|---------|
| 1 | Hillaire / UnrealEngineSkyAtmosphere | `ThirdParty/UnrealEngineSkyAtmosphere/repo` | github.com/sebh/UnrealEngineSkyAtmosphere | `master` | `183ead5bdacc701b3b626347a680a2f3cd3d4fbd` | MIT (Epic Games 2020) | Atmospheric scattering / Hillaire LUTs |
| 2 | Filament | `ThirdParty/Filament/repo` | github.com/google/filament | `v1.81.0` | `22c5385ad79d62893d2c49b8fa9b2c0f9112b1cc` | Apache-2.0 | PBR/IBL, BMW paint/chrome/glass/tire |
| 3 | DirectX-Graphics-Samples | `ThirdParty/DirectXGraphicsSamples/repo` | github.com/microsoft/DirectX-Graphics-Samples | `master` | `68a2b1e97f71642924e74c7757ca21756ad221b5` | MIT | DX12/DXR RHI patterns |
| 4 | RTXGI-DDGI | `ThirdParty/RTXGI-DDGI/repo` | github.com/NVIDIAGameWorks/RTXGI-DDGI | `v1.3.7` | `c233266e95931231961f35c842c78e7c4bdc50cf` | NVIDIA Source Code License | RTXGI DDGI global illumination |
| 5 | NRD | `ThirdParty/NRD` | github.com/NVIDIA-RTX/NRD | `v4.18.0` | `8f12a22fc90e6a3c7f5da4c9c3103633c842963a` | NVIDIA Source Code License | NRD denoising |
| 6 | FidelityFX-SDK | `ThirdParty/FidelityFX-SDK/repo` | github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK | `v2.4.0` | `7539ae8b6568ad29ed78a753404351daf3b5cca7` | MIT | FidelityFX upscaling/denoising |

Clone order (enforced to avoid GitHub rate-limiting): Hillaire → Filament →
DirectX-Graphics-Samples → RTXGI-DDGI → NRD → FidelityFX-SDK.

Submodule policy: each project's `.gitmodules` is audited at its pinned ref;
submodules are initialized with `--recursive` where required.

C: free space (~91 GB) is preserved; all clones and build artifacts stay on the
`E:`-backed `ThirdParty` junction.
