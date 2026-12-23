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
$dll = 'C:\ProgramData\obs-studio\plugins\milkdobs\milkdobs.dll'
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

$profileDir = 'C:\Users\u\AppData\Roaming\obs-studio'
$ran = New-Snapshot @{ "$profileDir\logs\x.txt" = '1 1' }
Assert-That ((Compare-Inventory $clean $ran -Phase uninstall).Verdict -eq 'FAIL') 'T70: a file in the OBS profile fails'
Assert-That ((Compare-Inventory $clean $ran -Phase uninstall -HostRan).Verdict -eq 'PASS') 'T70: unless OBS ran and wrote it'
$cache = New-Snapshot @{ 'C:\ProgramData\obs-studio\shader-cache\4f22.v2' = '1 1' }
Assert-That ((Compare-Inventory $clean $cache -Phase uninstall).Verdict -eq 'FAIL') 'T70: a new shader cache file fails'
Assert-That ((Compare-Inventory $clean $cache -Phase uninstall -HostRan).Verdict -eq 'PASS') 'T70: unless OBS ran and cached it'
$ours = New-Snapshot @{ "$profileDir\logs\milkdobs.txt" = '1 1' }
Assert-That ((Compare-Inventory $clean $ours -Phase uninstall -HostRan).Verdict -eq 'FAIL') 'T70: nothing named milkdobs is excused'
$gone = Compare-Inventory (New-Snapshot @{ 'C:\ProgramData\obs-studio\b' = '1 1'; 'C:\ProgramData\obs-studio\A' = '1 1' }) (
  New-Snapshot @{ 'c:\programdata\obs-studio\a' = '2 2' }) -Phase uninstall
Assert-That (($gone.Failures -join '|') -eq 'changed files C:\ProgramData\obs-studio\A|removed files C:\ProgramData\obs-studio\b') 'T70: changed and removed files, paths without case'

$app = 'C:\ProgramData\obs-studio\plugins\milkdobs'
$writes = Get-InstallerWrite -Root $app -Log "2026-12-23 01:00:00.000   Dest filename: $app\milkdobs.dll",
  '2026-12-23 01:00:00.000   Dest filename: C:\Windows\System32\x.dll', "2026-12-23 01:00:00.000   Dest filename: $app-2\x", 'other'
Assert-That ($writes.Written.Count -eq 3 -and $writes.Outside.Count -eq 2) 'T70: the installer log names what was written outside the folder'

# With the presets: their folder is the user's choice, and what the user added to it stays.
$shows = 'D:\Shows\Mine'
$withPresets = New-Snapshot @{ $dll = '1 1'; 'D:\Shows' = 'dir'; $shows = 'dir'; "$shows\Cream of the CrOBS\a.milkdobs" = '1 1' } @{ $entry = 'MilkDOBS' }
Assert-That ((Compare-Inventory $clean $withPresets -PresetsDir $shows).Verdict -eq 'PASS') 'T70: the presets go where the user said'
$inData = New-Snapshot @{ $dll = '1 1'; 'C:\ProgramData\MilkDOBS\Presets\a.milkdobs' = '1 1' } @{ $entry = 'MilkDOBS' }
Assert-That ((Compare-Inventory $clean $inData -PresetsDir $shows).Verdict -eq 'FAIL') 'T70: presets in another folder fail'
Assert-That ((Compare-Inventory $clean $inData).Verdict -eq 'FAIL') 'T70: presets that were not asked for fail'
$own = 'C:\ProgramData\MilkDOBS\Presets\Mine\own.milk'
$left = @{ 'C:\ProgramData\MilkDOBS' = 'dir'; 'C:\ProgramData\MilkDOBS\Presets' = 'dir'; 'C:\ProgramData\MilkDOBS\Presets\Mine' = 'dir'; $own = '1 1' }
Assert-That ((Compare-Inventory $clean (New-Snapshot $left) -Phase uninstall -Kept $own).Verdict -eq 'PASS') "T70: the user's own preset stays"
$left['C:\ProgramData\MilkDOBS\Presets\Cream of the CrOBS'] = 'dir'
Assert-That ((Compare-Inventory $clean (New-Snapshot $left) -Phase uninstall -Kept $own).Verdict -eq 'FAIL') 'T70: a folder of ours that stays fails'
$two = Get-InstallerWrite -Root $app, $shows -Log "  Dest filename: $app\milkdobs.dll", "  Dest filename: $shows\a.milkdobs", '  Dest filename: C:\b'
Assert-That (($two.Outside -join '|') -eq 'C:\b') 'T70: the installer log is judged against both folders'

