#!/bin/bash
# A turn of the display held off by the open app (ui/shell/app.h
# pocketos_shell_hold_turn), in the running shell.
#
# Applying a turn re-executes the shell, which closes the open app; an app
# with work only in memory (PacketShark's capture) holds turns off while it
# has it. The simulator's probe app (ui/shell/app_probe.c, POCKETOS_TEST_PROBE)
# takes and lets go of the hold on request (probe.hold), and the keyboard is
# the file POCKETOS_TEST_KEYBOARD_FILE, as in tests/auto_rotation_shell_test.sh:
# everything after that is the production path - the debounce, the settle
# window, the wait, and the one restart in place when the hold ends.
#
# Requires: SHELL_BIN (the CMake-built simulator), python3. Run from the
# repository root.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
cd "$(dirname "$0")/.." || exit 1
CALL="python3 tests/pocketipc_call.py"
export SDL_VIDEODRIVER=dummy POCKETOS_TEST_PROBE=1
OUT=$(mktemp -d)
failed=0
SP=
cleanup() { [ -n "$SP" ] && kill "$SP" 2>/dev/null; rm -rf "$OUT"; }
trap cleanup EXIT
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

KBD=$OUT/keyboard
say() { printf '%s\n' "$1" > "$KBD"; }
export POCKETOS_TEST_KEYBOARD_FILE=$KBD

fresh() {
    export POCKETOS_RUNTIME_DIR=$(mktemp -d -p "$OUT") POCKETOS_LOG_DIR=$(mktemp -d -p "$OUT")
    export POCKETOS_CONFIG_DIR=$(mktemp -d -p "$OUT") POCKETOS_STATE_DIR=$(mktemp -d -p "$OUT")
}
call() { $CALL "$POCKETOS_RUNTIME_DIR/shell.sock" "$@" 2>&1; }
# One field of shell.info: a top-level one, or one of its display object.
field() {
    call shell.info | sed 's/^OK //' | python3 -c "
import json, sys
try:
    d = json.load(sys.stdin)
except Exception:
    print(''); sys.exit(0)
v = d.get('display', {}).get('$1', d.get('$1'))
print(str(v).lower() if isinstance(v, bool) else v)"
}
start_shell() {
    "$SHELL_BIN" >"$POCKETOS_LOG_DIR/run.log" 2>&1 &
    SP=$!
    for _ in $(seq 1 50); do [ -S "$POCKETOS_RUNTIME_DIR/shell.sock" ] && break; sleep 0.1; done
    sleep 0.4
}
stop_shell() { kill "$SP" 2>/dev/null; wait "$SP" 2>/dev/null; SP=; }
restarts() { grep -c 'restarting in place' "$POCKETOS_LOG_DIR/run.log" 2>/dev/null; true; }
# The watch ticks once a second, the debounce needs two agreeing ticks and
# the settle window is 800 ms: a change is settled inside four seconds.
await() { # <field> <value> <seconds>
    local n=$(( $3 * 5 ))
    while [ "$n" -gt 0 ]; do
        [ "$(field "$1")" = "$2" ] && return 0
        n=$((n - 1)); sleep 0.2
    done
    return 1
}
open_probe() { call shell.unlock >/dev/null; call probe.open >/dev/null; sleep 0.3; }

# ---- 1. an app that holds: the turn waits, settled, and nothing restarts -----
fresh; say absent; start_shell
before=$SP
open_probe
check "the probe is open, portrait, nothing held" \
    "$([ "$(field current)" = probe ] && [ "$(field orientation)" = portrait ] &&
       [ "$(field turn_hold)" = false ] && [ "$(field turn_waiting)" = false ] && echo 1 || echo 0)"
check "it takes the hold" "$(call probe.hold '{"on": 1}' | grep -q '"waiting": false' &&
                              [ "$(field turn_hold)" = true ] && echo 1 || echo 0)"
say present
check "a keyboard attached in Automatic: the turn is settled, and then waits" "$(await turn_waiting true 8 && echo 1 || echo 0)"
sleep 2
check "and nothing restarts while the app holds: still portrait, the probe still open, same process" \
    "$([ "$(field orientation)" = portrait ] && [ "$(field next_orientation)" = landscape ] &&
       [ "$(field applying)" = true ] && [ "$(field current)" = probe ] && [ "$(restarts)" = 0 ] &&
       kill -0 "$before" 2>/dev/null && echo 1 || echo 0)"
