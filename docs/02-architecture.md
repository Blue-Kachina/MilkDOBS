# 02 · Architecture, ownership and threads

[Start](../README.md) / [Smooth playback](04-smooth-playback.md) / [OBS contract](05-obs-source.md) / [Porting map](03-porting-map.md)

## Layers

```text
milkdobs_core      C++20 only. No OBS, Qt, GL or projectM.        (mostly ported from milkdawp_core)
  audio ring, FFT, onset/tempo/beat clock, Director logic, playlist/selection,
  preset library + metadata, preset files (.milkdobs, .milkdawp, .milk) and macros, ControlBus types, state codec
milkdobs_engine    + GL + projectM (dynamic load). No OBS, Qt.       (adapted from milkdawp_engine)
  GlContext (WGL/EGL/CGL), ProjectMLibrary, Deck, DeckThread, FramePublisher (readback / interop)
milkdobs_obs       + libobs (+ Qt and the frontend API for docks). The only target that knows OBS.
  module entry, source, AudioTap, OBS-side compositor/effects, hotkeys, websocket vendor, docks
tools/             mdo-bench (offline switch-storm benchmark), mdo-probe (GL/interop capability probe)
```

**Dependencies run in one direction only.** core ← engine ← obs, and tools depend on core and engine only. Tests for core and engine run in CI without OBS.

## Runtime objects

| Object | Count | Owned by | What it does |
|---|---|---|---|
| `Runtime` | 1 per OBS process | Module (created in `obs_module_load`, destroyed in `obs_module_unload`) | The projectM library handle, the root GL share context, the preset library, the metadata store, the ControlBus registry, the clock leader, and global configuration. |
| `VisualizerSource` | 1 per OBS source | libobs (`create`/`destroy`) | Settings, AudioTap, Director, two Decks, OBS textures and effects, hotkeys, its state snapshot, and its command queue. |
| `AudioTap` | 1 per source | VisualizerSource | Attaches a capture callback to the chosen source (or a raw mix callback). Copies audio into a lock-free `AudioRing` tagged with OBS timestamps. Reattaches on rename, delete or recreate. |
| `Director` | 1 per source, on its own thread | VisualizerSource | Beat and tempo analysis, auto-mode selection, quantize scheduling, preset file reads and `.milkdobs`/`.milkdawp` parsing, `.milk` conversion, sending preset text to the CUE deck. |
| `Deck` | 2 per source (role: LIVE or CUE; the roles swap) | VisualizerSource | One projectM instance and its thread and GL context. Prepares, warms, renders and publishes frames. |
| `FramePublisher` | 1 per deck | Deck | Readback (double PBO plus fences) or zero-copy interop. Has a mailbox of the newest complete frame for OBS's graphics thread. |
| `ControlBus` | 1 | Runtime | Command routing by source UUID, event fan-out, and snapshot access for the dock, hotkeys, websocket and OSC. |
| `ControllerDock`, `LibraryDock` | 1 each | OBS frontend (Qt main thread) | Views and inputs only. All they do is send commands and read snapshots. |

### Deck state machine

```text
          load(text)                    compiled+warmed                take/cut at boundary
 EMPTY ───────────► PREPARING ───────────────────► READY(cued) ───────────────────────► LIVE
   ▲                   │ failure                       │ re-cue / cancel                 │ next take
   │                   ▼                               ▼                                 ▼
   └──────────────── FAILED(status) ◄──────────── EMPTY ◄──────────── RETIRING (old LIVE becomes the CUE slot)
```

- **PREPARING** runs on the deck's own thread:
  1. `projectm_load_preset_data` with a hard cut (the compile happens here);
  2. texture callbacks served from the Runtime's texture cache;
  3. N warm-up frames (default 3) rendered off-screen while PCM is fed, so the driver's lazy compile and first-use costs are paid before anyone watches.
