# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs the M2 evidence set one after another (never in parallel: they share the GPU):
#   baseline 500-switch storm, deck 500-switch storm, T22, T23. Outputs go to -Out (git-ignored).
param(
  [Parameter(Mandatory)][string]$Bench,      # path to mdo-bench.exe
  [Parameter(Mandatory)][string]$Projectm,   # path to the patched projectM-4.dll
  [Parameter(Mandatory)][string]$Presets,    # preset pack directory
  [Parameter(Mandatory)][string]$Textures,
  [Parameter(Mandatory)][string]$Wav,
  [Parameter(Mandatory)][string]$T23Preset,
  [Parameter(Mandatory)][string]$Out,
  [int]$Switches = 500, [int]$IntervalMs = 600, [string]$Size = '1920x1080'
)
New-Item -ItemType Directory -Force $Out | Out-Null
$common = @('--projectm', $Projectm, '--presets', $Presets, '--textures', $Textures, '--wav', $Wav, '--size', $Size)
function Step($name, $extra) {
  $start = Get-Date
  & $Bench @common @extra 2>&1 | Tee-Object -FilePath "$Out\console-$name.txt" | Out-Null
  "$name exit=$LASTEXITCODE seconds=$([int]((Get-Date) - $start).TotalSeconds)" | Tee-Object -FilePath "$Out\steps.txt" -Append
}
Step 'baseline' @('--mode', 'baseline', '--out', "$Out\baseline", '--switches', $Switches, '--interval-ms', $IntervalMs)
Step 'deck'     @('--mode', 'deck',     '--out', "$Out\deck",     '--switches', $Switches, '--interval-ms', $IntervalMs)
Step 't22'      @('--mode', 't22',      '--out', "$Out\t22",      '--compiles', 200)
Step 't23'      @('--mode', 't23',      '--out', "$Out\t23",      '--t23-preset', $T23Preset, '--iterations', 1000, '--threads', 8)
"done" | Out-File "$Out\DONE.txt"
