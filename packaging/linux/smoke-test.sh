#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Starts an installed OBS with the packaged plugin on a virtual X11 display, with Mesa's software renderer:
#
#   bash packaging/linux/smoke-test.sh <tarball> <folder for the log and the pictures>
#
# It uses a new HOME, so no OBS profile is touched, and the plugin's own test hook, so nothing is typed or clicked. What a
# pass means: the module loads in this OBS, projectM renders in it, the docks and their live pictures open on X11, a take
# happens, the picture has the right colours the right way up, OSC arrives, and OBS closes by itself without leaking more
# than it does without the module. It says nothing about speed, a real GPU, a desktop session or Wayland.
# Needs: obs-studio, xvfb, python3 with PIL.
set -euo pipefail
tree=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
tarball=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")

home=$(mktemp -d)
config="$home/.config/obs-studio"
mkdir -p "$config/plugins" "$config/basic/profiles/Smoke" "$config/basic/scenes" "$config/plugin_config/milkdobs" "$home/run"
chmod 700 "$home/run"
python3 -I "$tree/obs/tests/host/make-click-track.py" "$home/click.wav" 128 30

# As obs/tests/host/run-portable.ps1: without these OBS opens its first-run wizard, which would block the close.
printf '[General]\nFirstRun=true\nConfirmOnExit=false\n\n[Basic]\nProfile=Smoke\nProfileDir=Smoke\nSceneCollection=Smoke\nSceneCollectionFile=Smoke\nConfigOnNewProfile=false\n' >"$config/user.ini"
printf '[General]\nLastVersion=553648131\nEnableAutoUpdates=false\n' >"$config/global.ini"
printf '[General]\nName=Smoke\n\n[Output]\nMode=Simple\n\n[SimpleOutput]\nFilePath=%s\n\n[Video]\nBaseCX=640\nBaseCY=360\nOutputCX=640\nOutputCY=360\nFPSType=1\nFPSInt=30\n' "$out" >"$config/basic/profiles/Smoke/basic.ini"
echo '{"osc_enabled": true, "osc_port": 9010}' >"$config/plugin_config/milkdobs/controller.json"
# Its own folder of just these two: the take goes from the first to the second, which the pictures are checked against.
# Presets added beside the other test presets must not change which one that is.
for preset in clap/flash-on-beat.milk colour/quadrants.milk; do
  mkdir -p "$home/presets/$(dirname "$preset")"
  cp "$tree/obs/tests/host/presets/$preset" "$home/presets/$preset"
done
scene="$home/Smoke.json"
python3 -I - "$home/click.wav" "$home/presets" "$scene" <<'PY'
import json, sys
wav, presets, out = sys.argv[1:]
music, viz, scene = ("6d696c6b-646f-4273-8d%s" % s for s in ("75-736963000001", "76-697a00000001", "73-63656e650001"))
def item(name, uuid, n):
    return {"name": name, "source_uuid": uuid, "visible": True, "locked": False, "id": n, "pos": {"x": 0.0, "y": 0.0},
            "scale": {"x": 1.0, "y": 1.0}, "align": 5, "bounds_type": 0, "rot": 0.0}
json.dump({
    "name": "Smoke", "current_scene": "Smoke", "current_program_scene": "Smoke", "scene_order": [{"name": "Smoke"}],
    "groups": [], "transitions": [], "current_transition": "Cut", "transition_duration": 300,
    "sources": [
        {"name": "Smoke", "uuid": scene, "id": "scene", "versioned_id": "scene",
         "settings": {"id_counter": 2, "custom_size": False, "items": [item("Music", music, 1), item("MilkDOBS", viz, 2)]}},
        {"name": "Music", "uuid": music, "id": "ffmpeg_source", "versioned_id": "ffmpeg_source", "mixers": 1, "volume": 1.0,
         "settings": {"is_local_file": True, "local_file": wav, "looping": True, "restart_on_activate": False,
                      "close_when_inactive": False}},
        {"name": "MilkDOBS", "uuid": viz, "id": "milkdobs_visualizer", "versioned_id": "milkdobs_visualizer_v1",
         "settings": {"settings_version": 1, "audio_source_uuid": music, "audio_source_name": "Music",
                      "preset_folder": presets, "take_style": "blend", "blend_seconds": 1.0, "auto_mode": "manual",
                      "quantize": "now", "width": 640, "height": 360}},
    ]}, open(out, "w"))
PY
cp "$scene" "$config/basic/scenes/Smoke.json"

export HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_RUNTIME_DIR="$home/run" LIBGL_ALWAYS_SOFTWARE=1 QT_QPA_PLATFORM=xcb
start_obs() { # seconds until it is killed. Its process id goes into $home/pid.
  timeout --kill-after=10 "$1" xvfb-run -a -s "-screen 0 1600x1000x24" \
    sh -c 'echo $$ >"$0"; exec obs "$@"' "$home/pid" --multi --unfiltered_log --disable-shutdown-check --disable-missing-files-check --disable-updater \
    --profile Smoke --collection Smoke --scene Smoke
}
newest_log() { ls -t "$config/logs/"*.txt 2>/dev/null | head -n 1 || true; }
leaks() { sed -nE 's/.*Number of memory leaks: ([0-9]+).*/\1/p' "$1"; }

