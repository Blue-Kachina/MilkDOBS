# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Judges the host tests of docs/11 from their OBS logs (run-portable.ps1). Exit code 0 is PASS. See README.md.

  python -I summarize-host.py t10-mute|t10-two|t11-audio|t51|t65|t80 <obs log>
  python -I summarize-host.py t11-collection <obs log> <reopen log>
  python -I summarize-host.py t21 <obs log> <baseline log> [--zero-copy]
  python -I summarize-host.py t30|t31|t32|t33 <obs log>
  python -I summarize-host.py t35 <obs log> <gpu-*.csv of t35-gpu.ps1>
  python -I summarize-host.py t24 <obs log> extension|adapter|register|share|publish|read
  python -I summarize-host.py t25 <screenshot.png> <headless.ppm>
  python -I summarize-host.py t50 <save log> <reopen log>
  python -I summarize-host.py t52 <obs log> <fixture.json>
  python -I summarize-host.py t64 <obs log> [ASan report glob]
  python -I summarize-host.py selftest
"""
import contextlib
import glob
import importlib.util
import io
import json
import os
import re
import struct
import sys
import zlib

MUSIC = "6d696c6b-646f-4273-8d75-7369630000"
VIZ = "6d696c6b-646f-4273-8d76-697a000000"


def t20():
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "summarize-t20.py")
    spec = importlib.util.spec_from_file_location("summarize_t20", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Checks:
    def __init__(self, test):
        self.test, self.failed = test, []

    def need(self, ok, what):
        print(("  ok    " if ok else "  FAIL  ") + what)
        if not ok:
            self.failed.append(what)

    def done(self):
        print(f"{self.test}: {'PASS' if not self.failed else 'FAIL (%d)' % len(self.failed)}")
        return 0 if not self.failed else 1


def stats_of(line):
    """A 'test: stats uuid=...' line as a dict, or None."""
    m = re.search(r"test: stats (uuid=.*)$", line)
    if not m:
        return None
    text = m[1]
    s = dict(re.findall(r"(\w+)=([^\s']*)", re.sub(r"(live|detail)='.*?'(?= |$)", "", text)))
    r = re.search(r"render_us p50=(\d+) p99=(\d+)", text)
    s["render_p99"] = int(r[2]) if r else None
    live = re.search(r" live='(.*?)'(?= fade=| audio_late_by_us)", text)
    s["live"] = live[1] if live else None
    for key in ("level",):
        s[key] = float(s.get(key, 0))
    for key in ("onsets", "peak_hz", "repeats"):
        s[key] = int(float(s.get(key, 0)))
    return s


def blocks(lines):
    """Each `stats` step as {strip number: stats}: a new block starts when a strip repeats."""
    out, current = [], {}
    for line in lines:
        s = stats_of(line)
        if not s:
            continue
        n = int(s["uuid"][-2:])
        if n in current:
            out.append(current)
            current = {}
        current[n] = s
    return out + [current] if current else out


def leaks(lines):
    for line in lines:
        m = re.search(r"Number of memory leaks: (\d+)", line)
        if m:
            return int(m[1])
    return None


def is_tone(s):
    return 990 <= s["peak_hz"] <= 1004


def t10_mute(lines):
    c, b = Checks("T10 mute"), blocks(lines)
    c.need(len(b) == 4 and all(set(x) == {1, 2} for x in b), f"four stats of two strips (got {len(b)})")
    if c.failed:
        return c.done()
    c.need(not any(is_tone(x[1]) for x in b), "the click strip never peaks at 997 Hz")
    for i, when in ((0, "at the start"), (1, "muted with 'ignore mute' on"), (3, "after unmuting")):
        c.need(is_tone(b[i][2]) and b[i][2]["level"] > 0.05, f"the tone strip hears 997 Hz {when}")
    c.need(all(s["level"] < 0.001 and s["peak_hz"] == 0 for s in b[2].values()), "muted and not ignored: both silent in 1 s")
    c.need(b[3][1]["onsets"] > b[2][1]["onsets"], "the click strip hears clicks again")
    return c.done()


def t10_two(lines):
    c, b = Checks("T10 inputs"), blocks(lines)
    c.need(len(b) == 5 and all(set(x) == {1, 2} for x in b), f"five stats of two strips (got {len(b)})")
    if c.failed:
        return c.done()
    key = lambda i, n: b[i][n].get("audio_key", "")
    c.need(key(0, 1) == MUSIC + "01" and key(0, 2) == MUSIC + "02", "each strip bound to its own input")
    c.need(is_tone(b[0][2]) and not is_tone(b[0][1]), "only strip 2 hears the tone")
    c.need(b[0][1]["onsets"] >= 10 and b[0][2]["onsets"] <= 5, "only strip 1 counts the clicks")
    c.need(key(1, 1) == MUSIC + "02" and is_tone(b[1][1]) and not is_tone(b[1][2]), "swapped within 1 s")
    c.need(b[2][2]["onsets"] > b[1][2]["onsets"], "strip 2 now counts the clicks")
    c.need(key(3, 2) == "mix:1" and b[4][2]["level"] > 0.0, "mix:1 is heard")
    c.need(key(4, 1) == "" and b[4][1]["level"] == 0.0, "None is silent")
    return c.done()


def t11_audio(lines):
    c, b = Checks("T11 audio input"), blocks(lines)
    c.need(len(b) == 4, f"four stats (got {len(b)})")
    if c.failed:
        return c.done()
    s = [x[1] for x in b]
    c.need(s[0]["status"] == "Ok" and s[1]["status"] == "Ok" and s[1]["audio_key"] == s[0]["audio_key"], "rename changes nothing")
    c.need(s[2]["status"] == "AudioSourceMissing" and s[2].get("audio_key", "") == "", "delete: AudioSourceMissing")
    c.need(s[3]["status"] == "Ok" and s[3]["audio_key"] not in ("", s[0]["audio_key"]) and s[3]["onsets"] > s[2]["onsets"],
           "a new source with the saved name is found and heard")
    after = next((i for i, l in enumerate(lines) if "test: audio create" in l), len(lines))
    c.need(sum(": audio from '" in l for l in lines[after:]) == 1, "attached once, not once a second")
    c.need(leaks(lines) is not None and leaks(lines) <= 1, f"OBS shut down with {leaks(lines)} leaks (1 without MilkDOBS)")
    return c.done()


def t11_collection(lines, reopen):
    c = Checks("T11 collections and restart")
    current, while_other = "M3", 0
    for line in lines:
        m = re.search(r"test: collection is '(.*?)'", line)
        current = m[1] if m else current
        while_other += current != "M3" and stats_of(line) is not None
    b = blocks(lines)
    bound = lambda s: s["status"] == "Ok" and s["audio_key"] == MUSIC + "01"
    c.need(sum("collection is 'M3b'" in l for l in lines) == 2, "switched away twice")
    c.need(while_other == 0, "no strip while the other collection is current")
    c.need(len(b) >= 3 and all(1 in x and bound(x[1]) for x in b), "the same source each time, bound to its input")
    r = blocks(reopen)
    c.need(len(r) == 1 and 1 in r[0] and bound(r[0][1]), "after a restart: bound by UUID")
    c.need(leaks(lines) is not None and leaks(reopen) is not None, f"clean exits (leaks {leaks(lines)}, {leaks(reopen)})")
    return c.done()


def window(lines):
    """obsstats fields at storm-begin and storm-end."""
    found = {}
    for line in lines:
        m = re.search(r"test: obsstats \[(storm-begin|storm-end)\] ", line)
        if m:
            found[m[1]] = {k: float(v) for k, v in re.findall(r"(\w+)=([\d.]+)", line)}
    return found.get("storm-begin"), found.get("storm-end")


def lag(lines):
    a, z = window(lines)
    if not a or not z:
        return None
    return tuple(int(z[k] - a[k]) for k in ("obs_lagged_frames", "video_skipped_frames"))


def t21(lines, baseline, zero_copy):
    c, m = Checks("T21 " + ("zero-copy" if zero_copy else "readback (informational)")), t20()
    a, z = window(lines)
    c.need(bool(a and z), "the storm has a beginning and an end")
    c.need(lag(baseline) is not None, "the baseline run has both lines too")
    if c.failed:
        return c.done()
    b = blocks(lines)
    c.need(len(b) >= 2 and set(b[-1]) == {1, 2, 3}, "three sources")
    if c.failed:
        return c.done()
    repeats = m.read_repeats(lines, 1000 / 60)
    names = [x[1] for x in (re.search(r"repeat #\d+ (.*?) steady_ns=", l) for l in lines) if x]
    presets = {}
    for line in lines:
        x = re.search(r"\[milkdobs\] (MilkDOBS\d?): cue (.+)$", line)
        if x:
            presets.setdefault(x[1], []).append(x[2])
    c.need(len(presets) == 3 and len({tuple(v) for v in presets.values()}) == 3, "each source picked its own presets")
    for n, name in ((1, "MilkDOBS"), (2, "MilkDOBS2"), (3, "MilkDOBS3")):
        mine = [cls for (ns, cls), who in zip(repeats, names) if who == name and a["steady_ns"] <= ns <= z["steady_ns"]]
        counted = sum(cls in ("counted", "unproven") for cls in mine)
        p99 = b[-1][n]["render_p99"]
        print(f"  {name}: repeats {len(mine)} (counted {counted}), video_render p99 {p99} us, takes {b[-1][n].get('takes')}")
        c.need(int(b[-1][n].get("takes", 0)) >= 60, f"{name} took 60 times or more")
        if zero_copy:
            c.need(b[-1][n].get("delivery") == "zero_copy", f"{name}: really zero-copy, not a fallback")
            c.need(not mine and p99 <= 100, f"{name}: repeats 0 and video_render p99 <= 100 us")
    lagged, skipped = lag(lines)
    print(f"  OBS lagged {lagged}, encoder skipped {skipped}; baseline {lag(baseline)}")
    if zero_copy:
        c.need(lagged <= lag(baseline)[0], "rendering lag no higher than the baseline")
    return c.done()


T24_REASONS = {"extension": "WGL_NV_DX_interop2", "adapter": "different graphics adapters", "register": "wglDXRegisterObjectNV",
               "share": "could not make shared textures", "publish": "forced publish failure", "read": "could not lock"}


def t24(lines, fault):
    """A forced interop failure: the picture goes on by readback, the status says why, OBS does not stall."""
    c, b = Checks(f"T24 {fault}"), blocks(lines)
    a, z = window(lines)
    c.need(bool(b and 1 in b[-1] and a and z), "the script ran to its end")
    if c.failed:
        return c.done()
    s = b[-1][1]
    told = [l for l in lines if "status InteropFallback" in l]
    c.need(s.get("status") == "InteropFallback" and s.get("delivery") == "readback", "fell back to readback, and says so")
    c.need(len(told) == 1 and T24_REASONS[fault] in told[0], "one log line, with the reason")
    c.need(int(s.get("takes", 0)) >= 10, "10 takes after the fallback")
    c.need(lag(lines)[0] == 0, "OBS's rendering never lagged")
    print(f"  repeats {s['repeats']}, frames shown {s.get('frames_shown')}, shared_busy {s.get('shared_busy')}")
    return c.done()


def settings_lines(lines, label):
    """{strip number: settings dict} from `settings <label>`."""
    out = {}
    for line in lines:
        m = re.search(r"test: settings \[(.*?)\] pos=(\d+) uuid=(\S+) (\{.*\})\s*$", line)
        if m and m[1] == label:
            out[int(m[2])] = dict(json.loads(m[4]), _uuid=m[3])
    return out


def t50(save, reopen):
    c = Checks("T50")
    a, z = settings_lines(save, "saved"), settings_lines(reopen, "reopened")
    c.need(len(a) == 3 and len(z) == 3, f"three sources before and after (got {len(a)}, {len(z)})")
    if c.failed:
        return c.done()
    c.need(a[1]["fade"] == 0.6 and a[2]["look_mirror"] == "quad" and a[3]["look_kaleido"] == 6, "the changes had been applied")
    by_id = {s["_uuid"]: s for s in z.values()}
    for n, s in sorted(a.items()):
        t = by_id.get(s["_uuid"], {})
        differ = sorted(k for k in s if s[k] != t.get(k))
        c.need(not differ, f"strip {n}: same settings, LIVE and cue" + (f" (differ: {', '.join(differ)})" if differ else ""))
        if s.get("preset_cue_kind") in ("cue", "auto"):
            c.need(any(": cue " in l and s["preset_cue"] in l.replace("\\", "/") for l in reopen), f"strip {n}: the cue was prepared again")
    c.need(any(s.get("preset_cue_kind") == "cue" for s in a.values()), "one strip was saved with an operator's cue")
    # Saved again right after LIVE came up, while the cues are still being prepared: nothing may be lost.
    early = {s["_uuid"]: s for s in settings_lines(reopen, "preparing").values()}
    keys = ("preset_live", "preset_cue", "preset_cue_kind")
    c.need(len(early) == 3 and all(early.get(s["_uuid"], {}).get(k) == s.get(k) for s in a.values() for k in keys),
           "a save while the cues prepare keeps LIVE and cue")
    before, after = blocks(save), blocks(reopen)
    live = lambda b: {s["uuid"]: s["live"] for s in b[-1].values()} if b else {}
    c.need(bool(live(before)) and all(live(before).values()) and live(before) == live(after), "the same presets on screen")
    return c.done()


def t51(lines):
    c = Checks("T51")
    copy, change, ref = (settings_lines(lines, x) for x in ("after-copy", "after-change", "after-ref"))
    c.need(len(copy) == 2 and len(change) == 2, "Duplicate adds one source")
    if c.failed:
        return c.done()
    keys = ("macro_1", "look_hue", "fade", "audio_source_uuid", "preset_folder", "take_style")
    c.need(all(copy[1][k] == copy[2][k] for k in keys), "the duplicate starts with the original's settings")
    c.need(change[1]["macro_1"] == 0.9 and change[1]["look_hue"] == -45, "the original changed")
    c.need(change[2]["macro_1"] == 0.4 and change[2]["look_hue"] == 45, "the duplicate did not")
    items = [int(m[1]) for m in (re.search(r"duplicate \d+ (?:copy|ref) done, scene items (\d+)", l) for l in lines) if m]
    c.need(len(items) == 2 and items[1] == items[0] + 1, "the reference is one more scene item")
    c.need(len(ref) == 2 and ref[1]["_uuid"] == change[1]["_uuid"], "and no new source or deck: it shares settings")
    c.need(leaks(lines) is not None, "OBS shut down")
    return c.done()


def fixture_settings(path):
    with open(path, encoding="utf-8") as f:
        return {s["uuid"]: s["settings"] for s in json.load(f)["sources"] if s.get("id") == "milkdobs_visualizer"}


def t52(lines, fixture):
    c = Checks("T52 " + os.path.basename(fixture))
    loaded = {s["_uuid"]: s for s in settings_lines(lines, "loaded").values()}
    want = fixture_settings(fixture)
    c.need(set(loaded) == set(want) and bool(want), "every source of the fixture loaded")
    host_owned = {"preset_folder", "preset_live", "preset_cue", "settings_version", "x_unknown"}
    for uuid, settings in want.items():
        got = loaded.get(uuid, {})
        lost = sorted(k for k, v in settings.items() if k not in host_owned and got.get(k) != v)
        c.need(not lost, f"{uuid[-2:]}: no setting lost" + (f" (differ: {', '.join(lost)})" if lost else ""))
        c.need(got.get("settings_version") == 2, f"{uuid[-2:]}: saved as settings_version 2")
    c.need(leaks(lines) is not None, "OBS shut down")
    return c.done()


def t64(lines, asan_glob):
    c, b = Checks("T64"), blocks(lines)
    c.need(sum("test: audio remove" in l and "done" in l for l in lines) >= 25, "25 deletions of the input")
    c.need(bool(b) and 1 in b[-1] and b[-1][1]["status"] == "Ok" and b[-1][1].get("audio_key"), "still bound at the end")
    c.need(any("test: churn done" in l for l in lines), "the churn finished")
    reports = glob.glob(asan_glob) if asan_glob else []
    c.need(not reports and not any("AddressSanitizer" in l for l in lines), "no AddressSanitizer report")
    c.need(leaks(lines) is not None, f"OBS shut down (leaks {leaks(lines)})")
    if not asan_glob:
        print("  note  no report glob given: an instrumented build's report was not looked for")
    return c.done()


def resources(lines):
    out = {}
    for line in lines:
        m = re.search(r"test: resources \[(.*?)\] (.*)$", line)
        if m:
            out[m[1]] = {k: float(v) for k, v in re.findall(r"(\w+)=(-?[\d.]+)", m[2])}
    return out


def growth(a, z):
    return (z - a) / a * 100 if a > 0 else 0.0


def t65(lines):
    c, r = Checks("T65"), resources(lines)
    c.need({"start", "warm", "half", "full"} <= set(r), "four resource samples")
    c.need(sum("test: churn done" in l for l in lines) == 3, "230 sources destroyed while starting")
    c.need(any("test: quit" in l for l in lines) and leaks(lines) is not None, "OBS closed mid-blend")
    if c.failed:
        return c.done()
    half, full = r["half"], r["full"]
    c.need(full["threads"] <= half["threads"] + 2, f"threads {r['start']['threads']:.0f} -> {full['threads']:.0f}")
    for key in ("handles", "gdi", "vram_mb"):
        c.need(half[key] > 0 and growth(half[key], full[key]) <= 2.0, f"{key} half -> full {half[key]:g} -> {full[key]:g}")
    c.need(leaks(lines) <= 1, f"{leaks(lines)} leaks (1 without MilkDOBS)")
    for key in ("private_mb", "user"):  # recorded, not judged: progress.md session 7, finding 7a
        print("  note  " + key + " " + " -> ".join(f"{r[x][key]:g}" for x in ("start", "warm", "half", "full")))
    return c.done()


def t80(lines):
    c, r, b = Checks("T80"), resources(lines), blocks(lines)
    samples = [r[k] for k in sorted(r)]
    c.need(len(samples) == 23, f"23 samples, minute 10 to 120 (got {len(samples)})")
    c.need(len(b) >= 2 and set(b[-1]) == {1, 2, 3}, "three sources to the end")
    c.need(leaks(lines) is not None and leaks(lines) <= 1, f"clean exit, {leaks(lines)} leaks")
    if not samples or len(b) < 2:
        return c.done()
    for key in ("private_mb", "vram_mb", "handles"):
        first, worst = samples[0][key], max(s[key] for s in samples)
        c.need(first > 0 and growth(first, worst) <= 2.0, f"{key} {first:g} -> {samples[-1][key]:g}, worst +{growth(first, worst):.1f} %")
    after = sum(s["repeats"] - b[0].get(n, s)["repeats"] for n, s in b[-1].items())
    c.need(after == 0, f"repeats after minute 10: {after}")
    bad = [l for l in lines if re.search(r"\[milkdobs\].*(rejected|failed|FAILED|TIMED OUT|DID NOT)", l) and "cue_failed=" not in l]
    c.need(not bad, f"no errors in the log ({len(bad)})")
    for line in bad[:10]:
        print("        " + line)
    print("  note  OBS lagged, encoder skipped after minute 10:", lag(lines))
    return c.done()


def read_png(path):
    """(width, height, rows of RGB bytes) of an 8-bit, non-interlaced RGB or RGBA PNG."""
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, packed = 8, b""
    while pos < len(data):
        size, kind = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + size]
        if kind == b"IHDR":
            w, h, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
            assert depth == 8 and colour in (2, 6) and not interlace, "unsupported PNG"
            bpp = 3 if colour == 2 else 4
        elif kind == b"IDAT":
            packed += chunk
        pos += 12 + size
    raw, stride = zlib.decompress(packed), w * bpp
    rows, previous = [], bytearray(stride)
    for y in range(h):
        kind, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride if kind else 0):
            a = row[i - bpp] if i >= bpp else 0
            b, d = previous[i], previous[i - bpp] if i >= bpp else 0
            if kind == 1:
                add = a
            elif kind == 2:
                add = b
            elif kind == 3:
                add = (a + b) // 2
            else:
                p = a + b - d
                add = min((a, b, d), key=lambda v: abs(p - v))
            row[i] = (row[i] + add) & 255
        previous = row
        rows.append(bytes(row) if bpp == 3 else bytes(v for i, v in enumerate(row) if i % 4 != 3))
    return w, h, rows


def read_ppm(path):
    data = open(path, "rb").read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, h = int(m[1]), int(m[2])
    return w, h, [data[m.end() + y * w * 3:m.end() + (y + 1) * w * 3] for y in range(h)]


def lab(rgb):
    r, g, b = (v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in (c / 255 for c in rgb))
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    f = lambda t: t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116
    return 116 * f(y) - 16, 500 * (f(x) - f(y)), 200 * (f(y) - f(z))


def delta_e(shot, reference, step=8):
    """Mean CIE76 over a grid of pixels."""
    w, h, rows = shot
    cache, total, n = {}, 0.0, 0
    for y in range(step // 2, h, step):
        for x in range(step // 2, w, step):
            a, b = rows[y][3 * x:3 * x + 3], reference[2][y][3 * x:3 * x + 3]
            la = cache.get(a) or cache.setdefault(a, lab(a))
            lb = cache.get(b) or cache.setdefault(b, lab(b))
            total += sum((p - q) ** 2 for p, q in zip(la, lb)) ** 0.5
            n += 1
    return total / n


def judge_picture(shot, ppm):
    """mdo-bench writes the rows as GL reads them, bottom first; OBS's screenshot has the top first."""
    c = Checks("T25 (Path R)")
    c.need(shot[:2] == ppm[:2], f"same size {shot[0]}x{shot[1]} and {ppm[0]}x{ppm[1]}")
    if c.failed:
        return c.done()
    upright = (ppm[0], ppm[1], ppm[2][::-1])
    mirrors = {"upside down": ppm, "mirrored": (ppm[0], ppm[1],
               [b"".join(r[i:i + 3] for i in range(len(r) - 3, -1, -3)) for r in upright[2]])}
    right = delta_e(shot, upright)
    wrong = {name: delta_e(shot, other) for name, other in mirrors.items()}
    print(f"  mean dE upright {right:.2f}, " + ", ".join(f"{k} {v:.2f}" for k, v in wrong.items()))
    c.need(all(right < v / 2 for v in wrong.values()), "the orientation is right")
    c.need(right <= 3.0, "mean dE <= 3 (proposed threshold: docs/11 sets it from the first measurement)")
    return c.done()


