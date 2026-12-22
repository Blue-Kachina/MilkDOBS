# 06 · VJ controller dock

[Start](../README.md) / [Control surface](07-control-api.md) / [OBS contract](05-obs-source.md) / [Timing](08-audio-timing.md)

## Purpose

When several MilkDOBS sources are live in one OBS session, the person running visuals needs one place to:
- see all of them;
- prepare what comes next on each;
- fire changes in time with the music, alone or together;
- recover quickly when something looks wrong.

The dock is a **performance controller**, modelled on a video mixer and a VJ app, and not a settings panel. Setup lives in the properties dialog; everything you might touch mid-show lives here.

## Design principles

1. **Prepare, then commit.** Every visible change is two steps: *cue* (free and invisible, and compiles on the CUE deck) and *take* (visible, quantised). The only one-step actions are Next, Random and Back, which are a cue and a take combined, and they still wait for READY.
2. **The clock is the conductor.** Takes land on beats or bars. Several strips armed together fire on the same downbeat.
3. **Show the truth, never guess.**
   - Tally comes from OBS (`obs_source_active`, `obs_source_showing`).
   - READY comes from the deck.
   - Meters come from the AudioTap.
   - A strip whose source is broken says so in words.
4. **Safe under pressure.**
   - Big targets for TAKE, CUT, HOLD and BLACKOUT.
   - Nothing destructive: no delete and no reset in the performance view.
   - Back is always one press away.
   - Panic gets everything to a known state.
5. **It scales from 1 to 16 sources.** Full strips for a few sources, compact strips for many, and filtering by what's on Program.
6. **The dock owns no state.** It reads source snapshots and sends ControlBus commands. Hotkeys, websocket and OSC can do everything the dock can. Closing the dock changes nothing.

## Layout

There are two docks so users can arrange them: **MilkDOBS Controller** and **MilkDOBS Library**.

The controller is a **side rack** (decision D23): the master section on top, then one row per instance. It opens about 400 px wide, docked at the side. "Strip" and "row" mean the same thing in these documents: one MilkDOBS source.

```text
┌ MilkDOBS Controller ─────────────────────────┐
│ Master      ▯▮▯▯  124   [Tap] [½] [×2]       │
│ [ ◀ ] [  ▶ Next all  ] [ Take all ] [ 🎲 ]   │
│ [⤨ Shuffle 1/4] [Hold 1/4] [Blackout 0/4]    │
│ [Now|Beat|Bar|4 bars]   [All 4 | On air 2]   │
│ A ◄━━━━━━━━━━━●━━━━━━━━━━━► B                │
├──────────────────────────────────────────────┤
│ ┌──────┐ 1 Background                [PGM]   │
│ │ LIVE │ Fractal Sea                         │
│ └──────┘▮Up next: Grid Pulse, ready          │
│ [◀] [ ▶ ] [⤨] [Hold] [B/O] [More]            │
│ ┌────────────┐ [  Take  ] [Cut]              │  ◄ "More" opens
│ │ cue        │ [⟲] [🎲] [♥]                  │    one row at
│ └────────────┘ [A ▾] [Preview]               │    a time
│   Fade ━━━━━━━━━━━━━━━━━━━━━━━●  100%        │
│   M1◔  M2◑  M3◕  M4○  …  M8○                 │
│   Music [ASIO] · Hybrid, every 30 s [Settings]│ ◄ rating, audio, auto,
│                                              │    link and follow
├──────────────────────────────────────────────┤
│ ┌──────┐ 2 Overlay                   [PGM]   │
│ │ LIVE │ Ember Lotus                         │
│ └──────┘▯Up next: Red Shift, on next bar     │
│ [◀] [ ▶ ] [⤨] [Hold] [B/O] [More]            │
├──────────────────────────────────────────────┤
│ …rows scroll; master and PANIC stay put      │
├──────────────────────────────────────────────┤
│ Next sent to 4 instances            [PANIC]  │
└──────────────────────────────────────────────┘

┌ MilkDOBS Library ──────────────────────────────────────────────────────────────────┐
│ [search…………]  [All|Favourites|Rated|Recent|Originals]  Tags: [ambient ×][+]       │
│ Cue to: (•) selected strips  ( ) strip under cursor     Sort: [rating ▾]             │
│ ♥ ★★★★ Fractal Sea      ambient, slow        312 ms   ⟶ drag onto a strip to cue   │
│ ♡ ★★★  Grid Pulse       techno, strobe       88 ms                                   │
│ ...                                                       (last prepare time shown)  │
│ [Favourite] [★][★][★][★][☆]  [ambient, slow……………………]     ← the chosen preset       │
└──────────────────────────────────────────────────────────────────────────────────────┘
```

