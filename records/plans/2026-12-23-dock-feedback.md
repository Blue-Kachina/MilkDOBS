# Plan: dock feedback, macros, filters and installer (23 December 2026)

Status: **accepted by the user with one change (the `.milkdobs` format and the pack "Cream of the CrOBS"); all six steps built on 23 December 2026** ([session 28](../progress.md)). Built differently: the textures are in the plugin's `data/textures`; the pack is made by `New-PresetPack.ps1` instead of a CMake file; the tag filter reuses the existing key `tag_filter`. Source: the user's notes from real use in OBS 33.1.0-beta1. Findings come from reading code, the latest OBS log and the user's preset folder; no build, test or OBS run was made for this plan.

## What was found

| Note | Finding |
|---|---|
| Macros do nothing | **Confirmed in code.** Macros only reach a preset that has `mdw_` control lines. `VisualizerSource::requestLoad` compiles those for `.milkdawp` files only; a `.milk` is sent as it is. The user's folder has 9,795 `.milk` and 2 `.milkdawp`. |
| Would importing alone fix it? | **No.** Converted presets are neutral with their macros at 0.5. MilkDOBS starts every macro at 0 and never applies a preset's defaults: `macroDefaults`, `macroNames` and `macrosAfterPresetChange` were ported, and nothing outside tests calls them. Converted presets would open with, for example, the wave invisible and the centre shifted. |
| `PGM` | The tally. It says `PGM` (on Program), `PVW` (in Studio Mode's preview) or `Off`. |
| "Legacy" | OBS 33 moved the plugin DLL from `plugins\milkdobs\bin\64bit\milkdobs.dll` to `plugins\milkdobs\milkdobs.dll`; `data` stays. OBS's page says legacy plugins load until at least OBS 34 (about August 2027). |
| Weighted selection (found on the way) | Never connected. Nothing passes ratings to the playlist, so "weighted" acts as plain shuffle. Fixed in step 4, which needs the same connection. |

## Decisions this plan makes

1. **No import step. Convert while loading.** The converter (`core::convertMilk`) is already in our core. The Director's worker runs it on each plain `.milk` before the CUE deck gets it, so macros work in any folder, the user's own included, and no file is written.
2. **Our presets are `.milkdobs`, and our pack is "Cream of the CrOBS"** (decided by the user). MilkDOBS may reach a bigger audience than MilkDAWp.
   - The content is the `.milkdawp` v1 format, unchanged, `mdw_` keys included. Only the extension is new, so a file can be renamed either way.
   - `.milkdawp` files keep playing: that format is a contract.
   - With the same name side by side, `.milkdobs` plays before `.milkdawp`, and `.milkdawp` before `.milk`. All three share one rating and one set of tags.
   - The installer ships this pack: 9,728 converted presets and the 13 originals, renamed "MilkDOBS Originals".
3. **Presets go in `%ProgramData%\MilkDOBS\Presets\Cream of the CrOBS`,** textures in `%ProgramData%\MilkDOBS\Textures`, where the texture search already looks. The installer lets the user pick another folder. Outside the plugin folder, a plugin update does not touch them. Changes D35.
4. **The Windows package needs OBS 33 or newer,** because older versions do not know the new layout. The user guide already says OBS 33. The SDK minimum for source builds stays 31.1.1.
5. **Previous replays what was on screen,** even if the filter would now leave it out. Next, Random and auto obey the filter.

## The source of the pack

`D:\Dev\Hobby\MilkDAWp2\build-win\content\Presets\Cream of the CrAWp`, checked on 23 December 2026: 9,741 `.milkdawp` files, 130 MB, longest path inside the pack 178 characters. That is 9,728 converted presets plus 13 originals.
- **Current:** the converter has not changed since the pack was made, and our copy of it differs only in names and headers. The originals match MilkDAWp2's sources.
- **Release builds cannot use this folder,** because CI does not have it. The build fetches the original pack at the same pinned commit and converts it with our own core. The result must match this folder byte for byte, apart from the extension.
- The 13 originals are small and go into this repository. MilkDAWp2 has them under AGPL-3.0 and this project is GPL-3.0, so the user, as their author, has to agree to the licence change.

## Steps

Order: 1 to 3 give the most in daily use; 4 and 5 are the larger pieces. Each step ends with tests, a build in Release and Debug, and an entry in [progress](../progress.md).

### 1. Quieter rows (small)

Files: `RackRowWidget.cpp`, `DockWidgets.{h,cpp}`, `ControllerDock.cpp`, `en-US.ini`, `docs/06`.

- **Armed:** no amber tag and no word "ARMED". An automatic change shows nothing. A cue the user made shows one muted line, "Next: *name* · 1.2 s". Failures and source problems stay as they are.
- **Nothing up next:** the line is hidden. The 63 px picture sets the row's height, so rows should not jump; a widget test checks it.
- **PGM/PVW/Off:** replaced by a small dot, red on Program, green in preview, nothing when off. The words move to the tooltip and the screen-reader text. The tally test (T31) reads the state instead of the label.
- **Drop zone:** text in the theme's muted colour, full strength on hover, focus and drag. Border drawn with a `QPen` and a custom dash pattern, because a style sheet cannot set the gap; start with 2 px dots and 5 px gaps.

Done when: the widget tests pass, and before/after pictures in a dark and a light theme look right to the user.

### 2. Macros that work (medium)

Files: `core` (`MilkdawpPreset`, `MilkConvert`, `Playlist`, `PresetMetadata`, `RackModel`), `LibraryDock.Store`, `VisualizerSource.cpp`, `engine/Deck`, `ControlBus.h` (snapshot), `SettingsSchema`, `RackRowWidget`, `docs/04`, `05`, `06`.

1. **Prove it first.** In portable OBS, load one preset from the "Cream of the CrAWp" folder above and move its macros; keep screenshots. This is the user's "test out the imported ones".
2. Add `.milkdobs`: the extension check, both folder scans, the ratings key, the shown name, `convertFolder`'s output and the "no presets" message. Tests for each, and the `.milkdawp` tests stay as they are.
3. Convert `.milk` on the worker in `requestLoad`. If the converted text fails to compile, load the original once.
4. Apply each preset's macro defaults when it is loaded. **Macros become per deck:** the outgoing picture keeps its values during a blend, or it would jump at every take.
5. Knobs carry the preset's names ("Wave", "Drift X"). Unused knobs are disabled. Double-click goes back to the preset's default.
6. Saved values: store which preset `macro_1`…`macro_8` belong to (new key `macro_preset`). Without it, as in today's collections, use the preset's defaults; otherwise the zeros saved now would distort the first picture.

Done when: core tests cover conversion, defaults and old settings; a deck test shows that a macro changes the pixels and that the default matches the original preset; the conversion time over the whole pack is recorded; a short storm shows no new repeats. Rendering code changes here, so a full T20 storm is due before release (D30).

### 3. New plugin layout and Presets Folder label (small)

Files: `New-Package.ps1`, `MilkDOBS.iss`, `Test-Install.ps1`, `Test-Package.ps1`, `en-US.ini`, `docs/09`, `12`, `14`.

- Stage `milkdobs.dll` and `projectM-4.dll` directly in `milkdobs\`, beside `data\`. The projectM lookup already covers this folder.
- The installer removes the old `bin\` folder, and stops with a clear message on OBS older than 33.
- "Library folder" becomes "Presets Folder". The settings key `preset_folder` does not change.
- Check in portable OBS 33.0.3 and 33.1.0-beta1 through `plugins\milkdobs\`: the module loads, projectM loads, OBS does not try projectM as a plugin, and the plugin manager no longer says "Legacy". This may also close the open check that a packaged module loads.

### 4. Filters in More (large)

Files: `core` (new `PresetFilter`, `Playlist`, `SettingsSchema`, `StripDirector`), `LibraryDock.Store`, `VisualizerSource`, `RackRowWidget`, `docs/05`, `06`, `07`.

- **Controls:** search box, the list "All presets / Favourites / Rated / Recent / Originals", and a tag list, as at the top of the library. Below them "312 of 9,795" and Clear. A closed row shows a small funnel while a filter is on.
- **Per source, saved with the scene.** New keys `filter_text`, `filter_show`, `filter_tag`, changed through the existing `set` command, so hotkeys, OSC and websocket get them too.
- **One matching rule.** Move the matching out of `LibraryModel` into the core, so the library dock and the filter cannot disagree.
- **Where it runs:** the library's loader thread works out the matching set and hands the source a finished list. It is redone when the filter, ratings, tags or folder change. Nothing runs in OBS's render or tick.
- **Applies to** Next, Random, auto, the hotkeys and master buttons. A preset cued by hand always plays. A follower keeps copying its leader.
- **On a change,** a prepared automatic pick that no longer matches is replaced. A cue the user made stays.
- **No match:** Next and auto stay on the current preset, and the row says "No presets match". Today the playlist ignores the filter in that case.
- Pass ratings to the playlist, so "weighted" works. Presets that failed to load stay left out when a filter changes.

Done when: core tests cover each filter, their combination, no match, manual picks and Previous; widget tests cover the controls; a host run logs 50 Next and auto picks, all matching.

### 5. Info popover (medium)

Files: new `PresetInfoPopover`, `RackRowWidget`, `DockHost`, `LibraryDock.Store`, `docs/06`.

- An ⓘ button beside the preset's name, on every row, open or closed.
- **Shows:** name, author, folders, folder tags, file type, full path with Copy, last preparation time, and the macro names from step 2.
- **Edits:** favourite, stars, and your own tags.
- It stays on the preset it was opened for when the picture changes, and edits name that preset, so a take cannot send a rating to the wrong one.
- The heart leaves the Fade line and the stars leave Settings. The stars and heart behind the preset's name stay as a read-only mark.

Done when: widget tests cover content, edits, a take while it is open, keyboard and screen-reader names.

### 6. Presets in the installer (medium)

Files: `cmake/BundledContent.cmake` (from MilkDAWp2), a new convert tool, `New-Package.ps1`, `MilkDOBS.iss`, `Test-Install.ps1`, `ObsSettings`, `release.yml`, `THIRD_PARTY_NOTICES.md`, `docs/09`, `12`.

- Fetch the original pack and the MilkDrop textures at MilkDAWp2's pinned commits and SHA-256, and leave out the 67 presets projectM cannot load (MilkDAWp2's exclusion list).
- A small build tool converts them to `Cream of the CrOBS\*.milkdobs`. Keep the pack's licence and README, and credit its curator. Add "MilkDOBS Originals", with "MilkDAWp" changed to "MilkDOBS" in their names, and show them under the library's "Originals" filter.
- Installer checkbox "Cream of the CrOBS presets (about 9,700)", on by default, then a folder page. Refuse a folder so deep that paths pass Windows' 260-character limit; the longest path inside the pack is 178. The compressed size is measured here.
- The installer writes the chosen folder to a small file that the module reads at start. New sources get it as Presets Folder. Without that file they get the default folder, so the field is never empty. Existing sources keep their folder.
- Uninstall removes only the files it installed. The user's additions stay.
- The zip gets a separate presets download. Linux and macOS packages are left as they are.
- T70 (install, upgrade, uninstall) is extended: with presets, without, and with another folder.

## Not included

- Changes to the user's real OBS, its scenes or `D:\Studio\Visualization Presets`.
- The soak failure (T80) and zero-copy (T21).
- Renaming the `mdw_` keys inside the files, or anything in MilkDAWp2.
