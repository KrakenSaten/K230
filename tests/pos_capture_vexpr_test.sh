#!/bin/bash
# EVIDENCE OUT's display filter (protocol 13; docs/apps/packetshark/EVIDENCE.md
# §2) end to end through pos-capture, driven through pipes, on the synthetic
# source.
#
#   tests/pos_capture_vexpr_test.sh <pos-capture> <pos-capture-testhooks>
#
# What is checked: an expression is compiled in the helper and answered with
# its canonical text, before START and after; a bad one is answered with
# where and why, and leaves the view as it was; the view's count follows the
# expression (a word and its negation add up to the whole, a protocol, its
# direction, a host by side, length, time, findings, a flow, a pin) and
# grows while capturing; `view` keeps the expression and `vexpr` keeps the
# chips, ANDed; "-" clears it; more words than a command's fields; a command
# with a bad view, sort or a tab in its expression is refused; AIR captures
# take expressions too (no flow); xcount of the stopped capture counts it,
# and export without a captures folder fails `io`; every vexpr line has
# exactly its fields and no stray byte.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
HOOKS=$(readlink -f "${2:?pos-capture-testhooks}")
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0
export POCKETOS_CAPTURES_DIR="$T/captures-none"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log"
[ -x "$HOOKS" ] || echo "note the test-hooks helper is not used here"

# the view's match for a window: field 5 of rows.begin <req>
match() { awk -F'\t' -v q="$2" '$1 == "rows.begin" && $2 == q { m = $5 } END { print m }' "$1"; }
view_of() { awk -F'\t' -v q="$2" '$1 == "rows.begin" && $2 == q { m = $3 } END { print m }' "$1"; }
rows() { awk -F'\t' -v q="$2" '$1 == "rows.begin" { on = ($2 == q) } on && $1 == "row" { print }' "$1"; }
# ask: set an expression on view <id>, then a window <req> of it
ask() { printf 'vexpr %s time %s\nwindow %s tail 47 0\n' "$1" "$2" "$3" >&7; }

# ---- a capture, driven in turns --------------------------------------------------------------
mkfifo "$T/in"
"$HELPER" session --source synth:2000:1 < "$T/in" > "$T/a" 2>&1 &
hp=$!
exec 7> "$T/in"
printf 'vexpr 1 time TCP Port 443\nvexpr 2 time port 99999\n' >&7
printf 'start synth0 headers 0 all 0\n' >&7
sleep 1.0
printf 'vexpr 3 time udp\nwindow 4 tail 0 0\n' >&7
sleep 0.8
printf 'window 5 tail 0 0\n' >&7
sleep 0.8
printf 'stop\n' >&7
sleep 0.4
printf 'vexpr 9 time tcp port 443\nwindow 10 tail 0 0\n' >&7
ask 11 - 12
ask 13 udp 14
ask 15 'not udp' 16
ask 17 'arp or dns' 18
printf 'vexpr 19 time tcp and (\nwindow 20 tail 0 0\n' >&7
printf 'view 21 time ff - 53 0\nwindow 22 tail 0 0\n' >&7
printf 'vexpr 23 time dns\nwindow 24 tail 0 0\n' >&7
printf 'view 25 time ff - 0 0\nwindow 26 tail 0 0\n' >&7
ask 27 'src host 192.0.2.10' 28
ask 29 'dst host 192.0.2.10' 30
ask 31 'host 192.0.2.10' 32
ask 77 'src host 192.0.2.10 and dst host 192.0.2.10' 78
ask 33 out 34
ask 35 'src mac 02:00:5E:10:00:01' 36
ask 37 in 38
ask 39 'len <= 100' 40
ask 41 'len > 100' 42
ask 43 'time 0-1' 44
ask 45 'time 0-1000' 46
ask 47 - 48
printf 'view 49 time ff - 0 0 3f\nwindow 50 tail 0 0\n' >&7
printf 'view 51 time ff - 0 0\n' >&7
ask 52 finding 53
ask 54 'ip or ip6 or arp or lldp or cdp or stp or eapol or other' 55
ask 56 other 57
printf 'flows 58 0 0 0 0 0 - 0 24\n' >&7
sleep 0.6
fid=$(awk -F'\t' '$1 == "flows.row" { print $2; exit }' "$T/a")
seq=$(rows "$T/a" 12 | awk -F'\t' '$6 == 0 { print $2; exit }')
printf 'vexpr 59 time -\nview 60 time ff - 0 0 0 0 %s\nwindow 61 tail 0 0\n' "${fid:-1}" >&7
printf 'view 62 time ff - 0 0\n' >&7
ask 63 "flow ${fid:-1}" 64
ask 65 "not flow ${fid:-1}" 66
ask 67 pinned 68
printf 'pin %s 1\nwindow 69 tail 0 0\n' "${seq:-1}" >&7
printf 'pin %s 0\nwindow 70 tail 0 0\n' "${seq:-1}" >&7
long=$(for i in $(seq 1 32); do printf 'ip or '; done | sed 's/ or $//')
ask 71 "$long" 72
printf 'vexpr 73 time %s or tcp\n' "$long" >&7
printf 'vexpr x time tcp\nvexpr 74 sideways tcp\nvexpr 75 time tcp\tudp\nvexpr 76 time\n' >&7
printf 'xcount 80 0 0 0 0 0 0 - -\nexport 81 1 0 0 0 0 0 - tcp port 443\nexport 82 9 0 0 0 0 0 - -\n' >&7
sleep 0.8
printf 'quit\n' >&7
exec 7>&-
wait $hp

