# Overnight run · 21 to 22 December 2026

[Milestones](../../../docs/10-delivery.md) / [Live state](STATE.md) / [Worker rules](WORKER-RULES.md) / [Workflow script](wave.js)

**Starting assumption (from the user):** M2 is finished and passes.
**Aim:** as much of M3 to M10 as the quota allows, always leaving something that can be resumed.

## 1. Before you go to bed

1. Let the session "Progress summary and remaining work" finish and write its T20 results to `records/progress.md`. It must not edit code during the night.
2. Approve the local git repository (section 7, question 1). Nothing is pushed.
3. Open a **new local** session in this folder: model **Sonnet 5.6**, effort **medium**, permission mode **Auto**. Turn **Remote Control off** for it: a workflow does not wait for a limit reset under Remote Control.
4. Under `/config`, check that **Dynamic workflows** is on. If a session-limit card appears, leave **Auto-continue when limits reset** ticked.
5. Leave the app open and the PC on. Turn on "Keep awake for this session" in the title menu. Close games, recorders and the NVIDIA overlay.
6. Optional, for M8: start Docker Desktop and approve the image download (question 3).
7. Paste the start prompt (section 8), and stay until the first workflow is running, in case a permission prompt appears.

## 2. Models

| Job | Model · effort | Why |
|---|---|---|
| Orchestrator | **Sonnet 5.6 · medium** | It has the most turns and re-reads its context on each one, so it is where an expensive model costs most. The script, the gates and the summarisers make most of the decisions. |
| `t20-fix`, `m7-interop` | Opus 5.6 · high | Timing races, GL/D3D sharing: a wrong answer here looks right |
| `m5-picture`, `m6-display` | Opus 5.6 · medium | They touch OBS's graphics thread, but the design is settled |
| Review, once per wave | Opus 5.6 · high | One reviewer sees all branches together |
| `m5-remote`, `m6-model`, `m6-rack` | Sonnet 5.6 · high | Large, but well specified and testable |
| `host-tests`, `m6-library`, `m10-package`, `m8-linux` | Sonnet 5.6 · medium | Follows existing patterns |
| Reading long host logs | Haiku 5.5 · low | Returns only the figures, so logs stay out of the orchestrator's context |

Not used: Fable, because its use can be billed as usage credits instead of plan quota. If the orchestrator makes two bad calls in a row, switch it to Opus 5.6.

## 3. Waves

At most 3 workers at once. Each works in its own git worktree, and workers in the same wave own different files. Each wave: **build in parallel → one review → fix blocking findings → orchestrator merges → quiet host tests**.

| Wave | Packages | Needs | Host tests afterwards (no worker running) |
|---|---|---|---|
| 0 | none (preflight, section 4) | M2 done | T20 in OBS, only if there is no result for the current code (17 min per run) |
| 1 | `m5-picture`, `m5-remote`, `host-tests` | wave 0 | T10, T11, T15 (sync offset), T25, T34 levels, T40, T41, T42, T50, T51, T65, T14 (10 min), T21 readback with 3 sources |
| 2 | `m7-interop`, `m6-model`, `m10-package` | wave 1 merged | T20 again, T21 zero-copy, T24 forced fallbacks, T25 through Path W, a load and smoke run in OBS 33.1.0-beta1 |
| 3 | `m6-display`, `m6-rack`, `m6-library` | wave 2 merged **and dock gate open** | T30 to T35, T37, T38, T53, and an image of the docks |
| 4 (stretch) | `m8-linux` | quota left | ctest in a container, only if Docker is approved |
| Last | none | final merged build | T80 soak, 2 hours; almost no quota |

**The dock gate.** CLAUDE.md forbids dock UI before M2 **and M3** pass, and your assumption covers only M2. The gate opens when T20 in OBS counts **0** repeats and T10, T11 and T65 pass.

**If T20 in OBS still fails at wave 0,** use these waves instead:
1. `t20-fix`, `m5-picture`, `m5-remote`, then T20 again.
2. `host-tests`, `m6-model`, `m10-package`. If T20 now passes, continue with `m7-interop` and then the dock wave.
3. `m7-interop`, then `m6-display` with the note "dock gate is closed" (texture input only), then `m8-linux`.

**What cannot be finished tonight, whatever the quota:**
- M6: the 20-minute manual VJ session and the Narrator pass (T36) need you.
- M4: judging the look effects by eye.
- M7: T24 on an AMD GPU.
- M8: a real X11 or Wayland session. M9: a Mac; it is left out because nothing here could even compile it.
- M10: installing and uninstalling (T70) needs you or a clean VM. T72 needs Linux.

## 4. Orchestrator procedure

