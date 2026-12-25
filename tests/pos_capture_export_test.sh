#!/bin/bash
# EVIDENCE OUT's exports (protocol 13; docs/apps/packetshark/EVIDENCE.md §3;
# ADR-016 amendment 9) end to end through pos-capture, driven
# through a pipe, on the synthetic source, and what the host's tcpdump and
# Python make of the files.
#
#   tests/pos_capture_export_test.sh <pos-capture> <pos-capture-testhooks>
#
# What is checked:
#   - every scope (ALL, SHOWN, FLOW, DEVICE, FINDING of a packet finding, of
#     the network and of PORT, TIME, PINNED) in every format (PCAPNG, PCAP,
#     CSV, REPORT), and every CSV table of ALL: `xcount` first, then
#     `export.done` with the counts xcount gave, a name the helper made
#     (export-<stamp>-<scope>.<ext>, 0600) and that many bytes on the disk;
#   - every pcapng walked block by block: whole, one section, its packets
#     those xcount called whole, the section naming the scope and the filter
#     and saying SAVE's sentences of the same capture, the packets carrying
#     PacketShark's own sentences only, the evidence a FLOW or FINDING scope
#     names, never a name from a packet;
#   - the host's tcpdump (4.99.1) reads every pcapng and pcap export without
#     a complaint and counts `whole`; the ALL export prints as SAVE's file;
#   - Python's csv module reads every CSV once the "# " lines are skipped:
#     one header, every row its width, as many rows as export.done says, a
#     kind in its column, no name from a packet;
#   - every report: no script, no external resource, no @import, no name
#     from a packet; Python's HTML parser reads it;
#   - refusals: capturing and saving (state), a bad scope (badscope), an
#     empty one (empty), the floor and a disk that fills (nospace), a sync
#     that fails (io), each leaving no file; one export at a time, none
#     during SAVE and no SAVE during one;
#   - a capture that turned: a finding's packets that are gone (expired)
#     and the packets summary only are said and counted as omitted;
#   - AIR: radiotap, pseudonyms, no finding; a reopened capture names its
#     file;
#   - durability: an export stopped by a signal leaves no part file; one
#     killed outright leaves no final name on a file that is not whole, and
#     its part is swept as SAVE's are.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
HOOKS=$(readlink -f "${2:?pos-capture-testhooks}")
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

if ! command -v python3 > /dev/null 2>&1; then
    echo "FAIL python3 is needed to read the files"
    exit 1
fi
T=$(mktemp -d)
SV="$PWD/out/packetshark-export-test"
hp=
cleanup() {
    [ -n "$hp" ] && kill -9 "$hp" 2> /dev/null
    rm -rf "$T" "$SV"
}
trap cleanup EXIT
rm -rf "$SV"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0 POCKETOS_CAPTURES_DIR="$SV"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log"

# ---- the readers ------------------------------------------------------------------------------
cat > "$T/walk.py" << 'EOF'
import re, struct, sys
data = open(sys.argv[1], 'rb').read()
out = []
def say(k, v): out.append('%s=%s' % (k, v))
def opts(b, off, end):
    o = []
    while off + 4 <= end:
        code, ln = struct.unpack('<HH', b[off:off + 4])
        if code == 0:
            break
        o.append((code, b[off + 4:off + 4 + ln]))
        off += 4 + ((ln + 3) & ~3)
    return o
off, blocks, bad, epb = 0, [], 0, 0
shb, pkt, idb = [], [], {}
while off < len(data):
    if off + 12 > len(data):
        bad += 1
        break
    t, ln = struct.unpack('<II', data[off:off + 8])
    if ln < 12 or ln % 4 or off + ln > len(data) or struct.unpack('<I', data[off + ln - 4:off + ln])[0] != ln:
        bad += 1
        break
    b = data[off:off + ln]
    blocks.append(t)
    if t == 0x0A0D0D0A:
        for c, v in opts(b, 24, ln - 4):
            if c == 1:
                shb.append(v.decode('utf-8'))
    elif t == 1:
        idb['linktype'] = struct.unpack('<H', b[8:10])[0]
    elif t == 6:
        epb += 1
        cap = struct.unpack('<I', b[20:24])[0]
        for c, v in opts(b, 28 + ((cap + 3) & ~3), ln - 4):
            if c == 1:
                pkt.append(v.decode('utf-8'))
    off += ln
say('bad', bad)
say('order', ','.join({0x0A0D0D0A: 'S', 1: 'I', 6: 'P', 5: 'T'}.get(x, '?') for x in blocks if x != 6))
say('epb', epb)
say('linktype', idb.get('linktype'))
for line in shb:
    say('shb', line)
words = r'(RETRANSMISSION|CONNECTION RESET|DNS FAILURE|DESTINATION UNREACHABLE|SYN NOT ANSWERED|DNS QUERY NOT ANSWERED)'
mark = r'MARK \d+ \u00b7 \d\d:\d\d into the capture'
gap = r'\d+ packets? (of the scope )?before this one (is|are) not in this file: (it|they) left the buffer'
evid = r'evidence \u00b7 (FLOW \d+( \u00b7 (FIRST PACKET|SYN|SYN-ACK|END|LAST PACKET))+|FINDING %s|NETWORK [A-Z0-9 \'.]+|PORT [A-Z0-9 \'.\-]+( \u00b7 THE EARLIER PACKET IT IS WEIGHED AGAINST)?)' % words
own = re.compile(r'^PacketShark: (%s|%s|%s|%s)$' % (words, mark, gap, evid))
say('pkt_comments', len(pkt))
say('pkt_foreign', sum(1 for c in pkt if not own.match(c)))
say('pkt_evidence', sum(1 for c in pkt if 'evidence \u00b7' in c))
for c in sorted(set(pkt)):
    say('pkt', c)
