/*
 * pocketpcap recorder. See ppc_rec.h and docs/apps/packetshark/RECORDER.md
 * §1 to §3.
 *
 * Shape: one allocation (struct ppc_rec): a table of the segments kept, the
 * events known by now, the bucket being filled and one block's buffer.
 *
 * A packet (ppc_rec_packet): its block is formatted first, so its size is
 * known. An open segment it does not fit is closed. With none open, room is
 * made (WHEN FULL) and the sink is asked whether it takes the packet and the
 * segment's head; only then is the segment opened, journaled, and both
 * written as one piece. A packet with no room is counted, and said on the
 * next one that is written.
 *
 * A second (ppc_rec_tick): what the counters grew by since the last call
 * goes to the bucket and the second that call was in; then time moves on,
 * and every bucket and minute it has left is journaled.
 *
 * A segment is OPEN, then CLOSING (its last blocks are with the writer),
 * then KEPT once the writer says it has its name. Only a KEPT one can be
 * removed. Its SEG_CLOSE goes to the writer right behind its last blocks:
 * the writer takes one thing after the other, and writes the record of a
 * file only once that has its name. So the journal never says a file is
 * there that is not whole, and a helper that is gone the moment after
 * leaves no whole file the journal does not name.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_rec.h"

#include "ppc_format.h"
#include "ppc_pcapng.h"
#include "ppc_signals.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEAD_MAX 4096u            /* a segment's Section Header and Interface Description */
#define STATS_ROOM 128u           /* its Interface Statistics, at most */
#define SNAPLEN 65535u
#define SEG_LEAST 4096u           /* a segment is not opened for less */
#define SEG_TABLE PPC_HIST_SEGS
#define KNOWN PPC_HIST_IDS        /* events told apart */
#define MARKS_WAIT 32u            /* marks no packet has come at or after yet */
#define LINE 128
#define HEAD_LINES 10u
#define PKT_LINES (1u + MARKS_WAIT + PPC_SIGNAL_COUNT)
#define SAY_AGAIN_MS 60000u       /* an event seen again is journaled at most this often */
#define RESERVE_WAIT_MS 2000u     /* from removing a file to what the card says of it */
#define SKIP_BUCKETS 512u         /* a replay's jump further than this leaves no empty buckets */
/* Of the journal's share: what is left to the segments' records and the
 * end's, and to the buckets. Events, flows and notes stop first. The writer
 * calls the last 512 KiB the card being full. */
#define JOURNAL_LAST (640u * 1024u)
#define JOURNAL_BUCKETS (2u * 1024u * 1024u)

#define NS_PER_MS 1000000ull

enum seg_state { SEG_CLOSING = 1, SEG_KEPT };

struct seg {
    struct ppc_rj_seg s;
    uint8_t state;                /* enum seg_state */
};

/* The segment being written; s.n 0: none. */
struct open_seg {
    struct ppc_rj_seg s;
    uint64_t limit;               /* bytes it may take */
    uint64_t wall0_ns;            /* its first and last packet, on the wall */
    uint64_t wall1_ns;
    uint64_t seen0;               /* the capture's counters when it was opened */
    uint64_t kdrop0;
    uint64_t ifdrop0;
    uint8_t want;                 /* a mark's minute touches it */
};

/* An event told before. What makes two the same thing is what makes them
 * one event in NETWORK's and PORT's own tables. */
struct known {
    char key[2u * PPC_ADDR_TEXT + PPC_MAC_TEXT + 32u];
    uint32_t id;                  /* 0: free */
    uint32_t count;               /* as its table says it now */
    uint32_t base;                /* counted before its table let it go and met it again */
    uint32_t said_count;
    uint32_t said_ms;             /* when it was last journaled */
    uint32_t first_ms;
    uint64_t first_tab;           /* its table's first time: another one means it was met again */
};

/* The counters a bucket is made of, as they stood. */
struct counts {
    uint64_t seen, bytes, shed, held, kdrop, ifdrop, flows;
    uint64_t cls[PPC_CLASS_COUNT];
    uint32_t sig[PPC_SIGNAL_COUNT];
};

struct ppc_rec {
    struct ppc_rec_cfg cfg;
    struct ppc_rec_sink sink;
    struct ppc_hist *hist;
    const struct ppc_stats *st;
    struct ppc_rj_session ses;
    char name[PPC_REC_NAME];
    char os[64];
    char appl[80];
    uint64_t share;               /* the budget without the journal's: the segments' */
    uint8_t begun;
    uint8_t ending;               /* ppc_rec_end() was called */
    uint8_t failed;               /* the card failed: nothing more is written but the end's records */
    uint8_t broken;               /* the sink refused what it keeps room for: nothing at all */
    uint8_t must;                 /* enum ppc_rec_end: it has to end for this */
    uint32_t now_ms;              /* the newest time told */
    /* segments */
    struct seg segs[SEG_TABLE];   /* closed and not removed, oldest first */
    uint32_t nsegs;
    uint32_t next_n;
    struct open_seg open;
    uint64_t kept_bytes;          /* of segs[] */
    uint64_t kept_packets;
    uint64_t prot_bytes;          /* of those, protected */
    uint32_t gone;
    uint64_t removed;             /* packets */
    uint64_t seg_bytes_ever;      /* of every segment closed */
    uint32_t reserve_until_ms;    /* a file was removed for the reserve: wait for what the card says */
    uint64_t freed_wait;          /* bytes removed for it that the card has not shown yet */
    uint32_t drops;               /* files the writer was told to remove, ever */
    uint32_t reserve_drop;        /* ... when the last one for the reserve was among them */
    uint32_t card_dropped;        /* how many of them it has come to */
    uint64_t free_bytes;
    uint64_t pending_bytes;       /* given to the writer, not on the card yet */
    uint64_t given;               /* bytes given to the sink, ever */
    uint64_t given_tick;          /* ... at the last tick */
    uint64_t rate;                /* bytes given in the last second */
    /* packets */
    uint64_t written;
    uint64_t unwritten;
    uint32_t gap;                 /* not written since the last one that was */
    uint64_t unsaid;              /* not written and not in a note yet */
    uint32_t unsaid_ms;           /* the first of those */
    uint32_t gap_note_ms;         /* when the last note of them was made */
    uint8_t gap_noted;
    uint8_t led;                  /* the first packet came */
    uint32_t pkt_ms;              /* the last one's time */
    /* marks */
    uint32_t mark_id[MARKS_WAIT]; /* waiting for the packet they are said on */
    uint32_t mark_ms[MARKS_WAIT];
    uint32_t nmarks;
    uint32_t prot_until_ms;       /* packets up to here are a mark's */
    uint8_t any_mark;
    uint8_t full_said;            /* the latest mark was told that it keeps no more */
    /* the bucket and the second being filled */
    struct counts last;           /* the counters at the last call */
    uint64_t b_frames, b_bytes, b_cls[PPC_CLASS_COUNT];
    uint64_t b_written, b_unwritten, b_shed, b_held, b_kdrop, b_ifdrop, b_flows_new;
    uint64_t b_sig[PPC_SIGNAL_COUNT];
    uint64_t b_peak_bytes, b_peak_frames;
    uint64_t sec_bytes, sec_frames;
    uint32_t b_index;
    uint32_t sec;
    uint32_t minute;              /* the minute of flows being filled */
    uint8_t b_flags;
    uint8_t hold, shed, loss_unknown;
    /* events */
    struct known known[KNOWN];
    uint32_t next_id;
    uint32_t rate_minute;         /* the minute the two below count in */
    uint32_t events_said;
    uint32_t notes_said;
    /* the journal */
    uint64_t jbytes;
    uint8_t jbuf[PPC_RJ_REC_MAX];
    uint8_t buf[HEAD_MAX + PPC_PCAPNG_BLOCK_MAX]; /* a packet's block at HEAD_MAX; a head right before it */
};

