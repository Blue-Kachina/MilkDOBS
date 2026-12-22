# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""T40/T42 in OBS: sends OSC to 127.0.0.1. Valid commands, then junk, then a flood of 10,000 messages a second."""
import random
import socket
import struct
import sys
import time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9010


def text(s):
    b = s.encode()
    return b + b"\0" * (4 - len(b) % 4)


def message(address, *args):
    tags = "," + "".join("f" if isinstance(a, float) else "s" for a in args)
    return text(address) + text(tags) + b"".join(struct.pack(">f", a) if isinstance(a, float) else text(a) for a in args)


sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
send = lambda *a: sock.sendto(message(*a), ("127.0.0.1", PORT))
for step in (("/milkdobs/2/hold", 1.0), ("/milkdobs/master/hold",), ("/milkdobs/master/hold",), ("/milkdobs/master/next", 1.0),
             ("/milkdobs/master/next", 0.0), ("/milkdobs/master/shuffle", "on")):
    send(*step)
    time.sleep(0.6)
rng = random.Random(1)
for _ in range(2000):
    sock.sendto(rng.randbytes(rng.randrange(1, 200)), ("127.0.0.1", PORT))
    time.sleep(0.0005)
time.sleep(1.0)
seconds, sent, start = 10, 0, time.perf_counter()
while (now := time.perf_counter() - start) < seconds:
    while sent < now * 10000:
        send("/milkdobs/1/macro_1", (sent % 100) / 100.0)
        sent += 1
    time.sleep(0.001)
time.sleep(1.5)
send("/milkdobs/master/hold", 1.0)  # still answers after the flood
print(f"flood: {sent} messages in {seconds} s")
