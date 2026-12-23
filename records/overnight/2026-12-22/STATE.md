# Overnight run 2 state

Updated: 23 Dec 2026 00:35

## Now
- **1b results** (`hosts/night-runs/o2-1b/results.txt`): PASS dockstorm (0 counted), smoke, dock, T31 (projectors by hand), T35 (+1.4 %), texture direction, non-ASCII folder (re-judged after a printing fix in the judge). **FAIL T30** (3 leaks vs 1), **T32** (TAKE ALL not accepted), **T33** (followbars set failed).
- `dock-fix` merged (test scripts only, no plugin defect). **T30 PASS** on re-run (first re-run failed because T30b.json was left from run 1; `host-tests.ps1` now removes it). **T32 PASS** (re-judged on the first log). **T33 still to re-run** in the 2b quiet window (it checks bar timing).
- Running: wave 2, workflow `wf_eb74d11c-f30` (port-obs, release-ci).
- Memory runs: not a MilkDOBS leak (A levels off), `memory-fix` skipped.
- Quota 00:45: 5-hour 47%, week 52%.

## Done
- Release dry run 51247617614 **failed** at the last packaging step: "Expected one projectM source archive, found 2" (build, ctest, T71 static, zip and installer were fine). Log: `hosts/night-runs/release-dryrun-1.log`. For `release-ci`.
- Preflight: `overnight2/main` = 2f5cd69, pushed; baseline 486/486 Release; baseline staged into `hosts/obs-33.0.3-s22` (`stage.ps1`).

## Quota
- 23:31: 5-hour 5% (resets 04:10), week 46%.

## Next
1. When wave 1 ends: merge per PLAN.md section 4 step 4, `build.ps1` after each merge, Debug once, push `overnight2/main`.
2. When the memory job ends: judge section 5, then stage into `hosts/obs-33.0.3-m3` and run 1b.
3. Read the dry run's log before wave 2 (`release-ci`).

## Open decisions
- none yet
