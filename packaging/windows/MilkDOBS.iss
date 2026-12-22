; SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
; SPDX-License-Identifier: GPL-3.0-or-later
;
; The Windows installer (docs/09 "Packaging"), Inno Setup 6. Built by tools/package/New-Package.ps1 from
; the staged plugin folder, never by hand:
;
;   ISCC /DVersion=0.1.0-dev /DNumericVersion=0.1.0 /DStage=<...>\stage\milkdobs
;        /DOutputDir=<dir> /DOutputBase=MilkDOBS-0.1.0-dev-windows-x64-setup MilkDOBS.iss
;
; It installs one folder, %ProgramData%\obs-studio\plugins\milkdobs, and its uninstaller entry: no services,
; drivers, registry settings, file types, shortcuts or network rules (docs/11 T70). The user's settings in
; %APPDATA%\obs-studio\plugin_config\milkdobs stay on uninstall.
;
; The Visual C++ runtime is not bundled: OBS needs it itself. Unsigned until signing is set up.

#ifndef Version
  #error Pass /DVersion=<label>, e.g. 0.1.0-beta.1
#endif
#ifndef NumericVersion
  #error Pass /DNumericVersion=<major.minor.patch>
#endif
#ifndef Stage
  #error Pass /DStage=<staged milkdobs folder>
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif
#ifndef OutputBase
  #define OutputBase "MilkDOBS-" + Version + "-windows-x64-setup"
#endif

[Setup]
; Never change: it is how an upgrade finds the installed copy (and what Get-InstallInventory.ps1 expects).
AppId={{B7E4F1A2-5C3D-4E8B-9F6A-2D1C0B8A7E54}
AppName=MilkDOBS
AppVersion={#Version}
AppVerName=MilkDOBS {#Version}
AppPublisher=The MilkDOBS contributors
VersionInfoVersion={#NumericVersion}.0
VersionInfoProductVersion={#NumericVersion}.0
VersionInfoProductTextVersion={#Version}
DefaultDirName={commonappdata}\obs-studio\plugins\milkdobs
; OBS only finds the plugin there, so the folder is not a choice.
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19044
LicenseFile={#Stage}\data\licenses\GPL-3.0-or-later.txt
UninstallDisplayName=MilkDOBS
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
; A running OBS holds milkdobs.dll: ask to close it rather than require a restart.
CloseApplications=yes
RestartApplications=no
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBase}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
