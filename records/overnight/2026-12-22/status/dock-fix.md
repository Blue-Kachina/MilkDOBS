# dock-fix
State: ready
Updated: 2026-12-23   Branch: overnight2/dock-fix   Last commit: f9d74c6 (compiles: yes, ctest: Release 500/500, Debug 456/456)
Next action: orchestrator merges, adds MissingFilesCheck to the t30 line of host-tests.ps1 (below), re-runs t30, t32, t33 once each.
No C++ changed, so no new staging is needed for this branch.

## Steps
- [x] T30: launcher switch -MissingFilesCheck; the judge allows 0 leaks for T30 (was 1)
- [x] T32: judge reads "queued (targets 4)", and arm lines from the script's previous step on
- [x] T33: script waits 500 ms before setting the bars; judge compares paths without regard to \ or /

## Commands run and results
- build.ps1 Release 500/500, `-Config Debug` 456/456 (Debug does not build the OBS module); summarize-host.py selftest ok
- new judge on the old o2-1b logs: T31 PASS, T32 PASS, T30 FAIL (3 leaks, 0 allowed), T33 FAIL (bars step failed, copies 0.13-0.20 s late, not 3.75 s)

## Host tests for the orchestrator
- host-tests.ps1, Test 't30': `Run m6-t30.txt t30 @{Sources = 12; Settings = @{quality = 25 }; MissingFilesCheck = $true; TimeoutSeconds = 400 }`
  Without the switch T30 fails with 3 leaks. Pass: the judge's verdict, 0 leaks.
- `host-tests.ps1 -Only t30,t32,t33 -Out <new folder>`, about 3.5 min
- Only if T30 still leaks: control without MilkDOBS, 30 s (hosts/obs-33.0.3 has no module; not tried yet). Expected 1 leak, then 0:
  `foreach ($c in $false,$true) { $j = Start-Job { param($c) & D:\Dev\Hobby\MilkDOBS\obs\tests\host\run-portable.ps1 -Obs D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3 -Script D:\Dev\Hobby\MilkDOBS\obs\tests\host\quit-only.txt -Presets D:\Dev\Hobby\MilkDOBS\obs\tests\host\presets -Wav D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav -Out D:\Dev\Hobby\MilkDOBS\hosts\night-runs\leak-control -NoVisualizer -MissingFilesCheck:$c -TimeoutSeconds 60 } -ArgumentList $c; Start-Sleep 12; Get-Process obs64 | Where-Object Path -like '*\hosts\obs-33.0.3\*' | ForEach-Object CloseMainWindow; $r = Receive-Job $j -Wait; Select-String $r.log -Pattern 'memory leaks' }`

## Decisions and doc changes to apply
- progress.md line 577 (open question: who leaks at exit): OBS, one obs_missing_files_t per loaded collection, because of our launcher flag.
  Source: OBSBasic::LoadData / ShowMissingFilesDialog, read in 31.1.1. Say "confirmed on 33.0.3" only after T30 shows 0.

## Not done or not verified
- Nothing ran in OBS. T33's 2-bar offset has never been seen in OBS. The 33.0.3 source was not available, only 31.1.1
- s22/m6-dropzone/obs-20261222-185934.log has 2 leaks with 1 load: the only log found that breaks the pattern, not explained