check "before START: an expression compiles in the helper and is answered with its canonical text" \
    "$(grep -qP '^vexpr\.ok\t1\ttcp and port 443$' "$T/a" && echo 1 || echo 0)"
check "a bad one is answered with where and why" \
    "$(grep -qP '^vexpr\.bad\t2\t5\tPORT OUT OF RANGE$' "$T/a" && echo 1 || echo 0)"
m4=$(match "$T/a" 4); m5=$(match "$T/a" 5)
check "while capturing, the view's count grows with the expression in force ($m4 then $m5 UDP packets)" \
    "$([ -n "$m4" ] && [ -n "$m5" ] && [ "$m4" -gt 0 ] && [ "$m5" -gt "$m4" ] && [ "$(view_of "$T/a" 5)" = "3" ] && echo 1 || echo 0)"
all=$(match "$T/a" 12); tcp443=$(match "$T/a" 10); udp=$(match "$T/a" 14); notudp=$(match "$T/a" 16)
check "after STOP: tcp port 443 is a part ($tcp443 of $all)" \
    "$([ -n "$all" ] && [ "${tcp443:-0}" -gt 0 ] && [ "$tcp443" -lt "$all" ] && echo 1 || echo 0)"
check "\"-\" clears it: every packet, and says so" \
    "$(grep -qP '^vexpr\.ok\t11\t-$' "$T/a" && [ "$all" -gt 1000 ] && echo 1 || echo 0)"
check "a word and its negation add up to the whole ($udp + $notudp = $all)" \
    "$([ "${udp:-0}" -gt 0 ] && [ "${notudp:-0}" -gt 0 ] && [ "$((udp + notudp))" = "$all" ] && echo 1 || echo 0)"
check "arp or dns: only ARP and DNS rows (classes 4 and 2)" \
    "$(rows "$T/a" 18 | awk -F'\t' '$6 != 2 && $6 != 4 { bad = 1 } { n++ } $6 == 2 { d = 1 } $6 == 4 { a = 1 }
                                   END { print (n > 10 && d && a && !bad) ? 1 : 0 }')"
m18=$(match "$T/a" 18)
check "a bad expression after STOP leaves the view as it was (its id, its count)" \
    "$(grep -qP '^vexpr\.bad\t19\t9\tEXPECTED A TERM$' "$T/a" && [ "$(view_of "$T/a" 20)" = "17" ] &&
       [ "$(match "$T/a" 20)" = "$m18" ] && echo 1 || echo 0)"
chip=$(match "$T/a" 22); dns53=$(match "$T/a" 24); dnsall=$(match "$T/a" 26)
check "view keeps the expression, ANDed with its chips: arp or dns, port 53 = dns ($chip, $dns53, $dnsall)" \
    "$([ "${chip:-0}" -gt 0 ] && [ "$chip" = "$dns53" ] && [ "$dns53" = "$dnsall" ] && [ "$chip" -lt "$m18" ] && echo 1 || echo 0)"
s=$(match "$T/a" 28); d=$(match "$T/a" 30); h=$(match "$T/a" 32); both=$(match "$T/a" 78)
check "host by side: src + dst - both = either ($s + $d - $both = $h)" \
    "$([ "${s:-0}" -gt 0 ] && [ "${d:-0}" -gt 0 ] && [ -n "$both" ] && [ "$((s + d - both))" = "$h" ] && echo 1 || echo 0)"
out=$(match "$T/a" 34); smac=$(match "$T/a" 36); in_=$(match "$T/a" 38)
check "out: exactly the frames from this device's MAC ($out); in: none, the synthetic source says only out" \
    "$([ "${out:-0}" -gt 0 ] && [ "$out" = "$smac" ] && [ "$in_" = "0" ] && echo 1 || echo 0)"
le=$(match "$T/a" 40); gt=$(match "$T/a" 42)
check "length: len <= 100 and len > 100 add up ($le + $gt)" \
    "$([ "${le:-0}" -gt 0 ] && [ "${gt:-0}" -gt 0 ] && [ "$((le + gt))" = "$all" ] && echo 1 || echo 0)"
