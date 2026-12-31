# 08 · Audio taps, clocks and A/V offset

[Start](../README.md) / [Smooth playback](04-smooth-playback.md) / [OBS contract](05-obs-source.md) / [References O4–O5, O11](13-evidence.md)

## The AudioTap

**Attaching to a source.**
- Attach with `obs_source_add_audio_capture_callback(src, cb, tap)` [O4].
- The callback gets the source's audio **after its filters and before its volume**. Mute arrives as the `muted` flag.
- It runs on whichever thread outputs that source's audio:
  - the source's own capture thread for async inputs (WASAPI, ASIO);
  - the libobs audio thread for mixing sources.
- It is never OBS's graphics thread.
- If a filter drops a buffer, the callback doesn't fire for it.

**Attaching to a mix track.**
- `obs_add_raw_audio_callback(mix, &conv, cb, tap)` (27.2+) [O5].
- This gives the whole mix, after volume, in the format we ask for: float, stereo, 48 kHz.

**What the callback may do:**
- convert planar float to interleaved stereo in a preallocated scratch buffer: mono is duplicated, and only the first two channels of >2 are used (a stereo downmix option comes later);
- apply gain;
- store the frames and the packet's `timestamp` (ns, OBS clock) into the `AudioRing`, together with a frame index;
  - **measured 20 Dec 2026:** the callback gets the packet's *unadjusted* timestamp, before libobs's per-source `timing_adjust` (read in 31.1.1 `obs-source.c`). A media source's stamps can therefore be far from OBS video time. The tap re-bases any stamp more than 2 s from `os_gettime_ns` onto now and keeps that offset, as libobs does. In one smoke run this took `audio_late` from 3,988 to about 30, with lag p99 34 ms (D19). T15 must still confirm this, together with the sync-offset question below.
- if `muted` and not `audio_ignore_mute`, write silence with timestamps (so timing continues).

**What the callback must never do:** take a lock, allocate memory, log per packet, or call into the Director.

**The ring.** It is `core::AudioRing`, 65,536 stereo frames (about 1.36 s at 48 kHz), one writer and several readers, overwriting the oldest. It gets a **timestamp index**: a small ring of `{frameIndex, timestampNs}` per packet. Readers can then map video time to an audio frame index by interpolation, and reset the mapping when it is discontinuous.

