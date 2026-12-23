export const meta = {
  name: 'milkdobs-overnight2-wave',
  description: 'One wave of MilkDOBS work packages: parallel builders in their own worktrees, one Opus review, targeted fixes',
  phases: [
    { title: 'Build', detail: 'one worker per package, each in its own git worktree' },
    { title: 'Review', detail: 'one read-only review of every finished branch', model: 'opus' },
    { title: 'Fix', detail: 'only packages with blocking findings' },
  ],
}

// Launch: Workflow({ scriptPath: '<this file>', args: { packages: ['port-engine', ...] } })
// The orchestrator chooses the packages (PLAN.md, "Waves") and creates the worktrees first.

const ROOT = 'D:/Dev/Hobby/MilkDOBS'
const RUN = ROOT + '/records/overnight/2026-12-22'

const PACKAGES = {
  // Wave 1
  'port-engine': {
    model: 'opus', effort: 'high', ci: true,
    read: 'docs/09 "GL contexts for each OS", "projectM", "Toolchain and CI"; docs/02 "GL context topology"; docs/10 M8 and M9; engine/CMakeLists.txt; vcpkg-overlays/projectm',
    own: 'engine/**, tools/mdo-probe/**, tools/mdo-bench/**, root CMakeLists.txt, .github/workflows/ci.yml',
    goal: 'milkdobs_engine builds only on Windows today. Put the platform parts (GlContext, GL loading, loading the projectM library) behind the existing headers with one file per OS: WGL as it is, EGL surfaceless on Linux, CGL on macOS. Readback only; InteropPublisher stays Windows-only and the others report it as unavailable. Add ubuntu-24.04 and macos-14 jobs to ci.yml that build core and engine and run ctest, with the patched projectM built from the overlay and cached. Commit and push the platform split first, then Linux, then macOS.',
    done: 'Windows behaviour is unchanged and its full ctest passes. On Linux, core and engine tests pass under Mesa llvmpipe. On macOS both compile and core tests pass; GL tests run if the runner offers a GL 3.2 core context, otherwise they report SKIPPED with the reason. No test is weakened to pass on another OS.',
  },
  'app-fixes': {
    model: 'sonnet', effort: 'high',
    read: 'docs/07 "Remote replies" and GetPresets; docs/09 "OBS sources as preset textures"; docs/08 for audio_skipped_frames; core/src/Playlist.cpp; obs/tests/host/m6-texture.txt; docs/01 row D43',
    own: 'core Playlist.*, obs/src/VisualizerSource.*, obs/src/WebsocketVendor.*, obs/src/TextureInput.*, obs/src/AudioTap.*, core RemoteJson.*, new files only in obs/tests/host/',
    goal: 'Four leftovers, one commit each. (1) Playlist::scanFolder returns paths through path::string(), which is not UTF-8 on Windows, while its callers read UTF-8: presets in folders with non-ASCII names may not load. (2) GetPresets leaves ratings, tags and prepare times empty: fill them from the library store without disk access on a request thread that OBS waits for. (3) traceCapacity in VisualizerSource.cpp is too small for a 2-hour run (it needs about 230,000 per deck): size it only when tracing for a test, so normal users do not pay the memory. (4) audio_skipped_frames climbs into the millions while a strip is held or blacked out: find out whether that is harmless counting for parked decks or lost audio, and fix whichever is wrong.',
    done: 'Each has a regression test. ASCII preset IDs, saved ratings and saved collections stay byte-identical. A host script with an asymmetric picture proves which way up the texture input is, and another loads a preset from a folder with a non-ASCII name; both name their exact pass rule.',
  },
  'dock-tests': {
    model: 'sonnet', effort: 'high',
    read: 'docs/11 "Dock"; docs/06 "Edge cases", "Keyboard", "Scale behaviour", "Accessibility"; obs/tests/host/README.md; m6-rack.txt, m6-dock.txt',
    own: 'existing files in obs/tests/host/**, obs/src/TestHook.*, the dock widget tests, obs/src/dock/** for defects these tests find',
    goal: 'T30, T31, T32, T33 and T35 have no recorded pass. Write a host script and a judge with a selftest for each: 12 sources and a collection switch (T30); Studio mode, nested scene, group and hidden source (T31); four strips with one not ready (T32); links and follow with a bar offset (T33); eight strips with thumbnails at 15 fps against the dock closed, plus one run with a cue preview kept open (T35). For T36 test what needs no person: every action reachable by keyboard, a sensible tab order, and an accessible name and state text on every control, checked through QAccessible.',
    done: 'Each test has one command, a duration and a pass rule in the README, quoting docs/11 unchanged. Defects found without OBS are fixed with a test. A projector opens a window on the desktop, so list that part of T31 as manual. Never use synthetic desktop input.',
  },
  // Wave 2
  'port-obs': {
    model: 'opus', effort: 'medium', ci: true,
    read: 'docs/09 "Toolchain and CI", "Packaging"; docs/10 M8 and M9; docs/11 T72; obs/CMakeLists.txt; status/port-engine.md',
    own: 'obs/CMakeLists.txt, obs/src/StatusImage.*, obs/src/TestHook.*, obs/src/dock/SourceDisplay.*, obs/src/dock/LibraryDock.Store.*, .github/workflows/ci.yml, new packaging/linux/**, new packaging/macos/**',
    goal: 'Build the OBS module with its docks on Linux and macOS in CI, readback only, against a pinned OBS SDK. Replace the Windows-only parts: StatusImage, native window handles in SourceDisplay, projectM library names and paths. Linux first: a tarball, then the Flatpak extension manifest. Then an unsigned macOS .plugin bundle. If Linux works, install OBS on the runner and load the module under Xvfb with llvmpipe as a smoke test.',
    done: 'CI produces a Linux tarball and a macOS bundle as artifacts, and the Windows module and its ctest are unchanged. Label macOS "untested on hardware" and Linux by exactly what ran. A real X11 or Wayland session and T72 stay pending unless they really ran.',
  },
  'release-ci': {
    model: 'sonnet', effort: 'medium', ci: true,
    read: 'docs/09 "Packaging"; docs/11 T70, T71; docs/01 row D35; .github/workflows/release.yml; tools/package/Get-InstallInventory.ps1; the log of the dry run named in the note',
    own: '.github/workflows/release.yml, tools/package/**, packaging/windows/**',
    goal: 'Make the release dry run pass, then prove the installer on the runner, which is a clean Windows machine. After packaging, on a pinned official (installed, not portable) OBS 33.0.3: inventory, silent install, inventory, start OBS and find the "[milkdobs]" module loaded line, close it, install again over the first copy, uninstall, inventory. Start runs with: gh workflow run release.yml --ref overnight2/release-ci',
    done: 'T70 and T71 are judged by script in the workflow and fail it when they should. A runner has no GPU, so "loads" is the claim, not "renders". Installing happens only on the runner, never on this PC. Actions and downloads are pinned by version and hash. Nothing is tagged or published.',
  },
  'memory-fix': {
    model: 'opus', effort: 'high',
    read: 'PLAN.md section 5 and the figures in the note; progress.md session 10 (T80); status/fix-soak.md of the previous run; docs/02 on who owns which object',
    own: 'engine/src/Deck.*, engine/src/FramePublisher.*, engine/src/ProjectM.*, obs/src/VisualizerSource.*, obs/src/Runtime.*, core caches',
    goal: 'The memory runs point at growth inside MilkDOBS. Name what is kept, with numbers, and fix that one cause. A headless loop over the deck code that loads presets and samples private memory is the quickest way to reproduce it. If the growth is inside projectM or the driver, prove that with a loop that does not use our code, and stop there.',
    done: 'A test that fails before the fix and passes after, or proof that the cause is not ours. No new work on the render path. Name the host run that would confirm it.',
  },
  // Wave 3
  'docs': {
    model: 'sonnet', effort: 'medium',
    read: 'README.md; docs/12-operations.md; docs/06; the gate table and the newest session in records/progress.md; the note',
    own: 'README.md, docs/12-operations.md, new docs/14-support-matrix.md',
    goal: 'README still describes a starter kit with no code: rewrite it as the front page of a working plugin, keeping the reading map, architecture sketch and release rule. Bring the user guide up to date: controller and library docks, links, follow, crossfader and fade mode, ratings, tags and favourites, texture input, experimental zero-copy. Add a support matrix from measured results only.',
    done: 'Every claim traces to a recorded result; the user\'s own reports are marked as reports, not measurements. Known issues list T21 zero-copy and T80. Plain English and short. No code changes.',
  },
}

