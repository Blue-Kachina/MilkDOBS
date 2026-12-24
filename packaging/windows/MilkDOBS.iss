; SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
; SPDX-License-Identifier: GPL-3.0-or-later
;
; The Windows installer (docs/09 "Packaging"), Inno Setup 6. Built by tools/package/New-Package.ps1 from
; the staged plugin folder, never by hand:
;
;   ISCC /DVersion=0.1.0-dev /DNumericVersion=0.1.0 /DStage=<...>\stage\milkdobs
;        [/DPresets=<...>\Presets /DPresetCount=9783 /DLongestPreset=197]
;        /DOutputDir=<dir> /DOutputBase=MilkDOBS-0.1.0-dev-windows-x64-setup MilkDOBS.iss
;
; It installs %ProgramData%\obs-studio\plugins\milkdobs, its uninstaller entry and, unless the user unticks them, the
; presets, in a folder the user can choose: no services, drivers, registry settings, file types, shortcuts or network
; rules (docs/11 T70). The user's settings in %APPDATA%\obs-studio\plugin_config\milkdobs stay on uninstall, and so does
; everything in the presets' folder that this installer did not put there.
;
; Without its window: /VERYSILENT, with /MERGETASKS="!presets" for no presets or /PresetsDir="<folder>" for another folder.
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

#ifdef Presets
[Tasks]
Name: presets; Description: "&Cream of the CrOBS: {#PresetCount} presets to start with"; GroupDescription: "Presets:"
#endif

; Up to 0.1.0-dev the module was in bin\64bit, which OBS 33 calls legacy. The files by name, so that Setup sees an OBS
; that has them loaded; then the empty folders.
[InstallDelete]
Type: files; Name: "{app}\bin\64bit\milkdobs.dll"
Type: files; Name: "{app}\bin\64bit\projectM-4.dll"
Type: filesandordirs; Name: "{app}\bin"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifdef Presets
Source: "{#Presets}\*"; DestDir: "{code:PresetsDir}"; Tasks: presets; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: files; Name: "{app}\data\presets-folder.txt"
#endif

[Code]
const
  OldestObs = 33; // the first that finds a plugin in this layout
#ifdef Presets
  LongestPath = 259; // of a file, for Windows programs in general

var
  PresetsPage: TInputDirWizardPage;

function PresetsDir(Param: String): String;
begin
  Result := RemoveBackslashUnlessRoot(Trim(PresetsPage.Values[0]));
end;

procedure InitializeWizard;
var
  Folder: String;
begin
  PresetsPage := CreateInputDirPage(wpSelectTasks, 'Presets Folder', 'Where should the presets go?',
    'Every new MilkDOBS source starts with this folder. Put your own presets in it too: uninstalling leaves them there.',
    False, '');
  PresetsPage.Add('');
  Folder := ExpandConstant('{param:PresetsDir|}');
  if Folder = '' then
    Folder := GetPreviousData('PresetsDir', ExpandConstant('{commonappdata}\MilkDOBS\Presets'));
  PresetsPage.Values[0] := Folder;
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = PresetsPage.ID) and not WizardIsTaskSelected('presets');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Room: Integer;
begin
  Result := True;
  if CurPageID <> PresetsPage.ID then
    exit;
  Room := LongestPath - {#LongestPreset} - 1;
  if Length(PresetsDir('')) > Room then begin
    SuppressibleMsgBox(Format('This folder''s path is too long: some presets have long names, and Windows would not find them there.'#13#10#13#10 +
      'Choose a folder of at most %d characters. This one has %d.', [Room, Length(PresetsDir(''))]), mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  if WizardIsTaskSelected('presets') then
    SetPreviousData(PreviousDataKey, 'PresetsDir', PresetsDir(''))
  else
    SetPreviousData(PreviousDataKey, 'PresetsDir', GetPreviousData('PresetsDir', PresetsDir('')));
end;

{ The module reads it when OBS starts: the Presets Folder of new sources. Without the presets, one from before stays. }
procedure CurStepChanged(CurStep: TSetupStep);
var
  Lines: TArrayOfString;
begin
  if (CurStep <> ssPostInstall) or not WizardIsTaskSelected('presets') then
    exit;
  SetArrayLength(Lines, 1);
  Lines[0] := PresetsDir('');
  if not SaveStringsToUTF8File(ExpandConstant('{app}\data\presets-folder.txt'), Lines, False) then
    Log('presets-folder.txt could not be written');
end;
#endif

{ The major version of the installed OBS; 0 when there is none, or it does not say (OBS may be portable). }
function InstalledObsMajor: Integer;
var
  Folder: String;
  Major, Minor, Revision, Build: Word;
begin
  Result := 0;
  if not RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Folder) then
    if not RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', Folder) then
      exit;
  if GetVersionComponents(AddBackslash(Folder) + 'bin\64bit\obs64.exe', Major, Minor, Revision, Build) then
    Result := Major;
end;

function InitializeSetup: Boolean;
var
  Major: Integer;
begin
  Major := InstalledObsMajor;
  Result := (Major = 0) or (Major >= OldestObs);
  if not Result then
    SuppressibleMsgBox(Format('MilkDOBS needs OBS Studio %d or newer. This computer has OBS Studio %d.'#13#10#13#10 +
      'Update OBS (Help > Check For Updates), then run this installer again.', [OldestObs, Major]), mbCriticalError, MB_OK, IDOK);
end;
