#!/bin/bash
# What a recording costs the capture helper (RECORDER.md §7): the same
# synthetic capture with and without `rec`, at a few rates; the processor
# time and the peak memory of the helper and of the writer, what was dropped
# and how full the queue got. The helper's cost is the difference between two
# lines of one rate. HOST figures, never a K230's.
#
#   tests/pos_capture_rec_bench.sh <pos-capture> [SECONDS [RUNS]]
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
S=${2:-10}
N=${3:-3}
T=$(mktemp -d)
SV="$PWD/out/packetshark-rec-helper-bench"
trap 'rm -rf "$T" "$SV"' EXIT
rm -rf "$SV"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0 POCKETOS_CAPTURES_DIR="$SV"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log"
cpu() { awk '{ printf "%.3f", $1 / 1e9 }' "/proc/$1/schedstat"; } # its time on a processor, in ns
peak() { awk '/^VmHWM:/ { printf "%.1f", $2 / 1024 }' "/proc/$1/status"; }

# one <line> <rate>: a run; its figures into the variables
one() {
    rm -f "$T/in"
    mkfifo "$T/in"
    "$HELPER" session --source "synth:$2:1" < "$T/in" > "$T/out" 2>&1 &
    hp=$!
    exec 8> "$T/in"
    printf '%s\n' "$1" >&8
    sleep "$S"
    wp=$(pgrep -P "$hp" | head -1)
    hc=$(cpu "$hp") hm=$(peak "$hp") wc=- wm=-
    [ -n "$wp" ] && wc=$(cpu "$wp") && wm=$(peak "$wp")
    printf 'stop\n' >&8
    sleep 1.5
    printf 'quit\n' >&8
    exec 8>&-
    wait "$hp"
}
low() { awk -v a="$1" -v b="$2" 'BEGIN { print (a == "" || a == "-" || b + 0 < a + 0) ? b : a }'; }

echo "HOST figures ($(uname -m), $(nproc) processors), $S s of synthetic traffic each, the lowest time of $N runs, HEADERS; NOT a K230's."
printf '| packets/s | recording | helper CPU s | helper peak MiB | writer CPU s | writer peak MiB | only counted | not written | queue at most KiB | on the card MiB |\n'
printf '| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n'
for rate in 100 1000 8000 20000; do
    for rec in no yes; do
        line='start synth0 headers 0 all 600'
        [ "$rec" = yes ] && line="$line rec 1024 roll"
        hl= wl= shed=0 un=- high=- size=-
        for _ in $(seq "$N"); do
            one "$line" "$rate"
            hl=$(low "$hl" "$hc") wl=$(low "$wl" "$wc")
            shed=$((shed + $(grep -P '^stats\t' "$T/out" | tail -1 | cut -f8)))
            if [ "$rec" = yes ]; then
                un=$((${un#-} + $(grep -P '^rec\t' "$T/out" | tail -1 | cut -f17)))
                size=$(grep -P '^rec\t' "$T/out" | tail -1 | awk -F'\t' '{ printf "%.1f", $9 / 1048576 }')
                q=$(grep -o 'queue at most [0-9]*' "$T/log/pos-capture.log" | tail -1 | awk '{ printf "%d", $4 / 1024 }')
                [ "${high#-}" = "" ] || [ "$q" -gt "$high" ] && high=$q
            fi
            rm -rf "$SV"
        done
        printf '| %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |\n' "$rate" "$rec" "$hl" "$hm" "$wl" "$wm" "$shed" "$un" "$high" "$size"
    done
done