# ---- docs/11 "Dock": T30-T33, T35 -------------------------------------------------------------------------------

BAR_NS = 4 * 60_000_000_000 // 128  # one bar of the click track (click-128.wav)


def ran(c, lines, obs_leaks=1):
    """The script got to its end, every step did what it said, and OBS closed without a leak of ours.

    `obs_leaks` is what OBS leaks by itself: run-portable.ps1 passes --disable-missing-files-check, and OBS then forgets
    one (empty) list of missing files for each scene collection it loads, the one at start-up included.
    """
    bad = [l for l in lines if re.search(r"\[milkdobs\] test: .*(FAILED|TIMED OUT|DID NOT|-> rejected|unknown)", l)]
    c.need(not bad, f"every script step worked ({len(bad)} did not)")
    for line in bad[:10]:
        print("        " + line)
    c.need(any("test: quit" in l for l in lines), "the script got to its end")
    n = leaks(lines)
    c.need(n is not None and n <= obs_leaks, f"clean exit, {n} leaks ({obs_leaks} without MilkDOBS)")


def rows_of(lines):
    """Each `dock rows <label>` step: {label: (the dock's state, its rows)}."""
    out, rows = {}, {}
    for line in lines:
        m = re.search(r"test: row \[(.*?)\] pos=(\d+) uuid=(\S+) ghost=(\d) shown=(\S*) obs=(\S*) active=(\d) "
                      r"showing=(\d) title=\d+  (.*)$", line)
        if m:
            rows.setdefault(m[1], []).append(dict(pos=int(m[2]), uuid=m[3], ghost=m[4] == "1", shown=m[5],
                                                  active=m[7] == "1", showing=m[8] == "1", name=m[9]))
        m = re.search(r"test: rows \[(.*?)\] rows=\d+ ghosts=\d+ view=(\S+) program_first=(\d) fps=(\d+) "
                      r"preview_off=(\d+) reach=(\S+) crossfade=([\d.]+) studio=(\d) sources=(\S*)$", line)
        if m:
            state = dict(view=m[2], program_first=int(m[3]), fps=int(m[4]), preview_off=int(m[5]), reach=m[6],
                         crossfade=float(m[7]), studio=int(m[8]), sources=set(filter(None, m[9].split(","))))
            out[m[1]] = (state, rows.pop(m[1], []))
    return out


