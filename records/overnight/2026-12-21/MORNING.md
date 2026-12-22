# Morning report · overnight run 21-22 December 2026

All waves of [the plan](PLAN.md) that could run did. Everything is on `overnight/main`, local only, nothing pushed. `main` holds only the baseline `0b629e2`.

**The 2-hour soak (T80) FAILED.** See "Failed".

## Works, and was seen working in the portable OBS 33.0.3

- **T20 full storm on the final build (again after the soak fix: 0 counted):** 503 takes, 0 counted repeats (42 CPU-heavy, 9 GPU-heavy), 0 lagged, 0 skipped. Slack 1.
- Remote control: websocket and OSC (T40, T41, T42). Master picture, crossfader levels (T34). Clock leader, hotkeys.
- T10, T11, T14, T15 (the sync offset is not applied to capture timestamps), T24, T25, T50, T51, T52, T65.
- Controller dock: rows, More panel, link, follow, reopen with the collection. Thumbnail counters match the rows shown, 0 when closed.
- Library dock: 9,795 presets scanned in 24 ms off the UI thread, search, cue, recent, ratings.
- OBS source as a preset texture: captured only while a preset samples it.
- Loads and takes run in OBS 33.1.0-beta1 (before wave 3).

ctest 470/470 Release on the final merged tree. Debug was not run on the final merged tree (each branch passed Debug).

## Failed

| What | Figures | Your call |
|---|---|---|
| **T80 soak, 2 h, 3 sources, auto hybrid + shuffle** | 674 repeats after minute 10 (T20 rule would still count 334); private memory 2047 -> 2169 MB (worst +8 %, limit 2 %); video memory 615 -> 617 MB (worst +2.9 %); handles flat, lagged 0, 0 errors, clean exit | Cause found and fixed, partly (below). **Re-run on the fixed build: still FAIL** (next table). |
| **T21 zero-copy** | `video_render` p99 222-1058 us, limit 100; 4 counted repeats | Raise the budget, or drop the keyed mutex. Readback stays the default (D33). |
| `video_render` budget on readback | p99 2.2-3.2 ms with three sources, limit 1 ms | Older than tonight; not changed. |

**T80 re-run on the fixed build** (`hosts/night-runs/soak2/`, 05:13-07:13):

| Measure | First run | Fixed build | Limit |
|---|---|---|---|
| Repeats after minute 10 | 674 | 980 | 0 |
| Not excused by the T20 rule | 334 | 917 | 0 |
| Private memory, worst | +8 % | +4.6 % (2096 -> 2171 MB) | 2 % |
| Video memory, worst | +2.9 % | +2.0 % (625 -> 632 MB), still marked FAIL | 2 % |

Handles flat, lagged 0, 0 errors, clean exit. 893 of the 917 came in one burst of about 27 s (+6182 to +6209 s, takes 216-217), 789 of them after take 217, `TonyMilkdrop - Tricolors [Flexi - gettogether + techstyle] --- Isosceles edit.milk`. The other 24 are spread over the run, against 334 the first time. The burst is past the point where the frame trace fills, so whether it was a heavy preset cannot be told from this log. Next: load takes 216-217 alone and time them, and raise `traceCapacity` so a 2-hour run can be classified.

**Soak fix (`5df231c`, reviewed):** a deck skipped a tick before polling whether the GPU had finished. 15-minute reproduction, old vs fixed build: 1381 -> 507 repeats, counted 70 -> 6 (still not 0); T20 full storm after it: 0 counted, 503 takes. ctest 472/472. Memory: private memory still rose about 0.9 MB/min after minute 40; leak or cache not known. The frame trace fills at ~80 minutes (`traceCapacity`), so later repeats cannot be classified.

Found and fixed: the cued preset was lost after a restart (D31). T40 failed once on event order; the test now orders events by `seq` before the same strict comparison (cause inferred: obs-websocket sends from a thread pool). Reverse it if you disagree: `status/fix-w1.md`.

## Not verified or not built

- **Cue preview:** the source exists but nothing in the dock creates it.
- Texture input orientation: the test screenshot was a white flash, so "upright" is unproven.
- The dock by hand: mouse, drag from the library, docking, themes, high DPI, Narrator (T36), the 20-minute VJ session.
- Zero-copy: the log does not show whether the T25 run stayed zero-copy. AMD and Intel untested.
- Packaged module: the zip and installer build, but loading through `OBS_PLUGINS_PATH` did not work (test problem, never loaded). Installer never run (T70). T72, release workflow never run. Package not rebuilt after wave 3.
- M8 Linux (no quota, no Docker), M9 macOS.
- Not wired: rating or tagging a preset that is not LIVE, favourites, MilkDAWp2 ratings import, `ignore_master`.
- During the dock tests `audio_skipped_frames` rose (up to 65,000). Probably held or blacked-out decks; not checked.
- Seen in code, not fixed: non-ASCII preset folder names may fail to load (`Playlist::scanFolder` returns ANSI paths).

## Decisions waiting for you

1. D31: new saved key `preset_cue_kind`. D33: `delivery_path`. D32, D34: remote reply names and `link`/`follow` verbs.
2. **PANIC is Ctrl+Shift+Esc, which opens Task Manager.** Pick another key.
3. Should a hotkey or remote command to one strip reach its link?
4. D35: installer AppId and folder, the wider DLL allow list, LGPL source with no written offer.
5. Still open from before: "Ignore master", the `_off` hotkey names (D17), a hidden OBS on Windows 11.

## Housekeeping

- The T40 test turns on obs-websocket in the portable OBS (password, port 4466, all interfaces) and restores the config after.
- Worktrees are still in `build-ws/`; `hosts/obs-33.1.0-beta1` now has the plugin copied in.
- Quota at 02:15: 5-hour window 91%, week 44%.

## Resume point

`STATE.md`. Then: wire the cue preview, decide T21, try the dock by hand.