static uint32_t sat32(uint64_t v)
{
    return v > 0xffffffffu ? 0xffffffffu : (uint32_t)v;
}

static uint16_t sat16(uint64_t v)
{
    return v > 0xffffu ? 0xffffu : (uint16_t)v;
}

struct ppc_rec *ppc_rec_new(void)
{
    return calloc(1, sizeof(struct ppc_rec));
}

void ppc_rec_free(struct ppc_rec *rc)
{
    free(rc);
}

/* ---- the journal ----------------------------------------------------------------------------- */

/* The sink refused what it keeps room for: the writer is gone, or stuck for
 * so long that its reserve is used up. */
static void broke(struct ppc_rec *rc)
{
    rc->broken = 1;
    if (!rc->must) {
        rc->must = PPC_REC_END_IO;
    }
}

/* One record to the journal, and to the history at the same moment. 0, or
 * -1 when it was not written. */
static int say(struct ppc_rec *rc, const struct ppc_rj_rec *r)
{
    uint64_t left = PPC_REC_JOURNAL_MAX - rc->jbytes;
    int n;

    if (rc->broken) {
        return -1;
    }
    n = ppc_rj_put(rc->jbuf, sizeof(rc->jbuf), r);
    if (n <= 0) {
        return -1;
    }
    switch (r->type) {
    case PPC_RJ_EVENT:
    case PPC_RJ_FLOWS_T:
    case PPC_RJ_NOTE:
        if (left < JOURNAL_BUCKETS + (unsigned)n) {
            return -1;
        }
        break;
    case PPC_RJ_BUCKET:
        if (left < JOURNAL_LAST + (unsigned)n) {
            return -1;
        }
        break;
    default:
        break;
    }
    if (rc->sink.journal(rc->sink.ctx, rc->jbuf, (uint32_t)n) != 0) {
        broke(rc);
        return -1;
    }
    rc->jbytes += (unsigned)n;
    if (rc->hist) {
        ppc_hist_feed(rc->hist, r);
    }
    return 0;
}

/* Events and notes are counted by the minute (ppc_rec.h). */
static void rate_roll(struct ppc_rec *rc)
{
    uint32_t m = rc->now_ms / 60000u;

    if (m != rc->rate_minute) {
        rc->rate_minute = m;
        rc->events_said = 0;
        rc->notes_said = 0;
    }
}

static void say_note(struct ppc_rec *rc, unsigned note, uint32_t t_ms, int64_t value)
{
    struct ppc_rj_rec r;

    rate_roll(rc);
    if (rc->notes_said >= PPC_REC_NOTES_MIN) {
        return;
    }
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_NOTE;
    r.u.note.t_ms = t_ms;
    r.u.note.note = (uint8_t)note;
    r.u.note.value = value;
    if (say(rc, &r) == 0) {
        rc->notes_said++;
    }
}

static int say_seg(struct ppc_rec *rc, unsigned type, const struct ppc_rj_seg *s)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = (uint8_t)type;
    r.u.seg = *s;
    return say(rc, &r);
}

/* ---- what a segment's head and its packets say ------------------------------------------------- */

/* A time in the recording as the screens write it: "04:13", "1:04:13". */
static const char *elapsed(uint32_t ms, char *b, size_t n)
{
    uint32_t s = ms / 1000u;

    if (s >= 3600u) {
        snprintf(b, n, "%u:%02u:%02u", (unsigned)(s / 3600u), (unsigned)(s / 60u % 60u), (unsigned)(s % 60u));
    } else {
        snprintf(b, n, "%02u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
    }
    return b;
}

/* The Section Header and the Interface Description of segment n: which
 * recording, and what SAVE's say of the source (EVIDENCE.md §1). Into b;
 * its length, or -1. */
static int head_make(const struct ppc_rec *rc, uint32_t n, uint8_t *b, size_t cap)
{
    static const char *const cf[PPC_CFILTER_COUNT] = { "EVERYTHING", "IP AND ARP", "DNS AND DHCP",
                                                       "NOT MY SSH (SSH to and from this device left out)" };
    const char *p = "PacketShark: ";
    const struct ppc_rj_session *s = &rc->ses;
    char l[HEAD_LINES][LINE];
    const char *lp[HEAD_LINES];
    char expr[160];
    struct ppc_pcapng_section sec;
    struct ppc_pcapng_iface ifc;
    unsigned k = 0;
    unsigned i;
    int a;
    int c;

    snprintf(l[k++], LINE, "%sfile %u of %s", p, (unsigned)n, rc->name);
    snprintf(l[k++], LINE, "%sHEADERS: headers and network plumbing only, no payload", p);
    if (s->live) {
        snprintf(l[k++], LINE, "%sinterface %s, %s", p, s->iface[0] ? s->iface : "-",
                 s->wireless ? "Wi-Fi in managed mode" : "Ethernet");
        snprintf(l[k++], LINE, "%slosses are counted at the capture socket only", p);
        snprintf(l[k++], LINE, "%slosses before the socket are not counted: %sNIC, driver, bus", p,
                 s->wireless ? "radio, " : s->mirror ? "mirror source, " : "");
    } else {
        snprintf(l[k++], LINE, "%sa replayed or generated source, not an interface; Ethernet", p);
        snprintf(l[k++], LINE, "%sa replay: no loss is counted", p);
    }
    snprintf(l[k++], LINE, "%sa packet's number is its place in the recording: a jump is packets not in it", p);
    snprintf(l[k++], LINE, "%scapture filter: %s", p, cf[s->cfilter < PPC_CFILTER_COUNT ? s->cfilter : 0]);
    for (i = 0; i < k; i++) {
        lp[i] = l[i];
    }
    memset(&sec, 0, sizeof(sec));
    sec.os = rc->os;
    sec.appl = rc->appl;
    sec.comments = lp;
    sec.ncomments = k;
    a = ppc_pcapng_section(b, cap, &sec);
    if (a < 0) {
        return -1;
    }
    memset(&ifc, 0, sizeof(ifc));
    ifc.linktype = 1;
    ifc.snaplen = SNAPLEN;
    ifc.name = s->live && s->iface[0] ? s->iface : NULL;
    ifc.description = "HEADERS";
    if (s->cfilter == PPC_CFILTER_IP || s->cfilter == PPC_CFILTER_NAMES) {
        ifc.filter = ppc_cfilter_expr((enum ppc_cfilter)s->cfilter, NULL, expr, sizeof(expr));
    }
    c = ppc_pcapng_iface(b + a, cap - (size_t)a, &ifc);
    return c < 0 ? -1 : a + c;
}

/* A packet's block at buf + HEAD_MAX, with what is said on it: the packets
 * before it that were not written, the marks it is the first packet at or
 * after, its findings. Its length, or -1. */
static int block_make(struct ppc_rec *rc, const struct ppc_record *r, const uint8_t *bytes, uint32_t len,
                      uint64_t wall_ns, uint32_t t_ms)
{
    char l[PKT_LINES][LINE];
    const char *lp[PKT_LINES];
    const char *p = "PacketShark: ";
    unsigned k = 0;
    unsigned i;

    if (rc->gap) {
        snprintf(l[k++], LINE, "%s%u %s not in this recording: the card was behind", p, (unsigned)rc->gap,
                 rc->gap == 1 ? "packet before this one is" : "packets before this one are");
    }
    for (i = 0; i < rc->nmarks; i++) {
        char t[24];

        if (rc->mark_ms[i] <= t_ms) {
            snprintf(l[k++], LINE, "%sMARK %u \xc2\xb7 %s into the capture", p, (unsigned)rc->mark_id[i],
                     elapsed(rc->mark_ms[i], t, sizeof(t)));
        }
    }
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        if (ppc_sig_findings(r->signal) & (1u << i)) {
            snprintf(l[k++], LINE, "%s%s", p, ppc_signal_name(i));
        }
    }
    for (i = 0; i < k; i++) {
        lp[i] = l[i];
    }
    return ppc_pcapng_packet_id(rc->buf + HEAD_MAX, PPC_PCAPNG_BLOCK_MAX, wall_ns, bytes, len, r->wire_len,
                                ppc_pcapng_dir_of(r->flags), r->seq, lp, k);
}