The bar beside each thumbnail is the audio meter. The other glyphs stand for icons. Icon-only buttons have a tooltip and an accessible name. With one row open, four sources fit in a dock 400 × 1060 px; rating, audio, auto, link and follow are a second step ("Settings"), which stays open when another row is opened. The footer shows the last action for 6 s, then how many sources the master reaches. A source that is blacked out has the badge "Blackout".

**Every control in the rack, and the command it sends.** A control with no command here must not be built ([07](07-control-api.md)).

| Control | Command |
|---|---|
| Master Prev, Next all, Random | `cue_prev`, `cue_next` or `cue_random`, then `take`; target `master` |
| Take all | `take_all`; target `master` |
| Master Shuffle, Hold, Blackout | `shuffle`, `hold` or `blackout` with `toggle`; target `master` |
| Tap, ½, ×2 | `tap`; `tempo_scale` 0.5 or 2; target `leader` |
| Now, Beat, Bar, 4 bars | `set quantize`; target `master` (see "Quantize all" below) |
| All, On air | `master_reach` |
| A/B crossfader | `crossfade` |
| PANIC | `panic`; target `all` |
| Row Prev, Next, Random | `cue_prev`, `cue_next` or `cue_random`, then `take` |
| Row Shuffle, Hold, Blackout | `shuffle`, `hold` or `blackout` with `toggle` |
| Back, Take, Cut | `back`, `take`, `cut` |
| A / B / none | `group` |
| Fade, M1–M8 | `set fade`, `set macro_1` … `set macro_8` |
| Ignore master (under More, Settings; see "The master section") | `ignore_master` |
| Heart (under More, beside the cue picture) | `favourite` on or off, for the LIVE preset |
| Library: a row's heart, or the Favourite button for the chosen row | `favourite` on or off, with the preset; no strip needed |
| Library: stars for the chosen row (the number it already has clears them) | `rate` with the preset |
| Library: tag box for the chosen row (Enter or leaving it stores, Esc undoes) | `tag` with the preset: one that removes and one that adds, as needed |
| More | None. It only opens the row. |

**Placed on 21 Dec 2026:** the clock-leader picker starts the master's first line, where the mockup says "Master"; macros M5–M8 share one line with M1–M4 in the open row.

**Still to be placed in the rack.** These are in this chapter but not in the chosen mockup: the view filter, link and Follow controls, the audio-input menu and beat LED, the auto-mode control, rating stars, and longer quantize values (2 bars, 8 bars, drop).

## What a strip contains