print('\n'.join(out))
EOF
cat > "$T/csv.py" << 'EOF'
import csv, io, re, sys
raw = open(sys.argv[1], 'rb').read()
text = raw.decode('ascii')
lines = text.split('\r\n')
comments = [l for l in lines if l.startswith('# ')]
body = '\r\n'.join(l for l in lines if not l.startswith('# '))
rows = list(csv.reader(io.StringIO(body, newline='')))
rows = [r for r in rows if r]
head, data = rows[0], rows[1:]
widths = set(len(r) for r in data)
kinds = set()
for col in ('kind', 'service_kind', 'initiator_kind', 'state_kind', 'ipv4_kind', 'network_kind'):
    if col in head:
        i = head.index(col)
        kinds |= set(r[i] for r in data)
ok_kinds = kinds <= {'ADVERTISED', 'SEEN', 'INFERRED', ''}
kind_set = 'kind' in head and all(r[head.index('kind')] in ('ADVERTISED', 'SEEN', 'INFERRED') for r in data)
names = re.search(r'(www|api)\.example\.net|desk-[0-9]|secret', body) is not None
lead = all(l.startswith('# ') for l in lines[:len(comments)]) and lines[len(comments)].split(',')[0] == head[0]
print('comments=%d rows=%d widths=%s head=%d kinds_ok=%d kind_set=%d names=%d lead=%d crlf=%d' % (
    len(comments), len(data), ','.join(str(w) for w in sorted(widths)) or '-', len(head), ok_kinds, kind_set, names,
    lead, int(raw.count(b'\n') == raw.count(b'\r\n'))))
EOF
cat > "$T/html.py" << 'EOF'
import re, sys
from html.parser import HTMLParser
s = open(sys.argv[1], encoding='utf-8').read()
class P(HTMLParser):
    def __init__(self):
        super().__init__()
        self.tags, self.tables, self.kinds, self.bad = {}, 0, 0, []
    def handle_starttag(self, tag, attrs):
        self.tags[tag] = self.tags.get(tag, 0) + 1
        if tag == 'table':
            self.tables += 1
        for k, v in attrs:
            if k in ('src', 'href') or (k == 'style'):
                self.bad.append('%s=%s' % (k, v))
            if k == 'class' and v and v.startswith('k '):
                self.kinds += 1
p = P()
p.feed(s)
p.close()
low = s.lower()
print('script=%d http=%d import=%d url=%d names=%d tables=%d kinds=%d attrs=%d head=%d end=%d sections=%d' % (
    int('<script' in low), int('http://' in low or 'https://' in low), int('@import' in low), int('url(' in low),
    int(re.search(r'(www|api)\.example\.net|desk-[0-9]|secret', s) is not None), p.tables, p.kinds, len(p.bad),
    int(s.startswith('<!DOCTYPE html>')), int(s.rstrip().endswith('</html>')), p.tags.get('section', 0)))
EOF
field() { grep "^$1=" "$2" | head -1 | cut -d= -f2-; }
kv() { sed -n "s/.*\b$1=\([^ ]*\).*/\1/p" "$2"; }

# ---- driving a helper through a pipe ----------------------------------------------------------
# open_helper <bin> <out> <source> [VAR=value ...]
open_helper() {
    local bin=$1 out=$2 src=$3
    shift 3
    rm -f "$T/in"
    mkfifo "$T/in"
    env "$@" "$bin" session --source "$src" < "$T/in" > "$out" 2>&1 &
    hp=$!
    exec 7> "$T/in"
}
close_helper() {
    printf 'quit\n' >&7 2> /dev/null
    exec 7>&-
    wait "$hp" 2> /dev/null
    hp=
}
ask() { printf '%s\n' "$1" >&7; }
# wait_for <file> <pattern> [seconds]
wait_for() {
    local i=0 n=$(((${3:-20}) * 20))
    while [ $i -lt $n ]; do
        grep -qP "$2" "$1" && return 0
        sleep 0.05
        i=$((i + 1))
    done
    return 1
}
# the reply to a request: its xcount line or its export.done / export.fail line
reply() { grep -P "^(xcount|export\.done|export\.fail)\t$2\t" "$1" | tail -1; }
# xp <out> <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg> <expr>: xcount (req), then export (req + 1)
xp() {
    local out=$1 req=$2
    shift 2
    ask "xcount $req $*"
    wait_for "$out" "^(xcount|export\.fail)\t$req\t" 10
    ask "export $((req + 1)) $*"
    wait_for "$out" "^export\.(done|fail)\t$((req + 1))\t" 30
}

# ---- a capture, stopped, saved, and exported every way ------------------------------------------
A="$T/a"
open_helper "$HELPER" "$A" synth:2000:1
ask 'start synth0 headers 0 all 0'
wait_for "$A" '^state\tcapturing\t' 5
sleep 0.4
ask 'xcount 1 0 0 0 0 0 0 - -'
ask 'export 2 0 0 0 0 0 0 - -'
sleep 2.2
ask 'mark'
# past the source's frame 6,426, 3.21 s in: the device's first ARP, which the
# DEVICES table takes its address from. At 0.6 the capture ended beside it.
sleep 1.4
ask 'stop'
wait_for "$A" '^state\tstopped\t' 5
check "while capturing, xcount and export are refused (state)" \
    "$(reply "$A" 1 | grep -qP '^export\.fail\t1\tstate$' && reply "$A" 2 | grep -qP '^export\.fail\t2\tstate$' && echo 1 || echo 0)"
ask 'pin 100 1'
ask 'flows 3 0 0 0 0 0 - 0 24'
ask 'net 4'
ask 'port 5'
wait_for "$A" '^port\.end\t5' 5
flow=$(awk -F'\t' '$1 == "flows.begin" { on = ($2 == 3) } on && $1 == "flows.row" && $9 == "198.51.100.80" { print $2; exit }' "$A")
nev=$(grep -P '^net\.evt\t' "$A" | head -1)
nkind=$(echo "$nev" | cut -f2)
nseq=$(echo "$nev" | cut -f5)
pev=$(grep -P '^port\.evt\t' "$A" | awk -F'\t' '$6 != "0"' | head -1)
[ -z "$pev" ] && pev=$(grep -P '^port\.evt\t' "$A" | head -1)
pkind=$(echo "$pev" | cut -f2)
pseq=$(echo "$pev" | cut -f5)
check "the capture names a flow ($flow), a network event ($nkind:$nseq) and a PORT event ($pkind:$pseq)" \
    "$([ -n "$flow" ] && [ -n "$nkind" ] && [ -n "$nseq" ] && [ -n "$pkind" ] && [ -n "$pseq" ] && echo 1 || echo 0)"
