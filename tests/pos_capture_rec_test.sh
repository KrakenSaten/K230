#!/bin/bash
# RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md; ADR-016
# amendment 10) end to end through pos-capture, driven through a
# pipe, on the synthetic source and a replayed file: what `start ... rec`
# puts in the captures folder, and what `hopen` and `hwindow` make of it.
#
#   tests/pos_capture_rec_test.sh <pos-capture> <pos-capture-testhooks> <ppc_mkfixtures>
#
# The files are read by tests/pos_capture_rec_read.py (the journal, the
# blocks, the sums, none of PacketShark's code) and by the host's tcpdump.
#
# What is checked:
#   - a recording as it runs: its folder (0700, the files 0600), its `rec`
#     lines, its end; each file a whole pcapng, the packets' numbers without
#     a hole, the same packets SAVE writes of the same capture, which SAVE
#     and EXPORT still do after it; HOLD and a MARK in it; nothing of a name
#     in the journal, no folder's name in the log; every other file in the
#     captures folder untouched;
#   - a START that is refused leaves nothing: FULL, promiscuous, AIR, no
#     limit, a budget out of range, a radiotap file, a source that cannot be
#     opened, no folder, a privilege drop that fails;
#   - hours on the source's own clock: the limit ends it, a bucket for every
#     ten seconds, eight flows a minute, and the same answers to `hist`,
#     `hevents` and `hflows` from the helper that made it and from one that
#     opened it;
#   - WHEN FULL: KEEP THE NEWEST inside its budget, its oldest files gone, a
#     mark's kept; STOP at the budget, nothing removed;
#   - a card that stands still (the writer stopped with SIGSTOP): the
#     capture's own counts and its answers go on, what was not written is
#     counted and said;
#   - a card that fails (the test build's faults): the recording ends, says
#     why, and says no more of itself than the card has; the same again from
#     one that opens it;
#   - the end in every way: `quit`, the shell gone, SIGTERM, the helper
#     killed, both killed, after which `hopen` closes it, once;
#   - files somebody removed, from a recording that has its end and from one
#     that was interrupted: their time is SUMMARY ONLY, they are counted, and
#     nothing of a finished recording is changed by opening it;
#   - as root (`wsl -u root`, the unit's case) also whose the files are, and
#     what the writer is and holds;
#   - `hwindow`: the buffer holds the files' packets of the stretch and no
#     other, the packet asked for found, the first never pushed out when the
#     stretch is more than the buffer holds, a clock step inside it no jump.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
HOOKS=$(readlink -f "${2:?pos-capture-testhooks}")
MKFIX=$(readlink -f "${3:?ppc_mkfixtures}")
READ="$PWD/tests/pos_capture_rec_read.py"
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

if ! command -v python3 > /dev/null 2>&1; then
    echo "FAIL python3 is needed to read the recordings"
    exit 1
fi
T=$(mktemp -d)
SVP="$PWD/out/packetshark-rec-test"
SV="$SVP/Captures"
pids=
cleanup() {
    for p in $pids; do kill -CONT "$p" 2> /dev/null; kill -9 "$p" 2> /dev/null; done
    rm -rf "$T" "$SVP"
}
trap cleanup EXIT
rm -rf "$SVP"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0 POCKETOS_CAPTURES_DIR="$SV"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log" "$T/fx"

field() { grep "^$1=" "$2" | head -1 | cut -d= -f2-; }
rname() { grep -P '^rec\t' "$1" | head -1 | cut -f3; }       # a run's recording
phases() { grep -P '^rec\t' "$1" | cut -f2 | uniq | tr '\n' ' '; }
lastrec() { grep -P '^rec\t' "$1" | tail -1 | cut -f"$2"; }
state_of() { grep -P '^state\t' "$1" | tail -1 | cut -f2-3 | tr '\t' ' '; }
states() { grep -P "^hist\.col\t$2\t" "$1" | cut -f21 | sort -u | tr '\n' ' '; } # of an answer to hist: 1 SUMMARY ONLY, 2 PARTLY, 3 KEPT
stat_of() { grep -P '^stats\t' "$1" | tail -1 | cut -f"$2"; } # 3 seen 4 stored 5 held 8 shed
read_rec() { python3 -I "$READ" check "$SV/$1" > "$2" 2>&1; }
sound() { [ "$(field bad "$1")" = "none" ] && [ "$(field torn "$1")" = "0" ] && [ -z "$(field others "$1")" ]; }
# a recording is whole on the card (or 8 s have passed)
settled() {
    local i
    for i in $(seq 80); do
        python3 -I "$READ" check "$SV/$1" 2> /dev/null | grep -q '^ends=1' && return 0
        sleep 0.1
    done
    return 1
}
tcpdump_reads() { # every file, without a complaint, as many packets as $2
    command -v tcpdump > /dev/null 2>&1 || return 0
    local n=0 f
    for f in "$SV/$1"/seg-*.pcapng; do
        tcpdump -r "$f" -n --nano -tt > "$T/td" 2> "$T/td.err" || return 1
        [ -z "$(grep -v '^reading from file ' "$T/td.err")" ] || return 1
        n=$((n + $(grep -c '^[0-9]' "$T/td")))
    done
    [ "$n" = "$2" ]
}

