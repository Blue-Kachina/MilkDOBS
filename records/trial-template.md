# Trial record (copy for each run)

[Acceptance criteria](../docs/11-verification.md) / [Progress](progress.md)

## Provenance

- Trial ID, date, operator, MilkDOBS commit and build ID, test IDs
- Windows edition and build, CPU, GPU(s) with driver version, power plan, hybrid GPU state
- **Overlays and recorders, and whether each was on or off:** NVIDIA Instant Replay / ShadowPlay, Game Bar, Discord, Steam, RTSS
- OBS build (stable or beta), portable profile path, renderer (D3D11, GL or Metal), base and output resolution, FPS, encoder, process priority
- MilkDOBS: delivery path (R, W, L or M), quality setting, number of sources and their sizes, decks with cue preview on
- projectM DLL hash and patch set; preset list or seed used (saved with the trial)
- Audio inputs per source, and any sync offset set on them
- Duration, signal, and exact steps to reproduce

## Observations

| Metric | Baseline (source hidden / dock closed) | Test | Units and evidence |
|---|---|---|---|
| Repeats per source (visible, after warm-up) | | | count |
| LIVE deck frame time p50 / p99 / max | | | ms |
| `video_render` per source p50 / p99 | | | µs |
| Prepare time p50 / p95 / max; slips | | | ms / count |
| Take timing error (fired V − boundary V) | | | frames |
| OBS Stats: rendering lag, encoding lag, skipped | | | frames / % |
| GPU utilisation and memory | | | % / MiB |
| CPU, private memory, handles, threads (start → end) | | | %, MiB, count |
| A/V offset (start, middle, end) | | | ms ± uncertainty |
| Interop mode and fallbacks | | | text |

## Result

| Test IDs | Expected | Actual | PASS / FAIL / BLOCKED / NOT RUN |
|---|---|---|---|
| | | | |

Add:
- anomalies, with a minimal reproduction;
- what was changed between runs (one variable at a time);
- the next action.

Keep traces and recordings out of git unless they were chosen on purpose and reviewed. No personal media is needed: use the synthetic sources and the bundled presets.
