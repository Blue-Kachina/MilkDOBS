# port-engine
State: ready
Updated: 2026-12-23 00:17   Branch: overnight2/port-engine (pushed)   Last commit: 0061214 (compiles: yes, ctest Windows: Release 491/491, Debug 453/453)
Next action: none here. Review and merge; then the two host tests below.
## Steps
- [x] platform split, Windows code moved, not changed  - [x] Linux: EGL surfaceless  - [x] macOS: CGL  - [x] ci.yml: ubuntu-24.04 and macos-15
## Commands run and results
- build.ps1 -Tree build-ws/port-engine [-Config Debug]: all pass on the last commit, with the real projectM and GPU.
- CI, 3 rounds; the last is all green: https://github.com/Blue-Kachina/MilkDOBS/actions/runs/51252783218
  - Linux 448/448, none skipped (GL 4.5, llvmpipe, patched projectM). A skip fails this job.
  - macOS 447/448 pass, 1 skipped (GL 4.1, Apple Software Renderer, patched projectM): its GL_TIMESTAMP is always 0.
  - Windows Release and Debug pass; their GL tests skip as before (that runner has no GL 3.3).
  - With projectM cached, Linux and macOS take about 2 min each.
- Core and engine also compiled with g++ 11 in the existing WSL (nothing installed), and Clang diagnostics are clean.
## Host tests for the orchestrator (staging the module into a portable OBS is yours)
From obs/tests/host/README.md, with its Run helper; the engine's Windows files moved, so check them in OBS once:
1. Run m3-smoke.txt port-engine : pass rule as in the README.
2. The T24 loop of README line 42 (6 x 50 s): pass rule as in the README.
## Decisions and doc changes to apply
- docs/09 "Toolchain and CI": macos-14 -> macos-15. GitHub refused macos-14: "configuration 'macos-14-arm64-us-default' is not supported".
- docs/09 "GL contexts", Linux: the session's EGL display first, Mesa's surfaceless platform second; never eglTerminate.
- docs/09 "GL loading": there is no glad; GlApi has one lookup per OS (wgl/egl GetProcAddress, dlsym).
- docs/09, macOS: minimum 13.3 (std::to_chars for double).
- docs/04 or 09: macOS has no GPU clock, so gpuMs is -1 ("not measured") there. Anything that needs GPU time has none.
- Open: thread priorities do nothing on Linux and macOS (Linux does not let a user raise one again after lowering it).
- Idea, not done: paths-ignore records/** in ci.yml, since commits that only change records run every job.
## Files changed outside my list
- core/: ParseDouble.h (Apple's libc++ has no from_chars for double), ControlBus.h/.cpp, LibraryModel.h, RemoteJson.h/.cpp,
  OscInput.cpp, SettingsSchema.cpp, CMakeLists: what GCC and Clang reject. Same behaviour on Windows.
- core/tests: ParseDoubleTests (new), BoundaryTests (one &), StripDirectorTests: its contention case needed luck for its one
  take (0 takes in one Linux run). Invariants unchanged; a cue and a take after the storm must now work.
- engine tests: DeckTests run() ticks again after a throttled tick. A test that compares two GPU times skips without a GPU clock.
- tools/package/triplets: x64-linux-dynamic, arm64-osx-dynamic (release only).
- ci.yml also: a newer push cancels the older run of the same branch, except on main.
## Not done or not verified
- Nobody has seen this in OBS: not on Windows after the move, not on Linux, not on macOS. No real Linux or Mac GPU either.
- The EGL path on a real X11 or Wayland session, and with NVIDIA's driver, is untested. CI covers the headless case only.
- mdo-probe and mdo-bench still build on Windows only.
