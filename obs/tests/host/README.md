# Host tests (docs/11)

Run these one at a time, with no build or other worker running. They use a **portable** OBS only, and drive it through the plugin's test hook. Stage the module first (`milkdobs_stage`).

## Variables

From the repository root, in PowerShell 7:

```powershell
$obs   = 'D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3'
$h     = 'D:\Dev\Hobby\MilkDOBS\obs\tests\host'
$out   = 'D:\Dev\Hobby\MilkDOBS\hosts\night-runs'
$click = 'D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav'
$clap  = 'D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\clap-ref.mkv'
$tone  = "$out\tone-997.wav"   # any steady 997 Hz tone, see below
$pack  = 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop'   # read only
$ff    = 'D:\Dev\Hobby\MilkDOBS\hosts\template-stock\.deps\obs-deps-2025-07-11-x64\bin\ffmpeg.exe'
function Run($script, $name, [hashtable]$more = @{}) {
  $a = @{ Obs = $obs; Script = "$h\$script"; Presets = $pack; Wav = $click; Out = "$out\$name" } + $more
  & "$h\run-portable.ps1" @a
}
function Log($name) { (Get-ChildItem "$out\$name\obs-*.log" | Sort-Object Name | Select-Object -Last 1).FullName }
```

Make the tone once: `& $ff -y -f lavfi -i "sine=frequency=997:sample_rate=48000:duration=600" -ac 2 $tone`

The judges exit 0 on PASS. Check them without OBS: `python -I $h\summarize-host.py selftest`, `python -I $h\summarize-t15.py selftest`, `python -I $h\summarize-t20.py selftest`, `python -I $h\summarize-t14.py` (needs a log).

## Tests

Durations are OBS run time, estimated from the script's waits plus about 15 s of start-up.

| Test | Command | Time | Pass rule |
|---|---|---|---|
| T10 mute and peak | `Run t10-mute.txt t10m @{SecondWav=$tone}; python -I $h\summarize-host.py t10-mute (Log t10m)` | 30 s | Strip 2 alone hears 997 Hz. Muting changes nothing with "ignore mute" on, and silences within 1 s with it off. |
| T10 input changes | `Run t10-two-sources.txt t10t @{SecondWav=$tone}; python -I $h\summarize-host.py t10-two (Log t10t)` | 45 s | Each strip follows only its own input; swap within 1 s; `mix:1` heard; None silent. |
| T11 input | `Run t11-audio-source.txt t11a; python -I $h\summarize-host.py t11-audio (Log t11a)` | 35 s | Rename harmless; delete gives AudioSourceMissing; re-create rebinds once. At most 1 leak. |
| T11 collections, restart | `Run t11-collection.txt t11c; Run t50-reopen.txt t11r @{KeepCollection=$true}; python -I $h\summarize-host.py t11-collection (Log t11c) (Log t11r)` | 45 s | No strip in the other collection; bound by UUID after switching and after a restart. |
| T15 with a sync offset | See below, `$ms = 100` | 70 s | With `visual_offset_ms` 0, the flash is within 1 frame of the reference (offset not applied to capture timestamps) or of the reference + 6 frames (applied). Record which. |
| T15 without offset | See below, `$ms = 0` | 70 s | Within 1 frame. |
| T21 three sources | `Run t21-three.txt t21 @{Sources=3; TimeoutSeconds=400}; Run t21-baseline.txt t21b @{NoVisualizer=$true; TimeoutSeconds=400}; python -I $h\summarize-host.py t21 (Log t21) (Log t21b)` | 2.5 min each | Readback: figures are informational; PASS means three sources made 60+ takes with their own presets. Zero-copy (M7): run both with `Settings=@{delivery_path='zero_copy'}` in the first and add `--zero-copy` to the judge (no fallback, repeats 0, `video_render` p99 <= 100 us, lagged <= baseline). Do not set `MILKDOBS_TEST_SEED`. |
| T24 forced fallbacks | `foreach ($f in 'extension','adapter','register','share','publish','read') { Run t24-interop.txt "t24-$f" @{Settings=@{delivery_path='zero_copy'}; ExtraEnv=@{MILKDOBS_TEST_INTEROP_FAIL=$f}}; python -I $h\summarize-host.py t24 (Log "t24-$f") $f }` | 50 s each | Status InteropFallback with the right reason, logged once; delivery is readback; 10 takes; 0 lagged frames. |
| T25 colour, orientation | See below | 25 s | Orientation right, and mean dE <= 3 (**proposed**; docs/11 sets the threshold from the first measurement). |
| T50 three sources | `Run t50-save3.txt t50a @{Sources=3}; Run t50-reopen3.txt t50b @{Sources=3; KeepCollection=$true}; python -I $h\summarize-host.py t50 (Log t50a) (Log t50b)` | 30 s + 25 s | Every setting (with LIVE, cue, mode, look, fade, audio input) and the presets on screen are the same. |
| T51 duplicate, reference | `Run t51-duplicate.txt t51; python -I $h\summarize-host.py t51 (Log t51)` | 30 s | The duplicate keeps its own settings; a reference adds a scene item and no source. |
| T52 migration (core) | `ctest --test-dir <build> -R T52` | 1 s | All fixtures in `tests/fixtures/collections/` load, nothing lost. |
| T52 in OBS | `foreach ($v in 'v0-unversioned','v1','v2') { Run t52-load.txt "t52-$v" @{CollectionFile="tests\fixtures\collections\$v.json"}; python -I $h\summarize-host.py t52 (Log "t52-$v") "tests\fixtures\collections\$v.json" }` | 25 s each | Both sources load, no setting differs, saved as version 2. |
| T64 (shortened) | `Run t64-audio-churn.txt t64 @{TimeoutSeconds=600}; python -I $h\summarize-host.py t64 (Log t64) "$obs\bin\64bit\asan*"` | 2 min (longer under ASan) | No ASan report, still bound, churn finished. Only an ASan build proves the memory part; set `ASAN_OPTIONS=log_path=asan` for it. |
| T65 handles, VRAM | `Run t65-resources.txt t65 @{TimeoutSeconds=600}; python -I $h\summarize-host.py t65 (Log t65)` | 2.5 min | Handles, GDI objects and video memory grow <= 2 % from half to full; threads do not grow; at most 1 leak. Private memory and USER objects are printed, not judged (finding 7a). |
| T80 soak | `Run t80-soak.txt t80 @{Sources=3; Settings=@{auto_mode='hybrid';selection='shuffle'}; TimeoutSeconds=7800}; python -I $h\summarize-host.py t80 (Log t80)` | 2 h 1 min | No repeats after minute 10; private memory, video memory and handles within +2 % of minute 10; no errors. Needs about 6 GB for the recording. |

