# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Judges app-fixes-texture.ps1, app-fixes-unicode.ps1, subject-alpha.ps1 and chain.ps1. Exit code 0 is PASS.

  python -I app-fixes-judge.py texture <obs log> <first screenshot.png> <second screenshot.png>
  python -I app-fixes-judge.py unicode <obs log>
  python -I app-fixes-judge.py subject <screenshot.png>
  python -I app-fixes-judge.py selftest

texture: a video with a red top left, green top right, blue bottom left and white bottom right quarter is the preset
texture of a preset that only shows it. PASS:
  1. the first screenshot has those colours at the middle of those quarters (a channel that should be on >= 180, one
     that should be off <= 80), so the texture is neither upside down nor mirrored;
  2. the second screenshot, taken after the setting went to None, is black there (every channel <= 20);
  3. the first stats line says tex_in=bound with tex_captures above 0, the last says tex_in=none.

unicode: the preset folder, one preset and a folder inside it have names outside ASCII and no ANSI code page. PASS:
  1. the source found 2 presets in the folder, read both, and never said NoPresets;
  2. LIVE is the first at the start, the second after one take and the first again after two, each take counted and
     no cue failed;
  3. audio_skipped_frames is below 48000 (1 s) at the end, although a deck was parked about 4 s before the second take.