def t30(lines):
    c, shots = Checks("T30"), rows_of(lines)
    ran(c, lines, obs_leaks=0)  # it loads three collections, so it runs with -MissingFilesCheck: OBS leaks nothing then
    wanted = ("before", "edited", "new", "set", "back", "again")
    c.need(all(k in shots for k in wanted), f"all of {', '.join(wanted)} logged (got {', '.join(shots)})")
    if not all(k in shots for k in wanted):
        return c.done()
    for k in wanted:
        state, rows = shots[k]
        uuids = [r["uuid"] for r in rows if not r["ghost"]]
        c.need(len(set(uuids)) == len(uuids) and set(uuids) == state["sources"],
               f"{k}: one strip per source, keyed by UUID ({len(uuids)} rows, {len(state['sources'])} sources)")
    at = lambda k: {r["uuid"]: r["pos"] for r in shots[k][1] if not r["ghost"]}
    names = lambda k: {r["name"]: r["uuid"] for r in shots[k][1] if not r["ghost"]}
    keys = ("view", "program_first", "fps", "preview_off", "reach", "crossfade")
    prefs = lambda k: {key: shots[k][0][key] for key in keys}
    default = dict(view="all", program_first=0, fps=15, preview_off=0, reach="all", crossfade=0.5)

    c.need(sorted(at("before").values()) == list(range(1, 13)), "12 sources at positions 1 to 12")
    removed, renamed = names("before").get("MilkDOBS5"), names("before").get("MilkDOBS3")
    c.need(removed is not None and removed not in at("edited"), "the deleted source has no strip")
    c.need(renamed is not None and names("edited").get("Renamed") == renamed, "the renamed one keeps its strip")
    moved = [u for u, pos in at("before").items() if u != removed and at("edited").get(u) != pos]
    c.need(not moved, f"positions kept through add, delete, rename, duplicate and reference ({len(moved)} moved)")
    added = sorted(n for n, u in names("edited").items() if u not in at("before"))
    c.need(added == ["Added", "MilkDOBS2 copy"], f"add and duplicate make a strip each, a reference none ({added})")
    want = dict(view="all", program_first=1, fps=10, preview_off=0, reach="program", crossfade=0.8)
    c.need(prefs("edited") == want, f"the first collection's preferences took ({prefs('edited')})")
    c.need(not at("new"), f"a new collection has no strips of the other ({len(at('new'))})")
    c.need(prefs("new") == default, f"a new collection starts with the defaults ({prefs('new')})")
    c.need(prefs("set")["view"] == "showing" and prefs("set")["fps"] == 30 and len(at("set")) == 1,
           f"the second collection's preferences took ({prefs('set')})")
    c.need(at("back") == at("edited"), "positions kept over a collection switch")
    c.need(prefs("back") == prefs("edited"), f"back: the first collection's preferences ({prefs('back')})")
    c.need(at("again") == at("set") and prefs("again") == prefs("set"),
           f"again: the second collection's strips and preferences ({prefs('again')})")
    return c.done()


