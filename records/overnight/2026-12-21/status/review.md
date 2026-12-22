# review (wave 1: m5-picture, m5-remote, host-tests)
State: ready
Updated: 2026-12-21 23:28   Reviewed: 974cadc, 8a0260d, f9e8dc4 against overnight/main 6be46a5
Next action: orchestrator merges all three, then makes the two integration edits below before the host tests.
## Verdict
- m5-picture: merge. m5-remote: merge. host-tests: merge. No blocking finding.
## Integration edits (no worker owns them)
1. obs/tests/host/summarize-host.py:60 expects `live='...' audio_late_by_us`; m5-picture puts ` fade=... cross_gain=... picture_level=...`
   between them. After the merge `live` is None and T50's "same presets on screen" always passes. Use
   `live='(.*?)'(?: fade=| audio_late_by_us)`, put the new fields in the selftest line, and fail T50 when live is None.
   T50 still compares preset_live in its settings check, so its verdict is not wrong meanwhile.
2. obs/src/WebsocketVendor.cpp masterLeaderBeat() is a stub, so GetMaster says valid=false. Fill it from
   Runtime::masterSnapshot(). MasterSnapshot.beatInBar counts from 0, LeaderBeat.beat from 1. ws-client.py checks only the keys.
## Commands run and results
- git merge-tree: the three branches merge with no conflict (objects written to scratch only).
- build.ps1 on the merged tree in scratch, Release with the OBS module: build OK, ctest 404/404. Debug of the merged tree: not run.
- Release core tests of each branch, run again: all passed. The four Python selftests: ok.
- T50 judge on made-up logs: wrong presets FAIL in the old stats format, PASS in the merged format (edit 1).
## Not verified
- Nothing was run in OBS. Host scripts, vendor registration, teardown and the new test hook steps are reviewed by reading only.
