# 04 · Smooth playback

[Start](../README.md) / [Architecture](02-architecture.md) / [Verification T20–T24](11-verification.md) / [Evidence P1–P8](13-evidence.md)

**Goal.** A viewer never sees a hitch caused by MilkDOBS: not on a preset change, a take, a cut, a resize or an audio-source change, and not while another MilkDOBS source is busy.

## Why MilkDAWp2 stutters (root cause, checked in source)

MilkDAWp2 loads a preset on its render thread, between two frames:
- `RenderEngine.cpp` calls `layer->instance->loadPresetData(text, soft)` inside the frame loop, around line 830.
- It measures that call as `lastPresetLoadMs` ("projectM parse + shader compile, on the render thread").

Inside projectM at the pinned commit, `projectm_load_preset_data` → `ProjectM::LoadPresetData` → `StartPresetTransition` runs all of these synchronously on the calling thread [P3–P5]:

1. `TextureManager::PurgeTextures()`, then the preset file is parsed and every wave and shape initialised.
2. `MilkdropShader::LoadCode` preprocesses the HLSL warp and composite shaders.
3. `Preset::Initialize`:
   - `LoadTexturesAndCompile` resolves every sampler, which **decodes texture files from disk** on a cache miss;
   - `TranspileHLSLShader` converts **HLSL to GLSL** in hlslparser, which is CPU-heavy;
   - `Shader::CompileProgram` calls `glCompileShader` and `glLinkProgram` and immediately queries `GL_COMPILE_STATUS`/`GL_LINK_STATUS`, which **forces the driver to finish compiling before it returns**;
   - blur and other shared programs are compiled on first use.
4. `CompileCodeAndRunInitExpressions` compiles per-frame and per-vertex code in projectm-eval and runs the init code.
5. `DrawInitialImage` copies the old preset's output.

That adds up to tens to hundreds of milliseconds on one thread that also owns the display deadline (16.7 ms at 60 fps). projectM has **no asynchronous path**: there is no program-binary cache, no use of `KHR_parallel_shader_compile`, and no separate "prepare" API [P2]. A soft cut hides none of this, because the stall happens before the blend starts. MilkDAWp2's mitigations (one load per frame, preferring cheap presets for hard cuts via `PresetCompileTimeCache`) make it rarer, but can't remove it.

**Evidence still to collect (M2).** The breakdown of time between transpile, driver compile, texture decode and eval compile on the reference machine. The design doesn't depend on which one dominates, but the optional extras below do.

## The design: compile where nobody is watching

### 1. Two decks per source

Each source owns **LIVE** and **CUE**. Each is a whole projectM instance on its **own thread and GL context**, so a compile on CUE can never take time from LIVE's thread ([02](02-architecture.md)). projectM keeps its shader cache, texture manager and preset state per instance, so instances on separate threads don't share mutable state.

**One shared object needs checking:** the `MilkdropStaticShaders` singleton (static source strings). M2 includes T23, a check that initialising it from two threads at once is safe, or else we initialise it once on the root context first.

### 2. The CUE pipeline

| Step | Thread | Budget |
|---|---|---|
| Choose the next preset (auto) or receive one (VJ cue) | Director, or the ControlBus | — |
| Read the file and parse it; a `.milk` is converted in memory, for its macros (0.5 ms on average, 4.5 ms at worst over the pack) | Director | — |
| Decode referenced textures into the Runtime texture cache (shared GL textures) | Loader | — |
| `projectm_load_preset_data(text, hardCut)` | CUE deck | Unbounded; LIVE is unaffected |
| Warm up: render 3 frames off-screen while fed live PCM | CUE deck | — |
| State becomes **READY** and the dock thumbnail turns green | CUE deck | — |

Textures go through the texture-load callback (ADR-0015 pattern): the callback answers from the cache, so the decode has already happened on the loader thread. If an image is missing from the cache, the CUE deck decodes it itself. That is acceptable because CUE isn't visible.

### 3. Takes happen only at boundaries, and only when READY

