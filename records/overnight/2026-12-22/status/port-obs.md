# port-obs
State: ready
Updated: 2026-12-23   Branch: overnight2/port-obs (pushed)   Last commit: d03ea78 (compiles: yes; Windows ctest Release 502/502, Debug 456/456)
Next action: none for the worker. Orchestrator: review the files outside my list, run the host tests below, merge.
## Steps
- [x] Windows parts split off (OsSupport), Qt status card, OSC sockets, X11/Wayland/macOS window handles, library names and paths
- [x] CI builds and packages the module on Linux and macOS; OBS smoke test on Linux; Flatpak extension manifest
## Commands run and results
- build.ps1 on d03ea78: Release 502/502, Debug 456/456. WSL g++ 11 syntax check with -Werror: clean before round 1, not repeated.
- CI, 4 pushes: 51261253185, 51263913323, 51266600431, 51267588314. The last is green (macOS on attempt 2: GitHub twice gave it no runner).
- Linux (ubuntu-24.04, d03ea78): ctest 496/496 on llvmpipe; T71 static PASS; tarball. Smoke test PASS: OBS 32.2.0 (PPA) under Xvfb,
  llvmpipe. Module and the packaged projectM load, LIVE by readback, a take, right colours in source and program screenshots,
  controller and library docks open, live pictures in the dock, OSC, clean exit, 1 leak (also 1 without the module).
- macOS (macos-15 arm64, d03ea78): ctest 495 pass, 1 skipped (FramePublisher retired-frame test, no.441), otool check PASS,
  ad-hoc signed .plugin zip. NEVER LOADED IN OBS: untested on hardware.
- Flatpak: built once in CI (round 3, e47500d). Never installed or loaded. Afterwards I added `/share/glm` to its cleanup list; not rebuilt.
  To rebuild: put `[flatpak]` in the head commit's message.
## Host tests for the orchestrator (Windows; README variables; none were run)
The Windows code for thread/resource counts, closing OBS, the module folder and environment variables moved to OsSupport.Windows.cpp.
- Stage the module, then `Run m3-smoke.txt po-m3`, `Run m5-osc.txt po-osc`, `Run m6-dock.txt po-dock`, `Run m6-cue-preview-quit.txt po-quit`
  Pass: as before the merge; clean exit; `test: resources` lines still have real numbers; leaks not above the usual 1.
## Changed outside my file list
- obs/src: Runtime.cpp, VisualizerSource.cpp, WebsocketVendor.cpp, CuePreviewSource.cpp, OscServer.cpp, logic/AdapterLogic.{h,cpp},
  dock/LibraryDock.List.h (1 line), dock/RackWidget.cpp (1 line; dock-fix may touch it). New: OsSupport.*, StatusImage.Qt.cpp, logic/AtomicPointer.h
- obs/tests: AdapterLogicTests (per-OS names, Windows ones same), new AtomicPointerTests, StatusImageTests, host/linux-smoke.txt
- Two existing tests changed. LibraryStoreTests: the folder "two above" is now one it makes, since under /tmp the name was empty
  and matched everything; same expectation. LibraryDockTests: on macOS only, offscreen + Fusion; it crashed there with the default
  platform and style (cause inferred, no backtrace taken).
- packaging/get-obs-sdk.sh, packaging/stage-data.sh
## Decisions and doc changes (docs/09, docs/11)
- SDK pin on all OSes: OBS 31.1.1; the module loads only in that OBS or newer. Ubuntu 24.04's own OBS 30 is too old.
- Linux tarball needs glibc 2.38 and GLIBCXX 3.4.32 (Ubuntu 24.04 level). Layout: ~/.config/obs-studio/plugins/milkdobs/{bin/64bit,data}.
- macOS: milkdobs.plugin with projectM in Contents/Frameworks; arm64 only. Off Windows the picture is readback only.
- Linux uses a private Qt header for the Wayland surface (Qt < 6.9). THIRD_PARTY_NOTICES still names only the Windows files.
- CI job `engine` is now `posix` (`linux-x86_64`, `macos-arm64-untested`): update any branch protection that names the old one.
- For release-ci: `projectM-visualizer-projectm-*.tar.gz` in release.yml probably also matches `projectM-visualizer-projectm-eval-*`
  (inferred from the port's REPO name). Match the REF in vcpkg-overlays/projectm/portfile.cmake. I did not edit release.yml.
## Not done or not verified
- Linux on a real GPU, in a real X11 or Wayland session; performance; T72; OBS 33 on Linux. The Wayland code has only been compiled.
- macOS: loading in OBS, docks, GL, Gatekeeper. No Intel build, Developer ID signing or notarization.
- Flatpak: running it in OBS's Flatpak; Flathub submission. Zero-copy off Windows.