const ids = args && Array.isArray(args.packages) ? args.packages : null
if (!ids || !ids.length) throw new Error('args.packages must be a non-empty array of package ids')
const unknown = ids.filter(id => !PACKAGES[id])
if (unknown.length) throw new Error('unknown packages: ' + unknown.join(', '))
if (ids.length > 3) throw new Error('at most 3 packages per wave (Pro plan)')
const note = args.note ? `\nNote from the orchestrator: ${args.note}` : ''

const WORK = {
  type: 'object',
  properties: {
    state: { type: 'string', enum: ['ready', 'partial', 'blocked'] },
    commit: { type: 'string' },
    tests: { type: 'string', description: 'exact command and result' },
    hostCommands: { type: 'array', items: { type: 'string' } },
    notDone: { type: 'array', items: { type: 'string' } },
  },
  required: ['state', 'commit', 'tests', 'hostCommands', 'notDone'],
}
const REVIEW = {
  type: 'object',
  properties: {
    packages: {
      type: 'array',
      items: {
        type: 'object',
        properties: {
          id: { type: 'string' },
          merge: { type: 'boolean' },
          blocking: { type: 'array', items: { type: 'string', description: 'file:line, defect, failure scenario' } },
          minor: { type: 'array', items: { type: 'string' } },
        },
        required: ['id', 'merge', 'blocking', 'minor'],
      },
    },
  },
  required: ['packages'],
}

