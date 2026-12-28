#!/usr/bin/env python3
"""AIR's listening time at the helper (ADR-016 amendment 17, protocol 22).

    tests/pos_capture_air_test.py <pos-capture-testhooks>

The test build's fake tuner and the synthetic neighbourhood. A plan of one
channel must know its channel and book its time. The tuner says its first
channel right after "ready", and when both came in one read that line stayed
unread for the whole capture (found on Unit B, 2026-12-28). Which way they
come is a race, so many captures are started at once.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

HOOKS = os.path.abspath(sys.argv[1])
MANY = 24
failed = 0


def check(what, ok):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


top = tempfile.mkdtemp()


def begin(i, plan):
    d = os.path.join(top, str(i))
    for s in ("run", "log", "cap"):
        os.makedirs(os.path.join(d, s), mode=0o700)
    env = dict(os.environ, POS_CAPTURE_TEST_TUNER="fake", POCKETOS_RUNTIME_DIR=d + "/run", POCKETOS_LOG_DIR=d + "/log",
               POCKETOS_CAPTURES_DIR=d + "/cap")
    out = open(d + "/out", "wb")
    p = subprocess.Popen([HOOKS, "session", "--source", "synth:400:1"], stdin=subprocess.PIPE, stdout=out,
                         stderr=subprocess.DEVNULL, env=env)
    p.stdin.write(("start air0 headers 0 all 0 air %s\n" % plan).encode())
    p.stdin.flush()
    return d, p, out


runs = [begin(i, "20:1000:1") for i in range(MANY)] + [begin(MANY, "20:250:1,6,11")]
time.sleep(4)
for _, p, _ in runs:
    p.stdin.write(b"air 7\n")
    p.stdin.flush()
time.sleep(1)
answers = []
for d, p, out in runs:
    p.stdin.write(b"stop\nquit\n")
    p.stdin.close()
for d, p, out in runs:
    try:
        p.wait(20)
    except subprocess.TimeoutExpired:
        p.kill()
    out.close()
    with open(d + "/out", "rb") as f:
        answers.append([x.decode("utf-8", "replace").split("\t") for x in f.read().split(b"\n")])
shutil.rmtree(top)


def dwell(rows):
    return {int(r[2]): int(r[9]) for r in rows if r[0] == "air.ch"}


one, hop = answers[:MANY], answers[MANY]
check("every capture answered `air` whole", all(any(r[0] == "air.end" for r in a) for a in answers))
known = [a for a in one if [r for r in a if r[0] == "air"][-1][19] == "2412"]
check("one channel: each knows where it listens (%d of %d)" % (len(known), MANY), len(known) == MANY)
ms = [dwell(a).get(1, 0) for a in one]
check("one channel: its time is booked, a second at a time (%d to %d ms)" % (min(ms), max(ms)),
      min(ms) >= 2000 and max(ms) <= 9000)
h = dwell(hop)
check("hopped: each channel has a share of the time (%s ms)" % ", ".join(str(h.get(c, 0)) for c in (1, 6, 11)),
      all(h.get(c, 0) >= 500 for c in (1, 6, 11)))
check("fields: air.bss 19, air.ch 14, air.begin 6",
      {(r[0], len(r)) for a in answers for r in a if r[0] in ("air.bss", "air.ch", "air.begin")} ==
      {("air.bss", 19), ("air.ch", 14), ("air.begin", 6)})
print("pos_capture_air_test: %d failure(s)" % failed)
sys.exit(1 if failed else 0)
