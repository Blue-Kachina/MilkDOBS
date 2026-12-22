# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The M2 T20-bench set at the spec pace (docs/11 T20: switches 2 s apart), run one after another on a quiet machine:
#   deck-2s       deck mode, 500 switches, 2000 ms, seed 1
#   deck-2s-nots  the same with the GPU timestamp queries off (--no-gpu-timestamps)
#   deck-2s-slack1 the same with one frame of delivery slack (--delivery-slack 1: +16.7 ms latency, M2 finding 3e)
#   multi3-2s     3 sources, switches aligned to the same instant, 300 switches each, 2000 ms, seed 1
#   baseline-2s   baseline mode (load on the render thread), 150 switches, 2000 ms: shows the test is sensitive
# Output: records/traces/m2-overnight-<Name>/<run>/ (git-ignored), plus runs.jsonl with one JSON line per run.
#
# The script refuses to start unless the machine is idle (no build, OBS or benchmark processes; GPU and CPU quiet).
# One failed or hung run is recorded and the sequence carries on.
#
# usage:  pwsh -ExecutionPolicy Bypass -File tools\mdo-bench\run-overnight.ps1 [-Name night1]
#         (PowerShell 7: Windows PowerShell 5 on this machine lacks Get-FileHash and aborts at the environment record)
#         -Smoke                 every run with -SmokeSwitches switches (functional check only, not qualifying data)
#         -Only deck-2s,multi3-2s  run a subset
#         -SkipIdleCheck         do not refuse a busy machine (marks every result idle_check=skipped: not qualifying)
param(
  [string]$Name = (Get-Date -Format 'yyyy-MM-dd-HHmm'),
  [string]$Bench = (Join-Path $PSScriptRoot '..\..\build-clean\tools\mdo-bench\mdo-bench.exe'),
  [string]$Projectm = 'D:\Dev\Hobby\MilkDOBS\hosts\projectm\569b46e\bin\projectM-4.dll',
  [string]$Presets = 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop',
  [string]$Textures = 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Textures',
  [string]$Wav = 'D:\Dev\Hobby\MilkDAWp2\fixtures\four_on_the_floor\audio.wav',
  [string]$TracesRoot = (Join-Path $PSScriptRoot '..\..\records\traces'),
  [string]$Size = '1920x1080',
  [string[]]$Only = @(),
  [switch]$Smoke,
  [int]$SmokeSwitches = 4,
  [switch]$SkipIdleCheck,
  [double]$MaxGpuUtil = 10,   # percent, average over the sample window
  [double]$MaxCpuUtil = 20,   # percent, average over the sample window
  [int]$IdleSampleSeconds = 10
)
$ErrorActionPreference = 'Stop'

# ---------------------------------------------------------------- the runs
$runs = @(
  @{ name = 'deck-2s';      args = @('--mode', 'deck', '--switches', 500, '--interval-ms', 2000, '--seed', 1); switches = 500; interval = 2000 },
  @{ name = 'deck-2s-nots'; args = @('--mode', 'deck', '--switches', 500, '--interval-ms', 2000, '--seed', 1, '--no-gpu-timestamps'); switches = 500; interval = 2000 },
  @{ name = 'deck-2s-slack1'; args = @('--mode', 'deck', '--switches', 500, '--interval-ms', 2000, '--seed', 1, '--delivery-slack', 1); switches = 500; interval = 2000 },
  @{ name = 'multi3-2s';   args = @('--mode', 'multi', '--sources', 3, '--align-switches', '--switches', 300, '--interval-ms', 2000, '--seed', 1); switches = 300; interval = 2000 },
  @{ name = 'baseline-2s';  args = @('--mode', 'baseline', '--switches', 150, '--interval-ms', 2000, '--seed', 1); switches = 150; interval = 2000 }
)
if ($Only.Count -gt 0) {
  # Accept both -Only a,b and -Only 'a,b' (the latter arrives as one string through powershell -File).
  $wanted = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  $unknown = @($wanted | Where-Object { $_ -notin $runs.name })
  if ($unknown.Count -gt 0) { Write-Error "unknown run(s): $($unknown -join ', '); known: $($runs.name -join ', ')" }
  $runs = @($runs | Where-Object { $_.name -in $wanted })
}
if ($Smoke) {
  foreach ($r in $runs) {
    $i = [array]::IndexOf($r.args, '--switches')
    $r.args[$i + 1] = $SmokeSwitches
    $r.switches = $SmokeSwitches
  }
  $Name = "$Name-smoke"
}

# ---------------------------------------------------------------- inputs
foreach ($p in @($Bench, $Projectm, $Wav)) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { Write-Error "missing file: $p" }
}
foreach ($p in @($Presets, $Textures)) {
  if (-not (Test-Path -LiteralPath $p -PathType Container)) { Write-Error "missing folder: $p" }
}
$Bench = (Resolve-Path -LiteralPath $Bench).Path
$TracesRoot = [System.IO.Path]::GetFullPath($TracesRoot)