# SAVE, and an export asked while it runs
ask $'save\nexport 6 0 0 0 0 0 0 - -'
wait_for "$A" '^saved\tdone\t' 20
saved=$(grep -P '^saved\tdone\t' "$A" | head -1 | cut -f6)
check "during SAVE an export is refused (state), and SAVE goes on ($saved)" \
    "$(reply "$A" 6 | grep -qP '^export\.fail\t6\tstate$' && [ -n "$saved" ] && echo 1 || echo 0)"

# the list SHOWN is of: TCP as a protocol choice (a chip no expression says)
# and an expression over it, the view 42 of the helper
ask 'view 41 time 1 - 0 0 0'
ask 'vexpr 42 time port 443'
wait_for "$A" '^vexpr\.ok\t42\t' 10
ask 'window 43 tail 1 0'
wait_for "$A" '^rows\.begin\t43\t' 10
listed=$(grep -P '^rows\.begin\t43\t' "$A" | tail -1)

# the scopes: name, scope, id, arg, expr, the CSV's table
scopes=(
    "all 0 0 - - 0"
    "shown 1 42 - - 0"
    "flow 2 ${flow:-1} - - 0"
    "device 3 0 192.0.2.10 - 2"
    "finding-sig 4 0 sig:1 - 3"
    "finding-net 4 0 net:${nkind:-1}:${nseq:-1} - 3"
    "finding-port 4 0 port:${pkind:-1}:${pseq:-1} - 3"
    "time 5 0 - - 0"
    "pinned 6 0 - - 2"
)
req=100
declare -A NAME XC DONE
for s in "${scopes[@]}"; do
    read -r label scope id arg rest <<< "$s"
    expr=${rest% *}
    table=${rest##* }
    from=0
    to=0
    if [ "$scope" = "5" ]; then
        from=500
        to=1500
    fi
    for fmt in 0 1 2 3; do
        xp "$A" $req "$scope" "$fmt" "$table" "$id" "$from" "$to" "$arg" "$expr"
        XC[$label.$fmt]=$(reply "$A" $req)
        DONE[$label.$fmt]=$(reply "$A" $((req + 1)))
        NAME[$label.$fmt]=$(echo "${DONE[$label.$fmt]}" | grep -P '^export\.done\t' | cut -f7)
        req=$((req + 2))
    done
done
# every table of ALL
for table in 0 1 2 3 4 5; do
    xp "$A" $req 0 2 "$table" 0 0 0 - -
    DONE[table.$table]=$(reply "$A" $((req + 1)))
    NAME[table.$table]=$(echo "${DONE[table.$table]}" | grep -P '^export\.done\t' | cut -f7)
    req=$((req + 2))
done
# refusals: a bad scope, an empty one
ask 'export 300 2 0 0 999999 0 0 - -'
ask 'export 301 3 0 0 0 0 0 bogus -'
ask 'export 302 4 0 0 0 0 0 net:99:1 -'
ask 'export 303 4 0 0 0 0 0 sig:9 -'
ask 'export 304 0 0 0 0 0 0 - tcp and port 443'
ask 'export 311 1 0 0 41 0 0 - -'
ask 'xcount 312 1 0 0 0 0 0 - -'
ask 'export 313 0 2 6 0 0 0 - -'
ask 'xcount 314 0 2 7 0 0 0 - -'
ask 'export 305 5 0 0 0 5000 1000 - -'
ask 'xcount 306 2 0 0 999999 0 0 - -'
ask 'xcount 307 5 0 0 0 999000000 999001000 - -'
ask 'export 308 5 0 0 0 999000000 999001000 - -'
ask 'pin 100 0'
ask 'export 309 6 0 0 0 0 0 - -'
ask 'export 310 6 3 0 0 0 0 - -'
wait_for "$A" '^export\.(done|fail)\t310\t' 10
close_helper

ok=1
for r in 300 301 302 303 304 305 306 313 314; do
    reply "$A" $r | grep -qP "^export\.fail\t$r\tbadscope$" || ok=0
done
check "a flow the table does not hold, a device that is no address, an unknown event, a finding past six, a scope with an expression beside it, a time backwards, a recording's tables of a capture that is none: badscope" "$ok"
check "SHOWN of a view the list no longer shows, or of none: refused (view), no file" \
    "$(reply "$A" 311 | grep -qP '^export\.fail\t311\tview$' && reply "$A" 312 | grep -qP '^export\.fail\t312\tview$' && echo 1 || echo 0)"
check "a scope with nothing in it: xcount 0, export empty (TIME past the end; PINNED without a pin, pcapng and report)" \
    "$(reply "$A" 307 | grep -qP '^xcount\t307\t0\t0\t0\t0\t' && reply "$A" 308 | grep -qP '^export\.fail\t308\tempty$' &&
       reply "$A" 309 | grep -qP '^export\.fail\t309\tempty$' && reply "$A" 310 | grep -qP '^export\.fail\t310\tempty$' &&
       echo 1 || echo 0)"
check "nothing is left of a refused export: only the save, its record and the exports made" \
    "$([ -z "$(ls -A "$SV" | grep -vE '^(capture-[0-9-]+\.(pcapng|json)|export-[0-9-]+-(all|shown|flow|device|finding|time|pinned)\.(pcapng|pcap|csv|html))$')" ] &&
       echo 1 || echo 0)"

