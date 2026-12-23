# Overnight run 2 state

Updated: 22 Dec 2026 23:32

## Now
- **Wave 1 running:** workflow run `wf_3cdae904-7dc` (port-engine, app-fixes, dock-tests), worktrees in `build-ws/`.
- **Memory runs running** in the background: `host-mem.ps1`, log `hosts/night-runs/mem.log`, results `hosts/night-runs/mem/{A,B,C}`; started 23:31, about 65 min.
- **Release dry run:** GitHub run 51247617614 on `overnight2/main` (started 23:31).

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