# ---- what else is in the captures folder: never touched ------------------------------------------
mkdir -p "$SV/recording-20250101-000000"
chmod 700 "$SV" "$SV/recording-20250101-000000"
printf 'a capture' > "$SV/capture-20250101-000000.pcapng"
printf '{}' > "$SV/capture-20250101-000000.json"
printf 'an export' > "$SV/export-20250101-000000-all.csv"
printf 'a note' > "$SV/seg-000001.pcapng"
printf 'not ours' > "$SV/recording-20250101-000000/seg-000001.pcapng"
printf 'nor this' > "$SV/recording-20250101-000000/journal.psj"
others() { (cd "$SV" && for f in capture-20250101-* export-20250101-* seg-000001.pcapng recording-20250101-000000/*; do
    sha256sum "$f"; stat -c '%n %Y %a %i' "$f"; done); }
others > "$T/others"

# ---- a recording as it runs -------------------------------------------------------------------------
{
    printf 'start synth0 headers 0 all 60 rec 64 roll\n'; sleep 2.2
    printf 'mark\n'; sleep 0.5
    printf 'hist 7 0 60000 12\n'; sleep 0.3
    printf 'hold 1\n'; sleep 1
    printf 'hold 0\n'; sleep 1.5
    printf 'stop\n'; sleep 1
    printf 'save\n'; sleep 2
    printf 'export 5 0 0 0 0 0 0 - -\n'; sleep 1
    printf 'hist 8 0 60000 12\n'; sleep 0.3
    printf 'stats\n'; sleep 0.2
    printf 'quit\n'
} | "$HELPER" session --source synth:2000:1 > "$T/r1" 2>&1
N1=$(rname "$T/r1")
read_rec "$N1" "$T/c1"
check "a recording: its folder, its phases on, ending, done (${N1:-none}: $(phases "$T/r1"))" \
    "$(echo "$N1" | grep -qE '^recording-[0-9]{8}-[0-9]{6}(-[0-9]+)?$' && [ "$(phases "$T/r1")" = "on ending done " ] && echo 1 || echo 0)"
check "the folder is 0700, every file in it 0600, the journal and whole files alone" \
    "$([ "$(stat -c %a "$SV/$N1")" = "700" ] && [ -z "$(find "$SV/$N1" -type f ! -perm 600)" ] && [ -z "$(field others "$T/c1")" ] &&
       [ "$(field segments "$T/c1")" -ge 1 ] && echo 1 || echo 0)"
check "each file a whole pcapng, its numbers without a hole that is not said, and the sums of the journal ($(field bad "$T/c1"))" \
    "$(sound "$T/c1" && echo 1 || echo 0)"
check "it ended for STOP, and says so: $(field why "$T/c1"), $(lastrec "$T/r1" 5)" \
    "$([ "$(field why "$T/c1")" = "user" ] && [ "$(lastrec "$T/r1" 5)" = "user" ] && [ "$(state_of "$T/r1")" = "stopped user" ] && echo 1 || echo 0)"
check "its figures are the capture's: seen $(field seen "$T/c1"), stored $(field stored "$T/c1"), held $(field held "$T/c1")" \
    "$([ "$(field seen "$T/c1")" = "$(stat_of "$T/r1" 3)" ] && [ "$(field stored "$T/c1")" = "$(stat_of "$T/r1" 4)" ] &&
       [ "$(field held "$T/c1")" = "$(stat_of "$T/r1" 5)" ] && [ "$(field held "$T/c1")" -gt 0 ] && echo 1 || echo 0)"
check "every stored packet is on the card, and the line says so ($(field packets "$T/c1"))" \
    "$([ "$(field packets "$T/c1")" = "$(field stored "$T/c1")" ] && [ "$(field unwritten "$T/c1")" = "0" ] &&
       [ "$(lastrec "$T/r1" 15)" = "$(field packets "$T/c1")" ] && echo 1 || echo 0)"
check "a mark in it, said on one packet; HOLD noted at both ends and flagged" \
    "$([ "$(field marks "$T/c1")" = "1" ] && [ "$(field marks_said "$T/c1")" = "1" ] &&
       field notes "$T/c1" | grep -q 'hold_off:1,hold_on:1' && [ "$(field held_buckets "$T/c1")" -ge 1 ] && echo 1 || echo 0)"
check "packets say only PacketShark's own sentences ($(field comments "$T/c1"))" \
    "$([ "$(field comments "$T/c1")" -gt 10 ] && [ "$(field comments_foreign "$T/c1")" = "0" ] && echo 1 || echo 0)"
sv=$(grep -P '^saved\tdone\t' "$T/r1" | cut -f6)
python3 -I "$READ" same "$SV/$N1" "$SV/${sv:-none}" > "$T/s1" 2>&1
check "SAVE works after it, and writes the same packets: bytes, lengths, times to the nanosecond ($(field packets "$T/s1"))" \
    "$([ -n "$sv" ] && [ "$(field packets "$T/s1")" = "$(stat_of "$T/r1" 4)" ] && [ "$(field differ "$T/s1")" = "0" ] && echo 1 || echo 0)"
check "EXPORT works after it" "$(grep -qP '^export\.done\t5\t' "$T/r1" && echo 1 || echo 0)"
check "the timeline is answered while it runs and after it" \
    "$(grep -qP '^hist\.end\t7$' "$T/r1" && grep -qP '^hist\.end\t8$' "$T/r1" && echo 1 || echo 0)"
check "tcpdump reads every file, $(field packets "$T/c1") packets" "$(tcpdump_reads "$N1" "$(field packets "$T/c1")" && echo 1 || echo 0)"
check "the log names no folder and no file" \
    "$(! grep -qE 'recording-[0-9]|seg-[0-9]' "$T/log/pos-capture.log" && grep -q 'capture: recording to the card' "$T/log/pos-capture.log" &&
       echo 1 || echo 0)"
check "no process is left of it" "$(! pgrep -f "$HELPER session" > /dev/null && echo 1 || echo 0)"

# ---- refused: nothing is left --------------------------------------------------------------------------
ls -A "$SV" > "$T/ls0"
{
    for s in 'full 0 all 60 rec 64 roll' 'headers 1 all 60 rec 64 roll' 'headers 0 all 0 rec 64 roll' \
        'headers 0 all 59 rec 64 roll' 'headers 0 all 86401 rec 64 roll' 'headers 0 all 60 rec 63 roll' \
        'headers 0 all 60 rec 4097 stop' 'headers 0 all 60 rec 64 other' 'headers 0 all 60 air 20:250:1 rec 64 roll'; do
        printf 'start synth0 %s\n' "$s"; sleep 0.1
    done
    printf 'stats\nquit\n'
} | "$HELPER" session --source synth:100:1 > "$T/x1" 2>&1
check "FULL, a mirror port (a shipped build has none), no limit, a limit or a budget out of range, AIR: refused, nothing captured" \
    "$([ "$(grep -cP '^error\tbadarg\t' "$T/x1")" = "8" ] && [ "$(grep -cP '^error\tnomirror\t' "$T/x1")" = "1" ] && ! grep -qP '^state\tcapturing' "$T/x1" && echo 1 || echo 0)"
"$MKFIX" "$T/fx" > /dev/null 2>&1
{ printf 'start air0 headers 0 all 60 rec 64 roll\n'; sleep 0.5; printf 'quit\n'; } |
    "$HELPER" session --source synthair:100:1 > "$T/x2" 2>&1
check "a radiotap source: refused, a recording is never AIR's" \
    "$(grep -qP '^error\tbadarg\t.*AIR' "$T/x2" && ! grep -qP '^state\tcapturing' "$T/x2" && echo 1 || echo 0)"
{ printf 'start eth9 headers 0 all 60 rec 64 roll\n'; sleep 1; printf 'quit\n'; } |
    "$HELPER" session --source "file:$T/not-there.pcap" > "$T/x7" 2>&1
check "a source that cannot be opened, after the folder was made: refused, and the folder goes" \
    "$(grep -qP '^error\tnodev\t' "$T/x7" && ! grep -qP '^state\tcapturing' "$T/x7" && [ "$(ls -A "$SV")" = "$(cat "$T/ls0")" ] && echo 1 || echo 0)"
{ printf 'start synth0 headers 0 all 60 rec 64 roll\n'; sleep 0.5; printf 'quit\n'; } |
    POCKETOS_CAPTURES_DIR=/tmp/packetshark-no "$HELPER" session --source synth:100:1 > "$T/x3" 2>&1
check "no folder to write to: refused" "$(grep -qP '^error\tnodir\t' "$T/x3" && ! grep -qP '^state\tcapturing' "$T/x3" && echo 1 || echo 0)"
for f in 1 2; do
    { printf 'start synth0 headers 0 all 60 rec 64 roll\n'; sleep 1.5; printf 'quit\n'; } |
        POS_CAPTURE_TEST_DROP_FAIL=$f "$HOOKS" session --source synth:100:1 > "$T/x4" 2>&1
    check "a privilege drop that fails ($f) after its folder was made: refused, and the folder goes" \
        "$(grep -qP '^error\tprivilege\t' "$T/x4" && ! grep -qP '^state\tcapturing' "$T/x4" && [ "$(ls -A "$SV")" = "$(cat "$T/ls0")" ] &&
           echo 1 || echo 0)"
done
check "none of them left anything in the captures folder" "$([ "$(ls -A "$SV")" = "$(cat "$T/ls0")" ] && echo 1 || echo 0)"

# ---- hours, on the source's own clock ----------------------------------------------------------------------
# own <out> <start's end> <source> <wait> [commands after it ended]
own() {
    local out=$1 what=$2 src=$3 wait=$4
    shift 4
    {
        printf 'start synth0 headers 0 all %s\n' "$what"
        for _ in $(seq "$((wait * 5))"); do
            sleep 0.2
            grep -qP '^rec\t(done|failed)\t' "$out" 2> /dev/null && break
        done
        for c in "$@"; do printf '%s\n' "$c"; sleep 0.3; done
        printf 'quit\n'
    } | POS_CAPTURE_TEST_CLOCK=source "$HOOKS" session --source "$src" > "$out" 2>&1
}
ASK=('hist 1 0 14400000 120' 'hist 2 3600000 5400000 60' 'hevents 3 0 14400000 0' 'hevents 4 0 14400000 32' 'hflows 5 0 14400000'
    'hflows 6 7200000 7260000')
own "$T/r2" '14400 rec 64 roll' synth:20:3:own 60 "${ASK[@]}"
N2=$(rname "$T/r2")
read_rec "$N2" "$T/c2"
check "four hours at 20 packets a second: the limit ends it ($(field why "$T/c2"), $(field end_ms "$T/c2") ms, $(field packets "$T/c2") packets in $(field segments "$T/c2") files)" \
    "$([ "$(state_of "$T/r2")" = "stopped limit" ] && [ "$(field why "$T/c2")" = "limit" ] && [ "$(field end_ms "$T/c2")" -ge 14400000 ] &&
       [ "$(field end_ms "$T/c2")" -lt 14401000 ] && [ "$(field packets "$T/c2")" -ge 287000 ] && echo 1 || echo 0)"
check "the recording is sound ($(field bad "$T/c2"))" "$(sound "$T/c2" && [ "$(field unwritten "$T/c2")" = "0" ] && echo 1 || echo 0)"
check "a bucket for each ten seconds, none missing; a record of flows for each minute; a file each ten minutes" \
    "$([ "$(field buckets "$T/c2")" = "1440" ] && [ "$(field bucket_holes "$T/c2")" = "0" ] && [ "$(field flow_minutes "$T/c2")" = "240" ] &&
       [ "$(field segments "$T/c2")" = "24" ] && echo 1 || echo 0)"
check "events: the same one again at most once a minute ($(field events "$T/c2") records of $(field event_ids "$T/c2"))" \
    "$([ "$(field event_ids "$T/c2")" -gt 3 ] && [ "$(field events "$T/c2")" -le $((240 * 32)) ] && echo 1 || echo 0)"
j=$(stat -c %s "$SV/$N2/journal.psj")
check "no name a packet carried in the journals, though the packets have them (DNS, DHCP, a switch's own)" \
    "$(! LC_ALL=C grep -aqiE 'example|desk-|sw-access' "$SV/$N1/journal.psj" "$SV/$N2/journal.psj" &&
       LC_ALL=C grep -aq 'example' "$SV/$N2/seg-000001.pcapng" && LC_ALL=C grep -aq 'desk-' "$SV/$N2/seg-000001.pcapng" && echo 1 || echo 0)"
echo "note four hours of events, flows and buckets: a journal of $j B, $((j / 240)) B a minute"
hread() { # <out> <what> [commands]: a helper that opens a recording
    local out=$1 what=$2
    shift 2
    { printf '%s\n' "$what"; sleep 2; for c in "$@"; do case $c in sleep*) $c ;; *) printf '%s\n' "$c"; sleep 0.3 ;; esac; done
      printf 'quit\n'; } |
        "$HELPER" session > "$out" 2>&1
}
hread "$T/h2" "hopen $N2" "${ASK[@]}" save mark 'stats'
check "hopen: read and said: $(grep -P '^rec\t' "$T/h2" | cut -f2,5,6 | tr '\t' ' '), no packet" \
    "$([ "$(phases "$T/h2")" = "read " ] && [ "$(lastrec "$T/h2" 5)" = "limit" ] && grep -qP '^rec\.info\t' "$T/h2" &&
       [ "$(state_of "$T/h2")" = "stopped end" ] && [ "$(stat_of "$T/h2" 3)" = "0" ] && echo 1 || echo 0)"
check "hopen: confined, and it takes no SAVE and no MARK" \
    "$(grep -qP '^note\tseccomp\t' "$T/h2" && grep -qP '^saved\tfail\t.*\treopened$' "$T/h2" &&
       grep -qP '^error\tstate\ta reopened capture takes no mark$' "$T/h2" && echo 1 || echo 0)"
python3 -I "$READ" hist "$T/r2" > "$T/a1"
python3 -I "$READ" hist "$T/h2" > "$T/a2"
check "the helper that made it and the one that opened it answer the same ($(grep -c . "$T/a1") lines)" \
    "$([ "$(grep -c '^hist.col' "$T/a1")" = "180" ] && grep -q '^hist.evt' "$T/a1" && grep -q '^hist.flow' "$T/a1" &&
       cmp -s "$T/a1" "$T/a2" && echo 1 || echo 0)"
{ printf 'hist 1 0 1000 10\n'; sleep 0.2; printf 'start synth0 headers 0 all 0\n'; sleep 0.5; printf 'hist 2 0 1000 10\nhevents 3 0 1 0\nhflows 4 0 1\n'
  sleep 0.2; printf 'quit\n'; } | "$HELPER" session --source synth:100:1 > "$T/x5" 2>&1
check "without a recording there is no history to ask" "$([ "$(grep -cP '^error\tnohist\t' "$T/x5")" = "4" ] && echo 1 || echo 0)"

# ---- WHEN FULL ---------------------------------------------------------------------------------------------------
small() { # as own, with small files and a small share
    POS_CAPTURE_TEST_REC_SEG=${SEG:-4000,262144,600000} POS_CAPTURE_TEST_REC_SHARE=${SHARE:-2097152} own "$@"
}
{
    printf 'start synth0 headers 0 all 3600 rec 64 roll\n'; sleep 0.15
    printf 'mark\n'
    for _ in $(seq 150); do sleep 0.2; grep -qP '^rec\t(done|failed)\t' "$T/r3" 2> /dev/null && break; done
    printf 'quit\n'
} | POS_CAPTURE_TEST_REC_SEG=1000,262144,600000 POS_CAPTURE_TEST_REC_SHARE=2097152 POS_CAPTURE_TEST_CLOCK=source \
    "$HOOKS" session --source synth:100:4:own > "$T/r3" 2>&1
N3=$(rname "$T/r3")
read_rec "$N3" "$T/c3"
check "KEEP THE NEWEST: its limit ends it, $(field gone "$T/c3") files removed, oldest first, inside its budget ($(field bad "$T/c3"))" \
    "$(sound "$T/c3" && [ "$(field why "$T/c3")" = "limit" ] && [ "$(field gone "$T/c3")" -gt 50 ] && [ "$(field inside_budget "$T/c3")" = "1" ] &&
       [ "$(field gone_in_order "$T/c3")" = "1" ] && [ "$(field written "$T/c3")" = "$(field stored "$T/c3")" ] && echo 1 || echo 0)"
check "a mark's files are still there ($(field protected "$T/c3") of $(field segments "$T/c3")), its packet saying it" \
    "$([ "$(field protected "$T/c3")" -ge 2 ] && [ "$(field marks_said "$T/c3")" = "1" ] && echo 1 || echo 0)"
small "$T/r4" '3600 rec 64 stop' synth:200:5:own 30
N4=$(rname "$T/r4")
read_rec "$N4" "$T/c4"
check "STOP: the budget ends it ($(state_of "$T/r4"), $(field why "$T/c4")), nothing removed, every stored packet written ($(field bad "$T/c4"))" \
    "$(sound "$T/c4" && [ "$(state_of "$T/r4")" = "stopped storage" ] && [ "$(field why "$T/c4")" = "budget" ] && [ "$(field gone "$T/c4")" = "0" ] &&
       [ "$(field unwritten "$T/c4")" = "0" ] && [ "$(field inside_budget "$T/c4")" = "1" ] && echo 1 || echo 0)"

# ---- a card that stands still --------------------------------------------------------------------------------------
mkfifo "$T/in"
"$HELPER" session --source synth:20000:1 < "$T/in" > "$T/r5" 2>&1 &
hp=$!
pids="$hp"
exec 8> "$T/in"
printf 'start synth0 headers 0 all 600 rec 64 roll\n' >&8
sleep 1.5
wp=$(pgrep -P "$hp" | head -1)
pids="$hp $wp"
st() { awk -v k="$1:" '$1 == k { print $2 }' "/proc/$wp/status"; }
check "the writer is confined: a system call filter and no new privileges" \
    "$([ "$(st Seccomp)" = "2" ] && [ "$(st NoNewPrivs)" = "1" ] && [ "$(st CapEff)" = "0000000000000000" ] && echo 1 || echo 0)"
if [ "$(id -u)" = "0" ]; then
    ls -l "/proc/$wp/fd" > "$T/fds"
    check "started as root it is the capture identity, with no capability left and a network of its own" \
        "$([ "$(st Uid)" = "65532" ] && [ "$(st Gid)" = "65532" ] && [ "$(st CapBnd)" = "0000000000000000" ] &&
           [ "$(readlink "/proc/$wp/ns/net")" != "$(readlink /proc/self/ns/net)" ] &&
           [ "$(stat -c %u:%g "$SV/$(rname "$T/r5")" "$SV/$(rname "$T/r5")/journal.psj" | sort -u)" = "65532:65532" ] && echo 1 || echo 0)"
    check "it holds its two pipes, the folder, the journal and the open file, and nothing of the helper's" \
        "$(! grep -- '->' "$T/fds" | grep -vqE -- '-> (pipe:\[|/$|.*/recording-[0-9-]+(/journal\.psj|/\.seg-[0-9]{6}\.pcapng\.part)?$)' &&
           [ "$(grep -c 'pipe:' "$T/fds")" = "2" ] && echo 1 || echo 0)"