check "the app is told the turn waits" "$(call probe.hold | grep -q '"waiting": true' && echo 1 || echo 0)"
check "the log says who holds it, once" \
    "$([ "$(grep -c 'waits: probe holds the display' "$POCKETOS_LOG_DIR/run.log")" = 1 ] && echo 1 || echo 0)"

# ---- 2. put back before it was applied: dropped, never applied ---------------
say absent
check "the keyboard removed again: the turn that waited is dropped" "$(await turn_waiting false 8 && echo 1 || echo 0)"
check "and nothing was applied" "$([ "$(field orientation)" = portrait ] && [ "$(restarts)" = 0 ] && echo 1 || echo 0)"
for _ in 1 2 3 4 5 6 7 8 9 10; do say present; sleep 0.2; say absent; sleep 0.2; done
sleep 3
check "a base board bouncing on its contacts while the app holds: nothing waits, nothing restarts" \
    "$([ "$(field turn_waiting)" = false ] && [ "$(restarts)" = 0 ] && echo 1 || echo 0)"
say present
check "settled again: it waits again" "$(await turn_waiting true 8 && [ "$(restarts)" = 0 ] && echo 1 || echo 0)"

# ---- 3. the app lets go: one restart, back in that app -----------------------
call probe.hold '{"on": 0}' >/dev/null
check "the app lets go: the turn is applied at once" "$(await orientation landscape 5 && echo 1 || echo 0)"
check "by one restart in place, in the same process" \
    "$([ "$(restarts)" = 1 ] && kill -0 "$before" 2>/dev/null && echo 1 || echo 0)"
check "and the shell comes back in the app that let go, holding nothing" \
    "$([ "$(field current)" = probe ] && [ "$(field turn_hold)" = false ] && [ "$(field turn_waiting)" = false ] &&
       echo 1 || echo 0)"
sleep 3
check "and nothing restarts again ($(restarts))" "$([ "$(restarts)" = 1 ] && echo 1 || echo 0)"

# ---- 4. leaving the app lets go: back on the launcher -------------------------
call probe.hold '{"on": 1}' >/dev/null
say absent
check "held again, the keyboard removed: the turn waits" \
    "$(await turn_waiting true 8 && [ "$(field orientation)" = landscape ] && [ "$(restarts)" = 1 ] && echo 1 || echo 0)"
call shell.home >/dev/null
check "Home: the hold ends with the app, and the turn is applied" "$(await orientation portrait 5 && echo 1 || echo 0)"
check "once, and the shell comes back on the launcher" \
    "$([ "$(restarts)" = 2 ] && [ "$(field current)" = home ] && [ "$(field turn_hold)" = false ] && echo 1 || echo 0)"
check "the app was closed the ordinary way" \
    "$(grep -q 'close app probe' "$POCKETOS_LOG_DIR/run.log" && echo 1 || echo 0)"
stop_shell

# ---- 5. an app that does not hold: exactly as before --------------------------
fresh; say absent; start_shell
open_probe
say present
check "with an app open that holds nothing, the display turns as it always did" \
    "$(await orientation landscape 8 && [ "$(restarts)" = 1 ] && echo 1 || echo 0)"
check "and Doors comes back on the launcher, as before" "$([ "$(field current)" = home ] && echo 1 || echo 0)"
check "nothing waited" "$(! grep -q 'waits: ' "$POCKETOS_LOG_DIR/run.log" && echo 1 || echo 0)"
stop_shell

# ---- 6. a hold with no turn asked for costs nothing ---------------------------
fresh; say absent; start_shell
open_probe
call probe.hold '{"on": 1}' >/dev/null
sleep 1
call probe.hold '{"on": 0}' >/dev/null
sleep 1
check "a hold taken and let go with no turn asked for: no restart, nothing waits" \
    "$([ "$(restarts)" = 0 ] && [ "$(field turn_waiting)" = false ] && [ "$(field current)" = probe ] && echo 1 || echo 0)"
check "no ERROR anywhere in the runs" \
    "$(cat "$OUT"/*/run.log 2>/dev/null | grep -qE ' ERROR |assert' && echo 0 || echo 1)"
stop_shell

echo "turn_hold_shell_test: $failed failure(s)"
exit $((failed > 0))
