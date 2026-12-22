# 10 · Milestones and handoff

[Start](../README.md) / [Verification](11-verification.md) / [Progress](../records/progress.md)

**Work one milestone at a time.** Each needs:
- a change that can be reviewed;
- automated checks;
- a list of the checks that were *not* run;
- a progress entry.

**Order matters.** Smoothness is proven **before** OBS integration, and OBS integration before the dock.

```text
M0 skeleton, pins, probes
 └─ M1 core port + ControlBus + settings schema
     └─ M2 decks off-OBS: mdo-bench proves no-stall switching          ← the key risk retired here
         └─ M3 first OBS slice (Windows, readback, 1 source, 2 decks)
             ├─ M4 Director, quantized takes, compositor transitions, hotkeys
             │   └─ M5 multi-source + clock leader + ControlBus front ends (websocket, OSC)
             │       └─ M6 VJ controller + library docks
             └─ M7 Windows zero-copy + OBS-source textures (needed for R3)
                 └─ M8 Linux  └─ M9 macOS  └─ M10 qualify + package
```

## M0 · Remove build risk

**Read** [09](09-render-build.md), [13](13-evidence.md), [03](03-porting-map.md).

**Tasks:**
1. Record the MilkDAWp2 reference commit.
2. Create the tree from obs-plugintemplate. Pin the buildspec, Qt and the projectM overlay.
3. Build the unmodified template module and load it in a **portable** OBS 33.0.3. Then repeat with 33.1.0-beta1 in its own portable tree.
4. Build projectM from the copied overlay. Write `tools/mdo-probe`, which:
   - loads projectM at run time and checks every required symbol;
   - creates a root context and two shared deck contexts;
   - prints `GL_RENDERER` and the version;
   - reports whether WGL_NV_DX_interop2 exists and which adapter is used.
5. Set up CTest and the Windows CI job.
6. Decide on the licence (D10) with the user.

**Exit:**
- A clean second build resolves the same inputs.
- The template module appears in the portable OBS log.
- `mdo-probe` output is saved in progress.
- Any host that wasn't available is listed.

## M1 · Core port, ControlBus, settings

**Read** [03](03-porting-map.md), [07](07-control-api.md), [05](05-obs-source.md).

**Tasks:**
1. Port `milkdawp_core` following the porting map, and make its original Catch2 tests pass.
2. Add the `AudioRing` timestamp index.
3. Write the ControlBus: commands, target resolution, boundary tokens, events and snapshots. Use a fake clock.
4. Write `SettingsSchema`: keys, defaults, validation and migration from v0 (empty) to v1.
5. Port the Director's selection and scheduling logic with a fake clock, as pure functions where possible.

**Exit:** T01–T05 pass.

## M2 · Decks without OBS: prove that switching doesn't stall

**Read** [04](04-smooth-playback.md), [02](02-architecture.md).

**Tasks:**
1. Write `milkdobs_engine`:
   - `GlContext` with a share group;
   - the `Deck` thread and its state machine;
   - `FramePublisher` (readback with fences, no `glFinish`);
   - the texture cache on the loader thread.
2. Write `tools/mdo-bench`. It plays a WAV (from fixtures) into one source's worth of decks, paced by a fake 60 Hz "OBS" thread that consumes mailboxes exactly the way `video_render` will. It runs:
   - **baseline mode:** a single deck, loading on the render thread the way MilkDAWp2 does (to reproduce the stutter);
   - **deck mode:** the LIVE/CUE design.

   For each preset load it logs:
   - frame-delivery timestamps and repeats;
   - the time split between transpile, compile, textures and eval (timed around each projectM API call where possible; otherwise in total).
3. Run a 500-switch storm over the bundled pack in both modes and keep both traces.
4. Run T22 (compile contention) and T23 (singleton safety).

**Exit:**
- T20-bench: **deck mode has 0 repeats, and baseline mode shows the stalls**. That contrast is the evidence.
- **Waived on 21 Dec 2026 (D30):** the storm above in `mdo-bench`; the same test passes in OBS. It is not a pass.
- T22 and T23 are recorded.
- If deck mode still repeats, **stop**: record the results, measure where the time goes, and apply the [04 §8](04-smooth-playback.md) extras or the compile governor before M3.

## M3 · First OBS vertical slice (Windows, readback)

**Read** [05](05-obs-source.md), [08](08-audio-timing.md).

