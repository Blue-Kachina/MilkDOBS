# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# For CI: makes the OBS SDK folder that MILKDOBS_OBS_SDK_DIR expects, the way obs-plugintemplate's
# cmake/common/buildspec_common.cmake does: obs-deps, Qt 6 and the OBS 31.1.1 sources, each checked against
# the SHA-256 in the template's buildspec.json, then libobs and obs-frontend-api built and installed.
# It downloads about 300 MB. On a developer machine, point at an existing template .deps folder instead.
# Written in the M10 session; NOT YET RUN.
param([Parameter(Mandatory)][string]$Dir)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$obs = '31.1.1'
$deps = '2025-07-11'
$base = 'https://github.com/obsproject'
$archives = @(
  @{ file = "windows-deps-$deps-x64.zip"; url = "$base/obs-deps/releases/download/$deps/windows-deps-$deps-x64.zip"
    sha256 = 'c8c642c1070dc31ce9a0f1e4cef5bb992f4bff4882255788b5da12129e85caa7'; to = "obs-deps-$deps-x64" },
  @{ file = "windows-deps-qt6-$deps-x64.zip"; url = "$base/obs-deps/releases/download/$deps/windows-deps-qt6-$deps-x64.zip"
    sha256 = '0e76bf0555dd5382838850b748d3dcfab44a1e1058441309ab54e1a65b156d0a'; to = "obs-deps-qt6-$deps-x64" },
  @{ file = "$obs.zip"; url = "$base/obs-studio/archive/refs/tags/$obs.zip"
    sha256 = '2c8427c10b55ac6d68008df2e9a3e82f4647aaad18f105e30d4713c2de678ccf'; to = '' } # holds obs-studio-31.1.1/
)

New-Item -ItemType Directory -Force $Dir | Out-Null
$Dir = (Resolve-Path $Dir).Path
foreach ($a in $archives) {
  $zip = Join-Path $Dir $a.file
  if (-not (Test-Path $zip)) { Invoke-WebRequest $a.url -OutFile $zip }
  $hash = (Get-FileHash $zip -Algorithm SHA256).Hash
  if ($hash -ne $a.sha256) { throw "$($a.file): SHA-256 is $hash, expected $($a.sha256)" }
  Expand-Archive -LiteralPath $zip -DestinationPath (Join-Path $Dir $a.to) -Force
}

$source = Join-Path $Dir "obs-studio-$obs"
$build = Join-Path $source 'build_x64'
$prefix = @("$Dir/obs-deps-$deps-x64", "$Dir/obs-deps-qt6-$deps-x64", $Dir) -join ';'
cmake -S $source -B $build -G 'Visual Studio 17 2022' -A x64 -DOBS_CMAKE_VERSION:STRING=3.0.0 `
  -DENABLE_PLUGINS:BOOL=OFF -DENABLE_FRONTEND:BOOL=OFF -DCMAKE_ENABLE_SCRIPTING=OFF `
  "-DOBS_VERSION_OVERRIDE:STRING=$obs" "-DCMAKE_PREFIX_PATH=$prefix"
if ($LASTEXITCODE -ne 0) { throw 'configuring obs-studio failed' }
cmake --build $build --target obs-frontend-api --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw 'building libobs failed' }
cmake --install $build --component Development --config Release --prefix $Dir
if ($LASTEXITCODE -ne 0) { throw 'installing the OBS SDK failed' }
