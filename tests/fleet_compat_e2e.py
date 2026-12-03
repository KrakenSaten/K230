"""Fleet 2.0 against another build of Fleet, end to end over the local network.

    python3 tests/fleet_compat_e2e.py PEERD OTHER_PLAYER APP ROOT

  PEERD         the shipped peerd (services/peerd/peerd)
  OTHER_PLAYER  tests/fleet_lan_player built from the OTHER tree - master, as
                it was before Fleet 2.0: its session, LAN link and match
  APP           this tree's fleet_app_test: with FLEET_APP_TEST_COMPAT set it
                is one device running the real Fleet 2.0 app, pressing its
                own keys (tests/fleet_app_test.c, section 10)
  ROOT          an empty directory

Two peerd processes, each in a network namespace of its own on one subnet
(tests/fleet_lan_e2e.py builds it and is reused for it). Then, with the two
devices swapping roles:

  1. Fleet 2.0 hosts. MULTIPLAYER, the local network, tap the player, INVITE.
     The other build accepts. Fleet 2.0 deploys and commits its fleet with no
     further press; the other build deploys its own. A whole match, turn by
     turn. Then the other build's player is replaced by a fresh one (the same
     device, the same identity, nothing in hand), Fleet 2.0 presses REMATCH,
     the invitation is accepted, and a second whole match is played.
  2. The other build hosts and invites Fleet 2.0, which shows the invitation,
     does not answer it by itself, and - ACCEPT pressed - deploys, commits and
     plays a whole match.

Each match must end on both sides with one win and one loss, both fleets
verified against their commitments, no violation, and the same number of
plies. Must be started as tests/fleet_lan_e2e.py is (tests/
fleet_compat_e2e_test.sh does): the first process of a user, network, mount
and process namespace of its own.

No hardware, and nothing here leaves the namespaces it makes.

Copyright (c) 2026 Doors authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import subprocess
import sys
import threading
import time

PEERD, PLAYER, APP, ROOT = sys.argv[1:5]
APP = os.path.abspath(APP)
ROOT = os.path.abspath(ROOT)
sys.argv = [sys.argv[0], PEERD, PLAYER, ROOT, "compat"]
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fleet_lan_e2e as e  # noqa: E402  (the network, peerd and the other build's player)


class App(object):
    """One device running the Fleet 2.0 app."""

    def __init__(self, peerd, role, tag):
        self.lines = []
        self.lock = threading.Lock()
        self.go = os.path.join(ROOT, tag + ".go")
        state = os.path.join(ROOT, tag + "-state")
        os.makedirs(state, exist_ok=True)
        env = dict(os.environ)
        env.update(POCKETOS_RUNTIME_DIR=peerd.dirs["run"], FLEET_APP_TEST_COMPAT=role,
                   FLEET_COMPAT_GO=self.go, SDL_VIDEODRIVER="dummy", TMPDIR=state)
        self.log = open(os.path.join(ROOT, tag + ".log"), "w")
        self.proc = subprocess.Popen([APP], stdout=subprocess.PIPE, stderr=self.log, env=env,
                                     universal_newlines=True)
        self.t = threading.Thread(target=self.read)
        self.t.daemon = True
        self.t.start()

    def read(self):
        for line in self.proc.stdout:
            line = line.strip()
            self.log.write(line + "\n")
            self.log.flush()
            with self.lock:
                self.lines.append(line)

    def find(self, prefix):
        with self.lock:
            for line in self.lines:
                if line.startswith(prefix):
                    return line
        return None

    def stuck(self):
        with self.lock:
            return [l for l in self.lines if l.startswith("STUCK") or l.startswith("FAIL")]

    def match(self, label):
        line = self.find(label + " ")
        if not line:
            return None
        return dict(kv.split("=", 1) for kv in line.split()[1:])

    def exited(self):
        return self.proc.poll()

    def stop(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def both_sides(label, app_match, other):
    """One match, as each side ended it."""
    e.ok(label + ": Fleet 2.0 ended it, the other build's fleet verified",
         app_match is not None and app_match["phase"] == "done" and app_match["verify"] == "1" and
         app_match["reason"] == "0" and app_match["violations"] == "0", app_match)
    e.ok(label + ": the other build ended it, Fleet 2.0's fleet verified",
         other is not None and other["verify"] == "1" and other["end"] == "0" and
         other["violations"] == "0", other)
    if app_match and other:
        won = {"1": "win", "2": "loss"}.get(app_match["outcome"], "?")
        e.ok(label + ": one win and one loss",
             sorted([won, other["outcome"]]) == ["loss", "win"], (won, other["outcome"]))
        e.ok(label + ": the same number of plies on both sides",
             app_match["plies"] == other["plies"], (app_match["plies"], other["plies"]))
        print("     %s: %s plies; Fleet 2.0 %s, the other build %s; resyncs %s / %s" %
              (label, other["plies"], won, other["outcome"], app_match["resyncs"],
               other["resyncs"]), flush=True)


def main():
    addr_b = e.build_network(False)
    e.ok("the two devices reach each other by address",
         e.wait_for(lambda: e.reachable("a", addr_b), 10))
    a = e.Peerd("a", "a", "ALPHA")
    b = e.Peerd("b", "b", "BRAVO")
    running = []
    try:
        e.ok("peerd A is ready", a.start())
        e.ok("peerd B is ready", b.start())

        # ---- 1. Fleet 2.0 hosts; the other build is the guest ---------------
        guest = e.Player(b, "guest", os.path.join(ROOT, "other-guest-1.v1"), 22)
        app = App(a, "host", "app-host")
        running = [guest, app]
        e.ok("Fleet 2.0 invited the other build from its lobby",
             e.wait_for(lambda: app.find("STEP INVITE invited") or app.stuck(), 60) and
             not app.stuck(), app.stuck())
        e.ok("the other build accepted",
             e.wait_for(lambda: guest.find("ACCEPTED"), 60))
        e.ok("Fleet 2.0 deployed and committed with no press, and it is a battle",
             e.wait_for(lambda: app.find("STEP the board is on screen") or app.stuck(), 120) and
             not app.stuck(), app.stuck())
        e.ok("the other build deployed too", e.wait_for(lambda: guest.find("DEPLOYED"), 30))
        e.ok("turns were exchanged", e.wait_for(lambda: guest.ply() >= 10 or app.stuck(), 120) and
             guest.ply() >= 10, guest.ply())
        e.wait_for(lambda: app.find("REMATCH-READY") or app.stuck() or app.exited() is not None, 500)
        e.wait_for(lambda: guest.done(), 60)
        both_sides("match 1", app.match("MATCH1"), guest.done())

        # The other device's player is put away and a fresh one opened: the
        # same peerd, so the same identity, with nothing in hand - a person
        # back in the lobby after a match.
        guest.stop()
        guest2 = e.Player(b, "guest", os.path.join(ROOT, "other-guest-2.v1"), 23)
        running = [guest2, app]
        e.ok("the other build is in its lobby again", e.wait_for(lambda: guest2.find("READY"), 20))
        open(app.go, "w").close()
        e.ok("REMATCH invited the same identity under a new session",
             e.wait_for(lambda: app.find("STEP REMATCH invited") or app.stuck(), 60) and
             not app.stuck(), app.stuck())
        e.ok("the other build accepted the rematch as any invitation",
             e.wait_for(lambda: guest2.find("ACCEPTED"), 90))
        e.wait_for(lambda: app.find("MATCH2 ") or app.stuck() or app.exited() is not None, 500)
        e.wait_for(lambda: guest2.done(), 60)
        both_sides("the rematch", app.match("MATCH2"), guest2.done())
        e.ok("Fleet 2.0 reached every step as host", app.stuck() == [] and
             e.wait_for(lambda: app.exited() is not None, 30) and app.exited() == 0,
             (app.stuck(), app.exited()))
        guest2.stop()
        app.stop()

        # ---- 2. the other build hosts; Fleet 2.0 is the guest ----------------
        app = App(a, "guest", "app-guest")
        running = [app]
        e.ok("Fleet 2.0 is in its lobby on the network",
             e.wait_for(lambda: app.find("STEP the lobby is on the local network") or app.stuck(),
                        60) and not app.stuck(), app.stuck())
        host = e.Player(b, "host", os.path.join(ROOT, "other-host.v1"), 31, peer="ALPHA")
        running = [host, app]
        e.ok("the other build invited Fleet 2.0", e.wait_for(lambda: host.find("INVITED"), 60))
        e.ok("Fleet 2.0 showed the invitation and did not answer it by itself",
             e.wait_for(lambda: app.find("STEP and waits for the player") or app.stuck(), 60) and
             not app.stuck(), app.stuck())
        e.ok("ACCEPT pressed: deployed and committed with no further press, a battle",
             e.wait_for(lambda: app.find("STEP the board is on screen") or app.stuck(), 120) and
             not app.stuck(), app.stuck())
        e.wait_for(lambda: app.find("MATCH1 ") or app.stuck() or app.exited() is not None, 500)
        e.wait_for(lambda: host.done(), 60)
        both_sides("the match hosted by the other build", app.match("MATCH1"), host.done())
        e.ok("Fleet 2.0 reached every step as guest", app.stuck() == [] and
             e.wait_for(lambda: app.exited() is not None, 30) and app.exited() == 0,
             (app.stuck(), app.exited()))
    finally:
        for p in running:
            p.stop()
        a.stop()
        b.stop()
    print("fleet_compat_e2e: %d failure(s)" % e.fails, flush=True)
    return 1 if e.fails else 0


if __name__ == "__main__":
    sys.exit(main())
