# 11 · Acceptance tests

[Milestones](10-delivery.md) / [Smooth playback](04-smooth-playback.md) / [Trial record](../records/trial-template.md)

**How to test:**
- Use synthetic audio (tones, clicks, fixtures) before music.
- Measure release builds outside the debugger, with overlays and recorders off (NVIDIA Instant Replay, Game Bar, Discord overlay). Record their state in each trial.
- Keep traces and numeric results for every run.
- The thresholds are first-release targets. Revise them with dated evidence, and never relabel a failure as a pass.

## Instrumentation built into the plugin (always compiled; logging only in debug or when enabled)

**Counters for each source:**
- `frames_rendered` per deck;
- `repeats`, meaning OBS frames where `video_render` redrew the previous frame while visible;
- `audio_late`;
- `slips`;
- `prepare_ms` (the last one, and p95);
- `video_render_us` (p50/p99);
- deck frame time (p50/p99/max);
- interop mode.

**Trace mode** (in the properties, under Diagnostics) writes a CSV for each source to the portable OBS profile's log folder: `V, deck, event, value`.

**`tools/mdo-trace-summarize`** (Python, `-I`) turns a trace into the T20/T21 figures.

## Core (no OBS)

| ID | Exercise | Pass condition |
|---|---|---|
| T01 | Ported MilkDAWp2 core tests | All pass, unchanged apart from namespaces. |
| T02 | AudioRing timestamp index: random packet sizes (1–4096), gaps, discontinuities, wrap across 1,000 ring cycles | Mapping V → frame index exact to within one packet. Gaps reported, never interpolated across. |
| T03 | ControlBus: resolving each target type, boundary tokens shared across links, idempotent repeats, ordering under 4 concurrent producers | Deterministic events. No lost or duplicated commands. Shared boundary identical for every member. |
| T04 | Settings schema: defaults, validation, 100,000 mutated `obs_data` JSON documents, migration from v0 to v1 | No crash or exception escapes. Invalid input becomes the default and is reported. |
| T05 | Director lookahead with a fake clock: preparation estimates from the cache, a preset that takes too long, a tempo change mid-wait | A cue is requested at least `estimate + 2 frames` before the target. A slip is exactly one boundary. |

## Audio and timing

| ID | Exercise | Pass condition |
|---|---|---|
| T10 | Two synthetic sources (997 Hz and a 120 BPM click) feeding two MilkDOBS sources; also through `mix:1` | Each source's analysis follows only its own input (onset count, spectrum peak). Changing the input takes effect within 1 s. The mute flag works both ways. |
| T11 | Delete, rename and re-create the audio source; switch scene collection; restart OBS | No crash. Status shows AudioSourceMissing, then rebinds by UUID (or by name, after importing). No callback after the tap is freed (checked by an ASan build in Linux CI and by an instrumented build on Windows). |
| T12 | Tempo and beat fixtures (ported from MilkDAWp2 `fixtures/` and `mdw-analyze`) | Same results as MilkDAWp2 within the tolerances it already uses. |
| T13 | Boundary maths with a fake clock: beat, bar, N bars, drop, leader versus own grid, tempo changes | Boundaries exact. TAKE ALL across 4 strips resolves to one Vb. |
| T14 | In OBS, auto mode at 8 bars over a 128 BPM click track for 10 minutes | Every take has `fired_at_V − Vb = 0` frames. Slips are logged with a reason. |
| T15 | A/V clap: a synthetic click source plus the "flash on beat" preset, recorded by OBS and analysed offline | The flash appears within ±1 frame of the click in the recording once `visual_offset_ms` is set. Record whether the source's sync offset is already applied to capture timestamps. |

## Smoothness

