#!/usr/bin/env python3
"""A capture sent live, at the helper (ADR-016 amendment 13).

    tests/pos_capture_live_test.py <pos-capture> <pos-capture-testhooks>

Read with a pcapng reader of its own. Without root, on the generated source:
the stream whole; a reader that is slow, stops, or goes; HOLD; that the
capture itself loses nothing by it and every packet is accounted for; pipes
that are not the command's own.

As root, with libpcap, between two network namespaces: the connection the
stream goes over is left out, over IPv4 and IPv6, and another to the same port
is not; the NOT MY SSH preset covers IPv6; the helper is confined.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HELPER = os.path.abspath(sys.argv[1])
TOKEN = "0123456789abcdef"
failed = 0


def check(what, ok):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


class Helper:
    def __init__(self, source=None):
        e = dict(os.environ, POCKETOS_RUNTIME_DIR=T + "/run", POCKETOS_LOG_DIR=T + "/log", POCKETOS_LOG_STDERR="0",
                 POCKETOS_CAPTURES_DIR=CAPS)
        e.pop("POCKETOS_CAPTURE_SOURCE", None)
        self.p = subprocess.Popen([HELPER, "session"] + (["--source", source] if source else []), stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, env=e)
        self.lines = []
        self.buf = b""

    def say(self, *words):
        self.p.stdin.write((" ".join(str(w) for w in words) + "\n").encode())
        self.p.stdin.flush()

    def pump(self, wait=0.0):
        while select.select([self.p.stdout], [], [], wait)[0]:
            data = os.read(self.p.stdout.fileno(), 65536)
            if not data:
                return
            *whole, self.buf = (self.buf + data).split(b"\n")
            self.lines += [x.decode("utf-8", "replace") for x in whole]
            wait = 0

    def wait(self, start, seconds=10):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            for x in self.lines:
                if x.startswith(start):
                    return x
            self.pump(0.05)
        return None

    def last(self, word):
        got = [x.split("\t")[1:] for x in self.lines if x.startswith(word + "\t")]
        return got[-1] if got else None

    def end(self):
        try:
            self.p.stdin.close()
            self.p.wait(10)
        except (OSError, subprocess.TimeoutExpired):
            self.p.kill()
            self.p.wait()


def pipe():
    path = T + "/run/live-" + TOKEN
    if os.path.lexists(path):
        os.unlink(path)
    os.mkfifo(path, 0o600)
    return os.open(path, os.O_RDONLY | os.O_NONBLOCK)


def take(fd, out, most=1 << 30):
    """What is there now. False at the end."""
    while most > 0:
        try:
            b = os.read(fd, min(65536, most))
        except BlockingIOError:
            return True
        if not b:
            return False
        out += b
        most -= len(b)
    return True


def parse(b):
    """(packets as (caplen, origlen, data, comments), statistics, section comments); None when it is no whole pcapng"""
    at = 0
    packets, stats, section = [], None, []

    def options(o):
        i, got = 0, []
        while i + 4 <= len(o):
            c, n = struct.unpack_from("<HH", o, i)
            if c == 0:
                break
            got.append((c, bytes(o[i + 4:i + 4 + n])))
            i += 4 + (n + 3) // 4 * 4
        return got

    while at < len(b):
        if at + 12 > len(b):
            return None
        kind, n = struct.unpack_from("<II", b, at)
        if n < 12 or n % 4 or at + n > len(b) or struct.unpack_from("<I", b, at + n - 4)[0] != n:
            return None
        body = b[at + 8:at + n - 4]
        if kind == 0x0A0D0D0A:
            section = [v.decode() for c, v in options(body[16:]) if c == 1]
        elif kind == 6:
            cap, orig = struct.unpack_from("<II", body, 12)
            packets.append((cap, orig, bytes(body[20:20 + cap]),
                            [v.decode() for c, v in options(body[20 + (cap + 3) // 4 * 4:]) if c == 1]))
        elif kind == 5:
            stats = {c: struct.unpack("<Q", v)[0] for c, v in options(body[12:]) if c in (4, 5, 7, 8)}
        at += n
    return packets, stats, section


def missing(packets):
    n = 0
    for p in packets:
        for c in p[3]:
            w = c.split()
            if "before this one not in this stream" in c:
                n += int(w[1])
    return n


def begin(h, iface="synth0", keep="headers", conn="-", cf="all"):
    h.say("live", TOKEN, conn)
    h.say("start", iface, keep, 0, cf, 0)
    return h.wait("live\t1") is not None


def on_generated():
    # whole
    fd = pipe()
    h = Helper("synth:2000:1")
    check("a live capture starts", begin(h))
    check("the pipe's name is in no line it writes", not any(TOKEN in x for x in h.lines))
    out = bytearray()
    end = time.monotonic() + 2
    while time.monotonic() < end:
        select.select([fd], [], [], 0.1)
        take(fd, out)
        h.pump()
    h.say("stop")
    while select.select([fd], [], [], 5)[0] and take(fd, out):
        pass
    h.wait("live\t2")
    h.say("stats")
    time.sleep(0.2)
    h.pump()
    seen = int(h.last("stats")[1])
    live = h.last("live")
    got = parse(out)
    check("read whole: every packet of the capture (%d), its statistics last" % seen,
          got is not None and len(got[0]) == seen and seen > 2000 and got[1] and got[1][4] == seen and got[1][8] == seen)
    check("the helper counts the same, and that it ended (%s)" % live,
          live[0] == "2" and int(live[1]) == seen and live[2] == "0" and int(live[3]) == len(out))
    check("it says what it is: HEADERS, live, where losses are counted",
          got is not None and any("HEADERS: headers and" in c for c in got[2]) and any("sent live" in c for c in got[2]))
    check("HEADERS: long packets are cut, as SAVE cuts them", got and any(c < o for c, o, _, _ in got[0]))
    h.say("save")
    line = h.wait("saved\tdone")
    if line:
        with open(os.path.join(CAPS, line.split("\t")[5]), "rb") as f:
            saved = parse(f.read())
        check("SAVE after it holds the same packets, byte for byte",
              saved and [p[:3] for p in saved[0]] == [p[:3] for p in got[0]])
    else:
        check("SAVE after it", False)
    h.end()
    os.close(fd)

    # a slow reader, HOLD, FULL
    fd = pipe()
    h = Helper("synth:20000:1")
    begin(h, keep="full")
    out = bytearray()
    end = time.monotonic() + 3
    while time.monotonic() < end:
        time.sleep(0.02)
        take(fd, out, 20000)
        h.pump()
    h.say("hold", 1)
    time.sleep(0.3)
    h.say("hold", 0)
    while time.monotonic() < end + 1.5:  # and then a fast one: the queue empties, and what is missing is said
        select.select([fd], [], [], 0.05)
        take(fd, out)
        h.pump()
    h.say("stop")
    while select.select([fd], [], [], 5)[0] and take(fd, out):
        pass
    h.wait("live\t2")
    h.say("stats")
    time.sleep(0.2)
    h.pump()
    st = h.last("stats")
    seen, stored, held, shed = (int(st[i]) for i in (1, 2, 3, 6))
    live = [int(x) for x in h.last("live")]
    got = parse(out)
    check("a slow reader: packets are left out of the stream (%d sent, %d not)" % (live[1], live[2]),
          live[0] == 2 and live[2] > 0 and got is not None and len(got[0]) == live[1])
    check("and not out of the capture: stored %d, not sent and sent are all of them" % stored, live[1] + live[2] == stored)
    check("what the packets say is missing adds up with HOLD (%d + %d + %d of %d)" % (len(got[0]), missing(got[0]), 0, seen),
          held > 0 and len(got[0]) + missing(got[0]) == seen == stored + held + shed)
    check("FULL: whole packets", all(c == o for c, o, _, _ in got[0]) and any("FULL: every byte" in c for c in got[2]))
    h.end()
    os.close(fd)

    # a reader that goes, and one that never takes a byte
    fd = pipe()
    h = Helper("synth:200:1")
    begin(h)
    time.sleep(0.3)
    os.close(fd)
    check("the reader goes: the capture stops at once and says why", h.wait("state\tstopped\treceiver", 2) is not None and
          h.wait("live\t3", 1) is not None)
    h.say("save")
    check("its packets are still there to save", h.wait("saved\tdone") is not None)
    h.end()
    fd = pipe()
    h = Helper("synth:20000:1")
    begin(h)
    time.sleep(2.5)
    h.pump()
    a = int(h.last("stats")[1])
    time.sleep(0.6)
    h.pump()
    check("a reader that takes nothing holds nothing up (%d, then %d packets)" % (a, int(h.last("stats")[1])),
          int(h.last("stats")[1]) > a > 20000 and h.last("stats")[6] == "0")
    h.say("stop")
    check("and is waited for 5 seconds, no longer", h.wait("live\t3", 8) is not None)
    h.end()
    os.close(fd)

    # pipes that are not the command's own
    path = T + "/run/live-" + TOKEN

    def refused(what, make):
        if os.path.lexists(path):
            os.unlink(path)
        keep = make()
        h = Helper("synth:100:1")
        h.say("live", TOKEN, "-")
        h.say("start", "synth0", "headers", 0, "all", 0)
        line = h.wait("error\t", 3)
        check("refused: %s (%s)" % (what, line), line is not None and line.startswith("error\tnopipe") and
              not any(x.startswith("state\tcapturing") for x in h.lines))
        h.end()
        for k in keep or []:
            os.close(k)

    def fifo(mode, at=path):
        os.mkfifo(at, 0o600)
        os.chmod(at, mode)
        return [os.open(at, os.O_RDONLY | os.O_NONBLOCK)]

    def link():
        k = fifo(0o600, T + "/run/other")
        os.symlink(T + "/run/other", path)
        return k

    def twice():
        k = fifo(0o600)
        os.link(path, T + "/run/second")
        return k

    refused("no pipe", lambda: None)
    refused("nobody reads it", lambda: os.mkfifo(path, 0o600))
    refused("a plain file", lambda: os.close(os.open(path, os.O_CREAT | os.O_WRONLY, 0o600)))
    refused("others may read it", lambda: fifo(0o644))
    refused("a link", link)
    refused("a pipe with a second name", twice)
    os.unlink(path)
    fd = pipe()
    for words in (("start", "synth0", "headers", 0, "all", 60, "rec", 64, "stop"),
                  ("start", "air0", "headers", 0, "all", 60, "air", "20:250:1")):
        h = Helper("synth:100:1")
        h.say("live", TOKEN, "-")
        h.say(*words)
        check("a live capture is no recording and no AIR: %s" % words[-3], h.wait("error\tbadarg", 3) is not None)
        h.end()
    h = Helper("synth:100:1")
    h.say("live", TOKEN, "192.0.2.1", 1, "2001:db8::1", 22)
    check("a connection of two families is refused", h.wait("error\tbadarg", 3) is not None)
    h.end()
    os.close(fd)


# ---- real interfaces ------------------------------------------------------------------------------------

def sh(c):
    subprocess.run(c, shell=True, check=True)


def talk(family, server, port):
    """A connection to a listener in the other namespace; (socket, its two ends)."""
    s = socket.socket(family, socket.SOCK_STREAM)
    s.settimeout(5)
    s.connect((server, port))
    return s


ECHO = """
import socket,threading,sys
def serve(fam,addr,port):
    s=socket.socket(fam); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
    if fam==socket.AF_INET6: s.setsockopt(socket.IPPROTO_IPV6,socket.IPV6_V6ONLY,1)
    s.bind((addr,port)); s.listen(8)
    while True:
        c,_=s.accept(); threading.Thread(target=lambda c=c:[c.sendall(x) for x in iter(lambda:c.recv(4096),b"")],daemon=True).start()
