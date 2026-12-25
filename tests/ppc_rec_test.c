/*
 * The recorder (core/pocketpcap/ppc_rec.h; docs/apps/packetshark/RECORDER.md
 * §2, §3), with a card in memory.
 *
 * The card here is the writer's side: it keeps each file it is told to open,
 * add to, name and remove, in order, refuses what it is told to refuse, and
 * holds the rules a card would: one file open at a time, numbers without a
 * hole, a SEG_OPEN before its file, a SEG_CLOSE only for a file that has its
 * name, a SEG_GONE right before its removal, never a number that is not one
 * of this recording's, and the segments and the journal inside the budget at
 * every moment.
 *
 * What is checked:
 *   - a segment: opened by its first packet, closed at the packet, byte and
 *     time limit and at a clock step, each a whole pcapng file by itself
 *     (walked block by block here, and read by ppc_pcapng's reader): the
 *     recording's name and the file's number, every packet's number, its
 *     findings, its marks, the gap before it, the statistics of its own time;
 *   - WHEN FULL: STOP ends before the budget and writes nothing past it;
 *     KEEP THE NEWEST removes the oldest unprotected file, its record first;
 *     a mark's minute either side, to the millisecond, up to half of the
 *     segments' share, and PROTECT_FULL after, once a mark; the card's
 *     reserve when it fills from elsewhere;
 *   - the buckets: exact at their edges, the busiest second, the flags, the
 *     last one short, none past the limit; the minutes of flows;
 *   - events: when new, then at most once a minute, the rest at the end; the
 *     same event by the rules of NETWORK's and PORT's tables, going on when
 *     its table lost it; at most 32 a minute; a and b as rule 44 lets them;
 *   - the end: behind the last file's close and its record, once; it says
 *     why when the card failed; none when the writer is gone;
 *   - a stretch read back (ppc_source_open_segs()): the files' packets of it
 *     and no other, to the millisecond, across files, a clock step and a
 *     file that is gone; ended before the buffer would turn, by packets and
 *     by bytes; a packet found by its number; a damaged file refused;
 *   - the sums of RECORDER.md §3, after every step of random recordings with
 *     refusals, removals, marks, HOLD, shedding, clock steps, a card that
 *     names files late and one that fills.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_pcapng.h"
#include "pocketpcap/ppc_rec.h"
#include "pocketpcap/ppc_signals.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_store.h"
#include "ppc_portframes.h"
#include "ppc_testframes.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    } else {
        printf("ok   %s\n", what);
    }
}

/* ---- the card -------------------------------------------------------------------------------- */

#define FILES 4096u
#define JCAP (20u * 1024u * 1024u)
#define START_NS 1765872000000000000ull /* 2025-12-16T08:00:00Z: a clock that is set */

enum { F_NONE = 0, F_OPEN, F_NAMED, F_GONE };

struct file {
    uint8_t *b;
    size_t n;
    size_t cap;
    int state;
};

static struct card {
    struct file f[FILES];
    uint32_t last_n;      /* the newest file opened */
    uint32_t open_n;      /* the open one; 0 none */
    uint8_t *j;
    size_t jn;
    struct ppc_rj_rec jlast; /* the newest journal record */
    uint32_t records[PPC_RJ_TYPES];
    uint64_t budget;
    uint64_t bytes;       /* of the files that are there */
    uint64_t high;        /* files and journal together, at most */
    uint64_t gone;        /* packets of the files whose removal was journaled */
    int refuse;           /* data() refuses */
    int no_room;          /* room() says no */
    int refuse_all;       /* so does the rest: the writer is gone */
    unsigned asked;       /* room() calls */
    uint32_t dropped;     /* drop() calls */
    int stalls;           /* the card does nothing: what was dropped is not said */
    int broken_rule;      /* what a card would not stand */
    const char *rule;
} C;

static void rule(const char *what)
{
    if (!C.broken_rule) {
        C.rule = what;
    }
    C.broken_rule++;
}

static void sizes(void)
{
    uint64_t t = C.bytes + C.jn + PPC_RJ_HEAD_LEN;

    if (t > C.high) {
        C.high = t;
    }
    if (C.budget && t > C.budget) {
        rule("past the budget");
    }
}

static void file_add(struct file *f, const uint8_t *p, uint32_t len)
{
    if (f->n + len > f->cap) {
        f->cap = (f->n + len) * 2u;
        f->b = realloc(f->b, f->cap);
    }
    if (len) {
        memcpy(f->b + f->n, p, len);
    }
    f->n += len;
    C.bytes += len;
}

static int k_room(void *ctx, uint32_t len)
{
    (void)ctx;
    (void)len;
    C.asked++;
    return !C.no_room && !C.refuse;
}

static int k_open(void *ctx, uint32_t n)
{
    (void)ctx;
    if (C.refuse_all) {
        return -1;
    }
    if (C.open_n || n != C.last_n + 1u || n >= FILES) {
        rule("a file opened out of turn");
        return -1;
    }
    if (C.jlast.type != PPC_RJ_SEG_OPEN || C.jlast.u.seg.n != n) {
        rule("a file opened without its record");
    }
    C.last_n = C.open_n = n;
    C.f[n].state = F_OPEN;
    return 0;
}

static int k_data(void *ctx, const uint8_t *p, uint32_t len)
{
    (void)ctx;
    if (C.refuse || C.refuse_all) {
        return -1;
    }
    if (!C.open_n) {
        rule("data without a file");
        return -1;
    }
    file_add(&C.f[C.open_n], p, len);
    sizes();
    return 0;
}

static int k_close(void *ctx, uint32_t n, const uint8_t *p, uint32_t len)
{
    (void)ctx;
    if (C.refuse_all) {
        return -1;
    }
    if (n == 0 || n != C.open_n) {
        rule("another file closed than the open one");
        return -1;
    }
    file_add(&C.f[n], p, len);
    C.f[n].state = F_NAMED;
    C.open_n = 0;
    sizes();
    return 0;
}

static int k_drop(void *ctx, uint32_t n)
{
    (void)ctx;
    if (C.refuse_all) {
        return -1;
    }
    if (n == 0 || n > C.last_n || C.f[n].state != F_NAMED) {
        rule("a file removed that is not one of the recording's");
        return -1;
    }
    if (C.jlast.type != PPC_RJ_SEG_GONE || C.jlast.u.seg.n != n) {
        rule("a file removed before its record");
    }
    C.bytes -= C.f[n].n;
    C.f[n].state = F_GONE;
    C.dropped++;
    return 0;
}

static int k_journal(void *ctx, const uint8_t *p, uint32_t len)
{
    int k;

    (void)ctx;
    if (C.refuse_all) {
        return -1;
    }
    k = ppc_rj_get(p, len, &C.jlast);
    if (k != (int)len || C.jn + len > JCAP) {
        rule("a journal record that cannot be read back");
        return -1;
    }
    if (C.records[PPC_RJ_END]) {
        rule("a record after the end's");
    }
    if (C.jlast.type == PPC_RJ_SEG_CLOSE &&
        (C.jlast.u.seg.n > C.last_n || C.f[C.jlast.u.seg.n].state != F_NAMED ||
         C.jlast.u.seg.bytes != C.f[C.jlast.u.seg.n].n)) {
        rule("a close journaled for a file that is not whole");
    }
    C.records[C.jlast.type]++;
    C.gone += C.jlast.type == PPC_RJ_SEG_GONE ? C.jlast.u.seg.packets : 0;
    memcpy(C.j + C.jn, p, len);
    C.jn += len;
    sizes();
    return 0;
}

static const struct ppc_rec_sink SINK = { NULL, k_room, k_open, k_data, k_close, k_drop, k_journal };

/* ---- a recording ------------------------------------------------------------------------------ */

static struct ppc_rec *R;
static struct ppc_stats ST;
static struct ppc_rec_card CARD;
static struct ppc_rec_now NOW;
static struct ppc_flow *FL;
static struct ppc_hist *H;
static uint32_t SEQ;
static int64_t STEP_NS; /* what the wall clock was stepped by */

static void card_reset(uint64_t budget)
{
    uint32_t i;

    for (i = 0; i < FILES; i++) {
        free(C.f[i].b);
    }
    free(C.j);
    memset(&C, 0, sizeof(C));
    C.j = malloc(JCAP);
    C.budget = budget;
}

static struct ppc_rec_cfg cfg_of(uint64_t share, uint8_t roll)
{
    struct ppc_rec_cfg c;

    memset(&c, 0, sizeof(c));
    c.limit_s = 3600;
    c.budget = PPC_REC_JOURNAL_MAX + share;
    c.reserve = PPC_REC_RESERVE;
    c.roll = roll;
    return c;
}

static int begin_live(const struct ppc_rec_cfg *c, int live, uint8_t cfilter)
{
    struct ppc_rj_session s;

    card_reset(c->budget);
    ppc_rec_free(R);
    R = ppc_rec_new();
    ppc_stats_init(&ST);
    memset(&CARD, 0, sizeof(CARD));
    CARD.free_bytes = 10ull << 30;
    memset(&NOW, 0, sizeof(NOW));
    NOW.st = &ST;
    NOW.losses_known = 1;
    NOW.card = &CARD;
    SEQ = 0;
    STEP_NS = 0;
    memset(&s, 0, sizeof(s));
    s.start_wall_ns = START_NS;
    s.proto = PPC_PROTO_VERSION;
    s.live = (uint8_t)live;
    s.cfilter = cfilter;
    snprintf(s.iface, sizeof(s.iface), "eth0");
    snprintf(s.version, sizeof(s.version), "0.6.0");
    return ppc_rec_begin(R, c, &SINK, H, &s, "recording-20261216-080000", &ST, "Doors 0.6.0",
                         "PacketShark 0.6.0 (protocol 14)");
}

static int begin(const struct ppc_rec_cfg *c)
{
    return begin_live(c, 1, PPC_CFILTER_ALL);
}

static uint64_t wall(uint32_t t_ms)
{
    return (uint64_t)((int64_t)(START_NS + (uint64_t)t_ms * 1000000u) + STEP_NS);
}

/* A packet of len stored bytes at t_ms, as the helper hands one over. */
static void packet_of(uint32_t t_ms, uint32_t len, uint16_t signal, uint16_t flags)
{
    static uint8_t b[70000];
    struct ppc_record r;
    uint32_t i;

    for (i = 0; i < len; i++) {
        b[i] = (uint8_t)(SEQ + i);
    }
    memset(&r, 0, sizeof(r));
    r.seq = ++SEQ;
    r.wire_len = len + 100;
    r.cap_len = (uint16_t)len;
    r.signal = signal;
    r.flags = flags;
    ppc_stats_frame(&ST, PPC_CLASS_TCP, r.wire_len, PPC_FATE_STORED);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        ST.signals[i] += (signal >> i) & 1u;
    }
    ppc_rec_packet(R, &r, b, len, wall(t_ms), t_ms);
}

static void packet(uint32_t t_ms, uint32_t len)
{
    packet_of(t_ms, len, 0, 0);
}

/* Everything the writer was told is done: the newest named file. */
static void names(void)
{
    uint32_t n;

    for (n = C.last_n; n > 0 && C.f[n].state == F_OPEN; n--) {
    }
    CARD.closed = n;
    CARD.dropped = C.stalls ? CARD.dropped : C.dropped;
}

static unsigned tick(uint32_t t_ms)
{
    names();
    NOW.t_ms = t_ms;
    return ppc_rec_tick(R, &NOW);
}

