# m6-rack
State: ready (implemented; nothing seen running in OBS, so not qualified)
Updated: 2026-12-22   Branch: overnight/m6-rack   Last commit: bd508fa (compiles: yes, ctest: Release 457/457, Debug 456/456)
Next action: orchestrator merges, wires library cue-to-selection, stages and runs the host tests below.
## Steps
- [x] full dock over `DockHost` (DockWidgets, RackRowWidget, RackWidget: Qt + core only); ControllerDock.cpp is the OBS glue
- [x] headless tests `dock_widgets` (commands, keys, one open row, sizes, names, thumbnails, host-script replay); grabs in build-night-release/obs/dock-shots
- [x] `logic/FollowDriver` on a Runtime thread; link and follow saved per collection; host scripts
## Commands run and results
- `build.ps1 -Tree D:\Dev\Hobby\MilkDOBS\build-ws\m6-rack` on bd508fa: 457/457 passed
- same with `-Config Debug`: 456/456 passed (no OBS adapter or Qt there); `milkdobs_obs_tests [follow]` Debug: 4/4
- Follow contention and downbeat tests, `--repeat until-fail:100`: passed
## Host tests for the orchestrator (PowerShell 7, after merge; about 3 min)
```powershell
cmd /c 'call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.38 && cmake --build D:\Dev\Hobby\MilkDOBS\build-obs --target milkdobs_stage'
$r='D:\Dev\Hobby\MilkDOBS'; $h="$r\obs\tests\host"; $o="$r\hosts\night-runs\rack"; New-Item -ItemType Directory -Force "$o\shots" | Out-Null
$a=@{Obs="$r\hosts\obs-33.0.3-m3"; Presets='D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop'; Wav="$r\hosts\m3-runs\click-128.wav"; SecondWav="$r\hosts\m3-runs\click-128.wav"; ExtraEnv=@{MILKDOBS_TEST_SHOTS="$o\shots"}}
& "$h\run-portable.ps1" @a -Script "$h\m6-rack.txt" -Out "$o\rack"
& "$h\run-portable.ps1" @a -Script "$h\m6-rack-reopen.txt" -Out "$o\reopen" -KeepCollection
& "$h\run-portable.ps1" @a -Script "$h\m6-dock.txt" -Out "$o\dock"
```
Pass: each exits cleanly; no log line `test: dock ... FAILED`; r1-r9 PNGs written. Read them: r2 row 2 shows follow badge; r3 both rows link 1; r4 HOLD on both;
r5 program rows only; r7 two columns; r8/r9 link 1 on both and follow 1 on row 2 after reopen. In the rack log, after each `strip1.next` before the first `stats`,
source 2 logs `cue <same preset as source 1>`. Lagged/skipped frames no worse than the m6-dock baseline. m6-dock-storm.txt (host-wave1.ps1) should be re-run too.
## Decisions and doc changes to apply
- New persisted names: collection key `milkdobs_dock_v1` {view_filter, program_first, thumbnail_fps}; `links`, `follows` {source,bars} in `milkdobs_controller_v1`; module marker file `controller-placed`.
- Proposed: preset drag MIME `application/x-milkdobs-preset` (m6-library must use it); `/` focuses the first QLineEdit of dock `milkdobs_library`.
- Library wiring: `selectedStrips()` in dock/ControllerDock.h (UI thread) gives the rows to cue into.
- A follow copy reported within 150 ms before a downbeat counts from the bar that downbeat starts (docs/06 "Follow").
- docs/06 conflicts: failed-strip amber is a fixed colour (#ffa000), as are PGM/PVW, against "palette roles only"; PANIC Ctrl+Shift+Esc opens Task Manager on Windows.
- Outside the owned list: obs/src/Runtime.{h,cpp}, FrontendHotkeys.cpp, logic/FollowDriver.{h,cpp}, obs/tests/{FollowDriverTests.cpp,dock/,host/m6-rack*.txt}.
## Not done or not verified
- No cue thumbnail or per-row cue preview toggle (there is no cue preview source). Thumbnails show "LIVE" until m6-display replaces the SourceDisplay stub.
- Not built: ignore_master, "fire ready ones", "Up next (auto)"/"slow preset" labels (not in the snapshot), preset path/tags tooltip, macro names and preset macro defaults (reset goes to 0).
- Beat LED follows beat phase, not onsets. A rating is only logged by the source (no metadata store).
- Not seen: OBS theme look, docking and first-show placement, save/reopen of link/follow, FrontendHotkeys load order in OBS, Narrator pass.
