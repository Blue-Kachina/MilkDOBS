# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns the OBS log of a T20 run (t20-storm*.txt through run-portable.ps1) into the T20 figures (docs/11).

Run it as:  python -I summarize-t20.py <obs log> [--presets <file to write the saved preset list to>]
            python -I summarize-t20.py selftest

It reads only lines the plugin's test hook and source write:
  test: obsstats [label] ...      the OBS Stats counters (libobs), with the steady clock at that moment
  <source>: cue <path> / take N   the preset list of the trial, in order
  repeat #N <source> steady_ns=.. heavy=0|1   each repeat, flagged when a frame that took 0.9 x the interval or more overlapped it
      gpuheavy=0|1                            the same for a measured GPU span; T20 excuses both (docs/11)
      skipped=0|1                             a deck missed a tick just before: never an excuse on its own
  rframe #N -T ms ... gpu=G ...               the visible deck's frames before repeat N
Logs written before "skipped=" existed set gpuheavy=1 for skipped ticks as well. For those, a GPU-heavy repeat counts as
excused only if one of its rframe lines shows the long GPU span; the rest are counted, and listed as "not proven".
  <source> deck A|B: ...          the deck frame-time summaries (whole run, warm-up included)
Counters are cumulative since OBS started, so the figures are differences between the storm-begin and storm-end lines.
"""
import argparse
import re
import sys


def wall(line):
    m = re.match(r"(\d\d):(\d\d):(\d\d)\.(\d\d\d):", line)
    if not m:
        return None
    h, mi, s, ms = (int(x) for x in m.groups())
    return h * 3600 + mi * 60 + s + ms / 1000.0


def near_gpu_heavy(frames, interval_ms):
    """The plugin's rule on the logged frames: a GPU span >= 0.9 x interval that ended in the 3 intervals before."""
    return any(ago <= 3 * interval_ms and gpu >= 0.9 * interval_ms for ago, gpu in frames)


def classify(cpu, gpu, skipped, frames, interval_ms):
    """'cpu', 'gpu' (both excused by T20), 'unproven' (old logs only) or 'counted'."""
    if cpu:
        return "cpu"
    if not gpu:
        return "counted"
    if skipped is None and not near_gpu_heavy(frames, interval_ms):
        return "unproven"
    return "gpu"


REPEAT = re.compile(r"repeat #(\d+) (.*?) steady_ns=(\d+) heavy=(\d)(?: gpuheavy=(\d))?(?: skipped=(\d))?")
RFRAME = re.compile(r"rframe #(\d+) -([\d.]+)ms .* gpu=(-?[\d.]+) ")


def read_repeats(lines, interval_ms):
    """[(steady_ns, class)]. The rframe lines follow their own repeat line, so indexes may restart per source."""
    found = []
    for line in lines:
        m = REPEAT.search(line)
        if m:
            found.append([int(m[3]), m[4] == "1", m[5] == "1", None if m[6] is None else m[6] == "1", [], m[1]])
            continue
        m = RFRAME.search(line)
        if m and found and found[-1][5] == m[1]:
            found[-1][4].append((float(m[2]), float(m[3])))
    return [(r[0], classify(r[1], r[2], r[3], r[4], interval_ms)) for r in found]


def selftest():
    def rep(n, flags):
        return f"[milkdobs] repeat #{n} My source steady_ns={n + 100} {flags}"

    def frame(n, ago, gpu):
        return f"[milkdobs] rframe #{n} -{ago}ms v=1 render=2.00 projectm=1.00 poll=0.50 pub=1 gpu={gpu} s2p=2.00 skip=1"

    lines = [rep(0, "heavy=1 gpuheavy=1"), rep(1, "heavy=0 gpuheavy=0"),
             rep(2, "heavy=0 gpuheavy=1"), frame(2, "30.0", "15.10"),
             rep(3, "heavy=0 gpuheavy=1"), frame(3, "30.0", "4.00"), frame(3, "90.0", "20.00"),
             rep(4, "heavy=0 gpuheavy=1 skipped=0"), rep(5, "heavy=0 gpuheavy=0 skipped=1"), rep(6, "heavy=0")]
    got = [c for _, c in read_repeats(lines, 1000 / 60)]
    want = ["cpu", "counted", "gpu", "unproven", "gpu", "counted", "counted"]
    print("selftest", "ok" if got == want else f"FAILED: {got}")
    return 0 if got == want else 1