else
    echo "skip not root: the writer's identity, its network and its descriptors are not looked at"
fi
kill -STOP "$wp"
sleep 3
printf 'flows 9 0 0 0 0 0 - 0 24\n' >&8
sleep 0.3
during=$(grep -cP '^stats\t' "$T/r5")
check "the card stands still for seconds: the capture answers as before ($during lines of figures, the flows)" \
    "$([ "$during" -ge 14 ] && grep -qP '^flows\.end\t9$' "$T/r5" && echo 1 || echo 0)"
check "and says how far behind it is ($(grep -P '^rec\t' "$T/r5" | tail -1 | cut -f19) of 1000)" \
    "$([ "$(grep -P '^rec\t' "$T/r5" | tail -1 | cut -f19)" -ge 800 ] && echo 1 || echo 0)"
kill -CONT "$wp"
sleep 1.5
printf 'stop\n' >&8
N5=$(rname "$T/r5")
settled "$N5"
printf 'stats\n' >&8
sleep 0.2
printf 'quit\n' >&8
exec 8>&-
wait "$hp"
pids=
read_rec "$N5" "$T/c5"
check "the capture's own counts are unchanged: all it saw stored ($(stat_of "$T/r5" 3)), none only counted" \
    "$([ "$(stat_of "$T/r5" 3)" = "$(stat_of "$T/r5" 4)" ] && [ "$(stat_of "$T/r5" 8)" = "0" ] && [ "$(stat_of "$T/r5" 3)" -gt 100000 ] && echo 1 || echo 0)"
