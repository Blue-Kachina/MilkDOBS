# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Configures, builds and tests one source tree (the main checkout or an overnight worktree).
# It never sets MILKDOBS_STAGE_DIR, so it cannot stage into a portable OBS.
param(
  [Parameter(Mandatory)][string]$Tree,
  [ValidateSet('Release', 'Debug')][string]$Config = 'Release',
  [int]$Jobs = 8,          # three workers share 28 logical processors
  [switch]$NoTest
)
$ErrorActionPreference = 'Stop'
$root = 'D:\Dev\Hobby\MilkDOBS'
$Tree = (Resolve-Path $Tree).Path
$build = Join-Path $Tree "build-night-$($Config.ToLower())"
$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'

# Take the compiler environment from the BuildTools 2022 toolset (vswhere -latest finds one that cannot build this tree).
$lines = cmd /c "`"$vcvars`" -vcvars_ver=14.38 >nul && set"
if ($LASTEXITCODE -ne 0) { throw 'vcvars64 failed' }
foreach ($line in $lines) { if ($line -match '^([^=]+)=(.*)$') { Set-Item -LiteralPath "env:$($Matches[1])" -Value $Matches[2] } }

$configure = @('-S', $Tree, '-B', $build, '-G', 'Ninja', "-DCMAKE_BUILD_TYPE=$Config",
  "-DFETCHCONTENT_SOURCE_DIR_CATCH2=$root/build-obs/_deps/catch2-src".Replace('\', '/'))
if ($Config -eq 'Release') { # the OBS SDK is a release build
  $configure += '-DMILKDOBS_BUILD_OBS=ON', "-DMILKDOBS_OBS_SDK_DIR=$root/hosts/template-stock/.deps".Replace('\', '/')
}
cmake @configure
if ($LASTEXITCODE -ne 0) { throw 'configure failed' }
cmake --build $build -j $Jobs
if ($LASTEXITCODE -ne 0) { throw 'build failed' }
if ($NoTest) { return }
$env:MILKDOBS_TEST_PROJECTM_DLL = "$root\hosts\projectm\569b46e\bin\projectM-4.dll" # else a GPU test is skipped
ctest --test-dir $build -j $Jobs --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'ctest failed' }