| Element | Behaviour | Source of truth |
|---|---|---|
| Number, name, group badge `[A]`/`[B]`, link chain | Number = the strip's position (stable, set by the user). Name = the OBS source name, renamed live. | ControlBus registry plus the OBS rename signal |
| Tally | Red **PGM** if `obs_source_active`. Green **PVW** if `obs_source_showing` but not active (Studio mode preview, projector). Grey **off** otherwise. Shown with colour **and** text. | OBS |
| LIVE thumbnail | The source's real output, drawn by an `obs_display` in a Qt widget with `obs_source_video_render`. GPU only, no readback. Thumbnail rate is capped (default 15 fps; the user can set 5–30). | OBS |
| Preset name and rating | Click the stars to rate, and the heart to make the LIVE preset a favourite (♥ after the name). Hover for the path, tags and last prepare time. | Source snapshot, metadata store |
| CUE state and thumbnail | The state is always shown as text in the row. The thumbnail shows only in the open row, so at most one cue preview renders at a time. It is black until the cue is ready. States: EMPTY, PREPARING (spinner and elapsed time), READY (✓), FAILED (✗ with the reason on hover). It is drawn from a hidden private source type `milkdobs_cue_preview` (`OBS_SOURCE_CAP_DISABLED`, so it is never listed in Add Source) that shows that deck's preview frames. The *Cue preview* button beside it turns it off for that strip, to save GPU; the choice is saved with the scene collection (`cue_preview_off` in `milkdobs_dock_v1`). | Deck state through the snapshot |
| Cue label | "ARMED · bar" (waiting for a boundary), "ARMED · waiting for ready", "Up next (auto)" (the Director's pick, which you can override), or "slow preset" after slips. | Snapshot |
| Audio line | Audio input name, a peak meter, and a beat LED that flashes on detected onsets. Click to change the input through a menu. | AudioTap level, Director |
| Mode | Auto: Timed / Beat / Hybrid / Energy with the interval; Manual; **HOLD** (an override that pauses auto). | Settings |
| Transport buttons | ◀ Prev, ▶ Next, 🎲 Random: each cues and arms at the strip's quantize setting. ⟲ Back swaps instantly to the parked previous preset. Prev and Next are always visible; Random and Back are under "More". | ControlBus |
| Shuffle | A toggle for how Next and auto pick a preset. Lit when `selection` is `shuffle` or `weighted`. On sets `shuffle`; off sets `sequential`. `weighted` is chosen in the properties dialog. | Settings (`selection`) |
| TAKE / CUT | TAKE arms the cue for the next quantize boundary; pressing again while armed fires it now, so the button then reads "Take now" in amber. CUT fires immediately once READY, with no blend. Both are disabled while the cue is EMPTY. | ControlBus |
| HOLD, B/O | HOLD freezes auto-advance and keeps LIVE. B/O fades this strip to black or transparent over the blend time; it is a toggle that stays lit. | ControlBus |
| Macros M1–M8 | Knobs. Double-click resets to the preset's default. Labels come from the `.milkdawp` macro names. | Settings and preset metadata |
| Fade | The vertical or horizontal fader for this strip. It multiplies alpha by default (lower layers show through) or RGB (fade to black), set per source. | Settings |

## The master section

- **Clock.** Shows BPM, the bar and beat position, and who leads: a strip's tempo tracker, tap tempo, or (later) Ableton Link.
  - Pick the leader from a dropdown; TAP sets the leader's tempo directly; ½ and ×2 fix tempo octave errors.
  - Strips with `follow_leader` quantise to the leader's grid instead of their own ([08](08-audio-timing.md)).
- **Quantize all.** Sets the quantize value of every strip the master reaches. A value is lit when all of them have it.
- **TAKE ALL.** Fires every *armed or READY* cue on the **same** leader boundary. Strips that aren't READY by then slip together to the following boundary, unless "fire ready ones" is ticked.
- **Prev, Next all, Random.** The one-step transport for every strip the master reaches. Manual changes still work on a strip that is on HOLD, because HOLD only pauses auto.
- **Reach: All or On air.** "All" is every strip. "On air" is only strips with the PGM tally. The buttons show how many strips each one reaches. The setting lives in the Runtime, so a hotkey or a remote sees the same reach as the dock.
- **Ignore master (D37).** A switch on one strip, off by default, under More, Settings; the row then shows the badge ⊘M. While it is on, master commands skip that strip and its own buttons still work. Use it for something like a sponsor overlay that must not change or black out with the rest. PANIC ignores the switch and always reaches everything. It is unrelated to *Follow* (copying another strip's presets) and to `follow_leader` (sharing a clock).
- **SHUFFLE / HOLD / BLACKOUT ALL.** Toggles across the strips the master reaches. Each shows how many are on ("Hold 1/4"); while only some are, the button has an outline in its lit colour. **If any strip is off, pressing turns them all on; only when all are on does it turn them all off.** A press never swaps a mixed set. BLACKOUT ALL fades over the leader's blend time and stays lit until it is released.
- **PANIC.** Cancels all cues and arms, sets HOLD on every strip, and cancels any blackout fade *in progress*. It doesn't change what's live. It is the "stop everything moving" button.
- **A/B crossfader.** Strips are tagged A, B or none. The crossfader **multiplies** each strip's Fade by a gain and never changes the Fade itself (D27): `cos(x·π/2)` for side A, `sin(x·π/2)` for side B (equal power), and 1 for a strip on neither side. A strip with Fade at 80% therefore peaks at 80%, and its Fade slider doesn't move during a crossfade. At the centre both sides are at about 71% of their Fade. Blackout applies on top. The position and the sides persist.
- **View filter.** All strips; strips in the Program scene; strips in the Program or Preview scene; showing only. "Program first" sorting is an option.

## Selection, linking and groups

- **Selection.** Click a strip header to select it. Ctrl-click toggles, Shift-click selects a range. The selection is highlighted.
  - The library's double-click / Enter cues into **the selected strips**.
  - Dock keyboard shortcuts act on the selection.
- **Link** (the chain icon). Linked strips act as one for transport: Next, TAKE, CUT, HOLD and B/O all apply to every member, and takes share one boundary.
  - A strip belongs to at most one link.
  - A command to one strip reaches its whole link from every front end, hotkeys and remotes included (D34). To change one linked strip alone, unlink it first. Cueing a named preset, Shuffle and settings stay on the one strip.
  - Link 1 to Link 4 each have a colour.
- **Follow.** A strip can *follow* another, which copies its preset choices: same preset, its own audio, offset by 0 or more bars. Use it for matching visuals on two outputs driven by different audio.
- **Groups A and B** belong to the crossfader only, separate from links.

## Keyboard (only while the dock has focus)

| Key | Action |
|---|---|
| 1–9 | Select strip N (Ctrl+N adds it to the selection) |
| Space | TAKE the selection (arm; pressing again fires now) |
| Shift+Space | CUT the selection |
| ← / → | Prev / Next on the selection |
| Backspace | Back |
| R | Random |
| H | HOLD toggle |
| B | Blackout toggle (Shift+B blacks out all) |
| Enter | TAKE ALL |
| Esc | Cancel the selection's cues and arms (PANIC is Shift+Esc, D36) |
| / | Focus the library search |

The same actions are available as global OBS frontend hotkeys (`milkdobs.global.take_all`, `….hold_all`, `….blackout_all`, `….panic`, `….strip<N>.take` and so on). Those work when OBS isn't focused, through OBS's own hotkey system.

## Scale behaviour

**The controller opens narrow** (about 400 px, docked at the side) the first time it is shown. After that OBS restores whatever size and place the user gave it.

| Visible strips | Layout |
|---|---|
| 1–8 | Full rows with a LIVE thumbnail. One row at a time can be open. |
| 9+ | Minimal rows: number, tally, preset name and the transport buttons, with no thumbnail unless the row is open. |

- The master section and PANIC stay in place while the rows scroll.
- **Wider docks keep the same rack.** Rows flow into as many columns as fit, each at least 380 px wide, with the master section across the top. There is no separate mixer-strip layout (D23).

The thumbnail frame rate drops automatically when more than 4 thumbnails are visible. GPU cost has to stay within T35's budget.

## Edge cases the dock must handle

- **One source used in several scenes (references).** One strip per *source*, not per scene item. The tally reflects all of its uses.
- **Duplicated sources.** A new UUID means a new strip.
- **Renames.** The strip keeps its position, because it is keyed by UUID.
- **Deleting a source.** The strip goes away. Its position number is freed after a short "removed" ghost (3 s, with an undo hint pointing to OBS's own undo).
- **Changing the scene collection.** All strips are rebuilt from the new collection. Dock preferences such as positions, links and A/B are stored **per scene collection** in the module config, keyed by source UUID.
- **A source that fails.** The strip turns amber with the status text. TAKE is disabled and the other strips are unaffected.
- **Studio mode off.** No PVW tally. Strips show only PGM or off.
- **Headless OBS or no frontend API.** The docks aren't created. Everything else works through hotkeys and websocket.

## Implementation notes

- **Qt widgets**, built with the plugin template's `ENABLE_QT` and `ENABLE_FRONTEND_API` [O12]. Add with `obs_frontend_add_dock_by_id`. Use no QML (it adds deployment and Flatpak risk).
- **The UI updates on a 30 Hz QTimer** that reads every strip's `SeqlockSnapshot`. Events such as beats, takes and failures come through a lock-free queue and are drained by the same timer. **The UI never blocks on a source.**
- **Thumbnails:**
  - `obs_display_create` per visible thumbnail, rendered on OBS's graphics thread;
  - the widget only hosts the native window;
  - destroyed when scrolled out of view or when the dock is hidden.
- **Changes in the dock** become ControlBus commands, which are applied on the source's worker. The dock never writes `obs_data` directly, except through `obs_source_update` for persistent settings such as fade and macros, so OBS undo and persistence stay consistent.
- **Accessibility.**
  - Every control has an accessible name and is reachable with the keyboard.
  - Tally and state use text as well as colour.
  - Minimum hit target 28 px **as drawn**: a theme's margins do not count, and nothing shrinks when the rows overflow. Row transport, Take, Cut, Hold, Blackout and PANIC are 36 px; the master's Prev, Next all, Take all and Random are 48 px.
  - Respects OBS's theme palette: use the theme's palette roles, never hard-coded colours, except these:
    - tally red and green, and the orange of a source that failed;
    - state colours (D40): amber `#f2b544` for Hold and an armed take, white `#f2f3f6` for Blackout, both with dark text `#15161b`; dark red `#7d1f27` for PANIC; green `#8fd6a6` (`#2e7d32` on a light theme) for "Up next: ..., ready"; green `#5fc98a` for the audio meter; amber also for the beat lamps.
  - Rows, the open row and grouped choices are surfaces mixed from the theme's own palette. Icons are drawn in its text colour.