/* ---- segments ------------------------------------------------------------------------------------ */

/* What the segments take, the open one included. */
static uint64_t seg_total(const struct ppc_rec *rc)
{
    return rc->kept_bytes + rc->open.s.bytes;
}

/* A mark keeps this segment, while protected ones take at most half of the
 * segments' share. Past that the mark is told once that it keeps no more.
 * 1 when the segment is kept from now on and was not before. */
static int protect(struct ppc_rec *rc, struct ppc_rj_seg *s)
{
    if (s->flags & PPC_RJS_PROTECTED) {
        return 0;
    }
    if (rc->prot_bytes + s->bytes <= rc->share / 2u) {
        s->flags |= PPC_RJS_PROTECTED;
        rc->prot_bytes += s->bytes;
        return 1;
    }
    if (!rc->full_said) {
        rc->full_said = 1;
        say_note(rc, PPC_RJN_PROTECT_FULL, rc->now_ms, 0);
    }
    return 0;
}

/* Remove the oldest segment that can go: an unprotected one, or with
 * `marks` any. Its record first. 0, or -1 when there is none. */
static int drop_oldest(struct ppc_rec *rc, int marks)
{
    uint32_t i;

    for (i = 0; i < rc->nsegs; i++) {
        if (rc->segs[i].state == SEG_KEPT && (marks || !(rc->segs[i].s.flags & PPC_RJS_PROTECTED))) {
            break;
        }
    }
    if (i == rc->nsegs || say_seg(rc, PPC_RJ_SEG_GONE, &rc->segs[i].s) != 0) {
        return -1;
    }
    if (rc->sink.drop(rc->sink.ctx, rc->segs[i].s.n) != 0) {
        broke(rc);
        return -1;
    }
    rc->drops++;
    rc->kept_bytes -= rc->segs[i].s.bytes;
    rc->kept_packets -= rc->segs[i].s.packets;
    rc->removed += rc->segs[i].s.packets;
    if (rc->segs[i].s.flags & PPC_RJS_PROTECTED) {
        rc->prot_bytes -= rc->segs[i].s.bytes;
    }
    rc->gone++;
    rc->nsegs--;
    memmove(&rc->segs[i], &rc->segs[i + 1u], (rc->nsegs - i) * sizeof(rc->segs[0]));
    return 0;
}

/* Any segment the writer has not named yet. */
static int closing(const struct ppc_rec *rc)
{
    return rc->nsegs > 0 && rc->segs[rc->nsegs - 1u].state == SEG_CLOSING;
}

/* Room for another segment inside the budget, making it when the person
 * chose KEEP THE NEWEST. Returns the bytes it may take, 0 for none. */
static uint64_t room_make(struct ppc_rec *rc)
{
    uint64_t want = rc->cfg.seg_bytes;
    uint64_t left;

    while (rc->cfg.roll == PPC_REC_ROLL && (rc->kept_bytes + want > rc->share || rc->nsegs >= SEG_TABLE)) {
        if (drop_oldest(rc, 0) != 0) {
            break;
        }
    }
    if (rc->nsegs >= SEG_TABLE) {
        return 0;
    }
    left = rc->share > rc->kept_bytes ? rc->share - rc->kept_bytes : 0;
    return left >= want ? want : left >= SEG_LEAST ? left : 0;
}

/* The open segment's last block, and the segment with the writer. `before`:
 * a packet that will not be in it has been counted already. */
static void seg_close(struct ppc_rec *rc, int before)
{
    struct open_seg *o = &rc->open;
    struct ppc_pcapng_stats st;
    struct seg *g;
    int head = 0;
    int n;

    if (!o->s.n) {
        return;
    }
    memset(&st, 0, sizeof(st));
    if (ppc_clock_is_set(o->wall0_ns)) {
        st.start_ns = o->wall0_ns;
        st.end_ns = o->wall1_ns;
    }
    st.ifrecv = rc->st->seen - (before ? 1u : 0u) - o->seen0;
    st.have_ifrecv = 1;
    if (rc->ses.live && !rc->loss_unknown) {
        st.osdrop = rc->st->kdrop - o->kdrop0;
        st.ifdrop = rc->st->ifdrop - o->ifdrop0;
        st.have_osdrop = 1;
        st.have_ifdrop = 1;
    }
    st.usrdeliv = o->s.packets;
    st.have_usrdeliv = 1;
    if (o->s.packets == 0) {
        /* opened, and its first packet was refused after all: a whole file
         * of none */
        head = head_make(rc, o->s.n, rc->buf, HEAD_MAX);
        head = head < 0 ? 0 : head;
    }
    n = ppc_pcapng_stats(rc->buf + head, sizeof(rc->buf) - (size_t)head, o->wall1_ns, &st);
    n = n < 0 ? 0 : n;
    if (rc->broken || rc->sink.close(rc->sink.ctx, o->s.n, rc->buf, (uint32_t)(head + n)) != 0) {
        broke(rc);
    }
    o->s.bytes += (unsigned)(head + n);
    if (o->want) {
        (void)protect(rc, &o->s);
    }
    /* room_make() kept a place for it */
    g = &rc->segs[rc->nsegs < SEG_TABLE ? rc->nsegs++ : SEG_TABLE - 1u];
    g->s = o->s;
    g->state = SEG_CLOSING;
    say_seg(rc, PPC_RJ_SEG_CLOSE, &g->s);
    rc->kept_bytes += o->s.bytes;
    rc->kept_packets += o->s.packets;
    rc->seg_bytes_ever += o->s.bytes;
    memset(o, 0, sizeof(*o));
}

