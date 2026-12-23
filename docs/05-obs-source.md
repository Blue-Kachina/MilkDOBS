# 05 · OBS source contract

[Start](../README.md) / [Architecture](02-architecture.md) / [Dock](06-vj-dock.md) / [References O1–O12](13-evidence.md)

## Module identity (persisted, never change)

| Item | Value |
|---|---|
| Module stem, folder and binary name | `milkdobs` |
| Source ID and version | `milkdobs_visualizer`, `version = 1` (OBS keeps the unversioned ID `milkdobs_visualizer`) |
| Display name | MilkDOBS Visualizer |
| Type | `OBS_SOURCE_TYPE_INPUT` |
| Output flags | `OBS_SOURCE_VIDEO \| OBS_SOURCE_CUSTOM_DRAW \| OBS_SOURCE_SRGB` (check SRGB handling in T25). Not `DO_NOT_DUPLICATE`: a duplicate is a new visualizer with its own decks, and a reference shares one. |
| Icon | `OBS_ICON_TYPE_MEDIA` (there is no visualizer type) |
| Dock IDs | `milkdobs_controller`, `milkdobs_library` (`obs_frontend_add_dock_by_id`, OBS 30+; the old `obs_frontend_add_dock` was removed in OBS 32) [O6] |
| Websocket vendor | `milkdobs` |
| Hotkey name prefix | `milkdobs.` |
| Locale | `OBS_MODULE_USE_DEFAULT_LOCALE("milkdobs", "en-US")`. All strings go in `data/locale/en-US.ini`. |

**Supported OBS versions.**
- **Minimum:** whatever the obs-plugintemplate buildspec pins at M0 (31.1.1 at review). It must be at least 30.0 for the dock API and 29.1 for `obs_source_get_uuid`.
- **Qualify on:** 33.0.3 stable, and separately on 33.1.0-beta1 [O1].
- **Renderers:** D3D11 on Windows. OpenGL on Linux and macOS. Metal on macOS is best-effort until tested.

## Registration

- In `obs_module_load`:
  - create the Runtime (the projectM library is loaded lazily on the first source, so OBS starts fast);
  - register the source.

  If the Qt or frontend API is available, register the docks in `obs_module_post_load`, and register the websocket vendor there too (the header requires post-load) [O9].
- Use one zero-initialised `obs_source_info` with fields assigned by name, kept alive for the module's lifetime.
- Each source keeps all of its state in its private data. Process-wide state lives only in the Runtime.

## Callbacks

