# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs MilkDOBS inside a PORTABLE OBS (CLAUDE.md "How tests touch the user's machine"):
# - refuses any folder without portable_mode.txt, so the installed OBS and its profile are never touched;
# - writes its own profile "M3" and scene collection "M3" (a MilkDOBS source fed by a looping WAV media source);
# - drives the plugin through its own test hook (MILKDOBS_TEST_SCRIPT), never through keystrokes or the mouse;
# - waits for OBS to exit (the script's `quit` closes the main window), kills only its own process on timeout,
#   and copies the OBS log to -Out.
param(
  [Parameter(Mandatory)][string]$Obs,          # portable OBS root (contains bin\64bit\obs64.exe and portable_mode.txt)
  [Parameter(Mandatory)][string]$Script,       # MILKDOBS_TEST_SCRIPT file
  [Parameter(Mandatory)][string]$Presets,      # preset folder
  [Parameter(Mandatory)][string]$Wav,          # audio file the media source loops (no monitoring: nothing is heard)
  [Parameter(Mandatory)][string]$Out,          # where the log copy goes
  [int]$TimeoutSeconds = 300,
  [int]$Fps = 60,
  [string]$TakeStyle = 'blend',
  [hashtable]$ExtraEnv = @{},
  [hashtable]$Settings = @{},  # MilkDOBS source settings over the defaults below, e.g. @{auto_mode='beat'}
  [switch]$DefaultTimerPolicy, # leave Windows 11's timer policy alone (see below): OBS then paces badly while hidden
  [string]$SecondWav,          # T10: adds a media source 'Music2' and a second MilkDOBS source listening to it
  [switch]$KeepCollection,     # T50: open the scene collection the last run saved, instead of writing a new one
  [switch]$NoVisualizer,       # baseline: the same collection without the MilkDOBS source
  [switch]$HideVisualizer,     # baseline: the MilkDOBS source stays in the collection but its scene item is hidden
  [string]$Encoder = 'nvenc',  # simple-output recording encoder (T20 needs a running encoder: x264 | nvenc)
  [int]$VideoBitrate = 6000,
  [int]$Sources = 1,           # T21, T50: MilkDOBS sources 1..N, tiled; 2..N listen to their own media source
  [int]$SyncOffsetMs = 0,      # T15: the Music source's sync offset (Advanced Audio Properties)
  [string]$ChainPresets,       # a second, hidden MilkDOBS with this preset folder is the first one's texture source
  [switch]$Clap,               # T15: MilkDOBS on the left half, the media source's own video on the right half
  [string]$CollectionFile,     # T52: open this scene collection file instead ({PRESETS} and {WAV} are filled in)
  [switch]$MissingFilesCheck   # T30: leave OBS's missing-files check on. Turned off, OBS leaks one allocation for each
                               # scene collection it loads (OBSBasic::LoadData frees the list only in the dialog's code)
)
$ErrorActionPreference = 'Stop'
# Absolute paths only: OBS stores the recording folder verbatim, and a relative one is a 'bad output path' (a modal box).
$Obs = (Resolve-Path $Obs).Path
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$Script = (Resolve-Path $Script).Path
$Presets = (Resolve-Path $Presets).Path # OBS runs in bin\64bit: relative paths would miss
$Wav = (Resolve-Path $Wav).Path
if (-not (Test-Path (Join-Path $Obs 'portable_mode.txt'))) { throw "$Obs is not a portable OBS (no portable_mode.txt)" }
$exe = Join-Path $Obs 'bin\64bit\obs64.exe'
$cfg = Join-Path $Obs 'config\obs-studio'
New-Item -ItemType Directory -Force (Join-Path $cfg 'basic\profiles\M3'), (Join-Path $cfg 'basic\scenes'), $Out | Out-Null
$captures = Join-Path $Obs 'captures'
New-Item -ItemType Directory -Force $captures | Out-Null

# OBS 31+ (OBSBasic::OBSInit): user.ini FirstRun=true means "has run before"; with it false and no LastVersion in
# global.ini, OBS opens the modal Auto-Configuration Wizard, which also blocks the main window's close request
# (that is why the M0 portable windows "did not respond to a close request").
@"
[General]
FirstRun=true
ConfirmOnExit=false
WarnedAboutClosingDocks=true

[Basic]
Profile=M3
ProfileDir=M3
SceneCollection=M3
SceneCollectionFile=M3
ConfigOnNewProfile=false
"@ | Set-Content -Encoding ascii (Join-Path $cfg 'user.ini')
@"
[General]
LastVersion=553648131
EnableAutoUpdates=false
"@ | Set-Content -Encoding ascii (Join-Path $cfg 'global.ini')

