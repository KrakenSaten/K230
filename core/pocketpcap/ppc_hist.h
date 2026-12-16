/*
 * pocketpcap history (RECORDER; docs/apps/packetshark/RECORDER.md §5;
 * ADR-016 amendment 10, proposed): what a recording knows of its whole
 * length, in memory of a fixed size.
 *
 * One way in: ppc_hist_feed(), record by record, in the journal's order.
 * While a recording runs the helper feeds each record as it journals it;
 * when a recording is opened the journal's records are fed as they are read.
 * So the history of a running recording and of the same one opened later are
 * the same by construction.
 *
 * What it answers, for any stretch of the session: columns for a timeline
 * (traffic, its peaks, losses, findings, what is still kept), the events and
 * marks in it, its busiest flows, and which segments still hold its packets.
 *
 * Three states of any moment, never mixed up (amendment 10), and the mix of
 * them, PARTLY; how each is decided is RECORDER.md §5:
 *   KEPT          its packets are on the card: evidence, can be opened
 *   SUMMARY ONLY  it was recorded and its packets were removed since (KEEP
 *                 THE NEWEST), or were never written: counts remain
 *   NOT RECORDED  nothing was watched (HOLD, counting only, after the end of
 *                 what an interrupted journal holds)
 * Only a SEG_CLOSE makes a file kept, and only the open file besides it: what
 * the journal does not say is on the card is not said to be.
 *
 * One allocation, ppc_hist_new(), never grown. Nothing here reads a clock or
 * a file. A question uses scratch room inside the history: one thread.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_HIST_H
#define PPC_HIST_H

#include "ppc_proto.h"
#include "ppc_rjournal.h"

#include <stddef.h>
#include <stdint.h>

/* 24 h (PPC_REC_LIMIT_MAX_S) and the minute after it: the limit is looked at
 * once a second, so the last bucket of a full day starts at 24:00:00. */
#define PPC_HIST_BUCKETS 8646u
#define PPC_HIST_MINUTES 1441u   /* of the busiest flows */
#define PPC_HIST_MAX_MS (PPC_HIST_BUCKETS * PPC_RJ_BUCKET_MS) /* no time of a journal is past it */
#define PPC_HIST_EVENTS 2048u    /* occurrences; past that the oldest of events seen again go first, an eighth at a time,
                                  * counted; the first of each event stays */
#define PPC_HIST_IDS 512u        /* different events; past that new ones are counted, not kept */
#define PPC_HIST_SEGS 1024u      /* segments kept on the card (a recording keeps fewer: RECORDER.md §3) */
#define PPC_HIST_MARKS 256u      /* past that the oldest go first, counted; notes alike */
#define PPC_HIST_NOTES 256u

struct ppc_hist;

/* All of it, one allocation; NULL without memory. */
struct ppc_hist *ppc_hist_new(void);
void ppc_hist_free(struct ppc_hist *h);
size_t ppc_hist_bytes(void);

/* The next journal record. Never fails: what does not fit is counted
 * (ppc_hist_info()), a record out of its order or range is ignored and
 * counted as bad. Its order: SESSION first and once; buckets, minutes and
 * segments' closes by rising number; after END or RECOVERED nothing but
 * segments' closes and removals and the other of the two. A SEG_CLOSE said
 * again of a kept segment, the same packets and bytes, sets its flags. A
 * segment that says it began before the one before it ended is taken to
 * begin where that ended. */
void ppc_hist_feed(struct ppc_hist *h, const struct ppc_rj_rec *r);

/* While the recording runs: how far it has come, so a question about "now"
 * has an end (the bucket being filled is not in the history yet). */
void ppc_hist_now(struct ppc_hist *h, uint32_t t_ms);

/* Journal bytes into a history: the head, then every whole record. Returns
 * how many bytes stand (head included), 0 when the head is not one; *torn
 * says whether something follows them. */
size_t ppc_hist_load(struct ppc_hist *h, const uint8_t *buf, size_t n, int *torn);

