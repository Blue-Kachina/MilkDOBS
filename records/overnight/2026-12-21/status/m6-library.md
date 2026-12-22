# m6-library
State: ready
Updated: 2026-12-22   Branch: overnight/m6-library   Last commit: 2a6890d (compiles: yes, ctest: Release 457/457, Debug 432/432)
Next action: merge; m6-rack wires the three calls below; run the host test.
## Steps
- [x] store + loader thread + tests  - [x] widget + timed test  - [x] OBS glue, Module.cpp, source hooks, locale  - [x] Release + Debug
## Commands run and results
build.ps1 -Tree build-ws\m6-library (Release and -Config Debug), with MILKDOBS_TEST_PRESET_PACK set to the read-only MilkDAWp2
Cream of the Crop folder. ctest -R library_dock -V: scan 19-27 ms (loader, warm file cache), first show 8 ms, worst
keystroke/sort/tab/scroll 6-7 ms, live update 7-9 ms (test limits 100-500 ms). One Release run failed #57 (AudioRing
timestamp contention, not touched); it passed 20 repeats and the next full run.
## Files touched outside the owned list
obs/src/VisualizerSource.cpp (rate/tag now stored; notePlayed, notePrepared, snapshot liveRating), TestHook.cpp ("dock"
steps named library.*), Module.cpp, obs/CMakeLists.txt, locale (MilkDOBS.Library.*), core LibraryModel.{h,cpp} (optional
LibraryPreset::folder, so absolute ids do not put the drive in the search). New: obs/tests/Library{Store,Dock}Tests.cpp,
obs/tests/host/m6-library.txt, dock/LibraryDock.{Store,Widget,None}.*
## Wiring for m6-rack (dock/LibraryDock.h)
setLibrarySelection(ids) on selection change; setLibraryCursorStrip(id) on row hover; focusLibrarySearch() for "/".
A row accepts MIME application/x-milkdobs-preset (UTF-8 preset id): on drop, submit core::libraryCue(id, {strip}).
Until wired, a cue reaches a strip only when there is exactly one ("row under cursor" likewise).
## Host tests for the orchestrator (about 40 s, after staging the merged build into the portable OBS)
$env:MILKDOBS_TEST_SHOTS='D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\m6-library'; New-Item -ItemType Directory -Force $env:MILKDOBS_TEST_SHOTS; pwsh -File D:\Dev\Hobby\MilkDOBS\obs\tests\host\run-portable.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 -Script D:\Dev\Hobby\MilkDOBS\obs\tests\host\m6-library.txt -Presets "D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop" -Wav D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav -Out D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\m6-library
Pass: clean exit, no "test: library ... FAILED" line; log has "scanned 9795 presets ... on the loader thread" and
"library: cue ... sent"; shots show the list, the search, Recent with 2+ rows, prepare times in ms, one 4-star row in Rated.
## Decisions and doc changes to apply (proposed)
- Library ids are absolute paths ('/'), so a cue works whatever each source's preset_folder is. The list is the union of
  all sources' preset_folder; Originals = module data folder "originals" (none shipped yet).
- Ratings/tags: module config preset-metadata.txt, written by the loader. Prepare times and Recent are per session.
## Not done or not verified
- Nothing seen running in OBS; no real drag performed.
- No command rates or tags a row that is not LIVE, and none sets "favourite": those are shown but not edited here, so
  Favourites stays empty. No MilkDAWp2 ratings import is wired.
- The sources' Playlist still uses ANSI paths (path::string), so a non-ASCII preset picked by auto may not match its
  library row (pre-existing).
- Folders are rechecked once a second while the dock is visible; new files in a folder need "rescan", which has no button
  (only the test hook or a folder change).
