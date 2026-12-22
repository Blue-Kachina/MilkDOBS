# fix-w1
State: ready (implemented, not qualified: no host run yet)
Updated: 2026-12-22 00:04:38   Branch: overnight/fix-w1   Last commit: 038bb86
Next action: orchestrator merges the branch, stages it and runs the two host tests below
## Steps
- [x] T50 cue restore   - [x] T40 order   - [x] Release and Debug build + ctest   - [ ] host runs
## Causes
- T50: nothing read preset_cue. Also, save wrote the PARKED preset (the one Back returns to) into preset_cue after each take:
  strips 1 and 3 of the test had no cue at all. Restoring that as an operator's cue would have stopped auto mode.
- T40: not a product race. StripDirector::fire publishes TakeFired, PresetChanged, CueState on one thread, the bus numbers
  them under its lock and EventPump emits them from one thread. obs-websocket then sends each event from a thread pool
  (its dll imports QThreadPool::start; its pdb has a std::function lambda in WebSocketServer::BroadcastEvent and
  CreateFunctionRunnable). INFERRED from those symbols and known 5.x source; wave 1 kept no seq values to prove it directly.
## Changed comparison in obs/tests/host/ws-client.py (reversible)
- Why: the vendor API has no send confirmation, so arrival order cannot be guaranteed by the plugin.
- What: events are sorted by our own seq before comparing. Same events, same fields, same strict equality; a missing event
  or another PUBLISHED order still fails (selftest covers both). To reverse: drop the sorted() in t40_trace.
- Core contention test added for the published order. It passes on the old code too: the product order was already right.
## Commands run and results
- build.ps1 Release and Debug: see the reply. ws-client.py selftest: pass. summarize-host.py selftest: pass.
- Mutation: with restoreCue disabled, 3 of the new T50 tests fail.
- New T50 judge on the wave-1 logs: FAIL (as it should); on logs edited to the expected result: PASS.
## Host tests for the orchestrator
- T50: t50-save3.txt then t50-reopen3.txt as in obs/tests/host/README.md (30 s + 25 s). BOTH must be rerun: the old save log
  has no preset_cue_kind. Pass: judge says T50: PASS.
- T40: ws-client.py run as in wave 1. Pass: "PASSED: 0 failed checks".
- T52 (settings loading) once more, because a settings key was added.
## Decisions and doc changes to apply
- New persisted key preset_cue_kind (cue, auto, parked, unset), settings_version stays 2. Add to D11 in docs/01.
  Older collections (unset): cue in manual mode, auto's own in auto modes, so auto never stalls.
- A saved cue whose file is gone is logged and dropped. An armed take is not restored, only its cue.
- docs/05 and docs/07 are edited on the branch.
## Not done or not verified
- Nobody has seen the restored cue in OBS. The glue in VisualizerSource.cpp (save before ready, missing file) has no unit test;
  T50's new "preparing" step covers the save, nothing covers the missing file in a host.
