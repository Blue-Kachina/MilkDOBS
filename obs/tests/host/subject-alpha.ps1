# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Does a source's own transparency reach a preset as the alpha of sampler_subject (docs/09 "The subject")? Plays a video
# whose left half is opaque red and whose right half is see-through, through presets/subject, which draws the alpha as red
# and the picture's red as green. PASS: the left is yellow and the right is black. Were the alpha lost, the left would be
# green. Exit code 0 is PASS.
#
#   pwsh -File subject-alpha.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\subject
param(
  [Parameter(Mandatory)][string]$Obs,
  [Parameter(Mandatory)][string]$Out,
  [string]$Ffmpeg = 'D:\Dev\Hobby\MilkDOBS\hosts\template-stock\.deps\obs-deps-2025-07-11-x64\bin\ffmpeg.exe'
)
$ErrorActionPreference = 'Stop'
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
New-Item -ItemType Directory -Force $Out | Out-Null
$video = Join-Path $Out 'half.mov'
& $Ffmpeg -y -loglevel error -f lavfi -i 'color=c=0xFF0000:s=640x720:r=30:d=30,format=rgba' `
  -f lavfi -i 'color=c=black@0.0:s=640x720:r=30:d=30,format=rgba' -f lavfi -i 'sine=frequency=997:sample_rate=48000:duration=30' `
  -filter_complex '[0][1]hstack,format=argb[v]' -map '[v]' -map '2:a' -c:v qtrle -c:a pcm_s16le -ac 2 $video
if ($LASTEXITCODE -ne 0) { throw 'ffmpeg failed' }
$start = Get-Date
$run = & (Join-Path $PSScriptRoot 'run-portable.ps1') -Obs $Obs -Script (Join-Path $PSScriptRoot 'subject-alpha.txt') `
  -Presets (Join-Path $PSScriptRoot 'presets\subject') -Wav $video -Out $Out `
  -Settings @{ texture_source_uuid = '6d696c6b-646f-4273-8d75-736963000001' } # the media source 'Music'
$run | Format-List | Out-Host
if (-not $run.exited_cleanly) { throw 'OBS did not exit' }
$shots = @(Get-ChildItem (Join-Path $Obs 'captures') -Filter *.png | Where-Object LastWriteTime -ge $start)
if ($shots.Count -ne 1) { throw "expected 1 screenshot of this run, found $($shots.Count)" }
python -I (Join-Path $PSScriptRoot 'app-fixes-judge.py') subject $shots[0].FullName
exit $LASTEXITCODE
