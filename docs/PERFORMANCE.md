# Performance
Measured on a Linux development sandbox with 4.6 million rules. **Not Windows figures**; run `scripts\perf.ps1` for those.
| Measure | Result |
|---|---|
| Resident memory with classifier | 28.7 MB |
| Idle CPU | about 0.01 s per 60 s |
| Blocked lookup, uncached / cached | 0.045 / 0.021 ms |
| Model load (first call) | 20 ms |
| Classification | 0.011 ms |
| Blocklist import | 24 s, 250 MB database |

VRAM and GPU inference have not been measured.
