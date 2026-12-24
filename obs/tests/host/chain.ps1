# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# One MilkDOBS as the texture source of another (docs/09 "The subject"). The first plays presets/chain, a picture that is
# red on the left and almost black on the right, and is hidden in the scene. The second plays presets/subject, which draws
# the subject's alpha as red and the picture's red as green. PASS: the left is yellow (light is the subject) and the right
# is black. Exit code 0 is PASS.
#
#   pwsh -File chain.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\chain
param(
  [Parameter(Mandatory)][string]$Obs,
  [Parameter(Mandatory)][string]$Out,
  [string]$Ffmpeg = 'D:\Dev\Hobby\MilkDOBS\hosts\template-stock\.deps\obs-deps-2025-07-11-x64\bin\ffmpeg.exe'
)
$ErrorActionPreference = 'Stop'
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
New-Item -ItemType Directory -Force $Out | Out-Null
$wav = Join-Path $Out 'tone.wav'
& $Ffmpeg -y -loglevel error -f lavfi -i 'sine=frequency=997:sample_rate=48000:duration=30' -ac 2 $wav
if ($LASTEXITCODE -ne 0) { throw 'ffmpeg failed' }
$start = Get-Date
$run = & (Join-Path $PSScriptRoot 'run-portable.ps1') -Obs $Obs -Script (Join-Path $PSScriptRoot 'subject-alpha.txt') `
  -Presets (Join-Path $PSScriptRoot 'presets\subject') -ChainPresets (Join-Path $PSScriptRoot 'presets\chain') -Wav $wav -Out $Out
$run | Format-List | Out-Host
if (-not $run.exited_cleanly) { throw 'OBS did not exit' }
$shots = @(Get-ChildItem (Join-Path $Obs 'captures') -Filter *.png | Where-Object LastWriteTime -ge $start)
if ($shots.Count -ne 1) { throw "expected 1 screenshot of this run, found $($shots.Count)" }
python -I (Join-Path $PSScriptRoot 'app-fixes-judge.py') subject $shots[0].FullName
exit $LASTEXITCODE
