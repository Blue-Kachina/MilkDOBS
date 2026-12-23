# review (wave 1)
State: ready
Updated: 2026-12-23   Reviewed: port-engine 0061214, app-fixes 73c9b61, dock-tests 4ac0171, against overnight2/main 2f5cd69
Next action: fix the one blocker in dock-tests, then merge. port-engine and app-fixes can merge now.
## Verdicts
- port-engine: merge. No blocker.
- app-fixes: merge. No blocker.
- dock-tests: do not merge yet. RackWidget::orderTabs() reorders the whole OBS window when the rack is docked.
## The blocker
`obs/src/dock/RackWidget.cpp`, orderTabs(): the loop walks nextInFocusChain(), which is the chain of the whole top-level
window. The final `else { head.push_back(w); }` therefore also takes OBS's own widgets once the dock is docked.
- Measured with the branch's own library in a QMainWindow (scratch probe, no window shown):
  rack header, OBS.mixer, OBS.controls, OBS.central, OBS.scenes, strip1, strip2, transport.
- Same probe without the change (app-fixes): header and transport together, then OBS.mixer, OBS.controls, strip1, strip2.
- With `else if (isAncestorOf(w))` in a scratch copy: header, strip1, strip2, strip3, transport, then OBS. [t36] still passes.
- The T36 tests miss it because the rack is always its own window there. Add a case with the rack in a QMainWindow dock.
## Merge order and conflicts
- app-fixes and dock-tests conflict in obs/src/VisualizerSource.cpp, near line 81: isTestRun() and testSlowCue() were added at
  the same place. Keep both functions. The other pairs merge without a text conflict; no merged tree was built.
## Commands run and results
- git diff overnight2/main...overnight2/<id> read in full for all three; git merge-tree for each pair
- Last ctest logs in the worktrees agree with the claims (491/453, 493/451, 488/448, no failure or skip). Not re-run.
- gh run view 51252783218: head is 0061214, all four jobs succeeded
- Both Python judge selftests pass. g++ 11 -fsyntax-only on app-fixes' Playlist.cpp and PlaylistTests.cpp: ok
## Not done or not verified
- Nothing was run in OBS. The host tests of all three packages are still open.