# ---------------------------------------------------------------- idle check
# Processes that mean someone else is compiling, testing, streaming or benchmarking.
# (mspdbsrv and vctip are left out on purpose: they linger idle for minutes after a build; the CPU check covers real load.)
$busyNames = @('cl', 'link', 'lib', 'ninja', 'cmake', 'ctest', 'msbuild', 'clang', 'clang-cl', 'lld-link', 'obs64', 'obs32',
  'mdo-bench', 'mdo-probe', 'milkdobs_core_tests', 'milkdobs_engine_tests', 'vcpkg')

function Get-BusyProcesses {
  @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $busyNames -contains $_.ProcessName.ToLowerInvariant() } |
    ForEach-Object { "$($_.ProcessName)($($_.Id))" })
}

function Get-GpuUtilSamples([int]$seconds) {
  $smi = Get-Command nvidia-smi -ErrorAction SilentlyContinue
  if ($smi) {
    $values = @()
    for ($i = 0; $i -lt $seconds; $i++) {
      $line = & $smi.Source --query-gpu=utilization.gpu --format=csv,noheader,nounits 2>$null | Select-Object -First 1
      if ($line -match '^\s*(\d+)') { $values += [double]$Matches[1] }
      Start-Sleep -Seconds 1
    }
    return @{ source = 'nvidia-smi'; values = $values }
  }
  try {
    $samples = Get-Counter '\GPU Engine(*engtype_3D)\Utilization Percentage' -SampleInterval 1 -MaxSamples $seconds -ErrorAction Stop
    $values = @($samples | ForEach-Object { ($_.CounterSamples | Measure-Object CookedValue -Sum).Sum })
    return @{ source = 'perfcounter-3D'; values = $values }
  } catch {
    return @{ source = 'unavailable'; values = @() }
  }
}

function Get-CpuUtilSamples([int]$seconds) {
  $values = @()
  for ($i = 0; $i -lt $seconds; $i++) {
    $load = (Get-CimInstance Win32_Processor -ErrorAction SilentlyContinue | Measure-Object LoadPercentage -Average).Average
    if ($null -ne $load) { $values += [double]$load }
    Start-Sleep -Seconds 1
  }
  $values
}

function Test-Idle([int]$seconds) {
  $reasons = @()
  $busy = Get-BusyProcesses
  if ($busy.Count -gt 0) { $reasons += "busy processes: $($busy -join ', ')" }
  $gpu = Get-GpuUtilSamples $seconds
  $gpuAvg = if ($gpu.values.Count -gt 0) { ($gpu.values | Measure-Object -Average).Average } else { $null }
  if ($null -eq $gpuAvg) { $reasons += "GPU utilisation could not be read ($($gpu.source))" }
  elseif ($gpuAvg -gt $MaxGpuUtil) { $reasons += ('GPU busy: {0:N1}% average over {1} s (limit {2}%)' -f $gpuAvg, $seconds, $MaxGpuUtil) }
  $cpu = @(Get-CpuUtilSamples ([math]::Min($seconds, 5)))
  $cpuAvg = if ($cpu.Count -gt 0) { ($cpu | Measure-Object -Average).Average } else { $null }
  if ($null -ne $cpuAvg -and $cpuAvg -gt $MaxCpuUtil) { $reasons += ('CPU busy: {0:N1}% average (limit {1}%)' -f $cpuAvg, $MaxCpuUtil) }
  @{ idle = ($reasons.Count -eq 0); reasons = $reasons; gpu_avg = $gpuAvg; gpu_source = $gpu.source; cpu_avg = $cpuAvg }
}

$idleCheck = 'skipped'
if (-not $SkipIdleCheck) {
  Write-Host "Checking that the machine is idle ($IdleSampleSeconds s)..."
  $state = Test-Idle $IdleSampleSeconds
  if (-not $state.idle) {
    Write-Host ''
    Write-Host 'NOT IDLE - nothing was run. The T20 storms need a quiet machine (other work skews the repeat counts):' -ForegroundColor Red
    foreach ($r in $state.reasons) { Write-Host "  - $r" -ForegroundColor Red }
    Write-Host 'Wait until builds, OBS and other benchmarks have finished, then run this again.'
    Write-Host '(-SkipIdleCheck runs anyway, but its results are marked idle_check=skipped and do not qualify.)'
    exit 3
  }
  $idleCheck = ('passed gpu_avg={0:N1}% ({1}) cpu_avg={2:N1}%' -f $state.gpu_avg, $state.gpu_source, $state.cpu_avg)
  Write-Host "Idle: $idleCheck"
}