/* The session, its end and the recovery, as the journal has them. */
struct ppc_hist_info {
    struct ppc_rj_session s;
    struct ppc_rj_end end;          /* why PPC_REC_END_NONE while there is none */
    struct ppc_rj_recovered rec;
    uint8_t have_session, have_end, have_recovered;
    uint32_t dur_ms;                /* how long the recording is, as far as the journal knows */
    uint32_t buckets;
    uint32_t events;                /* occurrences kept */
    uint32_t events_lost;           /* of events, marks and notes, not kept for want of room; columns still count the
                                     * events and marks where they were */
    uint32_t marks;
    uint32_t segs;                  /* kept on the card */
    uint32_t segs_gone;
    uint64_t bytes_kept;
    uint64_t packets_kept;
    uint64_t packets_written;
    uint64_t packets_unwritten;
    uint32_t kept_from_ms;          /* since when packets are kept with no file missing, protected ones not counted;
                                     * UINT32_MAX none */
    uint32_t bad;                   /* records ignored */
    /* what the buckets add up to, or the end's figures where they say more */
    uint64_t seen, shed, held, lost;
    uint8_t losses_known;
};
void ppc_hist_info(const struct ppc_hist *h, struct ppc_hist_info *out);

/* The timeline's columns over [from_ms, to_ms): cols of them (1 to
 * PPC_HIST_COLS, ppc_proto.h), each the buckets that start in it, so the
 * columns add up to the stretch. A column no bucket starts in is narrower
 * than one: it repeats the bucket it lies in, marked PPC_HCF_REPEAT, and is
 * not to be added up. Events and marks are counted at their own time, in one
 * column only, whatever its width. from and to are brought to whole buckets
 * and returned. Returns the columns filled (0 for an empty stretch). */
uint32_t ppc_hist_cols(const struct ppc_hist *h, uint32_t *from_ms, uint32_t *to_ms, uint32_t cols,
                       struct ppc_evt_hist_col *out);

/* The events and marks (and the notes a person should see: a gap, a clock
 * step, HOLD) of [from_ms, to_ms), oldest first: at most max from the one
 * after `skip`. *total gets how many there are. */
uint32_t ppc_hist_events(const struct ppc_hist *h, uint32_t from_ms, uint32_t to_ms, uint32_t skip,
                         struct ppc_evt_hist_evt *out, uint32_t max, uint32_t *total);

/* The busiest flows of [from_ms, to_ms): their bytes added up over the
 * minutes that start in it, the most first, at most max; of a stretch no
 * minute starts in, the minute it lies in. A flow counts only in the minutes
 * it was among the PPC_RJ_FLOWS busiest: *minutes gets how many minutes were
 * read, so a screen can say what this is. */
uint32_t ppc_hist_flows(const struct ppc_hist *h, uint32_t from_ms, uint32_t to_ms, struct ppc_evt_hist_flow *out,
                        uint32_t max, uint32_t *minutes);

/* The kept segments that hold packets of [from_ms, to_ms), oldest first:
 * their numbers into out, at most max. Returns how many there are. */
uint32_t ppc_hist_segs(const struct ppc_hist *h, uint32_t from_ms, uint32_t to_ms, struct ppc_rj_seg *out, uint32_t max);

/* What is left of a moment: enum ppc_hist_state (ppc_proto.h). Of a
 * stretch: ppc_hist_cols() with one column. */
unsigned ppc_hist_state_at(const struct ppc_hist *h, uint32_t t_ms);

/* Bucket i as it was journaled, the state of its time and how long it is
 * (the last one is shorter); for the HISTORY table. 1; 0 when the journal
 * has no bucket i but a later one; -1 past the last. Any out may be NULL. */
int ppc_hist_bucket(const struct ppc_hist *h, uint32_t i, struct ppc_rj_bucket *out, unsigned *state, uint32_t *len_ms);

#endif
