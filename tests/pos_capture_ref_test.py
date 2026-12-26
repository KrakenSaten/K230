#!/usr/bin/env python3
"""A capture kept as a place's reference and held against one, at the helper
(ADR-016 amendment 14, protocol 17).

    tests/pos_capture_ref_test.py <pos-capture> <pos-capture-testhooks>

On the generated source: kept, looked at, compared with itself (live and
reopened from its file), replaced; when each is refused; files that are not
what they should be; and that the release build keeps nothing generated.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import json
import os
import select
import shutil
import subprocess
import sys
import tempfile
import time

RELEASE = os.path.abspath(sys.argv[1])
HOOKS = os.path.abspath(sys.argv[2])
failed = 0


def check(what, ok):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


class Helper:
    def __init__(self, exe=HOOKS, source="synth:2000:7", short=True):
        e = dict(os.environ, POCKETOS_RUNTIME_DIR=T + "/run", POCKETOS_LOG_DIR=T + "/log", POCKETOS_LOG_STDERR="0",
                 POCKETOS_CAPTURES_DIR=CAPS)
        e.pop("POCKETOS_CAPTURE_SOURCE", None)
        if short:
            e["POS_CAPTURE_TEST_REF_SHORT"] = "1"
        self.p = subprocess.Popen([exe, "session"] + (["--source", source] if source else []), stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=e)
        self.lines = []
        self.buf = b""

    def say(self, *words):
        self.p.stdin.write(("\t".join(str(w) for w in words) + "\n").encode())
        self.p.stdin.flush()

    def wait(self, prefix, seconds=10):
        """The first line from here on that starts so, split; or None."""
        at = getattr(self, "at", 0)
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            while at < len(self.lines):
                at += 1
                if self.lines[at - 1].startswith(prefix):
                    self.at = at
                    return self.lines[at - 1].split("\t")
            if select.select([self.p.stdout], [], [], 0.2)[0]:
                data = os.read(self.p.stdout.fileno(), 65536)
                if not data:
                    return None
                *whole, self.buf = (self.buf + data).split(b"\n")
                self.lines += [x.decode("utf-8", "replace") for x in whole]
        return None

    def compare(self, place):
        self.say("ref.compare", place)
        first = self.wait("ref.")
        if not first or first[0] != "ref.begin":
            return first, []
        rows = [first]
        while rows[-1][0] != "ref.end":
            rows.append(self.wait("ref."))
        return first, rows

    def end(self):
        self.p.stdin.close()
        self.p.wait(20)
        self.p.stdout.close()


def words(rows):
    return "".join("SDC"[int(r[2])] for r in rows if r[0] == "ref.row")


def path(place):
    return os.path.join(CAPS, "reference-%s.json" % place)


os.makedirs("out", exist_ok=True)  # never /tmp: the helper does not save there
T = os.path.abspath(tempfile.mkdtemp(prefix="psk-ref-", dir="out"))
CAPS = T + "/caps"
os.makedirs(T + "/run")
os.makedirs(T + "/log")
try:
    h = Helper()
    h.say("start", "synth0", "headers", 0, "all", 0)
    time.sleep(2.0)
    h.say("ref.save", "OFFICE")
    check("not while it captures", h.wait("ref.saved")[2] == "state")
    time.sleep(4.0)
    h.say("stop")
    h.wait("state\tstopped") or h.wait("state")
    time.sleep(0.5)
    h.say("ref.look", "OFFICE")
    r = h.wait("ref.item")
    check("a place that has none says so", r[2] == "nofile")
    check("and so does comparing with it", h.compare("OFFICE")[0][2] == "nofile")
    h.say("ref.save", "../X")
    check("a place that is no name is a bad command", h.wait("error") is not None)
    h.say("ref.save", "OFFICE")
    r = h.wait("ref.saved")
    check("a stopped capture is kept (%s)" % r[2], r[1:] == ["OFFICE", "ok"])
    st = os.stat(path("OFFICE"))
    check("in one file, 0600, and no part left", st.st_mode & 0o777 == 0o600 and
          [f for f in os.listdir(CAPS)] == ["reference-OFFICE.json"])
    doc = json.load(open(path("OFFICE")))
    check("which is JSON, with DNS and devices (%d answered, %d devices)" % (doc["dns"]["answered"], len(doc["network"]["devices"])),
          doc["dns"]["answered"] > 0 and len(doc["network"]["devices"]) > 0)
    check("and nothing but what the design names", sorted(doc) == sorted(
        ["schema", "schema_version", "place", "started_s", "duration_s", "wireless", "capture_filter", "losses_known",
         "frames_seen", "frames_lost", "dns", "network"]) and
        all(sorted(d) == ["ipv4", "mac", "roles"] for d in doc["network"]["devices"]))
    first, rows = h.compare("OFFICE")
    check("held against itself, no row differs: %s" % words(rows), "D" not in words(rows) and "S" in words(rows) and len(words(rows)) == 6)
    h.say("ref.look", "OFFICE")
    r = h.wait("ref.item")
    gw = doc["network"]["gateway"]
    check("and the gateway is the same when both parts of it are known", r[2] == "ok" and (r[5] == "1") == bool(gw["ipv4"] and gw["mac"]))

    # one change in the file, one row
    next(d for d in doc["network"]["devices"] if d["roles"] == 0)["mac"] = "00:00:5e:00:53:99"
    doc["place"] = "CHANGED"
    json.dump(doc, open(path("CHANGED"), "w"))
    os.chmod(path("CHANGED"), 0o600)
    first, rows = h.compare("CHANGED")
    named = [r for r in rows if r[0] == "ref.name" and r[1] == "5"]
    check("another device in the reference: that row (%s), and both named" % words(rows), words(rows)[5] == "D" and
          words(rows)[:5].count("D") == 0 and {r[2] for r in named} == {"0", "1"} and any(r[4] == "00:00:5e:00:53:99" for r in named))

    # files that are not what they should be
    ino = os.stat(path("OFFICE")).st_ino
    h.say("ref.save", "OFFICE")
    check("kept again, in place of the first", h.wait("ref.saved")[2] == "ok" and os.stat(path("OFFICE")).st_ino != ino)
    os.symlink(path("OFFICE"), path("LINK"))
    shutil.copy(path("OFFICE"), path("OTHER"))
    open(path("EMPTY"), "w").close()
    open(path("BIG"), "w").write(" " * 70000)
    os.link(path("OTHER"), path("TWICE"))
    os.mkdir(path("DIR"))
    got = {}
    for p in ("LINK", "OTHER", "EMPTY", "BIG", "TWICE", "DIR"):
        h.say("ref.look", p)
        got[p] = h.wait("ref.item")[2]
    check("a link, two names, a folder, one empty, one too large, one of another place: %s" % got,
          got == {"LINK": "unsafe", "OTHER": "unsafe", "EMPTY": "badfile", "BIG": "toolarge", "TWICE": "unsafe", "DIR": "unsafe"})
    os.unlink(path("TWICE"))
    h.say("ref.look", "OTHER")
    check("a file under another place's name is refused", h.wait("ref.item")[2] == "badfile")
    victim = T + "/victim"
    open(victim, "w").write("untouched")
    os.unlink(path("LINK"))
    os.symlink(victim, path("LINK"))
    os.symlink(victim, CAPS + "/.reference-LINK.json.part")
    h.say("ref.save", "LINK")
    check("kept over a link: the link goes, what it led to stays", h.wait("ref.saved")[2] == "ok" and
          open(victim).read() == "untouched" and not os.path.islink(path("LINK")))

    # reopened from its file, the same capture
    h.say("save")
    saved = h.wait("saved\tdone")
    name = [f for f in os.listdir(CAPS) if f.startswith("capture-") and f.endswith((".pcapng", ".pcap"))]
    h.end()
    check("the capture is saved", saved is not None and len(name) == 1)
    # the gateway this device had, as a record of an interface says it: a
    # reopened capture knows it, and one spelled another way is not taken
    jname = CAPS + "/" + [f for f in os.listdir(CAPS) if f.startswith("capture-") and f.endswith(".json")][0]
    record = open(jname).read()
    check("a generated capture's record names no gateway", "gateway_ipv4" not in record)
    for text, known in (("192.0.2.1", True), ("192.0.2.01", False), ("999.0.2.1", False), ("224.0.0.1", False)):
        with open(jname, "w") as f:
            f.write(record.replace('"interface":', '"gateway_ipv4":"%s","interface":' % text, 1))
        h = Helper(source=None)
        h.say("reopen", name[0])
        h.wait("reopened", 30)
        time.sleep(0.3)
        h.say("ref.save", "GW")
        h.wait("ref.saved")
        h.end()
        got = json.load(open(path("GW")))["network"]["gateway"]["ipv4"]
        check("a record's gateway %s: %s" % (text, "taken" if known else "not taken"), got == text if known else got != text)
        os.unlink(path("GW"))
    open(jname, "w").write(record)
    h = Helper(source=None)
    h.say("reopen", name[0])
    check("and reopened", h.wait("reopened", 30) is not None)
    time.sleep(0.5)
    first, rows = h.compare("OFFICE")
    check("reopened, it is still the same: %s" % words(rows), "D" not in words(rows) and "S" in words(rows))
    h.say("ref.save", "FILE")
    check("and can be kept from its file", h.wait("ref.saved")[2] == "ok")
    h.end()

    h = Helper(short=False)
    h.say("start", "synth0", "headers", 0, "all", 0)
    time.sleep(1.5)
    h.say("stop")
    time.sleep(0.5)
    h.say("ref.save", "SHORT")
    check("under five minutes is refused", h.wait("ref.saved")[2] == "short" and not os.path.exists(path("SHORT")))
    h.end()
    h = Helper(exe=RELEASE)
    h.say("start", "synth0", "headers", 0, "all", 0)
    time.sleep(1.5)
    h.say("stop")
    time.sleep(0.5)
    h.say("ref.save", "MADEUP")
    check("the release build keeps nothing generated", h.wait("ref.saved")[2] == "kind" and not os.path.exists(path("MADEUP")))
    h.end()
    check("and no part file is left", not [f for f in os.listdir(CAPS) if f.endswith(".part")])
finally:
    shutil.rmtree(T, ignore_errors=True)
print("pos_capture_ref_test: %d failure(s)" % failed)
sys.exit(failed != 0)