check "what was not written is counted ($(field unwritten "$T/c5")), said on the packet after it and noted, and the sums hold ($(field bad "$T/c5"))" \
    "$(sound "$T/c5" && [ "$(field unwritten "$T/c5")" -gt 1000 ] && [ "$(field gaps_said "$T/c5")" = "$(field unwritten "$T/c5")" ] &&
       [ "$(field noted_unwritten "$T/c5")" = "$(field unwritten "$T/c5")" ] && [ "$(field unwritten_buckets "$T/c5")" -ge 1 ] && echo 1 || echo 0)"

POS_CAPTURE_TEST_REC_BEHIND=60000,120000 own "$T/r8" '180 rec 64 roll' synth:100:1:own 20 'hist 1 0 60000 6' 'hist 2 70000 110000 4' 'hist 3 130000 180000 5'
read_rec "$(rname "$T/r8")" "$T/c8"
check "a minute the card took nothing of: $(field unwritten "$T/c8") packets, that minute SUMMARY ONLY, the ones beside it KEPT ($(field bad "$T/c8"))" \
    "$(sound "$T/c8" && [ "$(field unwritten "$T/c8")" -ge 5990 ] && [ "$(field unwritten "$T/c8")" -le 6010 ] && [ "$(field gaps_said "$T/c8")" = "$(field unwritten "$T/c8")" ] &&
       [ "$(states "$T/r8" 1)" = "3 " ] && [ "$(states "$T/r8" 2)" = "1 " ] && [ "$(states "$T/r8" 3)" = "3 " ] && echo 1 || echo 0)"