$capturesIni = $captures -replace '\\', '\\'
@"
[General]
Name=M3

[Output]
Mode=Simple

[SimpleOutput]
FilePath=$capturesIni
RecFormat2=mkv
RecQuality=Stream
StreamEncoder=$Encoder
VBitrate=$VideoBitrate

[AdvOut]
RecFilePath=$capturesIni

[Video]
BaseCX=1920
BaseCY=1080
OutputCX=1920
OutputCY=1080
FPSType=1
FPSInt=$Fps

[Audio]
SampleRate=48000
ChannelSetup=Stereo
"@ | Set-Content -Encoding ascii (Join-Path $cfg 'basic\profiles\M3\basic.ini')

$musicUuid = '6d696c6b-646f-4273-8d75-736963000001'
$vizUuid   = '6d696c6b-646f-4273-8d76-697a00000001'
$sceneUuid = '6d696c6b-646f-4273-8d73-63656e650001'
function Item($name, $uuid, $id, $visible = $true) {
  [ordered]@{ name = $name; source_uuid = $uuid; visible = $visible; locked = $false; id = $id
    pos = @{ x = 0.0; y = 0.0 }; scale = @{ x = 1.0; y = 1.0 }; align = 5; bounds_type = 0; rot = 0.0 }
}
$collection = [ordered]@{
  name = 'M3'
  current_scene = 'M3'; current_program_scene = 'M3'
  scene_order = @(@{ name = 'M3' })
  sources = @(
    [ordered]@{ name = 'M3'; uuid = $sceneUuid; id = 'scene'; versioned_id = 'scene'
      settings = [ordered]@{ id_counter = 2; custom_size = $false; items = @((Item 'Music' $musicUuid 1), (Item 'MilkDOBS' $vizUuid 2 (-not $HideVisualizer))) } },
    [ordered]@{ name = 'Music'; uuid = $musicUuid; id = 'ffmpeg_source'; versioned_id = 'ffmpeg_source'
      settings = [ordered]@{ is_local_file = $true; local_file = $Wav; looping = $true; restart_on_activate = $false; close_when_inactive = $false }
      monitoring_type = 0; mixers = 1; volume = 1.0; muted = $false },
    [ordered]@{ name = 'MilkDOBS'; uuid = $vizUuid; id = 'milkdobs_visualizer'; versioned_id = 'milkdobs_visualizer_v1'
      # Manual and unquantized unless a trial says otherwise: the test script alone decides when a take happens.
      settings = [ordered]@{ settings_version = 1; audio_source_uuid = $musicUuid; audio_source_name = 'Music'
        preset_folder = $Presets; take_style = $TakeStyle; blend_seconds = 1.0; auto_mode = 'manual'; quantize = 'now' } }
  )
  groups = @(); transitions = @(); current_transition = 'Cut'; transition_duration = 300
}
foreach ($k in $Settings.Keys) { # $null leaves the key out, as in a source that has just been added
  if ($null -eq $Settings[$k]) { $collection.sources[2].settings.Remove($k) } else { $collection.sources[2].settings[$k] = $Settings[$k] }
}
if ($SyncOffsetMs -ne 0) { $collection.sources[1].sync = [long]$SyncOffsetMs * 1000000 } # OBS saves it in ns
if (($SecondWav -or $ChainPresets) -and $Sources -lt 2) { $Sources = 2 }
$template = $collection | ConvertTo-Json -Depth 8
for ($i = 2; $i -le $Sources; $i++) {
  $musicN = '6d696c6b-646f-4273-8d75-7369630000{0:d2}' -f $i; $vizN = '6d696c6b-646f-4273-8d76-697a000000{0:d2}' -f $i
  $copy = $template | ConvertFrom-Json -AsHashtable
  $m = $copy.sources[1]; $m.name = "Music$i"; $m.uuid = $musicN
  if ($SecondWav) { $m.settings.local_file = (Resolve-Path $SecondWav).Path }
  $v = $copy.sources[2]; $v.name = "MilkDOBS$i"; $v.uuid = $vizN
  $v.settings.audio_source_uuid = $musicN; $v.settings.audio_source_name = "Music$i"
  $collection.sources += $m, $v
  $collection.sources[0].settings.items += (Item "Music$i" $musicN (2 * $i - 1)), (Item "MilkDOBS$i" $vizN (2 * $i))
  $collection.sources[0].settings.id_counter = 2 * $i
}
if ($ChainPresets) { # as a user would: the one that only feeds the other is switched off in the scene
  $collection.sources[2].settings.texture_source_uuid = $collection.sources[4].uuid
  $collection.sources[4].settings.preset_folder = (Resolve-Path $ChainPresets).Path
  $collection.sources[4].settings.Remove('texture_source_uuid')
  $collection.sources[0].settings.items[3].visible = $false
}
if ($Sources -gt 2) { # tile the pictures; OBS renders covered items too, so this only helps a screenshot
  $n = 0
  foreach ($item in $collection.sources[0].settings.items) {
    if ($item.name -notlike 'MilkDOBS*') { continue }
    $item.scale = @{ x = 0.5; y = 0.5 }
    $item.pos = @{ x = 960.0 * ($n % 2); y = 540.0 * [math]::Floor($n / 2) }
    $n++
  }
}
if ($Clap) { # summarize-t15.py reads an 800x900 window from each half
  $items = $collection.sources[0].settings.items
  $items[0].scale = @{ x = 0.5; y = 1.0 }; $items[0].pos = @{ x = 960.0; y = 0.0 }
  $items[1].scale = @{ x = 0.5; y = 1.0 }
}
if ($NoVisualizer) {
  $collection.sources = @($collection.sources[0], $collection.sources[1])
  $collection.sources[0].settings.items = @($collection.sources[0].settings.items[0])
}
if ($CollectionFile) { # T52: a saved collection of an earlier settings_version; its name must be M3
  $slash = { param($p) ((Resolve-Path $p).Path -replace '\\', '/') }
  (Get-Content -Raw -Encoding utf8 $CollectionFile).Replace('{PRESETS}', (& $slash $Presets)).Replace('{WAV}', (& $slash $Wav)) |
    Set-Content -Encoding utf8 (Join-Path $cfg 'basic\scenes\M3.json')
} elseif (-not $KeepCollection) {
  $collection | ConvertTo-Json -Depth 8 | Set-Content -Encoding utf8 (Join-Path $cfg 'basic\scenes\M3.json')
}