# Without the module, for the leak count. OBS closes its window on SIGINT.
start_obs 60 >"$out/baseline-stdout.log" 2>&1 &
baseline=$!
sleep 12
kill -INT "$(cat "$home/pid")" || true
wait $baseline || true
baseline_leaks=none
if [ -n "$(newest_log)" ]; then
  cp "$(newest_log)" "$out/obs-baseline.log"
  baseline_leaks=$(leaks "$out/obs-baseline.log")
  rm "$config/logs/"*.txt
fi

tar -xzf "$tarball" -C "$config/plugins"
cp "$scene" "$config/basic/scenes/Smoke.json" # the baseline run has saved it without knowing the source
export MILKDOBS_TEST_SCRIPT="$tree/obs/tests/host/linux-smoke.txt" MILKDOBS_TEST_SHOTS="$out"
unset WAYLAND_DISPLAY
(until grep -qs 'LIVE frames shown' "$config/logs/"*.txt; do sleep 1; done; python3 -I - <<'PY'
import socket
# /milkdobs/master/hold, no arguments, twice: on and off again
packet = b"/milkdobs/master/hold\0\0\0" + b",\0\0\0"
for _ in range(2):
    socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(packet, ("127.0.0.1", 9010))
PY
) &
osc=$!
code=0
start_obs 240 >"$out/stdout.log" 2>&1 || code=$?
kill $osc 2>/dev/null || true
log=$(newest_log)
if [ -z "$log" ]; then
  tail -n 50 "$out/stdout.log"
  echo "OBS wrote no log (exit code $code)" >&2
  exit 1
fi
cp "$log" "$out/obs.log"
grep -E 'OBS [0-9]|OpenGL loaded|Platform:|milkdobs|memory leaks' "$out/obs.log" || true
rm -rf "$home"

bad=0
need() { # what, pattern
  if grep -qE "$2" "$out/obs.log"; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi
}
never() {
  if grep -E "$2" "$out/obs.log"; then echo "FAIL  $1"; bad=1; else echo "ok    $1"; fi
}
echo "exit code $code"
[ $code = 0 ] || bad=1
need 'the module loads' '\[milkdobs\] module loaded'
need 'projectM is the one in the package' 'projectM .* loaded from .*/plugins/milkdobs/bin/64bit/libprojectM-4\.so'
need 'LIVE frames' 'test: wait_live LIVE frames shown'
need 'the take' 'test: take -> (accepted|queued)'
need 'the take on screen, by readback, with audio' 'test: stats .* audio_packets=[1-9].* takes=[1-9].* delivery=readback'
need 'live pictures in the dock' 'test: stats .* displays=[1-9][0-9]* display_frames=[1-9]'
need 'OSC' 'OSC closed: 2 packets, 0 dropped by the rate limit, [1-9][0-9]* commands applied'
need 'the module unloads' '\[milkdobs\] module unloaded'
never 'no preset or GL trouble' '\[milkdobs\].*(NoProjectM|GlUnavailable|TIMED OUT|FAILED)'
now_leaks=$(leaks "$out/obs.log")
echo "memory leaks: ${now_leaks:-unknown}, without the module: ${baseline_leaks:-unknown}"
[ "${now_leaks:-1}" -le "${baseline_leaks:-0}" ] 2>/dev/null || { echo "FAIL  no new leaks"; bad=1; }
# OBS's own screenshots of the source and of the program show presets/colour/quadrants.milk.
python3 -I - "$out" <<'PY' || bad=1
import glob, sys
from PIL import Image
want = {(0.12, 0.12): (230, 179, 204), (0.75, 0.2): (26, 179, 26), (0.25, 0.8): (230, 51, 26), (0.75, 0.8): (26, 51, 26)}
shots = glob.glob(sys.argv[1] + "/Screenshot*.png")
good = len(shots) == 2
for path in shots:
    image = Image.open(path).convert("RGB")
    for (x, y), colour in want.items():
        seen = image.getpixel((int(x * image.width), int(y * image.height)))
        close = all(abs(a - b) <= 8 for a, b in zip(seen, colour))
        good = good and close
        print("  picture", image.size, (x, y), "is", seen, "wanted", colour, "" if close else "WRONG")
print("ok    the picture" if good else f"FAIL  the picture ({len(shots)} screenshots)")
sys.exit(0 if good else 1)
PY
if [ $bad != 0 ]; then
  tail -n 40 "$out/stdout.log"
  exit 1
fi
echo "Smoke test: PASS"