"""
import importlib.util
import os
import sys

# The names app-fixes-unicode.ps1 gives its presets, in the order the source lists them.
FIRST = "Gl\u00fchen \u2728.milk"
SECOND = "\u65e5\u672c/\u6ce2.milk"
QUARTERS = (("top left", 0.25, 0.25, (1, 0, 0)), ("top right", 0.75, 0.25, (0, 1, 0)),
            ("bottom left", 0.25, 0.75, (0, 0, 1)), ("bottom right", 0.75, 0.75, (1, 1, 1)))


def host():
    """summarize-host.py, beside this file: its log, PNG and check helpers."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "summarize-host.py")
    spec = importlib.util.spec_from_file_location("summarize_host", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def patch(shot, fx, fy):
    """Mean RGB of the tenth of the picture's width and height around (fx, fy)."""
    w, h, rows = shot
    xs = range(int(w * (fx - 0.05)), int(w * (fx + 0.05)))
    ys = range(int(h * (fy - 0.05)), int(h * (fy + 0.05)))
    total = [sum(rows[y][3 * x + c] for y in ys for x in xs) for c in range(3)]
    return tuple(t // (len(xs) * len(ys)) for t in total)


def texture(lines, first, second):
    h = host()
    c = h.Checks("app-fixes texture orientation")
    stats = [s for s in (h.stats_of(line) for line in lines) if s]
    c.need(len(stats) >= 2, f"{len(stats)} stats lines")
    if stats:
        c.need(stats[0].get("tex_in") == "bound" and int(stats[0].get("tex_captures", 0)) > 0,
               f"the texture was in use: tex_in={stats[0].get('tex_in')} tex_captures={stats[0].get('tex_captures')}")
        c.need(stats[-1].get("tex_in") == "none", f"None lets it go: tex_in={stats[-1].get('tex_in')}")
    for name, fx, fy, on in QUARTERS:
        rgb = patch(first, fx, fy)
        c.need(all(v >= 180 if o else v <= 80 for v, o in zip(rgb, on)), f"{name} is {rgb}, expected {on} on/off")
        black = patch(second, fx, fy)
        c.need(max(black) <= 20, f"{name} after None is black: {black}")
    return c.done()


def subject(shot):
    """subject-alpha.ps1: yellow (alpha and picture) on the left, black on the right."""
    c = host().Checks("the subject's alpha comes from the source")
    left, right = patch(shot, 0.25, 0.5), patch(shot, 0.75, 0.5)
    c.need(left[0] >= 180 and left[1] >= 180 and left[2] <= 80, f"the opaque half is {left}, expected yellow")
    c.need(max(right) <= 20, f"the see-through half is {right}, expected black")
    return c.done()


def unicode(lines):
    h = host()
    c = h.Checks("app-fixes non-ASCII preset folder")
    found = [line for line in lines if "[milkdobs]" in line and " presets in '" in line]
    c.need(bool(found) and all(": 2 presets in '" in line for line in found),
           "the source found 2 presets: " + (found[0].split("[milkdobs] ")[-1] if found else "no scan line"))
    c.need(not any("could not read preset" in line for line in lines), "every preset file was read")
    c.need(not any("status NoPresets" in line for line in lines), "never NoPresets")
    stats = [s for s in (h.stats_of(line) for line in lines) if s]
    c.need(len(stats) == 3, f"{len(stats)} stats lines (3 expected)")
    if len(stats) == 3:
        live = [(s["live"] or "").replace("\\", "/") for s in stats]
        c.need(live == [FIRST, SECOND, FIRST], f"LIVE went {live}".encode("ascii", "backslashreplace").decode())
        takes = [int(s.get("takes", -1)) for s in stats]
        c.need(takes == [0, 1, 2] and int(stats[-1].get("cue_failed", -1)) == 0,
               f"takes {takes}, cue_failed {stats[-1].get('cue_failed')}")
        skipped = int(stats[-1].get("audio_skipped_frames", -1))
        c.need(0 <= skipped < 48000, f"audio_skipped_frames {skipped}")
    return c.done()


def selftest():
    h = host()

    def shot(colours):  # 40 x 40, one colour a quarter
        rows = []
        for y in range(40):
            left, right = colours[0:2] if y < 20 else colours[2:4]
            rows.append(bytes(left) * 20 + bytes(right) * 20)
        return 40, 40, rows

    def stats(**kw):
        values = dict(tex_in="bound", tex_captures=9, takes=0, cue_failed=0, audio_skipped_frames=0, live=FIRST)
        values.update(kw)
        live = values.pop("live")
        body = " ".join(f"{k}={v}" for k, v in values.items())
        return f"[milkdobs] test: stats uuid=u {body} live='{live}' fade=1.0000"

    red, green, blue, white, black = (250, 10, 10), (10, 250, 10), (10, 10, 250), (250, 250, 250), (0, 0, 0)
    dark = shot([black] * 4)
    log = [stats(), stats(tex_in="none")]
    assert texture(log, shot([red, green, blue, white]), dark) == 0
    assert texture(log, shot([blue, white, red, green]), dark) != 0  # upside down
    assert texture(log, shot([green, red, white, blue]), dark) != 0  # mirrored
    assert texture(log, shot([red, green, blue, white]), shot([red] * 4)) != 0  # still showing after None
    assert texture([stats(tex_in="none", tex_captures=0), log[1]], shot([red, green, blue, white]), dark) != 0

    yellow = (250, 250, 5)
    assert subject(shot([yellow, black, yellow, black])) == 0
    assert subject(shot([green, black, green, black])) != 0  # the alpha was lost

    scan = "[milkdobs] MilkDOBS: 2 presets in 'C:\\x'"
    good = [scan, stats(), stats(takes=1, live=SECOND), stats(takes=2)]
    assert unicode(good) == 0
    assert unicode([scan.replace(" 2 ", " 0 "), "[milkdobs] MilkDOBS: status NoPresets"]) != 0
    assert unicode(good[:2] + [stats(takes=1), stats(takes=2)]) != 0  # the second preset never went live
    assert unicode(good[:3] + [stats(takes=2, audio_skipped_frames=190000)]) != 0
    assert h.read_png and h.stats_of(stats())["live"] == FIRST
    print("selftest PASS")
    return 0


def main(argv):
    sys.stdout.reconfigure(errors='replace')  # preset names hold characters a console code page cannot print
    if argv[:1] == ["selftest"]:
        return selftest()
    if argv[:1] == ["texture"] and len(argv) == 4:
        h = host()
        return texture(h.read(argv[1]), h.read_png(argv[2]), h.read_png(argv[3]))
    if argv[:1] == ["subject"] and len(argv) == 2:
        return subject(host().read_png(argv[1]))
    if argv[:1] == ["unicode"] and len(argv) == 2:
        return unicode(host().read(argv[1]))
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
