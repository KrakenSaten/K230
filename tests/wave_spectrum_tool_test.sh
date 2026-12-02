#!/bin/bash
# The live listen, end to end through a real pos-wave: `listen --spectrum`
# decodes a transmission exactly as a plain listen does, and reports what the
# same samples look like - analyser frames whose strongest tone is in ggwave's
# band while the transmission plays, the waveform beside them, and the
# decoder's "receiving" before the message. A plain listen prints none of it.
#
# The microphone is a file (tests/fake_audio_backend.c, capture.raw) paced in
# real time. Requires: tests/pos-wave-testhooks (make test), perl.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }

H=$(pwd)/tests/pos-wave-testhooks
if [ ! -x "$H" ]; then
    echo "FAIL tests/pos-wave-testhooks is not built"
    echo "wave_spectrum_tool_test: 1 failure(s)"
    exit 1
fi
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
export POS_WAVE_FAKE_AUDIO="$T"
export POCKETOS_RUNTIME_DIR="$T"
unset POCKETOS_AUDIO_ALLOW_UNVERIFIED
samples() { perl -e 'print pack("s", $ARGV[0]) x $ARGV[1]' -- "$1" "$2"; } # <value> <count>

echo 1 > "$T/route"; echo 0 > "$T/amp"
"$H" encode --text DOORS "$T/doors.wav" > /dev/null 2>&1
tail -c +45 "$T/doors.wav" > "$T/doors.raw"
# The board's 500 ms start-up discard, half a second of quiet, DOORS, quiet.
{ samples 0 24000; samples 0 24000; cat "$T/doors.raw"; samples 0 48000; } > "$T/capture.raw"

"$H" listen --allow-unverified --events --seconds 4 --spectrum > "$T/live.out" 2>&1; rc=$?
check "a live listen decodes the message as a plain one does" \
    "$([ $rc -eq 0 ] && grep -q '^received 444f4f5253$' "$T/live.out" && echo 1 || echo 0)"
frames=$(grep -c '^spectrum ' "$T/live.out")
check "and reports analyser frames about ten times a second ($frames in ~3.5 s)" \
    "$([ "$frames" -ge 20 ] && [ "$frames" -le 45 ] && echo 1 || echo 0)"
check "every frame is three numbers and 96 level bytes" \
    "$([ "$(grep '^spectrum ' "$T/live.out" | grep -cvE '^spectrum [0-9]+ [0-9]+ [0-9]+ [0-9a-f]{192}$')" = 0 ] && echo 1 || echo 0)"
check "with as many waveform lines of 80 (min, max) pairs" \
    "$([ "$(grep -cE '^scope [0-9a-f]{320}$' "$T/live.out")" = "$frames" ] && echo 1 || echo 0)"
inband=$(awk '$1 == "spectrum" && $3 < 50 &&$2 >= 1875 && $2 <= 6328 { n++ } END { print n + 0 }' "$T/live.out")
loud=$(awk '$1 == "spectrum" && $3 < 50 { n++ } END { print n + 0 }' "$T/live.out")
check "while the transmission plays the strongest tone is in ggwave's band ($inband of $loud loud frames)" \
    "$([ "$loud" -ge 8 ] && [ "$inband" = "$loud" ] && echo 1 || echo 0)"
check "the quiet before it reads as quiet: no tone, level at the floor" \
    "$(grep -m1 '^spectrum ' "$T/live.out" | grep -qE '^spectrum 0 96 96 (00){96}$' && echo 1 || echo 0)"
check "the decoder says it is receiving before the message, and that it left" \
    "$(awk '/^receiving 1$/ && !r { r = NR } /^received / && !m { m = NR } /^receiving 0$/ { z = NR }
            END { print (r && m && r < m && z > r) ? 1 : 0 }' "$T/live.out")"

echo 1 > "$T/route"; echo 0 > "$T/amp"
"$H" listen --allow-unverified --events --seconds 4 > "$T/plain.out" 2>&1; rc=$?
check "a plain listen decodes it too and prints no analyser line" \
    "$([ $rc -eq 0 ] && grep -q '^received 444f4f5253$' "$T/plain.out" &&
       ! grep -qE '^(spectrum|scope) ' "$T/plain.out" && echo 1 || echo 0)"

echo "wave_spectrum_tool_test: $failed failure(s)"
exit $((failed > 0))
