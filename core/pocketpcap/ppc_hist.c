/*
 * pocketpcap history (RECORDER; docs/apps/packetshark/RECORDER.md §5;
 * ppc_hist.h says what it answers and what its states mean).
 *
 * Shape: every table is a fixed array inside struct ppc_hist, made by one
 * calloc in ppc_hist_new().
 *   buckets   by their number: a question about a moment is an index
 *   minutes   the busiest flows, as journaled, by their number
 *   events    occurrences in time order; what each says of itself (kind,
 *             addresses) is kept once in a table of events, found by id
 *   marks, notes   in time order
 *   segs      the segments kept, by number, which is their order in time
 * A segment's removal leaves only what it touched: the buckets its packets
 * lay in. So a state needs no list of what is gone.
 *
 * Hostile input: a journal's bytes may be anything that passes the CRC.
 * ppc_hist_feed() is the one gate: what it lets in has its indexes, times,
 * kinds and texts in range, and everything after it relies on that.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_hist.h"

#include "ppc_format.h"

#include <stdlib.h>
#include <string.h>

#define BMS PPC_RJ_BUCKET_MS
#define NB PPC_HIST_BUCKETS
#define NONE 0xffffu
#define ID_HASH 1024u
#define OPENS 8u                 /* segments open at once: the card may be behind with closing */
#define EVICT (PPC_HIST_EVENTS / 8u)
#define SLOTS (PPC_HIST_MINUTES * PPC_RJ_FLOWS)
/* The recorder reads its counters once a second: a bucket on HOLD but for
 * less than that was on HOLD. */
#define EDGE_MS 1000u
#define RJB_ALL (PPC_RJB_LOSS_UNKNOWN | PPC_RJB_SHED | PPC_RJB_HOLD | PPC_RJB_UNWRITTEN | PPC_RJB_SHORT)

/* A bucket as journaled, without its number: 96 bytes. */
struct bucket {
    uint64_t bytes;
    uint32_t frames;
    uint32_t cls[PPC_CLASS_COUNT];
    uint32_t peak_bytes;
    uint32_t peak_frames;
    uint32_t written;
    uint32_t unwritten;
    uint32_t shed;
    uint32_t held;
    uint32_t kdrop;
    uint32_t ifdrop;
    uint16_t findings[PPC_SIGNAL_COUNT];
    uint16_t flows_active;
    uint16_t flows_new;
    uint16_t blind_ms;           /* on HOLD or counting only, as the notes say */
    uint8_t flags;
    uint8_t have;                /* the journal has it */
};

struct minute {
    uint32_t active;
    uint8_t have;
    uint8_t n;
    struct ppc_rj_flow f[PPC_RJ_FLOWS];
};

/* What an event says of itself. The same event with other words (another
 * claimant of an address) is another entry with the same id: an occurrence
 * never shows what was not yet so. */
struct event {
    uint32_t id;
    uint16_t next;               /* of the same hash */
    uint8_t src;
    uint8_t kind;
    uint8_t sev;
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
    char mac[PPC_MAC_TEXT];
    char mac2[PPC_MAC_TEXT];
};

struct occ {
    uint32_t t_ms;
    uint32_t first_ms;
    uint32_t count;
    uint32_t seq;
    uint32_t seq2;
    uint16_t ev;
    uint8_t again;               /* not the entry's first: may go for want of room */
};

/* A mark or a note. */
struct point {
    uint32_t t_ms;
    uint32_t id;                 /* a mark's */
    int64_t value;               /* a note's */
    uint8_t note;
};

struct ppc_hist {
    struct ppc_rj_session s;
    struct ppc_rj_end end;
    struct ppc_rj_recovered rec;
    uint8_t have_session;
    uint8_t have_end;
    uint8_t have_rec;
    uint8_t live;                /* ppc_hist_now() was said */
    uint32_t now_ms;
    uint32_t known_ms;           /* the last moment a record speaks of */
    uint32_t bad;

    /* the buckets */
    struct bucket b[NB];
    uint16_t nkept[NB];          /* kept segments with packets in it */
    uint8_t gone[NB];            /* a removed segment had packets in it */
    uint32_t nb;                 /* one past the last one fed */
    uint32_t buckets;
    uint64_t seen, shed, held, lost, written, unwritten;
    uint8_t loss_unknown;

    /* HOLD and counting only, as one: since when, and up to where counted */
    uint8_t hold;
    uint8_t shedding;
    uint32_t blind_from;
    uint32_t blind_done;

    /* the busiest flows */
    struct minute m[PPC_HIST_MINUTES];
    uint32_t nm;

    /* events, marks, notes */
    struct occ o[PPC_HIST_EVENTS];
    uint32_t no;
    uint32_t events_lost;
    struct {
        uint16_t events;
        uint8_t warns;
        uint8_t marks;
    } let[NB];                   /* let go for want of room, by the bucket they were in: a column still counts them */
    struct event e[PPC_HIST_IDS];
    uint32_t ne;
    uint16_t head[ID_HASH];      /* 1 + an entry's place; 0 none */
    struct point mk[PPC_HIST_MARKS];
    uint32_t nmk;
    struct point nt[PPC_HIST_NOTES];
    uint32_t nnt;

    /* segments */
    struct ppc_rj_seg seg[PPC_HIST_SEGS];
    uint32_t ns;
    uint32_t last_n;             /* the highest number closed */
    uint32_t last_ms;            /* and where the files before it ended */
    uint32_t cut;                /* 1 + the bucket in which the last file recovery closed ends: what followed was cut
                                  * off; 0 none */
    uint32_t segs_gone;
    struct {
        uint32_t n;
        uint32_t t0_ms;
    } open[OPENS];
    uint32_t nopen;

    /* a question's room (ppc_hist_flows): order points at order_, so a
     * question of a history that is not changed by it can use it */
    uint64_t *order;
    uint64_t order_[SLOTS];
};

/* ---- small things ------------------------------------------------------------------------ */

static uint32_t min32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static uint32_t max32(uint32_t a, uint32_t b)
{
    return a > b ? a : b;
}

static uint32_t add32(uint32_t a, uint64_t b)
{
    return b > UINT32_MAX - a ? UINT32_MAX : a + (uint32_t)b;
}

