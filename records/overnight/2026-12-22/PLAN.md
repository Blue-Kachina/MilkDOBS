# Overnight run 2 · 22 to 23 December 2026

[Milestones](../../../docs/10-delivery.md) / [Worker rules](WORKER-RULES.md) / [Workflow script](wave.js) / [Previous run](../2026-12-21/PLAN.md)

**Aim:** everything still planned that can be done without the user: the dock checks, the leftovers before the beta, a tested installer, and first Linux and macOS builds.
**The user now uses MilkDOBS for real.** `main`, their installed copy and their OBS settings stay untouched; everything lands on `overnight2/main` for them to merge.

## 1. What is left, and who does it

| Left over | Where it goes |
|---|---|
| M6: T30-T33, T35, the parts of T36 that need no person | `dock-tests` |
| M7: is the texture input the right way up? | `app-fixes` |
| Preset folders with non-ASCII names; empty ratings and tags in `GetPresets`; frame trace too short for a 2-hour run; unexplained `audio_skipped_frames` | `app-fixes` |
| M10: memory growth in T80 (D38 wants a short look) | memory runs, then `memory-fix` |
| M10: T70, T71's loading half, release dry run | `release-ci`, on GitHub's clean Windows machine |
| M8 Linux, M9 macOS: build, tests, packages | `port-engine`, then `port-obs` |
| README still says "No MilkDOBS code exists yet"; the user guide lacks the docks; no support matrix | `docs` |

**Needs the user, whatever the quota:** the 20-minute VJ session, Narrator (T36), judging the look effects, a real Linux desktop, a Mac, an AMD or Intel GPU.

**Left out on purpose:**
- Smoother playback: T21 zero-copy, T80's repeats, T20 with auto mode, a hidden OBS on Windows 11 (postponed by D38).
- Zero-copy on Linux and macOS (Paths L and M). Nothing here can test it, and the Windows version misses its budget.
- M9's options: Ableton Link, MIDI learn, a second cue. Each is opt-in and needs a decision first.

## 2. What makes this run efficient

1. **GitHub does what this PC can't.** The repository is public, so its Linux, macOS and Windows machines are free. This needs pushed `overnight2/*` branches (section 7).
2. **Slow things that cost no quota start first:** the release dry run and the memory runs go in the background while wave 1 builds. Their results are ready when wave 2 needs them.
3. **Memory runs may share the machine with builders,** because they judge memory and not timing. Everything that judges smoothness waits for a quiet machine.
4. **One owner per file per wave.** `engine/` is Windows-only today, so one worker splits it first; the OBS part follows in wave 2.
5. **The 2-hour soak is last.** It uses almost no quota and blocks nobody.

## 3. Schedule

At most 3 builders at once, then one review of all branches, then fixes, then merges one at a time.

| Step | Work | Model · effort | Waits for |
|---|---|---|---|
| 0 | Preflight, then start the release dry run and the memory runs in the background | orchestrator | - |
| **Wave 1** | `port-engine` | Opus 5.6 · high | step 0 |
| | `app-fixes` | Sonnet 5.6 · high | |
| | `dock-tests` | Sonnet 5.6 · high | |
| 1b | Quiet host tests: T30-T33, T35, texture direction, non-ASCII folder, `m6-dock.txt`, a 25-take dock storm | orchestrator | wave 1 merged |
| **Wave 2** | `port-obs` | Opus 5.6 · medium | `port-engine` merged |
| | `release-ci` | Sonnet 5.6 · medium | dry run's log |
| | `memory-fix`, only if section 5 blames MilkDOBS | Opus 5.6 · high | memory runs |
| 2b | Quiet host tests: full T20, T10, T11, T24, T25, T40, T41, T50, T51, and a smoke run in 33.1.0-beta1 | orchestrator | wave 2 merged |
| **Wave 3** | `docs` | Sonnet 5.6 · medium | results of 2b |
| Last | Package, pictures of the look effects, `MORNING.md` draft, then T80 (2 h) | orchestrator | everything |

**How long:** last time a wave with its merges and host tests took 60 to 75 minutes. Two such waves, the tests, `docs` and the soak suggest 5 to 6 hours. Waiting for GitHub could add to that.

**If time or quota runs short,** drop in this order: `port-obs`, `memory-fix`, `release-ci`. Never drop 2b: `port-engine` changes the rendering code, so an unproven merge is worth nothing to the user.

## 4. Orchestrator procedure

**Preflight**
1. Read this file, `STATE.md` if it exists, and "Next action" plus the gate table in `records/progress.md`.
2. Check that no `obs64`, `mdo-bench` or other session is working here. Never stop one: the user's own OBS may be open. If it is, do the builds and wait with the host tests.
3. `git switch -c overnight2/main main`. Commit this folder. Run `../2026-12-21/build.ps1 -Tree D:\Dev\Hobby\MilkDOBS`; the baseline must be green (session 24: 486/486 Release).
4. `git push -u origin overnight2/main`, then `gh workflow run release.yml --ref overnight2/main`. Do not wait for it.
5. Stage the baseline into `hosts/obs-33.0.3-s22` and start the memory runs (section 5) as **one** background job.