**Sample rates.** OBS normally hands the callback audio at the output rate (48 kHz) after `process_audio`. If a tap reports another rate, the Director rebuilds its analysis chain (MilkDAWp2's behaviour), and decks resample through `core::Resample` before `projectm_pcm_add_float`.

**Detaching** follows [02 lifecycle](02-architecture.md):
- the callback is removed before the tap is freed;
- the tap holds a weak reference to its source;
- it rebinds on `source_create`, `source_rename` and collection load, by UUID first and then by name.

## Choosing the audio window for each frame

For the video frame at time V (from `video_tick`), each deck feeds projectM the PCM that ends at:

```text
audioEnd = V − visualOffset
```

projectM is given only the frames between the previous `audioEnd` and this one, as `PcmFeeder` does. Its internal buffer supplies the history.

- **If `audioEnd` is beyond the newest audio received,** we use the newest available and count `audio_late`. This happens when the source sends audio in large blocks: OBS packets are typically about 10–21 ms.
- **The cost.** Visuals then react up to one packet late. A positive `visual_offset_ms` makes things *worse*, delaying the visuals further. A negative value is clamped to what is actually available.

**Why use timestamps instead of "the newest audio".**
- OBS outputs and records audio aligned by timestamp. A frame with video time V is muxed with audio stamped about V.
- Driving the visuals from the audio *stamped* near V is what lines the picture up with what viewers hear, whatever the capture buffering or the user's per-source sync offset.
- MilkDAWp2 used "the newest audio", which suits a DAW but is less accurate in OBS.

**Still open (T15).** Whether the audio capture callback's timestamps already include the source's user sync offset [O4 note]. Measure it with a clap test before deciding whether `visual_offset_ms` should add or subtract the source's `obs_source_get_sync_offset`.

**Calibration (operator guide [12](12-operations.md)).** A built-in "flash on beat" test preset flashes white on each detected onset. Record a metronome through OBS and read the offset in a video editor. T15 automates this with a synthetic click source.

## Analysis and the Director (one per source)

- The analysis stack is MilkDAWp2's, unchanged: FFT, onset detector, tempo tracker, beat clock, section/drop detection. It reads 512-frame hops from the ring on the Director thread.
- **The Director's outputs:**
  - the beat and bar grid for this source;
  - an energy and drop signal;
  - "pick next" decisions for auto modes (Timed with jitter, Beat, Hybrid, Energy);
  - prepare deadlines;
  - take requests for boundaries.
- **The music variables** (`mdw_beat_phase`, `mdw_bar_phase`, `mdw_bpm`, `mdw_onset`) are pushed to **both** decks every frame through `projectm_set_preset_variable` (patch 0001), so a preset warming on CUE sees the same musical state as LIVE.

## Boundaries and the shared clock

**Boundaries.** A boundary is a future video time Vb, computed from a beat clock:
- `now` = the next video frame;
- `beat` = the next beat;
- `bar` = the next downbeat (4/4 assumed; a time signature setting comes later);
- `N bars` = the next downbeat whose bar index is divisible by N;
- `drop` = the next Energy-mode drop event, or never.

The downbeat is the beat of the four with the most bass-onset strength on average. The clock keeps the one it has unless another is more than 20 % stronger, because moving it moves every bar boundary.

Beat times live in audio time. They are mapped to video time with the same timestamp index plus `visual_offset_ms`, so a take **looks** as if it lands on the beat the viewer hears.

**The clock leader** (one per Runtime) can be:
- **a strip:** its beat clock is used by every strip with `follow_leader`;
- **tap tempo:** taps set the BPM and phase, and the leader keeps time on its own (re-tap to correct; D26 has the exact rules);
- **Ableton Link** (later, M9 or after): Link session tempo and phase, with the quantum set to the bar length.

**When strips follow the leader,** their boundaries are computed from the leader's grid, so TAKE ALL lands on one downbeat. A strip that doesn't follow keeps its own grid. That is useful when it listens to unrelated audio, such as a mic.

**The take-timing check (T14).** The deck trace records `fired_at_V` against the target `Vb`, and the error has to be 0 frames. This can't slip by more than a frame silently: a late READY makes it slip by a whole boundary, which is visible and logged.

## Macro drift

**D60. Built on 31 December 2026. The user tried it the same day and said it looks good; the defaults stay.**

A preset held for many bars tends to settle into a loop. Drift moves a few of its macros a little, in time with the music, so it keeps changing between takes. It must read as someone gently playing the knobs, not as jitter.

### What the user sees

| Setting | Key | Values |
|---|---|---|
| Macro drift | `macro_drift` | 0–1, default **0** (off). The largest move is a quarter of this, so 0.4 moves a macro by at most 0.1 either way. |
| Drift every | `macro_drift_every` | `beat`, `bar` (default), `4bars` |

- Each step, at most two macros get a new target. A move starts on the boundary and glides there over one beat, eased at both ends.
- `beat` is the liveliest choice and the most likely to look restless.
- The setting is per source. It is in the properties dialog under Look, and in the controller below the macro knobs.
- The knobs keep showing the values that are set. They do not move with the drift.

### Rules

1. **Drift is an offset.** It is added to the value in `macro_N` on its way to the preset. It never writes a setting, so `macro_drift` 0 gives exactly the picture without it.
2. **Only named macros move,** which are those the preset has a control on. A preset loaded without its controls (the plain retry, D49) has none. A plain `.milk` is converted while it is prepared (D49), so it drifts too.
3. **The result stays in 0–1.** A target past an end is reflected back.
4. **A knob that moves stops drifting.** When a macro's set value changes on the deck (a hand or a command), its offset returns to 0 at once and stays there until the second bar boundary after the last change. A newly loaded preset is another matter: it starts with no offset and no wait, so after a take it is usually drifting already, under the blend.
5. **No beat, no drift.** With an invalid clock the offsets glide to 0.
6. **No jumps.** Except as in rule 4, where the value itself has just changed, the offset changes by no more than a set amount each frame, also when the clock locks again, the leader changes or a parked deck resumes.
7. **A source follows its own grid,** or the leader's when `follow_leader` is on.

### Where it goes

- **Core** (`core/MacroDrift.h`, no OBS, GL or projectM): `driftShape` gives each macro's target at a beat position, from the mask of named macros, the step length and a seed; the same inputs give the same result. Targets are dealt two to a step, round the named macros in turn. `MacroDrift` adds the amount and keeps the state for rules 4 and 6. The seed comes from the source and the preset, so two sources do not move together.
- **Beat position:** from `ClockView`: `nextBarIndex × beatsPerBar + nextBeatInBar`, less the part of a beat still to run until `nextBeatNs`.
- **Deck:** the adapter's `inputs` callback runs one `MacroDrift` per deck over the macros it already reads each frame, on that deck's thread. There is no allocation, lock or log there.
- **Adapter:** the mask of named macros is published with the macro values, for each slot. The grid for rule 7 is published once a video frame.
- **Commands:** none new. The existing `set` verb carries both keys, so the dock, websocket and OSC use the same command ([07](07-control-api.md)).
- **Persistence:** older scene collections have neither key and read as off. Neither key rebuilds the decks. No change to the preset format.

### Not in the first version

- A per-control opt-out in the preset (for controls that count things and would pop). It needs a new `mdw_ctl_N_*` key, and the preset format is a contract.
- A toggle hotkey.
- Knobs that show the drifted value.
- Drift driven by energy or drops.

### Tests

- **Core** (`MacroDriftTests.cpp`): amount 0 returns the set values exactly; results stay in 0–1; same inputs, same output; unnamed macros never move; no frame-to-frame step above the limit, including across a clock that locks again; no beat glides to 0; a changed value clears that macro's offset.
- **Settings:** the two keys round-trip, and a collection without them reads as off (T52).
- **Host** (`m6-drift.txt`): a click track, a preset whose red is Macro 1, drift set from the dock to 1 and `beat`; the red holds still with drift off and moves with it on, with no repeats. T20 with drift on has not been run.
- **By eye:** done on 31 December 2026. The user's verdict was "Looks good": off by default, `bar`, and a largest move of a quarter stay. The settings, presets and music tried were not recorded.

### Open questions

- Whether `beat` is worth offering at all.
- Whether some converted controls look bad when they move. Counting controls in hand-written presets are the likely ones.

## Silence and missing audio

- Silence, or no tap, means the Director goes "idle":
  - auto mode switches to a slow timed fallback (configurable; default every 30 s, or never);
  - the beat LED stops;
  - the presets keep animating on time.
- A steady tone is not silence. The tracker reports a weak beat for one (997 Hz: 118-125 BPM after about 10 s, seen in T10 on 21 Dec 2026). MilkDAWp2's analysis is unchanged, so it may do the same; not checked.
- When the audio source is deleted, the status becomes AudioSourceMissing, and the visuals continue with silence.

**`audio_skipped_frames`** counts audio that a deck lost while it was rendering every tick. A parked or hidden deck reads no audio on purpose and is not counted.