- A take is requested for a **boundary**: now, the next beat, the next bar, N bars, or the next drop.
- **The boundary is fixed when the take is armed,** and doesn't move after that. If CUE becomes READY before the boundary, the take fires on it.
- If CUE isn't READY when the boundary arrives, the take **slips to the next boundary of the same size**. It never stalls the picture.
- The dock shows "armed · waiting for ready". After 2 slips the dock warns "slow preset" and records it in `PresetCompileTimeCache`.
- **Auto mode avoids the slip altogether:**
  - the Director picks the next preset at least `estimatedPrepare + 2 × frameInterval` before the boundary it targets;
  - the estimate comes from `PresetCompileTimeCache`, defaulting to 500 ms when the preset hasn't been measured.

### 4. The take itself costs no compile

At video time V on the boundary:

1. CUE (already READY) calls `projectm_opengl_burn_texture` with LIVE's newest output texture, so the new preset's feedback continues from the same picture. This is optional per preset and on by default ("continuity").
2. Both decks render at full rate for the blend duration B. The OBS compositor draws `mix(LIVE, CUE, curve(t))`, where `t = (V − V0) / B`.
3. When t reaches 1 the roles swap. The old LIVE parks with its preset still loaded, so **"Back"** is an instant take.

A **cut** is the same thing with B = 0. Every cut is instant, because the compile happened earlier.

The transition curves (crossfade, additive bloom, luma wipe, zoom-through and RGB split) are weights computed by `core::evaluateBlend` and drawn by `milkdobs_compose.effect`. The look effects are in `milkdobs_look.effect`; with a neutral look the compositor is a single pass. Both are OBS effect files, written for D3D11, GL and Metal (run on D3D11 only so far). They are compiled once, when the module loads.

**The incoming deck starts rendering about 14 frames before its boundary**, so the snapshot, the burn and three fresh frames are done when the take starts. The compositor is told of the take ahead of time and starts it on the boundary's own frame.

### 5. OBS paces the frames

- OBS's graphics thread is the only clock.
- `video_tick` publishes `V = obs_get_video_frame_time()` and the frame interval [O11].
- Each deck renders **at most one frame per V** and stamps it with V. The rendering uses `projectm_set_frame_time(V in seconds)`, so motion speed depends on video time, not on when the thread happened to wake.
- A deck that falls behind skips to the newest V. It never catches up by rendering several frames in one tick.
- **A deck skips a tick only if the GPU really is behind.** At the in-flight limit it polls its fences first and gives up the tick only if they are still unsignalled (`FramePublisher::hasRoom`). Before, one late frame also cost the next V, so the delivery reserve was lost until the next take and every later late frame showed as a repeat (first T80 soak, 22 Dec 2026; fix not yet run in OBS).
- **`video_tick` takes each deck's newest frame from its mailbox *before* it wakes the decks**; `video_render` only uploads and draws it. On the readback path that frame is V−2, always.
  - Reading the mailbox in `video_render` is a race. A deck publishes about 1 ms after its tick, which is when `video_render` runs. A slightly late read showed a frame one tick early, and the next tick then had nothing new: a repeat (finding 5a, 21 Dec 2026).
  - For the same reason a deck never publishes the frame it has just submitted (`holdNewest`, finding 4g). Both halves are needed.
- **Windows 11 and a hidden OBS:** OBS paces its graphics thread with `Sleep()` after `timeBeginPeriod(1)`. Windows 11 ignores that request while nobody can see the process's windows (covered, minimised, display asleep). Ticks then come about 15.6 or 31 ms apart, and every source stutters (measured 21 Dec 2026: 511 of about 4,100 ticks late). This is not MilkDOBS's doing, and MilkDOBS does not change the host's policy. The test harness asks Windows to honour the request for its own OBS process.
- **A deck never waits for OBS, and OBS never waits for a deck.** If nothing new is ready, the previous frame is drawn again and `repeats` is incremented. That counter is the main smoothness metric.

### 6. Delivery without stalls

- **Readback:**
  - each frame goes into a PBO and is fenced, and the PBO is mapped one frame later only once its fence has signalled (`glClientWaitSync` with timeout 0);
  - the per-frame `glFinish` in MilkDAWp2 is removed;
  - a texture of fixed size is uploaded with `GS_DYNAMIC`, with no allocation per frame.
