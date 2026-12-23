# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Overnight 2 host tests (copied from ../2026-12-21/host-wave1.ps1, dock tests added), one at a time, portable OBS only. Results go to <out>\results.txt.
# -Only names a subset (for a re-run after a fix).
param([string[]]$Only = @(), [string]$Out = 'D:\Dev\Hobby\MilkDOBS\hosts\night-runs\o2-1b')
$root = 'D:\Dev\Hobby\MilkDOBS'
$obs = "$root\hosts\obs-33.0.3-m3"
$h = "$root\obs\tests\host"
$click = "$root\hosts\m3-runs\click-128.wav"
$clap = "$root\hosts\m3-runs\clap-ref.mkv"
$pack = 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop' # read only
$ff = "$root\hosts\template-stock\.deps\obs-deps-2025-07-11-x64\bin\ffmpeg.exe"
$dll = "$root\hosts\projectm\569b46e\bin\projectM-4.dll"
New-Item -ItemType Directory -Force $Out | Out-Null
$results = Join-Path $Out 'results.txt'
$tone = "$Out\tone-997.wav"
if (-not (Test-Path $tone)) { & $ff -v error -y -f lavfi -i 'sine=frequency=997:sample_rate=48000:duration=600' -ac 2 $tone }

function Note([string]$text) { $text | Tee-Object -FilePath $results -Append | Write-Host }
function Run($script, $name, [hashtable]$more = @{}) {
  $a = @{ Obs = $obs; Script = "$h\$script"; Presets = $pack; Wav = $click; Out = "$Out\$name" }
  foreach ($k in $more.Keys) { $a[$k] = $more[$k] } # an entry in $more replaces the default
  New-Item -ItemType Directory -Force "$Out\$name" | Out-Null
  $r = & "$h\run-portable.ps1" @a
  Note ("  run {0}: clean={1} exit={2} {3}s log={4}" -f $name, $r.exited_cleanly, $r.exit_code, $r.seconds, $r.log)
}
function Log($name) { (Get-ChildItem "$Out\$name\obs-*.log" | Sort-Object Name | Select-Object -Last 1).FullName }
function Judge($what, [string[]]$pyArgs) {
  $text = & python -I @pyArgs 2>&1 | Out-String
  Note "  judge $what exit=$LASTEXITCODE`n$text"
}
function Grep($name, $pattern, $max = 40) {
  Select-String -Path (Log $name) -Pattern $pattern | Select-Object -First $max | ForEach-Object { Note ('  ' + $_.Line) }
}
function Test($id, [scriptblock]$body) {
  if ($Only.Count -and $Only -notcontains $id) { return }
  if (Get-Process obs64 -ErrorAction SilentlyContinue) { Note "== $id SKIPPED: an obs64 is already running"; return }
  Note "== $id  $(Get-Date -Format HH:mm:ss)"
  try { & $body } catch { Note "  ERROR: $_" }
}

