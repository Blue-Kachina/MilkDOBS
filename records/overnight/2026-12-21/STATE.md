# Overnight state (only the orchestrator writes here)

**Now:** wave 1 merged; its host tests running (host-wave1.ps1, results in hosts/night-runs/w1/results.txt, ~35 min)
**Next action:** read results.txt, record figures, add the progress.md session entry, commit; then wave 2 (start no worker while host tests run)
**Gates:** M2 exit on record: by waiver only (D30), not by its test · T20 in OBS: PASS with slack 1 (the default, D29), `s7c-t20-slack1`, 0 counted; not met without slack (3) · Dock gate: **open** (T20 0, T10, T11, T65 done in sessions 6-7)

**Preflight:** no other session or OBS/bench process was working. Git created; baseline `0b629e2` on `main`; work on `overnight/main`. `build.ps1` unchanged, baseline ctest 381/381 Release.
**Changed from the plan:** `.idea/` added to `.gitignore`. Session 7 finished after PLAN.md was written, so `wave.js` briefs were updated (crossfader picture and a first dock slice already exist; dock folder is `obs/src/dock/`). No new full T20 storm at wave 0: the s7c result plus the 25-take dock storm cover the current code (D30, short tests).

| Time | Wave | Packages | Run ID | Result | 5-hour / weekly |
|---|---|---|---|---|---|
| 23:08 | 0 | preflight | - | green | 16% (resets 02:40) / 34% |
| 23:12 | 1 | m5-picture, m5-remote, host-tests | wf_ff90859c-5b0 (task wj449p71j) | 3 ready, review: no blocking findings | 16→35% / 34→37% |

| Package | State | Branch merged as |
|---|---|---|
| m5-picture | merged, 404/404 ctest | 12a4c95 |
| m5-remote | merged, 404/404 ctest | f39d81a |
| host-tests | merged, 404/404 ctest | 571cb81 |

| Host test | Command and log | Result |
|---|---|---|

**After the merges:** `7829ad4` connects GetMaster's leader beat and fixes the T50 judge (review notes). Staged into hosts/obs-33.0.3-m3.

**Open decisions for the user:** see PLAN.md section 7
