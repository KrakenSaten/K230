#!/bin/bash
# The Library on the Browser 2.0 screen, with a helper that still speaks
# protocol 1 (tests/fake_library_helper.py): no libzim, no archive. It holds
# what 2.0 must not break for the Library - the screen opens in both
# orientations in its own navigation mode, a reading journey works (search,
# a result, a link, a bookmark, home), a protocol-1 helper is never sent a
# 2.0 command, the Library keeps one tab and none of the network's features,
# its files stay its own, and nothing is left behind.
#
# The real helper and a real archive are tests/library_shell_test.sh.
#
# Requires: SHELL_BIN (a pocketos-shell built with -DPOCKETOS_WITH_LIBRARY=ON),
# tools/pos/pos, python3.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to a pocketos-shell built with POCKETOS_WITH_LIBRARY=ON}
cd "$(dirname "$0")/.." || exit 1
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
POS=$(pwd)/tools/pos/pos
[ -x "$POS" ] || { echo "FAIL build it first: $POS"; exit 1; }
T=$(mktemp -d)
PID=""
cleanup() { [ -n "$PID" ] && kill "$PID" 2>/dev/null; wait 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT
cat >"$T/pos-library" <<EOF
#!/bin/sh
exec python3 "$(pwd)/tests/fake_library_helper.py" "\$@" 2>>"$T/helper.err"
EOF
chmod +x "$T/pos-library"
export SDL_VIDEODRIVER=dummy POCKETOS_LIBRARY_HELPER="$T/pos-library" POCKETOS_LIBRARY_STEP_MS=500
STEPS='find:greenhouse|link:Greenhouse effect|link:lighthouse|back|mark|home'

start_shell() { # <name> <rotation>
    local d="$T/$1"
    mkdir -p "$d/run" "$d/log" "$d/cfg" "$d/state"
    POCKETOS_RUNTIME_DIR="$d/run" POCKETOS_LOG_DIR="$d/log" POCKETOS_CONFIG_DIR="$d/cfg" POCKETOS_STATE_DIR="$d/state" \
        "$SHELL_BIN" --no-lock --rotation "$2" --exit-after-ms 120000 >"$d/out" 2>&1 &
    PID=$!
    export POCKETOS_RUNTIME_DIR="$d/run"
    for _ in $(seq 50); do [ -S "$d/run/shell.sock" ] && break; sleep 0.1; done
}
stop_shell() { [ -n "$PID" ] && kill "$PID" 2>/dev/null; wait "$PID" 2>/dev/null; PID=""; }
logs() { cat "$T/$1/out" "$T/$1/log/shell.log" 2>/dev/null; }
field() { "$POS" shell info 2>/dev/null | python3 -c "import json,sys; d=json.load(sys.stdin); print($1)" 2>/dev/null; }

for o in portrait landscape; do
    POCKETOS_LIBRARY_STEPS="$STEPS" start_shell "$o" "$o"
    "$POS" app start library >/dev/null 2>&1
    if ! logs "$o" | grep -q 'open app library'; then
        echo "SKIP this shell has no Library (build with -DPOCKETOS_WITH_LIBRARY=ON)"
        echo "library_compat_test: 0 ok, 0 FAIL (skipped)"
        exit 0
    fi
    for _ in $(seq 80); do logs "$o" | grep -q 'library: steps done' && break; sleep 0.25; done
    check "$o: the Library opens on the Browser 2.0 screen, with one tab" \
        "$(logs "$o" | grep -q 'library: start page in .* 1 tab(s)' && echo 1 || echo 0)"
    check "$o: immersive, as Browser is (DS §70.1)" "$([ "$(field "d['chrome']['header']['nav']")" = immersive ] && echo 1 || echo 0)"
    check "$o: the six steps of the journey were each shown" \
        "$([ "$(grep -c 'library: step [0-9]* shown' "$T/$o/out")" = 6 ] && grep -q 'library: steps done' "$T/$o/out" &&
           echo 1 || echo 0)"
    check "$o: search results, an article and a linked article were each drawn" \
        "$([ "$(logs "$o" | grep -c 'library: page made:')" -ge 4 ] && echo 1 || echo 0)"
    check "$o: no link was missing, nothing faulted" \
        "$(logs "$o" | grep -qE ' ERROR |assert|no link with those words' && echo 0 || echo 1)"
    "$POS" shell screenshot "$T/library-$o.png" >/dev/null 2>&1
    [ -n "${LIBRARY_SHOTS:-}" ] && cp "$T/library-$o.png" "$LIBRARY_SHOTS/"
    check "$o: the layout audit finds nothing clipped or overlapping on the Library's start page" \
        "$("$POS" call shell shell.audit 2>/dev/null | python3 -c "
import json, sys
d = json.load(sys.stdin); d = d.get('result', d)
print(1 if d['count']['clipped'] == 0 and d['count']['overlap'] == 0 else 0)" 2>/dev/null || echo 0)"
    "$POS" app home >/dev/null 2>&1; sleep 0.6
    check "$o: leaving ends the helper" "$([ "$(pgrep -P "$PID" | wc -l)" = 0 ] && echo 1 || echo 0)"
    s="$T/$o/state"
    check "$o: the bookmark is in the Library's own store, not Browser's" \
        "$(grep -q 'bookmark.*library.invalid/Greenhouse_effect' "$s/library/state" 2>/dev/null && [ ! -e "$s/browser/state" ] &&
           echo 1 || echo 0)"
    check "$o: the Library writes no history and no tab file, and nothing where Browser's are" \
        "$([ ! -e "$s/library/state.history" ] && [ ! -e "$s/library/state.tabs" ] && [ ! -d "$s/browser" ] &&
           [ ! -e "$T/$o/run/browser.restart" ] && echo 1 || echo 0)"
    stop_shell
done
check "a protocol-1 helper was never sent a command it does not know (forget, a private flag)" \
    "$([ ! -s "$T/helper.err" ] && echo 1 || echo 0)"
[ -s "$T/helper.err" ] && head -3 "$T/helper.err"
ok=$(( 19 - failed ))
echo "library_compat_test: $ok ok, $failed FAIL"
exit $((failed > 0))
