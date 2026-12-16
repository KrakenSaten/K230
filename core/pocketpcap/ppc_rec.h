/*
 * pocketpcap recorder (RECORDER; docs/apps/packetshark/RECORDER.md §2, §3;
 * ADR-016 amendment 10, proposed): turns a running capture into a recording.
 *
 * It decides and counts; it writes nothing. What it wants written goes to a
 * sink (struct ppc_rec_sink), which in the helper is the queue to the writer
 * process (tools/capture/capture_rec.h) and in the tests is memory. A sink
 * never blocks: it takes a piece whole or refuses it, and a refused packet is
 * counted as not written, said in the journal and in the next segment, and
 * never retried. So the capture is never slowed by the card.
 *
 * What it does:
 *   - writes each stored packet as an Enhanced Packet Block of the open
 *     segment, with its number in the session (epb_packetid), its findings
 *     and marks as SAVE writes them, and a gap's size on the packet after it;
 *   - closes a segment when it reaches what the analysis buffer holds
 *     (PPC_REC_SEG_PACKETS, PPC_REC_SEG_BYTES) or PPC_REC_SEG_MS, so any
 *     segment can be opened whole; each is a complete pcapng file by itself;
 *   - keeps the recording inside its budget and the card's reserve: WHEN
 *     FULL is STOP (the recording ends) or KEEP THE NEWEST (its own oldest
 *     unprotected segment goes, journaled before it does). It names only
 *     segments it made in this session: nothing else can be asked for;
 *   - protects the packets around a mark (PPC_REC_PROTECT_MS either side)
 *     while protected segments take at most half the budget;
 *   - journals the session, a bucket every ten seconds, the busiest flows
 *     every minute, events, marks, segments, notes and the end, and feeds
 *     each record to the history as it does (ppc_hist_feed()).
 *
 * Every stored packet ends as exactly one of: written, or unwritten. Every
 * written one as: kept, or removed. tests hold the sums.
 *
 * No clock is read (times are passed in), nothing is allocated after
 * ppc_rec_new(), no packet byte is parsed.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_REC_H
#define PPC_REC_H

#include "ppc_evid.h"
#include "ppc_flow.h"
#include "ppc_hist.h"
#include "ppc_net.h"
#include "ppc_port.h"
#include "ppc_proto.h"
#include "ppc_rjournal.h"
#include "ppc_stats.h"

#include <stddef.h>
#include <stdint.h>

/* A segment is at most what the analysis buffer holds (ppc_store.h: 65,536
 * summaries, a 16 MiB ring with a head and padding an entry), so a segment
 * always opens whole. */
#define PPC_REC_SEG_PACKETS 65536u
#define PPC_REC_SEG_BYTES (12u * 1024u * 1024u)
#define PPC_REC_SEG_MS 600000u           /* ten minutes, however little came */
#define PPC_REC_PROTECT_MS 60000u
#define PPC_REC_JOURNAL_MAX (16u * 1024u * 1024u) /* set aside from the budget at START */

struct ppc_rec_cfg {
    uint32_t limit_s;          /* 60 .. PPC_REC_LIMIT_MAX_S */
    uint64_t budget;           /* bytes, the journal's share included */
    uint64_t reserve;          /* bytes of the card it never takes (PPC_REC_RESERVE) */
    uint8_t roll;              /* enum ppc_rec_full */
    /* tests make segments small; 0: the defaults above */
    uint32_t seg_packets;
    uint64_t seg_bytes;
    uint32_t seg_ms;
};

/* Where what it wants written goes, in order. Each returns 0 when taken, -1
 * when there is no room (nothing of it taken). Room is kept for the journal
 * and for closing a segment: only data() may refuse for being behind. */
struct ppc_rec_sink {
    void *ctx;
    int (*open)(void *ctx, uint32_t n);                           /* a new segment n */
    int (*data)(void *ctx, const uint8_t *p, uint32_t len);       /* whole blocks for it */
    int (*close)(void *ctx, uint32_t n, const uint8_t *p, uint32_t len); /* its last blocks; then sync and name it */
    int (*drop)(void *ctx, uint32_t n);                           /* remove segment n's file */
    int (*journal)(void *ctx, const uint8_t *p, uint32_t len);    /* whole records */
};

/* What the writer said back (capture_rec_poll()). */
struct ppc_rec_card {
    uint64_t free_bytes;       /* of the file system, for an unprivileged writer */
    uint32_t closed;           /* the newest segment that is synced and named */
    uint8_t failed;            /* 0, or enum ppc_rec_end: NOSPACE, IO */
};

struct ppc_rec;

struct ppc_rec *ppc_rec_new(void);
void ppc_rec_free(struct ppc_rec *rc);

/* Begin: the session's record, the first segment. s as the journal has it
 * (its budget, limit and roll are taken from cfg). hist may be NULL in a
 * test. 0, or -1 when cfg is out of range or the sink refused. */
int ppc_rec_begin(struct ppc_rec *rc, const struct ppc_rec_cfg *cfg, const struct ppc_rec_sink *sink,
                  struct ppc_hist *hist, const struct ppc_rj_session *s, const char *os, const char *appl);

/* A packet the store took: its record (seq set), its stored bytes, its time
 * on the wall and on the session's clock. */
void ppc_rec_packet(struct ppc_rec *rc, const struct ppc_record *r, const uint8_t *bytes, uint32_t len,
                    uint64_t wall_ns, uint32_t t_ms);
void ppc_rec_mark(struct ppc_rec *rc, uint32_t id, uint32_t t_ms);
void ppc_rec_note(struct ppc_rec *rc, enum ppc_rj_note note, uint32_t t_ms, int64_t value);

/* Once a second (and when it ends): the counters so far, and the tables its
 * events and flows come from (any may be NULL). Fills buckets, closes them,
 * writes what changed, closes a segment whose time is up, and does WHEN
 * FULL. rel0_ms is the first packet's lead: the tables count from it. */
struct ppc_rec_now {
    uint32_t t_ms;
    uint32_t lead_ms;
    const struct ppc_stats *st;
    int losses_known;
    const struct ppc_net *net;
    const struct ppc_port *port;
    const struct ppc_flow *flow;
    int keep_full;             /* rule 44's switch; a recording is HEADERS, so 0 */
    const struct ppc_rec_card *card;
};
/* 0 while it goes on; else enum ppc_rec_end: it has to end for this (the
 * caller stops the capture and calls ppc_rec_end()). */
unsigned ppc_rec_tick(struct ppc_rec *rc, const struct ppc_rec_now *now);

/* The end: the last bucket, the open segment closed, the end's record. */
void ppc_rec_end(struct ppc_rec *rc, const struct ppc_rec_now *now, enum ppc_rec_end why);

/* For the `rec` line (its name and phase are the caller's). */
void ppc_rec_status(const struct ppc_rec *rc, struct ppc_evt_rec *out);

#endif
