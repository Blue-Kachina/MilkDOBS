# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The 17-minute stand-in for T80 (status/fix-soak.md), run against whatever is staged in the portable OBS.
param([Parameter(Mandatory)][string]$Name)
$root = 'D:\Dev\Hobby\MilkDOBS'
$h = "$root\build-ws\fix-soak\obs\tests\host"
$out = "$root\hosts\night-runs\soak\$Name"
$src = 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop' # read only
if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'an obs64 is already running' }
New-Item -ItemType Directory -Force "$out\presets" | Out-Null
@('Fractal\Horizon Mirror\suksma - my health fades and the universe laughs.milk'
  'Waveform\Spectrum\suksma - n19 3 layer overlap opt 3 flx nz+ loqo open source eqology.milk'
  'Sparkle\Explosions\yin - 100 - Through the ether qansre phevre nz+ if love is so important, maybe we should show it.milk'
  'Drawing\Liquid\suksma - fiShbRaiN - witchcraft (phugly shame on remix) - darning kneedless - biglet.milk'
  'Drawing\Liquid\dumpling antler melon sage - flexi is cooler than all of us combined into slurry ap3+ roam2.milk'
  'Drawing\Explosions Mirror\pissed off at anger nz+ er4Shi2Ba1 yi2Hou4.milk'
  'Drawing\Liquid\catch 333 magick bone spurs suck.milk'
  'Geometric\Wire Circles\EoS - sarc_phat_remix_v4.milk'
  'Drawing\Growth\Flexi - wave function collapse - majorly dickless nz+.milk'
  'Fractal\Lattice Mirror\beta106i - Eruption (Organic Lattice).milk'
  'Supernova\Radiate\173.milk') | ForEach-Object { Copy-Item -LiteralPath "$src\$_" "$out\presets" -ErrorAction Stop }
$r = & "$h\run-portable.ps1" -Obs "$root\hosts\obs-33.0.3-m3" -Script "$h\t80-short.txt" -Presets "$out\presets" `
  -Wav "$root\hosts\m3-runs\click-128.wav" -Out $out -Sources 3 -Settings @{auto_mode = 'hybrid'; selection = 'shuffle' } -TimeoutSeconds 1200
$r | Format-List
python -I "$h\summarize-t20.py" $r.log