static uint64_t add64(uint64_t a, uint64_t b)
{
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

static uint8_t inc8(uint8_t v)
{
    return v < 255 ? (uint8_t)(v + 1u) : v;
}

/* A fixed array's text into another: cut, ended, printable ASCII. */
static void text_in(char *dst, size_t n, const char *src, size_t srcmax)
{
    size_t len = strnlen(src, srcmax);

    if (len >= n) {
        len = n - 1u;
    }
    memset(dst, 0, n); /* whole arrays are compared */
    memcpy(dst, src, len);
    ppc_sanitize(dst);
}

/* A MAC as text, or nothing: what the hist.evt line takes. */
static int mac_text_ok(const char *s)
{
    size_t len = strnlen(s, PPC_MAC_TEXT);
    size_t i;

    for (i = 0; i < len; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f') || s[i] == ':')) {
            return 0;
        }
    }
    return len < PPC_MAC_TEXT;
}

/* ---- the history ------------------------------------------------------------------------- */

struct ppc_hist *ppc_hist_new(void)
{
    struct ppc_hist *h = calloc(1, sizeof(struct ppc_hist));

    if (h) {
        h->order = h->order_;
    }
    return h;
}

void ppc_hist_free(struct ppc_hist *h)
{
    free(h);
}

size_t ppc_hist_bytes(void)
{
    return sizeof(struct ppc_hist);
}

static int over(const struct ppc_hist *h)
{
    return h->have_end || h->have_rec;
}

/* It goes on: nothing has said it ended, and the caller says until when. */
static int running(const struct ppc_hist *h)
{
    return h->live && !over(h);
}

static uint32_t dur_ms(const struct ppc_hist *h)
{
    uint32_t d = h->known_ms;

    if (h->have_end) {
        d = max32(d, min32(h->end.t_ms, PPC_HIST_MAX_MS));
    }
    if (h->have_rec) {
        d = max32(d, min32(h->rec.t_ms, PPC_HIST_MAX_MS));
    }
    return running(h) ? max32(d, h->now_ms) : d;
}

void ppc_hist_now(struct ppc_hist *h, uint32_t t_ms)
{
    if (h) {
        h->live = 1;
        h->now_ms = max32(h->now_ms, min32(t_ms, PPC_HIST_MAX_MS));
    }
}

/* ---- feeding ----------------------------------------------------------------------------- */

static int feed_session(struct ppc_hist *h, const struct ppc_rj_session *s)
{
    if (h->have_session || s->roll >= PPC_REC_FULLS || s->cfilter >= PPC_CFILTER_COUNT) {
        return -1;
    }
    h->s = *s;
    h->s.live = s->live != 0;
    h->s.wireless = s->wireless != 0;
    text_in(h->s.iface, sizeof(h->s.iface), s->iface, sizeof(s->iface));
    text_in(h->s.version, sizeof(h->s.version), s->version, sizeof(s->version));
    h->have_session = 1;
    return 0;
}

static int feed_bucket(struct ppc_hist *h, const struct ppc_rj_bucket *r)
{
    struct bucket *b;
    unsigned i;

    if (r->index >= NB || r->index < h->nb) {
        return -1;
    }
    b = &h->b[r->index]; /* its blind_ms may be there already */
    b->bytes = r->bytes;
    b->frames = r->frames;
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        b->cls[i] = r->cls_bytes[i];
    }
    b->peak_bytes = r->peak_bytes;
    b->peak_frames = r->peak_frames;
    b->written = r->written;
    b->unwritten = r->unwritten;
    b->shed = r->shed;
    b->held = r->held;
    b->kdrop = r->kdrop;
    b->ifdrop = r->ifdrop;
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        b->findings[i] = r->findings[i];
    }
    b->flows_active = r->flows_active;
    b->flows_new = r->flows_new;
    b->flags = r->flags & RJB_ALL;
    b->have = 1;
    h->nb = r->index + 1u;
    h->buckets++;
    h->seen += r->frames; /* at most NB of them: 64 bits hold every sum here */
    h->shed += r->shed;
    h->held += r->held;
    h->lost += (uint64_t)r->kdrop + r->ifdrop;
    h->written += r->written;
    h->unwritten += r->unwritten;
    h->loss_unknown |= (r->flags & PPC_RJB_LOSS_UNKNOWN) != 0;
    h->known_ms = max32(h->known_ms, r->index * BMS + ((r->flags & PPC_RJB_SHORT) ? 0u : BMS));
    return 0;
}

static int feed_flows(struct ppc_hist *h, const struct ppc_rj_flows *r)
{
    struct minute *m;
    unsigned i;

    if (r->index >= PPC_HIST_MINUTES || r->index < h->nm || r->n > PPC_RJ_FLOWS) {
        return -1;
    }
    for (i = 0; i < r->n; i++) {
        if (r->f[i].alen != 4 && r->f[i].alen != 16) {
            return -1;
        }
    }
    m = &h->m[r->index];
    m->active = r->active;
    m->n = r->n;
    m->have = 1;
    for (i = 0; i < r->n; i++) {
        m->f[i] = r->f[i];
        if (r->f[i].alen == 4) {
            memset(m->f[i].a + 4, 0, 12); /* ends are compared whole */
            memset(m->f[i].b + 4, 0, 12);
        }
    }
    h->nm = r->index + 1u;
    return 0;
}

static unsigned id_hash(uint32_t id)
{
    return (unsigned)((id * 2654435761u) >> 22); /* 10 bits: ID_HASH */
}

static int same_event(const struct event *a, const struct event *b)
{
    return a->id == b->id && a->src == b->src && a->kind == b->kind && a->sev == b->sev &&
           memcmp(a->a, b->a, sizeof(a->a)) == 0 && memcmp(a->b, b->b, sizeof(a->b)) == 0 &&
           memcmp(a->mac, b->mac, sizeof(a->mac)) == 0 && memcmp(a->mac2, b->mac2, sizeof(a->mac2)) == 0;
}

/* The entry of an event as r says it, made when it is new: its place, NONE
 * without room. */
