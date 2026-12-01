#!/bin/bash
# The session record SAVE writes beside a capture (R1.0; ppc_report.h;
# docs/apps/packetshark/SESSION_RECORD.md; ADR-016 amendment 5, proposed),
# end to end through pos-capture, driven through pipes.
#
#   tests/pos_capture_record_test.sh <pos-capture> <ppc_mkfixtures> <pos-capture-testhooks>
#
# What is checked: SAVE writes the .pcap and a .json of the same name, both
# 0600, the record announced before the capture's `saved done`; the record
# is JSON of the schema, names its capture, its packet count and size; every
# evidence reference is consistent with the file (a packet in the file has a
# frame number inside it and, when nothing expired, exactly its place; a
# packet gone has none); a capture whose buffer turned says what expired; an
# AIR record holds no real station address and never a probed name; under HEADERS
# no network name, its pseudonym being the one the saved file carries, and
# under FULL the names, as its file has them (amendment 5); an
# empty capture saves nothing and writes no record; a save cut short by quit
# leaves no file and no part file, and one killed outright leaves no record
# without its capture; a record that cannot be written (a full disk, an I/O
# error) costs the capture nothing and leaves nothing of itself; two saves
# make two pairs; the log names neither file.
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

if ! command -v python3 > /dev/null 2>&1; then
    echo "FAIL python3 is needed to read the records"
    exit 1
fi
T=$(mktemp -d)
SV="$PWD/out/packetshark-record-test"
trap 'rm -rf "$T" "$SV"' EXIT
rm -rf "$SV"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log"
"$MKFIX" "$T/fx" > /dev/null 2>&1 || mkdir -p "$T/fx"

# The reader: is it the schema, and does every reference agree with the file.
cat > "$T/read.py" << 'EOF'
import json, struct, sys
rec, pcap, mode = sys.argv[1], sys.argv[2], sys.argv[3]
r = json.load(open(rec))
data = open(pcap, 'rb').read()
# the classic pcap's records
frames, off = 0, 24
while off + 16 <= len(data):
    caplen = struct.unpack('<I', data[off + 8:off + 12])[0]
    off += 16 + caplen
    frames += 1
out = []
def say(k, v): out.append('%s=%s' % (k, v))
say('schema', '%s/%d' % (r['schema'], r['schema_version']))
say('capture_file', r['session']['capture_file'])
say('record_file', r['session']['record_file'])
say('packets_ok', int(r['session']['capture_packets'] == frames))
say('bytes_ok', int(r['session']['capture_bytes'] == len(data)))
say('medium', r['capture']['medium'])
say('keep', r['capture']['keep'])
b = r['packets']['buffer']
refs = []
def walk(x):
    if isinstance(x, dict):
        if set(x.keys()) == {'packet', 'state', 'frame'}:
            refs.append(x)
        for v in x.values():
            walk(v)
    elif isinstance(x, list):
        for v in x:
            walk(v)
walk(r)
bad = 0
exact = b['records_expired'] == 0 and b['bytes_expired'] == 0
for x in refs:
    if x['state'] == 'in_file':
        if not (1 <= x['frame'] <= frames) or x['packet'] < b['first_packet']:
            bad += 1
        elif exact and x['frame'] != x['packet'] - b['first_packet'] + 1:
            bad += 1
    elif x['state'] == 'expired':
        if x['frame'] is not None or x['packet'] >= b['first_packet'] and b['first_packet'] > 0:
            bad += 1
    elif x['state'] == 'not_in_file':
        if x['frame'] is not None or x['packet'] < b['first_packet']:
            bad += 1
    else:
        bad += 1
say('refs', len(refs))
say('refs_bad', bad)
say('states', ','.join(sorted(set(x['state'] for x in refs))))
say('records_expired', b['records_expired'])
say('limitations', ','.join(r['limitations']))
say('marks', r['marks']['total'] if r['marks'] else 'null')
say('findings', len(r['findings']))
if r['air']:
    aps = r['air']['access_points']['items']
    ps = [a['ssid']['pseudonym'] for a in aps if a['ssid']['pseudonym']]
    say('pseudonyms', len(ps))
    say('pseudonyms_in_file', sum(1 for p in ps if p.encode() in data))
    say('stations', r['air']['stations']['total'])
    say('stations_pseudo', int(all(s['pseudonym'].startswith('0e:') for s in r['air']['stations']['items'])))