/* The writer has named segments up to n: they can be removed. */
static void confirm(struct ppc_rec *rc, uint32_t n)
{
    uint32_t i;

    for (i = rc->nsegs; i > 0 && rc->segs[i - 1u].state == SEG_CLOSING; i--) {
        if (rc->segs[i - 1u].s.n <= n) {
            rc->segs[i - 1u].state = SEG_KEPT;
        }
    }
}

/* ---- packets --------------------------------------------------------------------------------------- */

static void not_written(struct ppc_rec *rc, uint32_t t_ms)
{
    rc->unwritten++;
    rc->b_unwritten++;
    rc->gap++;
    if (rc->unsaid++ == 0) {
        rc->unsaid_ms = t_ms;
    }
}

/* Write len bytes at buf + at as one piece. 1 when taken. */
static int give(struct ppc_rec *rc, uint32_t at, uint32_t len)
{
    if (rc->broken || rc->sink.data(rc->sink.ctx, rc->buf + at, len) != 0) {
        return 0;
    }
    rc->given += len;
    return 1;
}

/* Open a segment with the packet at buf + HEAD_MAX, n bytes long. 1 when
 * both went. */
static int seg_begin(struct ppc_rec *rc, const struct ppc_record *r, uint32_t n, uint64_t wall_ns, uint32_t t_ms)
{
    struct open_seg *o = &rc->open;
    uint8_t head[HEAD_MAX];
    uint64_t limit = 0;
    int h;

    if (!o->s.n) {
        limit = room_make(rc);
        if (limit == 0) {
            if ((rc->cfg.roll == PPC_REC_STOP || !closing(rc)) && !rc->must) {
                rc->must = PPC_REC_END_BUDGET; /* nothing more will make room */
            }
            return 0;
        }
    }
    /* asked before the head is made: while the card is behind this is all
     * there is for each packet */
    if (rc->broken || (rc->sink.room && !rc->sink.room(rc->sink.ctx, HEAD_MAX + n))) {
        return 0;
    }
    h = head_make(rc, o->s.n ? o->s.n : rc->next_n + 1u, head, sizeof(head));
    if (h < 0) {
        return 0;
    }
    if ((unsigned)h + n + STATS_ROOM > (o->s.n ? o->limit : limit)) {
        if (rc->cfg.roll == PPC_REC_STOP && !rc->must && (o->s.n ? o->limit : limit) < rc->cfg.seg_bytes) {
            rc->must = PPC_REC_END_BUDGET;
        }
        return 0;
    }
    if (!o->s.n) {
        o->s.n = ++rc->next_n;
        o->s.t0_ms = t_ms;
        o->s.first_seq = r->seq;
        o->limit = limit;
        if (say_seg(rc, PPC_RJ_SEG_OPEN, &o->s) != 0 || rc->sink.open(rc->sink.ctx, o->s.n) != 0) {
            broke(rc);
        }
        o->seen0 = rc->st->seen - 1u; /* this packet is the first it counts */
        o->kdrop0 = rc->st->kdrop;
        o->ifdrop0 = rc->st->ifdrop;
    }
    o->s.t0_ms = t_ms;
    o->s.t1_ms = t_ms;
    o->s.first_seq = r->seq;
    o->wall0_ns = wall_ns;
    o->wall1_ns = wall_ns;
    memcpy(rc->buf + HEAD_MAX - (uint32_t)h, head, (size_t)h);
    if (!give(rc, HEAD_MAX - (uint32_t)h, (uint32_t)h + n)) {
        return 0;
    }
    o->s.bytes = (uint32_t)h;
    return 1;
}

void ppc_rec_packet(struct ppc_rec *rc, const struct ppc_record *r, const uint8_t *bytes, uint32_t len,
                    uint64_t wall_ns, uint32_t t_ms)
{
    struct open_seg *o = &rc->open;
    uint32_t i;
    uint32_t k = 0;
    int n;

    if (!rc->begun) {
        return;
    }
    if (t_ms < rc->pkt_ms) {
        t_ms = rc->pkt_ms; /* stamps a little out of order inside a batch */
    }
    rc->pkt_ms = t_ms;
    if (t_ms > rc->now_ms) {
        rc->now_ms = t_ms;
    }
    if (!rc->led) {
        rc->led = 1;
        say_note(rc, PPC_RJN_LEAD, t_ms, t_ms);
    }
    n = rc->ending || rc->broken || rc->failed ? -1 : block_make(rc, r, bytes, len, wall_ns, t_ms);
    if (n < 0) {
        not_written(rc, t_ms);
        return;
    }
    if (o->s.n && o->s.packets > 0 &&
        (o->s.packets >= rc->cfg.seg_packets || t_ms - o->s.t0_ms >= rc->cfg.seg_ms ||
         o->s.bytes + (unsigned)n + STATS_ROOM > o->limit)) {
        seg_close(rc, 1);
    }
    if (o->s.packets == 0 ? !seg_begin(rc, r, (uint32_t)n, wall_ns, t_ms) : !give(rc, HEAD_MAX, (uint32_t)n)) {
        not_written(rc, t_ms);
        return;
    }
    o->s.packets++;
    o->s.bytes += (unsigned)n;
    o->s.t1_ms = t_ms;
    o->s.last_seq = r->seq;
    o->wall1_ns = wall_ns;
    if (rc->any_mark && t_ms <= rc->prot_until_ms) {
        o->want = 1;
    }
    rc->written++;
    rc->b_written++;
    rc->gap = 0;
    for (i = 0; i < rc->nmarks; i++) {
        if (rc->mark_ms[i] > t_ms) { /* still waits for its packet */
            rc->mark_id[k] = rc->mark_id[i];
            rc->mark_ms[k++] = rc->mark_ms[i];
        }
    }
    rc->nmarks = k;
    /* WHEN FULL: STOP. It is said a little before the budget is reached, so
     * the packets that come before the capture stops still have room. */
    if (rc->cfg.roll == PPC_REC_STOP && !rc->must) {
        uint64_t margin = rc->share / 16u < 512u * 1024u ? rc->share / 16u : 512u * 1024u;

        if (seg_total(rc) + margin > rc->share) {
            rc->must = PPC_REC_END_BUDGET;
        }
    }
}

