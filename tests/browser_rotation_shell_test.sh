#!/bin/bash
# Browser 2.0 across a rotation, in the real shell (the simulator). Turning
# the display restarts the shell in place: it closes the open app, restarts,
# and is on the launcher again (as for every app). Browser, opened again,
# must have its tabs - a private one too - load the page that was on screen
# and read on from the same block; and it must have kept what that takes
# only in the runtime directory (memory), only because of the restart, only
# once, and not for long:
#
#   1. three tabs: a long page read part-way down, a page behind it, and a
#      private tab; nothing in the runtime directory while Browser is open;
#   2. portrait -> landscape, Browser opened again: the same process, the
#      three tabs, the long page loaded again and taken back to its block;
#      the restart file consumed;
#   3. the private tab's address is in no file under the state directory -
#      not the tab file, not the history, not the store - and in no log;
#   4. landscape -> portrait: the same again (neither orientation is the one
#      that works);
#   5. a restart file left unread for longer than BROWSER_RESTART_KEEP_S is
#      not used: the ordinary tabs come back asleep from the state
#      directory, the private one does not, and the file is removed;
#   6. leaving Browser the ordinary way writes no restart file.
#
# Requires: SHELL_BIN (the CMake-built pocketos-shell with the simulator's
# test hooks), tools/pos/pos and tools/browser/pos-browser.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
cd "$(dirname "$0")/.." || exit 1
failed=0
passed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; passed=$((passed + 1)); else echo "FAIL $1"; failed=$((failed + 1)); fi; }
POS=$(pwd)/tools/pos/pos
HELPER=$(pwd)/tools/browser/pos-browser
for b in "$POS" "$HELPER"; do
    [ -x "$b" ] || { echo "FAIL build it first: $b"; exit 1; }
done
T=$(mktemp -d)
PID=""
cleanup() {
    [ -n "$PID" ] && kill "$PID" 2>/dev/null
    wait 2>/dev/null
    [ -n "${BROWSER_ROTATION_KEEP:-}" ] && cp "$T/out" "$BROWSER_ROTATION_KEEP" 2>/dev/null
    rm -rf "$T"
}
trap cleanup EXIT
mkdir -p "$T/run" "$T/log" "$T/cfg" "$T/state"
export SDL_VIDEODRIVER=dummy POCKETOS_BROWSER_HELPER="$HELPER" POCKETOS_BROWSER_BACKEND=fake
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_CONFIG_DIR="$T/cfg" POCKETOS_STATE_DIR="$T/state"
export POCKETOS_BROWSER_STEP_MS=300
export POCKETOS_BROWSER_STEPS='open:https://doors.test/long|scroll:150|newtab|open:https://doors.test/table|private|open:https://doors.test/article|tab:0'
SECRET=doors.test/article
RESTART="$T/run/browser.restart/tabs"

out() { cat "$T/out" 2>/dev/null; }
count() { out | grep -c "$1"; }
field() { "$POS" shell info 2>/dev/null | python3 -c "import json,sys; d=json.load(sys.stdin); print($1)" 2>/dev/null; }
helpers() { pgrep -P "$PID" -f pos-browser | wc -l; }
wait_for() { # <pattern> <count>
    for _ in $(seq 100); do [ "$(count "$1")" -ge "$2" ] && return 0; sleep 0.2; done
    return 1
}
turn() { # <portrait|landscape>
    "$POS" call shell shell.rotation mode="$1" >/dev/null 2>&1
    for _ in $(seq 60); do
        [ "$(field "d['display']['orientation']")" = "$1" ] && return 0
        sleep 0.2
    done
    return 1
}
nowhere() { ! grep -rqs "$SECRET" "$T/state"; }
# The block the long page was last taken back to.
position() { out | grep 'browser: reading position: block' | tail -1 | sed 's/.*block //'; }
near() { [ -n "$1" ] && [ "$1" -ge $(($2 - 3)) ] && [ "$1" -le $(($2 + 3)) ]; }
last_start() { out | grep 'browser: start page in' | tail -1; }

# No --rotation: the restart keeps the arguments, and would keep it.
"$SHELL_BIN" --no-lock --exit-after-ms 240000 >"$T/out" 2>&1 &
PID=$!
for _ in $(seq 50); do [ -S "$T/run/shell.sock" ] && break; sleep 0.1; done
sleep 0.4
"$POS" app start browser >/dev/null 2>&1

# ---- 1. three tabs, one private, a page read part-way ------------------------------------------
check "the journey: a long page read down, a tab behind it, a private tab" \
    "$(wait_for 'browser: steps done' 1 && [ "$(count 'page made:')" -ge 3 ] && echo 1 || echo 0)"
check "it starts in portrait" "$([ "$(field "d['display']['orientation']")" = portrait ] && echo 1 || echo 0)"
check "back on the long page, at the block it was read to ($(position))" "$(near "$(position)" 150 && echo 1 || echo 0)"
check "while Browser is open it keeps no restart file" "$([ ! -e "$T/run/browser.restart" ] && echo 1 || echo 0)"

# ---- 2. portrait -> landscape -------------------------------------------------------------------
made=$(count 'page made: 301 blocks')
check "portrait -> landscape: the shell restarts in place, and is on the launcher" \
    "$(turn landscape && kill -0 "$PID" 2>/dev/null && [ "$(field "d['current']")" = home ] && echo 1 || echo 0)"
