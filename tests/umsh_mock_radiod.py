"""A stand-in radiod and a mock air, for umshnod's tests.

radio.* over pocketipc framing (docs/api/radio.md), only what umshnod asks:
the lease, the profile (refused outside EU868, as radiod's region guard
refuses it), subscribe, status, info, rssi and send_async, whose frame comes
back to every other stand-in on the same Air as a radio.rx event. Nothing
here transmits anything anywhere.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import json
import os
import select
import socket
import struct
import threading
import time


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


