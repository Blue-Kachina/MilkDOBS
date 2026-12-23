# release-ci
State: ready
Updated: 2026-12-23   Branch: overnight2/release-ci   Last commit: 6bafe5c (compiles: yes, ctest: 500/500 local default config; Debug 456/456 at b6e27e7, scripts only changed since)
Next action: none for the worker. Orchestrator: merge; apply the doc changes below.
## Steps
- [x] ship projectm and projectm-eval sources  - [x] T70/T71 runner job  - [x] pin actions  - [x] local ctest  - [x] CI dry run green
## Commands run and results
- release run 51266325098 on 6bafe5c: windows job ok (500/500 ctest, T71 static), install job ok (T70 PASS with REVIEW noise only, T71 loaded); draft-release skipped (not a tag)
- run 51259378495 failed (OBS shader cache flagged); run 51263109958 failed (PASS printed, exit 2 leaked). Both fixed. So the judge does fail the job.
- ci run 51259379709 (b6e27e7): macos job never got a runner (GitHub capacity), other 3 green. Later ci runs for this branch cancelled to save runner time; ci.yml untouched.
## Host tests for the orchestrator
None.
## Decisions and doc changes to apply
- docs/11 T70/T71: now run by release.yml job `install` (tools/package/Test-Install.ps1) on a clean GitHub runner, OBS 33.0.3 installed; qualified for install/reinstall/uninstall and "module loaded", not rendering.
- T70 rules: REVIEW (Windows' own AppRepository/swidtag files) does not fail; OBS's %APPDATA%\obs-studio and ProgramData\obs-studio\shader-cache are excused after OBS ran; installer /LOG must show writes only in the plugin folder.
- D35: release page also carries the projectm-eval 1.0.7 source archive (linked into projectM-4.dll).
- draft-release now needs the install job.
## Not done or not verified
- T71 second half (beside another plugin shipping its own zlib/libpng) not run. Static check shows our DLLs import no zlib/libpng.
- No rendering on the runner (no GPU). Install over a running OBS not tested. Draft-release job never run (needs a tag).
- Pinned actions are v4 (Node 20, GitHub forces Node 24 with a warning). ci.yml actions are not pinned (not in scope).