# ---- The source archives
$downloads = Join-Path $Work 'downloads'
if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
$ref = [regex]::Match((Get-Content (Join-Path $tree 'vcpkg-overlays\projectm\portfile.cmake') -Raw), '(?m)^\s*REF\s+([0-9a-f]{40})').Groups[1].Value
New-Item -ItemType File -Force "$downloads\projectM-visualizer-projectm-$ref.tar.gz", "$downloads\projectM-visualizer-projectm-eval-v1.0.7.tar.gz",
  "$downloads\g-truc-glm-1.0.3.tar.gz" | Out-Null
$sources = @(Get-ProjectMSource -Tree $tree -Downloads $downloads)
Assert-That (($sources.Name -join ',') -eq 'projectm,projectm-eval' -and $sources[0].Path -like "*-$ref.tar.gz") 'the projectM and projectm-eval archives are told apart'
Remove-Item "$downloads\projectM-visualizer-projectm-$ref.tar.gz"
$threw = $false; try { Get-ProjectMSource -Tree $tree -Downloads $downloads | Out-Null } catch { $threw = "$_" -like '*found 0*' }
Assert-That $threw 'a missing source archive stops the package'

# ---- Staging and zip, from stand-in inputs
$build = Join-Path $Work 'build'; $pm = Join-Path $Work 'pm'; $out = Join-Path $Work 'out'
foreach ($f in "$build\obs\milkdobs.dll", "$pm\bin\projectM-4.dll", "$pm\share\projectm\copyright",
  "$pm\share\projectm-eval\copyright", "$pm\share\glm\copyright", "$out\stage\milkdobs\stale.txt") {
  New-Item -ItemType File -Force $f | Out-Null
}
# A stand-in for the CMake cache, and for Ninja: a script that says what Ninja would.
$ninja = Join-Path $Work 'ninja.cmd'
function Set-StandInBuild([string]$From = $tree, [string]$Says = 'ninja: no work to do.', [int]$Code = 0, [string]$Generator = 'Ninja') {
  Set-Content -LiteralPath "$build\CMakeCache.txt" -Encoding utf8 -Value @('# a comment', "CMAKE_GENERATOR:INTERNAL=$Generator",
    'CMAKE_MAKE_PROGRAM-ADVANCED:INTERNAL=1', "CMAKE_MAKE_PROGRAM:FILEPATH=$($ninja -replace '\\', '/')", "CMAKE_HOME_DIRECTORY:INTERNAL=$From")
  $lines = @('@echo off', 'echo ninja: Entering directory x') + @($Says -split '\|' | ForEach-Object { "echo $_" }) + "exit /b $Code"
  Set-Content -LiteralPath $ninja -Encoding ascii -Value $lines
}
# The message when the package is refused, '' when it is built.
function Get-Refusal {
  try { & (Join-Path $PSScriptRoot 'New-Package.ps1') -BuildDir $build -ProjectMDir $pm -OutDir $out -SkipInstaller -SkipDependencyCheck | Out-Null; '' }
  catch { "$_" }
}
Assert-That ((Get-Refusal) -like '*not a CMake build folder*') 'a folder without a CMake cache is refused'
Set-StandInBuild -From (Join-Path $Work 'another-tree')
Assert-That ((Get-Refusal) -like '*do not match*another-tree*') 'a build of another tree is refused, and named'
Set-StandInBuild -From "$tree-2"
Assert-That ((Get-Refusal) -like '*do not match*') 'a tree whose name only starts the same is another tree'
Set-StandInBuild -Says '[1/2] Building CXX object x.obj|[2/2] Linking CXX shared module obs\milkdobs.dll'
Assert-That ((Get-Refusal) -like '*older than its source*') 'a build that is out of date is refused'
Set-StandInBuild -Says '[0/1] Re-running CMake...|ninja: no work to do.'
Assert-That ((Get-Refusal) -like '*older than its source*') 'a build that has to be configured again is refused'
Set-StandInBuild -Says 'ninja: error: loading build.ninja' -Code 1
Assert-That ((Get-Refusal) -like '*could not check*') 'an answer that Ninja cannot give is not taken for yes'
Set-StandInBuild -Generator 'Visual Studio 17 2022'
Assert-That ((Get-Refusal) -like '*Cannot tell*') 'a generator that cannot be asked is refused'
Assert-That (Test-Path -LiteralPath "$out\stage\milkdobs\stale.txt") 'a refused package leaves the earlier one alone'
Set-StandInBuild -From ($tree.ToUpperInvariant() -replace '\\', '/') # as CMake writes it
Assert-That ((Get-Refusal) -eq '') 'the build of this tree is packaged, however its path is written'
$list = Get-Content (Join-Path $out "MilkDOBS-$numeric-dev-windows-x64.zip.contents.txt") | ForEach-Object { ($_ -split '\s+', 3)[2] }
foreach ($need in 'milkdobs/milkdobs.dll', 'milkdobs/projectM-4.dll',
  'milkdobs/data/locale/en-US.ini', 'milkdobs/data/effects/milkdobs_compose.effect',
  'milkdobs/data/licenses/THIRD_PARTY_NOTICES.md', 'milkdobs/data/licenses/GPL-3.0-or-later.txt',
  'milkdobs/data/licenses/projectm-copyright.txt', 'milkdobs/data/licenses/projectm-source/0001-set-preset-variable.patch') {
  Assert-That ($list -contains $need) "zip holds $need"
}
Assert-That (-not ($list -match '/bin/')) 'nothing is in the layout OBS 33 calls legacy'
Assert-That (-not ($list -match 'stale')) 'a stale staged file does not ship'
Assert-That (-not (Test-Path (Join-Path $out '*presets.zip'))) 'without the pack there is no presets zip'