| ID | Exercise | Pass condition |
|---|---|---|
| T20 | **Switch storm, one source.** 1080p60, readback. 500 takes (alternating 1 s blends and cuts) at 2 s intervals, through presets chosen at random from the bundled pack, using a fixed seed and a preset list saved with the trial. Run it first in `mdo-bench` (M2), then in OBS (M3). | `repeats = 0` after warm-up, **not counting repeats near a frame that took 0.9 x the interval or more on the CPU, or on the GPU by a measured span** (a preset too heavy for the tick; reported separately; CPU decided 20 Dec 2026, GPU 21 Dec 2026, D28). A skipped tick alone is counted. LIVE deck frame time p99 ≤ 0.75 × interval. OBS Stats "missed frames due to rendering lag" and "skipped frames due to encoding lag" are no higher than a baseline run with the source hidden. The baseline (MilkDAWp2-style) mode shows the stall, which proves the test is sensitive. |
| | **T20 notes (21 Dec 2026, from the first runs):**<br>- Run all 500 takes for a release or a change to the rendering code only; otherwise a storm of one or two minutes, for example `m6-dock-storm.txt` (D30).<br>- The 2 s pace is the test. Storms at 600 ms are diagnostics and are not comparable (D14).<br>- In OBS, launch with `--unfiltered_log`. OBS's log filter otherwise collapses repeated similar lines, and it hid 150 of 181 repeat lines.<br>- Record during the storm, so that "skipped frames due to encoding lag" has an encoder. Chosen: NVENC H.264, 6,000 kbps, mkv (D21).<br>- Run two baselines: the source hidden (its decks park, so it is a weak frame-time baseline) and no source at all.<br>- The harness keeps Windows 11's timer resolution on for its OBS (04 section 5). Without that, an unattended run measures Windows, not MilkDOBS. Check `ticks: gap ... over 1.5 intervals` in the log first.<br>- Logs from before D28 do not separate GPU-heavy frames from skipped ticks. `summarize-t20.py` then excuses a repeat only if a logged frame of the visible deck proves the GPU span, and counts the rest. | |
| T21 | **Several sources.** 3 sources at 1080p60 with simultaneous switch storms (seeds differ), plus one OBS-source texture input. Readback (M5), then zero-copy (M7). | Zero-copy: `repeats = 0` for every source, p99 `video_render` ≤ 0.1 ms per source, OBS rendering-lag no higher than baseline. Readback: record the figures; the budget is informational. |
| T22 | **Compile contention.** LIVE renders a heavy preset while CUE compiles 200 presets back to back. | LIVE frame time p99 ≤ 0.75 × interval. If not, turn the compile governor on and re-run. Record both runs. |
| T23 | **projectM global safety.** 8 decks create instances and load presets at the same moment on 8 threads, 1,000 times. | No crash or corrupted output (compare hashes of frame 10 of a deterministic preset with a single-thread reference). If it fails, pre-initialise on the root context and re-test. |
| T24 | **Interop for each vendor and the fallback.** NVIDIA (reference), and AMD and Intel if available. Force failures: extension missing, LUID mismatch, registration error. | Correct image (pixel comparison against readback). Fallback is automatic, with status text, and doesn't stall. |
| T25 | **Colour and orientation.** A deterministic preset frame through Path R and Path W, with and without `OBS_SOURCE_SRGB`, compared with a reference PNG from the headless render. | ΔE below a threshold set at M3 from the first measurement. Correct orientation (no vertical flip). |

## Dock

| ID | Exercise | Pass condition |
|---|---|---|
| T30 | Add, delete, rename, duplicate and reference sources; switch scene collection with 12 sources | One strip per source, keyed by UUID. Positions kept; preferences scoped to each collection. |
| T31 | Tally with Studio mode on and off, projectors, nested scenes, a group, and a source hidden in Program | PGM = `obs_source_active`, PVW = showing but not active; correct within 1 UI tick. |
| T32 | TAKE ALL with 4 strips, one of them not READY | The 3 READY strips fire on the same Vb (trace). The fourth slips, or all slip together if "slip together" is set. |
| T33 | Links and Follow | Linked strips fire together. A follower copies presets with the configured bar offset. |
| T34 | A/B crossfader sweep | Run it with different Fades, for example 100% and 80%. Each strip's level is its Fade × the equal-power gain. The stored `fade` values are the same before, during and after the sweep. A strip on neither side doesn't change. Two full-canvas strips on top of each other: at each end the program shows only that side, whichever is on top (`m6-stacked.txt`, D44). |
| T35 | Thumbnail cost: 8 strips with thumbnails at 15 fps | The dock adds ≤ 5 % GPU and no MilkDOBS repeats compared with the dock closed. |
| T36 | Keyboard-only run and a screen reader pass (Narrator) | Every action reachable. Tally and state announced in text. |
| T37 | Master reach: a master Next, HOLD and BLACKOUT with 4 strips, 2 of them on Program, at each reach setting | "All" reaches 4 and "On air" reaches 2. Hotkey, websocket and OSC `master` commands reach the same strips as the dock. PANIC reaches 4 either way. |
| T38 | Toggle on a mixed set: 1 of 4 strips on HOLD, press Hold all twice; repeat for Shuffle and Blackout | First press: 4 of 4 on. Second press: 0 of 4. No strip ever swaps. |