/* 1 when its end's record is the last thing in the journal. */
static int finish(uint32_t t_ms, enum ppc_rec_end why)
{
    NOW.t_ms = t_ms;
    ppc_rec_end(R, &NOW, why);
    return C.jlast.type == PPC_RJ_END && C.records[PPC_RJ_END] == 1;
}

static struct ppc_evt_rec status(void)
{
    struct ppc_evt_rec s;

    ppc_rec_status(R, &s);
    return s;
}

/* The journal's record number i (from 0) of a type; 0 when there is none. */
static int jrec(unsigned type, uint32_t i, struct ppc_rj_rec *r)
{
    size_t at = 0;

    while (at < C.jn) {
        int k = ppc_rj_get(C.j + at, C.jn - at, r);

        if (k <= 0) {
            return 0;
        }
        at += (size_t)k;
        if (r->type == type && i-- == 0) {
            return 1;
        }
    }
    return 0;
}

/* File n's SEG_CLOSE as it was last said. */
static int closed_as(uint32_t n, struct ppc_rj_rec *r)
{
    struct ppc_rj_rec x;
    uint32_t i;
    int found = 0;

    for (i = 0; jrec(PPC_RJ_SEG_CLOSE, i, &x); i++) {
        if (x.u.seg.n == n) {
            *r = x;
            found = 1;
        }
    }
    return found;
}

/* A note of a kind, the i-th; its value, or -1. */
static int64_t note_of(unsigned note, uint32_t i, uint32_t *t_ms)
{
    struct ppc_rj_rec r;
    uint32_t k;

    for (k = 0; jrec(PPC_RJ_NOTE, k, &r); k++) {
        if (r.u.note.note == note && i-- == 0) {
            if (t_ms) {
                *t_ms = r.u.note.t_ms;
            }
            return r.u.note.value;
        }
    }
    return -1;
}

/* ---- a segment, walked block by block ------------------------------------------------------------ */

#define COMMENTS 64

struct walk {
    int ok;              /* every block whole, one section, one interface, the statistics last */
    uint32_t packets;
    uint64_t first_id;
    uint64_t last_id;
    uint64_t holes;      /* numbers skipped between its packets */
    uint64_t said;       /* packets its gap comments name */
    uint64_t first_said; /* of them, on its first packet */
    uint64_t ifrecv, ifdrop, osdrop, usrdeliv, start_ns, end_ns, first_ns, last_ns;
    int have_drops;
    char sec[COMMENTS][128];
    unsigned nsec;
    char pkt[COMMENTS][128];
    uint64_t pkt_id[COMMENTS];
    unsigned npkt;
    char filter[128];
    char ifname[32];
};

static uint16_t g16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t g32(const uint8_t *p)
{
    return (uint32_t)g16(p) | (uint32_t)g16(p + 2) << 16;
}

static uint64_t g64(const uint8_t *p)
{
    return (uint64_t)g32(p) | (uint64_t)g32(p + 4) << 32;
}

static uint64_t gts(const uint8_t *p)
{
    return (uint64_t)g32(p) << 32 | g32(p + 4);
}

static void walk(const uint8_t *b, size_t n, struct walk *w)
{
    size_t at = 0;
    uint32_t blocks = 0;
    uint32_t last = 0;

    memset(w, 0, sizeof(*w));
    w->ok = 1;
    while (at < n && w->ok) {
        uint32_t type;
        uint32_t len;
        uint32_t o;
        uint64_t id = 0;
        int first_comment = 1;

        if (n - at < 12u || (len = g32(b + at + 4)) < 12u || (len & 3u) || len > n - at || g32(b + at + len - 4u) != len) {
            w->ok = 0;
            return;
        }
        type = g32(b + at);
        blocks++;
        last = type;
        w->ok &= (type == 0x0a0d0d0au) == (blocks == 1) && (type == 1u) == (blocks == 2);
        o = type == 0x0a0d0d0au ? 24u : type == 1u ? 16u : type == 5u ? 20u : 28u + ((g32(b + at + 20) + 3u) & ~3u);
        if (type == 6u) {
            uint64_t ts = gts(b + at + 12);
            uint32_t k;

            w->packets++;
            if (w->packets == 1) {
                w->first_ns = ts;
            }
            w->last_ns = ts;
            for (k = o; k + 4u <= len - 4u && g16(b + at + k); k += 4u + ((g16(b + at + k + 2) + 3u) & ~3u)) {
                if (g16(b + at + k) == 5u) {
                    id = g64(b + at + k + 4);
                }
            }
            w->ok &= id != 0 && id > w->last_id;
            if (w->packets == 1) {
                w->first_id = id;
            } else {
                w->holes += id - w->last_id - 1u;
            }
            w->last_id = id;
        }
        while (o + 4u <= len - 4u) {
            uint16_t code = g16(b + at + o);
            uint16_t l = g16(b + at + o + 2);
            const uint8_t *v = b + at + o + 4;

            if (code == 0) {
                break;
            }
            if (type == 0x0a0d0d0au && code == 1 && w->nsec < COMMENTS) {
                snprintf(w->sec[w->nsec++], 128, "%.*s", l, (const char *)v);
            } else if (type == 1u && code == 11) {
                snprintf(w->filter, sizeof(w->filter), "%.*s", l - 1, (const char *)v + 1);
            } else if (type == 1u && code == 2) {
                snprintf(w->ifname, sizeof(w->ifname), "%.*s", l, (const char *)v);
            } else if (type == 6u && code == 1) {
                char t[128];
                unsigned gap = 0;

                snprintf(t, sizeof(t), "%.*s", l, (const char *)v);
                if (sscanf(t, "PacketShark: %u packet", &gap) == 1 && strstr(t, "not in this recording")) {
                    w->ok &= first_comment; /* the gap comes before what else is said */
                    w->said += gap;
                    w->first_said += w->packets == 1 ? gap : 0;
                }
                first_comment = 0;
                if (w->npkt < COMMENTS) {
                    w->pkt_id[w->npkt] = id;
                    snprintf(w->pkt[w->npkt++], 128, "%s", t);
                }
            } else if (type == 5u) {
                switch (code) {
                case 2:
                    w->start_ns = gts(v);
                    break;
                case 3:
                    w->end_ns = gts(v);
                    break;
                case 4:
                    w->ifrecv = g64(v);
                    break;
                case 5:
                    w->ifdrop = g64(v);
                    w->have_drops = 1;
                    break;
                case 7:
                    w->osdrop = g64(v);
                    break;
                case 8:
                    w->usrdeliv = g64(v);
                    break;
                default:
                    break;
                }
            }
            o += 4u + ((l + 3u) & ~3u);
        }
        at += len;
    }
    w->ok &= at == n && last == 5u && blocks == w->packets + 3u;
}

static int says(const struct walk *w, int sec, const char *what)
{
    unsigned i;
    unsigned n = 0;

    for (i = 0; i < (sec ? w->nsec : w->npkt); i++) {
        n += strcmp(sec ? w->sec[i] : w->pkt[i], what) == 0;
    }
    return n == 1;
}

/* ---- what holds at every step, and at the end ------------------------------------------------------ */

/* RECORDER.md §3's sums, from the recorder's own words and the card's. */
static int sums_ok(void)
{
    struct ppc_evt_rec s = status();
    uint32_t there = 0;
    uint32_t i;

    for (i = 1; i <= C.last_n; i++) {
        there += C.f[i].state == F_OPEN || C.f[i].state == F_NAMED;
    }
    return ST.seen == ST.stored + ST.held + ST.shed && ST.stored == s.packets_written + s.packets_unwritten &&
           (C.refuse_all || s.packets_written == s.packets_kept + C.gone) &&
           (C.refuse_all || s.bytes_kept == C.bytes + C.jn + PPC_RJ_HEAD_LEN) && s.bytes_kept <= s.budget &&
           (C.refuse_all || s.segs == there) && s.segs_gone == C.records[PPC_RJ_SEG_GONE] &&
           s.bytes_written >= s.bytes_kept && !C.broken_rule;
}

/* A finished recording, read as one that is opened later is: the journal
 * against the files, and both against the capture's counters. */
static int whole_ok(void)
{
    static struct walk w;
    struct ppc_rj_rec r;
    struct ppc_rj_end end;
    uint64_t frames = 0, bytes = 0, written = 0, unwritten = 0, shed = 0, held = 0, kept = 0, kept_bytes = 0, all = 0;
    uint64_t told = 0, noted = 0, cls = 0;
    uint64_t prev_last = 0;
    uint32_t next_bucket = 0, files = 0, n = 0, i;
    int ok = 1;
    int gap_free = 1;

    if (!jrec(PPC_RJ_END, 0, &r) || C.records[PPC_RJ_END] != 1 || C.jlast.type != PPC_RJ_END) {
        return 0;
    }
    end = r.u.end;
    for (i = 0; jrec(PPC_RJ_BUCKET, i, &r); i++) {
        ok &= r.u.bucket.index >= next_bucket; /* a jump leaves some out, none comes twice */
        next_bucket = r.u.bucket.index + 1u;
        ok &= r.u.bucket.frames == r.u.bucket.written + r.u.bucket.unwritten + r.u.bucket.shed + r.u.bucket.held;
        ok &= r.u.bucket.peak_bytes <= r.u.bucket.bytes && r.u.bucket.peak_frames <= r.u.bucket.frames &&
              (r.u.bucket.frames == 0 || r.u.bucket.peak_frames > 0);
        frames += r.u.bucket.frames;
        bytes += r.u.bucket.bytes;
        written += r.u.bucket.written;
        unwritten += r.u.bucket.unwritten;
        shed += r.u.bucket.shed;
        held += r.u.bucket.held;
        cls += r.u.bucket.cls_bytes[PPC_CLASS_TCP];
    }
    ok &= frames == ST.seen && bytes == ST.bytes && shed == ST.shed && held == ST.held && cls == ST.cls_bytes[PPC_CLASS_TCP];
    ok &= end.seen == ST.seen && end.stored == ST.stored && end.shed == ST.shed && end.held == ST.held;
    ok &= written == end.written && unwritten == end.unwritten && end.stored == end.written + end.unwritten;
    for (i = 0; jrec(PPC_RJ_NOTE, i, &r); i++) {
        noted += r.u.note.note == PPC_RJN_UNWRITTEN ? (uint64_t)r.u.note.value : 0;
    }
    ok &= noted == end.unwritten || C.records[PPC_RJ_NOTE] > 30u; /* (past 32 a minute some wait for no one) */
    for (i = 0; jrec(PPC_RJ_SEG_CLOSE, i, &r); i++) {
        const struct ppc_rj_seg s = r.u.seg;
        const struct file *f = &C.f[s.n];

        if (s.n <= n) {
            ok &= (s.flags & PPC_RJS_PROTECTED) != 0; /* said again: a mark keeps it since */
            continue;
        }
        ok &= s.n == ++n && s.packets > 0;
        all += s.bytes;
        if (f->state == F_GONE) {
            gap_free = 0;
            continue;
        }
        files++;
        kept += s.packets;
        kept_bytes += s.bytes;
        walk(f->b, f->n, &w);
        ok &= w.ok && f->n == s.bytes && w.packets == s.packets && w.usrdeliv == s.packets && w.ifrecv >= s.packets &&
              w.first_id == s.first_seq && w.last_id == s.last_seq && w.holes == w.said - w.first_said &&
              s.t1_ms >= s.t0_ms && w.start_ns == w.first_ns && w.end_ns == w.last_ns;
        if (gap_free) { /* from the first file on, every number that is not there is said on the next that is */
            ok &= w.first_id - prev_last - 1u == w.first_said;
        }
        prev_last = w.last_id;
        gap_free = 1;
        told += w.said;
    }
    ok &= n == C.last_n && files == end.segments && kept == end.written - end.removed && kept_bytes == end.bytes_kept &&
          all == end.bytes_written && end.segments_gone == C.records[PPC_RJ_SEG_GONE] && C.last_n == files + end.segments_gone;
    ok &= end.segments_gone > 0 || told <= end.unwritten;
    return ok && !C.broken_rule && C.high <= C.budget;
}

