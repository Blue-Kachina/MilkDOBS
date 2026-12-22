# 12 · Operator guide (draft for the user guide)

[Start](../README.md) / [Dock](06-vj-dock.md) / [Timing](08-audio-timing.md)

This chapter becomes the user-facing guide at M10. Keep it in step with the actual behaviour, and only describe features that pass their tests.

## Install

- **Windows:** run the installer, or unzip into `%ProgramData%\obs-studio\plugins\`. Restart OBS.
- **Linux:** `flatpak install com.obsproject.Studio.Plugin.MilkDOBS`, or the tarball into `~/.config/obs-studio/plugins/`.
- **macOS:** the `.pkg`.

**Check it loaded:** Help → Log Files → View Current Log, then search for `[milkdobs]`. It shows the projectM version, the GL renderer and the interop mode.

## First visual

1. **Sources → + → MilkDOBS Visualizer.** Name it after its role, for example "BG Visual".
2. **Audio input:** pick the source that carries the music. Some choices:
   - "Mix track 1" visualises everything the stream hears;
   - an ASIO input or an application-audio source isolates the music;
   - sources from other plugins (NDI, DAW bridges) appear in the list once they exist.
3. Leave **Size = Canvas** and **Quality = Auto**. Lower quality only if OBS Stats shows rendering lag.
4. Set **Transitions:**
   - **Hybrid / 8 bars / quantize: bar** suits most music;
   - **Energy** waits for drops;
   - **Manual** leaves every change to you.

## Layering

Every MilkDOBS source is an ordinary OBS source:
- **Blending:** right-click → Blending Mode (Screen and Additive suit visuals over video).
- **Opacity:** a Color Correction filter.
- **Keying:** the Luma Key filter.
- **Show it on a display:** right-click → Fullscreen Projector.
- **Same look elsewhere:** *paste (reference)* reuses the same visual in another scene. **Paste (duplicate)** makes an independent visual, which costs GPU.

## Running a show from the controller dock

- Open **Docks → MilkDOBS Controller** and **MilkDOBS Library**.
- **Cue:** drag a preset onto a strip, or select strips and press Enter in the library. Wait for ✓.
- **TAKE** fires on the strip's next boundary; press TAKE again to fire now. **CUT** fires immediately.
- **HOLD** keeps the current look during a quiet section; auto-advance pauses.
- **Back** (⟲) returns instantly to the previous preset. It is always ready.
- **TAKE ALL** fires every cued strip on the same downbeat. Choose the **Clock** leader first: the strip that hears the clearest beat, or TAP.
- **The A/B crossfader** mixes two groups of strips. Set a strip to A or B under **More** in its row. It works on top of each strip's **Fade** and never moves it.
- **BLACKOUT ALL** ends the show cleanly. **PANIC** stops all movement (cues, arms, auto) without changing what's on screen.
- **Remote control:** Stream Deck (obs-websocket "raw request" or hotkeys), MIDI via OBS hotkey tools, OSC (enable under Tools → MilkDOBS Settings).

## Calibrating the A/V offset

1. Add the "MilkDOBS Originals / Flash on Beat" preset to a strip, and use a metronome or a clap as its audio.
2. Record 10 s with OBS.
3. Step through the recording frame by frame: the flash should match the audible click.
4. Adjust **Visual offset** (ms) on the source, then repeat until it is within one frame.

## Troubleshooting

| What you see | What to check |
|---|---|
| Source shows "projectM not found" or "needs MilkDOBS projectM build" | Reinstall. Another projectM (for example from a different visualizer) can't replace ours, because ours carries a patch. |
| Source shows "GL unavailable" | GPU driver too old, a remote desktop session, or a VM. Update the driver; the log shows the renderer. |
| Visual doesn't react | The audio input points at a source that is silent or deleted (the strip's meter is flat). The source may be muted with "Ignore mute" off. |
| Stutter | Check in this order: OBS Stats → "missed frames due to rendering lag". Then MilkDOBS Diagnostics → repeats. Then **overlays and recorders** (NVIDIA Instant Replay, Game Bar, Discord overlay). Then lower Quality. Then the interop mode (fallback means the readback path). |
| Take fires one boundary late | The preset was slow to prepare (the strip shows "slow preset"). Rate it lower, or cue earlier. |
| Visuals early or late compared with the audio | Calibrate the visual offset (above). |
| Laptop: black or very slow | OBS and MilkDOBS have to use the same GPU. Diagnostics shows "interop: fallback (adapter mismatch)". Set OBS to the high-performance GPU in Windows graphics settings. |

## Uninstall

- **Windows:** Settings → Apps → MilkDOBS → Uninstall.
- **Other systems:** remove the plugin folder.
- **Ratings and preferences** are kept in the plugin's config folder (`obs-studio/plugin_config/milkdobs/`). Delete it to reset.