check "Browser, closed for the restart, kept its tabs in the runtime directory: one file, 0600 in a 0700 directory" \
    "$([ -f "$RESTART" ] && [ "$(stat -c %a "$RESTART")" = 600 ] && [ "$(stat -c %a "$T/run/browser.restart")" = 700 ] &&
       [ "$(grep -c '^tab' "$RESTART")" = 3 ] && echo 1 || echo 0)"
check "the runtime directory itself is left as it was (not made private)" \
    "$([ "$(stat -c %a "$T/run")" = "$(stat -c %a "$T/log")" ] && echo 1 || echo 0)"
check "no helper outlives the restart" "$([ "$(helpers)" = 0 ] && echo 1 || echo 0)"
"$POS" app start browser >/dev/null 2>&1
check "opened again: its three tabs, from the restart file" \
    "$(wait_for 'browser: start page in .* 3 tab(s) (restart in place)' 1 && echo 1 || echo 0)"
check "the page that was on screen is loaded again" \
    "$(wait_for 'page made: 301 blocks' $((made + 1)) && echo 1 || echo 0)"
sleep 0.6
check "and taken back to the block it was read to ($(position))" "$(near "$(position)" 150 && echo 1 || echo 0)"
check "the journey is not played again over the restored tabs" "$([ "$(count 'browser: steps done')" = 1 ] && echo 1 || echo 0)"
check "the restart file was consumed: it is for one restart" "$([ ! -e "$RESTART" ] && echo 1 || echo 0)"
check "one helper, for the one page on screen" "$([ "$(helpers)" = 1 ] && echo 1 || echo 0)"

# ---- 3. the private tab is in no file ---------------------------------------------------------
check "the tab file holds the two ordinary tabs" \
    "$(grep -q 'doors.test/long' "$T/state/browser/tabs" && grep -q 'doors.test/table' "$T/state/browser/tabs" &&
       [ "$(grep -c '^tab' "$T/state/browser/tabs")" = 2 ] && echo 1 || echo 0)"
check "the private tab's address is in no file under the state directory" "$(nowhere && echo 1 || echo 0)"
check "nor in any log" "$(grep -rqs "$SECRET" "$T/log" "$T/out" && echo 0 || echo 1)"
check "the state directory's files are private (0600 in 0700)" \
    "$([ "$(stat -c %a "$T/state/browser")" = 700 ] && [ "$(stat -c %a "$T/state/browser/tabs")" = 600 ] && echo 1 || echo 0)"

# ---- 4. landscape -> portrait --------------------------------------------------------------------
made=$(count 'page made: 301 blocks')
check "landscape -> portrait: restarts in place again" "$(turn portrait && kill -0 "$PID" 2>/dev/null && echo 1 || echo 0)"
"$POS" app start browser >/dev/null 2>&1
check "three tabs again, the page loaded again" \
    "$(wait_for 'browser: start page in .* 3 tab(s) (restart in place)' 2 && wait_for 'page made: 301 blocks' $((made + 1)) &&
       echo 1 || echo 0)"
sleep 0.6
check "and still at its block, in the other width ($(position))" "$(near "$(position)" 150 && echo 1 || echo 0)"
check "the private tab's address is still in no file" "$(nowhere && [ ! -e "$RESTART" ] && echo 1 || echo 0)"

# ---- 5. a restart file nobody came back to -------------------------------------------------------
turn landscape
check "turned again: a restart file, with the private tab in it" \
    "$([ -f "$RESTART" ] && grep -q "$SECRET" "$RESTART" && echo 1 || echo 0)"
touch -d '20 minutes ago' "$RESTART"
made=$(count 'page made:')
"$POS" app start browser >/dev/null 2>&1; sleep 1.2
check "opened twenty minutes later: the two ordinary tabs, asleep - not as a restart, and not the private one" \
    "$(last_start | grep -q ' 2 tab(s)$' && echo 1 || echo 0)"
check "the stale restart file is removed unread" "$([ ! -e "$RESTART" ] && echo 1 || echo 0)"
check "nothing is fetched for tabs asleep: no helper, no page" \
    "$([ "$(helpers)" = 0 ] && [ "$(count 'page made:')" = "$made" ] && echo 1 || echo 0)"
check "and the private tab's address is nowhere at all now" \
    "$(nowhere && ! grep -rqs "$SECRET" "$T/run" && echo 1 || echo 0)"

# ---- 6. leaving the ordinary way ------------------------------------------------------------------
"$POS" app home >/dev/null 2>&1; sleep 0.6
check "leaving Browser the ordinary way writes no restart file" "$([ ! -e "$RESTART" ] && echo 1 || echo 0)"
"$POS" app start browser >/dev/null 2>&1; sleep 1.0
check "and opening it again is not a restart: the two tabs, asleep" "$(last_start | grep -q ' 2 tab(s)$' && echo 1 || echo 0)"
"$POS" app home >/dev/null 2>&1; sleep 0.3
hits=$(cat "$T/out" "$T/log/shell.log" 2>/dev/null | grep -E ' ERROR | WARN |assert' | grep -v 'radiod unavailable')
[ -n "$hits" ] && echo "$hits" | head -3
check "quiet: no fault and no warning throughout" "$([ -z "$hits" ] && echo 1 || echo 0)"

echo "browser_rotation_shell_test: $passed ok, $failed FAIL"
exit $((failed > 0))
