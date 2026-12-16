/*
 * pocketpcap capture files: classic PCAP 2.4 (DESIGN_DECISIONS D3).
 *
 * The writer always writes the nanosecond variant (magic 0xa1b23c4d,
 * linktype 1, host byte order), the format the feasibility proof of concept
 * wrote on Unit A and both tcpdump 4.99.5 (unit) and 4.99.1 (host) read back.
 * It writes to a descriptor the caller opened, so mode, O_EXCL and the
 * `.part` rename stay the caller's (the SAVE path, a later milestone). No
 * libpcap: this module is host-testable on its own (tests/ppc_pcapfile_test.c).
 *
 * The reader takes microsecond and nanosecond files in either byte order,
 * Ethernet or radiotap 802.11 (AIR's SAVE writes those), and refuses a record longer than PPC_PCAP_RECORD_MAX: it is
 * what `pos-capture decode` and the replay source read, and its input is a
 * file someone else may have made. Since EVIDENCE OUT SAVE writes pcapng by
 * default (ppc_pcapng.h) and classic pcap when asked; ppc_capfile below
 * reads either.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_PCAPFILE_H
#define PPC_PCAPFILE_H

#include "ppc_record.h"

#include <stdint.h>
#include <stdio.h>

#define PPC_PCAP_MAGIC_NS 0xa1b23c4du
#define PPC_PCAP_MAGIC_US 0xa1b2c3d4u
#define PPC_PCAP_LINKTYPE_ETHERNET 1u
#define PPC_PCAP_LINKTYPE_RADIOTAP 127u /* IEEE 802.11 with a radiotap header (AIR, protocol 8) */
#define PPC_PCAP_HEADER_LEN 24u
#define PPC_PCAP_RECORD_HEADER_LEN 16u
/* Longest record the reader accepts (libpcap's own limit for Ethernet). */
#define PPC_PCAP_RECORD_MAX 262144u

/* 0, or -1 with errno. Writes the whole header or nothing useful. */
int ppc_pcap_write_header(int fd, uint32_t snaplen);
/* The same with a link type: Ethernet or radiotap. */
int ppc_pcap_write_header_linktype(int fd, uint32_t snaplen, uint32_t linktype);
/* One record: ts_ns is wall time in nanoseconds since 1970. 0 or -1. */
int ppc_pcap_write_record(int fd, uint64_t ts_ns, const uint8_t *data, uint32_t cap, uint32_t wire);

struct ppc_pcap_reader {
    FILE *f;
    int swapped;    /* the file's byte order is not ours */
    int nano;       /* nanosecond stamps */
    uint32_t snaplen;
    uint32_t linktype;
    uint64_t records;
    uint8_t *buf;   /* PPC_PCAP_RECORD_MAX bytes, allocated at open */
    char err[96];
};

/* 0, or -1 with r->err set (nothing to close). */
int ppc_pcap_open(struct ppc_pcap_reader *r, const char *path);
/* The same from a descriptor the caller opened (R5: a saved capture, opened
 * through the captures folder's descriptor). The reader owns fd from here,
 * also when it fails (it is closed then). */
int ppc_pcap_open_fd(struct ppc_pcap_reader *r, int fd);
/* 1 with *out filled (data valid until the next call), 0 at a clean end of
 * the file, -1 for a damaged file (r->err says why). pkttype is UNKNOWN. */
int ppc_pcap_next(struct ppc_pcap_reader *r, struct ppc_frame *out);
void ppc_pcap_close(struct ppc_pcap_reader *r);

/* ---- either format (EVIDENCE OUT, docs/apps/packetshark/EVIDENCE.md §1) ---------------- *
 *
 * A capture file as `pos-capture decode`, the replay source and a reopen
 * (R5) read it: pcapng when its first four bytes are a Section Header
 * Block (ppc_pcapng.h), else classic pcap as above. The descriptor must be
 * a file that can be read from its start again (the four bytes are read,
 * then the reader starts over). Classic files carry no direction
 * (pkttype UNKNOWN); a pcapng's epb_flags give one when they have it. */
struct ppc_pcapng_reader;

struct ppc_capfile {
    int ng;                          /* the file is pcapng */
    int fd;                          /* pcapng: the descriptor, closed by ppc_capfile_close; else -1 */
    uint32_t linktype;               /* PPC_PCAP_LINKTYPE_* */
    struct ppc_pcap_reader pc;       /* classic */
    struct ppc_pcapng_reader *png;   /* pcapng: allocated at open */
    char err[96];
};

/* 0, or -1 with c->err set (nothing to close). The fd form owns fd from
 * here, also when it fails. */
int ppc_capfile_open(struct ppc_capfile *c, const char *path);
int ppc_capfile_open_fd(struct ppc_capfile *c, int fd);
/* 1 with *out (data valid until the next call), 0 at a clean end, -1 for a
 * damaged file (c->err says why). */
int ppc_capfile_next(struct ppc_capfile *c, struct ppc_frame *out);
void ppc_capfile_close(struct ppc_capfile *c);

#endif
