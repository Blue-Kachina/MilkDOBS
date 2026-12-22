# 01 · Product contract and design decisions

[Start](../README.md) / [Milestones](10-delivery.md) / [Research](13-evidence.md)

## The first useful session

A streamer runs OBS on Windows 11 with a mid-to-high-end discrete GPU (the reference machine has an NVIDIA card). Music reaches OBS through one of these:
- an ASIO input (new in 33.1);
- application audio capture;
- desktop audio;
- a source that another plugin adds (for example an NDI/DistroAV feed, or a DAW bridge such as StreamBridge).

They add two or three MilkDOBS sources, each listening to a different source:
- a full-screen background driven by the music bus;
- a smaller overlay driven by the microphone;
- a "melt" layer that uses the webcam as a preset texture.

During the show they use the controller dock to:
- cue presets;
- take them on the bar;
- hold a look through a quiet part;
- black out at the end.

Preset changes must never hitch the stream.

The design assumes:
- one computer, with OBS rendering on one GPU;
- OBS's default graphics backend (D3D11 on Windows), a 48 kHz audio mix, and a canvas of 1080p at 30 or 60 fps;
- several MilkDOBS sources in one OBS process, each at 1080p or below.

## Acceptance contract

| ID | What the user sees | Evidence required |
|---|---|---|
| R1 | Add a MilkDOBS source and pick any OBS source with audio (including one added by a plugin), or a mix track. The visuals react to that audio only. | Two sources with different synthetic audio diverge; changing the audio input takes effect within 1 s ([T10, T11](11-verification.md)). |
| R2 | **No visible stutter on preset changes.** A soft or hard transition never makes the OBS output repeat or skip a frame because of MilkDOBS. | The switch-storm run ([T20](11-verification.md)) shows zero render-path repeats, p99 frame-delivery jitter within budget, and OBS Stats with no lagged or skipped frames attributable to MilkDOBS. |
| R3 | Several sources run together without hurting each other's smoothness. | T21: 3 sources at 1080p60 plus switch storms on all of them, on the reference machine, with zero-copy on. |
| R4 | One controller dock shows and drives every MilkDOBS source in the session: cue, take, cut, hold, auto mode, macros, fade, blackout, take-all on a shared clock. | T30–T36: the dock's actions equal ControlBus commands; tally is correct in Studio mode. |
| R5 | Every action can also be done from hotkeys, obs-websocket vendor requests and OSC, with identical results. | T40–T42 command parity tests. |
| R6 | Transitions and auto mode follow the music: beat, bar and drop quantize, with an optional shared clock across sources. | T12–T15 against fixtures with known tempo; takes land on the boundary within ±1 frame. |
| R7 | Settings survive saving and reloading a scene collection, duplicating sources, renaming the audio source, and upgrading the plugin. | T50–T52 round trip and migration tests. |
| R8 | OBS stays stable when MilkDOBS fails: a missing projectM, GL context failure, a shader that won't compile, or the audio source being deleted. The source shows a clear status instead of crashing OBS. | T60–T66 fault-injection tests. |
| R9 | Install and uninstall touch only the plugin folder and the plugin's config folder. No services, drivers or network, except an explicit opt-in update check. | Installation inventory ([T70](11-verification.md)). |

### How the work is split into releases

- **First vertical slice (M3):**
  - Windows only, readback path, one source;
  - audio from one chosen OBS source;
  - two decks with background preparation;
  - Next/Random via the properties and hotkeys;
  - a hard cut or an OBS-side crossfade.

  It is a development build, and it already has to pass T20 for one source.
- **First public beta (M7):**
  - several sources, all transition modes and auto modes;
  - ControlBus, websocket and OSC, and both docks;
  - Windows zero-copy;
  - OBS sources usable as preset textures.
- **1.0 (M10):**
  - Linux (EGL, dmabuf, Flatpak extension);
  - macOS (CGL, IOSurface), labelled as CI-built and tested by the community until someone with a Mac has qualified it;
  - installers, a soak test and a published support matrix.

