# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Judges the host tests of docs/11 from their OBS logs (run-portable.ps1). Exit code 0 is PASS. See README.md.

  python -I summarize-host.py t10-mute|t10-two|t11-audio|t51|t65|t80 <obs log>
  python -I summarize-host.py t11-collection <obs log> <reopen log>
  python -I summarize-host.py t21 <obs log> <baseline log> [--zero-copy]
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


def cases():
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
    single = {"t10-mute": t10_mute, "t10-two": t10_two, "t11-audio": t11_audio, "t51": t51, "t65": t65, "t80": t80}
    if test == "selftest":
        return selftest()
    if test in single:
        return single[test](read(args[0]))
    if test == "t11-collection":
        return t11_collection(read(args[0]), read(args[1]))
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