- **Zero-copy on Windows:**
  - the deck blits into private D3D11 textures registered once through `wglDXRegisterObjectNV`, and copies a finished frame into a shared texture that OBS made (`GS_SHARED_KM_TEX`) [O7, G2]; [09](09-render-build.md) Path W has the details;
  - the interop lock and unlock happen around each frame on the deck thread only;
  - OBS's side reads with the keyed mutex (`gs_texture_acquire_sync` with a 0 ms timeout, otherwise the previous frame is reused).
- **Resizing** builds the new targets on the deck thread *beside* the old ones. The switch happens at a frame boundary and the old ones are freed afterwards, so there is never an empty frame.

### 7. Keeping GPU time for LIVE

- The CUE deck renders only while warming up, while its cue preview is on screen (≤ 15 fps), or during a blend. The preview renders at LIVE's size, not smaller: another size would reset projectM's feedback right before the take. T35 has to say whether that is affordable.
- When the GPU is the bottleneck, **AdaptiveQuality per deck** lowers LIVE's resolution scale, never its frame rate. CUE's warm-up renders at LIVE's size, so the first frames after a take don't trigger a reallocation.
- **Shader compiles and other GPU contexts:** drivers can serialise some of the work across contexts in the same process.
  - **T22 measures this directly:** LIVE's frame times while CUE compiles 200 presets in a row.
  - If there's contention, the **compile governor** limits the process to one PREPARING deck at a time, queued by boundary deadline. That is still never on the visible thread.

### 8. Optional extras (only if T20/T22 show a need)

| Extra | What it saves | Cost |
|---|---|---|
| Program-binary cache (projectM patch `0002`, `glGetProgramBinary` keyed by the hash of the GLSL source and the driver string) | Driver compile time for repeated presets | Another patch to carry; invalidated when the driver updates |
| Pre-transpile cache (cache the HLSL→GLSL output to disk, keyed by preset hash) | Transpile CPU time | A projectM patch with a hook before `TranspileHLSLShader` |
| Speculative prepare (auto mode keeps the next two candidates READY) | Removes slips at short bar lengths | One extra deck per source and more GPU memory |
| `KHR_parallel_shader_compile` | Parallel compile inside the driver | Needs projectM to defer its status queries; low value once compiles are off-thread |

## Budgets (reference machine, 1080p60, readback path unless noted)

| Metric | Budget | Measured where |
|---|---|---|
| OBS-frame repeats caused by MilkDOBS while visible (after warm-up), excluding those near a frame that took 0.9 x the interval or more on the CPU or, measured, on the GPU (D28) | **0** per switch storm (T20). **Met in OBS with slack 1, the default (6e, D29); not met with slack 0.** M2 at 600 ms (a diagnostic pace): 32 in 500 switches. M2 at the spec's 2 s, one run each: 79 in 492 (72 with GPU timestamps off; 20 with opt-in delivery slack 1, D16). M3 in OBS at 2 s: 186 repeats in 501 takes, 132 not attributed to a CPU-heavy frame. After D24: 132 repeats, of which 62 are CPU-heavy, 42 GPU-heavy and **28 unexplained** (21 Dec 2026, a run disturbed by a disk search). Clean runs the same evening, one each: **16 unexplained** without slack, **6** with slack 1. By D28 the same two runs count **26** and **9**, because some repeats follow a skipped tick that is not proven GPU-heavy. With projectM `569b46e`: 5 and 9; after finding 6e **3** without slack and **0** with slack 1. | Source counter, plus OBS Stats "frames missed due to rendering lag" equal to the baseline |
| LIVE frame time p99 while CUE compiles | ≤ 0.75 × frame interval | Deck trace |
| `video_render` CPU time per source, p99 | ≤ 1.0 ms (readback upload at 1080p), ≤ 0.1 ms (zero-copy). **M3 measured 1.77 ms p99, 2.16 ms max (readback, one source, one run, 21 Dec 2026): not met**. After D24: 3.69 ms p99, 49.8 ms max in one run that overlapped a disk search; not explained yet | Trace around the callback |
| Take timing error | ±1 OBS frame from the boundary | Director and compositor trace |
| Visible-to-audio offset after calibration | Within ±1 frame of the setting | [08](08-audio-timing.md), T15 |
| Cue READY latency, p95 across the bundled pack | Record it; no budget (it informs auto lookahead) | Deck trace |

**These are engineering targets.** Revise them, with dated evidence, if the measurements contradict them. Never relabel a failure as a pass.
