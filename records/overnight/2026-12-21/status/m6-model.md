# m6-model
State: ready
Updated: 2026-12-22   Branch: overnight/m6-model   Last commit: 4ef7471 (compiles: yes, ctest: Release 442/442, Debug 422/422)
Next action: review and merge. Wiring belongs to the wave 3 dock packages (below).
## Steps
- [x] link/follow verbs  - [x] RackModel (rows, selection, links, filter, scale, ghost, FollowPlanner, every control)
- [x] KeyboardMap  - [x] LibraryModel  - [x] MetadataImport  - [x] Release + Debug build and ctest
- [x] Review fix (4ef7471): updateStrip() no longer writes `link`, so Runtime::setStripTiming's old copy cannot undo
  a `link` command. It writes follow_leader and default quantize only. Real defect, no other caller relied on it.
## Commands run and results
build.ps1 -Tree build-ws\m6-model (Release, with OBS adapter) and again -Config Debug: both exit 0, counts above.
Review fix, before the fix: both new tests in ControlBusTests.cpp failed (3 runs; the contention test lost 2394, 4759
and 5808 of 20000 link commands). After: passed in Release (ctest and 5 repeats of "[t33][controlbus]") and Debug.
## Host tests for the orchestrator
None new. ControlBus, RemoteJson and OscInput changed, so re-run T40-T42 after the merge as a regression.
## Files touched outside the owned list
StripDirector.cpp (two switch cases), RemoteJson.cpp and OscInput.cpp (arguments of the new verbs, so that a
websocket/OSC `link` without a number cannot unlink), PresetMetadata.h (entries() accessor), their tests, CMake lines.
## Decisions and doc changes to apply (all proposed)
- docs/07 verbs: `link` (0-4, 0 = none; websocket {"link"}, OSC /milkdobs/<pos>/link n); `follow` (strip uuid or "none",
  0-64 bars; websocket {"source","bars"}, OSC /milkdobs/<pos>/follow uuid [bars]). Loops and self-follow are refused.
- A link is expanded by the rack and keyboard (transport, TAKE, CUT, HOLD, B/O, cancel; not shuffle). A hotkey,
  websocket or OSC command aimed at one strip does NOT reach its link. Open question for the user.
- **docs/06 keyboard: PANIC on Ctrl+Shift+Esc cannot work on Windows** (it opens Task Manager, the dock never sees
  it). Coded as written; the user needs to pick another key.
- Thumbnail rate above 4 thumbnails: max(5, setting*4/count).
- Follow: HOLD (and so PANIC) stops it and drops what waits. Offset 0 copies after the source has changed, so it
  lags by the follower's prepare time.
- Library search: every word in folder, name or tags; non-ASCII letters are case-sensitive. Tag filter: any of.
- MilkDAWp2's ui/PresetSearch is AGPL: not ported, behaviour rewritten.
## Wiring for m6-rack / m6-library
- The existing obs/src/dock uses only rackCommands (unchanged signature, new optional value).
- saveMaster (obs/src/FrontendHotkeys.cpp) does not save link/follow/offset: save per collection, restore with
  `link` and `follow` commands (updateStrip does not set them).
- FollowPlanner is wired to nothing. It belongs in the host, not the dock: feed it every strip's PresetChanged,
  call due() each beat, submit outside the bus lock. A follower must be on Manual or its own auto keeps picking.
- RackList::freePosition keeps a ghost's number; Runtime::addStrip does not use it yet.
- RackStrip needs name and tally filled in the snapshot (tallyOf), plus inPreviewScene, failed, statusText.
- `set audio_source_uuid` leaves audio_source_name stale; check how the source resolves them.
- MilkDOBS has no on-disk metadata store yet: importMilkDawpMetadata returns what to save (serialize()).
## Not done or not verified
- Nothing was seen running in OBS; no dock UI was written. Not built with gcc/clang.
- The import was tested on a test-written file in MilkDAWp2's format, not on a copy of the user's real store.
- T32's "slip together" / "fire ready ones" switch (docs/06) is not in the code anywhere; only the default is tested.
- `ignore_master` not built (proposed). Rating a library row other than LIVE has no command (`rate` is LIVE only).
- "Up next (auto)" and "slow preset" cue labels: StripSnapshot carries neither flag.
- GetStrips replies give `link` but not follow.
- ControlBus.cpp, ControlBus.h and ControlBusTests.cpp were not clang-format clean before the review fix either
  (under .clang-format as it is, or at 120 columns); left as they were.
