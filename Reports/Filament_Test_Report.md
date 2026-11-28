# GPU and editor tests

The first Release capture reported a mismatched descriptor heap when switching from sky to scene geometry. The fix isolates the sky LUT slots in the sky root signature. See palm-retest.log and palm-retest-errors.log for the subsequent GPU validation run.

The second run revealed eight atmosphere LUT state errors. The LUT resources now start in UAV state and transition to both pixel and non-pixel shader read states. Final Release run exited 0 and reported zero DX12 validation errors. See final-gpu.log and BMW-Palm-gpu.bmp.

The common direct-light and DFG run exited 0. See dfg-run.log and dfg-errors.log. The final layered AO run is recorded in layered-run.log and layered-errors.log.
