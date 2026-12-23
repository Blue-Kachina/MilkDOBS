# MilkDOBS implementation instructions

This repository starts as a specification. It becomes a native OBS Studio module (C++20) that registers:
- a video source driven by projectM;
- a controller dock and a library dock (Qt, through the OBS frontend API).

Read these before starting:
- [README](README.md);
- the [milestones](docs/10-delivery.md);
- the [progress record](records/progress.md);
- the chapters the current milestone names.

Start at the earliest dependency that has not been verified. The user may ask for a different scope.

**Reference implementation:** `D:\Dev\Hobby\MilkDAWp2` (MilkDAWp2, a JUCE VST3, by the same author).
- **Treat it as read-only.** Never edit, build or commit in it.
- Port code from it as [03](docs/03-porting-map.md) describes.
- Write the provenance in the SPDX header of each ported file.

## Rules

- **Never block the render path.** A frame that arrives on time beats a frame that is complete.
  - No preset parsing, shader compiling, texture decoding, disk I/O, allocation in a loop, logging to disk or waiting on locks in OBS's `video_render`/`video_tick`, or on the LIVE deck's render thread while it is visible.
  - All of that is done by the CUE deck, which nobody is watching yet ([04](docs/04-smooth-playback.md)).
  - If something can't be ready in time, it waits for the next quantize boundary; it never delays a frame.
- **Keep host callbacks short.** OBS audio capture callbacks only copy into a preallocated ring. `video_render` only binds textures and draws. `update` only writes atomics and wakes a worker. Never join a thread while holding an OBS lock.
- **projectM state belongs to one thread.** A projectM instance is created, used and destroyed on its deck's GL thread only.
  - Its GL objects are shared only through explicit fences.
  - VAOs and FBOs are never shared across contexts.
- **The portable core must build and test without OBS, Qt, GL or projectM.** The engine needs GL and projectM, but no OBS. The OBS adapter depends on both of them; nothing depends on the adapter.
- **One command set.** Every user action (dock, hotkey, websocket, OSC) is a ControlBus command ([07](docs/07-control-api.md)). Add a new action to the bus first, then to the front ends.
- **Persisted interfaces are contracts.** These are versioned, and old values must keep decoding:
  - the module name, source ID and version, dock IDs, hotkey names and websocket vendor name;
  - the settings keys and the preset format (`.milkdobs`, the same as `.milkdawp`).
- **The patched projectM is loaded at run time** (dlopen/LoadLibrary) and never linked at build time. This is the lesson of MilkDAWp2's DLL collision ([09](docs/09-render-build.md)).
- **Each implementation step comes with regression tests.** For races, include a small reproducer and a contention test. Never turn off validation, skip a test or edit a fixture to make a failure pass.

## How tests touch the user's machine

- **Use a portable OBS** (zip build with `portable_mode.txt`) in an ignored folder for every host test. Never install into, or change, the user's real OBS profile, scene collections or plugin folders.
- **Never send keystrokes or mouse input to the desktop.** OS-level input injection has landed keystrokes in the user's editor. Drive OBS with obs-websocket, launch arguments or the plugin's own test hooks.
- **Never open MIDI devices on a thread you join.** The user's MOTU USB MIDI driver can block a device-enable call forever. Enable MIDI on a detached worker with a timeout and report failure.
- **Before blaming the code for stutter,** check for GPU overlays and recorders: NVIDIA Instant Replay once caused stutter and focus stealing on this machine.
- **The user owns git.** Do not commit, push, tag or open pull requests unless asked. Show what you changed.

## Work cycle

1. **Look before building.** Inspect the checkout and toolchain. Record exact pins: OBS SDK, projectM commit, Qt, compilers. Say which commands you **ran** and which are only **planned**.
2. **Work in small steps.** State a narrow goal and how you'll prove it. Build the smallest useful change. Run the CTest suite and any relevant host gate. If a host gate can't run, keep doing portable work and mark that gate pending.
3. **Record it.** Add a session entry to [progress](records/progress.md): changed files, exact commands, results, failures, environment and next step. Use the [trial template](records/trial-template.md) for host and soak runs. Keep recordings and logs out of git.
4. **Hand off honestly.** Keep "implemented" separate from "qualified". A frame on screen doesn't prove smoothness: only the [11](docs/11-verification.md) metrics do. Don't build the dock UI before the render path passes M2 and M3.

Source code goes next to these documents. Keep this file short enough to load every session. When a measurement replaces an assumption, update the chapter it came from and the decision log in [01](docs/01-product.md).