for a in ((socket.AF_INET,"0.0.0.0"),(socket.AF_INET6,"::")): threading.Thread(target=serve,args=(a[0],a[1],22),daemon=True).start()
print("up",flush=True); sys.stdin.read()
"""


def ports(packets):
    """The TCP port pairs there are, either way round."""
    got = {}
    for _, _, d, _ in packets:
        et = d[12:14]
        if et == b"\x08\x00" and d[23] == 6:
            at = 14 + (d[14] & 15) * 4
        elif et == b"\x86\xdd" and d[20] == 6:
            at = 54
        else:
            continue
        k = frozenset(struct.unpack_from("!HH", d, at))
        got[k] = got.get(k, 0) + 1
    return got


def in_namespace():
    """This namespace is the PC's and the unit's in one: the helper captures lv0; the listener is behind it."""
    sh("mount -t sysfs sysfs /sys; ip link set lo up; ip link add lv0 type veth peer name lv1")
    far = subprocess.Popen(["unshare", "-n", sys.executable, "-c", "import sys;sys.stdin.readline();" + ECHO],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    time.sleep(0.3)
    pid = far.pid
    sh("ip link set lv1 netns %d; ip addr add 192.0.2.1/24 dev lv0; ip -6 addr add 2001:db8::1/64 dev lv0 nodad; "
       "ip link set lv0 up" % pid)
    sh("nsenter -t %d -n sh -c 'ip link set lo up; ip addr add 192.0.2.2/24 dev lv1; ip -6 addr add 2001:db8::2/64 dev lv1 "
       "nodad; ip link set lv1 up'" % pid)
    far.stdin.write(b"\n")
    far.stdin.flush()
    far.stdout.readline()
    time.sleep(1.5)
    for fam, server, name in ((socket.AF_INET, "192.0.2.2", "IPv4"), (socket.AF_INET6, "2001:db8::2", "IPv6")):
        mine, other = talk(fam, server, 22), talk(fam, server, 22)
        me, it = mine.getsockname(), mine.getpeername()
        fd = pipe()
        h = Helper()
        h.say("live", TOKEN, me[0], me[1], it[0], it[1])
        h.say("start", "lv0", "headers", 0, "all", 0)
        up = h.wait("live\t1") is not None
        with open("/proc/%d/status" % h.p.pid) as f:
            confined = "Seccomp:\t2" in f.read()
        out = bytearray()
        for _ in range(40):
            # as SSH does: every byte of the stream goes over the connection, and makes more
            take(fd, out)
            mine.sendall(bytes(out[-600:]) or b"x")
            mine.recv(4096)
            other.sendall(b"other")
            other.recv(4096)
            time.sleep(0.02)
        h.say("stop")
        while select.select([fd], [], [], 5)[0] and take(fd, out):
            pass
        got = parse(out)
        have = ports(got[0]) if got else {}
        own = frozenset((me[1], 22))
        oth = frozenset((other.getsockname()[1], 22))
        check("%s: the stream's own connection is not in it, another to the same port is (%d, %d packets), confined" %
              (name, have.get(own, 0), have.get(oth, 0)), up and confined and own not in have and have.get(oth, 0) >= 60)
        h.end()
        os.close(fd)

        fd = pipe()
        h = Helper()
        begin(h, "lv0", cf="noself")
        out = bytearray()
        for _ in range(10):
            other.sendall(b"other")
            other.recv(4096)
        time.sleep(0.3)
        h.say("stop")
        while select.select([fd], [], [], 5)[0] and take(fd, out):
            pass
        h.end()
        os.close(fd)
        h = Helper()
        h.say("start", "lv0", "headers", 0, "noself", 0)
        h.wait("state\tcapturing")
        for _ in range(10):
            other.sendall(b"other")
            other.recv(4096)
        time.sleep(0.4)
        h.say("stop")
        h.wait("state\tstopped")
        h.pump(0.2)
        cls = h.last("stats")
        got = parse(out)
        check("%s: NOT MY SSH leaves out this device's SSH (%d packets seen)" % (name, int(cls[1])),
              int(cls[1]) < 10 and got is not None and not ports(got[0]))
        h.end()
        mine.close()
        other.close()
    far.kill()


T = tempfile.mkdtemp(prefix="ppc-live-")
os.makedirs(HERE + "/out", exist_ok=True)
CAPS = "%s/out/live-captures-%d" % (HERE, os.getpid())
os.makedirs(T + "/run")
os.makedirs(T + "/log")
os.chmod(T, 0o755)
try:
    if os.environ.get("PPC_LIVE_IN_NS") == "1":
        in_namespace()
    else:
        on_generated()
        backend = subprocess.run([HELPER, "backend"], capture_output=True, text=True).stdout.strip()
        if os.geteuid() != 0 or backend != "pcap":
            print("skip real interfaces: needs root and libpcap (uid %d, backend %s)" % (os.geteuid(), backend))
        else:
            sys.stdout.flush()
            r = subprocess.run(["unshare", "-n", "-m", sys.executable, os.path.abspath(__file__), HELPER, HELPER],
                               env=dict(os.environ, PPC_LIVE_IN_NS="1"))
            failed += r.returncode != 0
finally:
    shutil.rmtree(T, ignore_errors=True)
    shutil.rmtree(CAPS, ignore_errors=True)
print("pos_capture_live_test: %d failure(s)" % failed)
sys.exit(1 if failed else 0)