Test 't10' {
  Run t10-mute.txt t10m @{SecondWav = $tone }; Judge t10-mute @("$h\summarize-host.py", 't10-mute', (Log t10m))
  Run t10-two-sources.txt t10t @{SecondWav = $tone }; Judge t10-two @("$h\summarize-host.py", 't10-two', (Log t10t))
}
Test 't11' {
  Run t11-audio-source.txt t11a; Judge t11-audio @("$h\summarize-host.py", 't11-audio', (Log t11a))
  Run t11-collection.txt t11c; Run t50-reopen.txt t11r @{KeepCollection = $true }
  Judge t11-collection @("$h\summarize-host.py", 't11-collection', (Log t11c), (Log t11r))
}
Test 't34' {
  Run m5-crossfade-levels.txt t34l @{Presets = "$h\presets\steady"; SecondWav = $click; TimeoutSeconds = 180 }
  Grep t34l 'picture_level=|leader clock'
  Run m6-crossfade.txt t34p @{Presets = "$h\presets\steady"; TimeoutSeconds = 180 }
  Grep t34p 'picture_level=|screenshot|Saved'
  Run m5-look-targets.txt look @{Presets = "$h\presets\steady"; TimeoutSeconds = 180 }
  Grep look 'could not|screenshot|Saved'
}
Test 't40' {
  $wsOut = "$Out\ws"
  $text = & python -I "$h\ws-client.py" run --obs $obs --presets $pack --wav $click --out $wsOut 2>&1 | Out-String
  Note "  ws-client exit=$LASTEXITCODE`n$text"
  $env:MILKDOBS_TEST_NO_WEBSOCKET = '1'
  Run quit-only.txt nows
  Remove-Item env:MILKDOBS_TEST_NO_WEBSOCKET
  Grep nows 'obs-websocket is not available|vendor .milkdobs'
}
Test 't42' {
  $dir = "$obs\config\obs-studio\plugin_config\milkdobs"
  $cfg = "$dir\controller.json"
  New-Item -ItemType Directory -Force $dir | Out-Null
  $old = if (Test-Path $cfg) { Get-Content -Raw $cfg }
  '{"osc_enabled": true, "osc_port": 9010}' | Set-Content -Encoding utf8NoBOM $cfg
  $since = Get-Date
  $sender = Start-Job -ScriptBlock {
    param($logs, $since, $py)
    $end = $since.AddSeconds(150)
    while ((Get-Date) -lt $end) {
      $log = Get-ChildItem $logs -ErrorAction SilentlyContinue | Where-Object LastWriteTime -gt $since | Sort-Object LastWriteTime | Select-Object -Last 1
      if ($log -and (Select-String -Path $log.FullName -Pattern 'test: stats' -Quiet)) { python -I $py 9010; return "sent, exit=$LASTEXITCODE" }
      Start-Sleep -Milliseconds 500
    }
    'never sent: no stats line'
  } -ArgumentList "$obs\config\obs-studio\logs", $since, "$h\send-osc.py"
  try { Run m5-osc.txt osc @{SecondWav = $click } }
  finally {
    $sender | Wait-Job -Timeout 60 | Out-Null; Note "  sender: $($sender | Receive-Job)"; $sender | Remove-Job -Force
    if ($null -ne $old) { Set-Content -NoNewline $cfg $old } else { Remove-Item $cfg }
  }
  Grep osc 'test: stats|test: master|\[milkdobs\].*(OSC|osc)' 60
}
Test 't37' {
  Run m5-master.txt master @{SecondWav = $tone }; Grep master 'test: master'
  Run m5-leader.txt leader @{SecondWav = $tone; Settings = @{quantize = 'beat' } }; Grep leader 'error_frames|leader'
}
Test 't50' {
  Run t50-save3.txt t50a @{Sources = 3 }; Run t50-reopen3.txt t50b @{Sources = 3; KeepCollection = $true }
  Judge t50 @("$h\summarize-host.py", 't50', (Log t50a), (Log t50b))
  Run t51-duplicate.txt t51; Judge t51 @("$h\summarize-host.py", 't51', (Log t51))
}
Test 't52' {
  foreach ($v in 'v0-unversioned', 'v1', 'v2') {
    $f = "$root\tests\fixtures\collections\$v.json"
    Run t52-load.txt "t52-$v" @{CollectionFile = $f }; Judge "t52-$v" @("$h\summarize-host.py", 't52', (Log "t52-$v"), $f)
  }
}
Test 't15' {
  foreach ($ms in 100, 0) {
    Run t15-clap.txt "t15-$ms" @{Wav = $clap; Presets = "$h\presets\clap"; Clap = $true; SyncOffsetMs = $ms }
    $mkv = (Get-ChildItem "$obs\captures\*.mkv" | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
    Judge "t15 offset $ms" @("$h\summarize-t15.py", 'read', $ff, $mkv, '128', "$ms")
  }
}
Test 't25' {
  New-Item -ItemType Directory -Force "$Out\t25-ref" | Out-Null
  & "$root\build-night-release\tools\mdo-bench\mdo-bench.exe" --mode shots --projectm $dll --presets "$h\presets\colour" `
    --solo-preset "$h\presets\colour\quadrants.milk" --wav $click --out "$Out\t25-ref" 2>&1 | Select-Object -Last 3 | ForEach-Object { Note "  $_" }
  Run t25-colour.txt t25 @{Presets = "$h\presets\colour"; Settings = @{quality = 100 } }
  $png = (Get-ChildItem "$obs\captures\*.png" | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
  Judge t25 @("$h\summarize-host.py", 't25', $png, "$Out\t25-ref\f240.ppm")
}
Test 't65' {
  Run t65-resources.txt t65 @{TimeoutSeconds = 600 }; Judge t65 @("$h\summarize-host.py", 't65', (Log t65))
}
Test 'dockstorm' {
  Run m6-dock-storm.txt dockstorm @{ExtraEnv = @{MILKDOBS_TEST_SEED = '20261221' } }
  Judge dockstorm @("$h\summarize-t20.py", (Log dockstorm))
}
Test 't21' {
  Run t21-three.txt t21 @{Sources = 3; TimeoutSeconds = 400 }; Run t21-baseline.txt t21b @{NoVisualizer = $true; TimeoutSeconds = 400 }
  Judge t21 @("$h\summarize-host.py", 't21', (Log t21), (Log t21b))
}
Test 't14' {
  Run t14-auto.txt t14 @{TimeoutSeconds = 800; Settings = @{auto_mode = 'beat'; interval_bars = 8; jitter_pct = 0; quantize = 'bar' } }
  Judge t14 @("$h\summarize-t14.py", (Log t14))
}
# Wave 2 tests (run them by name: -Only t24,t21w,t25w,beta,pkg,t20)
Test 't24' {
  foreach ($f in 'extension', 'adapter', 'register', 'share', 'publish', 'read') {
    Run t24-interop.txt "t24-$f" @{Settings = @{delivery_path = 'zero_copy' }; ExtraEnv = @{MILKDOBS_TEST_INTEROP_FAIL = $f } }
    Judge "t24-$f" @("$h\summarize-host.py", 't24', (Log "t24-$f"), $f)
  }
}
Test 't21w' {
  Run t21-three.txt t21w @{Sources = 3; Settings = @{delivery_path = 'zero_copy' }; TimeoutSeconds = 400 }
  Run t21-baseline.txt t21wb @{NoVisualizer = $true; TimeoutSeconds = 400 }
  Judge t21-zero-copy @("$h\summarize-host.py", 't21', (Log t21w), (Log t21wb), '--zero-copy')
  Run t21-three.txt t21r @{Sources = 3; TimeoutSeconds = 400 }
  Judge t21-readback @("$h\summarize-host.py", 't21', (Log t21r), (Log t21wb))
}
Test 't25w' {
  New-Item -ItemType Directory -Force "$Out\t25-ref" | Out-Null
  Run t25-colour.txt t25w @{Presets = "$h\presets\colour"; Settings = @{quality = 100; delivery_path = 'zero_copy' } }
  $png = (Get-ChildItem "$obs\captures\*.png" | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
  Judge t25w @("$h\summarize-host.py", 't25', $png, "$root\hosts\night-runs\w1\t25-ref\f240.ppm")
  Grep t25w "destroyed:.*delivery=\w+|delivery=\w+" 3
}
Test 'beta' {
  $b = "$root\hosts\obs-33.1.0-beta1"
  New-Item -ItemType Directory -Force "$b\obs-plugins\64bit\milkdobs", "$b\data\obs-plugins\milkdobs" | Out-Null
  Copy-Item "$obs\obs-plugins\64bit\milkdobs.dll" "$b\obs-plugins\64bit\" -Force
  Copy-Item "$obs\obs-plugins\64bit\milkdobs\*" "$b\obs-plugins\64bit\milkdobs\" -Force -Recurse
  Copy-Item "$obs\data\obs-plugins\milkdobs\*" "$b\data\obs-plugins\milkdobs\" -Force -Recurse
  Run m3-smoke.txt beta @{Obs = $b }
  Grep beta '\[milkdobs\].*(loaded|projectM|stats|error|failed)|OBS 33\.1|memory leaks' 20
}
Test 'pkg' {
  & "$root\tools\package\New-Package.ps1" -BuildDir "$root\build-night-release" -ProjectMDir "$root\hosts\projectm\569b46e" 2>&1 |
    Select-Object -Last 12 | ForEach-Object { Note "  $_" }
  $tmp = "$Out\pkg-data"
  New-Item -ItemType Directory -Force "$tmp\milkdobs" | Out-Null
  $stage = "$root\build-night-release\package\stage\milkdobs"
  Copy-Item "$stage\data\*" "$tmp\milkdobs\" -Recurse -Force
  Run quit-only.txt pkg @{Obs = "$root\hosts\obs-33.0.3"; ExtraEnv = @{OBS_PLUGINS_PATH = "$stage\bin\64bit"; OBS_PLUGINS_DATA_PATH = $tmp } }
  Grep pkg 'module loaded|projectM|\[milkdobs\].*(error|failed)' 10
}
Test 't20' {
  Run t20-storm.txt t20 @{ExtraEnv = @{MILKDOBS_TEST_SEED = '20261221' }; TimeoutSeconds = 1700 }
  Judge t20 @("$h\summarize-t20.py", (Log t20))
}
# Wave 3 tests: -Only rack,lib,tex,dockstorm,m4,t24,t25,t25w,t50,t40,t20 (run into a new -Out folder)
Test 'rack' {
  New-Item -ItemType Directory -Force "$Out\rack-shots" | Out-Null
  $m = @{SecondWav = $click; ExtraEnv = @{MILKDOBS_TEST_SHOTS = "$Out\rack-shots" } }
  Run m6-rack.txt rack $m
  Run m6-rack-reopen.txt rackr ($m + @{KeepCollection = $true })
  Run m6-dock.txt dock $m
  foreach ($n in 'rack', 'rackr', 'dock') { Grep $n 'test: dock .*FAILED|OBS Stats|memory leaks|displays=|cue_previews' 8 }
}
Test 'lib' {
  New-Item -ItemType Directory -Force "$Out\lib-shots" | Out-Null
  Run m6-library.txt lib @{ExtraEnv = @{MILKDOBS_TEST_SHOTS = "$Out\lib-shots" } }
  Grep lib 'test: library .*FAILED|scanned \d+ presets|library: cue|memory leaks' 12
}
Test 'tex' {
  $tex = @{texture_source_uuid = '6d696c6b-646f-4273-8d75-736963000001' }
  Run m6-texture.txt tex @{Presets = "$h\presets\texture-input"; Wav = $clap; Settings = $tex }
  Run m6-texture.txt texu @{Presets = "$h\presets\steady"; Wav = $clap; Settings = $tex }
  foreach ($n in 'tex', 'texu') { Grep $n 'preset texture from|tex_in=|Saved screenshot' 8 }
}
Test 'm4' { Run m4-smoke.txt m4; Grep m4 'error|failed|memory leaks' 8 }
Test 't80' { # 2 h soak; run only by name
  if (-not $Only.Count) { return }
  Run t80-soak.txt t80 @{Sources = 3; Settings = @{auto_mode = 'hybrid'; selection = 'shuffle' }; TimeoutSeconds = 7800 }
  Judge t80 @("$h\summarize-host.py", 't80', (Log t80))
}
Test 'quit' { Run m6-cue-preview-quit.txt quit; Grep quit 'test: .*FAILED|test: resources|memory leaks' 8 }
# Overnight 2: -Only smoke,dock,t30,t31,t32,t33,t35,tex2,uni,dockstorm
Test 'smoke' { Run m3-smoke.txt smoke; Grep smoke '\[milkdobs\].*(loaded|error|failed)|memory leaks' 12 }
Test 'dock' {
  New-Item -ItemType Directory -Force "$Out\dock-shots" | Out-Null
  Run m6-dock.txt dock @{SecondWav = $click; ExtraEnv = @{MILKDOBS_TEST_SHOTS = "$Out\dock-shots" } }
  Grep dock 'test: dock .*FAILED|OBS Stats|memory leaks|displays=' 10
}
Test 't30' { # the script creates T30b, which must not exist yet
  Remove-Item "$obs\config\obs-studio\basic\scenes\T30b.json*" -ErrorAction SilentlyContinue
  Run m6-t30.txt t30 @{Sources = 12; Settings = @{quality = 25 }; MissingFilesCheck = $true; TimeoutSeconds = 400 }; Judge t30 @("$h\summarize-host.py", 't30', (Log t30)) }
Test 't31' { Run m6-t31.txt t31 @{Sources = 3 }; Judge t31 @("$h\summarize-host.py", 't31', (Log t31)) }
Test 't32' {
  Run m6-t32.txt t32 @{Sources = 4; Settings = @{quantize = 'bar' }; Presets = "$h\presets"; ExtraEnv = @{MILKDOBS_TEST_SLOW_CUE = 'grey:2500' } }
  Judge t32 @("$h\summarize-host.py", 't32', (Log t32))
}
Test 't33' { Run m6-t33.txt t33 @{Sources = 3; Settings = @{quantize = 'bar' } }; Judge t33 @("$h\summarize-host.py", 't33', (Log t33)) }
Test 't35' {
  & "$h\t35-gpu.ps1" -Obs $obs -Presets $pack -Wav $click -Out "$Out\t35" | Out-Null
  $csv = (Get-ChildItem "$Out\t35\gpu-*.csv" | Sort-Object Name | Select-Object -Last 1).FullName
  Judge t35 @("$h\summarize-host.py", 't35', (Log t35), $csv)
}
Test 'tex2' {
  $o = & pwsh -NoProfile -File "$h\app-fixes-texture.ps1" -Obs $obs -Out "$Out\tex2" 2>&1 | Out-String
  Note "  texture exit=$LASTEXITCODE`n$o"
}
Test 'uni' {
  $o = & pwsh -NoProfile -File "$h\app-fixes-unicode.ps1" -Obs $obs -Out "$Out\uni" -Wav $click 2>&1 | Out-String
  Note "  unicode exit=$LASTEXITCODE`n$o"
}
Note "== done $(Get-Date -Format HH:mm:ss)"
