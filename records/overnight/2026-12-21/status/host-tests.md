# host-tests
State: ready
Updated: 2026-12-21   Branch: overnight/host-tests   Last commit: f9e8dc4 (compiles: yes, ctest: Release 383/383; Debug 364/364 at d840447)
Next action: review and merge, stage, then run the host tests below. Nothing has been run in OBS.
## Steps
- [x] test hook steps `settings`, `duplicate`  - [x] run-portable: -Sources -SyncOffsetMs -Clap -CollectionFile
- [x] scripts t21(+baseline) t25 t50-3 t51 t52 t80  - [x] judges (summarize-host.py, t15 verdict)  - [x] T52 fixtures + ctest  - [x] README
## Commands run and results
- build.ps1 Release: 383/383 at f9e8dc4; milkdobs.dll built. Debug: 364/364 (only PowerShell, README changed after).
- summarize-host/t15/t20 selftest: ok. run-portable.ps1: dry runs with no obs64.exe wrote the collections as expected.
- Judges on stored logs: T10 mute, T11 input, T11 collections, T64, T65 PASS. T10 inputs FAILS on the session-5 log only because it predates peak_hz.
## Host tests for the orchestrator
Exact commands, variables, durations and pass rules: obs/tests/host/README.md (merged tree). About 2 h 20 min in all, of which T80 is 2 h.
Make hosts/night-runs/tone-997.wav first (README, one ffmpeg line). $h assumes the scripts are merged into the main checkout.
## Files changed outside my list
obs/src/logic/AdapterLogic.h/.cpp (parse `settings`, `duplicate`), obs/tests/AdapterLogicTests.cpp, core/tests/CMakeLists.txt (MILKDOBS_COLLECTIONS_DIR).
## Decisions and doc changes to apply (all proposed)
- T25 threshold: mean dE76 <= 3 until the first measurement sets one.
- T15 with offset 100 ms: PASS if the flash is at 0 or +6 frames from the reference; the run records which.
- T21 readback: PASS means three sources made 60+ takes with their own presets; figures are informational.
- T65: private memory and USER objects are printed, not judged (finding 7a). The s7-t65 log's private memory still grew half->full (840 -> 876 MB).
- T80 repeats: all repeats after minute 10 count (no heavy-frame excuse), as docs/11 words it.
## Not done or not verified
- No script or new test hook step has run in OBS; `duplicate` and `settings` are compiled and parser-tested only.
- T21 texture input, T25 Path W and without OBS_SOURCE_SRGB: not built yet. T64 still 25 deletions, not 1,000.
- T80 uses the looping click track as "music".