# ---- ended in every way ----------------------------------------------------------------------------------------------
ending() { # <out> <how> [helper]: a recording that runs for 1.5 s, then <how>
    local out=$1 how=$2
    rm -f "$T/in"
    mkfifo "$T/in"
    "${3:-$HELPER}" session --source synth:2000:1 < "$T/in" > "$out" 2>&1 &
    hp=$!
    exec 8> "$T/in"
    printf 'start synth0 headers 0 all 600 rec 64 roll\n' >&8
    sleep 1.5
    wp=$(pgrep -P "$hp" | head -1)
    t0=$(date +%s%N)
    case $how in
        quit) printf 'quit\n' >&8 ;;
        gone) exec 8>&- ;;
        term) kill -TERM "$hp" ;;
        kill) kill -9 "$hp" ;;
        both) kill -9 "$wp" "$hp" ;;
        marked) printf 'mark\n' >&8; sleep 0.5; kill -9 "$hp" ;;
        card) kill -9 "$wp"; sleep 1.5; printf 'save\n' >&8; sleep 1.5; printf 'quit\n' >&8 ;;
    esac
    wait "$hp" 2> /dev/null
    took=$((($(date +%s%N) - t0) / 1000000))
    exec 8>&-
}
for how in quit gone term; do
    ending "$T/e" "$how"
    n=$(rname "$T/e")
    settled "$n"
    read_rec "$n" "$T/ce"
    check "$how: the helper is gone in $took ms, the recording whole and ended for that it was left ($(field why "$T/ce"), $(field bad "$T/ce"))" \
        "$(sound "$T/ce" && [ "$(field why "$T/ce")" = "left" ] && [ "$(field ends "$T/ce")" = "1" ] && [ "$took" -lt 1000 ] &&
           [ "$(field packets "$T/ce")" -gt 2000 ] && echo 1 || echo 0)"
done
ending "$T/e" kill
n=$(rname "$T/e")
settled "$n"
for _ in $(seq 30); do kill -0 "$wp" 2> /dev/null || break; sleep 0.1; done
read_rec "$n" "$T/ce"
check "the helper killed: the writer closes what it has, says so and leaves ($(field why "$T/ce"), $(field packets "$T/ce") packets)" \
    "$(sound "$T/ce" && [ "$(field why "$T/ce")" = "helper" ] && [ "$(field packets "$T/ce")" -gt 2000 ] &&
       ! kill -0 "$wp" 2> /dev/null && echo 1 || echo 0)"
hread "$T/hk" "hopen $n"
check "and it opens as it is" "$([ "$(lastrec "$T/hk" 5)" = "helper" ] && grep -qP '^rec\.info\t' "$T/hk" && echo 1 || echo 0)"
POS_CAPTURE_TEST_REC_SEG=500,65536,600000 ending "$T/e" marked "$HOOKS"
n=$(rname "$T/e")
settled "$n"
read_rec "$n" "$T/ce"
check "killed after a mark that keeps files closed before it: each counted once ($(field protected "$T/ce") of $(field segments "$T/ce") files, $(field bad "$T/ce"))" \
    "$(sound "$T/ce" && [ "$(field why "$T/ce")" = "helper" ] && [ "$(field protected "$T/ce")" -ge 4 ] && echo 1 || echo 0)"
