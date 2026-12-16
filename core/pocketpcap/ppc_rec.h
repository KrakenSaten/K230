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
 *     segment can be opened whole; each is a complete pcapng file by itself.
 *     A step of the wall clock closes it too: a file's times are of one
 *     clock;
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
 * written one as: kept, or removed. tests/ppc_rec_test.c holds the sums.
 *
 * The journal stays inside PPC_REC_JOURNAL_MAX whatever the network does:
 * at most PPC_REC_EVENTS_MIN event records and PPC_REC_NOTES_MIN notes a
 * minute (an event over that waits for the next one), one note for all the
 * packets of ten seconds that were not written.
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
#define PPC_REC_EVENTS_MIN 32u           /* event records in a minute, at most */
#define PPC_REC_NOTES_MIN 32u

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
 * and for closing a segment: only data() may refuse for being behind.
 * room() says whether data() would take len bytes now: asked before a
 * segment is opened, so one is opened only for a packet that goes into it.
 * NULL: not known, data() is tried. */
struct ppc_rec_sink {
    void *ctx;
    int (*room)(void *ctx, uint32_t len);                         /* 1 yes, 0 no */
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

/* Begin: the session's record. A segment is opened by its first packet. s
 * as the journal has it (its budget, limit and roll are taken from cfg);
 * name the recording's folder, said in every segment; st the capture's
 * counters, which stay where they are until ppc_rec_free(): a segment's
 * statistics are what they grew by in its time. hist may be NULL in a test.
 * 0, or -1 when cfg is out of range or the sink refused. */
int ppc_rec_begin(struct ppc_rec *rc, const struct ppc_rec_cfg *cfg, const struct ppc_rec_sink *sink,
                  struct ppc_hist *hist, const struct ppc_rj_session *s, const char *name, const struct ppc_stats *st,
                  const char *os, const char *appl);

/* A packet the store took and the counters have counted: its record (seq
 * set), its stored bytes, its time on the wall and on the session's clock. */
void ppc_rec_packet(struct ppc_rec *rc, const struct ppc_record *r, const uint8_t *bytes, uint32_t len,
                    uint64_t wall_ns, uint32_t t_ms);
void ppc_rec_mark(struct ppc_rec *rc, uint32_t id, uint32_t t_ms);
void ppc_rec_note(struct ppc_rec *rc, enum ppc_rj_note note, uint32_t t_ms, int64_t value);

/* Once a second: the counters so far, and the tables its events and flows
 * come from (any may be NULL). Fills buckets, closes them, writes what
 * changed, closes a segment whose time is up, and does WHEN FULL. What was
 * counted since the last call belongs to the second that call was in: told
 * at each second's boundary, before the first frame after it is counted,
 * every bucket is exact. lead_ms is the first packet's: the tables' times
 * count from it. */
struct ppc_rec_now {
    uint32_t t_ms;
    uint32_t lead_ms;
    const struct ppc_stats *st;
    int losses_known;
    const struct ppc_net *net;
    const struct ppc_port *port;
    struct ppc_flow *flow;     /* its minute and its period are taken (ppc_flow_minute()) */
    int keep_full;             /* rule 44's switch; a recording is HEADERS, so 0 */
    const struct ppc_rec_card *card;
};
/* 0 while it goes on; else enum ppc_rec_end: it has to end for this (the
 * caller stops the capture and calls ppc_rec_end()). */
unsigned ppc_rec_tick(struct ppc_rec *rc, const struct ppc_rec_now *now);

/* The same, as soon as it is known: a budget can be full between two
 * seconds. The packets that come meanwhile still have room. */
unsigned ppc_rec_ending(const struct ppc_rec *rc);

/* The end: the last bucket, the open segment closed. The segment's record
 * and the end's follow once the writer has named it: ppc_rec_settle(). */
void ppc_rec_end(struct ppc_rec *rc, const struct ppc_rec_now *now, enum ppc_rec_end why);
/* After ppc_rec_end(), with what the writer said since: 1 once the end's
 * record is journaled (and nothing more will come), 0 while a segment is
 * still being closed, -1 when the sink takes nothing any more: there is no
 * end's record then, and recovery closes the recording when it is opened.
 * hurry: do not wait for the writer's word (the helper is leaving). The
 * records go behind the segment's close in the same order, so on the card
 * they still come after its name. So they do when the card failed: the
 * writer leaves out what did not become true, and the end says why. */
int ppc_rec_settle(struct ppc_rec *rc, const struct ppc_rec_card *card, int hurry);

/* For the `rec` line (its name, its phase and how far the queue is behind
 * are the caller's). */
void ppc_rec_status(const struct ppc_rec *rc, struct ppc_evt_rec *out);

#endif
