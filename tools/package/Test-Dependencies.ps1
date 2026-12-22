# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# T71, the static half: `dumpbin /dependents` on every DLL under a staged folder. Exit 1 on any import that
# is not a system DLL, the VC++ runtime, one of our own, or (for milkdobs.dll) part of OBS.
param([Parameter(Mandatory)][string]$Stage)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'PackageLib.ps1')

$dlls = @(Get-ChildItem -LiteralPath $Stage -Recurse -File -Filter *.dll)
if ($dlls.Count -eq 0) { throw "No DLLs under $Stage" }
$dumpbin = Find-Dumpbin
$bad = 0
foreach ($dll in $dlls) {
  $out = & $dumpbin /nologo /dependents $dll.FullName
  if ($LASTEXITCODE -ne 0) { throw "dumpbin failed on $($dll.FullName)" }
  $imports = ConvertFrom-DumpbinOutput $out
  if ($imports.Count -eq 0) { throw "dumpbin listed no imports for $($dll.Name): output not understood" }
  $forbidden = @(Get-ForbiddenImport -Name $dll.Name -Imports $imports -Own $dlls.Name)
  Write-Output "$($dll.Name): $($imports -join ', ')"
  foreach ($f in $forbidden) { Write-Output "  FORBIDDEN: $f"; $bad++ }
}
if ($bad) { Write-Output "T71 (static): FAIL, $bad forbidden import(s)"; exit 1 }
Write-Output "T71 (static): PASS, $($dlls.Count) DLL(s)"
exit 0