## Control surface

| ID | Exercise | Pass condition |
|---|---|---|
| T40 | Parity: the same scripted sequence through the bus, hotkeys, websocket and OSC | Identical event streams apart from `origin`. |
| T41 | Websocket contract: every request, invalid targets, unknown verbs, oversized payloads, obs-websocket absent | Documented replies. No crash. Logged once if absent. |
| T42 | OSC: localhost only by default; malformed packets; a flood of 10,000 messages per second | No crash. Rate-limited. The render path is unaffected (repeats stay 0). |

## Persistence

| ID | Exercise | Pass condition |
|---|---|---|
| T50 | Save, close and re-open a collection with 3 configured sources mid-performance | Same LIVE preset, cue, mode, look, fade and audio input. |
| T51 | Duplicate versus reference | A duplicate is independent; a reference shares decks and settings. |
| T52 | Migration: a collection written by every earlier settings_version (fixtures kept in `tests/fixtures/collections/`) | Loads with the documented upgrades. Never crashes or loses settings silently. |
| T53 | **Dropped (D39), not required.** Importing MilkDAWp2 ratings and tags from a copy of its store | The counts match. The original store is never written. |

## Faults

| ID | Exercise | Pass condition |
|---|---|---|
| T60 | projectM DLL missing | Status NoProjectM with the path. OBS keeps working. |
| T61 | A stock projectM (patch symbol missing) | Status NoProjectM ("needs MilkDOBS projectM build"). |
| T62 | GL context creation made to fail (test hook) | Status GLUnavailable, with retries backing off. No crash. |
| T63 | A preset that throws or fails to compile (fixtures from MilkDAWp2 tests), in CUE | The cue goes to FAILED with the reason. LIVE is unaffected. Auto skips it, and it is marked in metadata. |
| T64 | The audio source is deleted mid-callback, 1,000 times in a loop (scripted through websocket) | No use-after-free (instrumented build). |
| T65 | The source is destroyed while CUE is PREPARING, 200 times; OBS exits mid-blend | Clean join with no deadlock; every thread gone. Leak check passes. |
| T66 | GPU device lost or reset (Windows TDR, simulated with `dxcap -forcetdr` where available) | The source recovers or shows status. OBS doesn't crash because of MilkDOBS. |

## Install and soak

| ID | Exercise | Pass condition |
|---|---|---|
| T70 | Install and uninstall inventory (filesystem and registry diff) | Only the plugin folder, its config folder, its uninstaller entry and, if ticked, the presets in the chosen folder. No services, drivers or network. Run three ways: with the presets (installed twice, with a preset of the user's own among them, which has to survive), without them, and in another folder; a folder with too long a path is refused. Run by release.yml job `install` (`tools/package/Test-Install.ps1`) on a clean runner with OBS 33.0.3 installed; changes Windows makes to its own files are listed for review, and OBS's own folders are excused. |
| T71 | `dumpbin /dependents` on staged DLLs; load the module in OBS alongside another plugin that ships its own zlib/libpng | Imports are system DLLs or our own DLLs only. No conflicts. **Partial:** the import check and "module loaded" run in CI; loading beside such a plugin has not been run. |
| T72 | Flatpak extension inside the OBS Flatpak (X11 and Wayland) | Loads and renders. Path L or R reported correctly. |
| T80 | **Soak:** 2 hours, 3 sources in auto Hybrid on music, dock open, recording to disk | Repeats 0. Memory, GPU memory and handles flat (≤ 2 % drift after the first 10 minutes). No errors in the log. |
