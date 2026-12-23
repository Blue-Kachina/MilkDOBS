# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes the presets and textures that the Windows installer offers (docs/09 "Packaging"):
#
#   <OutDir>/Presets/Cream of the CrOBS/   projectM's "Cream of the Crop" as .milkdobs, with its LICENSE.md and README.md
#   <OutDir>/Presets/Cream of the CrOBS/MilkDOBS Originals/   from presets/ in this tree
#   <OutDir>/Textures/                     the MilkDrop texture pack
#
# The two packs are GitHub archives of a pinned commit, checked against their SHA-256; the pins are MilkDAWp2's. An
# archive that is already in -Downloads is used from there, and is checked all the same.
#
# Keep -OutDir short: the longest path below it is 206 characters, and Windows stops at 259.
param(
  [Parameter(Mandatory)][string]$Converter, # mdo-convert.exe
  [Parameter(Mandatory)][string]$OutDir,
  [Parameter(Mandatory)][string]$Downloads
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'PackageLib.ps1')
$tree = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Converter = (Resolve-Path -LiteralPath $Converter).Path
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
$pack = Join-Path $OutDir 'Presets\Cream of the CrOBS'
$textures = Join-Path $OutDir 'Textures'
$source = Join-Path $OutDir '_source' # as fetched; removed at the end
New-Item -ItemType Directory -Force $OutDir, $Downloads | Out-Null

function Expand-Pinned([string]$Repo, [string]$Commit, [string]$Sha256, [string]$To) {
  $archive = Join-Path $Downloads "$Repo-$Commit.tar.gz"
  if (-not (Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest "https://github.com/projectM-visualizer/$Repo/archive/$Commit.tar.gz" -OutFile "$archive.part"
    Move-Item -LiteralPath "$archive.part" -Destination $archive
  }
  $hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash
  if ($hash -ne $Sha256) { throw "$archive has SHA-256 $hash, not the pinned $Sha256" }
  New-Item -ItemType Directory -Force $To | Out-Null
  # Without the archive's top folder, whose long name would push the longest paths past Windows' limit.
  & (Join-Path $env:SystemRoot 'System32\tar.exe') -xf $archive -C $To --strip-components=1
  if ($LASTEXITCODE -ne 0) { throw "$archive could not be unpacked" }
}

foreach ($old in $pack, $textures, $source) { # made by an earlier run of this script: nothing stale may ship
  if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
}
Expand-Pinned 'presets-cream-of-the-crop' '0180df21f5e0bd39b9060cc5de420ed2f1f9e509' `
  '77ef8e527fb00343afdfb267f5a2e8d3d00430c563ca9f5ab2104fc306f5c674' (Join-Path $source 'p')
Expand-Pinned 'presets-milkdrop-texture-pack' '6368812f27bc747b517218fbf89d21d59afce4d9' `
  '6e6ea0a0363334a79cf15e5c79115e1b99a24993c4238f14d222d9eea91c52b7' (Join-Path $source 't')

& $Converter --out $pack --exclude (Join-Path $tree 'packaging\presets\exclusions.txt') (Join-Path $source 'p')
if ($LASTEXITCODE -ne 0) { throw "The presets could not be converted ($LASTEXITCODE)" }
foreach ($file in 'LICENSE.md', 'README.md') { # the curator's own words, unchanged
  Copy-Item -LiteralPath (Join-Path $source "p\$file") -Destination $pack
}
Copy-Item -LiteralPath (Join-Path $tree 'presets\MilkDOBS Originals') -Destination $pack -Recurse
Copy-Item -LiteralPath (Join-Path $source 't\textures') -Destination $textures -Recurse
Copy-Item -LiteralPath (Join-Path $source 't\README.md') -Destination $textures
Remove-Item -LiteralPath $source -Recurse -Force

$made = Get-PresetPack -Presets (Join-Path $OutDir 'Presets')
Write-Output "$($made.Count) presets in $pack; the longest path below Presets has $($made.LongestPath) characters"
