#!/bin/bash
# FLOW (protocol 12; docs/apps/packetshark/FLOW.md) end to end through
# pos-capture, driven through pipes, on the synthetic source.
#
#   tests/pos_capture_flow_test.sh <pos-capture> <pos-capture-testhooks>
#
# What is checked: what FLOW's tables take is said once at START; the flow
# totals come once a second with the other figures, and on STOP; a page of
# flows is ordered as asked (bytes, recent) and filtered as asked (TCP, UDP,
# this device's, broadcast and multicast, an address, a service, ended), at
# most 24 rows from its offset, and the total says how many match; HOLD
# leaves the flows it hid PARTIAL and is counted; a flow's detail and its
# last seconds both ways while it is tracked; the flow of a stored packet,
# and none for an ARP packet; the top talkers and the services, each share
# under the whole; a view of one flow holds exactly its packets, both ways;
# a flow the table does not hold is refused, as a view and as a question;
# AIR has no flows, and a capture whose tables could not be allocated says
# so and captures; the MIRROR fixture (synth:...:mirror, a test's option)
# fills `others`, and this device still owns its few.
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

# rows of one answer: the lines between <word>.begin <req> and <word>.end <req>
answer() { # <file> <begin word> <row word> <req>
    awk -F'\t' -v b="$2" -v r="$3" -v q="$4" '$1 == b { on = ($2 == q) } on && $1 == r { print }' "$1"
}
head_of() { grep -P "^$2\t$3\t" "$1" | tail -1; }

# ---- a capture, driven in turns -------------------------------------------------------------
mkfifo "$T/in"
"$HELPER" session --source synth:2000:1 < "$T/in" > "$T/a" 2>&1 &
hp=$!
exec 7> "$T/in"
printf 'start synth0 headers 0 all 0\n' >&7
sleep 2.6
printf 'hold 1\n' >&7
sleep 0.3
printf 'hold 0\n' >&7
sleep 1.4
printf 'flows 1 0 0 0 0 0 - 0 24\n' >&7
sleep 0.3
bulk=$(answer "$T/a" flows.begin flows.row 1 | awk -F'\t' '$9 == "198.51.100.80" { print $2; exit }')
printf 'flow 2 %s\n' "${bulk:-1}" >&7
sleep 0.3
printf 'stop\n' >&7
sleep 0.4
printf 'flows 10 0 0 0 0 0 - 0 24\nflows 11 0 6 0 0 0 - 0 24\nflows 12 3 17 0 0 0 - 0 24\n' >&7
printf 'flows 13 0 0 1 0 0 - 0 24\nflows 14 0 0 3 0 0 - 0 24\nflows 15 0 0 0 0 0 198.51.100.80 0 24\n' >&7
printf 'flows 16 0 0 0 0 7 - 0 24\nflows 17 0 0 0 2 0 - 0 24\nflows 18 0 0 0 0 0 - 5 3\n' >&7
printf 'talkers 30 0\nservices 31\n' >&7
printf 'view 40 time ff - 0 0 0 0 %s\nwindow 41 tail 47 0\n' "${bulk:-1}" >&7
printf 'view 43 time 10 - 0 0\nwindow 44 tail 0 0\n' >&7
printf 'view 50 time ff - 0 0 0 0 999999\nflow 51 999999\n' >&7
sleep 0.6
seq=$(answer "$T/a" rows.begin row 41 | head -1 | cut -f2)
arp=$(answer "$T/a" rows.begin row 44 | head -1 | cut -f2)
printf 'flowof 42 %s\nflowof 45 %s\nflowof 46 999999\n' "${seq:-1}" "${arp:-1}" >&7
sleep 0.4
printf 'quit\n' >&7
exec 7>&-
wait $hp

check "flow.bytes: what FLOW's tables take, said once at START" \
    "$([ "$(grep -cP '^note\tflow\.bytes\t[1-9][0-9]*$' "$T/a")" = "1" ] && echo 1 || echo 0)"
nflow=$(grep -cP '^flow\t' "$T/a")
last=$(grep -P '^flow\t' "$T/a" | tail -1)
check "the totals once a second while capturing and on STOP, 25 figures each ($nflow lines)" \
    "$([ "$nflow" -ge 5 ] && [ -z "$(grep -P '^flow\t' "$T/a" | awk -F'\t' 'NF != 26 || $25 != 0 || $26 != 0')" ] && echo 1 || echo 0)"
