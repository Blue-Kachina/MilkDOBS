# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Functions shared by the packaging scripts. Dot-source it; it runs nothing by itself.

# ---- T71: what a staged DLL may import (docs/09 "Staging (Windows)") -------------------------------

# Listed by name on purpose: "whatever is in System32" would depend on the machine that packages.
$script:SystemImports = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'shell32.dll', 'ole32.dll',
  'oleaut32.dll', 'ws2_32.dll', 'dxgi.dll', 'd3d11.dll', 'opengl32.dll', 'psapi.dll')
# The Visual C++ runtime. OBS needs it itself, so it is on every machine that can load us.
$script:RuntimeImports = @('msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'msvcp140_atomic_wait.dll',
  'vcruntime140.dll', 'vcruntime140_1.dll', 'concrt140.dll')
# Provided by the OBS process that loads the module. Only the module may import them: projectM must stay
# independent of its host.
$script:HostImports = @('obs.dll', 'obs-frontend-api.dll', 'qt6core.dll', 'qt6gui.dll', 'qt6widgets.dll')
$script:HostModules = @('milkdobs.dll')

# The imports of the DLL called $Name that are not allowed. $Own is the file names of all staged DLLs.
function Get-ForbiddenImport {
  param([Parameter(Mandatory)][string]$Name, [string[]]$Imports = @(), [string[]]$Own = @())
  $allowed = @($script:SystemImports) + $script:RuntimeImports + @($Own | ForEach-Object { $_.ToLowerInvariant() })
  if ($script:HostModules -contains $Name.ToLowerInvariant()) { $allowed += $script:HostImports }
  @($Imports | Where-Object {
      $i = $_.ToLowerInvariant()
      $allowed -notcontains $i -and $i -notlike 'api-ms-win-*.dll' -and $i -notlike 'ext-ms-win-*.dll'
    })
}

# The DLL names in `dumpbin /dependents` output (load-time and delay-load sections).
function ConvertFrom-DumpbinOutput {
  param([string[]]$Lines)
  @($Lines | ForEach-Object { if ($_ -match '^\s{4}(\S+\.(dll|exe))\s*$') { $Matches[1] } })
}

function Find-Dumpbin {
  $cmd = Get-Command dumpbin.exe -ErrorAction SilentlyContinue
  if ($cmd) { return $cmd.Source }
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  if (Test-Path $vswhere) {
    $found = & $vswhere -products * -find 'VC\Tools\MSVC\**\bin\Hostx64\x64\dumpbin.exe' | Select-Object -Last 1
    if ($found) { return $found }
  }
  throw 'dumpbin.exe was not found (run from a Visual Studio developer prompt)'
}

# ---- Version ---------------------------------------------------------------------------------------

# The project(VERSION) of the tree, and the label checked against it (as MilkDAWp2's release does).
function Get-PackageVersion {
  param([Parameter(Mandatory)][string]$Tree, [string]$Label)
  $text = Get-Content (Join-Path $Tree 'CMakeLists.txt') -Raw
  if ($text -notmatch 'project\(\s*MilkDOBS\s+VERSION\s+(\d+\.\d+\.\d+)') { throw "No project(MilkDOBS VERSION x.y.z) in $Tree" }
  $numeric = $Matches[1]
  if (-not $Label) { $Label = "$numeric-dev" }
  $Label = $Label -replace '^v', ''
  if ($Label -notmatch "^$([regex]::Escape($numeric))(-[0-9A-Za-z.-]+)?$") {
    throw "Version '$Label' does not match project(VERSION) $numeric. Bump CMakeLists.txt, or fix the tag."
  }
  [pscustomobject]@{ Numeric = $numeric; Label = $Label }
}

# ---- The build belongs to the tree -----------------------------------------------------------------

