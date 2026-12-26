#!/bin/bash
# The session record SAVE writes beside a capture (R1.0; ppc_report.h;
# docs/apps/packetshark/SESSION_RECORD.md; ADR-016 amendment 5, proposed),
# end to end through pos-capture, driven through pipes.
#
#   tests/pos_capture_record_test.sh <pos-capture> <ppc_mkfixtures> <pos-capture-testhooks>
#
# What is checked: SAVE writes the capture (.pcapng by default, .pcap when
# `save pcap` asks; EVIDENCE OUT) and a .json of the same name, both
# 0600, the record announced before the capture's `saved done`, schema 5
# naming the capture's format; the record
# is JSON of the schema, names its capture, its packet count and size; every
# evidence reference is consistent with the file (a packet in the file has a
# frame number inside it and, when nothing expired, exactly its place; a
# packet gone has none); a capture whose buffer turned says what expired; an
# AIR record holds no real station address and never a probed name; under HEADERS
# no network name, its pseudonym being the one the saved file carries, and
# under FULL the names, as its file has them (amendment 5); FLOW's object
# (schema 4): its top flows, talkers and services, each flow's evidence
# among the references that agree with the file, and no name a DNS answer
# gave; AIR has none; an
# empty capture saves nothing and writes no record; a save cut short by quit
# leaves no file and no part file, and one killed outright leaves no record
# without its capture; a record that cannot be written (a full disk, an I/O
# error) costs the capture nothing and leaves nothing of itself; two saves
# make two pairs; the log names neither file.
#
# R3: the record says where losses are counted; a sync that fails (the
# capture's, the record's, the folder's) and a disk that fills while the
# capture is written each keep the pairing and the failure rules (a failed
# save leaves nothing, a failed record costs the capture nothing); START
# removes abandoned part files and nothing else: not a recent one, a link, a
# folder, a file with a second name, a name the helper does not make, a
# capture or a record, nor one dated in the future; what a helper killed
# mid-save left is removed once abandoned.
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
frames = 0
if data[:4] == b'\x0a\x0d\x0d\x0a':
    # pcapng (EVIDENCE OUT): its Enhanced Packet Blocks, each a frame
    off = 0
    while off + 12 <= len(data):
        btype, blen = struct.unpack('<II', data[off:off + 8])
        if blen < 12 or off + blen > len(data):
            frames = -1
            break
        if btype == 6:
            frames += 1
        off += blen
else:
    # the classic pcap's records
    off = 24
    while off + 16 <= len(data):
        caplen = struct.unpack('<I', data[off + 8:off + 12])[0]
        off += 16 + caplen
        frames += 1
out = []
def say(k, v): out.append('%s=%s' % (k, v))
say('schema', '%s/%d' % (r['schema'], r['schema_version']))
say('capture_file', r['session']['capture_file'])
say('record_file', r['session']['record_file'])
say('format', r['capture'].get('format'))
say('capture_format', r['session']['capture_format'])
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
say('loss_at', r['coverage']['loss_counted_at'])
say('not_counted', ','.join(r['coverage']['losses_not_counted']))
say('marks', r['marks']['total'] if r['marks'] else 'null')
say('findings', len(r['findings']))
# FLOW (schema 4): its top flows' evidence is among the references walked above
if r.get('flows'):
    f = r['flows']
    frefs = []
    def fwalk(x):
        if isinstance(x, dict):
            if set(x.keys()) == {'packet', 'state', 'frame'}:
                frefs.append(x)
            for v in x.values():
                fwalk(v)
        elif isinstance(x, list):
            for v in x:
                fwalk(v)
    fwalk(f)
    say('flows', f['totals']['flows'])
    say('flows_listed', f['top']['listed'])
    say('flows_refs', len(frefs))
    say('flows_refs_in_file', sum(1 for x in frefs if x['state'] == 'in_file'))
    say('flows_inferred', int(all(i['service']['inferred'] is True for i in f['top']['items'])))
    say('flows_named_keys', sum(1 for i in f['top']['items'] for k in i if 'name' in k) +
        sum(1 for i in f['talkers']['items'] for k in i if 'name' in k))
    say('talkers', f['talkers']['listed'])
    say('services', len(f['services']))