# ---- what each export holds -------------------------------------------------------------------------
td() { tcpdump -r "$1" -n --nano -tt > "$2" 2> "$2.err"; echo $?; }
quiet() { [ -z "$(grep -v '^reading from file ' "$1.err")" ]; }
frames() { grep -c '^[0-9]' "$1"; }
have_td=0
command -v tcpdump > /dev/null 2>&1 && have_td=1
[ "$have_td" = "1" ] || echo "skip tcpdump is not installed: the interoperability checks are not run"
[ "$have_td" = "1" ] && echo "note $(tcpdump --version 2>&1 | head -2 | tr '\n' ' ')"
python3 -I "$T/walk.py" "$SV/$saved" > "$T/w-save" 2>&1
FMTW=(PCAPNG PCAP CSV REPORT)
names_ok=1
modes_ok=1
for s in "${scopes[@]}"; do
    read -r label scope _ <<< "$s"
    for fmt in 0 1 2 3; do
        k=$label.$fmt
        x=${XC[$k]}
        d=${DONE[$k]}
        n=${NAME[$k]}
        packets=$(echo "$x" | cut -f3)
        whole=$(echo "$x" | cut -f4)
        summ=$(echo "$x" | cut -f5)
        exp=$(echo "$x" | cut -f6)
        est=$(echo "$x" | cut -f7)
        if ! echo "$d" | grep -qP '^export\.done\t'; then
            check "$label ${FMTW[$fmt]}: made ($d; xcount: $x)" 0
            continue
        fi
        done_=$(echo "$d" | cut -f3)
        total=$(echo "$d" | cut -f4)
        bytes=$(echo "$d" | cut -f5)
        omitted=$(echo "$d" | cut -f6)
        echo "$n" | grep -qE "^export-[0-9]{8}-[0-9]{6}(-[0-9]+)?-${label%%-*}\.(pcapng|pcap|csv|html)$" || names_ok=0
        [ "$(stat -c %a "$SV/$n" 2> /dev/null)" = "600" ] || modes_ok=0
        size=$(stat -c %s "$SV/$n" 2> /dev/null || echo -1)
        case $fmt in
        0 | 1)
            check "$label ${FMTW[$fmt]}: xcount $packets held, $whole whole, $summ summary only, $exp expired; done $done_ of $total, $bytes B (estimate $est), omitted $omitted" \
                "$([ "$done_" = "$whole" ] && [ "$total" = "$whole" ] && [ "$bytes" = "$size" ] && [ "$bytes" -le "$est" ] &&
                   [ "$omitted" = "$((summ + exp))" ] && [ "$((whole + summ))" = "$packets" ] && echo 1 || echo 0)"
            ;;
        *)
            check "$label ${FMTW[$fmt]}: xcount $packets held; done $done_ rows of $total, $bytes B (estimate $est), omitted $omitted" \
                "$([ "$done_" = "$total" ] && [ "$bytes" = "$size" ] && [ "$bytes" -le "$est" ] && [ "$omitted" = "$exp" ] &&
                   echo 1 || echo 0)"
            ;;
        esac
        if [ "$fmt" = "0" ]; then
            python3 -I "$T/walk.py" "$SV/$n" > "$T/w-$label" 2>&1
            check "$label pcapng: whole, one section, $(field epb "$T/w-$label") packets, its scope and filter said, own sentences only ($(field pkt_comments "$T/w-$label") comments, $(field pkt_evidence "$T/w-$label") evidence)" \
                "$([ "$(field bad "$T/w-$label")" = "0" ] && [ "$(field order "$T/w-$label")" = "S,I,T" ] &&
                   [ "$(field epb "$T/w-$label")" = "$whole" ] && grep -q '^shb=PacketShark: scope: ' "$T/w-$label" &&
                   grep -q '^shb=PacketShark: filter: ' "$T/w-$label" && [ "$(field pkt_foreign "$T/w-$label")" = "0" ] &&
                   ! grep -E '^(shb|pkt)=' "$T/w-$label" | grep -qE '(www|api)\.example\.net|desk-[0-9]' && echo 1 || echo 0)"
        fi
        if [ "$have_td" = "1" ] && [ "$fmt" -le 1 ]; then
            rc=$(td "$SV/$n" "$T/t-$k")
            check "$label ${FMTW[$fmt]}: tcpdump reads it without a complaint and counts $whole" \
                "$([ "$rc" = "0" ] && quiet "$T/t-$k" && [ "$(frames "$T/t-$k")" = "$whole" ] && echo 1 || echo 0)"
        fi
        if [ "$fmt" = "2" ]; then
            python3 -I "$T/csv.py" "$SV/$n" > "$T/c-$label" 2>&1
            check "$label CSV: Python's csv reads it after the '# ' lines: $(cat "$T/c-$label")" \
                "$(grep -q 'kinds_ok=1 kind_set=1 names=0 lead=1 crlf=1' "$T/c-$label" &&
                   [ "$(kv rows "$T/c-$label")" = "$done_" ] && ! kv widths "$T/c-$label" | grep -q , && echo 1 || echo 0)"
        fi
        if [ "$fmt" = "3" ]; then
            python3 -I "$T/html.py" "$SV/$n" > "$T/h-$label" 2>&1
            check "$label REPORT: no script, external resource, @import or name; parsed: $(cat "$T/h-$label")" \
                "$(grep -q '^script=0 http=0 import=0 url=0 names=0 ' "$T/h-$label" && grep -q 'attrs=0 head=1 end=1' "$T/h-$label" &&
                   [ "$(kv tables "$T/h-$label")" -ge 3 ] && [ "$(kv kinds "$T/h-$label")" -gt 0 ] && echo 1 || echo 0)"
        fi
    done
done
check "every name is the helper's: export-<UTC stamp>[-n]-<scope>.<ext>, and every file 0600" "$([ "$names_ok$modes_ok" = "11" ] && echo 1 || echo 0)"

# the scopes' own words
w=$T/w-all
check "ALL pcapng: the section names its source (the save) and says every line SAVE's section said" \
    "$(grep -q "^shb=PacketShark: EXPORT of $saved$" "$w" &&
       grep '^shb=' "$T/w-save" | grep -v 'MARK ' | while read -r l; do grep -qxF "$l" "$w" || echo missing; done | grep -q missing &&
       echo 0 || echo 1)"