ending "$T/e" both
n=$(rname "$T/e")
read_rec "$n" "$T/ce"
check "both killed: no end, a file still open ($(field others "$T/ce"))" \
    "$([ "$(field ends "$T/ce")" = "0" ] && field others "$T/ce" | grep -qE '^\.seg-[0-9]{6}\.pcapng\.part$' && echo 1 || echo 0)"
hread "$T/hb" "hopen $n"
read_rec "$n" "$T/ce"
(cd "$SV/$n" && sha256sum -- * .[!.]* 2> /dev/null; stat -c '%n %Y' .) > "$T/sum1"
check "hopen closes it: interrupted ($(lastrec "$T/hb" 5)), the file it had named, its end and what was found written" \
    "$([ "$(lastrec "$T/hb" 5)" = "interrupted" ] && [ "$(grep -P '^rec\.info\t' "$T/hb" | cut -f8)" = "1" ] && [ -z "$(field others "$T/ce")" ] &&
       [ "$(field why "$T/ce")" = "interrupted" ] && [ "$(field recovered "$T/ce")" = "1" ] && [ "$(field torn "$T/ce")" = "0" ] &&
       [ "$(field packets "$T/ce")" -gt 1000 ] && echo 1 || echo 0)"
hread "$T/hb2" "hopen $n"
(cd "$SV/$n" && sha256sum -- * .[!.]* 2> /dev/null; stat -c '%n %Y' .) > "$T/sum2"
check "opened again nothing is changed" "$(cmp -s "$T/sum1" "$T/sum2" && [ "$(lastrec "$T/hb2" 5)" = "interrupted" ] && echo 1 || echo 0)"

ending "$T/e" card
n=$(rname "$T/e")
check "the writer killed: the recording ends for the card, said at once; the buffer is there, and SAVE writes it" \
    "$([ "$(state_of "$T/e")" = "stopped storage" ] && [ "$(lastrec "$T/e" 2)" = "failed" ] && [ "$(lastrec "$T/e" 5)" = "io" ] &&
       grep -qP '^saved\tdone\t' "$T/e" && echo 1 || echo 0)"
hread "$T/hc" "hopen $n"
read_rec "$n" "$T/ce"
check "and it opens as one that was interrupted ($(field bad "$T/ce"))" \
    "$(sound "$T/ce" && [ "$(lastrec "$T/hc" 5)" = "interrupted" ] && [ "$(field packets "$T/ce")" -gt 1000 ] && echo 1 || echo 0)"

# ---- a card that fails --------------------------------------------------------------------------------------------------
faulty() { # <step>,<nth>,<errno>: a recording whose card fails there
    POS_CAPTURE_TEST_REC_FAULT=$1 POS_CAPTURE_TEST_REC_SEG=2000,262144,600000 own "$T/f" '600 rec 64 roll' synth:200:2:own 20 'hist 1 0 600000 60'
    n=$(rname "$T/f")
    read_rec "$n" "$T/cf" # as the card has it, before anybody opens it
    hread "$T/hf" "hopen $n" 'hist 1 0 600000 60'
    python3 -I "$READ" hist "$T/f" > "$T/f1"
    python3 -I "$READ" hist "$T/hf" > "$T/f2"
}
kept_of() { field packets "$T/cf"; }
figures() { # the line adds up: stored = written + not written, written = kept + removed (none here)
    [ "$(lastrec "$T/f" 16)" = "$(lastrec "$T/f" 15)" ] && [ "$(($(lastrec "$T/f" 16) + $(lastrec "$T/f" 17)))" = "$(stat_of "$T/f" 4)" ]
}
faulty write,40,28
check "full in the middle of a file: NO ROOM, not all on the card, and the line says what is ($(lastrec "$T/f" 2) $(lastrec "$T/f" 5), $(kept_of) of $(stat_of "$T/f" 4) packets)" \
    "$([ "$(state_of "$T/f")" = "stopped storage" ] && [ "$(lastrec "$T/f" 2)" = "failed" ] && [ "$(lastrec "$T/f" 5)" = "nospace" ] &&
       [ "$(field why "$T/cf")" = "nospace" ] && [ "$(lastrec "$T/f" 15)" = "$(kept_of)" ] && [ "$(kept_of)" -gt 0 ] &&
       [ "$(kept_of)" -lt "$(stat_of "$T/f" 4)" ] && figures && echo 1 || echo 0)"
check "its history is what one that opens it finds ($(grep -c . "$T/f1") lines), the same reason, the same figures" \
    "$([ "$(grep -c '^hist.col' "$T/f1")" = "60" ] && cmp -s "$T/f1" "$T/f2" && [ "$(lastrec "$T/hf" 5)" = "nospace" ] &&
       [ "$(lastrec "$T/hf" 15-17)" = "$(lastrec "$T/f" 15-17)" ] && echo 1 || echo 0)"
faulty segment,3,5
check "a file that cannot be synced: CARD at once, only what has its name is said to be there ($(lastrec "$T/f" 2) $(lastrec "$T/f" 5), $(lastrec "$T/f" 12) files)" \
    "$([ "$(lastrec "$T/f" 2)" = "failed" ] && [ "$(lastrec "$T/f" 5)" = "io" ] && [ "$(field ends "$T/cf")" = "0" ] &&
       [ "$(lastrec "$T/f" 12)" = "$(ls "$SV/$n" 2> /dev/null | grep -c '^seg-' | awk '{ print $1 - 1 }')" ] && figures && echo 1 || echo 0)"
check "opened, it is closed as one that was interrupted, with no less than was said ($(lastrec "$T/hf" 5), $(lastrec "$T/hf" 12) files)" \
    "$([ "$(lastrec "$T/hf" 5)" = "interrupted" ] && [ "$(lastrec "$T/hf" 15)" -ge "$(lastrec "$T/f" 15)" ] && echo 1 || echo 0)"
faulty jwrite,6,28
check "a journal that takes no more: NO ROOM, and the history ends where it does ($(lastrec "$T/f" 2) $(lastrec "$T/f" 5))" \
    "$([ "$(lastrec "$T/f" 2)" = "failed" ] && [ "$(lastrec "$T/f" 5)" = "nospace" ] && [ "$(lastrec "$T/f" 15)" -le "$(lastrec "$T/hf" 15)" ] &&
       figures && echo 1 || echo 0)"
