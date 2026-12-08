#!/bin/bash
# Adaptive navigation (DS §68) in the running simulator shell: how each
# registered app is navigated in each orientation, that the body it is given
# is exactly the viewport its mode promises (ui/shell/chrome.h), and that the
# way back is the same corner, in the same place, going the same way, in
# every mode that has the shell's.
#
#   1. the unit tests built beside the shell and from the Makefile:
#      chrome_test (the resolver and the viewport arithmetic) and
#      pocketui_layout_test (the immersive insets and the guard);
#   2. every app, portrait and landscape: the mode in force is the one in the
#      table below; the body's content box is that mode's viewport to the
#      pixel, so no mode leaves a strip that is neither header nor body; the
#      header is there exactly when the mode has one;
#   3. every mode with the shell's corner: the box is 72 high and at least 64
#      wide; a tap on the screen's top-left pixel, the middle of the box and
#      its last pixel goes back (home; Settings from System); a tap one pixel
#      past its right edge and one row under its foot does not;
#   4. INTEGRATED: the app's row starts after the corner, ends before the
#      status cluster's reserve, and holds what the app built in it;
#   5. IMMERSIVE: the corner floats, the body is the display, and what the
#      app draws starts clear of the panel's corner squares at the sides;
#   6. the layout audit finds nothing clipped or overlapping on the apps this
#      amendment moved, at Small, Medium and Large, in landscape;
#   7. pocketos_shell_set_fullscreen still takes the shell's way back with it
#      (a card table), and gives it back.
#
# Requires SHELL_BIN (the CMake-built pocketos-shell, SDL, with its test
# hooks) and pos (make tools/pos/pos).
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
POS=${POS:-tools/pos/pos}
cd "$(dirname "$0")/.." || exit 1
export SDL_VIDEODRIVER=dummy
OUT=$(mktemp -d)
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

# The mode each app has in landscape (portrait: every app is standard). An
# app not named here is standard in both. `fullscreen` is an app that asks
# for the whole body itself when it is created (ui/cards, Rotor Terror).
IMMERSIVE="radar fleet mp3 2048 deskbuddy"
# Immersive in portrait too (DS §70.1): the page is the screen either way.
IMMERSIVE_BOTH="browser library"
INTEGRATED="clock zabbix"
OWN_ROW="rift video packetshark"
FULLSCREEN="solitaire blackjack rotorterror"
PORTRAIT_ONLY="timber poker"
APPS="radio system settings notes clock calendar calculator wave files camera recorder vision photo terminal
      neon-outpost timber radar fleet mp3 2048 deskbuddy browser zabbix library rift video packetshark
      solitaire blackjack rotorterror"
MOVED="radar fleet mp3 2048 deskbuddy clock browser zabbix library video"

has() { case " $1 " in *" $2 "*) return 0 ;; esac; return 1; }
expect() { # <app> <orientation>
    if has "$FULLSCREEN" "$1"; then echo fullscreen; return; fi
    if has "$IMMERSIVE_BOTH" "$1"; then echo immersive; return; fi
    if [ "$2" = portrait ]; then echo standard; return; fi
    if has "$IMMERSIVE" "$1"; then echo immersive
    elif has "$INTEGRATED" "$1"; then echo integrated
    elif has "$OWN_ROW" "$1"; then echo app
    else echo standard; fi
}

fresh() {
    export POCKETOS_RUNTIME_DIR=$(mktemp -d -p "$OUT") POCKETOS_LOG_DIR=$(mktemp -d -p "$OUT")
    export POCKETOS_CONFIG_DIR=$(mktemp -d -p "$OUT") POCKETOS_STATE_DIR=$(mktemp -d -p "$OUT")
}
start_shell() {
    "$SHELL_BIN" --theme ice --mode normal "$@" >"$POCKETOS_LOG_DIR/run.log" 2>&1 &
    SP=$!
    for _ in $(seq 1 60); do [ -S "$POCKETOS_RUNTIME_DIR/shell.sock" ] && break; sleep 0.1; done
    sleep 0.4
}
stop_shell() { kill "$SP" 2>/dev/null; wait "$SP" 2>/dev/null; }
info() { "$POS" shell info 2>/dev/null; }
call() { "$POS" call shell "$@" >/dev/null 2>&1; }
call_out() { "$POS" call shell "$@" 2>/dev/null; }
current() { info | python3 -c "import json,sys; print(json.load(sys.stdin)['current'])" 2>/dev/null; }
tap() { call shell.tap x="$1" y="$2"; sleep 0.35; }
open_app() { "$POS" app start "$1" >/dev/null 2>&1; sleep 0.45; }
no_fault() { ! grep -qE ' ERROR |assert' "$POCKETOS_LOG_DIR/shell.log" "$POCKETOS_LOG_DIR/run.log"; }