/* The history that was fed as the recording ran against one that reads its
 * journal: no record refused by either, the same answers, and what they say
 * is there is what is there. */
static int history_ok(void)
{
    static struct ppc_evt_hist_col a[PPC_HIST_COLS];
    static struct ppc_evt_hist_col b[PPC_HIST_COLS];
    static struct ppc_evt_hist_evt ea[PPC_HIST_EVT_PAGE];
    static struct ppc_evt_hist_evt eb[PPC_HIST_EVT_PAGE];
    struct ppc_hist *read = ppc_hist_new();
    struct ppc_hist_info i;
    struct ppc_hist_info k;
    uint8_t *j = malloc(PPC_RJ_HEAD_LEN + C.jn);
    uint32_t from = 0, to = NOW.t_ms + 1u, from2 = 0, to2 = NOW.t_ms + 1u, na = 0, nb = 0;
    int torn = 1;
    int ok;

    ppc_rj_head(j, PPC_RJ_HEAD_LEN);
    memcpy(j + PPC_RJ_HEAD_LEN, C.j, C.jn);
    ok = ppc_hist_load(read, j, PPC_RJ_HEAD_LEN + C.jn, &torn) == PPC_RJ_HEAD_LEN + C.jn && !torn;
    ppc_hist_info(H, &i);
    ppc_hist_info(read, &k);
    ok &= i.bad == 0 && k.bad == 0 && i.dur_ms == k.dur_ms && i.segs == k.segs && i.packets_kept == k.packets_kept &&
          i.bytes_kept == k.bytes_kept && i.kept_from_ms == k.kept_from_ms && i.events == k.events && i.marks == k.marks;
    ok &= i.kept_from_ms == status().kept_from_ms && i.segs == status().segs && i.packets_kept == status().packets_kept && i.bytes_kept == C.bytes &&
          i.packets_written == status().packets_written && i.packets_unwritten == status().packets_unwritten &&
          i.seen == ST.seen && i.held == ST.held && i.shed == ST.shed;
    ok &= ppc_hist_cols(H, &from, &to, PPC_HIST_COLS, a) == ppc_hist_cols(read, &from2, &to2, PPC_HIST_COLS, b) &&
          memcmp(a, b, sizeof(a)) == 0;
    ok &= ppc_hist_events(H, 0, to, 0, ea, PPC_HIST_EVT_PAGE, &na) == ppc_hist_events(read, 0, to, 0, eb, PPC_HIST_EVT_PAGE, &nb) &&
          na == nb && memcmp(ea, eb, sizeof(ea)) == 0;
    ppc_hist_free(read);
    free(j);
    return ok;
}

/* ---- segments ------------------------------------------------------------------------------------------ */

static int read_back(uint32_t n, uint32_t *packets, uint64_t *first_id)
{
    static struct ppc_pcapng_reader rd;
    struct ppc_frame f;
    char path[64];
    int fd;
    int rc;

    snprintf(path, sizeof(path), "/tmp/ppc_rec_test-%ld.pcapng", (long)getpid());
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    unlink(path);
    if (fd < 0 || write(fd, C.f[n].b, C.f[n].n) != (ssize_t)C.f[n].n || lseek(fd, 0, SEEK_SET) != 0) {
        return -1;
    }
    *packets = 0;
    rc = ppc_pcapng_open(&rd, fd);
    while (rc == 0 && (rc = ppc_pcapng_next(&rd, &f)) == 1) {
        if ((*packets)++ == 0) {
            *first_id = rd.packet_id;
        }
        rc = 0;
        if (f.cap_len > 65535u) {
            rc = -1;
        }
    }
    close(fd);
    return rc;
}

static void test_segments(void)
{
    static struct walk w;
    struct ppc_rec_cfg c = cfg_of(4u << 20, PPC_REC_ROLL);
    struct ppc_rj_rec r;
    uint64_t id = 0;
    uint32_t n = 0;
    uint32_t i;

    c.seg_packets = 10;
    c.seg_bytes = 64 * 1024;
    check("begin: the session is journaled, with the budget, the limit and WHEN FULL of the configuration",
          begin(&c) == 0 && jrec(PPC_RJ_SESSION, 0, &r) && r.u.session.budget == c.budget && r.u.session.limit_s == 3600 &&
              r.u.session.roll == PPC_REC_ROLL && strcmp(r.u.session.iface, "eth0") == 0 && C.records[PPC_RJ_SESSION] == 1);
    check("begin: no file before a packet", tick(1000) == 0 && C.last_n == 0 && status().segs == 0 &&
                                                status().kept_from_ms == UINT32_MAX);
    for (i = 0; i < 25; i++) {
        packet(1500 + i * 10, 60);
    }
    check("a segment is opened by its first packet: SEG_OPEN has its time and its number",
          jrec(PPC_RJ_SEG_OPEN, 0, &r) && r.u.seg.n == 1 && r.u.seg.t0_ms == 1500 && r.u.seg.first_seq == 1 &&
              jrec(PPC_RJ_SEG_OPEN, 1, &r) && r.u.seg.n == 2 && r.u.seg.t0_ms == 1600 && r.u.seg.first_seq == 11);
    check("the first packet's lead is noted", note_of(PPC_RJN_LEAD, 0, &n) == 1500 && n == 1500);
    check("a segment closes at its packets: ten, ten and five in the open one", C.last_n == 3 && C.f[2].state == F_NAMED &&
                                                                                     C.f[3].state == F_OPEN);
    check("its SEG_CLOSE goes right behind it, before the next one's SEG_OPEN", C.records[PPC_RJ_SEG_CLOSE] == 2 &&
                                                                                     C.jlast.type == PPC_RJ_SEG_OPEN && tick(2000) == 0 &&
                                                                                     C.records[PPC_RJ_SEG_CLOSE] == 2 && sums_ok());
    check("SEG_CLOSE: the file as it is", jrec(PPC_RJ_SEG_CLOSE, 1, &r) && r.u.seg.n == 2 && r.u.seg.t0_ms == 1600 &&
                                              r.u.seg.t1_ms == 1690 && r.u.seg.first_seq == 11 && r.u.seg.last_seq == 20 &&
                                              r.u.seg.packets == 10 && r.u.seg.bytes == C.f[2].n && r.u.seg.flags == 0);
    check("the end: the last segment closed, then its record, then the end's",
          finish(2500, PPC_REC_END_USER) == 1 && C.records[PPC_RJ_SEG_CLOSE] == 3 && whole_ok() &&
              jrec(PPC_RJ_END, 0, &r) && r.u.end.why == PPC_REC_END_USER && r.u.end.t_ms == 2500 && r.u.end.segments == 3 &&
              r.u.end.written == 25 && r.u.end.unwritten == 0 && r.u.end.removed == 0);
    walk(C.f[2].b, C.f[2].n, &w);
    check("a segment is a whole pcapng file: section, interface, its packets, its statistics", w.ok && w.packets == 10);
    check("its section says which recording and which file, HEADERS, the source, its losses, the filter",
          says(&w, 1, "PacketShark: file 2 of recording-20261216-080000") &&
              says(&w, 1, "PacketShark: HEADERS: headers and network plumbing only, no payload") &&
              says(&w, 1, "PacketShark: interface eth0, Ethernet") &&
              says(&w, 1, "PacketShark: losses are counted at the capture socket only") &&
              says(&w, 1, "PacketShark: losses before the socket are not counted: NIC, driver, bus") &&
              says(&w, 1, "PacketShark: a packet's number is its place in the recording: a jump is packets not in it") &&
              says(&w, 1, "PacketShark: capture filter: EVERYTHING") && strcmp(w.ifname, "eth0") == 0 && !w.filter[0]);
    check("its statistics are its own time's: from its first packet to its last, the frames seen meanwhile",
          w.start_ns == wall(1600) && w.end_ns == wall(1690) && w.ifrecv == 10 && w.usrdeliv == 10 && w.have_drops);
    check("ppc_pcapng reads it, the packets' numbers with it", read_back(3, &n, &id) == 0 && n == 5 && id == 21);

    /* bytes: never past the limit, the packet that does not fit begins the next */
    c = cfg_of(4u << 20, PPC_REC_ROLL);
    c.seg_bytes = 16 * 1024;
    begin(&c);
    for (i = 0; i < 100; i++) {
        packet(i, 900);
    }
    finish(1000, PPC_REC_END_USER);
    {
        int ok = C.last_n > 4;

        for (i = 1; i <= C.last_n; i++) {
            ok &= C.f[i].n <= c.seg_bytes && (i == C.last_n || C.f[i].n + 900 + 60 + 128 > c.seg_bytes);
        }
        check("a segment closes at its bytes: never larger, and the packet that does not fit begins the next", ok && whole_ok());
    }
    /* one no file would hold is not written (only a test's files are so
     * small: the largest block there is fits the real ones 170 times) */
    begin(&c);
    packet(0, 60);
    packet(1, 10000);
    packet(2, 10000);
    packet(3, 60000);
    packet(4, 60);
    finish(1000, PPC_REC_END_USER);
    check("large packets: each in a file that holds it, and one that none does is counted, not written",
          whole_ok() && status().packets_written == 4 && status().packets_unwritten == 1 && C.f[1].n <= c.seg_bytes &&
              C.f[2].n <= c.seg_bytes);

    /* time: at a tick with nothing coming, and at a packet */
    c = cfg_of(4u << 20, PPC_REC_ROLL);
    c.seg_bytes = 16 * 1024;
    c.seg_ms = 5000;
    begin(&c);
    packet(100, 60);
    tick(5099);
    i = C.f[1].state == F_OPEN;
    tick(5100);
    check("a segment closes at its time though nothing comes", i && C.f[1].state == F_NAMED && C.open_n == 0);
    packet(6000, 60);
    packet(10999, 60);
    packet(11000, 60);
    check("and at the packet that comes at it: that one begins the next",
          C.last_n == 3 && C.f[2].state == F_NAMED && jrec(PPC_RJ_SEG_OPEN, 2, &r) && r.u.seg.t0_ms == 11000);
    check("no packet, no file: a quiet stretch has none", tick(40000) == 0 && C.last_n == 3 && C.open_n == 0);
    finish(41000, PPC_REC_END_LIMIT);
    check("the recording holds", whole_ok());

    /* what the defaults are: what the buffer holds */
    check("the defaults are what the buffer holds whole", PPC_REC_SEG_PACKETS == 65536u &&
                                                              PPC_REC_SEG_BYTES + 65536u * 16u <= 16u * 1024u * 1024u);

    /* a clock step: a file's times are of one clock */
    begin(&c);
    packet(100, 60);
    packet(200, 60);
    ppc_rec_note(R, PPC_RJN_CLOCK_STEP, 300, 3600000);
    STEP_NS = 3600000ll * 1000000;
    packet(300, 60);
    finish(1000, PPC_REC_END_USER);
    walk(C.f[1].b, C.f[1].n, &w);
    i = w.ok && w.packets == 2 && w.last_ns == START_NS + 200000000ull;
    walk(C.f[2].b, C.f[2].n, &w);
    check("a clock step ends the file: each has one clock, and the step is noted",
          i && w.ok && w.packets == 1 && w.first_ns == START_NS + 300000000ull + 3600000000000ull && whole_ok() &&
              note_of(PPC_RJN_CLOCK_STEP, 0, NULL) == 3600000);

    /* the source's words */
    begin_live(&c, 0, PPC_CFILTER_NAMES);
    packet(0, 60);
    finish(10, PPC_REC_END_SOURCE);
    walk(C.f[1].b, C.f[1].n, &w);
    check("a replay says so, counts no loss and names no interface; the filter is written as it was applied",
          w.ok && says(&w, 1, "PacketShark: a replayed or generated source, not an interface; Ethernet") &&
              says(&w, 1, "PacketShark: a replay: no loss is counted") &&
              says(&w, 1, "PacketShark: capture filter: DNS AND DHCP") && !w.ifname[0] && !w.have_drops && w.filter[0]);

    /* nothing at all */
    begin(&c);
    check("a recording of nothing: an end and no file", finish(500, PPC_REC_END_USER) == 1 && C.last_n == 0 &&
                                                            C.records[PPC_RJ_END] == 1 && C.records[PPC_RJ_BUCKET] == 1 &&
                                                            !C.broken_rule);
}

