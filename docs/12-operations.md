# 12 · User guide

[Start](../README.md) / [Dock](06-vj-dock.md) / [Timing](08-audio-timing.md)

This guide is for **Windows 11 x64 with OBS 33**. What has been measured, what has not, and the known issues are in the [support matrix](14-support-matrix.md). No MilkDOBS release has been published yet. Keep this guide in step with the actual behaviour.

## Install

Close OBS first. The installer and zip are built by `tools/package/New-Package.ps1` ([09](09-render-build.md)).

- **Installer:** run `MilkDOBS-<version>-windows-x64-setup.exe`. It is not code-signed, so Windows may warn.
   - **Cream of the CrOBS** is ticked: 9,783 presets to start with. The next page asks for their folder (`%ProgramData%\MilkDOBS\Presets` unless you change it). Its path can have 61 characters at most.
- **Zip:** unzip into `%ProgramData%\obs-studio\plugins\`, so that you get `plugins\milkdobs\milkdobs.dll`. The presets have a zip of their own, `MilkDOBS-<version>-presets.zip`: unzip it into `%ProgramData%\MilkDOBS\Presets`, or anywhere, and choose that folder in the source.

The installer has been tested on a clean CI machine without a GPU: install, install again over the first copy, uninstall, and OBS 33.0.3 loading the module. That test does not show that anything is drawn, and it used the package CI built, not one built on another PC. It has not yet run with the presets.

**Your own presets** can go into the same folder, or into any other: point **Presets Folder** at it. MilkDOBS plays `.milk`, `.milkdobs` and MilkDAWp's `.milkdawp`, and never changes your files. The textures most presets need are part of the plugin; a `Textures` folder inside the library folder, or up to three levels above it, is used for preset textures.

**Check it loaded:** Help → Log Files → View Current Log, then search for `[milkdobs]`. There is a `module loaded` line. After you add the first source, the log also names the projectM version and the OpenGL renderer.

**Linux and macOS** builds exist only as CI outputs and are barely tested; see the [support matrix](14-support-matrix.md). The Linux tarball unpacks to `~/.config/obs-studio/plugins/milkdobs/` and needs an Ubuntu 24.04 level system. macOS has never been loaded in OBS.

## First visual

1. **Sources → + → MilkDOBS Visualizer.** Name it after its role, for example "BG Visual".
2. **Presets Folder** is filled in already if you installed the presets. Otherwise choose the folder with your presets.
3. **Audio input:** pick the source that carries the music, or **Mix track** to hear everything the stream hears. **None** leaves the visual without audio.
   - **Ignore mute** (on) keeps the visual reacting while the input is muted in OBS.
   - **Input gain** boosts or cuts what the visual hears, not what the stream hears.
4. **Size:** leave it at **Canvas size** unless you need something else.
5. **Auto mode:**
   - **Hybrid** (default) changes presets in time with the music, about every 30 seconds unless you change the interval;
   - **Timed**, **Beat** and **Energy** use the interval settings their labels name (in the dock: More, Settings, beside Auto);
   - **Manual** leaves every change to you.

Each source has its own input, presets and settings.

- A **reference** (paste reference) shows the same visual in another scene.
- A **duplicate** is an independent visual with its own settings, and costs more GPU.
- Scene collections save each source's settings, the preset on screen and the preset cued next.
- If the audio input is renamed, the visual follows it. If it is deleted, the source reports it, and binds again when the input is re-created.

To layer a visual, use what OBS offers for any source: scene order, Blending Mode and filters.

## Fade

Each source has a **Fade** level, and **Fade to** says what fading does:

- **Transparent** (default): sources below show through.
- **Black:** the picture darkens and still covers what is below.

## Preset textures from OBS

**Preset texture source** (in the dock: More, Settings, Texture) shows one of your video sources (a camera, a video) inside presets that read `sampler_camera`, `sampler_video` or `sampler_subject`. Other presets ignore it, and it then costs nothing.

**The subject presets** (filter on the tag `subject`) play with you instead of with lines and shapes. Give the camera a background-removal or Chroma Key filter in OBS and they use that cut-out. Without one MilkDOBS guesses who is in front, which needs a calm background.

**A MilkDOBS inside a MilkDOBS:** add a second MilkDOBS source, hide it if you like, and choose it as the first one's Preset texture source. The presets with the tag `world` (Crystal Ball, Cube City, Ringworld, Wormhole, Kaleidoscope Temple) are made for it. Each source has its own preset, macros and quantize. Two sources cannot feed each other.

## Frame delivery

**Readback** is the default. **Zero-copy (experimental)**, Windows only, hands frames to OBS on the graphics card. It needs OBS and OpenGL on the same adapter and a driver with `WGL_NV_DX_interop2`; otherwise it falls back to readback and the status says why. It has only been tried on NVIDIA and **does not meet its performance target yet**, so leave it off for a show.

## Changing presets by hand

The source's properties have **Prev**, **Next**, **Random** and **Back**.

- **Take style** Blend or Cut decides how the next preset arrives.
- **Quantize takes to** delays a change to the next beat, bar, 2, 4 or 8 bars, or drop. With no detectable beat, a change happens at once.
- A preset is prepared in the background before it is shown, so a slow one arrives later instead of freezing the picture.

## The controller dock

Open **Docks → MilkDOBS Controller**. The first time it opens as a floating window; **⋮ → Floating window** docks and floats it, also while OBS's docks are locked.

There is one row per MilkDOBS source, showing the live preset, the preset you cued, the audio level and a dot: red when viewers can see the source, green when it is only in the preview. The **ⓘ** beside the name tells you more about the preset (author, folders, file) and is where you **rate** it, make it a **favourite** and give it **tags**. Each row has Previous, Next, Shuffle, Hold, Blackout and **More**. More opens the row:

- **Drop a preset** there to cue it, or click to open the library. While your cue waits you get a preview picture, **Take**, **Cut** (no blend, no waiting for the beat) and **Cancel**, along with Back and Random.
- **Fade** (Ctrl+click: back to 100%) and the crossfader side **A** or **B**.
- **Macros:** eight knobs that change the look of this preset. Every preset has its own, with its own names; a knob it does not use is grey. Hold a knob and drag up or down to turn it (with Shift for fine steps); Ctrl+click puts it back.
- **Drift:** lets the preset's knobs move a little by themselves, in time with the music. Further right moves them more; all the way left (the start, or Ctrl+click) is off. Beside it choose how often: every beat, bar or 4 bars. Your knobs stay where you set them, and one you turn holds still for a moment. With no beat, nothing drifts. It is also in the source's properties.
- **Filters:** words, a list (for example Favourites) and a tag (type a few letters to shorten its list, Enter picks). Next, Random and automatic changes then pick only from the presets that match. What you pick yourself always works. A funnel on the closed row reminds you that a filter is on. Click the word **Filters** to see those presets in the library.
- **Settings:** audio input, auto mode, Ignore master, Link and Follow.

The bar at the bottom acts on all sources: Previous, Next, Random, Take all, Shuffle, Hold (the pause icon), Blackout, the quantize setting, the **A/B crossfader** and the tempo. Click the tempo to choose the clock leader, tap a tempo, or halve or double it.

Above the rows, two filters. Each one hides the other sources and keeps the bar off them:
- **A**, **Both** or **B:** the sources on that side of the crossfader and those without a side.
- **On air:** the sources on Program.

"Showing 1 of 3" says how many are left. **Panic** (Shift+Esc) always reaches all of them.

**Links.** Choose Link 1 to 4 on the rows that should act as one.

**Follow.** A source can copy another's preset choices, 0 or more bars later, with its own audio. Set the follower to **Manual**, or its own auto mode keeps picking. A follow can occasionally land a beat early (see [known issues](14-support-matrix.md)).

**Crossfader.** Give sources side A or B; the crossfader multiplies their Fade without changing it. Ctrl+click puts it back in the centre, at the mark. With two full-size sources on top of each other, the ends show only one side; in between, the top one hides part of the lower one.

**Keyboard**, while the dock has focus: the keys are listed in [06](06-vj-dock.md#keyboard-only-while-the-dock-has-focus).

## The library dock

Open **Docks → MilkDOBS Library**. It lists the presets in your sources' presets folders.

- **Search**, or narrow the list to **Favourites**, **Rated**, **Recent** or a tag; **Clear** takes all of that off again. **Group by** folder, author, tag or rating.
- To cue, **drag** a preset onto a controller row, or double-click it or press **Cue** to send it to the rows named at the top (**Selected** or **Under cursor**).
- For the chosen preset: the heart marks a **favourite**, the stars **rate** it (click the same star again to clear), and the tag box holds your own tags, separated by commas.
- Each preset also gets the names of its two nearest folders as tags. The folder button switches off names that say nothing. Your files are not changed.

Ratings, favourites and tags are kept in `preset-metadata.txt` in the plugin's config folder. They belong to the file name, so two presets with the same file name share them. **Selection: By rating** makes a source pick by rating, and each source has **rate up** and **rate down** hotkeys.

## Hotkeys and remote control

**Hotkeys** (OBS Settings → Hotkeys):
- **MilkDOBS master: …** acts on all visuals: take, next, previous, random, shuffle, hold, blackout, panic, tap tempo.
- **MilkDOBS strip N: …** acts on the Nth visual: next, previous, take, cut, hold, blackout, shuffle.
- Each source also has its own hotkeys.

**Hold** pauses automatic changes. **Panic** cancels everything that is about to happen and holds every visual, without changing the picture. In the controller dock it is Shift+Esc; it has no button there.

**Linked visuals act as one.** A hotkey, button or remote command for one of them reaches all of them. To change one alone, unlink it first.

**Ignore master** (in the dock, under More → Settings) makes the master controls skip a visual, for example a sponsor overlay. Its own buttons and Panic still work.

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
| **NoPresets** | **Presets Folder** is empty, is not there, or has no `.milkdobs`, `.milkdawp` or `.milk` files. |
| **AudioSourceMissing** | The chosen input was deleted. Pick another, or re-create it. |
| **PresetFailed** | Ten presets in a row failed to load. Check the presets folder; the log names the errors. |
| Visual doesn't react | The input is silent, or muted while **Ignore mute** is off. |
| Stutter | OBS Stats → "Frames missed due to rendering lag". Then **overlays and recorders** (NVIDIA Instant Replay, Game Bar, Discord overlay). **Delivery slack** of 1 or 2 frames hides late frames at the cost of delay (default 1). |
| Next or auto changes nothing | A filter is on and nothing matches it: the funnel on the row is amber. Open **More** and press **Clear**. |
| A preset change comes later than expected | The preset was slow to prepare, or the quantize setting is waiting for its boundary. |

## Uninstall

- **Installer:** Settings → Apps → MilkDOBS → Uninstall. This also removes the presets it installed, but not those you added.
- **Zip:** delete `%ProgramData%\obs-studio\plugins\milkdobs`.
- Your plugin settings in `%APPDATA%\obs-studio\plugin_config\milkdobs\` stay. Delete that folder to reset them.

Licences and third-party notices are installed in `plugins\milkdobs\data\licenses\`.
