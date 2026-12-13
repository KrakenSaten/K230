#!/bin/bash
# RIFT on the UMSHNO engine, end to end on the host: the real umshnod over a
# stand-in radiod, a scripted sysd that says UMSHNO is the chosen engine, and
# rift_app_test's `umsh` session driving the real RIFT under a pointer
# device - SYSTEM's MESH PROTOCOL and UMSHNO RADIO, MeshCore's controls
# hidden, a switch asked and stayed from, in portrait and landscape.
#
#   UMSHNOD=<host umshnod> RIFT_APP_TEST=<rift_app_test> tests/rift_umsh_ui_test.sh
#
# $RIFT_SHOTS_DIR keeps the screenshots. Skipped, saying so, without either
# binary. No hardware, nothing transmitted anywhere.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u

UMSHNOD=${UMSHNOD:-services/umshnod/target/debug/umshnod}
BIN=${RIFT_APP_TEST:-build-host/rift_app_test}
for b in "$UMSHNOD" "$BIN"; do
    if [ ! -x "$b" ]; then
        echo "SKIP $b is not built"
        exit 0
    fi
done
TMP=$(mktemp -d)
RUN=$TMP/run
mkdir -p "$RUN" "$TMP/state"
cleanup() {
    [ -n "${UP:-}" ] && kill "$UP" 2>/dev/null
    [ -n "${BENCH:-}" ] && kill "$BENCH" 2>/dev/null
    wait 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT

cat > "$TMP/bench.py" <<'PYEOF'
"""A stand-in radiod and a scripted sysd that says UMSHNO is chosen."""
import json
import os
import socket
import struct
import sys
import threading
import time

sys.path.insert(0, sys.argv[2])
from umsh_mock_radiod import Air, MockRadiod  # noqa: E402

run = sys.argv[1]
air = Air()
radio = MockRadiod(os.path.join(run, "radiod.sock"), air)
air.radios = [radio]
radio.start()

methods = open(os.path.join(run, "sysd-methods"), "a", buffering=1)
status = {"engine": "umshno", "service": "umshnod", "state": "idle",
          "available": {"meshcore": True, "umshno": True},
          "meshcore_installed": True, "meshcore_enabled": True}


def serve(conn):
    buf = b""
    while True:
        try:
            got = conn.recv(65536)
        except OSError:
            return
        if not got:
            return
        buf += got
        while len(buf) >= 4:
            n = struct.unpack(">I", buf[:4])[0]
            if len(buf) < 4 + n:
                break
            msg = json.loads(buf[4:4 + n])
            buf = buf[4 + n:]
            methods.write(msg.get("method", "") + "\n")
            if msg.get("method") == "mesh_engine.status":
                reply = {"id": msg.get("id"), "result": status}
            else:
                reply = {"id": msg.get("id"),
                         "error": {"code": 3, "message": "the bench switches nothing"}}
            raw = json.dumps(reply).encode()
            conn.sendall(struct.pack(">I", len(raw)) + raw)


path = os.path.join(run, "sysd.sock")
srv = socket.socket(socket.AF_UNIX)
srv.bind(path)
srv.listen(4)
while True:
    c, _ = srv.accept()
    threading.Thread(target=serve, args=(c,), daemon=True).start()
PYEOF

python3 "$TMP/bench.py" "$RUN" "$(cd "$(dirname "$0")" && pwd)" > "$TMP/bench.log" 2>&1 &
BENCH=$!
for _ in $(seq 1 100); do [ -S "$RUN/sysd.sock" ] && [ -S "$RUN/radiod.sock" ] && break; sleep 0.05; done
POCKETOS_RUNTIME_DIR=$RUN POCKETOS_STATE_DIR=$TMP/state "$UMSHNOD" --name "K230-UM" > "$TMP/umshnod.log" 2>&1 &
UP=$!
for _ in $(seq 1 100); do [ -S "$RUN/umshnod.sock" ] && break; sleep 0.05; done
RIFT_APP_TEST_ONLY=umsh RIFT_UMSH_RUN=$RUN "$BIN"
rc=$?
if grep -q "mesh_engine.switch" "$RUN/sysd-methods" 2>/dev/null; then
    echo "FAIL RIFT asked sysd to switch although the reader stayed"
    rc=1
else
    echo "ok   RIFT asked sysd for nothing but the status"
fi
exit $rc