static void test_begin_refused(void)
{
    struct ppc_rec_cfg c = cfg_of(64u << 20, PPC_REC_ROLL);
    struct ppc_rj_session s;
    struct ppc_rec_sink k = SINK;
    struct ppc_rec *x = ppc_rec_new();
    struct ppc_rec_cfg b;
    int ok = 1;

    memset(&s, 0, sizeof(s));
    card_reset(0);
#define REFUSED(edit)                                                                                                    \
    do {                                                                                                                 \
        b = c;                                                                                                           \
        edit;                                                                                                            \
        ok &= ppc_rec_begin(x, &b, &k, NULL, &s, "recording-1", &ST, "", "") == -1;                                      \
    } while (0)
    REFUSED(b.limit_s = 59);
    REFUSED(b.limit_s = 86401);
    REFUSED(b.roll = PPC_REC_FULLS);
    REFUSED(b.budget = PPC_REC_JOURNAL_MAX + PPC_REC_SEG_BYTES);
    REFUSED(b.budget = 5ull << 30);
    REFUSED(b.seg_packets = 65537);
    REFUSED(b.seg_bytes = PPC_REC_SEG_BYTES + 1u);
    REFUSED(b.seg_bytes = 100);
    check("begin: a limit, a budget or a segment out of range is refused", ok && C.jn == 0);
    ok = ppc_rec_begin(x, &c, &k, NULL, &s, "capture-1", &ST, "", "") == -1 &&
         ppc_rec_begin(x, &c, &k, NULL, &s, "../recording-1", &ST, "", "") == -1;
    k.drop = NULL;
    ok &= ppc_rec_begin(x, &c, &k, NULL, &s, "recording-1", &ST, "", "") == -1;
    k = SINK;
    C.refuse_all = 1;
    ok &= ppc_rec_begin(x, &c, &k, NULL, &s, "recording-1", &ST, "", "") == -1;
    C.refuse_all = 0;
    ok &= ppc_rec_begin(x, &c, &k, NULL, &s, "recording-1", &ST, "", "") == 0 &&
          ppc_rec_begin(x, &c, &k, NULL, &s, "recording-1", &ST, "", "") == -1;
    check("begin: another name, half a sink, a sink that refuses, a second time: refused", ok);
    ppc_rec_free(x);
    x = ppc_rec_new();
    ppc_rec_packet(x, NULL, NULL, 0, 0, 0);
    ppc_rec_mark(x, 1, 0);
    ppc_rec_note(x, PPC_RJN_HOLD_ON, 0, 0);
    NOW.t_ms = 0;
    ppc_rec_end(x, &NOW, PPC_REC_END_USER);
    check("before begin nothing is taken", ppc_rec_tick(x, &NOW) == 0 && ppc_rec_ending(x) == 0);
    ppc_rec_free(x);
}

/* ---- packets that are not written, marks, findings ------------------------------------------------------ */

static void test_gaps(void)
{
    static struct walk w;
    struct ppc_rec_cfg c = cfg_of(4u << 20, PPC_REC_ROLL);
    uint32_t t = 0;
    uint32_t i;

    c.seg_bytes = 64 * 1024;
    begin(&c);
    packet(0, 60);
    packet(10, 60);
    C.refuse = 1;
    for (i = 0; i < 7; i++) {
        packet(20 + i, 60);
    }
    i = status().packets_unwritten == 7 && status().packets_written == 2 && sums_ok();
    C.refuse = 0;
    packet_of(50, 60, PPC_SIG_RST, PPC_F_DIRKNOWN | PPC_F_OUT);
    packet(60, 60);
    tick(1000);
    check("a refused packet is counted, never tried again, and the capture goes on", i && status().packets_written == 4 && sums_ok());
    check("and noted once: how many, from when", note_of(PPC_RJN_UNWRITTEN, 0, &t) == 7 && t == 20 &&
                                                     note_of(PPC_RJN_UNWRITTEN, 1, NULL) == -1);
    C.refuse = 1;
    packet(2000, 60);
    tick(3000);
    i = note_of(PPC_RJN_UNWRITTEN, 1, NULL) == -1; /* the card is still behind */
    finish(4000, PPC_REC_END_USER);
    check("one that ends the recording is noted at the end", i && note_of(PPC_RJN_UNWRITTEN, 1, &t) == 1 && t == 2000 && whole_ok());
    walk(C.f[1].b, C.f[1].n, &w);
    check("the next packet written says the gap before what else is said of it",
          w.ok && w.holes == 7 && w.said == 7 && w.npkt == 2 && w.pkt_id[0] == 10 &&
              strcmp(w.pkt[0], "PacketShark: 7 packets before this one are not in this recording: the card was behind") == 0 &&
              strcmp(w.pkt[1], "PacketShark: CONNECTION RESET") == 0);

    /* with no segment open, none is opened for a packet that cannot go in */
    begin(&c);
    C.no_room = 1;
    packet(0, 60);
    packet(1, 60);
    i = C.last_n == 0 && C.records[PPC_RJ_SEG_OPEN] == 0 && C.asked == 2 && status().packets_unwritten == 2;
    C.no_room = 0;
    packet(2, 60);
    finish(10, PPC_REC_END_USER);
    walk(C.f[1].b, C.f[1].n, &w);
    {
        struct ppc_rj_rec r;

        check("no file is opened for a packet that has no room: SEG_OPEN is the first that went into it",
              i && jrec(PPC_RJ_SEG_OPEN, 0, &r) && r.u.seg.first_seq == 3 && r.u.seg.t0_ms == 2 && w.first_said == 2 &&
                  strcmp(w.pkt[0], "PacketShark: 2 packets before this one are not in this recording: the card was behind") == 0 &&
                  whole_ok());
    }
    /* one, in the singular; and a sink that cannot say whether it has room */
    {
        struct ppc_rec_sink blind = SINK;
        struct ppc_rj_session s;

        begin(&c);
        memset(&s, 0, sizeof(s));
        ppc_rec_free(R);
        R = ppc_rec_new();
        card_reset(c.budget);
        blind.room = NULL;
        i = ppc_rec_begin(R, &c, &blind, NULL, &s, "recording-1", &ST, "", "") == 0;
        C.refuse = 1;
        packet(5, 60);
        C.refuse = 0;
        packet(6, 60);
        finish(10, PPC_REC_END_USER);
        walk(C.f[1].b, C.f[1].n, &w);
        check("a sink without room(): the file still says what is in it", i && w.ok && w.packets == 1 && w.first_id == 2 &&
                                                                              strcmp(w.pkt[0], "PacketShark: 1 packet before this one is "
                                                                                               "not in this recording: the card was behind") == 0);
        ppc_rec_free(R);
        R = ppc_rec_new();
        card_reset(c.budget);
        ppc_stats_init(&ST);
        i = ppc_rec_begin(R, &c, &blind, NULL, &s, "recording-1", &ST, "", "") == 0;
        C.refuse = 1;
        packet(5, 60);
        C.refuse = 0;
        finish(10, PPC_REC_END_USER);
        walk(C.f[1].b, C.f[1].n, &w);
        check("and one nothing went into is a whole file of no packet", i && w.ok && w.packets == 0 && C.f[1].state == F_NAMED &&
                                                                            status().packets_unwritten == 1);
    }
    /* a card that is behind all the time makes no flood of notes */
    begin(&c);
    for (i = 0; i < 60000; i++) {
        C.refuse = i & 1;
        packet(i, 60);
        if (i % 1000 == 999) {
            C.refuse = 0;
            tick(i + 1);
        }
    }
    finish(60000, PPC_REC_END_USER);
    check("a gap at every other packet for a minute: at most one note each ten seconds",
          C.records[PPC_RJ_NOTE] <= 9 && status().packets_unwritten == 30000 && sums_ok());
}

static void test_marks(void)
{
    static struct walk w;
    struct ppc_rec_cfg c = cfg_of(4u << 20, PPC_REC_ROLL);
    struct ppc_rj_rec r;

    c.seg_bytes = 64 * 1024;
    begin(&c);
    packet(1000, 60);
    ppc_rec_mark(R, 1, 2000);
    packet(1999, 60); /* older than the mark, though it comes after */
    C.refuse = 1;
    packet(2000, 60);
    C.refuse = 0;
    packet_of(3723000, 60, PPC_SIG_RETRANS | PPC_SIG_DNS_NOREPLY | (3u << PPC_DIAG_SHIFT), 0);
    packet(3723001, 60);
    ppc_rec_mark(R, 2, 3723002);
    finish(3724000, PPC_REC_END_USER);
    walk(C.f[1].b, C.f[1].n, &w);
    check("a mark is journaled and said on the first written packet at or after it, once",
          jrec(PPC_RJ_MARK, 0, &r) && r.u.mark.id == 1 && r.u.mark.at_ms == 2000 && jrec(PPC_RJ_MARK, 1, &r) && r.u.mark.id == 2 &&
              C.last_n == 2);
    walk(C.f[2].b, C.f[2].n, &w);
    check("its words, after the gap's and before the findings', as SAVE writes them",
          w.ok && w.npkt == 4 && w.pkt_id[3] == 4 && strstr(w.pkt[0], "1 packet before this one is not") &&
              strcmp(w.pkt[1], "PacketShark: MARK 1 \xc2\xb7 00:02 into the capture") == 0 &&
              strcmp(w.pkt[2], "PacketShark: RETRANSMISSION") == 0 &&
              strcmp(w.pkt[3], "PacketShark: DNS QUERY NOT ANSWERED") == 0);
    check("a mark no packet came after is the journal's alone; the recording holds", whole_ok());
}

/* ---- WHEN FULL ------------------------------------------------------------------------------------------------ */

static void test_stop(void)
{
    struct ppc_rec_cfg c = cfg_of(256u << 10, PPC_REC_STOP);
    uint32_t i;
    uint32_t at = 0;
    unsigned why = 0;

    c.seg_bytes = 32 * 1024;
    begin(&c);
    for (i = 0; i < 10000 && !why; i++) {
        packet(i, 500);
        why = ppc_rec_ending(R);
        at = i;
    }
    check("STOP: it has to end once the budget is nearly used, every packet written until then",
          why == PPC_REC_END_BUDGET && status().packets_unwritten == 0 && status().segs_gone == 0 &&
              status().bytes_kept <= c.budget && status().bytes_kept - C.jn > (256u << 10) - (48u << 10));
    for (i = 0; i < 128; i++) { /* what a batch still brings */
        packet(at + i, 40);
    }
    i = status().packets_unwritten == 0;
    check("STOP: there is still room for what the batch brings, and the tick says why too", i && tick(at + 300) == PPC_REC_END_BUDGET);
    for (i = 0; i < 2000; i++) {
        packet(at + 300, 500);
    }
    check("STOP: past the budget nothing is written, and it is counted", status().packets_unwritten > 1900 && sums_ok());
    finish(at + 1000, PPC_REC_END_BUDGET);
    check("STOP: nothing was removed, all of it inside the budget, the end says why",
          whole_ok() && C.records[PPC_RJ_SEG_GONE] == 0 && status().why == PPC_REC_END_BUDGET && C.high <= c.budget);
}