- **READY** keeps rendering only while its cue preview is on screen (≤ 15 fps, at LIVE's size). Otherwise it stays parked, still receiving PCM so its waveform history is current.
- **TAKE** at a boundary, at video time V:
  1. the CUE deck burns LIVE's latest frame into itself (`projectm_opengl_burn_texture`), so the feedback continues from the same picture;
  2. both decks render at full rate;
  3. the OBS compositor blends them over the blend duration;
  4. then the roles swap and the old LIVE becomes the CUE slot (EMPTY, or holding the previous preset for an instant "back" take).
- **CUT** is the same with a blend time of zero. No compile is ever needed at that moment, so it is instant.

## Threads

| Thread | Runs | Must never |
|---|---|---|
| OBS UI (Qt) | Properties, `update`, docks, frontend events | Wait on a deck or the Director; touch GL |
| OBS graphics | `video_tick`, `video_render`: pick the newest frame from each visible deck's mailbox, upload or open it, draw the compositor effect | Wait for a deck to finish a frame; parse; allocate per frame; log |
| OBS audio / source capture threads | The AudioTap callback: copy planar float into the ring with its timestamp | Lock, allocate, resample in place, call into the Director |
| Director (one per source) | Hop-based analysis (512-frame hops), scheduling, reading preset files, parsing presets and converting `.milk`, sending to the deck | Touch GL; block the UI |
| Deck (two per source) | All projectM calls for that instance, GL rendering, readback or interop publish | Share projectM objects with another thread; wait on OBS's graphics thread |
| Runtime loader (one, low priority) | Texture decode cache, preset library scan, metadata persistence | Run on a deck or OBS thread |

**Thread priorities:**
- Deck threads run at normal priority, raised to "above normal" for the LIVE deck only.
- The CUE deck and the loader run "below normal", so a compile never competes with the visible picture.
- Measure the effect in T22 before tuning further.

## GL context topology

```text
root share context (Runtime, created first, never current on a render thread)
 ├── deck context S1-LIVE  ── thread S1-A
 ├── deck context S1-CUE   ── thread S1-B
 ├── deck context S2-LIVE  ── thread S2-A
 └── ...
```

**Every deck context shares objects with the root.** So textures (deck outputs, burn sources, OBS-source textures, cached preset textures) are visible across decks. Context creation must happen in this order:
- on Windows, `wglCreateContextAttribsARB` with a share context;
- on Linux, EGL contexts created in the same share group;
- on macOS, CGL with a share group.

**Rules:**
1. **Only these objects cross contexts:** textures and buffers. Never VAOs, FBOs or projectM objects.
2. **Always fence a cross-context read.** The producer calls `glFenceSync` after its last write. The consumer calls `glWaitSync` (GPU side) before sampling. No `glFinish` in a steady-state frame.
3. **Each deck's output ring is 3 textures.** The producer never writes a texture that is published or being read; if none is free it drops its own frame and never blocks.

## Data flow for one frame (readback path)

1. **Graphics thread, `video_tick(seconds)`.** It reads `obs_get_video_frame_time()` and publishes V (with the frame interval) to every deck of the source through an atomic.
2. **Deck thread.** It wakes on V, then:
   - feeds the PCM window that ends at `V − visualOffset` from the AudioTap ring;
   - calls `projectm_set_frame_time(V)` and renders into its target;
   - issues a PBO readback of the previous frame and fences;
   - publishes the completed buffer to the mailbox.
3. **Graphics thread, `video_render`.** It:
   - takes the newest buffer per visible deck, using `gs_texture_set_image` into a dynamic texture (`GS_DYNAMIC`), reused at a fixed size;
   - draws `milkdobs_compose.effect` with the crossfade amount, fade/blackout and look parameters.

   With no new buffer it redraws the previous one and increments `repeats`.

The zero-copy path ([09](09-render-build.md)) replaces steps 2c and 3a with an interop texture. The rest is identical.

## Lifecycle

| Event | Behaviour |
|---|---|
| `create` | Parse settings, register hotkeys, create the AudioTap (not attached yet), and start the Director and two deck threads asynchronously. The source shows the "Starting…" status texture until LIVE publishes its first frame. |
| `update` | Copy validated values into the desired-state atomics or a command, then wake the workers. Changing the audio source swaps the tap on the Director thread. |
| `show` / `hide` | `obs_source_showing` counts. When the source isn't showing anywhere, decks park after the current frame (keeping their state) and the Director keeps analysing at low cost. |
| `activate` / `deactivate` | Program tally only; it doesn't change rendering. It is used for the dock tally and the optional "auto only when in Program". |
| `destroy` | Mark stopping, detach the audio callback **first**, signal and join the decks and Director (with no OBS lock held), destroy the GL objects on their own threads, then free. |
| Module unload | Destroy the Runtime after all sources are gone, unload projectM last. |

**Status is a first-class output.** Every source has a status enum. A status texture is drawn with the reason when there is no frame:
- Starting;
- NoProjectM (with the reason);
- GLUnavailable;
- AudioSourceMissing;
- PresetFailed (keeping the last good frame);
- InteropFallback (informational).

The same status shows in the properties and in the dock strip. **Never show a black frame without a reason.**

## Failure containment

- Every call into projectM runs inside the deck thread, inside a try/catch. projectM's logging is captured with its per-thread log callback.
- A deck that throws, or fails three loads in a row, goes to FAILED. The source keeps showing the last good LIVE frame.
- A GL context that is lost or can't be created makes the source show its status and never crashes OBS. Retries back off: 1 s, 5 s, 30 s.
- Deleting or renaming the audio source detaches the tap safely: the capture callback holds a weak reference. The source shows AudioSourceMissing and re-binds by UUID (or by name if the UUID is gone) when the audio source reappears.
