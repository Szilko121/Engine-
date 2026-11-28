# Performance report

The first run enabled GPU Based Validation and reported a median GPU time of 15.75 ms. It also reported DX12 errors, so that number is unsuitable for before/after comparison. A matched Release benchmark with validation disabled remains pending.

Release run on RTX 5090 with debug validation and VSync disabled:

[    6.669] [INFO ] [Perf] Frame timing: 299 frames | interval ms avg 20.07 p50 5.55 p95 5.74 p99 7.51 max 4308.57
[    6.669] [INFO ] [Perf] CPU ms | UI build p50 0.15 p99 0.40 | record p50 0.51 p99 2.33 | present wait p50 3.58 p99 3.93 | GPU p50 1.27 p99 4.44
