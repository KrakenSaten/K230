/*
 * pocketpcap: pcapng (docs/apps/packetshark/EVIDENCE.md §1), written and read.
 *   writer  Section Header, one Interface Description, Enhanced Packets with
 *           direction flags and comments, Interface Statistics at the end;
 *           little-endian, every block and option padded to 32 bits, as the
 *           pcapng specification (IETF draft-ietf-opsawg-pcapng) says
 *   reader  any section of a pcapng file one interface of link type 1 or
 *           127 wrote (the files PacketShark writes, and simple ones other
 *           tools write): its packets as ppc_frame, its comments skipped
 *
 * No allocation; the writer formats into the caller's buffer and the caller
 * writes it (SAVE's durable path, ppc_export); the reader reads through a
 * descriptor with bounded blocks (PPC_PCAPNG_BLOCK_MAX) and refuses what it
 * cannot read. Helper only; the reader parses hostile bytes (ADR-016 rule
 * 18; tests/ppc_pcapng_test.c, the fuzz target).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_PCAPNG_H
#define PPC_PCAPNG_H

#include "ppc_record.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_PCAPNG_BLOCK_MAX (65536u + 4096u) /* the largest block read: a packet and its options */
#define PPC_PCAPNG_COMMENT_MAX 512u           /* one comment, cut */

/* epb_flags direction (pcapng: bits 0-1). */
#define PPC_PCAPNG_DIR_UNKNOWN 0u
#define PPC_PCAPNG_DIR_IN 1u
#define PPC_PCAPNG_DIR_OUT 2u

/* What the Section Header says. Strings are PacketShark's own words; each
 * NULL or "" is left out. */
struct ppc_pcapng_section {
    const char *os;               /* "Doors 0.6.0" */
    const char *appl;             /* "PacketShark 0.6.0 (protocol 13)" */
    const char *const *comments;  /* lines, each an opt_comment */
    uint32_t ncomments;
};

struct ppc_pcapng_iface {
    uint16_t linktype;            /* 1 or 127 */
    uint32_t snaplen;
    const char *name;             /* "eth0"; NULL none */
    const char *description;      /* "HEADERS" / "FULL"; NULL none */
    const char *filter;           /* the capture filter's expression; NULL or "" none */
};

/* The end statistics (Interface Statistics Block). */
struct ppc_pcapng_stats {
    uint64_t start_ns;            /* wall clock, ns; 0: left out */
    uint64_t end_ns;
    uint64_t ifrecv;              /* frames seen */
    uint64_t ifdrop;              /* drops the kernel and interface reported */
    uint64_t osdrop;              /* socket ring drops */
    uint64_t usrdeliv;            /* packets in this file */
    uint8_t have_ifrecv, have_ifdrop, have_osdrop, have_usrdeliv;
};

/* Each returns the bytes formatted into buf, or -1 when buf is too small
 * (nothing useful written). */
int ppc_pcapng_section(uint8_t *buf, size_t cap, const struct ppc_pcapng_section *s);
int ppc_pcapng_iface(uint8_t *buf, size_t cap, const struct ppc_pcapng_iface *i);
/* One packet of interface 0: its wall-clock time in ns, what was stored
 * (data, caplen) and the original length, its direction
 * (PPC_PCAPNG_DIR_*), and its comments (NULL or 0: none; each cut to
 * PPC_PCAPNG_COMMENT_MAX). */
int ppc_pcapng_packet(uint8_t *buf, size_t cap, uint64_t ts_ns, const uint8_t *data, uint32_t caplen,
                      uint32_t origlen, unsigned dir, const char *const *comments, uint32_t ncomments);
int ppc_pcapng_stats(uint8_t *buf, size_t cap, uint64_t ts_ns, const struct ppc_pcapng_stats *st);

/* The reader. ppc_pcapng_open() reads the first Section Header and the
 * first Interface Description from fd (positioned at the file's start):
 * 0, or -1 with why (not pcapng, big-endian, another link type, more than
 * one interface, a block too large or cut). ppc_pcapng_next() returns 1
 * with the next packet in f (data valid until the next call), 0 at the end,
 * -1 on a damaged block. Blocks it does not use (statistics, name
 * resolution, custom, comments) are skipped; a second section is refused. */
struct ppc_pcapng_reader {
    int fd;
    uint16_t linktype;
    uint32_t snaplen;
    uint8_t tsresol_ns;           /* the interface's units per ns factor: 1 for ns, else converted */
    uint64_t ts_div;              /* units per second */
    uint64_t ts_mul;
    uint8_t buf[PPC_PCAPNG_BLOCK_MAX];
    char why[96];
};

int ppc_pcapng_open(struct ppc_pcapng_reader *r, int fd);
int ppc_pcapng_next(struct ppc_pcapng_reader *r, struct ppc_frame *f);
/* Whether the first 4 bytes are a pcapng Section Header Block. */
int ppc_pcapng_sniff(const uint8_t *head, size_t n);

#endif