check "ALL pcapng: the privacy line, and the mark on a packet as SAVE puts it" \
    "$(grep -q '^shb=PacketShark: privacy: no comment holds text taken from a packet; no name resolution block is written$' "$w" &&
       grep -qE '^pkt=PacketShark: MARK 1 · [0-9][0-9]:[0-9][0-9] into the capture$' "$w" && echo 1 || echo 0)"
check "SHOWN pcapng: the list's filter, its protocol choice and its expression" \
    "$(grep -q '^shb=PacketShark: filter: protocol TCP$' "$T/w-shown" &&
       grep -q '^shb=PacketShark: filter, and the expression: port 443$' "$T/w-shown" && echo 1 || echo 0)"
check "SHOWN holds as many packets as the list it is of ($(echo "$listed" | cut -f5) listed)" \
    "$([ -n "$listed" ] && [ "$(echo "$listed" | cut -f5)" = "$(echo "${XC[shown.0]}" | cut -f3)" ] && echo 1 || echo 0)"
check "FLOW pcapng: its evidence, the first and last packets, named on them" \
    "$(grep -qF "pkt=PacketShark: evidence · FLOW ${flow:-x} · FIRST PACKET" "$T/w-flow" &&
       grep -qE "^pkt=PacketShark: evidence · FLOW ${flow:-x} .*· LAST PACKET$" "$T/w-flow" && echo 1 || echo 0)"
check "FINDING of packets: every packet carries the finding and its evidence line ($(field pkt_evidence "$T/w-finding-sig"))" \
    "$([ "$(field pkt_evidence "$T/w-finding-sig")" = "$(field epb "$T/w-finding-sig")" ] &&
       grep -q '^pkt=PacketShark: CONNECTION RESET$' "$T/w-finding-sig" &&
       grep -qF 'pkt=PacketShark: evidence · FINDING CONNECTION RESET' "$T/w-finding-sig" && echo 1 || echo 0)"
check "FINDING of the network: its one packet, named as the NETWORK page names it" \
    "$([ "$(field epb "$T/w-finding-net")" = "1" ] && grep -qE '^pkt=PacketShark: evidence · NETWORK [A-Z]' "$T/w-finding-net" &&
       grep -q "^shb=PacketShark: scope: FINDING NETWORK .*packet ${nseq:-x}$" "$T/w-finding-net" && echo 1 || echo 0)"
check "FINDING of PORT: its packets, named as the PORT page names the event" \
    "$(grep -qE '^pkt=PacketShark: evidence · PORT [A-Z]' "$T/w-finding-port" && echo 1 || echo 0)"
check "DEVICE, TIME and PINNED pcapng: the scope said, and that earlier packets would not be checked only when some left" \
    "$(grep -q '^shb=PacketShark: scope: DEVICE 192.0.2.10: its packets, sent or received$' "$T/w-device" &&
       grep -q '^shb=PacketShark: filter: time 0.5-1.5$' "$T/w-time" && grep -q '^shb=PacketShark: filter: pinned$' "$T/w-pinned" &&
       ! grep -q 'not checked against' "$T/w-device" && echo 1 || echo 0)"
if [ "$have_td" = "1" ]; then
    td "$SV/$saved" "$T/t-save" > /dev/null
    check "tcpdump: the ALL export and SAVE's file print the same packets at the same nanosecond" \
        "$(cmp -s "$T/t-save" "$T/t-all.0" && echo 1 || echo 0)"
    td "$SV/${NAME[all.1]}" "$T/t-allpc" > /dev/null
    check "tcpdump: the ALL pcap prints as the ALL pcapng" "$(cmp -s "$T/t-allpc" "$T/t-all.0" && echo 1 || echo 0)"
fi
ok=1
for table in 0 1 2 3 4 5; do
    n=${NAME[table.$table]}
    if [ -z "$n" ]; then
        ok=0
        echo "     table $table: ${DONE[table.$table]}"
        continue
    fi
    python3 -I "$T/csv.py" "$SV/$n" > "$T/ct-$table" 2>&1
    grep -q 'kinds_ok=1 kind_set=1 names=0 lead=1 crlf=1' "$T/ct-$table" &&
        [ "$(kv rows "$T/ct-$table")" = "$(echo "${DONE[table.$table]}" | cut -f3)" ] || ok=0
    echo "     $(head -1 "$SV/$n" | cut -c3-40): $(cat "$T/ct-$table")"
done
check "every CSV table of ALL (FLOWS, TALKERS, DEVICES, FINDINGS, PORT, SERVICES) reads as CSV, its kinds in their column" "$ok"
check "the FLOWS table: the service INFERRED, who began a flow SEEN or INFERRED, never a name" \
    "$(grep -qE '^[0-9]+,SEEN,TCP,4,192\.0\.2\.10,[0-9]+,198\.51\.100\.80,443,HTTPS,INFERRED,(SEEN|INFERRED),' "$SV/${NAME[table.0]}" &&
       echo 1 || echo 0)"
check "the PORT table: an infrastructure neighbour named (rule 44), 802.1X by its counts" \
    "$(grep -q '^NEIGHBOUR,ADVERTISED,LLDP,.*,sw-access-12\.example\.net,Gi1/0/14,' "$SV/${NAME[table.4]}" &&
       grep -q '^802\.1X,SEEN,EAPOL,.*identity requests [1-9]' "$SV/${NAME[table.4]}" && echo 1 || echo 0)"
check "the DEVICES table: by address, never a DHCP host name ($(grep '^02:00:5e:10:00:01,' "$SV/${NAME[table.2]}" | cut -d, -f1-5))" \
    "$(grep -qE '^02:00:5e:10:00:01,SEEN,192\.0\.2\.10,ADVERTISED,THIS DEVICE \(SEEN\)' "$SV/${NAME[table.2]}" &&
       ! grep -q 'desk-' "$SV/${NAME[table.2]}" && echo 1 || echo 0)"

