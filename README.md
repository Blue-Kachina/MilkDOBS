# MilkDOBS

**MilkDrop visuals as a native OBS Studio source, driven by projectM. Version 0.1.0 development · Windows 11 x64 first.**

- **One source per visual.** Add as many as your graphics card can carry.
- **Its own audio per source.** Each one listens to the OBS audio source you choose.
- **Preset changes are prepared off screen**, so loading a preset does not happen on the frame you are watching.
- **One controller for all of them.** A VJ dock runs every MilkDOBS source, and a library dock finds presets.
- **Hotkeys, obs-websocket and OSC** reach the same commands.

OBS already does positioning, blending, scenes, projectors and recording, so MilkDOBS doesn't.

## Where it stands

It works, and its author reports using it, but **it is not a release**: by the release rule below, no configuration is qualified yet. Nothing has been published or tagged.

- **Windows 11 x64** is the tested platform (OBS 33.0.3, one NVIDIA GPU). The 500-take switch storm passes.
- The 2-hour soak **still fails**, and zero-copy delivery misses its target.
- **Linux** and **macOS** builds exist but are far less tested. macOS has never been loaded in OBS.

What has been measured, and on what, is in the [support matrix](docs/14-support-matrix.md), together with the known issues.

## Use it

The [user guide](docs/12-operations.md) covers installing, the first visual, the docks, remote control and troubleshooting. The Windows installer offers about 9,700 presets, "Cream of the CrOBS".

To build it from source, see [09](docs/09-render-build.md) for the toolchain, pins and packaging.

## How it fits together

```text
OBS audio source ──capture callback──► AudioTap (ring + OBS timestamps)
                                          │                │
                                    Director thread      decks pull PCM
                                (beats, tempo, picks)       │
                                          │   cue/take      ▼
           Controller dock ◄─► ControlBus ┴──────► Deck LIVE  (GL thread, projectM)
           hotkeys / websocket / OSC ────────────► Deck CUE   (GL thread, projectM; compiles off-screen)
                                                            │ frames (readback; zero-copy experimental)
                                                            ▼
                                OBS graphics thread: video_render = crossfade(LIVE, CUE) + look effects
                                                            │
                                                     scenes ► program ► stream / record / projector
```

Why it is built this way is in the [decision log](docs/01-product.md).

MilkDOBS is the successor to MilkDAWp2, a JUCE VST3 visualizer by the same author. Much of its core is ported (see [03](docs/03-porting-map.md)). The licence texts are in [LICENSES](LICENSES), with [third-party notices](THIRD_PARTY_NOTICES.md).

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
| [12 · User guide](docs/12-operations.md) | How to set up a VJ session and fix common problems |
| [13 · Research register](docs/13-evidence.md) | Which claims have sources, and which still need bench evidence |
| [14 · Support matrix](docs/14-support-matrix.md) | What has been measured on which system, and what is known to fail |
| [Progress](records/progress.md) · [Trial template](records/trial-template.md) | What has actually been shown to work? |

**Release rule:** a moving picture in OBS is not a release. Each supported configuration needs a recorded switch-storm run with zero render-path frame repeats, the OBS Stats figures, and a 2-hour soak ([11](docs/11-verification.md)).
