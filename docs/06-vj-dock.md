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

The controller is a **side rack** (decisions D23 and D41): the logo, a line of filters, one row per instance, and the transport bar at the bottom. "The header" means the logo and the filter line; "the master section" means the header and the bar. It opens about 420 px wide, in a window of its own. "Strip" and "row" mean the same thing in these documents: one MilkDOBS source.

```text
┌ MilkDOBS Controller ─────────────────────────┐
│  ~~~~~~~  m i l k d o b s  ~~~~~~~~~~~~~~~~  │  ◄ the logo, cropped
│ [A|Both|B] [● On air]      Showing 4 of 4 [⋮]│  ◄ filters; the last action
├──────────────────────────────────────────────┤
│ ┌──────┐ 1 Background                     ●  │  ◄ red: on Program
│ │ LIVE │ Fractal Sea                      ⓘ  │  ◄ about this preset
│ └──────┘▮Next: Grid Pulse · ready            │
│ [◀] [ ▶ ] [⤨] [‖] [⊘] [More]                 │
│ ┌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌┐ │  ◄ "More" opens
│ ┊       Drop a preset here to cue it       ┊ │    one row at
│ └╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌╌┘ │    a time
│   Fade ━━━━━━━━━━━━━━━●  100%  [A ▾]         │
│   Wave◔  Drift X◑  Drift Y◕  …  Echo○        │  ◄ the preset's own macros
│   Drift ━●━━━━━━━━━━━━━  0%  [Bar ▾]        │  ◄ macro drift (D60)
│   Filters ↗  312 of 9,783 presets    [Clear] │  ◄ ↗ to the library
│   [particles…]  [Favourites ▾]  [Any tag ▾]  │  ◄ what Next and auto pick
│   Music [ASIO] · Hybrid, every 30 s [Settings]│ ◄ audio, auto,
│                                              │    link and follow
├──────────────────────────────────────────────┤
│ ┌──────┐ 2 Overlay                     ▽  ●  │  ◄ a filter is on
│ │ LIVE │ Ember Lotus                      ⓘ  │
│ └──────┘▯                                    │
│ [◀] [ ▶ ] [⤨] [‖] [⊘] [More]                 │
├──────────────────────────────────────────────┤
│ …rows scroll; header and bar stay put        │
├──────────────────────────────────────────────┤
│ [♩ 124.0] [Bar ▾]     A ◄━━━━━●━━━━━━► B     │  ◄ the transport bar; the
│          [◀|▶|🎲|⇉]  [⤨|‖|⊘]                 │    tempo opens a popover
└──────────────────────────────────────────────┘

While a preset that somebody cued waits for its take, this is in the place of the drop zone (D42):

│ ┌────────────┐ [  Take  ] [Cut]              │
│ │ cue        │ [⟲] [🎲]                      │
│ └────────────┘ [Preview] [Cancel]            │

┌ MilkDOBS Library ────────────────────────────┐
│ (the logo, as in the controller)             │
├──────────────────────────────────────────────┤
│ Library    [Selected ①|Under cursor ⓪] [⋮][×]│  ◄ × only while it floats
│ Cues to: 1 Background                        │  ◄ the last action for 6 s,
│ [🔍 Search presets              9797 presets] │    then where a cue goes
│ [All presets ▾]    [Any tag ▾]          Clear│
│ Group by [None|Folder|Author|Tag|Rating] [🗀][⤓]│ ◄ folder tags; close or
├──────────────────────────────────────────────┤    open all groups
│     Name ˄                   Rating    Speed │  ◄ click to sort, again to
│ ▾ Particles                              813 │    turn it round
│   ▾ Blobby                                70 │
│     ♡ amandio c - pulse        [Live 1] ★ 3        │
│     ♥ geite' - bornless        [Next 1] ★ 4  64 ms │  ◄ drag onto a strip to cue
│   ▸ Crystal                               41 │
├──────────────────────────────────────────────┤
│ geite' - bornless                            │  ◄ the chosen preset
│ 🗀 From its folders: particles, blobby        │
│ [♥] [★★★★☆] [slow…………………]            [ Cue ] │
└──────────────────────────────────────────────┘
```