### Out of scope

- **OBS already does these, so MilkDOBS doesn't:**
  - output windows, fullscreen and display picking (use projectors);
  - compositing across instances and blend modes (use scene items, blend modes, and the Luma Key and Color Correction filters);
  - recording and streaming.
- **MIDI input** inside the plugin is a later opt-in (M9 or later), subject to the MIDI rule in CLAUDE.md. Until then, MIDI reaches MilkDOBS through OBS hotkeys, websocket bridges or OSC.
- **DAW transport sync.** Tempo comes from detection, tap tempo or Ableton Link (later). A DAW-centric setup keeps using MilkDAWp2.

## Decision log (initial)

| ID | Decision and why | Cost, or when to revisit |
|---|---|---|
| D1 | **A native libobs input source, plus a frontend dock.** OBS 33.1's VST3 host is audio-only, with an optional sidechain and no video out [O2, O3]. A source registers video, reads audio from any source with the capture callback [O4], and fits scenes, projectors and transitions. | Coupled to the OBS API and ABI: build against the oldest supported OBS and test stable and beta separately [O8]. |
| D2 | **Each source has two decks, LIVE and CUE. Each deck is one projectM instance, owned by its own thread and GL context.** projectM loads presets synchronously, all inside `projectm_load_preset_data`: parse, HLSL transpile, `glCompileShader`/`glLinkProgram` with an immediate status query, texture decode and expression compile [P3–P5]. Doing that on a deck that isn't visible removes the stall instead of hiding it. | Two GL contexts per source; up to about 2× GPU memory per source; transitions done by our own compositor instead of projectM's internal soft cut (D4). Revisit if upstream projectM ever splits "prepare" from "activate". |
| D3 | **Frame pacing comes from OBS's clock.** `video_tick` publishes the OBS frame time, and every deck calls `projectm_set_frame_time` with it. | Each deck renders at most one frame per OBS frame. An under-performing deck repeats a frame instead of rendering ahead. |
| D4 | **The crossfade and the look effects run on the OBS side.** `video_render` draws LIVE and CUE textures with OBS `.effect` shaders. Continuity comes from burning LIVE's last frame into CUE (`projectm_opengl_burn_texture`, 4.2) at the moment of the take [P6]. | We maintain our own transition shaders (in OBS effect language), and projectM's random transition set is not reused. Readback costs twice the bandwidth during a crossfade. |
| D5 | **Readback first** (the existing double-PBO path, fences instead of `glFinish`), then **zero-copy for each OS**: WGL_NV_DX_interop2 to D3D11 on Windows [G2], dmabuf on Linux, IOSurface on macOS. | About 8 MB per 1080p frame for each deck shown. Interop fails if OBS and our contexts are on different GPUs, so detect that and fall back. |
| D6 | **One ControlBus with a single command and event vocabulary.** The dock, hotkeys, websocket vendor API and OSC are thin adapters. | Every feature gets a command first; this is slower to prototype but easy to test. |
| D7 | **The dock is a controller, not a properties panel.** One strip per source; a shared library dock; tally from `obs_source_active`/`obs_source_showing` [O15]; thumbnails drawn by OBS's own displays (GPU, no readback). | Qt code to maintain; the dock depends on the frontend API, which doesn't exist in headless OBS (the module still loads without it). |
| D8 | **Fork the MilkDAWp2 core and own it** instead of sharing a library: copy the JUCE-free core and the GL/projectM engine pieces, with their provenance recorded. | A fix has to be applied in both repos. Revisit if the two products converge. |
| D9 | **Load the patched projectM 4.2 at run time.** It uses the `569b46e` pin (until 21 Dec 2026: `1e7ef78`) plus `0001-set-preset-variable.patch`, and MilkDOBS adds `0002` only if T20 shows the deck model can't reach the budget without it [P7]. | We ship our own projectM build, and a stock projectM must be rejected with a clear status. **D9a (checked 21 Dec 2026):** upstream has no 4.2 tag or release; the latest release is v4.1.8. **v4.1.8 is older than our pin, not newer:** it cannot create an instance with our GL loader, render to an FBO or burn a texture, so it is ruled out. The user wants the newer version (21 Dec 2026). **Moved on 21 Dec 2026** to upstream master `569b46e` (16 Dec 2026, unreleased, 52 commits later), on the user's condition that the pictures match. Of 150 random presets, the old pin failed to compile code or a shader in 6, the new one in none; most others look alike (session 6, finding 6c). It loads faster and did not repeat a crash of the old one. MilkDAWp2 stays on the old pin, so the two can draw a few presets differently. |
| D10 | **Licence: GPL-compatible.** The ported code is AGPL-3.0-or-later and libobs is GPL-2.0-or-later, so the combined work is distributed under GPLv3/AGPLv3 terms. projectM stays LGPL as a separate dynamic library [O9]. | The user decides at M0 whether to keep AGPL-3.0-or-later or relicense MilkDOBS as GPL-3.0-or-later (they own the copyright). Record the choice. **Decided 20 Dec 2026 by the user: GPL-3.0-or-later.** All source headers were changed from `AGPL-3.0-or-later`; ported files keep the `Ported from MilkDAWp2` provenance line. The licence text `LICENSES/GPL-3.0-or-later.txt` was added on 21 Dec 2026, from gnu.org; its hash matches the published text. |
| D11 | **Settings keys added by M1** (docs/05 did not name them): `preset_live` and `preset_cue` hold the bundle-relative IDs that `save`/`load` restore; `look_*` keys are `look_hue, look_sat, look_bright, look_speed, look_zoom, look_rotation, look_trails, look_pixelate, look_glow, look_blur, look_rgbsplit, look_mirror, look_kaleido`; `blend_curve` is a forward-compatible token (`[a-z0-9_]{1,32}`), not a closed list. Out-of-range values are replaced by the default and reported, never clamped. A document from a newer version keeps its unknown keys and its own `settings_version`. | These are persisted contracts from the day they ship ([05](05-obs-source.md)). Chosen in `core/src/SettingsSchema.cpp`; T04 covers them. |
| D12 | **ControlBus idempotence is remembered per origin** (256 sequence numbers each). | A shared window let a flood from one front end evict another's recent sequence numbers, so a prompt retry applied twice. Found by T03's contention test in a Release build (it passed in Debug). Regression test added. |
| D13 | **T20 excludes heavy-preset repeats; the deck publishes at the end of its iteration; GPU frames in flight are limited to 2.** | Measured in M2 (20 Dec 2026, 1080p60, RTX 4070 Ti SUPER): a preset needing more GPU time than the tick repeats a frame whatever the delivery path, so T20 reports those apart. Publishing at the start of an iteration raced with the reader (age 1 then repeat); moving it removed most unexplained repeats (storm: 307 to 65). The in-flight limit bounds take-ready at about 160 ms against about 380 ms. Residual: 32 load-correlated single-tick repeats in 500 switches, open ([progress](../records/progress.md) 3e). |
| D14 | **T20 figures come only from storms at the spec's 2 s pace** (21 Dec 2026). Session 3's storms used 600 ms. | **Measured fact:** the 600 ms runs packed about 3.3× more loads into the same time, so they were harsher on load density, but they covered about 3.3× fewer ticks. At 2 s, deck mode has 79 non-heavy repeats in 492 switches, against 32 in 500 at 600 ms; per tick the rate is about the same or a little lower. The 600 ms figures stay as diagnostics. Not comparable with T20 ([progress](../records/progress.md) 4a). |
| D15 | **GPU timestamp queries stay on by default.** `Deck::Config::gpuTimestamps` / `mdo-bench --no-gpu-timestamps` turns them off entirely: no query objects at all. | Measured 21 Dec 2026, one run each at 2 s: 79 non-heavy repeats with them on, 72 off. The difference is within the noise, so they are not a cause. Roll back: none needed. Tests: engine `FramePublisherTests`. |
| D16 | **Delivery slack is 1 frame by default in the source** (0 in `mdo-bench` and `Deck::Config`; until D29 it was opt-in) (`FrameMailbox(slackFrames)` 0..2, `Deck::Config::deliverySlackFrames`, `mdo-bench --delivery-slack`). Slack 0 is the unchanged triple buffer. Slack 1-2 is a lock-free in-order queue: the reader never waits, locks or allocates; on overflow the writer drops the oldest frame; latency is bounded at slack+1. The reserve refills only at a take or on a double publish; no catch-up rendering (04 §5). | One run at 2 s with slack 1: non-heavy repeats 72-79 → **20**, total 118-121 → 56, frame age +1 tick. T20 is still not met: the residual is frame loss at the deck (unrendered video times), not late delivery. **21 Dec 2026, finding 6e:** the reserve was never filled before a take; `requestReserve()` now fills it during the pre-roll, and a take waits for 3 + slack fresh frames. In OBS with projectM `569b46e`: **0** counted repeats with slack 1, 3 without. **Adopted by the user on 21 Dec 2026 as a setting, off by default:** `delivery_slack_frames`, 0-2, settings version 2 ([05](05-obs-source.md)). |
| D17 | **Hotkey pair names:** the first half turns the action on, and the second is `<name>_off` (`milkdobs.hold`/`milkdobs.hold_off`, `milkdobs.blackout`/`milkdobs.blackout_off`). `next`, `prev` and `random` mean cue then take. | Made overnight in the M4 core (`core/HotkeyMap.cpp`, pinned by a test; [05](05-obs-source.md)). A persisted contract from the day it ships, so **the user should confirm it** before any release. The OBS adapter still writes its four M3 names directly in its source instead of reading them from `HotkeyMap` (review item). **Confirmed by the user on 22 Dec 2026**; frozen at the first public release. |
| D18 | **M3 adapter layout and test hooks.** The adapter lives in `obs/` behind `MILKDOBS_BUILD_OBS` (default OFF, so the portable build is unchanged). projectM is staged in `obs-plugins/64bit/milkdobs/` so that OBS never scans it as a module. The candidates are tried in order: `MILKDOBS_PROJECTM_DLL` (exclusive when set), then `milkdobs/projectM-4.dll`, then `projectM-4.dll` next to the module. Staging refuses any folder without `portable_mode.txt`. Test hooks are environment variables read only by the plugin (`MILKDOBS_TEST_SCRIPT`, `_TEST_FAIL_GL`, `_TEST_SEED`). Quit posts `WM_CLOSE` to OBS's own main window from an `OBS_TASK_UI` task, which is not input injection. | Built and run 20-21 Dec 2026 in portable 33.0.3. M3 has no clock yet, so the ControlBus default quantize is Now (the next video frame). An empty `audio_source_uuid` means desktop audio, `none` means no audio, and `mix:N` means a mix track. |
| D19 | **The AudioTap re-bases capture timestamps.** If a stamp is more than 2 s from `os_gettime_ns`, the tap maps it onto now and keeps that offset, as libobs's `timing_adjust` does. | Measured 20 Dec 2026: capture callbacks get the unadjusted packet time (read in 31.1.1 `obs-source.c`). Without the re-base, `audio_late` was 3,988 per smoke run. With it: about 30, lag p99 34 ms. Updates [08](08-audio-timing.md). T15 (clap test) still has to confirm this. |
| D20 | **Director semantics chosen for the M4 core.** A blend starts **at** the boundary (t=0 at Vb, 04 §4), not centred on it as in MilkDAWp2. The estimate for an unmeasured preset is 500 ms (04). `cut` arms a take and fires on READY, rather than being refused when the preset is not READY. Auto Beat and Energy intervals count from the last take, not from an absolute bar grid. Panic never changes what is live. | Made overnight, 21 Dec 2026 (`core/src/StripDirector.cpp`). Not persisted, so easy to change. **Open:** `Boundary.h`'s `PlannerConfig::unknownEstimateMs` defaults to 250 ms, which contradicts 04. The Director overrides it to 500 ms. |
| D21 | **The T20-in-OBS harness.** Recording runs during the storm (NVENC H.264, 6,000 kbps, mkv), so that "skipped frames due to encoding lag" is real. OBS is launched with `--unfiltered_log`. The hidden-source and no-source runs are both baselines. A repeat is flagged heavy by a **heuristic**: a deck frame ≥ 0.9 × interval in the 3 ticks before it. | Chosen 21 Dec 2026 ([11](11-verification.md) T20 notes). The heuristic is not the exact rule ("the repeat's own frame"); per-frame tagging is still to do. Measured: 186 repeats in 501 takes, 54 of them heuristic-heavy, so T20 in OBS is **not met** ([progress](../records/progress.md) 4c). |
| D22 | **Superseded by D23 the same day.** **The controller dock is one adaptive layout that opens narrow.** Narrow is a side rack (master on top, strips as rows); wide is mixer strips with the master at the right. The dock width picks the layout ([06](06-vj-dock.md)). | Chosen by the user on 21 Dec 2026 from four mockups; the launch grid and the bar timeline were not chosen. Two layouts to build and test over one set of commands. No persisted interface changes. Roll back: ship either layout alone. Tests: none yet, the dock is M6. |
| D23 | **The controller dock is the side rack (mockup B), at every width.** Master on top, one row per instance, opening about 400 px wide. The label for pausing auto is **HOLD**, not "Lock". Every control shown must have a ControlBus command, so 07 gains `shuffle`, `master_reach`, `crossfade`, `group`, `tempo_scale`, a `Master` target, and one rule for toggles on several strips. | Decided by the user on 21 Dec 2026. Alternatives not chosen: mixer strips, launch grid, bar timeline, and D22's two-layout dock. **Changes persisted interfaces:** adds verb, hotkey, websocket and OSC names; nothing is renamed or removed. `ignore_master` is proposed only. Roll back: drop the new names before they ship. Tests: T32, T37, T38, T40 ([11](11-verification.md)). |
| D24 | **Mailboxes are read in `video_tick`, before the decks are woken; `video_render` only uploads and draws.** | Measured 21 Dec 2026, one T20 run in OBS, same seed: repeats that no heavy preset explains fell from 152 to 28 (the best earlier build had 77); a later undisturbed run had 16, and 6 with delivery slack 1. The frame shown is always 2 ticks old, as it already was in the steady state. T20 is still not met. Roll back: acquire in `video_render`. Tests: `FrameMailboxTests` race simulation ([04](04-smooth-playback.md) section 5). |
| D25 | **The ControlBus owns each strip's hold, blackout and shuffle state.** It resolves a toggle under its own lock and always sends an explicit on or off. A strip reports back only what commands can't tell the bus (panic, the properties dialog), tagged with the last command it applied; an out-of-date report is refused. Turning shuffle on keeps `weighted`, because that already counts as on. `take_all` sent to `Master` respects the reach; sent to any other target it still means every strip. | 21 Dec 2026, implements D23's rules. Tests: T37 and T38 in `ControlBusTests`, and `m5-master.txt` in a portable OBS. **New persisted key:** `milkdobs_controller_v1` in the scene collection (frontend hotkey bindings, reach, crossfader, groups, leader, and strip positions, so that "strip 2" is the same source after a restart). |
| D26 | **Tap rules.** The first tap of a series is beat 1; the tempo is the average of the last 8 taps; one tap after a 2 s pause keeps the tempo and moves beat 1. A tap on a single strip replaces its detected tempo **until the music stops for 2 s or its audio input changes**. | 21 Dec 2026. The spec did not say when a tapped strip returns to detection, and there is no control for it. The user approved tap tempo on 21 Dec 2026. Not persisted. Tests: `TapClockTests`. |
| D27 | **The A/B crossfader multiplies each strip's Fade; it never writes it.** What the picture gets is Fade × the crossfader's gain for the strip's side. A strip on neither side has a gain of 1. | Decided by the user on 21 Dec 2026, so that Fade settings survive a crossfade. Alternative not chosen: the crossfader overwrites Fade. No persisted key changes: `fade`, the crossfader position and the sides are already stored separately. Roll back: ignore the gain when drawing. Test: T34 ([11](11-verification.md)). |
| D28 | **T20 excuses a repeat near a GPU-heavy frame just like a CPU-heavy one:** a *measured* GPU span of 0.9 × the interval or more. A skipped tick alone excuses nothing. | Decided by the user on 21 Dec 2026. The skipped-tick part is ours: the old `gpuheavy` flag also fired for a tick a deck merely missed, which can be a MilkDOBS defect. Repeats are still reported by kind. Tests: `FrameTrace` in `FramePublisherTests`, `summarize-t20.py selftest`. |
| D29 | **One frame of delivery slack is the default.** | Decided by the user on 21 Dec 2026. T20 in OBS counts 0 repeats with it and 3 without (finding 6e). Cost: 16.7 ms of latency at 60 fps. Persisted: `delivery_slack_frames` keeps its values; a source that never stored one now gets 1. Roll back: the default in `SettingsSchema.cpp`. Test: `SettingsSchemaTests`. |
| D30 | **M2's last `mdo-bench` storm is waived, and full T20 storms are kept for releases and changes to the rendering code.** Otherwise a one- or two-minute storm is enough. | Decided by the user on 21 Dec 2026: the same test passed in OBS, and full storms take 17 minutes. **A waiver, not a pass:** T20-bench never reached 0. No persisted interface changes. Roll back: run the storm. |
| D31 | **A new settings key `preset_cue_kind`** (`cue`, `auto`, `parked`, `unset`) says what `preset_cue` holds, so a reopened collection restores the operator's cue and not the parked preset. `settings_version` stays 2; a missing value reads as `unset`. | T50 found that the cue was never read back. Added overnight, 22 Dec 2026. Persisted: a new key, old collections still load (T52). Roll back: stop reading both cue keys. Tests: `StripDirectorTests`, `SettingsSchemaTests`, T50. **Confirmed by the user on 22 Dec 2026**. |
| D32 | **The remote reply shapes, argument names and OSC feedback keys** as written in [07](07-control-api.md). | Built overnight, 22 Dec 2026. They become contracts when shipped. **Confirmed by the user on 22 Dec 2026**; frozen at the first public release. |
| D33 | **A new settings key `delivery_path`** (`readback`, the default, or `zero_copy`), no version bump. Path W is private registered textures plus a D3D11 copy ([09](09-render-build.md)). | Built overnight, 22 Dec 2026. T24 passes in OBS (six forced faults); **T21 zero-copy fails**: `video_render` p99 222-1058 us against 100 us, and 4 counted repeats. **Needs the user:** raise the budget, or drop the keyed mutex. Readback stays the default. **Decided by the user on 22 Dec 2026:** zero-copy stays off by default and is labelled experimental; T21 is still a failure but no longer blocks the beta (D38). The source's properties already say "Zero-copy (experimental)". |
| D34 | **Verbs `link` and `follow`** (websocket `{"link"}` and `{"source","bars"}`, OSC `/milkdobs/<pos>/link n` and `/follow uuid [bars]`). The ControlBus expands a link for every front end. | Built overnight, 22 Dec 2026. **Decided by the user on 22 Dec 2026:** the names are confirmed; a command to one strip reaches its whole link from every front end, hotkeys and remotes included. Built the same day in `ControlBus::resolve`. Not passed on: `cue` with a named preset, `shuffle` and settings, as in the dock; and nothing from origin `auto` (a follower's copy, a restored collection). Tests: `ControlBusTests`, `m6-link-master.txt`. |
| D35 | **Packaging contracts:** installer AppId `{B7E4F1A2-5C3D-4E8B-9F6A-2D1C0B8A7E54}`, folder `%ProgramData%\obs-studio\plugins\milkdobs`; T71 also allows the VC++ runtime and, for `milkdobs.dll`, OBS and Qt6 DLLs; LGPL source is shipped as patch and port files plus a release source archive, with no written offer. | Built overnight, 22 Dec 2026. Persisted from the first release. The user confirms. **Confirmed by the user on 22 Dec 2026**: the AppId and folder, once a test install and uninstall (T70) works; the projectM source on each release page, with no written offer. |
| D36 | **PANIC in the dock is Shift+Esc**, instead of Ctrl+Shift+Esc. | Decided by the user on 22 Dec 2026. Windows takes Ctrl+Shift+Esc (Task Manager) and Ctrl+Esc (Start menu). Not persisted. Built the same day. Test: `KeyboardMapTests`. |
| D37 | **`ignore_master` is wanted**, as [06](06-vj-dock.md) describes it: off by default, master commands skip the strip, PANIC still reaches it. | Decided by the user on 22 Dec 2026. Built the same day. **Persisted:** verb `ignore_master`, and `ignore_master` (by source UUID) in `milkdobs_controller_v1`; a collection without it reads as off. The master's counts leave such a strip out. The crossfader still moves a strip that was given a side. Tests: `ControlBusTests` (T37, T38), `m6-link-master.txt`. |
| D38 | **Smoother playback is postponed; the first public beta does not wait for it.** T21 zero-copy and the repeats in T80 stay recorded as failures and are listed as known issues. The memory growth in T80 is looked into briefly before the beta. | Decided by the user on 22 Dec 2026. **Not a pass.** The slowdown of a hidden OBS on Windows 11 (finding 5b) is not a priority either. Roll back: make T21 and T80 block again. |
| D39 | **No import of MilkDAWp2's ratings and tags.** The dock gets no import button and T53 is not required. | Decided by the user on 22 Dec 2026: they were MilkDAWp2's only user and have no list to keep. The unused core code (`MetadataImport`, built in session 10) and its 4 tests were removed the same day; they are in git at `ace1b96`. |
| D40 | **A few state colours are fixed** instead of coming from OBS's theme: amber (Hold, armed take), white (Blackout), dark red (PANIC) and green (ready, audio meter). [06](06-vj-dock.md) "Accessibility" lists them. | Decided by the user on 22 Dec 2026, after comparing the dock with the artboard of D23: with theme colours alone every lit button was the same blue, and a held source did not stand out. |

### Alternatives considered

- **Hosting MilkDAWp2 as a VST3 in OBS 33.1.** Rejected: audio filter only. The picture would still need window capture, which is today's workflow.
- **Window, Spout2, Syphon or NDI from the existing app.**
  - It is a fine stopgap for DAW users and is in MilkDAWp2's backlog.
  - It can't do audio per source, tally, or OBS-native control.
  - It adds a frame or more of latency and another app to keep running.
- **One GL context for the whole process with several projectM instances**, which is MilkDAWp2's layer model.
  - It is cheaper on contexts, but every preset change stalls every source, because they share one thread.
  - That is the stutter we are getting rid of.
- **Running projectM on OBS's own graphics context** when OBS uses OpenGL.
  - It doesn't work with D3D11, which is the Windows default.
  - projectM's GL state leaks into OBS's renderer.
  - A compile still stalls OBS's whole graphics thread, which is worse than today.
- **ANGLE (GLES on D3D11) with shared NT handles.**
  - It would give zero-copy without NV interop, and it is a promising fallback on GPUs without WGL_NV_DX_interop2.
  - But ANGLE adds a GLSL→HLSL→DXBC step to every compile, which is acceptable only because compiles now happen on CUE.
  - Keep it as a research spike ([13](13-evidence.md) G4), not v1.
- **Patching projectM for KHR_parallel_shader_compile or a program-binary cache.**
  - Both help, but neither removes the HLSL transpile or the texture decode from the calling thread.
  - Kept as optional extras on top of D2, behind measurements.

### Amending this log

For every revision record:
- the ID and date;
- the evidence reproduced;
- the change;
- the alternatives;
- the effect on persisted interfaces;
- how to roll back;
- the tests.

Keep entries that have been superseded.
