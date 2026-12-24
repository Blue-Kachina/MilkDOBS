# 07 · Control surface: ControlBus, hotkeys, websocket and OSC

[Start](../README.md) / [Dock](06-vj-dock.md) / [OBS contract](05-obs-source.md)

## ControlBus

- The ControlBus lives in `milkdobs_core` and has no OBS types, so it can be tested in Catch2.
- **Every** user action, from any front end, is a `Command`.
- Every observable change is an `Event`, or appears in a `Snapshot`.

```text
Command { target: Target, verb: Verb, args: small fixed variant, origin: Dock|Hotkey|Websocket|Osc|Auto, seq: u64 }
Target  = Strip(uuid) | Strips([uuid…]) | Link(n) | All | Master | Leader
```

**Targets resolve at submit time,** to a list of source UUIDs. A link or selection then gets one shared boundary token, so every member fires together.

**A strip or a selection brings its links along** (D34) for `cue_next`, `cue_prev`, `cue_random`, `take`, `cut`, `back`, `cancel`, `hold` and `blackout`, whichever front end sends the command; `targets` in the reply lists every strip reached. Origin `auto` never does.

**`Master` and `All` differ.** `All` is always every strip. `Master` is what the dock's master section uses: the strips within the current `master_reach` and `master_side`, minus any strip with `ignore_master` on (D37).

**A `toggle` sent to several strips is resolved once, by the bus.** If every target is on, it becomes *off*; otherwise it becomes *on*. The strips receive that explicit value, so a mixed set never swaps. This applies to `hold`, `blackout`, `shuffle`, `ignore_master` and `favourite`.

### Verbs

| Verb | Arguments | Effect |
|---|---|---|
| `cue` | preset ID (bundle-relative ID or absolute path) | Load into CUE; replaces any earlier cue |
| `cue_next`, `cue_prev`, `cue_random` | optional tag | The Director picks; loads into CUE. Next and Random pick within the source's filters; a tag given here replaces them for this one pick. |
| `take` | quantize (optional, defaults to the source setting), style, blend | Arm for the boundary, or fire now if already armed |
| `cut` | — | Take now with no blend (when READY) |
| `back` | — | Instant swap with the parked previous preset |
| `cancel` | — | Clear the arm or cue |
| `hold` | on / off / toggle | Pause or resume auto |
| `blackout` | on / off / toggle, mode (alpha or black) | Fade out or in over the blend time |
| `set` | key, value (macro_1…8, fade, look_*, auto_mode, quantize, interval, blend, …) | Update a setting through `obs_source_update` on the UI thread |
| `rate` | 0–5, preset (optional) | Rate the LIVE preset, or the one named (as `favourite` does) |
| `tag` | add or remove, tag, preset (optional) | Tag the LIVE preset, or the one named |
| `tap` | — | Tap tempo for the target's clock (or the leader's) |
| `set_leader` | strip UUID / tap / link | Choose the clock leader |
| `panic` | — | See [06](06-vj-dock.md) |
| `take_all` | — | Take every armed or READY cue on the leader boundary |
| `shuffle` | on / off / toggle | On sets `selection` to `shuffle`; off sets `sequential`. `weighted` counts as on. |
| `master_reach` | `all` or `program` | Choose which strips `Master` reaches, and which rows the dock shows. No strip target. Kept in the Runtime, stored per scene collection. |
| `master_side` | `any`, `a` or `b` | Narrow `Master` (and the rows the dock shows) to the strips on one side of the crossfader and those without a side (D54). No strip target. Kept and stored like `master_reach`; both apply together. |
| `crossfade` | 0–1 | Move the A/B crossfader: 0 is all A, 1 is all B. No strip target. Equal-power gain that multiplies each strip's `fade` and never writes it ([06](06-vj-dock.md), D27). |
| `group` | `a`, `b` or `none` | Assign the strip to a side of the crossfader |
| `tempo_scale` | 0.5 or 2 | Halve or double the leader's tempo, to fix an octave error. Target `Leader`. |
| `ignore_master` | on / off / toggle | Skip this strip (D37) when the target is `Master`. `panic` reaches it anyway. |
| `favourite` | on / off / toggle, preset (optional) | Keep the preset in the library's Favourites. Without a preset: each target's LIVE preset. With one (a path or a file name): that preset, once, and no target is needed. |