### Dock (docs/11 "Dock")

The pass rules start with the words of docs/11, unchanged; after them, how the judge reads them.

| Test | Command | Time | Pass rule |
|---|---|---|---|
| T30 | delete `config\obs-studio\basic\scenes\T30b.json*` in the portable OBS, then `Run m6-t30.txt t30 @{Sources=12; Settings=@{quality=25}; MissingFilesCheck=$true; TimeoutSeconds=400}; python -I $h\summarize-host.py t30 (Log t30)` | 90 s | "One strip per source, keyed by UUID. Positions kept; preferences scoped to each collection." At six points the strips' UUIDs are exactly OBS's MilkDOBS sources; add, delete, rename, duplicate, reference and a switch to a new collection and back move no strip; the new collection starts with the default view, picture rate, master reach and crossfader, and each collection gets its own back. No leak at all: with `MissingFilesCheck` OBS has none of its own (without it, one for each collection it loads). |
| T31 | `Run m6-t31.txt t31 @{Sources=3}; python -I $h\summarize-host.py t31 (Log t31)`, then the projectors by hand (below) | 45 s | "PGM = `obs_source_active`, PVW = showing but not active; correct within 1 UI tick." 13 states (Studio mode off and on, nested scene, group, hidden item) show the expected words, every row agrees with OBS, and a watch on the UI thread never finds a row more than one rack refresh behind. |
| T32 | `Run m6-t32.txt t32 @{Sources=4; Settings=@{quantize='bar'}; Presets="$h\presets"; ExtraEnv=@{MILKDOBS_TEST_SLOW_CUE='grey:2500'}}; python -I $h\summarize-host.py t32 (Log t32)` | 50 s | "The 3 READY strips fire on the same Vb (trace). The fourth slips, or all slip together if "slip together" is set." Strips 1-3 take on one boundary with no frame of error, strip 4 on a later one, and only strip 4 reports a slip. There is no "slip together" switch in the code. |
| T33 | `Run m6-t33.txt t33 @{Sources=3; Settings=@{quantize='bar'}}; python -I $h\summarize-host.py t33 (Log t33)` | 60 s | "Linked strips fire together. A follower copies presets with the configured bar offset." Three times: the two linked strips take on the same bar boundary, and the follower takes the same preset 3.75 s (2 bars at 128 BPM) later, within 0.15 s. |
| Macro drift (D60) | `Run m6-drift.txt drift @{Presets="$h\presets\drift"; Settings=@{auto_mode='manual'}; ExtraEnv=@{MILKDOBS_TEST_SHOTS="$out\drift\shots"}}` | 55 s | See the top of the script; the screenshots are read by eye. |
| T35 | `& "$h\t35-gpu.ps1" -Obs $obs -Presets $pack -Wav $click -Out $out\t35; python -I $h\summarize-host.py t35 (Log t35) (Get-ChildItem $out\t35\gpu-*.csv \| Sort-Object Name \| Select-Object -Last 1).FullName` | 3.5 min | "The dock adds ≤ 5 % GPU and no MilkDOBS repeats compared with the dock closed." 30 s windows: closed, open with 8 thumbnails at 15 fps, open with a cue preview, closed again. GPU is the 3D engine use of this OBS and of dwm; "adds" is in percentage points over the mean of the two closed windows; repeats may not exceed the worse closed window. Nothing else may use the GPU. |
| T36 | No person, no OBS: `pwsh -File records\overnight\2026-12-21\build.ps1` (ctest `dock_widgets`, the Catch2 tag `[t36]`). Narrator by hand (below) | 2 min; by hand 15 min | "Every action reachable. Tally and state announced in text." The tests ask QAccessible for every control's name and state, walk the Tab order, find a keyboard route for every rack action and read each row's spoken words. They do not run OBS or Narrator. |

