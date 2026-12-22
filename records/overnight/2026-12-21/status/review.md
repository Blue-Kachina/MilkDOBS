# review (wave 3: m6-display, m6-rack, m6-library)
State: ready
Updated: 2026-12-22 01:45   Reviewed: 6d71d32, bd508fa, 2a6890d against overnight/main 8f59f16
Next action: orchestrator merges all three (display, rack, library), resolves the list conflicts below, does the two wirings, builds, stages, runs the host tests.
(Waves 1 and 2: their branches are merged; this file replaces those reviews.)
## Verdict
- m6-display: merge. m6-rack: merge. m6-library: merge. No blocking finding. None of it has run in OBS: implemented, not qualified.
## Merge conflicts (text only: keep both sides)
- obs/CMakeLists.txt, each pair: sources of milkdobs_obs_logic, sources of milkdobs_obs_tests, and the Qt block (keep
  milkdobs_dock_widgets and its link, add the four LibraryDock files, keep both test blocks, each with its own endif()).
- obs/src/VisualizerSource.cpp, display with library: two neighbouring #include lines.
## Still to wire after the merge
1. Nothing calls setLibrarySelection() or setLibraryCursorStrip(). With two or more sources a cue from the library answers "NoTarget"
   (drag and drop is not affected). Rack offers selectedStrips(): use it in cue() of LibraryDock.cpp.
2. Nothing calls createCuePreview(): the open row has no cue picture, and cue_previews stays 0, so "<= 1" proves nothing yet.
## Minor
- display: video_render copies 1 MB per sampling deck and maps a staging surface without a "not ready" check. That is docs/09's design,
  but it can wait on an overloaded GPU. Watch the video_render p99 in m6-texture.txt.
- display: cue preview runs at full size, docs/04 says <= 480p. T35 has to decide.
- display: repeats are no longer counted while OBS does not show the strip. Correct for thumbnails; shown strips count as before.
- rack: a dock image from grab() cannot show the obs_display pictures. Judge thumbnails by displays= and display_frames=.
- library: destroyLibraryDock() does not remove its frontend event callback (ControllerDock does). Harmless at normal exit.
- library: kPresetMimeType is defined in RackWidget.h and in LibraryDock.Widget.h. A file that includes both will not compile.
- library: the radio buttons, search box and tabs have no 28 px minimum height (docs/06 "Accessibility").
## Commands run and results
- Trial merge of all three in a scratch clone, then build.ps1 there: Release with OBS module and Qt 470/470; Debug 436/436.
- library_dock_timing on that build with the real 9,795-preset pack: scan 27 ms, first show 8 ms, worst step 5.8 ms, update 8.2 ms.
- 50 repeats of four store and follow tests, 10 repeats of [texture-input]: all passed. dock_widgets: 14 cases passed.
- Looked at two of the rack's saved images (open row, states): complete and legible.
- `git merge-tree --write-tree` in the m6-display worktree left a few unreferenced objects in the repository's object store. No branch,
  index or worktree changed.
## Not verified
- libobs and Qt native-window behaviour (display create/destroy, clipping in the scroll area, floating docks, source activation) was
  reviewed by reading only, partly from memory of libobs. No OBS was started.