static unsigned event_of(struct ppc_hist *h, const struct ppc_rj_event *r, int *made)
{
    struct event x;
    unsigned k = id_hash(r->id);
    unsigned i;

    memset(&x, 0, sizeof(x));
    x.id = r->id;
    x.src = r->src;
    x.kind = r->kind;
    x.sev = r->sev;
    text_in(x.a, sizeof(x.a), r->a, sizeof(r->a));
    text_in(x.b, sizeof(x.b), r->b, sizeof(r->b));
    text_in(x.mac, sizeof(x.mac), r->mac, sizeof(r->mac));
    text_in(x.mac2, sizeof(x.mac2), r->mac2, sizeof(r->mac2));
    *made = 0;
    for (i = h->head[k]; i; i = h->e[i - 1u].next) {
        if (same_event(&x, &h->e[i - 1u])) {
            return i - 1u;
        }
    }
    if (h->ne >= PPC_HIST_IDS) {
        return NONE;
    }
    x.next = h->head[k];
    h->e[h->ne] = x;
    h->head[k] = (uint16_t)++h->ne;
    *made = 1;
    return h->ne - 1u;
}

/* An event or a mark at t_ms is not kept: counted, and where it was, so a
 * column of the timeline does not look quiet for it. */
static void let_go(struct ppc_hist *h, uint32_t t_ms, int warn, int mark)
{
    uint32_t i = min32(t_ms / BMS, NB - 1u);

    h->events_lost = add32(h->events_lost, 1);
    h->let[i].events = (uint16_t)(h->let[i].events + (h->let[i].events < UINT16_MAX));
    h->let[i].warns = warn ? inc8(h->let[i].warns) : h->let[i].warns;
    h->let[i].marks = mark ? inc8(h->let[i].marks) : h->let[i].marks;
}

/* Room for an occurrence: the oldest of events seen again go, an eighth of
 * the table at a time, so that a long recording does not move the whole of
 * it for each. There are always as many: an entry's first stays, and there
 * are four times as many occurrences as entries. */
static void evict(struct ppc_hist *h)
{
    uint32_t left = EVICT;
    uint32_t n = 0;
    uint32_t i;

    for (i = 0; i < h->no; i++) {
        if (left && h->o[i].again) {
            left--;
            let_go(h, h->o[i].t_ms, h->e[h->o[i].ev].sev == PPC_NS_WARN, 0);
        } else {
            h->o[n++] = h->o[i];
        }
    }
    h->no = n;
}

static int feed_event(struct ppc_hist *h, const struct ppc_rj_event *r)
{
    uint32_t at;
    unsigned ev;
    int made;

    if ((r->src != PPC_RJ_SRC_NET && r->src != PPC_RJ_SRC_PORT) || r->kind == 0 ||
        r->kind >= (r->src == PPC_RJ_SRC_NET ? (unsigned)PPC_NK_COUNT : (unsigned)PPC_PK_COUNT) || r->sev > PPC_NS_WARN ||
        r->t_ms >= PPC_HIST_MAX_MS || !mac_text_ok(r->mac) || !mac_text_ok(r->mac2)) {
        return -1;
    }
    h->known_ms = max32(h->known_ms, r->t_ms);
    ev = event_of(h, r, &made);
    if (ev == NONE) {
        let_go(h, r->t_ms, r->sev == PPC_NS_WARN, 0);
        return 0;
    }
    if (h->no >= PPC_HIST_EVENTS) {
        evict(h);
    }
    /* nearly always the last; NETWORK's and PORT's of one second may cross */
    for (at = h->no; at > 0 && h->o[at - 1u].t_ms > r->t_ms; at--) {
        h->o[at] = h->o[at - 1u];
    }
    h->o[at] = (struct occ){ .t_ms = r->t_ms, .first_ms = min32(r->first_ms, r->t_ms), .count = r->count, .seq = r->seq,
                             .seq2 = r->seq2, .ev = (uint16_t)ev, .again = !made };
    h->no++;
    return 0;
}

static void point_in(struct ppc_hist *h, struct point *v, uint32_t *n, uint32_t max, const struct point *p)
{
    uint32_t at;

    if (*n >= max) {
        if (v == h->mk) {
            let_go(h, v[0].t_ms, 0, 1);
        } else {
            h->events_lost = add32(h->events_lost, 1); /* a note: no column counts them */
        }
        memmove(v, v + 1, (max - 1u) * sizeof(*v));
        *n = max - 1u;
    }
    for (at = *n; at > 0 && v[at - 1u].t_ms > p->t_ms; at--) {
        v[at] = v[at - 1u];
    }
    v[at] = *p;
    (*n)++;
}

static int feed_mark(struct ppc_hist *h, const struct ppc_rj_mark *r)
{
    struct point p = { .t_ms = r->at_ms, .id = r->id };

    if (r->at_ms >= PPC_HIST_MAX_MS) {
        return -1;
    }
    h->known_ms = max32(h->known_ms, r->at_ms);
    point_in(h, h->mk, &h->nmk, PPC_HIST_MARKS, &p);
    return 0;
}

static uint32_t overlap(uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1)
{
    uint32_t lo = max32(a0, b0);
    uint32_t hi = min32(a1, b1);

    return hi > lo ? hi - lo : 0;
}

/* HOLD and counting only are one thing to a state: nothing is kept then.
 * The time they end is added to the buckets it lies in; up to where it was
 * added is kept, so no time counts twice and a journal of nothing but such
 * notes costs no more than its length. */
static void blind(struct ppc_hist *h, uint8_t *which, int on, uint32_t t_ms)
{
    int was = h->hold || h->shedding;
    uint32_t from;
    uint32_t i;

    *which = (uint8_t)on;
    if (!was && on) {
        h->blind_from = t_ms;
    }
    if (!was || h->hold || h->shedding) {
        return;
    }
    from = max32(h->blind_from, h->blind_done);
    if (t_ms <= from) {
        return;
    }
    for (i = from / BMS; i <= (t_ms - 1u) / BMS; i++) {
        h->b[i].blind_ms = (uint16_t)min32(h->b[i].blind_ms + overlap(from, t_ms, i * BMS, (i + 1u) * BMS), BMS);
    }
    h->blind_done = t_ms;
}

static int feed_note(struct ppc_hist *h, const struct ppc_rj_note_rec *r)
{
    struct point p = { .t_ms = r->t_ms, .value = r->value, .note = r->note };

    if (r->t_ms >= PPC_HIST_MAX_MS) {
        return -1;
    }
    switch (r->note) {
    case PPC_RJN_HOLD_ON:
        blind(h, &h->hold, 1, r->t_ms);
        break;
    case PPC_RJN_HOLD_OFF:
        blind(h, &h->hold, 0, r->t_ms);
        break;
    case PPC_RJN_SHED_ON:
        blind(h, &h->shedding, 1, r->t_ms);
        break;
    case PPC_RJN_SHED_OFF:
        blind(h, &h->shedding, 0, r->t_ms);
        break;
    case PPC_RJN_CLOCK_STEP:
    case PPC_RJN_UNWRITTEN:
    case PPC_RJN_PROTECT_FULL:
        break;
    default:
        return 0; /* LEAD, LOSS_UNKNOWN (the buckets say it), and a later version's */
    }
    h->known_ms = max32(h->known_ms, r->t_ms);
    point_in(h, h->nt, &h->nnt, PPC_HIST_NOTES, &p);
    return 0;
}

