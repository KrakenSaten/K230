#!/bin/bash
# SAVE's pcapng (EVIDENCE OUT; docs/apps/packetshark/EVIDENCE.md §1; ADR-016
# amendment 9, proposed), end to end through pos-capture, driven through
# pipes, and what the host's tcpdump makes of it.
#
#   tests/pos_capture_pcapng_test.sh <pos-capture> <ppc_mkfixtures>
#
# What is checked:
#   - `save` and `save pcapng` write capture-<stamp>.pcapng, `save pcap` a
#     classic .pcap, each under a stem of its own; another word is refused;
#   - the pcapng, walked block by block here: one section, one interface
#     (Ethernet or radiotap, nanoseconds, HEADERS or FULL), a packet block
#     for every packet SAVE counted, the statistics last (frames seen and
#     packets in the file; no drop counters for a replay, which counts none);
#     every block's two lengths agree;
#   - its words: the section says the mode, the source, where losses are
#     counted, what was counted and not stored, what left the buffer and the
#     capture filter; packets carry only PacketShark's own sentences - the
#     findings, the mark on the first packet at or after it, and, once the
#     buffer has turned, the packets before the first one that are not in
#     the file - and never a name from a packet;
#   - `pos-capture decode` reads pcapng: the pcapng and the classic save of
#     one capture decode to the same rows, and so do the fixtures written as
#     pcapng (by PacketShark's writer, and by hand in microseconds, as
#     another tool writes it) and the .pcap each was made from;
#   - the host's tcpdump, when there is one (4.99.1 with libpcap 1.10.1 on
#     the build host; Wireshark and tshark are not installed and are not
#     claimed): it reads every file without a complaint, counts the packets
#     SAVE wrote, prints the same packets at the same nanosecond for the
#     pcapng and the classic save, and its times agree with `decode`'s.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
MKFIX=$(readlink -f "${2:?ppc_mkfixtures}")
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

if ! command -v python3 > /dev/null 2>&1; then
    echo "FAIL python3 is needed to walk the files"
    exit 1
fi
T=$(mktemp -d)
SV="$PWD/out/packetshark-pcapng-test"
trap 'rm -rf "$T" "$SV"' EXIT
rm -rf "$SV"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0 POCKETOS_CAPTURES_DIR="$SV"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log" "$T/fx"

# The walker: a pcapng's blocks, its options, what it says.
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
off, blocks, bad = 0, [], 0
shb_comments, pkt_comments, epb, dirs = [], [], 0, set()
first_comments = None
isb = {}
idb = {}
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
        bom, major, minor = struct.unpack('<IHH', b[8:16])
        say('shb', '%08x/%d.%d' % (bom, major, minor))
        for c, v in opts(b, 24, ln - 4):
            if c == 1:
                shb_comments.append(v.decode('utf-8'))
            elif c == 3:
                say('shb_os', v.decode())
            elif c == 4:
                say('shb_userappl', v.decode())
    elif t == 1:
        lt, _, snap = struct.unpack('<HHI', b[8:16])
        idb['linktype'], idb['snaplen'] = lt, snap
        for c, v in opts(b, 16, ln - 4):
            if c == 9:
                idb['tsresol'] = v[0]
            elif c == 3:
                idb['description'] = v.decode()
            elif c == 2:
                idb['name'] = v.decode()
            elif c == 11:
                idb['filter'] = '%d:%s' % (v[0], v[1:].decode())
    elif t == 6:
        epb += 1
        cap = struct.unpack('<I', b[20:24])[0]
        cs = []
        for c, v in opts(b, 28 + ((cap + 3) & ~3), ln - 4):
            if c == 1:
                cs.append(v.decode('utf-8'))
            elif c == 2:
                dirs.add(struct.unpack('<I', v)[0] & 3)
        if first_comments is None:
            first_comments = cs
        pkt_comments.extend(cs)
    elif t == 5:
        for c, v in opts(b, 20, ln - 4):
            isb[c] = v
    off += ln
say('bad', bad)
say('order', ','.join({0x0A0D0D0A: 'S', 1: 'I', 6: 'P', 5: 'T'}.get(x, '?') for x in blocks if x != 6) + '/%d' % epb)
say('blocks_first_last', '%s,%s' % (blocks[0] if blocks else '', blocks[-1] if blocks else ''))
say('epb', epb)
for k in ('linktype', 'snaplen', 'tsresol', 'description', 'name', 'filter'):
    say('idb_' + k, idb.get(k))