else:
    say('flows', 'null')
say('flow_names', r['privacy'].get('flow_names'))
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
    printf 'save pcap\n'; sleep 1.5
    printf 'quit\n'
} | POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:2000:1 > "$T/e1" 2>&1
pcap=$(grep -P '^saved\tdone\t' "$T/e1" | head -1 | cut -f6)
rec=$(grep -P '^record\tdone\t' "$T/e1" | head -1 | cut -f4)
check "SAVE: the record is announced, named after the capture (${rec:-none} beside ${pcap:-none})" \
    "$([ -n "$pcap" ] && [ "$rec" = "${pcap%.pcapng}.json" ] && echo 1 || echo 0)"
check "SAVE: a bare save writes pcapng (EVIDENCE OUT)" "$(echo "$pcap" | grep -qE '^capture-[0-9-]+\.pcapng$' && echo 1 || echo 0)"
check "SAVE: the record line comes just before saved done" \
    "$(grep -P '^(record|saved\tdone)\t' "$T/e1" | head -2 | cut -f1 | tr '\n' ' ' | grep -qx 'record saved ' && echo 1 || echo 0)"
check "SAVE: both files are there, 0600, and no part file" \
    "$([ -f "$SV/$pcap" ] && [ -f "$SV/$rec" ] && [ "$(stat -c %a "$SV/$rec")" = "600" ] &&
       [ "$(stat -c %a "$SV/$pcap")" = "600" ] && [ -z "$(find "$SV" -name '*.part' | head -1)" ] && echo 1 || echo 0)"
check "SAVE: the record's size is what the line says" \
    "$([ "$(grep -P '^record\tdone\t' "$T/e1" | head -1 | cut -f3)" = "$(stat -c %s "$SV/$rec" 2> /dev/null)" ] && echo 1 || echo 0)"
python3 -I "$T/read.py" "$SV/$rec" "$SV/$pcap" eth > "$T/r1" 2>&1
check "ethernet: the record is JSON of the schema" \
    "$([ "$(field schema "$T/r1")" = "doors.packetshark.session/5" ] && echo 1 || echo 0)"
check "ethernet: schema 5 names the capture's format: pcapng" \
    "$([ "$(field format "$T/r1")" = "pcapng" ] && [ "$(field capture_format "$T/r1")" = "pcapng-ethernet" ] && echo 1 || echo 0)"
check "ethernet: FLOW's object: the top flows, each service inferred, talkers, services ($(field flows "$T/r1") flows)" \
    "$([ "$(field flows_listed "$T/r1")" = "32" ] && [ "$(field flows_inferred "$T/r1")" = "1" ] &&
       [ "$(field talkers "$T/r1")" = "16" ] && [ "$(field services "$T/r1")" -ge 5 ] 2> /dev/null && echo 1 || echo 0)"
check "ethernet: its evidence references agree with the file like every other ($(field flows_refs "$T/r1") refs, $(field flows_refs_in_file "$T/r1") in the file)" \
    "$([ "$(field flows_refs "$T/r1")" -ge 64 ] 2> /dev/null && [ "$(field flows_refs_in_file "$T/r1")" -gt 0 ] 2> /dev/null &&
       [ "$(field refs_bad "$T/r1")" = "0" ] && echo 1 || echo 0)"
check "ethernet: no name a DNS answer gave, no name key in a flow or a talker, and the record says so" \
    "$(! grep -q -e 'www\.example\.net' -e 'api\.example\.net' "$SV/$rec" && [ "$(field flows_named_keys "$T/r1")" = "0" ] &&
       [ "$(field flow_names "$T/r1")" = "withheld" ] && echo 1 || echo 0)"
check "ethernet: it names its capture and record, with the capture's packet count and size" \
    "$([ "$(field capture_file "$T/r1")" = "$pcap" ] && [ "$(field record_file "$T/r1")" = "$rec" ] &&
       [ "$(field packets_ok "$T/r1")" = "1" ] && [ "$(field bytes_ok "$T/r1")" = "1" ] && echo 1 || echo 0)"