void ppc_rec_mark(struct ppc_rec *rc, uint32_t id, uint32_t t_ms)
{
    struct ppc_rj_rec r;
    uint32_t from = t_ms > PPC_REC_PROTECT_MS ? t_ms - PPC_REC_PROTECT_MS : 0;
    uint32_t i;

    if (!rc->begun || rc->ending) {
        return;
    }
    if (t_ms > rc->now_ms) {
        rc->now_ms = t_ms;
    }
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_MARK;
    r.u.mark.id = id;
    r.u.mark.at_ms = t_ms;
    say(rc, &r);
    if (rc->nmarks == MARKS_WAIT) { /* no packet since the oldest of so many: the journal has it */
        rc->nmarks--;
        memmove(&rc->mark_id[0], &rc->mark_id[1], rc->nmarks * sizeof(rc->mark_id[0]));
        memmove(&rc->mark_ms[0], &rc->mark_ms[1], rc->nmarks * sizeof(rc->mark_ms[0]));
    }
    rc->mark_id[rc->nmarks] = id;
    rc->mark_ms[rc->nmarks++] = t_ms;
    /* Its minute either side. The files still to come are kept as they are
     * closed; of those there, the nearest to the mark first. */
    rc->any_mark = 1;
    rc->full_said = 0;
    if (t_ms + PPC_REC_PROTECT_MS > rc->prot_until_ms) {
        rc->prot_until_ms = t_ms + PPC_REC_PROTECT_MS;
    }
    if (rc->open.s.packets > 0 && rc->open.s.t1_ms >= from) {
        rc->open.want = 1;
    }
    for (i = rc->nsegs; i > 0 && rc->segs[i - 1u].s.t1_ms >= from; i--) {
        if (protect(rc, &rc->segs[i - 1u].s)) {
            say_seg(rc, PPC_RJ_SEG_CLOSE, &rc->segs[i - 1u].s); /* again: the same file, a mark's from now on */
        }
    }
}

void ppc_rec_note(struct ppc_rec *rc, enum ppc_rj_note note, uint32_t t_ms, int64_t value)
{
    if (!rc->begun || rc->ending) {
        return;
    }
    if (t_ms > rc->now_ms) {
        rc->now_ms = t_ms;
    }
    switch (note) {
    case PPC_RJN_CLOCK_STEP:
        /* Packets from here on are stamped by another clock. The packet
         * that showed the step has not been counted yet. */
        seg_close(rc, 0);
        break;
    case PPC_RJN_HOLD_ON:
        rc->hold = 1;
        rc->b_flags |= PPC_RJB_HOLD;
        break;
    case PPC_RJN_HOLD_OFF:
        rc->hold = 0;
        break;
    case PPC_RJN_SHED_ON:
        rc->shed = 1;
        rc->b_flags |= PPC_RJB_SHED;
        break;
    case PPC_RJN_SHED_OFF:
        rc->shed = 0;
        break;
    default:
        break;
    }
    say_note(rc, note, t_ms, value);
}

/* ---- the second, the bucket, the minute --------------------------------------------------------------- */

/* The second being filled is over. */
static void second_close(struct ppc_rec *rc)
{
    if (rc->sec_bytes > rc->b_peak_bytes) {
        rc->b_peak_bytes = rc->sec_bytes;
    }
    if (rc->sec_frames > rc->b_peak_frames) {
        rc->b_peak_frames = rc->sec_frames;
    }
    rc->sec_bytes = 0;
    rc->sec_frames = 0;
}

static uint64_t grown(uint64_t now, uint64_t *last)
{
    uint64_t d = now > *last ? now - *last : 0;

    *last = now;
    return d;
}

/* What the counters grew by since the last call: the bucket's and the
 * second's that call was in. */
static void take(struct ppc_rec *rc, const struct ppc_rec_now *now)
{
    const struct ppc_stats *st = now->st ? now->st : rc->st;
    struct counts *l = &rc->last;
    uint64_t frames = grown(st->seen, &l->seen);
    uint64_t bytes = grown(st->bytes, &l->bytes);
    unsigned i;

    rc->b_frames += frames;
    rc->b_bytes += bytes;
    rc->sec_frames += frames;
    rc->sec_bytes += bytes;
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        rc->b_cls[i] += grown(st->cls_bytes[i], &l->cls[i]);
    }
    rc->b_shed += grown(st->shed, &l->shed);
    rc->b_held += grown(st->held, &l->held);
    rc->b_kdrop += grown(st->kdrop, &l->kdrop);
    rc->b_ifdrop += grown(st->ifdrop, &l->ifdrop);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        uint64_t was = l->sig[i];

        rc->b_sig[i] += grown(st->signals[i], &was);
        l->sig[i] = st->signals[i];
    }
    if (now->flow) {
        struct ppc_flow_totals t;

        ppc_flow_totals(now->flow, &t);
        rc->b_flows_new += grown(t.flows, &l->flows);
    }
    if (!now->losses_known && !rc->loss_unknown) {
        say_note(rc, PPC_RJN_LOSS_UNKNOWN, now->t_ms, 0);
    }
    rc->loss_unknown = !now->losses_known;
    if (rc->loss_unknown) {
        rc->b_flags |= PPC_RJB_LOSS_UNKNOWN;
    }
}

/* The bucket being filled, to the journal; the next one begins. */
static void bucket_close(struct ppc_rec *rc, struct ppc_flow *flow, int cut)
{
    struct ppc_rj_rec r;
    struct ppc_rj_bucket *b = &r.u.bucket;
    unsigned i;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_BUCKET;
    b->index = rc->b_index;
    b->frames = sat32(rc->b_frames);
    b->bytes = rc->b_bytes;
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        b->cls_bytes[i] = sat32(rc->b_cls[i]);
    }
    b->peak_bytes = sat32(rc->b_peak_bytes);
    b->peak_frames = sat32(rc->b_peak_frames);
    b->written = sat32(rc->b_written);
    b->unwritten = sat32(rc->b_unwritten);
    b->shed = sat32(rc->b_shed);
    b->held = sat32(rc->b_held);
    b->kdrop = sat32(rc->b_kdrop);
    b->ifdrop = sat32(rc->b_ifdrop);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        b->findings[i] = sat16(rc->b_sig[i]);
    }
    b->flows_active = sat16(ppc_flow_period(flow));
    b->flows_new = sat16(rc->b_flows_new);
    b->flags = rc->b_flags;
    b->flags |= rc->b_shed ? PPC_RJB_SHED : 0;
    b->flags |= rc->b_held ? PPC_RJB_HOLD : 0;
    b->flags |= rc->b_unwritten ? PPC_RJB_UNWRITTEN : 0;
    b->flags |= cut ? PPC_RJB_SHORT : 0;
    say(rc, &r);
    rc->b_index++;
    rc->b_frames = rc->b_bytes = rc->b_written = rc->b_unwritten = rc->b_shed = rc->b_held = 0;
    rc->b_kdrop = rc->b_ifdrop = rc->b_flows_new = rc->b_peak_bytes = rc->b_peak_frames = 0;
    memset(rc->b_cls, 0, sizeof(rc->b_cls));
    memset(rc->b_sig, 0, sizeof(rc->b_sig));
    rc->b_flags = (uint8_t)((rc->hold ? PPC_RJB_HOLD : 0u) | (rc->shed ? PPC_RJB_SHED : 0u) |
                            (rc->loss_unknown ? PPC_RJB_LOSS_UNKNOWN : 0u));
}