check "the totals: TCP, UDP and ICMP flows, this device's and group ones, hosts, services, names ($(echo "$last" | cut -f2-16))" \
    "$(echo "$last" | awk -F'\t' '{ print ($2 >= 20 && $5 > 0 && $6 > 0 && $7 > 0 && $9 > 0 && $11 > 0 && $13 > 5 &&
                                           $15 >= 5 && $16 > 0 && $17 > 0 && $23 >= 2) ? 1 : 0 }')"
check "HOLD is counted as a time frames passed unseen ($(echo "$last" | cut -f24))" \
    "$(echo "$last" | awk -F'\t' '{ print ($24 >= 1) ? 1 : 0 }')"

# a page
p10=$(answer "$T/a" flows.begin flows.row 10)
h10=$(head_of "$T/a" flows.begin 10)
check "flows: a page of at most 24 rows, its total and offset ($(echo "$h10" | cut -f3) flows)" \
    "$([ "$(echo "$p10" | grep -c .)" = "24" ] && [ "$(echo "$h10" | cut -f3)" -ge 24 ] && [ "$(echo "$h10" | cut -f4)" = "0" ] &&
       grep -qP '^flows.end\t10$' "$T/a" && echo 1 || echo 0)"
check "flows: ordered by bytes, most first" \
    "$(echo "$p10" | awk -F'\t' '{ b = $13 + $14; if (NR > 1 && b > prev) bad = 1; prev = b } END { print bad ? 0 : 1 }')"
check "flows: the bulk download is the busiest, HTTPS (inferred), this device's" \
    "$(echo "$p10" | head -1 | awk -F'\t' '{ print ($9 == "198.51.100.80" && $11 == 443 && $6 == 7 && $3 == 6 &&
                                                    int($5) % 2 == 1) ? 1 : 0 }')"
check "flows: TCP alone" \
    "$(answer "$T/a" flows.begin flows.row 11 | awk -F'\t' '$3 != 6 { bad = 1 } { n++ } END { print (n > 3 && !bad) ? 1 : 0 }')"
check "flows: UDP alone, the most recent first" \
    "$(answer "$T/a" flows.begin flows.row 12 | awk -F'\t' '$3 != 17 { bad = 1 } { if (NR > 1 && $18 > prev) bad = 1; prev = $18; n++ }
                                                END { print (n > 3 && !bad) ? 1 : 0 }')"
check "flows: this device's alone (its flag)" \
    "$(answer "$T/a" flows.begin flows.row 13 | awk -F'\t' 'int($5) % 2 != 1 { bad = 1 } { n++ } END { print (n > 3 && !bad) ? 1 : 0 }')"
check "flows: broadcast and multicast alone (theirs), from other stations" \
    "$(answer "$T/a" flows.begin flows.row 14 | awk -F'\t' 'int($5 / 2) % 2 != 1 { bad = 1 } $8 ~ /^192\.0\.2\.2[123]$|^2001:db8:1::23$/ { st = 1 }
                                                { n++ } END { print (n >= 2 && st && !bad) ? 1 : 0 }')"
check "flows: one address at either end" \
    "$(answer "$T/a" flows.begin flows.row 15 | awk -F'\t' '$8 != "198.51.100.80" && $9 != "198.51.100.80" { bad = 1 } { n++ }
                                                END { print (n >= 1 && !bad) ? 1 : 0 }')"
check "flows: one service (HTTPS)" \
    "$(answer "$T/a" flows.begin flows.row 16 | awk -F'\t' '$6 != 7 { bad = 1 } { n++ } END { print (n >= 3 && !bad) ? 1 : 0 }')"
check "flows: ended alone (FIN both ways, a reset, or silent)" \
    "$(answer "$T/a" flows.begin flows.row 17 | awk -F'\t' 'int($5 / 8) % 2 != 1 { bad = 1 } { n++ } END { print (n >= 1 && !bad) ? 1 : 0 }')"
check "flows: a page from its offset (3 rows from the sixth), the same order" \
    "$(h=$(head_of "$T/a" flows.begin 18); r=$(answer "$T/a" flows.begin flows.row 18 | cut -f2 | tr '\n' ' ');
       w=$(echo "$p10" | sed -n '6,8p' | cut -f2 | tr '\n' ' ');
       [ "$(echo "$h" | cut -f4)" = "5" ] && [ -n "$r" ] && [ "$r" = "$w" ] && echo 1 || echo 0)"