check "ethernet: every reference agrees with the file, each in_file one at its exact frame ($(field refs "$T/r1") refs)" \
    "$([ "$(field refs "$T/r1")" -gt 10 ] 2> /dev/null && [ "$(field refs_bad "$T/r1")" = "0" ] && echo 1 || echo 0)"
check "ethernet: the mark and the findings are in it ($(field findings "$T/r1") findings)" \
    "$([ "$(field marks "$T/r1")" = "1" ] && [ "$(field findings "$T/r1")" -ge 6 ] 2> /dev/null && echo 1 || echo 0)"
check "ethernet: a replayed source is said to be one" "$(field limitations "$T/r1" | grep -q replayed_source && echo 1 || echo 0)"
check "ethernet: a replay counts losses nowhere and names no place it could not count (R3)" \
    "$([ "$(field loss_at "$T/r1")" = "None" ] && [ -z "$(field not_counted "$T/r1")" ] &&
       ! field limitations "$T/r1" | grep -q losses_before_capture_not_counted &&
       ! grep -qi 'every' "$SV/$rec" && echo 1 || echo 0)"
check "ethernet: the folder is 0700 (R3: privacy)" "$([ "$(stat -c %a "$SV")" = "700" ] && echo 1 || echo 0)"
pcaps=$(grep -cP '^saved\tdone\t' "$T/e1")
recs=$(find "$SV" -maxdepth 1 -name 'capture-*.json' | wc -l)
check "two saves, two pairs" "$([ "$pcaps" = "2" ] && [ "$recs" = "2" ] && echo 1 || echo 0)"
pcap2=$(grep -P '^saved\tdone\t' "$T/e1" | sed -n 2p | cut -f6)
rec2=$(grep -P '^record\tdone\t' "$T/e1" | sed -n 2p | cut -f4)
python3 -I "$T/read.py" "$SV/$rec2" "$SV/$pcap2" eth > "$T/r1b" 2>&1
check "save pcap: a classic capture under its own stem ($pcap2), and its record says pcap" \
    "$(echo "$pcap2" | grep -qE '^capture-[0-9-]+\.pcap$' && [ "${pcap2%.pcap}" != "${pcap%.pcapng}" ] &&
       [ "$rec2" = "${pcap2%.pcap}.json" ] && [ "$(field format "$T/r1b")" = "pcap" ] &&
       [ "$(field capture_format "$T/r1b")" = "pcap-ethernet" ] && [ "$(field packets_ok "$T/r1b")" = "1" ] &&
       [ "$(field bytes_ok "$T/r1b")" = "1" ] && [ "$(field refs_bad "$T/r1b")" = "0" ] && echo 1 || echo 0)"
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
    check "air $keep: a record of the AIR capture, which has no flows" \
        "$([ -n "$rec" ] && [ "$(field medium "$T/ra-$keep")" = "air" ] && [ "$(field keep "$T/ra-$keep")" = "$keep" ] &&
           [ "$(field refs_bad "$T/ra-$keep")" = "0" ] && [ "$(field flows "$T/ra-$keep")" = "null" ] && echo 1 || echo 0)"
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
    [ -f "${j%.json}.pcapng" ] || [ -f "${j%.json}.pcap" ] || orphan=1
done
# The kill may land before the save publishes anything, between its
# renames, or after it is done: R3's guarantee is that a crash leaves parts
# only, the capture with its record's part, or the whole pair - never a
# record without its capture, never a capture under its final name that is
# not whole. Check that, not the timing (on a fast host the save of these
# 50,000 packets can be done before the kill lands).
whole=1
for p in $(find "$SV" -maxdepth 1 -name 'capture-*.pcap*' 2> /dev/null); do
    want=$(grep -P '^saved\tdone\t' "$T/e5" | tail -1 | cut -f3)
    got=$("$HELPER" decode "$p" --keep full 2> /dev/null | tail -1)
    case "$got" in
    "# frames="*) [ -z "$want" ] || echo "$got" | grep -q "^# frames=$want " || whole=0 ;;
    *) whole=0 ;;
    esac