print('\n'.join(out))
EOF
field() { grep "^$1=" "$2" | head -1 | cut -d= -f2-; }
real_sta() { grep -cE '(00|9a):1b:5e:70:00:1[0-9a-f]' "$1"; }

# ---- Ethernet: a capture, a mark, SAVE ----------------------------------------------------
{
    printf 'start synth0 headers 0 all 0\n'; sleep 6.2 # past the DNS wait (5 s)
    printf 'mark\n'; sleep 0.6
    printf 'stop\n'; sleep 0.3
    printf 'save\n'; sleep 1.5
    printf 'save\n'; sleep 1.5
    printf 'quit\n'
} | POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:2000:1 > "$T/e1" 2>&1
pcap=$(grep -P '^saved\tdone\t' "$T/e1" | head -1 | cut -f6)
rec=$(grep -P '^record\tdone\t' "$T/e1" | head -1 | cut -f4)
check "SAVE: the record is announced, named after the capture (${rec:-none} beside ${pcap:-none})" \
    "$([ -n "$pcap" ] && [ "$rec" = "${pcap%.pcap}.json" ] && echo 1 || echo 0)"
check "SAVE: the record line comes just before saved done" \
    "$(grep -P '^(record|saved\tdone)\t' "$T/e1" | head -2 | cut -f1 | tr '\n' ' ' | grep -qx 'record saved ' && echo 1 || echo 0)"
check "SAVE: both files are there, 0600, and no part file" \
    "$([ -f "$SV/$pcap" ] && [ -f "$SV/$rec" ] && [ "$(stat -c %a "$SV/$rec")" = "600" ] &&
       [ "$(stat -c %a "$SV/$pcap")" = "600" ] && [ -z "$(find "$SV" -name '*.part' | head -1)" ] && echo 1 || echo 0)"
check "SAVE: the record's size is what the line says" \
    "$([ "$(grep -P '^record\tdone\t' "$T/e1" | head -1 | cut -f3)" = "$(stat -c %s "$SV/$rec" 2> /dev/null)" ] && echo 1 || echo 0)"
python3 -I "$T/read.py" "$SV/$rec" "$SV/$pcap" eth > "$T/r1" 2>&1
check "ethernet: the record is JSON of the schema" \
    "$([ "$(field schema "$T/r1")" = "doors.packetshark.session/1" ] && echo 1 || echo 0)"
check "ethernet: it names its capture and record, with the capture's packet count and size" \
    "$([ "$(field capture_file "$T/r1")" = "$pcap" ] && [ "$(field record_file "$T/r1")" = "$rec" ] &&
       [ "$(field packets_ok "$T/r1")" = "1" ] && [ "$(field bytes_ok "$T/r1")" = "1" ] && echo 1 || echo 0)"
check "ethernet: every reference agrees with the file, each in_file one at its exact frame ($(field refs "$T/r1") refs)" \
    "$([ "$(field refs "$T/r1")" -gt 10 ] 2> /dev/null && [ "$(field refs_bad "$T/r1")" = "0" ] && echo 1 || echo 0)"
check "ethernet: the mark and the findings are in it ($(field findings "$T/r1") findings)" \
    "$([ "$(field marks "$T/r1")" = "1" ] && [ "$(field findings "$T/r1")" -ge 6 ] 2> /dev/null && echo 1 || echo 0)"
check "ethernet: a replayed source is said to be one" "$(field limitations "$T/r1" | grep -q replayed_source && echo 1 || echo 0)"
pcaps=$(grep -cP '^saved\tdone\t' "$T/e1")
recs=$(find "$SV" -maxdepth 1 -name 'capture-*.json' | wc -l)
check "two saves, two pairs" "$([ "$pcaps" = "2" ] && [ "$recs" = "2" ] && echo 1 || echo 0)"
check "the log names neither file and says a record was written" \
    "$(grep -q 'capture: session record of [0-9]* B' "$T/log/pos-capture.log" &&
       ! grep -q 'capture-[0-9]' "$T/log/pos-capture.log" && echo 1 || echo 0)"
