# m7-interop
State: ready
Updated: 2026-12-22 00:30   Branch: overnight/m7-interop   Last commit: cf16506 (compiles: yes, ctest: 417/417 Release, 397/397 Debug)
Next action: merge, stage, then the host tests below. Nothing here has run inside OBS yet.
## Steps
- [x] engine/InteropPublisher; FramePublisher and Deck use it and fall back to readback by themselves
- [x] source: key delivery_path, status InteropFallback + reason, shared textures, 0 ms lock, stats delivery= shared_busy=
- [x] tests, T24 host script and judge, docs 04/05/09
## Commands run and results
- build.ps1 -Tree <worktree>: exit 0, 417/417, none skipped. With -Config Debug: exit 0, 397/397.
- milkdobs_engine_tests [engine], 10 times in each configuration: 20/20 passed.
- Covered: byte-identical picture against readback (publisher, and a whole deck with projectM); forced faults extension, adapter, register, publish; real bad LUID, bad handle, wrong size; locked mutex; two threads and two devices at slack 0/1/2, no torn or wrong picture, mutex never busy.
- python -I obs/tests/host/summarize-host.py selftest: ok.
## Host tests for the orchestrator (variables, Run and Log: obs/tests/host/README.md)
- T24, 50 s each: foreach ($f in 'extension','adapter','register','share','publish','read') { Run t24-interop.txt "t24-$f" @{Settings=@{delivery_path='zero_copy'}; ExtraEnv=@{MILKDOBS_TEST_INTEROP_FAIL=$f}}; python -I $h\summarize-host.py t24 (Log "t24-$f") $f }
  Pass: the judge prints PASS. publish and read lose frames when they strike, so a few repeats are expected there.
- T21, 2.5 min each: Run t21-three.txt t21w @{Sources=3; Settings=@{delivery_path='zero_copy'}; TimeoutSeconds=400}; Run t21-baseline.txt t21wb @{NoVisualizer=$true; TimeoutSeconds=400}; python -I $h\summarize-host.py t21 (Log t21w) (Log t21wb) --zero-copy
  Pass: the judge. It now also fails a run that fell back to readback. Expect the p99 figure to miss (see below).
- T25 Path W, 25 s: README "T25" with Settings=@{quality=100; delivery_path='zero_copy'}. Pass: the judge, and delivery=zero_copy in the source's "destroyed:" log line.
- Readback again, 2.5 min: T21 without delivery_path, because pullDeck() changed. Pass: as in wave 1.
## Finding: T21's budget is at risk
OBS's lock + copy + unlock costs 100-140 us p50, 0.3-0.7 ms p99 of CPU time at 1080p (engine-level timing, not in OBS, other builds may have been running). The acquire call alone is 53-89 us p50, so any keyed mutex pays it, including the original docs/09 design. T21 wants video_render p99 <= 100 us for each source. The deck's publish step fell from 580-700 to 70-90 us p50.
## Decisions and doc changes to apply (docs/01, progress)
- New persisted key delivery_path = readback (default) | zero_copy. Additive, no version bump (as with preset_cue_kind).
- Path W differs from the first docs/09 text: private registered textures plus a D3D11 copy, key 0 on both sides, RGBA, OBS draws a copy. docs/09 says why. So it is "no copy through main memory", not literally zero copies.
- To decide if T21 misses its budget: raise it, or drop the keyed mutex for plain shared textures guarded by the mailbox and a GPU-finished query (cheaper, but a very late OBS GPU could then read a slot being overwritten).
- Catch2 3.9.1 crashes while printing two unequal pictures (access violation in its reporter, reproduced without GL). Do not CHECK pictures with ==.
## Files outside my list
core FrameMailbox.h (sharedSlot, slotCountFor, writeSlot), core SettingsSchema.cpp, their tests, obs AdapterLogic.*, AdapterLogicTests.cpp, dock/ControllerDock.cpp (one line: InteropFallback keeps the cue line), en-US.ini, obs/tests/host README, summarize-host.py, t24-interop.txt, docs 04, 05, 09. Compositor.* did not need a change.
## Not done or not verified
- Nothing seen in OBS: not the libobs calls, the picture, smoothness, the status text or the properties list.
- AMD and Intel. A mismatch on a real two-GPU machine. A lost or rebuilt OBS graphics device while zero-copy runs.
- The faults share and read live in the OBS module, so only the T24 host runs exercise them.