POS_CAPTURE_TEST_REC_SHARE=1048576 faulty remove,1,5
check "a file that could not be removed: the recording ends for it, and says the same of itself as one that opens it ($(lastrec "$T/f" 2) $(lastrec "$T/f" 5))" \
    "$([ "$(state_of "$T/f")" = "stopped storage" ] && [ "$(lastrec "$T/f" 5)" = "io" ] && [ "$(lastrec "$T/hf" 5)" = "io" ] &&
       [ "$(lastrec "$T/hf" 12-18)" = "$(lastrec "$T/f" 12-18)" ] && cmp -s "$T/f1" "$T/f2" && echo 1 || echo 0)"

# ---- a stretch of it, in the buffer -------------------------------------------------------------------------------------
stretch() { # <recording> <from> <to> <seq>: opened, exported, compared with the files
    hread "$T/w" "hwindow $1 $2 $3 $4" 'export 5 0 0 0 0 0 0 - -' 'sleep 1' 'hist 1 0 14400000 120' stats
    sleep 0.2
    ex=$(grep -P '^export\.done\t5\t' "$T/w" | tail -1 | tr '\t' '\n' | grep '^export-')
    python3 -I "$READ" window "$SV/$1" "$SV/${ex:-none}" "$2" "$3" "$4" > "$T/cw" 2>&1
    rm -f "$SV/${ex:-none}"
}
win() { grep -P '^rec\.window\t' "$T/w" | tail -1 | cut -f"$1"; }
stretch "$N2" 3600000 5400000 90000
check "hwindow: half an hour from the second hour: the files' packets of it and no other ($(win 4) packets of $(win 5) files)" \
    "$([ "$(win 4)" = "$(field want "$T/cw")" ] && [ "$(field got "$T/cw")" = "$(field want "$T/cw")" ] && [ "$(field same "$T/cw")" = "1" ] &&
       [ "$(win 4)" -gt 35000 ] && [ "$(win 7)" = "0" ] && [ "$(win 2)" = "3600000" ] && [ "$(win 3)" = "5400000" ] && echo 1 || echo 0)"
check "the packet asked for is found, by its number in this buffer ($(win 6))" \
    "$([ "$(win 6)" != "0" ] && [ "$(win 6)" = "$(field place "$T/cw")" ] && echo 1 || echo 0)"
check "it is a stopped capture of those packets: none only counted, the tables its own, the history the whole recording's" \
    "$([ "$(state_of "$T/w")" = "stopped end" ] && [ "$(stat_of "$T/w" 3)" = "$(win 4)" ] && [ "$(stat_of "$T/w" 4)" = "$(win 4)" ] &&
       [ "$(stat_of "$T/w" 8)" = "0" ] && [ "$(grep -P '^rec\t' "$T/w" | cut -f2)" = "read" ] && grep -qP '^hist\.end\t1$' "$T/w" &&
       grep -P '^flow\t' "$T/w" | tail -1 | awk -F'\t' '{ exit !($2 > 0) }' && echo 1 || echo 0)"
stretch "$N2" 0 14400000 1
check "hwindow of all of it: the buffer's fill from its first packet on, and where that ends ($(win 4) packets, to $(win 3) ms)" \
    "$([ "$(win 4)" = "65536" ] && [ "$(win 7)" = "1" ] && [ "$(win 6)" = "1" ] && [ "$(win 3)" -lt 14400000 ] &&
       [ "$(field same "$T/cw")" = "1" ] && [ "$(field got "$T/cw")" = "65536" ] && [ "$(stat_of "$T/w" 12)" = "1" ] && echo 1 || echo 0)"
gone_to=$(python3 -I "$READ" check "$SV/$N3" > /dev/null; lastrec "$T/r3" 18)
stretch "$N3" 600000 "$gone_to" 0
check "hwindow of a time whose files were removed: what a mark left or nothing, never a packet of another time ($(win 4), state $(win 8))" \
    "$([ "$(field same "$T/cw")" = "1" ] && [ "$(win 4)" = "$(field want "$T/cw")" ] && [ "$(win 8)" != "3" ] && echo 1 || echo 0)"
at=$(grep -P '^mark\t' "$T/r3" | cut -f4)
from=$((at > 5000 ? at - 5000 : 0))
# 100 packets a second over the stretch as it is: the mark is sent 0.15 s
# after START, and the generator's own clock may have moved on only a few
# milliseconds by then, so the stretch can begin at 0 and last ~5 s (CI on
# 0146b710: 505 packets for a mark at ~50 ms). 90 % of the rate, as before.
least=$(((at + 5000 - from) * 9 / 100))
stretch "$N3" "$from" "$((at + 5000))" 0
check "hwindow of a mark's own moment, hours of files removed since: its packets are all there ($(win 4) of at least $least, mark at $at ms, state $(win 8))" \
    "$([ "$(win 8)" = "3" ] && [ "$(win 4)" -ge "$least" ] && [ "$(win 4)" = "$(field want "$T/cw")" ] && [ "$(field same "$T/cw")" = "1" ] && echo 1 || echo 0)"
SHARE=8388608 small "$T/r6" '120 rec 64 roll' synth:200:1:step=9000,3600:own 20
N6=$(rname "$T/r6")
read_rec "$N6" "$T/c6"
stretch "$N6" 0 120000 0
check "a clock that stepped an hour: its files are of one clock each, and the stretch across it has no jump ($(field largest_step_ms "$T/cw") ms, $(field bad "$T/c6"))" \
    "$(sound "$T/c6" && field notes "$T/c6" | grep -q 'clock_step:1' && [ "$(field same "$T/cw")" = "1" ] && [ "$(field got "$T/cw")" -gt 20000 ] &&
       [ "$(field largest_step_ms "$T/cw")" -lt 100 ] && echo 1 || echo 0)"