# What MilkDOBS, MilkDOBS2 and MilkDOBS3 have to say at each "dock rows" of m6-t31.txt.
T31_STATES = {
    "direct": "PGM PGM PGM", "nested": "PGM PGM PGM", "other": "Off Off Off", "nest": "Off PGM Off",
    "hidden": "Off PGM PGM", "nest-hidden": "PGM Off PGM", "group-hidden": "PGM PGM Off", "shown": "PGM PGM PGM",
    "studio-preview": "PVW PVW PVW", "studio-nest": "Off PVW Off", "studio-program": "PGM PGM PGM",
    "studio-off": "PGM PGM PGM", "off": "Off Off Off",
}


def t31(lines):
    c, shots = Checks("T31 (without projectors)"), rows_of(lines)
    ran(c, lines)
    for label, want in T31_STATES.items():
        state, rows = shots.get(label, ({}, []))
        by_name = {r["name"]: r for r in rows}
        got = " ".join(by_name[n]["shown"] if n in by_name else "?" for n in ("MilkDOBS", "MilkDOBS2", "MilkDOBS3"))
        c.need(got == want, f"{label}: {got} (expected {want})")
        wrong = [r["name"] for r in rows
                 if r["shown"] != ("PGM" if r["active"] else "PVW" if r["showing"] else "Off")]
        c.need(rows and not wrong, f"{label}: PGM = obs_source_active, PVW = showing but not active {wrong or ''}")
    studio = [k for k in T31_STATES if k in shots and shots[k][0]["studio"] == 1]
    c.need(studio == ["studio-preview", "studio-nest", "studio-program"], f"Studio mode on for {studio}")
    table = [v.split() for v in T31_STATES.values()]
    changes = sum(a != b for x, y in zip(table, table[1:]) for a, b in zip(x, y))
    m = next((m for l in lines for m in [re.search(r"test: watch changes=(\d+) max_lag_ticks=(\d+) behind=(\d+)", l)] if m), None)
    c.need(m is not None and int(m[1]) >= changes, f"the watch saw {m[1] if m else 0} changes (at least {changes})")
    c.need(m is not None and int(m[2]) <= 1 and int(m[3]) == 0,
           f"correct within 1 UI tick (most {m[2] if m else '?'} ticks, {m[3] if m else '?'} rows still behind)")
    return c.done()