static void test_roll(void)
{
    struct ppc_rec_cfg c = cfg_of(256u << 10, PPC_REC_ROLL);
    struct ppc_rj_rec r;
    uint32_t i;
    int ok = 1;

    c.seg_bytes = 32 * 1024;
    begin(&c);
    for (i = 0; i < 4000; i++) {
        packet(i * 10, 500);
        if (i % 100 == 99) {
            ok &= tick(i * 10 + 10) == 0 && sums_ok();
        }
    }
    check("KEEP THE NEWEST: it goes on, inside its budget at every moment", ok && status().packets_unwritten == 0 &&
                                                                                 C.high <= c.budget && status().segs_gone > 50);
    ok = 1;
    for (i = 0; jrec(PPC_RJ_SEG_GONE, i, &r); i++) {
        struct ppc_rj_rec was;

        ok &= r.u.seg.n == i + 1u && jrec(PPC_RJ_SEG_CLOSE, i, &was) && was.u.seg.packets == r.u.seg.packets &&
              was.u.seg.bytes == r.u.seg.bytes && was.u.seg.t1_ms == r.u.seg.t1_ms && was.u.seg.last_seq == r.u.seg.last_seq;
    }
    check("the oldest goes first, its record saying the file as it was", ok && i > 50);
    {
        struct ppc_evt_rec s = status();

        ok = jrec(PPC_RJ_SEG_CLOSE, s.segs_gone, &r) && s.kept_from_ms == r.u.seg.t0_ms;
        check("kept since: the oldest packet that is still there", ok && s.segs >= 6);
    }
    finish(40000, PPC_REC_END_USER);
    check("the recording holds", whole_ok());

    /* a writer that names nothing: nothing can go, so packets wait for none */
    begin(&c);
    for (i = 0; i < 4000; i++) {
        packet(i, 500);
        NOW.t_ms = i;
        if (i % 100 == 99) {
            ppc_rec_tick(R, &NOW); /* CARD.closed stays 0 */
        }
    }
    ok = status().packets_unwritten > 3000 && status().segs_gone == 0 && C.high <= c.budget && ppc_rec_ending(R) == 0 &&
         sums_ok();
    tick(4001);
    for (i = 0; i < 1000; i++) {
        packet(4001 + i, 500);
    }
    check("no file is removed before it has its name; once it has, the newest are kept again",
          ok && status().segs_gone > 0 && finish(6000, PPC_REC_END_USER) == 1 && whole_ok());
}

static void test_protect(void)
{
    struct ppc_rec_cfg c = cfg_of(1u << 20, PPC_REC_ROLL);
    struct ppc_rj_rec r;
    uint32_t i;
    uint32_t last = 0;
    int ok;

    /* to the millisecond: files of one second each, a mark at 100,000 */
    c.seg_bytes = 32 * 1024;
    c.seg_ms = 1000;
    begin(&c);
    packet(38999, 60); /* n 1: 38,999 */
    packet(39999, 60); /* n 2: ends at 39,999: a millisecond too old */
    packet(40999, 60); /* n 3 */
    tick(42000);
    /* a file that ends exactly a minute before the mark */
    begin(&c);
    packet(38000, 60);
    packet(38999, 60); /* n 1: to 38,999 */
    packet(39500, 60); /* n 2: to 39,999 */
    packet(39999, 60);
    packet(40600, 60); /* n 3: 40,600 alone */
    tick(42000);
    ppc_rec_mark(R, 1, 99999);
    i = status().segs_protected;
    check("a mark keeps the files with a packet a minute before it: one that ends then, not one that ended a ms earlier",
          C.last_n == 3 && i == 2);
    packet(120000, 60);  /* n 4 */
    packet(159999, 60);  /* n 5: exactly a minute after */
    packet(161500, 60);  /* n 6: later */
    tick(163000);
    tick(164000);
    check("and a minute after it: a file with a packet then is kept as it closes, a later one is not",
          C.last_n == 6 && status().segs_protected == 4 && closed_as(4, &r) && (r.u.seg.flags & PPC_RJS_PROTECTED) &&
              closed_as(5, &r) && (r.u.seg.flags & PPC_RJS_PROTECTED) && closed_as(6, &r) && r.u.seg.flags == 0);
    check("a file that was closed before the mark is said again, kept by it: the history knows which",
          closed_as(1, &r) && r.u.seg.flags == 0 && closed_as(2, &r) && (r.u.seg.flags & PPC_RJS_PROTECTED) && closed_as(3, &r) &&
              (r.u.seg.flags & PPC_RJS_PROTECTED) && C.records[PPC_RJ_SEG_CLOSE] == 8);
    check("kept since leaves a mark's files out", status().kept_from_ms == 38000);

    /* rolling over them: they stay */
    for (i = 0; i < 4000; i++) {
        packet(170000 + i, 900);
        if (i % 50 == 49) {
            tick(170000 + i);
        }
    }
    ok = C.f[2].state == F_NAMED && C.f[3].state == F_NAMED && C.f[4].state == F_NAMED && C.f[5].state == F_NAMED &&
         C.f[1].state == F_GONE && C.f[6].state == F_GONE && status().segs_protected == 4;
    check("KEEP THE NEWEST passes over a mark's files", ok && status().segs_gone > 10 && sums_ok());
    finish(180000, PPC_REC_END_USER);
    check("the recording holds", whole_ok());

    /* half of the share, and no more */
    c = cfg_of(512u << 10, PPC_REC_ROLL);
    c.seg_bytes = 32 * 1024;
    begin(&c);
    ok = 1;
    for (i = 0; i < 6000; i++) {
        packet(i * 10, 900);
        if (i % 50 == 49) {
            uint64_t prot = 0;
            uint32_t k;

            tick(i * 10);
            ppc_rec_mark(R, i / 50 + 1u, i * 10);
            for (k = 1; k <= C.last_n; k++) {
                prot += C.f[k].state == F_NAMED && closed_as(k, &r) && (r.u.seg.flags & PPC_RJS_PROTECTED) ? r.u.seg.bytes : 0;
            }
            ok &= prot <= (512u << 10) / 2u && status().segs_protected * 30000u <= (512u << 10) / 2u + 30000u && sums_ok();
            last = i / 50 + 1u;
        }
    }
    check("marks all the time: at most half is kept for them, and the newest goes on being kept",
          ok && status().segs_protected >= 7 && status().packets_unwritten == 0 && status().segs_gone > 100);
    check("and a mark that keeps no more is told once", note_of(PPC_RJN_PROTECT_FULL, 0, NULL) == 0 &&
                                                            C.records[PPC_RJ_NOTE] <= last + 1u);
    finish(60000, PPC_REC_END_USER);
    check("the recording holds", whole_ok() && C.high <= c.budget);
}

static void test_reserve(void)
{
    struct ppc_rec_cfg c = cfg_of(1u << 20, PPC_REC_ROLL);
    uint32_t i;
    int ok;

    c.seg_bytes = 32 * 1024;
    c.reserve = 64u << 20;
    begin(&c);
    for (i = 0; i < 200; i++) {
        packet(i * 10, 900); /* 6 files and an open one */
    }
    ppc_rec_mark(R, 1, 100); /* far enough back to keep the first ones */
    ok = tick(2000) == 0 && C.last_n == 7;
    c.roll = PPC_REC_ROLL;
    CARD.free_bytes = (64u << 20) - 1u;
    ok &= tick(3000) == 0 && status().segs_gone == 0;
    check("(every file is a mark's here)", ok == 0 || status().segs_protected == 6);
    finish(4000, PPC_REC_END_USER);

    /* without marks: one file, then what the card says of it */
    begin(&c);
    for (i = 0; i < 200; i++) {
        packet(i * 10, 900);
    }
    ok = tick(2000) == 0;
    CARD.free_bytes = 64u << 20;
    ok &= tick(3000) == 0 && status().segs_gone == 0;
    CARD.free_bytes = (64u << 20) - 1u;
    ok &= tick(4000) == 0 && status().segs_gone == 1;
    ok &= tick(5000) == 0 && status().segs_gone == 1; /* the card has not said yet */
    ok &= tick(6000) == 0 && status().segs_gone == 2;
    check("the card fills from elsewhere: KEEP THE NEWEST gives a file back, waits for what the card says, then the next", ok);
    ppc_rec_mark(R, 1, 6000);
    ok = status().segs_protected == 4; /* 3 to 6, all in its minute */
    ok &= tick(8000) == 0 && status().segs_gone == 3 && C.f[3].state == F_GONE;
    check("a mark's files go last, when there is no other", ok);
    for (i = 10000; i <= 14000; i += 2000) {
        ok &= tick(i) == 0;
    }
    ok &= status().segs_gone == 6 && sums_ok();
    check("with none left to give the recording ends: NO ROOM", ok && tick(16000) == PPC_REC_END_NOSPACE);
    finish(16000, PPC_REC_END_NOSPACE);
    check("the recording holds", whole_ok());

    c.roll = PPC_REC_STOP;
    begin(&c);
    packet(0, 60);
    CARD.free_bytes = 1;
    check("STOP: it ends at once, and removes nothing", tick(1000) == PPC_REC_END_NOSPACE && C.records[PPC_RJ_SEG_GONE] == 0);
    begin(&c);
    packet(0, 60);
    CARD.free_bytes = 0;
    check("a card that has not said how much is free is not a full one", tick(1000) == 0);

    /* Audit 2026-12-17, M1: after quiet hours the files are small; a burst
     * from elsewhere leaves the card 100 KiB short. One file of about
     * 32 KiB every 2 s does not keep up: enough files go at once to cover
     * the shortfall, then the card is waited for. */
    c.roll = PPC_REC_ROLL;
    begin(&c);
    for (i = 0; i < 400; i++) {
        packet(i * 10, 900);
    }
    ok = tick(5000) == 0 && status().segs_gone == 0;
    CARD.free_bytes = (64u << 20) - 100u * 1024u;
    ok &= tick(6000) == 0;
    {
        uint32_t gone = status().segs_gone;

        check("M1: a shortfall of 100 KiB gives back as many files as cover it at once, not one",
              ok && gone >= 4 && gone <= 5 && sums_ok());
        ok = tick(7000) == 0 && status().segs_gone == gone;
        check("M1: and then waits for the card, counting what it gave back as free", ok);
        CARD.free_bytes = 64u << 20;
        ok = tick(9000) == 0 && status().segs_gone == gone;
        check("M1: the card says it is clear: nothing more is given back", ok);
        /* the card says enough is free, but the writer still holds 200 KiB
         * that will take room: they count */
        CARD.pending_bytes = 200u * 1024u;
        ok = tick(10000) == 0 && status().segs_gone > gone;
        check("M1: bytes given to the writer and not yet on the card count against the reserve", ok && sums_ok());
        CARD.pending_bytes = 0;
    }
    finish(12000, PPC_REC_END_USER);
    check("M1: the recording holds", whole_ok());

    /* The card stalls: what was given back is not removed for many seconds,
     * so the card goes on saying it is short. */
    begin(&c);
    for (i = 0; i < 400; i++) {
        packet(i * 10, 900);
    }
    ok = tick(5000) == 0 && status().segs_gone == 0;
    CARD.free_bytes = (64u << 20) - 100u * 1024u;
    C.stalls = 1;
    ok &= tick(6000) == 0;
    {
        uint32_t gone = status().segs_gone;

        ok &= gone >= 4;
        for (i = 7000; i <= 20000; i += 1000) {
            ok &= tick(i) == 0 && status().segs_gone == gone;
        }
        check("a card that stalls: one round of files is given back, and no other before the writer has come to it", ok);
        C.stalls = 0;
        ok = tick(21000) == 0 && status().segs_gone == gone;
        CARD.free_bytes = 64u << 20;
        ok &= tick(23000) == 0 && status().segs_gone == gone;
        check("it goes on: nothing more is given back once it says it is clear", ok);
        CARD.free_bytes = (64u << 20) - 1u;
        ok = tick(24000) == 0 && status().segs_gone == gone + 1u && sums_ok();
        check("and short again later, the next one goes", ok);
    }
    finish(25000, PPC_REC_END_USER);
    check("the stalled recording holds", whole_ok());
}

