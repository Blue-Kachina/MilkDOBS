# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Does a preset load from a folder with a non-ASCII name? Makes such a folder (umlaut, a symbol and Japanese, which no
# single ANSI code page holds) with two presets, one of them in a folder inside it, and runs app-fixes-unicode.txt.
# About 30 s of OBS. The pass rule is at the top of app-fixes-judge.py; exit code 0 is PASS.
# This file stays ASCII: the names are built from code points.
#
#   pwsh -File app-fixes-unicode.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3 `
#     -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\unicode -Wav D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav
param(
  [Parameter(Mandatory)][string]$Obs,
  [Parameter(Mandatory)][string]$Out,
  [Parameter(Mandatory)][string]$Wav
)
$ErrorActionPreference = 'Stop'
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)

$folder = Join-Path $Out ('presets Gr' + [char]0x00FC + 'n ' + [char]0x2728 + ' ' + [char]0x65E5 + [char]0x672C)
$inner = Join-Path $folder ('' + [char]0x65E5 + [char]0x672C)
New-Item -ItemType Directory -Force $inner | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'presets\colour\quadrants.milk') `
  (Join-Path $folder ('Gl' + [char]0x00FC + 'hen ' + [char]0x2728 + '.milk'))
Copy-Item (Join-Path $PSScriptRoot 'presets\steady\grey.milk') (Join-Path $inner ('' + [char]0x6CE2 + '.milk'))

$run = & (Join-Path $PSScriptRoot 'run-portable.ps1') -Obs $Obs -Script (Join-Path $PSScriptRoot 'app-fixes-unicode.txt') `
  -Presets $folder -Wav $Wav -Out $Out
$run | Format-List | Out-Host
if (-not $run.exited_cleanly) { throw 'OBS did not exit' }
python -I (Join-Path $PSScriptRoot 'app-fixes-judge.py') unicode $run.log
exit $LASTEXITCODE