# ---------------------------------------------------------------- output folder
$outRoot = Join-Path $TracesRoot "m2-overnight-$Name"
if (Test-Path -LiteralPath $outRoot) { $outRoot = "$outRoot-$(Get-Date -Format 'HHmmss')" } # never overwrite evidence
New-Item -ItemType Directory -Force $outRoot | Out-Null
$jsonl = Join-Path $outRoot 'runs.jsonl'
$steps = Join-Path $outRoot 'steps.txt'

# Environment record (docs/11: note overlays and recorders, the known stutter causes on this machine).
$envLines = @("date: $(Get-Date -Format o)", "idle_check: $idleCheck", "smoke: $([bool]$Smoke)")
$benchItem = Get-Item -LiteralPath $Bench
$envLines += "bench: $Bench (written $($benchItem.LastWriteTime.ToString('o')), sha256 $((Get-FileHash -LiteralPath $Bench -Algorithm SHA256).Hash))"
$envLines += "projectm: $Projectm (sha256 $((Get-FileHash -LiteralPath $Projectm -Algorithm SHA256).Hash))"
$envLines += "presets: $Presets", "textures: $Textures", "wav: $Wav", "size: $Size"
$smiCmd = Get-Command nvidia-smi -ErrorAction SilentlyContinue
if ($smiCmd) { $envLines += "gpu: $(& $smiCmd.Source --query-gpu=name,driver_version --format=csv,noheader 2>$null)" }
$overlay = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -match 'NVIDIA Overlay|nvsphelper|NVIDIA Share|GameBar|^obs' } | ForEach-Object { $_.ProcessName } | Sort-Object -Unique)
$envLines += "overlay_or_recorder_processes: $($overlay -join ', ')"
$envLines | Set-Content -Encoding ASCII (Join-Path $outRoot 'env.txt')
$envLines | ForEach-Object { Write-Host $_ }

# ---------------------------------------------------------------- helpers
function Format-Arg([string]$a) {
  if ($a -eq '') { return '""' }
  if ($a -notmatch '[\s"]') { return $a }
  # Windows command-line quoting: double the backslashes that precede a quote or the closing quote.
  $escaped = [regex]::Replace($a, '(\\*)"', { param($m) ($m.Groups[1].Value * 2) + '\"' })
  $escaped = [regex]::Replace($escaped, '(\\+)$', { param($m) $m.Groups[1].Value * 2 })
  return '"' + $escaped + '"'
}

function Read-Summary([string]$path) {
  $kv = @{}
  if (-not (Test-Path -LiteralPath $path)) { return $kv }
  foreach ($line in Get-Content -LiteralPath $path) {
    if ($line -match '^([^:]+):\s(.*)$') { $kv[$Matches[1]] = $Matches[2] }
  }
  $kv
}

function Get-Int($kv, [string]$key) {
  if ($kv.ContainsKey($key) -and $kv[$key] -match '^\s*(\d+)') { return [int64]$Matches[1] }
  $null
}

function Get-Stat($kv, [string]$key, [string]$field) {
  if ($kv.ContainsKey($key) -and $kv[$key] -match "(?:^|\s)$field=([-\d.]+)") { return [double]$Matches[1] }
  $null
}

$common = @('--projectm', $Projectm, '--presets', $Presets, '--textures', $Textures, '--wav', $Wav, '--size', $Size)
$failedRuns = 0