**Tasks:**
1. Register `milkdobs_visualizer`.
2. Build the AudioTap (source list plus `mix:N`), two decks, Path R delivery and pacing from `video_tick`.
3. Add a minimal `milkdobs_compose.effect` (crossfade only) and the status texture.
4. Add properties for audio, size, preset folder, Next/Random/Back, and take style (cut or blend).
5. Add the source hotkeys `next`, `random`, `back`, `cut`.

**Exit:**
- T10, T11 and T20 pass (one source, in portable 33.0.3), plus the lifecycle part of T60–T65.
- Save the OBS log and the Stats screenshots.

## M4 · Musical behaviour

**Tasks:**
1. Integrate the Director: all auto modes, quantized takes with boundary tokens, slip on not-READY, prepare lookahead from `PresetCompileTimeCache`.
2. Add burn continuity.
3. Port the full set of transition curves and the look effects (from `EffectsChain`) to `.effect`.
4. Add the remaining source hotkeys.
5. Add the music variables to both decks.

**Exit:** T12–T15 and T25 pass, and T20 is re-run with auto mode.

## M5 · Several sources, the clock leader, and the remote front ends

**Tasks:**
1. Make the Runtime registry and the clock leader work, including tap.
2. Add the websocket vendor API and OSC.
3. Add frontend hotkeys (global and per strip position).
4. Add the compile governor if T22 called for it.
5. Add the commands the controller rack needs, bus first, then every front end ([07](07-control-api.md), marked "new"): `shuffle`, `master_reach`, `crossfade`, `group`, `tempo_scale`, the `Master` target, the master snapshot, and the rule that a `toggle` on several strips is resolved once by the bus.

**Exit:** T21 (readback version, with its interop expectation marked pending), T38 (through the bus), T40–T42 and T50–T52.

## M6 · Controller and library docks

**Read** [06](06-vj-dock.md).

**Tasks:**
1. Build the side rack's rows: tally, live thumbnails through `obs_display`, cue preview through `milkdobs_cue_preview` in the open row, transport, macros, fader.
2. Build the master section: clock, transport for all, take all, shuffle all, hold all, blackout all, reach, panic, A/B crossfader, view filter.
3. Add selection, links, follow, the keyboard map and scale modes.
4. Build the library dock: search, tabs, tags, ratings, drag to cue.
5. ~~Add the MilkDAWp2 metadata import.~~ Dropped (D39).

**Exit:** T30–T38 pass (T53 was dropped, D39), and a recorded 20-minute manual VJ session on the trial template.

## M7 · Windows zero-copy and OBS-source textures

**Tasks:**
1. Build Path W with keyed mutexes and fallback.
2. Add OBS-source preset textures.
3. Run vendor checks on every GPU available.

**Exit:** T21 (the zero-copy budget), T24 and T35 pass. **This is the first public beta** (D38: the T21 failure does not block it, it is a known issue)**:** stable 33.0.3 qualified and 33.1 beta recorded separately.

## M8 · Linux

**Tasks:** EGL share groups; Path L, with a fallback to R; the Flatpak extension; CI packaging.

**Exit:** T10–T25 on X11 and Wayland in a real session (where available), plus T72.

## M9 · macOS, and later options

**Tasks:**
- the CGL context and Path M;
- CI build, signing and notarization, documented;
- labelled "untested on hardware" until the community reports back.

**Later options, each opt-in:**
- Ableton Link for the clock leader;
- MIDI learn in the dock, following the MIDI rule in CLAUDE.md;
- a speculative double-cue.

## M10 · Qualify and package

**Tasks:**
1. Run T70–T72 and the soak test T80 on the reference machine.
2. Do an installer dry run and an uninstall.
3. Write the support matrix from measured data only.
4. Do the release workflow dry run.
5. Write the user guide from [12](12-operations.md).

**Exit:** every applicable check has been seen passing. A missing result is listed as pending, never claimed.

## Suggested prompt for the next session

> Read CLAUDE.md and the latest progress entry. Implement the next unblocked milestone from docs/10-delivery.md, run its tests and keep the evidence. Stop at the milestone boundary with a short list of what works, what isn't verified yet, and how to reproduce each result.

## Order for debugging

**If the OBS source stutters but `mdo-bench` doesn't:**
1. Compare the source's `repeats` counter with OBS Stats.
2. Check whether `video_render` time spikes (upload) or deck frame time spikes (render).
3. Check for overlays and recorders (NVIDIA Instant Replay was the culprit once on this machine).
4. Check the OBS log for "rendering lag" around the switch.

**Change one thing at a time:** the delivery path, the governor, priorities, or the resolution.
