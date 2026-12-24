# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""T41 and T40 (docs/11) in a PORTABLE OBS, through a real obs-websocket. Standard library only.

  python -I ws-client.py selftest
      the websocket and obs-websocket v5 code against a made-up server in this process; no OBS.

  python -I ws-client.py run --obs <portable OBS> --presets <folder> --wav <click.wav> --out <folder>
      1. turns on, in that portable OBS only, obs-websocket (port 4466, password required) and OSC in (9010) and
         feedback (9011); both config files are put back afterwards;
      2. starts run-portable.ps1 with m5-ws.txt, runs T41 (the vendor contract) and T40 (the same actions through
         websocket, hotkeys and OSC give the same events), and waits for OBS to quit by itself.
      Exit code 0: every check passed. 1: a check failed. 2: the test could not run.

It refuses a folder without portable_mode.txt, a port that is already in use, and any OBS that does not show the test
collection's own source, so it cannot drive the user's OBS by mistake."""
import argparse
import base64
import collections
import hashlib
import json
import os
import secrets
import socket
import struct
import subprocess
import sys
import threading
import time

PORT, OSC_IN, OSC_OUT = 4466, 9010, 9011
VIZ = "6d696c6b-646f-4273-8d76-697a00000001"  # the MilkDOBS source of run-portable.ps1's collection
VENDOR_EVENTS = 1 << 9  # obs-websocket's EventSubscription::Vendors
HERE = os.path.dirname(os.path.abspath(__file__))


# --- RFC 6455, the part obs-websocket needs ---------------------------------------------------------------------
def frame(opcode, payload, mask, fin=True):
    head = bytes([(0x80 if fin else 0) | opcode])
    n, bit = len(payload), 0x80 if mask else 0
    if n < 126:
        head += bytes([bit | n])
    elif n < 65536:
        head += bytes([bit | 126]) + struct.pack(">H", n)
    else:
        head += bytes([bit | 127]) + struct.pack(">Q", n)
    if not mask:
        return head + payload
    key = os.urandom(4)
    return head + key + bytes(b ^ key[i % 4] for i, b in enumerate(payload))


class WebSocket:
    """Text messages over one socket. What has arrived stays in the buffer across time-outs."""

    def __init__(self, sock, masked):
        self.sock, self.masked, self.buffer, self.parts = sock, masked, b"", b""

    def send(self, text):
        self.sock.sendall(frame(1, text.encode(), self.masked))

    def _take(self):
        """One whole frame from the buffer: (fin, opcode, payload), or None."""
        b = self.buffer
        if len(b) < 2:
            return None
        n, at = b[1] & 0x7F, 2
        if n == 126:
            if len(b) < 4:
                return None
            n, at = struct.unpack(">H", b[2:4])[0], 4
        elif n == 127:
            if len(b) < 10:
                return None
            n, at = struct.unpack(">Q", b[2:10])[0], 10
        key = None
        if b[1] & 0x80:
            key, at = b[at:at + 4], at + 4
        if len(b) < at + n:
            return None
        payload = b[at:at + n]
        if key:
            payload = bytes(c ^ key[i % 4] for i, c in enumerate(payload))
        self.buffer = b[at + n:]
        return bool(b[0] & 0x80), b[0] & 0x0F, payload

    def recv(self, timeout):
        """The next text message, or None after `timeout` seconds. Raises ConnectionError when closed."""
        deadline = time.monotonic() + timeout
        while True:
            got = self._take()
            if got:
                fin, opcode, payload = got
                if opcode == 8:
                    code = struct.unpack(">H", payload[:2])[0] if len(payload) >= 2 else 0
                    raise ConnectionError(f"closed by the server ({code} {payload[2:].decode('utf-8', 'replace')})")
                if opcode == 9:
                    self.sock.sendall(frame(10, payload, self.masked))
                elif opcode in (0, 1):
                    self.parts += payload
                    if fin:
                        text, self.parts = self.parts.decode(), b""
                        return text
                continue
            left = deadline - time.monotonic()
            if left <= 0:
                return None
            self.sock.settimeout(left)
            try:
                data = self.sock.recv(65536)
            except socket.timeout:
                return None
            if not data:
                raise ConnectionError("the connection ended")
            self.buffer += data


def connect(port, timeout=5.0):
    sock = socket.create_connection(("127.0.0.1", port), timeout=timeout)
    key = base64.b64encode(os.urandom(16)).decode()
    sock.sendall((f"GET / HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                  f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
                  "Sec-WebSocket-Protocol: obswebsocket.json\r\n\r\n").encode())
    head = b""
    while b"\r\n\r\n" not in head:
        data = sock.recv(4096)
        if not data:
            raise ConnectionError("no websocket handshake")
        head += data
    head, rest = head.split(b"\r\n\r\n", 1)
    if b" 101 " not in head.split(b"\r\n", 1)[0]:
        raise ConnectionError("the server refused the upgrade")
    ws = WebSocket(sock, masked=True)
    ws.buffer = rest
    return ws


# --- obs-websocket v5 -------------------------------------------------------------------------------------------
def authentication(password, salt, challenge):
    secret = base64.b64encode(hashlib.sha256((password + salt).encode()).digest()).decode()
    return base64.b64encode(hashlib.sha256((secret + challenge).encode()).digest()).decode()


class Obs:
    def __init__(self, ws, password):
        self.ws, self.next_id, self.events = ws, 0, collections.deque()
        hello = self._message(10, 0)["d"]
        identify = {"rpcVersion": 1, "eventSubscriptions": VENDOR_EVENTS}
        if "authentication" in hello:
            auth = hello["authentication"]
            identify["authentication"] = authentication(password, auth["salt"], auth["challenge"])
        ws.send(json.dumps({"op": 1, "d": identify}))
        self._message(10, 2)

    def _message(self, timeout, op):
        """The next message with this op; events met on the way are kept."""
        deadline = time.monotonic() + timeout
        while True:
            text = self.ws.recv(max(deadline - time.monotonic(), 0.001))
            if text is None:
                raise TimeoutError(f"no message with op {op} within {timeout} s")
            message = json.loads(text)
            if message["op"] == op:
                return message
            self._keep(message)

    def _keep(self, message):
        if message["op"] == 5 and message["d"]["eventType"] == "VendorEvent":
            data = message["d"]["eventData"]
            if data.get("vendorName") == "milkdobs":
                self.events.append((data["eventType"], data.get("eventData", {})))

    def request(self, request_type, data=None, timeout=30):
        """(ok, responseData, comment) of one obs-websocket request."""
        self.next_id += 1
        body = {"requestType": request_type, "requestId": str(self.next_id)}
        if data is not None:
            body["requestData"] = data
        self.ws.send(json.dumps({"op": 6, "d": body}))
        while True:
            reply = self._message(timeout, 7)["d"]
            if reply["requestId"] == str(self.next_id):
                status = reply["requestStatus"]
                return status["result"], reply.get("responseData") or {}, status.get("comment", "")

    def vendor(self, request_type, data=None):
        """The vendor reply object of one milkdobs request."""
        body = {"vendorName": "milkdobs", "requestType": request_type}
        if data is not None:
            body["requestData"] = data
        ok, response, comment = self.request("CallVendorRequest", body)
        if not ok:
            raise RuntimeError(f"CallVendorRequest {request_type} failed: {comment}")
        return response["responseData"]

    def pump(self, seconds):
        """Collects events for this long."""
        deadline = time.monotonic() + seconds
        while (left := deadline - time.monotonic()) > 0:
            text = self.ws.recv(left)
            if text is not None:
                self._keep(json.loads(text))

    def wait_event(self, match, timeout=60):
        """Takes events off the queue, returning them up to and including the first that matches."""
        taken, deadline = [], time.monotonic() + timeout
        while True:
            while self.events:
                event = self.events.popleft()
                taken.append(event)
                if match(*event):
                    return taken
            left = deadline - time.monotonic()
            if left <= 0:
                return None
            text = self.ws.recv(min(left, 1.0))
            if text is not None:
                self._keep(json.loads(text))


# --- T40's comparison ---------------------------------------------------------------------------------------------
def t40_trace(events):
    """[(event...)] in the order the plugin published them: by `seq`, which the bus assigns under its lock.

    The order of arrival proves nothing. obs-websocket (5.x) hands each event to a thread pool, so two events emitted one
    after the other can reach the socket swapped, and the vendor API says neither when one was sent nor that it was."""
    out = []
    for name, data in sorted(events, key=lambda event: event[1]["seq"]):
        if name == "PresetChanged":
            out.append((name, data.get("preset")))
        elif name == "CueState" and data.get("state") != "ready":  # before or after the take: timing only
            out.append((name, data.get("state"), data.get("reason")))
        elif name == "TakeFired":
            out.append((name,))
    return out


# --- the tests --------------------------------------------------------------------------------------------------
class Checks:
    def __init__(self):
        self.failed = 0

    def __call__(self, ok, what, detail=""):
        self.failed += 0 if ok else 1
        print(f"{'PASS' if ok else 'FAIL'}  {what}" + ("" if ok or not detail else f"  [{detail}]"), flush=True)
        return ok


def t41(obs, check):
    def expect(request, data, result, reason=None):
        reply = obs.vendor(request, data)
        ok = reply.get("result") == result and (reason is None or reply.get("reason") == reason)
        check(ok, f"T41 {request} {json.dumps(data)[:90]} -> {reason or result}", json.dumps(reply)[:200])
        return reply

    command = lambda verb, target, result, reason=None, **args: expect(
        "Command", {"verb": verb, "target": target, "args": args}, result, reason)

    strips = expect("GetStrips", None, "accepted").get("strips", [])
    check(len(strips) >= 1 and strips[0].get("uuid") == VIZ and strips[0].get("position") == 1,
          "T41 GetStrips shows the strip", json.dumps(strips)[:200])
    check(bool(strips) and len(strips[0].get("macros", {})) == 8 and strips[0].get("name") == "MilkDOBS",
          "T41 the snapshot has its name and eight macros", json.dumps(strips)[:300])
    expect("GetStrip", {"position": 1}, "accepted")
    expect("GetStrip", {"uuid": VIZ}, "accepted")
    expect("GetStrip", {"position": 99}, "rejected", "unknown_strip")
    expect("GetStrip", {}, "rejected", "invalid_target")
    clock = expect("GetClock", None, "accepted")
    check(all(k in clock for k in ("leader", "valid", "bpm", "beat", "bar")), "T41 GetClock keys", json.dumps(clock))
    master = expect("GetMaster", None, "accepted")
    check(all(k in master for k in ("reach", "side", "crossfade", "strips", "on_program", "on_side_a", "on_side_b", "reached", "leader", "bpm")),
          "T41 GetMaster keys", json.dumps(master))
    presets = expect("ListPresets", {"limit": 5}, "accepted")
    check(presets.get("total", 0) > 0 and 0 < len(presets.get("presets", [])) <= 5, "T41 ListPresets has a page",
          json.dumps(presets)[:200])
    expect("ListPresets", {"limit": 0}, "rejected", "invalid_args")

    command("cancel", {"position": 1}, "accepted")
    command("cancel", {"uuids": [{"uuid": VIZ}]}, "accepted")
    command("cancel", {"uuids": VIZ}, "accepted")
    command("cancel", {"uuids": [VIZ]}, "rejected", "invalid_target")  # obs_data drops arrays of strings
    command("cancel", {"position": 99}, "rejected", "unknown_strip")
    command("cancel", {"uuid": "nope"}, "rejected", "unknown_strip")
    command("cancel", {"link": 7}, "rejected", "unknown_link")
    command("cancel", {"planet": 1}, "rejected", "invalid_target")
    command("explode", {"all": True}, "rejected", "unknown_verb")
    command("rate", {"position": 1}, "rejected", "invalid_args", rating=9)
    command("set", {"position": 1}, "rejected", "invalid_args", key="fade", value=7)
    command("cue", {"position": 1}, "rejected", "too_large", preset="a" * 20000)
    command("cue", {"position": 1}, "rejected", "too_large", preset="a" * 200000)

    command("set", {"position": 1}, "accepted", key="fade", value=0.5)
    time.sleep(1.0)
    fade = obs.vendor("GetStrip", {"position": 1}).get("strip", {}).get("fade")
    check(fade is not None and abs(fade - 0.5) < 1e-3, "T41 set fade reaches the source", str(fade))
    command("set", {"position": 1}, "accepted", key="fade", value=1.0)

    ok, _, comment = obs.request("CallVendorRequest", {"vendorName": "milkdobs", "requestType": "Nonsense"})
    check(not ok, "T41 an unknown request type is obs-websocket's own error", comment)

    obs.events.clear()
    expect("Command", {"verb": "master_reach", "args": {"reach": "all"}}, "accepted")
    check(obs.wait_event(lambda name, _: name == "MasterChanged", 10) is not None, "T41 MasterChanged is emitted")

    obs.events.clear()
    obs.pump(2.0)
    check(not any(name == "Beat" for name, _ in obs.events), "T41 no Beat events before subscribing")
    expect("Command", {"verb": "subscribe_beats"}, "accepted")
    check(obs.wait_event(lambda name, _: name == "Beat", 20) is not None, "T41 Beat events after subscribe_beats")
    expect("Command", {"verb": "subscribe_beats", "args": {"enabled": False}}, "accepted")
    obs.pump(1.0)
    obs.events.clear()
    obs.pump(3.0)
    check(not any(name == "Beat" for name, _ in obs.events), "T41 no Beat events after unsubscribing")


def osc_packet(address, *args):
    def text(s):
        b = s.encode()
        return b + b"\0" * (4 - len(b) % 4)

    tags = "," + "".join("f" if isinstance(a, float) else "s" for a in args)
    return text(address) + text(tags) + b"".join(struct.pack(">f", a) if isinstance(a, float) else text(a) for a in args)


def t40(obs, check):
    osc = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    send = lambda address: osc.sendto(osc_packet(address), ("127.0.0.1", OSC_IN))

    def ws_command(verb, **args):
        reply = obs.vendor("Command", {"verb": verb, "target": {"position": 1}, "args": args})
        check(reply.get("result") != "rejected", f"T40 websocket {verb}", json.dumps(reply))

    def hotkey(name):
        ok, _, comment = obs.request("TriggerHotkeyByName", {"hotkeyName": f"milkdobs.strip1.{name}"})
        check(ok, f"T40 hotkey {name}", comment)

    fronts = {
        "websocket": {
            "next": lambda: (ws_command("cue_next"), ws_command("take")),
            "prev": lambda: (ws_command("cue_prev"), ws_command("take")),
            "hold": lambda: ws_command("hold"),
            "blackout": lambda: ws_command("blackout"),
            "shuffle": lambda: ws_command("shuffle"),
        },
        "hotkey": {word: (lambda w=word: hotkey(w)) for word in ("next", "prev", "hold", "blackout", "shuffle")},
        "osc": {word: (lambda w=word: send(f"/milkdobs/1/{w}")) for word in ("next", "prev", "hold", "blackout", "shuffle")},
    }
    ws_command("set", key="selection", value="sequential")  # so "next" picks the same preset in every replay
    time.sleep(1.5)

    traces = {}
    for origin, actions in fronts.items():
        seen, states, origins = [], [], set()

        def note(events):
            for name, data in events:
                if data.get("uuid") != VIZ:
                    continue
                if t40_trace([(name, data)]):
                    seen.append((name, data))
                    origins.add(data.get("origin"))

        obs.pump(1.0)
        obs.events.clear()
        for step in ("next", "prev", "next", "prev"):
            actions[step]()
            done = obs.wait_event(lambda name, data: name == "CueState" and data.get("reason") == "taken", 60)
            if not check(done is not None, f"T40 {origin} {step} takes"):
                return
            note(done)
            obs.pump(2.0)  # the blend
        for step in ("hold", "hold", "blackout", "blackout", "shuffle", "shuffle"):
            actions[step]()
            obs.pump(1.5)
            strip = obs.vendor("GetStrip", {"position": 1})["strip"]
            states.append((strip["hold"], strip["blackout"], strip["shuffle"]))
        note(obs.events)
        obs.events.clear()
        traces[origin] = t40_trace(seen) + [("state", *s) for s in states]
        check(origin in origins, f"T40 {origin} events carry origin {origin}", str(origins))
        check(states == [(True, False, False), (False, False, False), (False, True, False), (False, False, False),
                         (False, False, True), (False, False, False)], f"T40 {origin} toggles", str(states))
    osc.close()
    for origin in ("hotkey", "osc"):
        same = traces.get(origin) == traces.get("websocket")
        check(same, f"T40 {origin} and websocket give the same events",
              f"websocket={traces.get('websocket')} {origin}={traces.get(origin)}")


def osc_address(packet):
    return packet.split(b"\0", 1)[0].decode("utf-8", "replace")


class Feedback(threading.Thread):
    """Counts what arrives on the OSC feedback port."""

    def __init__(self):
        super().__init__(daemon=True)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", OSC_OUT))  # fails if someone else has the port: better than silence
        self.sock.settimeout(0.2)
        self.counts, self.stop = collections.Counter(), False

    def run(self):
        while not self.stop:
            try:
                self.counts[osc_address(self.sock.recv(8192))] += 1
            except socket.timeout:
                pass
            except OSError:
                return


# --- running it against a portable OBS --------------------------------------------------------------------------
def read_bytes(path):
    if not os.path.exists(path):
        return None
    with open(path, "rb") as f:
        return f.read()


def write_bytes(path, data):
    if data is None:
        if os.path.exists(path):
            os.remove(path)
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def port_in_use(port):
    with socket.socket() as s:
        s.settimeout(0.5)
        return s.connect_ex(("127.0.0.1", port)) == 0


def run(args):
    root = os.path.abspath(args.obs)
    if not os.path.exists(os.path.join(root, "portable_mode.txt")):
        print(f"{root} is not a portable OBS (no portable_mode.txt)")
        return 2
    if port_in_use(PORT):
        print(f"port {PORT} is already in use: not starting")
        return 2
    plugin_config = os.path.join(root, "config", "obs-studio", "plugin_config")
    ws_path = os.path.join(plugin_config, "obs-websocket", "config.json")
    osc_path = os.path.join(plugin_config, "milkdobs", "controller.json")
    ws_before, osc_before = read_bytes(ws_path), read_bytes(osc_path)
    config = json.loads(ws_before.decode("utf-8-sig")) if ws_before else {}
    password = config.get("server_password") or secrets.token_urlsafe(18)
    config.update(server_enabled=True, server_port=PORT, server_password=password, auth_required=True,
                  first_load=False, alerts_enabled=False)
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    try:
        feedback = Feedback()
    except OSError as error:
        print(f"port {OSC_OUT} is not free: {error}")
        return 2
    check, process = Checks(), None
    try:
        write_bytes(ws_path, json.dumps(config).encode())
        write_bytes(osc_path, json.dumps({"osc_enabled": True, "osc_port": OSC_IN, "osc_feedback": True,
                                          "osc_feedback_port": OSC_OUT}).encode())
        feedback.start()
        console = open(os.path.join(out, "run-portable.txt"), "wb")
        process = subprocess.Popen(
            ["pwsh", "-NoProfile", "-File", os.path.join(HERE, "run-portable.ps1"), "-Obs", root,
             "-Script", os.path.join(HERE, "m5-ws.txt"), "-Presets", os.path.abspath(args.presets),
             "-Wav", os.path.abspath(args.wav), "-Out", out, "-TimeoutSeconds", "330"],
            stdout=console, stderr=subprocess.STDOUT)
        obs, deadline = None, time.monotonic() + 90
        while obs is None:
            try:
                obs = Obs(connect(PORT), password)
            except (OSError, TimeoutError) as error:
                if time.monotonic() > deadline or process.poll() is not None:
                    print(f"no obs-websocket on port {PORT}: {error}")
                    return 2
                time.sleep(1.0)
        deadline = time.monotonic() + 90
        while True:  # the collection loads, then the source shows its first preset
            ok, response, _ = obs.request("CallVendorRequest", {"vendorName": "milkdobs", "requestType": "GetStrips"})
            strips = response.get("responseData", {}).get("strips", []) if ok else []
            if any(s.get("uuid") == VIZ and s.get("status") == "Ok" for s in strips):
                break
            if time.monotonic() > deadline:
                print(f"the test source did not come up (vendor request ok={ok}, strips={strips})")
                return 2
            time.sleep(1.0)
        t41(obs, check)
        t40(obs, check)
        obs.ws.sock.close()
        feedback.stop = True
        for suffix in ("preset", "cue_state", "beat"):
            check(feedback.counts[f"/milkdobs/1/{suffix}"] > 0, f"OSC feedback /milkdobs/1/{suffix}",
                  str(dict(feedback.counts)))
    except (OSError, TimeoutError, RuntimeError, KeyError, ValueError) as error:
        check(False, "the test ran to its end", f"{type(error).__name__}: {error}")
    finally:
        feedback.stop = True
        if process is not None:
            print("waiting for OBS to quit (m5-ws.txt ends it)...", flush=True)
            try:
                process.wait(360)
            except subprocess.TimeoutExpired:
                print("run-portable.ps1 did not return; its own time-out stops OBS")
        # After OBS has gone: it writes its settings on the way out.
        write_bytes(ws_path, ws_before)
        write_bytes(osc_path, osc_before)
    print(f"{'PASSED' if check.failed == 0 else 'FAILED'}: {check.failed} failed checks")
    return 0 if check.failed == 0 else 1


# --- selftest ---------------------------------------------------------------------------------------------------
def fake_server(listener, failures):
    """Enough of obs-websocket to exercise the client: auth, a ping, an event, a fragmented and a long reply."""
    sock, _ = listener.accept()
    head = b""
    while b"\r\n\r\n" not in head:
        head += sock.recv(4096)
    sock.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n")
    ws = WebSocket(sock, masked=False)
    ws.send(json.dumps({"op": 0, "d": {"rpcVersion": 1, "authentication": {"salt": "s", "challenge": "c"}}}))
    identify = json.loads(ws.recv(5))
    if identify["d"].get("authentication") != authentication("pw", "s", "c"):
        failures.append("authentication")
    ws.send(json.dumps({"op": 2, "d": {"negotiatedRpcVersion": 1}}))
    request = json.loads(ws.recv(5))["d"]
    sock.sendall(frame(9, b"hi", False))
    ws.send(json.dumps({"op": 5, "d": {"eventType": "VendorEvent",
                                       "eventData": {"vendorName": "milkdobs", "eventType": "Drop", "eventData": {}}}}))
    reply = json.dumps({"op": 7, "d": {"requestId": request["requestId"], "requestStatus": {"result": True},
                                       "responseData": {"responseData": {"result": "accepted", "pad": "x" * 70000}}}})
    data = reply.encode()
    sock.sendall(frame(1, data[:100], False, fin=False) + frame(0, data[100:], False))
    if ws.recv(5) is not None:  # the pong is not a message; then nothing more
        failures.append("unexpected message")
    sock.close()


def selftest():
    listener = socket.socket()
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    failures = []
    server = threading.Thread(target=fake_server, args=(listener, failures), daemon=True)
    server.start()
    check = Checks()
    obs = Obs(connect(listener.getsockname()[1]), "pw")
    reply = obs.vendor("GetStrips")
    check(reply["result"] == "accepted" and len(reply["pad"]) == 70000, "a fragmented 70 kB reply arrives whole")
    check(obs.wait_event(lambda name, _: name == "Drop", 1) is not None, "the event before the reply was kept")
    server.join(15)
    check(not failures, "the server saw a masked, authenticated client", str(failures))
    check(authentication("supersecretpassword", "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI=",
                         "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=") == "1Ct943GAT+6YQUUX47Ia/ncufilbe6+oD6lY+5kaCu4=",
          "the authentication string is the one in obs-websocket's protocol document")
    # T40, wave 1: a hotkey take whose events arrived swapped, and one that was really published in another order.
    fired, changed = ("TakeFired", {"seq": 7}), ("PresetChanged", {"seq": 8, "preset": "p"})
    taken = ("CueState", {"seq": 9, "state": "empty", "reason": "taken"})
    want = [("TakeFired",), ("PresetChanged", "p"), ("CueState", "empty", "taken")]
    check(t40_trace([changed, taken, fired]) == want == t40_trace([fired, changed, taken]), "T40 ignores the order of arrival")
    check(t40_trace([("TakeFired", {"seq": 8}), ("PresetChanged", {"seq": 7, "preset": "p"}), taken]) != want,
          "T40 sees another order of publishing")
    check(t40_trace([fired, taken]) != want, "T40 sees a missing event")
    check(osc_address(osc_packet("/milkdobs/1/next")) == "/milkdobs/1/next", "OSC packet")
    return 1 if check.failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("selftest")
    host = commands.add_parser("run")
    for name in ("--obs", "--presets", "--wav", "--out"):
        host.add_argument(name, required=True)
    args = parser.parse_args()
    return selftest() if args.command == "selftest" else run(args)


if __name__ == "__main__":
    sys.exit(main())