The bar beside each thumbnail is the audio meter. The other glyphs stand for icons. Icon-only buttons have a tooltip and an accessible name. With one row open, four sources fit in a dock 400 × 1060 px; audio, texture, auto with its interval, link and follow are a second step ("Settings"), which stays open when another row is opened. **The transport bar's buttons are icons only, and so are a row's, except More**; the tooltip names each one and says what it does. The header shows the last action for 6 s, then how many of the sources have a row now ("Showing 2 of 4"). The logo is cropped to a band around its word, which fills the header (D55). In a wide dock it stops growing at 460 px and stays in the middle. A source that is blacked out has the badge "Blackout".

**The library** (D43). It opens grouped by folder; "None" is one flat list. How it is grouped and which folder names are off is kept in `library-view.txt` in the module's config folder.
- **Groups.** Folder: the preset's two nearest folders, one inside the other. Author: the text before the first " - " in the name, whatever its capitals; authors with one preset are together under "Other authors", and the row then shows the title alone. Tag: a preset is under each of its tags. Rating: most stars first. The groups without a name (No author, No tags, Not rated) come last.
- **Folder tags.** Every preset has the names of its two nearest folders as tags, taken from its path each time: they are never written to a preset or to the ratings file. The folder button lists the names, to switch off those that say nothing ("presets"). The path counts from the drive, so a source that points straight at `Particles/Blobby` still gives both names.
- More than 12 groups start closed. A closed group shows the Live and Next badges of what is inside. A search opens every group until it is cleared.
- **The headings sort** (D59): Name, Rating and Speed, which is the last prepare time. A click on the one it is sorted by turns it round. Presets without a rating or a time stay last. In a grouped list they sort inside each group. Recent keeps the order of playing, so its headings are off.
- **Under cursor** is the rack row that the mouse was over last; the line under the title names it. The badges on Selected and Under cursor say how many rows a cue reaches.
- **Clear** empties the search and sets the list and the tag back to everything. Sorting and grouping are not filters and stay.

**Floating and closing** (D59). Both docks have ⋮ with "Floating window", which works while OBS's docks are locked, and an × while they float. OBS's Docks menu opens a closed dock again.

