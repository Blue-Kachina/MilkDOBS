# review (wave 2: m7-interop, m6-model, m10-package)
State: ready
Updated: 2026-12-22 00:38   Reviewed: cf16506, 8a195bb, 920e7f8 against overnight/main a1fbcef
Next action: orchestrator merges m7-interop. m6-model and m10-package each need the one small fix below, then merge.
(Wave 1's review said: merge m5-picture, m5-remote, host-tests; it is replaced by this file.)
## Verdict
- m7-interop: merge. No blocking finding.
- m6-model: do not merge yet. One blocking finding, a one-line fix plus a test.
- m10-package: do not merge yet. One blocking finding, in the user guide only.
## Blocking
1. m6-model core/src/ControlBus.cpp:353: updateStrip() writes `strip.link = info.link`. Runtime::setStripTiming
   (obs/src/Runtime.cpp:269-275) copies the strip, then calls updateStrip. The new `link` verb changes link in between on another
   thread, so an accepted link is silently undone. Reproduced on the bus in scratch: 52 to 60 of 20000 links lost while another thread
   kept updating quantize (rare in real use). Fix: updateStrip leaves link alone, as it does follow; add a contention test.
2. m10-package docs/12-operations.md:67: the obs-websocket example sends `"verb": "next"`. There is no such verb (parseVerb knows
   `cue_next`), so the reply is rejected, unknown_verb. `next` exists only as an OSC address and a hotkey name.
   Fix: `cue_next`, and say that a `take` must follow for it to be seen.
## Commands run and results
- git merge-tree: the three merge with overnight/main and with each other without conflict. My first pass left a few unreferenced
  objects in the repository's object store; no branch, index or worktree changed. The merged tree itself is in scratch.
- build.ps1 on the merged tree in scratch: Release with the OBS module 449/449, Debug 429/429, none skipped.
- [interop] tests of the merged Release build, 5 more runs: all passed. summarize-host.py selftest (m7): ok.
- libobs 31.1.1 source: a new GS_SHARED_KM_TEX texture is locked by its creator, as m7 assumes; acquire returns at once at 0 ms.
- m10: SHA256SUMS matches the zip and the installer; the contents list matches the claim. Installer not run.
## Not verified
- Nothing was run in OBS. m7's `share` and `read` faults and all libobs calls are reviewed by reading only.
- release.yml and Get-ObsSdk.ps1: read only, never run. T70 and the loading half of T71: not run.
- The package was built from the m10 branch alone: build it again from the merged tree (m7 makes the module import d3d11 and dxgi;
  both are on the allow list).
