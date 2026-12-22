# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Regression tests for the packaging scripts (ctest: package_scripts). Stand-in files only: no build,
# no dumpbin, no installer.
param([Parameter(Mandatory)][string]$Work)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'PackageLib.ps1')
$script:failed = 0
function Assert-That([bool]$Ok, [string]$What) {
  if ($Ok) { Write-Output "ok   $What" } else { Write-Output "FAIL $What"; $script:failed++ }
}

# ---- T71 rules
$own = 'milkdobs.dll', 'projectM-4.dll'
$fine = 'KERNEL32.dll', 'MSVCP140.dll', 'api-ms-win-crt-heap-l1-1-0.dll', 'obs.dll', 'Qt6Core.dll'
Assert-That (-not (Get-ForbiddenImport -Name milkdobs.dll -Imports $fine -Own $own)) 'module may import system, runtime, OBS'
Assert-That ((Get-ForbiddenImport -Name milkdobs.dll -Imports 'zlib1.dll' -Own $own) -eq 'zlib1.dll') 'a third-party DLL is forbidden'
Assert-That ((Get-ForbiddenImport -Name projectM-4.dll -Imports 'obs.dll' -Own $own) -eq 'obs.dll') 'projectM may not import OBS'
Assert-That (-not (Get-ForbiddenImport -Name milkdobs.dll -Imports 'projectM-4.dll' -Own $own)) 'our own DLLs are allowed'
$parsed = ConvertFrom-DumpbinOutput @('Dump of file C:\x\a.dll', '  Image has the following dependencies:', '',
  '    KERNEL32.dll', '  Image has the following delay load dependencies:', '    z.dll', '  Summary', '        1000 .data')
Assert-That (($parsed -join ',') -eq 'KERNEL32.dll,z.dll') 'dumpbin output: load-time and delay-load names'

# ---- Version
$tree = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$numeric = (Get-PackageVersion -Tree $tree).Numeric
Assert-That ((Get-PackageVersion -Tree $tree -Label "v$numeric-beta.1").Label -eq "$numeric-beta.1") 'a tag label is accepted'
$threw = $false; try { Get-PackageVersion -Tree $tree -Label '99.0.0' | Out-Null } catch { $threw = $true }
Assert-That $threw 'a label for another version is refused'

# ---- T70 judge
function New-Snapshot($Files = @{}, $Uninstall = @{}, $Services = @{}) {
  @{ files = $Files; uninstall = $Uninstall; services = $Services; drivers = @{}; firewall = @{}; tasks = @{}; run = @{} }
}
$entry = 'HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{B7E4F1A2-5C3D-4E8B-9F6A-2D1C0B8A7E54}_is1'
$dll = 'C:\ProgramData\obs-studio\plugins\milkdobs\bin\64bit\milkdobs.dll'
$config = 'C:\Users\u\AppData\Roaming\obs-studio\plugin_config\milkdobs\controller.json'
$clean = New-Snapshot
$installed = New-Snapshot @{ 'C:\ProgramData\obs-studio\plugins' = 'dir'; $dll = '1 1' } @{ $entry = 'MilkDOBS' }
Assert-That ((Compare-Inventory $clean $installed).Verdict -eq 'PASS') 'T70: plugin folder and uninstaller entry pass'
Assert-That ((Compare-Inventory $clean $clean).Verdict -eq 'FAIL') 'T70: an install that added nothing fails'
$service = New-Snapshot @{ $dll = '1 1' } @{ $entry = 'MilkDOBS' } @{ updater = 'x.exe' }
Assert-That ((Compare-Inventory $clean $service).Verdict -eq 'FAIL') 'T70: a service fails'
$stray = New-Snapshot @{ $dll = '1 1'; 'C:\ProgramData\obs-studio\global.ini' = '1 1' } @{ $entry = 'MilkDOBS' }
Assert-That ((Compare-Inventory $clean $stray).Verdict -eq 'FAIL') 'T70: another file in obs-studio fails'
$noise = New-Snapshot @{ $dll = '1 1'; 'C:\ProgramData\Vendor\log.txt' = '1 1' } @{ $entry = 'MilkDOBS' }
Assert-That ((Compare-Inventory $clean $noise).Verdict -eq 'REVIEW') 'T70: an unrelated file asks for review'
Assert-That ((Compare-Inventory $clean (New-Snapshot @{ $config = '1 1' }) -Phase uninstall).Verdict -eq 'PASS') 'T70: config may stay'
Assert-That ((Compare-Inventory $clean (New-Snapshot @{ $dll = '1 1' }) -Phase uninstall).Verdict -eq 'FAIL') 'T70: a left-over DLL fails'

# ---- Staging and zip, from stand-in inputs
if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
$build = Join-Path $Work 'build'; $pm = Join-Path $Work 'pm'; $out = Join-Path $Work 'out'
foreach ($f in "$build\obs\milkdobs.dll", "$pm\bin\projectM-4.dll", "$pm\share\projectm\copyright",
  "$pm\share\projectm-eval\copyright", "$pm\share\glm\copyright", "$out\stage\milkdobs\stale.txt") {
  New-Item -ItemType File -Force $f | Out-Null
}
& (Join-Path $PSScriptRoot 'New-Package.ps1') -BuildDir $build -ProjectMDir $pm -OutDir $out -SkipInstaller -SkipDependencyCheck | Out-Null
$list = Get-Content (Join-Path $out "MilkDOBS-$numeric-dev-windows-x64.zip.contents.txt") | ForEach-Object { ($_ -split '\s+', 3)[2] }
foreach ($need in 'milkdobs/bin/64bit/milkdobs.dll', 'milkdobs/bin/64bit/projectM-4.dll',
  'milkdobs/data/locale/en-US.ini', 'milkdobs/data/effects/milkdobs_compose.effect',
  'milkdobs/data/licenses/THIRD_PARTY_NOTICES.md', 'milkdobs/data/licenses/GPL-3.0-or-later.txt',
  'milkdobs/data/licenses/projectm-copyright.txt', 'milkdobs/data/licenses/projectm-source/0001-set-preset-variable.patch') {
  Assert-That ($list -contains $need) "zip holds $need"
}
Assert-That (-not ($list -match 'stale')) 'a stale staged file does not ship'
Remove-Item "$pm\bin\projectM-4.dll"
$threw = $false
try { & (Join-Path $PSScriptRoot 'New-Package.ps1') -BuildDir $build -ProjectMDir $pm -OutDir $out -SkipInstaller -SkipDependencyCheck | Out-Null }
catch { $threw = $true }
Assert-That $threw 'a missing projectM DLL stops the package'

if ($script:failed) { Write-Output "$script:failed check(s) failed"; exit 1 }
Write-Output 'all packaging checks passed'