T31, projectors (manual: a projector opens a window on the desktop). In the portable OBS with a MilkDOBS source in a scene that is not in Program and not in Preview: right-click the scene, **Windowed Projector (Scene)**: its strip says PVW. Close the projector: Off. Open **Windowed Projector (Program)**: no strip changes.

T36, Narrator (manual). In the portable OBS with three MilkDOBS sources and the two docks docked: start Narrator, use no mouse. Tab through the rack and the library: each stop says a name, and a toggle says whether it is on. On a row's header it says PGM, PVW or Off, then hold, blackout, ignore master, link and follow where set. Cue and take a preset, open the row menu and set the tempo from the keyboard only. Note any control that is silent, and any key that OBS takes away (Space, Delete, the arrows).

### T15

```powershell
Run t15-clap.txt t15s @{Wav=$clap; Presets="$h\presets\clap"; Clap=$true; SyncOffsetMs=$ms}
$mkv = (Get-ChildItem "$obs\captures\*.mkv" | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
python -I $h\summarize-t15.py read $ff $mkv 128 $ms
```

### T25

```powershell
# 1. the headless reference (no OBS): <build> is a Release build tree
New-Item -ItemType Directory -Force $out\t25-ref | Out-Null
& "<build>\tools\mdo-bench\mdo-bench.exe" --mode shots --projectm D:\Dev\Hobby\MilkDOBS\hosts\projectm\569b46e\bin\projectM-4.dll `
  --presets $h\presets\colour --solo-preset $h\presets\colour\quadrants.milk --wav $click --out $out\t25-ref
# 2. the same preset in OBS, then compare OBS's screenshot with it
Run t25-colour.txt t25 @{Presets="$h\presets\colour"; Settings=@{quality=100}}
$png = (Get-ChildItem "$obs\captures\*.png" | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
python -I $h\summarize-host.py t25 $png $out\t25-ref\f240.ppm
```

Through Path W: the same with `Settings=@{quality=100; delivery_path='zero_copy'}`. Check that the log's last line for the source says `delivery=zero_copy`.

## Not covered

- T21's texture input under a switch storm. (`app-fixes-texture.ps1` checks which way up it is, `subject-alpha.ps1` its transparency, `chain.ps1` one MilkDOBS as the texture source of another.)
- T25 without `OBS_SOURCE_SRGB` (the flag is fixed at build time).
- T24 on AMD and Intel.
- T64's 1,000 deletions: the script deletes 25 times.

## Other scripts here

`t14-auto`, `t20-*` (with `summarize-t14.py`, `summarize-t20.py`), `m3-*`, `m4-smoke`, `m5-*`, `m6-*`: the command is at the top of each script.