t1=$(match "$T/a" 44); tall=$(match "$T/a" 46)
check "time: the first second is a part ($t1), the first 1000 s the whole" \
    "$([ "${t1:-0}" -gt 0 ] && [ "$t1" -lt "$all" ] && [ "$tall" = "$all" ] && grep -qP '^vexpr\.ok\t43\ttime 0-1$' "$T/a" &&
       echo 1 || echo 0)"
sig=$(match "$T/a" 50); fnd=$(match "$T/a" 53)
check "finding: the packets the findings chip shows ($fnd = $sig)" \
    "$([ "${sig:-0}" -gt 0 ] && [ "$sig" = "$fnd" ] && echo 1 || echo 0)"
check "every packet is ip, ip6, arp, the switch's or other; other alone is a part" \
    "$([ "$(match "$T/a" 55)" = "$all" ] && [ "$(match "$T/a" 57)" -lt "$all" ] && echo 1 || echo 0)"
fv=$(match "$T/a" 61); fe=$(match "$T/a" 64); nf=$(match "$T/a" 66)
check "flow $fid: the expression keeps the packets the view's flow keeps ($fe = $fv), and not flow the rest" \
    "$([ -n "$fid" ] && [ "${fv:-0}" -gt 10 ] && [ "$fv" = "$fe" ] && [ "$((fe + nf))" = "$all" ] && echo 1 || echo 0)"
check "pinned: none, then the one pinned (seq $seq), then none again" \
    "$([ "$(match "$T/a" 68)" = "0" ] && [ "$(match "$T/a" 69)" = "1" ] &&
       rows "$T/a" 69 | awk -F'\t' -v s="${seq:-x}" '{ print ($2 == s) ? 1 : 0; exit }' | grep -q 1 &&
       [ "$(match "$T/a" 70)" = "0" ] && echo 1 || echo 0)"
check "32 terms, more words than a command has fields, compile; a 33rd is refused where it starts" \
    "$(grep -qP "^vexpr\.ok\t71\t$long\$" "$T/a" && [ "$(match "$T/a" 72)" -gt 0 ] &&
       grep -qP '^vexpr\.bad\t73\t192\tTOO MANY TERMS$' "$T/a" && echo 1 || echo 0)"
check "a bad view id, a bad sort, a tab in the expression, no expression or a bad scope is refused as a command" \
    "$([ "$(grep -cP '^error\tbadarg\t' "$T/a")" = "5" ] && ! grep -qP '^vexpr\.(ok|bad)\t7[456]\t' "$T/a" && echo 1 || echo 0)"
# (exports themselves: tests/pos_capture_export_test.sh; this folder is
# under /tmp, which a capture's folder may not be, so an export has nowhere
# to go)
check "xcount and export of the stopped capture: counted; no folder, io (a bad scope is a bad command)" \
    "$(grep -qP "^xcount\t80\t$all\t$all\t0\t0\t[1-9][0-9]*$" "$T/a" && grep -qP '^export\.fail\t81\tio$' "$T/a" &&
       ! grep -qP '^export\.fail\t82\t' "$T/a" && echo 1 || echo 0)"
check "every vexpr line has exactly its fields, and no stray byte" \
    "$(awk -F'\t' '$1 == "vexpr.ok" && NF != 3 { bad = 1 } $1 == "vexpr.bad" && NF != 4 { bad = 1 } END { print bad ? 0 : 1 }' "$T/a" |
       grep -q 1 && ! LC_ALL=C grep -P '^(vexpr|export)\.' "$T/a" | LC_ALL=C grep -qP '[\x00-\x08\x0b-\x1f\x7f-\xff]' && echo 1 || echo 0)"

# ---- AIR: expressions too; no flow table ------------------------------------------------------
{
    printf 'start air0 headers 0 all 0 air 20:250:1,6,11\n'; sleep 1.5
    printf 'stop\n'; sleep 0.3
    printf 'vexpr 1 time -\nwindow 2 tail 0 0\n'
    printf 'vexpr 3 time other\nwindow 4 tail 0 0\n'
    printf 'vexpr 5 time ip or arp or port 80\nwindow 6 tail 0 0\n'
    printf 'vexpr 7 time flow 1\nwindow 8 tail 0 0\n'
    printf 'vexpr 9 time not in and not out\nwindow 10 tail 0 0\n'
    sleep 0.3; printf 'quit\n'
} | "$HELPER" session --source synth:400:1 > "$T/air" 2>&1
aall=$(match "$T/air" 2)
check "AIR: every frame is other, none ip, arp or a port, no flow, no direction ($aall frames)" \
    "$(grep -qP '^medium\tair' "$T/air" && [ "${aall:-0}" -gt 50 ] && [ "$(match "$T/air" 4)" = "$aall" ] &&
       [ "$(match "$T/air" 6)" = "0" ] && [ "$(match "$T/air" 8)" = "0" ] && [ "$(match "$T/air" 10)" = "$aall" ] &&
       echo 1 || echo 0)"

echo "pos_capture_vexpr_test: $failed failed"
exit $((failed > 0))
