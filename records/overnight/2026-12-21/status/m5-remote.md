# m5-remote
State: ready
Updated: 2026-12-21 23:50   Branch: overnight/m5-remote   Last commit: 8a0260d (compiles: yes, ctest: Release 399/399, Debug 381/381)
Next action: review and merge; then run the host tests below (nothing has been seen running in OBS).
## Steps
- [x] core RemoteJson.{h,cpp}, OscFeedback.{h,cpp}, EventPump.h + tests
- [x] obs/src/WebsocketVendor.{h,cpp}, Module.cpp, obs/CMakeLists.txt; OSC feedback in OscServer.*
- [x] obs/tests/host/ws-client.py + m5-ws.txt; Release + Debug build and ctest
## Commands run and results
- build.ps1 -Tree <worktree> (Release, with the OBS module): 399/399. -Config Debug (no OBS module): 381/381.
- ctest -R "pump|stuck handler|stopping while events" --repeat until-fail:50 (Release), :30 (Debug): pass.
- python -I ws-client.py selftest: 5/5 (made-up server); `run` refuses a non-portable folder (exit 2).
- Also changed beyond the listed files: core EventPump.h, OscFeedback.*, core/tests (3 new + CMake), OscServer.h
  comment, obs/tests/host/m5-ws.txt, one line in third_party/obs-websocket/PROVENANCE.md.
## Host tests for the orchestrator (exact command, duration, pass rule)
Stage the merged build first. T40+T41, about 3 min (turns obs-websocket on in the portable OBS only: port 4466,
password required, listens on all interfaces; OSC 9010/9011; restores both config files afterwards):
`python -I D:\Dev\Hobby\MilkDOBS\obs\tests\host\ws-client.py run --obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 --presets "D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop" --wav D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav --out D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\m5-ws`
Pass: exit 0 ("PASSED: 0 failed checks"); OBS log says "vendor 'milkdobs': 6 of 6 requests registered"; run-portable.txt exited_cleanly True.
T41 absent, about 1 min (PowerShell):
`$env:MILKDOBS_TEST_NO_WEBSOCKET='1'; pwsh -File D:\Dev\Hobby\MilkDOBS\obs\tests\host\run-portable.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 -Script D:\Dev\Hobby\MilkDOBS\obs\tests\host\quit-only.txt -Presets "D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop" -Wav D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav -Out D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\m5-nows; Remove-Item env:MILKDOBS_TEST_NO_WEBSOCKET`
Pass: clean exit; log has "obs-websocket is not available" exactly once and no "vendor 'milkdobs'" line.
T42: unchanged (m5-osc.txt + send-osc.py).
## Decisions and doc changes to apply (docs/07; mark proposed)
- Replies: "result" accepted|queued|rejected, "reason" = invalid_json, too_large (>8192 bytes), invalid_args,
  invalid_target, unknown_verb, unknown_strip, unknown_link, no_targets, no_leader, no_clock, internal_error.
- obs_data keeps only arrays of objects: lists go as [{"uuid":..}]/[{"tag":..}] or "a,b"; replies use objects only.
- Args: preset; tag; quantize, style|blend; state, mode; key, value (checked by the settings schema); rating;
  op+tag; leader; reach; group; value (crossfade); factor; subscribe_beats {enabled}.
- GetStrips {strips}, GetStrip {strip}, ListPresets {total, offset, presets}; tags is "a,b"; optional uuid/position
  picks the folder (default first strip). GetClock/GetMaster: leader, valid, bpm, beat (1-based in bar), bar, beats_per_bar.
- TakeArmed and LeaderChanged are not sent (not in docs/07's list). seq is remembered per origin: all clients share it.
- OSC feedback: controller.json {"osc_feedback": true, "osc_feedback_port": 9011}, 127.0.0.1 only; beat is "i".
- Test hook: MILKDOBS_TEST_NO_WEBSOCKET=1. "State of the code": vendor API and feedback implemented, not qualified.
## Not done or not verified
- No OBS run: vendor registration, requests, events, OSC feedback, ws-client `run`, EXIT/unload teardown.
- m5-picture: fill masterLeaderBeat() in obs/src/WebsocketVendor.cpp (GetMaster says valid=false until then).
- ListPresets rating/tags/lastPrepareMs are empty until the M6 library; set_leader "link" is rejected by the bus.
- A command to a strip that is not playing yet replies accepted and is only logged as ignored.
- Seen in code, not tested, not changed: Playlist::scanFolder returns path.string() (ANSI on Windows) while the
  source reads these as UTF-8, so non-ASCII preset or folder names may fail to load.
