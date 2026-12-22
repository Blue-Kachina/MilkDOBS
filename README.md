# MilkDOBS

**Starter kit for implementation · revision 1.0 · 20 December 2026 · Windows 11 x64 first, then Linux and macOS**

MilkDOBS adds MilkDrop visuals to OBS as a native video source. It is driven by projectM.

- **One source per visual.** You can add several.
- **Its own audio per source.** Each one listens to an OBS audio source you choose, including sources added by other plugins.
- **No stutter on preset changes.** Each source changes presets without a dropped frame.
- **One controller for all of them.** A VJ dock runs every MilkDOBS source in the session.

OBS already does positioning, blending, scenes, projectors and recording, so MilkDOBS doesn't.

This folder is a starting point for a new project. It holds the specification, the decisions behind it, the milestones and the tests that will show whether it works. **No MilkDOBS code exists yet.**

MilkDOBS is the successor to MilkDAWp2, a JUCE VST3 visualizer. Its source on this machine (`D:\Dev\Hobby\MilkDAWp2`) is the **read-only reference implementation**; much of its core is ported (see [03](docs/03-porting-map.md)).

## Start here

1. Unpack into a new, empty project folder.
2. Open the folder that holds [CLAUDE.md](CLAUDE.md) in Claude Code on Windows.
3. Give it the instruction below. Everything it needs is in this folder and the reference repo; no earlier conversation is needed.
4. Keep every step reviewable. The first visible milestone is a benchmark with numbers, not a pretty picture: it proves preset switches no longer stall the render thread ([M2](docs/10-delivery.md)).

> Read CLAUDE.md, then implement M0 and M1 from docs/10-delivery.md. Run the checks you can, record the evidence in records/progress.md, and report the next unblocked step. Don't install anything into my real OBS profile; use a portable OBS.

## What a user will do

1. In OBS, choose **Add Source → MilkDOBS Visualizer**.
2. Pick **Audio input → "Music (ASIO)"**. Presets begin cycling on the beat.
3. Add a second MilkDOBS source with **Audio input → "Mic/Aux"** and set it to **Screen** blend over the webcam.
4. Open **Docks → MilkDOBS Controller**. Each source is one row in a side rack, showing:
   - what is live now and what is cued next;
   - the audio meter;
   - a red or green tally for whether the source is on Program or Preview.
5. Drag a preset from the **MilkDOBS Library** dock onto strip 2. It is prepared in the background, and its row shows when it is ready. Press **TAKE**: it crossfades in on the next bar.
6. **TAKE ALL** fires every cued strip on the same downbeat.

```text
OBS audio source ──capture callback──► AudioTap (ring + OBS timestamps)
                                          │                │
                                    Director thread      decks pull PCM
                                (beats, tempo, picks)       │
                                          │   cue/take      ▼
           Controller dock ◄─► ControlBus ┴──────► Deck LIVE  (GL thread, projectM)
           hotkeys / websocket / OSC ────────────► Deck CUE   (GL thread, projectM; compiles off-screen)
                                                            │ frames (readback → zero-copy later)
                                                            ▼
                                OBS graphics thread: video_render = crossfade(LIVE, CUE) + look effects
                                                            │
                                                     scenes ► program ► stream / record / projector
```

## Decisions at a glance

| Decision | Consequence |
|---|---|
| A native libobs **source** plugin, not a VST3 | OBS 33.1's VST3 host handles audio effects only and can't output video. A source can render video and take audio from any OBS source. |
| **Two decks (LIVE and CUE) per source, each a projectM instance on its own GL thread** | Preset parsing, the HLSL→GLSL transpile, the GL compile/link and texture decoding run on a thread nobody is watching, so preset changes don't stutter. The second deck also makes VJ "cue then take" possible. GPU memory per source roughly doubles. |
| **Compositing happens on the OBS side** (`video_render` plus OBS `.effect` shaders) | The GL threads only run projectM. Crossfades and look effects are drawn with OBS's graphics API, so they work on D3D11, OpenGL and Metal. |
| Readback first, zero-copy later | Readback with double PBOs works everywhere on day one. On Windows, WGL_NV_DX_interop2 (zero-copy) is needed for several sources at 1080p60. |
| OBS's video clock paces the frames | `video_tick` sets projectM's frame time from OBS's frame timestamps, so motion stays even when the render thread wakes up unevenly. |
| One command set (the **ControlBus**) | The dock, hotkeys, obs-websocket vendor requests and OSC all go through the same commands, so all of them can be tested without Qt. |
| Port the JUCE-free MilkDAWp2 core; keep the patched projectM loaded at run time | Beat detection, the Director, playlists, `.milkdawp` presets and the "Cream of the CrAWp" pack come along. projectM stays a separately loaded LGPL library. |

## Reading map

| File | Question it answers |
|---|---|
| [01 · Product and decisions](docs/01-product.md) | What do users get, what does "done" mean, and why this architecture? |
| [02 · Architecture and threads](docs/02-architecture.md) | Which thread owns which object and which call? How do sources, decks and the dock fit together? |
| [03 · Porting map](docs/03-porting-map.md) | Which MilkDAWp2 files come across as-is, which get adapted, and which are dropped? |
| [04 · Smooth playback](docs/04-smooth-playback.md) | Why does MilkDAWp2 stutter, and how does MilkDOBS make every frame arrive on time? |
| [05 · OBS source contract](docs/05-obs-source.md) | IDs, flags, callbacks, properties, settings keys and lifecycle |
| [06 · VJ controller dock](docs/06-vj-dock.md) | How does one dock drive many instances like a VJ mixer? |
| [07 · Control surface](docs/07-control-api.md) | ControlBus commands, hotkeys, websocket vendor API, OSC |
| [08 · Audio and timing](docs/08-audio-timing.md) | Audio taps, beat clocks, the shared clock leader and A/V offset |
| [09 · Rendering, interop and build](docs/09-render-build.md) | GL contexts, readback and zero-copy for each OS, the projectM patch set, toolchain, packaging, licences |
| [10 · Milestones](docs/10-delivery.md) | What to build next, and what proves it is finished |
| [11 · Verification](docs/11-verification.md) | Which tests and measurements count as a pass |
| [12 · Operator guide](docs/12-operations.md) | How to set up a VJ session and fix common problems |
| [13 · Research register](docs/13-evidence.md) | Which claims have sources, and which still need bench evidence |
| [Progress](records/progress.md) · [Trial template](records/trial-template.md) | What has actually been shown to work? |

**Release rule:** a moving picture in OBS is not a release. Each supported configuration needs a recorded switch-storm run with zero render-path frame repeats, the OBS Stats figures, and a 2-hour soak ([11](docs/11-verification.md)).
