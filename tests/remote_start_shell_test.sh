#!/bin/bash
# Remote start in the real shell (ADR-019 amendment 4, ADR-016 amendment 15,
# ADR-006 amendment 2): rift.open, capture.open, capture.start, vision.open
# and vision.close, asked over the socket as gatewayd asks them, on the
# simulator's synthetic traffic and fake camera.
#
# What is held: each opens its app through the lock; capture.start begins a
# capture of headers with its limit, and says a phone did; a second start
# replaces one a phone began and that has stopped, and nothing else; an app
# that is busy with a person's capture is not left for another; a Vision that
# a phone opened closes at its word, one opened here does not, and a STOP
# tapped here is not undone by opening Vision from a phone.
#
# Requires: SHELL_BIN (the CMake-built simulator), make's
# tools/capture/pos-capture and tools/vision/pos-vision, python3. Run from the
# repository root.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
cd "$(dirname "$0")/.." || exit 1
CAP=$(pwd)/tools/capture/pos-capture
VIS=${VISION_HELPER:-$(pwd)/tools/vision/pos-vision}
for h in "$CAP" "$VIS"; do [ -x "$h" ] || { echo "FAIL build $h first"; exit 1; }; done
CALL="python3 tests/pocketipc_call.py"
export POCKETOS_RUNTIME_DIR POCKETOS_LOG_DIR POCKETOS_CONFIG_DIR POCKETOS_STATE_DIR SDL_VIDEODRIVER=dummy
export POCKETOS_CAPTURES_DIR=/tmp/pocketos-captures-none
POCKETOS_RUNTIME_DIR=$(mktemp -d)
POCKETOS_LOG_DIR=$(mktemp -d)
POCKETOS_CONFIG_DIR=$(mktemp -d)
POCKETOS_STATE_DIR=$(mktemp -d)
OUT=$(mktemp -d)
SOCK="$POCKETOS_RUNTIME_DIR/shell.sock"
failed=0
SP=
cleanup() {
    [ -n "$SP" ] && kill "$SP" 2>/dev/null
    rm -rf "$POCKETOS_RUNTIME_DIR" "$POCKETOS_LOG_DIR" "$POCKETOS_CONFIG_DIR" "$POCKETOS_STATE_DIR" "$OUT"
}
trap cleanup EXIT
check() { if printf '%s' "$3" | grep -q -- "$2"; then echo "ok   $1"; else echo "FAIL $1: expected '$2' in:"; printf '%s\n' "$3" | head -4 | cut -c1-300; failed=$((failed + 1)); fi; }
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: expected '$2', got '$3'"; failed=$((failed + 1)); fi; }
call() { $CALL "$SOCK" "$@" 2>&1; }
info() { call shell.info | sed 's/^OK //' | python3 -c "import json,sys; d=json.load(sys.stdin); print($1)"; }
where() { info '"locked" if d["lock"]["locked"] else "open", d["current"]'; }
cap() { call capture.status | sed 's/^OK //' | python3 -c "import json,sys; d=json.load(sys.stdin); print($1)" 2>&1; }
wait_cap() { for _ in $(seq 1 80); do [ "$(cap 'd.get("state")')" = "$1" ] && return 0; sleep 0.1; done; return 1; }
START='{"iface": "synth0", "limit_s": 300, "client": "Flip8"}'

POCKETOS_CAPTURE_SOURCE=synth:200:1 POCKETOS_CAPTURE_HELPER="$CAP" POCKETOS_VISION_HELPER="$VIS" \
    POCKETOS_CAMERA_BACKEND=fake POCKETOS_CAMERA_FAKE=period=20 "$SHELL_BIN" >"$OUT/shell.out" 2>&1 &
SP=$!
for _ in $(seq 1 80); do [ -S "$SOCK" ] && break; sleep 0.1; done
[ -S "$SOCK" ] || { echo "FAIL the shell did not start"; tail -5 "$OUT/shell.out"; exit 1; }