static void flows_close(struct ppc_rec *rc, struct ppc_flow *flow)
{
    struct ppc_rj_rec r;

    if (flow) {
        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_FLOWS_T;
        r.u.flows.index = rc->minute;
        r.u.flows.n = (uint8_t)ppc_flow_minute(flow, r.u.flows.f, PPC_RJ_FLOWS, &r.u.flows.active);
        say(rc, &r);
    }
    rc->minute++;
}

/* Time has come to t_ms: every second, bucket and minute it has left. A
 * replay can jump hours between two frames: past SKIP_BUCKETS nothing is
 * written of the time between, which says that nothing is known of it. */
static void time_to(struct ppc_rec *rc, const struct ppc_rec_now *now)
{
    uint32_t t = now->t_ms;

    if (t / 1000u != rc->sec) {
        second_close(rc);
        rc->sec = t / 1000u;
    }
    if (t >= rc->cfg.limit_s * 1000u) {
        t = rc->cfg.limit_s * 1000u - 1u; /* the moments past the limit are the last bucket's */
    }
    while (rc->b_index < t / PPC_RJ_BUCKET_MS && !rc->broken) {
        bucket_close(rc, now->flow, 0);
        if (t / PPC_RJ_BUCKET_MS - rc->b_index > SKIP_BUCKETS) {
            rc->b_index = t / PPC_RJ_BUCKET_MS;
        }
    }
    while (rc->minute < t / PPC_RJ_FLOWS_MS && !rc->broken) {
        flows_close(rc, now->flow);
        if (t / PPC_RJ_FLOWS_MS - rc->minute > SKIP_BUCKETS / 6u) {
            rc->minute = t / PPC_RJ_FLOWS_MS;
        }
    }
}

/* The packets that were not written, as one note once a packet is written
 * again and at most every ten seconds; at the end whatever is left. */
static void gap_note(struct ppc_rec *rc, int last)
{
    if (rc->unsaid == 0 || (!last && (rc->gap > 0 || (rc->gap_noted && rc->now_ms - rc->gap_note_ms < PPC_RJ_BUCKET_MS)))) {
        return;
    }
    say_note(rc, PPC_RJN_UNWRITTEN, rc->unsaid_ms, (int64_t)rc->unsaid);
    rc->unsaid = 0;
    rc->gap_note_ms = rc->now_ms;
    rc->gap_noted = 1;
}

/* ---- events ---------------------------------------------------------------------------------------------- */

/* An event as either table has it. */
struct ev_in {
    uint8_t src, kind, sev;
    uint32_t count, seq, seq2;
    uint64_t first_us, last_us;
    const char *a, *b;            /* as the table has them: what they are told apart by */
    const char *say_a, *say_b;    /* as rule 44 lets them be written */
    const char *mac, *mac2;
    uint32_t v1, v2;
};

/* What makes two events the same thing seen again: as ppc_net.c and
 * ppc_port.c decide it for their own tables. */
static void ev_key(const struct ev_in *e, char *key, size_t n)
{
    const char *a = e->a;
    const char *b = "";
    const char *mac = "";
    uint32_t v1 = 0;
    uint32_t v2 = 0;

    if (e->src == PPC_RJ_SRC_NET) {
        switch (e->kind) {
        case PPC_NK_DHCP_NAK:
        case PPC_NK_DHCP_DECLINE:
        case PPC_NK_DHCP_NO_OFFER:
        case PPC_NK_DHCP_NO_ACK:
        case PPC_NK_DHCP_SHORT_LEASE:
        case PPC_NK_ARP_SWEEP:
        case PPC_NK_ARP_SENDER:
            mac = e->mac;
            break;
        default:
            break;
        }
    } else {
        switch (e->kind) {
        case PPC_PK_RA_SECOND:
        case PPC_PK_RA_ZERO:
        case PPC_PK_D6_SERVERS:
        case PPC_PK_NBR_LEFT:
            mac = e->mac;
            break;
        case PPC_PK_RA_CONFLICT:
            b = e->b;
            v1 = e->v1;
            break;
        case PPC_PK_ND_DUPLICATE:
        case PPC_PK_ND_DAD:
        case PPC_PK_ND_DEFENDED:
        case PPC_PK_ND_NO_REPLY:
        case PPC_PK_RS_NO_RA:
        case PPC_PK_ND_REDIRECT:
        case PPC_PK_STP_TC:
            break;
        case PPC_PK_VLAN_MISMATCH:
            a = "";
            v1 = e->v1;
            v2 = e->v2;
            break;
        case PPC_PK_VLAN_TAGGED:
            a = "";
            break;
        case PPC_PK_STP_BRIDGES: /* whatever priority their ids carry */
            a = strlen(e->a) > 5u ? e->a + 5 : e->a;
            b = strlen(e->b) > 5u ? e->b + 5 : e->b;
            break;
        case PPC_PK_DOT1X_ASKED:
        case PPC_PK_DOT1X_FAILURE:
        case PPC_PK_DOT1X_SUCCESS:
        case PPC_PK_DOT1X_MKA:
            a = "";
            mac = e->mac;
            break;
        case PPC_PK_DOT1X_AUTHS:
            a = e->mac;
            b = e->mac2;
            break;
        case PPC_PK_DOT1X_OPEN:
            a = "";
            break;
        default:
            b = e->b;
            mac = e->kind == PPC_PK_NBR_CHANGED ? e->mac : "";
            break;
        }
    }
    snprintf(key, n, "%u.%u.%s.%s.%s.%u.%u", (unsigned)e->src, (unsigned)e->kind, a, b, mac, (unsigned)v1, (unsigned)v2);
}

/* One event: journaled when it is new, then at most once a minute while it
 * goes on, and at the end what was not said yet. */
static void event(struct ppc_rec *rc, const struct ev_in *e, uint32_t lead_ms, int last)
{
    char key[sizeof(rc->known[0].key)];
    struct known *k = NULL;
    struct known *spare = NULL;
    struct ppc_rj_rec r;
    uint32_t total;
    uint32_t i;

    ev_key(e, key, sizeof(key));
    for (i = 0; i < KNOWN && !k && (!spare || spare->id); i++) { /* they are taken in order: none is past a free one */
        struct known *x = &rc->known[i];

        if (x->id && strcmp(x->key, key) == 0) {
            k = x;
        } else if (!spare || !x->id || x->said_ms < spare->said_ms) {
            spare = x;
        }
    }
    if (!k) {
        if (rc->events_said >= PPC_REC_EVENTS_MIN) {
            return; /* still new at the next minute, if its table still has it */
        }
        memset(spare, 0, sizeof(*spare));
        k = spare;
        snprintf(k->key, sizeof(k->key), "%s", key);
        k->id = ++rc->next_id;
        k->first_tab = e->first_us;
        k->first_ms = lead_ms + sat32(e->first_us / 1000u);
    } else if (k->first_tab != e->first_us) {
        /* its table let it go and met it again: it goes on from there */
        k->base += k->count;
        k->first_tab = e->first_us;
    }
    k->count = e->count;
    total = k->base + k->count;
    if (total == k->said_count ||
        (k->said_count && !last && rc->now_ms - k->said_ms < SAY_AGAIN_MS) ||
        (!last && rc->events_said >= PPC_REC_EVENTS_MIN)) {
        return;
    }
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_EVENT;
    r.u.event.id = k->id;
    r.u.event.t_ms = lead_ms + sat32(e->last_us / 1000u);
    r.u.event.first_ms = k->first_ms;
    r.u.event.count = total;
    r.u.event.seq = e->seq;
    r.u.event.seq2 = e->seq2;
    r.u.event.src = e->src;
    r.u.event.kind = e->kind;
    r.u.event.sev = e->sev;
    snprintf(r.u.event.a, sizeof(r.u.event.a), "%s", e->say_a);
    snprintf(r.u.event.b, sizeof(r.u.event.b), "%s", e->say_b);
    snprintf(r.u.event.mac, sizeof(r.u.event.mac), "%s", e->mac);
    snprintf(r.u.event.mac2, sizeof(r.u.event.mac2), "%s", e->mac2);
    k->said_count = total;
    k->said_ms = rc->now_ms;
    rc->events_said++;
    say(rc, &r);
}

