#!/bin/bash
# Reopening a saved capture (R5; docs/apps/packetshark/REOPEN.md; ADR-016
# amendment 6, accepted 2026-12-02), end to end through pos-capture, driven through pipes.
#
#   tests/pos_capture_reopen_test.sh <pos-capture> <ppc_mkfixtures> <pos-capture-testhooks>
#
# What is checked: a capture SAVE wrote reopens as a stopped capture of the
# same packets, its record read back (Ethernet HEADERS and FULL, AIR; pcapng,
# SAVE's default since EVIDENCE OUT, and classic pcap, as `save pcap` and
# every save before wrote it, with a record of schema 5 or 4), with
# the system call filter on and no interface; FLOW's seconds are the file's,
# so its peak is one second's bytes; SAVE and MARK are refused and
# neither file is changed; a capture without a record, with a record that is
# damaged, of another capture, of a newer or older schema, larger than a
# record can be, or not of this file's packets opens and says so; a capture
# that is cut short, not a capture, a link, a file with a second name, a
# folder, writable by others, larger than SAVE writes, not there, or named
# as a path is refused and nothing of it is offered; the log names no file.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
MKFIX=$(readlink -f "${2:?ppc_mkfixtures}")
HOOKS=$(readlink -f "${3:?pos-capture-testhooks}")
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
: "$MKFIX" "$HOOKS"

T=$(mktemp -d)
SV="$PWD/out/packetshark-reopen-test"
trap 'rm -rf "$T" "$SV"' EXIT
rm -rf "$SV"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0 POCKETOS_CAPTURES_DIR="$SV"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log"

# save <out> <keep> [air|-] [save line]: a capture of the synthetic source,
# saved (`save`: pcapng); prints the capture file's name
save() {
    local spec="synth0 $2 0 all 0"
    [ "${3:-}" = "air" ] && spec="air0 $2 0 all 0 air 20:250:1,6,11"
    { printf 'start %s\n' "$spec"; sleep 1.5; printf 'stop\n'; sleep 0.3; printf '%s\n' "${4:-save}"; sleep 1.5; printf 'quit\n'; } |
        "$HELPER" session --source synth:2000:1 > "$1" 2>&1
    grep -P '^saved\tdone\t' "$1" | head -1 | cut -f6
}
# reopen <out> <name> [extra commands]: the helper with no source at all
reopen() {
    local out=$1 name=$2
    shift 2
    { printf 'reopen %s\n' "$name"; sleep 1.2; for c in "$@"; do printf '%s\n' "$c"; sleep 0.3; done; printf 'quit\n'; } |
        "$HELPER" session > "$out" 2>&1
}
field() { grep -P '^reopened\t' "$1" | head -1 | cut -f"$2"; }
state_of() { grep -P '^state\t' "$1" | tail -1 | cut -f2-3; }
sums() { (cd "$SV" && sha256sum capture-* 2> /dev/null; stat -c '%n %Y %a' capture-* 2> /dev/null) | sort; }

# ---- Ethernet, HEADERS -----------------------------------------------------------------------
pcap=$(save "$T/s1" headers)
json=${pcap%.pcapng}.json
check "a capture and its record to reopen (${pcap:-none}, pcapng)" \
    "$([ -n "$pcap" ] && [ "${pcap%.pcapng}" != "$pcap" ] && [ -f "$SV/$pcap" ] && [ -f "$SV/$json" ] && echo 1 || echo 0)"
packets=$(grep -P '^saved\tdone\t' "$T/s1" | head -1 | cut -f3)
sums > "$T/before"
reopen "$T/r1" "$pcap" stats save mark 'flows 9 0 0 0 0 0 - 0 24'
check "reopen: the protocol is 22" "$(grep -qP '^hello\t22\t' "$T/r1" && echo 1 || echo 0)"
# FLOW follows a replay too; its clock is the file's, never the wall clock
check "reopen: FLOW follows the replayed file, its clock where the file ends ($(grep -P '^flows.begin\t9\t' "$T/r1" | cut -f3) flows)" \
    "$(awk -F'\t' '$1 == "flows.begin" && $2 == 9 { now = $5; total = $3 } $1 == "flows.row" { n++; if ($18 > last) last = $18 }
                  END { print (total > 0 && n > 0 && now >= last && now < 60000000) ? 1 : 0 }' "$T/r1")"