for i, line in enumerate(shb_comments):
    say('shb_comment', line)
u64 = lambda v: struct.unpack('<Q', v)[0]
say('isb_ifrecv', u64(isb[4]) if 4 in isb else None)
say('isb_usrdeliv', u64(isb[8]) if 8 in isb else None)
say('isb_drops', '%s,%s' % (u64(isb[5]) if 5 in isb else None, u64(isb[7]) if 7 in isb else None))
say('isb_times', int(2 in isb and 3 in isb))
words = r'(RETRANSMISSION|CONNECTION RESET|DNS FAILURE|DESTINATION UNREACHABLE|SYN NOT ANSWERED|DNS QUERY NOT ANSWERED)'
mark = r'MARK \d+ \u00b7 \d\d:\d\d into the capture'
gap = r'\d+ packets? before this one (is|are) not in this file: (it|they) left the buffer'
own = re.compile(r'^PacketShark: (%s|%s|%s)$' % (words, mark, gap))
say('pkt_comments', len(pkt_comments))
say('pkt_comments_foreign', sum(1 for c in pkt_comments if not own.match(c)))
say('pkt_findings', sum(1 for c in pkt_comments if re.match(r'^PacketShark: %s$' % words, c)))
say('pkt_marks', sum(1 for c in pkt_comments if re.match(r'^PacketShark: %s$' % mark, c)))
say('first_gap', ''.join(re.findall(r'^PacketShark: (\d+) packets? before', ' '.join(first_comments or []))))
say('dirs', ','.join(str(d) for d in sorted(dirs)))
for c in sorted(set(pkt_comments)):
    say('pkt_comment', c)
say('all_comments_ascii_or_dot', int(all(all(ch.isascii() or ch == '\u00b7' for ch in c) for c in shb_comments + pkt_comments)))
print('\n'.join(out))
EOF
field() { grep "^$1=" "$2" | head -1 | cut -d= -f2-; }
shb_says() { grep -q "^shb_comment=PacketShark: $1" "$2"; }

# ---- the fixtures as pcapng decode to their .pcap's rows ----------------------------------------
"$MKFIX" "$T/fx" > /dev/null 2>&1
check "the pcapng fixtures are written" "$([ -s "$T/fx/dns-ng.pcapng" ] && [ -s "$T/fx/ng-usec.pcapng" ] && echo 1 || echo 0)"
"$HELPER" decode "$T/fx/dns.pcap" > "$T/dns.rows" 2>&1
"$HELPER" decode "$T/fx/dns-ng.pcapng" > "$T/dns-ng.rows" 2>&1
check "decode: PacketShark's own pcapng of dns.pcap gives its rows ($(grep -vc '^#' "$T/dns.rows") frames)" \
    "$(cmp -s "$T/dns.rows" "$T/dns-ng.rows" && [ "$(grep -vc '^#' "$T/dns.rows")" -gt 0 ] && echo 1 || echo 0)"
"$HELPER" decode "$T/fx/http.pcap" > "$T/http.rows" 2>&1
"$HELPER" decode "$T/fx/ng-usec.pcapng" > "$T/usec.rows" 2>&1
check "decode: a pcapng built by hand in microseconds, with a block to skip, gives http.pcap's rows" \
    "$(cmp -s "$T/http.rows" "$T/usec.rows" && [ "$(grep -vc '^#' "$T/http.rows")" -gt 0 ] && echo 1 || echo 0)"
head -c 200 "$T/fx/dns-ng.pcapng" > "$T/cut.pcapng"
"$HELPER" decode "$T/cut.pcapng" > "$T/cut.rows" 2> "$T/cut.err"
rc=$?
check "decode: a pcapng cut short is refused with its reason ($(cat "$T/cut.err"))" \
    "$([ "$rc" = "1" ] && grep -q 'cut short' "$T/cut.err" && echo 1 || echo 0)"

