# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""T15 (docs/11), the clap test.

  python -I summarize-t15.py make <ffmpeg.exe> <click.wav> <reference.mkv>   a white flash on each click, as a video
  python -I summarize-t15.py read <ffmpeg.exe> <recording.mkv> [bpm=128] [sync_ms]
                                                                              flash against reference and click
  python -I summarize-t15.py selftest                                         edge finder and verdict on made-up figures

With sync_ms (run-portable.ps1 -SyncOffsetMs), the first 18 s (visual_offset_ms 0) are also judged: the flash is within
1 frame of the reference (the offset is not applied to capture timestamps) or within 1 frame of the reference plus the
offset (it is applied). Either is recorded; anything else fails.

The recording has MilkDOBS on the left half and the reference on the right half, so both went through the same encoder
and the comparison does not depend on how the recording's audio is delayed. The clicks are reported as well."""
import array
import os
import statistics
import subprocess
import sys

FPS, RATE = 60, 48000


def run(*args):
    return subprocess.run(args, check=True, capture_output=True).stdout


def rising(luma):
    """Frames where the picture turns from dark to bright: past half of its own brightest level. projectM tints the flash
    with a colour that drifts, so its mean level varies (104-129 of 255 on 21 Dec 2026). A fixed threshold of 110 lost 17
    of 96 flashes that were on screen."""
    if not luma or max(luma) - min(luma) < 40:
        return []  # no flash at all
    limit = (max(luma) + min(luma)) / 2
    return [i for i in range(1, len(luma)) if luma[i] > limit >= luma[i - 1]]


def verdict(offsets, sync_ms):
    """offsets: MilkDOBS flash minus reference flash, in frames, while visual_offset_ms is 0."""
    if not offsets:
        return "FAIL: nothing to compare"
    d = statistics.median(offsets)
    want = sync_ms * FPS / 1000
    if abs(want) > 2 and abs(d - want) <= 1:
        return f"PASS: median {d:+.1f} frames; the sync offset IS applied to capture timestamps"
    if abs(d) <= 1:
        return f"PASS: median {d:+.1f} frames; the sync offset is NOT applied to capture timestamps" if sync_ms else f"PASS: median {d:+.1f} frames"
    return f"FAIL: median {d:+.1f} frames, expected 0 or {want:+.1f}"


if sys.argv[1] == "selftest":
    assert "IS applied" in verdict([6, 6, 7], 100) and "NOT applied" in verdict([0, 1, 0], 100)
    assert verdict([3, 3, 3], 100).startswith("FAIL") and verdict([0, 0], 0).startswith("PASS") and verdict([], 0).startswith("FAIL")
    levels = [129, 104, 125, 103, 110]
    assert rising([v for level in levels for v in [0] * 22 + [level] * 6]) == [22 + 28 * k for k in range(5)]
    assert rising([0] * 50) == [] and rising([3, 9] * 50) == [] and rising([]) == []
    print("ok")
    sys.exit()

mode, ffmpeg = sys.argv[1], os.path.abspath(sys.argv[2])
if mode == "make":
    beat = 60.0 / 128.0
    video = f"color=black:s=1920x1080:r={FPS}:d=70,drawbox=color=white:t=fill:enable='lt(mod(t+0.0001,{beat}),0.1)'"
    run(ffmpeg, "-y", "-v", "error", "-f", "lavfi", "-i", video, "-t", "70", "-i", sys.argv[3], "-map", "0:v", "-map", "1:a",
        "-c:v", "libx264", "-preset", "ultrafast", "-g", "30", "-pix_fmt", "yuv420p", "-c:a", "pcm_s16le", "-t", "70", sys.argv[4])
    sys.exit()

recording = sys.argv[3]
bpm = float(sys.argv[4]) if len(sys.argv) > 4 else 128.0


def edges(x):
    """Frames where that half of the picture turns from dark to bright."""
    luma = run(ffmpeg, "-v", "error", "-i", recording, "-vf", f"fps={FPS}:start_time=0,crop=800:900:{x}:90,scale=1:1:flags=area,format=gray",
               "-f", "rawvideo", "-")
    return rising(luma)


pcm = array.array("h", run(ffmpeg, "-v", "error", "-i", recording, "-map", "0:a:0", "-af", "aresample=async=1:first_pts=0", "-ac", "1",
                           "-ar", str(RATE), "-f", "s16le", "-"))
clicks, quiet = [], RATE
for i, s in enumerate(pcm):
    if abs(s) > 1500:
        if quiet > RATE // 10:
            clicks.append(i / RATE)
        quiet = 0
    else:
        quiet += 1

flash, reference = edges(80), edges(1040)
print(f"flashes {len(flash)}, reference flashes {len(reference)}, clicks {len(clicks)}")
half = 60.0 / bpm / 2
if not flash or not reference or not clicks:
    sys.exit("nothing to compare")
to_click = [r / FPS - min(clicks, key=lambda c: abs(c - r / FPS)) for r in reference]
print(f"reference flash minus click in the file: median {statistics.median(to_click) * 1000:+.1f} ms")
missing = [r for r in reference if not any(abs(f - r) / FPS < half for f in flash)]
print(f"reference flashes without a MilkDOBS flash: {len(missing)}" + (" at s " + " ".join(f"{r / FPS:.2f}" for r in missing) if missing else ""))
print("MilkDOBS flash minus reference flash, by 5 s (frames at 60 fps):")
for start in range(0, int(flash[-1] / FPS) + 1, 5):
    d = []
    for f in flash:
        if start <= f / FPS < start + 5:
            r = min(reference, key=lambda v: abs(v - f))
            if abs(r - f) / FPS < half:
                d.append(f - r)
    if d:
        print(f"  {start:3d}-{start + 5:3d} s: n {len(d):2d}  median {statistics.median(d):+5.1f}  min {min(d):+d}  max {max(d):+d}")
if len(sys.argv) > 5:
    early = [f - min(reference, key=lambda v: abs(v - f)) for f in flash if f < 18 * FPS]
    result = verdict([d for d in early if abs(d) / FPS < half], int(sys.argv[5]))
    print("T15", result)
    sys.exit(0 if result.startswith("PASS") else 1)
