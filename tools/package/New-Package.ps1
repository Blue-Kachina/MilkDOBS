# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds the Windows release files from a finished Release build (docs/09 "Packaging"):
#
#   <OutDir>/stage/milkdobs/bin/64bit/{milkdobs.dll,projectM-4.dll}
#   <OutDir>/stage/milkdobs/data/{effects,locale,licenses[,textures,presets]}
#   <OutDir>/MilkDOBS-<version>-windows-x64.zip          (unzip into %ProgramData%\obs-studio\plugins\)
#   <OutDir>/MilkDOBS-<version>-windows-x64-setup.exe    (Inno Setup, the same staged files)
#   <OutDir>/MilkDOBS-<version>-windows-x64.zip.contents.txt and SHA256SUMS.txt
#
# It never installs anything and never runs the installer it builds. It stops when the build is not one of the tree this
# script is in, or is older than that tree's source: the DLL comes from the build, the locale and effects from the tree.
param(
  # The CMake build folder that holds obs/milkdobs.dll.
  [Parameter(Mandatory)][string]$BuildDir,
  # The vcpkg triplet folder of the patched projectM: bin/projectM-4.dll and share/<port>/copyright.
  [Parameter(Mandatory)][string]$ProjectMDir,
  [string]$OutDir,
  [string]$Version,
  # Optional folder with Presets/ and/or Textures/ to ship. Without it the package has no presets.
  [string]$ContentDir,
  # Optional vcpkg downloads folder: the source archives of projectM-4.dll are copied beside the packages.
  [string]$SourceDir,
  [string]$Iscc = (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
  [switch]$SkipInstaller,
  # For the packaging tests only, which stage stand-in files that are not DLLs.
  [switch]$SkipDependencyCheck
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'PackageLib.ps1')
$tree = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$v = Get-PackageVersion -Tree $tree -Label $Version

Assert-BuildMatchesTree -BuildDir $BuildDir -Tree $tree # before anything of an earlier package is removed

if (-not $OutDir) { $OutDir = Join-Path $BuildDir 'package' }
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
$stage = Join-Path $OutDir 'stage'
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force } # no stale files in a release
$plugin = Join-Path $stage 'milkdobs'
$bin = Join-Path $plugin 'bin\64bit'
$data = Join-Path $plugin 'data'
$licenses = Join-Path $data 'licenses'
New-Item -ItemType Directory -Force $bin, $licenses, (Join-Path $licenses 'projectm-source') | Out-Null

function Copy-Required([string]$From, [string]$To) {
  if (-not (Test-Path -LiteralPath $From -PathType Leaf)) { throw "Missing input: $From" }
  Copy-Item -LiteralPath $From -Destination $To
}

Copy-Required (Join-Path $BuildDir 'obs\milkdobs.dll') $bin
Copy-Required (Join-Path $ProjectMDir 'bin\projectM-4.dll') $bin
foreach ($folder in 'effects', 'locale') {
  Copy-Item -LiteralPath (Join-Path $tree "obs\data\$folder") -Destination $data -Recurse
}

# Licences and notices (docs/09 "Licensing"). projectM is LGPL-2.1 and patched: its licence, our patch and
# the exact port that built it go with the binary.
Copy-Required (Join-Path $tree 'LICENSES\GPL-3.0-or-later.txt') $licenses
Copy-Required (Join-Path $tree 'THIRD_PARTY_NOTICES.md') $licenses
foreach ($port in 'projectm', 'projectm-eval', 'glm') {
  Copy-Required (Join-Path $ProjectMDir "share\$port\copyright") (Join-Path $licenses "$port-copyright.txt")
}
foreach ($file in 'portfile.cmake', 'vcpkg.json', '0001-set-preset-variable.patch', 'PROVENANCE.md') {
  Copy-Required (Join-Path $tree "vcpkg-overlays\projectm\$file") (Join-Path $licenses 'projectm-source')
}

if ($ContentDir) {
  $found = 0
  foreach ($pair in @(@('Presets', 'presets'), @('Textures', 'textures'))) {
    $from = Join-Path $ContentDir $pair[0]
    if (Test-Path -LiteralPath $from) {
      Copy-Item -LiteralPath $from -Destination (Join-Path $data $pair[1]) -Recurse
      $found++
    }
  }
  if (-not $found) { throw "-ContentDir $ContentDir has neither Presets nor Textures" }
}

if (-not $SkipDependencyCheck) {
  & (Join-Path $PSScriptRoot 'Test-Dependencies.ps1') -Stage $plugin
  if ($LASTEXITCODE -ne 0) { throw 'Dependency check (T71) failed' }
}

$name = "MilkDOBS-$($v.Label)-windows-x64"
$zip = Join-Path $OutDir "$name.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
Compress-Archive -LiteralPath $plugin -DestinationPath $zip

Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($zip)
try {
  $contents = @($archive.Entries | ForEach-Object { '{0,10}  {1}' -f $_.Length, ($_.FullName -replace '\\', '/') })
} finally { $archive.Dispose() }
$contents | Set-Content -LiteralPath "$zip.contents.txt" -Encoding utf8
Write-Output "Zip contents ($zip):"
Write-Output $contents
$artifacts = @($zip)

if (-not $SkipInstaller) {
  if (-not (Test-Path -LiteralPath $Iscc)) { throw "ISCC not found: $Iscc (pass -Iscc, or -SkipInstaller)" }
  $setup = Join-Path $OutDir "$name-setup.exe"
  if (Test-Path -LiteralPath $setup) { Remove-Item -LiteralPath $setup }
  & $Iscc /Qp "/DVersion=$($v.Label)" "/DNumericVersion=$($v.Numeric)" "/DStage=$plugin" "/DOutputDir=$OutDir" `
    "/DOutputBase=$name-setup" (Join-Path $tree 'packaging\windows\MilkDOBS.iss')
  if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }
  $artifacts += $setup
}

if ($SourceDir) {
  foreach ($source in Get-ProjectMSource -Tree $tree -Downloads $SourceDir) {
    $copy = Join-Path $OutDir "MilkDOBS-$($v.Label)-$($source.Name)-source.tar.gz"
    Copy-Item -LiteralPath $source.Path -Destination $copy
    $artifacts += $copy
  }
}

$artifacts | ForEach-Object { '{0}  {1}' -f (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLowerInvariant(), (Split-Path $_ -Leaf) } |
  Set-Content -LiteralPath (Join-Path $OutDir 'SHA256SUMS.txt') -Encoding ascii
Write-Output "Built: $($artifacts -join ', ')"