check "reopen: it ends as a stopped capture whose file ended" "$([ "$(state_of "$T/r1")" = "$(printf 'stopped\tend')" ] && echo 1 || echo 0)"
check "reopen: its record was read and is this file's (ok, schema 6, headers, Ethernet)" \
    "$([ "$(field "$T/r1" 3)" = "ok" ] && [ "$(field "$T/r1" 4)" = "6" ] && [ "$(field "$T/r1" 5)" = "headers" ] &&
       [ "$(field "$T/r1" 6)" = "ethernet" ] && [ "$(field "$T/r1" 2)" = "$pcap" ] && echo 1 || echo 0)"
seen=$(grep -P '^stats\t' "$T/r1" | tail -1 | cut -f3)
check "reopen: every packet of the file, and no more ($seen of $packets)" "$([ -n "$seen" ] && [ "$seen" = "$packets" ] && echo 1 || echo 0)"
check "reopen: the record's figures come with it (stopped by the user, a start time)" \
    "$([ "$(field "$T/r1" 16)" = "user" ] && grep -qP '^reopened\t.*\t20[0-9]{2}-[0-9]{2}-[0-9]{2}T[0-9:]{8}Z\t' "$T/r1" && echo 1 || echo 0)"
check "reopen: confined as a capture is (the system call filter, its identity)" \
    "$(grep -qP '^note\tseccomp\t' "$T/r1" && grep -qP '^note\tidentity\t' "$T/r1" && echo 1 || echo 0)"
check "reopen: SAVE is refused, the capture being saved already" "$(grep -qP '^saved\tfail\t0\t\d+\t0\treopened$' "$T/r1" && echo 1 || echo 0)"
check "reopen: MARK is refused" "$(grep -qP '^error\tstate\ta reopened capture takes no mark$' "$T/r1" && echo 1 || echo 0)"
sums > "$T/after"
check "reopen: neither file changed, moved or added to" "$(cmp -s "$T/before" "$T/after" && [ "$(ls "$SV" | wc -l)" = "2" ] && echo 1 || echo 0)"
check "reopen: the log names no file" "$(! grep -q 'capture-[0-9]' "$T/log/pos-capture.log" && grep -q 'capture: reopened ' "$T/log/pos-capture.log" && echo 1 || echo 0)"

# ---- FLOW's seconds in a replay are the file's: a peak is one second's bytes -------------------
# A replay is read far faster than it was captured. Until 2026-12-21 the
# wall clock's second took all of it, so a reopened capture's PEAK was every
# byte of the file as one second (Unit B: 70 kbit/s for 9.5 live).
pk=$({ printf 'start synth0 headers 0 all 0\n'; sleep 3.2; printf 'stop\n'; sleep 0.3; printf 'save\n'; sleep 1.5; printf 'quit\n'; } |
    "$HELPER" session --source synth:2000:1 2>&1 | tee "$T/s7" | grep -P '^saved\tdone\t' | head -1 | cut -f6)
reopen "$T/r7" "$pk"
lpeak=$(grep -P '^flow\t' "$T/s7" | tail -1 | cut -f20)
rbytes=$(grep -P '^flow\t' "$T/r7" | tail -1 | cut -f16)
rpeak=$(grep -P '^flow\t' "$T/r7" | tail -1 | cut -f20)
check "reopen: FLOW's peak is one second of the file (${rpeak:-?} bit/s; live ${lpeak:-?}; all ${rbytes:-?} B)" \
    "$([ -n "$pk" ] && [ "${rpeak:-0}" -gt 0 ] && [ "${lpeak:-0}" -gt 0 ] && [ "${rbytes:-0}" -gt 0 ] &&
       [ $((rpeak * 10)) -le $((rbytes * 8 * 6)) ] && [ $((rpeak * 2)) -ge "$lpeak" ] && [ $((rpeak * 2)) -le $((lpeak * 3)) ] &&
       echo 1 || echo 0)"
rm -f "$SV/$pk" "$SV/${pk%.pcapng}.json"

# ---- the record, every way it can be wrong: the capture opens all the same --------------------
cp "$SV/$json" "$T/json"
rec_case() { # <what> <expected status> ; the record as the caller left it
    reopen "$T/rc" "$pcap"
    check "record $1: the capture opens, and says the record is $2" \
        "$([ "$(field "$T/rc" 3)" = "$2" ] && [ "$(state_of "$T/rc")" = "$(printf 'stopped\tend')" ] &&
           [ "$(grep -P '^stats\t' "$T/rc" | tail -1 | cut -f3)" = "$packets" ] && echo 1 || echo 0)"
}
rm -f "$SV/$json"
rec_case "missing" none
check "record missing: what it knew is unknown (keep unknown, no time, no interface)" \
    "$([ "$(field "$T/rc" 5)" = "unknown" ] && [ "$(field "$T/rc" 15)" = "-" ] && [ "$(field "$T/rc" 17)" = "-" ] && echo 1 || echo 0)"
