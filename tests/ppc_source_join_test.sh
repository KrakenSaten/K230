#!/bin/bash
# PORT's receive-side memberships (ADR-016 amendment 7, rule 42;
# docs/apps/packetshark/PORT.md §2), end to end on a virtual interface.
#
#   tests/ppc_source_join_test.sh <ppc_join_drv> <pos-capture>
#
# Without root: a replay and the generator join nothing.
# As root, with a build that has libpcap (PACKETSHARK_PCAP=1), in a network
# namespace of its own (unshare -n -m, sysfs mounted afresh) on a dummy interface nothing else uses
# (IPv6 off on it, so the kernel itself sends nothing there either):
#   - the source opened on it says all six groups joined (bf), and
#     /proc/net/dev_mcast lists exactly those six more than before;
#   - neither promiscuous nor all-multicast is set on the interface;
#   - closing the source removes all six; so does kill -9 of its holder;
#   - through pos-capture: the six are there while it captures, after it
#     has switched identity and network namespace and confined itself (the
#     memberships are made before the drop and outlive it); gone after STOP,
#     and after kill -9 of the helper;
#   - nothing was transmitted on the interface (its tx counter stays 0).
# Without root or libpcap the namespace part is skipped and says so.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
DRV=$(readlink -f "${1:?ppc_join_drv}")
HELPER=$(readlink -f "${2:?pos-capture}")
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
skip() { echo "skip $1"; }
SIX=$(printf '%s\n' 0180c2000000 0180c2000003 0180c200000e 01000ccccccc 01000ccccccd 333300010002 | sort)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

# ---- in the namespace (run by the part below, as root) ----------------------------------------
if [ "${PPC_JOIN_IN_NS:-}" = "1" ]; then
    IF=pj0
    groups() { awk -v i="$IF" '$2 == i { print $5 }' /proc/net/dev_mcast | sort; }
    wait_for() { # file pattern
        for _ in $(seq 1 100); do grep -qP "$2" "$1" 2> /dev/null && return 0; sleep 0.05; done
        return 1
    }
    # neither IFF_PROMISC (0x100) nor IFF_ALLMULTI (0x200), from flags read
    plain() { [ -n "$1" ] && [ "$(( $1 & 0x300 ))" = "0" ] && echo 1 || echo 0; }
    # this namespace's interfaces in sysfs (the mount namespace is private)
    if ! mount -t sysfs sysfs /sys 2> "$T/mnterr"; then
        check "sysfs of the namespace ($(cat "$T/mnterr"))" 0
        exit 1
    fi
    ip link set lo up
    if ! ip link add "$IF" type dummy 2> "$T/iperr"; then
        check "a dummy interface in the namespace ($(cat "$T/iperr"))" 0
        exit 1
    fi
    sysctl -qw "net.ipv6.conf.$IF.disable_ipv6=1"
    ip link set "$IF" up
    sleep 0.2
    base=$(groups)
    want=$(printf '%s\n%s\n' "$base" "$SIX" | sed '/^$/d' | sort)
    tx0=$(cat "/sys/class/net/$IF/statistics/tx_packets")
    echo "     $IF before: $(echo $base) (tx $tx0)"

    # the source alone: open, close
    mkfifo "$T/d"
    "$DRV" open "$IF" < "$T/d" > "$T/d1" 2>&1 &
    dp=$!
    exec 7> "$T/d"
    wait_for "$T/d1" '^(joined|error) '
    during=$(groups)
    flags=$(cat "/sys/class/net/$IF/flags")
    echo close >&7
    wait_for "$T/d1" '^closed '
    after=$(groups)
    echo quit >&7
    exec 7>&-
    wait "$dp" 2> /dev/null
    check "open: the source says all six groups joined, tried ($(head -1 "$T/d1"))" \
        "$(grep -qx 'joined bf' "$T/d1" && echo 1 || echo 0)"
    check "open: exactly the six groups are added to $IF ($(echo $during))" \
        "$([ "$during" = "$want" ] && echo 1 || echo 0)"
    check "open: neither promiscuous nor all-multicast is set (flags $flags)" "$(plain "$flags")"
    check "close: the six are gone ($(echo $after)); the source still says what it joined ($(tail -1 "$T/d1"))" \
        "$([ "$after" = "$base" ] && grep -qx 'closed bf' "$T/d1" && echo 1 || echo 0)"

    # the source's holder killed
    rm -f "$T/d"
    mkfifo "$T/d"
    "$DRV" open "$IF" < "$T/d" > "$T/d2" 2>&1 &
    dp=$!
    exec 7> "$T/d"
    wait_for "$T/d2" '^(joined|error) '
    during=$(groups)
    kill -9 "$dp"
    wait "$dp" 2> /dev/null
    exec 7>&-
    sleep 0.2
    after=$(groups)
    check "kill -9 of the holder: the six were there and are gone ($(echo $after))" \
        "$([ "$during" = "$want" ] && [ "$after" = "$base" ] && echo 1 || echo 0)"

    # through the helper, as the shell drives it: past the privilege drop
    mkdir -p "$T/run" "$T/log"
    export POCKETOS_RUNTIME_DIR="$T/run" POCKETOS_LOG_DIR="$T/log" POCKETOS_LOG_STDERR=0
    # SAVE is not asked for, but the folder must not be under /tmp
    mkdir -p "$PWD/out"
    export POCKETOS_CAPTURES_DIR="$PWD/out/ppc-join-captures-$$"
    unset POCKETOS_CAPTURE_SOURCE
    if [ "$("$HELPER" backend)" = "pcap" ]; then
        mkfifo "$T/h"
        "$HELPER" session < "$T/h" > "$T/h1" 2>&1 &
        hp=$!
        exec 6> "$T/h"
        printf 'start %s headers 0 all 0\n' "$IF" >&6
        wait_for "$T/h1" '^state\tcapturing'
        sleep 0.3
        during=$(groups)
        flags=$(cat "/sys/class/net/$IF/flags")
        sec=$(grep -P '^Seccomp:' "/proc/$hp/status" | cut -f2)
        printf 'stop\n' >&6
        wait_for "$T/h1" '^state\tstopped'
        sleep 0.2
        after=$(groups)
        printf 'quit\n' >&6
        exec 6>&-
        wait "$hp" 2> /dev/null
        check "pos-capture: capturing as pos-capture in its own namespace, confined (Seccomp $sec), the six still joined" \
            "$(grep -qP '^note\tidentity\tswitched uid=65532 gid=65532 groups=0 netns=own$' "$T/h1" && [ "$sec" = "2" ] &&
               [ "$during" = "$want" ] && echo 1 || echo 0)"
        check "pos-capture: no promiscuous or all-multicast flag (flags $flags), no error" \
            "$([ "$(plain "$flags")" = "1" ] && ! grep -qP '^error\t' "$T/h1" && echo 1 || echo 0)"
        check "pos-capture: STOP removes the six ($(echo $after))" \
            "$([ "$after" = "$base" ] && echo 1 || echo 0)"
        rm -f "$T/h"
        mkfifo "$T/h"
        "$HELPER" session < "$T/h" > "$T/h2" 2>&1 &
        hp=$!
        exec 6> "$T/h"
        printf 'start %s headers 0 all 0\n' "$IF" >&6
        wait_for "$T/h2" '^state\tcapturing'
        sleep 0.3
        during=$(groups)
        kill -9 "$hp"
        wait "$hp" 2> /dev/null
        exec 6>&-
        sleep 0.2
        after=$(groups)
        check "pos-capture killed with -9 while capturing: the six were there and are gone ($(echo $after))" \
            "$([ "$during" = "$want" ] && [ "$after" = "$base" ] && echo 1 || echo 0)"
        rm -rf "$POCKETOS_CAPTURES_DIR"
    else
        skip "pos-capture on $IF: this pos-capture has no libpcap (build it with PACKETSHARK_PCAP=1)"
    fi
    tx1=$(cat "/sys/class/net/$IF/statistics/tx_packets")
    check "nothing was transmitted on $IF (tx $tx0 then $tx1)" "$([ "$tx0" = "0" ] && [ "$tx1" = "0" ] && echo 1 || echo 0)"
    exit $((failed > 0))