$env:MILKDOBS_TEST_SCRIPT = (Resolve-Path $Script).Path
foreach ($k in $ExtraEnv.Keys) { Set-Item -Path "env:$k" -Value $ExtraEnv[$k] }
$logDir = Join-Path $cfg 'logs'
$before = @(Get-ChildItem $logDir -ErrorAction SilentlyContinue | ForEach-Object FullName)
$start = Get-Date
$arguments = @('--portable', '--multi', '--unfiltered_log', '--disable-shutdown-check', '--disable-updater',
  '--profile', 'M3', '--collection', 'M3', '--scene', 'M3')
if (-not $MissingFilesCheck) { $arguments += '--disable-missing-files-check' }
$p = Start-Process -FilePath $exe -WorkingDirectory (Split-Path $exe) -PassThru -ArgumentList $arguments
Remove-Item env:MILKDOBS_TEST_SCRIPT
# Windows 11 ignores timeBeginPeriod(1) for a process whose windows nobody can see (covered, minimised, display asleep).
# OBS paces its graphics thread with Sleep(), so its ticks then come 15.6 or 31 ms apart and every source stutters.
# An unattended run is exactly that case: ask Windows to honour the timer request, for this process only.
if (-not $DefaultTimerPolicy) {
  Add-Type @"
using System; using System.Runtime.InteropServices;
public static class MdoTimer {
  [StructLayout(LayoutKind.Sequential)] struct State { public uint Version, ControlMask, StateMask; }
  [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetProcessInformation(IntPtr process, int kind, ref State state, int size);
  public static bool Honour(IntPtr process) { // PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION (4) controlled, and off
    var s = new State { Version = 1, ControlMask = 4, StateMask = 0 };
    return SetProcessInformation(process, 4, ref s, 12); // ProcessPowerThrottling
  }
}
"@
  if (-not [MdoTimer]::Honour($p.Handle)) { Write-Warning 'could not set the timer policy: tick pacing may be off' }
}
foreach ($k in $ExtraEnv.Keys) { Remove-Item -Path "env:$k" }
$exited = $p.WaitForExit($TimeoutSeconds * 1000)
if (-not $exited) {
  Write-Warning "OBS did not exit within $TimeoutSeconds s; stopping only PID $($p.Id)"
  Stop-Process -Id $p.Id -Force
  $p.WaitForExit(10000) | Out-Null
}
$seconds = [int]((Get-Date) - $start).TotalSeconds
$log = Get-ChildItem $logDir | Where-Object { $before -notcontains $_.FullName } | Sort-Object LastWriteTime | Select-Object -Last 1
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
if ($log) { Copy-Item $log.FullName (Join-Path $Out "obs-$stamp.log") }
[pscustomobject]@{ exited_cleanly = $exited; exit_code = $(if ($exited) { $p.ExitCode } else { $null }); seconds = $seconds
  log = $(if ($log) { Join-Path $Out "obs-$stamp.log" } else { $null }); pid = $p.Id }