**About a preset** (the ⓘ button on every row, open or closed: a small disc on the line of the preset's name) is a popover with what is known about the LIVE preset: name, author, folders, folder tags, type, macro names, the last prepare time and the file's path, with Copy. The favourite, the stars and the user's own tags are edited there.
- **It stays with the preset it was opened for.** Every edit names that preset, so a take while it is open cannot send a rating to another one; it then says that another preset is playing.
- What is typed in the tag box is kept when the popover closes. Esc first undoes the typing, then closes it. Only the tags that were added or taken away are sent.

**Filters** (in the open row) limit what Next, Random and auto pick: words, a list (All presets, Favourites, Rated, Recent, Originals) and a tag. All three have to match.
- They work like the library's search. The count says how many presets match. A closed row shows a funnel while a filter is on; it is amber when nothing matches.
- **Filters ↗** opens the library with the same words, list and tag, in place of the library's own (D54). It copies them once: a later change in one dock does not change the other. A tag that no preset has, or several tags with commas, stays readable in the library's tag box.
- **A pick by hand is never filtered:** the library, a drop, `cue`, Back and Previous.
- When nothing matches, Next, Random and auto change nothing. The filter is not dropped behind the user's back.
- **The tag boxes** (here and in the library) shorten their list while one types: the letters may be anywhere in the tag. Enter takes the marked line, the tag as typed, or else the first one left; a click takes that line. Nothing is sent before that. Esc, or leaving the box half typed, puts the old tag back; an emptied box means any tag.
- A new filter also replaces a preset that auto had already chosen, if that one does not match. A cue somebody made stays.
- The library's loader thread does the matching. A Next right after a change waits for the answer, 500 ms at most.

**Every control in the rack, and the command it sends.** A control with no command here must not be built ([07](07-control-api.md)).

| Control | Command |
|---|---|
| Master Prev, Next all, Random | `cue_prev`, `cue_next` or `cue_random`, then `take`; target `master` |
| Take all | `take_all`; target `master` |
| Master Shuffle, Hold, Blackout | `shuffle`, `hold` or `blackout` with `toggle`; target `master` |
| Tap, ½, ×2 (in the tempo popover) | `tap`; `tempo_scale` 0.5 or 2; target `leader` |
| Quantize menu: now, beat, bar, 2, 4 or 8 bars, next drop | `set quantize`; target `master` (see "Quantize all" below) |
| On air | `master_reach` `program`, or `all` when it was on |
| A, Both, B in the header | `master_side` `a`, `any` or `b` |
| Show all (only while the filters hide every row) | `master_reach` `all` and `master_side` `any`; the view filter goes too |
| A/B crossfader | `crossfade` |
| PANIC: no button (D56); Shift+Esc in the dock, a hotkey or a remote | `panic`; target `all` |
| Row Prev, Next, Random | `cue_prev`, `cue_next` or `cue_random`, then `take` |
| Row Shuffle, Hold, Blackout | `shuffle`, `hold` or `blackout` with `toggle` |
| Back, Take, Cut | `back`, `take`, `cut` |
| A / B / none | `group` |
| Fade, M1–M8 | `set fade`, `set macro_1` … `set macro_8` |
| Ignore master (under More, Settings; see "The master section") | `ignore_master` |
| About a preset: heart, stars, tag box | `favourite`, `rate`, `tag`, each with the preset |
| Filters: words, list, tag; Clear | `set filter_text`, `set filter_show`, `set tag_filter`; Clear sets all three |
| Library: a row's heart, or the Favourite button for the chosen row | `favourite` on or off, with the preset; no strip needed |
| Library: stars for the chosen row (the number it already has clears them) | `rate` with the preset |
| Library: tag box for the chosen row (Enter or leaving it stores, Esc undoes) | `tag` with the preset: one that removes and one that adds, as needed |
| Interval beside Auto (Settings) | `set interval_bars` for Beat and Energy, `set interval_seconds` for Timed and Hybrid; Manual has none |
| Texture (Settings) | `set texture_source_uuid` |
| Drift slider and its Beat / Bar / 4 bars list | `set macro_drift`, `set macro_drift_every` |
| Library's headings, ⋮ and × | None. They change only what is seen. |
| Filters ↗ | None. It only shows the library. |
| More | None. It only opens the row. |

**Placed:** the clock-leader picker is in the tempo popover, with Tap, ½, ×2, the beat lamps and the bar position (22 Dec 2026); macros M5–M8 share one line with M1–M4 in the open row.

## What a strip contains

| Element | Behaviour | Source of truth |
|---|---|---|
| Number, name, side tag A or B, link chain | Number = the strip's position (stable, set by the user). Name = the OBS source name, renamed live. The side is a small charcoal tag in the thumbnail's corner (D56). `SourceDisplay` draws it into the picture, because no widget can lie over an `obs_display`. A row without a thumbnail has it beside the name. | ControlBus registry plus the OBS rename signal |
| Tally | A red dot if `obs_source_active` (on Program). A green one if `obs_source_showing` but not active (Studio mode preview, projector). Nothing otherwise. The words are in the tooltip and the screen-reader text; the test hook still reads PGM, PVW and Off. | OBS |
| LIVE thumbnail | The source's real output, drawn by an `obs_display` in a Qt widget with `obs_source_video_render`. GPU only, no readback. Thumbnail rate is capped (default 15 fps; the user can set 5–30). | OBS |
| Preset name and rating | The stars and the heart after the name are marks, not buttons; ⓘ beside it opens "About a preset". Hover for the path, tags and last prepare time. | Source snapshot, metadata store |
| CUE state and thumbnail | The state is always shown as text in the row. The thumbnail shows only in the open row and only while a cue made by somebody waits (D42), so at most one cue preview renders at a time. It is black until the cue is ready. States: EMPTY, PREPARING (spinner and elapsed time), READY (✓), FAILED (✗ with the reason on hover). It is drawn from a hidden private source type `milkdobs_cue_preview` (`OBS_SOURCE_CAP_DISABLED`, so it is never listed in Add Source) that shows that deck's preview frames. The *Cue preview* button beside it turns it off for that strip, to save GPU; the choice is saved with the scene collection (`cue_preview_off` in `milkdobs_dock_v1`). | Deck state through the snapshot |
| Cue label | One muted line, only for a cue that somebody made: "Next: *name* · ready", "· 1.2 s" or "· on the next bar". An automatic change shows nothing, and an empty line takes no words ("Nothing up next" is gone). Failures and slow presets are still reported. | Snapshot |
| Audio line | Audio input name, a peak meter, and a beat LED that flashes on detected onsets. Click to change the input through a menu. | AudioTap level, Director |
| Mode | Auto: Timed / Beat / Hybrid / Energy with the interval; Manual; **HOLD** (an override that pauses auto). | Settings |
| Transport buttons | ◀ Prev, ▶ Next, 🎲 Random: each cues and arms at the strip's quantize setting. ⟲ Back swaps instantly to the parked previous preset. Prev and Next are always visible; Random and Back are under "More". | ControlBus |
| Shuffle | A toggle for how Next and auto pick a preset. Lit when `selection` is `shuffle` or `weighted`. On sets `shuffle`; off sets `sequential`. `weighted` is chosen in the properties dialog. | Settings (`selection`) |
| TAKE / CUT | TAKE arms the cue for the next quantize boundary; pressing again while armed fires it now, so the button then reads "Take now" in amber. CUT fires immediately once READY, with no blend. Both are under More and only there while a cue made by somebody waits (D42); before that the place is a drop zone, which also opens the library when clicked. Cancel forgets the cue. | ControlBus |
| HOLD, B/O | HOLD freezes auto-advance and keeps LIVE. B/O fades this strip to black or transparent over the blend time; it is a toggle that stays lit. | ControlBus |
| Macros M1–M8 | Knobs that work like the ones in a DAW (D53): hold and drag up or down, 150 px for the whole range, a tenth of that with Shift. A click alone changes nothing. Ctrl+click, double-click or Delete goes back to the preset's default. **They belong to the preset** (D49): each one brings its own names and starting values, and a knob it does not use is off. A `.milk` gets its macros while it loads. | Snapshot (names, values, defaults) |
| Drift | How far the named macros move by themselves on the beat grid, and how often (D60, [08](08-audio-timing.md) "Macro drift"). Off at 0, the default. The knobs do not move with it. | Settings |
| Fade | The vertical or horizontal fader for this strip. It makes the strip transparent by default (lower layers show through) or fades it to black, set per source (`fade_mode`, D44). | Settings |

## The master section

- **Clock.** Shows BPM, the bar and beat position, and who leads: a strip's tempo tracker, tap tempo, or (later) Ableton Link.
  - The transport bar shows the tempo. Clicking it opens a popover with the rest; it closes on a click elsewhere or Esc.
  - Pick the leader from a dropdown; TAP sets the leader's tempo directly; ½ and ×2 fix tempo octave errors.
  - Strips with `follow_leader` quantise to the leader's grid instead of their own ([08](08-audio-timing.md)).
- **Quantize all.** Sets the quantize value of every strip the master reaches. The menu shows the value when all of them have it, and "Mixed" when they differ. Without a beat a take lands on the next frame. Automatic changes do not use it: they land on a bar, or at their time in Timed mode.
- **TAKE ALL.** Fires every *armed or READY* cue on the **same** leader boundary. Strips that aren't READY by then slip together to the following boundary, unless "fire ready ones" is ticked.
- **Prev, Next all, Random.** The one-step transport for every strip the master reaches. Manual changes still work on a strip that is on HOLD, because HOLD only pauses auto.
- **The filters (D54, D55): what one sees is what one controls.** Each hides rows and narrows the master in the same way, and they add up. They are above the rows because they act on them. A hidden strip is taken out of the selection, so a cue never goes to a row nobody sees. The settings live in the Runtime, so a hotkey or a remote sees the same as the dock.
  - **On air:** only strips with the PGM tally. A row comes and goes as its source does.
  - **A, Both, B,** in the order of the crossfader: the strips on that side **and those without a side**, which show on both. It does not move the crossfader.
  - Blue means that a filter is on; Both, where it rests, is grey. "Showing 1 of 3" beside them follows at once. How many strips each one would give is in its tooltip and its spoken description.
  - PANIC, and a command to `all`, ignore the filters.
- **Ignore master (D37).** A switch on one strip, off by default, under More, Settings; the row then shows the badge ⊘M. While it is on, master commands skip that strip and its own buttons still work. Use it for something like a sponsor overlay that must not change or black out with the rest. PANIC ignores the switch and always reaches everything. It is unrelated to *Follow* (copying another strip's presets) and to `follow_leader` (sharing a clock).
- **SHUFFLE / HOLD / BLACKOUT ALL.** Toggles across the strips the master reaches. The tooltip says how many are on ("On for 1 of 4"); while only some are, the button has an outline in its lit colour. **If any strip is off, pressing turns them all on; only when all are on does it turn them all off.** A press never swaps a mixed set. BLACKOUT ALL fades over the leader's blend time and stays lit until it is released.
- **PANIC.** Cancels all cues and arms, sets HOLD on every strip, and cancels any blackout fade *in progress*. It doesn't change what's live. It is the "stop everything moving" button.
- **A/B crossfader.** Strips are tagged A, B or none. The crossfader **multiplies** each strip's Fade by a gain and never changes the Fade itself (D27): `cos(x·π/2)` for side A, `sin(x·π/2)` for side B (equal power), and 1 for a strip on neither side. A strip with Fade at 80% therefore peaks at 80%, and its Fade slider doesn't move during a crossfade. At the centre both sides are at about 71% of their Fade. A strip that is faded out is transparent, so with full-size strips on top of each other the order in the scene doesn't matter at the ends; in between, the strip on top hides part of the lower one (gain², D44). Blackout applies on top. The position and the sides persist. A line marks the centre; Ctrl+click, or Delete on the keyboard, goes back to it. The same on a Fade slider sets 100%.
- **View filter.** All strips; strips in the Program scene; strips in the Program or Preview scene; showing only. "Program first" sorting is an option.

## Selection, linking and groups

- **Selection.** Click a strip's name or its empty surface to select it. Ctrl-click toggles, Shift-click selects a range. The selection has a highlighted edge.
  - Using any control of a strip (More, Next, a slider, a menu…) selects that strip too, unless it is part of the selection already: then the selection stays.
  - The library's double-click / Enter cues into **the selected strips**.
  - Dock keyboard shortcuts act on the selection.
- **Link** (the chain icon). Linked strips act as one for transport: Next, TAKE, CUT, HOLD and B/O all apply to every member, and takes share one boundary.
  - A strip belongs to at most one link.
  - A command to one strip reaches its whole link from every front end, hotkeys and remotes included (D34). To change one linked strip alone, unlink it first. Cueing a named preset, Shuffle and settings stay on the one strip.
  - Link 1 to Link 4 each have a colour.
- **Follow.** A strip can *follow* another, which copies its preset choices: same preset, its own audio, offset by 0 or more bars. Use it for matching visuals on two outputs driven by different audio.
- **Groups A and B** belong to the crossfader and the header's A and B, separate from links.

## Keyboard (only while the dock has focus)

| Key | Action |
|---|---|
| 1–9 | Select strip N (Ctrl+N adds it to the selection) |
| Space | TAKE the selection (arm; pressing again fires now) |
| Shift+Space | CUT the selection |
| ← / → | Prev / Next on the selection |
| Backspace | Back |
| Delete (on a macro dial) | Reset that macro |
| R | Random |
| H | HOLD toggle |
| B | Blackout toggle (Shift+B blacks out all) |
| Enter | TAKE ALL |
| Esc | Cancel the selection's cues and arms (PANIC is Shift+Esc, D36) |
| / | Focus the library search |

The same actions are available as global OBS frontend hotkeys (`milkdobs.global.take_all`, `….hold_all`, `….blackout_all`, `….panic`, `….strip<N>.take` and so on). Those work when OBS isn't focused, through OBS's own hotkey system.

## Scale behaviour

**The controller opens narrow** (about 420 px) **as a floating window** the first time it is shown (D41). After that OBS restores whatever size and place the user gave it. **⋮ → Floating window** docks it and floats it again. That also works while OBS's docks are locked (Docks → Lock Docks), when OBS shows no float button and a dock cannot be dragged.

| Visible strips | Layout |
|---|---|
| 1–8 | Full rows with a LIVE thumbnail. One row at a time can be open. |
| 9+ | Minimal rows: number, tally, preset name and the transport buttons, with no thumbnail unless the row is open. |

- The header and the transport bar stay in place while the rows scroll.
- **Wider docks keep the same rack.** Rows flow into as many columns as fit, each at least 380 px wide. There is no separate mixer-strip layout (D23).
- **A card's contents fill the card (D56)**, whatever its width: the buttons, the sliders, the knobs and the filters of the open row. A test looks at every 20 px from 380 to 1240 px.
- **The transport bar does not stretch (D41).** Its two groups (tempo, quantize and crossfader; the buttons) stay together in the middle: under each other, and in one line from 800 px.

The thumbnail frame rate drops automatically when more than 4 thumbnails are visible. GPU cost has to stay within T35's budget.

## Edge cases the dock must handle

- **One source used in several scenes (references).** One strip per *source*, not per scene item. The tally reflects all of its uses.
- **Duplicated sources.** A new UUID means a new strip.
- **Renames.** The strip keeps its position, because it is keyed by UUID.
- **Deleting a source.** The strip goes away. Its position number is freed after a short "removed" ghost (3 s, with an undo hint pointing to OBS's own undo).
- **Changing the scene collection.** All strips are rebuilt from the new collection. Dock preferences such as positions, links and A/B are stored **per scene collection** in the module config, keyed by source UUID.
- **A source that fails.** The strip turns amber with the status text. TAKE is disabled and the other strips are unaffected.
- **Studio mode off.** No green dot. Strips show only red or nothing.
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
  - Minimum hit target 28 px **as drawn**: a theme's margins do not count, and nothing shrinks when the rows overflow. Row transport, Take, Cut, Hold, Blackout and PANIC are 36 px; the transport bar's buttons are 40 px high and 38 px wide, so that all of them and PANIC fit in one line at 380 px.
  - Respects OBS's theme palette: use the theme's palette roles, never hard-coded colours, except these:
    - tally red and green, and the orange of a source that failed;
    - state colours (D40): amber `#f2b544` for Hold and an armed take, white `#f2f3f6` for Blackout, both with dark text `#15161b`; dark red `#7d1f27` for PANIC; green `#5fc98a` for the audio meter; amber also for the beat lamps and for a filter that nothing matches.
  - Rows, the open row and grouped choices are surfaces mixed from the theme's own palette. Icons are drawn in its text colour.