fi

# ---- no interface: a replay and the generator join nothing ---------------------------------
out=$("$DRV" open synth:1000 < /dev/null 2>&1)
check "the generator joins nothing ($out)" "$([ "$out" = "joined 00" ] && echo 1 || echo 0)"
# a capture of one 60-byte Ethernet frame
{
    printf '\xd4\xc3\xb2\xa1\x02\x00\x04\x00\x00\x00\x00\x00\x00\x00\x00\x00\xff\xff\x00\x00\x01\x00\x00\x00'
    printf '\x00\x00\x00\x00\x00\x00\x00\x00\x3c\x00\x00\x00\x3c\x00\x00\x00'
    printf '\x01\x80\xc2\x00\x00\x0e\x02\x00\x5e\x00\x53\x12\x88\xcc'
    head -c 46 /dev/zero
} > "$T/one.pcap"
out=$("$DRV" open "file:$T/one.pcap" < /dev/null 2>&1)
check "a replay joins nothing ($out)" "$([ "$out" = "joined 00" ] && echo 1 || echo 0)"

# ---- as root, on a dummy interface in a namespace of its own ---------------------------------
if [ "$(id -u)" != "0" ]; then
    skip "the memberships on an interface: run as root (sudo, or wsl -u root)"
elif [ "$("$DRV" backend)" != "pcap" ]; then
    skip "the memberships on an interface: this build has no libpcap (PACKETSHARK_PCAP=1)"
elif ! command -v unshare > /dev/null || ! command -v ip > /dev/null; then
    skip "the memberships on an interface: unshare and ip are needed"
else
    PPC_JOIN_IN_NS=1 unshare -n -m bash "$0" "$DRV" "$HELPER"
    rc=$?
    [ "$rc" = "0" ] || failed=$((failed + 1))
fi

echo "ppc_source_join_test: $failed failure(s)"
exit $((failed > 0))
