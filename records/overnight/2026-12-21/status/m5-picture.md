# m5-picture
State: ready (implemented; no OBS run yet)
Updated: 2026-12-21 23:15   Branch: overnight/m5-picture   Last commit: 974cadc (compiles: yes, ctest: Release 384/384, Debug 365/365)
Next action: none for a worker. The orchestrator merges, stages and runs the three host tests below.
## Steps
- [x] Checked session 7: the D27 gain reached the picture and each source had a snapshot; not rebuilt
- [x] core: masterSnapshot(MasterState, ClockView, now), MasterState::leader; Runtime::masterSnapshot(nowNs) for GetMaster/GetClock (m5-remote can use it)
- [x] core: pictureLevel(fade, gain, dark), now used by video_render; T34 levels at 100% and 80%, neither side unchanged, stored Fade never written (bus + StripDirector in ControlBusTests)
- [x] Review finding 2: deck textures in tryBuildDecks, status texture in the constructor, look targets in Compositor::prepare() (worker, before the look is published). No create call is left in video_render
- [x] Host scripts and extra "stats" output
## Commands run and results
- build.ps1 -Tree <worktree>: 384/384 on 974cadc. With -Config Debug: 365/365 (Debug does not build the OBS module)
## Host tests for the orchestrator (exact command, duration, pass rule)
After staging. Common: $c = @{ Obs='D:\Dev\Hobby\MilkDOBS\hosts\obs-33.0.3-m3'; Wav='D:\Dev\Hobby\MilkDOBS\hosts\m3-runs\click-128.wav'; TimeoutSeconds=180 }; $t='<merged tree>\obs\tests\host'; $o='D:\Dev\Hobby\MilkDOBS\hosts\m3-runs'
1. T34 levels, 2 strips, ~40 s: & $t\run-portable.ps1 @c -Script $t\m5-crossfade-levels.txt -Presets $t\presets\steady -SecondWav $c.Wav -Out $o\n-m5-levels
   Pass: the fade/picture_level table in the script's header; then "leader clock beat=1", bpm about 128, and a later bar in the last block.
2. T34 picture, 1 source, ~50 s: & $t\run-portable.ps1 @c -Script $t\m6-crossfade.txt -Presets $t\presets\steady -Out $o\n-m6-crossfade
   Pass: screenshots (hosts\obs-33.0.3-m3\captures) grey 204, 175, 0, 204, then 185, 158, 185 (+-1); fade=0.8000 in all three stats blocks.
3. Finding 2, 1 source, ~50 s: & $t\run-portable.ps1 @c -Script $t\m5-look-targets.txt -Presets 'D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop' -Out $o\n-m5-look
   Pass: rule in the script's header (pictures with effects before and after two size changes, no "could not" line, clean exit).
Then the usual T20 smoke: repeats must not rise.
## Decisions and doc changes to apply
- The master snapshot is composed when asked, not kept in a seqlock: never stale, no writer thread needed, works with no strip. Cost: two short locks, so not for the render path or a bus sink.
- docs/07 "State of the code": remove the two bullets "crossfade and group ... no source changes its picture" (stale since session 7) and "the published master snapshot". Say the snapshot also has the beat phase and beats per bar; bar and beat_in_bar count from 0.
- docs/05: look targets are made when an effect is first turned on and kept until the source goes (about 41 MB at 1080p with trails; none with a neutral look). Same as before, only made elsewhere.
- progress.md: review finding 2 fixed (host check pending).
## Not done or not verified
- Nothing here has run in OBS: no frame, screenshot or timing has been seen.
- The worker holds OBS's graphics lock while it creates textures (deck build, resize, first use of an effect), so OBS's graphics thread can still wait for that moment. Not measured.
- The dock still reads leaderClock() + master() itself; it could use Runtime::masterSnapshot(). Left for the dock's owner.
- StripSnapshot.bar is the bar of the NEXT beat, so it runs one ahead during a bar's last beat; the master snapshot's bar does not. Not changed (StripDirector::fillSnapshot).
- Files changed outside my list: obs/src/TestHook.cpp (one log line), obs/src/logic/AdapterLogic.* (lookTargetsFor), obs/tests/AdapterLogicTests.cpp, core/tests/ControlBusTests.cpp, obs/tests/host/{m6-crossfade,m5-crossfade-levels,m5-look-targets}.txt