# ---- a capture that turned: what left the buffer is said ---------------------------------------------
B="$T/b"
open_helper "$HELPER" "$B" synth:25000:2
ask 'start synth0 headers 0 all 0'
sleep 4.5
ask 'stop'
wait_for "$B" '^state\tstopped\t' 10
xp "$B" 10 4 0 0 0 0 0 sig:0 -
xp "$B" 12 0 0 0 0 0 0 - -
close_helper
x=$(reply "$B" 10)
d=$(reply "$B" 11)
nb=$(echo "$d" | cut -f7)
python3 -I "$T/walk.py" "$SV/$nb" > "$T/w-b" 2>&1
check "turned: a finding's packets that left the buffer are counted (xcount $(echo "$x" | cut -f6) expired), omitted, and said" \
    "$(echo "$x" | cut -f6 | grep -qE '^[1-9]' && [ "$(echo "$d" | cut -f6)" = "$(($(echo "$x" | cut -f5) + $(echo "$x" | cut -f6)))" ] &&
       grep -qE '^shb=PacketShark: [0-9]+ packets? this finding names left the buffer: not in this file$' "$T/w-b" &&
       grep -qE '^pkt=PacketShark: [0-9]+ packets? of the scope before this one (is|are) not in this file' "$T/w-b" &&
       [ "$(field bad "$T/w-b")" = "0" ] && echo 1 || echo 0)"
nb=$(reply "$B" 13 | cut -f7)
python3 -I "$T/walk.py" "$SV/$nb" > "$T/w-b2" 2>&1
left=$(grep '^shb=PacketShark: [0-9]* packets of this capture left the buffer' "$T/w-b2" | grep -oE '[0-9]+' | head -1)
check "turned: ALL says how many left the buffer ($left), and its first packet says it of those before it" \
    "$([ "${left:-0}" -gt 0 ] && grep -qE "^pkt=PacketShark: $left packets before this one are not in this file: they left the buffer$" "$T/w-b2" &&
       echo 1 || echo 0)"

# ---- refusals that leave nothing, and one export at a time (the test build) ------------------------------------
C="$T/c"
open_helper "$HOOKS" "$C" synth:2000:1 POS_CAPTURE_TEST_EXPORT_BATCH=4
ask 'start synth0 headers 0 all 0'
sleep 2
ask 'stop'
wait_for "$C" '^state\tstopped\t' 5
# one write, read in one go: the export has begun when the others arrive
ask $'export 20 0 0 0 0 0 0 - -\nexport 21 0 1 0 0 0 0 - -\nxcount 22 0 0 0 0 0 0 - -\nsave'
wait_for "$C" '^export\.(done|fail)\t20\t' 30
close_helper
check "one export at a time: another export and an xcount meanwhile are refused (state), and so is SAVE" \
    "$(reply "$C" 21 | grep -qP '^export\.fail\t21\tstate$' && reply "$C" 22 | grep -qP '^export\.fail\t22\tstate$' &&
       grep -qP '^error\tstate\t' "$C" && reply "$C" 20 | grep -qP '^export\.done\t20\t' && echo 1 || echo 0)"
for v in floor nospace; do
    D="$T/d-$v"
    open_helper "$HOOKS" "$D" synth:2000:1 POS_CAPTURE_TEST_EXPORT_FAIL=$v
    ask 'start synth0 headers 0 all 0'
    sleep 1.5
    ask 'stop'
    wait_for "$D" '^state\tstopped\t' 5
    ls -A "$SV" > "$T/before"
    ask 'export 30 0 0 0 0 0 0 - -'
    wait_for "$D" '^export\.(done|fail)\t30\t' 20
    ask 'export 31 0 2 0 0 0 0 - -'
    wait_for "$D" '^export\.(done|fail)\t31\t' 20
    close_helper
    ls -A "$SV" > "$T/after"
    check "$v: export.fail nospace, pcapng and CSV, and nothing left in the folder" \
        "$(reply "$D" 30 | grep -qP '^export\.fail\t30\tnospace$' && reply "$D" 31 | grep -qP '^export\.fail\t31\tnospace$' &&
           cmp -s "$T/before" "$T/after" && echo 1 || echo 0)"
done
D="$T/d-sync"
open_helper "$HOOKS" "$D" synth:2000:1 POS_CAPTURE_TEST_SYNC_FAIL=export
ask 'start synth0 headers 0 all 0'
sleep 1.5
ask 'stop'
wait_for "$D" '^state\tstopped\t' 5
ls -A "$SV" > "$T/before"
ask 'export 40 0 3 0 0 0 0 - -'
wait_for "$D" '^export\.(done|fail)\t40\t' 20
close_helper
ls -A "$SV" > "$T/after"
check "a sync that fails: export.fail io, and nothing left" \
    "$(reply "$D" 40 | grep -qP '^export\.fail\t40\tio$' && cmp -s "$T/before" "$T/after" && echo 1 || echo 0)"

# ---- durability: an export cut short ---------------------------------------------------------------------------
# The guarantee, whatever the timing: no final name is ever on a file that is
# not whole, and an export ended by a signal leaves no part file. A turn of
# one packet makes it likely the signal comes halfway; the checks hold
# either way, and say which it was.
all_whole() {
    local f
    for f in "$SV"/export-*.pcapng; do
        python3 -I "$T/walk.py" "$f" > "$T/w-k" 2>&1
        [ "$(field bad "$T/w-k")" = "0" ] && [ "$(field order "$T/w-k")" = "S,I,T" ] || return 1
    done
    return 0
}
# cut_short <out> <req> <signal>: a FULL capture, an export of it, the signal on its first progress line
cut_short() {
    local i=0
    open_helper "$HOOKS" "$1" synth:20000:3 POS_CAPTURE_TEST_EXPORT_BATCH=1
    ask 'start synth0 full 0 all 0'
    sleep 2
    ask 'stop'
    wait_for "$1" '^state\tstopped\t' 5
    ask "export $2 0 0 0 0 0 0 - -"
    while [ $i -lt 500 ] && ! grep -qP "^export\.run\t$2\t" "$1"; do
        sleep 0.01
        i=$((i + 1))
    done
    kill "-$3" "$hp"
    exec 7>&-
    wait "$hp" 2> /dev/null
    hp=
}
E="$T/e"
cut_short "$E" 50 TERM
was=$(grep -qP '^export\.done\t50\t' "$E" && echo "whole before the signal" || echo "halfway")
check "an export ended by a signal ($was) leaves no part file, and every final name holds a whole file" \
    "$([ -z "$(ls -A "$SV" | grep '^\.export-.*\.part$')" ] && all_whole && echo 1 || echo 0)"