/* ---- segments ---------------------------------------------------------------------------- */

static int seg_ok(const struct ppc_rj_seg *r)
{
    return r->n > 0 && r->n <= 999999u && r->t0_ms < PPC_HIST_MAX_MS;
}

static int feed_open(struct ppc_hist *h, const struct ppc_rj_seg *r)
{
    if (!seg_ok(r) || r->n <= h->last_n || (h->nopen && r->n <= h->open[h->nopen - 1u].n)) {
        return -1;
    }
    if (h->nopen >= OPENS) {
        memmove(&h->open[0], &h->open[1], sizeof(h->open) - sizeof(h->open[0]));
        h->nopen = OPENS - 1u;
    }
    h->open[h->nopen].n = r->n;
    h->open[h->nopen].t0_ms = r->t0_ms;
    h->nopen++;
    return 0;
}

static int feed_close(struct ppc_hist *h, const struct ppc_rj_seg *r)
{
    struct ppc_rj_seg *s;
    uint32_t i;

    if (!seg_ok(r) || (r->packets && (r->t1_ms < r->t0_ms || r->t1_ms >= PPC_HIST_MAX_MS || r->last_seq < r->first_seq))) {
        return -1;
    }
    if (r->n <= h->last_n) {
        for (i = 0; i < h->ns && h->seg[i].n != r->n; i++) {
        }
        s = &h->seg[i];
        if (i == h->ns || s->first_seq != r->first_seq || s->last_seq != r->last_seq || s->packets != r->packets ||
            s->bytes != r->bytes) {
            return -1;
        }
        s->flags = r->flags; /* a mark made after it was closed protects it */
        return 0;
    }
    h->last_n = r->n;
    /* it and any before it are open no more */
    for (i = 0; i < h->nopen && h->open[i].n <= r->n; i++) {
    }
    memmove(&h->open[0], &h->open[i], (h->nopen - i) * sizeof(h->open[0]));
    h->nopen -= i;
    if (h->ns >= PPC_HIST_SEGS) {
        return -1; /* not said to be kept: it cannot be shown, and its time is SUMMARY ONLY */
    }
    s = &h->seg[h->ns++];
    *s = *r;
    if (s->packets) {
        /* Files follow one another. One whose packets say it began before
         * the last one ended (they were stamped across a step of the clock)
         * began where that ended: so it stays among the kept, and the files
         * of a journal cover the day once, not once each. */
        s->t0_ms = max32(s->t0_ms, h->last_ms);
        s->t1_ms = max32(s->t1_ms, s->t0_ms);
        h->last_ms = s->t1_ms;
        h->known_ms = max32(h->known_ms, s->t1_ms);
        for (i = s->t0_ms / BMS; i <= s->t1_ms / BMS; i++) {
            h->nkept[i]++;
        }
        if (s->flags & PPC_RJS_SALVAGED) {
            h->cut = s->t1_ms / BMS + 1u; /* one that another follows was whole */
        }
    }
    return 0;
}

static int feed_gone(struct ppc_hist *h, const struct ppc_rj_seg *r)
{
    uint32_t i;
    uint32_t k;

    for (i = 0; i < h->ns && h->seg[i].n != r->n; i++) {
    }
    if (i == h->ns) {
        return -1; /* never closed, or removed before */
    }
    if (h->seg[i].packets) { /* where it lay is what its close said */
        for (k = h->seg[i].t0_ms / BMS; k <= h->seg[i].t1_ms / BMS; k++) {
            h->nkept[k]--;
            h->gone[k] = 1;
        }
    }
    h->ns--;
    memmove(&h->seg[i], &h->seg[i + 1u], (h->ns - i) * sizeof(h->seg[0]));
    h->segs_gone = add32(h->segs_gone, 1);
    return 0;
}

static int feed_end(struct ppc_hist *h, const struct ppc_rj_end *r)
{
    if (h->have_end || r->why == PPC_REC_END_NONE || r->why >= PPC_REC_ENDS) {
        return -1;
    }
    h->end = *r;
    h->end.losses_known = r->losses_known != 0;
    h->have_end = 1;
    return 0;
}

static int feed_recovered(struct ppc_hist *h, const struct ppc_rj_recovered *r)
{
    if (h->have_rec) {
        return -1;
    }
    h->rec = *r;
    h->have_rec = 1;
    return 0;
}

void ppc_hist_feed(struct ppc_hist *h, const struct ppc_rj_rec *r)
{
    int shut;
    int rc;

    if (!h || !r) {
        return;
    }
    shut = !h->have_session || over(h);
    switch (r->type) {
    case PPC_RJ_SESSION:
        rc = feed_session(h, &r->u.session);
        break;
    case PPC_RJ_BUCKET:
        rc = shut ? -1 : feed_bucket(h, &r->u.bucket);
        break;
    case PPC_RJ_EVENT:
        rc = shut ? -1 : feed_event(h, &r->u.event);
        break;
    case PPC_RJ_FLOWS_T:
        rc = shut ? -1 : feed_flows(h, &r->u.flows);
        break;
    case PPC_RJ_MARK:
        rc = shut ? -1 : feed_mark(h, &r->u.mark);
        break;
    case PPC_RJ_NOTE:
        rc = shut ? -1 : feed_note(h, &r->u.note);
        break;
    case PPC_RJ_SEG_OPEN:
        rc = shut ? -1 : feed_open(h, &r->u.seg);
        break;
    case PPC_RJ_SEG_CLOSE:
        rc = h->have_session ? feed_close(h, &r->u.seg) : -1;
        break;
    case PPC_RJ_SEG_GONE:
        rc = h->have_session ? feed_gone(h, &r->u.seg) : -1;
        break;
    case PPC_RJ_END:
        rc = h->have_session ? feed_end(h, &r->u.end) : -1;
        break;
    case PPC_RJ_RECOVERED:
        rc = h->have_session ? feed_recovered(h, &r->u.recovered) : -1;
        break;
    default:
        rc = 0; /* a later version's: skipped, not bad */
        break;
    }
    if (rc != 0) {
        h->bad = add32(h->bad, 1);
    }
}