**State of the code (22 Dec 2026, overnight).** In the bus, with tests: every verb above, the `Master` target, the toggle rule, the hotkeys marked "new" below, OSC input and feedback, the websocket vendor API, and the master snapshot (bar and beat-in-bar count from 0 there, the beat in replies from 1). The crossfader changes the picture (D27). T40 to T42 pass in the portable OBS 33.0.3. The verbs `link` (0-4, 0 = none) and `follow` (strip uuid or `none`, 0-64 bars) are in the bus and remote front ends (D34); both are saved with the scene collection, and a follower copies presets through `FollowDriver`. `ListPresets` gives the stored rating and tags (not the folder tags of D43) and the last prepare time since OBS started (D45); its ids keep the platform's path separators. Not in the code yet: `set_leader` to a link.

**Remote replies (proposed until shipped).**
- A reply has `result`: `accepted`, `queued` or `rejected`, and on rejection `reason`: `invalid_json`, `too_large` (over 8192 bytes), `invalid_args`, `invalid_target`, `unknown_verb`, `unknown_strip`, `unknown_link`, `no_targets`, `no_leader`, `no_clock`, `internal_error`.
- obs_data keeps only arrays of objects, so lists are sent as `[{"uuid":..}]`, `[{"tag":..}]` or `"a,b"`.
- Argument names: `preset`; `tag`; `quantize`, `style`; `state`, `mode`; `state`, `preset` (favourite); `key`, `value`; `rating`, `preset`; `op` + `tag`, `preset`; `leader`; `reach`; `side`; `group`; `value` (crossfade); `factor`; `subscribe_beats {enabled}`.
- `GetStrips {strips}`, `GetStrip {strip}`, `ListPresets {total, offset, presets}`; `GetClock` and `GetMaster` give `leader`, `valid`, `bpm`, `beat`, `bar`, `beats_per_bar`.
- OSC: a preset follows the other arguments of `rate`, `tag` and `favourite`, as a string. A number there is ignored.
- `seq` is remembered per origin, and all websocket clients share one origin.
- OSC feedback: `controller.json` keys `osc_feedback`, `osc_feedback_port` (default 9011); 127.0.0.1 only.

Until there is a settings dialog, OSC is turned on by a file: `plugin_config/milkdobs/controller.json` with `{"osc_enabled": true, "osc_port": 9010}`. It listens on 127.0.0.1 only.

These are M5 tasks ([10](10-delivery.md)). Verb names are persisted contracts from the day they ship.

### Events

- `preset_changed` (strip, preset, origin)
- `cue_state` (strip, state, elapsed_ms, reason)
- `take_armed` and `take_fired` (strip, boundary, error_frames)
- `beat` (strip or leader, beat, bar, bpm); rate-limited for websocket clients that subscribe
- `drop` (strip)
- `status` (strip, status, text)
- `strip_added` and `strip_removed`
- `leader_changed`
- `master_changed` (reach, side, crossfade position), new

### Snapshot (one for each strip, a seqlock)

Contains:
- name, uuid and position;
- tally;
- status;
- LIVE preset with its rating and whether it is a favourite;
- cue preset, its state and the arm;
- the filters (`filter`: text, show, tag), how many presets match, and how many there are;
- mode, hold and blackout;
- selection (for the Shuffle button), crossfader group and `ignore_master` (D37), new;
- bpm, beat phase and bar;
- audio level;
- fade (the strip's own setting, without the crossfader's gain);
- macros 1–8 of the LIVE preset: name, value and default;
- repeats and last load time.

**Master snapshot (one per Runtime, new):** `master_reach`, `master_side`, the crossfader position, the number of strips each reach covers, and the clock leader's BPM, beat and bar.

**Command semantics:**
- Commands are idempotent where it makes sense.
- Each command returns a result: `accepted`, `rejected(reason)`, or `queued(boundary)`.
- Over websocket, the result is the reply to the request.

## Hotkeys

