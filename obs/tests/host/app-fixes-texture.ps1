# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Which way up is the preset texture (docs/09 "OBS sources as preset textures")? Makes a video with a different colour
# in each quarter, plays it in the media source, gives it to the strip as texture_source_uuid and shows it with
# presets/texture-input, which only draws sampler_video. About 25 s of OBS. The pass rule is at the top of
# app-fixes-judge.py; exit code 0 is PASS.
#
#   pwsh -File app-fixes-texture.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 `
#     -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\texture
param(
  [Parameter(Mandatory)][string]$Obs,
  [Parameter(Mandatory)][string]$Out,
  [string]$Ffmpeg = 'D:\Dev\Hobby\MilkDOBS\hosts\template-stock\.deps\obs-deps-2025-07-11-x64\bin\ffmpeg.exe'
)
$ErrorActionPreference = 'Stop'
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
New-Item -ItemType Directory -Force $Out | Out-Null

# Red | green over blue | white, with a tone so the strip has audio.
$video = Join-Path $Out 'quarters.mkv'
$inputs = foreach ($colour in '0xFF0000', '0x00FF00', '0x0000FF', '0xFFFFFF') {
  '-f'; 'lavfi'; '-i'; "color=c=${colour}:s=640x360:r=30:d=60"
}
& $Ffmpeg -y -loglevel error @inputs -f lavfi -i 'sine=frequency=997:sample_rate=48000:duration=60' `
  -filter_complex '[0][1]hstack[top];[2][3]hstack[bottom];[top][bottom]vstack,format=yuv420p[v]' `
  -map '[v]' -map '4:a' -c:v ffv1 -c:a pcm_s16le -ac 2 $video
if ($LASTEXITCODE -ne 0) { throw 'ffmpeg failed' }

$start = Get-Date
$run = & (Join-Path $PSScriptRoot 'run-portable.ps1') -Obs $Obs -Script (Join-Path $PSScriptRoot 'm6-texture.txt') `
  -Presets (Join-Path $PSScriptRoot 'presets\texture-input') -Wav $video -Out $Out `
  -Settings @{ texture_source_uuid = '6d696c6b-646f-4273-8d75-736963000001' } # the media source 'Music'
$run | Format-List | Out-Host
if (-not $run.exited_cleanly) { throw 'OBS did not exit' }
$shots = @(Get-ChildItem (Join-Path $Obs 'captures') -Filter *.png | Where-Object LastWriteTime -ge $start |
    Sort-Object LastWriteTime, Name)
if ($shots.Count -ne 2) { throw "expected 2 screenshots of this run, found $($shots.Count)" }
python -I (Join-Path $PSScriptRoot 'app-fixes-judge.py') texture $run.log $shots[0].FullName $shots[1].FullName
exit $LASTEXITCODE
