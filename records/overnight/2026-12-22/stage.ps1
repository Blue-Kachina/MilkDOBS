# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Stages the main checkout's Release build (build-night-release) into one PORTABLE OBS, then clears
# MILKDOBS_STAGE_DIR again so later builds cannot stage by accident.
param([Parameter(Mandatory)][string]$Obs)
$ErrorActionPreference = 'Stop'
$root = 'D:\Dev\Hobby\MilkDOBS'
$Obs = (Resolve-Path $Obs).Path
if (-not $Obs.StartsWith("$root\hosts\") -or -not (Test-Path "$Obs\portable_mode.txt")) { throw "$Obs is not a portable OBS under hosts/" }
$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
$lines = cmd /c "`"$vcvars`" -vcvars_ver=14.38 >nul && set"
foreach ($line in $lines) { if ($line -match '^([^=]+)=(.*)$') { Set-Item -LiteralPath "env:$($Matches[1])" -Value $Matches[2] } }
$build = "$root\build-night-release"
$fwd = { param($p) $p.Replace('\', '/') }
try {
  cmake -S $root -B $build "-DMILKDOBS_STAGE_DIR=$(& $fwd $Obs)" "-DMILKDOBS_PROJECTM_DLL=$(& $fwd "$root\hosts\projectm\569b46e\bin\projectM-4.dll")" | Out-Null
  if ($LASTEXITCODE -ne 0) { throw 'configure failed' }
  cmake --build $build --target milkdobs_stage
  if ($LASTEXITCODE -ne 0) { throw 'stage failed' }
} finally {
  cmake -S $root -B $build '-DMILKDOBS_STAGE_DIR=' '-DMILKDOBS_PROJECTM_DLL=' | Out-Null
}
Get-FileHash "$Obs\obs-plugins\64bit\milkdobs.dll" | ForEach-Object { "staged $($_.Hash.Substring(0,12)) into $Obs" }
