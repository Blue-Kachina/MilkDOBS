# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# T70: snapshot the filesystem and registry, and diff two snapshots. It only reads; it never installs or
# uninstalls anything. Use it on a clean VM (docs/11 T70), with OBS installed and closed:
#
#   pwsh -File Get-InstallInventory.ps1 -Snapshot before.json
#   (run the installer by hand)
#   pwsh -File Get-InstallInventory.ps1 -Snapshot installed.json
#   pwsh -File Get-InstallInventory.ps1 -Compare before.json,installed.json
#   (start OBS once, add a MilkDOBS source, quit; uninstall from Settings > Apps)
#   pwsh -File Get-InstallInventory.ps1 -Snapshot removed.json
#   pwsh -File Get-InstallInventory.ps1 -Compare before.json,removed.json -Phase uninstall
#
# Run it as administrator, so that services and firewall rules can all be read. Exit: 0 PASS, 1 FAIL,
# 2 REVIEW (only changes that other software may have made: read them). The snapshots list the machine's
# file names: keep them out of git.
[CmdletBinding(DefaultParameterSetName = 'snapshot')]
param(
  [Parameter(Mandatory, ParameterSetName = 'snapshot')][string]$Snapshot,
  [Parameter(Mandatory, ParameterSetName = 'compare')][string[]]$Compare,
  [Parameter(ParameterSetName = 'compare')][ValidateSet('install', 'uninstall')][string]$Phase = 'install',
  [Parameter(ParameterSetName = 'compare')][switch]$HostRan, # OBS ran between the two snapshots
  [Parameter(ParameterSetName = 'compare')][string]$PresetsDir, # where the installer was told to put the presets
  [Parameter(ParameterSetName = 'compare')][string]$Kept, # a file of the user's own among them, which an uninstall leaves
  [Parameter(ParameterSetName = 'snapshot')][string[]]$Roots = @($env:ProgramData, $env:ProgramFiles,
    ${env:ProgramFiles(x86)}, $env:APPDATA, (Join-Path $env:SystemRoot 'System32\drivers'),
    'C:\MilkDOBS T70', # Test-Install.ps1's other folder for the presets
    [Environment]::GetFolderPath('CommonDesktopDirectory'), [Environment]::GetFolderPath('Desktop'))
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'PackageLib.ps1')

if ($PSCmdlet.ParameterSetName -eq 'compare') {
  # `pwsh -File` passes "a.json,b.json" as one string.
  $names = @($Compare | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
  if ($names.Count -ne 2) { throw '-Compare takes two snapshot files: before,after' }
  $before = Get-Content -LiteralPath $names[0] -Raw | ConvertFrom-Json -AsHashtable
  $after = Get-Content -LiteralPath $names[1] -Raw | ConvertFrom-Json -AsHashtable
  $result = Compare-Inventory -Before $before -After $after -Phase $Phase -HostRan:$HostRan `
    -PresetsDir $PresetsDir -Kept @($Kept | Where-Object { $_ })
  foreach ($kind in 'Expected', 'Review', 'Failures') {
    Write-Output "== $kind ($($result.$kind.Count))"
    $result.$kind | ForEach-Object { Write-Output "  $_" }
  }
  Write-Output "T70 ($Phase): $($result.Verdict)"
  exit @{ PASS = 0; FAIL = 1; REVIEW = 2 }[$result.Verdict]
}

$files = @{}
foreach ($root in $Roots) {
  if (-not $root -or -not (Test-Path -LiteralPath $root)) { continue }
  # Folders are listed by name only: their times change whenever anything inside them does. Walked by hand, because
  # Get-ChildItem takes many minutes over a full Program Files. Junctions and links are listed, not followed.
  $folders = [System.Collections.Generic.Stack[System.IO.DirectoryInfo]]::new()
  $folders.Push([System.IO.DirectoryInfo]::new((Resolve-Path -LiteralPath $root).ProviderPath))
  while ($folders.Count) {
    try {
      foreach ($item in $folders.Pop().EnumerateFileSystemInfos()) {
        if ($item -is [System.IO.DirectoryInfo]) {
          $files[$item.FullName] = 'dir'
          if (-not ($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) { $folders.Push($item) }
        } else { $files[$item.FullName] = "$($item.Length) $($item.LastWriteTimeUtc.Ticks)" }
      }
    } catch [System.UnauthorizedAccessException], [System.IO.IOException] { } # not ours to read, or gone
  }
}
$uninstall = @{}
foreach ($hive in 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall',
  'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall',
  'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall') {
  Get-ChildItem $hive -ErrorAction SilentlyContinue | ForEach-Object {
    $uninstall[$_.Name] = "$($_.GetValue('DisplayName')) $($_.GetValue('DisplayVersion'))"
  }
}
$services = @{}; Get-CimInstance Win32_Service | ForEach-Object { $services[$_.Name] = [string]$_.PathName }
$drivers = @{}; Get-CimInstance Win32_SystemDriver | ForEach-Object { $drivers[$_.Name] = [string]$_.PathName }
$firewall = @{}
Get-NetFirewallRule -ErrorAction SilentlyContinue | ForEach-Object { $firewall[$_.Name] = "$($_.DisplayName) $($_.Enabled) $($_.Action)" }
$tasks = @{}; Get-ScheduledTask | ForEach-Object { $tasks["$($_.TaskPath)$($_.TaskName)"] = 'task' }
$run = @{}
foreach ($key in 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run', 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run') {
  $item = Get-Item $key -ErrorAction SilentlyContinue
  if ($item) { foreach ($v in $item.GetValueNames()) { $run["$key\$v"] = [string]$item.GetValue($v) } }
}
@{ files = $files; uninstall = $uninstall; services = $services; drivers = $drivers; firewall = $firewall
  tasks = $tasks; run = $run
} | ConvertTo-Json -Depth 3 -Compress | Set-Content -LiteralPath $Snapshot -Encoding utf8
Write-Output "Snapshot: $($files.Count) files and folders, $($uninstall.Count) uninstall entries -> $Snapshot"