done
check "killed mid-save: no record without its capture, and a capture under its final name is whole" \
    "$([ "$orphan" = "0" ] && [ "$whole" = "1" ] && echo 1 || echo 0)"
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


# ---- R3: a sync that fails, a disk that fills ----------------------------------------------
save_run() { # <out> [env...]
    local out=$1
    shift
    {
        printf 'start synth0 headers 0 all 0\n'; sleep 1
        printf 'stop\nsave\n'; sleep 1.5
        printf 'quit\n'
    } | env POCKETOS_CAPTURES_DIR="$SV" "$@" "$HOOKS" session --source synth:2000:1 > "$out" 2>&1
}
nothing_left() { [ -z "$(find "$SV" -mindepth 1 -name 'capture-*' -o -mindepth 1 -name '.*.part' | head -1)" ]; }
save_run "$T/s-cap" POS_CAPTURE_TEST_SYNC_FAIL=capture
check "sync of the capture fails: SAVE fails, no record line, nothing left" \
    "$(grep -qP '^saved\tfail\t0\t[0-9]+\t0\tio$' "$T/s-cap" && ! grep -qP '^record\t' "$T/s-cap" && nothing_left && echo 1 || echo 0)"
rm -rf "$SV"
save_run "$T/s-rec" POS_CAPTURE_TEST_SYNC_FAIL=record
pcap=$(grep -P '^saved\tdone\t' "$T/s-rec" | head -1 | cut -f6)
check "sync of the record fails: the capture is saved, the record said not written, no record or part left" \
    "$([ -n "$pcap" ] && [ -f "$SV/$pcap" ] && grep -qP '^record\tfail\t0\tio$' "$T/s-rec" &&
       [ -z "$(find "$SV" -name '*.json' -o -name '*.part' | head -1)" ] && echo 1 || echo 0)"
rm -rf "$SV"
save_run "$T/s-dir" POS_CAPTURE_TEST_SYNC_FAIL=folder
check "sync of the folder fails: SAVE fails and what was published is taken back, nothing left" \
    "$(grep -qP '^saved\tfail\t0\t[0-9]+\t0\tio$' "$T/s-dir" && ! grep -qP '^saved\tdone\t' "$T/s-dir" && nothing_left && echo 1 || echo 0)"
rm -rf "$SV"
save_run "$T/s-full" POS_CAPTURE_TEST_CAPTURE_FAIL=nospace
check "the disk fills while the capture is written: SAVE fails as nospace, nothing left" \
    "$(grep -qP '^saved\tfail\t0\t[0-9]+\t0\tnospace$' "$T/s-full" && ! grep -qP '^record\t' "$T/s-full" && nothing_left && echo 1 || echo 0)"
rm -rf "$SV"
save_run "$T/s-ok"
pcap=$(grep -P '^saved\tdone\t' "$T/s-ok" | head -1 | cut -f6)
check "with every sync succeeding the pair is saved, 0600, the folder 0700" \
    "$([ -n "$pcap" ] && [ -f "$SV/${pcap%.pcapng}.json" ] && [ "$(stat -c %a "$SV/$pcap")" = "600" ] &&
       [ "$(stat -c %a "$SV/${pcap%.pcapng}.json")" = "600" ] && [ "$(stat -c %a "$SV")" = "700" ] && echo 1 || echo 0)"
rm -rf "$SV"