/* ---- the card fails, the end -------------------------------------------------------------------------------------- */

static void test_end(void)
{
    struct ppc_rec_cfg c = cfg_of(1u << 20, PPC_REC_ROLL);
    struct ppc_evt_rec s;
    struct ppc_rj_rec r;
    int ok;

    c.seg_bytes = 32 * 1024;
    begin(&c);
    packet(0, 60);
    tick(1000);
    NOW.t_ms = 2000;
    ppc_rec_end(R, &NOW, PPC_REC_END_LINK);
    check("the end: the last file closed, its record, then the end's, nothing waited for",
          C.f[1].state == F_NAMED && C.records[PPC_RJ_SEG_CLOSE] == 1 && jrec(PPC_RJ_END, 0, &r) && C.jlast.type == PPC_RJ_END &&
              r.u.end.why == PPC_REC_END_LINK && r.u.end.t_ms == 2000 && whole_ok());
    packet(2001, 60);
    ppc_rec_mark(R, 9, 2001);
    ppc_rec_note(R, PPC_RJN_HOLD_ON, 2001, 0);
    ppc_rec_end(R, &NOW, PPC_REC_END_USER);
    ok = C.records[PPC_RJ_MARK] == 0 && status().packets_unwritten == 1 && tick(3000) == PPC_REC_END_LINK;
    check("after the end nothing more is taken, and the first reason stands", ok && C.records[PPC_RJ_END] == 1 && !C.broken_rule);

    begin(&c);
    packet(0, 60);
    CARD.failed = PPC_REC_END_NOSPACE;
    ok = tick(1000) == PPC_REC_END_NOSPACE && ppc_rec_ending(R) == PPC_REC_END_NOSPACE;
    packet(1100, 60);
    ok &= status().packets_unwritten == 1;
    NOW.t_ms = 1200;
    ppc_rec_end(R, &NOW, PPC_REC_END_NOSPACE);
    check("a card that failed ends it: what comes is not written, and the end says why (what did not become whole the writer "
          "leaves out)",
          ok && jrec(PPC_RJ_END, 0, &r) && r.u.end.why == PPC_REC_END_NOSPACE &&
              status().why == PPC_REC_END_NOSPACE && C.records[PPC_RJ_SEG_OPEN] == 1);

    begin(&c);
    packet(0, 60);
    C.refuse_all = 1;
    tick(11000);
    check("a writer that takes not even the journal has gone: IO", ppc_rec_ending(R) == PPC_REC_END_IO);
    NOW.t_ms = 12000;
    ppc_rec_end(R, &NOW, PPC_REC_END_USER);
    s = status();
    check("and the end says so, whatever it was asked for", s.why == PPC_REC_END_IO && C.records[PPC_RJ_END] == 0);
}

/* ---- buckets and minutes --------------------------------------------------------------------------------------------- */

static void held(uint32_t len)
{
    ppc_stats_held(&ST, len);
}

static void shed(uint32_t len)
{
    ppc_stats_frame(&ST, PPC_CLASS_UDP, len, PPC_FATE_SHED);
}

static void test_buckets(void)
{
    struct ppc_rec_cfg c = cfg_of(1u << 20, PPC_REC_ROLL);
    struct ppc_rj_rec r;
    struct ppc_rj_bucket b;
    uint32_t i;
    int ok;

    c.seg_bytes = 32 * 1024;
    c.limit_s = 60;
    begin(&c);
    for (i = 1000; i <= 9000; i += 1000) {
        packet(i - 500, i == 4000 ? 500 : 100);
        if (i == 7000) {
            packet(i - 400, 100);
            packet(i - 300, 100);
        }
        tick(i);
    }
    packet_of(9999, 100, PPC_SIG_RST | PPC_SIG_RETRANS, 0);
    tick(10000); /* as the helper does: before the first frame of the next second is counted */
    packet(10000, 100);
    ok = jrec(PPC_RJ_BUCKET, 0, &r) && C.records[PPC_RJ_BUCKET] == 1;
    b = r.u.bucket;
    check("a bucket is told once it is over, exact at its edge", ok && b.index == 0 && b.frames == 12 && b.written == 12 &&
                                                                     b.bytes == 11u * 200u + 600u);
    check("its protocols, its findings, its busiest second in bytes and in frames, no flag",
          ok && b.cls_bytes[PPC_CLASS_TCP] == b.bytes && b.findings[0] == 1 && b.findings[1] == 1 && b.peak_bytes == 600 &&
              b.peak_frames == 3 && b.flags == 0);
    ppc_rec_note(R, PPC_RJN_HOLD_ON, 10500, 0);
    held(1000);
    held(1000);
    tick(11000);
    tick(20000);
    tick(21000);
    ppc_rec_note(R, PPC_RJN_HOLD_OFF, 21500, 0);
    tick(30000);
    ok = jrec(PPC_RJ_BUCKET, 1, &r) && r.u.bucket.held == 2 && r.u.bucket.flags == PPC_RJB_HOLD && r.u.bucket.frames == 3;
    ok &= jrec(PPC_RJ_BUCKET, 2, &r) && r.u.bucket.frames == 0 && r.u.bucket.flags == PPC_RJB_HOLD;
    check("HOLD: counted as held, and flagged for as long as it lasts", ok);
    ppc_rec_note(R, PPC_RJN_SHED_ON, 31000, 0);
    shed(400);
    ppc_rec_note(R, PPC_RJN_SHED_OFF, 31010, 0);
    NOW.losses_known = 0;
    ST.kdrop = 5;
    ST.ifdrop = 2;
    tick(32000);
    NOW.losses_known = 1;
    C.refuse = 1;
    packet(33000, 60);
    C.refuse = 0;
    packet(33001, 60);
    tick(40000);
    tick(49000);
    ok = jrec(PPC_RJ_BUCKET, 3, &r) && r.u.bucket.shed == 1 && r.u.bucket.unwritten == 1 && r.u.bucket.written == 1 &&
         r.u.bucket.kdrop == 5 && r.u.bucket.ifdrop == 2 && r.u.bucket.cls_bytes[PPC_CLASS_UDP] == 400 &&
         r.u.bucket.flags == (PPC_RJB_SHED | PPC_RJB_UNWRITTEN | PPC_RJB_LOSS_UNKNOWN);
    ok &= note_of(PPC_RJN_LOSS_UNKNOWN, 0, NULL) == 0 && note_of(PPC_RJN_LOSS_UNKNOWN, 1, NULL) == -1;
    check("shedding, drops, a reading that failed, a packet not written: each in its bucket, with its flag", ok);
    tick(50000);
    check("its time is up at its limit", jrec(PPC_RJ_BUCKET, 4, &r) && r.u.bucket.flags == 0 && tick(59999) == 0 &&
                                             tick(60000) == PPC_REC_END_LIMIT);
    packet(60020, 60);
    finish(60050, PPC_REC_END_LIMIT);
    check("what still comes is the last bucket's: none begins at the limit", C.records[PPC_RJ_BUCKET] == 6 &&
                                                                                  jrec(PPC_RJ_BUCKET, 5, &r) &&
                                                                                  r.u.bucket.index == 5 && r.u.bucket.frames == 1 &&
                                                                                  r.u.bucket.flags == 0 && whole_ok());
    c.limit_s = 3600;
    begin(&c);
    packet(0, 60);
    finish(4000, PPC_REC_END_USER);
    check("a last bucket cut short says so", jrec(PPC_RJ_BUCKET, 0, &r) && r.u.bucket.flags == PPC_RJB_SHORT && whole_ok());
    begin(&c);
    packet(0, 60);
    tick(10000);
    finish(10000, PPC_REC_END_USER);
    check("and one that has not begun is not told", C.records[PPC_RJ_BUCKET] == 1 && whole_ok());
    /* a replay that jumps */
    begin(&c);
    packet(0, 60);
    tick(1200000);
    packet(1200000, 60);
    i = C.records[PPC_RJ_BUCKET];
    tick(3599000);
    finish(3599500, PPC_REC_END_SOURCE);
    check("twenty quiet minutes are 120 empty buckets", i == 120 && whole_ok() && C.records[PPC_RJ_BUCKET] == 360);
    c.limit_s = 86400;
    begin(&c);
    packet(0, 60);
    tick(40000000);
    packet(40000000, 60);
    finish(40000500, PPC_REC_END_SOURCE);
    check("a replay's jump of hours leaves nothing said of the time between",
          C.records[PPC_RJ_BUCKET] == 2 && jrec(PPC_RJ_BUCKET, 1, &r) && r.u.bucket.index == 4000 && whole_ok());
}

static struct fb F;

static void flow_packet(uint32_t t_ms, unsigned port, uint32_t payload)
{
    struct ppc_record r;
    struct ppc_frame fr;
    uint32_t pay;
    uint32_t ip;
    uint32_t u;
    static const uint8_t body[1400];

    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    ip = fb_ip4(&F, 17, IP_A, IP_B, 0, 64);
    u = fb_udp(&F, 30000 + port, 6000);
    fb_put(&F, body, payload);
    fb_udp4_end(&F, ip, u);
    memset(&fr, 0, sizeof(fr));
    fr.data = F.b;
    fr.cap_len = fr.wire_len = F.n;
    fr.pkttype = PPC_PKT_UNKNOWN;
    pay = ppc_decode(&fr, &r);
    r.rel_ns = (uint64_t)t_ms * 1000000u;
    r.seq = ++SEQ;
    r.cap_len = (uint16_t)F.n;
    ppc_flow_frame(FL, &r, F.b, F.n, pay, SEQ);
    ppc_stats_frame(&ST, r.cls, r.wire_len, PPC_FATE_STORED);
    ppc_rec_packet(R, &r, F.b, F.n, wall(t_ms), t_ms);
}