| Hook | Does | Never |
|---|---|---|
| `get_name` | Returns the localised name. | — |
| `get_defaults` | Sets defaults for every key in the settings table below. | Probe GL or projectM. |
| `create` | Validates settings. Creates the VisualizerSource and starts the Director and decks asynchronously. Registers the source hotkeys. Registers with the ControlBus under `obs_source_get_uuid(source)`. | Block on GL context creation or a preset load. |
| `destroy` | See [02 lifecycle](02-architecture.md). The audio callback is removed first and threads are joined with no OBS lock held. | Hand cleanup to a detached thread that outlives the module. |
| `update` | Copies validated values into the desired-state atomics or a ControlBus command, then wakes the workers. | Map files, load presets or join threads. |
| `get_properties` | Builds the dialog below. Must tolerate `data == NULL`. Lists are built from snapshots. | Hold the source's locks while enumerating sources. |
| `get_width`, `get_height` | Output size from settings: canvas size or custom. | Return 0 after creation (use the status texture's size). |
| `video_tick` | Publishes V and the frame interval. Advances the compositor's blend timers. Picks the newest frames. | Wait on a deck. |
| `video_render` | Binds the deck textures (uploaded or interop) and draws `milkdobs_compose.effect`, or the status texture. | Parse, allocate, log or wait. |
| `show` / `hide` | Updates the showing count, then parks or unparks the decks. | Treat a hidden source as destroyed. |
| `activate` / `deactivate` | Updates the Program tally. Optionally gates auto-advance ("auto only on Program"). | Change rendering. |
| `save` / `load` | Persists the current LIVE preset and the cue, so a reload comes back where it left off. | Store absolute machine paths for bundled presets (store bundle-relative IDs). |
| `enum_active_sources` | Reports texture-input sources, so OBS keeps them active while used as preset textures. | — |

## Properties dialog

The dialog is for setup. Live control belongs in the dock ([06](06-vj-dock.md)), and every field is mirrored there.

| Group | Field | Key | Type and default |
|---|---|---|---|
| Audio | Audio input | `audio_source_uuid` (+ `audio_source_name` as a fallback) | List: every source with `OBS_SOURCE_AUDIO`, plus "Mix track 1–6" (`mix:1`…`mix:6`), plus "None". Default: the first desktop-audio source if there is one. |
| | Ignore mute | `audio_ignore_mute` | bool, default **true** (visualise music the streamer has muted locally) |
| | Input gain | `audio_gain_db` | float −24…+24, default 0 |
| | Visual offset | `visual_offset_ms` | int −200…+500, default 0 ([08](08-audio-timing.md)) |
| Output | Size | `size_mode` (`canvas` or `custom`), `width`, `height` | default `canvas` |
| | Quality | `quality` | `auto` or 25–100 % (default `auto`) |
| | Status overlay | `show_status` | bool, default true (draws the reason text instead of black) |
| | Delivery slack | `delivery_slack_frames` | int 0–2, default **1** (0 is off). Finished frames kept in reserve, so a late one does not repeat; each adds one frame of latency (D16). Changing it rebuilds the decks, like a new size. |
| | Frame delivery | `delivery_path` | `readback` (default) or `zero_copy` (Windows, [09](09-render-build.md) Path W). Readback stays the default until T21 passes with zero-copy. Changing it rebuilds the decks. |
| Presets | Presets Folder | `preset_folder` | path. Default on Windows: the folder chosen in the installer (`data/presets-folder.txt`), else `%ProgramData%\MilkDOBS\Presets`; elsewhere empty. A new source saves the installer's folder, so a later install into another one does not move it. |
| | Current preset | `preset_current` | read-only text, plus Prev / Next / Random / Back buttons (`obs_properties_add_button2`) |
| | Selection | `selection` | `sequential` / `shuffle` / `weighted` (by rating) |
| | Filters | `filter_text`, `filter_show`, `tag_filter` | What Next, Random and auto may pick ([06](06-vj-dock.md) "Filters"). Text up to 120 characters; `all` / `favourites` / `rated` / `recent` / `originals`; one tag. Set in the dock or with `set`. |
| Transitions | Mode | `auto_mode` | `manual` / `timed` / `beat` / `hybrid` / `energy`, as in MilkDAWp2. Default `hybrid`. |
| | Interval | `interval_bars` or `interval_seconds`, `jitter_pct` | defaults 8 bars, 20 % |
| | Quantize takes to | `quantize` | `now` / `beat` / `bar` / `2bars` / `4bars` / `8bars` / `drop`, default `bar` |
| | Style and blend | `take_style` (`blend` or `cut`), `blend_beats` or `blend_seconds`, `blend_curve` | defaults blend, 2 beats, crossfade |
| | Continuity | `burn_continuity` | bool, default true |
| | Follow clock leader | `follow_leader` | bool, default false ([08](08-audio-timing.md)) |
| Look | Macros 1–8 | `macro_1`…`macro_8`, `macro_preset` | float 0–1, and the preset they were set for. For any other preset, and in collections from before 23 Dec 2026 (no `macro_preset`), the preset's own defaults count. |
| | Visual controls | `look_hue` (−180…180), `look_sat`, `look_bright` (0…2), `look_speed` (0…4), `look_zoom`, `look_rotation` (−1…1), `look_trails`, `look_pixelate`, `look_glow`, `look_blur`, `look_rgbsplit` (0…1), `look_mirror` (`off`/`left_right`/`top_bottom`/`quad`), `look_kaleido` (0, or 3…12) | as in MilkDAWp2's `VisualControls`, minus `warp` and `waveSize` (they do nothing yet) and `mediaMix` (dropped). Decision D11. |
| State | Where it was | `preset_live`, `preset_cue` | bundle-relative IDs written by `save`, read by `load`. Decision D11. Until LIVE is up again, `save` leaves the loaded values alone. |
| | What `preset_cue` is | `preset_cue_kind` | `cue`: the operator's; it is prepared again on the CUE deck and auto waits for it. `auto`: auto's own choice; prepared again, and auto takes it when due. `parked`: no cue, the preset Back returns to; loaded only when Back is used. `unset` (default; older collections): `cue` in manual mode, otherwise `auto`, so auto never stalls. A saved cue whose file is gone is logged and dropped. |
| | Fade | `fade` | float 0–1, default 1 (the strip's fader) |
| | Fade to | `fade_mode` | `alpha` (default: sources below show through) or `black` (D44) |
| Texture input | Preset texture source | `texture_source_uuid` | List of video sources, plus None ([09](09-render-build.md)) |
| Diagnostics | Status, projectM version, GL renderer, interop mode, last load time, repeats | — | read-only text plus a "Copy diagnostics" button |

Settings are versioned with `settings_version` (an int, currently 2). Version 2 added `delivery_slack_frames`. `save` writes the version, because OBS does not save defaults; collections saved before 21 Dec 2026 carry none and read as current, which is harmless for that key. A migration function in `milkdobs_core::SettingsSchema` upgrades older keys, and T52 tests it.

## Hotkeys for each source

Registered with `obs_hotkey_register_source` / `obs_hotkey_pair_register_source` [O8]. Stable names follow the pattern `milkdobs.<action>`.

| Name | Action |
|---|---|
| `milkdobs.next`, `milkdobs.prev`, `milkdobs.random`, `milkdobs.back` | Cue and take on the source's quantize setting |
| `milkdobs.take`, `milkdobs.cut` | Take the cue at the quantize boundary, or immediately |
| `milkdobs.hold` (pair: hold on / hold off) | Freeze auto-advance |
| `milkdobs.blackout` (pair) | Fade to black or back over `blend` |
| `milkdobs.shuffle` (pair) | Pick presets at random or in order (`selection`) |
| `milkdobs.tap` | Tap tempo (feeds this source or, if it leads, the clock leader) |
| `milkdobs.rate_up`, `milkdobs.rate_down` | Rate the LIVE preset |

A pair's second half is named `<name>_off` (`milkdobs.hold_off`, `milkdobs.blackout_off`, `milkdobs.shuffle_off`); the first half turns it on. The names live in `core/HotkeyMap.cpp` and a test pins them.

Global hotkeys (take all, hold all, blackout all, panic) are registered by the dock module with `obs_hotkey_register_frontend` ([06](06-vj-dock.md)).

## The audio-input list

- Enumerate with `obs_enum_sources`, keeping sources whose output flags include `OBS_SOURCE_AUDIO`. Exclude MilkDOBS sources, and anything that would form a loop.
- Show the source name with its type in brackets, for example "Music [ASIO Input Capture]".
- Store the UUID. Keep the name only as a fallback for scene collections imported from another machine.
- `mix:N` uses `obs_add_raw_audio_callback(N−1, …)` (OBS 27.2+) [O5]. This is the whole stream mix, after volume. Label it like that.
