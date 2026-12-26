/*
 * pocketpcap DNS over TCP: the DNS messages inside port 53's connections
 * (phase 6; docs/apps/PACKETSHARK.md §4b).
 *
 * Over TCP each message has its length before it, in two bytes, and neither
 * knows of segments: a message may be spread over many, and a segment may
 * hold several. So each direction is followed from its SYN by sequence
 * number, and of each message only the length and the twelve bytes of the
 * DNS header are read. The rest is counted past.
 *
 * Nothing is guessed. A direction is let go, and stays so until its next SYN,
 * when its beginning was not seen, bytes are missing, a header was not
 * captured, or what is there does not read as DNS (the port alone says
 * nothing). Its connection is then counted once as not followed.
 *
 * A fixed table, no allocation, no text, no time of its own; every length is
 * held against what was captured (tests/ppc_dnstcp_test.c, tests/ppc_fuzz.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_DNSTCP_H
#define PPC_DNSTCP_H

#include "ppc_record.h"

#include <stdint.h>

#define PPC_DNSTCP_CONNS 128u
#define PPC_DNSTCP_PROBES 8u
#define PPC_DNSTCP_HEAD 14u /* the length and the DNS header */

struct ppc_dnstcp_dir {
    uint32_t next;                /* the sequence number that comes next */
    uint16_t left;                /* bytes left of a message whose header was read */
    uint8_t state;                /* 0 not begun, 1 followed, 2 let go */
    uint8_t have;                 /* bytes of head */
    uint8_t head[PPC_DNSTCP_HEAD];
};

struct ppc_dnstcp_conn {
    uint8_t cli[16];
    uint8_t srv[16];              /* the end at port 53 */
    uint16_t cport;
    uint8_t used;
    uint8_t v6;
    uint8_t lost;                 /* counted as not followed */
    uint8_t have_said;            /* said is the id last answered, and it was not asked again */
    uint16_t said;
    uint64_t last_ns;
    struct ppc_dnstcp_dir d[2];   /* 0: to the server */
};

struct ppc_dnstcp {
    struct ppc_dnstcp_conn conn[PPC_DNSTCP_CONNS];
    uint32_t messages;            /* read; a transfer's later answers are one with its first */
    uint32_t not_followed;        /* connections let go, in part or whole */
};

/* A message's header, as ppc_decode() gives one of UDP: id << 16 | flags, and
 * qdcount << 16 | ancount. */
typedef void (*ppc_dnstcp_fn)(void *ctx, const struct ppc_record *r, uint32_t a, uint32_t b);

/* One TCP segment of port 53: r as ppc_decode() filled it, its payload's
 * length on the wire, and as many of its bytes as were captured. fn is told
 * each message whose header ends in it. */
void ppc_dnstcp_frame(struct ppc_dnstcp *t, const struct ppc_record *r, uint32_t len, const uint8_t *p, uint32_t have,
                      ppc_dnstcp_fn fn, void *ctx);
/* Frames passed unseen: every direction is let go. */
void ppc_dnstcp_blind(struct ppc_dnstcp *t);

/* Where a DNS header starts in one segment looked at alone, for the inspector:
 * 2 when the segment begins with a message and its length, 0 when with a
 * message whose length came before it; -1 when it can't be told. */
int ppc_dnstcp_at(const uint8_t *p, uint32_t have, uint32_t len, int from_server);

#endif