# ---- a capture saved three ways -------------------------------------------------------------------
{
    printf 'start synth0 headers 0 all 0\n'; sleep 2.5
    printf 'mark\n'; sleep 0.6
    printf 'stop\n'; sleep 0.3
    printf 'save\n'; sleep 2
    printf 'save pcapng\n'; sleep 2
    printf 'save pcap\n'; sleep 2
    printf 'save csv\n'; sleep 0.3
    printf 'stats\n'; sleep 0.3
    printf 'quit\n'
} | "$HELPER" session --source synth:2000:1 > "$T/s1" 2>&1
n1=$(grep -P '^saved\tdone\t' "$T/s1" | sed -n 1p | cut -f6)
n2=$(grep -P '^saved\tdone\t' "$T/s1" | sed -n 2p | cut -f6)
n3=$(grep -P '^saved\tdone\t' "$T/s1" | sed -n 3p | cut -f6)
packets=$(grep -P '^saved\tdone\t' "$T/s1" | sed -n 1p | cut -f3)
seen=$(grep -P '^stats\t' "$T/s1" | tail -1 | cut -f3)
check "save and save pcapng write .pcapng, save pcap writes .pcap, each its own stem ($n1 $n2 $n3)" \
    "$(echo "$n1" | grep -qE '^capture-[0-9-]+\.pcapng$' && echo "$n2" | grep -qE '^capture-[0-9-]+\.pcapng$' &&
       echo "$n3" | grep -qE '^capture-[0-9-]+\.pcap$' && [ "${n1%.pcapng}" != "${n2%.pcapng}" ] &&
       [ "${n2%.pcapng}" != "${n3%.pcap}" ] && [ "${n1%.pcapng}" != "${n3%.pcap}" ] &&
       [ -f "$SV/${n1%.pcapng}.json" ] && [ -f "$SV/${n3%.pcap}.json" ] && echo 1 || echo 0)"
check "save with another word is refused" "$(grep -qP '^error\tbadarg\t' "$T/s1" && echo 1 || echo 0)"
python3 -I "$T/walk.py" "$SV/$n1" > "$T/w1" 2>&1
check "pcapng: every block whole, one section, one interface, $(field epb "$T/w1") packets, the statistics last" \
    "$([ "$(field bad "$T/w1")" = "0" ] && [ "$(field order "$T/w1")" = "S,I,T/$packets" ] &&
       [ "$(field shb "$T/w1")" = "1a2b3c4d/1.0" ] && echo 1 || echo 0)"
check "pcapng: the section names Doors and PacketShark (protocol 13)" \
    "$(field shb_os "$T/w1" | grep -qE '^Doors [0-9]' && field shb_userappl "$T/w1" | grep -qE '^PacketShark .* \(protocol 13\)$' &&
       echo 1 || echo 0)"
check "pcapng: the interface: Ethernet, 65535, nanoseconds, HEADERS, no capture filter, no name for a replay" \
    "$([ "$(field idb_linktype "$T/w1")" = "1" ] && [ "$(field idb_snaplen "$T/w1")" = "65535" ] &&
       [ "$(field idb_tsresol "$T/w1")" = "9" ] && [ "$(field idb_description "$T/w1")" = "HEADERS" ] &&
       [ "$(field idb_filter "$T/w1")" = "None" ] && [ "$(field idb_name "$T/w1")" = "None" ] && echo 1 || echo 0)"
check "pcapng: the section says the mode, the source, where losses are counted, what was not stored, the filter" \
    "$(shb_says 'HEADERS: headers and network plumbing only, no payload$' "$T/w1" &&
       shb_says 'a replayed or generated source, not an interface; Ethernet$' "$T/w1" &&
       shb_says 'a replay: no loss is counted$' "$T/w1" &&
       shb_says '[0-9][0-9]* frames* w[a-z]* counted but not stored: the capture fell behind$' "$T/w1" &&
       shb_says '0 packets of this capture left the buffer before this file was written: not in it$' "$T/w1" &&
       shb_says 'capture filter: EVERYTHING$' "$T/w1" && echo 1 || echo 0)"
check "pcapng: the statistics: frames seen ($seen), packets in the file ($packets); a replay's drops left out; start and end" \
    "$([ "$(field isb_ifrecv "$T/w1")" = "$seen" ] && [ "$(field isb_usrdeliv "$T/w1")" = "$packets" ] &&
       [ "$(field isb_drops "$T/w1")" = "None,None" ] && [ "$(field isb_times "$T/w1")" = "1" ] && echo 1 || echo 0)"
check "pcapng: packets say only PacketShark's own sentences: $(field pkt_findings "$T/w1") findings, $(field pkt_marks "$T/w1") mark" \
    "$([ "$(field pkt_comments_foreign "$T/w1")" = "0" ] && [ "$(field pkt_findings "$T/w1")" -gt 0 ] 2> /dev/null &&
       [ "$(field pkt_marks "$T/w1")" = "1" ] && [ "$(field all_comments_ascii_or_dot "$T/w1")" = "1" ] && echo 1 || echo 0)"
