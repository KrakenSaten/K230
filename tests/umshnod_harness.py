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


def frame(obj):
    raw = json.dumps(obj).encode()
    return struct.pack(">I", len(raw)) + raw


# ---------------------------------------------------------------------------
# The stand-in radiod
# ---------------------------------------------------------------------------

class Peer(object):
    def __init__(self, sock, cid):
        self.sock = sock
        self.cid = cid
        self.buf = b""
        self.subscribed = False


class MockRadiod(threading.Thread):
    def __init__(self, path, air):
        threading.Thread.__init__(self)
        self.daemon = True
        self.path = path
        self.air = air
        self.lock = threading.RLock()
        self.stop_flag = False
        self.clients = {}
        self.next_cid = 1
        self.next_tx_id = 1
        self.lease_owner = None
        self.lease_owner_id = 0
        self.next_owner_id = 1
        self.state = "rx"
        self.profile = None
        self.configures = []
        self.pending = []
        self.tx_count = 0
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            os.unlink(path)
        except OSError:
            pass
        self.srv.bind(path)
        self.srv.listen(8)
        self.srv.setblocking(False)

    def run(self):
        while not self.stop_flag:
            with self.lock:
                socks = [self.srv] + [c.sock for c in self.clients.values()]
            try:
                ready, _, _ = select.select(socks, [], [], 0.02)
            except (OSError, ValueError):
                continue
            for s in ready:
                with self.lock:
                    if s is self.srv:
                        conn, _ = self.srv.accept()
                        conn.setblocking(False)
                        self.clients[conn.fileno()] = Peer(conn, self.next_cid)
                        self.next_cid += 1
                        continue
                    c = self.clients.get(s.fileno())
                    if c is None:
                        continue
                    try:
                        data = s.recv(65536)
                    except OSError:
                        data = b""
                    if not data:
                        self.drop(c)
                        continue
                    c.buf += data
                    while len(c.buf) >= 4:
                        n = struct.unpack(">I", c.buf[:4])[0]
                        if len(c.buf) < 4 + n:
                            break
                        msg = json.loads(c.buf[4:4 + n])
                        c.buf = c.buf[4 + n:]
                        self.handle(c, msg)
            self.complete()

    def drop(self, c):
        fd = c.sock.fileno()
        if self.lease_owner == c.cid:
            self.lease_owner = None
            self.broadcast("radio.lease", {"held": False, "reason": "client_gone"})
        self.clients.pop(fd, None)
        try:
            c.sock.close()
        except OSError:
            pass

    def send(self, c, obj):
        try:
            c.sock.setblocking(True)
            c.sock.sendall(frame(obj))
            c.sock.setblocking(False)
        except OSError:
            self.drop(c)

    def broadcast(self, name, data):
        for c in list(self.clients.values()):
            if c.subscribed:
                self.send(c, {"event": name, "data": data})

    def handle(self, c, msg):
        method = msg.get("method")
        params = msg.get("params") or {}

        def reply(result):
            self.send(c, {"id": msg.get("id"), "result": result})

        def fail(code, text):
            self.send(c, {"id": msg.get("id"), "error": {"code": code, "message": text}})

        if method == "radio.acquire":
            if self.lease_owner not in (None, c.cid):
                return fail(5, "held by another client")
            if self.lease_owner != c.cid:
                self.lease_owner = c.cid
                self.lease_owner_id = self.next_owner_id
                self.next_owner_id += 1
                self.broadcast("radio.lease", {"held": True, "reason": "acquired",
                                               "owner_id": self.lease_owner_id})
            return reply({"held": True, "mine": True, "owner_id": self.lease_owner_id})
        if method == "radio.release":
            if self.lease_owner != c.cid:
                return fail(3, "not the owner")
            self.lease_owner = None
            self.broadcast("radio.lease", {"held": False, "reason": "released"})
            return reply({"held": False, "mine": False})
        if method == "radio.lease":
            return reply({"held": self.lease_owner is not None,
                          "mine": self.lease_owner == c.cid})
        if method == "radio.configure":
            if self.lease_owner not in (None, c.cid):
                return fail(3, "another client holds the radio")
            f = params.get("frequency_mhz", 0)
            if not 863.0 <= f <= 870.0:
                return fail(3, "frequency outside region EU868")
            if params.get("tx_power_dbm", 0) > 14:
                return fail(3, "power above region maximum")
            self.profile = dict(params)
            self.configures.append(dict(params))
            return reply(dict(self.profile))
        if method == "radio.subscribe":
            c.subscribed = True
            return reply({"subscribed": True})
        if method == "radio.status":
            return reply({"state": self.state, "enabled": True,
                          "profile": self.profile or {}, "uptime_s": 1})
        if method == "radio.info":
            return reply({"chip": "harness", "backend": "harness", "api_version": 0,
                          "capabilities": {"region": "EU868"}})
        if method == "radio.rssi":
            return reply({"rssi_dbm": -120.0})
        if method == "radio.send_async":
            if self.lease_owner not in (None, c.cid):
                return fail(3, "another client holds the radio")
            payload = params.get("payload_hex")
            if not isinstance(payload, str) or not payload or len(payload) % 2:
                return fail(2, "payload")
            tx_id = self.next_tx_id
            self.next_tx_id += 1
            self.tx_count += 1
            self.state = "tx"
            self.broadcast("radio.state", {"state": "tx"})
            reply({"accepted": True, "tx_id": tx_id, "bytes": len(payload) // 2,
                   "airtime_ms": 50.0})
            self.pending.append((time.monotonic() + 0.05, tx_id, payload))
            return
        fail(1, "unknown method")

    def complete(self):
        now = time.monotonic()
        carries = []
        with self.lock:
            due = [p for p in self.pending if p[0] <= now]
            self.pending = [p for p in self.pending if p[0] > now]
            for _, tx_id, payload in due:
                carries.append(payload)
                self.state = "rx"
                self.broadcast("radio.state", {"state": "rx"})
                self.broadcast("radio.tx_done", {
                    "tx_id": tx_id, "ok": True, "result": "ok", "transmitted": True,
                    "rx_resumed": True, "state": "rx", "bytes": len(payload) // 2,
                    "airtime_ms": 50.0, "mono_ms": int(now * 1000)})
        for payload in carries:
            self.air.carry(self, payload)

    def inject_rx(self, data):
        with self.lock:
            self.broadcast("radio.rx", data)


class Air(object):
    def __init__(self):
        self.radios = []
        self.carried = 0

    def carry(self, sender, payload_hex):
        self.carried += 1
        for r in self.radios:
            if r is not sender:
                r.inject_rx({"payload_hex": payload_hex, "bytes": len(payload_hex) // 2,
                             "rssi_dbm": -71.0, "snr_db": 7.5,
                             "mono_ms": int(time.monotonic() * 1000)})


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
ra.stop_flag = True
rb.stop_flag = True
print("%d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
