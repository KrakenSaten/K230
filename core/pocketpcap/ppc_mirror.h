/*
 * pocketpcap mirror: what a capture on a switch's mirror (SPAN) port needs
 * that no other does (MIRROR, ADR-016 amendment 12, rule 88).
 *
 * A mirror told to copy more than one port, or one port both ways, may give
 * the same packet twice. Read as traffic, the second copy is a repeat: a
 * TCP segment becomes a retransmission, a flow counts double. So a unicast
 * IP packet equal to one seen less than PPC_MIRROR_COPY_NS before is a
 * copy, whatever differs that a switch or a router changes on the way: the
 * link header, VLAN tags, the TTL or hop limit, the IPv4 header checksum.
 *
 * What is compared is the IP packet's length and its first PPC_MIRROR_BYTES,
 * by a 64-bit hash. They hold the IPv4 identification, the TCP numbers and
 * the transport checksum, which covers the rest: a real retransmission has
 * another identification (IPv4) and comes later than this window.
 *
 * Broadcast and multicast are never called copies: equal frames there can
 * be a loop, which is a fault of the network's own.
 *
 * One fixed table, no allocation, no text, no clock of its own.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_MIRROR_H
#define PPC_MIRROR_H

#include <stdint.h>

#define PPC_MIRROR_COPY_NS 2000000ull /* ASSUMED: gate H-SPAN measures it */
#define PPC_MIRROR_BYTES 128u
#define PPC_MIRROR_SETS 1024u /* a power of two */
#define PPC_MIRROR_WAYS 4u

struct ppc_mirror {
    struct {
        uint64_t hash; /* 0: never used */
        uint64_t ns;
    } t[PPC_MIRROR_SETS][PPC_MIRROR_WAYS];
    uint32_t copies; /* packets called a copy, saturating */
};

void ppc_mirror_init(struct ppc_mirror *m);

/* Whether the Ethernet frame d, of which n bytes were captured, is a copy of
 * one seen shortly before; now_ns is the time since the first packet. One
 * that is not is remembered. */
int ppc_mirror_copy(struct ppc_mirror *m, const uint8_t *d, uint32_t n, uint64_t now_ns);

#endif