**Preflight**
1. Read this file, `STATE.md`, and the "Next action" part and newest session of `records/progress.md`. Nothing else yet.
2. Confirm that no `obs64`, `mdo-bench` or other session is working in this folder. If one is, wait for it. Never stop it.
3. Only if the user approved git: `git init -b main`, check `git status` for anything that should not be in, commit the baseline, then `git switch -c overnight/main`. If git was not approved, stop and say so.
4. Run `build.ps1 -Tree D:\Dev\Hobby\MilkDOBS`. The baseline must be green. This script has not been run yet, so fix it here if needed.
5. Record in `STATE.md` whether M2's exit is on record. If it is not, continue on the user's assumption and say so in the morning report.
6. Settle the T20 gate, then choose the normal or the alternative waves.

**For each wave**
1. Check the budget (section 5).
2. For each package: `git worktree add build-ws/<id> -b overnight/<id> overnight/main`. If the branch already exists, reuse it.
3. Write the wave, packages and script path to `STATE.md`. Start `Workflow({scriptPath: "D:/Dev/Hobby/MilkDOBS/records/overnight/2026-12-21/wave.js", args: {packages: [...]}})`, then write the run ID to `STATE.md` at once. Do nothing else on the machine while it runs.
4. Merge only branches the review marked `merge: true`, or whose fixes came back `ready`. Merge one at a time with `--no-ff`, and run `build.ps1` after each. Undo a merge that breaks the build, and record it. An unreviewed branch is never merged.
5. Apply the decisions from the status files to `docs/01-product.md` and the chapters. Mark new names **proposed**.
6. Stage: `cmd /c "call <vcvars64.bat> -vcvars_ver=14.38 && cmake --build D:\Dev\Hobby\MilkDOBS\build-obs --target milkdobs_stage"`.
7. Run the wave's host tests one at a time as background commands, through `run-portable.ps1`. Have one Haiku agent per batch turn the logs into figures.
8. Add a session entry to `records/progress.md`, commit, and update `STATE.md`.

**A failing host test** gets one fix attempt by one Opus agent, then one re-run. If it still fails, record it and move on. Never change a pass criterion.

**At the end,** or when the budget stops the run, write `MORNING.md`: what works, what is qualified, what failed, what was not run, the decisions waiting for the user, and the exact resume point.

## 5. Quota

At 22:20 the 5-hour window was 5% used and resets at **02:40**. The week was 33% used and resets on 26 December at 23:00. So the night covers this window and the next one, up to 07:40.

- Read `get_usage` before every wave and write it to `STATE.md`. After wave 1, use its real cost to judge the rest; nothing here is a forecast of cost.
- **5-hour window above 75%:** start no wave. Run host tests instead: they take machine time but hardly any quota.
- **Weekly above 80%:** start no wave. Finish host tests, run the soak, write `MORNING.md`. This leaves you 20% until the 26th. Change the figure here if you like.
- A workflow that hits the 5-hour limit waits and continues by itself, at most twice per run. That is one reason each wave is its own run.

## 6. If it stops

Progress is kept in four places, so at most one step is lost:

| Where | Written by | When |
|---|---|---|
| Commits on `overnight/<id>` | each worker | after every step that compiles |
| `status/<id>.md` | that worker only | at the start, after each step, before any long command, at the end |
| `STATE.md` | orchestrator only | before and after every wave, merge and host test |
| `records/progress.md` | orchestrator only | after each wave |

- **Same session still open:** it normally continues by itself. If not, type "continue". It relaunches the same script with `resumeFromRunId`, and finished workers return their saved results.
- **Session gone:** open a new one with the settings from section 1 and paste the resume prompt. Workers continue from their branch and status file, not from the old run.

## 7. Defaults, unless you say otherwise

**Needs your yes before the run:**
1. A local git repository here, a baseline commit on `main`, and commits on `overnight/*` branches. Without it, parallel workers would overwrite each other's half-finished files.

**Used if you say nothing** (none of these ship tonight, so all can still change):

2. The `_off` hotkey names stay (D17). "Ignore master" is not built.
3. No downloads. M8 is therefore written but not compiled.
4. Controls without a place in the rack: link, Follow, audio input, auto mode, rating and macros 5 to 8 go under a row's **More**. The leader picker, view filter and the 2 bars, 8 bars and drop quantize values go in a menu in the master section.
5. Link and Follow have no command yet, so `link` and `follow` are added as **proposed** verbs.
6. A hidden OBS on Windows 11: leave OBS alone and warn in the user guide.
7. Zero-copy stays off by default until T21 passes.

## 8. Prompts

**Start:**

> Run the overnight plan in records/overnight/2026-12-21/PLAN.md. You are the orchestrator. I approve using workflows with up to 3 parallel workers per wave as the plan describes, creating a local git repository here, and local commits on main (baseline only) and overnight/* branches. Never push. You may start and stop the portable OBS in hosts/. I am asleep: do not ask questions; use the plan's defaults, record open decisions, and keep STATE.md current.

**Resume:**

> Resume the overnight plan in records/overnight/2026-12-21/PLAN.md as its orchestrator, with the same approvals: workflows with up to 3 workers per wave, local commits on overnight/* branches, never push, portable OBS in hosts/ only. Read STATE.md, then status/*.md and the last commits of the overnight/* branches. Trust the commits over the notes where they differ. Continue at the first unfinished step.