static void test_flows(void)
{
    struct ppc_rec_cfg c = cfg_of(4u << 20, PPC_REC_ROLL);
    struct ppc_rj_rec r;
    uint32_t i;
    uint32_t s;
    int ok = 1;

    c.seg_bytes = 256 * 1024;
    begin(&c);
    FL = ppc_flow_new();
    NOW.flow = FL;
    for (s = 0; s < 130; s++) {
        for (i = 0; i < 12; i++) {
            if (s < 60 || i < 3) {
                flow_packet(s * 1000 + i, i, 100 + i * 10);
            }
        }
        tick((s + 1) * 1000);
    }
    finish(130500, PPC_REC_END_USER);
    ok &= jrec(PPC_RJ_FLOWS_T, 0, &r) && r.u.flows.index == 0 && r.u.flows.active == 12 && r.u.flows.n == 8 &&
          r.u.flows.f[0].a_port == 30011 && r.u.flows.f[7].a_port == 30004 && r.u.flows.f[0].packets == 60 &&
          r.u.flows.f[0].bytes_ab == 60u * 252u;
    ok &= jrec(PPC_RJ_FLOWS_T, 1, &r) && r.u.flows.index == 1 && r.u.flows.active == 3 && r.u.flows.n == 3 &&
          r.u.flows.f[0].a_port == 30002 && r.u.flows.f[0].packets == 60;
    ok &= jrec(PPC_RJ_FLOWS_T, 2, &r) && r.u.flows.index == 2 && r.u.flows.f[0].packets == 10 && C.records[PPC_RJ_FLOWS_T] == 3;
    check("every minute its eight busiest flows and how many there were, the last minute as far as it came", ok);
    ok = jrec(PPC_RJ_BUCKET, 0, &r) && r.u.bucket.flows_new == 12 && r.u.bucket.flows_active == 12;
    ok &= jrec(PPC_RJ_BUCKET, 5, &r) && r.u.bucket.flows_new == 0 && r.u.bucket.flows_active == 12;
    ok &= jrec(PPC_RJ_BUCKET, 6, &r) && r.u.bucket.flows_new == 0 && r.u.bucket.flows_active == 3;
    check("every bucket: the flows with a packet in it, and the new ones", ok && sums_ok());
    ppc_flow_free(FL);
    FL = NULL;
}

/* ---- events ------------------------------------------------------------------------------------------------------------ */

static struct ppc_net NT;

static struct ppc_net_event *net_event(unsigned i, unsigned kind, unsigned sev, uint8_t host, uint8_t mac, uint32_t count,
                                       uint32_t first_ms, uint32_t last_ms)
{
    struct ppc_net_event *e = &NT.events[i];

    memset(e, 0, sizeof(*e));
    e->used = 1;
    e->kind = (uint8_t)kind;
    e->sev = (uint8_t)sev;
    e->ip[0] = 192;
    e->ip[2] = 2;
    e->ip[3] = host;
    e->mac[0] = 2;
    e->mac[5] = mac;
    e->count = count;
    e->seq = 100 + count;
    e->first_ns = (uint64_t)first_ms * 1000000u;
    e->last_ns = (uint64_t)last_ms * 1000000u;
    return e;
}

static void test_events(void)
{
    struct ppc_rec_cfg c = cfg_of(1u << 20, PPC_REC_ROLL);
    struct ppc_net_event *e;
    struct ppc_rj_rec r;
    uint32_t i;
    uint32_t n;
    int ok;

    c.seg_bytes = 32 * 1024;
    memset(&NT, 0, sizeof(NT));
    begin(&c);
    NOW.net = &NT;
    NOW.lead_ms = 1500;
    e = net_event(0, PPC_NK_ARP_DUPLICATE, PPC_NS_WARN, 7, 1, 1, 1000, 1000);
    e->mac2[0] = 2;
    e->mac2[5] = 9;
    tick(3000);
    ok = jrec(PPC_RJ_EVENT, 0, &r) && r.u.event.id == 1 && r.u.event.t_ms == 2500 && r.u.event.first_ms == 2500 &&
         r.u.event.count == 1 && r.u.event.seq == 101 && r.u.event.src == PPC_RJ_SRC_NET &&
         r.u.event.kind == PPC_NK_ARP_DUPLICATE && r.u.event.sev == PPC_NS_WARN &&
         strcmp(r.u.event.a, "192.0.2.7") == 0 && r.u.event.b[0] == 0 && strcmp(r.u.event.mac, "02:00:00:00:00:01") == 0 &&
         strcmp(r.u.event.mac2, "02:00:00:00:00:09") == 0;
    check("an event is journaled when it is new: its time on the session's clock, its packet, its addresses", ok);
    tick(4000);
    check("and not again while it is not seen again", C.records[PPC_RJ_EVENT] == 1);
    e->count = 2;
    e->last_ns = 8000000000ull;
    e->mac[5] = 9; /* the same address, claimed back */
    tick(10000);
    ok = C.records[PPC_RJ_EVENT] == 1;
    e->count = 40;
    tick(62999);
    ok &= C.records[PPC_RJ_EVENT] == 1;
    tick(63000);
    ok &= C.records[PPC_RJ_EVENT] == 2 && jrec(PPC_RJ_EVENT, 1, &r) && r.u.event.id == 1 && r.u.event.count == 40 &&
          r.u.event.first_ms == 2500 && r.u.event.t_ms == 9500;
    check("seen again: once a minute, with the same number and the count so far", ok);
    tick(200000);
    ok = C.records[PPC_RJ_EVENT] == 2;
    /* its table let it go, and met it again: it goes on */
    net_event(0, PPC_NK_ARP_DUPLICATE, PPC_NS_WARN, 7, 1, 2, 201000, 202000);
    tick(204000);
    ok &= C.records[PPC_RJ_EVENT] == 3 && jrec(PPC_RJ_EVENT, 2, &r) && r.u.event.id == 1 && r.u.event.count == 42 &&
          r.u.event.first_ms == 2500;
    check("an event its table lost and met again is the same event, its count going on", ok);
    /* the same kind and address from two stations: two events when the kind is one a station */
    net_event(1, PPC_NK_DHCP_NAK, PPC_NS_WARN, 1, 5, 1, 205000, 205000);
    net_event(2, PPC_NK_DHCP_NAK, PPC_NS_WARN, 1, 6, 1, 205000, 205000);
    tick(207000);
    ok = C.records[PPC_RJ_EVENT] == 5 && jrec(PPC_RJ_EVENT, 3, &r) && r.u.event.id == 2 && jrec(PPC_RJ_EVENT, 4, &r) &&
         r.u.event.id == 3;
    check("what is one event for each station is told apart by its station", ok);
    NT.events[1].count = 3;
    NT.events[1].last_ns = 206000000000ull;
    finish(208000, PPC_REC_END_USER);
    ok = C.records[PPC_RJ_EVENT] == 6 && jrec(PPC_RJ_EVENT, 5, &r) && r.u.event.id == 2 && r.u.event.count == 3;
    check("at the end, what was not said yet", ok && !C.broken_rule);

    /* a storm */
    memset(&NT, 0, sizeof(NT));
    begin(&c);
    NOW.net = &NT;
    n = 0;
    ok = 1;
    for (i = 1; i <= 600; i++) { /* ten minutes of 32 new events a second */
        unsigned k;

        for (k = 0; k < PPC_NET_EVENTS; k++) {
            struct ppc_net_event *x = net_event(k, PPC_NK_DHCP_NO_OFFER, PPC_NS_NOTE, 0, 0, 1, i * 1000, i * 1000);

            memcpy(&x->mac[1], &n, 4);
            n++;
        }
        tick(i * 1000);
        ok &= C.records[PPC_RJ_EVENT] <= (i / 60u + 1u) * PPC_REC_EVENTS_MIN;
    }
    check("a storm of new events: at most 32 a minute, whatever comes", ok && C.records[PPC_RJ_EVENT] >= 10 * PPC_REC_EVENTS_MIN);
    for (i = 0; i < 1000; i++) {
        ppc_rec_note(R, i & 1 ? PPC_RJN_SHED_OFF : PPC_RJN_SHED_ON, 600500, 0);
    }
    check("and at most 32 notes", C.records[PPC_RJ_NOTE] <= PPC_REC_NOTES_MIN);
    finish(601000, PPC_REC_END_USER);
    NOW.net = NULL;
}

static struct ppc_port *PT;
static uint32_t PSEQ;

static void port_lldp(unsigned src, const char *name, uint16_t caps, const char *port, uint32_t t_ms)
{
    struct pf_lldp x;
    struct ppc_record r;
    struct ppc_frame fr;
    uint32_t pay;

    memset(&x, 0, sizeof(x));
    x.src = src;
    x.chassis = src;
    x.port = port;
    x.ttl = 120;
    x.name = name;
    x.caps = caps;
    x.caps_on = caps;
    pf_lldp_frame(&F, &x);
    memset(&fr, 0, sizeof(fr));
    fr.data = F.b;
    fr.cap_len = fr.wire_len = F.n;
    fr.pkttype = PPC_PKT_UNKNOWN;
    pay = ppc_decode(&fr, &r);
    r.rel_ns = (uint64_t)t_ms * 1000000u;
    ppc_port_frame(PT, &r, F.b, F.n, pay, ++PSEQ);
}

static void test_rule44(void)
{
    struct ppc_rec_cfg c = cfg_of(1u << 20, PPC_REC_ROLL);
    struct ppc_rj_rec r;
    uint32_t i;
    int named = 0;
    int withheld = 0;
    int full;

    c.seg_bytes = 32 * 1024;
    for (full = 0; full < 2; full++) {
        begin(&c);
        PT = ppc_port_new();
        PSEQ = 0;
        NOW.port = PT;
        NOW.keep_full = full;
        port_lldp(10, "sw-access-12.example.net", PPC_CAP_BRIDGE | PPC_CAP_ROUTER, "Gi1/0/14", 1000);
        port_lldp(60, "desk-laptop-77.example.net", PPC_CAP_STATION, "eth-desk-76", 2000);
        port_lldp(10, "sw-access-12.example.net", PPC_CAP_BRIDGE | PPC_CAP_ROUTER, "Gi1/0/15", 3000);
        port_lldp(60, "desk-laptop-77.example.net", PPC_CAP_STATION, "eth-desk-77", 4000);
        tick(5000);
        finish(6000, PPC_REC_END_USER);
        named = withheld = 0;
        for (i = 0; jrec(PPC_RJ_EVENT, i, &r); i++) {
            named += r.u.event.kind == PPC_PK_NBR_CHANGED && strcmp(r.u.event.a, "Gi1/0/15") == 0 &&
                     strcmp(r.u.event.b, "Gi1/0/14") == 0 && r.u.event.src == PPC_RJ_SRC_PORT;
            withheld += r.u.event.kind == PPC_PK_NBR_CHANGED && strcmp(r.u.event.a, "withheld") == 0 &&
                        strcmp(r.u.event.b, "withheld") == 0;
        }
        if (!full) {
            check("PORT's events: a switch's port ids as it advertises them, a station's withheld (rule 44)",
                  named == 1 && withheld == 1);
            check("and nothing of the station's is anywhere in the journal",
                  !memmem(C.j, C.jn, "desk", 4) && !memmem(C.j, C.jn, "laptop", 6) && !memmem(C.j, C.jn, "example", 7));
        }
        ppc_port_free(PT);
        PT = NULL;
        NOW.port = NULL;
    }
    check("(the switch that would let them, FULL, is the caller's: a recording is HEADERS)", named == 1 && withheld == 0);
    NOW.keep_full = 0;
}

/* ---- a stretch read back ------------------------------------------------------------------------------------------------- */

#define GOT_MAX 4096u

static struct {
    uint64_t ts[GOT_MAX];
    uint32_t cap[GOT_MAX];
    uint32_t n;
    uint32_t gone;   /* this file is not there */
    uint32_t hurt;   /* and this one is cut short */
} G;

static int feed_file(void *ctx, uint32_t n)
{
    int fd;

    (void)ctx;
    if (n == G.gone) {
        return -1;
    }
    fd = memfd_create("segment", MFD_CLOEXEC);
    if (fd < 0 || write(fd, C.f[n].b, C.f[n].n - (n == G.hurt ? 50u : 0u)) < 0 || lseek(fd, 0, SEEK_SET) != 0) {
        return -1;
    }
    return fd;
}