size_t ppc_hist_load(struct ppc_hist *h, const uint8_t *buf, size_t n, int *torn)
{
    struct ppc_rj_rec r;
    size_t at = PPC_RJ_HEAD_LEN;
    int k;

    if (torn) {
        *torn = 0;
    }
    if (!h || ppc_rj_head_ok(buf, n) != 0) {
        return 0;
    }
    while ((k = ppc_rj_get(buf + at, n - at, &r)) > 0) {
        ppc_hist_feed(h, &r);
        at += (size_t)k;
    }
    if (torn) {
        *torn = at < n;
    }
    return at;
}

/* ---- the states (RECORDER.md §5) --------------------------------------------------------- */

enum { T_NONE = 0, T_GONE, T_KEPT };

/* A segment opened and not closed takes the packets from its first on. While
 * the recording goes on it is being written: on the card. Once it is over it
 * is not known to be there, and is as one removed (a close that recovery
 * says after the end still makes it kept). */
static int unclosed(const struct ppc_hist *h, uint32_t i)
{
    return h->nopen && i >= h->open[0].t0_ms / BMS;
}

static int gone_at(const struct ppc_hist *h, uint32_t i)
{
    return h->gone[i] || (over(h) && unclosed(h, i));
}

/* Whose packets lie in bucket i: a kept or the open segment's, else a
 * removed one's, else nobody's. */
static unsigned touch(const struct ppc_hist *h, uint32_t i)
{
    if (h->nkept[i] || (!over(h) && unclosed(h, i))) {
        return T_KEPT;
    }
    return gone_at(h, i) ? T_GONE : T_NONE;
}

/* The nearest touched buckets on both sides of a quiet one, remembered
 * between questions that go forward in time, so a range costs its length. */
struct near {
    uint8_t lset;
    uint8_t rset;
    uint8_t l;
    uint8_t r;
    uint32_t l_at;               /* l is of the buckets before it */
    uint32_t r_from;             /* r is of the buckets after it */
    uint32_t r_at;               /* r's bucket, or NB */
};

static unsigned near_left(const struct ppc_hist *h, uint32_t i, struct near *nr)
{
    uint32_t k;

    if (nr->lset && nr->l_at <= i) {
        for (k = nr->l_at; k < i; k++) {
            unsigned t = touch(h, k);

            nr->l = t ? (uint8_t)t : nr->l;
        }
    } else {
        nr->l = T_NONE;
        for (k = i; k > 0 && nr->l == T_NONE; k--) {
            nr->l = (uint8_t)touch(h, k - 1u);
        }
    }
    nr->lset = 1;
    nr->l_at = i;
    return nr->l;
}

static unsigned near_right(const struct ppc_hist *h, uint32_t i, struct near *nr)
{
    uint32_t end = min32(dur_ms(h) / BMS + 1u, NB);
    uint32_t k;

    if (nr->rset && nr->r_from <= i && nr->r_at > i) {
        return nr->r;
    }
    nr->r = T_NONE;
    for (k = i + 1u; k < end && nr->r == T_NONE; k++) {
        nr->r = (uint8_t)touch(h, k);
    }
    nr->rset = 1;
    nr->r_from = i;
    nr->r_at = nr->r ? k - 1u : NB;
    return nr->r;
}

static uint32_t bucket_len(const struct ppc_hist *h, uint32_t i)
{
    uint32_t end = min32((i + 1u) * BMS, max32(dur_ms(h), i * BMS));

    return (h->b[i].flags & PPC_RJB_SHORT) || !h->b[i].have ? end - i * BMS : BMS;
}

/* On HOLD or counting only all through (but for EDGE_MS). */
static int blind_all(const struct ppc_hist *h, uint32_t i)
{
    uint32_t ms = h->b[i].blind_ms;
    uint32_t len = bucket_len(h, i);

    if (h->hold || h->shedding) { /* and still is */
        ms += overlap(max32(h->blind_from, h->blind_done), dur_ms(h), i * BMS, (i + 1u) * BMS);
    }
    return ms > 0 && ms >= len - min32(EDGE_MS, len / 2u);
}

/* What a bucket is, beyond its state, for a column that adds several up. */
#define W_OUT 0x01u              /* not of the recording: past its end */
#define W_CARD 0x02u             /* packets of it are on the card */
#define W_MISS 0x04u             /* packets came that are not */
#define W_QUIET 0x08u            /* watched, and nothing came */

static unsigned state_of(const struct ppc_hist *h, uint32_t i, struct near *nr, unsigned *what)
{
    const struct bucket *b;
    unsigned in;

    *what = 0;
    if (i >= NB || !h->have_session || i * BMS >= dur_ms(h) + (uint32_t)running(h)) {
        *what = W_OUT;
        return PPC_HS_NOT_RECORDED;
    }
    if (over(h) && i > 0 && i == h->nb && h->s.limit_s && (uint64_t)i * BMS >= (uint64_t)h->s.limit_s * 1000u) {
        i--; /* the limit is seen a moment late, and the recorder counts that moment in the last bucket */
    }
    b = &h->b[i];
    if (!b->have) {
        if (running(h) && i >= h->nb) { /* being filled: its counts come when it is full */
            if (blind_all(h, i)) {
                return PPC_HS_NOT_RECORDED;
            }
            *what = W_CARD;
            return PPC_HS_KEPT;
        }
        *what = W_MISS;
        if (touch(h, i) != T_KEPT) {
            return PPC_HS_NOT_RECORDED;
        }
        *what |= W_CARD; /* packets, and no count to hold them against */
        return PPC_HS_PARTLY;
    }
    if (b->frames == 0 && b->written == 0 && b->unwritten == 0) {
        unsigned l;
        unsigned r;

        if (blind_all(h, i)) {
            return PPC_HS_NOT_RECORDED;
        }
        *what = W_QUIET;
        l = touch(h, i);
        if (l == T_NONE) {
            l = near_left(h, i, nr);
            r = near_right(h, i, nr);
            l = l == T_KEPT || r == T_KEPT ? T_KEPT : max32(l, r);
        }
        return l == T_GONE ? PPC_HS_SUMMARY : PPC_HS_KEPT;
    }
    *what = W_MISS;
    if (b->written == 0) {
        return b->unwritten == 0 && (b->shed || b->held) ? PPC_HS_NOT_RECORDED : PPC_HS_SUMMARY;
    }
    in = touch(h, i);
    if (in == T_NONE && i + 1u < NB) {
        /* Written, and into no file that says it was there: the counters are
         * read once a second, so these came in the first moment of the next
         * bucket, with the file that begins in it. */
        in = touch(h, i + 1u);
    }
    if (in != T_KEPT) {
        return PPC_HS_SUMMARY;
    }
    if (gone_at(h, i) || b->unwritten || b->shed || b->held || i + 1u == h->cut) {
        *what |= W_CARD;
        return PPC_HS_PARTLY;
    }
    *what = W_CARD;
    return PPC_HS_KEPT;
}

