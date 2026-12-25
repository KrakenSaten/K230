#!/usr/bin/env python3
"""MIRROR at the helper (ADR-016 amendment 12, rules 85 to 89 and 91).

    tests/pos_capture_mirror_test.py <pos-capture> <pos-capture-testhooks>

The first helper is built as the shipped one (PPC_MIRROR 0), the second as
the test kit's (1).

Without root: the shipped helper refuses a promiscuous start and opens
nothing; the kit's judges a replay whose every packet comes twice as it does
the same traffic given once, says how many copies there were, writes it in
the record, and judges the saved capture and a recording of it the same
when they are read back; an older or ordinary capture is judged as before.

As root, with libpcap, in a network namespace of its own on a veth pair:
the interface is promiscuous while the kit's helper captures and is not
after every ending, ten times each: STOP, DISCARD, leaving, the time limit, SIGKILL
of the helper, SIGKILL of its parent, and the carrier lost. The shipped
helper never makes it so. Nothing is sent on the interface.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import json
import os
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHIPPED, KIT = (os.path.abspath(p) for p in sys.argv[1:3])
failed = 0


def check(what, ok):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


class Helper:
    def __init__(self, path, source=None, **env):
        e = dict(os.environ, POCKETOS_RUNTIME_DIR=T + "/run", POCKETOS_LOG_DIR=T + "/log", POCKETOS_LOG_STDERR="0",
                 POCKETOS_CAPTURES_DIR=CAPS, **env)
        e.pop("POCKETOS_CAPTURE_SOURCE", None)
        if source:
            e["POCKETOS_CAPTURE_SOURCE"] = source
        self.p = subprocess.Popen([path, "session"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=e)
        self.lines = []
        self.buf = b""

    def say(self, *words):
        self.p.stdin.write(("\t".join(str(w) for w in words) + "\n").encode())
        self.p.stdin.flush()

    def wait(self, pattern, seconds=15):
        """The first line from here on that matches, or None."""
        end = time.monotonic() + seconds
        at = 0
        while True:
            for line in self.lines[at:]:
                at += 1
                if re.search(pattern, line):
                    self.lines = self.lines[at:]
                    return line
            left = end - time.monotonic()
            if left <= 0 or not select.select([self.p.stdout], [], [], left)[0]:
                return None
            data = os.read(self.p.stdout.fileno(), 65536)
            if not data:
                return None
            *whole, self.buf = (self.buf + data).split(b"\n")
            self.lines += [x.decode("utf-8", "replace") for x in whole]

    def end(self):
        try:
            self.p.stdin.close()
        except OSError:
            pass
        try:
            self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.p.wait()


def start(h, iface, promisc, limit=0, rec=()):
    h.say("start", iface, "headers", promisc, "all", limit, *rec)


# ---- traffic, once and with every packet twice -----------------------------------------------

def tcp(n, cli, seq, ack, flags, data, out, ttl=64):
    a, b = bytes([192, 0, 2, cli]), bytes([192, 0, 2, 200])
    src, dst = (a, b) if out else (b, a)
    sp, dp = (40000 + cli, 443) if out else (443, 40000 + cli)
    seg = struct.pack("!HHIIBBHHH", sp, dp, seq, ack, 0x50, flags, 8192, (n * 7) & 0xffff, 0) + data
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(seg), n & 0xffff, 0x4000, ttl, 6, 0, src, dst)
    m = [bytes([2, 0, 0, 0, 0, cli]), bytes([2, 0, 0, 0, 0, 200])]
    return (m[1] + m[0] if out else m[0] + m[1]) + b"\x08\x00" + ip + seg


def traffic():
    n = 0
    for cli in range(10, 30):
        s, r = 1000 * cli, 9000
        for args in [(s, 0, 2, b"", 1), (r, s + 1, 18, b"", 0), (s + 1, r + 1, 16, b"", 1)] + \
                [(s + 1 + 50 * k, r + 1, 24, b"x" * 50, 1) for k in range(20)] + [(r + 1, s + 1001, 16, b"", 0)]:
            n += 1
            yield tcp(n, cli, *args)


def pcap(path, twice):
    with open(path, "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1))
        for i, b in enumerate(traffic()):
            for k in range(2 if twice else 1):
                us = i * 1000 + k * 30
                if k:  # as routed: a hop further, another header checksum
                    b = b[:22] + bytes([b[22] - 1]) + b[23:]
                f.write(struct.pack("<IIII", 1766660000 + us // 1000000, us % 1000000, len(b), len(b)) + b)
    return i + 1


DIAG = ["dns_queries", "dns_retries", "dns_answered", "dns_late", "dns_noreply", "dns_waiting", "dns_orphan",
        "dns_unjudged", "dns_nxdomain", "dns_servfail", "dns_refused", "dns_other", "dns_rtt_sum_us", "dns_rtt_max_us",
        "dns_rtt_max_seq", "tcp_attempts", "tcp_connected", "tcp_timed", "tcp_hs_max_us", "tcp_hs_sum_us",
        "tcp_hs_max_seq", "tcp_refused", "tcp_aborted", "tcp_rst_closed", "tcp_rst_unseen", "tcp_segments",
        "tcp_retrans", "tcp_retrans_acked", "tcp_retrans_unseen", "tcp_syn_again", "tcp_ooo", "tcp_midstream",
        "tcp_flows", "tcp_oneway", "tcp_replaced", "blinded", "tcp_ack_unseen", "copies"]


def figures(h):
    """The last diag line at the end, and whether the helper said mirror."""
    h.say("resync")
    seen = []
    mirror = False
    end = time.monotonic() + 2
    while time.monotonic() < end:
        line = h.wait(r"^(diag|note\tmirror)\t", 0.4)
        if line is None:
            break
        if line.startswith("diag"):
            seen.append(line)
        else:
            mirror = True
    return (dict(zip(DIAG, map(int, seen[-1].split("\t")[1:]))) if seen else {}), mirror


def replayed(source, promisc, name=None, rec=()):
    """Replay it; its figures when it has ended, and its record when saved."""
    h = Helper(KIT, "file:" + source)
    start(h, "eth0", promisc, 60 if rec else 0, rec)
    mirror = h.wait(r"^note\tmirror\t1$", 1) is not None if promisc else False
    if h.wait(r"^state\tstopped") is None:
        print("     " + repr(h.lines[-5:]))
    d, late = figures(h)
    record = None
    if name is not None:
        h.say("save")
        h.wait(r"^saved\tdone\t")
        files = sorted(f for f in caps() if f.endswith(".pcapng"))
        name.append(files[-1] if files else "")
        with open(os.path.join(CAPS, name[-1].rsplit(".", 1)[0] + ".json")) as f:
            record = json.load(f)
    h.end()
    return d, mirror or late, record


def caps():
    return sorted(os.listdir(CAPS)) if os.path.isdir(CAPS) else []


def read_back(path, *command):
    """What a helper with no source makes of a saved file or a stretch."""
    h = Helper(path)
    h.say(*command)
    said = h.wait(r"^note\tmirror\t1$", 5) is not None
    h.wait(r"^state\tstopped")
    d, _ = figures(h)
    h.end()
    return d, said


def clean(d):
    return d.get("tcp_retrans", 1) + d.get("tcp_retrans_acked", 1) + d.get("tcp_syn_again", 1) == 0


def without_root():
    n = pcap(T + "/once.pcap", False)
    pcap(T + "/twice.pcap", True)
    for path in (SHIPPED,):
        h = Helper(path, "file:" + T + "/twice.pcap")
        start(h, "eth0", 1)
        line = h.wait(r"^(error|state\tcapturing)")
        check("the shipped helper refuses a promiscuous start (%r)" % line,
              line is not None and line.startswith("error\tnomirror\tthis build offers no mirror capture"))
        h.end()
        h = Helper(path, "file:" + T + "/twice.pcap")
        start(h, "eth0", 1, 60, ("rec", 64, "stop"))
        line = h.wait(r"^(error|state\tcapturing)")
        check("and a recording of one, leaving nothing behind (%r)" % line,
              line is not None and line.startswith("error\tnomirror") and caps() == [])
        h.end()
    one, _, _ = replayed(T + "/once.pcap", 0)
    plain, said, _ = replayed(T + "/twice.pcap", 0)
    check("given twice to an ordinary capture, %s segments count as sent again" % plain.get("tcp_retrans"),
          plain.get("tcp_retrans", 0) + plain.get("tcp_retrans_acked", 0) > n // 2 and plain["copies"] == 0 and not said)
    name = []
    d, said, record = replayed(T + "/twice.pcap", 1, name)
    check("a mirror capture says so and counts %u copies" % n, said and d.get("copies") == n)
    check("and its diagnosis is the one of the traffic given once", clean(d) and
          {k: v for k, v in d.items() if k not in ("copies", "tcp_hs_max_seq")} ==
          {k: v for k, v in one.items() if k not in ("copies", "tcp_hs_max_seq")})
    text = json.dumps(record)
    check("the record says a mirror port's, its copies and what was not seen",
          record["capture"]["promiscuous"] is True and '"copies_not_judged": %u' % n in text and
          '"acknowledged_but_not_seen": 0' in text)
    d, said = read_back(KIT, "reopen", name[0])
    check("reopened, its copies are known again (%s) and it says mirror" % d.get("copies"),
          said and d.get("copies") == n and clean(d))
    d, said = read_back(SHIPPED, "reopen", name[0])
    check("the shipped helper reads it back the same", said and d.get("copies") == n and clean(d))

    d, said, _ = replayed(T + "/twice.pcap", 1, rec=("rec", 64, "stop"))
    recs = [f for f in caps() if os.path.isdir(os.path.join(CAPS, f))]
    check("RECORDER takes a mirror capture (%s copies)" % d.get("copies"), said and d.get("copies") == n and len(recs) == 1)
    if recs:
        d, said = read_back(SHIPPED, "hwindow", recs[0], 0, 60000, 0)
        check("and a stretch of the recording is judged as it was", said and d.get("copies") == n and clean(d))


# ---- a real interface ------------------------------------------------------------------------

IF = "mir0"


def promisc():
    with open("/sys/class/net/%s/flags" % IF) as f:
        return bool(int(f.read(), 16) & 0x100)


def gone(seconds=2.0):
    end = time.monotonic() + seconds
    while promisc() and time.monotonic() < end:
        time.sleep(0.01)
    return not promisc()


def ip(*a):
    subprocess.run(("ip",) + a, check=True)


def sent():
    with open("/sys/class/net/%s/statistics/tx_packets" % IF) as f:
        return int(f.read())


def one_ending(kind):
    """(promiscuous while capturing, not after, confined; for the parent: the helper gone)"""
    if kind == "parent":
        # the helper's parent, as the shell is, killed: the kernel ends the helper with it
        r, w = os.pipe()
        pid = os.fork()
        if pid == 0:
            os.close(r)
            h = Helper(KIT)
            start(h, IF, 1)
            ok = h.wait(r"^state\tcapturing") is not None
            os.write(w, b"%d" % (h.p.pid if ok else 0))
            time.sleep(60)
            os._exit(0)
        os.close(w)
        helper = int(os.read(r, 16) or 0)
        os.close(r)
        during = promisc()
        os.kill(pid, signal.SIGKILL)
        os.waitpid(pid, 0)
        after = gone()
        end = time.monotonic() + 5  # it holds the capture's lock until it is gone
        while os.path.exists("/proc/%d" % helper) and time.monotonic() < end:
            time.sleep(0.01)
        return during, after, helper > 0 and not os.path.exists("/proc/%d" % helper)
    h = Helper(KIT)
    start(h, IF, 1, 1 if kind == "limit" else 0)
    h.wait(r"^state\tcapturing")
    during = promisc()
    with open("/proc/%d/status" % h.p.pid) as f:
        confined = "Seccomp:\t2" in f.read()
    if kind == "stop":
        h.say("stop")
        h.wait(r"^state\tstopped")
    elif kind in ("discard", "quit"):
        h.say(kind)
        h.p.wait(10)
    elif kind == "limit":
        h.wait(r"^state\tstopped")
    elif kind == "kill":
        h.p.kill()
        h.p.wait()
    elif kind == "carrier":
        ip("link", "set", "mir1", "down")
        h.wait(r"^state\tstopped")
    after = gone()
    h.end()
    if kind == "carrier":
        ip("link", "set", "mir1", "up")
        time.sleep(0.1)
    return during, after, confined


def in_namespace():
    subprocess.run(["mount", "-t", "sysfs", "sysfs", "/sys"], check=True)
    ip("link", "add", IF, "type", "veth", "peer", "name", "mir1")
    for i in (IF, "mir1"):
        with open("/proc/sys/net/ipv6/conf/%s/disable_ipv6" % i, "w") as f:
            f.write("1")
        ip("link", "set", i, "up")
    time.sleep(0.2)
    tx = sent()
    check("before: not promiscuous", not promisc())
    h = Helper(SHIPPED)
    start(h, IF, 1)
    line = h.wait(r"^(error|state\tcapturing)")
    check("the shipped helper refuses, and the interface is left as it was",
          line is not None and line.startswith("error\tnomirror") and not promisc())
    h.end()
    h = Helper(SHIPPED)
    start(h, IF, 0)
    h.wait(r"^state\tcapturing")
    check("its ordinary capture is not promiscuous", not promisc())
    h.end()
    for kind, what in (("stop", "STOP"), ("discard", "DISCARD"), ("quit", "leaving the app"), ("limit", "the time limit"),
                       ("kill", "SIGKILL of the helper"), ("parent", "SIGKILL of its parent"),
                       ("carrier", "the carrier lost")):
        n = 3 if kind == "limit" else 10
        got = [one_ending(kind) for _ in range(n)]
        check("%s: promiscuous while capturing, confined, and not after, %u of %u" %
              (what, sum(all(g) for g in got), n), all(all(g) for g in got))
    check("nothing was sent on the interface", sent() == tx)


T = tempfile.mkdtemp(prefix="ppc-mirror-")
os.makedirs(HERE + "/out", exist_ok=True)
CAPS = "%s/out/mirror-captures-%d" % (HERE, os.getpid())  # made by the helper, for the identity it takes
os.makedirs(T + "/run")
os.makedirs(T + "/log")
os.chmod(T, 0o755)
try:
    if os.environ.get("PPC_MIRROR_IN_NS") == "1":
        in_namespace()
    else:
        without_root()
        backend = subprocess.run([KIT, "backend"], capture_output=True, text=True).stdout.strip()
        if os.geteuid() != 0 or backend != "pcap":
            print("skip a real interface: needs root and libpcap (uid %d, backend %s)" % (os.geteuid(), backend))
        else:
            sys.stdout.flush()
            r = subprocess.run(["unshare", "-n", "-m", sys.executable, os.path.abspath(__file__), SHIPPED, KIT],
                               env=dict(os.environ, PPC_MIRROR_IN_NS="1"))
            failed += r.returncode != 0
finally:
    shutil.rmtree(T, ignore_errors=True)
    shutil.rmtree(CAPS, ignore_errors=True)
print("pos_capture_mirror_test: %d failure(s)" % failed)
sys.exit(1 if failed else 0)
