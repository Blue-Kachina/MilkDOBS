# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# PLAN.md section 5: memory runs A, B and C, one after the other, in hosts/obs-33.0.3-s22.
# About 65 minutes. Judges memory only. Results in hosts/night-runs/mem.
$ErrorActionPreference = 'Continue'
$root = 'D:\Dev\Hobby\MilkDOBS'
$h = "$root\obs\tests\host"
$run = "$root\records\overnight\2026-12-22\host"
$out = "$root\hosts\night-runs\mem"
$pack = 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop' # read only
$common = @{ Obs = "$root\hosts\obs-33.0.3-s22"; Presets = $pack; Wav = "$root\hosts\m3-runs\click-128.wav" }
New-Item -ItemType Directory -Force $out | Out-Null
function Run($name, $script, [hashtable]$more) {
  $a = @{} + $common; foreach ($k in $more.Keys) { $a[$k] = $more[$k] }
  "== $name $(Get-Date -Format HH:mm:ss)"
  & "$h\run-portable.ps1" @a -Script "$run\$script" -Out "$out\$name" | Format-List | Out-String
}
Run 'A' 'mem-takes.txt' @{ TimeoutSeconds = 1800 }
Run 'B' 'mem-idle.txt' @{ TimeoutSeconds = 1600; Settings = @{ auto_mode = 'manual' } }
Run 'C' 'mem-idle.txt' @{ TimeoutSeconds = 1600; NoVisualizer = $true }
"== done $(Get-Date -Format HH:mm:ss)"
