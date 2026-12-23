# review (docs)
State: ready
Updated: 2026-12-23   Reviewed: docs 538f0d5, against overnight2/main 8b6c111
Next action: merge docs. The minor points can follow later.
## Verdict
- docs: merge. No blocker. Three .md files, no code; git merge-tree is clean.
## Checked
- Diff read in full. Results compared with progress.md (sessions 9, 10, 24, 25), MORNING.md, the worker notes and the T80 judge output in
  hosts/night-runs/o2-final. UI names compared with en-US.ini and docs/06. All relative links resolve.
- T21 and T80 are listed as failures with the recorded figures. User reports are marked as reports in docs/14.
## Minor
- docs/12 First visual (old line, not in the diff): Hybrid does not change "every 8 bars". It uses Interval (seconds), default 30 s;
  only Beat and Energy use bars (StripDirector::rescheduleAuto).
- docs/14 leaves out: readback with 3 sources has video_render p99 2.2-3.2 ms against a 1 ms budget (M5 row); T20 with auto mode had
  10 unexplained repeats and no later pass (M4 row), though Hybrid is the default; Windows 11 slows a hidden OBS (finding 5b, D38).
- README "is in use" is the user's word, but is not marked as a report there.
- T33 "one check of twelve" is in MORNING.md, not in progress.md, which docs/14 names as the source.
- progress.md M6, M7 and M10 rows are now out of date (T30-T33, T35, T70, "No support matrix"). Orchestrator's file.
## Not done or not verified
- Nothing was built or run. The dock descriptions were checked against text and strings, not by clicking.

## review (wave 2)
State: ready
Updated: 2026-12-23   Reviewed: port-obs d03ea78, release-ci 6bafe5c, against overnight2/main 8d4b427
Next action: merge both, in any order; then the four Windows host scripts named in port-obs.md.
## Verdicts
- port-obs: merge. No blocker.
- release-ci: merge. No blocker.
## Checked
- Both diffs read in full. The branches share no file; git merge-tree is clean for the pair and for each with main. No merged tree was built.
- Windows module: code moved to OsSupport.Windows.cpp unchanged in behaviour; std::atomic<shared_ptr/weak_ptr> stays on MSVC.
  Persisted names, settings keys and the source ID are untouched.
- Local ctest logs agree with the claims: port-obs 502/456, release-ci 500/456, no failure. Not re-run. Debug does not build the module.
- CI 51267588314 (d03ea78): green; Linux 496/496 with no skip, smoke PASS (OBS 32.2.0, llvmpipe, 1 leak = baseline); macOS 1 skipped.
- Release run 51266325098 (6bafe5c): windows and install ok. Runs 51259378495 and 51263109958 failed in the install job, as claimed.
- The four pinned action commits and the OBS 33.0.3 installer hash match what GitHub reports.
## Minor, port-obs
- The smoke test's judge has no check for the library dock or for either dock picture; only the log shows that they ran.
- SourceDisplay::start() returns silently, on every timer tick, when setWindow() finds no usable window: a blank picture, no log line.
- SpinPointer (macOS) spins without yielding, and the cue preview reads it on the graphics thread. Short hold; no measurement.
- THIRD_PARTY_NOTICES.md goes into the Linux and macOS packages but names only the Windows files. Fix before publishing those.
- docs/09, docs/11 and progress.md are not updated in the branch. The Flatpak cleanup change was never built.
## Minor, release-ci
- Test-Install.ps1 prints "T71: PASS", but the half beside another plugin with its own zlib/libpng has not run. Keep T71 partial in docs/11.
- Any service, driver, firewall or task change by Windows itself during the run is a T70 failure: a possible false alarm that blocks a draft.
- The status file says REVIEW was only AppRepository/swidtag. The run listed Defender, OneSettings, USOShared logs and StateRepository.
- draft-release has never run (needs a tag).
## Not done or not verified
- Nothing was run in OBS by the review. Windows host tests of port-obs, a real X11/Wayland session, T72 and macOS in OBS are open.

## review (wave 1)
State: ready
Updated: 2026-12-23   Reviewed: port-engine 0061214, app-fixes 73c9b61, dock-tests 4ac0171, against overnight2/main 2f5cd69
Next action: fix the one blocker in dock-tests, then merge. port-engine and app-fixes can merge now.
### Verdicts
- port-engine: merge. No blocker.
- app-fixes: merge. No blocker.
- dock-tests: do not merge yet. RackWidget::orderTabs() reorders the whole OBS window when the rack is docked.
### The blocker
`obs/src/dock/RackWidget.cpp`, orderTabs(): the loop walks nextInFocusChain(), which is the chain of the whole top-level
window. The final `else { head.push_back(w); }` therefore also takes OBS's own widgets once the dock is docked.
- Measured with the branch's own library in a QMainWindow (scratch probe, no window shown):
  rack header, OBS.mixer, OBS.controls, OBS.central, OBS.scenes, strip1, strip2, transport.
- Same probe without the change (app-fixes): header and transport together, then OBS.mixer, OBS.controls, strip1, strip2.
- With `else if (isAncestorOf(w))` in a scratch copy: header, strip1, strip2, strip3, transport, then OBS. [t36] still passes.
- The T36 tests miss it because the rack is always its own window there. Add a case with the rack in a QMainWindow dock.
### Merge order and conflicts
- app-fixes and dock-tests conflict in obs/src/VisualizerSource.cpp, near line 81: isTestRun() and testSlowCue() were added at
  the same place. Keep both functions. The other pairs merge without a text conflict; no merged tree was built.
### Commands run and results
- git diff overnight2/main...overnight2/<id> read in full for all three; git merge-tree for each pair
- Last ctest logs in the worktrees agree with the claims (491/453, 493/451, 488/448, no failure or skip). Not re-run.
- gh run view 51252783218: head is 0061214, all four jobs succeeded
- Both Python judge selftests pass. g++ 11 -fsyntax-only on app-fixes' Playlist.cpp and PlaylistTests.cpp: ok
### Not done or not verified
- Nothing was run in OBS. The host tests of all three packages are still open.