rm -rf "$SV"

# ---- the buffer turned: what expired is said, and never placed in the file ---------------------
{
    printf 'start synth0 headers 0 all 0\n'; sleep 4.5
    printf 'mark\nstop\n'; sleep 0.3
    printf 'save\n'; sleep 4
    printf 'quit\n'
} | POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:25000:2 > "$T/e2" 2>&1
pcap=$(grep -P '^saved\tdone\t' "$T/e2" | head -1 | cut -f6)
rec=$(grep -P '^record\tdone\t' "$T/e2" | head -1 | cut -f4)
python3 -I "$T/read.py" "$SV/$rec" "$SV/$pcap" eth > "$T/r2" 2>&1
check "expiry: packets left the buffer and the record says so ($(field records_expired "$T/r2") expired)" \
    "$([ "$(field records_expired "$T/r2")" -gt 0 ] 2> /dev/null &&
       field limitations "$T/r2" | grep -q packets_expired && echo 1 || echo 0)"
check "expiry: every reference still agrees with the file ($(field states "$T/r2"))" \
    "$([ -n "$rec" ] && [ "$(field refs_bad "$T/r2")" = "0" ] && [ "$(field packets_ok "$T/r2")" = "1" ] && echo 1 || echo 0)"
rm -rf "$SV"

# ---- AIR: no name, no real address, the file's own pseudonyms --------------------------------
for keep in headers full; do
    {
        printf 'start air0 %s 0 all 0 air 20:250:1,6,11\n' "$keep"; sleep 3
        printf 'mark\n'; sleep 0.3
        printf 'stop\n'; sleep 0.3
        printf 'save\n'; sleep 2
        printf 'quit\n'
    } | POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:2000:1 > "$T/a-$keep" 2>&1
    pcap=$(grep -P '^saved\tdone\t' "$T/a-$keep" | head -1 | cut -f6)
    rec=$(grep -P '^record\tdone\t' "$T/a-$keep" | head -1 | cut -f4)
    python3 -I "$T/read.py" "$SV/$rec" "$SV/$pcap" air > "$T/ra-$keep" 2>&1
    check "air $keep: a record of the AIR capture" \
        "$([ -n "$rec" ] && [ "$(field medium "$T/ra-$keep")" = "air" ] && [ "$(field keep "$T/ra-$keep")" = "$keep" ] &&
           [ "$(field refs_bad "$T/ra-$keep")" = "0" ] && echo 1 || echo 0)"
    check "air $keep: never a probed network name in the record" \
        "$(! grep -q 'HOME-NETWORK' "$SV/$rec" && echo 1 || echo 0)"
    check "air $keep: no real station address in the record" "$([ "$(real_sta "$SV/$rec")" = "0" ] && echo 1 || echo 0)"
    check "air $keep: stations by pseudonym ($(field stations "$T/ra-$keep"))" \
        "$([ "$(field stations "$T/ra-$keep")" = "12" ] && [ "$(field stations_pseudo "$T/ra-$keep")" = "1" ] && echo 1 || echo 0)"
    if [ "$keep" = "headers" ]; then
        check "air headers: no network name in the record" \
            "$(! grep -q -e 'DOORS-LAB' -e 'Cafe Guest' "$SV/$rec" && echo 1 || echo 0)"
        check "air headers: each name's pseudonym is the one the saved file carries ($(field pseudonyms_in_file "$T/ra-$keep") of $(field pseudonyms "$T/ra-$keep"))" \
            "$([ "$(field pseudonyms "$T/ra-$keep")" -gt 0 ] 2> /dev/null &&
               [ "$(field pseudonyms_in_file "$T/ra-$keep")" = "$(field pseudonyms "$T/ra-$keep")" ] && echo 1 || echo 0)"
    else
        check "air full: the record names networks as its FULL file does (amendment 5, owner 2026-12-01)" \
            "$(grep -q 'DOORS-LAB' "$SV/$pcap" && grep -q '"name":"DOORS-LAB"' "$SV/$rec" &&
               grep -q '"network_names":"names"' "$SV/$rec" && echo 1 || echo 0)"
    fi
    rm -rf "$SV"
