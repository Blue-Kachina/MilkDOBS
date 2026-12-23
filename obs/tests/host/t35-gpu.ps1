# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# docs/11 T35: runs m6-t35.txt through run-portable.ps1 and samples, about once a second, the 3D engine use of that
# portable OBS and of the desktop compositor (dwm), which puts the dock's pictures on screen. Writes gpu-<stamp>.csv
# into -Out. Only the OBS started from -Obs is read: never the installed one.
param(
  [Parameter(Mandatory)][string]$Obs,
  [Parameter(Mandatory)][string]$Presets,
  [Parameter(Mandatory)][string]$Wav,
  [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'
$Obs = (Resolve-Path $Obs).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$exe = Join-Path $Obs 'bin\64bit\obs64.exe'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$csv = Join-Path $Out "gpu-$stamp.csv"
'time,obs,dwm' | Set-Content -Encoding ascii $csv
$run = @('-NoProfile', '-File', "`"$PSScriptRoot\run-portable.ps1`"", '-Obs', "`"$Obs`"", '-Script',
  "`"$PSScriptRoot\m6-t35.txt`"", '-Presets', "`"$((Resolve-Path $Presets).Path)`"", '-Wav',
  "`"$((Resolve-Path $Wav).Path)`"", '-Out', "`"$Out`"", '-Sources', '8', '-TimeoutSeconds', '420')
$runner = Start-Process pwsh -ArgumentList $run -PassThru -NoNewWindow
while (-not $runner.HasExited) {
  $mine = @(Get-Process obs64 -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe })
  if ($mine.Count -ne 1) { Start-Sleep -Milliseconds 500; continue }
  $dwm = @(Get-Process dwm -ErrorAction SilentlyContinue | ForEach-Object Id)
  try {
    $samples = (Get-Counter '\GPU Engine(*engtype_3D)\Utilization Percentage').CounterSamples
  } catch { continue } # a process that ended while it was being counted
  $obsUse = 0.0; $dwmUse = 0.0
  foreach ($s in $samples) {
    if ($s.InstanceName -notmatch '^pid_(\d+)_') { continue }
    $processId = [int]$Matches[1]
    if ($processId -eq $mine[0].Id) { $obsUse += $s.CookedValue } elseif ($dwm -contains $processId) { $dwmUse += $s.CookedValue }
  }
  [string]::Format([cultureinfo]::InvariantCulture, '{0:HH:mm:ss.fff},{1:f2},{2:f2}', (Get-Date), $obsUse, $dwmUse) |
    Add-Content -Encoding ascii $csv
}
"gpu samples: $csv"
exit $runner.ExitCode