# Throws unless obs/milkdobs.dll in $BuildDir was built from $Tree and is up to date. The package takes the DLL from
# the build and the locale and effects from the tree: from two versions of the source, the docks show raw text keys.
function Assert-BuildMatchesTree {
  param([Parameter(Mandatory)][string]$BuildDir, [Parameter(Mandatory)][string]$Tree)
  $cache = Join-Path $BuildDir 'CMakeCache.txt'
  if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { throw "$BuildDir is not a CMake build folder (no CMakeCache.txt)" }
  $values = @{}
  foreach ($line in Get-Content -LiteralPath $cache) {
    if ($line -match '^(CMAKE_HOME_DIRECTORY|CMAKE_GENERATOR|CMAKE_MAKE_PROGRAM):[A-Z]+=(.*)$') { $values[$Matches[1]] = $Matches[2] }
  }
  $from = $values['CMAKE_HOME_DIRECTORY']
  if (-not $from) { throw "$cache does not say which source tree it builds" }
  $full = { param($path) [System.IO.Path]::GetFullPath($path).TrimEnd('\', '/') }
  if ((& $full $from) -ne (& $full $Tree)) { # -ne ignores case, as Windows paths do
    throw ("The build and the source tree do not match: $BuildDir was built from $(& $full $from), but this script " +
      "packages the texts of $(& $full $Tree). Run the New-Package.ps1 of the tree that was built, or build this one.")
  }
  if ($values['CMAKE_GENERATOR'] -notlike 'Ninja*') {
    throw "Cannot tell whether $BuildDir is up to date: its generator is '$($values['CMAKE_GENERATOR'])', not Ninja"
  }
  # A dry run: it builds nothing. Any other line, such as "Re-running CMake", means that there is something to do.
  $global:LASTEXITCODE = 0
  $said = @(& $values['CMAKE_MAKE_PROGRAM'] -C $BuildDir -n milkdobs 2>&1 | ForEach-Object { "$_".Trim() } |
      Where-Object { $_ -and $_ -notmatch '^ninja: Entering directory' })
  if ($LASTEXITCODE -ne 0) { throw "Ninja could not check ${BuildDir}: $($said -join ' ')" }
  if ($said.Count -ne 1 -or $said[0] -ne 'ninja: no work to do.') {
    throw "milkdobs.dll in $BuildDir is older than its source. Build it, run the tests, then package. Ninja would run: $($said | Select-Object -First 3 | Join-String -Separator '; ')"
  }
}

# ---- The source we offer (docs/09 "Licensing") -----------------------------------------------------

# The archives vcpkg built projectM-4.dll from: projectM at the commit the port pins, and projectm-eval, which is
# linked into the same DLL. $Downloads is vcpkg's downloads folder. Exactly one archive of each, or it throws.
function Get-ProjectMSource {
  param([Parameter(Mandatory)][string]$Tree, [Parameter(Mandatory)][string]$Downloads)
  $portfile = Get-Content (Join-Path $Tree 'vcpkg-overlays\projectm\portfile.cmake') -Raw
  if ($portfile -notmatch '(?m)^\s*REF\s+([0-9a-f]{40})\b') { throw 'No pinned REF in the projectm portfile' }
  foreach ($want in @(
      @{ Name = 'projectm'; Pattern = "projectM-visualizer-projectm-$($Matches[1]).tar.gz" },
      @{ Name = 'projectm-eval'; Pattern = 'projectM-visualizer-projectm-eval-*.tar.gz' })) {
    $found = @(Get-ChildItem -LiteralPath $Downloads -File | Where-Object { $_.Name -like $want.Pattern })
    if ($found.Count -ne 1) { throw "Expected one $($want.Name) source archive ($($want.Pattern)), found $($found.Count)" }
    [pscustomobject]@{ Name = $want.Name; Path = $found[0].FullName }
  }
}

# ---- The preset pack --------------------------------------------------------------------------------

# How many presets are in the pack that -Presets holds, and the longest path below that folder. It throws when the pack
# is not fit to ship: a preset under another extension, or a notice missing.
function Get-PresetPack {
  param([Parameter(Mandatory)][string]$Presets)
  $root = (Resolve-Path -LiteralPath $Presets).ProviderPath.TrimEnd('\')
  $names = @([System.IO.Directory]::EnumerateFiles($root, '*', 'AllDirectories') | ForEach-Object { $_.Substring($root.Length + 1) })
  foreach ($need in 'LICENSE.md', 'README.md', 'MilkDOBS Originals\README.md') {
    if ($names -notcontains "Cream of the CrOBS\$need") { throw "The preset pack has no $need" }
  }
  $odd = @($names | Where-Object { $_ -notmatch '^Cream of the CrOBS\\.+\.(milkdobs|md)$' })
  if ($odd.Count) { throw "Not part of the preset pack: $($odd | Select-Object -First 3 | Join-String -Separator ', ')" }
  [pscustomobject]@{
    Count = @($names | Where-Object { $_.EndsWith('.milkdobs') }).Count
    LongestPath = ($names | Measure-Object -Property Length -Maximum).Maximum
  }
}

# ---- T70: what the installer says it wrote ----------------------------------------------------------

# The files and folders Inno Setup's /LOG names as written, and the ones of them outside every $Root. This does not
# depend on what else the machine was doing, as the two snapshots do.
function Get-InstallerWrite {
  param([string[]]$Log = @(), [Parameter(Mandatory)][string[]]$Root)
  $written = @($Log | ForEach-Object { if ($_ -match 'Dest filename:\s+(.+?)\s*$') { $Matches[1] } })
  $prefixes = @($Root | ForEach-Object { $_.TrimEnd('\') + '\' })
  [pscustomobject]@{
    Written = $written
    Outside = @($written | Where-Object { $path = $_
        -not ($prefixes | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }) })
  }
}

# ---- T70: inventory comparison ---------------------------------------------------------------------

# What an install may add (docs/11 T70): the plugin folder and everything in it, its config folder, and its
# uninstaller entry; with the presets, also their folder. $Snapshot values: section name -> hashtable of item -> fingerprint.
function Compare-Inventory {
  # -HostRan: OBS ran between the two snapshots, so changes in its own folder under %APPDATA%, and in its shader
  # cache under %ProgramData% (our effects are compiled into it too), are its own. Nothing with "milkdobs" in its
  # path is excused.
  param([Parameter(Mandatory)]$Before, [Parameter(Mandatory)]$After, [ValidateSet('install', 'uninstall')][string]$Phase = 'install',
    [switch]$HostRan,
    [string]$PresetsDir, # an install: where the user wanted the presets
    [string[]]$Kept = @()) # an uninstall: files of the user's own among the presets, which stay with their folders
  $pluginDir = '\\obs-studio\\plugins\\milkdobs(\\|$)'
  $configDir = '\\obs-studio\\plugin_config(\\milkdobs(\\|$)|$)'
  $parents = '\\obs-studio(\\plugins)?$' # folders the installer may have to create above the plugin folder
  $obsOwn = '\\AppData\\Roaming\\obs-studio(\\|$)|\\ProgramData\\obs-studio\\shader-cache(\\|$)'
  $uninstallKey = '\\Uninstall\\\{B7E4F1A2-5C3D-4E8B-9F6A-2D1C0B8A7E54\}_is1$'
  $under = { param($path, $folder) $path -eq $folder -or $path.StartsWith("$folder\", [StringComparison]::OrdinalIgnoreCase) }
  $failures = [System.Collections.Generic.List[string]]::new()
  $review = [System.Collections.Generic.List[string]]::new()
  $expected = [System.Collections.Generic.List[string]]::new()
  foreach ($section in @('files', 'uninstall', 'services', 'drivers', 'firewall', 'tasks', 'run')) {
    $a = $Before.$section; $b = $After.$section
    if ($null -eq $a -or $null -eq $b) { $failures.Add("section '$section' is missing from a snapshot"); continue }
    $a = ConvertTo-ItemTable $a; $b = ConvertTo-ItemTable $b
    # Only what differs is sorted: a whole machine has too many files to sort them all.
    $changes = [System.Collections.Generic.SortedDictionary[string, string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($key in $a.Keys) {
      if (-not $b.ContainsKey($key)) { $changes[$key] = 'removed' } elseif ($a[$key] -ne $b[$key]) { $changes[$key] = 'changed' }
    }
    foreach ($key in $b.Keys) { if (-not $a.ContainsKey($key)) { $changes[$key] = 'added' } }
    foreach ($entry in $changes.GetEnumerator()) {
      $key = $entry.Key; $change = $entry.Value
      $line = "$change $section $key"
      if ($section -eq 'files' -and $HostRan -and $key -match $obsOwn -and $key -notmatch 'milkdobs') {
        $expected.Add("$line (OBS's own)")
      } elseif ($section -eq 'files') {
        # After an uninstall only the user's config may remain.
        $ok = if ($Phase -eq 'install') { $key -match $pluginDir -or $key -match $configDir -or ($change -eq 'added' -and $key -match $parents) }
        else { $key -match $configDir -or ($change -eq 'added' -and $key -match $parents) }
        if (-not $ok -and $Phase -eq 'install' -and $PresetsDir) {
          $ok = (& $under $key $PresetsDir) -or ($change -eq 'added' -and (& $under $PresetsDir $key))
        }
        if (-not $ok -and $Phase -eq 'uninstall' -and $change -eq 'added') {
          $ok = [bool]($Kept | Where-Object { & $under $_ $key })
        }
        if ($ok) { $expected.Add($line) }
        elseif ($key -match 'milkdobs|\\obs-studio\\') { $failures.Add($line) }
        else { $review.Add($line) } # other software writes files too; a person decides
      } elseif ($section -eq 'uninstall' -and $key -match $uninstallKey -and $Phase -eq 'install') {
        $expected.Add($line)
      } elseif ($section -eq 'uninstall' -and $key -notmatch 'milkdobs|B7E4F1A2') {
        $review.Add($line)
      } else {
        $failures.Add($line) # no service, driver, firewall rule, task or autostart is ever ours
      }
    }
  }
  if ($Phase -eq 'install' -and -not ($expected | Where-Object { $_ -match '^added uninstall ' })) {
    $failures.Add('the uninstaller entry was not added')
  }
  [pscustomobject]@{
    Verdict = if ($failures.Count) { 'FAIL' } elseif ($review.Count) { 'REVIEW' } else { 'PASS' }
    Failures = $failures.ToArray(); Review = $review.ToArray(); Expected = $expected.ToArray()
  }
}

function ConvertTo-ItemTable {
  param($Value)
  $table = @{} # case-insensitive, as Windows paths and registry keys are
  if ($Value -is [System.Collections.IDictionary]) { foreach ($k in $Value.Keys) { $table[$k] = [string]$Value[$k] } }
  else { foreach ($p in $Value.PSObject.Properties) { $table[$p.Name] = [string]$p.Value } }
  $table
}