# ---------------------------------------------------------------- the sequence
foreach ($run in $runs) {
  $runDir = Join-Path $outRoot $run.name
  New-Item -ItemType Directory -Force $runDir | Out-Null
  $busyBefore = Get-BusyProcesses
  $argLine = (@($common + $run.args + @('--out', $runDir)) | ForEach-Object { Format-Arg ([string]$_) }) -join ' '
  # Expected length: the storm itself plus corpus scan, first loads and the 3 s warm-up; allow a generous margin.
  $expectedS = [double]$run.switches * $run.interval / 1000.0 + 120
  $timeoutS = [int]($expectedS * 1.5 + 600)
  Write-Host ''
  Write-Host "=== $($run.name): about $([int]$expectedS) s (timeout $timeoutS s)"
  $stdout = Join-Path $outRoot "console-$($run.name).txt"
  $stderr = Join-Path $outRoot "console-$($run.name)-stderr.txt"
  $start = Get-Date
  $exit = $null
  $timedOut = $false
  $launchError = $null
  try {
    $proc = Start-Process -FilePath $Bench -ArgumentList $argLine -NoNewWindow -PassThru `
      -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $null = $proc.Handle # without this, ExitCode stays empty for Start-Process -PassThru (a known PowerShell quirk)
    if (-not $proc.WaitForExit($timeoutS * 1000)) {
      $timedOut = $true
      try { $proc.Kill() } catch { }
      $proc.WaitForExit(30000) | Out-Null
    } else {
      $proc.WaitForExit() # flushes the redirected streams
    }
    $exit = $proc.ExitCode
  } catch {
    $launchError = $_.Exception.Message
  }
  $seconds = [int]((Get-Date) - $start).TotalSeconds

  $mode = $run.args[[array]::IndexOf($run.args, '--mode') + 1]
  $kv = Read-Summary (Join-Path $runDir "summary-$mode.txt")
  $total = Get-Int $kv 'repeats'
  $heavy = Get-Int $kv 'repeats_explained_by_slow_render'
  $gpuHeavy = Get-Int $kv 'repeats_explained_by_slow_gpu'
  $perSource = @()
  if ($mode -eq 'multi') {
    for ($s = 0; $kv.ContainsKey("source$s.repeats"); $s++) {
      $perSource += [ordered]@{
        source = $s
        repeats = Get-Int $kv "source$s.repeats"
        heavy = Get-Int $kv "source$s.repeats_explained_by_slow_render"
        gpu_heavy = Get-Int $kv "source$s.repeats_explained_by_slow_gpu"
        unexplained = Get-Int $kv "source$s.repeats_UNEXPLAINED"
        longest_run = Get-Int $kv "source$s.longest_repeat_run_ticks"
      }
    }
  }
  $ok = ($null -eq $launchError) -and (-not $timedOut) -and ($exit -eq 0) -and ($null -ne $total)
  if (-not $ok) {
    $failedRuns++
    if ($null -eq $launchError -and (Test-Path -LiteralPath $stderr)) {
      $tail = Get-Content -LiteralPath $stderr -Tail 1
      $launchError = if ($timedOut) { "timed out after $timeoutS s; killed. stderr: $tail" } else { "stderr: $tail" }
    }
  }
  $result = [ordered]@{
    run = $run.name
    ok = $ok
    exit = $exit
    timed_out = $timedOut
    error = $launchError
    seconds = $seconds
    idle_check = $idleCheck
    busy_before = ($busyBefore -join ' ')
    switch_ok = Get-Int $kv 'switch_ok'
    switch_failed_presets = Get-Int $kv 'switch_failed_presets'
    ticks = Get-Int $kv 'ticks_measured'
    repeats_total = $total
    repeats_heavy = $heavy
    repeats_gpu_heavy = $gpuHeavy
    # What T20 counts (docs/11): neither CPU- nor GPU-heavy. Not comparable with results before 21 Dec 2026's rule.
    repeats_non_heavy = if ($null -ne $total -and $null -ne $heavy) { $total - $heavy - [int]$gpuHeavy } else { $null }
    repeats_during_load = Get-Int $kv 'repeats_while_live_deck_loading'
    repeats_unexplained = Get-Int $kv 'repeats_UNEXPLAINED'
    repeats_unexplained_near_load = Get-Int $kv 'repeats_unexplained_within_500ms_of_a_load'
    longest_run = Get-Int $kv 'longest_repeat_run_ticks'
    take_ready_p99_ms = Get-Stat $kv 'take_ready_ms(ideal~50)' 'p99'
    take_ready_max_ms = Get-Stat $kv 'take_ready_ms(ideal~50)' 'max'
    frame_age_p99_ticks = Get-Stat $kv 'frame_age_ticks' 'p99'
    live_frame_p99_ms = Get-Stat $kv 'deck_frame_ms' 'p99'
    gpu_timestamps = $kv['gpu_timestamps']
    delivery_slack_frames = Get-Int $kv 'delivery_slack_frames'
    slack_reserve_draws = Get-Int $kv 'slack_reserve_draws'
    slack_reserve_depleted_ticks = Get-Int $kv 'slack_reserve_depleted_ticks'
    frame_age_p50_ticks = Get-Stat $kv 'frame_age_ticks' 'p50'
  }
  if ($mode -eq 'multi') {
    $result['repeats_unexplained_near_any_source_load'] = Get-Int $kv 'repeats_unexplained_within_500ms_of_any_source_load'
    $result['ticks_with_repeats_on_2plus_sources'] = Get-Int $kv 'ticks_with_repeats_on_2plus_sources'
    $result['per_source'] = $perSource
  }
  $json = $result | ConvertTo-Json -Compress -Depth 4
  Add-Content -LiteralPath $jsonl -Value $json -Encoding ASCII
  "$($run.name) ok=$ok exit=$exit timed_out=$timedOut seconds=$seconds" | Add-Content -LiteralPath $steps -Encoding ASCII
  Write-Host $json
}

"done $(Get-Date -Format o) failed_runs=$failedRuns" | Set-Content -Encoding ASCII (Join-Path $outRoot 'DONE.txt')
Write-Host ''
Write-Host "Results: $outRoot (runs.jsonl has one line per run)"
if ($failedRuns -gt 0) { exit 1 }
exit 0
