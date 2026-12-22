# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""T14 (docs/11): did every quantized take start on its boundary's frame, and are the boundaries on the click grid?

  python -I summarize-t14.py <obs log> [bpm=128]

error_frames: the first frame that showed the take against the frame whose interval contains the boundary Vb (pass: 0).
The grid lines measure Vb itself: the residual of each boundary against a line of exact bar length through all of them.
That is the beat tracker's jitter, not a take error; a constant offset from the audible click is not visible here (T15).
"""
import re
import statistics
import sys

bpm = float(sys.argv[2]) if len(sys.argv) > 2 else 128.0
takes = []
slips = 0
fails = 0
for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
    m = re.search(r"take (\d+) timing: quantize=(\S+) boundary_v=(-?\d+) fired_v=(-?\d+) error_frames=(-?\d+) "
                  r"late_frames=(-?\d+)(.*)$", line)
    if m:
        takes.append((int(m[1]), m[2], int(m[3]), int(m[4]), int(m[5]), int(m[6]), "hidden" in m[7]))
    slips += "slip" in line and "director" in line
    fails += "cue failed" in line
measured = [t for t in takes if t[1] not in ("back", "now") and not t[6]]
print(f"takes {len(takes)}, quantized and measured {len(measured)}, slip messages {slips}, failed cues {fails}")
wrong = [t for t in measured if t[4] != 0]
for t in wrong:
    print(f"  take {t[0]} ({t[1]}): error {t[4]} frames, late {t[5]}")
if len(measured) > 2:
    bar = 4 * 60e9 / bpm
    phase = [(t[2] - measured[0][2]) / bar for t in measured]
    residual = [(p - round(p)) * bar / 1e6 for p in phase]
    middle = statistics.median(residual)
    spread = sorted(abs(r - middle) for r in residual)
    print("bars between takes:", [round(b - a) for a, b in zip(phase, phase[1:])])
    print(f"boundary against an exact grid (ms from the median): p50 {spread[len(spread) // 2]:.1f}, max {spread[-1]:.1f}")
print("T14:", "PASS" if measured and not wrong else "FAIL")
sys.exit(0 if measured and not wrong else 1)
