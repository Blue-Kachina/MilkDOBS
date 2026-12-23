# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# T70 and T71 on a clean machine (docs/11): installs OBS and then the MilkDOBS installer, starts OBS, installs
# over the first copy, uninstalls, and judges each step. It INSTALLS SOFTWARE, so it only runs on a GitHub
# Actions runner (release.yml, job `install`), never on a developer's machine. A runner has no GPU: the claim
# is that the module loads in an installed OBS, not that it renders.
#
# Exit 0: every check passed. Anything else throws, after the OBS and installer logs have been printed.
param(
  [Parameter(Mandatory)][string]$Setup, # the MilkDOBS installer under test
  [Parameter(Mandatory)][string]$Zip, # the zip of the same package: what the installer must have written
  [Parameter(Mandatory)][string]$PresetsZip, # the zip of the presets, likewise
  [Parameter(Mandatory)][string]$Work # logs and snapshots go here
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
  throw 'Test-Install.ps1 installs software: it runs only on a GitHub-hosted runner'
}
. (Join-Path $PSScriptRoot 'PackageLib.ps1')

# The official x64 installer. The hash is the one GitHub publishes for the release asset.
$obsVersion = '33.0.3'
$obsUrl = "https://github.com/obsproject/obs-studio/releases/download/$obsVersion/OBS-Studio-$obsVersion-Windows-x64-Installer.exe"
$obsSha256 = '700be33c01468c2a1e43820bbcc49ba914f570f0f82250022bb680fba43b2a67'
$obsLastVersion = 553648131 # 33.0.3 as OBS writes it: with it, OBS shows no first-run or "what's new" windows

$obsDir = Join-Path $env:ProgramFiles 'obs-studio'
$obsExe = Join-Path $obsDir 'bin\64bit\obs64.exe'
$obsConfig = Join-Path $env:APPDATA 'obs-studio'
$plugin = Join-Path $env:ProgramData 'obs-studio\plugins\milkdobs'
$presetsDir = Join-Path $env:ProgramData 'MilkDOBS\Presets' # the installer's own choice
$otherDir = 'C:\MilkDOBS T70\Shows é' # another one, with a space and a letter that is not ASCII
$folderNote = Join-Path $plugin 'data\presets-folder.txt'
$marker = Join-Path $obsConfig 'plugin_config\milkdobs\t70-settings.txt'
$uninstallRoot = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
$appKey = "$uninstallRoot\{B7E4F1A2-5C3D-4E8B-9F6A-2D1C0B8A7E54}_is1"

New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path -LiteralPath $Work).Path
$Setup = (Resolve-Path -LiteralPath $Setup).Path
$Zip = (Resolve-Path -LiteralPath $Zip).Path
$PresetsZip = (Resolve-Path -LiteralPath $PresetsZip).Path
$logs = Join-Path $Work 'logs'
New-Item -ItemType Directory -Force $logs | Out-Null

function Step([string]$What) { Write-Host "---- $(Get-Date -Format 'HH:mm:ss') $What" }
function Assert-That([bool]$Ok, [string]$What) {
  if (-not $Ok) { throw "FAILED: $What" }
  Write-Host "ok   $What" # not into the output: Invoke-Obs returns the log there
}

function Invoke-Installer([string]$File, [string[]]$Arguments, [string]$What) {
  $p = Start-Process -FilePath $File -ArgumentList $Arguments -PassThru
  $null = $p.Handle # without it, ExitCode can be empty later
  if (-not $p.WaitForExit(600000)) { $p.Kill($true); throw "$What did not finish in 10 minutes" }
  Assert-That ($p.ExitCode -eq 0) "$What exited with $($p.ExitCode)"
}