unsigned ppc_hist_state_at(const struct ppc_hist *h, uint32_t t_ms)
{
    struct near nr = { 0 };
    unsigned what;

    return h && t_ms < PPC_HIST_MAX_MS && t_ms < dur_ms(h) + (uint32_t)running(h) ? state_of(h, t_ms / BMS, &nr, &what)
                                                                                  : (unsigned)PPC_HS_NOT_RECORDED;
}

int ppc_hist_bucket(const struct ppc_hist *h, uint32_t i, struct ppc_rj_bucket *out, unsigned *state, uint32_t *len_ms)
{
    const struct bucket *b;
    unsigned k;

    if (!h || i >= h->nb) {
        return -1;
    }
    b = &h->b[i];
    if (!b->have) {
        return 0;
    }
    if (out) {
        memset(out, 0, sizeof(*out));
        out->index = i;
        out->frames = b->frames;
        out->bytes = b->bytes;
        for (k = 0; k < PPC_CLASS_COUNT; k++) {
            out->cls_bytes[k] = b->cls[k];
        }
        out->peak_bytes = b->peak_bytes;
        out->peak_frames = b->peak_frames;
        out->written = b->written;
        out->unwritten = b->unwritten;
        out->shed = b->shed;
        out->held = b->held;
        out->kdrop = b->kdrop;
        out->ifdrop = b->ifdrop;
        for (k = 0; k < PPC_SIGNAL_COUNT; k++) {
            out->findings[k] = b->findings[k];
        }
        out->flows_active = b->flows_active;
        out->flows_new = b->flows_new;
        out->flags = b->flags;
    }
    if (state) {
        struct near nr = { 0 };
        unsigned what;

        *state = state_of(h, i, &nr, &what);
    }
    if (len_ms) {
        *len_ms = bucket_len(h, i);
    }
    return 1;
}

/* ---- what is known of the whole ---------------------------------------------------------- */

/* Since when packets are kept without a hole: from the newest segment back
 * while none is missing. What is kept before a hole is kept for a mark. */
static uint32_t kept_from(const struct ppc_hist *h)
{
    int open = h->nopen && !over(h);
    uint32_t from = open ? h->open[0].t0_ms : UINT32_MAX;
    uint32_t next = open ? h->open[0].n : 0;
    uint32_t i;

    for (i = h->ns; i > 0; i--) {
        const struct ppc_rj_seg *s = &h->seg[i - 1u];

        if (next && s->n + 1u != next) {
            break;
        }
        next = s->n;
        if (s->packets && !(s->flags & PPC_RJS_PROTECTED)) {
            from = s->t0_ms;
        }
    }
    return from;
}

void ppc_hist_info(const struct ppc_hist *h, struct ppc_hist_info *out)
{
    uint32_t i;

    memset(out, 0, sizeof(*out));
    out->kept_from_ms = UINT32_MAX;
    if (!h) {
        return;
    }
    out->s = h->s;
    out->end = h->end;
    out->rec = h->rec;
    out->have_session = h->have_session;
    out->have_end = h->have_end;
    out->have_recovered = h->have_rec;
    out->dur_ms = dur_ms(h);
    out->buckets = h->buckets;
    out->events = h->no;
    out->events_lost = h->events_lost;
    out->marks = h->nmk;
    out->segs = h->ns;
    out->segs_gone = h->segs_gone;
    for (i = 0; i < h->ns; i++) {
        out->bytes_kept = add64(out->bytes_kept, h->seg[i].bytes);
        out->packets_kept += h->seg[i].packets;
    }
    /* What was written the end knows best: an interrupted one counts what
     * the files hold, and what never reached them as not written. What was
     * seen was at least what the buckets say. */
    out->packets_written = h->have_end ? h->end.written : h->written;
    out->packets_unwritten = h->have_end ? h->end.unwritten : h->unwritten;
    out->seen = h->end.seen > h->seen ? h->end.seen : h->seen;
    out->shed = h->end.shed > h->shed ? h->end.shed : h->shed;
    out->held = h->end.held > h->held ? h->end.held : h->held;
    out->lost = add64(h->end.kdrop, h->end.ifdrop);
    out->lost = out->lost > h->lost ? out->lost : h->lost;
    out->losses_known = !h->loss_unknown && (!h->have_end || h->end.why == PPC_REC_END_INTERRUPTED || h->end.losses_known);
    out->kept_from_ms = kept_from(h);
    out->bad = h->bad;
}

uint32_t ppc_hist_segs(const struct ppc_hist *h, uint32_t from_ms, uint32_t to_ms, struct ppc_rj_seg *out, uint32_t max)
{
    uint32_t n = 0;
    uint32_t i;

    for (i = 0; h && i < h->ns; i++) {
        const struct ppc_rj_seg *s = &h->seg[i];

        if (s->packets && s->t0_ms < to_ms && s->t1_ms >= from_ms) {
            if (n < max) {
                out[n] = *s;
            }
            n++;
        }
    }
    return n;
}

/* ---- the timeline ------------------------------------------------------------------------ */

static void col_add(struct ppc_evt_hist_col *c, const struct bucket *b)
{
    unsigned i;

    c->frames = add32(c->frames, b->frames);
    c->bytes = add64(c->bytes, b->bytes);
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        c->cls_bytes[i] += b->cls[i];
    }
    c->peak_bps = max32(c->peak_bps, b->peak_bytes > UINT32_MAX / 8u ? UINT32_MAX : b->peak_bytes * 8u);
    c->lost = add32(c->lost, (uint64_t)b->kdrop + b->ifdrop + b->shed + b->held);
    c->unwritten = add32(c->unwritten, b->unwritten);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        c->findings = add32(c->findings, b->findings[i]);
    }
    c->flags |= b->flags;
}

