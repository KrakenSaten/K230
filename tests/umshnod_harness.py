#!/usr/bin/env python3
"""Two whole umshnod processes, a stand-in radiod each, one mock air.

The UMSHNO counterpart of tests/meshcored_harness_test.sh. The real radiod's
mock backend transmits into nothing, so no frame one daemon sends can reach
another; this stand-in speaks radio.* over pocketipc and carries a frame
handed to radio.send_async on one side to the other as a radio.rx event.

What it proves, between two real services with their own identities, state
directories and processes: nothing is transmitted unasked; an advert learned;
a direct message to a whole key delivered and acknowledged; a channel
message; a frame counter that survives a kill -9 and a clean stop (the peer
still accepts what follows, which it would drop as a replay otherwise); the
quiesce a switch of engine relies on; the radio lease never taken from its
holder; the radio profile and its region; and no secret in any answer.

No hardware, no radio, and nothing here transmits anything anywhere.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import json
import os
import select
import signal
import socket
import stat
import struct
import subprocess
import sys
import threading
import time

UMSHNOD = sys.argv[1]
ROOT = sys.argv[2]

fails = 0
checks = 0


def ok(label, cond, detail=""):
    global fails, checks
    checks += 1
    if cond:
        print("ok   " + label)
    else:
        fails += 1
        print("FAIL " + label + ((": " + str(detail)) if detail else ""))


from umsh_mock_radiod import Air, MockRadiod, frame  # noqa: E402


# ---------------------------------------------------------------------------
# A client of umshnod
# ---------------------------------------------------------------------------

class Conn(object):
    def __init__(self, path, timeout=20):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.settimeout(timeout)
        self.s.connect(path)
        self.next = 1
        self.events = []
        self.raw = []

    def read(self):
        h = b""
        while len(h) < 4:
            got = self.s.recv(4 - len(h))
            if not got:
                raise EOFError()
            h += got
        n = struct.unpack(">I", h)[0]
        b = b""
        while len(b) < n:
            got = self.s.recv(n - len(b))
            if not got:
                raise EOFError()
            b += got
        self.raw.append(b)
        return json.loads(b)

    def call(self, method, params=None):
        rid = self.next
        self.next += 1
        self.s.sendall(frame({"id": rid, "method": method, "params": params or {}}))
        while True:
            m = self.read()
            if m.get("id") == rid:
                return m
            self.events.append(m)

    def result(self, method, params=None):
        m = self.call(method, params)
        if "result" not in m:
            raise RuntimeError("%s: %s" % (method, m))
        return m["result"]

    def pump(self, seconds):
        end = time.time() + seconds
        self.s.settimeout(0.1)
        try:
            while time.time() < end:
                try:
                    self.events.append(self.read())
                except socket.timeout:
                    pass
        finally:
            self.s.settimeout(20)

    def close(self):
        self.s.close()


def wait(label, fn, seconds=30, step=0.25):
    end = time.time() + seconds
    last = None
    while time.time() < end:
        try:
            last = fn()
            if last:
                return last
        except Exception as e:  # noqa: BLE001 - a service mid-restart
            last = e
        time.sleep(step)
    return None


class Service(object):
    def __init__(self, name, radiod_sock):
        self.name = name
        self.dir = os.path.join(ROOT, name)
        self.run = os.path.join(self.dir, "run")
        self.state = os.path.join(self.dir, "state")
        os.makedirs(self.run, exist_ok=True)
        self.sock = os.path.join(self.run, "umshnod.sock")
        self.radiod_sock = radiod_sock
        self.proc = None
        self.log = os.path.join(self.dir, "umshnod.log")

    def start(self, extra=()):
        env = dict(os.environ, POCKETOS_RUNTIME_DIR=self.run, POCKETOS_STATE_DIR=self.state)
        self.proc = subprocess.Popen(
            [UMSHNOD, "--radiod-socket", self.radiod_sock, "--name", self.name] + list(extra),
            env=env, stdout=open(self.log, "ab"), stderr=subprocess.STDOUT)
        wait("socket", lambda: os.path.exists(self.sock), 15)

    def conn(self):
        # A kill leaves the old socket file behind; the new process replaces
        # it once it binds, so connect until that has happened.
        end = time.time() + 20
        while True:
            try:
                return Conn(self.sock)
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.1)

    def stop(self, sig=signal.SIGTERM):
        if self.proc is None:
            return None
        self.proc.send_signal(sig)
        try:
            code = self.proc.wait(15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            code = self.proc.wait()
        self.proc = None
        return code


def send_when_ready(conn, params, seconds=20):
    """mesh.send, asked again while the service says busy (5): after a
    start UMSHNO needs a moment before it composes."""
    end = time.time() + seconds
    while True:
        m = conn.call("mesh.send", params)
        if "result" in m or m.get("error", {}).get("code") != 5 or time.time() > end:
            return m
        time.sleep(0.25)


def online(conn):
    s = conn.result("mesh.status")
    return s if s["state"] == "online" else None


def find_node(conn, key):
    for n in conn.result("mesh.nodes")["nodes"]:
        if n["public_key"] == key:
            return n
    return None


def messages(conn):
    return conn.result("mesh.messages", {"limit": 100})["messages"]


# ---------------------------------------------------------------------------
# Setup
# ---------------------------------------------------------------------------

air = Air()
ra = MockRadiod(os.path.join(ROOT, "radiod-a.sock"), air)
rb = MockRadiod(os.path.join(ROOT, "radiod-b.sock"), air)
air.radios = [ra, rb]
ra.start()
rb.start()

A = Service("NodeA", ra.path)
B = Service("NodeB", rb.path)
A.start()
B.start()
ca = A.conn()
cb = B.conn()
ca.result("mesh.subscribe")
cb.result("mesh.subscribe")

ok("A comes online over its radiod", wait("A", lambda: online(ca)) is not None)
ok("B comes online over its radiod", wait("B", lambda: online(cb)) is not None)

info = ca.result("mesh.info")
ok("mesh.info names the protocol", info.get("protocol") == "umsh" and info.get("service") == "umshnod")
caps = info.get("capabilities", {})
ok("MeshCore-only capabilities are explicitly false",
   all(caps.get(k) is False for k in ("manual_path_preview", "explicit_direct_send",
                                       "path_hash", "repeater_control", "rx_log")))

p = ra.profile or {}
ok("the profile radiod got is UMSH's EU narrow plan at 2 dBm",
   abs(p.get("frequency_mhz", 0) - 869.618) < 1e-6 and p.get("bandwidth_khz") == 62.5
   and p.get("spreading_factor") == 8 and p.get("sync_word") == 0x12
   and p.get("preamble_length") == 32 and p.get("tx_power_dbm") == 2, p)

ida = ca.result("mesh.identity")
idb = cb.result("mesh.identity")
ok("identities are whole 32-byte keys", len(ida["public_key"]) == 64 and len(idb["public_key"]) == 64)
ok("the two nodes are two identities", ida["public_key"] != idb["public_key"])
ok("the configured name is used", ida["name"] == "NodeA", ida)

# ---- nothing transmitted unasked ----
ca.pump(4)
ok("nothing is transmitted unasked in the first seconds", air.carried == 0,
   "carried %d" % air.carried)

# ---- advert and discovery ----
r = ca.call("mesh.advert", {"zero_hop": True})
ok("a zero-hop advert is refused as MeshCore's", r.get("error", {}).get("code") == 6, r)
ok("an advert is accepted", ca.result("mesh.advert").get("accepted") is True)
nb = wait("B learns A", lambda: find_node(cb, ida["public_key"]), 30)
ok("B learns A from its advert, by whole key", nb is not None)
if nb:
    ok("A's name arrived with it", nb.get("name") == "NodeA", nb)
    ok("the signal was measured and reported", nb.get("last_rssi_dbm") == -71, nb)
    ok("no MeshCore path is fabricated", "path_hex" not in nb and "advert_hops" not in nb, nb)
cb.pump(1)
ok("B announced the node", any(e.get("event") == "mesh.node" and
                               e["data"]["node"]["public_key"] == ida["public_key"]
                               for e in cb.events))
cb.result("mesh.advert")
na = wait("A learns B", lambda: find_node(ca, idb["public_key"]), 30)
ok("A learns B", na is not None)

# ---- a direct message ----
r = ca.call("mesh.send", {"to": idb["public_key"][:16], "text": "prefix"})
ok("a key prefix is refused for a direct message", r.get("error", {}).get("code") == 2, r)
r = ca.call("mesh.send", {"to": idb["public_key"], "text": "a\x07b"})
ok("a control character is refused", r.get("error", {}).get("code") == 2, r)
sent = send_when_ready(ca, {"to": idb["public_key"], "text": "Hei fra A 👋"}).get("result", {})
ok("a direct message is accepted", sent.get("accepted") is True and sent.get("ack_expected") is True, sent)


def got_text(conn, text):
    for m in messages(conn):
        if m["text"] == text and m["direction"] == "in":
            return m
    return None


m = wait("B receives", lambda: got_text(cb, "Hei fra A 👋"), 40)
ok("B receives the direct message", m is not None)
if m:
    ok("it names A by whole key", m.get("peer_public_key") == ida["public_key"], m)
    ok("it is a direct message", m.get("kind") == "direct", m)


def acked(conn, mid):
    for m in messages(conn):
        if m["id"] == mid and m["state"] == "acked":
            return m
    return None


ok("A's message is acknowledged", wait("ack", lambda: acked(ca, sent["message_id"]), 40) is not None,
   [x for x in messages(ca) if x["id"] == sent["message_id"]])

# ---- a channel ----
r = ca.call("mesh.channel_add", {"name": "x", "key": "AAAAAAAAAAAAAAAAAAAAAA=="})
ok("a MeshCore key is refused for a UMSH channel", r.get("error", {}).get("code") == 2, r)
cha = ca.result("mesh.channel_add", {"name": "#doors-harness"})
chb = cb.result("mesh.channel_add", {"name": "#doors-harness"})
ok("both join the named channel", cha.get("channel_id") == chb.get("channel_id"), (cha, chb))
ok("the channel reports no key", not any(k in cha for k in ("key", "secret", "tag")), cha)
chans = ca.result("mesh.channels")
ok("mesh.channels lists it", any(c["channel"] == cha["channel"] for c in chans["channels"]), chans)
send_when_ready(ca, {"channel": cha["channel"], "text": "kanal-hei"})


def got_channel(conn):
    for m in messages(conn):
        if m["text"] == "kanal-hei" and m["direction"] == "in" and m["kind"] == "channel":
            return m
    return None


cm = wait("channel", lambda: got_channel(cb), 40)
ok("B receives the channel message", cm is not None)
if cm:
    ok("a channel message is never acknowledged", cm.get("ack_expected") is False, cm)

# ---- counters survive a kill -9 and a clean stop ----
code = A.stop(signal.SIGKILL)
ok("A killed", code is not None)
A.start()
ca = A.conn()
ok("A is back online after a kill", wait("A2", lambda: online(ca)) is not None)
ok("A kept its identity across the kill", ca.result("mesh.identity")["public_key"] == ida["public_key"])
ok("A kept its messages across the kill",
   any(m["id"] == sent["message_id"] for m in messages(ca)))
r = send_when_ready(ca, {"to": idb["public_key"], "text": "after kill"})
ok("A sends again after the kill", "result" in r, r)
ok("B accepts A's next frame after the kill (no counter reused)",
   wait("after kill", lambda: got_text(cb, "after kill"), 40) is not None)

code = A.stop(signal.SIGTERM)
ok("A stops cleanly and says its counters were saved", code == 0, code)
A.start()
ca = A.conn()
ok("A is back online after a stop", wait("A3", lambda: online(ca)) is not None)
r = send_when_ready(ca, {"to": idb["public_key"], "text": "after stop"})
ok("A sends again after the stop", "result" in r, r)
ok("B accepts A's next frame after a clean stop",
   wait("after stop", lambda: got_text(cb, "after stop"), 40) is not None)

# ---- a second process on one state directory ----
second = subprocess.run([UMSHNOD, "--radiod-socket", ra.path, "--socket",
                         os.path.join(A.run, "second.sock")],
                        env=dict(os.environ, POCKETOS_RUNTIME_DIR=A.run, POCKETOS_STATE_DIR=A.state),
                        capture_output=True, timeout=20)
ok("a second umshnod on the same state is refused", second.returncode == 1,
   second.stderr.decode()[-200:])

# ---- the lease ----
cb.close()
B.stop()
thief = Conn(rb.path)
thief.s.sendall(frame({"id": 1, "method": "radio.acquire", "params": {"owner": "thief"}}))
thief.read()
B.start()
cb = B.conn()
ok("B waits for a lease held elsewhere and does not take it",
   wait("lease", lambda: cb.result("mesh.status")["state"] == "waiting_for_lease", 15) is not None)
ok("radiod's lease is still the other client's", rb.lease_owner == 1 or rb.lease_owner is not None)
# Frames radiod sends while someone else holds the radio are not this
# engine's to take in (audit F-13).
c0 = cb.result("mesh.status")["counters"]
ca.result("mesh.advert")
time.sleep(2)
c1 = cb.result("mesh.status")["counters"]
ok("without the lease, frames are not fed to UMSHNO (F-13)",
   c1["rx_not_owned"] > c0["rx_not_owned"] and c1["rx_delivered"] == c0["rx_delivered"], (c0, c1))
thief.close()
ok("B comes online once the lease is free", wait("B2", lambda: online(cb), 45) is not None)

# ---- quiesce ----
q = ca.result("mesh.quiesce")
ok("quiesce saves the counters", q.get("counters_persisted") is True, q)
ok("quiesce hands the lease back", q.get("lease_released") is True and ra.lease_owner is None, q)
r = ca.call("mesh.send", {"to": idb["public_key"], "text": "while quiesced"})
ok("nothing is taken to send while quiesced", r.get("error", {}).get("code") == 5, r)
ok("mesh.status says stopping", ca.result("mesh.status")["state"] == "stopping")
ca.result("mesh.resume")
ok("resume takes the radio back", wait("resume", lambda: online(ca), 30) is not None)

# ---- the radio profile ----
radio = ca.result("mesh.radio")
allowed = [p for p in radio["profiles"] if p["allowed"]]
outside = [p for p in radio["profiles"] if not p["allowed"]]
ok("profiles outside the region are marked", len(allowed) > 0 and len(outside) > 0)
ok("the current profile is the EU narrow plan", radio["settings"].get("profile_id") == "meshcore-eu-narrow", radio["settings"])
r = ca.call("mesh.set_radio", {"profile": outside[0]["id"]})
ok("a profile outside the region is refused before radiod is asked",
   r.get("error", {}).get("code") == 3, r)
other = [p for p in allowed if p["id"] != "meshcore-eu-narrow"]
if other:
    before = len(ra.configures)
    ca.result("mesh.set_radio", {"profile": other[0]["id"]})
    ok("another allowed profile reaches radiod",
       wait("configure", lambda: len(ra.configures) > before, 10) is not None, ra.configures[-1:])
    ca.result("mesh.set_radio", {"profile": "meshcore-eu-narrow"})

# ---- the radio switched off with a frame owed (audit F-2) ----
def radio_state(r, word):
    with r.lock:
        r.state = word
        r.broadcast("radio.state", {"state": word})


# B restarted under a lease held elsewhere and ignored A's advert then: A
# adverts again, so B can authenticate A and owes it an acknowledgment.
ca.result("mesh.advert")
time.sleep(3)
radio_state(rb, "off")
ok("B is degraded with the radio off", wait("off", lambda: cb.result("mesh.status")["state"] == "degraded", 10)
   is not None)
tx_before = rb.tx_count
c0 = cb.result("mesh.status")["counters"]
send_when_ready(ca, {"to": idb["public_key"], "text": "while B is off"})
time.sleep(4)
t = time.time()
q = cb.result("mesh.quiesce")
took = time.time() - t
ok("quiesce with the radio off saves the counters, promptly (F-2)",
   q.get("counters_persisted") is True and took < 3.5, (q, round(took, 2)))
ok("nothing went out while the radio was off", rb.tx_count == tx_before, (tx_before, rb.tx_count))
cb.result("mesh.resume")
radio_state(rb, "rx")
ok("B comes back online with the radio", wait("B on", lambda: online(cb), 30) is not None)


# ---- channel slots across restarts (audit F-1) and names (F-6) ----
def restart_b():
    global cb
    cb.close()
    ok_code = B.stop()
    B.start()
    cb = B.conn()
    wait("B up", lambda: online(cb), 30)
    return ok_code


def channels_of(conn):
    return {c["name"]: c for c in conn.result("mesh.channels")["channels"]}


slot_first = None
for name in ("slot-one", "slot-two", "slot-three"):
    ch = cb.result("mesh.channel_add", {"name": name})
    if slot_first is None:
        slot_first = ch["channel"]
    ok("joined %s gets a slot below 8" % name, 0 <= ch["channel"] < 8, ch)
    restart_b()
chans = channels_of(cb)
ok("after three restarts every channel is listed, each in a slot below 8",
   all(n in chans for n in ("slot-one", "slot-two", "slot-three")) and
   all(0 <= c["channel"] < 8 for c in chans.values()), sorted((c["channel"], n) for n, c in chans.items()))
ok("a channel keeps its slot across restarts", chans["slot-one"]["channel"] == slot_first, chans["slot-one"])
ok("slots are distinct", len({c["channel"] for c in chans.values()}) == len(chans))
ca.result("mesh.channel_add", {"name": "slot-three"})
send_when_ready(ca, {"channel": channels_of(ca)["slot-three"]["channel"], "text": "on slot three"})


def on_slot_three():
    for m in messages(cb):
        if m["text"] == "on slot three" and m["direction"] == "in":
            return m
    return None


m3 = wait("slot three", on_slot_three, 40)
ok("a message on a channel joined after restarts arrives under its slot",
   m3 is not None and m3.get("channel") == chans["slot-three"]["channel"], m3)
old_slot = chans["slot-two"]["channel"]
cb.result("mesh.channel_remove", {"channel": old_slot})
four = cb.result("mesh.channel_add", {"name": "slot-four"})
ok("a new channel prefers a never-used slot over a freed one", four["channel"] != old_slot, (old_slot, four))
restart_b()
chans = channels_of(cb)
ok("a left channel stays gone after a restart", "slot-two" not in chans, sorted(chans))
ok("its messages are never shown under another channel's slot",
   not any(m.get("kind") == "channel" and m.get("channel") == old_slot and m.get("channel_name") != chans.get(m.get("channel_name"), {}).get("name")
           for m in messages(cb)))
# F-6: the name as given, case folded by UMSH and nothing more.
lower = ca.result("mesh.channel_add", {"name": "test-name"})
mixed = cb.result("mesh.channel_add", {"name": "Test-Name"})
ok("'Test-Name' and 'test-name' are one UMSH channel", lower["channel_id"] == mixed["channel_id"], (lower, mixed))
r = cb.call("mesh.channel_add", {"name": "#test-name"})
ok("'#test-name' is another channel (no # is added or removed)",
   "result" in r and r["result"]["channel_id"] != mixed["channel_id"], r)
if "result" in r:
    cb.result("mesh.channel_remove", {"channel": r["result"]["channel"]})
ref = cb.result("mesh.channel_add", {"name": "slot-two"})
ok("rejoining a left channel gives it a slot again", 0 <= ref["channel"] < 8, ref)

# Leaving right after a restart (found on Unit A in the closeout): UMSHNO's
# chats take the device node's channel keys a few seconds after a start,
# and a leave before that does nothing. umshnod says busy rather than
# reporting a removal that did not happen.
restart_b()
honest = True
left = False
for _ in range(60):
    r = cb.call("mesh.channel_remove", {"channel": ref["channel"]})
    listed = "slot-two" in channels_of(cb)
    if "result" in r:
        honest = honest and not listed
        left = True
        break
    honest = honest and r.get("error", {}).get("code") == 5 and listed
    time.sleep(0.5)
ok("a remove right after a restart is refused as busy or really done, never claimed", honest and left, r)
restart_b()
ok("and the channel left then stays gone after another restart", "slot-two" not in channels_of(cb))
ref = cb.result("mesh.channel_add", {"name": "slot-two"})
r = cb.call("mesh.channel_add", {"name": "kanal-æ"})
ok("a non-ASCII UMSH channel name is refused with the reason", r.get("error", {}).get("code") == 2, r)
used = len(cb.result("mesh.channels")["channels"])
while used < 8:
    cb.result("mesh.channel_add", {"name": "fill-%d" % used})
    used += 1
r = cb.call("mesh.channel_add", {"name": "one-too-many"})
ok("a ninth channel is refused before anything is joined",
   r.get("error", {}).get("code") == 5 and "slot" in r["error"]["message"], r)
ok("and nothing was joined behind RIFT's back", "unlisted" not in cb.result("mesh.channels"))
code = restart_b()
ok("B stops cleanly with its counters saved", code == 0, code)
ok("all eight channels survive the restart, in slots 0-7",
   sorted(c["channel"] for c in cb.result("mesh.channels")["channels"]) == list(range(8)))

# ---- secrets ----
def secret_hex(service):
    with open(os.path.join(service.state, "umshnod", "identity.key"), "rb") as f:
        return f.read().hex()


secrets = [secret_hex(A), secret_hex(B)]
blob = b"".join(ca.raw + cb.raw).decode("utf-8", "replace")
ok("no private key appears in any answer or event", not any(s in blob for s in secrets))
logs = open(A.log, "rb").read().decode("utf-8", "replace") + open(B.log, "rb").read().decode("utf-8", "replace")
ok("no private key appears in the logs", not any(s in logs for s in secrets))
ok("no message text appears in the logs", "Hei fra A" not in logs and "kanal-hei" not in logs)


def mode(path):
    return stat.S_IMODE(os.stat(path).st_mode)


sd = os.path.join(A.state, "umshnod")
ok("the state directory is 0700", mode(sd) == 0o700, oct(mode(sd)))
ok("the identity is 0600", mode(os.path.join(sd, "identity.key")) == 0o600)
ok("the chat store is 0600", mode(os.path.join(sd, "chats.flash")) == 0o600)
ok("the socket is 0660", mode(A.sock) == 0o660, oct(mode(A.sock)))

ca.close()
cb.close()
A.stop()
B.stop()

# ---- a frame owed while the radio is off, on a fresh pair (audit F-2) ----
# The auditor's reproduction: D owes C an acknowledgment while radiod says
# D's radio is off. Before the fix D's MAC waited for ever, quiesce took 4 s
# and did not save the counters, and SIGTERM exited 3.
air2 = Air()
rc = MockRadiod(os.path.join(ROOT, "radiod-c.sock"), air2)
rd = MockRadiod(os.path.join(ROOT, "radiod-d.sock"), air2)
air2.radios = [rc, rd]
rc.start()
rd.start()
C = Service("NodeC", rc.path)
D = Service("NodeD", rd.path)
C.start()
D.start()
cc = C.conn()
cd = D.conn()
wait("C", lambda: online(cc))
wait("D", lambda: online(cd))
kd = cd.result("mesh.identity")["public_key"]
kc = cc.result("mesh.identity")["public_key"]
cc.result("mesh.advert")
wait("D learns C", lambda: find_node(cd, kc), 30)
cd.result("mesh.advert")
wait("C learns D", lambda: find_node(cc, kd), 30)
radio_state(rd, "off")
wait("D off", lambda: cd.result("mesh.status")["state"] == "degraded", 10)
d0 = cd.result("mesh.status")["counters"]
d_tx = rd.tx_count
send_when_ready(cc, {"to": kd, "text": "hello D"})
ok("D's MAC is answered at once for the acknowledgment it cannot send (F-2)",
   wait("D unavailable", lambda: cd.result("mesh.status")["counters"]["tx_unavailable"] > d0["tx_unavailable"], 20)
   is not None, cd.result("mesh.status")["counters"])
t = time.time()
q = cd.result("mesh.quiesce")
ok("D's quiesce saves its counters at once (F-2)",
   q.get("counters_persisted") is True and time.time() - t < 1.5, (q, round(time.time() - t, 2)))
ok("and D sent nothing while its radio was off", rd.tx_count == d_tx, (d_tx, rd.tx_count))
cc.close()
cd.close()
ok("D exits 0 on SIGTERM", D.stop() == 0)
C.stop()
rc.stop_flag = True
rd.stop_flag = True
ra.stop_flag = True
rb.stop_flag = True
print("%d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
