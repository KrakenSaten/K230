#!/usr/bin/env python3
"""gatewayd, Remote start and the tailnet's listener (ADR-019 amendment 4),
end to end: the real service (the test-hooks build) between a fake shell on a
real pocketipc socket and real TLS clients, on loopback.

  python3 tests/gatewayd_remote_e2e_test.py <path to gatewayd-testhooks>

What is driven: that each of the five methods needs remote_start and the scope
that shows its app; what reaches the shell (the method, checked parameters,
the paired name) and what reaches the client; an older shell; the limit; and
the second listener: there only while the file of doors-tailscale names a
tailnet address and a phone is paired, for paired keys alone, and with
sessions of its own.

The Wi-Fi listener is on 127.0.0.2 here, so that the tailnet's, always
127.0.0.1, can have the same port as on a unit.

Copyright (c) 2026 Doors authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import socket
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gatewayd_e2e_lib as lib  # noqa: E402

lib.HOST = "127.0.0.2"
from gatewayd_e2e_lib import *  # noqa: E402,F401,F403
from gatewayd_capture_lib import FakeShell, scopes, wait_for  # noqa: E402

TAIL = "127.0.0.1"
OPENS = {"rift.open", "capture.open", "capture.start", "vision.open", "vision.close"}


class Shell(FakeShell):
    old = False
    refuse = None

    def answer(self, m, p):
        if m in OPENS and not self.old:
            if self.refuse:
                return (self.refuse, "LEAK")
            return {"starting": True, "note": "LEAK"} if m == "capture.start" else {"note": "LEAK"}
        return super().answer(m, p)


def tail_open():
    s = socket.socket()
    s.settimeout(1)
    try:
        s.connect((TAIL, lib.PORT))
        return True
    except OSError:
        return False
    finally:
        s.close()


def tailnet(text, mode=0o600):
    if text is None:
        if os.path.exists(lib.TAILNET):
            os.unlink(lib.TAILNET)
        return
    with open(lib.TAILNET + ".new", "w") as f:
        f.write(text)
    os.chmod(lib.TAILNET + ".new", mode)
    os.rename(lib.TAILNET + ".new", lib.TAILNET)


def join(ident, fp, host=None):
    c = Client(ident, pin=fp, host=host)
    c.greeting = c.hello()["result"]
    return c


ENGINE = {"engine": "umshno", "service": "umshnod", "available": {"meshcore": True, "umshno": True, "LEAK": 1},
          "meshcore_enabled": True, "state": "failed", "restored": True, "error": "LEAK /etc/init.d"}
TOLD = {"available": {"meshcore": True, "umshno": True}, "engine": "umshno", "state": "failed", "restored": True}

shell = None
sysd = None
try:
    print("gatewayd remote start e2e")
    set_password(True)
    shell = Shell()
    sysd = FakeService("sysd", {"mesh_engine.status": ENGINE, "mesh_engine.switch": dict(ENGINE, state="running")})
    A, B = Identity("a"), Identity("b")
    tailnet("100.101.102.103\n")
    ctl = start()
    ctl.call("gateway.subscribe")
    time.sleep(0.3)
    check("a tailnet and no paired phone: nothing listens on loopback", not tail_open())

    # ---- 1. the scopes ------------------------------------------------------------------
    START = {"iface": "eth0", "limit_s": 300}
    fp, d, _ = pair(ctl, A, "phone A", ["status", "remote_start"])
    check("remote_start is granted at pairing when chosen", d["result"]["paired"] is True)
    pair(ctl, B, "phone B", ["status", "mesh_read", "capture_view", "capture_control", "vision"])
    a, b = join(A, fp), join(B, fp)
    wait_for("the shell is connected to", lambda: shell.live == 1)
    calls = [("rift.open", None), ("capture.open", None), ("capture.start", START), ("vision.open", None),
             ("vision.close", None)]
    check("remote_start alone opens nothing (code 7)", all(lib.err_code(a.call(m, p)) == 7 for m, p in calls))
    check("nor does every other scope without it", all(lib.err_code(b.call(m, p)) == 7 for m, p in calls))
    check("and none of that reached the shell", not [m for m, _ in shell.calls if m in OPENS])
    check("the capability is offered by the scope alone",
          "remote_start" in a.greeting["capabilities"] and "remote_start" not in b.greeting["capabilities"])
    check("mesh_engine.status is mesh_read's to read, and the switch is not", b.call("mesh_engine.status").get("result") == TOLD and
          lib.err_code(b.call("mesh_engine.switch", {"engine": "meshcore"})) == 7)
    check("without mesh_read neither", lib.err_code(a.call("mesh_engine.status")) == 7 and
          lib.err_code(a.call("mesh_engine.switch", {"engine": "meshcore"})) == 7)
    b.close()

    # ---- 2. what goes up and what comes back ------------------------------------------------
    scopes(ctl, A, ["status", "mesh_read", "capture_view", "capture_control", "vision", "remote_start"])
    check("each open is answered, and says nothing more",
          all(a.call(m).get("result") == {} for m in ("rift.open", "capture.open", "vision.open", "vision.close")))
    r = a.call("mesh_engine.switch", {"engine": "meshcore"})
    check("the engine is switched by sysd, whose own words stay there", r.get("result") == dict(TOLD, state="running") and
          [p for m, p in sysd.calls if m == "mesh_engine.switch"] == [{"engine": "meshcore"}])
    check("no other engine and nothing beside it (code 2)",
          all(lib.err_code(a.call("mesh_engine.switch", p)) == 2 for p in (None, {}, {"engine": "x"}, {"engine": "umshno", "force": True})) and
          len([m for m, _ in sysd.calls if m == "mesh_engine.switch"]) == 1)
    r = a.call("capture.start", START)
    check("capture.start is answered with starting alone", r.get("result") == {"starting": True})
    check("the unit is told the paired name with it, and nothing of the client's own",
          shell.of("capture.start") == [{"iface": "eth0", "limit_s": 300, "client": "phone A"}])
    n = len(shell.calls)
    bad = [("capture.start", None), ("capture.start", {"iface": "eth0"}), ("capture.start", {"iface": "eth0", "limit_s": 0}),
           ("capture.start", dict(START, keep="full")), ("capture.start", dict(START, client="x")),
           ("vision.open", {"mode": "face"}), ("rift.open", {"x": 1})]
    check("other parameters are refused here (code 2): no limit, FULL, a name, a mode",
          all(lib.err_code(a.call(m, p)) == 2 for m, p in bad) and
          not [m for m, _ in shell.calls[n:] if m in OPENS])
    shell.refuse = 3
    r = a.call("vision.open")
    check("a refusal of the unit keeps its code and not its words", lib.err_code(r) == 3 and "LEAK" not in str(r))
    shell.refuse, shell.old = None, True
    check("an older shell is unavailable, not a method that is missing", lib.err_code(a.call("rift.open")) == 9)
    shell.old = False
    codes = [lib.err_code(a.call("rift.open")) for _ in range(20)]
    check("at most twenty a minute, then rate limited (%r)" % codes[-1], codes[-1] == 10 and codes[0] is None)

    # ---- 3. the tailnet's listener --------------------------------------------------------------
    wait_for("a paired phone: loopback listens", tail_open)
    check("gateway.status says where", ctl.call("gateway.status")["result"].get("tailnet") == "100.101.102.103")
    b = join(B, fp, TAIL)
    check("a paired phone is served there, and hears the address",
          b.greeting["paired"] is True and b.greeting.get("tailnet") == "100.101.102.103")
    ctl.call("gateway.pair_begin")
    X = Identity("x")
    check("an unknown key is refused there, though a pairing window is open", refused(X, host=TAIL))
    c = Client(X, pin=fp)
    check("and let to the door on the unit's own network", c.hello()["result"]["paired"] is False)
    c.close()
    ctl.call("gateway.pair_cancel")

    a2 = join(A, fp)
    tailnet(None)
    check("the tailnet gone: its session ends", b.closed(timeout=9))
    check("and its listener", not tail_open())
    check("the other listener's session stays", "result" in a2.call("gateway.ping"))
    a2.close()
    for text, mode, what in (("192.168.1.4\n", 0o600, "an address of another network"),
                             ("100.128.0.1\n", 0o600, "one just past the tailnet's range"),
                             ("100.64.0.1\n", 0o666, "a file anyone may write"), ("junk", 0o600, "junk")):
        tailnet(text, mode)
        time.sleep(5.4)
        check("the file holding %s opens nothing" % what, not tail_open())
    tailnet("100.64.0.1")
    wait_for("a tailnet again: it listens again", tail_open)
    a = join(A, fp, TAIL)
    ctl.call("gateway.revoke", {"client": A.fp_hex})
    check("a revoked phone is put out there too", a.closed())
    check("and not let in again", refused(A, host=TAIL))
    ctl.call("gateway.revoke", {"client": B.fp_hex})
    wait_for("nobody paired: loopback is closed", lambda: not tail_open())
    lib.stop()
except Exception as ex:  # a broken step is a failure, not a traceback alone
    import traceback

    traceback.print_exc()
    check("the suite ran to its end (%s)" % ex, False)
finally:
    if lib.proc is not None:
        lib.proc.kill()
        print(lib.proc.stderr.read().decode(errors="replace")[-2000:])
    for svc in (shell, sysd):
        if svc is not None:
            svc.stop()
    shutil.rmtree(ROOT, ignore_errors=True)

print("gatewayd remote start e2e: %d checks, %d failed" % (lib.checks, lib.failed))
sys.exit(0 if lib.failed == 0 else 1)
