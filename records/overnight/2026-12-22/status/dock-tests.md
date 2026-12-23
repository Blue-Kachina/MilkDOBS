# dock-tests
State: ready
Updated: 2026-12-23 (review fix)   Branch: overnight2/dock-tests   Last commit: e9cc40e (compiles: yes, ctest: Release 488/488, Debug 448/448)
Next action: orchestrator merges, stages the module into hosts/obs-33.0.3-m3 and runs the host tests below. None has run in OBS.

## Steps
- [x] baseline build + ctest (486/486)
- [x] f7e3760 fix: a new scene collection inherited the previous one's dock view, master reach and crossfader
- [x] 20daf6b test hook: scene/studio/source steps, row log, tally watch, dock hide, MILKDOBS_TEST_SLOW_CUE
- [x] a1459a7 m6-t30..t33, m6-t35, t35-gpu.ps1, judges in summarize-host.py with selftests, README rows
- [x] 044e68c fix (found by T36 tests): Tab visited the transport before the rows and ignored row layout; Left/Right
  did nothing on a focused button; a row header said no tally/state; a macro dial reset by mouse only
- [x] 4ac0171 T36 tests for the library dock (no defect found), T36 README row and Narrator steps
- [x] e9cc40e review fix: docked, orderTabs() put OBS's widgets between the rack's header and rows (confirmed; new
  T36 test with the rack in a QMainWindow failed 4 assertions before the one-line fix in RackWidget.cpp)

## Commands run and results
- at e9cc40e: build.ps1 Release 488/488 and `-Config Debug` 448/448; milkdobs_dock_tests random order seeds 1..30 passed
- `pwsh -File records\overnight\2026-12-21\build.ps1 -Tree D:\Dev\Hobby\MilkDOBS\build-ws\dock-tests`: 488/488
- same with `-Config Debug`: 448/448 (Debug does not build the OBS module)
- `milkdobs_dock_tests.exe --order rand --rng-seed 1..30`: all passed
- `python -I obs\tests\host\summarize-host.py selftest`: selftest ok

## Host tests for the orchestrator (README "Dock" has the $variables, Run/Log helpers and full pass rules; ~8 min)
- T30 90 s: `Run m6-t30.txt t30 @{Sources=12; Settings=@{quality=25}; TimeoutSeconds=400}; python -I $h\summarize-host.py t30 (Log t30)`
- T31 45 s: `Run m6-t31.txt t31 @{Sources=3}; python -I $h\summarize-host.py t31 (Log t31)`
- T32 50 s: `Run m6-t32.txt t32 @{Sources=4; Settings=@{quantize='bar'}; Presets="$h\presets"; ExtraEnv=@{MILKDOBS_TEST_SLOW_CUE='grey:2500'}}; python -I $h\summarize-host.py t32 (Log t32)`
- T33 60 s: `Run m6-t33.txt t33 @{Sources=3; Settings=@{quantize='bar'}}; python -I $h\summarize-host.py t33 (Log t33)`
- T35 3.5 min, nothing else on the GPU: `& "$h\t35-gpu.ps1" -Obs $obs -Presets $pack -Wav $click -Out $out\t35; python -I $h\summarize-host.py t35 (Log t35) (Get-ChildItem $out\t35\gpu-*.csv | Sort-Object Name | Select-Object -Last 1).FullName`
- Pass: each judge's verdict (it applies the docs/11 condition; how it reads it is in the README row)

## Decisions and doc changes to apply
- Files changed outside my list: obs/src/logic/AdapterLogic.h/.cpp and obs/tests/AdapterLogicTests.cpp (script verbs),
  obs/src/VisualizerSource.cpp (slow-cue test hook, off unless the variable is set), obs/src/FrontendHotkeys.cpp
  (collection cleanup loads default master prefs), obs/data/locale/en-US.ini (one string: Dock.Macro.Help)
- docs/06 Keyboard: Delete on a focused macro dial resets it (new, so reset is not mouse only)
- docs/06 and docs/11 T32 name a "slip together" switch; the code has none, a strip that is not ready slips alone
- T35: thumbnail setting 30 so that 8 visible rows each draw at 15 fps; "adds <= 5 %" read as percentage points of the
  3D engine use of this obs64 plus dwm, over the mean of two dock-closed windows
- Minor, unchanged: a removed strip's number is reused by a source added during its 3 s ghost; the leader "tap" state
  carries into a new scene collection; Enter on a focused button still does TAKE ALL (docs/06)

## Not done or not verified
- Nothing has run in OBS. The collection-cleanup event wiring is only proven by T30; the unit test covers the widget
- T31 projectors are manual (README). T36 Narrator pass is manual (README)
- Esc clearing the search box / undoing a tag edit is a Qt shortcut, which needs an active window: not tested
- That OBS's own Delete/arrow shortcuts leave a floating or docked rack's keys alone is not seen in OBS
- Tab order of the docked rack is proven in a plain QMainWindow with QDockWidgets, not inside OBS