static int zero(const uint8_t *p, unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++) {
        if (p[i]) {
            return 0;
        }
    }
    return 1;
}

static const char *addr(const uint8_t *p, unsigned len, char *b, size_t n)
{
    b[0] = '\0';
    if (!zero(p, len)) {
        ppc_format_addr(b, n, p, len);
    }
    return b;
}

static void events(struct ppc_rec *rc, const struct ppc_rec_now *now, int last)
{
    struct ev_in e;
    uint32_t i;

    rate_roll(rc);
    if (now->net) {
        const struct ppc_net_event *list[PPC_NET_EVENTS];
        unsigned n = ppc_net_events(now->net, list, PPC_NET_EVENTS);

        for (i = 0; i < n && !rc->broken; i++) {
            char a[PPC_ADDR_TEXT], b[PPC_ADDR_TEXT], m[PPC_MAC_TEXT], m2[PPC_MAC_TEXT];

            memset(&e, 0, sizeof(e));
            e.src = PPC_RJ_SRC_NET;
            e.kind = list[i]->kind;
            e.sev = list[i]->sev;
            e.count = list[i]->count;
            e.seq = list[i]->seq;
            e.first_us = list[i]->first_ns / 1000u;
            e.last_us = list[i]->last_ns / 1000u;
            e.a = e.say_a = addr(list[i]->ip, 4, a, sizeof(a));
            e.b = e.say_b = addr(list[i]->ip2, 4, b, sizeof(b));
            e.mac = addr(list[i]->mac, 6, m, sizeof(m));
            e.mac2 = addr(list[i]->mac2, 6, m2, sizeof(m2));
            event(rc, &e, now->lead_ms, last);
        }
    }
    if (now->port) {
        struct ppc_evt_port_event x;

        for (i = 0; i < PPC_PORT_EVENTS && !rc->broken && ppc_port_event(now->port, i, &x) == 0; i++) {
            memset(&e, 0, sizeof(e));
            e.src = PPC_RJ_SRC_PORT;
            e.kind = x.kind;
            e.sev = x.sev;
            e.count = x.count;
            e.seq = x.seq;
            e.seq2 = x.seq2;
            e.first_us = x.first_us;
            e.last_us = x.last_us;
            e.a = x.a;
            e.b = x.b;
            e.mac = x.mac;
            e.mac2 = x.mac2;
            e.v1 = x.v1;
            e.v2 = x.v2;
            (void)ppc_port_event_names(now->port, now->keep_full, &x, &e.say_a, &e.say_b); /* rule 44 */
            event(rc, &e, now->lead_ms, last);
        }
    }
}

/* ---- begin, the second, the end ------------------------------------------------------------------------------ */

int ppc_rec_begin(struct ppc_rec *rc, const struct ppc_rec_cfg *cfg, const struct ppc_rec_sink *sink,
                  struct ppc_hist *hist, const struct ppc_rj_session *s, const char *name, const struct ppc_stats *st,
                  const char *os, const char *appl)
{
    struct ppc_rj_rec r;

    if (!rc || rc->begun || !cfg || !sink || !sink->open || !sink->data || !sink->close || !sink->drop ||
        !sink->journal || !s || !st || !ppc_rec_name_ok(name)) {
        return -1;
    }
    memset(rc, 0, sizeof(*rc));
    rc->cfg = *cfg;
    rc->cfg.seg_packets = cfg->seg_packets ? cfg->seg_packets : PPC_REC_SEG_PACKETS;
    rc->cfg.seg_bytes = cfg->seg_bytes ? cfg->seg_bytes : PPC_REC_SEG_BYTES;
    rc->cfg.seg_ms = cfg->seg_ms ? cfg->seg_ms : PPC_REC_SEG_MS;
    if (cfg->limit_s < PPC_REC_LIMIT_MIN_S || cfg->limit_s > PPC_REC_LIMIT_MAX_S || cfg->roll >= PPC_REC_FULLS ||
        rc->cfg.seg_packets > PPC_REC_SEG_PACKETS || rc->cfg.seg_bytes > PPC_REC_SEG_BYTES ||
        rc->cfg.seg_bytes < 2u * SEG_LEAST || cfg->budget > (uint64_t)PPC_REC_BUDGET_MAX_MIB << 20 ||
        cfg->budget < PPC_REC_JOURNAL_MAX + 2u * rc->cfg.seg_bytes) {
        return -1;
    }
    rc->share = cfg->budget - PPC_REC_JOURNAL_MAX;
    rc->sink = *sink;
    rc->hist = hist;
    rc->st = st;
    rc->ses = *s;
    rc->ses.budget = cfg->budget;
    rc->ses.limit_s = cfg->limit_s;
    rc->ses.roll = cfg->roll;
    rc->jbytes = PPC_RJ_HEAD_LEN; /* the writer made the journal with its head */
    snprintf(rc->name, sizeof(rc->name), "%s", name);
    snprintf(rc->os, sizeof(rc->os), "%s", os ? os : "");
    snprintf(rc->appl, sizeof(rc->appl), "%s", appl ? appl : "");
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SESSION;
    r.u.session = rc->ses;
    if (say(rc, &r) != 0) {
        return -1;
    }
    rc->begun = 1;
    return 0;
}

/* The card is filling, from here or elsewhere: KEEP THE NEWEST gives its
 * own oldest files back, a mark's last; with none to give, or with STOP,
 * the recording ends.
 *
 * Audit 2026-12-17, M1: it used to give back one file and then wait 2 s for
 * the card, whatever the file's size, so after quiet hours (small files) a
 * burst used the reserve up. Now what the card is short of is covered at
 * once: the reserve less what is free, plus what the writer has been given
 * and not written yet, plus what the recording will write while the card
 * catches up (the last second's bytes, for RESERVE_WAIT_MS). Files are
 * given back until their bytes cover that; then the card is waited for,
 * and what was given back meanwhile is counted as freed.
 *
 * The wait begins when the writer has come to the last of those files, not
 * when it was told: a card that stalls for longer than the wait shows
 * nothing, and another round every 2 s would take files that need not go.
 * No round could help sooner, as it would wait behind the first. What is
 * written meanwhile is at most what the writer's queue holds. */