# ---- With the presets, from a stand-in pack
$content = Join-Path $Work 'content'; $crobs = "$content\Presets\Cream of the CrOBS"
foreach ($f in 'LICENSE.md', 'README.md', 'MilkDOBS Originals\README.md', 'Dancer\one.milkdobs', 'Dancer\two [x].milkdobs') { New-Item -ItemType File -Force "$crobs\$f" | Out-Null }
New-Item -ItemType File -Force "$content\Textures\cells.jpg" | Out-Null
$pack = Get-PresetPack -Presets "$content\Presets"
Assert-That ($pack.Count -eq 2 -and $pack.LongestPath -eq 'Cream of the CrOBS\MilkDOBS Originals\README.md'.Length) 'the pack is counted and measured'
function Get-PackRefusal { try { Get-PresetPack -Presets "$content\Presets" | Out-Null; '' } catch { "$_" } }
New-Item -ItemType File "$crobs\Dancer\raw.milk" | Out-Null
Assert-That ((Get-PackRefusal) -like '*raw.milk*') 'an unconverted preset does not ship'
Remove-Item "$crobs\Dancer\raw.milk"; Remove-Item "$crobs\LICENSE.md"
Assert-That ((Get-PackRefusal) -like '*no LICENSE.md*') "the pack ships with its curator's notice"
New-Item -ItemType File "$crobs\LICENSE.md" | Out-Null
& (Join-Path $PSScriptRoot 'New-Package.ps1') -BuildDir $build -ProjectMDir $pm -OutDir $out -ContentDir $content -SkipInstaller -SkipDependencyCheck | Out-Null
$list = Get-Content (Join-Path $out "MilkDOBS-$numeric-dev-windows-x64.zip.contents.txt") | ForEach-Object { ($_ -split '\s+', 3)[2] }
Assert-That ($list -contains 'milkdobs/data/textures/cells.jpg') 'the textures are part of the plugin'
Assert-That (-not ($list -match 'milkdobs$' -match 'CrOBS')) 'the presets are not'
$unzipped = Join-Path $Work 'presets-zip'
Expand-Archive -LiteralPath (Join-Path $out "MilkDOBS-$numeric-dev-presets.zip") -DestinationPath $unzipped
Assert-That ((Get-PresetPack -Presets $unzipped).Count -eq 2) 'they have a zip of their own'
Remove-Item "$pm\bin\projectM-4.dll"
Assert-That ((Get-Refusal) -like '*Missing input*projectM-4.dll*') 'a missing projectM DLL stops the package'

if ($script:failed) { Write-Output "$script:failed check(s) failed"; exit 1 }
Write-Output 'all packaging checks passed'