# The synthetic source knows the direction of its own frames only (outgoing),
# so the decoder marks those PPC_F_DIRKNOWN and nothing else: the file says
# outbound for them and claims no direction for the rest.
check "pcapng: a direction only where the record knows one (the source's own frames: outbound)" \
    "$([ "$(field dirs "$T/w1")" = "2" ] && echo 1 || echo 0)"
check "pcapng: no name from a packet in any comment" \
    "$(grep -q '^pkt_comment=' "$T/w1" && ! grep '^\(shb_comment\|pkt_comment\)=' "$T/w1" | grep -qi 'example\.\|\.invalid' &&
       echo 1 || echo 0)"
"$HELPER" decode "$SV/$n2" > "$T/ng.rows" 2>&1
"$HELPER" decode "$SV/$n3" > "$T/pc.rows" 2>&1
# The pcapng keeps the direction the record knew (epb_flags); the classic
# file has none, so decode shows its own frames as it shows any frame of
# unknown direction. Every other column is the same.
dir_differs=$(paste "$T/ng.rows" "$T/pc.rows" | awk -F'\t' '!/^#/ { n = NF / 2; for (i = 1; i <= n; i++) if (i != 3 && $i != $(i + n)) bad++; if ($3 != $(3 + n)) { if ($3 != "out") bad++; d++ } } END { print (bad ? "bad" : d + 0) }')
check "decode: the pcapng and the classic save of one capture give the same $packets rows, but the $dir_differs own frames the pcapng knows as out" \
    "$([ "$(grep -vc '^#' "$T/ng.rows")" = "$packets" ] && [ "$(grep -vc '^#' "$T/pc.rows")" = "$packets" ] &&
       [ "$dir_differs" != "bad" ] && [ "$dir_differs" -gt 0 ] 2> /dev/null && echo 1 || echo 0)"
s1=$(stat -c %s "$SV/$n2")
s3=$(stat -c %s "$SV/$n3")
echo "note pcapng $s1 B, pcap $s3 B for $packets packets: $(( (s1 - s3) / packets )) B a packet more (host, synthetic HEADERS traffic)"

# ---- the buffer turned: the first packet says what is not in the file ----------------------------
{
    printf 'start synth0 headers 0 all 0\n'; sleep 4.5
    printf 'stop\n'; sleep 0.3
    printf 'save\n'; sleep 5
    printf 'quit\n'
} | "$HELPER" session --source synth:25000:2 > "$T/s2" 2>&1
n4=$(grep -P '^saved\tdone\t' "$T/s2" | head -1 | cut -f6)
python3 -I "$T/walk.py" "$SV/$n4" > "$T/w2" 2>&1
left=$(grep '^shb_comment=PacketShark: [0-9]* packets of this capture left the buffer' "$T/w2" | grep -oE '[0-9]+' | head -1)
check "turned: the section counts the packets that left the buffer ($left), the first packet says it of those before it" \
    "$([ -n "$n4" ] && [ "${left:-0}" -gt 0 ] && [ "$(field first_gap "$T/w2")" = "$left" ] &&
       [ "$(field pkt_comments_foreign "$T/w2")" = "0" ] && [ "$(field bad "$T/w2")" = "0" ] && echo 1 || echo 0)"

# ---- AIR: radiotap in the interface ----------------------------------------------------------------
{
    printf 'start air0 headers 0 all 0 air 20:250:1,6,11\n'; sleep 2
    printf 'stop\n'; sleep 0.3
    printf 'save\n'; sleep 2
    printf 'quit\n'
} | "$HELPER" session --source synth:2000:1 > "$T/s3" 2>&1
n5=$(grep -P '^saved\tdone\t' "$T/s3" | head -1 | cut -f6)
python3 -I "$T/walk.py" "$SV/$n5" > "$T/w3" 2>&1
check "AIR: a pcapng of link type 127, its names the session's pseudonyms, no finding claimed" \
    "$([ -n "$n5" ] && [ "$(field idb_linktype "$T/w3")" = "127" ] && [ "$(field bad "$T/w3")" = "0" ] &&
       shb_says "AIR: each network name is replaced by the session's pseudonym of it$" "$T/w3" &&
       [ "$(field pkt_findings "$T/w3")" = "0" ] &&
       echo 1 || echo 0)"