E="$T/e9"
cut_short "$E" 60 9
was=$(grep -qP '^export\.done\t60\t' "$E" && echo "whole before the kill" || echo "halfway")
part=$(ls -A "$SV" | grep '^\.export-.*\.part$' | head -1)
check "killed outright ($was): every final name holds a whole file; what was cut stays a hidden part (${part:-none})" \
    "$(all_whole && { [ -n "$part" ] || grep -qP '^export\.done\t60\t' "$E"; } && echo 1 || echo 0)"
if [ -n "$part" ]; then
    touch -d '-11 minutes' "$SV/$part"
    { printf 'start synth0 headers 0 all 0\n'; sleep 0.6; printf 'quit\n'; } | "$HELPER" session --source synth:2000:1 > "$T/sweep" 2>&1
    check "and the next START sweeps an export's abandoned part as it sweeps SAVE's" \
        "$([ ! -e "$SV/$part" ] && echo 1 || echo 0)"
fi

# ---- AIR, and a reopened capture ---------------------------------------------------------------------------------
F="$T/f"
open_helper "$HELPER" "$F" synth:2000:1
ask 'start air0 headers 0 all 0 air 20:250:1,6,11'
sleep 2
ask 'stop'
wait_for "$F" '^state\tstopped\t' 5
xp "$F" 70 0 0 0 0 0 0 - -
xp "$F" 72 0 2 2 0 0 0 - -
xp "$F" 74 0 3 0 0 0 0 - -
ask 'export 76 4 0 0 0 0 0 sig:0 -'
ask 'export 77 2 0 0 1 0 0 - -'
ask 'export 78 0 2 0 0 0 0 - -'
wait_for "$F" '^export\.(done|fail)\t78\t' 10
close_helper
na=$(reply "$F" 71 | cut -f7)
python3 -I "$T/walk.py" "$SV/$na" > "$T/w-air" 2>&1
nd=$(reply "$F" 73 | cut -f7)
python3 -I "$T/csv.py" "$SV/$nd" > "$T/c-air" 2>&1
nh=$(reply "$F" 75 | cut -f7)
python3 -I "$T/html.py" "$SV/$nh" > "$T/h-air" 2>&1
check "AIR pcapng: radiotap, the names pseudonymised as SAVE does, no finding" \
    "$([ "$(field linktype "$T/w-air")" = "127" ] && [ "$(field bad "$T/w-air")" = "0" ] &&
       grep -q "^shb=PacketShark: AIR: each network name is replaced by the session's pseudonym of it$" "$T/w-air" &&
       ! grep -qE '^pkt=PacketShark: (RETRANSMISSION|CONNECTION RESET|DNS)' "$T/w-air" && echo 1 || echo 0)"
check "AIR DEVICES: access points and stations, every station by its pseudonym ($(cat "$T/c-air"))" \
    "$(grep -q 'kinds_ok=1 kind_set=1 names=0 lead=1 crlf=1' "$T/c-air" && grep -q '^ACCESS POINT,' "$SV/$nd" &&
       grep -q '^STATION,' "$SV/$nd" && ! grep '^STATION,' "$SV/$nd" | grep -qv '^STATION,0e:' && echo 1 || echo 0)"
check "AIR: no finding and no flow to export (badscope), no FLOWS table (empty), a report that says it draws none" \
    "$(reply "$F" 76 | grep -qP '\tbadscope$' && reply "$F" 77 | grep -qP '\tbadscope$' && reply "$F" 78 | grep -qP '\tempty$' &&
       grep -q '^script=0 http=0 import=0 url=0 names=0 ' "$T/h-air" && grep -q 'AIR draws no conclusions' "$SV/$nh" && echo 1 || echo 0)"
G="$T/g"
{ printf 'reopen %s\n' "$saved"; sleep 1.5; printf 'export 80 0 0 0 0 0 0 - -\n'; sleep 1; printf 'quit\n'; } |
    "$HELPER" session > "$G" 2>&1
ng=$(reply "$G" 80 | cut -f7)
python3 -I "$T/walk.py" "$SV/$ng" > "$T/w-g" 2>&1
check "a reopened capture is exported, its file named as the source ($ng)" \
    "$(grep -q "^shb=PacketShark: EXPORT of $saved (reopened)$" "$T/w-g" && [ "$(field bad "$T/w-g")" = "0" ] &&
       [ "$(field epb "$T/w-g")" = "$(field epb "$T/w-all")" ] && echo 1 || echo 0)"

# Audit 2026-12-17, H2: what the export of a reopened capture says of it is
# its record's: HEADERS, the times it was captured at, its filter; never
# FULL, the reopening's time or EVERYTHING.
rec_utc() { python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["capture"][sys.argv[2]] or "")' "$SV/${saved%.*}.json" "$1"; }
st_utc=$(rec_utc started_utc)
check "H2: the reopened HEADERS capture's export says HEADERS, never FULL, and that it was reopened" \
    "$(grep -q '^shb=PacketShark: HEADERS: headers and network plumbing only, no payload$' "$T/w-g" &&
       ! grep -q '^shb=PacketShark: FULL' "$T/w-g" && grep -q '^shb=PacketShark: a saved capture reopened: ' "$T/w-g" &&
       grep -q '^shb=PacketShark: reopened ' "$T/w-g" && grep -q '^shb=PacketShark: exported ' "$T/w-g" && echo 1 || echo 0)"
