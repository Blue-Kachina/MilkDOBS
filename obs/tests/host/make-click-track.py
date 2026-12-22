# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""T14/T15's click track (docs/11): a kick on every beat, louder and higher on the bar. 128 BPM at 48 kHz is exactly
22,500 samples a beat, so the grid has no rounding drift.

  python -I make-click-track.py <out.wav> [bpm=128] [seconds=690]
"""
import array
import math
import sys
import wave

RATE = 48000
out = sys.argv[1]
bpm = float(sys.argv[2]) if len(sys.argv) > 2 else 128.0
seconds = float(sys.argv[3]) if len(sys.argv) > 3 else 690.0
period = 60.0 / bpm * RATE


def hit(freq, gain, length=int(0.15 * RATE)):
    return [gain * math.exp(-30.0 * n / RATE) * math.sin(2 * math.pi * freq * n / RATE) for n in range(length)]


hits = [hit(60.0, 0.9)] + [hit(60.0, 0.6)] * 3
bright = hit(1000.0, 0.35)
total = int(seconds * RATE)
samples = array.array("h", bytes(4 * total))
beat = 0
while round(beat * period) < total:
    start = round(beat * period)
    for n, x in enumerate(hits[beat % 4]):
        if start + n >= total:
            break
        value = int(32767 * max(-1.0, min(1.0, x + (bright[n] if beat % 4 == 0 else 0.0))))
        samples[2 * (start + n)] = value
        samples[2 * (start + n) + 1] = value
    beat += 1
with wave.open(out, "wb") as f:
    f.setnchannels(2)
    f.setsampwidth(2)
    f.setframerate(RATE)
    f.writeframes(samples.tobytes())
print(f"{out}: {beat} beats at {bpm} BPM, {seconds:.0f} s")