printf 'not a record' > "$SV/$json"; chmod 600 "$SV/$json"
rec_case "damaged" bad
head -c 300 "$T/json" > "$SV/$json"
rec_case "cut short" bad
sed 's/"schema_version":6/"schema_version":9/' "$T/json" > "$SV/$json"
rec_case "of a newer schema" newer
sed 's/"schema_version":6/"schema_version":5/' "$T/json" > "$SV/$json"
rec_case "of schema 5" ok
sed 's/"schema_version":6/"schema_version":4/' "$T/json" > "$SV/$json"
rec_case "of schema 4" ok
sed 's/"schema_version":6/"schema_version":3/' "$T/json" > "$SV/$json"
rec_case "of schema 3" ok
sed 's/"schema_version":6/"schema_version":2/' "$T/json" > "$SV/$json"
rec_case "of schema 2" ok
sed 's/"schema_version":6/"schema_version":1/' "$T/json" > "$SV/$json"
rec_case "of schema 1" ok
sed 's/"format":"pcapng"/"format":"pcap"/' "$T/json" > "$SV/$json"
rec_case "of schema 5 naming another format than the file's" bad
sed 's/,"format":"pcapng"//' "$T/json" > "$SV/$json"
rec_case "of schema 5 without its format" bad
sed "s/$pcap/capture-0001.pcap/" "$T/json" > "$SV/$json"
rec_case "of another capture" other
sed 's/"capture_packets":[0-9]*/"capture_packets":1/' "$T/json" > "$SV/$json"
rec_case "of other packets" mismatch
head -c 200000 /dev/zero | tr '\0' ' ' > "$SV/$json"
rec_case "larger than a record can be" toolarge
cp "$T/json" "$SV/$json"
chmod 666 "$SV/$json"
rec_case "writable by others" unreadable
chmod 600 "$SV/$json"

# ---- FULL, and AIR -------------------------------------------------------------------------------
pf=$(save "$T/s2" full)
reopen "$T/r2" "$pf"
check "FULL: reopened, and said to be FULL" "$([ "$(field "$T/r2" 3)" = "ok" ] && [ "$(field "$T/r2" 5)" = "full" ] && echo 1 || echo 0)"
pa=$(save "$T/s3" headers air)
reopen "$T/r3" "$pa"
check "AIR: reopened as AIR, its record read" \
    "$([ -n "$pa" ] && [ "$(field "$T/r3" 3)" = "ok" ] && [ "$(field "$T/r3" 6)" = "air" ] &&
       grep -qP '^medium\tair' "$T/r3" && echo 1 || echo 0)"

# ---- classic pcap: `save pcap`, and a capture saved before EVIDENCE OUT ------------------------
pc=$(save "$T/s5" headers - 'save pcap')
pcp=$(grep -P '^saved\tdone\t' "$T/s5" | head -1 | cut -f3)
reopen "$T/r5" "$pc" stats
check "classic: \`save pcap\` writes a .pcap that reopens, every packet, its record of schema 6 read ($pc)" \
    "$([ -n "$pc" ] && [ "${pc%.pcap}" != "$pc" ] && [ "$(field "$T/r5" 3)" = "ok" ] && [ "$(field "$T/r5" 4)" = "6" ] &&
       [ "$(grep -P '^stats\t' "$T/r5" | tail -1 | cut -f3)" = "$pcp" ] && echo 1 || echo 0)"
# as SAVE wrote it before: classic pcap, a record of schema 4 without `format`
sed -e 's/"schema_version":6/"schema_version":4/' -e 's/,"format":"pcap"//' "$SV/${pc%.pcap}.json" > "$T/old.json"
cat "$T/old.json" > "$SV/${pc%.pcap}.json"
reopen "$T/r6" "$pc" stats
check "classic: a capture saved before (.pcap, a record of schema 4) still reopens, its record read" \
    "$([ "$(field "$T/r6" 3)" = "ok" ] && [ "$(field "$T/r6" 4)" = "4" ] &&
       [ "$(grep -P '^stats\t' "$T/r6" | tail -1 | cut -f3)" = "$pcp" ] && echo 1 || echo 0)"
sed 's/"schema_version":4/"schema_version":5/' "$T/old.json" > "$SV/${pc%.pcap}.json"
reopen "$T/r7" "$pc"
check "classic: a record of schema 5 must name the file's format" "$([ "$(field "$T/r7" 3)" = "bad" ] && echo 1 || echo 0)"
rm -f "$SV/$pc" "$SV/${pc%.pcap}.json"