# Audit 2026-12-17, H3: the clock steps while five frames it stamped before
# the step still wait to be read. Back an hour: the recording runs to its own
# end and is not ended by the limit at the step. Forward an hour: the frames
# that waited are in the stretch they belong to.
for dir in -3600 3600; do
    SHARE=8388608 small "$T/r6q" '120 rec 64 roll' "synth:200:1:step=9000,$dir,5:own" 20
    N6Q=$(rname "$T/r6q")
    read_rec "$N6Q" "$T/c6q"
    stretch "$N6Q" 40000 50000 0
    check "a clock stepped $dir s with frames stamped before it still waiting: the recording ends at its limit ($(field why "$T/c6q"), $(field end_ms "$T/c6q") ms, $(field packets "$T/c6q") packets), the stretch across the step whole ($(field want "$T/cw") wanted, $(field got "$T/cw") read, $(field largest_step_ms "$T/cw") ms)" \
        "$(sound "$T/c6q" && [ "$(field why "$T/c6q")" = "limit" ] && [ "$(field end_ms "$T/c6q")" -ge 120000 ] &&
           [ "$(field packets "$T/c6q")" -gt 22000 ] && [ "$(field same "$T/cw")" = "1" ] && [ "$(field want "$T/cw")" -ge 1990 ] &&
           [ "$(field got "$T/cw")" = "$(field want "$T/cw")" ] && [ "$(field largest_step_ms "$T/cw")" -lt 100 ] && echo 1 || echo 0)"
done
{ for c in 'hopen recording-20990101-000000' 'hopen ../recording-1' 'hwindow recording-20990101-000000 0 1000 0' "hwindow $N1 1000 1000 0" \
    'hopen recording-20250101-000000'; do printf '%s\n' "$c"; sleep 0.4; done; printf 'quit\n'; } | "$HELPER" session > "$T/x6" 2>&1
check "one that is not there, a path, a stretch of nothing, a folder that is not a recording: refused with the reason" \
    "$([ "$(grep -P '^error\t' "$T/x6" | cut -f2 | tr '\n' ' ')" = "nofile badarg nofile badarg badfile " ] && echo 1 || echo 0)"

# ---- files that somebody removed ---------------------------------------------------------------------------------------------
all_of() { (cd "$SV/$1" && sha256sum -- * .[!.]* 2> /dev/null; stat -c '%n %Y %a' * .); }
missing() { grep -P '^rec\.info\t' "$1" | tail -1 | cut -f19; }
G=recording-20250202-020202
cp -a "$SV/$N2" "$SV/$G"
rm -f "$SV/$G/seg-000004.pcapng" # 30:00 to 40:00
all_of "$G" > "$T/g1"
hread "$T/hg" "hopen $G" 'hist 1 1800000 2400000 60' 'hist 2 0 1800000 60' 'hist 3 2400000 14400000 60'
check "a file removed from a finished recording: counted ($(missing "$T/hg")), its ten minutes SUMMARY ONLY, all else KEPT" \
    "$([ "$(missing "$T/hg")" = "1" ] && [ "$(lastrec "$T/hg" 12)" = "23" ] && [ "$(states "$T/hg" 1)" = "1 " ] && [ "$(states "$T/hg" 2)" = "3 " ] &&
       [ "$(states "$T/hg" 3)" = "3 " ] && [ "$(missing "$T/h2")" = "0" ] && echo 1 || echo 0)"
stretch "$G" 1900000 2300000 0
check "hwindow inside it: nothing read, and said ($(win 4) packets, state $(win 8))" \
    "$([ "$(win 4)" = "0" ] && [ "$(win 5)" = "0" ] && [ "$(win 8)" = "1" ] && [ "$(win 7)" = "0" ] && [ "$(state_of "$T/w")" = "stopped end" ] &&
       echo 1 || echo 0)"
stretch "$G" 1700000 2500000 0
check "hwindow across it: the packets on either side, and that it is not all ($(win 4) packets of $(win 5) files, state $(win 8))" \
    "$([ "$(win 4)" = "4000" ] && [ "$(win 5)" = "2" ] && [ "$(win 8)" = "2" ] && [ "$(field same "$T/cw")" = "1" ] && [ "$(field got "$T/cw")" = "4000" ] &&
       echo 1 || echo 0)"
all_of "$G" > "$T/g2"
check "and no byte of the recording was changed by any of it" "$(cmp -s "$T/g1" "$T/g2" && echo 1 || echo 0)"
POS_CAPTURE_TEST_REC_SEG=500,65536,600000 ending "$T/e" both "$HOOKS"
G=$(rname "$T/e")
rm -f "$SV/$G/seg-000002.pcapng"
hread "$T/hg" "hopen $G"
all_of "$G" > "$T/g1"
hread "$T/hg2" "hopen $G"
all_of "$G" > "$T/g2"
check "a file removed from an interrupted one: closed, the file counted once ($(missing "$T/hg"), then $(missing "$T/hg2")), the second time nothing changed" \
    "$([ "$(lastrec "$T/hg" 5)" = "interrupted" ] && [ "$(missing "$T/hg")" = "1" ] && [ "$(missing "$T/hg2")" = "1" ] &&
       [ "$(lastrec "$T/hg" 12)" = "$(ls "$SV/$G" | grep -c '^seg-')" ] && [ "$(lastrec "$T/hg2" 12)" = "$(lastrec "$T/hg" 12)" ] &&
       cmp -s "$T/g1" "$T/g2" && echo 1 || echo 0)"

# ---- a replayed file ----------------------------------------------------------------------------------------------------------
{ printf 'start file0 headers 0 all 600 rec 64 roll\n'; sleep 2; printf 'quit\n'; } |
    "$HELPER" session --source "file:$T/fx/http.pcap" > "$T/r7" 2>&1
N7=$(rname "$T/r7")
read_rec "$N7" "$T/c7"
check "a replayed file is recorded too, and its end is the source's ($(field why "$T/c7"), $(field packets "$T/c7") packets, $(field bad "$T/c7"))" \
    "$(sound "$T/c7" && [ "$(field why "$T/c7")" = "source" ] && [ "$(field packets "$T/c7")" = "$(stat_of "$T/r7" 3)" ] && [ "$(field packets "$T/c7")" -gt 0 ] &&
       echo 1 || echo 0)"

others > "$T/others2"
check "every other file in the captures folder is as it was" "$(cmp -s "$T/others" "$T/others2" && echo 1 || echo 0)"

echo "pos_capture_rec_test: $failed failure(s)"
exit $((failed > 0))
