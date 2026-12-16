#!/bin/bash
# What a recording costs the capture helper (RECORDER.md §7): the same
# synthetic capture with and without `rec`, at a few rates; the processor
# time and the peak memory of the helper and of the writer, what was dropped
# and how full the queue got. The helper's cost is the difference between two
# lines of one rate. HOST figures, never a K230's.
#
#   tests/pos_capture_rec_bench.sh <pos-capture> [SECONDS]
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
HELPER=$(readlink -f "${1:?pos-capture}")
S=${2:-20}
T=$(mktemp -d)
SV="$PWD/out/packetshark-rec-helper-bench"
trap 'rm -rf "$T" "$SV"' EXIT
rm -rf "$SV"
export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0 POCKETOS_CAPTURES_DIR="$SV"
unset POCKETOS_CAPTURE_SOURCE
mkdir -p "$T/run" "$T/log"
cpu() { awk '{ printf "%.3f", $1 / 1e9 }' "/proc/$1/schedstat"; } # its time on a processor, in ns
peak() { awk '/^VmHWM:/ { printf "%.1f", $2 / 1024 }' "/proc/$1/status"; }

echo "HOST figures ($(uname -m), $(nproc) processors), $S s of synthetic traffic each, HEADERS; NOT a K230's."
printf '| packets/s | recording | helper CPU s | helper peak MiB | writer CPU s | writer peak MiB | only counted | not written | queue at most KiB | on the card MiB |\n'
printf '| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n'
for rate in 100 1000 8000 20000; do
    for rec in no yes; do
        line='start synth0 headers 0 all 600'
        [ "$rec" = yes ] && line="$line rec 1024 roll"
        rm -f "$T/in"
        mkfifo "$T/in"
        "$HELPER" session --source "synth:$rate:1" < "$T/in" > "$T/out" 2>&1 &
        hp=$!
        exec 8> "$T/in"
        printf '%s\n' "$line" >&8
        sleep "$S"
        wp=$(pgrep -P "$hp" | head -1)
        hc=$(cpu "$hp") hm=$(peak "$hp") wc=- wm=-
        [ -n "$wp" ] && wc=$(cpu "$wp") && wm=$(peak "$wp")
        printf 'stop\n' >&8
        sleep 1.5
        printf 'quit\n' >&8
        exec 8>&-
        wait "$hp"
        shed=$(grep -P '^stats\t' "$T/out" | tail -1 | cut -f8)
        un=- high=- size=-
        if [ "$rec" = yes ]; then
            un=$(grep -P '^rec\t' "$T/out" | tail -1 | cut -f17)
            size=$(grep -P '^rec\t' "$T/out" | tail -1 | awk -F'\t' '{ printf "%.1f", $9 / 1048576 }')
            high=$(grep -o 'queue at most [0-9]*' "$T/log/pos-capture.log" | tail -1 | awk '{ printf "%d", $4 / 1024 }')
        fi
        printf '| %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |\n' "$rate" "$rec" "$hc" "$hm" "$wc" "$wm" "$shed" "$un" "$high" "$size"
        rm -rf "$SV"
    done
done
