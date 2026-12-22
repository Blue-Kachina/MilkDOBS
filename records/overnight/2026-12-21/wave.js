export const meta = {
  name: 'milkdobs-overnight-wave',
  description: 'One wave of MilkDOBS work packages: parallel builders in their own worktrees, one Opus review, targeted fixes',
  phases: [
    { title: 'Build', detail: 'one worker per package, each in its own git worktree' },
    { title: 'Review', detail: 'one read-only review of every finished branch', model: 'opus' },
    { title: 'Fix', detail: 'only packages with blocking findings' },
  ],
}

// Launch: Workflow({ scriptPath: '<this file>', args: { packages: ['m5-picture', ...] } })
// The orchestrator chooses the packages (PLAN.md, "Waves") and creates the worktrees first.

const ROOT = 'D:/Dev/Hobby/MilkDOBS'
const RUN = ROOT + '/records/overnight/2026-12-21'

const PACKAGES = {
  't20-fix': {
    model: 'opus', effort: 'high',
    read: 'docs/04 sections 4-7; docs/11 row T20; the newest session in records/progress.md',
    own: 'engine/**, tools/mdo-bench/**, core FrameMailbox',
    goal: 'T20 in OBS still counts repeats. Use the traces and logs already on disk (hosts/m3-runs, records/traces) to name the cause of the counted repeats, then make one evidence-based fix with a regression test.',
    done: 'Cause stated with numbers from existing logs; fix plus a unit or contention test; the exact host command that would confirm it. Do not change the T20 criterion. If the evidence does not identify a cause, add the missing trace and stop.',
  },
  'm5-picture': {
    model: 'opus', effort: 'medium',
    read: 'docs/06 "The master section"; docs/07 Snapshot; docs/01 rows D24, D25, D27; docs/11 T34, T37; progress.md "Review findings" (session 4) and session 7',
    own: 'obs/src/VisualizerSource.*, obs/src/Compositor.*, obs/src/Runtime.*, core ControlBus.*',
    goal: 'Session 7 already made the A/B crossfader change the picture (D27) and gave each source a snapshot: check both, do not rebuild them. Publish the master snapshot with the leader BPM, beat and bar, if the dock slice does not already have it. Move texture creation out of video_render (review finding 2). Cover the stored and level halves of T34 in core tests where missing.',
    done: 'Gain maths and snapshot tested in core (T34 levels at Fades 100% and 80%, neither side unchanged); nothing in video_render allocates; a host script for T34 is ready to run (obs/tests/host/m6-crossfade.txt exists: extend it or name it).',
  },
  'm5-remote': {
    model: 'sonnet', effort: 'high',
    read: 'docs/07 (websocket, OSC, Parity rule); docs/11 T40-T42; third_party/obs-websocket/PROVENANCE.md',
    own: 'new obs/src/WebsocketVendor.*, obs/src/OscServer.*, obs/src/Module.cpp, new core RemoteJson.*, new obs/tests/host/ws-client.py',
    goal: 'Add the obs-websocket vendor API (requests, replies, events) and optional OSC feedback. Keep JSON-to-Command mapping in the core so it is testable without OBS. Use the bus master counts that exist today; the leader beat in GetMaster arrives with m5-picture, so leave one clearly named place for it.',
    done: 'T41 cases unit-tested (invalid targets, unknown verbs, oversized payloads); a Python standard-library-only websocket client that can run T40 and T41 against the portable OBS; absent obs-websocket logs once.',
  },
  'host-tests': {
    model: 'sonnet', effort: 'medium',
    read: 'docs/11 (whole); obs/tests/host/run-portable.ps1; progress.md session 5 "Checks" and "Known gaps"',
    own: 'obs/tests/host/** except ws-client.py, obs/src/TestHook.*, tests/fixtures/collections/**, SettingsSchemaTests.cpp',
    goal: 'Write the missing host tests so the orchestrator can run them unattended. Session 7 already added T10, T11, T64 and T65 scripts: keep them and add only a summariser or README line they lack. Missing: T15 with a sync offset on the source, T21 with 3 sources, T25 colour and orientation, T50 with 3 sources, T51, T52 fixtures, T65 handles and VRAM, T80 soak with memory and handle sampling.',
    done: 'Each test has a script, a summariser with a selftest, and a line in obs/tests/host/README.md giving the exact command, expected duration and pass rule. T52 passes in ctest. Do not start OBS yourself.',
  },
  'm6-model': {
    model: 'sonnet', effort: 'high',
    read: 'docs/06 (whole); core RackModel.h (session 7 began it: extend it); docs/07 Verbs and Snapshot; docs/11 T30-T34, T37, T38, T53; PLAN.md "Defaults"',
    own: 'core RackModel.* (exists), new LibraryModel.*, KeyboardMap.*, MetadataImport.* and their tests; ControlBus.* only for the link and follow verbs',
    goal: 'The dock logic without any Qt or OBS: rows from snapshots, positions, selection, links, follow with a bar offset, view filter, scale modes, removed-row ghost, button-to-command table, library search/sort/tags, and the MilkDAWp2 ratings and tags import. This is portable logic, not dock UI.',
    done: 'T30-T33 logic, the keyboard map and T53 covered by unit tests; every button in docs/06 maps to a command; the import test proves the source store is opened read-only and unchanged.',
  },
  'm7-interop': {
    model: 'opus', effort: 'high',
    read: 'docs/09 "Path W"; docs/04 section 6; docs/02 "GL context topology"; docs/11 T21, T24, T25',
    own: 'new engine InteropPublisher.*, engine Deck.*, engine FramePublisher.*, obs/src/VisualizerSource.*, obs/src/Compositor.*',
    goal: 'Windows zero-copy delivery: keyed-mutex shared textures through WGL_NV_DX_interop2, with automatic fallback to readback on any failure and an InteropFallback status with its reason.',
    done: 'Fallback paths tested through forced failures (extension missing, LUID mismatch, registration error); a pixel comparison test against readback; no wait longer than 0 ms on the OBS graphics thread; readback stays selectable and stays the default until T21 passes.',
  },
  'm10-package': {
    model: 'sonnet', effort: 'medium',
    read: 'docs/09 Packaging and Licensing; docs/12; docs/11 T70, T71; MilkDAWp2 packaging/windows and THIRD_PARTY_NOTICES.md (read-only)',
    own: 'new packaging/**, new tools/package/**, THIRD_PARTY_NOTICES.md, docs/12-operations.md, .github/workflows/**',
    goal: 'Windows zip and Inno Setup installer built from a staging folder, dependency check (T71), install inventory script (T70), release dry-run workflow, notices, and the user guide brought in line with features that pass their tests.',
    done: 'The zip builds and its contents are listed; ISCC (in %LOCALAPPDATA%/Programs/Inno Setup 6) compiles the installer. Never run the installer or the uninstaller: T70 needs the user or a clean VM. dumpbin shows only allowed imports.',
  },
  'm6-rack': {
    model: 'sonnet', effort: 'high',
    read: 'docs/06 (whole); docs/05 "Module identity"; PLAN.md "Defaults"; core RackModel.h',
    own: 'obs/src/dock/** except SourceDisplay.* and LibraryDock.*, Qt parts of obs/CMakeLists.txt, data/locale',
    goal: 'Session 7 built a first slice in obs/src/dock/ControllerDock.* (master section, rows, More, dock show|shot|press|set test steps). Extend it into the full controller dock in Qt widgets: master section, rows, one open row at a time, keyboard map, scale modes. A thin view over RackModel that sends ControlBus commands and reads snapshots on a 30 Hz timer. Host thumbnails through obs/src/dock/SourceDisplay.h, which m6-display owns: QWidget* createSourceDisplay(QWidget* parent, const std::string& sourceUuid, int maxFps).',
    done: 'Builds with the Qt in hosts/template-stock/.deps; accessible names on every control, 28 px targets, palette roles only; a test hook that drives the dock through its own model (never synthetic input) and saves a QWidget::grab() image.',
  },
  'm6-library': {
    model: 'sonnet', effort: 'medium',
    read: 'docs/06 Library parts; core LibraryModel.h',
    own: 'new obs/src/dock/LibraryDock.*',
    goal: 'The library dock: search, tabs, tags, ratings, sort, last prepare time, cue to the selected rows, drag onto a row (MIME type application/x-milkdobs-preset with the preset ID).',
    done: 'Builds; the scan runs on the loader thread, never the UI thread; list stays responsive with the 9,795-preset pack in a timed test.',
  },
  'm6-display': {
    model: 'opus', effort: 'medium',
    read: 'docs/06 "Implementation notes" and the thumbnail rows; docs/09 "OBS sources as preset textures"; docs/05 enum_active_sources',
    own: 'new obs/src/dock/SourceDisplay.*, new obs/src/CuePreviewSource.*, new obs/src/TextureInput.*, obs/src/VisualizerSource.*, engine Deck.*',
    goal: 'The parts that touch OBS graphics: obs_display thumbnails with a frame-rate cap (createSourceDisplay in SourceDisplay.h), the hidden milkdobs_cue_preview source, and OBS sources as preset textures.',
    done: 'Displays are destroyed when hidden or scrolled away; at most one cue preview; texture input is asynchronous with one frame of latency, flips correctly and does nothing when no preset samples it. If the orchestrator\'s note says the dock gate is closed, build only TextureInput.',
  },
  'm8-linux': {
    model: 'sonnet', effort: 'medium',
    read: 'docs/09 GL contexts, Path L, Toolchain and CI; docs/10 M8',
    own: 'engine GlContext Linux files, engine/CMakeLists.txt, packaging/linux/**, .github/workflows/**',
    goal: 'EGL surfaceless share groups, dlopen loading, Linux build files and CI job, readback path only. Path L (dmabuf) only if everything else is done.',
    done: 'If Docker is running AND the user approved the image download: core and engine tests pass under llvmpipe. Otherwise hand it over as "written, never compiled".',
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

const place = id => `Worktree: ${ROOT}/build-ws/${id}   Branch: overnight/${id}   Status file: ${RUN}/status/${id}.md`

const buildPrompt = id => {
  const p = PACKAGES[id]
  return `You are the worker for MilkDOBS package "${id}".
${place(id)}
First read ${RUN}/WORKER-RULES.md, then your status file if it exists: an earlier worker may have done part of this, so continue from its "Next action" and the branch's last commit.
Goal: ${p.goal}
Done means: ${p.done}
Read only: ${p.read}
Files you own (change others only if you must, and list them in the status file): ${p.own}, plus CMake lines for your new files.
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
const review = await agent(`Review these MilkDOBS branches against overnight/main. Read-only: change nothing except your status file ${RUN}/status/review.md.
${reviewable.map(w => `- ${w.id}: ${place(w.id)}; worker says ${w.result.state}, tests: ${w.result.tests}; done means: ${PACKAGES[w.id].done}`).join('\n')}
Use "git diff overnight/main...overnight/<id>". Look for: a blocked or allocating render path, joins under OBS locks, GL or projectM state used on the wrong thread, races, use after free in callbacks, persisted names changed, tests weakened or skipped, claims the evidence does not support, and conflicts between the branches.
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
Fix each with a regression test, or show in the status file why it is not a defect. Change nothing else. Return state "ready" only if the build and ctest pass on your last commit.`,
    { label: `fix:${r.id}`, phase: 'Fix', schema: WORK, model: PACKAGES[r.id].model, effort: PACKAGES[r.id].effort })))
return { work, review, fixes: toFix.map((r, i) => ({ id: r.id, result: fixed[i] })) }
