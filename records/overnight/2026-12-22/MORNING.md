# Overnight run 2: morning report

## Before you do anything
- **T20 passed** on the final build (503 takes, 0 counted repeats, OBS lagged 0 frames), so by the plan `overnight2/main` is fit to merge. `main` was not touched, nothing was tagged or published.
- New package: `build-night-release/package-night2/MilkDOBS-0.1.0-dev-windows-x64-setup.exe` (and the zip beside it). Its DLL is the tested one.

## What works now
- The open dock tests: T30, T31 (projectors by hand), T32, T35 (+1.4 % GPU). Preset textures are the right way up, and a preset folder with non-ASCII names loads.
- The app fixes and the portable engine.
- The module **builds on Linux and macOS** in CI. On Linux it also loads and draws in OBS 32.2.0 under a virtual display with software GL. **macOS has never been loaded in OBS.**
- A release dry run is green, including an install, reinstall and uninstall of the package on a clean runner.
- README is now the front page of a working plugin, the user guide covers the docks, and there is a [support matrix](../../../docs/14-support-matrix.md).
- Memory over 600 takes levels off near 1.2 GB: not a MilkDOBS leak.

## What failed
- **T80 soak (2 h): still fails**, but far better. 97 repeated frames after minute 10 (last run: 980), video memory and handles flat, OBS lagged 0. Private memory drifts up: 2119 MB at minute 10, 2201 MB at minute 120, worst sample +6.2 % against a limit of 2 %.
- **T33, one check of twelve.** A follower copied a preset 3.29 s after its source instead of 3.75 s. The leader's bar grid moved by one beat during the run: the downbeat is picked again every 4 beats with nothing to stop it flipping, and the test's click track has no stronger beat. On real music this may show as a quantized take landing a beat early or late once in a while. Not changed.

## Not shown either way
- **The packaged folder has not been loaded by OBS on this machine.** Portable OBS never picked it up from `OBS_PLUGINS_PATH` (same on 21 December). The release dry run does load it, on a clean runner. Check it when you install.
- **Look effects.** With the steady presets every picture is drawn, at the right size, and glow changes it. They are flat colour, so trails, blur and kaleidoscope cannot be seen: judge those on real presets. (A first run was all black only because the pack's first preset fades to black.)

## Not run
Zero-copy (T21), Linux on real hardware, T72 (Flatpak), macOS in OBS, the second half of T71, T36 (Narrator), your VJ session, AMD and Intel GPUs. Left out on purpose: smoother playback (D38), zero-copy on Linux and macOS, M9 options.

## Decisions waiting for you
- **D45** (proposed): `ListPresets` returns stored tags only; `lastPrepareMs` counts since OBS started; frame traces only in test runs.
- **D46** (proposed): Linux and macOS are readback only, macOS from 13.3, built on `macos-15`; thread priorities do nothing there.
- **Downbeat:** should the clock keep its downbeat unless another beat is clearly stronger? I recommend yes; it is the cause of the T33 failure.
- A new scene collection inherits the tap leader and the controller hotkeys. Should it?
- T32's text mentions a "slip together" switch that does not exist. Build it, or drop it from docs/11?
- Before publishing Linux or macOS packages: `THIRD_PARTY_NOTICES.md` names only the Windows files.
- CI's `engine` job is now called `posix`. Change any branch protection that names the old one.

## Your part
1. Merge `overnight2/main`.
2. Install the new package over your current one, and check that your scene collection opens as you left it.
3. Play a 20-minute set with the docks and fill in the [trial form](../../trial-template.md). Apart from Narrator, this is the last thing M6 needs.
4. Turn on each look effect on a preset with detail and say which are wrong. Last night's flat-colour pictures are in `hosts/night-runs/o2-look/look`.
5. Try the dock with Narrator for a few minutes (T36).