# ---- R3: abandoned part files are removed at START, and nothing else ---------------------------
start_run() { # <out>
    { printf 'start synth0 headers 0 all 0\n'; sleep 0.6; printf 'stop\n'; sleep 0.2; printf 'quit\n'; } |
        POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:2000:1 > "$1" 2>&1
}
mkdir -m 0700 "$SV"
old() { touch -h -d '-2 hours' "$@"; }
printf 'x' > "$SV/.capture-20260101-000000.pcap.part"; old "$SV/.capture-20260101-000000.pcap.part"
printf 'x' > "$SV/.capture-20260101-000000.json.part"; old "$SV/.capture-20260101-000000.json.part"
printf 'x' > "$SV/.capture-0003.pcap.part"; old "$SV/.capture-0003.pcap.part"
printf 'x' > "$SV/.capture-20260101-000008.pcapng.part"; old "$SV/.capture-20260101-000008.pcapng.part"
printf 'x' > "$SV/.capture-20260101-000001.pcap.part" # written just now: a save may still be writing it
printf 'x' > "$T/elsewhere"
ln -s "$T/elsewhere" "$SV/.capture-20260101-000002.pcap.part"; old "$SV/.capture-20260101-000002.pcap.part"
printf 'x' > "$SV/.capture-20260101-000003.pcap.part"; ln "$SV/.capture-20260101-000003.pcap.part" "$T/second-name"
old "$SV/.capture-20260101-000003.pcap.part"
mkdir "$SV/.capture-20260101-000004.pcap.part"; old "$SV/.capture-20260101-000004.pcap.part"
printf 'x' > "$SV/.notes.part"; old "$SV/.notes.part"
printf 'x' > "$SV/.capture-2026x.pcap.part"; old "$SV/.capture-2026x.pcap.part"
printf 'x' > "$SV/capture-20260101-000005.pcap"; old "$SV/capture-20260101-000005.pcap"
printf 'x' > "$SV/capture-20260101-000005.json"; old "$SV/capture-20260101-000005.json"
printf 'x' > "$SV/capture-20260101-000005.pcap.part"; old "$SV/capture-20260101-000005.pcap.part"
printf 'x' > "$SV/.capture-20260101-000006.pcap.part"; touch -d '+1 day' "$SV/.capture-20260101-000006.pcap.part"
: > "$T/log/pos-capture.log"
start_run "$T/p1"
gone() { [ ! -e "$SV/$1" ] && [ ! -L "$SV/$1" ]; }
there() { [ -e "$SV/$1" ] || [ -L "$SV/$1" ]; }
check "START removes the abandoned parts of a capture (pcapng or pcap) and of a record, both name forms" \
    "$(gone .capture-20260101-000000.pcap.part && gone .capture-20260101-000000.json.part && gone .capture-0003.pcap.part &&
       gone .capture-20260101-000008.pcapng.part && echo 1 || echo 0)"
check "START keeps a part written just now (a save may be writing it)" \
    "$(there .capture-20260101-000001.pcap.part && echo 1 || echo 0)"
check "START keeps a link, a file with a second name and a folder, and the file a link points to" \
    "$(there .capture-20260101-000002.pcap.part && [ -f "$T/elsewhere" ] && there .capture-20260101-000003.pcap.part &&
       [ -d "$SV/.capture-20260101-000004.pcap.part" ] && echo 1 || echo 0)"
check "START keeps names the helper does not make, and every capture and record" \
    "$(there .notes.part && there .capture-2026x.pcap.part && there capture-20260101-000005.pcap &&
       there capture-20260101-000005.json && there capture-20260101-000005.pcap.part && echo 1 || echo 0)"
check "START keeps a part dated in the future (a clock set back)" \
    "$(there .capture-20260101-000006.pcap.part && echo 1 || echo 0)"
check "the log counts what was removed and names no file" \
    "$(grep -q 'capture: removed 4 abandoned part file(s)' "$T/log/pos-capture.log" &&
       ! grep -q 'capture-[0-9]\|\.part' "$T/log/pos-capture.log" && echo 1 || echo 0)"
check "the capture still starts and stops after the sweep" \
    "$(grep -qP '^state\tcapturing' "$T/p1" && grep -qP '^state\tstopped' "$T/p1" && echo 1 || echo 0)"
rm -rf "$SV"