Hotkeys for each source are listed in [05](05-obs-source.md). The dock module registers frontend hotkeys with `obs_hotkey_register_frontend`:
- `milkdobs.global.take_all`
- `milkdobs.global.hold_all`
- `milkdobs.global.blackout_all`
- `milkdobs.global.panic`
- `milkdobs.global.tap`
- new: `milkdobs.global.next_all`, `.prev_all`, `.random_all`, `.shuffle_all`
- for each strip position 1–8: `milkdobs.strip<N>.next`, `.take`, `.cut`, `.hold`, `.blackout`
- new, for each strip position: `milkdobs.strip<N>.prev`, `.shuffle`

**Global hotkeys do what the matching master button does:** they target `Master`, so they respect its reach. `panic` targets `All`, and `tap` targets the leader.

**Hotkeys bound to a strip position** follow the strip's position, not its UUID. That way a Stream Deck page stays meaningful after sources are swapped.

## obs-websocket vendor API

- Register vendor `milkdobs` in `obs_module_post_load`, using the header-only `obs-websocket-api.h` copied into `third_party/` with its licence [O9].
- If obs-websocket isn't present, log it once and continue.

| Request type | Request data | Response data |
|---|---|---|
| `GetStrips` | — | `[snapshot]` |
| `GetStrip` | `uuid` or `position` | snapshot |
| `Command` | `target` (`uuid`, `uuids`, `position`, `link`, `all`, `master`, `leader`) plus `verb` plus `args` | `result`, `boundary` |
| `ListPresets` | `query`, `tags`, `sort`, `limit`, `offset` | `[ {id, name, rating, tags, lastPrepareMs} ]` |
| `GetClock` | — | `bpm`, `beat`, `bar`, `leader` |
| `GetMaster` (new) | — | the master snapshot |

- **Events** are emitted with `obs_websocket_vendor_emit_event`: `PresetChanged`, `CueState`, `TakeFired`, `Status`, `Beat`, `Drop`, `StripAdded`, `StripRemoved`, `MasterChanged` (new).
- Every event carries `seq`, the order in which the plugin published it. Clients that care about order must sort by it: obs-websocket sends each event from a thread pool, so events emitted together (`TakeFired`, `PresetChanged`, `CueState`) can arrive swapped.
- `Beat` is opt-in, through `Command{verb: "subscribe_beats"}` for each client. The vendor API can't tell which client is which, so the beat stream is global, rate-limited to beats only, and off by default.

Example (obs-websocket v5 `CallVendorRequest`):

```json
{ "vendorName": "milkdobs", "requestType": "Command",
  "requestData": { "target": { "position": 2 }, "verb": "cue", "args": { "preset": "Cream of the CrOBS/Geometric/Wire Circles/Geiss - Many Colors 1.milkdobs" } } }
```

Typical clients:
- Stream Deck (the obs-websocket plugin's "raw request");
- Touch Portal;
- chat bots (`!preset <name>` → `ListPresets` + `cue` + `take`, rate-limited by the bot);
- Advanced Scene Switcher (macro on the `Drop` event → switch scene).

## OSC (optional, off by default)

- A UDP listener on 127.0.0.1 (the port is configurable, default 9010). Binding to other interfaces is a deliberate opt-in with a warning.
- Address space:
  - `/milkdobs/<position>/<verb>` with arguments in the order of the table above;
  - `/milkdobs/all/take`;
  - `/milkdobs/master/<verb>` (new);
  - `/milkdobs/leader/tap`.
- Outgoing feedback (also optional):
  - `/milkdobs/<position>/beat`
  - `/milkdobs/<position>/preset s`
  - `/milkdobs/<position>/cue_state s`
- Addresses follow MilkDAWp2's `OscRemote` wherever the meaning is the same, so existing TouchOSC layouts mostly carry over.

## Parity rule

Test T40 replays a scripted command sequence through each front end:
- a direct bus call;
- a hotkey callback;
- a websocket request (through a real obs-websocket client against a portable OBS);
- an OSC message.

It then compares the event streams. They must be identical apart from `origin`, in `seq` order (the order of arrival over websocket is not the plugin's).