done

# ---- an empty capture saves nothing and writes no record -----------------------------------
: > "$T/empty.pcap"
printf '\xd4\xc3\xb2\xa1\x02\x00\x04\x00\x00\x00\x00\x00\x00\x00\x00\x00\xff\xff\x00\x00\x01\x00\x00\x00' > "$T/empty.pcap"
{
    printf 'start file0 headers 0 all 0\n'; sleep 0.5
    printf 'stop\nsave\n'; sleep 0.5
    printf 'quit\n'
} | POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source "file:$T/empty.pcap" > "$T/e3" 2>&1
check "empty: nothing to save, no record" \
    "$(grep -qP '^saved\tfail\t0\t0\t0\tempty$' "$T/e3" && ! grep -qP '^record\t' "$T/e3" &&
       [ -z "$(find "$SV" -name 'capture-*' 2> /dev/null | head -1)" ] && echo 1 || echo 0)"

# ---- interrupted: quit mid-save, and kill -9 ------------------------------------------------
{ printf 'start synth0 headers 0 all 0\n'; sleep 1.5; printf 'stop\nsave\n'; printf 'quit\n'; } |
    POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:25000:1 > "$T/e4" 2>&1
check "quit mid-save: no capture, no record, no part file" \
    "$(! grep -qP '^saved\tdone\t' "$T/e4" && [ -z "$(find "$SV" -name 'capture-*' -o -name '*.part' | head -1)" ] &&
       echo 1 || echo 0)"
rm -rf "$SV"
mkfifo "$T/cmd"
POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:25000:1 < "$T/cmd" > "$T/e5" 2>&1 &
hp=$!
exec 7> "$T/cmd"
printf 'start synth0 headers 0 all 0\n' >&7; sleep 2
printf 'stop\nsave\n' >&7
for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    grep -qP '^saved\trun\t[1-9]' "$T/e5" && break
    sleep 0.05
done
kill -9 "$hp" 2> /dev/null
wait "$hp" 2> /dev/null
exec 7>&-
orphan=0
for j in $(find "$SV" -maxdepth 1 -name 'capture-*.json' 2> /dev/null); do
    [ -f "${j%.json}.pcap" ] || orphan=1
done
check "killed mid-save: no record without its capture, nothing under a final name half-written" \
    "$([ "$orphan" = "0" ] && [ -z "$(find "$SV" -maxdepth 1 -name 'capture-*.pcap' 2> /dev/null | head -1)" ] && echo 1 || echo 0)"
rm -rf "$SV"

# ---- a record that cannot be written costs the capture nothing --------------------------------
for why in nospace io; do
    {
        printf 'start synth0 headers 0 all 0\n'; sleep 1
        printf 'stop\nsave\n'; sleep 1.5
        printf 'quit\n'
    } | POCKETOS_CAPTURES_DIR="$SV" POS_CAPTURE_TEST_RECORD_FAIL=$why "$HOOKS" session --source synth:2000:1 > "$T/f-$why" 2>&1
    pcap=$(grep -P '^saved\tdone\t' "$T/f-$why" | head -1 | cut -f6)
    check "record $why: the capture is saved, the record is said not to be, and nothing of it is left" \
        "$([ -n "$pcap" ] && [ -f "$SV/$pcap" ] && grep -qP "^record\tfail\t0\t$why\$" "$T/f-$why" &&
           [ -z "$(find "$SV" -name '*.json' -o -name '*.part' | head -1)" ] && echo 1 || echo 0)"
    rm -rf "$SV"
done

echo "pos_capture_record_test: $failed failure(s)"
exit $((failed > 0))
