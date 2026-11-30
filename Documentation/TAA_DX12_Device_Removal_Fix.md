# TAA device-removal fixes

Report: DXGI_ERROR_DEVICE_HUNG (0x887A0006) after TAA phase 1, baseline 172139f.

Confirmed source defects:
- TAA read an MSAA motion resource via Texture2D; now Texture2DMS with nearest depth sample is selected for MSAA, and normal Texture2D at 1x.
- The history-copy pass restored the output to RENDER_TARGET, contrary to the next frame's SRV read and its transition-before state. Now COPY_SOURCE -> PIXEL_SHADER_RESOURCE.
- TAA copied descriptors from a shader-visible heap and rewrote the same descriptors every frame. The new heap is constructed directly from resources, immutable until a new generation, with retained resource references.
- Shared mapped constants were overwritten before completion; now root constants are recorded in the command list.
- Resize retirement was based on a fixed number of generations, not completion. Frame-slot retirement uses the existing fence protocol.
- TemporalControls was accidentally initialized into the Foliage field in FrameCB. Assign the actual named field.
- Bound viewport neighborhood sampling and reject history outside viewport. Skip invalid render calls and avoid copying stale output.

GPU execution not performed in this edit session. The error code alone does not establish a single root cause. Validate the actual editor with 1/2/4/8x MSAA, TAA on/off, material preview, resizing and scene changes.

## Diagnostic and recovery controls

Editor Rendering menu now exposes TAA. Command-line `--no-taa` provides a safe diagnostic bypass; `--taa` explicitly enables it. The material-sphere preview uses MSAA only. The DRED page-fault setting is enabled before device creation, and breadcrumb capture is forced in debug/validation mode. Device removal reports DRED and validation errors when available, and fence UINT64_MAX is no longer treated as completion. `tools/ValidateTAA.ps1` exercises the editor at 1x, 2x, 4x, 8x with TAA on/off, checks active sample count and DX12 validation, saves captures. No GPU tests have been executed by the author of this patch.
