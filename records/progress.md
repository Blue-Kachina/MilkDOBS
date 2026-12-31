# Implementation progress

[Start](../README.md) / [Milestones](../docs/10-delivery.md) / [Trial form](trial-template.md)

**Next action (23 Dec 2026):** the checks that need the user.
1. Install `build-night-release/package-33` over the current install (sessions 28, 29, 31 and 32: macros, filters, presets, quieter dock, DAW-style knobs, new header). Check that the scene collection opens as it was, that OBS no longer says "Legacy", and that the dock looks right.
2. Play the 20-minute VJ set and fill in the [trial form](trial-template.md); try the dock with Narrator (T36). This is what M6 still needs.
3. Judge the look effects on presets with detail.
4. Before a release: a full T20 (rendering code changed in session 28) and a release dry run, which runs T70 with the presets for the first time.
5. Decide D45 and D46 (both proposed) and the open questions in the [overnight 2 report](overnight/2026-12-22/MORNING.md).

**Still failing:** T80 (soak) and T21 (zero-copy). Smoother playback is postponed (D38).

| Gate | Status | Proof |
|---|---|---|
| Specification kit | WRITTEN | This folder. |
| M0 | **DONE** | Pins recorded, overlay copied, `mdo-probe` PASS, CTest set up, stock template loads in portable 33.0.3 and 33.1.0-beta1 (session 2), clean second builds resolve the same inputs, D10 decided (GPL-3.0-or-later), licence text added (session 4), D9a checked: there is no upstream 4.2 tag (session 4). The Windows CI job, the last leftover, has since run and passed (commits `ace1b96`, `43c8ca8`). |
| M1 | **DONE (portable part)** | T01–T05 pass: 232 of 232 in Debug and in a from-scratch Release build. See the session entry. |
| M2 | **ACCEPTED BY WAIVER (D30), not by its test** | At the spec's 2 s pace (session 4), deck mode has 79 non-heavy repeats in 492 switches (72 with GPU timestamps off). With opt-in delivery slack 1 it has **20**; one run, still not 0. Baseline shows the stall (400 non-heavy repeats, 245 of them during a load). T22 PASS, T23 PASS (session 3). The user waived the remaining storm on 21 Dec 2026, because the same test passes in OBS. |
| M3 | **EXIT CHECKS MET, with two shortened** | T20 in OBS passes with slack 1, now the default (session 6, finding 6e). T10, T11 (collection, restart) and T65 work in OBS (session 7); T60-T62 (session 4). Shortened: T64 ran 25 deletions and about 470 attaches under ASan instead of 1,000 deletions; the Stats figures come from OBS's counters in the log, not from screenshots. |
| M4 | **IMPLEMENTED, two checks open** | T12 (session 5), T14, T15 and T25 on Path R PASS (session 8). The source's sync offset is **not** applied to capture timestamps. Open: T20 with auto mode (10 unexplained in session 5, no later pass recorded) and looking at the effects by eye. |
| M5 | **IMPLEMENTED, exit checks run** | Websocket, OSC input and feedback, clock leader, hotkeys and master snapshot are in (session 8). T37, T38, T40, T41, T42, T50 (3 sources), T51 and T52 PASS. T21 on readback is informational: 0 counted repeats, but `video_render` p99 is 2.2-3.2 ms against a 1 ms budget. |
| M6 | **BUILT, NOT QUALIFIED** | Rack, links, follow, keyboard map, thumbnails and library dock are in (session 10); T34 levels and pixels match (session 8). The cue preview (session 14), favourites (session 15) and rating and tagging from the library (session 16) are wired. The MilkDAWp2 import and T53 were dropped by the user (D39). `ignore_master` is in (session 13). Session 25: T30-T32, T34 and T35 pass (T31's projector step by hand, not recorded). T33 passes, 12 of 12, since the downbeat fix (session 26, D47). Open: T36 has no Narrator pass, the docks have not been tried by hand on a trial form, and the 20-minute VJ session is not done. |
| M7 | **BUILT, EXIT NOT MET** | First public beta. Zero-copy with fallback (D33, off by default) and OBS-source textures are in (sessions 9-10). T24 PASS on NVIDIA. **T21 zero-copy FAIL:** `video_render` p99 222-1058 us against 100 us, 4 counted repeats. T35 passes and textures are the right way up (session 25); AMD and Intel untested. |
| M8 | **BUILDS, NOT QUALIFIED** | Readback only (D46, proposed). CI builds, tests and packages the module; in OBS 32.2.0 it loads and draws under a virtual display with software GL (session 25). Not run: T10-T25 in a real X11 or Wayland session, T72. Zero-copy (Path L) is not built. |
| M9 | **BUILDS, NEVER LOADED IN OBS** | CI builds, tests (495 pass, 1 skipped) and packages the module on arm64 (session 25). Readback only (D46, proposed). Untested on hardware; Path M is not built. |
| M10 | **STARTED, T80 FAILS** | Zip and installer build. T70 and T71's "module loaded" pass on a clean runner and the release dry run is green (session 25); the [support matrix](../docs/14-support-matrix.md) and the user guide exist. **T80 soak FAIL:** 97 repeats after minute 10, private memory +6.2 % against 2 % (session 25). Not run: T72, the rest of T71. The packaged folder has not been loaded by OBS on this machine. |

**"Implemented" is not "qualified".** Table updated 23 Dec 2026, from sessions 1 to 26. T20 passes in the portable OBS with slack 1 (503 takes, 0 counted repeats, session 25); T21 zero-copy and T80 do not. Apart from one run in the user's own OBS 33.1.0, reported as working and not measured (session 11), the plugin has run only in a portable OBS.

### Baseline · 20 December 2026

The kit was written from three sources:
- reading MilkDAWp2 (commit `9941b15` plus uncommitted UI work);
- reading the projectM source at the pinned overlay commit (the vcpkg buildtree);
- checking the OBS APIs against master headers and docs.

Nothing had been built or measured at that point. The open items are in the [register](../docs/13-evidence.md).

---

## Session 1 · 20 December 2026 · M0 (partly) and M1

**Intended outcome:** port the JUCE-free core, add the AudioRing timestamp index, the ControlBus, the settings schema and the Director's scheduling logic, and prove T01–T05. Do the parts of M0 that need no download.

### Pins (what was actually in use)

| Item | Value | How known |
|---|---|---|
| MilkDAWp2 reference | `9941b15ffc93bcaab75839d5eeeeb6eb13bdd71a` ("Prepping for v1.0.1", 9 Oct 2026). `core/`, `engine/`, `fixtures/`, `cmake/` and the config files were **clean** (the uncommitted work is in `app/`, `docs/`, `plugin/`). Nothing was written in that repo. | `git status` ran |
| Compiler | MSVC 19.38.33145 (toolset 14.38.33130), VS 2022 Build Tools | `cl` ran |
| CMake / Ninja | 4.0.3 / 1.13.2 | ran |
| Catch2 | v3.9.1; the pin `dfc2dff8…` is the annotated tag object, which peels to commit `644821ce28cb25d7992a4d0375b1d83214392592` (2025-08-09). The clean second build resolved the same commit. | `git rev-parse` ran in both build trees |
| projectM (source) | upstream `1e7ef7803b69024d1e0656705670adda2ffac817` plus `0001-set-preset-variable.patch` | copied overlay `vcpkg-overlays/projectm/` (hashes equal to the source) |
| projectM (binary used for the probe) | `C:\vcpkg\packages\projectm_x64-windows-dynamic\bin\projectM-4.dll`, SHA-256 `DD4DF3A5C38CCEDCEE478F5232EDF33E759B7AB332F598AAC6870960F0E3B565`, version 4.2.0, built 5 Oct 2026 | `mdo-probe` ran |
| vcpkg | 2026-07-27-98d7cb0c (the existing `C:\vcpkg`; not used to build anything yet) | ran |
| OBS SDK / buildspec / Qt | **not pinned** (obs-plugintemplate not fetched) | — |
| OBS on the machine | 33.1.0 installed in `C:\Program Files\obs-studio`. **Not touched.** | file version read |
| GPU | NVIDIA GeForce RTX 4070 Ti SUPER, driver 616.92, plus Intel UHD 770 | `nvidia-smi`, `mdo-probe` |
| OS | Windows 11 Home 10.0.26300 | environment |

### What was done

**Ported (T01):** the whole `milkdawp_core` library and its tests, except the three dropped modules below, from MilkDAWp2 `core/` into `core/`. Namespace `milkdawp` → `milkdobs`; SPDX headers carry `Ported from MilkDAWp2 <path>@9941b15`. Dropped as the porting map says: `HostTransport`, `LayerGate`, `DisplayLayout` and their tests. `ParameterModel`, `StateSchema`, `OscAddress` came across **unchanged** for now; adapting them is later work (the OSC prefix is still `/milkdawp/`).

**New code:**

| File | What |
|---|---|
| `core/src/AudioRing.cpp`, `.h` | Timestamp index: `writeStamped`, `frameAtTime`, `timeAtFrame`, counters. Additive only; every original test passes untouched. |
| `core/src/Boundary.cpp`, `.h` | `Quantize`, `ClockView`, `boundaryAtOrAfter`, `planCue`, `slipOnce`, `decideTake`. Pure functions over nanoseconds. |
| `core/src/ControlBus.cpp`, `.h` | Commands, targets, boundary tokens, ordered events, `StripSnapshot`. No OBS types. |
| `core/src/SettingsSchema.cpp`, `.h` | Key table, validation, v0→v1 migration, a strict JSON reader/writer for flat objects. |
| `tools/mdo-probe/main.cpp` | The M0 probe. |
| `core/tests/*` (4 new files) | 52 new tests. |
| `.github/workflows/ci.yml` | **Written, never run.** |

**Changed in the docs:** decision log D11, D12 and the D10 note ([01](../docs/01-product.md)); the look and state keys ([05](../docs/05-obs-source.md)); the measured symbol list ([09](../docs/09-render-build.md)).

### Commands run and results

| Command (all in `D:\Dev\Hobby\MilkDOBS`, through `vcvars64.bat`) | Result |
|---|---|
| `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug` then `cmake --build build` | OK, warnings-as-errors (`/W4 /WX /permissive-`) |
| `ctest --test-dir build` | **232 of 232 passed** (24.7 s; the 100,000-document fuzz dominates) |
| Fresh `cmake -S . -B build-clean -G Ninja -DCMAKE_BUILD_TYPE=Release`, build, `ctest` | **232 of 232 passed** (3.3 s). Catch2 resolved to the same commit. This is M0's "clean second build". |
| `milkdobs_core_tests.exe "[threads]"` × 30, in both configurations | 0 failures |
| `mdo-probe --projectm <DLL>`, the 5 Oct vcpkg package | `PASS`: see below |
| `mdo-probe --projectm <DLL>`, MilkDAWp2's `build-release-win` DLL (4 Oct) | `FAIL`, as it should: `projectm_set_preset_variable` is missing. That DLL predates the patch. This is T61's path, seen on a real file. |
| `mdo-probe --projectm D:\nope\projectM-4.dll` | `FAIL`, "could not be loaded" (T60's path) |
| `dumpbin /dependents` on the 5 Oct DLL | `KERNEL32`, `MSVCP140`, `VCRUNTIME140(_1)` and `api-ms-win-crt-*` only. |

### `mdo-probe` output (the patched DLL)

```text
projectm_loaded: yes            projectm_symbols: 26 of 26      projectm_version: 4.2.0
wgl_create_context_attribs: yes   WGL_NV_DX_interop2: yes   WGL_NV_DX_interop: yes
root_context: created   deck_context_a: created, shared   deck_context_b: created, shared
GL_RENDERER: NVIDIA GeForce RTX 4070 Ti SUPER/PCIe/SSE2   GL_VERSION: 3.3.0 NVIDIA 616.92
share_group_visible_on_deck_threads: 2 of 2
dxgi_adapter_0: NVIDIA GeForce RTX 4070 Ti SUPER | luid 00000000:000112fd | MATCHES GL_RENDERER
dxgi_adapter_1: Intel(R) UHD Graphics 770 | luid 00000000:00012a04
dxgi_adapter_2: Microsoft Basic Render Driver | software
result: PASS
```

What this proves, and what it does not: a GL 3.3 core share group of three contexts works on this machine, a texture made in the root is visible from two other threads, and interop2 is exposed. **It does not show that OBS uses the same adapter**; that comparison (the `gs_get_device_obj` LUID) can only be made inside OBS, at M3.

### Checks by test ID

| ID | State | Evidence |
|---|---|---|
| T01 | **Pass** with one deviation | 180 ported tests pass. One assertion changed: `VersionTests` expected `major == 1` (MilkDAWp2's own version); MilkDOBS is 0.1.0, so it expects 0. No behaviour was touched. |
| T02 | **Pass** | 11 tests: random packets of 1–4096 frames across 1,000 ring cycles (about 100,000 exact-mapping checks), gaps, backward resets, unstamped writes, eviction, a lapped index, and a writer/reader contention test. |
| T03 | **Pass** | 17 tests: every target type, argument validation, shared boundary tokens (link, `take_all`, leader clock), idempotent repeats, per-origin windows, event order, re-entrancy refused, snapshot tearing, and 4 concurrent producers × 2,500 commands. |
| T04 | **Pass** | 12 tests: defaults, v0→v1, newer versions, every rule, hostile typed values on every key, and **100,000 mutated JSON documents** (parsed >20,000, with issues >5,000, clean >1,000). No crash; every result reloads unchanged. |
| T05 | **Pass** (pure logic) | 6 tests with a fake clock (plus 6 boundary-maths tests): lead ≥ estimate + 2 frames for 4 quantizes × 6 estimates, too-slow presets skip boundaries, a slip is exactly one boundary, a tempo change re-plans. The threaded Director itself is not ported yet. |
| T13 | **Partly** | The boundary maths is tested (beat, bar, 2/4/8 bars, drop, no clock). "TAKE ALL across 4 strips resolves to one Vb" is covered at the bus level (T03). Not claimed as passed: the OBS side. |

### Failures found and what was done about them

1. **A real race in my ControlBus, found only in Release.** The dedupe window was shared across origins. Four busy producers evicted each other's sequence numbers, so a prompt retry was applied twice. It passed in Debug and failed in a from-scratch Release build. Fixed by remembering a window per origin (D12), with a regression test (a flood on one origin must not evict another's). The test has not been run against the old code; the failure scenario is reproduced by construction. 30 repeats of the threaded tests in both configurations then showed no failures.
2. **A wrong boundary quantize in my first ControlBus.** A follower's take used the leader's quantize, not its own. Caught by T03's leader test; fixed.
3. **`mdo-probe` required a non-export** (`projectm_texture_load_data` is a struct). The list was wrong, not the DLL. Fixed; recorded in [09](../docs/09-render-build.md).
4. **Mixed line endings** (84 ported files with one CR from my provenance line). Normalised to LF per `.editorconfig`; suite re-run.
5. Smaller: MSVC reads `\uXXXX` inside raw string literals, so a few test strings were rewritten; my own tests had two wrong expectations (the half-open frame edge, and a time from before a clock reset), corrected to match the documented definitions. No test was weakened to pass.

### Not run, or not possible yet (pending, not claimed)

- **obs-plugintemplate build and the portable OBS 33.0.3 and 33.1.0-beta1 loads** (M0 exit): not started. They need large downloads (OBS zips, the template's deps and Qt), which were left for a session that can afford them.
- **Windows CI job:** `.github/workflows/ci.yml` is written; no push, no run.
- **ASan, UBSan and TSan:** not attempted. The CMake options exist (`MILKDOBS_SANITIZE_*`) but were never turned on, and MSVC offers only ASan. The contention tests ran under the plain MSVC debug and release runtimes. T11/T64-style use-after-free checks and TSan need the Linux CI image.
- **Linux and macOS builds:** not tried.
- **Licence decision D10:** not asked. Files carry `AGPL-3.0-or-later` until the user chooses.
- **D9a** (an upstream projectM 4.2 tag?): no network check made.
- **Per-quantize "now" semantics, `Drop` prediction, `follow` offsets, Director auto modes and `PresetCompileTimeCache`:** not ported. `PresetCompileTimeCache` is only a number-in, number-out map and is trivial to bring across when the Director is.

### First issue for next time

Reproduce the portable gate: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build` (from a `vcvars64` shell). Then start the M0 host gate with the OBS downloads, or M2 if the user prefers to prove smoothness first (M2 needs only the patched DLL and the GL contexts `mdo-probe` already proved).

---

## Session 2 · 20 December 2026 · M0 host gates and the licence

**Intended outcome:** apply the licence decision, and finish M0 by loading the unmodified obs-plugintemplate module in portable OBS 33.0.3 and 33.1.0-beta1.

**Decision:** the user chose GPL-3.0-or-later (D10). 94 source headers changed from `AGPL-3.0-or-later`; none remain. The Release build was rebuilt and re-run afterwards: 232 of 232 tests still pass (Release, `build-clean`). The Debug tree was not rebuilt.

**Inputs reused from the sister repo** (`D:\Dev\Hobby\StreamBridge-Implementation-Kit`, with the user's permission; **read only**, nothing was written there, and nothing was installed into its host trees). The files are dated 19 Dec, not the 20th the user expected; they match what the sister repo's own notes describe:

| Input | SHA-256 | Check |
|---|---|---|
| `OBS-Studio-33.0.3-Windows-x64.zip` | `18a68c325adbda6f6082d5281021a8d1e35a6432842800618e8690b71925c107` | equals the digest in the sister repo's `docs/11-evidence.md` |
| `OBS-Studio-33.1.0-beta1-Windows-x64.zip` | `f06470ee69742eac4f88a5f47f11c2a285d8bc143da7169bd213cc311f5984ea` | equals the same record |
| `31.1.1.zip` (OBS sources) | `2c8427c10b55ac6d68008df2e9a3e82f4647aaad18f105e30d4713c2de678ccf` | equals `buildspec.json` |
| `windows-deps-2025-07-11-x64.zip` | `c8c642c1070dc31ce9a0f1e4cef5bb992f4bff4882255788b5da12129e85caa7` | equals `buildspec.json` |
| `windows-deps-qt6-2025-07-11-x64.zip` | `0e76bf0555dd5382838850b748d3dcfab44a1e1058441309ab54e1a65b156d0a` | equals `buildspec.json` |

These digests were compared with the sister repo's records and the template's buildspec, **not** with an upstream download made today. The host zips were extracted into my own `hosts/obs-33.0.3` and `hosts/obs-33.1.0-beta1` (git-ignored), each with `portable_mode.txt`. `obs64.exe` reports 33.0.3 and 33.1.0.

**Template:** the stock obs-plugintemplate files (name `plugintemplate-for-obs`, version 1.0.0) were copied from the sister repo's `out/m0/obs-template-stock` into `hosts/template-stock/`. They were not compared with an upstream commit. The only local addition is `CMakeUserPresets.json`, which overrides the Windows SDK (the preset wants 10.0.22621, which is not installed; 10.0.26100.0 is used). Pins: OBS sources 31.1.1, obs-deps 2025-07-11, Qt6 2025-07-11; toolset MSVC 19.38.33145 from VS 2022 Build Tools; generator "Visual Studio 17 2022".

| Command | Result |
|---|---|
| `cmake --preset windows-x64-local` (after removing a failed first cache) | OK, 55 s |
| `cmake --build --preset windows-x64-local` | OK, `plugintemplate-for-obs.dll` (12,288 bytes) |
| Second configure into a fresh directory, then build | same three dependencies resolved ("done"); **the DLLs are not byte-identical** (`B9C3247B…` vs `7E76742E…`; no deterministic-build flag was set) |
| `obs64.exe --portable --disable-shutdown-check --disable-missing-files-check`, 25 s, from a script (no keystrokes or mouse input), 33.0.3 | log: `[plugintemplate-for-obs] plugin loaded successfully (version 1.0.0)`, `Portable mode: true`, `OBS 33.0.3`, `Adapter 0: NVIDIA GeForce RTX 4070 Ti SUPER` |
| same, 33.1.0-beta1 | same line; also D3D11 loaded (feature level b000), OBS-VST3 filter and ASIO plugin loaded |

Logs are kept in `records/m0-host-33.0.3.log` and `records/m0-host-33.1.0-beta1.log` (git-ignored). OBS's own adapter is the same GPU that `mdo-probe` found for GL, by name. **The LUID has not been compared.**

Side effects and caveats:
- A first-run portable tree had no `config/obs-studio`, so OBS printed crash-sentinel and scene-file errors and **its window did not respond to a close request; both instances were killed**. They were my own portable processes. No OBS process was left running, and the installed 33.1.0 was neither started nor changed.
- "Failed to load 'en-US' text for module" appears for the template and for two stock modules; it is a locale-path message, not a load failure.
- Only the stock template was loaded. No MilkDOBS code has run in OBS.

**Exit check for M0:** pins recorded, template loads in both hosts, probe output saved (session 1), clean second build resolves the same inputs: met. Leftovers are listed in the table above.
---

## Session 3 · 20 December 2026 · M2: engine and mdo-bench (implemented, not qualified)

**Intended outcome:** `milkdobs_engine`, `tools/mdo-bench`, the 500-switch storm in both modes, T22, T23.

**Added:** `core/FrameMailbox.h` (wait-free triple buffer, 4 tests incl. a 300,000-frame contention test, 20 repeats clean; ctest now 236 of 236 in Release); `engine/` (GlApi, GlContext with share group, ProjectM loader and instance, FrameTarget and FramePublisher with a PBO ring and fences, Deck thread); `tools/mdo-bench` (+ `explain-repeats.ps1`, `run-m2.ps1`). Not done: the loader-thread texture cache (CUE decodes textures itself through projectM's search path, which docs/04 allows); resize-beside-old; the Debug tree was not rebuilt.

**Environment:** RTX 4070 Ti SUPER, driver 32.0.16.1692, i7-14700K, Windows 11 26300, MSVC 19.38 Release. projectM 4.2.0 (vcpkg package DLL, the patched one). Pack: Cream of the Crop, 9,795 presets, seed 1. 1920x1080 at 60, WAV `four_on_the_floor`. **NVIDIA Overlay was running. The user confirmed afterwards (20 Dec) that the overlay is enabled and Instant Replay is off**, so the known stutter cause is excluded; the overlay itself was not ruled out as a factor.

**Commands run:** `run-m2.ps1` (baseline 500 switches 600 ms apart, deck 500, T22 with 200 compiles), then T23 separately. Traces: `records/traces/m2-2026-12-20/` (git-ignored).

| Measure | Baseline (load on render thread) | Deck mode (LIVE+CUE) |
|---|---|---|
| Repeats in 18,034 ticks | **2,169** (1,592 during a load; longest run 31 ticks = 517 ms) | **87** (0 during a load; longest run 14) |
| of which explained by a preset costing >= 0.9 frame to render | 48 | 30 |
| unexplained | 529 | **57** |
| Preset load (projectM call) p50 / p99 | 68 / 198 ms | 53 / 92 ms |
| CUE ready (load + warm-up + GPU done) p50 / p99 | n/a | 64 / 148 ms |
| Take until 3 fresh frames published p50 / p99 / max | n/a | 48 / 257 / 376 ms (ideal 50) |
| Frame age at display | p50 2 ticks | p50 2, p99 3 ticks |

**T20-bench: NOT MET.** The contrast is real (96% fewer repeats, none during loads), but the criterion is 0. Per the M2 exit rule I stopped to measure. T22 and T23 do not depend on it.

**T22: PASS** (heavy preset, 21.4 ms median alone on the scratch deck): LIVE frame p99 10.7 ms while CUE compiled 197 presets in 11.8 s, budget 12.5 ms; 0 repeats while compiling. Caveat: the "alone" phase ran worse (p99 22 ms, 85 repeats), so the preset was GPU-bound by itself and the phases are not like for like; the compile governor was not needed on this evidence, but I would re-run T22 with a lighter LIVE preset.

**T23: PASS** with `mdw-border.milk`: 8 threads x 1,000 iterations, 8,000 creations and loads started together, 0 hash mismatches and 0 errors (reference hash reproducible x3, 331 s). `mdw-wave` and `mdw-feedback` are not reproducible even single-threaded, so they cannot be used for hashes. The pre-initialise fallback was not needed.

**Findings (measured, with causes still open):**
1. **READY must mean the GPU ran the warm-up.** NVIDIA compiles lazily on a worker; the first visible frames were held up by hundreds of ms. Fixed: PREPARING now waits on the last warm-up fence (p50 6.6 ms, p99 75 ms on CUE).
2. **A bounded fence wait on the deck thread caused jitter** (frame GPU time is about 4 ms; a 4 ms cap made the age flip between 1 and 2 ticks and produced repeats). Default is now no wait: constant 2-tick age. `glClientWaitSync` with a timeout also slept its whole timeout.
3. **Open:** some takes stall 250-376 ms: the incoming deck's fences stay unsignalled while the outgoing deck still renders; the same preset alone is fine. Cause not found. The harness now switches only after the new deck has published fresh frames, as the compositor would.
3a. **Diagnostic (20 Dec, `--park-early`, 150 switches, seed 7, 3 runs):** stopping the outgoing deck at the very start of the take did not remove the slow takes. Take-ready max was 219 ms (normal), 144 ms (park early), 106 ms (normal again); p99 111, 143, 87 ms. So the "outgoing deck's GPU backlog" idea is **not supported**. Unexplained repeats in the two normal runs differed (5 vs 21) on the same seed, so the tail is partly run-to-run noise. Next: per-frame GPU timestamps.
3b. **Cause of the slow takes found (20 Dec, overlay off, GPU timestamps added).** Heavy presets need 27-30 ms of GPU per frame, more than the 16.7 ms tick, and the deck kept submitting at 60 Hz, so unfinished GPU work piled up (about 10 ms more per tick) and the other deck's frames queued behind it. Park-early did not help because the backlog was already queued. The overlay being off changed nothing (take-ready max 231 and 186 ms in two runs). **Fix:** a deck now skips a tick instead of queuing a third unfinished frame (`maxFramesInFlight = 2`). Seed 7, 150 switches, twice: take-ready max 217-230 -> 111 and 108 ms; longest repeat run 14 -> 2 ticks; frame age max 16-41 -> 5-6 ticks. Full 500-switch run (seed 1, `deck-limit/`): take-ready p99 86 ms, max 147 ms, longest run 2, age max 6.
3c. **Regression to explain:** that same 500-switch run had **307 repeats, 275 of them unexplained single-tick repeats** (the earlier no-limit run had 87 and 57). Most sit within ~0-400 ms of a CUE load or take, mostly on the visible deck's unpublished frames, which points to GPU time-slicing when both decks render. The limit only throttled 45 ticks, so it may not be the cause; the per-frame GPU timestamp queries and the extra poll before each render were added in the same step and are other suspects. **An A/B (limit on/off, same seed) was started but stopped by the user to free the machine; one run finished** (limit on, seed 1, 150 switches: 66 repeats, 32 unexplained, take-ready max 153 ms) **and is not a comparison.** Do not treat the 307 figure as final or the limit as proven.

3d. **Quiet-machine A/B (20 Dec 2026, user off the machine, overlay off, seed 1, 150 switches @ 600 ms, order on/off/on/off, traces in `records/traces/ab-limit-*`):**

| run | repeats | explained by slow render | unexplained | longest run | take-ready max | frame age max |
|---|---|---|---|---|---|---|
| limit on A | 57 | 34 | 23 | 1 | 123 ms | 5 |
| limit off A | 29 | 23 | 6 | 1 | 226 ms | 5 |
| limit on B | 56 | 38 | 18 | 2 | 179 ms | 5 |
| limit off B | 64 | 34 | 29 | 7 | 369 ms | 11 |

Reading: the limit does not reduce the repeat **count** (on 57/56, off 29/64; the spread between identical runs is as large as the difference). What it does is bound the **tail**: with it, the longest run is at most 2 ticks, take-ready max at most 179 ms and frame age max 5; without it one run reached a 7-tick run, 369 ms and age 11. 0 repeats while the LIVE deck was loading in all four. The earlier 307-repeat figure is **not reproduced** (about 0.4 repeats per switch here); it was probably a noisy run, but that is not proven. Most repeats (about 60-80%) are frames whose own render took 0.9 x the tick or more, i.e. heavy presets on this GPU, which delivery cannot fix. **T20-bench (0 repeats in deck mode) is still not met**, so M2 stays not qualified. Open: decide whether T20 should count only repeats that are not caused by a preset too heavy for the tick (needs the user's call, because it changes the pass criterion), and trace the 6-29 unexplained ones. The GPU timestamps were not tested separately.

3e. **Cause found and fixed (20 Dec 2026): a race between publish and read.** The deck published its newest frame at the *start* of each iteration, which is the instant the harness (and OBS) read the mailbox. When the deck won the race the reader got a frame one tick fresher (age 1) and the next tick had nothing new, so a repeat alternated with age 1. Fix in `engine/src/Deck.cpp`: no poll at the start of an iteration; frames are published at the end of `renderFrame`; a throttled tick still polls, otherwise in-flight frames never retire (the first attempt without that poll deadlocked: 3,000+ throttled ticks, repeat runs of 190+. A build that failed silently made one batch of runs stale; those traces were deleted).
   Result, four interleaved 150-switch runs (`records/traces/ab4-*`): unexplained repeats **1-6** per run (was 18-29); limit on: 31/39 repeats, take-ready max 153/160 ms; limit off: 38/25 repeats, take-ready max 370/384 ms. The limit stays: it bounds the tail and does not hurt the count.
   **Full storm** (`records/traces/m2-2026-12-20/deck-final`, 500 switches, 1080p60, seed 1, limit on, machine untouched): 18,037 ticks, **65 repeats** (was 307 and 87), 0 while the LIVE deck was loading, longest run 2, take-ready p99 97 ms and max 125 ms, frame age p99 3 and max 8, `cue_not_ready` slips 0. 33 repeats are frames whose own render took >= 15 ms; **32 are unexplained**, and 28 of those fall within 0.5 s of a CUE load (shader compile on the other context costing the visible deck a frame), 4 do not.
   **Decision by the user (20 Dec 2026): T20 does not count repeats caused by a preset too heavy for the tick;** it reports them separately. Under that rule T20-bench is still **not met** (32 left), so M2 stays IMPLEMENTED, NOT QUALIFIED. Options: a 2-deep delivery FIFO (+16.7 ms latency, would absorb a single late frame), or documenting the residual. Not decided.
4. **Open:** 57 repeats not explained by slow renders or loads.
5. **Presets that cost nearly a whole frame** (e.g. 15-21 ms at 1080p) repeat however switching is done; AdaptiveQuality (M4) is the answer, not decks.
6. Warm-up frames run ahead of video time, so animation crawls for about 3 ticks after a take (cosmetic, to fix).

**Not qualified.** Implemented and measured only; the M2 exit needs finding 3 and 4 resolved or explained and the 500-switch storm re-run.

---

## Session 4 · 20–21 December 2026 (overnight) · M2 storms at 2 s, delivery slack, M3 first slice, M4 core

**Intended outcome:** the user asked for an unattended overnight run with decisions made on their behalf. Several workers ran in parallel, each in its own folders and build directory, with one coordinator. The work:
- run the M2 storms at the spec's 2 s pace, with the GPU timestamps isolated;
- try a delivery-slack mitigation;
- build the first M3 OBS slice and run T20 in OBS;
- build the portable half of M4;
- clear the M0 leftovers.

**Scheduling note:** the M2 exit says to stop before M3 while deck mode still repeats. The user's overnight instruction was to get as much done as possible, so M3 and the M4 core were built anyway. The dock UI was **not** started (CLAUDE.md). Treat M3 as a measuring rig until M2 and M3 pass.

**Pins in use:** the same as session 3 unless noted.
- MSVC 19.38, Ninja, `/W4 /WX`.
- projectM 4.2.0 + patch 0001 (the vcpkg package DLL).
- Portable OBS **33.0.3** at `hosts/obs-33.0.3-m3` (new, git-ignored). The module builds against the M0 SDK tree `hosts/template-stock/.deps` (**31.1.1 headers**), so the SDK and the runtime differ.
- RTX 4070 Ti SUPER, driver 616.92, 1080p60.
- **NVIDIA Overlay and `nvsphelper64` were running** during every timing run. They were not changed (the user's setup). Instant Replay is off per the user (session 3).
- Build trees: `build-clean` (Release), `build` (Debug), `build-c` (Release, M4 core), `build-obs` (Release, `MILKDOBS_BUILD_OBS=ON`).

### Changed files (by stream)

| Stream | Files |
|---|---|
| A: GPU-timestamp switch, multi-source bench, overnight script | `engine/include/milkdobs/engine/{Deck,FramePublisher}.h`, `engine/src/{Deck,FramePublisher}.cpp`, `engine/CMakeLists.txt`, `engine/tests/{CMakeLists.txt,FramePublisherTests.cpp}` (new), `tools/mdo-bench/{Common.h,Common.cpp,main.cpp,Storm.cpp}`, `tools/mdo-bench/run-overnight.ps1` (new) |
| A2: delivery slack | `core/include/milkdobs/core/FrameMailbox.h`, `core/tests/FrameMailboxTests.cpp`, the engine `FramePublisher`/`Deck` files and tests above, `tools/mdo-bench/*` and `run-overnight.ps1` (adds the `deck-2s-slack1` run) |
| B: M3 OBS adapter and T20-in-OBS harness | root `CMakeLists.txt` (additive: `option(MILKDOBS_BUILD_OBS OFF)` + `add_subdirectory(obs)`); `obs/CMakeLists.txt`; `obs/src/{Module.cpp, Runtime.*, VisualizerSource.*, AudioTap.*, ObsSettings.*, StatusImage.*, TestHook.*, logic/AdapterLogic.*}`; `obs/tests/AdapterLogicTests.cpp`; `obs/tests/host/{run-portable.ps1, list-windows.ps1, summarize-t20.py, m3-smoke.txt, quit-only.txt, baseline-quit.txt, fault-status.txt, m3-lifecycle.txt, t20-storm.txt, t20-storm-hidden.txt, t20-baseline-none.txt, t20-smoke.txt}`; `obs/data/effects/milkdobs_compose.effect`; `obs/data/locale/en-US.ini` |
| C: M4 portable core | `core/include/milkdobs/core/{StripDirector,PresetCompileTimeCache,TransitionCurves,HotkeyMap,MusicVariables}.h`, `core/src/{StripDirector,TransitionCurves,HotkeyMap,MusicVariables}.cpp`, `core/CMakeLists.txt`, `core/tests/CMakeLists.txt`, `core/tests/{StripDirector,TransitionCurves,HotkeyMap,MusicVariables,PresetCompileTimeCache}Tests.cpp`, `docs/05-obs-source.md` (hotkey pair names) |
| D: M0 leftovers | `LICENSES/GPL-3.0-or-later.txt` (new) |
| Coordinator (this entry) | `records/progress.md`, `docs/01-product.md` (D9, D10 notes; D14–D21), `docs/04-smooth-playback.md` (budget row), `docs/08-audio-timing.md` (capture timestamps), `docs/11-verification.md` (T20 notes), `docs/13-evidence.md` (D9a answered) |

### Commands RUN and results

| Command | Result |
|---|---|
| `cmake --build` (through `vcvars64`) in `build-clean`, `build`, `build-c` and `build-obs`, rebuilt by a final verification pass | All built, with no warnings or errors. Binary timestamps were checked against the sources. |
| `ctest -j4` in each tree | `build-clean` **321/321**; `build` (Debug) **321/321**; `build-c` **321/321**; `build-obs` **332/332** (321 + 11 adapter tests). |
| `ctest -L engine --repeat until-fail:20`; `milkdobs_core_tests "[slack]"` ×20; `"[contention]"` (Director) ×30 | All clean. |
| Mutation check: removed one `if (timestamps_)` guard and rebuilt | The "timestamps off" engine test **failed**, as it should. The file was then restored. |
| `pwsh -File tools\mdo-bench\run-overnight.ps1 -Name night2` (quiet machine: idle check passed, GPU 5.0 %, CPU 3.8 %) | All 4 runs ok, `failed_runs=0`. Traces: `records/traces/m2-overnight-night2/`. |
| `pwsh -File run-overnight.ps1 -Only deck-2s-slack1 -Name mitigated` (idle check passed, GPU 4.1 %, CPU 4.6 %; 1,004 s) | ok. Traces: `records/traces/m2-overnight-mitigated/deck-2s-slack1`. |
| `obs/tests/host/run-portable.ps1` with `m3-smoke.txt`, `quit-only.txt`, `baseline-quit.txt -NoVisualizer`, `fault-status.txt` (T60/T61/T62 via `-ExtraEnv`), `m3-lifecycle.txt` | All ended with a clean exit (code 0) after the fixes listed under Failures. Logs: `hosts/m3-runs/`. |
| `run-portable.ps1 ... t20-storm.txt` ×3, `t20-storm-hidden.txt -HideVisualizer`, `t20-baseline-none.txt -NoVisualizer`, all with `MILKDOBS_TEST_SEED=20261221`; then `python -I summarize-t20.py` | Figures below. Logs: `hosts/m3-runs/t20/` (the main run is `obs-20261221-015429.log`). |
| `milkdobs_obs_tests.exe` | 11 cases, 880 assertions, pass. |
| `dumpbin /dependents milkdobs.dll` | No projectM import. projectM is loaded at run time. |
| GitHub tags and releases of projectM (D9a); the gnu.org GPL-3.0 text download | No 4.2 tag exists (latest release v4.1.8). The licence text's hash matches the published GPL-3.0 text. |

**Planned, NOT run:**
- T10 and T11 in OBS.
- OBS Stats-window screenshots.
- Hotkeys triggered through obs-websocket.
- The T65 handle/GDI/VRAM measurement.
- A repeat of any storm (every figure below is **one run**).
- The slack-0 control on the same night as slack 1.
- `--delivery-slack 2`.
- T21 in OBS.
- T12, T14, T15 and T25 on the host.

### Finding 4a · M2 storms at the spec's 2 s pace (quiet machine, seed 1, 500 requested, 492 succeeded: the same 8 presets fail every run)

**Pace is now the spec's.** Every session 3 storm switched every **600 ms**. T20 says **2 s** ([11](../docs/11-verification.md)). The 600 ms runs packed about 3.3 times more loads into the same time. Their numbers are diagnostics and are not comparable with T20. The 2 s runs cover about 3.3 times as many ticks per switch (60,038 ticks in the slack-1 run). From now on, T20 figures come only from 2 s runs (D14).

| Run | Repeats total | heavy (CPU render ≥ 0.9 × interval) | **non-heavy** | of which within 500 ms of a load | during LIVE load | longest run | take-ready p99 / max | frame age p99 | LIVE frame p99 |
|---|---|---|---|---|---|---|---|---|---|
| deck-2s | 121 | 42 | **79** | 62 | 0 | 3 | 112.5 / 138 ms | 2 | 11.17 ms |
| deck-2s-nots (GPU timestamps off) | 118 | 46 | **72** | 51 | 0 | 3 | 131.4 / 141 ms | 2 | 10.76 ms |
| multi3-2s (3 sources, aligned switches, 892 switches) | 527 | 286 | **241** (78 / 74 / 89 per source) | 122 (any source's load) | 0 | 2 | 107.6 / 152.2 ms | 3 | 16.04 ms |
| baseline-2s (load on the render thread, 147 switches) | 432 | 32 | 400 | — | **245** | 5 | n/a | 4 | 12.67 ms |

**Reading:**
- **T20-bench is NOT MET.** The criterion is 0 non-heavy repeats.
- The 2 s storm has **more** non-heavy repeats (79) than session 3's 600 ms storm (32). It also covers about 3.3 times as many ticks, so per tick it is about the same or a little lower. The 600 ms pace was harsher in load density, but that did not make it the stricter test of the repeat count.
- **GPU timestamps off made no measurable difference** (72 vs 79 is within the noise of one run each). They stay on by default (D15).
- Most non-heavy repeats cluster near a deck load (62 of 79).
- Baseline proves the test is sensitive. Deck mode has about 5 times fewer repeats per switch than baseline.
- **multi3:**
  - 34 ticks had repeats on 2 or more sources at once.
  - The LIVE frame p99 (16.04 ms) is above the 0.75 × interval budget (12.5 ms). That budget belongs to T22, single source, so this is informational.
  - A smoke run (not on a quiet machine) showed preset-load p50 of about 129 ms with three simultaneous loads, against about 53 ms for one. That figure is **unverified**.

### Finding 4b · Delivery slack (opt-in, default 0): implemented, one run

**What it is:** a `FrameMailbox(slackFrames)` property, 0..2 (D16). Slack 0 is the unchanged wait-free triple buffer. Slack 1 or 2 is an in-order single-producer/single-consumer queue built on one compare-exchanged 64-bit state word:
- the reader keeps `slack` newer frames in reserve;
- beyond slack+1 queued frames it skips the oldest, so latency is bounded;
- the writer drops the oldest frame when the queue is full and never waits.

**Tests:** 8 core tests plus 2 GL tests were added, including a 200k-frame contention test and a lock-step reproducer on two threads.

**A bug found by a smoke trace and fixed:** re-checking the fences after each 8 MB copy made publishes alternate 2,0,2,0 (the same family as finding 3e). All fences are now snapshotted before any copy.

**Storm** (`deck-2s-slack1`, quiet machine, seed 1, 492 switches, 60,038 ticks):

| repeats total | heavy | **non-heavy** | non-heavy within 500 ms of a load | longest run | take-ready p99 / max | frame age p50 / p99 | LIVE frame p99 |
|---|---|---|---|---|---|---|---|
| 56 | 36 | **20** | 10 | 3 | 124.0 / 133.3 ms | 3 / 3 | 10.86 ms |

**Reading:**
- **T20-bench is still NOT MET** (20 is not 0).
- Non-heavy repeats fell from 72-79 to 20, and total repeats from 118-121 to 56. The drop is much larger than the spread between the two night2 runs, **but it is one run**.
- Frame age rises by exactly 1 tick (+16.7 ms), as designed.

**What the 20 residual repeats correlate with:**
- All 56 repeats happened after the take cycle's one reserve frame was already spent.
- Every one of the 20 non-heavy repeats follows a video time that the visible deck **never rendered**: a tick that was throttled by the in-flight limit or skipped (335 throttled ticks in the run). That is frame loss at the deck, not late delivery.
- 5 of the 20 follow frames with a GPU span of 17-18 ms. The heavy classifier looks only at CPU `render_ms`, so it counts them as non-heavy (a criterion question for the user).
- 10 of the 20 are one burst (ticks 40823-40838). The visible deck published nothing for about 20 ticks, about 80 ticks after a take. This is a **GPU stall of unknown cause**.

The reserve refills only at a take or on a double publish. Rendering missed video times to refill it would break 04 §5 (no catch-up), so that was not done.

### Finding 4c · M3 first OBS slice (portable OBS 33.0.3, Path R readback): implemented, T20 in OBS NOT MET

**What works** (functional runs; the machine was **not** quiet for the smoke runs):
- the module loads and unloads;
- source `milkdobs_visualizer` v1 (so `milkdobs_visualizer_v1`) is registered;
- projectM loads at run time from `obs-plugins/64bit/milkdobs/projectM-4.dll`;
- 9,795 presets are scanned;
- the first LIVE frame arrives about 0.7 s after the source is created;
- takes and Back go through ControlBus commands;
- the status card covers NoProjectM, GLUnavailable, AudioSourceMissing and PresetFailed;
- the process exits cleanly through the plugin's own test hook (no input injection, no `obs64` left running).

Smoke run: 23 takes, `cue_failed` 0, 3 repeats in 2,686 ticks, `video_render` p50 0.68 ms, p99 1.73 ms. A screenshot shows a rendered frame.

**Fault and lifecycle checks** (one functional run each; not qualified):

| Check | Result |
|---|---|
| T60 (a missing DLL) | Status `NoProjectM` ("error 126"), the card is drawn, commands are ignored, clean exit. |
| T61 (the stock MilkDAWp2 projectM) | Status `NoProjectM` naming `projectm_set_preset_variable`; the card was checked in a screenshot. |
| T62 (`MILKDOBS_TEST_FAIL_GL=1`) | Status `GLUnavailable`, retried at 1 s and 5 s (the 30 s retry was not reached in the run). |
| T65 lifecycle part | 200 sources created and released at random points during start-up (0-1,500 ms), then quit during a blend: clean exit. Process threads were 81 before and 71 after. **No handle, GDI object or VRAM measurement was made.** |

**T20 in OBS** (1080p60, NVENC H.264 recording at 6,000 kbps; seed 20261221; 5 warm-up takes, then a window of 1,009 s / 60,540 frames holding 501 takes, 250 blends and 251 cuts, 2 s apart; 503 cues because 2 presets failed; delivery slack 0, the adapter's only setting). CPU was idle before the runs. The overlay was running.

| Run | OBS missed frames (rendering lag) | OBS skipped frames (encoding lag) | Source repeats |
|---|---|---|---|
| Source visible (main) | 0 of 60,540 | 0 of 60,540 | **186** |
| Source hidden, same storm | 0 of 60,540 | 0 of 60,540 | 0 (the decks are parked) |
| No source | 20 of 60,181 | 20 of 60,181 | — |

**Reading:**
- The OBS Stats clause holds in this run.
- **The repeats clause fails:** 186 repeats in 501 takes. 54 have a deck frame of 0.9 × interval or more in the 3 ticks before them. That is a **heuristic**, not the exact T20 rule.
- **132 are not attributed** to a heavy frame:
  - 9 while CUE compiles;
  - **75 during a blend**;
  - 48 with LIVE alone.
- They follow 100 of the 501 takes, with at most 26 after one take.
- Compile contention is therefore not the main cause. The blend, with two decks rendering and two textures uploaded, is the leading suspect.
- This is far worse than `mdo-bench` at the same pace (79 non-heavy, slack 0).

**Other figures from the OBS run:**
- Deck frame time, both roles mixed: A p50 1.49 ms, p99 7.58 ms, max 28.7 ms; B p50 1.46 ms, p99 7.77 ms, max 27.5 ms. Per-role frame times are not recorded yet, so this is not the strict "LIVE deck" figure.
- `video_render` p99 is 1.77 ms, max 2.16 ms, **above the 1.0 ms readback budget** in 04.
- `takes_without_3_fresh` = 0.
- **M3 exit: NOT MET.** T10 and T11 were not run, and T20 fails.

### Finding 4d · M4 portable core: implemented, not qualified

The new code:
- `StripDirector`: cue, arm, boundary token, a slip of exactly one step, auto modes Timed, Beat, Hybrid and Energy, panic, hold and blackout. It consumes ControlBus `AppliedCommand`s, and no new verbs were needed.
- `TransitionCurves`: 5 curves, each exact at both ends.
- `HotkeyMap`: the names and their translation into ControlBus commands.
- `MusicVariables`: computed from video time. Both decks get identical values for the same frame time.
- `PresetCompileTimeCache`: ported, and moved to core.

All tests pass in Release and Debug. The `[contention]` test passed ×30.

Portable T14 analogue (128 BPM, 8 bars, 10 simulated minutes): timing error 0 frames on every take, every boundary on a downbeat. Two Director bugs were found and fixed with tests:
- a timed auto take fired before its target time;
- the cue request was up to one frame late, which pushed every auto take a whole bar late.

**Host half not started:** the decks are not driven by the Director, the compositor effect has only a crossfade, and the hotkeys are not registered from `HotkeyMap`. T12, T14, T15 and T25 not run.

### Finding 4e · Facts that replace assumptions

1. **OBS audio capture callbacks get the packet's raw timestamp, before libobs applies the source's timing adjustment** (read in 31.1.1 `obs-source.c`).
   - Fed straight into the AudioRing, audio was "late" on 3,988 frames per smoke run, and a 160 s run hit the 10 s clamp.
   - `AudioTap` now re-bases any stamp that is more than 2 s from `os_gettime_ns` and keeps that offset, mirroring `timing_adjust`. After the fix: `audio_late` 29-31 per run, lag p50 0.47 ms, p99 34 ms.
   - [08](../docs/08-audio-timing.md) is updated (D19).
2. **Portable OBS 31+ first-run config.** The Auto-Configuration Wizard (modal) opens unless `user.ini` has `FirstRun=true` and `global.ini` has `LastVersion`. The wizard swallowed close requests. This is the cause of session 2's "window did not respond to a close request".
3. **OBS's log filter collapses similar repeated lines.** It hid 150 of 181 repeat lines in two T20 runs. Trials need `--unfiltered_log` ([11](../docs/11-verification.md)).
4. **A relative recording path in a portable profile** raises a modal "bad output path" box that blocks quit. `run-portable.ps1` now makes paths absolute.
5. **`run-overnight.ps1` needs PowerShell 7 (`pwsh`).** Windows PowerShell 5 has no `Get-FileHash` there. The first attempt (`night1`) stopped at the environment step; no benchmark ran, and an empty `m2-overnight-night1` folder is left.
6. **D9a:** upstream has no 4.2 tag (the latest release is v4.1.8). The vcpkg 4.2.0 build stays a pre-release pinned to master `1e7ef78`.
7. "Number of memory leaks: 1" at OBS shutdown also appears with no MilkDOBS source, so it is not ours.

### Finding 4f · Most "unexplained" repeats are GPU-heavy presets (21 Dec 2026, offline analysis, no new benchmark run)

- **Cause of the gap:** both the bench and the OBS source decide "heavy" from `render_ms`, the CPU wall time of one deck iteration. A preset that costs the GPU 15-30 ms per frame has a small CPU time, so the deck throttles (`maxFramesInFlight = 2`) and the visible source repeats, and none of that was counted as heavy.
- **Check on the bench trace `m2-overnight-night2/deck-2s`** (121 repeats; the visible deck's frames in the 6 ticks before each repeat, from `frames-deck-*.csv`): 42 follow a CPU-heavy frame, **45 more follow a frame with `gpu_ms` >= 0.9 x interval**, 4 follow throttled ticks, **30 remain unexplained** (was 79). Some of the 30 are runs of repeats two ticks apart with `published=0` and no GPU time, i.e. a deck that is rendering but not yet publishing right after a take. That is a different mechanism and is still open.
- **OBS run (4c):** the 54 "heavy" and 132 "other" split used CPU time only, so its 132 is an upper bound. I added `gpuheavy=0|1` to each repeat line in `obs/src/VisualizerSource.cpp` (GPU span >= 0.9 x interval, or a skipped tick, within 3 ticks before the repeat) and a matching line in `obs/tests/host/summarize-t20.py`. `build-obs` rebuilt and staged into the portable OBS (RAN).
- **Re-run in OBS (RAN, 21 Dec 07:18, same seed 20261221, same script, user off the machine; the NVIDIA Overlay processes were running):** log `hosts/m3-runs/t20b/obs-20261221-071852.log`, console `hosts/m3-runs/t20b-console.txt`, exit 0, no `obs64` left. OBS Stats: missed 0 of 60,541, skipped 0 of 60,540. Repeats: **187 in 501 takes** (the first run had 186, so the count reproduces). 44 follow a CPU-heavy frame; of the other 143, **38 follow a GPU-heavy frame or skipped tick and 105 remain unexplained** (by phase, heavy/other: CUE compiling 6/17, blend 14/57, LIVE alone 24/69). 107 of 501 takes have a repeat after them, worst 20 after one take.
- **Reading:** the GPU classification explains 45 of 79 in the bench but only 38 of 143 in OBS. So GPU-heavy presets are part of the story, **not the main cause in OBS**, and I was wrong to present it as the main one. The 105 are OBS-specific or not yet understood. Some come as short runs 50 ms apart (every third tick) just after a cut. Not yet tested: per-role (LIVE/CUE) frame traces around each repeat, whether the compositor-side texture upload or the audio path stalls the source (`audio_late` p99 about 41 ms in 4c), and whether OBS's own graphics thread hitches independently of the decks.
- **Decision for the user:** whether "took 0.9 x the interval or more to render" in T20 includes GPU time. The text of 04 and finding 3b both treat a 27-30 ms GPU frame as too heavy for the tick, so I read it that way, but the criterion changed once already (D13) and I have not edited docs/11 for this.

### Finding 4g · The remaining OBS repeats are a publish phase slip (21 Dec 2026, traced run + fix)

**Traced run** (RAN 07:58, same seed, user off the machine; `hosts/m3-runs/t20c/obs-20261221-075817.log`, per-repeat `rdetail`/`rframe` lines, added in `obs/src/VisualizerSource.cpp`): OBS Stats 0 missed / 0 skipped of 60,540. 168 repeats; 49 CPU-heavy, 42 GPU-heavy, **77 unexplained**. For those 77:
- **OBS is not hitching:** tick gap max 24.7 ms, 0 gaps over 1.5 intervals (every tick on time), median gap 16.67 ms.
- **The deck is healthy:** state Rendering, stale frame age 2 ticks (68 of 77; the normal age), CPU render about 1.5 ms (p90 3.7), GPU 3 ms (p90 6.5 ms), no throttling or skipped ticks in the 8 frames before.
- **The pattern in the frame dump:** normally each deck iteration publishes the frame submitted in the previous iteration (`s2p` about 16.7 ms). Before these repeats, one iteration ran long (render about 2.7-3.4 ms against 1-1.5), its `poll` found its OWN frame already signalled, and published it at once (`s2p` about 2 ms). The next iteration then had nothing new to publish (`pub=0`), so the next OBS tick showed the same frame again. The pipeline slips from age 2 to age 1 and back; the slip costs one repeat. This is the same family as the start-of-iteration race of finding 3e, from the other side.
- **Why the bench saw it less than OBS:** the bench consumer is a bare thread, with less per-iteration CPU jitter than OBS's compositing and encoding on the same GPU. That reasoning is not proven.

**Fix (implemented, unit-tested, NOT yet measured):** `FramePublisher::poll(waitNs, holdNewest)`: with `holdNewest` the frame submitted by this iteration cannot be published until a later poll; the deck's render iteration passes it, the parked and throttled polls do not (they have no new submit). Every frame is then published one iteration after its own, whatever the iteration length: deterministic age 2, no added latency in steady state (it was already 2). New test "FramePublisher with holdNewest never publishes the frame just submitted". ctest: build-clean Release 322/322, build-obs 333/333. Staged into the portable OBS. The 40 repeats in 168 that the GPU test now explains are unaffected.

### Failures and how they were handled

| Failure | Handling |
|---|---|
| Quit did nothing | Caused by the wizard (fact 2). Fixed in `run-portable.ps1`. |
| Smoke run hung | Caused by the relative-path modal box (fact 4). Fixed. |
| Repeat lines collapsed in two T20 logs | Fixed with `--unfiltered_log`. The two logs are kept, renamed. |
| `night1` aborted under PowerShell 5 | Re-run as `night2` under `pwsh`. The script was not changed. |
| The idle check refused falsely because `mspdbsrv` and `vctip` linger after builds | Removed them from the busy-process list. |
| Build errors C2663 and C4457 | Fixed. |
| A missing PDB in the staging step | Fixed. |
| Several mistakes in newly written tests (handshake counter, cue indexing, hold duration) | Fixed in the tests, never in the code under test. |
| Two real Director bugs | Fixed in code, with tests. |

No test was skipped, no validation was disabled and no fixture was edited. The engine GL tests report Catch2 SKIPPED only where there is no GL 3.3 context. This machine has one, so they ran.

### Review findings (read-only review; no rule violation found; borderline items, all open)

1. **`VisualizerSource.cpp` ~268-288:** each source create compiles `milkdobs_compose.effect` inside `obs_enter_graphics`, which stalls OBS's graphics thread. T65 churn repeats this compile. Move it to module level.
2. **`video_render` creates textures** on first use and on a resize, and the status texture lazily. This is never per frame, but 05 says `video_render` does not allocate. Create them when decks are built or resized.
3. **`Deck.cpp` ~156-167:** the LIVE thread takes `commandMutex_` every iteration. Nobody contends it today. Use an atomic "has commands" flag.
4. **Hotkey names are written directly in `VisualizerSource.cpp`** instead of coming from `core::HotkeyMap`. Also, 05's key `preset_current` is `preset_current_info` in the code.
5. **Engine GL windows are created on threads that never pump messages.** A broadcast `SendMessage` from another app could hang there (raised by stream B).

### Status at the end of the session

- **M2: IMPLEMENTED, NOT QUALIFIED.** T20-bench is not met at 2 s: 79 or 72 non-heavy repeats, 20 with slack 1. T22 and T23 PASS (session 3).
- **M3: IMPLEMENTED (first slice), NOT QUALIFIED.** T20 in OBS is not met (186 repeats). T10 and T11 not run. T60-T62 and the T65 lifecycle part are functional only.
- **M4: portable core IMPLEMENTED and unit-tested; host half NOT STARTED.**

### First issue for next time

Explain the 132 non-heavy repeats in OBS, 75 of them during blends (see "Next action"). Reproduce with the `run-portable.ps1 ... t20-storm.txt` command given there.

---

## Design note · 21 December 2026 · Controller dock and its commands (design only, no code)

- **Decided by the user:** the side rack, mockup B, is the controller dock (D23; it replaces D22 from earlier the same day). The label is HOLD. Every command the mockup shows must be in the spec.
- **Changed files:** docs 01 (D22, D23), 05 (shuffle hotkey), 06 (layout, strip contents, master section, scale), 07 (verbs, targets, toggle rule, snapshots, hotkeys, websocket, OSC), 10 (M5 and M6 tasks), 11 (T37, T38), 12 (one line). Mockups: https://claude.ai/artifact/9AjiBGDXLhK6C4LckkxPdG (private to the user).
- **Found by reading the code, not by a test:** `StripDirector` flips `hold` and `blackout` on its own when it gets `toggle`. "Hold all" on a mixed set would therefore swap the strips instead of holding them all. The rule is now in 07; the code still has the old behaviour. Write T38's failing test first.
- **Not started:** the dock itself. The new commands were added in session 5.
- **Open:** whether to keep "Ignore master" (proposed); where the controls listed under "Still to be placed" in 06 go.
- **Decided later the same day:** the crossfader multiplies each strip's Fade and never writes it (D27; docs 01, 06, 07, 11, 12). Docs only: the picture does not use it yet, and nothing was built or run.

---

## Session 5 · 21 December 2026 (afternoon, unattended) · M4 host half, two causes of stutter, M5 commands and OSC

**Intended outcome:** find the cause of the remaining OBS repeats, put the Director into the OBS source, run T10-T15 as far as possible, then implement the commands the controller design added (D23).

**Pins:** unchanged (MilkDAWp2 `9941b15`, portable OBS 33.0.3, SDK 31.1.1, projectM 4.2.0 from the pinned overlay, MSVC 19.38). Nothing was written in MilkDAWp2; its `fixtures/` were copied here unchanged.

### Finding 5a · The remaining OBS repeats were a read/publish race

- **Session 4's `holdNewest` fix made things worse when measured** (storm `t20d`): 264 repeats, 152 unexplained, against 168 and 77 before it. Finding 4g described one half of the problem only.
- **Cause:** a deck publishes about 1 ms after each tick. `video_render` read the mailbox 0-1 ms after the same tick. A late read got a frame one tick early, and the next tick repeated it.
- **Fix (D24):** read both mailboxes in `video_tick`, before the decks are woken. The bench consumer does the same.

| Storm, 501 takes at 2 s, seed 20261221 | Repeats | CPU-heavy | GPU-heavy | Unexplained |
|---|---|---|---|---|
| `t20c` (before `holdNewest`) | 168 | 49 | 42 | 77 |
| `t20d` (`holdNewest`) | 264 | 55 | 57 | 152 |
| `t20e` (D24) | 132 | 62 | 42 | **28** |
| `t20h-slack0` (D24, clean control) | 93 | 47 | 30 | **16** |
| `t20g-slack1` (D24 + delivery slack 1, clean) | 80 | 47 | 27 | **6** |
| `t20f-auto` (D24, timed auto mode, 498 blends, clean) | 62 | 2 | 50 | **10** |

- **T20 is still not met (it wants 0), with or without slack.** The three clean runs had 0 lagged and 0 skipped OBS frames. `t20e` also had 6 lagged and 6 skipped OBS frames of 60,540; `t20d` had 1 and 1.
- **A disk search of mine overlapped the first 103 s of `t20e`.** That window has 54 of the 62 CPU-heavy repeats and 3 of the unexplained ones; the other 25 came after it.
- **Slack 1 against its control** (same build, seed and settings, run back to back, one run each): unexplained repeats 16 → 6. All 8 of the control's repeats whose frame came one tick late (pattern published, missed, missed, published) are gone. The other pattern, a deck that stopped publishing just before the tick, stayed (6 → 5). CPU- and GPU-heavy repeats hardly changed (47 and 47; 30 and 27). So slack absorbs late delivery only, and costs up to one frame of latency.
- **One run each is not statistics.** The slack-0 runs alone range from 16 to 28. The user came back to the computer at about 18:35, during the last 4 minutes of the control. `t20f-auto` makes blends only, so it is not comparable take for take.
- **`video_render` p99 is not settled:** 3.69 ms (`t20e`), 3.63 ms (`t20h`), 1.74 ms (`t20g`), 1.80 ms (`t20d`). The counter covers only the last 4,096 ticks (68 s) of a run, so these figures say little about the whole storm.

### Finding 5b · Windows 11 slows down a hidden OBS

OBS paces its graphics thread with `Sleep()` after `timeBeginPeriod(1)`. Windows 11 ignores that request for a process whose windows nobody can see. In a 4,100-tick smoke run 511 ticks were more than 1.5 intervals apart, with 205 repeats; with the request honoured, none were late and there were 3 repeats. `run-portable.ps1` now sets the policy for its own OBS process only (`-DefaultTimerPolicy` turns that off). **This also reaches real users whose OBS is minimised.** The plugin does not touch the host's policy.

### Finding 5c · The "beat clock dropout" was an error in the T15 script (closed)

- **First reading (wrong):** 17 of 96 beats had no flash, so the beat clock drops out.
- **Offline check:** the same click track through the same `StripAnalysis` keeps its beat without a break: 75 s from the `.wav`, 68 s from the `.mkv`'s audio (packets of 10, 21 and 85 ms) and 44 s from the audio OBS recorded. It finds 88 onsets in 55 s, exactly what the live run logged.
- **Cause:** the flashes are on screen in the recording. projectM tints the flash with a slowly drifting colour, so its mean brightness moved between about 103 and 129 of 255, and `summarize-t15.py` used a fixed threshold of 110.
- **Fix:** the threshold is now half of the recording's own brightest level, beats without a flash are listed, and `summarize-t15.py selftest` covers it. A 60 s unit test checks that a steady click never loses its beat, at three packet sizes. No product code changed.
- **Noticed, not investigated:** the decks logged 596 late audio pulls in 55 s with the `.mkv` source (p50 15.7 ms), against 76 in T14's 10 minutes with a `.wav`. It does not touch the beat clock, but presets may hear such a source up to two frames late.

### What was built

- **M4, host half:** `StripAnalysis` (beat clock on OBS video time), the Director stepping once per video frame, quantized takes, auto modes, burn continuity, transition curves and look effects as `.effect` files, all source hotkeys from `HotkeyMap`, music variables on both decks. Effects compile once, at module load (session 4, review items 1, 3 and 4).
- **M5, commands (D23, D25):** `shuffle`, `master_reach`, `crossfade`, `group`, `tempo_scale`, the `Master` target, one decision per toggle. 65 global and per-strip OBS hotkeys, saved with the scene collection, as are strip positions, reach, crossfader, groups and leader (T50 below).
- **M5, clock leader (D26):** a strip or tap tempo leads; `follow_leader` works in takes and auto mode.
- **M5, OSC in:** `core/OscInput` and a listener on 127.0.0.1, off unless `plugin_config/milkdobs/controller.json` has `{"osc_enabled": true, "osc_port": 9010}`. At most 500 messages a second reach the bus.
- **Fix:** an audio input found by its saved name was attached again every second. Now it is attached once (T11).
- `PlannerConfig::unknownEstimateMs` is now 500 ms, as 04 says (it was 250). Changed after the last host run: unit-tested only, not staged.
- Test hooks: `MILKDOBS_TEST_SLACK`, `-KeepCollection`, `cmdat`, `audio`, `hotkey`, `set`; no key presses, OBS's own hotkey callback is called.

### Checks

| Check | Result |
|---|---|
| `ctest` build-obs | 365/365; clean tree 350/350 |
| T12 (7 fixtures, exact MilkDAWp2 figures) | PASS |
| T10 in OBS | Works: each source followed its own input; changes within 1 s; `mix:1` and None. The mute flag and spectrum peak were **not** tested. |
| T11 in OBS | Rename, delete (AudioSourceMissing) and re-create work. Scene-collection switch, restart and ASan **not** tested. |
| T14 in OBS (10 min, 128 BPM, 8 bars) | **PASS:** 38 of 38 takes at 0 frames, 0 slips; 3 repeats in 36,111 ticks |
| T15 in OBS (45 s, against a reference flash in the same recording) | **Timing met:** 96 of 96 flashes, 0 to +1 frame off at `visual_offset_ms` 0. At -33 ms they come 2 frames earlier (-1 to -2), so the setting works and has the right sign. One run. The source's sync offset was **not** tested. |
| T20 with auto mode in OBS | Not met: 10 unexplained repeats (finding 5a). All 508 takes at 0 frames of error. |
| T50 in OBS (2 sources, not the 3 it asks for) | LIVE presets, reach, crossfader, groups, leader and strip positions came back. The saved positions were swapped by hand first, to prove they are read. Mode, look and fade were not compared; saved hotkey bindings not tested. |
| T37 | PASS on the bus. In OBS the reach was set but both sources were on Program, so the difference was not visible. |
| T38 | PASS on the bus and in OBS through real hotkeys (hold 1 → 2 → 0) |
| T40 | OSC, hotkeys and bus give the same events (unit test). Websocket missing. |
| T42 in OBS | 2,000 junk packets, then 100,000 messages in 10 s: no crash, 0 repeats on both sources, still answers afterwards |
| Leader and tap in OBS | Two sources fired on one shared boundary; the follower then followed the tapped tempo; 0 frames of error |

Logs are in `hosts/m3-runs/` (`t20d`, `t20e`, `t20f-auto`, `t20g-slack1`, `t20h-slack0`, `t50`, `t14`, `t15`, `m4-smoke`, `m5-master`, `m5-leader`, `m5-osc`, `t10-two-sources`, `t11-audio-source`).

**Commands:** `run-portable.ps1 … -Script <name>.txt` with the settings given at the top of each script; `summarize-t20.py`, `summarize-t14.py`, `summarize-t15.py`; `ctest --test-dir build-obs -j 8` with `MILKDOBS_TEST_PROJECTM_DLL` set, otherwise the picture-continuity test reports SKIPPED.

### Failures and how they were handled

| Failure | Handling |
|---|---|
| `holdNewest` alone made T20 worse | Found the other half of the race (5a) |
| Smoke runs stuttered | Not MilkDOBS: finding 5b |
| T15 seemed to show the beat clock dropping out | The script's brightness threshold was wrong (5c). Re-measured on the same recording. |
| The clean tree reported the picture-continuity test as failed | It was skipped (no `MILKDOBS_TEST_PROJECTM_DLL`). `LABELS "engine;gpu"` split at the semicolon and lost Catch2's skip code. Labels now come from the test tags. The test passes in both trees with the variable set. |
| Tap clock design projected the phase back to the first tap, so beat 1 would have drifted | Anchored inside the averaging window before the first run; a 40-tap test covers it |

### Known gaps

- **Host tests are on hold:** the user is at the computer and wants nothing that takes focus until they say so. Builds and `ctest` open no visible window.
- T25 (colour) and T21 (3 sources) not run. T20 not met, so **M2, M3 and M4 are not qualified** and the dock has not been started (CLAUDE.md).
- No websocket: `obs-websocket-api.h` is not on this machine, and downloading it needs the user's yes.
- Crossfader and groups are stored but change no picture. The rule was decided after this session (D27); the code is still to do.
- OBS reports 1 memory leak at exit in every run, also in 2 runs with no MilkDOBS source, and it does not grow over 200 create/destroy cycles. Whether OBS itself or our module leaks is open: compare with an OBS without the module (`hosts/obs-33.0.3`).
- Look effects (mirror, kaleidoscope, trails, glow) ran without errors but were not checked by eye on a suitable preset.

---

## Session 6 · 21 December 2026 (evening, user present) · Delivery slack setting, T20's GPU rule, projectM moved

**Intended outcome:** carry out the user's decisions of the same evening. OBS was on hold at first; the user lifted that later the same evening.

**Pins:** projectM moved from `1e7ef78` to `569b46e` (+ patch 0001; DLL SHA-256 `28a83552...e27265`, in `hosts/projectm/569b46e/`). The rest is unchanged (MilkDAWp2 `9941b15`, portable OBS 33.0.3, SDK 31.1.1, MSVC 14.38.33130 / 19.38).

**What changed**
- **Delivery slack (D16):** `delivery_slack_frames` 0-2, default 0; settings version 2; a list in the properties dialog; decks are rebuilt when it changes. It replaces the `MILKDOBS_TEST_SLACK` hook: use `-Settings @{ delivery_slack_frames = 1 }` with `run-portable.ps1`. `save` now writes `settings_version`; until now it was never saved, because OBS drops defaults.
- **T20's GPU rule (D28):** in the source, `mdo-bench` (new `repeats_explained_by_slow_gpu`), `run-overnight.ps1` and `summarize-t20.py`. The log line gained `skipped=`.
- **`third_party/obs-websocket/`:** the header and its provenance. The same file as in the obs-websocket that OBS 33.0.3 pins. Nothing uses it yet.
- One existing test changed: "valid edge values" fed a version 1 document and expected no notes. Version 1 now correctly reports an upgrade, so it feeds version 2; a new test covers 1 to 2.

**Finding 6a · Session 5's storms, recounted by D28** (stored logs, no new run). "Not proven" follows a skipped tick or a frame of the other deck, which the old logs do not show; it counts.

| Storm | Repeats | CPU-heavy | GPU-heavy | Unexplained | Not proven | **T20 counts** |
|---|---|---|---|---|---|---|
| `t20e` | 132 | 62 | 28 | 28 | 14 | **42** |
| `t20f-auto` | 62 | 2 | 37 | 10 | 13 | **23** |
| `t20h-slack0` | 93 | 47 | 20 | 16 | 10 | **26** |
| `t20g-slack1` | 80 | 47 | 24 | 6 | 3 | **9** |

**Finding 6b · projectM master `569b46e` against the pin.** Built with the regenerated patch 0001 in `hosts/projectm-candidate/`, with its own vcpkg folders. `mdo-bench --mode t22`, 150 presets, seed 1, 1080p, one machine in use; the pin was run before and after the candidate.

| | Pin (1st) | Candidate | Pin (2nd) |
|---|---|---|---|
| Presets compiled | 147 | **150** | 147 |
| Load time p50 / p95 / max (ms) | 52.5 / 80.7 / 99.2 | **23.8 / 56.4 / 169.0** | 52.5 / 81.5 / 100.2 |
| Slowest of the 24 trial presets, median frame (ms) | 21.6 | **2.2** | 21.8 |

- Paired by preset, the candidate's load takes 0.58 x the pin's (median). Its worst load is slower (169 ms).
- `mdo-probe` PASS (26 of 26 symbols) and the engine tests pass with it.
- T22 printed FAIL for the candidate: 2 CPU-heavy repeats, against 0 alone. T22 picks its own LIVE preset, and the candidate's was a different, light one, so the T22 verdicts are not comparable.

**Finding 6c · The pictures hold up, so the pin moved (D9a).** 150 random presets (seeds 11-13), 320x180, frames 1, 10, 60 and 240, same audio, both builds with pinned random seeds (`tools/projectm-compare/`, `mdo-bench --mode shots`), sheets checked by eye.
- One preset does not load in the old build (equation syntax), and 5 more have a shader that does not compile, so it silently draws a stock one. The new build compiles all 6, so those 5 look different.
- One of the 5 is all black in the new build. Its composite shader ends in about "blur - 0.6" of a dark picture, so black is what it computes. Not compared with MilkDrop itself.
- The rest look alike, apart from feedback presets that drift apart with time. About a quarter of the presets are not repeatable even against themselves, so they prove less.
- **The old build crashes now and then** (0xC0000409): once in the comparison, then 3 times in 50 on that preset. The new build: 0 in 50. The cause was not traced; upstream fixed an out-of-bounds read in custom waveforms in between.
- The preset that dropped from 21.6 to at most 2.2 ms a frame still draws all its shapes.
- `mdo-probe` PASS; T23 PASS (8 threads x 150, 0 mismatches).

**Finding 6d · T20 in OBS with the new projectM** (same script and seed as session 5, one run each, 0 lagged and 0 skipped OBS frames, no failed cues).

| Storm | Takes | Repeats | CPU-heavy | GPU-heavy | **T20 counts** | Deck frame p99 (A / B) |
|---|---|---|---|---|---|---|
| `t20h-slack0`, old projectM | 501 | 93 | 47 | 20 | 26 | 7.7 / 7.7 ms |
| `s7-t20-slack0`, new | 503 | 60 | 45 | 10 | **5** | 5.7 / 6.0 ms |
| `t20g-slack1`, old | 501 | 80 | 47 | 24 | 9 | 7.7 / 7.8 ms |
| `s7-t20-slack1`, new | 503 | 52 | 41 | 2 | **9** | 5.8 / 5.9 ms |

- **T20 is still not met.** 5 against 9 with one run each does not show that slack hurts; it does show that slack did not help here.
- **Every counted repeat looks the same:** ticks on time, the deck's CPU time about 2 ms, but the frame submitted before it was not finished on the GPU a whole tick later. Take 191 gives 3 of the 5 and 5 of the 9, at the same moments, so that preset is a cause in itself.
- **The slack reserve was empty when it was needed:** at 8 of the 9 repeats the shown frame was 3 ticks old, the same as without slack; a filled reserve makes it 4. In `mdo-bench` (session 4) the reserve was empty for 4,469 of 60,038 ticks. Why is not known yet.
- **Blind spot:** without slack, a late frame is replaced by the next one and its GPU span is never logged. So a slow GPU frame can still count as unexplained.
- `video_render` p99 is 1.75 and 1.86 ms (last 68 s only): above the 1 ms budget.
- `s7-smoke-slack1` is a functional check only; another job was using the GPU.

**Checks**

| Check | Result |
|---|---|
| `cmake --build` in `build-obs` (Release) and `build` (Debug), from `vcvars64 -vcvars_ver=14.38` | OK, no warnings |
| `ctest` with `MILKDOBS_TEST_PROJECTM_DLL` set | `build-obs` 369/369, `build` 353/353, none skipped |
| `summarize-t20.py selftest` | ok |

**Seen in OBS:** the slack setting applies (loaded from the collection), and `settings_version` 2 is saved over the harness's 1. Changing it live through the dialog was not tried. `vswhere -latest` now finds a newer Visual Studio (14.52), which does not build this tree: use the BuildTools 2022 `vcvars64`.

**Finding 6e · Why the reserve was empty, and what the late frames were.** Both causes were ours to fix.
- **The reserve was never filled.** A deck makes one frame a tick and OBS takes one a tick, so a reserve only appeared after a late frame had already repeated. Fix: `FrameMailbox::requestReserve()`, called when a deck starts its pre-roll and at start-up; the reader holds its frame until the reserve is there. A take now waits for 3 + slack fresh frames. Nothing changes with slack 0.
- **A late frame's GPU time was not recorded** when a newer frame replaced it, or when it finished on a throttled tick. Fix: `FramePublisher::takeSlowestRetired()` keeps the slowest span of all frames that finished, with its submit and finish times; `FrameTrace::gpuHeavy` uses it (D28's rule is unchanged, its measurement is complete now). The log has `gpumax=` and two frames after each repeat.
- **Take 191 is a preset that is too heavy on the beat.** It draws up to 1,536 shapes that follow the music. One frame every 28 ticks (467 ms) takes 17 to 29 ms on the GPU, the others about 3 ms. Slack 1 hides most of these.
- Tests: 2 mailbox tests (one reproduces the defect), 2 publisher/trace tests. ctest 373/373 Release, 357/357 Debug, none skipped, projectM DLL set.

| Storm (503 takes, same seed) | Repeats | CPU-heavy | GPU-heavy | **T20 counts** | OBS lagged / skipped |
|---|---|---|---|---|---|
| `s7b-t20-slack1` | 51 | 44 | 7 | **0** | 1 / 1 |
| `s7b-t20-slack0` | 61 | 46 | 12 | **3** | 0 / 0 |
| `s7c-t20-slack1` (repeat) | 46 | 44 | 2 | **0** | 0 / 0 |

- **T20 in OBS: PASS with delivery slack 1** (`s7c-t20-slack1`): 0 counted repeats, 0 lagged, 0 skipped, deck frame p99 5.5 and 6.0 ms (limit 12.5). The run before it also counted 0, but OBS lagged one frame, against 0 with the source hidden; it had 8 ticks over 1.5 intervals, this one none. The cause of that frame is unknown.
- **T20 without slack, the default: NOT MET** (3 counted).
- **Part of the drop comes from the better measurement**, not from smoother pictures: without slack, all repeats together went from 60 to 61. What slack 1 really changes is that light presets no longer repeat.
- The 3 that count without slack: two follow frames of 14 to 15 ms, just under the 15 ms that counts as heavy; one follows a frame that finished late although it was light (1.3 ms).
- A reserve lost to a throttled tick is not rebuilt until the next take or late pair (D16, unchanged).

**First issue for next time:** M2's T20 in `mdo-bench` has not been run since finding 6e. Iterate with short storms on the presets that repeat; the user asked for fewer full storms (21 Dec 2026).

---

## Session 7 · 21 December 2026 (late evening, user present) · Slack 1 as default, M3's last checks, first slice of the dock

**Intended outcome:** the four steps the user approved: slack 1 as default (D29), the M2 storm waived (D30), short tests from now on (D30), M3's leftovers and then the dock.

**Pins:** unchanged, plus Qt 6.8.3 from obs-deps 2025-07-11 (headers and import libraries). Portable OBS 33.0.3 runs Qt 6.11.1.

**M3 leftovers (portable OBS, `hosts/m3-runs/s7-*`)**

| Check | Script | Result |
|---|---|---|
| T10 mute and peak | `t10-mute.txt` | Works. The tone strip peaks at 996 Hz, the click strip shows no 997 Hz. "Ignore mute" on: muting changes nothing. Off: silent within 1 s, back within 1 s. |
| T11 collections, restart | `t11-collection.txt`, `t50-reopen.txt` with `-KeepCollection` | Works. Rebinds by UUID, clean exits. OBS reports 4 leaks after switching collections; without a MilkDOBS source it reports 5. |
| T64 (shortened) under ASan | `t64-audio-churn.txt` | No ASan report, exit code 0. 25 deletions and re-creations of the audio source, 474 attaches logged (1,000 changes requested; the worker skips changes that are replaced before it looks), 2 collection switches, 20 churned sources. **Not the 1,000 deletions T64 asks for.** |
| T65 | `t65-resources.txt` | 230 sources destroyed while starting, exit in mid-blend, 1 leak (as without us). Threads 80 to 70, handles 2203 to 2186, GDI 65 to 65, VRAM 124.7 to 113.8 MB. Private memory 604, 775 (warm), 840, 876 MB: growth slows, not explained. |

- **Finding 7a · USER objects grow by about 2 per source** (135 to 586 in T65). A stand-alone program shows the NVIDIA driver keeps one for each *thread* that makes a GL context current, until the process ends. The limit is 10,000, so about 5,000 sources in one OBS session. Recorded, not worked around.

**The dock's first slice (`obs/src/dock/`)**
- Master: clock leader, beat lamps, tempo, Tap, half, double, transport, take all, shuffle, hold, blackout, quantize, reach, crossfader, PANIC and a line that says what was sent or why not.
- One row per source: tally, preset, what is up next, audio level, transport and toggles. "More" opens Fade, Back, Random, Take, Cut, crossfader side and 8 macros, one row at a time.
- It owns no state: it reads each source's snapshot at 30 Hz while visible and sends ControlBus commands. The choices that need no Qt are in `core/RackModel`.
- Each source's worker publishes the snapshot of docs/07. Rating, position, tally, name and last load time are still empty in it.
- **The crossfader now changes the picture (D27).** Measured with a steady grey (`m6-crossfade.txt`): 204 at A, 175 in the middle (0.71 in linear light, as Fade works), 0 at B, 204 with no side.
- Without Qt the module still configures without docks (`NoDock.cpp`); that build was **not** tried.
- New test steps: `dock show|shot|press|set` (the dock's own widgets, no desktop input), `resources`, `collection`, `audio mute`.

| Check | Result |
|---|---|
| `m6-dock.txt`, 2 sources | Every press worked, clean exit, 1 leak. Hold all on a mixed set turned both on. |
| The same under ASan, plus a collection switch | No report, exit code 0. Rows go and come back. |
| `m6-dock-storm.txt`, 25 takes with the dock open and recording | 0 counted repeats (29 excused, all from one CPU-heavy preset), 0 lagged, 0 skipped. |
| ctest | 381/381 Release, 363/363 Debug, 381/381 ASan, none skipped once `MILKDOBS_TEST_PROJECTM_DLL` is set. |

**Failures on the way**
- The dock first showed raw text keys: inside a widget, `tr()` is Qt's own function. Renamed to `dockText()`.
- ASan runs first stopped OBS at once: `log_path=D:/...` breaks at the colon. Use a plain file name; the report lands in `bin/64bit`.

**Not checked:** the dock by hand (mouse, keyboard, docked at the side, other themes, high DPI), a leader's beat lamps in OBS, and more than 2 sources.

**First issue for next time:** LIVE thumbnails.

---

## Session 8 · 22 December 2026 (overnight, unattended) · wave 1: master picture, remote control, host tests

Orchestrated run of [the overnight plan](overnight/2026-12-21/PLAN.md). Logs: `hosts/night-runs/w1/`; commands: `records/overnight/2026-12-21/host-wave1.ps1`; per-package notes: `overnight/2026-12-21/status/`. Git was created (baseline `0b629e2` on `main`, work on `overnight/main`, nothing pushed). Pins unchanged.

**Built (merged after review):** master snapshot with leader beat; texture creation moved out of `video_render` (review finding 2); websocket vendor API and OSC feedback; host test scripts, judges and fixtures; cue restored after a restart (D31, proposed). `ws-client.py` now orders events by `seq` before comparing, because arrival order over obs-websocket is not the plugin's to control (cause inferred, not proven). ctest 409/409 Release.

| Host test (portable OBS 33.0.3) | Result |
|---|---|
| T10, T11, T41, T42, T51, T52, T65 | PASS |
| T40 | PASS after the change above |
| T50, 3 sources | PASS after D31; before it the cue was lost |
| T14, 10 min | PASS |
| T15, sync offset 100 and 0 ms | PASS; the offset is **not** applied to capture timestamps |
| T25, Path R | mean dE 0.00 (threshold still proposed) |
| T34 levels and pixels | match |
| T21 readback, 3 sources | informational: 0 counted repeats, lagged 0, `video_render` p99 2.2-3.2 ms (**over the 1 ms budget**) |
| 25-take storm with the dock | 0 counted (20 CPU-heavy) |

**Not done:** pictures of the look effects not inspected by eye; `GetStrips` library fields empty; T64 still 25 deletions. **Seen, not fixed:** `Playlist::scanFolder` returns ANSI paths that are read as UTF-8, so non-ASCII preset names may fail to load.

---

## Session 9 · 22 December 2026 (overnight, unattended) · wave 2: Path W, dock logic, packaging

**Built (merged after review and fixes):** Windows zero-copy delivery with readback fallback (D33, readback stays default); rack, library, keyboard and metadata-import logic in the core with `link`/`follow` verbs (D34); package script, installer definition, notices, user guide, release workflow (D35). ctest 452/452 Release. Logs: `hosts/night-runs/w2/`.

| Host test (portable OBS 33.0.3) | Result |
|---|---|
| **T20 full storm, readback, slack 1** | **PASS**: 503 takes, 0 counted repeats (47 CPU-heavy, 2 GPU-heavy), lagged 0, skipped 0 |
| T24, six forced faults | PASS: each falls back to readback and says why |
| T21 zero-copy, 3 sources | **FAIL**: `video_render` p99 1058 / 302 / 222 us (limit 100), counted repeats 3 / 0 / 1; lagged 0 |
| T21 readback | informational, as before |
| T25, `delivery_path=zero_copy` | judge PASS, mean dE 0.00; **the log does not show the delivery path, so whether this run stayed zero-copy is unconfirmed** |
| T40, T41 re-run | PASS |
| OBS 33.1.0-beta1 smoke (`m3-smoke.txt`) | loads, takes run, clean exit |
| Packaged module through `OBS_PLUGINS_PATH` | **not tested**: portable OBS never loaded it from those paths, so the script's quit step never ran and the runner stopped its own OBS after 300 s |

No fix attempt was made for T21: the choice between a larger budget and dropping the keyed mutex is the user's (D33). **Not run:** T70, T71's loading half, T72, the release workflow.

---

## Session 10 · 22 December 2026 (overnight, unattended) · wave 3: docks, and the final regression run

**Built (merged after review):** controller dock over the rack model with link and follow, library dock, `obs_display` thumbnails, texture input, cue preview source (**not yet used by the dock**). Library cue goes to the rows selected in the rack. ctest 470/470 Release on the merged tree.

On the final build (`hosts/night-runs/w3/`): **T20 full storm PASS** (503 takes, 0 counted, lagged 0); T24, T25 (both paths), T40, T41, T50, T51 and the 25-take dock storm pass. `m6-rack`, `m6-rack-reopen`, `m6-dock`, `m6-library` run clean; thumbnail counters match the rows shown; texture input captures only while sampled (orientation not proven: the frame was a white flash). **T80 soak: FAIL** (`hosts/night-runs/soak/`, 3 sources, hybrid + shuffle, 2 h): 674 repeats after minute 10 (334 not excused by the T20 rule), private memory +8 % worst, video memory +2.9 % worst, handles flat, lagged 0. **Soak fix (`5df231c`, reviewed):** a deck skipped a tick before polling whether the GPU had finished. 15-minute reproduction, old vs fixed build: 1381 -> 507 repeats, counted 70 -> 6 (still not 0); T20 full storm after it: 0 counted, 503 takes. ctest 472/472. Morning report: [MORNING.md](overnight/2026-12-21/MORNING.md).

**T80 re-run on `5df231c`** (`hosts/night-runs/soak2/`, `host-wave1.ps1 -Only t80`): **still FAIL**. 980 repeats after minute 10, 917 not excused by the T20 rule, 893 of those in one ~27 s burst at +6182 s (takes 216-217), past the frame trace capacity; 24 elsewhere (first run: 334). Private memory 2096 -> 2171 MB (worst +4.6 %), video memory 625 -> 632 MB (worst +2.0 %), handles flat, lagged 0, clean exit. No further fix attempted. Next: time takes 216-217 alone, raise `traceCapacity`, find the memory growth.

---

## Session 11 · 22 December 2026 (user present) · Package rebuilt on `ace1b96`

**Intended outcome:** the zip and installer match the current code (the previous ones predate wave 3 and the soak fix). Pins unchanged (projectM `569b46e` + patch 0001, MSVC 14.38, portable SDK 31.1.1).

**Commands run**
- `records\overnight\2026-12-21\build.ps1 -Tree .` (Release, `build-night-release`): OK, ctest 472/472.
- `tools\package\New-Package.ps1 -BuildDir .\build-night-release -ProjectMDir hosts\projectm\569b46e`: T71 static PASS (2 DLLs); zip and setup.exe built in `build-night-release\package`. The packaged `milkdobs.dll` has the same SHA-256 as the built one.
- SHA-256: zip `3a235df5...494f`, setup `79d53416...8047`.

**Not run:** install or uninstall (T70), loading the packaged layout in any OBS, T72, the release workflow.

**User report (same day):** "Worked well in real OBS 33.1.0". This is the first reported run outside the portable OBS. It is an observation, not a trial: no log or metrics were collected, and whether the setup.exe or the zip was used, and which features were tried, were not stated. T70 (install and uninstall) and the [11](../docs/11-verification.md) gates stay open.

**Next:** get the OBS log from that run (`[milkdobs]` lines) to confirm the version and load path.

---

## Session 12 · 22 December 2026 (user present) · Status table and open decisions (documents only)

**Intended outcome:** the status table matches sessions 8 to 11, and the open decisions are answered. No code changed; nothing was built or tested.

**Decided by the user:** D17 and D31-D35 confirmed (D33 and D34 with a choice); new D36 (PANIC is Shift+Esc), D37 (`ignore_master`), D38 (smoothness postponed, beta not blocked by it, a short look at the memory growth).

**Changed files:** `docs/01`, `06`, `07`, `10`, and this file.

**Next:** build D34, D36, D37 and the zero-copy label.

---

## Session 13 · 22 December 2026 (user present) · Links from every front end, Ignore master, PANIC key

**Intended outcome:** build D34, D36 and D37. Pins unchanged.

**Built**
- **D34:** `ControlBus::resolve` adds the linked strips to a strip or a selection for the transport verbs, from every origin except `auto`. The dock's own expansion stays and gives the same strips.
- **D37:** verb `ignore_master` (bus, websocket, OSC), a button under More, the badge ⊘M, and `ignore_master` in `milkdobs_controller_v1`.
- **D36:** Shift+Esc is PANIC in the dock. Ctrl+Esc and Ctrl+Shift+Esc do nothing there.
- **D33:** nothing to do; session 12 wrongly said the "experimental" label was missing.

**Changed files:** `core` (ControlBus, RackModel, KeyboardMap, OscInput, RemoteJson, StripDirector and their tests), `obs` (FrontendHotkeys, TestHook, RackRowWidget, locale, dock tests, two new host scripts), `docs/01, 06, 07, 12`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1 -Tree .`, Release and `-Config Debug` | ctest 476/476 and 442/442 |
| `m6-link-master.txt`, two sources, portable OBS 33.0.3 | as expected: strip 2's hold hotkey moves both (0, 2, 0); with strip 2 ignoring the master, hold all gives 1 of 1; panic reaches both; one press of next takes on both |
| `m6-link-master-reopen.txt` | links and Ignore master came back |
| `m5-master.txt` (T37, T38) | hold 1, 2, 0 as before; clean exit |
| `host-wave1.ps1 -Only t40` (T40, T41) | PASS, 0 failed checks |

Logs: `hosts/night-runs/s13/`. All runs exited cleanly with 1 leak, as before.

**Changed tests:** two target tests (`ControlBusTests`, `RemoteJsonTests`) used linked strips with `hold` and `cancel`, which now reach the link. They send `shuffle` instead; what they expect is unchanged. The PANIC test has the new key.

**Not run:** T20 (no change to the rendering code), ASan, the keys and the button by hand, a linked pair through websocket or OSC in OBS (unit tests only). `audio_skipped_frames` rose to 131,904 in `m5-master.txt` after a blackout: seen before (morning report), still not explained.

**Next:** wire the cue preview into the dock.

## Session 14 · 22 December 2026 (user present) · Cue preview in the open row

**Intended outcome:** show what is up next before it is taken (docs/06). Pins unchanged.

**Built**
- The open row has a 192 x 108 picture of its cue, at most 15 fps, through `DockHost::createCueDisplay`. The hidden source `milkdobs_cue_preview` lives exactly as long as the picture. The LIVE and the cue picture share one piece of code (`PictureSlot`).
- A **Cue preview** button beside it turns it off for that source. Saved with the scene collection: `cue_preview_off` in `milkdobs_dock_v1` (new persisted name).
- The picture stays, black, while there is no ready cue. `RackRow::cuePreview` no longer depends on the cue's state: making a picture for every cue would take OBS's graphics lock each time.
- Test hook: `dock press cue.screenshot` saves OBS's own screenshot of the preview.

**Changed files:** `core` RackModel and its test; `obs` ControllerDock, DockHost, RackRowWidget, RackWidget, locale, dock tests; five new host scripts `m6-cue-preview*.txt`; `docs/02, 04, 06`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 476/476 and 442/442. The two new dock tests are inside the one entry `dock_widgets` (Release only). |
| `m6-cue-preview.txt`, two sources, portable OBS 33.0.3, `obs/tests/host/presets` | `cue_previews` 0, 1, 1, 0, 1, 1, 0 as written in the script; 0 repeats. The preview shows `quadrants` while `flash-on-beat` is LIVE; after the cut LIVE is `quadrants`. Seen in OBS's screenshots and in a picture of the dock window. |
| `m6-cue-preview-reopen.txt` | the turned-off strip is still off; 0, 1, 0, 1. 3 leaks, as in earlier runs that change the collection (session 10's dock run). |
| `m6-cue-preview-quit.txt` | quitting with the preview open: clean, 1 leak as before |
| `m6-cue-preview-storm.txt`, 25 takes, recording; then the same seed (20261221) with the preview on and off | 0 counted repeats in all three (13, 4 and 10 excused as heavy presets), 0 lagged, 0 skipped |

Logs and pictures: `hosts/night-runs/s14/`.

**Not proven:** the cost of a preview. The storm takes each cue as soon as it is ready, so its preview draws only briefly. T35 is still to be run, and has to include a preview that stays open: it renders at LIVE's size, not at 480p (docs/04 corrected). Not run: T20 in full, ASan, the button by hand, zero-copy with a preview. `audio_skipped_frames` reached 1.4 million in all three storms, preview on or off: still not explained.

**Next:** favourites, then rating and tagging presets that are not LIVE.

## Session 15 · 22 December 2026 (user present) · Favourites

**Intended outcome:** the library's Favourites tab can be filled (docs/06). Pins unchanged.

**Built**
- New verb `favourite` (bus, websocket, OSC; a persisted name). Without a preset it marks the LIVE preset of its targets; with one it marks that preset and needs no strip. The bus delivers a named preset once, with an empty strip id, and the Runtime queues it for the loader thread.
- For LIVE presets the bus resolves a toggle once for the group, so each source reports whether its LIVE preset is a favourite (`StripSync::favourite`).
- Controller: a heart beside the stars, and a heart after the preset's name. Library: a heart column that can be clicked, and a Favourite button for the chosen row. A double click on a heart does not cue.
- Storage: the flag `f` that `preset-metadata.txt` already had. No format change.

**Changed files:** `core` ControlBus, LibraryModel, OscInput, RackModel, RemoteJson, StripDirector and tests; `obs` Runtime, VisualizerSource, LibraryDock (Store, Widget, glue), RackRowWidget, locale and tests; two host scripts `m6-favourites*.txt`; `docs/06, 07, 12`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 479/479 and 444/444 |
| `m6-favourites.txt`, portable OBS 33.0.3 | Favourites rows 0, 1, 2, 1, 2, 1, as the script says; clean exit, 1 leak as before, 0 repeats |
| `m6-favourites-reopen.txt` | the favourite was still there after a restart; taken out again, the ratings file is byte for byte as before |

Logs and pictures: `hosts/night-runs/s15/`.

**To know:** like ratings, a favourite belongs to the file name, not the folder: two presets with the same file name share it. **Not run:** T20 (no change to the rendering code), ASan, the hearts by hand, `favourite` over websocket or OSC inside OBS (unit tests only). There is no hotkey or dock key for it.

**Next:** rating and tagging presets that are not LIVE. `favourite` with a preset shows the way: `rate` and `tag` can take one too.

## Session 16 · 22 December 2026 (user present) · Rating and tagging from the library

**Intended outcome:** any preset can be rated and tagged, not only the LIVE one. Pins unchanged.

**Built**
- `rate` and `tag` take an optional preset, as `favourite` does (bus, websocket, OSC). `core::namedPreset` is the one place that says where a verb keeps it. Without a preset they still mean the LIVE one.
- Library: a line for the chosen preset with the Favourite button (moved there), five stars and a tag box. The star it already has clears the rating.
- The tag box sends only the difference (`core::libraryTags`), so a tag added elsewhere meanwhile is kept. Words being typed are not replaced by a list update, and they go to the preset they were typed for even if another row is chosen first.

**Changed files:** `core` ControlBus, LibraryModel, OscInput, RemoteJson and tests; `obs` Runtime, TestHook, LibraryDock (Store, Widget, glue), locale and `LibraryDockTests`; two host scripts `m6-library-edit*.txt`; `docs/06, 07`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 480/480 and 445/445 |
| `m6-library-edit.txt`, portable OBS 33.0.3 | Rated tab 0, 1, 2, 3 rows, as the script says; a search for the new tag finds its preset; clean exit, 1 leak as before, 0 repeats |
| `m6-library-edit-reopen.txt` | all three still there after a restart; taken out again, the ratings file is byte for byte as before |

Logs and pictures: `hosts/night-runs/s16/`.

**Not run:** T20 (no change to the rendering code), ASan, the new controls by hand (Esc in the tag box has no test), the new websocket and OSC arguments inside OBS (unit tests only).

**Next:** the dock tests T30-T33, T35 and T36, then the manual VJ session. The MilkDAWp2 import, planned until now, was dropped by the user the same day (D39).

**Afterwards, at the user's request:** removed `MetadataImport.{h,cpp}`, `MetadataImportTests.cpp` and `PresetMetadata::entries()`, which only the import used. ctest Release 476/476, Debug 441/441: the 4 import tests fewer in each, nothing else. No host run (the plugin never called that code).

---

## Session 17 · 22 December 2026 (user present) · State colours and button sizes, after comparing the dock with the artboard

**Intended outcome:** the first fixes from the comparison of the dock with the D23 artboard. The user agreed to fixed state colours (D40). Pins unchanged.

**Built**
- Hold and an armed take are amber, Blackout is white, PANIC is dark red. Shuffle keeps the theme's colour.
- Master toggles get an outline while only some of the sources are on.
- Take reads "Take now" while the take is armed; the row's countdown is an amber tag.
- Buttons are drawn at a fixed height: 32 px, 36 px for what is pressed in a hurry, 48 px for the master's transport. Before, OBS's theme margins and an overflowing list made them 24 px.

**Changed files:** `obs/src/dock` DockWidgets, RackRowWidget, RackWidget; locale; `RackWidgetTests.cpp` (two new cases, with the theme rules that matter); `docs/01, 06`. The new colours were added to the test's list of allowed ones, as D40 says.

| Check | Result |
|---|---|
| New tests on the old code | failed as expected: 24 px and 32 px buttons, no colours, no "Take now" |
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 476/476 and 441/441 (the dock tests are one ctest entry) |
| Portable OBS 33.0.3, the artboard's scene, 44 s | clean exit, 1 leak as before, 0 repeats; colours, outline, countdown and sizes seen in captures |

Pictures: `hosts/night-runs/design/after/`; the comparison: `hosts/night-runs/design/REPORT.md`.

**Not run:** T20 (no change to the rendering code), mouse and keyboard by hand, other OBS themes, display scaling. The Library dock's buttons were not changed.

**Seen, not fixed:** the open row is now 564 px high (534 before), because its buttons no longer shrink. (Leftover pixels in a thumbnail, first reported here as a fault, were a mistake of the capture: see session 18.)

**Next, from the comparison:** a background for rows and master, a shorter open row, the incoming preset's name during a blend, icons. Then the dock tests T30-T33, T35 and T36.

---

## Session 18 · 22 December 2026 (user present) · The rest of the comparison with the artboard

**Intended outcome:** the leftover thumbnail pixels, then the remaining items of `hosts/night-runs/design/REPORT.md`. Pins unchanged.

**The thumbnail was not a fault.** The floating dock in the captures was 1079-1099 px high at y = 465 on a 1080 px screen. Windows paints nothing beyond the edge, so everything there was stale until the capture itself made it paint. With the dock all on screen the unchanged code draws every returning picture within 0.7 s (`m6-dock-return.txt`). `SourceDisplay.cpp` was changed for a while and is back to what it was. The capture tool now moves the dock on screen.

**Built**
- LIVE takes the incoming preset's name when the blend starts, not when it ends (`VisualizerSource::commitTake`). Rating, Favourite, tags, `live_preset` over websocket and the saved preset follow it.
- Rows, the open row and the master are surfaces; quantize and reach are two groups; Next all is the main action.
- The row's name is beside its thumbnail (now 112 x 63). Closed row 118 px (was 144), open row 360 px (was 564): four sources fit with one open. Take, Cut, Back, Random, Favourite, side and Preview are beside the cue's picture; rating, audio, auto, link, ignore master and follow are behind "Settings".
- Drawn icons, knob arcs, green meter, beat lamps, larger tempo, "Clock" before the leader, green "ready", a Blackout badge, a resting footer.

**Changed files:** `obs/src/VisualizerSource.cpp`; `obs/src/dock` DockWidgets, RackRowWidget, RackWidget; locale; `RackWidgetTests.cpp` (two new cases); `m6-dock-return.txt` (new), `m6-rack.txt` (opens Settings first); `docs/01, 06`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 476/476 and 441/441 |
| `m6-dock-return.txt`, portable OBS 33.0.3 | displays 2, 2, 2, 2; the new name is there 0.4 s after the take with `takes=0`; clean exit, 1 leak as before |
| The artboard's scene, 43 s | clean exit, 1 leak as before, 0 repeats |

**Not run:** T20 (the change in `commitTake` is one string copy on the worker thread), `m6-rack.txt` in OBS after its edit (its steps are checked by the dock tests), a rating given during a blend, mouse and keyboard by hand, other OBS themes, display scaling.

**Left from the comparison, on purpose:** the full fault text is still cut off in the row (whole in its tooltip); Hybrid counts seconds; a Manual source has nothing cued after a take. The last two are how the engine works.

**Next:** the dock tests T30-T33, T35 and T36, then the manual VJ session.

---

## Session 19 · 22 December 2026 (user present) · Package rebuilt with the dock work

**Intended outcome:** an installer of the current working tree (uncommitted, sessions 13-18) for the user to try in the installed OBS 33.1.0. No code changed; pins unchanged.

**Commands run**
- `tools\package\New-Package.ps1 -BuildDir .\build-night-release -ProjectMDir hosts\projectm\569b46e`: T71 static PASS (2 DLLs), zip and setup.exe in `build-night-release\package`. No source file is newer than the packaged `milkdobs.dll`, which is the build that passed ctest 476/476 (SHA-256 `60c8e4d4...`).
- The packaged DLL in the portable OBS 33.0.3, `m6-dock-return.txt`, 18 s: loaded, 0 repeats, clean exit, 1 leak as before (`hosts/night-runs/s18/package/`).
- SHA-256: zip `13b9315b...cc0e`, setup `db1ed294...2c3a`. The previous package (`ace1b96`) is kept in `build-night-release\package-ace1b96`. Both say version 0.1.0-dev.

**Not run:** the installer itself, install over the earlier copy, uninstall (T70); anything in OBS 33.1.0.

**User report (same day):** "Worked well in real OBS". An observation, not a trial: no log or metrics, and T70 stays open.

---

## Session 20 · 22 December 2026 (user present) · Selection, a floating dock, and the transport at the bottom

**Intended outcome:** the three points of the user's report on session 19's build. Sessions 13-19 were committed first (branch `vj-dock-polish`). Pins unchanged.

**Built**
- **Selection follows use:** More, any other button, a slider, a dial or a menu of a row selects that row; its empty surface acts as its name. A row that is already in a selection of several leaves it alone.
- **Floating by default (D41), with a switch of the dock's own** (⋯ → Floating window). Cause of "permanently docked": the dock's own first-show code docked it at the side, and the user's OBS has Docks → Lock Docks on, which removes every float button. The new marker `controller-floated` makes a dock from an earlier version float once.
- **Header and bar (D41, awaiting the user's approval):** clock, last action and reach on top; quantize, crossfader, transport, states and PANIC below the rows. Groups, row buttons and the open row have a largest width; a wide dock puts the groups side by side. Three messages are shorter. Smallest dock width 380 px (was 340).

**Changed files:** `obs/src/dock` ControllerDock, DockHost, RackRowWidget, RackWidget; locale; `RackWidgetTests.cpp` (three new cases); `m6-dock-float.txt` (new); `docs/01, 06`.

**Found on the way:** on a start without a saved layout OBS shows and hides every dock, which used up "the first show". The placement now waits for a show that lasts.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 476/476 and 441/441 (the dock's cases are one ctest entry) |
| `m6-dock-float.txt`, portable OBS 33.0.3, docks locked, the packaged DLL | floating 420 x 960, docked, floating, docked; clean exit, 0 repeats, 1 leak as before |
| Restart from a docked layout without the new marker (an update) | floats |
| Restart after docking it with the switch | stays docked |
| `New-Package.ps1` | T71 static PASS; setup `0f672a22...6261`, zip `6ac4395f...02bb`; the package of session 19 is in `build-night-release\package-session19` |

**Not run:** the installer itself, OBS 33.1.0, a mouse or keyboard by hand, moving a floating dock by hand while docks are locked, other themes, display scaling, more than one screen.

**Next:** the user's opinion of the header and the bar.

---

## Session 21 · 22 December 2026 (user present) · A proper header, a tempo popover and icon buttons

**Intended outcome:** the user's second report on the header and the bar (built on session 20, still uncommitted). Pins unchanged.

**Built**
- **Header:** title, last action (at rest: how many sources the transport reaches), All / On air, ⋯. Nothing about tempo.
- **Tempo popover:** the transport bar shows the tempo; clicking it opens the beat lamps, the bar position, the clock leader, Tap, ½ and ×2. The test hook uses these without opening it.
- **Transport bar:** icon-only buttons in two groups (Previous, Next, Random, Take all; Shuffle, Hold, Blackout) and PANIC, 40 px high, in one line at 380 px. Tooltips name and explain each; "On for 1 of 4" moved from the buttons into them. The master's buttons were 48 px high.
- **Quantize** is one menu with all seven values ("Mixed" when the sources differ); its submenu in ⋯ is gone. Control names: `dock set master.quantize <0-6>` replaces `master.quantize.<value>` and `menu.quantize.<value>`. These are test hook names, not a persisted interface.

**Changed files:** `obs/src/dock` DockWidgets, RackWidget; locale; `RackWidgetTests.cpp` (two new cases; expectations changed for the new texts, sizes and names); `m6-dock.txt`, `m6-rack.txt`, `m6-dock-return.txt` (the quantize steps); `m6-dock-transport.txt` (new); `docs/01, 06`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 476/476 and 441/441 |
| `m6-dock-transport.txt`, portable OBS 33.0.3, docks locked, the packaged DLL | clean exit, 0 repeats, 1 leak as before; pictures of the bar, the popover and a 900 px dock |
| `m6-dock.txt`, `m6-rack.txt`, same DLL | every step done, clean exits, 0 repeats; 3 leaks and 1, 3 being what `m6-dock.txt` also had in the overnight run (it switches collections) |
| `New-Package.ps1` | setup `efc6cc6a...753f`, zip `5411d477...583b`; the package of session 20 is in `build-night-release\package-session20` |

**Not run:** `m6-dock-return.txt` after its edit, the installer itself, OBS 33.1.0, a mouse or keyboard by hand (so also: closing the popover by a click elsewhere), other themes, display scaling, more than one screen.

**Next:** the user's decision about the open row (cue picture, Take, Cut, Back, Random, Preview).

---

## Session 22 · 22 December 2026 (user present) · A drop zone in the open row, and the cue's controls only when needed

**Intended outcome:** the user's decision on the open row (D42). Built on session 21, uncommitted, while another session worked on the library dock. Pins unchanged.

**Built**
- **Drop zone** in the open row; a preset dragged over the row lights it, a click opens the library. The row is about 70 px lower than with the cue's controls.
- **Cue panel** (picture, Take, Cut, Back, Random, Preview, new: Cancel) in its place while a cue that somebody made waits, until it is taken or cancelled. Next, Random, auto and a follower's copy do not open it: `StripSnapshot::cueByHand`, and 150 ms without an armed take (`RackList::kCueSettleNs`). A cue restored after a restart opens it.
- Heart and crossfader side moved to the Fade line.
- **Fixed on the way:** More opened the row too tall for a few ticks (467 px, then 290), because hidden parts were hidden after the row was shown.

**Changed files:** `core` ControlBus.h, StripDirector, RackModel and their tests; `obs/src/dock` RackRowWidget; locale; `RackWidgetTests.cpp`; `m6-cue-preview*.txt` (they cue through the library, as `cmdat` and `storm` count as automatic; the second expected count is now 0); `m6-dropzone.txt` (new); `docs/01, 06`.

| Check | Result |
|---|---|
| `build.ps1`, Release and Debug, this change on session 21 | ctest 478/478 and 443/443 |
| The same, a snapshot of the shared checkout with the library work | 478/478 and 443/443 |
| `m6-dropzone.txt`, portable OBS 33.0.3 (a copy, `hosts/obs-33.0.3-s22`), five runs | previews 0, 0, 1, 0 as intended; 1 leak as before; repeats 3 in the first run (at take 2), 0 in the other four |
| `m6-cue-preview.txt`, `-reopen` (cues restored after a restart), `-quit` | previews as intended (0, 0, 1, 0, 1, 1, 0; 0, 1, 0, 1; 1), clean exits, 0 repeats; leaks 1, 2, 1 (`-reopen` switches collections; not compared with an earlier build) |
| `m6-cue-preview-storm.txt`, 25 takes with the picture open, recording; and `-storm-off` | both: 25 takes, 0 repeats, 0 lagged and 0 skipped frames, clean exit, 1 leak |
| 8 takes with the picture on, and with it off, two runs each | 0 repeats in all 32 takes |
| `New-Package.ps1` to `build-night-release/package-session22` | setup `54ce410d...68b8`, zip `b7089335...cc26`; without the library work |

**Open:** the 3 repeats of the first run are not explained. They did not come back with or without the window capture, nor with the picture on or off.

**Not run:** a real drag with a mouse (the drop is tested by handing the widget the events), `m6-dock-return.txt`, the installer itself, OBS 33.1.0, other themes, display scaling.

---

## Session 23 · 22 December 2026 (user present) · The library dock: groups and folder tags

**Intended outcome:** revision 3 of the library design, with its "Folder tags" panel (D43). Another session worked on the controller dock in the same checkout at the same time (its D42), so the builds below hold both. Pins unchanged.

**Built**
- **Core:** `LibraryModel::group` (folder, author, tag, rating), folder tags with an off-list, `splitPresetName`, `nearestFolders`, and `LibraryView`, a versioned file.
- **Store:** each preset keeps its two nearest folders counted from the drive; the view is read and written on the loader thread; a file of a newer version is left alone.
- **Dock:** new header, tree with painted rows, Live and Next badges, folder panel and footer, in the controller's look. Strings that nothing uses any more are gone.
- **Under cursor works now.** Nothing ever told the library which row that was, so with more than one source it always said "Select a row". It is the row the mouse was over last.

**Changed files:** `core` LibraryModel; `obs/src/dock` LibraryDock.*, new LibraryDock.List and LibraryDock.Folders, DockWidgets (glyphs, a plain look, disabled primary); `obs/CMakeLists.txt`; locale; tests; `m6-library-groups.txt` and `-reopen.txt` (new); `docs/01, 06`. Expectations changed on purpose: `allTags()` has folder names too, and a root's own name can be found when it is one of the two nearest folders.

| Check | Result |
|---|---|
| Release and Debug builds in `build-ws/library-s22-*`, full ctest | 484/484 and 447/447 |
| `library_dock_timing`, 9,795 made-up presets and the real Cream of the Crop (9,796) | worst keystroke, filter, group or scroll 19 ms (limit 100) |
| `m6-library-groups.txt` and `-reopen.txt`, portable OBS 33.0.3, source on `Particles/Blobby` | every step done, both folder names there, view kept, clean exits, 0 repeats |
| `m6-library.txt` on the full pack | every step done, clean exit, 0 repeats |
| `m6-library-edit`, `m6-favourites` and their reopen scripts | the numbers of rows the scripts name, clean exits; 1 leak each, as before |

**Package:** the user installed `package-session22` and saw the old library with raw text keys. That package has a DLL built without the library work, while `New-Package.ps1` takes the locale from the source tree it is in, which by then had the new strings. Built again from the shared checkout with both sessions' work (`build.ps1`, ctest 484/484 and 447/447) into `build-night-release/package-session23`: setup `fae2f893...f77e`, zip `7c35dce2...60c2`; the packaged DLL is the tested one, no source is newer, and both `m6-library-groups` scripts ran clean on the packaged files.

**Packaging check** (asked for by the user after that): `Assert-BuildMatchesTree` in `tools/package/PackageLib.ps1`, called by `New-Package.ps1` before it removes or writes anything. `Test-Package.ps1` has nine new cases; ctest `package_scripts` passes in Release and Debug. Tried on real builds: `build-night-release` is packaged, also through the `milkdobs_package` target; `build-ws/rack-s22/build-night-release`, the build of `package-session22`, is refused as another tree; `build-obs` is refused as out of date. Changed: `docs/09`. Not run: `release.yml` on GitHub.

**Not run:** a mouse or keyboard by hand, a real drag onto a row, "Under cursor" with two sources in OBS, other themes, display scaling, the 136,000-preset MegaPack, the installer itself.

**Next:** the user tries it with their own sources.

---

## Session 24 · 22 December 2026 (user present) · A faded strip is transparent

**Intended outcome:** fix the user's report: two full-canvas sources, #1 on A and #2 on B with #2 on top, and the fader only ever showed #2. Pins unchanged.

**Cause:** Fade and the crossfader scaled the picture's colour and left its alpha at 1, so a faded-out strip was a black picture over the one below. In the user's OBS log the top strip had `cross_gain=0.0000 picture_level=0.0000` while its scene item was visible. T34 only checked gains and single sources.

**Built (D44):** `core::pictureOpacity`; the compose effect takes colour and alpha separately; setting `fade_mode` (`alpha`, `black`) with a list in the properties; `picture_opacity=` in the stats line; test step `screenshot program`.

**Changed files:** `core` ControlBus, SettingsSchema and their tests; `obs/src` VisualizerSource, Compositor.h, TestHook, logic/AdapterLogic; `milkdobs_compose.effect`; locale; `AdapterLogicTests`; `m6-stacked.txt` and `presets/stacked` (new); `docs/01, 05, 06, 11`.

| Check | Result |
|---|---|
| `records/overnight/2026-12-21/build.ps1`, Release and Debug | ctest 486/486 and 448/448 |
| `m6-stacked.txt`, portable OBS 33.0.3 (`hosts/obs-33.0.3-s22`), program screenshots, red below and green on top | (red, green) 204 0, 128 175, 0 204, 204 0, 150 150, 0 150, 204 0: as calculated, within 1; clean exit, 1 leak as before |
| `m6-crossfade.txt`, one source over nothing | 204, 175, 0, 204, 185, 158, 185: the script's expected values, 0 repeats |
| `New-Package.ps1` to `build-night-release/package-session24` | setup `a899401b...aa0b`, zip `8eb89a36...a826`; the DLL is the tested one |

**Not run:** `m6-stacked.txt` against the old build, look effects or a take during a crossfade of stacked strips, zero-copy, the installer itself, the user's OBS 33.1.0.

**User report, 22 December 2026:** tried in their own OBS 33.1.0-beta1 and working. Reported, not measured.

---

## Session 25 · 22-23 December 2026 (overnight 2, user away) · Dock tests, app fixes, Linux and macOS builds

**Intended outcome:** run `records/overnight/2026-12-22/PLAN.md`: the open dock tests, small app fixes, a portable engine, the module on Linux and macOS, and an install test in CI. Pins unchanged; CI uses `macos-15`.

**Built:** wave 1 `port-engine`, `app-fixes`, `dock-tests`; wave 2 `port-obs`, `release-ci`; test-script fixes `dock-fix`. Worker notes and changed files are in `records/overnight/2026-12-22/status/`. Proposed decisions D45 and D46.

| Check | Result |
|---|---|
| `build.ps1` on the merged tree (`a961361`), Release and Debug | ctest 502/502 and 456/456 |
| CI, module on Linux | ctest 496/496; loads and renders in OBS 32.2.0 under Xvfb (llvmpipe) |
| CI, module on macOS arm64 | ctest 495 pass, 1 skipped; never loaded in OBS |
| Release dry run 51247617614 | **failed** at packaging (two source archives matched one filter); fixed, run 51266325098 green, including T70 and T71's "module loaded" on a clean runner |
| T20 in portable OBS 33.0.3 | 503 takes, 0 counted repeats (47 excused), OBS lagged 0 and skipped 0 |
| T10, T11, T24, T25 (Path R), T41, T50, T51, T65 | PASS |
| T42 OSC flood (no judge; read from the log) | 99,997 messages sent, 5,506 applied, the rest dropped by the rate limit; 0 repeats; clean exit |
| m3-smoke in 33.0.3 and 33.1.0-beta1, m6-dock, cue-preview quit | clean exit |
| T30 | FAIL, then PASS. The extra leaks were OBS's own, one per collection loaded with `--disable-missing-files-check`; the next run failed on a collection left by the first, and the script now removes it |
| T31 | PASS; projectors by hand |
| T32 | FAIL, then PASS on the same log (the judge expected `accepted`, the bus says `queued`) |
| T33 | **FAIL.** First run: script and judge errors, fixed. Re-run: two of three follows were 3.75 s after the source, one 3.29 s, a beat short |
| T35 | PASS: the dock adds 1.4 % GPU open, 0.9 % with a preview |
| Preset textures the right way up; a preset folder with non-ASCII names | PASS |
| Memory over 600 takes | levels off near 1.2 GB; the idle and no-visualizer runs are flat. Not a MilkDOBS leak |
| T80, 2 h (`hosts/night-runs/o2-final`) | **FAIL**: 97 repeats after minute 10 (session 10: 980); private memory 2119 -> 2201 MB, worst +6.2 %; video memory and handles flat; lagged 0; 1 leak |
| Packaged module through `OBS_PLUGINS_PATH` in portable 33.0.3 | **not tested**: never loaded, as in session 9, so the runner stopped its own OBS after 300 s |
| Look effects (`m5-look-targets.txt`) | first run black because the whole pack starts on a fade-to-black preset; re-run on `presets/steady` (`hosts/night-runs/o2-look`) draws every picture at the right size with no errors. Glow visible; trails, blur and kaleidoscope **not judgeable** on flat colour |
| `New-Package.ps1` to `build-night-release/package-night2` | setup `579cecc3...5bcc`, zip `fa69d84e...6af2`; the DLL is the tested one |

**T33's cause (from the log, not fixed):** the leader's bar grid moved by one beat during the run. It read bar 7 beat 1, then 30.00 s later (64 beats) bar 23 beat 2. `BeatClock` picks the downbeat again every 4 beats from bass energy with no hysteresis, and the click track has no stronger beat. The follower counts bars on the grid as it is.

**Not run:** zero-copy (T21), Linux on real hardware, T72, macOS in OBS, T36 (Narrator), the VJ session.

---

## Session 26 · 23 December 2026 · The clock holds its downbeat

**Intended outcome:** fix T33's cause from session 25 (the user asked). `core/src/BeatClock.cpp`: the downbeat moves only when another beat is more than 20 % stronger (D47). Two tests in `core/tests/BeatClockTests.cpp`; the near-equal one failed before the fix.

| Check | Result |
|---|---|
| `build.ps1`, Release and Debug | ctest 504/504 and 458/458 |
| Beat averages on `click-128.wav`, four loops (temporary print, removed) | largest over smallest 1.18 at worst, 1.08 at the end |
| T33, portable OBS 33.0.3 (`hosts/night-runs/downbeat`) | PASS, 12/12; follows at 3.756, 3.752 and 3.749 s against 3.750 |
| `New-Package.ps1` to `build-night-release/package-night3` | setup `b3274b64...aac4`, zip `a9ad99c0...b990`; the DLL is the T33 one (`99b5f595...`) |

**Not run:** other host tests on this build, CI (not pushed), real music.

---

## Session 27 · 23 December 2026 · Status table and next action (documents only)

The next action and the status table at the top now reflect sessions 25 and 26. Only `records/progress.md` changed. No build or test was run.

---

## Session 28 · 23 December 2026 · Dock feedback, macros, filters, presets in the installer

**Intended outcome:** all six steps of the [plan](plans/2026-12-23-dock-feedback.md), made from the user's notes and accepted by them. Decisions D48 to D52; D35 and D42 amended. Built on `00c9146`; committed and pushed to main afterwards, at the user's request. Pins as before; the presets and textures use MilkDAWp2's pins.

**Built**
- **Quieter dock:** tally dot, no "Armed" or "Nothing up next", muted drop zone. `RackRowWidget`, `DockWidgets`, `RackModel`.
- **Macros:** `.milk` is converted in memory while it is prepared; names, values and defaults follow each preset; `.milkdobs`. `PresetFile`, `StripDirector`, `VisualizerSource`, new key `macro_preset`.
- **OBS 33 plugin layout:** `New-Package.ps1`, `MilkDOBS.iss`, the CMake stage. The installer refuses an older OBS.
- **Filters:** `PresetFilter`, `Playlist::setFilter`, `LibraryStore::choose`; keys `filter_text`, `filter_show`, `tag_filter`. "Weighted" now uses the ratings.
- **About a preset:** `PresetInfoPopover`, in place of the heart and stars under More.
- **Presets:** `New-PresetPack.ps1`, `mdo-convert`, `presets/MilkDOBS Originals`, the installer's option and folder page, `presets-folder.txt`, `release.yml`, `Test-Install.ps1`. A new source opens on a preset that shows something; the pack's first is black.

| Check | Result |
|---|---|
| `build.ps1`-equivalent, Release and Debug, `MILKDOBS_TEST_PROJECTM_DLL` set | ctest 526 and 475 passed, 1 skipped each (the pack test, run by itself below) |
| Preparing every preset of the pack | 9,741, all with macros; `.milk` original: mean 0.54 ms, worst 4.49 ms; `.milkdobs`: mean 0.96 ms, worst 8.13 ms (another run, with other work on the PC) |
| Pack against MilkDAWp2's local `Cream of the CrAWp` | 9,728 presets, `LICENSE.md` and `README.md` identical byte for byte; the 13 originals differ in comments, titles and tags only |
| Macros in portable 33.0.3 (`f28-macros`) | a `.milk` follows its knobs and starts as the original looks |
| 52 filtered picks in portable 33.0.3 (`f28-filter`): 25 Next by tag, 15 Random and 12 auto by word | 52 match; nothing matching: auto and Next change nothing; 0 repeats |
| Favourite through the popover (`f28-info`) | stored, and seen by the library |
| New source without a folder, 33.0.3 and 33.1.0-beta1 (`f28-new-*`, `f28-open`) | starts with `presets-folder.txt`'s folder, plays from it, saves it; clean exit |
| Storm of 25 takes, 1 minute, portable 33.0.3 | 11 repeats (20 and 21 in two runs of earlier builds); no regression seen. Not a T20 |
| Installer variant (own AppId, no admin, no registry entry, all paths in `hosts/`), silent | with presets, without, too long a path (refused), another folder with an `é`: as expected; uninstall leaves only the user's own file |
| `New-Package.ps1` to `build-night-release/package-28` | setup `72f59d0a...8d79` (10.1 MB with the presets), zip `9267272a...ff0a`, presets zip `1e82371e...a1a7` (36 MB); the DLL is the one run in OBS |

**Found:** `GlContext: decks come and go on their own threads` failed once in Debug, then 3 times in 73 beside other GPU tests, and never in 12 runs alone. The driver refuses a shared context now and then (`0xC00710DD`) while many are made at once. The engine code is unchanged, so it is not new. A source that meets it says so and retries. The test now prints the reason; its limit is unchanged.

**Slip:** old test screenshots (`*.png`) in `hosts/obs-33.0.3-m3/captures/` were deleted without looking at them first. They were in the ignored test folder.

**Not run:** a full T20; T70 with the presets (needs a CI runner); the real installer on any PC; the word "Legacy" in OBS's plugin manager; loading the original when a converted preset does not compile (`retryPlain`) in a host; Narrator on the popover; Linux and macOS builds of these changes.

---

## Session 29 · 23 December 2026 · DAW-style knobs, tag boxes that narrow while typing

**Intended outcome:** two refinements the user asked for after trying session 28 ("All the new functionality seems to be working well"). Decision D53. Session 28 was committed and pushed to main first (`0d788ee`).

**Built**
- **Knobs** (`ResetDial`): hold and drag up or down, 150 px for the whole range, a tenth with Shift; Ctrl+click resets. A click alone changes nothing. A take, or the knob going off, ends the drag.
- **Tag boxes** (`PickBox`, in the row's filters and in the library): the list shortens while one types; Enter or a click chooses, Esc or leaving it puts the old tag back. The refresh timer leaves the box alone meanwhile, and Enter and digits do not reach the rack.

| Check | Result |
|---|---|
| Release and Debug builds, full ctest, projectM set | 527 and 476 tests; all passed except the pack test, skipped in both; two new cases in `RackWidgetTests`, one in `LibraryWidgetTests` |
| Portable OBS 33.0.3 (`f29-dock`), test hooks | dock opens, knob and tag set through the hooks, clean exit |
| `New-Package.ps1` to `build-night-release/package-29` | setup `84668870...0af0`, zip `60b36817...4077`, T71 static pass |

**Not run:** dragging and typing by hand in OBS. The tests hand the events to the widgets; no input is sent to the desktop. The gates left open in session 28 are still open.

---

## Session 30 · 23 December 2026 · CI green again on Linux and macOS (compile errors in tests)

**Intended outcome:** repair the `ci` workflow, red on `main` since `0d788ee`.

**Cause:** session 28 was built with MSVC only. GCC and Clang (`-Wextra -Werror`) refused two things in the tests:
- `PresetFilter{"geiss"}` and `PresetInfo` values such as `{5}` left `tag` and `tags` without an initialiser. Both members now have a default one (`{}`); nothing else about them changes.
- `keyboardRoute` in `RackWidgetTests` had no case for the four `Filter*` actions. The T36 test that should have caught this stopped at `Favourite`; it now goes to `kLastRackAction`, so it also checks the filters' keyboard routes.

The red run of `00c9146` was something else: GitHub had no macOS runner for the job.

**Changed:** `core/include/milkdobs/core/LibraryModel.h`, `core/include/milkdobs/core/PresetMetadata.h`, `obs/tests/dock/RackWidgetTests.cpp`.

| Check | Result |
|---|---|
| `build.ps1 -NoTest`, Release and Debug | built |
| ctest per folder, projectM set, Release and Debug | 527 and 476 tests; all passed except the pack test, skipped in both |
| GCC 11.4 in WSL, `-fsyntax-only` with CI's warning flags, core and OBS logic with their tests | the old headers give CI's 33 and 3 errors, the new ones none. `Version.cpp` was not checked (it needs CMake's defines) |

**First run after the push** ([51408895021](https://github.com/Blue-Kachina/MilkDOBS/actions/runs/51408895021), `4a8ca0f`): Windows and macOS green, macOS with its package. Linux built and every test that ran passed, but the job failed on its rule that nothing may skip there: the pack test of session 28 skips without `MILKDOBS_TEST_PACK`. `ci.yml` now gives it the 13 originals in `presets/` on Linux and macOS. The rule is unchanged. This is a check that the test works there, not a timing of the whole pack.

**Second run** ([51410514328](https://github.com/Blue-Kachina/MilkDOBS/actions/runs/51410514328), `959d785`): Windows green; Linux green to the end: 521 of 521 tests with none skipped, T71 static, and the smoke test in OBS.

**Not run:** macOS on `959d785`. GitHub had no runner for it, twice (15 minutes each, no step started). It was green on `4a8ca0f`; since then only the pack test was added there. Next: `gh run rerun 51410514328 --failed`.

---

## Session 31 · 23 December 2026 · Header with logo, sides and badges; filters open the library

**Intended outcome:** the dock refinements the user asked for. Decision D54.

**Built**
- **Bus first:** `master_side` (`any`, `a`, `b`) in the ControlBus, websocket (`side`, `on_side_a`, `on_side_b`), OSC and the collection's settings. A collection saved before this has no value and loads as `any`.
- **Header:** the logo (pictures in `obs/src/dock/images`, compiled in), one "On air only" button, A and B, badges, a ⋮ icon. The line below says "Showing 2 of 4": the rows shown, not what the transport reaches.
- **Sliders:** a centre mark on the crossfader; Ctrl+click or Delete resets it to the centre and Fade to 100%.
- **Library:** opened by a row's Filters with the same filters; Clear; badges; wider group buttons. Below about 410 px the words "Group by" give way to the names.

| Check | Result |
|---|---|
| `build.ps1`, Release and Debug, with ctest | 529 and 478 tests, none failed; the pack test skipped |
| GCC 11.4 in WSL, `-fsyntax-only`, the changed core files and their tests except `RackWidgetTests` and `LibraryWidgetTests` (Qt) | no errors; run before the last wording change, which touched no core file |
| `New-Package.ps1` to `build-night-release/package-30` | setup `7fe5b5f6...eb9f`, zip `ecf3db4d...789a`; the DLL is the tested one |
| Portable OBS 33.0.3 with that DLL: `m6-header.txt`, then `m6-header-reopen.txt` | side A hides the B source (the one expected "FAILED" press) and the master skips it; Filters shows the same 2 of 6 presets; Clear shows 6; the side is back after a restart. Clean exits, OBS's own 1 leak |

**Not run:** CI (Linux and macOS) on this code, `ws-client.py` with its new keys, Narrator, and a mouse on the real docks: Ctrl+click is tested with events sent to the widgets.

---

## Session 32 · 23 December 2026 · The logo as the header, and filters above the rows

**Intended outcome:** a better place and look for the header's filters, and the logo's word filling the header. Decision D55; it replaces the header of session 31.

**Built**
- **Logo:** first drawn behind the whole dock (`package-31`). The user did not want it behind the rows, so `LogoBanner` now crops it to a band around the word, white on black, at 1.08 times the dock's width (400 to 460 px). One picture (`logo-word.png`) replaces the four small ones.
- **Filters:** `A | Both | B` and `On air` on a line above the rows, without badges. `On air` now hides rows as the sides do (`RackList::setMaster`). "Show all" appears when nothing is left.

| Check | Result |
|---|---|
| `build.ps1`, Release and Debug, with ctest | 529 and 478 tests, none failed; the pack test skipped |
| GCC 11.4 in WSL, `-fsyntax-only`, the changed core files and their tests (not the Qt ones) | no errors; no core file changed after it |
| Portable OBS 33.0.3: `m6-header.txt`, `m6-header-reopen.txt` | as expected, clean exits, OBS's own 1 leak; pictures looked at |
| T30 in the same OBS, as its script turns on `On air` | PASS, 0 leaks; run with `package-31`, before the crop |
| `New-Package.ps1` to `build-night-release/package-32` | setup `2aa572cd...601f`, zip `179db7df...29a9`; the DLL is the one run in OBS |

**Not run:** CI, a light theme, and a person's hands on the docks.

---

## Session 33 · 23 December 2026 · Cards that fill the dock

**Intended outcome:** the user's six changes to the cards and the transport. Decision D56.

**Built**
- **Width:** the buttons, the cue panel and the open row have no largest width any more. Before this they stopped at about 540 px. Nothing was cut off at any width in the tests; it only stayed small.
- **Side tag:** `sideTag()` makes the image and `SourceDisplay` draws it into the thumbnail, since no widget can lie over an `obs_display`. A label shows it while there is no live picture.
- **Row:** ⓘ is a muted disc on the line of the preset's name, under the tally; Hold is the pause icon.
- **Transport:** the PANIC button is gone, its action is not; the buttons are in the middle.

**Found in OBS, not by the tests:** the label, shown beside the native picture, became a native window itself and lay over it as an empty box. It is hidden now while there is a picture, and a test checks that.

| Check | Result |
|---|---|
| `build.ps1`, Release and Debug, with ctest | 529 and 478 tests, none failed; the pack test skipped. One mistake in a new test was corrected after the package was built; no product code changed |
| Portable OBS 33.0.3: `m6-cards.txt`, `m6-header.txt`, `m6-header-reopen.txt` | as expected, clean exits, OBS's own 1 leak. The window itself was captured, with the thumbnails: the tags are there from the first frame, and after hiding and showing the dock |
| T30 in the same OBS, 12 sources | PASS |
| `New-Package.ps1` to `build-night-release/package-33` | setup `cd8d506d...bf2f`, zip `8f3427db...8cfd`; the DLL is the one run in OBS |

**Not run:** CI (`SourceDisplay` changed for Linux and macOS too), T35 with the tag, `m6-dock.txt` after its PANIC line became a hotkey, a light theme, a scaled screen.

---

## Session 34 · 23 December 2026 · The subject of the camera, and 18 presets that play with it

**Intended outcome:** originals in which the subject of the camera takes the place of MilkDrop's lines and shapes. Decision D57.

**Built**
- **The cut-out was thrown away before:** the capture was cleared to opaque black, so a background-removal or chroma-key filter left no trace a preset could read. It now starts from nothing; red, green and blue are unchanged.
- **`sampler_subject`:** the texture input with the subject as its alpha. `core::SubjectMatte` guesses it when the picture is opaque. The deck does this work only for a preset that names it.
- **18 presets**, tag `subject`, each with macros and beat variables; listed in the originals' README.
- **`mdo-bench --mode shots`:** `--input performer|cutout` draws a dancing figure for the texture input; `--film-step`, `--frames`, and the render time.

**Found on the way:** projectM replaces a shader that does not compile by a stock one and says so only in its log. Six of the first drafts had that (`lum` and `mid` are MilkDrop's own names). The `[originals]` test now loads all 31 originals and fails on it; checked with a preset broken on purpose.

| Check | Result |
|---|---|
| `build.ps1` Release and Debug; ctest with the projectM and pack variables set | 539 and 488 tests, none failed, none skipped |
| GCC in WSL, `-fsyntax-only -Werror`, `SubjectMatte.cpp` and its tests | no errors; the engine's changed files were not checked with it |
| Pictures of all 18 with a cut-out and with an opaque room; every macro at its lowest and at its highest | looked at; no shader errors |
| Render time, 1080p, 80 frames each, RTX 4070 Ti SUPER, CPU and GPU together | p50 0.5 to 0.8 ms; p99 under 1.6 ms but for Liquid Chrome 4.2 and Meltdown 6.0, not looked into. The guess adds 0.86 ms on the CPU |
| Portable OBS 33.0.3 (`obs-33.0.3-m3`) with this DLL: `subject-alpha.ps1`, `app-fixes-texture.ps1` | PASS, PASS |
| `New-PresetPack.ps1`, `New-Package.ps1` to `build-night-release/package-34` | 9,759 presets, 31 originals; setup `88b02d50...1d1e`, zip `2da726b8...bc7a`; the DLL is the one run in OBS |

**Not run:** a real camera or a real background-removal filter (the figure is drawn, and the OBS test uses a see-through video); T20 and T21 with these presets; CI. The guess has only seen drawn rooms.

---

## Session 35 · 24 December 2026 · 24 more originals that hear every note, and one MilkDOBS inside another

**Intended outcome:** more presets like those of session 34, as reactive as the best MilkDrop ones, and good for the picture of another MilkDOBS. Decision D58.

**Built**
- **24 presets, 55 in all:** 19 with the subject, 5 "worlds" (tag `world`) for a whole picture. The originals' README lists them.
- **The spectrum in a shader:** two custom waves write spectrum and waveform into the lowest rows of the feedback picture. `spec(f)` and `wav(t)` read them. Plain MilkDrop, no change to projectM.
- **`SubjectMatte::fromLight`:** when the texture source is a MilkDOBS, what shines in its picture is the subject.
- **`mdo-bench --mode shots`:** `--input <film>`, `--input light:<film>`, `--film-from N`.
- **`run-portable.ps1 -ChainPresets`** and `chain.ps1`.

**Found on the way**
- `uv` cannot be the name of a shader function's parameter; the whole shader is then replaced by a stock one.
- Kicks went from black to a full bright picture in one frame. They now rise over a few frames. Largest change between two frames in Voxel Dancer: 119 of 255 before, 21 after (mean of a 160 x 90 grey picture).
- **`timestamp index: contention` failed once** beside a build. The writer was done before the reader's first look (`queries > 0`; never a torn packet; 173 failures in 304 starved runs). The writer now waits for the reader: 168 of 168 pass in the same conditions. No product code changed.
- **`GlContext: decks come and go` failed once** in Debug with the driver's `0xC00710DD` known from an earlier session, then once in 69 runs alone. The earlier note says never alone; that is no longer so. Not fixed.

| Check | Result |
|---|---|
| ctest, Release | 540 tests: none failed in the last run; the pack test run by itself, passed |
| ctest, Debug | 489 tests: `GlContext: decks come and go` failed as above, the others passed; the pack test run by itself, passed |
| GCC in WSL, `-fsyntax-only -Werror`, `SubjectMatte.cpp` and the two changed core tests | no errors; the engine's and OBS files were not checked with it |
| Pictures of all 24: a cut-out dancer in the groove, the breakdown and the drop of a made-up song; an opaque room; 9:16; every macro at its lowest and highest | looked at; three faults found and corrected (Ripple Tank grew without end at 540 lines, Voxel Dancer's camera left the scene, Supernova went black) |
| Ten of them with Prism's picture as the input | looked at |
| Render time, 1080p, 12 of the heaviest, one at a time, RTX 4070 Ti SUPER | p50 0.8 to 2.1 ms, p99 1.1 to 2.6 ms. Shatter is the slowest |
| Portable OBS 33.0.3 with this DLL: `chain.ps1` (the feeding source hidden), `subject-alpha.ps1`, `app-fixes-texture.ps1` | PASS, PASS, PASS |
| The same OBS, Ringworld fed by a hidden Prism, 1080p60, about 6 s | the picture is right; frame p50 1.9 and 2.0 ms, p99 2.4 and 2.8 ms; no late ticks; Prism's deck had one 57.6 ms frame and 2 skipped ticks, not looked into |
| `New-PresetPack.ps1`, `New-Package.ps1` to `build-night-release/package-35` | 9,783 presets, 55 originals; setup `4e531bf0...0c43`, zip `30f5460f...efc6`; the DLL is the one run in OBS |

**Not run:** a real camera, or real music; 22 of the 24 new presets inside OBS (their pictures come from `mdo-bench`, the same engine); T20 and T21 with these presets or with two chained sources; CI.

---

## Session 36 · 24 December 2026 · Two docks with one header, and headings that sort

**Intended outcome:** the user's changes to both docks. Decision D59.

**Built**
- **Settings in the open row:** the interval beside Auto (bars or seconds, whichever the mode uses) and the preset texture source under Audio. Both setting keys existed; the bus actions `IntervalBars`, `IntervalSeconds` and `TextureInput` are new.
- **Header:** the library has the logo and the menu with "Floating window"; both docks have an × while they float. `DockPlacement` has the code that both use.
- **Sorting:** clickable headings in place of the drop-down (`LibraryHeadings`), both ways round (`LibraryQuery::reversed`). Stars and times are columns under them.

| Check | Result |
|---|---|
| `build.ps1` Release and Debug, with ctest | 540 and 489 tests, none failed; the pack test skipped there, and passed by itself in both with `MILKDOBS_TEST_PACK` on our 55 originals |
| GCC in WSL, `-fsyntax-only -Werror`, `RackModel.cpp`, `LibraryModel.cpp` | no errors; the docks were not checked with it |
| Portable OBS 33.0.3, `m6-docks.txt` | every step done, clean exit, OBS's own 1 leak. The library docked, floated, closed and came back; the interval and the texture source were in the saved collection |
| The same OBS, `m6-library.txt` on our originals | the new sort steps done, clean exit. Its steps `library.row3` and `library.cue` FAILED: it searches for "geiss", which that folder does not have. Not run again with the whole pack |
| Pictures of both docks, from the tests and from OBS | looked at |
| `New-Package.ps1` to `build-night-release/package-36`, with `-ContentDir build-night-release/pc35` | T71 static PASS; 9,783 presets, 55 originals; setup `41facf76...23df`, zip `be55e124...7694`; the DLL is the one run in OBS. `build-night-release/content` is out of date (no new originals): do not package from it |

`run-portable.ps1` now sets `WarnedAboutClosingDocks`: OBS shows a message box the first time a dock is closed.

**Not run:** a mouse by hand, OBS with locked docks, a light theme, a scaled screen, CI, the installer itself.

---

## Session 37 · 31 December 2026 · Design for macro drift

**Intended outcome:** a design, with no code, for an option that moves a preset's macros a little on the beat. Decision D60 (proposed).

- **Changed:** [08](../docs/08-audio-timing.md) "Macro drift" and the D60 row in [01](../docs/01-product.md).
- **Checked:** the design against the code that reads, loads and saves macros, and the beat clock's fields. No build, test or OBS run.
- **Next:** the user reviews the design, then tries it by eye before the defaults are fixed.

---

## Session 38 · 31 December 2026 · Macro drift built

**Intended outcome:** D60 as designed in session 37, with core tests. Built on `44805b6` with the uncommitted dock work of session 36 in the tree; both were committed together and pushed to main afterwards, at the user's request. Pins unchanged.

**Built:** `core/MacroDrift.{h,cpp}`; the settings `macro_drift` and `macro_drift_every`; one `MacroDrift` per deck in `VisualizerSource`; both settings in the properties; a Drift slider and list under the controller's macro knobs. One departure from the design: a newly loaded preset does not wait two bars ([08](../docs/08-audio-timing.md), rule 4).

| Check | Result |
|---|---|
| `build.ps1` Release, with ctest | 551 tests, none failed; the pack test skipped |
| `build.ps1` Debug, with ctest | 500 tests, none failed; the pack test skipped |
| GCC in WSL, `-fsyntax-only -Werror`, `MacroDrift.cpp` | no errors |
| Portable OBS 33.0.3, `m6-drift.txt` | every dock step done, repeats 0, clean exit, 1 leak as before. Red of the test preset: 127 three times with drift off; 153, 159, 128, 187, 96 with it on; 127 after it was set to 0 |
| `New-Package.ps1` to `build-night-release/package-37`, with `-ContentDir build-night-release/pc35` | T71 static PASS; setup `0f839bf4...0bad`, zip `8b099397...7ca5`; the DLL is the one run in OBS. Not installed |

**Not run:** T20 with drift on, real music, a look by eye, CI, the installer itself.

**Verdict (31 December 2026, after the package):** the user said "Looks good", so the defaults stay (off, `bar`, reach 0.25). The settings, presets and music tried were not recorded.

**Next:** whether `beat` stays and whether any control needs an opt-out are still open; so are T20 with drift on and CI.

---

## Session 39 · 31 December 2026 · The Linux smoke test's black pictures

**Found:** CI's Linux job failed "the picture" on `44805b6` and `2b1fd8c`: both screenshots black, every other check passed. `44805b6` added `obs/tests/host/presets/chain`, which sorts first, so the smoke test's take went to `clap/flash-on-beat.milk` instead of `colour/quadrants.milk`.

**Changed:** `packaging/linux/smoke-test.sh` copies those two presets into a folder of its own. Checked with `bash -n` only; there is no OBS in WSL here, so the next CI run is the test. Committed and pushed to main at the user's request.

The macOS job of `2b1fd8c` did not run: GitHub gave it no runner.

---

### Add an entry for each implementation session

- Date, milestone and intended outcome.
- MilkDAWp2 reference commit, and the OBS, projectM and Qt pins in use.
- Files changed and decisions amended (with IDs).
- Commands run and their exit status. Artifacts and links to trials.
- Checks passed, failed and unavailable, with the exact blocker.
- The first issue to tackle next, and the command that reproduces it.
