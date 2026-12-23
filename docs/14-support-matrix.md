# 14 · Support matrix

[Start](../README.md) / [User guide](12-operations.md) / [Verification](11-verification.md)

State on 23 December 2026. Only recorded results are listed; the source is the [progress record](../records/progress.md), mostly session 25. **No configuration meets the [release rule](../README.md) yet**, because the soak (T80) fails.

## Configurations

| Configuration | What has been shown | What has not |
|---|---|---|
| **Windows 11 x64, OBS 33.0.3** (portable), NVIDIA RTX 4070 Ti SUPER, readback | The reference. Switch storm, functional tests and dock tests below. | The soak passing; the docks on a trial form; a 20-minute VJ session |
| **Windows 11 x64, OBS 33.1.0-beta1** (portable), same PC | Short smoke test: loads, takes run, clean exit | Storm and soak |
| **Windows clean CI runner** (windows-2022, no GPU), OBS 33.0.3 installed | Installer: install, install over it, uninstall, with a file and registry inventory (T70). The module loads in OBS (first half of T71). | Any rendering; installing while OBS runs; loading beside another plugin with its own zlib or libpng |
| **Linux x86_64** (Ubuntu 24.04 CI), OBS 32.2.0, virtual display, software GL | Builds; unit tests pass; loads and draws, one take, both docks open, OSC, clean exit | A real GPU, a real X11 or Wayland session, performance, OBS 33 |
| **Linux Flatpak** | The extension was built once in CI | Never installed or loaded (T72) |
| **macOS arm64** (macos-15 CI) | Builds; unit tests pass (one skipped) | **Never loaded in OBS.** No Intel build, no notarization |
| **AMD and Intel GPUs** | Nothing | Everything |

Linux and macOS use readback only. The module is built against the OBS 31.1.1 SDK, so it needs that OBS or newer; no older OBS than 32.2.0 has been tried. **The Windows installer and zip need OBS 33:** they use its plugin layout (`milkdobs\milkdobs.dll`), which older versions do not look in.

**User reports, not measurements.** The author reported "Worked well in real OBS 33.1.0" (22 December 2026), and later that the transparent fader works in their OBS 33.1.0-beta1. No logs or figures were collected.

## Test results on the reference configuration

| Test ([11](11-verification.md)) | Result |
|---|---|
| T20, switch storm, one 1080p60 source, delivery slack 1 | **Pass:** 503 takes, 0 counted repeats (47 excused as heavy presets), OBS lagged 0 and skipped 0 frames |
| T10, T11, T41, T50, T51, T65 | Pass |
| T24, fallback from zero-copy; T25 on readback | Pass |
| T30 (sources and collections), T32 (take all) | Pass, each after a failed first run whose cause was in the test or left over from it |
| T31 (tally) | Automated part passes. The projector step is manual and not recorded. |
| T33 (links and follow) | Pass, all twelve checks, after the downbeat fix (D47); it failed one check before |
| T34 (crossfader) | Levels and pixels match; stacked sources match the calculated colours |
| T35 (dock cost) | Pass: the dock adds 1.4 % GPU when open, 0.9 % with a cue preview |
| T36 (keyboard and screen reader) | Widget tests pass. The Narrator pass has not been run. |
| T21, zero-copy, three sources | **Fails** (see below) |
| T80, two-hour soak | **Fails** (see below) |

**These results are from before the changes of session 28** (macros for every preset, filters, the info popover, the preset pack), except T33, which is from session 26. Since then only short runs were made, in portable OBS 33.0.3 and 33.1.0-beta1: the packaged files load, a new source plays from the installed presets, and filtered picks match. A full T20 is due before a release, and T70 has not yet run with the presets.

## Known issues

- **T80 soak fails.** Three sources for two hours: 97 repeated frames after minute 10. OBS's private memory went from 2119 to 2201 MB between minute 10 and minute 120, with the worst sample 6.2 % up against a limit of 2 %. Video memory and handles stayed flat and OBS lagged 0 frames. A separate 600-take run levelled off, and did not point to a leak in MilkDOBS.
- **T21 zero-copy fails.** `video_render` p99 was 222 to 1058 µs against a limit of 100 µs, with 4 counted repeats. Zero-copy stays experimental and off by default. It was not re-run with the latest build.
- **Look effects are not judged by eye.** Glow is visible; trails, blur and kaleidoscope cannot be seen on the flat test presets.
- **Textures beside a preset folder with a non-ASCII path** may not be found. This comes from reading the code and has not been tested. The presets themselves load.
- A new scene collection keeps the tap-tempo clock leader and the controller's master hotkeys from the previous one.
- The third-party notices name only the Windows files; this has to be fixed before Linux or macOS packages are published.
