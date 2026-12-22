# m6-display
State: ready
Updated: 2026-12-22 01:40   Branch: overnight/m6-display   Last commit: 6d71d32 (compiles: yes, ctest: Release 460/460, Debug 436/436)
Next action: review and merge; then the host tests below. The display and cue tests need m6-rack merged.
## Contract for m6-rack
- LIVE: createSourceDisplay(parent, <strip uuid>, fps). Change the rate later with widget->setProperty("maxFps", n).
- CUE: obs_source_t* p = createCuePreview(<strip uuid>) (obs/src/CuePreviewSource.h), then
  createSourceDisplay(parent, obs_source_get_uuid(p), 15). Hold p while the widget lives, release it when the row closes.
  The newest preview is the only one that draws. It draws nothing unless the cue is Ready or Armed.
## Steps
- [x] Engine: Deck::samplesInput/inputMailbox (projectM texture-load callback), Deck::requestFrame
- [x] TextureInput, enum_active_sources, property "Preset texture source"  - [x] milkdobs_cue_preview
- [x] SourceDisplay (capped, destroyed when hidden, scrolled away or minimised)  - [x] Release and Debug build and ctest
## Commands run and results
build.ps1 -Tree build-ws\m6-display, and with -Config Debug: exit 0, counts above. Texture and preview tests: 10 repeats, all passed.
Tested without OBS: flip, black before the first picture, preset change with projectM's cached texture, tearing with a
writer at full speed, one frame per preview request, crop/fit/frame cap. TextureInput and SourceDisplay only compile.
## Host tests for the orchestrator (stage first; $h = obs\tests\host, $music = 6d696c6b-646f-4273-8d75-736963000001)
1. Texture, 25 s: run-portable.ps1 -Obs hosts\obs-33.0.3-m3 -Script $h\m6-texture.txt -Presets $h\presets\texture-input
   -Wav hosts\m3-runs\clap-ref.mkv -Settings @{texture_source_uuid=$music} -Out hosts\night-runs\w3\tex
   Pass: log says "preset texture from 'Music'"; 1st stats tex_in=bound, tex_captures > 0; 1st screenshot is the video,
   upright; after `set`: tex_in=none, tex_captures equal in the last two stats, 2nd screenshot black.
2. Costs nothing unused, 25 s: the same with -Presets $h\presets\steady. Pass: tex_in=bound, tex_captures=0.
3. Regression (the frame upload in video_render was refactored): T24, T25, m4-smoke, t20-smoke.
4. After m6-rack: m6-dock.txt. Pass: displays= matches the rows in view, cue_previews <= 1, displays=0 with the dock
   closed, display_frames grows by about fps x displays. Then T35.
## Files touched outside the owned list
engine ProjectM.h/.cpp (new required symbol projectm_set_texture_load_event_callback), DeckTests.cpp, en-US.ini,
new obs/src/logic/DisplayLogic.h, DisplayLogicTests.cpp, m6-texture.txt, presets/texture-input. Module.cpp and Runtime.*
are untouched: registerVisualizerSource() also registers the cue preview.
## Decisions and doc changes to apply (all proposed)
- docs/09: a preset samples the input if its text names sampler_camera/sampler_video. The callback alone cannot tell:
  projectM keeps the texture and does not ask again. Size fixed at 512x512, cropped to the strip's shape. One texture per
  deck, not shared with the root. Both names show the same source; without a source it is black.
- docs/05: a source that contains the strip is refused (libobs loop check), with one log line.
- docs/06: a thumbnail does not mark the strip as showing (false PVW, and hidden strips would render). A strip OBS does
  not show keeps its parked picture, and frames drawn then are not counted as repeats.
- docs/04: cue preview renders the CUE deck at <= 15 fps while watched, but at FULL size, not <= 480p: another size would
  resize projectM's feedback right before the take. T35 must say if that is affordable.
- stats line has new fields: tex_in, tex_captures, displays, display_frames, cue_previews.
## Not done or not verified
- Nothing has run in OBS: no thumbnail, cue preview or OBS-side capture has been seen. Unproven: Qt clipping of the
  native window in the scroll area, and dock floating.
- The stage surface is mapped one frame later without a "not ready" check; an overloaded GPU could make it wait.
- A parked CUE deck nobody watches gets no pictures, so its warm-up and first 1-2 preroll frames see black or an old one.
- The texture setting stores only the UUID (no name fallback as for audio). `at most 1024` size is not offered.