/* A column's state is about the packets that came in it: all on the card,
 * some, or none; of quiet buckets alone theirs, and of time that is not the
 * recording's nothing. */
static unsigned col_state(unsigned what, unsigned states, unsigned quiet)
{
    if (what & W_CARD) {
        return (what & W_MISS) ? PPC_HS_PARTLY : PPC_HS_KEPT;
    }
    if (states & (1u << PPC_HS_SUMMARY)) {
        return PPC_HS_SUMMARY;
    }
    return (what & W_QUIET) && !(what & W_MISS) ? quiet : (unsigned)PPC_HS_NOT_RECORDED;
}

/* The first occurrence, mark or note at or after t. */
#define LOWER(name, type)                                                                                              \
    static uint32_t name(const type *v, uint32_t n, uint32_t t)                                                        \
    {                                                                                                                  \
        uint32_t lo = 0;                                                                                               \
                                                                                                                       \
        while (n > 0) {                                                                                                \
            uint32_t half = n / 2u;                                                                                    \
                                                                                                                       \
            if (v[lo + half].t_ms < t) {                                                                               \
                lo += half + 1u;                                                                                       \
                n -= half + 1u;                                                                                        \
            } else {                                                                                                   \
                n = half;                                                                                              \
            }                                                                                                          \
        }                                                                                                              \
        return lo;                                                                                                     \
    }
LOWER(occ_from, struct occ)
LOWER(point_from, struct point)

uint32_t ppc_hist_cols(const struct ppc_hist *h, uint32_t *from_ms, uint32_t *to_ms, uint32_t cols,
                       struct ppc_evt_hist_col *out)
{
    uint32_t b0 = min32(*from_ms / BMS, NB);
    uint32_t b1 = min32(*to_ms / BMS + (*to_ms % BMS != 0), NB);
    uint32_t nb = b1 > b0 ? b1 - b0 : 0;
    uint64_t span = (uint64_t)nb * BMS;
    struct near nr = { 0 };
    uint32_t i;
    uint32_t c;

    *from_ms = b0 * BMS;
    *to_ms = (b0 + nb) * BMS;
    if (!h || nb == 0 || cols == 0) {
        return 0;
    }
    cols = min32(cols, PPC_HIST_COLS);
    memset(out, 0, cols * sizeof(*out));
    for (c = 0; c < cols; c++) {
        /* the buckets that start in [c, c + 1) columns: a bucket is in one
         * column only, whatever the numbers divide to */
        uint32_t k0 = (c * nb + cols - 1u) / cols;
        uint32_t k1 = ((c + 1u) * nb + cols - 1u) / cols;
        unsigned what = 0;
        unsigned states = 0;
        unsigned quiet = PPC_HS_SUMMARY;

        out[c].i = c;
        if (k0 == k1) {
            k0--; /* none: it lies in the one before */
            out[c].flags = PPC_HCF_REPEAT;
        }
        for (i = b0 + k0; i < b0 + k1; i++) {
            unsigned w;
            unsigned s = state_of(h, i, &nr, &w);

            col_add(&out[c], &h->b[i]);
            if (!(out[c].flags & PPC_HCF_REPEAT)) {
                out[c].events = add32(out[c].events, h->let[i].events);
                out[c].warns = (uint8_t)min32((uint32_t)out[c].warns + h->let[i].warns, UINT8_MAX);
                out[c].marks = (uint8_t)min32((uint32_t)out[c].marks + h->let[i].marks, UINT8_MAX);
            }
            what |= w;
            if (w & W_QUIET) {
                quiet = s == PPC_HS_KEPT ? s : quiet;
            } else {
                states |= 1u << s;
            }
        }
        out[c].state = (uint8_t)col_state(what, states, quiet);
    }
    for (i = occ_from(h->o, h->no, *from_ms); i < h->no && h->o[i].t_ms < *to_ms; i++) {
        struct ppc_evt_hist_col *x = &out[(uint64_t)(h->o[i].t_ms - *from_ms) * cols / span];

        x->events++;
        x->warns = h->e[h->o[i].ev].sev == PPC_NS_WARN ? inc8(x->warns) : x->warns;
    }
    for (i = point_from(h->mk, h->nmk, *from_ms); i < h->nmk && h->mk[i].t_ms < *to_ms; i++) {
        struct ppc_evt_hist_col *x = &out[(uint64_t)(h->mk[i].t_ms - *from_ms) * cols / span];

        x->events++;
        x->marks = inc8(x->marks);
    }
    return cols;
}

/* ---- what happened ----------------------------------------------------------------------- */

uint32_t ppc_hist_events(const struct ppc_hist *h, uint32_t from_ms, uint32_t to_ms, uint32_t skip,
                         struct ppc_evt_hist_evt *out, uint32_t max, uint32_t *total)
{
    struct near nr = { 0 };
    uint32_t o;
    uint32_t o1;
    uint32_t m;
    uint32_t m1;
    uint32_t t;
    uint32_t t1;
    uint32_t all;
    uint32_t n = 0;
    uint32_t k;