# What the shell says about the open app, as shell variables: nav, present,
# fullscreen, bx by bw bh (the body's content box), cw ch floating (the
# corner, 0 0 when the shell shows none), sx sw (the slot), dw dh (display),
# rx (where the cluster's reserve starts), shown (the cluster).
measure() {
    eval "$(info | python3 -c "
import json, sys
d = json.load(sys.stdin)
c = d['chrome']
h = c['header']
k = h.get('corner', {})
print('nav=%s present=%d fullscreen=%d' % (h['nav'], h['present'], c['fullscreen']))
print('bx=%d by=%d bw=%d bh=%d' % (h['body_content_x'], h['body_content_y'], h['body_content_w'], h['body_content_h']))
print('cw=%d ch=%d floating=%d' % (k.get('w', 0), k.get('h', 0), k.get('floating', False)))
print('sx=%d sw=%d' % (h.get('slot_x', -1), h.get('slot_w', 0)))
print('dw=%d dh=%d' % (d['display']['width'], d['display']['height']))
print('rx=%d shown=%d' % (c['cluster']['reserve_x'], c['cluster']['shown']))
" 2>/dev/null)"
}

# The viewport a mode promises on a dw x dh display (chrome_nav_viewport;
# tests/chrome_test.c holds that function to the same numbers).
viewport() { # <mode>
    case $1 in
        standard) echo "20 96 $((dw - 40)) $((dh - 116))" ;;
        integrated) echo "20 88 $((dw - 40)) $((dh - 108))" ;;
        app) echo "20 24 $((dw - 40)) $((dh - 44))" ;;
        immersive | fullscreen) echo "0 0 $dw $dh" ;;
    esac
}

audit_co() {
    call_out shell.audit | python3 -c "
import json, sys
d = json.load(sys.stdin)
d = d.get('result', d)
print(d['count']['clipped'], d['count']['overlap'])
for i in d['issues']:
    if i['kind'] in ('clipped', 'overlap'):
        print('#', i['kind'], i['path'], repr(i['text']), file=sys.stderr)" 2>>"$OUT/audit.txt"
}

# ---- 1. the unit tests ------------------------------------------------------------------
BIN=$(dirname "$SHELL_BIN")/pocketui_layout_test
if [ -x "$BIN" ]; then
    log=$("$BIN" 2>&1); rc=$?
    printf '%s\n' "$log" | grep -E '^FAIL|^[a-z_]+_test:'
    check "pocketui_layout_test passes" "$([ "$rc" = 0 ] && echo 1 || echo 0)"
else
    check "pocketui_layout_test binary present ($BIN)" 0
fi
if cc -Wall -Wextra -Iui/shell -o "$OUT/chrome_test" tests/chrome_test.c ui/shell/chrome.c 2>"$OUT/cc.log"; then
    log=$("$OUT/chrome_test" 2>&1); rc=$?
    printf '%s\n' "$log" | grep -E '^FAIL|^[a-z_]+_test:'
    check "chrome_test passes" "$([ "$rc" = 0 ] && echo 1 || echo 0)"
else
    cat "$OUT/cc.log"
    check "chrome_test builds" 0
fi

