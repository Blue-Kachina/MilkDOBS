# 03 · Porting map from MilkDAWp2

[Start](../README.md) / [Architecture](02-architecture.md) / [Build](09-render-build.md)

**Where the reference is.** `D:\Dev\Hobby\MilkDAWp2`, read-only.

**Pin the snapshot.** At M0, write its `git rev-parse HEAD` in [progress](../records/progress.md). At review it was the `main` branch after commit `9941b15`, with uncommitted UI work in progress. Port only committed files, unless the user says otherwise.

**Rules for every ported file:**
- Keep the SPDX header and add `Ported from MilkDAWp2 <path>@<commit>`.
- Rename the namespace from `milkdawp` to `milkdobs`.
- Run the matching Catch2 tests from `core/tests` or `engine/tests` before changing any behaviour. **A port is only finished when the original tests pass unchanged, apart from namespaces.**

## milkdawp_core → milkdobs_core: take it nearly whole

milkdawp_core already has no JUCE and no GL (it links nothing).

| File(s) | Action | Notes |
|---|---|---|
| `AudioRing`, `Fft`, `OnsetDetector`, `TempoTracker`, `BeatClock`, `Analyzer`, `SectionDetector`, `Resample` | **Take as-is** | Analysis stack. `AudioRing` gains a parallel timestamp index ([08](08-audio-timing.md)). |
| `TransitionScheduler`, `PresetClock`, `Playlist`, `Scoring` | **Take as-is** | The 5 transition modes, jitter, selection (Sequential/Shuffle/Weighted), tag filters. |
| `PresetLibrary`, `PresetMetadata`, `MilkdawpPreset`, `MilkConvert`, `PresetInputs`, `Sha256`, `Wav` | **Take as-is** | `.milkdawp` v1 format (`.milkdobs` is the same format, D48), ratings and tags, preset media inputs, WAV fixtures. |
| `ParameterModel`, `VisualControls`, `MacroLock` | **Adapt** | Becomes the source's settings schema and ControlBus parameter set ([05](05-obs-source.md), [07](07-control-api.md)). Drop the DAW-only parameters (host transport, layer gate). |
| `StateSchema` | **Adapt** | Becomes `SettingsSchema`: OBS `obs_data` keys plus version migration. The binary DAW state is not needed. |
| `AdaptiveQuality` | **Take** | Used per deck. It lowers resolution, never frame rate. |
| `SeqlockSnapshot`, `Messages`, `Diagnostics`, `Version` | **Take** | Snapshots for the dock, websocket and status. |
| `OscAddress` | **Take** | Parsing only; the transport is replaced (below). |
| `HostTransport`, `LayerGate`, `DisplayLayout` | **Drop** | There's no DAW transport, the layer gate is OBS's job, and so is display layout. |

## milkdawp_engine → milkdobs_engine: adapt and remove JUCE

