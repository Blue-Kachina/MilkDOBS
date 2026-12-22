# m10-package
State: ready
Updated: 2026-12-22   Branch: overnight/m10-package   Last commit: 6424370 (compiles: yes, ctest: Release 411/411, Debug 391/391)
Next action: review and merge; optionally run the layout host test below.
## Steps
- [x] tools/package/New-Package.ps1: staging, zip, contents list, SHA256SUMS; packaging/windows/MilkDOBS.iss
- [x] T71 static check, T70 inventory script, package_scripts ctest, `milkdobs_package` target (needs -DMILKDOBS_PROJECTM_DIR)
- [x] .github/workflows/release.yml (+ Get-ObsSdk.ps1, triplet), THIRD_PARTY_NOTICES.md, docs/12 user guide
- [x] Review fix: docs/12 obs-websocket example sent verb "next" (not a verb). Now cue_next then take.
      Test "the user guide's obs-websocket examples are accepted" (RemoteJsonTests.cpp) failed before, passes now.
      It runs the guide against a fake host; the two requests have not been sent to a running OBS.
## Commands run and results
- build.ps1 -Tree <worktree> Release and -Config Debug: all pass.
- New-Package.ps1 -BuildDir <worktree>\build-night-release -ProjectMDir D:\Dev\Hobby\MilkDOBS\hosts\projectm\569b46e
  -> zip + setup.exe in build-night-release\package (ISCC 6 compiled; installer never run). T71 static PASS, 2 DLLs.
  milkdobs.dll: system, VC++ runtime, obs, obs-frontend-api, Qt6 Core/Gui/Widgets. projectM-4.dll: system, VC++ runtime.
- Zip: milkdobs/bin/64bit/{milkdobs,projectM-4}.dll; data/effects (2), data/locale/en-US.ini,
  data/licenses (GPL, notices, projectm, projectm-eval, glm, projectm-source/ 4 files). No presets, no textures.
- Get-InstallInventory.ps1: one small-root snapshot + self-compare PASS (read only). Full snapshot not run.
- Files outside the owned list: CMakeLists.txt (add_subdirectory(tools/package)).
## Host tests for the orchestrator (exact command, duration, pass rule)
Per-plugin layout load (about 1 min; NOT tried: relies on OBS reading OBS_PLUGINS_PATH / OBS_PLUGINS_DATA_PATH,
and on a portable tree WITHOUT milkdobs staged; rebuild the package from the merged tree first):
  $p='<build>\package\stage\milkdobs'; $d="$env:TEMP\mdo-data"; New-Item -ItemType Directory -Force "$d\milkdobs"
  Copy-Item "$p\data\*" "$d\milkdobs" -Recurse -Force
  $env:OBS_PLUGINS_PATH="$p\bin\64bit"; $env:OBS_PLUGINS_DATA_PATH=$d
  run-portable.ps1 -Obs <portable OBS without milkdobs> -Script obs\tests\host\quit-only.txt -Presets <pack> -Wav <click> -Out <dir>
  then remove both env vars.
Pass: log has "module loaded" and "projectM ... loaded from ...\bin\64bit\projectM-4.dll" (not ...\milkdobs\), clean exit.
## Decisions and doc changes to apply
- docs/09, docs/11 T71 (proposed): "system or our own" also allows the VC++ runtime (OBS needs it) and, for
  milkdobs.dll only, obs.dll, obs-frontend-api.dll and OBS's Qt6 DLLs. The list is in tools/package/PackageLib.ps1.
- Persisted from the first release (proposed): installer AppId {B7E4F1A2-5C3D-4E8B-9F6A-2D1C0B8A7E54},
  install folder %ProgramData%\obs-studio\plugins\milkdobs. No VC++ redistributable is bundled.
- docs/09 "Licensing": LGPL source is offered as patch + port files in the package and the upstream source archive
  attached to the release; there is NO written three-year offer. The user should confirm this is enough.
- Release workflow creates a DRAFT release on a tag; workflow_dispatch is the dry run.
- docs/09 lists a presets/textures bundle, "MilkDOBS Originals", tools/mdw-convert, third_party/glad: none exist.
  docs/12 now says there are no presets. README "No MilkDOBS code exists yet" is stale (not my file).
## Not done or not verified
- T70 (install/uninstall), T72, T71's zlib/libpng neighbour test: not run. Installer and uninstaller never run.
- release.yml and Get-ObsSdk.ps1 have NEVER run (no remote, no downloads); the YAML was not machine-validated.
- Loading from %ProgramData% per-plugin layout has not been seen in any OBS (docs/09 asked to check at M0).
- No support matrix, no signing. -ContentDir (bundle presets/textures) exists but is untested with real content.
- docs/12 was written from status files and records; its install steps and menu wording were not checked in OBS.