const place = id => `Worktree: ${ROOT}/build-ws/${id}   Branch: overnight2/${id}   Status file: ${RUN}/status/${id}.md`

const buildPrompt = id => {
  const p = PACKAGES[id]
  return `You are the worker for MilkDOBS package "${id}".
${place(id)}
First read ${RUN}/WORKER-RULES.md, then your status file if it exists: an earlier worker may have done part of this, so continue from its "Next action" and the branch's last commit.
Goal: ${p.goal}
Done means: ${p.done}
Read only: ${p.read}
Files you own (change others only if you must, and list them in the status file): ${p.own}, plus CMake lines for your new files.
${p.ci ? `You may use CI: push only overnight2/${id}, following the CI rules in WORKER-RULES.md.` : 'You may not push or use CI.'}
Return state "ready" only if the build and ctest pass on your last commit.${note}`
}

phase('Build')
const built = await parallel(ids.map(id => () =>
  agent(buildPrompt(id), { label: `build:${id}`, phase: 'Build', schema: WORK, model: PACKAGES[id].model, effort: PACKAGES[id].effort })))
const work = ids.map((id, i) => ({ id, result: built[i] }))
const reviewable = work.filter(w => w.result && w.result.state !== 'blocked' && w.result.commit)
work.filter(w => !reviewable.includes(w)).forEach(w => log(`${w.id}: not reviewed (${w.result ? w.result.state : 'worker stopped; resume from its status file'})`))
if (!reviewable.length) return { work, review: null, fixes: [] }

// A barrier on purpose: one reviewer sees all branches, so it can also check that they fit together.
phase('Review')
const review = await agent(`Review these MilkDOBS branches against overnight2/main. Read-only: change nothing except your status file ${RUN}/status/review.md.
${reviewable.map(w => `- ${w.id}: ${place(w.id)}; worker says ${w.result.state}, tests: ${w.result.tests}; done means: ${PACKAGES[w.id].done}`).join('\n')}
Use "git diff overnight2/main...overnight2/<id>". Look for: a blocked or allocating render path, joins under OBS locks, GL or projectM state used on the wrong thread, races, use after free in callbacks, persisted names changed, tests weakened or skipped, claims the evidence does not support, and conflicts between the branches.
Blocking means a real defect with a concrete failure scenario, or a broken CLAUDE.md rule. Set merge=true only with no blocking finding. A partial branch may merge if what it contains is complete and tested.`,
  { label: 'review', phase: 'Review', schema: REVIEW, model: 'opus', effort: 'high' })
if (!review) return { work, review: null, fixes: [] }

const toFix = review.packages.filter(r => PACKAGES[r.id] && r.blocking.length)
phase('Fix')
const fixed = await parallel(toFix.map(r => () =>
  agent(`Fix the blocking review findings in MilkDOBS package "${r.id}".
${place(r.id)}
Read ${RUN}/WORKER-RULES.md and the status file first.
Findings:
${r.blocking.map(b => '- ' + b).join('\n')}
Fix each with a regression test, or show in the status file why it is not a defect. Change nothing else. ${PACKAGES[r.id].ci ? `You may push only overnight2/${r.id} to run CI.` : 'Do not push.'} Return state "ready" only if the build and ctest pass on your last commit.`,
    { label: `fix:${r.id}`, phase: 'Fix', schema: WORK, model: PACKAGES[r.id].model, effort: PACKAGES[r.id].effort })))
return { work, review, fixes: toFix.map((r, i) => ({ id: r.id, result: fixed[i] })) }