check "flows: HOLD left the flows it hid PARTIAL" \
    "$(echo "$p10" | awk -F'\t' 'int($5 / 16) % 2 == 1 { p++ } END { print (p > 0) ? 1 : 0 }')"

# one flow
det=$(grep -P '^flow.detail\t' "$T/a" | head -1)
check "flow: the bulk download's detail (${bulk:-none}): its row, then its evidence" \
    "$([ -n "$bulk" ] && echo "$det" | awk -F'\t' -v id="$bulk" '{ print ($2 == id && NF == 33 && $32 == "-" && $33 == 0 && $22 > 0 && $23 >= $22) ? 1 : 0 }')"
check "flow: tracked, its last seconds both ways, then its end" \
    "$(grep -P '^flow.series\t' "$T/a" | head -2 | awk -F'\t' -v id="$bulk" '$2 == id && $4 > 0 { d[$3] = 1 } END { print (d[0] && d[1]) ? 1 : 0 }')"
check "flow: answered whole, between the totals and its end" \
    "$(grep -P '^(flow|flow\.detail|flow\.series|flow\.end)\t' "$T/a" | grep -A4 -P '^flow\t' | grep -m1 -B1 -P '^flow.detail\t' | head -1 |
       grep -qP '^flow\t' && grep -qP '^flow.end\t2$' "$T/a" && echo 1 || echo 0)"

# the view of one flow
match=$(head_of "$T/a" rows.begin 41 | cut -f5)
pk=$(echo "$p10" | awk -F'\t' -v id="$bulk" '$2 == id { print $15 + $16 }')
check "view: a flow's id gives exactly its packets ($match of the flow's ${pk:-?})" \
    "$([ -n "$match" ] && [ "$match" = "$pk" ] && echo 1 || echo 0)"
check "view: both ways, and nothing else" \
    "$(answer "$T/a" rows.begin row 41 | awk -F'\t' '{ n++ } $10 == "198.51.100.80" && $11 == "192.0.2.10" { in_++ }
                                            $10 == "192.0.2.10" && $11 == "198.51.100.80" { out++ }
                                            END { print (n > 10 && in_ > 0 && out > 0 && in_ + out == n) ? 1 : 0 }')"
check "a flow the table does not hold is refused, as a view and as a question" \
    "$([ "$(grep -cP '^error\tnoflow\t' "$T/a")" = "2" ] && echo 1 || echo 0)"

# a packet's flow
check "flowof: a stored packet leads to its flow" "$(grep -qP "^flow.of\t42\t${seq:-x}\t${bulk:-x}$" "$T/a" && echo 1 || echo 0)"
check "flowof: an ARP packet is in no flow, nor a packet never stored" \
    "$(grep -qP "^flow.of\t45\t${arp:-x}\t0$" "$T/a" && grep -qP '^flow.of\t46\t999999\t0$' "$T/a" && echo 1 || echo 0)"

# talkers and services
tk=$(answer "$T/a" talk.begin talk.row 30)
check "talkers: at most 16, by bytes, this device among them, flagged ($(head_of "$T/a" talk.begin 30 | cut -f3) addresses)" \
    "$(echo "$tk" | awk -F'\t' '{ b = $5 + $6; if (NR > 1 && b > prev) bad = 1; prev = b; n++ }
                                $2 == "192.0.2.10" && int($3) % 2 == 1 { me = 1 }
                                END { print (n >= 5 && n <= 16 && me && !bad) ? 1 : 0 }')"
sv=$(answer "$T/a" svc.begin svc.row 31)
check "services: by bytes, HTTPS and DNS among them, the shares under the whole" \
    "$(echo "$sv" | awk -F'\t' '{ if (NR > 1 && $3 > prev) bad = 1; prev = $3; s += $6; n++ } $2 == 7 { h = 1 } $2 == 9 { d = 1 }
                                END { print (n >= 5 && h && d && s <= 1000 && s >= 980 && !bad) ? 1 : 0 }')"
check "no FLOW line carries a tab inside a field or a stray byte" \
    "$(LC_ALL=C grep -P '^(flow|flows|talk|svc)[.\t]' "$T/a" | LC_ALL=C grep -qP '[\x00-\x08\x0b-\x1f\x7f-\xff]' && echo 0 || echo 1)"