static void reserve_keep(struct ppc_rec *rc)
{
    uint64_t free_now;
    uint64_t want;
    uint64_t freed = 0;
    int dropped = 0;

    if (rc->failed || rc->free_bytes == 0) {
        return;
    }
    if (rc->card_dropped < rc->reserve_drop) {
        rc->reserve_until_ms = rc->now_ms + RESERVE_WAIT_MS;
        return;
    }
    if (rc->now_ms >= rc->reserve_until_ms) {
        rc->freed_wait = 0; /* the card has had time to show it */
    }
    free_now = rc->free_bytes + rc->freed_wait;
    free_now = free_now > rc->pending_bytes ? free_now - rc->pending_bytes : 0;
    if (free_now >= rc->cfg.reserve) {
        return;
    }
    if (rc->cfg.roll == PPC_REC_ROLL) {
        want = rc->cfg.reserve - free_now + rc->rate * (RESERVE_WAIT_MS / 1000u);
        while (freed < want) {
            uint64_t before = rc->kept_bytes;

            if (drop_oldest(rc, 0) != 0 && (closing(rc) || drop_oldest(rc, 1) != 0)) {
                break;
            }
            freed += before - rc->kept_bytes;
            dropped = 1;
        }
        if (dropped) {
            rc->freed_wait += freed;
            rc->reserve_drop = rc->drops;
            rc->reserve_until_ms = rc->now_ms + RESERVE_WAIT_MS;
            return;
        }
        if (closing(rc)) {
            return; /* there is one to give once it has its name */
        }
        if (rc->now_ms < rc->reserve_until_ms) {
            return; /* what was given back has not been seen by the card yet */
        }
    }
    if (!rc->must) {
        rc->must = PPC_REC_END_NOSPACE;
    }
}

static void card_says(struct ppc_rec *rc, const struct ppc_rec_card *card)
{
    if (!card) {
        return;
    }
    rc->free_bytes = card->free_bytes;
    rc->pending_bytes = card->pending_bytes;
    rc->card_dropped = card->dropped;
    confirm(rc, card->closed);
    if (card->failed && !rc->failed) {
        rc->failed = 1;
        rc->must = card->failed == PPC_REC_END_NOSPACE ? PPC_REC_END_NOSPACE : PPC_REC_END_IO;
    }
}

unsigned ppc_rec_tick(struct ppc_rec *rc, const struct ppc_rec_now *now)
{
    struct ppc_rec_now t = *now;

    if (!rc->begun || rc->ending) {
        return rc->must;
    }
    if (t.t_ms < rc->now_ms) {
        t.t_ms = rc->now_ms; /* time never goes back */
    }
    rc->now_ms = t.t_ms;
    rc->rate = rc->given - rc->given_tick; /* ticks come once a second */
    rc->given_tick = rc->given;
    card_says(rc, t.card);
    take(rc, &t);
    time_to(rc, &t);
    events(rc, &t, 0);
    gap_note(rc, 0);
    if (rc->open.s.packets > 0 && t.t_ms - rc->open.s.t0_ms >= rc->cfg.seg_ms) {
        seg_close(rc, 0);
    }
    reserve_keep(rc);
    if (t.t_ms >= rc->cfg.limit_s * 1000u && !rc->must) {
        rc->must = PPC_REC_END_LIMIT;
    }
    return rc->must;
}

unsigned ppc_rec_ending(const struct ppc_rec *rc)
{
    return rc->must;
}

void ppc_rec_end(struct ppc_rec *rc, const struct ppc_rec_now *now, enum ppc_rec_end why)
{
    struct ppc_rec_now t = *now;
    const struct ppc_stats *st = now->st ? now->st : rc->st;
    struct ppc_rj_rec r;

    if (!rc->begun || rc->ending) {
        return;
    }
    if (t.t_ms < rc->now_ms) {
        t.t_ms = rc->now_ms;
    }
    rc->now_ms = t.t_ms;
    card_says(rc, t.card);
    take(rc, &t);
    time_to(rc, &t);
    events(rc, &t, 1);
    gap_note(rc, 1);
    second_close(rc);
    if (t.t_ms > rc->b_index * PPC_RJ_BUCKET_MS || rc->b_frames) {
        bucket_close(rc, t.flow, t.t_ms < (rc->b_index + 1u) * PPC_RJ_BUCKET_MS);
    }
    if (t.t_ms > rc->minute * PPC_RJ_FLOWS_MS) {
        flows_close(rc, t.flow);
    }
    seg_close(rc, 0);
    rc->ending = 1;
    rc->must = (uint8_t)((rc->broken || rc->failed) && rc->must ? rc->must : (unsigned)why);
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_END;
    r.u.end.t_ms = t.t_ms;
    r.u.end.why = rc->must;
    r.u.end.losses_known = !rc->loss_unknown;
    r.u.end.seen = st->seen;
    r.u.end.stored = st->stored;
    r.u.end.held = st->held;
    r.u.end.shed = st->shed;
    r.u.end.kdrop = st->kdrop;
    r.u.end.ifdrop = st->ifdrop;
    r.u.end.written = rc->written;
    r.u.end.unwritten = rc->unwritten;
    r.u.end.removed = rc->removed;
    r.u.end.segments = rc->nsegs;
    r.u.end.segments_gone = rc->gone;
    r.u.end.bytes_kept = rc->kept_bytes;
    r.u.end.bytes_written = rc->seg_bytes_ever;
    say(rc, &r);
}

void ppc_rec_status(const struct ppc_rec *rc, struct ppc_evt_rec *out)
{
    const struct open_seg *o = &rc->open;
    uint32_t i;

    memset(out, 0, sizeof(*out));
    out->roll = rc->cfg.roll;
    out->why = rc->ending ? rc->must : PPC_REC_END_NONE;
    out->elapsed_ms = rc->now_ms;
    out->limit_s = rc->cfg.limit_s;
    out->budget = rc->cfg.budget;
    out->bytes_kept = rc->jbytes + seg_total(rc);
    out->bytes_written = rc->jbytes + rc->seg_bytes_ever + o->s.bytes;
    out->free_bytes = rc->free_bytes;
    out->segs = rc->nsegs + (o->s.n != 0);
    out->segs_gone = rc->gone;
    out->packets_kept = rc->kept_packets + o->s.packets;
    out->packets_written = rc->written;
    out->packets_unwritten = rc->unwritten;
    out->kept_from_ms = o->s.packets ? o->s.t0_ms : UINT32_MAX;
    for (i = rc->nsegs; i > 0; i--) {
        if (rc->segs[i - 1u].s.flags & PPC_RJS_PROTECTED) {
            out->segs_protected++;
        } else if (rc->segs[i - 1u].s.packets) {
            out->kept_from_ms = rc->segs[i - 1u].s.t0_ms;
        }
    }
}