# Starts OBS, waits until it has started, runs $While against the process, closes its window and returns the log.
function Invoke-Obs([string]$Name, [scriptblock]$While = {}) {
  $logDir = Join-Path $obsConfig 'logs'
  $old = @(Get-ChildItem -LiteralPath $logDir -File -ErrorAction SilentlyContinue).FullName
  $p = Start-Process -FilePath $obsExe -WorkingDirectory (Split-Path $obsExe) -PassThru `
    -ArgumentList '--disable-updater', '--disable-missing-files-check', '--multi'
  $null = $p.Handle
  $log = $null
  try {
    $started = $false
    $until = (Get-Date).AddSeconds(180)
    while (-not $started -and (Get-Date) -lt $until -and -not $p.HasExited) {
      Start-Sleep -Seconds 2
      $log = Get-ChildItem -LiteralPath $logDir -File -ErrorAction SilentlyContinue | Where-Object { $old -notcontains $_.FullName } |
        Sort-Object LastWriteTime | Select-Object -Last 1
      if ($log) { $started = [bool](Select-String -LiteralPath $log.FullName -SimpleMatch '==== Startup complete' -Quiet) }
    }
    Assert-That $started "${Name}: OBS started (its log says 'Startup complete')"
    Start-Sleep -Seconds 10 # let docks and deferred work run
    Assert-That (-not $p.HasExited) "${Name}: OBS is still running 10 s after starting"
    & $While $p
    $until = (Get-Date).AddSeconds(90)
    while (-not $p.HasExited -and (Get-Date) -lt $until) {
      $p.Refresh()
      if (-not $p.HasExited) { $null = $p.CloseMainWindow() }
      $null = $p.WaitForExit(15000)
    }
    Assert-That $p.HasExited "${Name}: OBS closed when its window was closed"
    Assert-That ($p.ExitCode -eq 0) "${Name}: OBS exited with $($p.ExitCode)"
  } finally {
    if (-not $p.HasExited) { $p.Kill($true) } # the process this function started
    if ($log) { Copy-Item -LiteralPath $log.FullName (Join-Path $logs "obs-$Name.txt") -Force }
  }
  Get-Content -LiteralPath $log.FullName
}

function Save-Inventory([string]$Name) {
  Step "inventory: $Name"
  & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'Get-InstallInventory.ps1') -Snapshot (Join-Path $Work "$Name.json")
  if ($LASTEXITCODE -ne 0) { throw "the inventory $Name failed" }
}

# The T70 judge: FAIL (1) stops the run. REVIEW (2) is what a running Windows changes by itself; it is listed.
function Test-Inventory([string]$Before, [string]$After, [string]$Phase, [switch]$HostRan, [string]$Presets, [string]$Kept) {
  $compare = @('-Compare', "$(Join-Path $Work "$Before.json"),$(Join-Path $Work "$After.json")", '-Phase', $Phase)
  if ($HostRan) { $compare += '-HostRan' }
  if ($Presets) { $compare += '-PresetsDir', $Presets }
  if ($Kept) { $compare += '-Kept', $Kept }
  $said = @(& pwsh -NoProfile -File (Join-Path $PSScriptRoot 'Get-InstallInventory.ps1') @compare)
  $code = $LASTEXITCODE
  $said | Set-Content -LiteralPath (Join-Path $logs "compare-$After.txt") -Encoding utf8
  $said | Select-Object -First 200
  Assert-That ($code -eq 0 -or $code -eq 2) "T70 ($Phase): $Before -> $After has no failures"
}

function Get-FileTable([string]$Folder) {
  $table = @{}
  Get-ChildItem -LiteralPath $Folder -Recurse -File -Force | ForEach-Object {
    $table[$_.FullName.Substring($Folder.Length + 1)] = (Get-FileHash -LiteralPath $_.FullName).Hash
  }
  $table
}

# The presets' folder holds the files of the presets zip, byte for byte, and the module is told where it is.
function Test-Presets([string]$Dir, [string]$What) {
  $have = Get-FileTable $Dir
  $wrong = @($wantPresets.Keys | Where-Object { $have[$_] -ne $wantPresets[$_] })
  Assert-That ($wantPresets.Count -gt 9000 -and $wrong.Count -eq 0) "${What}: all $($wantPresets.Count) files of the presets are in $Dir (wrong: $($wrong | Select-Object -First 5 | Join-String -Separator ', '))"
  Assert-That ((Get-Content -LiteralPath $folderNote -Raw -Encoding utf8).Trim() -eq $Dir) "${What}: presets-folder.txt names $Dir"
}

# The plugin folder holds exactly the files of the zip, byte for byte, plus Inno's own uninstaller.
function Test-Installed([string]$What) {
  $want = Get-FileTable $expanded
  $have = Get-FileTable $plugin
  $wrong = @($want.Keys | Where-Object { $have[$_] -ne $want[$_] })
  $extra = @($have.Keys | Where-Object { -not $want.ContainsKey($_) -and $_ -notmatch '^unins\d{3}\.(exe|dat|msg)$|^data\\presets-folder\.txt$' })
  Assert-That ($want.Count -gt 0 -and $wrong.Count -eq 0) "${What}: all $($want.Count) files are installed as packaged (wrong: $($wrong -join ', '))"
  Assert-That ($extra.Count -eq 0) "${What}: nothing else is in the plugin folder (extra: $($extra -join ', '))"
  $entries = @(Get-ChildItem $uninstallRoot, ($uninstallRoot -replace 'SOFTWARE', 'SOFTWARE\WOW6432Node') -ErrorAction SilentlyContinue |
      Where-Object { $_.GetValue('DisplayName') -like '*MilkDOBS*' })
  Assert-That ($entries.Count -eq 1 -and (Test-Path -LiteralPath $appKey)) "${What}: one uninstaller entry, under the AppId ($($entries.Count))"
}

# $Presets: where the presets are expected; empty: none are asked for. $Arguments go to the installer.
function Install-MilkDobs([string]$Name, [string]$Presets, [string[]]$Arguments = @()) {
  $log = Join-Path $logs "setup-$Name.txt"
  Invoke-Installer $Setup (@('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', "/LOG=`"$log`"") + $Arguments) "the MilkDOBS installer ($Name)"
  $writes = Get-InstallerWrite -Log (Get-Content -LiteralPath $log) -Root @(@($plugin, $Presets) | Where-Object { $_ })
  Assert-That ($writes.Written -contains (Join-Path $plugin 'milkdobs.dll')) "${Name}: the installer log was understood"
  Assert-That ($writes.Outside.Count -eq 0) "T70: the installer wrote only where it may (outside: $($writes.Outside | Select-Object -First 5 | Join-String -Separator ', '))"
  Test-Installed $Name
  if ($Presets) { Test-Presets $Presets $Name }
}

