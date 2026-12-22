# 12 · User guide

[Start](../README.md) / [Dock](06-vj-dock.md) / [Timing](08-audio-timing.md)

This guide describes what has passed its tests so far, on **Windows 11 x64 with OBS 33.0.3** (a portable OBS on one NVIDIA machine). Keep it in step with the actual behaviour: add a feature here only when its test passes.

**Not covered yet:**
- the controller dock (an early version is in the module, but its tests are not finished) and the library dock (not built);
- ratings, tags and favourites;
- Linux and macOS (not built);
- zero-copy rendering (frames are read back and uploaded).

## Install

**The installer and the zip have been built but never installed on a real system** (test T70 is pending). Close OBS first.

- **Installer:** run `MilkDOBS-<version>-windows-x64-setup.exe`. It is not code-signed, so Windows may warn.
- **Zip:** unzip into `%ProgramData%\obs-studio\plugins\`, so that you get `plugins\milkdobs\bin\64bit\milkdobs.dll`.

The packages contain **no presets**. Get a MilkDrop preset pack (for example projectM's "Cream of the Crop") and point **Library folder** at it. A `Textures` folder inside the library folder, or up to three levels above it, is used for preset textures.

**Check it loaded:** Help → Log Files → View Current Log, then search for `[milkdobs]`. There is a `module loaded` line. After you add the first source, the log also names the projectM version and the OpenGL renderer.

## First visual

1. **Sources → + → MilkDOBS Visualizer.** Name it after its role, for example "BG Visual".
2. **Library folder:** the folder with your `.milk` or `.milkdawp` presets.
3. **Audio input:** pick the source that carries the music, or **Mix track** to hear everything the stream hears. **None** leaves the visual without audio.
   - **Ignore mute** (on) keeps the visual reacting while the input is muted in OBS.
   - **Input gain** boosts or cuts what the visual hears, not what the stream hears.
4. **Size:** leave it at **Canvas size** unless you need something else.
5. **Auto mode:**
   - **Hybrid** (default) changes presets in time with the music, every 8 bars unless you change the interval;
   - **Timed**, **Beat** and **Energy** use the interval settings their labels name;
   - **Manual** leaves every change to you.

Each source has its own input, presets and settings.

- A **reference** (paste reference) shows the same visual in another scene.
- A **duplicate** is an independent visual with its own settings, and costs more GPU.
- Scene collections save each source's settings, the preset on screen and the preset cued next.
- If the audio input is renamed, the visual follows it. If it is deleted, the source reports it, and binds again when the input is re-created.

To layer a visual, use what OBS offers for any source: scene order, Blending Mode and filters.

## Changing presets by hand

The source's properties have **Prev**, **Next**, **Random** and **Back**.

- **Take style** Blend or Cut decides how the next preset arrives.
- **Quantize takes to** delays a change to the next beat, bar, 2, 4 or 8 bars, or drop. With no detectable beat, a change happens at once.
- A preset is prepared in the background before it is shown, so a slow one arrives later instead of freezing the picture.

## Hotkeys and remote control

**Hotkeys** (OBS Settings → Hotkeys):
- **MilkDOBS master: …** acts on all visuals: take, next, previous, random, shuffle, hold, blackout, panic, tap tempo.
- **MilkDOBS strip N: …** acts on the Nth visual: next, previous, take, cut, hold, blackout, shuffle.
- Each source also has its own hotkeys.

**Hold** pauses automatic changes. **Panic** cancels everything that is about to happen and holds every visual, without changing the picture. In the controller dock it is also Shift+Esc.

**Linked visuals act as one.** A hotkey, button or remote command for one of them reaches all of them. To change one alone, unlink it first.

**Ignore master** (in the dock, under More) makes the master controls skip a visual, for example a sponsor overlay. Its own buttons and Panic still work.

**obs-websocket** (Stream Deck and similar): send a `CallVendorRequest` with vendor name `milkdobs`. The requests and events are listed in [07](07-control-api.md).

To show the next preset on the first visual, send two requests. `cue_next` only prepares the preset:

```json
{ "vendorName": "milkdobs", "requestType": "Command",
  "requestData": { "target": { "position": 1 }, "verb": "cue_next" } }
```

Then `take` shows it:

```json
{ "vendorName": "milkdobs", "requestType": "Command",
  "requestData": { "target": { "position": 1 }, "verb": "take" } }
```

**OSC** (off by default): there is no settings window yet. Create `%APPDATA%\obs-studio\plugin_config\milkdobs\controller.json` and restart OBS:

```json
{ "osc_enabled": true, "osc_port": 9010 }
```

It listens on this computer only (127.0.0.1). Addresses look like `/milkdobs/1/next` and `/milkdobs/master/next`. Add `"osc_feedback": true, "osc_feedback_port": 9011` to have events sent back to this computer.

## Visuals early or late compared with the audio

Adjust **Visual offset (ms)** on the source. To measure it, play a metronome or a clap through the input, record a few seconds with OBS, and step through the recording frame by frame.

OBS's own **Sync Offset** (Advanced Audio Properties) does not move the visual: use Visual offset.

## Troubleshooting

A source that has a problem draws a card that says so (unless **Status overlay** is off), and the log has a `[milkdobs]` line.

| What you see | What to check |
|---|---|
| **NoProjectM** | Reinstall: `projectM-4.dll` must sit beside `milkdobs.dll`. A projectM from another program can't replace it, because ours carries a patch. |
| **GLUnavailable** | The graphics driver could not give an OpenGL 3.3 context: update the driver. A remote desktop session or a virtual machine may not have one. It retries by itself. |
| **NoPresets** | **Library folder** is empty or has no `.milk` or `.milkdawp` files. |
| **AudioSourceMissing** | The chosen input was deleted. Pick another, or re-create it. |
| **PresetFailed** | Ten presets in a row failed to load. Check the library folder; the log names the errors. |
| Visual doesn't react | The input is silent, or muted while **Ignore mute** is off. |
| Stutter | OBS Stats → "Frames missed due to rendering lag". Then **overlays and recorders** (NVIDIA Instant Replay, Game Bar, Discord overlay). **Delivery slack** of 1 or 2 frames hides late frames at the cost of delay (default 1). |
| A preset change comes later than expected | The preset was slow to prepare, or the quantize setting is waiting for its boundary. |

## Uninstall

- **Installer:** Settings → Apps → MilkDOBS → Uninstall.
- **Zip:** delete `%ProgramData%\obs-studio\plugins\milkdobs`.
- Your plugin settings in `%APPDATA%\obs-studio\plugin_config\milkdobs\` stay. Delete that folder to reset them.

Licences and third-party notices are installed in `plugins\milkdobs\data\licenses\`.