static void feed_frame(void *ctx, const struct ppc_frame *f)
{
    (void)ctx;
    if (G.n < GOT_MAX) {
        G.ts[G.n] = f->ts_ns;
        G.cap[G.n++] = f->cap_len;
    }
}

/* The stretch of `d` through the source: what its last dispatch said. */
static int feed_all(struct ppc_seg_feed *d)
{
    struct ppc_source s;
    int n = 0;
    int turns = 0;

    memset(&s, 0, sizeof(s));
    d->open = feed_file;
    d->packets = d->files = d->missing = d->last_ms = d->found = 0;
    d->cut = 0;
    G.n = 0;
    if (ppc_source_open_segs(&s, d) != PPC_OPEN_OK || s.linktype != 1 || s.live) {
        return 1;
    }
    while (n >= 0 && turns++ < 100000) {
        n = s.ops->dispatch(&s, 7, feed_frame, NULL);
    }
    ppc_source_close(&s);
    return n;
}

static void test_stretch(void)
{
    struct ppc_rec_cfg c = cfg_of(4u << 20, PPC_REC_ROLL);
    struct ppc_feed_seg segs[4];
    struct ppc_seg_feed d;
    uint32_t i;
    int ok;

    c.seg_packets = 100;
    c.seg_bytes = 64 * 1024;
    begin(&c);
    for (i = 0; i < 350; i++) { /* files from 1,000, 2,000, 3,000 and 4,000 ms */
        if (i == 200) {
            ppc_rec_note(R, PPC_RJN_CLOCK_STEP, 3000, 60000);
            STEP_NS = 60000ll * 1000000;
        }
        if (i == 150) {
            SEQ++; /* a number that is not there */
        }
        packet(1000 + i * 10, 60 + i % 3);
    }
    finish(5000, PPC_REC_END_USER);
    memset(segs, 0, sizeof(segs));
    for (i = 0; i < 4; i++) {
        segs[i].n = i + 1u;
        segs[i].t0_ms = 1000u + i * 1000u;
        segs[i].shift_ns = i < 2 ? 60000ll * 1000000 : 0;
    }
    memset(&d, 0, sizeof(d));
    memset(&G, 0, sizeof(G));
    d.segs = segs;
    d.nsegs = 4;
    d.to_ms = UINT32_MAX;
    d.max_packets = PPC_STORE_SUMMARIES;
    d.max_ring = PPC_STORE_RING_BYTES;
    ok = feed_all(&d) == PPC_SRC_EOF && G.n == 350 && d.packets == 350 && d.files == 4 && !d.cut && d.missing == 0;
    for (i = 0; i < G.n; i++) {
        ok &= G.cap[i] == 60 + i % 3 && G.ts[i] == wall(1000 + i * 10);
    }
    check("a stretch of all of it: every packet in its order, told by the clock as it was at the end", ok);
    d.from_ms = 1500;
    d.to_ms = 3010;
    d.seq = 160;
    ok = feed_all(&d) == PPC_SRC_EOF && G.n == 151 && G.ts[0] == wall(1500) && G.ts[150] == wall(3000) && d.files == 3 &&
         d.last_ms == 3000;
    check("from one moment to another: the first is in it, the last is not", ok);
    check("a packet is found by its number in the session, whatever is missing before it", d.found == 160u - 1u - 50u);
    d.seq = 151;
    check("a number that is not there is not found", feed_all(&d) == PPC_SRC_EOF && d.found == 0);
    G.gone = 2;
    ok = feed_all(&d) == PPC_SRC_EOF && d.missing == 1 && G.n == 51 && d.files == 2;
    G.gone = 0;
    check("a file that is gone is passed over, and counted", ok);
    d.from_ms = 0;
    d.to_ms = UINT32_MAX;
    d.max_packets = 120;
    ok = feed_all(&d) == PPC_SRC_EOF && G.n == 120 && d.cut && d.last_ms == 2190 && G.ts[0] == wall(1000);
    check("more than the buffer holds: it ends at the packets it has place for, the first one in it", ok);
    d.max_packets = PPC_STORE_SUMMARIES;
    d.max_ring = 10u * (8u + 64u) + 71u;
    ok = feed_all(&d) == PPC_SRC_EOF && G.n == 10 && d.cut;
    check("or at the bytes, counted as the buffer's ring does", ok);
    {
        struct ppc_store st;
        uint8_t b[64] = { 0 };

        ok = ppc_store_init(&st, 1024, 8192) == 0;
        d.max_packets = 1024;
        d.max_ring = 8192;
        ok &= feed_all(&d) == PPC_SRC_EOF && d.cut;
        for (i = 0; i < G.n; i++) {
            struct ppc_record r;

            memset(&r, 0, sizeof(r));
            ppc_store_add(&st, &r, b, G.cap[i]);
        }
        ok &= ppc_store_has_bytes(&st, ppc_store_get(&st, 1));
        {
            struct ppc_record r;

            memset(&r, 0, sizeof(r));
            ppc_store_add(&st, &r, b, 62);
        }
        ok &= !ppc_store_has_bytes(&st, ppc_store_get(&st, 1));
        ppc_store_free(&st);
        check("exactly as many as a buffer keeps whole: one more and the first one's bytes are gone", ok);
    }
    d.max_packets = PPC_STORE_SUMMARIES;
    d.max_ring = PPC_STORE_RING_BYTES;
    G.hurt = 3;
    ok = feed_all(&d) == PPC_SRC_ERR && G.n >= 200 && G.n <= 300;
    G.hurt = 0;
    check("a damaged file ends it with an error", ok);
    d.nsegs = 0;
    check("no file at all: nothing, and its end", feed_all(&d) == PPC_SRC_EOF && G.n == 0 && !d.cut);
}

/* ---- random recordings --------------------------------------------------------------------------------------------------- */

static uint32_t rnd_s;

static uint32_t rnd(uint32_t n)
{
    rnd_s ^= rnd_s << 13;
    rnd_s ^= rnd_s >> 17;
    rnd_s ^= rnd_s << 5;
    return rnd_s % n;
}

static int one_random(uint32_t seed, uint64_t *steps, uint32_t *gone, uint32_t *unwritten, int *ended)
{
    struct ppc_rec_cfg c = cfg_of(0, 0);
    uint32_t t = 0;
    uint32_t sec = 0;
    uint32_t mark = 0;
    uint32_t i;
    uint32_t lag;
    uint32_t n;
    int hold = 0;
    int shedding = 0;
    int ok = 1;
    unsigned why = 0;

    rnd_s = seed * 2654435761u | 1u;
    c.roll = (uint8_t)(rnd(4) ? PPC_REC_ROLL : PPC_REC_STOP);
    c.seg_bytes = 8192 + rnd(60000);
    c.budget = PPC_REC_JOURNAL_MAX + c.seg_bytes * (2u + rnd(12)) + rnd(5000);
    c.seg_packets = 1 + rnd(400);
    c.seg_ms = 100 + rnd(100000);
    c.limit_s = 60 + rnd(3000);
    ppc_hist_free(H);
    H = ppc_hist_new();
    if (begin(&c) != 0) {
        return 0;
    }
    lag = rnd(5);
    n = 200 + rnd(3000);
    for (i = 0; i < n && ok && !why; i++) {
        uint32_t k = rnd(1000);

        t += rnd(8) ? rnd(40) : rnd(4000);
        if (t / 1000u != sec) { /* the helper's tick at a second's edge */
            uint32_t at = t / 1000u * 1000u;

            if (rnd(10) < 10u - lag) {
                names();
            }
            NOW.t_ms = at;
            NOW.losses_known = rnd(20) != 0;
            CARD.free_bytes = rnd(40) ? 1ull << 30 : c.reserve - 1u;
            why = ppc_rec_tick(R, &NOW);
            sec = t / 1000u;
        }
        if (k < 20) {
            C.refuse = rnd(3) == 0;
        } else if (k < 30) {
            C.no_room = rnd(3) == 0;
        } else if (k < 45) {
            ppc_rec_mark(R, ++mark, t);
        } else if (k < 55) {
            hold = !hold;
            ppc_rec_note(R, hold ? PPC_RJN_HOLD_ON : PPC_RJN_HOLD_OFF, t, 0);
        } else if (k < 65) {
            shedding = !shedding;
            ppc_rec_note(R, shedding ? PPC_RJN_SHED_ON : PPC_RJN_SHED_OFF, t, 0);
        } else if (k < 68) {
            int64_t ms = (int64_t)rnd(100000) - 50000;

            ppc_rec_note(R, PPC_RJN_CLOCK_STEP, t, ms);
            STEP_NS += ms * 1000000;
        } else if (k < 72) {
            ST.kdrop += rnd(100);
        } else if (hold) {
            held(60 + rnd(1500));
        } else if (shedding) {
            shed(60 + rnd(1500));
        } else {
            uint32_t burst = rnd(12);

            do {
                packet_of(t, rnd(30) ? 54 + rnd(80) : rnd(1400), rnd(20) ? 0 : (uint16_t)(1u << rnd(6)),
                          rnd(2) ? PPC_F_DIRKNOWN : 0);
            } while (burst--);
        }
        why = why ? why : ppc_rec_ending(R);
        ok &= sums_ok();
        (*steps)++;
    }
    C.refuse = C.refuse && rnd(2);
    NOW.t_ms = t + rnd(3000);
    ppc_rec_end(R, &NOW, why ? (enum ppc_rec_end)why : PPC_REC_END_USER);
    ok &= sums_ok() && whole_ok();
    if (ok && !history_ok()) {
        printf("     the history:\n");
        ok = 0;
    }
    *gone += status().segs_gone;
    *unwritten += (uint32_t)status().packets_unwritten;
    ended[why] += 1;
    if (!ok) {
        printf("     seed %u: step %u of %u, t %u%s%s\n", seed, i, n, t, C.rule ? ", the card: " : "", C.rule ? C.rule : "");
    }
    return ok;
}

static void test_random(void)
{
    uint64_t steps = 0;
    uint32_t gone = 0;
    uint32_t unwritten = 0;
    uint32_t s;
    int ended[PPC_REC_ENDS];
    int bad = 0;

    memset(ended, 0, sizeof(ended));
    for (s = 1; s <= 400 && bad < 5; s++) {
        bad += !one_random(s, &steps, &gone, &unwritten, ended);
    }
    ppc_hist_free(H);
    H = NULL;
    printf("note %u random recordings, %llu steps, %u files removed, %u packets not written; ended: %d asked, %d limit, "
           "%d budget, %d no room\n",
           (unsigned)(s - 1u), (unsigned long long)steps, gone, unwritten, ended[0], ended[PPC_REC_END_LIMIT],
           ended[PPC_REC_END_BUDGET], ended[PPC_REC_END_NOSPACE]);
    check("random recordings: the sums after every step, each file whole, each number there or said, the journal's figures the "
          "capture's, the history as it ran the one that is read",
          bad == 0);
    check("(and they met every case: files removed, packets refused, budgets full, cards full, limits reached)",
          gone > 1000 && unwritten > 1000 && ended[0] && ended[PPC_REC_END_LIMIT] && ended[PPC_REC_END_BUDGET] &&
              ended[PPC_REC_END_NOSPACE]);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_segments();
    test_begin_refused();
    test_gaps();
    test_marks();
    test_stop();
    test_roll();
    test_protect();
    test_reserve();
    test_end();
    test_buckets();
    test_flows();
    test_events();
    test_rule44();
    test_stretch();
    test_random();
    ppc_rec_free(R);
    ppc_rec_free(NULL);
    card_reset(0);
    free(C.j);
    printf("ppc_rec_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