    if (total) {
        *total = 0;
    }
    if (!h || to_ms <= from_ms) {
        return 0;
    }
    o = occ_from(h->o, h->no, from_ms);
    o1 = occ_from(h->o, h->no, to_ms);
    m = point_from(h->mk, h->nmk, from_ms);
    m1 = point_from(h->mk, h->nmk, to_ms);
    t = point_from(h->nt, h->nnt, from_ms);
    t1 = point_from(h->nt, h->nnt, to_ms);
    all = (o1 - o) + (m1 - m) + (t1 - t);
    if (total) {
        *total = all;
    }
    /* three lists, each in time order, as one; at the same moment events
     * first, then marks, then notes */
    for (k = 0; k < all && n < max; k++) {
        uint32_t to = o < o1 ? h->o[o].t_ms : UINT32_MAX;
        uint32_t tm = m < m1 ? h->mk[m].t_ms : UINT32_MAX;
        uint32_t tn = t < t1 ? h->nt[t].t_ms : UINT32_MAX;
        unsigned which = to <= tm && to <= tn ? PPC_HW_EVENT : tm <= tn ? PPC_HW_MARK : PPC_HW_NOTE;
        struct ppc_evt_hist_evt *x = &out[n];
        unsigned what;

        if (k >= skip) {
            memset(x, 0, sizeof(*x));
            x->i = k;
            x->what = (uint8_t)which;
        }
        if (which == PPC_HW_EVENT) {
            const struct occ *q = &h->o[o++];
            const struct event *e = &h->e[q->ev];

            if (k < skip) {
                continue;
            }
            x->src = e->src;
            x->kind = e->kind;
            x->sev = e->sev;
            x->id = e->id;
            x->t_ms = q->t_ms;
            x->first_ms = q->first_ms;
            x->count = q->count;
            x->seq = q->seq;
            x->seq2 = q->seq2;
            memcpy(x->a, e->a, sizeof(x->a));
            memcpy(x->b, e->b, sizeof(x->b));
            memcpy(x->mac, e->mac, sizeof(x->mac));
            memcpy(x->mac2, e->mac2, sizeof(x->mac2));
        } else {
            const struct point *p = which == PPC_HW_MARK ? &h->mk[m++] : &h->nt[t++];

            if (k < skip) {
                continue;
            }
            x->kind = p->note;
            x->sev = p->note == PPC_RJN_UNWRITTEN || p->note == PPC_RJN_SHED_ON || p->note == PPC_RJN_PROTECT_FULL
                         ? PPC_NS_WARN
                         : PPC_NS_NOTE;
            x->id = p->id;
            x->t_ms = p->t_ms;
            x->first_ms = p->t_ms;
            x->count = 1;
            x->value = p->value;
        }
        x->state = (uint8_t)state_of(h, x->t_ms / BMS, &nr, &what);
        n++;
    }
    return n;
}

/* ---- the busiest flows ------------------------------------------------------------------- */

static void sift(uint64_t *v, uint32_t at, uint32_t n)
{
    uint64_t x = v[at];

    while (2u * at + 1u < n) {
        uint32_t kid = 2u * at + 1u;

        if (kid + 1u < n && v[kid + 1u] > v[kid]) {
            kid++;
        }
        if (v[kid] <= x) {
            break;
        }
        v[at] = v[kid];
        at = kid;
    }
    v[at] = x;
}

/* A heap sort: in place, and no order of a journal makes it slow. */
static void sort64(uint64_t *v, uint32_t n)
{
    uint32_t i;

    for (i = n / 2u; i > 0; i--) {
        sift(v, i - 1u, n);
    }
    for (i = n; i > 1; i--) {
        uint64_t t = v[0];

        v[0] = v[i - 1u];
        v[i - 1u] = t;
        sift(v, 0, i - 1u);
    }
}

static int same_flow(const struct ppc_rj_flow *a, const struct ppc_rj_flow *b)
{
    return a->id == b->id && a->l4 == b->l4 && a->alen == b->alen && a->a_port == b->a_port && a->b_port == b->b_port &&
           memcmp(a->a, b->a, sizeof(a->a)) == 0 && memcmp(a->b, b->b, sizeof(a->b)) == 0;
}

uint32_t ppc_hist_flows(const struct ppc_hist *h, uint32_t from_ms, uint32_t to_ms, struct ppc_evt_hist_flow *out,
                        uint32_t max, uint32_t *minutes)
{
    uint32_t m0 = from_ms / PPC_RJ_FLOWS_MS + (from_ms % PPC_RJ_FLOWS_MS != 0);
    uint32_t m1 = to_ms / PPC_RJ_FLOWS_MS + (to_ms % PPC_RJ_FLOWS_MS != 0);
    uint32_t read = 0;
    uint32_t got = 0;
    uint32_t n = 0;
    uint32_t i;
    uint32_t j;

    if (minutes) {
        *minutes = 0;
    }
    if (!h || to_ms <= from_ms) {
        return 0;
    }
    if (m0 >= m1) {
        m0 = from_ms / PPC_RJ_FLOWS_MS; /* none starts in it: the one it lies in */
        m1 = m0 + 1u;
    }
    m1 = min32(m1, h->nm);
    for (i = m0; i < m1; i++) {
        read += h->m[i].have;
        for (j = 0; j < h->m[i].n; j++) {
            h->order[n++] = (uint64_t)h->m[i].f[j].id << 32 | (i * PPC_RJ_FLOWS + j);
        }
    }
    if (minutes) {
        *minutes = read;
    }
    sort64(h->order, n);
    /* a flow's minutes now stand together, oldest first */
    for (i = 0; i < n && max > 0; i = j) {
        uint32_t slot = (uint32_t)h->order[i];
        const struct ppc_rj_flow *f = &h->m[slot / PPC_RJ_FLOWS].f[slot % PPC_RJ_FLOWS];
        struct ppc_evt_hist_flow x = { .req = slot, .id = f->id };
        uint32_t last = UINT32_MAX;
        uint32_t at;

        for (j = i; j < n; j++) {
            uint32_t s = (uint32_t)h->order[j];
            const struct ppc_rj_flow *g = &h->m[s / PPC_RJ_FLOWS].f[s % PPC_RJ_FLOWS];

            if (!same_flow(f, g)) {
                break; /* one id, other ends: never one flow's bytes on another's */
            }
            x.bytes_ab += g->bytes_ab;
            x.bytes_ba += g->bytes_ba;
            x.packets = add32(x.packets, g->packets);
            x.minutes += s / PPC_RJ_FLOWS != last;
            last = s / PPC_RJ_FLOWS;
        }
        for (at = got; at > 0 && out[at - 1u].bytes_ab + out[at - 1u].bytes_ba < x.bytes_ab + x.bytes_ba; at--) {
        }
        if (at >= max) {
            continue;
        }
        got = min32(got + 1u, max);
        memmove(&out[at + 1u], &out[at], (got - 1u - at) * sizeof(*out));
        out[at] = x;
    }
    for (i = 0; i < got; i++) {
        uint32_t slot = out[i].req;
        const struct ppc_rj_flow *f = &h->m[slot / PPC_RJ_FLOWS].f[slot % PPC_RJ_FLOWS];

        out[i].req = 0;
        out[i].l4 = f->l4;
        out[i].ipv6 = f->alen == 16;
        out[i].service = (uint8_t)ppc_flow_service_of(f->l4, f->a_port, f->b_port);
        out[i].a_port = f->a_port;
        out[i].b_port = f->b_port;
        ppc_format_addr(out[i].a, sizeof(out[i].a), f->a, f->alen);
        ppc_format_addr(out[i].b, sizeof(out[i].b), f->b, f->alen);
    }
    return got;
}