TIMING = re.compile(r"\[milkdobs\] (MilkDOBS\d*): take (\d+) timing: quantize=(\S+) boundary_v=(-?\d+) fired_v=(-?\d+) "
                    r"error_frames=(-?\d+) late_frames=(-?\d+)")
TOOK = re.compile(r"\[milkdobs\] (MilkDOBS\d*): take (\d+) \((?:blend|cut)\) -> (.*)$")


def takes_of(lines):
    """Every take in order: {name, preset, quantize, boundary, error, line number}."""
    presets, out = {}, []
    for i, line in enumerate(lines):
        m = TOOK.search(line)
        if m:
            presets[(m[1], m[2])] = m[3]
        m = TIMING.search(line)
        if m:
            out.append(dict(name=m[1], preset=presets.get((m[1], m[2])), quantize=m[3], boundary=int(m[4]),
                            error=int(m[6]), at=i))
    return out


def t32(lines):
    c = Checks("T32")
    ran(c, lines)
    ready, slow = ["MilkDOBS", "MilkDOBS2", "MilkDOBS3"], "MilkDOBS4"
    # The bus answers a take it accepted with "queued" (for a boundary); "accepted" is for commands that act at once.
    start = next((i for i, l in enumerate(lines) if "[milkdobs] test: take_all -> queued (targets 4)" in l), None)
    c.need(start is not None, "TAKE ALL was accepted")
    if start is None:
        return c.done()
    # The strips arm on their own threads, before or after that line: look from the script's previous step on.
    start = max((i for i in range(start) if "[milkdobs] test: " in lines[i]), default=start)
    c.need(any(f"{slow}: test: READY of " in l for l in lines), "strip 4's cue was held back (MILKDOBS_TEST_SLOW_CUE)")
    takes = [t for t in takes_of(lines) if t["at"] > start]
    first = {n: next((t for t in takes if t["name"] == n), None) for n in ready + [slow]}
    c.need(all(first.values()), f"all four took ({', '.join(n for n, t in first.items() if t)})")
    if not all(first.values()):
        return c.done()
    armed = {}
    for line in lines[start:]:
        m = re.search(r"\[milkdobs\] (MilkDOBS\d*): armed (\S+) at (-?\d+)", line)
        if m:
            armed.setdefault(m[1], (m[2], int(m[3])))
    vb = first[ready[0]]["boundary"]
    c.need(len({armed.get(n) for n in first}) == 1 and armed.get(slow, ("now",))[0] == "bar",
           f"all four armed for one bar boundary ({sorted(set(armed.values()))})")
    c.need(all(first[n]["quantize"] == "bar" and first[n]["boundary"] == vb and first[n]["error"] == 0 for n in ready),
           "the 3 READY strips fire on the same Vb, on the frame")
    late = first[slow]["boundary"] - vb
    c.need(late > BAR_NS // 2, f"the fourth slips: {late / 1e9:.3f} s later")
    slips = [l for l in lines[start:] if "director slip:" in l]
    c.need(slips and all(f"{slow}: director slip:" in l for l in slips), f"only the fourth slips ({len(slips)} slips)")
    return c.done()


def same_file(a, b):
    """The same path. A strip's own choice is logged with the scan's backslashes, a cue by name with slashes."""
    return a is not None and b is not None and a.replace("\\", "/") == b.replace("\\", "/")


def t33(lines):
    c = Checks("T33")
    ran(c, lines)
    presses = [i for i, l in enumerate(lines) if "test: dock press strip1.next" in l]
    c.need(len(presses) == 3, f"three presses of Next on strip 1 ({len(presses)})")
    takes = takes_of(lines)
    for n, (start, end) in enumerate(zip(presses, presses[1:] + [len(lines)]), 1):
        here = lambda name: [t for t in takes if t["name"] == name and start < t["at"] < end]
        source, linked, follower = here("MilkDOBS"), here("MilkDOBS2"), here("MilkDOBS3")
        c.need(len(source) == 1 and len(linked) == 1,
               f"press {n}: one take each on the linked strips ({len(source)}, {len(linked)})")
        if len(source) != 1 or len(linked) != 1:
            continue
        c.need(source[0]["boundary"] == linked[0]["boundary"] and source[0]["quantize"] == "bar",
               f"press {n}: the linked strips fire together, on a bar")
        copy = [t for t in follower if same_file(t["preset"], source[0]["preset"])]
        late = (copy[0]["boundary"] - source[0]["boundary"]) if copy else None
        c.need(late is not None and abs(late - 2 * BAR_NS) <= 150_000_000,
               f"press {n}: the follower copies the preset 2 bars later "
               f"({'never' if late is None else '%.3f s' % (late / 1e9)}, 2 bars are {2 * BAR_NS / 1e9:.3f} s)")
    return c.done()


def seconds_of(text):
    h, m, s = text.split(":")
    return int(h) * 3600 + int(m) * 60 + float(s)


def t35(lines, samples):
    c = Checks("T35")
    ran(c, lines)
    gpu = [(seconds_of(t), float(a) + float(b)) for t, a, b in (l.split(",") for l in samples[1:] if l.strip())]
    marks = {}
    for i, line in enumerate(lines):
        m = re.search(r"^(\d\d:\d\d:\d\d\.\d+): .*test: obsstats \[(\S+)\] .*steady_ns=(\d+)", line)
        if m:
            strips = {}
            for later in lines[i + 1:]:
                s = stats_of(later)
                if not s:
                    break
                strips[s["uuid"]] = s
            marks[m[2]] = dict(at=seconds_of(m[1]), steady=int(m[3]), strips=strips)
    result = {}
    for name in ("closed", "open", "preview", "closed2"):
        a, z = marks.get(name + "-begin"), marks.get(name + "-end")
        ok = bool(a and z and len(a["strips"]) == 8 and set(a["strips"]) == set(z["strips"]))
        c.need(ok, f"{name}: both ends of the window logged, 8 strips")
        if not ok:
            continue
        span = (z["at"] - a["at"]) % 86400  # a run over midnight
        inside = [g for t, g in gpu if (t - a["at"]) % 86400 <= span]
        seconds = (z["steady"] - a["steady"]) / 1e9
        any_a, any_z = next(iter(a["strips"].values())), next(iter(z["strips"].values()))
        result[name] = dict(
            gpu=sum(inside) / len(inside) if inside else 0.0, samples=len(inside),
            repeats=sum(z["strips"][u]["repeats"] - a["strips"][u]["repeats"] for u in a["strips"]),
            drawn=(int(any_z.get("display_frames", 0)) - int(any_a.get("display_frames", 0))) / max(seconds, 1e-9),
            displays=int(any_z.get("displays", 0)), previews=int(any_z.get("cue_previews", 0)))
        r = result[name]
        print(f"  note  {name}: GPU {r['gpu']:.1f} % ({r['samples']} samples), repeats {r['repeats']}, "
              f"{r['displays']} displays, {r['drawn']:.0f} pictures/s, cue previews {r['previews']}")
        c.need(r["samples"] >= 15, f"{name}: {r['samples']} GPU samples (at least 15)")
    if len(result) < 4:
        return c.done()
    c.need(result["closed"]["drawn"] < 1 and result["closed2"]["drawn"] < 1, "nothing is drawn with the dock closed")
    c.need(result["open"]["displays"] >= 8 and result["open"]["drawn"] >= 0.8 * 8 * 15,
           "open: 8 thumbnails at about 15 fps each")
    c.need(result["preview"]["previews"] >= 1, "preview: a cue preview is open")
    base_gpu = (result["closed"]["gpu"] + result["closed2"]["gpu"]) / 2
    base_repeats = max(result["closed"]["repeats"], result["closed2"]["repeats"])
    for name in ("open", "preview"):
        added = result[name]["gpu"] - base_gpu
        c.need(added <= 5.0, f"{name}: the dock adds {added:.1f} % GPU (at most 5)")
        c.need(result[name]["repeats"] <= base_repeats,
               f"{name}: no MilkDOBS repeats compared with the dock closed ({result[name]['repeats']} vs {base_repeats})")
    return c.done()


def dock_cases():
    done = ["[milkdobs] test: quit", "Number of memory leaks: 1"]

    def shot(label, rows, view="all", first=0, fps=15, reach="all", fade=0.5, studio=0):
        out = [f"[milkdobs] test: row [{label}] pos={pos} uuid={u} ghost=0 shown={tally} obs={tally} "
               f"active={int(tally == 'PGM')} showing={int(tally != 'Off')} title={pos}  {name}"
               for pos, u, name, tally in rows]
        return out + [f"[milkdobs] test: rows [{label}] rows={len(rows)} ghosts=0 view={view} program_first={first} "
                      f"fps={fps} preview_off=0 reach={reach} crossfade={fade:.3f} studio={studio} "
                      f"sources={','.join(r[1] for r in rows)}"]

    before = [(i, f"u{i}", "MilkDOBS" if i == 1 else f"MilkDOBS{i}", "PGM") for i in range(1, 13)]
    edited = [(p, u, "Renamed" if p == 3 else n, t) for p, u, n, t in before if p != 5]
    edited += [(13, "a", "Added", "PGM"), (14, "d", "MilkDOBS2 copy", "PGM")]
    mine = dict(first=1, fps=10, reach="program", fade=0.8)
    other = [(1, "o", "Other one", "PGM")]

    clean = [done[0], "Number of memory leaks: 0"]

    def collections(new_prefs={}, back=edited, end=clean):
        return (shot("before", before, **mine) + shot("edited", edited, **mine) + shot("new", [], **new_prefs)
                + shot("set", other, view="showing", fps=30) + shot("back", back, **mine)
                + shot("again", other, view="showing", fps=30) + end)

    assert t30(collections()) == 0
    assert t30(collections(end=done)) == 1  # one leak is ours when OBS has none
    assert t30(collections(new_prefs=mine)) == 1  # the new collection inherited them
    assert t30(collections(back=[(p + 1, u, n, t) for p, u, n, t in edited])) == 1

    def tally(watch="changes=30 max_lag_ticks=1 behind=0", wrong=None):
        out = []
        for label, states in T31_STATES.items():
            words = states.split()
            if label == wrong:
                words[1] = "PVW" if words[1] == "Off" else "Off"
            rows = [(i + 1, f"u{i}", n, words[i]) for i, n in enumerate(("MilkDOBS", "MilkDOBS2", "MilkDOBS3"))]
            out += shot(label, rows, studio=int(label.startswith("studio-") and label != "studio-off"))
        return out + [f"[milkdobs] test: watch {watch} ticks=900"] + done

    assert t31(tally()) == 0
    assert t31(tally(watch="changes=30 max_lag_ticks=2 behind=0")) == 1
    assert t31(tally(watch="changes=3 max_lag_ticks=1 behind=0")) == 1
    assert t31(tally(wrong="hidden")) == 1
    assert t31([l for l in tally() if "watch" not in l]) == 1

    def take(name, n, boundary, preset="x.milk", quantize="bar", error=0):
        return [f"[milkdobs] {name}: take {n} (blend) -> {preset}",
                f"[milkdobs] {name}: take {n} timing: quantize={quantize} boundary_v={boundary} fired_v={boundary} "
                f"error_frames={error} late_frames=0"]

    def all_take(fourth=10_000_000_000 + BAR_NS, third=10_000_000_000, slips=("MilkDOBS4",), answer="queued (targets 4)",
                 arm3=10_000_000_000):
        names = ("MilkDOBS", "MilkDOBS2", "MilkDOBS3", "MilkDOBS4")
        out = ["[milkdobs] MilkDOBS4: test: READY of grey.milk held back 2500 ms (MILKDOBS_TEST_SLOW_CUE)",
               "[milkdobs] test: cue -> accepted (targets 1)"]
        arms = [f"[milkdobs] {n}: armed bar at {arm3 if n == 'MilkDOBS3' else 10_000_000_000} (auto)" for n in names]
        out += arms[:3] + [f"[milkdobs] test: take_all -> {answer}"] + arms[3:]  # as in the first run's log
        out += take("MilkDOBS", 1, 10_000_000_000) + take("MilkDOBS2", 1, 10_000_000_000) + take("MilkDOBS3", 1, third)
        out += [f"[milkdobs] {n}: director slip: cue_not_ready" for n in slips]
        return out + take("MilkDOBS4", 1, fourth) + done

    assert t32(all_take()) == 0
    assert t32(all_take(fourth=10_000_000_000)) == 1  # it did not slip
    assert t32(all_take(third=10_000_000_000 + BAR_NS)) == 1
    assert t32(all_take(slips=("MilkDOBS3", "MilkDOBS4"))) == 1
    assert t32(all_take(arm3=10_000_000_000 + BAR_NS)) == 1
    assert t32(all_take(answer="rejected no_clock (targets 0)")) == 1
    assert t32(all_take(answer="queued (targets 3)")) == 1

    def followed(offset=2 * BAR_NS, linked=0, copy="p.milk"):
        out = []
        for n in range(1, 4):
            v = n * 20_000_000_000
            out += ["[milkdobs] test: dock press strip1.next done (500x1000) floating at 0,0"]
            out += take("MilkDOBS", n, v, "p.milk") + take("MilkDOBS2", n, v + linked, "q.milk")
            out += take("MilkDOBS3", n, v + offset, copy)
        return out + done

    assert t33(followed()) == 0 and t33(followed(offset=2 * BAR_NS + 100_000_000)) == 0
    assert t33(followed(offset=BAR_NS)) == 1
    assert t33(followed(linked=BAR_NS)) == 1
    assert t33(followed(copy="other.milk")) == 1
    assert same_file(r"D:\a b\p.milk", "D:/a b/p.milk") and not same_file(r"D:\a\p.milk", "D:/b/p.milk")
    assert not same_file(None, None)

    def thumbnails(open_gpu=14.0, open_repeats=0, open_drawn=120):
        log, csv, clock = [], ["time,obs,dwm"], 36_000
        hms = lambda t: "%02d:%02d:%06.3f" % (t // 3600, t % 3600 // 60, t % 60)
        frames = repeats = 0
        for name, load, rate, shown, preview in (("closed", 10.0, 0, 0, 0), ("open", open_gpu, open_drawn, 8, 0),
                                                 ("preview", 14.5, 75, 6, 1), ("closed2", 10.0, 0, 0, 0)):
            for edge in ("begin", "end"):
                log.append(f"{hms(clock)}: [milkdobs] test: obsstats [{name}-{edge}] obs_lagged_frames=0 "
                           f"steady_ns={clock}000000000")
                log += [f"[milkdobs] test: stats uuid={VIZ}0{i} repeats={repeats} displays={shown} "
                        f"display_frames={frames} cue_previews={preview} audio_late_by_us" for i in range(1, 9)]
                if edge == "begin":
                    csv += [f"{hms(clock + s)},{load - 1},1" for s in range(1, 30)]
                    clock += 30
                    frames += rate * 30
                    repeats += open_repeats if name == "open" else 0
            clock += 10
        return log + done, csv

    assert t35(*thumbnails()) == 0
    assert t35(*thumbnails(open_gpu=15.5)) == 1
    assert t35(*thumbnails(open_repeats=1)) == 1
    assert t35(*thumbnails(open_drawn=40)) == 1


def cases():
    dock_cases()

    def st(n, **kw):
        d = dict(status="Ok", level=0.0, onsets=0, peak_hz=0, key=MUSIC + "0%d" % n, repeats=0)
        d.update(kw)
        return (f"[milkdobs] test: stats uuid={VIZ}0{n} status={d['status']} repeats={d['repeats']} render_us p50=5 p99=90 "
                f"takes=70 live='a b.milk' fade=1.0000 cross_gain=1.0000 picture_level=1.0000 audio_late_by_us p50=1 p99=2 level={d['level']} onsets={d['onsets']} "
                f"audio_key={d['key']} peak_hz={d['peak_hz']}")

    one = stats_of(st(1, level=0.5, key=""))
    assert one["render_p99"] == 90 and one["live"] == "a b.milk" and one["audio_key"] == "" and one["level"] == 0.5
    assert [sorted(b) for b in blocks([st(1), st(2), st(1), st(2)])] == [[1, 2], [1, 2]]
    tone = lambda **kw: st(2, level=0.19, peak_hz=996, **kw)
    mute = [st(1), tone(), st(1), tone(), st(1), st(2), st(1, onsets=3), tone()]
    assert t10_mute(mute) == 0 and t10_mute(mute[:4] + [st(1), tone()] + mute[6:]) == 1
    res = lambda tag, h: f"test: resources [{tag}] threads=70 handles={h} gdi=65 user=9 private_mb=600.0 vram_mb=100.0"
    life = ["test: churn done"] * 3 + ["test: quit", "Number of memory leaks: 1"]
    base = [res("start", 2000), res("warm", 2000), res("half", 2000)]
    assert t65(base + [res("full", 2010)] + life) == 0 and t65(base + [res("full", 2100)] + life) == 1
    soak = [st(n) for n in (1, 2, 3)] + [res(f"m{m:03d}", 2000) for m in range(10, 121, 5)]
    end = [st(n) for n in (1, 2, 3)] + ["Number of memory leaks: 1"]
    assert t80(soak + end) == 0 and t80(soak + [st(1, repeats=1)] + end[1:]) == 1
    begin, end24 = (f"test: obsstats [storm-{x}] obs_lagged_frames=0 video_skipped_frames=0 steady_ns=1" for x in ("begin", "end"))
    fell = "[milkdobs] MilkDOBS: status InteropFallback: OBS could not lock the shared textures"
    after = st(1, status="InteropFallback") + " delivery=readback"
    assert t24([fell, begin, end24, after], "read") == 0 and t24([fell, begin, end24, after], "publish") == 1
    assert t24([begin, end24, st(1) + " delivery=zero_copy"], "read") == 1
    cfg = lambda tag, pos, **kw: f"test: settings [{tag}] pos={pos} uuid={VIZ}0{pos} {json.dumps(kw)}"
    assert settings_lines([cfg("x", 1, fade=0.5)], "x")[1]["fade"] == 0.5 and not settings_lines([cfg("x", 1)], "y")
    w, h = 16, 16
    rows = [bytes(v for x in range(w) for v in (250 if x < 8 else 10, 250 if y < 4 else 10, 60)) for y in range(h)]
    chunk = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        png, ppm = os.path.join(tmp, "a.png"), os.path.join(tmp, "a.ppm")
        filtered = b"".join(b"\x01" + bytes((r[i] - (r[i - 3] if i >= 3 else 0)) & 255 for i in range(len(r))) for r in rows)
        open(png, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                              + chunk(b"IDAT", zlib.compress(filtered)) + chunk(b"IEND", b""))
        open(ppm, "wb").write(b"P6\n16 16\n255\n" + b"".join(rows[::-1]))
        assert read_png(png)[2] == rows
        assert judge_picture(read_png(png), read_ppm(ppm)) == 0
        assert judge_picture((w, h, rows[::-1]), read_ppm(ppm)) == 1


def selftest():
    output = io.StringIO()  # the made-up failures print FAIL lines, which would only confuse
    try:
        with contextlib.redirect_stdout(output):
            cases()
    except AssertionError:
        print(output.getvalue())
        raise
    print("selftest ok")
    return 0


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    test, args = argv[0], argv[1:]
    single = {"t10-mute": t10_mute, "t10-two": t10_two, "t11-audio": t11_audio, "t30": t30, "t31": t31, "t32": t32,
              "t33": t33, "t51": t51, "t65": t65, "t80": t80}
    if test == "selftest":
        return selftest()
    if test in single:
        return single[test](read(args[0]))
    if test == "t11-collection":
        return t11_collection(read(args[0]), read(args[1]))
    if test == "t35":
        return t35(read(args[0]), read(args[1]))
    if test == "t24":
        return t24(read(args[0]), args[1])
    if test == "t21":
        return t21(read(args[0]), read(args[1]), "--zero-copy" in args)
    if test == "t25":
        return judge_picture(read_png(args[0]), read_ppm(args[1]))
    if test == "t50":
        return t50(read(args[0]), read(args[1]))
    if test == "t52":
        return t52(read(args[0]), args[1])
    if test == "t64":
        return t64(read(args[0]), args[1] if len(args) > 1 else None)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