# ---- 1. through the lock ---------------------------------------------------------
is "the shell starts locked" "locked home" "$(where)"
check "rift.open answers" '^OK ' "$(call rift.open)"
is "and RIFT is in front, unlocked" "open rift" "$(where)"
call shell.lock >/dev/null
check "locked again, vision.status still says only that it is not there" '^OK {"available": false}$' "$(call vision.status)"
check "vision.open answers" '^OK ' "$(call vision.open)"
is "and Vision is in front, unlocked" "open vision" "$(where)"
check "vision.close is taken from the phone that opened it" '^OK ' "$(call vision.close)"
sleep 0.6
is "and Vision is closed" "open home" "$(where)"
call vision.open >/dev/null; sleep 0.8
check "opened from a phone, then touched here" '"tapped": ' "$(call shell.tap '{"text": "CLASSES"}')"; sleep 0.4
check "it is that person's now" '^ERR 3 Vision was opened on the unit$' "$(call vision.close)"
call shell.home >/dev/null; sleep 0.5
call shell.open '{"id": "vision"}' >/dev/null
check "a Vision opened here is not closed from a phone" '^ERR 3 Vision was opened on the unit$' "$(call vision.close)"
call shell.lock >/dev/null

# ---- 2. a capture with nobody at the unit --------------------------------------------
check "an interface that is not offered is refused" '^ERR 3 ' "$(call capture.start '{"iface": "eth7", "limit_s": 300}')"
check "so is a capture with no limit" '^ERR 3 ' "$(call capture.start '{"iface": "synth0", "limit_s": 0}')"
call shell.lock >/dev/null
check "capture.start is taken, locked as the unit is" '^OK {"starting": true}$' "$(call capture.start "$START")"
wait_cap capturing
is "the capture runs: the interface, headers, the limit, by a phone" "capturing synth0 headers 300 True" \
    "$(cap 'd["state"], d["iface"], d["keep"], d["limit_s"], d["requested_by_companion"]')"
is "with PacketShark in front, unlocked" "open packetshark" "$(where)"
check "a second start is refused while it runs" '^ERR 3 a capture is on the unit$' "$(call capture.start "$START")"
check "another app is not opened over it" '^ERR 5 another app is busy on the unit$' "$(call vision.open)"
is "and it still runs" capturing "$(cap 'd["state"]')"
call capture.stop >/dev/null; wait_cap stopped
check "stopped: a phone may start the next in its place" '^OK {"starting": true}$' "$(call capture.start "${START/300/900}")"
wait_cap capturing
is "and that one runs, with its own limit" "capturing 900" "$(cap 'd["state"], d["limit_s"]')"
call capture.stop >/dev/null; wait_cap stopped
check "a phone's stopped capture holds no other app back" '^OK ' "$(call rift.open)"

# ---- 3. a capture a person began --------------------------------------------------------
call shell.open '{"id": "packetshark"}' >/dev/null; sleep 0.5
check "START, tapped here" '"tapped": ' "$(call shell.tap '{"text": "START CAPTURE"}')"
wait_cap capturing
is "a person's capture" "capturing False" "$(cap 'd["state"], d["requested_by_companion"]')"
call capture.stop >/dev/null; wait_cap stopped
check "stopped, it is not replaced from a phone" '^ERR 3 a capture is on the unit$' "$(call capture.start "$START")"
check "nor left for another app" '^ERR 5 ' "$(call rift.open)"
is "its packets are still there" stopped "$(cap 'd["state"]')"

# ---- 4. a Vision nobody looks at closes: VISION_REMOTE_LEFT_MS, waited for in full, once ------
check "DISCARD, tapped here" '"tapped": ' "$(call shell.tap '{"text": "DISCARD"}')"; sleep 0.5
call shell.home >/dev/null; sleep 0.5; call shell.lock >/dev/null
check "vision.open, locked" '^OK ' "$(call vision.open)"
sleep 40; call vision.status >/dev/null; sleep 30
is "asked something 30 s ago: still open" "open vision" "$(where)"
sleep 33
is "nobody has asked for a minute: closed" "open home" "$(where)"

echo "remote_start_shell_test: $failed failure(s)"
exit "$failed"