| File(s) | Action | Notes |
|---|---|---|
| `ProjectMLibrary`, `ProjectMInstance` | **Adapt** | Replace `juce::DynamicLibrary` with a small `DynLib` (LoadLibraryW / dlopen). Keep the required-symbol list, including `projectm_set_preset_variable` and `projectm_opengl_burn_texture`. Add a symbol and version check that reports a clear status. |
| `OffscreenGLContext` | **Adapt and extend** | Keep the WGL (hidden `WS_POPUP`) and EGL (surfaceless) code. Add **share-group creation** and **CGL** for macOS, which is a stub in MilkDAWp2 today. GL loading moves from `juce::gl` to glad (generated for GL 3.3 core plus the WGL/EGL extensions we use). |
| `GlFrameTarget`, `GlUtil` | **Take, swap the loader** | 3 rotating targets per deck. |
| `RenderEngine` (frame loop, PBO readback around lines 314–372, frame-time logic around line 921) | **Mine, don't copy** | The **multi-layer loop is replaced by one Deck per thread**. Reuse the PBO readback and the frame-time code. Replace the per-frame `glFinish` with fences. The comment around line 803 ("Loading a preset parses and compiles shaders synchronously on this thread…") describes the stutter MilkDOBS removes. |
| `FrameReadbackExchange` | **Take** | It is the mailbox between a deck and OBS's graphics thread. The pin-and-never-overwrite rule stays. |
| `Director`, `PresetHandoff`, `PresetLoader`, `TransitionExecutor` | **Adapt** | Remove the JUCE file classes and thread names. The Director now sends preset text to the **CUE deck** and asks for a *take at a boundary* instead of a load at a sample position. `TransitionExecutor` moves its "due" logic to the boundary takes in [04](04-smooth-playback.md). |
| `PresetCompileTimeCache` | **Take** | Still useful: it predicts how long PREPARING takes, so the Director queues the cue early enough for the next boundary. |
| `PcmFeeder`, `Visualizer` | **Adapt** | One feeder per deck; the window is chosen by video time ([08](08-audio-timing.md)). `Visualizer` gives way to `VisualizerSource` in the OBS layer. |
| `EffectsChain` (GL) | **Re-implement as an OBS `.effect`** | The look effects (hue, saturation, brightness, mirror, kaleidoscope, rotation, zoom, pixelate, RGB split, blur, glow, trails) move to the OBS-side compositor ([04](04-smooth-playback.md) D4). Port the shader maths, not the GL plumbing. |
| `LayerCompositor`, `LayerChannel`, `plugin/LayerRegistry` | **Drop** | OBS scenes do the compositing across sources; each source's two decks are mixed by the OBS-side compositor. |
| `PresetMetadataStore`, `BundledContent` | **Adapt** | Remove the JUCE file classes. The storage root becomes `obs_module_config_path()`; bundled content comes from `obs_module_file()`. No import of MilkDAWp2's ratings and tags (D39). |
| `OscRemote` | **Re-implement transport** | Use a small UDP socket with `OscAddress` (no `juce_osc`). Same addresses where they apply; namespace `/milkdobs/<strip>/…` ([07](07-control-api.md)). |
| `MediaSource`, `VideoMediaSource`, `VideoDecoder*`, `Camera*` | **Drop** | Replaced by "any OBS video source as a preset texture" ([09](09-render-build.md)). Keep the ADR-0015 texture-callback logic (`sampler_camera`/`sampler_video`, rows flipped, not owned). |
| `OutputSurface`, `OutputWindow`, `UpdateCheck` | **Drop** | OBS projectors replace the output windows. If an update check is wanted later, it is opt-in. |
| `RecentErrors`, `EngineInfo`, `ControlMapping` | **Take or adapt** | Feed the status and diagnostics panels. |

## Tools, content and build pieces

| Item | Action |
|---|---|
| `vcpkg-overlays/projectm/` (pin `1e7ef7803b69024d1e0656705670adda2ffac817`, `0001-set-preset-variable.patch`) | **Copy** into the new repo's `vcpkg-overlays/`. Same port name. The DLL is loaded at run time. |
| `cmake/BundledContent.cmake` (Cream of the Crop → "Cream of the CrAWp", converted to `.milkdawp`, SHA-256 checked) | **Done differently** (D50): `tools/package/New-PresetPack.ps1` makes "Cream of the CrOBS" from the same pins, for the installer. The textures go into the module's `data/` folder. The licence and README of the original pack ship with it. |
| `tools/mdw-convert` | **Replaced** by `tools/mdo-convert`, which only converts. The list of presets projectM cannot load is copied (`packaging/presets/exclusions.txt`). |
| `tools/mdw-view` | **Use as a pattern** for `tools/mdo-bench`: WAV in, decks, frame-time log out. |
| `engine/tests/HeadlessRenderTests.cpp` | **Port** the projectM-in-a-headless-context tests; they are the deck's contract tests. |
| `docs/adr/0008, 0009, 0012, 0013, 0014, 0015` | **Read** for background. Cite them in new ADRs where a decision carries over. |
| "MilkDAWp Originals" presets (camera and music-variable demos) | **Copied** to `presets/MilkDOBS Originals`, relicensed to GPL-3.0-or-later by their author; they ship in the pack. |
| Catch2 v3 (pinned via FetchContent), warnings config, clang-format and clang-tidy configs | **Copy.** Same test framework (one framework only). |

## What not to bring

- JUCE in any form. The OBS module must not link JUCE.
- `plugin/` and `app/`: the DAW processor, editor, standalone app, MIDI learn and WASAPI loopback. OBS provides the audio routing.
- `ui/` (JUCE widgets). The Qt docks are written new; only the logic behind them (library queries, rating, tag filters) comes from core.
- Packaging scripts. The OBS plugin layout is different ([09](09-render-build.md)). Copy only the SignPath and notarization knowledge, not the scripts.
