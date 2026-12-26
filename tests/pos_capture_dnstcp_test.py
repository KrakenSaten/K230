#!/usr/bin/env python3
"""DNS over TCP at the helper (phase 6, protocol 18).

    tests/pos_capture_dnstcp_test.py <pos-capture> <pos-capture-testhooks>

A capture made here, byte by byte, and replayed: its messages paired, timed
and counted; the inspector's layer; what HEADERS keeps of it; the same after
SAVE and reopening; that a connection begun before the capture is said not to
be followed.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import json
import os
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HELPER = os.path.abspath(sys.argv[1])
failed = 0


def check(what, ok):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


# ---- the capture ------------------------------------------------------------------
CLI, SRV = bytes([192, 0, 2, 7]), bytes([192, 0, 2, 53])
SYN, ACK, PSH = 2, 16, 8


def frame(server, port, seq, ack, flags, data=b""):
    src, dst = (SRV, CLI) if server else (CLI, SRV)
    sp, dp = (53, port) if server else (port, 53)
    tcp = struct.pack(">HHIIBBHHH", sp, dp, seq, ack, 5 << 4, flags, 64000, 0, 0) + data
    ip = struct.pack(">BBHHHBBH", 0x45, 0, 20 + len(tcp), 1, 0x4000, 64, 6, 0) + src + dst
    macs = bytes.fromhex("00005e005301" "00005e005307")
    return (macs[6:] + macs[:6] if server else macs) + b"\x08\x00" + ip + tcp


def dns(ident, flags, name=b"\x07example\x04test\x00", answers=0, body=b""):
    m = struct.pack(">HHHHHH", ident, flags, 1, answers, 0, 0) + name + struct.pack(">HH", 16, 1) + body
    return struct.pack(">H", len(m)) + m


frames = []


def put(ms, *a):
    frames.append((ms, frame(*a)))


q1, q2 = dns(0x1111, 0x0100), dns(0x2222, 0x0100, b"\x04gone\x04test\x00")
a1, a2 = dns(0x1111, 0x8180, answers=1, body=b"z" * 2500), dns(0x2222, 0x8183, b"\x04gone\x04test\x00")
put(0, 0, 40000, 99, 0, SYN)
put(10, 1, 40000, 499, 100, SYN | ACK)
put(11, 0, 40000, 100, 500, ACK)
put(20, 0, 40000, 100, 500, ACK | PSH, q1 + q2)                    # two in one segment
put(60, 1, 40000, 500, 200, ACK, a1[:1400])                        # one over two, then another behind it
put(61, 1, 40000, 1900, 200, ACK | PSH, a1[1400:] + a2)
put(100, 1, 40001, 7000, 1, ACK | PSH, a2)                         # begun before the capture
put(200, 0, 40002, 9, 0, SYN)
put(201, 0, 40002, 10, 1, ACK | PSH, b"\x16\x03\x01\x02\x00\x01\x00\x01\xfc\x03\x03" + b"x" * 40)  # not DNS


class Helper:
    def __init__(self, source=None):
        e = dict(os.environ, POCKETOS_RUNTIME_DIR=T + "/run", POCKETOS_LOG_DIR=T + "/log", POCKETOS_LOG_STDERR="0",
                 POCKETOS_CAPTURES_DIR=CAPS)
        e.pop("POCKETOS_CAPTURE_SOURCE", None)
        self.p = subprocess.Popen([HELPER, "session"] + (["--source", source] if source else []), stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=e)
        self.lines, self.buf = [], b""

    def say(self, line, wait=0.5):
        self.p.stdin.write((line + "\n").encode())
        self.p.stdin.flush()
        end = time.monotonic() + wait
        at = len(self.lines)
        while time.monotonic() < end:
            if select.select([self.p.stdout], [], [], 0.05)[0]:
                data = os.read(self.p.stdout.fileno(), 65536)
                if not data:
                    break
                *whole, self.buf = (self.buf + data).split(b"\n")
                self.lines += [x.decode("utf-8", "replace") for x in whole]
        return self.lines[at:]

    def diag(self):
        return [int(x) for x in [x for x in self.lines if x.startswith("diag\t")][-1].split("\t")[1:]]

    def end(self):
        self.p.stdin.close()
        self.p.wait(20)
        self.p.stdout.close()


os.makedirs("out", exist_ok=True)
T = os.path.abspath(tempfile.mkdtemp(prefix="psk-dnstcp-", dir="out"))
CAPS = T + "/caps"
os.makedirs(T + "/run")
os.makedirs(T + "/log")
try:
    with open(T + "/in.pcap", "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
        for ms, b in frames:
            f.write(struct.pack("<IIII", 1766700000 + ms // 1000, ms % 1000 * 1000, len(b), len(b)) + b)
    h = Helper("file:" + T + "/in.pcap")
    h.say("start file0 headers 0 all 0", 2.0)
    h.say("stop", 0.7)
    d = h.diag()
    print("     diag", d)
    check("queries, answers, a name that does not exist", d[0] == 2 and d[2] == 2 and d[8] == 1 and d[4] == 0 and d[6] == 0)
    check("timed from the query's segment: 40 and 41 ms", d[12] == 81000 and d[13] == 41000)
    check("four messages over TCP; two connections not followed: one begun before, one not DNS", d[38] == 4 and d[39] == 2)
    got = h.say("inspect 1 4 0")
    layer = [x for x in got if "DNS OVER TCP" in x]
    check("the inspector shows the segment's first message as DNS over TCP", len(layer) == 1 and
          any("example.test" in x for x in got) and any("A DNS QUERY OVER TCP" in x for x in got))
    got = h.say("inspect 2 6 0")
    check("a segment that begins inside a message shows none, and says what it answers",
          not any("DNS OVER TCP" in x for x in got) and any("ANSWERS A DNS QUERY ON THIS CONNECTION" in x for x in got) and
          any("DNS FAILURE" in x for x in got))
    h.say("save", 1.0)
    h.end()
    name = [f for f in os.listdir(CAPS) if f.startswith("capture-") and not f.endswith(".json")][0]
    raw = open(CAPS + "/" + name, "rb").read()
    check("HEADERS keeps 1,024 bytes of a segment on port 53 at most, as before", raw.count(b"z" * 900) >= 1 and b"z" * 1025 not in raw)
    def find(o, key):
        if isinstance(o, dict):
            return o.get(key) or next((r for r in (find(v, key) for v in o.values()) if r), None)
        return None

    rec = find(json.load(open(CAPS + "/" + [f for f in os.listdir(CAPS) if f.endswith(".json")][0])), "diagnosis")["dns"]
    check("the record says both figures", rec["messages_over_tcp"] == 4 and rec["tcp_connections_not_followed"] == 2)
    h = Helper()
    h.say("reopen " + name, 2.0)
    r = h.diag()
    print("     diag", r)
    # the second answer lies past what HEADERS kept of its segment
    check("reopened: what the file holds is read, and what it does not is said", r[0] == 2 and r[2] == 1 and r[38] == 3 and r[39] == 3)
    h.end()
finally:
    shutil.rmtree(T, ignore_errors=True)
print("pos_capture_dnstcp_test: %d failure(s)" % failed)
sys.exit(failed != 0)
