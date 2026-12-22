# fix-soak
State: ready (implemented, not run in OBS)
Updated: 2026-12-22   Branch: overnight/fix-soak   Last commit: d2ec4bd (compiles: yes, ctest: 472/472 Release, 438/438 Debug on c9d4d45)
Next action: merge, build, stage, run the host test below
## Steps
- [x] Analyse the T80 log  - [x] FramePublisher::hasRoom + Deck.cpp  - [x] 2 regression tests  - [x] t80-short.txt, docs/04 section 5
## Host tests for the orchestrator (about 17 min; stage this branch's build first)
```powershell
$root='D:\Dev\Hobby\MilkDOBS'; $h="$root\build-ws\fix-soak\obs\tests\host"; $out="$root\hosts\night-runs\soak\t80-short"
$src='D:\Dev\Hobby\MilkDAWp2\build-release-win\content\Presets\Cream of the Crop' # read only
New-Item -ItemType Directory -Force "$out\presets" | Out-Null
@('Fractal\Horizon Mirror\suksma - my health fades and the universe laughs.milk'
'Waveform\Spectrum\suksma - n19 3 layer overlap opt 3 flx nz+ loqo open source eqology.milk'
'Sparkle\Explosions\yin - 100 - Through the ether qansre phevre nz+ if love is so important, maybe we should show it.milk'
'Drawing\Liquid\suksma - fiShbRaiN - witchcraft (phugly shame on remix) - darning kneedless - biglet.milk'
'Drawing\Liquid\dumpling antler melon sage - flexi is cooler than all of us combined into slurry ap3+ roam2.milk'
'Drawing\Explosions Mirror\pissed off at anger nz+ er4Shi2Ba1 yi2Hou4.milk'
'Drawing\Liquid\catch 333 magick bone spurs suck.milk'
'Geometric\Wire Circles\EoS - sarc_phat_remix_v4.milk'
'Drawing\Growth\Flexi - wave function collapse - majorly dickless nz+.milk'
'Fractal\Lattice Mirror\beta106i - Eruption (Organic Lattice).milk'
'Supernova\Radiate\173.milk') | ForEach-Object { Copy-Item -LiteralPath "$src\$_" "$out\presets" -ErrorAction Stop }
$r = & "$h\run-portable.ps1" -Obs "$root\hosts\obs-33.0.3-m3" -Script "$h\t80-short.txt" -Presets "$out\presets" -Wav "$root\hosts\m3-runs\click-128.wav" -Out $out -Sources 3 -Settings @{auto_mode='hybrid';selection='shuffle'} -TimeoutSeconds 1200
python -I "$h\summarize-t20.py" $r.log
```
Pass: "T20 counts: 0 repeats", clean exit. Shuffle is seeded at random, so runs differ. A control run on the old build is needed to prove that this set shows the failure.
## Decisions and doc changes to apply
- docs/01 D16: "the reserve refills only at a take or on a double publish" still holds; a late frame now leads to that double publish. progress.md line 667 ("a reserve lost to a throttled tick is not rebuilt") no longer holds when the frame was only one tick late.
- progress.md session 10: of T80's 334 "unexplained" repeats, 288 come after the frame trace was full, so they could not be classified.
- Open: VisualizerSource.cpp traceCapacity 150000 covers about 80 minutes of T80. Its comment says 40. A 2 h run needs about 230000 per deck.
- Open: T80's judge wants 0 repeats of any kind; `amandio c - embrace 07 z...` alone (about 20 ms GPU every frame) gave 142.
## Not done or not verified
- Nothing was run in OBS or mdo-bench. T20 must be repeated, since the rendering code changed (D30).
- Private memory still grows about 0.9 MB/min after minute 40; the cause is unknown.
