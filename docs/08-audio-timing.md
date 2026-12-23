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

## Silence and missing audio

- Silence, or no tap, means the Director goes "idle":
  - auto mode switches to a slow timed fallback (configurable; default every 30 s, or never);
  - the beat LED stops;
  - the presets keep animating on time.
- A steady tone is not silence. The tracker reports a weak beat for one (997 Hz: 118-125 BPM after about 10 s, seen in T10 on 21 Dec 2026). MilkDAWp2's analysis is unchanged, so it may do the same; not checked.
- When the audio source is deleted, the status becomes AudioSourceMissing, and the visuals continue with silence.

**`audio_skipped_frames`** counts audio that a deck lost while it was rendering every tick. A parked or hidden deck reads no audio on purpose and is not counted.