check "H2: and the times it was captured at, from its record ($st_utc), not the reopening's" \
    "$( { [ -z "$st_utc" ] && grep -q '^shb=PacketShark: when it was captured: not known' "$T/w-g"; } ||
        grep -q "^shb=PacketShark: captured from $st_utc to " "$T/w-g" && echo 1 || echo 0)"
H="$T/hf"
open_helper "$HELPER" "$H" synth:2000:1
ask 'start synth0 headers 0 all 0'
sleep 1.2
ask 'stop'
wait_for "$H" '^state\tstopped\t' 5
ask 'save'
wait_for "$H" '^saved\tdone\t' 20
close_helper
savedf=$(grep -P '^saved\tdone\t' "$H" | head -1 | cut -f6)
# The generator applies no capture filter, and its record says so; a live
# capture under IP AND ARP is stood for by its record saying so (the reader
# checks a record against its file's packets and size only, which stay).
python3 -I -c 'import json,sys; p=sys.argv[1]; d=json.load(open(p)); d["capture"]["capture_filter"]="ip"; open(p,"w").write(json.dumps(d))' \
    "$SV/${savedf%.*}.json"
{ printf 'reopen %s\n' "$savedf"; sleep 1.5; printf 'export 90 0 0 0 0 0 0 - -\n'; sleep 1.5; printf 'export 91 0 3 0 0 0 0 - -\n'; sleep 1.5
  printf 'quit\n'; } |
    "$HELPER" session > "$T/hf2" 2>&1
nf=$(reply "$T/hf2" 90 | cut -f7)
nr=$(reply "$T/hf2" 91 | cut -f7)
python3 -I "$T/walk.py" "$SV/$nf" > "$T/w-hf" 2>&1
grep -P '^export\.(done|fail)\t9[01]\t' "$T/hf2" | cut -f1-3 | sed 's/^/     /'
check "H2: a capture whose record says IP AND ARP, reopened, says so in the section and the report, not EVERYTHING ($savedf)" \
    "$([ -n "$savedf" ] && grep -q '^shb=PacketShark: capture filter: IP AND ARP$' "$T/w-hf" &&
       ! grep -q '^shb=PacketShark: capture filter: EVERYTHING' "$T/w-hf" && grep -q 'capture filter: IP AND ARP' "$SV/$nr" &&
       grep -q '<td>HEADERS: headers and network plumbing only, no payload</td>' "$SV/$nr" && echo 1 || echo 0)"
rm -f "$SV/$savedf" "$SV/${savedf%.*}.json" "$SV/$nf" "$SV/$nr"

# H1, end to end: a FULL capture saved, reopened with its record, with one
# that says HEADERS, and with none. Only the first is exported as FULL.
H="$T/h1"
open_helper "$HELPER" "$H" synth:2000:1
ask 'start synth0 full 0 all 0'
sleep 1.2
ask 'stop'
wait_for "$H" '^state\tstopped\t' 5
ask 'save'
wait_for "$H" '^saved\tdone\t' 20
close_helper
saved1=$(grep -P '^saved\tdone\t' "$H" | head -1 | cut -f6)
rec1="$SV/${saved1%.*}.json"
# h1_export <tag>: ALL as pcapng, pcap, the PORT table and the report; their sizes and words
h1_export() {
    { printf 'reopen %s\n' "$saved1"; sleep 1.5
      printf 'export 90 0 0 0 0 0 0 - -\n'; sleep 0.7; printf 'export 91 0 1 0 0 0 0 - -\n'; sleep 0.7
      printf 'export 92 0 2 4 0 0 0 - -\n'; sleep 0.7; printf 'export 93 0 3 0 0 0 0 - -\n'; sleep 0.7; printf 'quit\n'; } |
        "$HELPER" session > "$T/h1-$1" 2>&1
    local r n
    for r in 90 91 92 93; do
        n=$(reply "$T/h1-$1" $r | cut -f7)
        cp "$SV/$n" "$T/h1-$1-$r" 2>/dev/null && rm -f "$SV/$n"
    done
}
h1_export full
cp "$rec1" "$T/h1.json"
python3 -I -c 'import json,sys; p=sys.argv[1]; d=json.load(open(p)); d["capture"]["keep"]="maybe"; open(p,"w").write(json.dumps(d))' "$rec1"
h1_export odd
rm -f "$rec1"
h1_export none
size() { stat -c %s "$T/h1-$1" 2>/dev/null || echo 0; }
check "H1: a FULL capture reopened with its record is exported FULL ($(size full-90) B pcapng, $(size full-91) B pcap)" \
    "$(grep -aq 'FULL: every byte captured' "$T/h1-full-90" && grep -q 'here, the capture kept FULL' "$T/h1-full-92" &&
       grep -q 'named as the FULL capture file names them' "$T/h1-full-93" && echo 1 || echo 0)"
for t in odd none; do
    check "H1: with $([ $t = odd ] && echo 'a record whose mode is no mode' || echo 'no record') it is exported as HEADERS is: payload left out ($(size $t-90) B, $(size $t-91) B), and it says so" \
        "$([ "$(size $t-90)" -gt 1000 ] && [ "$(size $t-91)" -gt 1000 ] && [ "$(size $t-90)" -lt "$(size full-90)" ] &&
           [ "$(size $t-91)" -lt "$(size full-91)" ] && grep -aq 'mode not known: no readable record says it; written as under HEADERS' "$T/h1-$t-90" &&
           ! grep -aq 'FULL: every byte' "$T/h1-$t-90" && ! grep -q 'kept FULL' "$T/h1-$t-92" && ! grep -q 'as the FULL capture file' "$T/h1-$t-93" &&
           grep -q 'Payload: left out' "$T/h1-$t-93" && echo 1 || echo 0)"
done
rm -f "$SV/$saved1"

echo "pos_capture_export_test: $failed failure(s)"
exit $((failed > 0))