# ---- a large capture: every packet stored, none only counted (Unit B, 2026-12-02) ---------------
{ printf 'start synth0 full 0 all 0\n'; sleep 2.5; printf 'stop\n'; sleep 0.3; printf 'save\n'; sleep 4; printf 'quit\n'; } |
    "$HELPER" session --source synth:25000:1 > "$T/s4" 2>&1
pl=$(grep -P '^saved\tdone\t' "$T/s4" | head -1 | cut -f6)
plp=$(grep -P '^saved\tdone\t' "$T/s4" | head -1 | cut -f3)
reopen "$T/r4" "$pl" stats
sl=$(grep -P '^stats\t' "$T/r4" | tail -1)
check "a large capture ($plp packets): every packet read is stored, none only counted" \
    "$([ -n "$pl" ] && [ "${plp:-0}" -gt 20000 ] && [ "$(echo "$sl" | cut -f3)" = "$plp" ] &&
       [ "$(echo "$sl" | cut -f4)" = "$plp" ] && [ "$(echo "$sl" | cut -f7)" = "0" ] && echo 1 || echo 0)"

# ---- files that are refused: nothing of them is offered ----------------------------------------
refused() { # <what> <name> <code>
    reopen "$T/x" "$2"
    check "refused, $1 ($3), no packet offered" \
        "$(grep -qP "^error\t$3\t" "$T/x" && ! grep -qP '^reopened\t' "$T/x" && ! grep -qP '^state\tstopped\tend' "$T/x" && echo 1 || echo 0)"
}
cp "$SV/$pcap" "$SV/capture-20200101-000001.pcap"
truncate -s -7 "$SV/capture-20200101-000001.pcap"
reopen "$T/x" capture-20200101-000001.pcap
check "a capture cut short is rejected: badfile, never said to have been read to its end" \
    "$(grep -qP '^error\tbadfile\t' "$T/x" && ! grep -qP '^reopened\t' "$T/x" && echo 1 || echo 0)"
head -c 4000 /dev/urandom > "$SV/capture-20200101-000002.pcap"; chmod 600 "$SV/capture-20200101-000002.pcap"
refused "not a capture" capture-20200101-000002.pcap badfile
ln -s "$SV/$pcap" "$SV/capture-20200101-000003.pcap"
refused "a link" capture-20200101-000003.pcap unsafe
ln "$SV/$pf" "$SV/capture-20200101-000004.pcap"
refused "a file with a second name" capture-20200101-000004.pcap unsafe
rm -f "$SV/capture-20200101-000004.pcap"
mkdir "$SV/capture-20200101-000005.pcap"
refused "a folder" capture-20200101-000005.pcap unsafe
cp "$SV/$pcap" "$SV/capture-20200101-000006.pcap"; chmod 620 "$SV/capture-20200101-000006.pcap"
refused "writable by its group" capture-20200101-000006.pcap unsafe
truncate -s 64M "$SV/capture-20200101-000007.pcap"; chmod 600 "$SV/capture-20200101-000007.pcap"
refused "larger than SAVE writes" capture-20200101-000007.pcap toolarge
truncate -s 64M "$SV/capture-20200101-000009.pcapng"; chmod 600 "$SV/capture-20200101-000009.pcapng"
refused "larger than SAVE writes, pcapng" capture-20200101-000009.pcapng toolarge
refused "not there" capture-20200101-000008.pcap nofile
cp "$SV/$pcap" "$SV/capture-20200101-000010.pcapng"
truncate -s -7 "$SV/capture-20200101-000010.pcapng"
reopen "$T/x" capture-20200101-000010.pcapng
check "a pcapng cut short is rejected: badfile, never said to have been read to its end" \
    "$(grep -qP '^error\tbadfile\t' "$T/x" && ! grep -qP '^reopened\t' "$T/x" && echo 1 || echo 0)"
{ printf 'reopen ../../etc/passwd\n'; sleep 0.4; printf 'reopen /tmp/capture-0001.pcap\n'; sleep 0.4; printf 'quit\n'; } |
    "$HELPER" session > "$T/x" 2>&1
check "a path is never taken for a name: the command does not parse, nothing opens" \
    "$(! grep -qP '^state\tstopped' "$T/x" && ! grep -qP '^reopened\t' "$T/x" && echo 1 || echo 0)"
{ printf 'reopen %s\n' "$pcap"; sleep 1; printf 'reopen %s\n' "$pcap"; sleep 0.4; printf 'quit\n'; } | "$HELPER" session > "$T/x" 2>&1
check "one reopen a helper: a second is refused" "$(grep -qP '^error\tstate\t' "$T/x" && echo 1 || echo 0)"

echo "pos_capture_reopen_test: $failed failure(s)"
exit $((failed > 0))
