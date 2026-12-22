# Overnight state (only the orchestrator writes here)

**Now:** wave 2 running
**Next action:** wait for wave 2, merge reviewed branches, stage, wave 2 host tests (T20 full storm, T21 zero-copy, T24, T25 Path W, 33.1.0-beta1 smoke)
**Gates:** M2 exit on record: by waiver only (D30), not by its test · T20 in OBS: PASS with slack 1 (the default, D29), `s7c-t20-slack1`, 0 counted; not met without slack (3) · Dock gate: **open** (T20 0, T10, T11, T65 done in sessions 6-7)

**Preflight:** no other session or OBS/bench process was working. Git created; baseline `0b629e2` on `main`; work on `overnight/main`. `build.ps1` unchanged, baseline ctest 381/381 Release.
**Changed from the plan:** `.idea/` added to `.gitignore`. Session 7 finished after PLAN.md was written, so `wave.js` briefs were updated (crossfader picture and a first dock slice already exist; dock folder is `obs/src/dock/`). No new full T20 storm at wave 0: the s7c result plus the 25-take dock storm cover the current code (D30, short tests).

| Time | Wave | Packages | Run ID | Result | 5-hour / weekly |
|---|---|---|---|---|---|
| 23:08 | 0 | preflight | - | green | 16% (resets 02:40) / 34% |
| 23:12 | 1 | m5-picture, m5-remote, host-tests | wf_ff90859c-5b0 (task wj449p71j) | 3 ready, review: no blocking findings | 16→35% / 34→37% |
| 00:14 | 2 | m7-interop, m6-model, m10-package | wf_fc0a0f82-b1b (task w7getejso) | running | 42% / 37% |

| Package | State | Branch merged as |
|---|---|---|
| m5-picture | merged, 404/404 ctest | 12a4c95 |
| m5-remote | merged, 404/404 ctest | f39d81a |
| host-tests | merged, 404/404 ctest | 571cb81 |

| Host test | Command and log | Result |
|---|---|---|
| T10, T11, T51, T52, T65, T41, T42 | host-wave1.ps1, results-run1.txt | PASS (T42: repeats 0 through a 100k-message flood) |
| T37/leader checks | m5-master, m5-leader | hold 1>2>0, panic leaves hold=2, error_frames=0 |
| T14 10 min | t14-auto.txt | PASS, 38 takes, all 8 bars |
| T21 readback, 3 sources | t21-three/baseline | informational PASS; counted repeats 0; video_render p99 2.2-3.2 ms (over the 1 ms budget); lagged 0 |
| Dock storm, 25 takes | m6-dock-storm.txt | 0 counted (20 CPU-heavy, all after one take), lagged 0 |
| T34 levels and pixels | results.txt | match the table; 204,175,0,204,185,158,185 |
| Look targets after size change | m5-look-targets.txt | no "could not" line, clean exit; pictures not inspected by eye |
| T15, offset 100 and 0 | t15-clap.txt | PASS both; sync offset NOT applied to capture timestamps |
| T25 Path R | t25-colour.txt | mean dE 0.00, orientation right |
| T40 | ws-client.py | PASS after fix-w1 (merged `6209134`); first run failed on event order |
| T50, T52 | t50-save3/reopen3, t52-load | PASS after fix-w1; first T50 run lost the cue |

**After the merges:** `7829ad4` connects GetMaster's leader beat and fixes the T50 judge (review notes). Staged into hosts/obs-33.0.3-m3.

**Open decisions for the user:** PLAN.md section 7; D31 (new key `preset_cue_kind`) and D32 (remote names) in docs/01; the T40 judge now orders by `seq` (status/fix-w1.md)
