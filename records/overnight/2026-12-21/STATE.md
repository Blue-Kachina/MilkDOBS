# Overnight state (only the orchestrator writes here)

**Now:** run complete. T80 re-run on the soak fix (`5df231c`) still FAILS (soak2/results.txt); nothing is running
**Next action:** for the user: read MORNING.md. No further fix attempt.
**Gates:** M2 exit on record: by waiver only (D30), not by its test · T20 in OBS: PASS with slack 1 (the default, D29), `s7c-t20-slack1`, 0 counted; not met without slack (3) · Dock gate: **open** (T20 0, T10, T11, T65 done in sessions 6-7)

**Preflight:** no other session or OBS/bench process was working. Git created; baseline `0b629e2` on `main`; work on `overnight/main`. `build.ps1` unchanged, baseline ctest 381/381 Release.
**Changed from the plan:** `.idea/` added to `.gitignore`. Session 7 finished after PLAN.md was written, so `wave.js` briefs were updated (crossfader picture and a first dock slice already exist; dock folder is `obs/src/dock/`). No new full T20 storm at wave 0: the s7c result plus the 25-take dock storm cover the current code (D30, short tests).

| Time | Wave | Packages | Run ID | Result | 5-hour / weekly |
|---|---|---|---|---|---|
| 23:08 | 0 | preflight | - | green | 16% (resets 02:40) / 34% |
| 23:12 | 1 | m5-picture, m5-remote, host-tests | wf_ff90859c-5b0 (task wj449p71j) | 3 ready, review: no blocking findings | 16→35% / 34→37% |
| 00:14 | 2 | m7-interop, m6-model, m10-package | wf_fc0a0f82-b1b (task w7getejso) | 3 ready; 2 blocking findings fixed; merged | 42→66% / 37→41% |
| 01:30 | 3 | m6-display, m6-rack, m6-library | wf_dc2f7d35-044 (task wb44kplrn) | 3 ready, no blocking findings; merged by the orchestrator | 66→90% / 41→44% |

| Package | State | Branch merged as |
|---|---|---|
| m5-picture | merged, 404/404 ctest | 12a4c95 |
| m5-remote | merged, 404/404 ctest | f39d81a |
| host-tests | merged, 404/404 ctest | 571cb81 |
| m7-interop | merged, 417/417 | 75095cf |
| m6-model | merged, 450/450 | 6bba974 |
| m10-package | merged, 452/452 (one test-file conflict: both tests kept) | e8e2a74 |
| m6-display, m6-rack, m6-library | merged, 470/470 (CMake and include conflicts: both sides kept) | 2cab7e1, ..., 4199158 |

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
| T20 full storm (wave 2 build) | w2/results.txt | PASS, 503 takes, 0 counted |
| T24 | t24-interop | PASS (6 faults) |
| T21 zero-copy | t21-three | FAIL: p99 222-1058 us, 4 counted (D33) |
| T25 zero_copy, beta1 smoke | t25-colour, m3-smoke | PASS (path used in T25 unconfirmed) |
| Package load | quit-only | not tested (module not found by env paths) |
| Final build: T20 full, T24, T25, T40, T41, T50, T51, dock tests | w3/results.txt | PASS (T20: 503 takes, 0 counted) |
| T80 soak | soak/results.txt | FAIL: 674 repeats after min 10, private +8 %, vram +2.9 % |
| t80-short before/after fix | host-t80short.ps1 | 1381 -> 507 repeats, counted 70 -> 6 |
| T20 after the soak fix | soak/t20-after | PASS, 0 counted |
| T80 re-run on the fix | soak2/results.txt | FAIL: 980 repeats (917 counted, 893 in one burst), private +4.6 %, vram +2.0 % |
| T40 | ws-client.py | PASS after fix-w1 (merged `6209134`); first run failed on event order |
| T50, T52 | t50-save3/reopen3, t52-load | PASS after fix-w1; first T50 run lost the cue |

**After the merges:** `7829ad4` connects GetMaster's leader beat and fixes the T50 judge (review notes). Staged into hosts/obs-33.0.3-m3.

**Open decisions for the user:** PLAN.md section 7; D31-D35 (keys `preset_cue_kind`, `delivery_path`; remote names; link/follow; PANIC key; packaging) in docs/01; the T40 judge now orders by `seq` (status/fix-w1.md)