# ---- audit M3: a recent part file under the name SAVE would pick does not block SAVE ------------
mkdir -m 0700 "$SV"
for d in 0 1 2 3 4 5 6 7 8 9; do
    n=$(date -u -d "+$d seconds" +capture-%Y%m%d-%H%M%S)
    printf 'x' > "$SV/.$n.pcapng.part"     # recent: a sweep keeps it
    printf 'x' > "$SV/.$n.json.part"
done
{ printf 'start synth0 headers 0 all 0\n'; sleep 0.6; printf 'stop\n'; sleep 0.2; printf 'save\n'; sleep 2; printf 'quit\n'; } |
    POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:2000:1 > "$T/m3" 2>&1
m3=$(grep -P '^saved\tdone\t' "$T/m3" | head -1 | cut -f6)
check "M3: a part file left under the name SAVE would take does not refuse SAVE: another name is taken ($m3)" \
    "$([ -n "$m3" ] && [ -s "$SV/$m3" ] && [ ! -e "$SV/.$m3.part" ] && [ "$(ls -A "$SV" | grep -c '\.part$')" = "20" ] && echo 1 || echo 0)"
rm -rf "$SV"

# ---- R3: what a helper killed mid-save leaves, a later START removes once abandoned ------------
# The kill has to land while the save runs, which on a fast host is some tens
# of milliseconds (CI, 2026-12-26: three times out of three it had ended
# before a look every 50 ms). So the helper's lines are read as they come, and
# the first that says the save is under way is answered with the kill. An
# attempt whose save ended all the same shows nothing and is made again.
for attempt in 1 2 3 4 5; do
    rm -rf "$SV" "$T/cmd" "$T/lines"
    mkfifo "$T/cmd" "$T/lines"
    POCKETOS_CAPTURES_DIR="$SV" "$HELPER" session --source synth:25000:1 < "$T/cmd" > "$T/lines" 2>&1 &
    hp=$!
    exec 7> "$T/cmd"
    { printf 'start synth0 full 0 all 0\n'; sleep 2; printf 'stop\nsave\n'; } >&7 &
    while IFS= read -r line; do
        printf '%s\n' "$line"
        case $line in saved$'\t'run$'\t'[1-9]*) kill -9 "$hp"; cat; break ;; esac
    done < "$T/lines" > "$T/k1"
    kill -9 "$hp" 2> /dev/null
    wait "$hp" 2> /dev/null
    exec 7>&-
    grep -qP '^saved\tdone\t' "$T/k1" || break
    echo "     attempt $attempt: the save ended before the kill; made again"
done
left=$(find "$SV" -maxdepth 1 -name '.*.part' | wc -l)
start_run "$T/k2"
check "killed mid-save: its part is not removed while it could still be a save in progress (${left} left)" \
    "$([ "$left" -ge 1 ] && [ "$(find "$SV" -maxdepth 1 -name '.*.part' | wc -l)" = "$left" ] && echo 1 || echo 0)"
find "$SV" -maxdepth 1 -name '.*.part' -exec touch -d '-11 minutes' {} +
start_run "$T/k3"
check "killed mid-save: once abandoned, the next START removes it, and no visible file was half-written" \
    "$([ -z "$(find "$SV" -maxdepth 1 -name '.*.part' | head -1)" ] &&
       [ -z "$(find "$SV" -maxdepth 1 -name 'capture-*.pcap*' | head -1)" ] && echo 1 || echo 0)"
rm -rf "$SV"
# A crash after the capture took its name but before the record did: the
# capture stays, the record's part goes once abandoned.
mkdir -m 0700 "$SV"
printf 'x' > "$SV/capture-20260101-000007.pcap"
printf '{}' > "$SV/.capture-20260101-000007.json.part"
touch -d '-1 hour' "$SV/capture-20260101-000007.pcap" "$SV/.capture-20260101-000007.json.part"
start_run "$T/k4"
check "a crash between the two names: the capture is kept, the record's part removed" \
    "$([ -f "$SV/capture-20260101-000007.pcap" ] && [ ! -e "$SV/.capture-20260101-000007.json.part" ] && echo 1 || echo 0)"
rm -rf "$SV"

echo "pos_capture_record_test: $failed failure(s)"
exit $((failed > 0))