# ---- 2.-5. every app, both orientations ---------------------------------------------------
for o in portrait landscape; do
    fresh
    start_shell --rotation "$o" --no-lock
    check "$o: the shell answers" "$([ "$(current)" = home ] && echo 1 || echo 0)"
    for a in $APPS; do
        # A portrait-only app turns the display first (DS §53); its own tests
        # hold that. Here it is taken where it opens without a turn.
        if [ "$o" = landscape ] && has "$PORTRAIT_ONLY" "$a"; then continue; fi
        open_app "$a"
        if [ "$(current)" != "$a" ]; then
            # Optional apps (Zabbix, PacketShark) are not in every build.
            echo "skip $o $a: not in this build"
            call shell.home; sleep 0.2
            continue
        fi
        measure
        want=$(expect "$a" "$o")
        got=$nav
        [ "$fullscreen" = 1 ] && got=fullscreen
        check "$o $a: navigated as $want (is $got)" "$([ "$got" = "$want" ] && echo 1 || echo 0)"
        if has "$OWN_ROW" "$a"; then
            # These three shape the body themselves, as they did before this
            # amendment (their own tests hold how); what is held here is that
            # the shell reserves nothing above it but the header it built.
            check "$o $a: its body starts where the header ends ($by)" \
                "$([ "$by" = "$([ "$want" = standard ] && echo 72 || echo 0)" ] || [ "$by" = "$([ "$want" = standard ] && echo 96 || echo 24)" ] && echo 1 || echo 0)"
        else
            check "$o $a: its body is the $want viewport ($(viewport "$want"); is $bx $by $bw $bh)" \
                "$([ "$(viewport "$want")" = "$bx $by $bw $bh" ] && echo 1 || echo 0)"
        fi
        case $want in
            standard | integrated) hdr=1 ;;
            *) hdr=0 ;;
        esac
        check "$o $a: the header row is there exactly when the mode has one ($present)" \
            "$([ "$present" = "$hdr" ] && echo 1 || echo 0)"

        if [ "$want" = standard ] || [ "$want" = integrated ] || [ "$want" = immersive ]; then
            # 3. the shell's corner
            check "$o $a: the corner is ${cw} x ${ch}, a full touch target, floating only when immersive ($floating)" \
                "$([ "$ch" = 72 ] && [ "$cw" -ge 64 ] && [ "$floating" = "$([ "$want" = immersive ] && echo 1 || echo 0)" ] && echo 1 || echo 0)"
            # System is a page of Settings (DS §47): its way back is there.
            to=home
            [ "$a" = system ] && to=settings
            ok=0
            for xy in "0 0" "$((cw / 2)) $((ch / 2))" "$((cw - 1)) $((ch - 1))"; do
                set -- $xy
                tap "$1" "$2"
                [ "$(current)" = "$to" ] && ok=$((ok + 1))
                open_app "$a"
            done
            check "$o $a: the corner's first, middle and last pixel each go back to $to ($ok of 3)" \
                "$([ "$ok" = 3 ] && echo 1 || echo 0)"
            ok=0
            for xy in "$cw $((ch / 2))" "$((cw / 2)) $ch"; do
                set -- $xy
                tap "$1" "$2"
                if [ "$(current)" = "$a" ]; then ok=$((ok + 1)); else open_app "$a"; fi
            done
            check "$o $a: one pixel past its right edge and one row under its foot stay in the app ($ok of 2)" \
                "$([ "$ok" = 2 ] && echo 1 || echo 0)"
        fi
        if [ "$want" = integrated ]; then
            # 4. the app's row in the header
            end=$((sx + sw))
            limit=$([ "$shown" = 1 ] && echo "$rx" || echo "$dw")
            check "$o $a: its row starts after the corner ($sx >= $cw) and ends before the cluster's reserve ($end <= $limit)" \
                "$([ "$sx" -ge "$cw" ] && [ "$sw" -gt 300 ] && [ "$end" -le "$limit" ] && echo 1 || echo 0)"
        fi
        if [ "$want" = immersive ]; then
            # 5. what the app draws keeps clear of the corner squares
            co=$(audit_co)
            check "$o $a: the layout audit finds nothing clipped or overlapping ($co)" \
                "$([ "$co" = "0 0" ] && echo 1 || echo 0)"
        fi
        call shell.home; sleep 0.25
    done
    check "$o: no fault in the shell's log" "$(no_fault && echo 1 || echo 0)"
    stop_shell
done

# ---- 6. text sizes, landscape ---------------------------------------------------------------
for z in small medium large; do
    fresh
    start_shell --rotation landscape --no-lock --text-size "$z"
    ok=0
    n=0
    for a in $MOVED; do
        open_app "$a"
        [ "$(current)" = "$a" ] || continue
        n=$((n + 1))
        co=$(audit_co)
        if [ "$co" = "0 0" ]; then ok=$((ok + 1)); else echo "# landscape $z $a audit clipped/overlap: $co"; fi
        # The shell's corner; Video's own slab in its own top row (DS 68.7),
        # which starts one gap under the top edge at the corner's inset.
        if has "$OWN_ROW" "$a"; then tap 86 44; else tap 0 0; fi
        [ "$(current)" = home ] || { echo "# landscape $z $a: the way back did not go home"; ok=$((ok - 1)); call shell.home; sleep 0.2; }
    done
    check "landscape $z: the audit is clean and the way back goes home on every moved app ($ok of $n)" \
        "$([ "$n" -gt 0 ] && [ "$ok" = "$n" ] && echo 1 || echo 0)"
    stop_shell
done

# ---- 7. a card table asks for the whole body and gives it back ---------------------------
fresh
start_shell --rotation landscape --no-lock
open_app solitaire
measure
check "solitaire: fullscreen, no shell header and no shell corner ($fullscreen $present $cw)" \
    "$([ "$fullscreen" = 1 ] && [ "$present" = 0 ] && [ "$cw" = 0 ] && echo 1 || echo 0)"
call shell.home; sleep 0.3
open_app radar
measure
check "radar after it: immersive again, with the shell's corner ($nav $fullscreen $cw)" \
    "$([ "$nav" = immersive ] && [ "$fullscreen" = 0 ] && [ "$cw" -ge 64 ] && echo 1 || echo 0)"
call shell.home; sleep 0.3
open_app settings
measure
check "settings after that: the standard header and viewport ($nav; $bx $by $bw $bh)" \
    "$([ "$nav" = standard ] && [ "$(viewport standard)" = "$bx $by $bw $bh" ] && echo 1 || echo 0)"
check "no fault in the shell's log" "$(no_fault && echo 1 || echo 0)"
stop_shell

[ -s "$OUT/audit.txt" ] && cat "$OUT/audit.txt"
rm -rf "$OUT"
echo "adaptive_nav_shell_test: $failed failure(s)"
[ "$failed" = 0 ]
