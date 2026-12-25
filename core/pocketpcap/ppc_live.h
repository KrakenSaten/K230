/*
 * pocketpcap live: a capture's packets as a pcapng stream for one slow or
 * fast reader (ADR-016 amendment 13; docs/apps/packetshark/LIVE.md).
 *
 * The capture never waits for the reader. Whole pcapng blocks go into a
 * fixed queue; the caller writes from it what its pipe takes. A packet the
 * queue has no room for is left out of the stream alone, and the next packet
 * that goes in says how many are missing before it, and why:
 *
 *   not sent       the queue was full: the reader was slow
 *   not stored     counted only: the capture fell behind (shedding), or HOLD
 *
 * One allocation, at the start; no descriptor, no clock, no name a packet
 * gave. The words are PacketShark's own.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_LIVE_H
#define PPC_LIVE_H

#include "ppc_pcapng.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_LIVE_QUEUE (4u * 1024u * 1024u)
#define PPC_LIVE_RESERVE 1024u /* kept for the statistics that end the stream */
#define PPC_LIVE_EXPR 256u

struct ppc_live {
    uint8_t *q;
    uint32_t cap;
    uint32_t head;      /* the next byte to take */
    uint32_t len;       /* bytes waiting */
    uint64_t sent;      /* packets put in the stream */
    uint64_t unsent;    /* left out: the queue was full */
    uint64_t bytes;     /* taken by the reader's pipe */
    uint64_t gap_full;  /* since the last packet that went in */
    uint64_t gap_held;
    uint8_t block[PPC_PCAPNG_BLOCK_MAX];
};

/* 0, or -1 without memory. queue 0: PPC_LIVE_QUEUE. */
int ppc_live_init(struct ppc_live *l, uint32_t queue);
void ppc_live_free(struct ppc_live *l);

/* The Section Header and the interface: 0, or -1 when they do not fit. */
int ppc_live_begin(struct ppc_live *l, const struct ppc_pcapng_section *s, const struct ppc_pcapng_iface *i);
/* One stored packet. 1 when it went in, 0 when it was left out. */
int ppc_live_packet(struct ppc_live *l, uint64_t ts_ns, const uint8_t *data, uint32_t caplen, uint32_t origlen,
                    unsigned dir);
/* A frame that was counted and not stored. */
void ppc_live_held(struct ppc_live *l);
/* The end's statistics; usrdeliv is filled in here. */
int ppc_live_end(struct ppc_live *l, uint64_t ts_ns, struct ppc_pcapng_stats *st);

/* What waits, as one piece (NULL when nothing does); and that n of it went. */
const uint8_t *ppc_live_peek(const struct ppc_live *l, uint32_t *n);
void ppc_live_took(struct ppc_live *l, uint32_t n);

/* The filter that leaves out the connection the stream itself goes over:
 * both addresses and both ports, IPv4 or IPv6, each read as an address or a
 * port and written out again. client NULL or "-": no connection is known,
 * and SSH's port is left out whole. 0, or -1 for what is no connection. */
int ppc_live_exclude(char *buf, size_t n, const char *client, uint32_t cport, const char *server, uint32_t sport);

#endif
