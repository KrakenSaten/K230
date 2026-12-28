#!/usr/bin/env python3
"""Server names at the helper (ADR-016 amendment 16, protocol 21).

    tests/pos_capture_sni_test.py <pos-capture> <pos-capture-testhooks>

A capture made here, byte by byte, and replayed: the name on its flow when it
was chosen and none when it was not; what is stored the same either way; the
name in no file, log or reopened capture; the captures it is refused for.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HELPER = os.path.abspath(sys.argv[1])
NAME = b"Secret-Shop.Example.TEST"
failed = 0


def check(what, ok):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


# ---- the capture ------------------------------------------------------------------
CLI, SRV = bytes([192, 0, 2, 7]), bytes([192, 0, 2, 44])
SYN, ACK, PSH = 2, 16, 8


def frame(server, port, seq, ack, flags, data=b""):
    src, dst = (SRV, CLI) if server else (CLI, SRV)
    sp, dp = (443, port) if server else (port, 443)
    tcp = struct.pack(">HHIIBBHHH", sp, dp, seq, ack, 5 << 4, flags, 64000, 0, 0) + data
    ip = struct.pack(">BBHHHBBH", 0x45, 0, 20 + len(tcp), 1, 0x4000, 64, 6, 0) + src + dst
    macs = bytes.fromhex("00005e005301" "00005e005307")
    return (macs[6:] + macs[:6] if server else macs) + b"\x08\x00" + ip + tcp


def hello(name):
    def ext(t, b):
        return struct.pack(">HH", t, len(b)) + b
    sni = ext(0, struct.pack(">HBH", len(name) + 3, 0, len(name)) + name) if name else b""
    exts = ext(51, b"k" * 1300) + sni + ext(16, b"\x00\x03\x02h2")
    body = b"\x03\x03" + b"r" * 32 + b"\x20" + b"s" * 32 + b"\x00\x02\x13\x01" + b"\x01\x00" + struct.pack(">H", len(exts)) + exts
    hs = b"\x01" + struct.pack(">I", len(body))[1:] + body
    return b"\x16\x03\x01" + struct.pack(">H", len(hs)) + hs


frames = []


def conn(ms, port, data):
    frames.append((ms, frame(0, port, 99, 0, SYN)))
    frames.append((ms + 5, frame(1, port, 499, 100, SYN | ACK)))
    for i in range(0, len(data), 1000):
        frames.append((ms + 10 + i // 1000, frame(0, port, 100 + i, 500, ACK | PSH, data[i:i + 1000])))


conn(0, 50000, hello(NAME))
conn(100, 50001, hello(None))
conn(200, 50002, b"GET / HTTP/1.1\r\n\r\n")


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

    def end(self):
        self.p.stdin.close()
        self.p.wait(20)
        self.p.stdout.close()


def packets(path):
    raw, at, out = open(path, "rb").read(), 0, []
    while at < len(raw):
        kind, size = struct.unpack_from("<II", raw, at)
        if kind == 6:
            out.append(raw[at:at + size])
        at += size
    return out


def everywhere(root):
    return b"".join(open(os.path.join(d, f), "rb").read() for d, _, fs in os.walk(root) for f in fs).lower()


os.makedirs("out", exist_ok=True)
T = os.path.abspath(tempfile.mkdtemp(prefix="psk-sni-", dir="out"))
CAPS = T + "/caps"
os.makedirs(T + "/run")
os.makedirs(T + "/log")
WANT = NAME.decode().lower()
try:
    with open(T + "/in.pcap", "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
        for ms, b in frames:
            f.write(struct.pack("<IIII", 1766700000 + ms // 1000, ms % 1000 * 1000, len(b), len(b)) + b)
    kept, saved = [], []
    for chosen in (False, True):
        shutil.rmtree(CAPS, ignore_errors=True)
        h = Helper("file:" + T + "/in.pcap")
        if chosen:
            h.say("names", 0.2)
        h.say("start file0 headers 0 all 0", 1.5)
        if chosen:
            check("asked for after the start: refused", any(x.startswith("error\tstate\t") for x in h.say("names", 0.3)))
        h.say("stop", 0.5)
        one = [x.split("\t") for x in h.say("flow 1 1", 0.4) if x.startswith("flow.detail\t")][0]
        totals = [x for x in h.lines if x.startswith("flow\t")][-1].split("\t")[-2:]
        rows = h.say("flows 2 0 0 0 0 0 - 0 24", 0.4)
        if chosen:
            check("chosen: the name on its flow, in lower case, with the packet that ended it", one[-2:] == [WANT, "4"])
            check("one read; one TLS connection said none, and what is not TLS is not counted", totals == ["1", "1"])
        else:
            check("not chosen: no name, and nothing counted", one[-2:] == ["-", "0"] and totals == ["0", "0"])
        check("the list's rows carry none", any(x.startswith("flows.row\t") for x in rows) and not any(WANT in x for x in rows))
        h.say("save", 1.0)
        exp = [y for x in ("9 0 0 0", "10 0 2 0", "11 0 3 0") for y in h.say("export " + x + " 0 0 0 - -", 0.8)]
        check("exports of the packets, the flows and the report were written", sum(x.startswith("export.done\t") for x in exp) == 3)
        h.end()
        name = [f for f in os.listdir(CAPS) if f.startswith("capture-") and f.endswith(".pcapng")][0]
        kept.append(packets(CAPS + "/" + name))
        check("the name is in no file: capture, record, exports", len(os.listdir(CAPS)) == 5 and WANT.encode() not in everywhere(CAPS))
    check("the packets stored are the same, byte for byte, chosen or not", len(kept[0]) == len(frames) and kept[0] == kept[1])
    check("nor in the log", WANT.encode() not in everywhere(T + "/log"))
    h = Helper()
    h.say("names", 0.2)
    check("a capture reopened with it: refused", any(x.startswith("error\tbadarg\t") for x in h.say("reopen " + name, 1.0)))
    h.end()
    h = Helper()
    h.say("reopen " + name, 1.5)
    check("a reopened capture has none", not any(WANT in x for x in h.say("flow 1 1", 0.4) + h.lines))
    h.end()
    for what, src, start in (("a recording", "synth:100:1", "start synth0 headers 0 all 60 rec 64 roll"),
                             ("AIR", "synth:100:1", "start air0 headers 0 all 60 air 2g")):
        h = Helper(src)
        h.say("names", 0.2)
        got = h.say(start, 0.6)
        check(what + ": refused, nothing captured", any(x.startswith("error\tbadarg\t") for x in got) and
              not any("capturing" in x for x in got))
        h.end()
finally:
    shutil.rmtree(T, ignore_errors=True)
print("pos_capture_sni_test: %d failure(s)" % failed)
sys.exit(failed != 0)
