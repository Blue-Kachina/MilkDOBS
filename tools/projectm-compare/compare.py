# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the same presets with two projectM builds and compares the pictures (docs/01 D9a). See README.md.

python -I compare.py --bench mdo-bench.exe --a old.dll --b new.dll --presets DIR --textures DIR --wav FILE --out DIR
                     [--count 120] [--seed 1] [--jobs 6] [--extra preset.milk ...]
Each preset is drawn by A twice (A2 is the control: any A/A2 difference is noise) and by B once.
"""
import argparse
import csv
import pathlib
import random
import struct
import subprocess
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor

FRAMES = (1, 10, 60, 240)


def ppm(path):
    data = path.read_bytes()
    _, size, _, pixels = data.split(b"\n", 3)
    w, h = map(int, size.split())
    return w, h, pixels


def mean_diff(a, b):
    return 0.0 if a == b else sum(abs(x - y) for x, y in zip(a, b)) / len(a)


def cells(img):
    """Mean brightness on a 16 x 9 grid: where the picture is bright, whatever the fine detail does."""
    w, h, p = img
    out = []
    for gy in range(9):
        for gx in range(16):
            total = n = 0
            for y in range(gy * h // 9, (gy + 1) * h // 9, 2):
                row = p[(y * w + gx * w // 16) * 3:(y * w + (gx + 1) * w // 16) * 3]
                total += sum(row)
                n += len(row)
            out.append(total / n)
    return out


def spread(img):
    p = img[2][::7]
    m = sum(p) / len(p)
    return m, (sum((x - m) ** 2 for x in p) / len(p)) ** 0.5


def render(args, dll, preset, out):
    out.mkdir(parents=True, exist_ok=True)
    cmd = [args.bench, "--mode", "shots", "--projectm", dll, "--solo-preset", str(preset), "--presets", args.presets,
           "--textures", args.textures, "--wav", args.wav, "--size", "320x180", "--out", str(out)]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=60,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    except subprocess.TimeoutExpired:
        return "timeout"
    if r.returncode == 0:
        return "ok"
    reason = [line for line in r.stdout.splitlines() if "preset_failed" in line]
    return reason[0] if reason else f"exit {r.returncode} {r.stderr.strip()[-160:]}"


def work(args, item):
    index, preset = item
    base = pathlib.Path(args.out) / f"{index:03d}"
    state = {k: render(args, dll, preset, base / k) for k, dll in (("a", args.a), ("a2", args.a), ("b", args.b))}
    row = {"index": index, "preset": preset.name, **{"state_" + k: v for k, v in state.items()}}
    for f in FRAMES:
        img = {k: ppm(base / k / f"f{f}.ppm") for k, v in state.items() if v == "ok"}
        if "a" in img and "a2" in img:
            row[f"ctl{f}"] = round(mean_diff(img["a"][2], img["a2"][2]), 3)
        if "a" in img and "b" in img:
            row[f"diff{f}"] = round(mean_diff(img["a"][2], img["b"][2]), 3)
            row[f"grid{f}"] = round(mean_diff(cells(img["a"]), cells(img["b"])), 3)
        for k in ("a", "b"):
            if k in img:
                m, s = spread(img[k])
                row[f"{k}_mean{f}"], row[f"{k}_std{f}"] = round(m, 1), round(s, 1)
    return row


def png(path, w, h, rgb):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def sheet(out, name, indexes, frames=(10, 60, 240)):
    """One row per preset: for each frame, A then B side by side. Pictures are flipped to stand upright."""
    lines = []
    for i in indexes:
        tiles = []
        for f in frames:
            for k in ("a", "b"):
                p = out / f"{i:03d}" / k / f"f{f}.ppm"
                tiles.append(ppm(p) if p.exists() else (320, 180, bytes(320 * 180 * 3)))
        for y in range(178, -1, -2):  # half size
            line = b""
            for n, (w, _, px) in enumerate(tiles):
                row = px[y * w * 3:(y + 1) * w * 3]
                line += b"".join(row[x:x + 3] for x in range(0, len(row), 6)) + (b"\xff\xff\xff" * (2 if n % 2 == 0 else 8))
            lines.append(line)
        lines += [b"\xff" * len(lines[0])] * 4
    png(out / name, len(lines[0]) // 3, len(lines), b"".join(lines))


def main():
    ap = argparse.ArgumentParser()
    for name in ("bench", "a", "b", "presets", "textures", "wav", "out"):
        ap.add_argument("--" + name, required=True)
    ap.add_argument("--count", type=int, default=120)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--extra", nargs="*", default=[])
    args = ap.parse_args()
    files = sorted(pathlib.Path(args.presets).rglob("*.milk"))
    chosen = [p for p in files if any(e in p.name for e in args.extra)]
    chosen += random.Random(args.seed).sample(files, args.count)
    start = time.time()
    with ThreadPoolExecutor(args.jobs) as pool:
        rows = list(pool.map(lambda item: work(args, item), enumerate(chosen)))
    out = pathlib.Path(args.out)
    keys = sorted({k for r in rows for k in r}, key=lambda k: (k not in ("index", "preset"), k))
    with open(out / "results.csv", "w", newline="", encoding="utf-8") as fh:
        writer = csv.DictWriter(fh, keys)
        writer.writeheader()
        writer.writerows(rows)
    print(f"{len(rows)} presets in {time.time() - start:.0f} s")
    for r in rows:
        if r["state_a"] != "ok" or r["state_b"] != "ok":
            print(f"  {r['index']:03d} {r['preset'][:70]}: A {r['state_a'][:110]} | B {r['state_b'][:110]}")
    both = [r for r in rows if "diff1" in r]
    for f in FRAMES:
        for label in ("ctl", "diff", "grid"):
            v = sorted(r[f"{label}{f}"] for r in both)
            print(f"frame {f:3d} {label:4s}: same {sum(x == 0 for x in v):3d}/{len(v)}  p50 {v[len(v) // 2]:7.3f}  "
                  f"p90 {v[int(len(v) * .9)]:7.3f}  max {v[-1]:7.3f}   (0-255)")
    worst = sorted(both, key=lambda r: -max(r["grid10"], r["grid60"]))
    print("largest differences (grid at frames 10/60/240):")
    for r in worst[:24]:
        print(f"  {r['index']:03d} {r['grid10']:6.1f} {r['grid60']:6.1f} {r['grid240']:6.1f}  ctl60 {r['ctl60']:5.1f}  "
              f"std60 A {r['a_std60']:5.1f} B {r['b_std60']:5.1f}  {r['preset'][:80]}")
    for n in range(0, 24, 8):
        sheet(out, f"worst{n // 8 + 1}.png", [r["index"] for r in worst[n:n + 8]])
    sheet(out, "typical.png", [r["index"] for r in worst[len(worst) // 2:len(worst) // 2 + 8]])
    blank = [r for r in both for f in (60, 240) if r[f"a_std{f}"] > 5 and r[f"b_std{f}"] < 2]
    print("drawn by A but blank in B:", sorted({r["index"] for r in blank}) or "none")
    return 0


if __name__ == "__main__":
    sys.exit(main())
