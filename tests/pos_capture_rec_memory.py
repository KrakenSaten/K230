#!/usr/bin/env python3
"""The memory of a running recording against its budget (ADR-016 amendment 10,
Consequences; RECORDER.md section 7).

  tests/pos_capture_rec_memory.py <pos-capture> [--report [UID]]

A recording is two processes: the capture helper (the buffer, the analysis
tables, the history, the queue) and its writer, forked from it before anything
is captured, so some pages are one page in both. What is held to the budget is

  aggregate     the helper's resident memory + the writer's (VmRSS). A page
                both have is counted twice, so this is never less than what is
                used.

--report also splits it, from /proc/<pid>/smaps_rollup:

  independent   Private_Clean + Private_Dirty of each: its own alone
  shared        the rest: program and library pages, and pages of the helper's
                the writer still has from the fork

Both processes are closed to everyone but root (PR_SET_DUMPABLE 0), so the
split needs root; UID is whom the helper is then started as.

Measured with the buffer gone round and, with the writer stopped, the queue
full: the most a recording can have of both. That it grows until then is the
buffer being touched for the first time, not a leak, and the two are told
apart here: what is allocated (VmData) is the same from the first second to
the last, and once the buffer has gone round the resident memory stays where
it is while it goes round again. HOST figures; the unit's are
measured on the unit (RECORDER.md section 9).

Copyright (c) 2026 Doors authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

BUDGET_KIB = 36 * 1024
RATE = 20000
AGAIN_S = 14  # at RATE the 16 MiB ring and the 65,536 summaries go round once more
QUEUE_KIB = 2048
checks = failed = 0


def check(what, ok):
    global checks, failed
    checks += 1
    failed += not ok
    print(("ok   " if ok else "FAIL ") + what)


def status(pid, key):
    for line in open(f"/proc/{pid}/status"):
        if line.startswith(key + ":"):
            return int(line.split()[1])
    return 0


def smaps(pid, split):
    rss = status(pid, "VmRSS")
    if not split:
        return {"rss": rss}
    out = {}
    for line in open(f"/proc/{pid}/smaps_rollup"):
        f = line.split()
        if len(f) == 3 and f[2] == "kB":
            out[f[0].rstrip(":")] = int(f[1])
    own = out["Private_Clean"] + out["Private_Dirty"]
    return {"rss": out["Rss"], "pss": out["Pss"], "own": own, "shared": out["Rss"] - own}


def rec_line(path):
    last = None
    for line in open(path, errors="replace"):
        if line.startswith("rec\t"):
            last = line.rstrip("\n").split("\t")
    return last


def main():
    helper = os.path.realpath(sys.argv[1])
    split = "--report" in sys.argv
    who = int(sys.argv[3]) if len(sys.argv) > 3 else None
    os.makedirs("out", exist_ok=True)
    work = tempfile.mkdtemp(prefix="rec-memory-", dir=os.path.realpath("out"))
    os.chmod(work, 0o755)
    writer = 0
    try:
        dirs = {d: os.path.join(work, d) for d in ("run", "log", "captures")}
        for d in dirs.values():
            os.mkdir(d, 0o700)
            if who is not None:
                os.chown(d, who, who)
        env = dict(os.environ, POCKETOS_RUNTIME_DIR=dirs["run"], POCKETOS_LOG_DIR=dirs["log"], POCKETOS_LOG_STDERR="0",
                   POCKETOS_CAPTURES_DIR=dirs["captures"])
        env.pop("POCKETOS_CAPTURE_SOURCE", None)
        out = os.path.join(work, "out")
        p = subprocess.Popen([helper, "session", "--source", f"synth:{RATE}:1"], stdin=subprocess.PIPE,
                             stdout=open(out, "w"), stderr=subprocess.STDOUT, env=env, user=who, group=who,
                             extra_groups=None if who is None else [])
        p.stdin.write(b"start synth0 headers 0 all 600 rec 1024 roll\n")
        p.stdin.flush()
        time.sleep(1)
        early = (status(p.pid, "VmData"), status(p.pid, "VmRSS"))
        # until its memory stands still: the buffer has gone round
        was = -1
        deadline = time.time() + 60
        while time.time() < deadline:
            time.sleep(3)
            now = status(p.pid, "VmRSS")
            if now == was:
                break
            was = now
        time.sleep(AGAIN_S)
        again = status(p.pid, "VmRSS")
        writer = int(open(f"/proc/{p.pid}/task/{p.pid}/children").read().split()[0])
        rows = [("the buffer gone round", smaps(p.pid, split), smaps(writer, split))]
        before = int(rec_line(out)[16])
        os.kill(writer, signal.SIGSTOP)
        time.sleep(4)
        rows.append(("and the queue full", smaps(p.pid, split), smaps(writer, split)))
        refused = int(rec_line(out)[16])
        data = (status(p.pid, "VmData"), status(writer, "VmData"))
        os.kill(writer, signal.SIGCONT)
        p.stdin.write(b"stop\n")
        p.stdin.flush()
        time.sleep(1.5)
        p.stdin.write(b"quit\n")
        p.stdin.close()
        ended = p.wait(20)
        writer = 0

        if split:
            print("HOST figures, KiB; never a K230's.")
            print("| | Helper, its own | Helper, shared | Writer, its own | Writer, shared | Aggregate (Rss + Rss) | Each page once (Pss + Pss) |")
            print("| --- | --- | --- | --- | --- | --- | --- |")
            for what, h, w in rows:
                print(f"| {what} | {h['own']} | {h['shared']} | {w['own']} | {w['shared']} | {h['rss'] + w['rss']} | {h['pss'] + w['pss']} |")
            print(f"allocated, used or not (VmData): helper {data[0]}, writer {data[1]}")
        total = [h["rss"] + w["rss"] for _, h, w in rows]
        check(f"it filled: {early[1]} KiB resident in the first second, {was} when the buffer had gone round", was > early[1])
        check(f"and then stood still while the buffer went round again ({again - was:+d} KiB)", abs(again - was) <= 64)
        check(f"nothing was allocated after START: {early[0]} KiB in the first second, {data[0]} in the last", data[0] == early[0])
        check("the queue was full: packets were refused, and only then", before == 0 and refused > 0)
        check(f"and took what it may, {QUEUE_KIB} KiB, and no more", total[1] - total[0] <= QUEUE_KIB + 256)
        check("the writer is small: the buffer and the history are not copied into it", all(w["rss"] < 4096 for _, _, w in rows))
        check(f"a recording, all of it: {total[1]} KiB of the {BUDGET_KIB} KiB budgeted (host)", max(total) <= BUDGET_KIB)
        check("it ended whole", ended == 0 and not any(f.endswith(".part") for _, _, fs in os.walk(dirs["captures"]) for f in fs))
    finally:
        if writer:
            os.kill(writer, signal.SIGCONT)
        shutil.rmtree(work, ignore_errors=True)
    print(f"pos_capture_rec_memory: {checks} checks, {failed} failure(s)")
    return 1 if failed else 0


sys.exit(main())