**Each wave**
1. Check quota (section 6).
2. For each package: `git worktree add build-ws/<id> -b overnight2/<id> overnight2/main`. Reuse it if it exists.
3. Write the wave to `STATE.md`. Run `Workflow({scriptPath: "D:/Dev/Hobby/MilkDOBS/records/overnight/2026-12-22/wave.js", args: {packages: [...], note: "..."}})` and write down the run ID at once.
4. Merge with `--no-ff`, only what the review marked `merge: true` or whose fixes came back `ready`. Run `build.ps1` after each merge, and Debug once per wave. Undo a merge that breaks it. Push `overnight2/main` after each wave.
5. Wait for the memory job to end, then stage into `hosts/obs-33.0.3-m3` and run the quiet tests one at a time. A Haiku 5.5 agent turns long logs into figures.
6. Apply decisions from the status files to `docs/01` as **proposed**, add a session to `records/progress.md`, commit, update `STATE.md`.

**A failing host test** gets one fix by one Opus agent and one re-run, then it is recorded as failed. Never change a pass rule.

**At the end:** build the package with `New-Package.ps1` into `build-night-release/package-night2`. Write `MORNING.md`: what works, what failed, what was not run, decisions, and the user's checklist (section 8). Start T80, then add its result.

**Correct on the way:** `records/progress.md` and the header of `ci.yml` say the Windows CI job never ran. It has, and passed on `ace1b96` and `43c8ca8`. That closes M0's leftover.

## 5. The memory runs

T80 showed about 0.9 MB a minute and could not say why. These short runs compare causes. One source, the same preset pack, 20 minutes each, in `hosts/obs-33.0.3-s22`, with this folder's `host/` scripts:

| Run | Script and extra options | Tells us |
|---|---|---|
| A | `mem-takes.txt` | Growth per take: about 600 takes, a preset every 2 s |
| B | `mem-idle.txt`, `-Settings @{auto_mode='manual'}` | Growth with the dock and recording, but no takes |
| C | `mem-idle.txt -NoVisualizer` | What OBS and the recording grow by themselves |

Compare private memory from the third sample on, because caches fill first.
- **A grows much more than B:** something is kept per preset load. Run `memory-fix`.
- **B grows much more than C:** something is kept per frame or by the dock. Run `memory-fix`.
- **All about the same, or A levels off:** not a MilkDOBS leak. Record the figures, skip `memory-fix`.

## 6. Quota

At 23:20: 5-hour window 2% used, resets at **04:10**; week 46% used, resets 26 December at 23:00. Last time, three waves with their host tests took 74 points of the 5-hour window and 10 of the week. This run is about the same size, so the week should end near 55-60%.

- **5-hour window above 75%:** start no wave; run host tests until the reset.
- **Week above 80%:** start no wave; finish tests, soak and `MORNING.md`.
- Write `get_usage` to `STATE.md` before every wave.

## 7. Before you go to bed

1. **Decide about pushing.** The start prompt allows pushing `overnight2/*` branches to your **public** repository, never `main` and never a tag. The release dry run leaves a test installer there as a workflow artifact, not as a release. If you say no, remove that sentence: Linux, macOS and the installer test then stay unproven, and only `port-engine`'s Windows half, `app-fixes`, `dock-tests`, `memory-fix` and `docs` are worth running.
2. Close your own OBS, games and recorders, and the NVIDIA overlay. The tests use a separate portable OBS.
3. Open a new **local** session here: **Sonnet 5.6**, effort **medium**, permission mode **Auto**, Remote Control **off**.
4. Turn on "Keep awake for this session". Leave auto-continue at limit resets on.
5. Paste the start prompt, and stay until wave 1 is running.

**Start:**

> Run the overnight plan in records/overnight/2026-12-22/PLAN.md. You are the orchestrator. I approve workflows with up to 3 parallel builders per wave as the plan describes, plus review and fix agents, and local commits on overnight2/* branches. I approve pushing overnight2/* branches to origin and starting the ci and release workflows on them. Never push main or a tag, never publish a release, and never touch my real OBS or its plugin folder. You may start and stop the portable OBS copies in hosts/. I am asleep: ask nothing, use the plan's defaults, record open decisions, and keep STATE.md current.

**Resume:**

> Resume the overnight plan in records/overnight/2026-12-22/PLAN.md as its orchestrator, with the approvals in its start prompt. Read STATE.md, then status/*.md and the last commits of the overnight2/* branches. Trust commits over notes. Continue at the first unfinished step.

## 8. Your part in the morning

1. Read `MORNING.md`. If T20 passed on the final build, merge `overnight2/main`.
2. Install the new package over your current one, and check that your scene collection opens as you left it.
3. Play a 20-minute set with the docks and fill in the [trial form](../../trial-template.md). This is the last thing M6 needs, apart from Narrator.
4. Look at the pictures of the look effects and say which are wrong.
5. Try the dock with Narrator for a few minutes (T36).
