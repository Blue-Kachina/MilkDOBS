# app-fixes
State: ready
Updated: 2026-12-22   Branch: overnight2/app-fixes   Last commit: 73c9b61 (compiles: yes, ctest: 493/493 Release, 451/451 Debug)
Next action: orchestrator: merge, stage the module, run the two host tests below. Nothing of this has been seen running in OBS.
## Steps
- [x] 1554600 scanFolder is UTF-8 in and out, native separators (ASCII ids byte-identical); invalid-Unicode names skipped
- [x] a8f73d3 ListPresets gets rating, stored tags, prepare time from LibraryStore memory (also LibraryDock.Store.*)
- [x] 3dc7895 frame traces only in a test run, 260,000 a deck
- [x] 264f592 audio_skipped_frames: harmless counting, no audio lost; now counted only for a continuously rendering deck
- [x] 73c9b61 host scripts and judge
Files outside the owned list: obs/src/dock/LibraryDock.Store.{h,cpp}, obs/src/logic/AdapterLogic.{h,cpp}, obs/tests/{AdapterLogic,LibraryStore}Tests.cpp, core/tests/PlaylistTests.cpp
## Commands run and results
- build.ps1 -Tree build-ws/app-fixes, Release: 493/493; -Config Debug: 451/451
- python -I obs/tests/host/app-fixes-judge.py selftest: PASS. The texture video was made with ffmpeg and its colours checked.
## Host tests for the orchestrator (quiet machine, from the repo root, after milkdobs_stage; exit 0 = PASS)
- ~25 s: pwsh -File obs\tests\host\app-fixes-texture.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\texture
  Pass: 1st screenshot red/green/blue/white at the middle of TL/TR/BL/BR (on >= 180, off <= 80); 2nd (None) black (<= 20);
  first stats tex_in=bound, tex_captures>0; last tex_in=none.
- ~30 s: pwsh -File obs\tests\host\app-fixes-unicode.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\unicode -Wav D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav
  Pass: "2 presets in"; no "could not read preset"/NoPresets; LIVE first, second, first; takes 0,1,2; cue_failed 0;
  audio_skipped_frames < 48000 after the second take.
## Decisions and doc changes to apply
- docs/07 "State of the code": ListPresets now has rating, tags, lastPrepareMs (drop it from "Not in the code yet").
  Proposed: tags are the stored tags only, not D43's folder tags; lastPrepareMs is since OBS started (not persisted).
- docs/07: ListPresets ids keep the platform's separators ('\' on Windows), unchanged.
- docs/08: audio_skipped_frames = audio a deck lost while rendering every tick; parked or hidden decks are not counted.
- docs/11: per-deck frame times are traced and logged only when MILKDOBS_TEST_SCRIPT is set (proposed).
- docs/09 / gate table: texture input direction stays unproven until app-fixes-texture.ps1 passes.
- Memory runs/T80: a test run now preallocates about 16 MB a deck (was about 9); flat, but the baseline is higher.
## Not done or not verified
- No host script run; ListPresets not tried over a websocket in OBS (store unit test + existing RemoteJson tests).
- The DeckFeed wiring in VisualizerSource has no unit test (the logic has); only the unicode host script covers it.
- Likely, unverified: textures beside a preset folder with a non-ASCII name are not found, because projectM takes the
  search paths as char* and probably reads them as ANSI on Windows. engine/ is not this package's.
- Unchanged: ListPresets still rescans the folder on the websocket thread (at most every 30 s).
- port-obs: isTestRun() uses getenv_s, like the existing _dupenv_s calls (MSVC only).