def fields(line):
    return {k: v for k, v in re.findall(r"(\w+)=([^\s]+)", line)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--presets")
    args = ap.parse_args()
    if args.log == "selftest":
        return selftest()
    lines = open(args.log, encoding="utf-8", errors="replace").read().splitlines()

    obs = {}
    cues = []
    takes = []
    repeats = read_repeats(lines, 1000 / 60)  # T20 is 1080p60
    decks = []
    final = None
    for line in lines:
        m = re.search(r"test: obsstats \[(.*?)\] ", line)
        if m:
            f = fields(line)
            f["wall"] = wall(line)
            obs[m.group(1)] = f
        m = re.search(r": cue (.+)$", line)
        if m and "[milkdobs]" in line:
            cues.append((wall(line), m.group(1)))
        m = re.search(r": take (\d+) \((blend|cut)\) -> (.+)$", line)
        if m:
            takes.append((wall(line), int(m.group(1)), m.group(2), m.group(3)))
        m = re.search(r"deck ([AB]): frames (\d+), gpu-throttled ticks (\d+), skipped ticks (\d+), "
                      r"frame us p50 (\d+) p99 (\d+) max (\d+) \(traced (\d+), >= 0.9 interval: (\d+)", line)
        if m:
            decks.append(m.groups())
        if "source '" in line and "destroyed:" in line:
            final = fields(line)

    if "storm-begin" not in obs or "storm-end" not in obs:
        print("no storm-begin/storm-end obsstats lines in", args.log)
        return 1
    b, e = obs["storm-begin"], obs["storm-end"]

    def d(key):
        return int(e[key]) - int(b[key])

    seconds = (e["wall"] - b["wall"])
    print(f"log: {args.log}")
    print(f"window: {seconds:.1f} s of wall clock between storm-begin and storm-end")
    total, lagged = d("obs_total_frames"), d("obs_lagged_frames")
    vtotal, vskipped = d("video_total_frames"), d("video_skipped_frames")
    print(f"OBS Stats, rendering lag : missed {lagged} of {total} frames ({100.0 * lagged / max(total, 1):.4f} %)")
    print(f"OBS Stats, encoding lag  : skipped {vskipped} of {vtotal} frames ({100.0 * vskipped / max(vtotal, 1):.4f} %)")
    print(f"OBS counters since start : lagged {e['obs_lagged_frames']}, skipped {e['video_skipped_frames']} "
          f"(whole run, warm-up and start-up included)")
    print(f"avg frame time at the end: {e['avg_frame_time_ms']} ms, active fps {e['active_fps']}")

    t0, t1 = int(b["steady_ns"]), int(e["steady_ns"])
    window = [r for r in repeats if t0 <= r[0] <= t1]
    n = {c: sum(1 for r in window if r[1] == c) for c in ("cpu", "gpu", "unproven", "counted")}
    counted = n["unproven"] + n["counted"]
    print(f"repeats in the window    : {len(window)} total; excused by T20: {n['cpu']} CPU-heavy, {n['gpu']} GPU-heavy")
    print(f"T20 counts               : {counted} repeats ({n['counted']} unexplained, {n['unproven']} after a skipped tick "
          f"or a frame of the other deck, not proven GPU-heavy) -> {'0, met' if counted == 0 else 'NOT MET'}")
    print(f"repeats before the window: {len(repeats) - len(window)} (warm-up and start-up)")

    # Map each repeat to the take it fell in, through the wall clock of the two obsstats lines.
    def to_wall(ns):
        return b["wall"] + (ns - t0) / 1e9

    in_window = [t for t in takes if b["wall"] <= t[0] <= e["wall"]]
    blends = sum(1 for t in in_window if t[2] == "blend")
    print(f"takes in the window      : {len(in_window)} ({blends} blends, {len(in_window) - blends} cuts); "
          f"takes in the run {len(takes)}")
    excused = ("cpu", "gpu")
    unattributed = [r for r in window if r[1] not in excused]
    for ns, _ in unattributed[:20]:
        w = to_wall(ns)
        prev = [t for t in in_window if t[0] <= w]
        what = f"take {prev[-1][1]} ({prev[-1][2]}) {prev[-1][3].split(chr(92))[-1]}" if prev else "before the first take"
        print(f"  unattributed repeat at +{w - b['wall']:.2f} s, after {what}")
    if len(unattributed) > 20:
        print(f"  ... and {len(unattributed) - 20} more")

    # Where each repeat falls relative to the take before it. The take line is logged after the outgoing deck is
    # parked, i.e. blend_seconds + 2 intervals after the fire (cut: 2 intervals), so fire = logged - that.
    fires = [(t[0] - (1.0 if t[2] == "blend" else 0.0) - 2 / 60.0, t[2], t[1]) for t in takes]
    buckets = [(0.0, 0.1), (0.1, 0.5), (0.5, 1.0), (1.0, 2.1), (2.1, 1e9)]
    for kind in ("blend", "cut"):
        counts = {bk: [0, 0] for bk in buckets}  # [heavy, other]
        for ns, flag in window:
            w = to_wall(ns)
            prev = [f for f in fires if f[0] <= w]
            if not prev or prev[-1][1] != kind:
                continue
            dt = w - prev[-1][0]
            for bk in buckets:
                if bk[0] <= dt < bk[1]:
                    counts[bk][0 if flag in excused else 1] += 1
        row = ", ".join(f"{bk[0]:g}-{bk[1]:g} s: {c[0]}h/{c[1]}o" for bk, c in counts.items() if c[0] + c[1])
        print(f"repeats after a {kind} (h = heavy frame near it, o = other; seconds since the fire): {row or 'none'}")
    # Phase of each repeat: while the CUE deck was compiling (from the cue line to the fire), during the blend after a
    # fire, or in steady state (LIVE alone).
    cue_times = [c[0] for c in cues]
    phase = {"cue compiling": [0, 0], "blend": [0, 0], "live alone": [0, 0]}
    for ns, flag in window:
        w = to_wall(ns)
        name = "live alone"
        prev_fire = [f for f in fires if f[0] <= w]
        if prev_fire and prev_fire[-1][1] == "blend" and w - prev_fire[-1][0] < 1.0 + 2 / 60.0:
            name = "blend"
        else:
            pc = [c for c in cue_times if c <= w]
            nf = [f for f in fires if f[0] > w]
            if pc and nf and (not prev_fire or pc[-1] > prev_fire[-1][0]):
                name = "cue compiling"
        phase[name][0 if flag in excused else 1] += 1
    print("repeats by phase (heavy-frame / other): " + ", ".join(f"{k}: {v[0]}/{v[1]}" for k, v in phase.items()))
    per_take = {}
    for ns, flag in window:
        w = to_wall(ns)
        prev = [f for f in fires if f[0] <= w]
        if prev:
            per_take[prev[-1][2]] = per_take.get(prev[-1][2], 0) + 1
    print(f"takes with at least one repeat after them: {len(per_take)} of {len(in_window)}; "
          f"worst run of repeats after one take: {max(per_take.values()) if per_take else 0}")

    for g in decks:
        print(f"deck {g[0]}: frames {g[1]}, frame us p50 {g[4]} p99 {g[5]} max {g[6]}, traced {g[7]}, "
              f">= 0.9 interval {g[8]} (cumulative over the whole run)")
    if final:
        print("source at destroy:", " ".join(f"{k}={final[k]}" for k in
              ("takes", "cue_failed", "takes_without_3_fresh", "repeats", "frames_shown") if k in final))
    uniq = len({c[1] for c in cues})
    print(f"cues logged: {len(cues)}, distinct presets {uniq}")
    if args.presets:
        with open(args.presets, "w", encoding="utf-8", newline="\n") as out:
            for i, (_, path) in enumerate(cues):
                out.write(f"{i + 1}\t{path}\n")
        print("preset list written to", args.presets)
    return 0


if __name__ == "__main__":
    sys.exit(main())