# ---- AIR has no flows; without its tables a capture says so ------------------------------------
{
    printf 'start air0 headers 0 all 0 air 20:250:1,6,11\n'; sleep 1.5
    printf 'flows 1 0 0 0 0 0 - 0 24\nflow 2 1\nflowof 3 1\ntalkers 4 0\nservices 5\n'; sleep 0.2
    printf 'view 6 time ff - 0 0 0 0 1\nstop\n'; sleep 0.3; printf 'quit\n'
} | "$HELPER" session --source synth:400:1 > "$T/air" 2>&1
check "AIR: no flows, no totals, nothing said of FLOW's tables; each question is told why" \
    "$(grep -qP '^medium\tair' "$T/air" && ! grep -qP '^(flow|flows\.begin|talk\.begin|svc\.begin)\t' "$T/air" &&
       ! grep -qP '^note\tflow\.bytes' "$T/air" &&
       [ "$(grep -cP '^error\tstate\tan AIR capture has no flows$' "$T/air")" = "5" ] &&
       grep -qP '^error\tnoflow\t' "$T/air" && echo 1 || echo 0)"
{
    printf 'flows 1 0 0 0 0 0 - 0 24\nview 2 time ff - 0 0 0 0 1\n'; sleep 0.2
    printf 'start synth0 headers 0 all 0\n'; sleep 1.2
    printf 'flows 3 0 0 0 0 0 - 0 24\n'; sleep 0.2
    printf 'stop\n'; sleep 0.2; printf 'quit\n'
} | POS_CAPTURE_TEST_NO_ANALYZER=flow "$HOOKS" session --source synth:400:1 > "$T/none" 2>&1
check "before START: nothing has been captured, and no flow to view" \
    "$(grep -qP '^error\tstate\tnothing has been captured$' "$T/none" && grep -qP '^error\tnoflow\t' "$T/none" && echo 1 || echo 0)"
check "without FLOW's tables: the capture runs, says it follows no flows, and sends no totals" \
    "$(grep -qP '^state\tcapturing' "$T/none" && grep -qP '^state\tstopped' "$T/none" &&
       grep -qP '^error\tstate\tflows are not followed in this capture$' "$T/none" && ! grep -qP '^flow\t' "$T/none" &&
       grep -qP '^diag\t' "$T/none" && echo 1 || echo 0)"

# ---- MIRROR: what a mirror port would deliver (a fixture) -----------------------------------------
{
    printf 'start synth0 headers 0 all 0\n'; sleep 2.5
    printf 'stop\n'; sleep 0.3
    printf 'flows 1 0 0 2 0 0 - 0 24\nflows 2 0 0 1 0 0 - 0 24\n'; sleep 0.3
    printf 'quit\n'
} | "$HELPER" session --source synth:2000:1:mirror > "$T/m" 2>&1
ml=$(grep -P '^flow\t' "$T/m" | tail -1)
check "mirror: most flows are between other stations, and this device still owns a few ($(echo "$ml" | cut -f9,10) own, others)" \
    "$(echo "$ml" | awk -F'\t' '{ print ($10 > 3 * $9 && $9 >= 2) ? 1 : 0 }')"
check "mirror: OTHERS lists them, none this device's" \
    "$(answer "$T/m" flows.begin flows.row 1 | awk -F'\t' 'int($5) % 2 == 1 || int($5 / 2) % 2 == 1 { bad = 1 } { n++ }
                                               END { print (n >= 10 && !bad) ? 1 : 0 }')"
check "mirror: this device's own are its SSH and NTP, from its own address" \
    "$(answer "$T/m" flows.begin flows.row 2 | awk -F'\t' '$8 == "192.0.2.250" && ($11 == 22 || $11 == 123) { n++ } $8 != "192.0.2.250" { bad = 1 }
                                               END { print (n >= 2 && !bad) ? 1 : 0 }')"
check "mirror: an unknown source option is still refused" \
    "$(printf 'start synth0 headers 0 all 0\nquit\n' | "$HELPER" session --source synth:200:1:mirrors 2>&1 | grep -qP '^error\t' && echo 1 || echo 0)"

echo "pos_capture_flow_test: $failed failure(s)"
exit $((failed > 0))