# ---- the host's tcpdump ----------------------------------------------------------------------------
if ! command -v tcpdump > /dev/null 2>&1; then
    echo "skip tcpdump is not installed: the interoperability checks are not run"
else
    echo "note $(tcpdump --version 2>&1 | head -2 | tr '\n' ' ')"
    # td <file> <out>: every packet's line, nanosecond times since 1970; its
    # complaints apart (only the "reading from file" line is expected)
    td() { tcpdump -r "$1" -n --nano -tt > "$2" 2> "$2.err"; echo $?; }
    quiet() { [ -z "$(grep -v '^reading from file ' "$1.err")" ]; }
    frames() { grep -c '^[0-9]' "$1"; }
    rc1=$(td "$SV/$n2" "$T/t-ng")
    rc2=$(td "$SV/$n3" "$T/t-pc")
    check "tcpdump: reads the pcapng without a complaint (comments, statistics), $(frames "$T/t-ng") packets" \
        "$([ "$rc1" = "0" ] && quiet "$T/t-ng" && [ "$(frames "$T/t-ng")" = "$packets" ] && echo 1 || echo 0)"
    check "tcpdump: reads the classic save, the same count" \
        "$([ "$rc2" = "0" ] && quiet "$T/t-pc" && [ "$(frames "$T/t-pc")" = "$packets" ] && echo 1 || echo 0)"
    check "tcpdump: the pcapng and the classic save print the same packets at the same nanosecond" \
        "$(cmp -s "$T/t-ng" "$T/t-pc" && echo 1 || echo 0)"
    # decode's times are microseconds since the first packet, cut down
    python3 -I - "$T/t-ng" "$T/ng.rows" > "$T/t-cmp" << 'EOF'
import sys
td = [l.split(' ', 1)[0] for l in open(sys.argv[1]) if l[:1].isdigit()]
ns = [int(t.split('.')[0]) * 10**9 + int(t.split('.')[1]) for t in td]
rows = [l.split('\t') for l in open(sys.argv[2]) if not l.startswith('#')]
us = [int(r[1]) for r in rows]
print(int(len(ns) == len(us) and len(ns) > 0 and all((n - ns[0]) // 1000 == u for n, u in zip(ns, us))))
EOF
    check "tcpdump: its times agree with decode's, packet for packet" "$(cat "$T/t-cmp")"
    rc4=$(td "$SV/$n4" "$T/t-turn")
    check "tcpdump: reads the turned capture's pcapng, its gap comment no trouble ($(frames "$T/t-turn") packets)" \
        "$([ "$rc4" = "0" ] && quiet "$T/t-turn" &&
           [ "$(frames "$T/t-turn")" = "$(grep -P '^saved\tdone\t' "$T/s2" | head -1 | cut -f3)" ] && echo 1 || echo 0)"
    rc5=$(td "$SV/$n5" "$T/t-air")
    check "tcpdump: reads AIR's pcapng as radiotap 802.11" \
        "$([ "$rc5" = "0" ] && quiet "$T/t-air" && grep -q 'IEEE802_11_RADIO' "$T/t-air.err" &&
           [ "$(frames "$T/t-air")" = "$(grep -P '^saved\tdone\t' "$T/s3" | head -1 | cut -f3)" ] && echo 1 || echo 0)"
    td "$T/fx/dns-ng.pcapng" "$T/t-fx1" > /dev/null
    td "$T/fx/dns.pcap" "$T/t-fx2" > /dev/null
    check "tcpdump: the writer's pcapng fixture prints as the .pcap it was made from" \
        "$(cmp -s "$T/t-fx1" "$T/t-fx2" && quiet "$T/t-fx1" && [ "$(frames "$T/t-fx1")" -gt 0 ] && echo 1 || echo 0)"
    td "$T/fx/ng-usec.pcapng" "$T/t-fx3" > /dev/null
    td "$T/fx/http.pcap" "$T/t-fx4" > /dev/null
    check "tcpdump: the hand-built microsecond pcapng prints as the .pcap it was made from" \
        "$(cmp -s "$T/t-fx3" "$T/t-fx4" && quiet "$T/t-fx3" && [ "$(frames "$T/t-fx3")" -gt 0 ] && echo 1 || echo 0)"
    echo "skip tcpdump 4.99 writes no pcapng (-w writes classic pcap): a file libpcap itself wrote is not read here"
fi

echo "pos_capture_pcapng_test: $failed failure(s)"
exit $((failed > 0))
