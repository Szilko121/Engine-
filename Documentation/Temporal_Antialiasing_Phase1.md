# Temporal anti-aliasing (phase 1)

Branch feature/renderer2. Baseline commit 9a8b11c.

Goal: the temporal foundation every later stochastic effect (soft shadows, area
lights, Lumen-style GI) depends on, plus removal of geometric aliasing while the
camera is static or panning.

## What was added

| Piece | File |
| --- | --- |
| Accumulate shader (`TAAVS`, `TAAPS`) | `shaders/TAA.hlsl` |
| History ping-pong pass, own root signature and PSO | `src/Renderer/DX12/TAARenderer.{hpp,cpp}` |
| Sub-pixel projection jitter (Halton 2,3 / 16 phases) | `Application::DrawScene` |
| Copy of the accumulated image into the scene colour read by the tonemap | `DX12Context::CopyIntoSceneOutput` |
| Multi-frame capture (`--capture <file> --frames <n>`) | `main.cpp`, `Application::SetCaptureFrame` |
| Jitter-rotated ordered alpha mask (glass dither) | `Scene.hlsl`, `SceneMaterial.hlsli`, `FrameCB::TemporalControls` |
| Headless A/B hooks (`SZENGINE_MSAA`, `SZENGINE_TAA`, `SZENGINE_CAPTURE_ORBIT`, `SZENGINE_CAPTURE_SIZE`) | `Application` constructor / `Run` |

## Pipeline position

```
surface pass (colour + motion)  ->  ResolveSceneColor (MSAA resolve)
    ->  TAAPS (colour, velocity, history)  ->  CopyResource into scene colour
    ->  ToneMap  ->  composite
```

The pass runs inside the scene viewport and only covers `m_SceneRect`; motion
vectors are encoded viewport-relative (`RG = previous - current` UV), so they are
converted to pixels with the viewport size before the history lookup.

## Algorithm

- Halton (2,3) offset is injected into the projection by scaling rows 0/1 with
  row 3 (`clip.xy += offset * clip.w` -> constant NDC shift inside the viewport).
- History lookup with a nine-tap Catmull-Rom filter.
- 3x3 YCoCg neighbourhood, box widened by 25% of the local extent.
- Blend `alpha = max(0.08, saturate(velocityPx / 16))`; luminance rejection
  (>35% local change) and off-screen history force `alpha = 1`.
- Surfaces without motion vectors (terrain, vegetation, city, particles) fall
  back to zero velocity and `alpha >= 0.5`, so they still converge on a static
  camera without long trails.
- Two history targets per view; the first two frames after creation are hard
  resets because neither target has been written yet.

## Validation performed

- `dxc -E TAAVS vs_6_0` / `-E TAAPS ps_6_0` compile clean.
- MSBuild Release x64, `build/MyEngine.sln`: success.
- `--bmw-daylight --capture build/taa-on60.bmp --frames 60`: 61 frames
  accumulated, captured image has no ghosting; the difference to a no-TAA
  capture is confined to geometric edges.
- `--bmw-sunset --benchmark high`: 1920x1080, 3.37 ms GPU average, no DX12
  validation errors, exit 0 (0.2% slower than the baseline 3.39 ms).

### Measured quality (1280x720, BMW daylight, static camera)

| Configuration | Hard-edge pixels (luma step > 40) | Notes |
| --- | --- | --- |
| 1x MSAA, no TAA | 6.23% | 57 184 px |
| 1x MSAA, TAA 60 frames | 5.46% | 50 144 px, -12.3% |
| 4x MSAA, no TAA | 3.78% | 34 719 px |

Detail preservation is intact: the luma standard deviation of the licence-plate
text region is 42.53 without TAA and 42.30 with TAA, the car body 21.63 vs 21.73.
TAA keeps edges sharper than a converged average on purpose (variance clip), so
it does not yet reach 4x MSAA edge quality; the gap is the sharpen/TSR-style
reconstruction that is still missing.

### Motion / ghosting

`SZENGINE_CAPTURE_ORBIT=<deg/frame>` yaws the camera in place during a capture
run, so the motion vectors are real. Tested at 0.15, 1.5 and 6 deg/frame against
the same camera without TAA:

- 0.15 deg/frame (velocity 2-4 px): 2.5% of pixels differ, all on edges.
- 1.5 deg/frame (velocity ~32 px): 0.79% differ; the `speed / 16` term already
  forces `alpha = 1`, so the resolve contributes almost nothing and no trail can
  form.
- 6 deg/frame: 0.50% differ, same reason.
- No trailing smear was observed at any speed.

### Alpha-tested glass

The first motion test exposed a real bug: the ordered alpha mask used for glass
when MSAA is off was locked to screen pixels (`Scene.hlsl`), so during a pan the
mask stayed still while the surface moved. A screen-locked pattern cannot be
averaged by the resolve pass - it only smears. The mask is now rotated by the
temporal jitter phase (`TemporalControls.x`), which lets the accumulator converge
to true coverage. The 60-frame A/B shows the glass checkerboard largely replaced
by a smooth 50% blend.

## Known limitations

- Terrain/vegetation/city/particles emit no velocity yet; they accumulate with
  zero velocity. Adding `SV_Target2` velocity to those passes is the next
  correctness step.
- No depth-based disocclusion test (MSAA geometry buffer is `Texture2DMS`), no
  history-reactive masking and no post-TAA sharpening. A 1-pixel geometric line
  correctly gets partial coverage instead of one aliased sample, which reads as
  slightly softer lines until a sharpen/TSR-style upscale exists.
- Jitter is applied per view; a view that changes size drops its history (target
  recreation sets `historyValid = false`).
- Small or thin dithered glass panes still show a residual mask after the fix,
  because the neighbourhood clamp keeps the history close to the current frame
  where coverage is far from 50%. Full convergence needs the clamp to be driven by
  history variance rather than by a 3x3 box (variance clipping, next phase).
- The `--frames` capture path previously crashed because `ImGui::Render` ran
  without `NewFrame` when the UI was skipped; capture runs now skip the ImGui
  submit entirely.

## Next

Physical mode cleanup (demo lighting hacks, AgX default, eye adaptation), then
PCSS/contact shadows, then LTC area lights, then the Lumen-lite screen-probe GI.