function Uninstall-MilkDobs([string]$Name) {
  $command = (Get-ItemProperty -LiteralPath $appKey).UninstallString.Trim('"')
  $log = Join-Path $logs "uninstall-$Name.txt"
  # Inno's uninstaller carries on in a copy of itself: -Wait waits for that too.
  $p = Start-Process -FilePath $command -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=`"$log`"" -Wait -PassThru
  Assert-That ($p.ExitCode -eq 0) "${Name}: the uninstaller exited with $($p.ExitCode)"
  $until = (Get-Date).AddSeconds(60)
  while ((Test-Path -LiteralPath $appKey) -and (Get-Date) -lt $until) { Start-Sleep -Seconds 2 }
  Assert-That (-not (Test-Path -LiteralPath $appKey)) "T70 ($Name): the uninstaller entry is gone"
  Assert-That (-not (Test-Path -LiteralPath $plugin)) "T70 ($Name): the plugin folder is gone"
}

try {
  $expanded = Join-Path $Work 'zip'
  Expand-Archive -LiteralPath $Zip -DestinationPath $expanded -Force
  $expanded = Join-Path $expanded 'milkdobs'
  $presetsExpanded = Join-Path $Work 'p'
  Expand-Archive -LiteralPath $PresetsZip -DestinationPath $presetsExpanded -Force
  $wantPresets = Get-FileTable $presetsExpanded

  Step "OBS $obsVersion"
  Assert-That (-not (Test-Path -LiteralPath $obsDir)) 'this machine has no OBS yet'
  Assert-That (-not (Test-Path -LiteralPath $plugin)) 'and no MilkDOBS'
  $installer = Join-Path $Work 'obs-installer.exe'
  Invoke-WebRequest $obsUrl -OutFile $installer
  $hash = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash
  Assert-That ($hash -eq $obsSha256) "the OBS installer has the pinned SHA-256 ($hash)"
  Invoke-Installer $installer @('/S') 'the OBS installer'
  Assert-That ((Get-Item -LiteralPath $obsExe).VersionInfo.ProductVersion -like "$obsVersion*") "OBS $obsVersion is installed"

  # A first start without MilkDOBS: OBS makes its folders, and shows that it runs on this machine at all.
  New-Item -ItemType Directory -Force $obsConfig | Out-Null
  Set-Content -LiteralPath (Join-Path $obsConfig 'global.ini') -Value '[General]', "LastVersion=$obsLastVersion", 'EnableAutoUpdates=false'
  Set-Content -LiteralPath (Join-Path $obsConfig 'user.ini') -Value '[General]', 'FirstRun=true', 'ConfirmOnExit=false'
  Step 'OBS without MilkDOBS'
  $said = Invoke-Obs 'control'
  Assert-That (-not ($said -match '\[milkdobs\]')) 'control: no MilkDOBS line without MilkDOBS'

  Save-Inventory 'before'
  # What an older MilkDOBS left: with it there, OBS would load that copy, or both.
  $old = Join-Path $plugin 'bin\64bit'
  New-Item -ItemType Directory -Force $old | Out-Null
  foreach ($file in 'milkdobs.dll', 'projectM-4.dll') { Set-Content -LiteralPath (Join-Path $old $file) -Value 'old' }

  Step 'install'
  Install-MilkDobs 'first' $presetsDir
  Assert-That (-not (Test-Path -LiteralPath (Join-Path $plugin 'bin'))) 'the old layout (bin\64bit) is gone'
  Save-Inventory 'installed'
  Test-Inventory 'before' 'installed' 'install' -Presets $presetsDir

  Step 'OBS with MilkDOBS'
  $said = Invoke-Obs 'installed' {
    param($obs)
    $ours = @($obs.Modules | Where-Object { $_.ModuleName -eq 'milkdobs.dll' })
    Assert-That ($ours.Count -eq 1 -and $ours[0].FileName -eq (Join-Path $plugin 'milkdobs.dll')) `
      "T71: OBS has milkdobs.dll loaded from the plugin folder ($($ours.FileName))"
  }
  $said | Where-Object { $_ -match 'milkdobs|projectm' }
  Assert-That ([bool]($said -match '\[milkdobs\] module loaded \(version ')) "T71: the log says '[milkdobs] module loaded'"
  $bad = @($said | Where-Object { $_ -match "(Failed to (load|initialize)|not loaded|not found).*(milkdobs|projectM)|(milkdobs|projectM)[^']*\.dll'? *(failed|not)" })
  Assert-That ($bad.Count -eq 0) "T71: OBS reports no load failure of ours ($($bad -join ' | '))"
  Assert-That ([bool]($said -match '\[milkdobs\] module unloaded')) 'T71: the module was unloaded when OBS closed'

  # Stands for the user's settings: an upgrade and an uninstall keep them (docs/09).
  New-Item -ItemType Directory -Force (Split-Path $marker) | Out-Null
  Set-Content -LiteralPath $marker -Value 'kept'
  $own = Join-Path $presetsDir 'Mine\own.milk' # and a preset of the user's own, among ours
  New-Item -ItemType Directory -Force (Split-Path $own) | Out-Null
  Set-Content -LiteralPath $own -Value '[preset00]'

  Step 'install over the first copy'
  Install-MilkDobs 'again' $presetsDir
  Assert-That (Test-Path -LiteralPath $marker) 'the settings are still there after installing again'
  Save-Inventory 'reinstalled'
  Test-Inventory 'before' 'reinstalled' 'install' -HostRan -Presets $presetsDir

  Step 'uninstall'
  Uninstall-MilkDobs 'presets'
  Assert-That (@(Get-ChildItem -LiteralPath $presetsDir -Recurse -File).FullName -eq $own) "of the presets, the user's own is the only one left"
  Assert-That (Test-Path -LiteralPath $marker) 'the settings are still there after uninstalling'
  Save-Inventory 'removed'
  Test-Inventory 'before' 'removed' 'uninstall' -HostRan -Kept $own
  Remove-Item -LiteralPath (Split-Path $presetsDir) -Recurse # the test's own preset, on a runner

  Step 'install without the presets'
  Install-MilkDobs 'without' '' @('/MERGETASKS="!presets"')
  Assert-That (-not (Test-Path -LiteralPath $folderNote)) 'without the presets, the module is told of no folder'
  Save-Inventory 'without'
  Test-Inventory 'before' 'without' 'install' -HostRan
  Uninstall-MilkDobs 'without'

  Step 'install with the presets in another folder'
  $tooLong = 'C:\MilkDOBS T70\' + ('x' * 60)
  $p = Start-Process -FilePath $Setup -PassThru -Wait -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', '/MERGETASKS="presets"', "/PresetsDir=`"$tooLong`""
  Assert-That ($p.ExitCode -ne 0 -and -not (Test-Path -LiteralPath $plugin)) "a folder with too long a path is refused ($($p.ExitCode))"
  Install-MilkDobs 'other' $otherDir @('/MERGETASKS="presets"', "/PresetsDir=`"$otherDir`"")
  Assert-That (-not (Test-Path -LiteralPath $presetsDir)) 'nothing is in the usual folder then'
  Save-Inventory 'other'
  Test-Inventory 'before' 'other' 'install' -HostRan -Presets $otherDir
  Uninstall-MilkDobs 'other'
  Save-Inventory 'end'
  Test-Inventory 'before' 'end' 'uninstall' -HostRan

  Write-Output 'T70: PASS. T71: PASS (static at packaging; loaded in an installed OBS here).'
  $passed = $true
} catch {
  foreach ($file in Get-ChildItem -LiteralPath $logs -File -Filter *.txt) {
    Write-Output "======== $($file.Name) (last 120 lines)"
    Get-Content -LiteralPath $file.FullName -Tail 120
  }
  throw
}
# The last judge may have exited 2 (REVIEW), and an Actions step ends with whatever $LASTEXITCODE holds.
if ($passed) { exit 0 }
