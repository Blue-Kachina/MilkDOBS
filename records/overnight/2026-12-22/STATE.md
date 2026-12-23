# Overnight run 2 state

Updated: 23 Dec 2026 02:05

## Now
- Wave 2 (`port-obs`, `release-ci`) reviewed merge:true, merged and pushed (`a961361`). Release 502/502, Debug 456/456.
- Merged build staged into `hosts/obs-33.0.3-m3` (milkdobs.dll 9CDF483F8B15).
- **Running 2b** (quiet machine, no builders): t33, smoke, quit, t42, dock, t10, t11, t24, t25, t40, t50, beta, t20. Results: `hosts/night-runs/o2-2b/results.txt`.
- **No wave before the quota resets** at 09:10 UTC (about 04:10 local): 5-hour 87 % is over the 75 % limit. So wave 3 (docs) waits; tests, records, package and soak do not.

## Done
- **1b** (`hosts/night-runs/o2-1b/results.txt`): PASS dockstorm (0 counted), smoke, dock, T31 (projectors by hand), T35 (+1.4 %), texture direction, non-ASCII folder (re-judged after a printing fix in the judge). T30 FAIL then PASS; T32 FAIL then PASS (re-judged on the first log); T33 FAIL, re-run in 2b. `dock-fix` changed test scripts only.
- Memory runs: not a MilkDOBS leak (600-take run levels off), `memory-fix` skipped.
- Release dry run 51247617614 failed at packaging (two source archives matched one filter); fixed by `release-ci`, dry run 51266325098 green including the clean-runner install job.
- Preflight: `overnight2/main` = 2f5cd69, pushed; baseline 486/486 Release.

## Quota
- 23:31: 5-hour 5 %, week 46 %.
- 00:45: 5-hour 47 %, week 52 %.
- 02:03: 5-hour 87 % (resets about 04:10), week 57 %.

## Next
1. Judge 2b; one fix and one re-run for a failure.
2. Record: docs/01 (proposed decisions), docs/09 and docs/11 changes listed in the status files, `records/progress.md`.
3. After the quota reset: wave 3 docs.
4. Package, look pictures, MORNING.md, then T80 (2 h), add its result.

## Open decisions
- To go into MORNING.md: D45, D46; the "slip together" switch T32 mentions does not exist; a new scene collection inherits the tap leader and controller hotkeys; thread priorities do nothing on Linux and macOS.
