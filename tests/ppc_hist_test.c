/*
 * The history of a recording (core/pocketpcap/ppc_hist.h) and the helper's
 * answers from it (ppc_hist_answer.h); docs/apps/packetshark/RECORDER.md §5.
 *
 * Recordings are made here second by second (struct sim): what came, what
 * became of it and which file took it, and beside that the journal records a
 * recorder would write of it. The history sees the records alone; the model
 * it is held against counts the seconds themselves, so a state is compared
 * with what is really left of a moment and not with another reading of the
 * journal.
 *
 * What is checked:
 *   - the states one by one: kept, removed, across both, not written, HOLD
 *     and counting only for all or part, quiet, after an interruption, the
 *     bucket being filled;
 *   - a full day, one that keeps the newest, an interrupted one, quiet
 *     hours, and many small ones at random: columns, events, flows, files
 *     and figures equal the model's over random stretches, and the columns
 *     add up to the stretch whatever their number;
 *   - a history fed while it runs answers as one loaded from the journal;
 *   - what does not fit is counted, and what goes first;
 *   - hostile sequences: indexes past the arrays, segments out of order, a
 *     removal without its close, two sessions, an end in the middle, figures
 *     at their limits, random records;
 *   - the answers' lines: they parse back, are bounded, and stop when asked.
 * It ends with what a day costs on this host.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_hist.h"
#include "pocketpcap/ppc_hist_answer.h"
#include "pocketpcap/ppc_rjournal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

static uint64_t rng = 0x9e3779b97f4a7c15ull;

static uint32_t rnd(uint32_t n)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return n ? (uint32_t)(rng >> 20) % n : 0;
}

static int chance(uint32_t per_mille)
{
    return rnd(1000) < per_mille;
}

/* ---- records ------------------------------------------------------------------------------ */

struct vec {
    struct ppc_rj_rec *r;
    uint32_t n;
    uint32_t cap;
};

static struct ppc_rj_rec *add(struct vec *v, unsigned type)
{
    if (v->n == v->cap) {
        v->cap = v->cap ? v->cap * 2u : 1024u;
        v->r = realloc(v->r, v->cap * sizeof(*v->r));
        if (!v->r) {
            abort();
        }
    }
    memset(&v->r[v->n], 0, sizeof(v->r[0]));
    v->r[v->n].type = (uint8_t)type;
    return &v->r[v->n++];
}

static void feed_all(struct ppc_hist *h, const struct vec *v)
{
    uint32_t i;

    for (i = 0; i < v->n; i++) {
        ppc_hist_feed(h, &v->r[i]);
    }
}

/* The records as a journal's bytes. */
static uint8_t *bytes_of(const struct vec *v, size_t *len)
{
    size_t cap = PPC_RJ_HEAD_LEN + (size_t)v->n * PPC_RJ_REC_MAX;
    uint8_t *b = malloc(cap);
    size_t at;
    uint32_t i;

    if (!b) {
        abort();
    }
    at = (size_t)ppc_rj_head(b, cap);
    for (i = 0; i < v->n; i++) {
        int k = ppc_rj_put(b + at, cap - at, &v->r[i]);

        if (k < 0) {
            printf("FAIL record %u of type %u is not a journal's\n", (unsigned)i, v->r[i].type);
            failed++;
            break;
        }
        at += (size_t)k;
    }
    *len = at;
    return b;
}

/* ---- a recording, second by second ------------------------------------------------------- */

enum { F_WRITTEN = 0, F_UNWRITTEN, F_SHED, F_HELD };
enum { END_DONE = 0, END_CUT, END_RUNNING };

#define SMAX 86520u
#define FLOW_POOL 60u
#define EV_POOL 24u

struct sec {
    uint32_t frames;
    uint32_t bytes;
    uint32_t seg;    /* the file that took them; 0 none */
    uint32_t first;  /* ms into the second of its first and last packet */
    uint32_t last;
    uint8_t cls;
    uint8_t fate;
    uint8_t blind;   /* on HOLD or counting only */
    uint8_t lost;    /* written, and cut off by the interruption */
};

struct sfile {
    struct ppc_rj_seg s;
    uint8_t closed;
    uint8_t gone;
    uint8_t said;    /* its close is in the journal */
};

struct simcfg {
    uint32_t dur_ms;
    uint32_t quiet;       /* per mille of the seconds in a quiet spell begin one */
    uint32_t frames;      /* a second, at most */
    uint32_t seg_s;       /* a file, at most */
    uint32_t keep;        /* files kept; 0 all of them */
    uint32_t hold, shed, behind; /* per 100,000 a second that one begins */
    uint32_t events;      /* per mille a second */
    uint32_t marks;       /* per 100,000 a second */
    int end;
    int late;             /* a file's close is told after the next one opened */
};

struct sim {
    struct simcfg c;
    struct sec *s;
    uint32_t ns;          /* seconds that ran */
    struct sfile f[4096];
    uint32_t nf;
    struct vec v;
    uint32_t nb;          /* buckets journaled */
    uint32_t dur;         /* as the journal tells it */
    uint32_t now;
    uint32_t cut_bucket;  /* where a salvaged file ends; UINT32_MAX none */
    struct ppc_rj_flow pool[FLOW_POOL];
    struct ppc_rj_event ev[EV_POOL];
    uint32_t mark[PPC_HIST_MARKS];
    uint32_t nmark;
};

static int near_mark(const struct sim *m, const struct ppc_rj_seg *s)
{
    uint32_t i;

    for (i = 0; i < m->nmark; i++) {
        if (s->t0_ms < m->mark[i] + 60000u && s->t1_ms + 60000u > m->mark[i]) {
            return 1;
        }
    }
    return 0;
}

static void say_close(struct sim *m, uint32_t k)
{
    struct sfile *f = &m->f[k];

    if (!f->said) {
        f->said = 1;
        f->s.flags = near_mark(m, &f->s) ? PPC_RJS_PROTECTED : 0;
        add(&m->v, PPC_RJ_SEG_CLOSE)->u.seg = f->s;
    }
}

static void seg_close(struct sim *m)
{
    struct sfile *f = &m->f[m->nf - 1u];

    f->closed = 1;
    if (!m->c.late) {
        say_close(m, m->nf - 1u);
    }
}

/* KEEP THE NEWEST: the oldest that no mark keeps. */
static void roll(struct sim *m)
{
    uint32_t kept = 0;
    uint32_t i;

    for (i = 0; i < m->nf; i++) {
        kept += m->f[i].said && !m->f[i].gone;
    }
    for (i = 0; i < m->nf && m->c.keep && kept > m->c.keep; i++) {
        if (m->f[i].said && !m->f[i].gone && !near_mark(m, &m->f[i].s)) {
            m->f[i].gone = 1;
            add(&m->v, PPC_RJ_SEG_GONE)->u.seg = m->f[i].s;
            kept--;
        }
    }
}

static void bucket_of(const struct sim *m, uint32_t i, struct ppc_rj_bucket *b)
{
    uint32_t t;

    memset(b, 0, sizeof(*b));
    b->index = i;
    for (t = i * 10u; t < (i + 1u) * 10u && t < m->ns; t++) {
        const struct sec *s = &m->s[t];

        b->frames += s->frames;
        b->bytes += s->bytes;
        b->cls_bytes[s->cls] += s->bytes;
        b->peak_bytes = s->bytes > b->peak_bytes ? s->bytes : b->peak_bytes;
        b->peak_frames = s->frames > b->peak_frames ? s->frames : b->peak_frames;
        b->written += s->fate == F_WRITTEN ? s->frames : 0;
        b->unwritten += s->fate == F_UNWRITTEN ? s->frames : 0;
        b->shed += s->fate == F_SHED ? s->frames : 0;
        b->held += s->fate == F_HELD ? s->frames : 0;
        b->kdrop += s->frames / 50u;
        b->findings[s->cls % PPC_SIGNAL_COUNT] = (uint16_t)(b->findings[s->cls % PPC_SIGNAL_COUNT] + s->frames / 20u);
        b->flags |= s->blind ? (s->fate == F_SHED ? PPC_RJB_SHED : PPC_RJB_HOLD) : 0;
        b->flags |= s->fate == F_UNWRITTEN && s->frames ? PPC_RJB_UNWRITTEN : 0;
    }
    b->flows_active = (uint16_t)(b->frames % 97u);
    if ((uint64_t)(i + 1u) * 10000u > m->c.dur_ms) {
        b->flags |= PPC_RJB_SHORT;
    }
}

static void minute_of(struct sim *m, uint32_t i)
{
    struct ppc_rj_flows *f = &add(&m->v, PPC_RJ_FLOWS_T)->u.flows;
    uint32_t at = rnd(FLOW_POOL);
    uint32_t k;

    f->index = i;
    f->active = rnd(500);
    f->n = (uint8_t)rnd(PPC_RJ_FLOWS + 1u);
    for (k = 0; k < f->n; k++) {
        f->f[k] = m->pool[(at + k * 7u) % FLOW_POOL];
        f->f[k].bytes_ab = rnd(1000000);
        f->f[k].bytes_ba = rnd(1000000);
        f->f[k].packets = 1u + rnd(5000);
    }
}

static void note(struct sim *m, unsigned what, uint32_t t_ms, int64_t value)
{
    struct ppc_rj_note_rec *r = &add(&m->v, PPC_RJ_NOTE)->u.note;

    r->note = (uint8_t)what;
    r->t_ms = t_ms;
    r->value = value;
}

static void session(struct vec *v)
{
    struct ppc_rj_session *s = &add(v, PPC_RJ_SESSION)->u.session;

    s->start_wall_ns = 1797408900ull * 1000000000ull; /* 2026-12-16T08:15:00Z */
    s->budget = 1u << 30;
    s->limit_s = 86400;
    s->proto = PPC_PROTO_VERSION;
    s->roll = PPC_REC_ROLL;
    s->live = 1;
    snprintf(s->iface, sizeof(s->iface), "eth0");
    snprintf(s->version, sizeof(s->version), "0.6.0");
}

static void pools(struct sim *m)
{
    uint32_t i;

    for (i = 0; i < FLOW_POOL; i++) {
        struct ppc_rj_flow *f = &m->pool[i];
        uint8_t a = (uint8_t)(i + 1u);

        f->id = 100u + i * 3u;
        f->l4 = i % 5u == 0 ? 17 : 6;
        f->alen = i % 4u == 0 ? 16 : 4;
        f->a[0] = f->alen == 4 ? 192 : 0xfe;
        f->a[1] = f->alen == 4 ? 0 : 0x80;
        f->a[2] = f->alen == 4 ? 2 : 0;
        f->a[f->alen - 1u] = a;
        f->b[0] = 198;
        f->b[1] = 51;
        f->b[f->alen - 1u] = (uint8_t)(a + 100u);
        f->a_port = (uint16_t)(40000u + i);
        f->b_port = i % 5u == 0 ? 53 : 443;
    }
    for (i = 0; i < EV_POOL; i++) {
        struct ppc_rj_event *e = &m->ev[i];

        e->id = i + 1u;
        e->src = i & 1u ? PPC_RJ_SRC_PORT : PPC_RJ_SRC_NET;
        e->kind = (uint8_t)(1u + i % (PPC_NK_COUNT - 1u));
        e->sev = i % 3u == 0 ? PPC_NS_WARN : PPC_NS_NOTE;
        snprintf(e->a, sizeof(e->a), "192.0.2.%u", (unsigned)i);
        snprintf(e->mac, sizeof(e->mac), "02:00:5e:10:00:%02x", (unsigned)i);
    }
}

/* The recording c asks for: its seconds, and the journal of them. */
static void simulate(struct sim *m, const struct simcfg *c)
{
    struct sec *sec = m->s;
    struct ppc_rj_rec *vr = m->v.r;
    uint32_t vcap = m->v.cap;
    uint32_t t;
    uint32_t seq = 0;
    uint32_t left = 0;      /* seconds the present spell goes on, and its kind */
    unsigned spell = F_WRITTEN;
    int quiet = 0;
    uint32_t qleft = 0;
    uint32_t gap = 0;
    uint32_t secs = (c->dur_ms + 999u) / 1000u;

    memset(m, 0, sizeof(*m));
    m->s = sec;
    m->v.r = vr;
    m->v.cap = vcap;
    m->c = *c;
    m->cut_bucket = UINT32_MAX;
    memset(m->s, 0, (size_t)SMAX * sizeof(*m->s));
    pools(m);
    session(&m->v);
    for (t = 0; t < secs; t++) {
        struct sec *s = &m->s[t];
        uint32_t ms = t * 1000u;
        uint32_t end = c->dur_ms - ms < 1000u ? c->dur_ms - ms : 1000u;
        struct ppc_rj_bucket b;

        m->ns = t;
        if (t && t % 10u == 0) {
            bucket_of(m, t / 10u - 1u, &b);
            add(&m->v, PPC_RJ_BUCKET)->u.bucket = b;
            m->nb = t / 10u;
        }
        if (t && t % 60u == 0) {
            minute_of(m, t / 60u - 1u);
        }
        if (left == 0 || --left == 0) {
            if (spell == F_HELD || spell == F_SHED) {
                note(m, spell == F_HELD ? PPC_RJN_HOLD_OFF : PPC_RJN_SHED_OFF, ms, 0);
            } else if (spell == F_UNWRITTEN && gap) {
                note(m, PPC_RJN_UNWRITTEN, ms, gap);
                gap = 0;
            }
            spell = rnd(100000) < c->hold     ? F_HELD
                    : rnd(100000) < c->shed   ? F_SHED
                    : rnd(100000) < c->behind ? F_UNWRITTEN
                                              : F_WRITTEN;
            left = spell == F_WRITTEN ? 0 : 1u + rnd(spell == F_HELD ? 90 : 15);
            if (spell == F_HELD || spell == F_SHED) {
                note(m, spell == F_HELD ? PPC_RJN_HOLD_ON : PPC_RJN_SHED_ON, ms, 0);
            }
        }
        if (qleft == 0 || --qleft == 0) {
            quiet = chance(c->quiet);
            qleft = quiet ? 5u + rnd(300) : 1u + rnd(60);
        }
        s->fate = (uint8_t)spell;
        s->blind = spell == F_HELD || spell == F_SHED;
        s->cls = (uint8_t)rnd(PPC_CLASS_COUNT);
        s->frames = quiet ? 0 : rnd(c->frames + 1u);
        s->bytes = s->frames * (60u + rnd(1400));
        s->first = rnd(end);
        s->last = s->first + rnd(end - s->first);
        if (s->frames && spell == F_WRITTEN) {
            struct sfile *f = m->nf ? &m->f[m->nf - 1u] : NULL;

            if (f && !f->closed && ms - f->s.t0_ms / 1000u * 1000u >= c->seg_s * 1000u) {
                seg_close(m);
            }
            if (!f || f->closed) {
                f = &m->f[m->nf++];
                f->s.n = m->nf;
                f->s.t0_ms = ms + s->first;
                f->s.first_seq = seq + 1u;
                add(&m->v, PPC_RJ_SEG_OPEN)->u.seg = f->s;
                if (m->nf > 1) {
                    say_close(m, m->nf - 2u);
                }
                roll(m);
            }
            s->seg = m->nf;
            f->s.t1_ms = ms + s->last;
            f->s.packets += s->frames;
            f->s.bytes += s->bytes;
            f->s.last_seq = seq + s->frames;
        }
        gap += spell == F_UNWRITTEN ? s->frames : 0;
        seq += s->fate <= F_UNWRITTEN ? s->frames : 0;
        if (chance(c->events)) {
            struct ppc_rj_event *e = &m->ev[rnd(EV_POOL)];
            uint32_t at = ms + s->last;

            if (!e->count++) {
                e->first_ms = at;
            }
            e->t_ms = at;
            e->seq = seq;
            add(&m->v, PPC_RJ_EVENT)->u.event = *e;
        }
        if (rnd(100000) < c->marks && m->nmark < PPC_HIST_MARKS) {
            struct ppc_rj_mark *k = &add(&m->v, PPC_RJ_MARK)->u.mark;
            uint32_t i;

            k->id = m->nmark + 1u;
            k->at_ms = ms + rnd(end);
            m->mark[m->nmark++] = k->at_ms;
            /* files closed before it are protected from now on */
            for (i = 0; i < m->nf; i++) {
                struct sfile *f = &m->f[i];

                if (f->said && !f->gone && !(f->s.flags & PPC_RJS_PROTECTED) && near_mark(m, &f->s)) {
                    f->s.flags |= PPC_RJS_PROTECTED;
                    add(&m->v, PPC_RJ_SEG_CLOSE)->u.seg = f->s;
                }
            }
        }
    }
    m->ns = secs;
    m->now = c->dur_ms;
    if (c->end == END_DONE) {
        struct ppc_rj_end *e;
        struct ppc_rj_bucket b;
        uint32_t i;

        bucket_of(m, (secs - 1u) / 10u, &b);
        add(&m->v, PPC_RJ_BUCKET)->u.bucket = b;
        m->nb = b.index + 1u;
        minute_of(m, (secs - 1u) / 60u);
        if (m->nf) {
            m->f[m->nf - 1u].closed = 1;
            say_close(m, m->nf - 1u);
            roll(m);
        }
        e = &add(&m->v, PPC_RJ_END)->u.end;
        e->t_ms = c->dur_ms;
        e->why = PPC_REC_END_USER;
        e->losses_known = 1;
        for (i = 0; i < secs; i++) {
            e->seen += m->s[i].frames;
            e->kdrop += m->s[i].frames / 50u;
            *(m->s[i].fate == F_SHED ? &e->shed : m->s[i].fate == F_HELD ? &e->held : &e->stored) += m->s[i].frames;
            *(m->s[i].fate == F_WRITTEN ? &e->written : &e->unwritten) += m->s[i].fate <= F_UNWRITTEN ? m->s[i].frames : 0;
        }
    } else if (c->end == END_CUT) {
        /* A power cut: the journal stands to a record after its last word of
         * a file, the open file to a second before that; then recovery. */
        struct sfile *f = m->nf ? &m->f[m->nf - 1u] : NULL;
        struct ppc_rj_recovered *r;
        uint32_t keep = m->v.n;
        uint32_t hold = secs > 12u ? secs - rnd(12) : secs;
        uint32_t i;

        if (m->nf > 1) {
            say_close(m, m->nf - 2u);
            keep = m->v.n;
        }
        while (keep > 1 && m->v.n - keep < 3 && m->v.r[keep - 1u].type != PPC_RJ_SEG_OPEN &&
               m->v.r[keep - 1u].type != PPC_RJ_SEG_CLOSE && m->v.r[keep - 1u].type != PPC_RJ_SEG_GONE) {
            keep--;
        }
        m->v.n = keep;
        for (i = 0, m->nb = 0; i < keep; i++) {
            m->nb = m->v.r[i].type == PPC_RJ_BUCKET ? m->v.r[i].u.bucket.index + 1u : m->nb;
        }
        if (f && !f->closed) {
            f->s.packets = 0;
            f->s.bytes = 0;
            f->s.last_seq = f->s.first_seq - 1u;
            for (i = 0; i < secs; i++) {
                if (m->s[i].seg != m->nf) {
                    continue;
                }
                if (i >= hold) {
                    m->s[i].lost = 1;
                    continue;
                }
                f->s.packets += m->s[i].frames;
                f->s.last_seq += m->s[i].frames;
                f->s.bytes += m->s[i].bytes;
                f->s.t1_ms = i * 1000u + m->s[i].last;
            }
            f->closed = 1;
            if (f->s.packets) {
                f->said = 1;
                f->s.flags = PPC_RJS_SALVAGED;
                add(&m->v, PPC_RJ_SEG_CLOSE)->u.seg = f->s;
                m->cut_bucket = f->s.t1_ms / 10000u;
            } else {
                f->gone = 1; /* nothing whole in it: recovery removes it, and the journal never closed it */
            }
        }
        r = &add(&m->v, PPC_RJ_RECOVERED)->u.recovered;
        r->t_ms = m->nb * 10000u;
        r->salvaged_packets = f ? f->s.packets : 0;
        add(&m->v, PPC_RJ_END)->u.end = (struct ppc_rj_end){ .t_ms = r->t_ms, .why = PPC_REC_END_INTERRUPTED };
    }
    /* the length, from what the journal says */
    for (t = 0; t < m->v.n; t++) {
        const struct ppc_rj_rec *r = &m->v.r[t];
        uint32_t at = r->type == PPC_RJ_BUCKET  ? r->u.bucket.index * 10000u + (r->u.bucket.flags & PPC_RJB_SHORT ? 0 : 10000u)
                      : r->type == PPC_RJ_EVENT ? r->u.event.t_ms
                      : r->type == PPC_RJ_MARK  ? r->u.mark.at_ms
                      : r->type == PPC_RJ_NOTE  ? r->u.note.t_ms
                      : r->type == PPC_RJ_SEG_CLOSE ? r->u.seg.t1_ms
                      : r->type == PPC_RJ_END       ? r->u.end.t_ms
                                                    : 0;

        m->dur = at > m->dur ? at : m->dur;
    }
    if (c->end == END_RUNNING && m->now > m->dur) {
        m->dur = m->now;
    }
}

/* ---- the model: the seconds themselves ---------------------------------------------------- */

/* Whether a second's packets are on the card now. */
static int on_card(const struct sim *m, const struct sec *s)
{
    return s->frames && s->fate == F_WRITTEN && !s->lost && !m->f[s->seg - 1u].gone;
}

/* A quiet bucket is as the files around it: those whose time it lies in, or
 * those that end in the nearest bucket before it and begin in the nearest
 * after it. */
static unsigned quiet_state(const struct sim *m, uint32_t i)
{
    int in = -1;
    int before = -1;
    int after = -1;
    uint32_t zb = 0;
    uint32_t aa = 0;
    uint32_t k;

    for (k = 0; k < m->nf; k++) {
        uint32_t a = m->f[k].s.t0_ms / 10000u;
        uint32_t z = m->f[k].s.t1_ms / 10000u;
        int kept = !m->f[k].gone;

        if (m->f[k].gone && !m->f[k].said) {
            z = UINT32_MAX; /* opened, never closed, and nothing of it left */
        }
        if (m->c.end == END_RUNNING && k + 1u == m->nf && !m->f[k].closed) {
            z = UINT32_MAX; /* open: it goes on */
        }
        if (a <= i && i <= z) {
            in = in == 1 ? 1 : kept;
        } else if (z < i) {
            before = before < 0 || z > zb ? kept : before | (z == zb && kept);
            zb = z > zb ? z : zb;
        } else {
            after = after < 0 || a < aa ? kept : after | (a == aa && kept);
            aa = aa == 0 || a < aa ? a : aa;
        }
    }
    if (in >= 0) {
        return in ? PPC_HS_KEPT : PPC_HS_SUMMARY;
    }
    return before == 1 || after == 1 || (before < 0 && after < 0) ? PPC_HS_KEPT : PPC_HS_SUMMARY;
}

struct tally {
    int card;   /* packets on the card */
    int miss;   /* packets that are not */
    int summ;   /* of those, some that were to be kept */
    int quiet;
    int qkept;
};

static void tally(const struct sim *m, uint32_t i, struct tally *y)
{
    uint32_t frames = 0;
    uint32_t card = 0;
    uint32_t blind_ms = 0;
    uint32_t len = 0;
    uint32_t to_keep = 0;
    uint32_t t;

    if (i * 10000u >= m->dur + (m->c.end == END_RUNNING)) {
        return; /* past the end; the one that begins now is being filled */
    }
    for (t = i * 10u; t < (i + 1u) * 10u && t < m->ns; t++) {
        uint32_t ms = m->c.dur_ms - t * 1000u < 1000u ? m->c.dur_ms - t * 1000u : 1000u;

        frames += m->s[t].frames;
        card += on_card(m, &m->s[t]) ? m->s[t].frames : 0;
        to_keep += m->s[t].fate <= F_UNWRITTEN ? m->s[t].frames : 0;
        blind_ms += m->s[t].blind ? ms : 0;
        len += ms;
    }
    if (i >= m->nb) { /* the journal has no bucket of it */
        if (m->c.end == END_RUNNING) {
            y->card |= !(blind_ms && blind_ms >= len - (len / 2u < 1000u ? len / 2u : 1000u));
        } else {
            /* no count of it was written: that a kept file lies over it is
             * all that is known, whatever the packets in it were */
            y->miss = 1;
            for (t = 0; t < m->nf; t++) {
                y->card |= m->f[t].said && !m->f[t].gone && m->f[t].s.t0_ms / 10000u <= i && i <= m->f[t].s.t1_ms / 10000u;
            }
        }
        return;
    }
    if (frames == 0) {
        if (!(blind_ms && blind_ms >= len - (len / 2u < 1000u ? len / 2u : 1000u))) {
            y->quiet = 1;
            y->qkept |= quiet_state(m, i) == PPC_HS_KEPT;
        }
        return;
    }
    y->card |= card > 0;
    y->miss |= card < frames || i == m->cut_bucket;
    y->summ |= card == 0 && to_keep > 0;
}

static unsigned state_from(const struct tally *y)
{
    if (y->card) {
        return y->miss ? PPC_HS_PARTLY : PPC_HS_KEPT;
    }
    if (y->summ) {
        return PPC_HS_SUMMARY;
    }
    return y->quiet && !y->miss ? (y->qkept ? PPC_HS_KEPT : PPC_HS_SUMMARY) : PPC_HS_NOT_RECORDED;
}

static unsigned model_state(const struct sim *m, uint32_t i)
{
    struct tally y = { 0 };

    tally(m, i, &y);
    return state_from(&y);
}

static int same_cols(const struct sim *m, const struct ppc_hist *h, uint32_t from, uint32_t to, uint32_t cols)
{
    static struct ppc_evt_hist_col got[PPC_HIST_COLS];
    struct ppc_evt_hist_col sum;
    uint64_t all_bytes = 0;
    uint64_t sum_bytes = 0;
    uint32_t all_frames = 0;
    uint32_t sum_frames = 0;
    uint32_t sum_events = 0;
    uint32_t all_events = 0;
    uint32_t a = from;
    uint32_t z = to;
    uint32_t n = ppc_hist_cols(h, &a, &z, cols, got);
    uint32_t b0 = from / 10000u;
    uint32_t nb = (to + 9999u) / 10000u - b0;
    uint32_t c;
    uint32_t k;
    uint32_t i;

    if (n != cols || a != b0 * 10000u || z != (b0 + nb) * 10000u) {
        printf("     %u columns of %u, [%u, %u)\n", (unsigned)n, (unsigned)cols, (unsigned)a, (unsigned)z);
        return 0;
    }
    for (c = 0; c < cols; c++) {
        const struct ppc_evt_hist_col *x = &got[c];
        struct tally y = { 0 };
        uint32_t in = 0;
        uint32_t ev = 0;
        uint32_t mk = 0;
        uint32_t wn = 0;
        uint32_t lost = 0;
        uint32_t peak = 0;

        memset(&sum, 0, sizeof(sum));
        for (k = 0; k < nb; k++) {
            uint64_t at = (uint64_t)k * cols; /* does bucket k start in column c? */
            int repeat = 0;

            if (at < (uint64_t)c * nb) {
                /* or does the column lie in it, with no start of its own? */
                repeat = at + cols >= (uint64_t)(c + 1u) * nb && at + cols > (uint64_t)c * nb;
                if (!repeat) {
                    continue;
                }
            } else if (at >= (uint64_t)(c + 1u) * nb) {
                break;
            }
            in += !repeat;
            tally(m, b0 + k, &y);
            if (b0 + k < m->nb) {
                struct ppc_rj_bucket b;

                bucket_of(m, b0 + k, &b);
                sum.frames += b.frames;
                sum.bytes += b.bytes;
                for (i = 0; i < PPC_CLASS_COUNT; i++) {
                    sum.cls_bytes[i] += b.cls_bytes[i];
                }
                for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
                    sum.findings += b.findings[i];
                }
                sum.unwritten += b.unwritten;
                lost += b.kdrop + b.ifdrop + b.shed + b.held;
                peak = b.peak_bytes > peak ? b.peak_bytes : peak;
                sum.flags |= b.flags;
            }
        }
        /* events and marks by their own time */
        for (i = 0; i < m->v.n; i++) {
            const struct ppc_rj_rec *r = &m->v.r[i];
            uint32_t t = r->type == PPC_RJ_EVENT ? r->u.event.t_ms : r->type == PPC_RJ_MARK ? r->u.mark.at_ms : UINT32_MAX;

            if (t != UINT32_MAX && t >= a && t < z && (uint64_t)(t - a) * cols / (z - a) == c) {
                ev++;
                mk += r->type == PPC_RJ_MARK;
                wn += r->type == PPC_RJ_EVENT && r->u.event.sev == PPC_NS_WARN;
            }
        }
        if (x->i != c || x->frames != sum.frames || x->bytes != sum.bytes || x->findings != sum.findings ||
            memcmp(x->cls_bytes, sum.cls_bytes, sizeof(sum.cls_bytes)) != 0 || x->unwritten != sum.unwritten ||
            x->lost != lost || x->peak_bps != peak * 8u || x->events != ev || x->marks != mk || x->warns != wn ||
            x->flags != (sum.flags | (in ? 0 : PPC_HCF_REPEAT)) || x->state != state_from(&y)) {
            printf("     [%u, %u) %u columns, column %u: frames %u/%u state %u/%u flags %02x/%02x events %u/%u repeat %d\n",
                   (unsigned)from, (unsigned)to, (unsigned)cols, (unsigned)c, (unsigned)x->frames, (unsigned)sum.frames,
                   x->state, state_from(&y), x->flags, sum.flags, (unsigned)x->events, (unsigned)ev, in == 0);
            return 0;
        }
        sum_bytes += in ? x->bytes : 0;
        sum_frames += in ? x->frames : 0;
        sum_events += x->events;
        all_events += ev;
    }
    for (k = 0; k < nb && b0 + k < m->nb; k++) {
        struct ppc_rj_bucket b;

        bucket_of(m, b0 + k, &b);
        all_bytes += b.bytes;
        all_frames += b.frames;
    }
    return all_bytes == sum_bytes && all_frames == sum_frames && all_events == sum_events;
}

struct mev {
    uint32_t t;
    uint32_t what;
    uint32_t at;
};

static int by_time(const void *a, const void *b)
{
    const struct mev *x = a;
    const struct mev *y = b;

    return x->t != y->t ? (x->t < y->t ? -1 : 1) : x->what != y->what ? (x->what < y->what ? -1 : 1) : x->at < y->at ? -1 : 1;
}

static int same_events(const struct sim *m, const struct ppc_hist *h, uint32_t from, uint32_t to)
{
    static struct mev want[16384];
    struct ppc_evt_hist_evt got[7];
    uint32_t n = 0;
    uint32_t total;
    uint32_t i;
    uint32_t at;

    for (i = 0; i < m->v.n && n < 16384u; i++) {
        const struct ppc_rj_rec *r = &m->v.r[i];
        struct mev e = { 0, 0, i };

        if (r->type == PPC_RJ_EVENT) {
            e.t = r->u.event.t_ms;
            e.what = PPC_HW_EVENT;
        } else if (r->type == PPC_RJ_MARK) {
            e.t = r->u.mark.at_ms;
            e.what = PPC_HW_MARK;
        } else if (r->type == PPC_RJ_NOTE) {
            e.t = r->u.note.t_ms;
            e.what = PPC_HW_NOTE;
        } else {
            continue;
        }
        if (e.t >= from && e.t < to) {
            want[n++] = e;
        }
    }
    qsort(want, n, sizeof(want[0]), by_time);
    for (at = 0;; at += 7u) {
        uint32_t k = ppc_hist_events(h, from, to, at, got, 7, &total);

        if (total != n || k != (at >= n ? 0 : n - at < 7u ? n - at : 7u)) {
            printf("     events of [%u, %u): %u of %u, %u asked from %u\n", (unsigned)from, (unsigned)to, (unsigned)total,
                   (unsigned)n, (unsigned)k, (unsigned)at);
            return 0;
        }
        for (i = 0; i < k; i++) {
            const struct mev *w = &want[at + i];
            const struct ppc_evt_hist_evt *g = &got[i];
            const struct ppc_rj_rec *r = &m->v.r[w->at];
            int ok = g->i == at + i && g->what == w->what && g->t_ms == w->t && g->state == model_state(m, w->t / 10000u);

            if (w->what == PPC_HW_EVENT) {
                const struct ppc_rj_event *e = &r->u.event;

                ok = ok && g->id == e->id && g->src == e->src && g->kind == e->kind && g->sev == e->sev &&
                     g->first_ms == e->first_ms && g->count == e->count && g->seq == e->seq && strcmp(g->a, e->a) == 0 &&
                     strcmp(g->mac, e->mac) == 0;
            } else if (w->what == PPC_HW_MARK) {
                ok = ok && g->id == r->u.mark.id;
            } else {
                ok = ok && g->kind == r->u.note.note && g->value == r->u.note.value;
            }
            if (!ok) {
                printf("     event %u of [%u, %u): what %u at %u state %u/%u\n", (unsigned)(at + i), (unsigned)from,
                       (unsigned)to, g->what, (unsigned)g->t_ms, g->state, model_state(m, w->t / 10000u));
                return 0;
            }
        }
        if (at >= n) {
            return 1;
        }
    }
}

static int same_flows(const struct sim *m, const struct ppc_hist *h, uint32_t from, uint32_t to, uint32_t max)
{
    struct ppc_evt_hist_flow got[FLOW_POOL];
    uint64_t ab[FLOW_POOL] = { 0 };
    uint64_t ba[FLOW_POOL] = { 0 };
    uint32_t pk[FLOW_POOL] = { 0 };
    uint32_t mins[FLOW_POOL] = { 0 };
    uint32_t minutes;
    uint32_t n = ppc_hist_flows(h, from, to, got, max, &minutes);
    uint32_t read = 0;
    uint32_t flows = 0;
    uint32_t i;
    uint32_t k;
    int lone = (from + 59999u) / 60000u >= (to + 59999u) / 60000u; /* no minute starts in it */

    for (i = 0; i < m->v.n; i++) {
        const struct ppc_rj_flows *f = &m->v.r[i].u.flows;

        if (m->v.r[i].type != PPC_RJ_FLOWS_T ||
            !(lone ? f->index == from / 60000u : f->index * 60000u >= from && f->index * 60000u < to)) {
            continue;
        }
        read++;
        for (k = 0; k < f->n; k++) {
            uint32_t p = (f->f[k].id - 100u) / 3u;

            ab[p] += f->f[k].bytes_ab;
            ba[p] += f->f[k].bytes_ba;
            pk[p] += f->f[k].packets;
            mins[p]++;
        }
    }
    for (i = 0; i < FLOW_POOL; i++) {
        flows += mins[i] > 0;
    }
    if (minutes != read || n != (flows < max ? flows : max)) {
        printf("     flows of [%u, %u): %u of %u, %u minutes of %u\n", (unsigned)from, (unsigned)to, (unsigned)n,
               (unsigned)flows, (unsigned)minutes, (unsigned)read);
        return 0;
    }
    for (k = 0; k < n; k++) {
        uint32_t best = FLOW_POOL; /* the most bytes left; alike, the lower id */
        const struct ppc_evt_hist_flow *g = &got[k];

        for (i = 0; i < FLOW_POOL; i++) {
            if (mins[i] && (best == FLOW_POOL || ab[i] + ba[i] > ab[best] + ba[best])) {
                best = i;
            }
        }
        if (g->id != m->pool[best].id || g->bytes_ab != ab[best] || g->bytes_ba != ba[best] || g->packets != pk[best] ||
            g->minutes != mins[best] || g->ipv6 != (m->pool[best].alen == 16) || g->l4 != m->pool[best].l4 ||
            g->service != ppc_flow_service_of(g->l4, g->a_port, g->b_port) || g->a_port != m->pool[best].a_port || !g->a[0] ||
            !g->b[0]) {
            printf("     flow %u of [%u, %u): %u, not %u\n", (unsigned)k, (unsigned)from, (unsigned)to, (unsigned)g->id,
                   (unsigned)m->pool[best].id);
            return 0;
        }
        mins[best] = 0;
    }
    return 1;
}

static int same_files(const struct sim *m, const struct ppc_hist *h, uint32_t from, uint32_t to)
{
    struct ppc_rj_seg got[5];
    uint32_t n = ppc_hist_segs(h, from, to, got, 5);
    uint32_t k = 0;
    uint32_t i;

    for (i = 0; i < m->nf; i++) {
        const struct sfile *f = &m->f[i];

        if (!f->said || f->gone || f->s.t0_ms >= to || f->s.t1_ms < from) {
            continue;
        }
        if (k < 5 && memcmp(&got[k], &f->s, sizeof(f->s)) != 0) {
            return 0;
        }
        k++;
    }
    return n == k;
}

static int same_info(const struct sim *m, const struct ppc_hist *h)
{
    struct ppc_hist_info in;
    uint64_t kept = 0;
    uint64_t bytes = 0;
    uint64_t seen = 0;
    uint32_t segs = 0;
    uint32_t gone = 0;
    uint32_t from = UINT32_MAX;
    uint32_t i;
    int whole = 1;

    ppc_hist_info(h, &in);
    for (i = m->nf; i > 0; i--) {
        const struct sfile *f = &m->f[i - 1u];

        if (f->gone && !f->said) {
            continue; /* recovery took it: nothing was in it */
        }
        whole = whole && !f->gone;
        if (whole && !(f->said && (f->s.flags & PPC_RJS_PROTECTED))) {
            from = f->s.t0_ms;
        }
        gone += f->gone;
        if (f->said && !f->gone) {
            segs++;
            kept += f->s.packets;
            bytes += f->s.bytes;
        }
    }
    for (i = 0; i < m->nb * 10u && i < m->ns; i++) {
        seen += m->s[i].frames;
    }
    if (!(in.have_session && in.dur_ms == m->dur && in.buckets == m->nb && in.segs == segs && in.segs_gone == gone &&
          in.packets_kept == kept && in.bytes_kept == bytes && in.seen == seen && in.kept_from_ms == from && in.bad == 0 &&
          in.events_lost == 0 && in.marks <= m->nmark && in.have_end == (m->c.end != END_RUNNING) &&
          in.have_recovered == (m->c.end == END_CUT))) {
        printf("     dur %u/%u buckets %u/%u segs %u/%u gone %u/%u kept %llu/%llu from %u/%u bad %u lost %u\n",
               (unsigned)in.dur_ms, (unsigned)m->dur, (unsigned)in.buckets, (unsigned)m->nb, (unsigned)in.segs, (unsigned)segs,
               (unsigned)in.segs_gone, (unsigned)gone, (unsigned long long)in.packets_kept, (unsigned long long)kept,
               (unsigned)in.kept_from_ms, (unsigned)from, (unsigned)in.bad, (unsigned)in.events_lost);
        return 0;
    }
    return 1;
}

static int same_states(const struct sim *m, const struct ppc_hist *h)
{
    uint32_t i;

    for (i = 0; i <= m->dur / 10000u + 2u; i++) {
        uint32_t t = i * 10000u;
        unsigned g = ppc_hist_state_at(h, t);

        if (g != model_state(m, i)) {
            printf("     bucket %u of %u: state %u, not %u\n", (unsigned)i, (unsigned)m->nb, g, model_state(m, i));
            return 0;
        }
    }
    return 1;
}

/* Everything at once over random stretches. */
static int same(const struct sim *m, const struct ppc_hist *h, unsigned stretches)
{
    uint32_t top = m->dur + 30000u < PPC_HIST_MAX_MS ? m->dur + 30000u : PPC_HIST_MAX_MS;
    uint32_t whole = m->dur ? m->dur : 1u; /* cut before its first bucket, it may have no length */
    unsigned i;

    if (!same_info(m, h) || !same_states(m, h) || !same_cols(m, h, 0, whole, PPC_HIST_COLS) ||
        !same_events(m, h, 0, UINT32_MAX) || !same_flows(m, h, 0, whole, 12)) {
        return 0;
    }
    for (i = 0; i < stretches; i++) {
        uint32_t from = rnd(top);
        uint32_t to = chance(400) ? from + 1u + rnd(200000) : from + 1u + rnd(top - from);

        to = to > top ? top : to;
        if (to <= from) {
            continue;
        }
        if (!same_cols(m, h, from, to, 1u + rnd(PPC_HIST_COLS)) || !same_events(m, h, from, to) ||
            !same_flows(m, h, from, to, 1u + rnd(12)) || !same_files(m, h, from, to)) {
            return 0;
        }
    }
    return 1;
}

/* ---- answers as text ---------------------------------------------------------------------- */

struct text {
    char *b;
    size_t n;
    size_t cap;
    int lines;
    int stop;     /* refuse from this line on; 0 never */
    int widest;
};

static int take(void *ctx, const char *line, int len)
{
    struct text *t = ctx;

    if (t->stop && t->lines + 1 >= t->stop) {
        return -1;
    }
    if (t->n + (size_t)len + 1u > t->cap) {
        t->cap = t->cap * 2u + (size_t)len + 65536u;
        t->b = realloc(t->b, t->cap);
        if (!t->b) {
            abort();
        }
    }
    memcpy(t->b + t->n, line, (size_t)len);
    t->n += (size_t)len;
    t->b[t->n] = '\0';
    t->lines++;
    t->widest = len > t->widest ? len : t->widest;
    return 0;
}

static int ask(const struct ppc_hist *h, struct text *t, const char *fmt, unsigned a, unsigned b, unsigned c, unsigned d)
{
    struct ppc_cmd cmd;
    char line[128];

    snprintf(line, sizeof(line), fmt, a, b, c, d);
    return ppc_cmd_parse(line, &cmd) == PPC_CMD_BAD ? -2 : ppc_hist_answer(h, &cmd, take, t);
}

/* Every line of an answer is one the app reads. */
static int parses(const struct text *t)
{
    const char *p = t->b;

    while (p && *p) {
        struct ppc_evt e;
        const char *nl = strchr(p, '\n');
        char line[PPC_LINE_MAX];

        if (!nl || (size_t)(nl - p) >= sizeof(line)) {
            return 0;
        }
        memcpy(line, p, (size_t)(nl - p));
        line[nl - p] = '\0';
        if (ppc_evt_parse(line, &e) == PPC_EVT_BAD || e.kind == PPC_EVT_NONE) {
            printf("     %s\n", line);
            return 0;
        }
        p = nl + 1;
    }
    return 1;
}

static int same_answers(const struct ppc_hist *a, const struct ppc_hist *b, unsigned rounds)
{
    struct text x = { 0 };
    struct text y = { 0 };
    struct ppc_hist_info ia;
    struct ppc_hist_info ib;
    unsigned i;
    int ok = 1;

    ppc_hist_info(a, &ia);
    ppc_hist_info(b, &ib);
    for (i = 0; ok && i < rounds; i++) {
        unsigned from = i ? rnd(ia.dur_ms + 1u) : 0;
        unsigned to = i ? from + 1u + rnd(ia.dur_ms + 60000u - from) : ia.dur_ms + 1u;
        unsigned cols = 1u + rnd(PPC_HIST_COLS);
        unsigned skip = rnd(40);

        x.n = y.n = 0;
        ok = ask(a, &x, "hist\t7\t%u\t%u\t%u", from, to, cols, 0) == ask(b, &y, "hist\t7\t%u\t%u\t%u", from, to, cols, 0) &&
             ask(a, &x, "hevents\t8\t%u\t%u\t%u", from, to, skip, 0) == ask(b, &y, "hevents\t8\t%u\t%u\t%u", from, to, skip, 0) &&
             ask(a, &x, "hflows\t9\t%u\t%u", from, to, 0, 0) == ask(b, &y, "hflows\t9\t%u\t%u", from, to, 0, 0) &&
             x.n == y.n && memcmp(x.b, y.b, x.n) == 0 && parses(&x);
    }
    ok = ok && memcmp(&ia, &ib, sizeof(ia)) == 0;
    free(x.b);
    free(y.b);
    return ok;
}

/* ---- one by one --------------------------------------------------------------------------- */

static void put_bucket(struct ppc_hist *h, uint32_t i, uint32_t written, uint32_t unwritten, uint32_t shed, uint32_t held)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_BUCKET;
    r.u.bucket.index = i;
    r.u.bucket.frames = written + unwritten + shed + held;
    r.u.bucket.bytes = r.u.bucket.frames * 100u;
    r.u.bucket.written = written;
    r.u.bucket.unwritten = unwritten;
    r.u.bucket.shed = shed;
    r.u.bucket.held = held;
    ppc_hist_feed(h, &r);
}

static void put_seg(struct ppc_hist *h, unsigned type, uint32_t n, uint32_t t0, uint32_t t1, uint8_t flags)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = (uint8_t)type;
    r.u.seg.n = n;
    r.u.seg.t0_ms = t0;
    r.u.seg.first_seq = n * 100u;
    if (type != PPC_RJ_SEG_OPEN) {
        r.u.seg.t1_ms = t1;
        r.u.seg.last_seq = n * 100u + 99u;
        r.u.seg.packets = 100;
        r.u.seg.bytes = 10000;
        r.u.seg.flags = flags;
    }
    ppc_hist_feed(h, &r);
}

static void put_note(struct ppc_hist *h, unsigned what, uint32_t t, int64_t value)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_NOTE;
    r.u.note.note = (uint8_t)what;
    r.u.note.t_ms = t;
    r.u.note.value = value;
    ppc_hist_feed(h, &r);
}

static void put_mark(struct ppc_hist *h, uint32_t id, uint32_t t)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_MARK;
    r.u.mark.id = id;
    r.u.mark.at_ms = t;
    ppc_hist_feed(h, &r);
}

static void put_event(struct ppc_hist *h, uint32_t id, uint32_t t, uint32_t count, const char *a)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_EVENT;
    r.u.event.id = id;
    r.u.event.src = PPC_RJ_SRC_NET;
    r.u.event.kind = PPC_NK_ARP_DUPLICATE;
    r.u.event.sev = PPC_NS_WARN;
    r.u.event.t_ms = t;
    r.u.event.first_ms = t;
    r.u.event.count = count;
    snprintf(r.u.event.a, sizeof(r.u.event.a), "%s", a);
    ppc_hist_feed(h, &r);
}

static void put_end(struct ppc_hist *h, uint32_t t, unsigned why)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_END;
    r.u.end.t_ms = t;
    r.u.end.why = (uint8_t)why;
    ppc_hist_feed(h, &r);
}

static void put_recovered(struct ppc_hist *h, uint32_t t)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_RECOVERED;
    r.u.recovered.t_ms = t;
    r.u.recovered.salvaged_packets = 42;
    r.u.recovered.cut_bytes = 7;
    r.u.recovered.journal_cut = 5;
    ppc_hist_feed(h, &r);
}

static struct ppc_hist *begun(void)
{
    struct ppc_hist *h = ppc_hist_new();
    struct vec v = { 0 };

    if (!h) {
        abort();
    }
    session(&v);
    feed_all(h, &v);
    free(v.r);
    return h;
}

static unsigned col1(const struct ppc_hist *h, uint32_t from, uint32_t to)
{
    struct ppc_evt_hist_col c;

    return ppc_hist_cols(h, &from, &to, 1, &c) == 1 ? c.state : 99u;
}

static void test_states(void)
{
    struct ppc_hist *h = begun();
    struct ppc_hist_info in;
    uint32_t i;

    /* file 1: buckets 0-2; file 2: 2-4; file 3: 5-6, open */
    put_seg(h, PPC_RJ_SEG_OPEN, 1, 500, 0, 0);
    put_bucket(h, 0, 100, 0, 0, 0);
    put_bucket(h, 1, 100, 0, 0, 0);
    put_seg(h, PPC_RJ_SEG_OPEN, 2, 25000, 0, 0); /* opened before the first one's close was told */
    check("a bucket in a file not yet closed is kept, also with the next one open", ppc_hist_state_at(h, 5000) == PPC_HS_KEPT &&
                                                                                        ppc_hist_state_at(h, 15000) == PPC_HS_KEPT);
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 500, 24999, 0);
    put_bucket(h, 2, 100, 0, 0, 0);
    put_bucket(h, 3, 100, 0, 0, 0);
    put_bucket(h, 4, 100, 0, 0, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 25000, 49000, 0);
    put_seg(h, PPC_RJ_SEG_OPEN, 3, 50100, 0, 0);
    put_bucket(h, 5, 100, 0, 0, 0);
    ppc_hist_info(h, &in);
    check("kept: every bucket of kept files and of the open one; packets kept since the first", in.kept_from_ms == 500 &&
              ppc_hist_state_at(h, 0) == PPC_HS_KEPT && ppc_hist_state_at(h, 25000) == PPC_HS_KEPT &&
              ppc_hist_state_at(h, 55000) == PPC_HS_KEPT);
    put_seg(h, PPC_RJ_SEG_GONE, 1, 500, 24999, 0);
    ppc_hist_info(h, &in);
    check("removed: SUMMARY ONLY; the bucket across a removed and a kept file PARTLY; after it KEPT; kept since the second",
          ppc_hist_state_at(h, 15000) == PPC_HS_SUMMARY && ppc_hist_state_at(h, 22000) == PPC_HS_PARTLY &&
              ppc_hist_state_at(h, 30000) == PPC_HS_KEPT && in.kept_from_ms == 25000 && in.segs == 1 && in.segs_gone == 1);
    check("a stretch: all removed, across, all kept", col1(h, 0, 20000) == PPC_HS_SUMMARY && col1(h, 0, 60000) == PPC_HS_PARTLY &&
                                                          col1(h, 30000, 60000) == PPC_HS_KEPT);

    put_bucket(h, 6, 60, 40, 0, 0);
    put_bucket(h, 7, 0, 100, 0, 0);
    check("not written: some of a bucket PARTLY, all of it SUMMARY ONLY", ppc_hist_state_at(h, 65000) == PPC_HS_PARTLY &&
                                                                              ppc_hist_state_at(h, 75000) == PPC_HS_SUMMARY);
    put_bucket(h, 8, 50, 0, 0, 50);
    put_bucket(h, 9, 0, 0, 0, 100);
    put_bucket(h, 10, 50, 0, 50, 0);
    put_bucket(h, 11, 0, 0, 100, 0);
    check("HOLD and counting only: part of a bucket PARTLY, all of it NOT RECORDED, though it was counted",
          ppc_hist_state_at(h, 85000) == PPC_HS_PARTLY && ppc_hist_state_at(h, 95000) == PPC_HS_NOT_RECORDED &&
              ppc_hist_state_at(h, 105000) == PPC_HS_PARTLY && ppc_hist_state_at(h, 115000) == PPC_HS_NOT_RECORDED);
    put_note(h, PPC_RJN_HOLD_ON, 125000, 0);
    put_bucket(h, 12, 0, 0, 0, 0);
    put_bucket(h, 13, 0, 0, 0, 0);
    check("HOLD with nothing coming: the bucket it began in is watched, the one it lasts through NOT RECORDED, before it ends",
          ppc_hist_state_at(h, 121000) == PPC_HS_KEPT && ppc_hist_state_at(h, 135000) == PPC_HS_NOT_RECORDED);
    put_note(h, PPC_RJN_HOLD_OFF, 149500, 0);
    put_bucket(h, 14, 0, 0, 0, 0);
    put_bucket(h, 15, 0, 0, 0, 0);
    check("and after it ended the same; a bucket on HOLD but for half a second was on HOLD; the next is watched",
          ppc_hist_state_at(h, 121000) == PPC_HS_KEPT && ppc_hist_state_at(h, 135000) == PPC_HS_NOT_RECORDED &&
              ppc_hist_state_at(h, 145000) == PPC_HS_NOT_RECORDED && ppc_hist_state_at(h, 155000) == PPC_HS_KEPT);
    ppc_hist_free(h);

    /* quiet: files 1 (0-1), 2 (4-5), 3 (8-9), nothing between them */
    h = begun();
    for (i = 0; i < 12; i++) {
        put_bucket(h, i, i == 0 || i == 1 || i == 4 || i == 5 || i == 8 || i == 9 ? 50 : 0, 0, 0, 0);
    }
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 100, 19000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 41000, 59000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, 81000, 99000, 0);
    put_end(h, 120000, PPC_REC_END_USER);
    check("quiet among kept files: KEPT, nothing is missing of it", ppc_hist_state_at(h, 25000) == PPC_HS_KEPT &&
                                                                        ppc_hist_state_at(h, 65000) == PPC_HS_KEPT &&
                                                                        ppc_hist_state_at(h, 115000) == PPC_HS_KEPT);
    put_seg(h, PPC_RJ_SEG_GONE, 1, 100, 19000, 0);
    check("quiet between a removed and a kept file: still KEPT", ppc_hist_state_at(h, 25000) == PPC_HS_KEPT);
    check("quiet never makes a stretch less than its packets are: removed with quiet SUMMARY ONLY, kept with quiet KEPT",
          col1(h, 0, 40000) == PPC_HS_SUMMARY && col1(h, 20000, 80000) == PPC_HS_KEPT && col1(h, 20000, 40000) == PPC_HS_KEPT);
    put_seg(h, PPC_RJ_SEG_GONE, 2, 41000, 59000, 0);
    check("quiet with nothing but removed files on both sides: SUMMARY ONLY, as the recording around it",
          ppc_hist_state_at(h, 25000) == PPC_HS_SUMMARY && ppc_hist_state_at(h, 65000) == PPC_HS_KEPT);
    check("after the end: NOT RECORDED, and it takes nothing from the column it ends in",
          ppc_hist_state_at(h, 119999) == PPC_HS_KEPT && ppc_hist_state_at(h, 120000) == PPC_HS_NOT_RECORDED &&
              col1(h, 120000, 150000) == PPC_HS_NOT_RECORDED && col1(h, 80000, 400000) == PPC_HS_KEPT);
    ppc_hist_free(h);

    h = begun();
    put_bucket(h, 0, 0, 0, 0, 0);
    put_bucket(h, 1, 0, 0, 0, 0);
    ppc_hist_info(h, &in);
    check("a recording in which nothing came: watched, KEPT, no file, no packet kept", ppc_hist_state_at(h, 5000) == PPC_HS_KEPT &&
              col1(h, 0, 20000) == PPC_HS_KEPT && in.segs == 0 && in.kept_from_ms == UINT32_MAX && in.dur_ms == 20000);
    ppc_hist_free(h);

    /* interrupted: buckets to 3; the open file was cut in bucket 2, or goes on past the journal */
    h = begun();
    put_seg(h, PPC_RJ_SEG_OPEN, 1, 0, 0, 0);
    for (i = 0; i < 4; i++) {
        put_bucket(h, i, 100, 0, 0, 0);
    }
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 0, 24000, PPC_RJS_SALVAGED);
    put_recovered(h, 40000);
    put_end(h, 40000, PPC_REC_END_INTERRUPTED);
    check("interrupted, the file cut short: KEPT before, PARTLY where it was cut, SUMMARY ONLY for what never reached the card",
          ppc_hist_state_at(h, 15000) == PPC_HS_KEPT && ppc_hist_state_at(h, 21000) == PPC_HS_PARTLY &&
              ppc_hist_state_at(h, 35000) == PPC_HS_SUMMARY && ppc_hist_state_at(h, 45000) == PPC_HS_NOT_RECORDED);
    ppc_hist_free(h);
    h = begun();
    for (i = 0; i < 4; i++) {
        put_bucket(h, i, 100, 0, 0, 0);
    }
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 0, 15000, PPC_RJS_SALVAGED);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 20000, 35000, PPC_RJS_SALVAGED);
    put_recovered(h, 40000);
    check("two files closed by recovery: only the last was cut", ppc_hist_state_at(h, 11000) == PPC_HS_KEPT &&
                                                                     ppc_hist_state_at(h, 31000) == PPC_HS_PARTLY);
    ppc_hist_free(h);
    h = begun();
    put_seg(h, PPC_RJ_SEG_OPEN, 1, 0, 0, 0);
    put_bucket(h, 0, 100, 0, 0, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 0, 14000, PPC_RJS_SALVAGED);
    put_recovered(h, 14000);
    check("interrupted, the file longer than the journal: PARTLY to its last packet, counts 0, then NOT RECORDED",
          ppc_hist_state_at(h, 5000) == PPC_HS_KEPT && ppc_hist_state_at(h, 13000) == PPC_HS_PARTLY &&
              ppc_hist_state_at(h, 14000) == PPC_HS_NOT_RECORDED && col1(h, 0, 20000) == PPC_HS_PARTLY);
    ppc_hist_free(h);
    h = begun();
    put_seg(h, PPC_RJ_SEG_OPEN, 1, 0, 0, 0);
    put_bucket(h, 0, 100, 0, 0, 0);
    put_recovered(h, 10000);
    check("interrupted, and nothing of the file left: SUMMARY ONLY", ppc_hist_state_at(h, 5000) == PPC_HS_SUMMARY);
    ppc_hist_free(h);
    h = begun();
    put_seg(h, PPC_RJ_SEG_OPEN, 1, 0, 0, 0);
    put_bucket(h, 0, 100, 0, 0, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 0, 15000, 0);
    put_seg(h, PPC_RJ_SEG_OPEN, 2, 16000, 0, 0);
    put_bucket(h, 1, 100, 0, 0, 0);
    put_bucket(h, 2, 100, 0, 0, 0);
    put_bucket(h, 3, 0, 0, 0, 0);
    ppc_hist_info(h, &in);
    i = in.kept_from_ms;
    put_end(h, 40000, PPC_REC_END_HELPER);
    ppc_hist_info(h, &in);
    check("ended with a file that was never closed: not said to be on the card, also where a kept one ends beside it",
          ppc_hist_state_at(h, 5000) == PPC_HS_KEPT && ppc_hist_state_at(h, 12000) == PPC_HS_PARTLY &&
              ppc_hist_state_at(h, 25000) == PPC_HS_SUMMARY && ppc_hist_state_at(h, 35000) == PPC_HS_SUMMARY && i == 0 &&
              in.kept_from_ms == 0 && in.segs == 1);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 16000, 29000, 0);
    ppc_hist_info(h, &in);
    check("and its close told after the end makes it kept", ppc_hist_state_at(h, 12000) == PPC_HS_KEPT &&
              ppc_hist_state_at(h, 25000) == PPC_HS_KEPT && ppc_hist_state_at(h, 35000) == PPC_HS_KEPT && in.segs == 2 && in.bad == 0);
    ppc_hist_free(h);

    /* as the recorder counts: its counters are read once a second */
    h = ppc_hist_new();
    {
        struct ppc_rj_rec r;

        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_SESSION;
        r.u.session.limit_s = 60;
        ppc_hist_feed(h, &r);
    }
    for (i = 0; i < 6; i++) {
        put_bucket(h, i, i == 1 ? 0 : 100, 0, 0, 0);
    }
    put_event(h, 1, 60300, 1, "192.0.2.1");
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 100, 9000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 30020, 60500, 0);
    put_end(h, 60700, PPC_REC_END_LIMIT);
    check("the moment a limit is seen late is the last bucket's: KEPT, and it makes no column less",
          ppc_hist_state_at(h, 60600) == PPC_HS_KEPT && ppc_hist_state_at(h, 60700) == PPC_HS_NOT_RECORDED &&
              col1(h, 30000, 70000) == PPC_HS_KEPT && col1(h, 60000, 70000) == PPC_HS_KEPT);
    check("packets counted a moment before their file began: KEPT with it", ppc_hist_state_at(h, 25000) == PPC_HS_KEPT &&
                                                                                col1(h, 0, 70000) == PPC_HS_KEPT);
    put_seg(h, PPC_RJ_SEG_GONE, 2, 0, 0, 0);
    check("and SUMMARY ONLY without it", ppc_hist_state_at(h, 25000) == PPC_HS_SUMMARY &&
                                             ppc_hist_state_at(h, 60600) == PPC_HS_SUMMARY && ppc_hist_state_at(h, 5000) == PPC_HS_KEPT);
    ppc_hist_free(h);

    /* the bucket being filled */
    h = begun();
    ppc_hist_now(h, 0);
    check("just begun: the first bucket is being filled, KEPT", ppc_hist_state_at(h, 0) == PPC_HS_KEPT);
    put_seg(h, PPC_RJ_SEG_OPEN, 1, 100, 0, 0);
    put_bucket(h, 0, 100, 0, 0, 0);
    ppc_hist_now(h, 13500);
    ppc_hist_info(h, &in);
    check("while it runs: to now KEPT, also the bucket being filled; past now nothing", in.dur_ms == 13500 &&
              ppc_hist_state_at(h, 12000) == PPC_HS_KEPT && ppc_hist_state_at(h, 13501) == PPC_HS_NOT_RECORDED &&
              ppc_hist_state_at(h, 20000) == PPC_HS_NOT_RECORDED && col1(h, 0, 20000) == PPC_HS_KEPT);
    put_note(h, PPC_RJN_HOLD_ON, 20000, 0);
    ppc_hist_now(h, 27000);
    put_bucket(h, 1, 100, 0, 0, 0);
    check("on HOLD since its start: the bucket being filled is NOT RECORDED", ppc_hist_state_at(h, 25000) == PPC_HS_NOT_RECORDED &&
                                                                                  ppc_hist_state_at(h, 15000) == PPC_HS_KEPT);
    ppc_hist_now(h, 5000);
    ppc_hist_info(h, &in);
    check("now never goes back", in.dur_ms == 27000);
    put_end(h, 27000, PPC_REC_END_USER);
    ppc_hist_now(h, 90000);
    ppc_hist_info(h, &in);
    check("and once it ended it is as long as its end says", in.dur_ms == 27000 && in.have_end);
    ppc_hist_free(h);
}

/* ---- columns by hand ---------------------------------------------------------------------- */

static void test_columns(void)
{
    struct ppc_hist *h = begun();
    struct ppc_evt_hist_col c[PPC_HIST_COLS];
    struct ppc_rj_rec r;
    uint32_t from;
    uint32_t to;
    uint32_t i;
    uint32_t n;
    uint64_t sum = 0;
    unsigned alone = 0;
    unsigned events = 0;
    int ok = 1;

    for (i = 0; i < 6; i++) {
        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_BUCKET;
        r.u.bucket.index = i;
        r.u.bucket.frames = 10u + i;
        r.u.bucket.bytes = 1000u * (i + 1u);
        r.u.bucket.peak_bytes = i == 4 ? 600000000u : 100u * (i + 1u);
        ppc_hist_feed(h, &r);
    }
    put_mark(h, 1, 25000);
    put_event(h, 1, 25001, 1, "192.0.2.1");
    put_note(h, PPC_RJN_CLOCK_STEP, 25002, -3000);
    from = 12345;
    to = 41000;
    n = ppc_hist_cols(h, &from, &to, 2, c);
    check("a stretch is brought to whole buckets, and its columns add them up; a peak stays a peak",
          n == 2 && from == 10000 && to == 50000 && c[0].bytes == 5000 && c[1].bytes == 9000 && c[0].frames == 23 &&
              c[0].peak_bps == 2400 && c[1].peak_bps == UINT32_MAX);
    check("marks and events in the column of their time, notes not counted in it", c[0].events == 2 && c[0].marks == 1 &&
                                                                                       c[0].warns == 1 && c[1].events == 0);
    from = 0;
    to = 60000;
    n = ppc_hist_cols(h, &from, &to, 25, c);
    for (i = 0; i < n; i++) {
        uint32_t lies = i * 6u / 25u;

        if (c[i].flags & PPC_HCF_REPEAT) {
            ok = ok && c[i].bytes == 1000u * (lies + 1u);
        } else {
            sum += c[i].bytes;
            alone++;
        }
        events += c[i].events;
    }
    check("narrower than a bucket: 25 columns of 6 buckets, 6 of them say so and add up to it, the rest repeat the bucket "
          "they lie in and are marked",
          n == 25 && ok && alone == 6 && sum == 21000 && events == 2);
    from = 50000;
    to = 50000;
    i = ppc_hist_cols(h, &from, &to, 10, c);
    from = UINT32_MAX - 5u;
    to = UINT32_MAX;
    check("an empty stretch, one past everything, no column asked: none", i == 0 && ppc_hist_cols(h, &from, &to, 10, c) == 0 &&
                                                                              from <= PPC_HIST_MAX_MS && from == to &&
                                                                              (from = 0, to = 10000, ppc_hist_cols(h, &from, &to, 0, c) == 0));
    ppc_hist_free(h);
}

/* ---- room --------------------------------------------------------------------------------- */

/* The events of a whole day's columns together, the fewest in one, and the
 * marks of the fullest. */
static uint32_t room_cols(struct ppc_hist *h, uint32_t cols, uint32_t *least, uint32_t *marks)
{
    struct ppc_evt_hist_col c[PPC_HIST_COLS];
    uint32_t from = 0;
    uint32_t to = 86400000u;
    uint32_t sum = 0;
    uint32_t i;
    uint32_t n = ppc_hist_cols(h, &from, &to, cols, c);

    *least = UINT32_MAX;
    for (i = 0; i < n; i++) {
        sum += c[i].events;
        *least = c[i].events < *least ? c[i].events : *least;
        if (marks && c[i].marks > *marks) {
            *marks = c[i].marks;
        }
    }
    return sum;
}

static void test_room(void)
{
    struct ppc_hist *h = begun();
    uint32_t least = 0;
    uint32_t marks = 0;
    struct ppc_hist_info in;
    struct ppc_evt_hist_evt e[PPC_HIST_EVT_PAGE];
    struct ppc_rj_seg s[2];
    uint32_t total;
    uint32_t i;
    uint32_t n;
    uint32_t first = 0;

    /* 40 events, each again every minute of a day: 57,600 occurrences */
    for (i = 0; i < 57600u; i++) {
        char a[24];

        snprintf(a, sizeof(a), "192.0.2.%u", (unsigned)(i % 40u));
        put_event(h, i % 40u + 1u, i / 40u * 60000u + i % 40u, i / 40u + 1u, a);
    }
    ppc_hist_info(h, &in);
    check("occurrences past their room: the oldest of events seen again go, and are counted",
          in.events <= PPC_HIST_EVENTS && in.events > PPC_HIST_EVENTS - PPC_HIST_EVENTS / 8u - 1u &&
              in.events + in.events_lost == 57600u && in.bad == 0);
    ppc_hist_events(h, 0, 1000, 0, e, 1, &total);
    check("the first of each stays", total == 40 && e[0].id == 1 && e[0].count == 1);
    ppc_hist_events(h, 1439u * 60000u, UINT32_MAX, 0, e, 1, &total);
    check("and the newest are all there", total == 40 && e[0].count == 1440);
    check("a column counts those that went too: no hour looks quiet for want of room",
          room_cols(h, 24, &least, NULL) == 57600u && least == 2400u && room_cols(h, 7, &least, NULL) == 57600u);
    ppc_hist_free(h);

    h = begun();
    for (i = 0; i < 700; i++) {
        put_event(h, i + 1u, i * 1000u, 1, "198.51.100.1");
    }
    put_event(h, 5, 900000, 2, "198.51.100.1");
    ppc_hist_info(h, &in);
    check("different events past their room are counted, not kept; one already there still is",
          in.events == PPC_HIST_IDS + 1u && in.events_lost == 700u - PPC_HIST_IDS && in.bad == 0);
    check("and are in their columns", room_cols(h, 1, &least, NULL) == 701u);
    ppc_hist_free(h);

    h = begun();
    put_event(h, 9, 1000, 1, "192.0.2.7");
    put_event(h, 9, 61000, 2, "192.0.2.8");
    n = ppc_hist_events(h, 0, UINT32_MAX, 0, e, 8, &total);
    check("an event seen again with other words keeps its id, and each occurrence its own words",
          n == 2 && e[0].id == 9 && e[1].id == 9 && strcmp(e[0].a, "192.0.2.7") == 0 && strcmp(e[1].a, "192.0.2.8") == 0);
    put_event(h, 10, 500, 1, "192.0.2.9");
    n = ppc_hist_events(h, 0, UINT32_MAX, 0, e, 8, &total);
    check("told late, it stands in its time", n == 3 && e[0].id == 10 && e[1].t_ms == 1000);
    ppc_hist_free(h);

    h = begun();
    for (i = 0; i < PPC_HIST_MARKS + 10u; i++) {
        put_mark(h, i + 1u, i * 1000u);
    }
    for (i = 0; i < PPC_HIST_NOTES + 5u; i++) {
        put_note(h, PPC_RJN_UNWRITTEN, i * 1000u + 1u, 3);
    }
    ppc_hist_info(h, &in);
    ppc_hist_events(h, 0, UINT32_MAX, 0, e, 8, &total);
    for (i = 0; i < 8 && e[i].what != PPC_HW_MARK; i++) {
    }
    first = i < 8 ? e[i].id : 0;
    check("marks and notes past their room: the oldest go, counted", in.marks == PPC_HIST_MARKS && in.events_lost == 15 &&
                                                                         total == PPC_HIST_MARKS + PPC_HIST_NOTES && first == 11);
    check("the marks that went are in their columns, as marks", room_cols(h, 120, &least, &marks) == PPC_HIST_MARKS + 10u &&
                                                                     marks == 255u);
    put_note(h, PPC_RJN_LEAD, 5, 5);
    put_note(h, PPC_RJN_LOSS_UNKNOWN, 5, 0);
    put_note(h, 200, 5, 0);
    ppc_hist_info(h, &in);
    ppc_hist_events(h, 0, UINT32_MAX, 0, e, 8, &n);
    check("notes that are not for the list, or a later version's, are neither in it nor bad", n == total && in.bad == 0);
    ppc_hist_free(h);

    h = begun();
    for (i = 0; i < 1100; i++) {
        put_seg(h, PPC_RJ_SEG_CLOSE, i + 1u, i * 1000u, i * 1000u + 900u, 0);
    }
    ppc_hist_info(h, &in);
    check("files past their room are not said to be kept, and are counted", in.segs == PPC_HIST_SEGS &&
                                                                                in.bad == 1100u - PPC_HIST_SEGS &&
                                                                                in.packets_kept == PPC_HIST_SEGS * 100u);
    n = ppc_hist_segs(h, 5500, 7000, s, 2);
    check("the files of a stretch, oldest first, as many as there is room for, and how many there are",
          n == 2 && s[0].n == 6 && s[1].n == 7 && ppc_hist_segs(h, 5000, 20000, s, 2) == 15 && s[0].n == 6);
    put_seg(h, PPC_RJ_SEG_CLOSE, 7, 6000, 6900, PPC_RJS_PROTECTED);
    n = ppc_hist_segs(h, 6000, 7000, s, 2);
    check("a close said again protects a kept file, and changes nothing else", n == 1 && s[0].flags == PPC_RJS_PROTECTED &&
              (ppc_hist_info(h, &in), in.segs == PPC_HIST_SEGS && in.bad == 1100u - PPC_HIST_SEGS));
    ppc_hist_free(h);
}

/* ---- hostile sequences -------------------------------------------------------------------- */

/* Whatever was fed, the answers hold together. */
static int sound(const struct ppc_hist *h)
{
    struct ppc_hist_info in;
    struct ppc_evt_hist_col c[PPC_HIST_COLS];
    struct ppc_evt_rec_info ri;
    struct text t = { 0 };
    uint64_t bytes = 0;
    uint64_t all = 0;
    uint32_t from = rnd(PPC_HIST_MAX_MS);
    uint32_t to = from + 1u + rnd(PPC_HIST_MAX_MS);
    uint32_t cols = 1u + rnd(PPC_HIST_COLS);
    uint32_t n;
    uint32_t i;
    char line[PPC_LINE_MAX];
    int ok;

    ppc_hist_info(h, &in);
    ok = in.events <= PPC_HIST_EVENTS && in.segs <= PPC_HIST_SEGS && in.marks <= PPC_HIST_MARKS &&
         in.buckets <= PPC_HIST_BUCKETS && in.dur_ms <= PPC_HIST_MAX_MS;
    n = ppc_hist_cols(h, &from, &to, cols, c);
    for (i = 0; i < n; i++) {
        uint64_t s = bytes + c[i].bytes;

        bytes = c[i].flags & PPC_HCF_REPEAT ? bytes : s < bytes ? UINT64_MAX : s;
        ok = ok && c[i].state < PPC_HS_COUNT;
    }
    for (i = from / 10000u; i < to / 10000u; i++) {
        struct ppc_rj_bucket b;
        int rc = ppc_hist_bucket(h, i, &b, NULL, NULL);

        if (rc < 0) {
            break;
        }
        if (rc > 0) {
            all = all + b.bytes < all ? UINT64_MAX : all + b.bytes;
        }
    }
    ok = ok && bytes == all;
    if (in.have_session) {
        ok = ok && ask(h, &t, "hist\t1\t%u\t%u\t%u", from, to > from ? to : from + 1u, cols, 0) >= 2 &&
             ask(h, &t, "hevents\t2\t%u\t%u\t%u", rnd(from + 1u), UINT32_MAX, rnd(50), 0) >= 1 &&
             ask(h, &t, "hflows\t3\t%u\t%u", rnd(from + 1u), UINT32_MAX, 0, 0) >= 1 && parses(&t) &&
             ppc_hist_rec_info(h, &ri) == 0 && ppc_evt_format_rec_info(line, sizeof(line), &ri) > 0;
    }
    free(t.b);
    return ok;
}

static uint32_t odd(void)
{
    switch (rnd(6)) {
    case 0:
        return 0;
    case 1:
        return UINT32_MAX;
    case 2:
        return PPC_HIST_MAX_MS - rnd(3);
    case 3:
        return rnd(20);
    case 4:
        return PPC_HIST_BUCKETS - 1u + rnd(3);
    default:
        return rnd(PPC_HIST_MAX_MS + 100000u);
    }
}

static void random_record(struct ppc_rj_rec *r)
{
    uint8_t *p = (uint8_t *)&r->u;
    size_t i;

    memset(r, 0, sizeof(*r));
    if (chance(300)) { /* any bytes at all */
        for (i = 0; i < sizeof(r->u); i++) {
            p[i] = (uint8_t)rnd(256);
        }
    }
    r->type = (uint8_t)(chance(20) ? rnd(256) : 2u + rnd(8)); /* rarely an end */
    switch (r->type) {
    case PPC_RJ_BUCKET:
        r->u.bucket.index = chance(900) ? rnd(PPC_HIST_BUCKETS) : odd();
        r->u.bucket.bytes = chance(100) ? UINT64_MAX : odd();
        r->u.bucket.frames = odd();
        r->u.bucket.written = odd();
        r->u.bucket.held = odd();
        break;
    case PPC_RJ_EVENT:
        r->u.event.id = rnd(600);
        r->u.event.t_ms = odd();
        r->u.event.src = (uint8_t)rnd(3);
        r->u.event.kind = (uint8_t)rnd(20);
        r->u.event.sev = (uint8_t)rnd(2);
        if (chance(800)) {
            r->u.event.mac[0] = '\0';
            r->u.event.mac2[0] = '\0';
        }
        break;
    case PPC_RJ_FLOWS_T:
        r->u.flows.index = rnd(PPC_HIST_MINUTES + 5u);
        r->u.flows.n = (uint8_t)rnd(PPC_RJ_FLOWS + 2u);
        for (i = 0; i < PPC_RJ_FLOWS; i++) {
            r->u.flows.f[i].alen = chance(950) ? (uint8_t)(rnd(2) ? 4 : 16) : (uint8_t)rnd(256);
            r->u.flows.f[i].id = rnd(4) ? rnd(30) : UINT32_MAX;
            r->u.flows.f[i].bytes_ab = odd();
        }
        break;
    case PPC_RJ_MARK:
        r->u.mark.at_ms = odd();
        break;
    case PPC_RJ_SEG_OPEN:
    case PPC_RJ_SEG_CLOSE:
    case PPC_RJ_SEG_GONE:
        r->u.seg.n = chance(900) ? rnd(3000) : odd();
        r->u.seg.t0_ms = odd();
        r->u.seg.t1_ms = chance(700) && r->u.seg.t0_ms < PPC_HIST_MAX_MS ? r->u.seg.t0_ms + rnd(600000) : odd();
        r->u.seg.last_seq = chance(900) ? UINT32_MAX : rnd(9);
        r->u.seg.packets = rnd(3) ? rnd(70000) : 0;
        r->u.seg.bytes = chance(50) ? UINT64_MAX : rnd(1u << 24);
        break;
    case PPC_RJ_NOTE:
        r->u.note.note = (uint8_t)rnd(PPC_RJN_NOTES + 2u);
        r->u.note.t_ms = odd();
        break;
    case PPC_RJ_END:
        r->u.end.why = (uint8_t)rnd(PPC_REC_ENDS + 1u);
        break;
    default:
        break;
    }
}

static void test_hostile(void)
{
    struct ppc_hist *h = ppc_hist_new();
    struct ppc_hist_info in;
    struct vec v = { 0 };
    struct ppc_rj_rec r;
    unsigned round;
    uint32_t i;
    int ok;

    put_bucket(h, 0, 1, 0, 0, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 0, 100, 0);
    put_mark(h, 1, 5);
    put_end(h, 100, PPC_REC_END_USER);
    ppc_hist_info(h, &in);
    check("before its session a journal says nothing", in.bad == 4 && !in.have_session && in.buckets == 0 && in.segs == 0 &&
                                                           !in.have_end && ppc_hist_state_at(h, 0) == PPC_HS_NOT_RECORDED);
    session(&v);
    feed_all(h, &v);
    feed_all(h, &v);
    ppc_hist_info(h, &in);
    check("a second session is bad, the first stands", in.have_session && in.bad == 5 && in.s.limit_s == 86400);
    put_bucket(h, PPC_HIST_BUCKETS, 1, 0, 0, 0);
    put_bucket(h, UINT32_MAX, 1, 0, 0, 0);
    put_bucket(h, 5, 1, 0, 0, 0);
    put_bucket(h, 5, 9, 0, 0, 0);
    put_bucket(h, 4, 9, 0, 0, 0);
    ppc_hist_info(h, &in);
    check("a bucket past the day, a second of its number, one before the last: bad, and the first stands",
          in.bad == 9 && in.buckets == 1 && in.seen == 1);
    check("a bucket that is missing: NOT RECORDED", ppc_hist_state_at(h, 45000) == PPC_HS_NOT_RECORDED);
    put_seg(h, PPC_RJ_SEG_GONE, 3, 0, 100, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 0, 0, 100, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, 50000, 40000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, PPC_HIST_MAX_MS, PPC_HIST_MAX_MS, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, 50000, PPC_HIST_MAX_MS, 0);
    ppc_hist_info(h, &in);
    check("a removal without its close, a file of no number, one that ends before it begins or past the day: bad",
          in.bad == 14 && in.segs == 0 && in.segs_gone == 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, 50000, 59000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 40000, 49000, 0);
    put_seg(h, PPC_RJ_SEG_OPEN, 3, 60000, 0, 0);
    put_seg(h, PPC_RJ_SEG_GONE, 3, 0, PPC_HIST_MAX_MS - 1u, 0);
    put_seg(h, PPC_RJ_SEG_GONE, 3, 50000, 59000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, 50000, 59000, 0);
    ppc_hist_info(h, &in);
    check("files out of their order, one removed twice or closed after it: bad; a removal counts where the close said it lay",
          in.bad == 18 && in.segs == 0 && in.segs_gone == 1 && ppc_hist_state_at(h, 55000) == PPC_HS_SUMMARY);
    put_end(h, 60000, PPC_REC_END_NONE);
    put_end(h, 60000, PPC_REC_END_LIMIT);
    put_end(h, 70000, PPC_REC_END_USER);
    put_bucket(h, 7, 1, 0, 0, 0);
    put_mark(h, 1, 5);
    put_event(h, 1, 5, 1, "");
    put_note(h, PPC_RJN_HOLD_ON, 5, 0);
    put_seg(h, PPC_RJ_SEG_OPEN, 9, 60000, 0, 0);
    ppc_hist_info(h, &in);
    check("an end in the middle: what follows it is bad, a second end too, and the first stands",
          in.bad == 25 && in.end.why == PPC_REC_END_LIMIT && in.dur_ms == 60000 && in.buckets == 1 && in.marks == 0);
    put_recovered(h, 60000);
    put_recovered(h, 90000);
    ppc_hist_info(h, &in);
    check("recovered once", in.bad == 26 && in.have_recovered && in.rec.t_ms == 60000);
    memset(&r, 0, sizeof(r));
    r.type = 200;
    ppc_hist_feed(h, &r);
    ppc_hist_feed(h, NULL);
    ppc_hist_feed(NULL, &r);
    ppc_hist_now(NULL, 5);
    ppc_hist_info(NULL, &in);
    check("a later version's record is skipped, nothing at all is nothing", !in.have_session && ppc_hist_state_at(NULL, 0) == 0 &&
                                                                                (ppc_hist_info(h, &in), in.bad == 26));
    ppc_hist_free(h);
    ppc_hist_free(NULL);

    h = begun();
    put_end(h, UINT32_MAX, PPC_REC_END_HELPER);
    ppc_hist_info(h, &in);
    check("an end at the end of time is the day's", in.dur_ms == PPC_HIST_MAX_MS);
    ppc_hist_free(h);

    h = begun();
    put_bucket(h, 0, 50, 0, 0, 0);
    put_bucket(h, 1, 50, 0, 0, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 1, 500, 12000, 0);
    put_seg(h, PPC_RJ_SEG_CLOSE, 2, 0, 19000, 0); /* a packet stamped across a step of the clock */
    put_seg(h, PPC_RJ_SEG_CLOSE, 3, 0, 0, 0);
    {
        struct ppc_rj_seg s[3];
        uint32_t n = ppc_hist_segs(h, 0, 20000, s, 3);

        ppc_hist_info(h, &in);
        check("a file that says it began before the last one ended begins where that ended, and stays kept",
              in.bad == 0 && n == 3 && s[0].t0_ms == 500 && s[1].t0_ms == 12000 && s[1].t1_ms == 19000 && s[2].t0_ms == 19000 &&
                  s[2].t1_ms == 19000 && ppc_hist_segs(h, 0, 5000, s, 3) == 1);
    }
    for (i = 1; i <= 3; i++) {
        put_seg(h, PPC_RJ_SEG_GONE, i, 0, 0, 0);
    }
    check("and its removal takes it from where it lay", ppc_hist_state_at(h, 5000) == PPC_HS_SUMMARY &&
                                                            ppc_hist_state_at(h, 15000) == PPC_HS_SUMMARY);
    ppc_hist_free(h);

    /* sums at their limits */
    h = begun();
    for (i = 0; i < 100; i++) {
        memset(&r, 0xff, sizeof(r));
        r.type = PPC_RJ_BUCKET;
        r.u.bucket.index = i;
        ppc_hist_feed(h, &r);
    }
    {
        struct ppc_evt_hist_col c;
        uint32_t a = 0;
        uint32_t z = 1000000;
        struct text t = { 0 };

        ppc_hist_cols(h, &a, &z, 1, &c);
        check("figures at their limits stay there, and their line is one", c.frames == UINT32_MAX && c.bytes == UINT64_MAX &&
              c.lost == UINT32_MAX && c.unwritten == UINT32_MAX && c.peak_bps == UINT32_MAX && c.findings == 100u * 6u * 65535u &&
              c.cls_bytes[0] == 100ull * UINT32_MAX && (c.flags & PPC_HCF_REPEAT) == 0 &&
              ask(h, &t, "hist\t%u\t0\t1000000\t1", UINT32_MAX, 0, 0, 0) == 3 && parses(&t));
        free(t.b);
    }
    ppc_hist_free(h);

    /* one id, two flows */
    h = begun();
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_FLOWS_T;
    r.u.flows.n = 3;
    for (i = 0; i < 3; i++) {
        r.u.flows.f[i] = (struct ppc_rj_flow){ .id = 7, .l4 = 6, .alen = 4, .b_port = i == 1 ? 80 : 443, .bytes_ab = 10, .packets = UINT32_MAX };
    }
    r.u.flows.f[1].a[9] = 9; /* past an IPv4 address: nothing of it */
    ppc_hist_feed(h, &r);
    {
        struct ppc_evt_hist_flow f[4];
        uint32_t minutes;
        uint32_t n = ppc_hist_flows(h, 0, 60000, f, 4, &minutes);

        check("one id with other ends is never one flow's bytes on another's", n == 3 && minutes == 1 && f[0].bytes_ab == 10 &&
                                                                                   strcmp(f[0].a, "0.0.0.0") == 0);
    }
    ppc_hist_free(h);

    for (round = 0, ok = 1; ok && round < 60; round++) {
        h = round % 8u ? begun() : ppc_hist_new();
        for (i = 0; ok && i < 4000; i++) {
            random_record(&r);
            ppc_hist_feed(h, &r);
            if (chance(5)) {
                ppc_hist_now(h, odd());
            }
            if (i % 250u == 249u) {
                ok = sound(h);
            }
        }
        ppc_hist_free(h);
    }
    check("240,000 random records: every bound and every sum holds, every answer parses", ok);
    free(v.r);
}

/* ---- whole recordings --------------------------------------------------------------------- */

static struct ppc_hist *of(const struct sim *m)
{
    struct ppc_hist *h = ppc_hist_new();

    if (!h) {
        abort();
    }
    feed_all(h, &m->v);
    if (m->c.end == END_RUNNING) {
        ppc_hist_now(h, m->now);
    }
    return h;
}

/* Live as the helper does it, with the clock running and questions between
 * the records, against the same journal read from its bytes. */
static int live_is_loaded(const struct sim *m)
{
    struct ppc_hist *a = ppc_hist_new();
    struct ppc_hist *b = ppc_hist_new();
    struct ppc_hist *c = ppc_hist_new();
    struct text t = { 0 };
    size_t len;
    uint8_t *j = bytes_of(&m->v, &len);
    uint32_t now = 0;
    uint32_t i;
    size_t cut;
    size_t got;
    int torn = 0;
    int ok;

    for (i = 0; i < m->v.n; i++) {
        ppc_hist_feed(a, &m->v.r[i]);
        if (m->v.r[i].type == PPC_RJ_BUCKET) {
            now = m->v.r[i].u.bucket.index * 10000u + 10000u;
        }
        ppc_hist_now(a, now + rnd(9000));
        if (chance(10)) {
            t.n = 0;
            ask(a, &t, "hist\t1\t0\t%u\t60", now + 1u, 0, 0, 0);
            ask(a, &t, "hevents\t1\t0\t%u\t0", now + 1u, 0, 0, 0);
            ask(a, &t, "hflows\t1\t0\t%u", now + 1u, 0, 0, 0);
        }
    }
    got = ppc_hist_load(b, j, len, &torn);
    ok = got == len && !torn && same_answers(a, b, 40);
    /* torn anywhere: what stands is whole records, and the rest is said */
    cut = PPC_RJ_HEAD_LEN + rnd((uint32_t)(len - PPC_RJ_HEAD_LEN));
    got = ppc_hist_load(c, j, cut, &torn);
    ok = ok && got >= PPC_RJ_HEAD_LEN && got <= cut && torn == (got < cut) && cut - got < PPC_RJ_REC_MAX;
    ok = ok && ppc_hist_load(c, j + 1, len - 1u, &torn) == 0 && ppc_hist_load(c, j, 10, &torn) == 0;
    free(t.b);
    free(j);
    ppc_hist_free(a);
    ppc_hist_free(b);
    ppc_hist_free(c);
    return ok;
}

static uint32_t col_states(const struct ppc_hist *h, uint32_t from, uint32_t to)
{
    struct ppc_evt_hist_col c[PPC_HIST_COLS];
    uint32_t n = ppc_hist_cols(h, &from, &to, PPC_HIST_COLS, c);
    uint32_t set = 0;
    uint32_t i;

    for (i = 0; i < n; i++) {
        set |= 1u << c[i].state;
    }
    return set;
}

static void test_recordings(struct sim *m)
{
    static const struct simcfg day = { .dur_ms = 86400300u, .quiet = 100, .frames = 900, .seg_s = 600, .hold = 30, .shed = 40,
                                       .behind = 40, .events = 15, .marks = 20, .end = END_DONE };
    static const struct simcfg rolling = { .dur_ms = 28800000u, .quiet = 100, .frames = 5000, .seg_s = 120, .keep = 40, .hold = 50,
                                           .shed = 100, .events = 20, .marks = 10, .end = END_DONE, .late = 1 };
    static const struct simcfg power = { .dur_ms = 14400000u, .quiet = 100, .frames = 800, .seg_s = 600, .behind = 200, .events = 20,
                                         .marks = 30, .end = END_CUT };
    static const struct simcfg night = { .dur_ms = 28800000u, .quiet = 990, .frames = 6, .seg_s = 600, .events = 2, .end = END_DONE };
    struct ppc_hist *h;
    struct ppc_hist_info in;
    unsigned k;
    unsigned rounds;
    int ok;
    int eq;

    simulate(m, &day);
    h = of(m);
    ppc_hist_info(h, &in);
    check("a full day and the 0.3 s its limit was seen late: 8,641 buckets, the last one short, all of it kept",
          in.buckets == 8641 && in.dur_ms == 86400300u && in.bad == 0 && in.segs_gone == 0 && in.end.why == PPC_REC_END_USER &&
              ppc_hist_state_at(h, 86400299u) != PPC_HS_NOT_RECORDED && ppc_hist_state_at(h, 86400300u) == PPC_HS_NOT_RECORDED);
    {
        uint32_t len = 0;

        check("its buckets one by one for the table, and how long the last is", ppc_hist_bucket(h, 8640, NULL, NULL, &len) == 1 &&
                  len == 300 && ppc_hist_bucket(h, 0, NULL, NULL, &len) == 1 && len == 10000 &&
                  ppc_hist_bucket(h, 8641, NULL, NULL, &len) == -1);
    }
    check("a full day equals the model over random stretches", same(m, h, 60));
    ppc_hist_free(h);
    check("a full day fed live answers as its journal loaded", live_is_loaded(m));

    simulate(m, &rolling);
    h = of(m);
    ppc_hist_info(h, &in);
    check("KEEP THE NEWEST: the old part SUMMARY ONLY, the new KEPT, files kept for marks between", in.segs_gone > 50 &&
              in.kept_from_ms != UINT32_MAX && in.kept_from_ms > 14400000u && in.segs == 40 &&
              (col_states(h, 0, in.kept_from_ms) & (1u << PPC_HS_SUMMARY)) &&
              (col_states(h, 0, in.kept_from_ms) & (1u << PPC_HS_KEPT | 1u << PPC_HS_PARTLY)) &&
              (col_states(h, in.kept_from_ms, in.dur_ms) & (1u << PPC_HS_KEPT)) &&
              !(col_states(h, in.kept_from_ms + 10000u, in.dur_ms) & (1u << PPC_HS_SUMMARY)));
    check("a rolling recording equals the model over random stretches", same(m, h, 80));
    ppc_hist_free(h);
    check("a rolling recording fed live answers as its journal loaded", live_is_loaded(m));

    simulate(m, &power);
    h = of(m);
    ppc_hist_info(h, &in);
    check("an interrupted recording: recovered, its length what the journal and the salvaged file say", in.have_recovered &&
              in.end.why == PPC_REC_END_INTERRUPTED && in.dur_ms <= 14400000u && in.dur_ms > 14300000u && in.seen > 0);
    check("an interrupted recording equals the model over random stretches", same(m, h, 80));
    ppc_hist_free(h);
    check("an interrupted recording fed live answers as its journal loaded", live_is_loaded(m));

    simulate(m, &night);
    h = of(m);
    check("a quiet night is KEPT from end to end: watched, and nothing of it is missing",
          col_states(h, 0, 28800000u) == 1u << PPC_HS_KEPT);
    check("a quiet night equals the model over random stretches", same(m, h, 60));
    ppc_hist_free(h);

    ok = 1;
    eq = 1;
    rounds = getenv("PPC_HIST_ROUNDS") ? (unsigned)atoi(getenv("PPC_HIST_ROUNDS")) : 150u;
    for (k = 0; k < rounds && ok && eq; k++) {
        uint32_t dur = 15000u + rnd(chance(200) ? 10000000u : 1200000u);
        /* never more files than there is room for: that is test_room's */
        struct simcfg c = { .dur_ms = dur, .quiet = rnd(1000), .frames = 1u + rnd(300),
                            .seg_s = 3u + dur / 800000u + rnd(120), .keep = rnd(2) ? 1u + rnd(8) : 0, .hold = rnd(400), .shed = rnd(400),
                            .behind = rnd(2500), .events = rnd(80), .marks = rnd(400), .end = (int)rnd(3), .late = (int)rnd(2) };

        simulate(m, &c);
        h = of(m);
        ok = same(m, h, 12);
        ppc_hist_free(h);
        eq = c.end == END_RUNNING || live_is_loaded(m);
        if (!ok || !eq) {
            printf("     recording %u: %u ms, end %d, keep %u, late %d\n", k, (unsigned)c.dur_ms, c.end, (unsigned)c.keep, c.late);
        }
    }
    check("150 recordings at random, ended, interrupted and running: columns, states, events, flows and files as the model", ok);
    check("and those that ended answer the same live and loaded", eq);
}

/* ---- the answers -------------------------------------------------------------------------- */

static void test_answers(struct sim *m)
{
    static const struct simcfg c = { .dur_ms = 7200000u, .quiet = 100, .frames = 500, .seg_s = 60, .keep = 30, .behind = 300,
                                     .events = 100, .marks = 60, .end = END_DONE };
    struct ppc_hist *h;
    struct ppc_hist *none = ppc_hist_new();
    struct ppc_evt_rec_info ri;
    struct ppc_hist_info in;
    struct ppc_evt e;
    struct ppc_cmd cmd;
    struct text t = { 0 };
    char line[PPC_LINE_MAX];
    int n;

    simulate(m, &c);
    h = of(m);
    ppc_hist_info(h, &in);
    n = ask(h, &t, "hist\t5\t%u\t%u\t120", 5000, 7200000, 0, 0);
    snprintf(line, sizeof(line), "hist.begin\t5\t0\t7200000\t120\t7200000\t10000\n");
    check("hist: begin with whole buckets and the recording's length, a line a column, end",
          n == 122 && t.lines == 122 && strncmp(t.b, line, strlen(line)) == 0 && strstr(t.b, "\nhist.end\t5\n") && parses(&t));
    t.n = 0;
    t.lines = 0;
    n = ask(h, &t, "hevents\t6\t0\t7200000\t0", 0, 0, 0, 0);
    check("hevents: a page of 32 at most, then how many there are", n == 33 && strncmp(t.b, "hist.evt\t6\t0\t", 13) == 0 &&
                                                                        strstr(t.b, "\nhist.evts.end\t6\t") && parses(&t));
    t.n = 0;
    n = ask(h, &t, "hevents\t6\t0\t7200000\t%u", 1000000, 0, 0, 0);
    check("hevents past the last: none, and how many there are", n == 1 && strncmp(t.b, "hist.evts.end\t6\t", 16) == 0);
    t.n = 0;
    n = ask(h, &t, "hflows\t7\t0\t7200000", 0, 0, 0, 0);
    check("hflows: twelve at most, then the minutes read", n == 13 && strstr(t.b, "\nhist.flows.end\t7\t120\n") && parses(&t));
    t.n = 0;
    t.lines = 0;
    t.stop = 4;
    n = ask(h, &t, "hist\t5\t0\t7200000\t120", 0, 0, 0, 0);
    check("a refused line ends the answer", n == -1 && t.lines == 3);
    t.stop = 0;
    t.lines = 0;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = PPC_CMD_STOP;
    check("no history, no session, another command: -1 and nothing written",
          ask(NULL, &t, "hist\t5\t0\t10\t1", 0, 0, 0, 0) == -1 && ask(none, &t, "hflows\t5\t0\t10", 0, 0, 0, 0) == -1 &&
              ppc_hist_answer(h, &cmd, take, &t) == -1 && t.lines == 0 && ppc_hist_rec_info(none, &ri) == -1);
    n = ppc_hist_rec_info(h, &ri);
    check("rec.info: the session's figures, as a line that parses back", n == 0 && ri.start_wall_s == 1797408900u &&
              ri.dur_ms == 7200000 && strcmp(ri.iface, "eth0") == 0 && ri.live && !ri.recovered && ri.losses_known &&
              ri.seen == in.end.seen && ri.lost == in.end.kdrop && ri.marks == in.marks && ri.events == in.events &&
              ppc_evt_format_rec_info(line, sizeof(line), &ri) > 0 && (line[strlen(line) - 1u] = '\0', 1) &&
              ppc_evt_parse(line, &e) == PPC_EVT_REC_INFO && memcmp(&e.u.rec_info, &ri, sizeof(ri)) == 0);
    ppc_hist_free(h);
    h = begun();
    put_bucket(h, 0, 5, 0, 0, 0);
    put_recovered(h, 10000);
    {
        struct ppc_rj_rec r;

        /* as recovery counts: of five written, three in a file */
        memset(&r, 0, sizeof(r));
        r.type = PPC_RJ_END;
        r.u.end = (struct ppc_rj_end){ .t_ms = 10000, .why = PPC_REC_END_INTERRUPTED, .seen = 5, .stored = 5, .written = 3, .unwritten = 2 };
        ppc_hist_feed(h, &r);
        ppc_hist_info(h, &in);
        check("what was written is the end's word, also when the buckets say more", in.packets_written == 3 &&
                                                                                        in.packets_unwritten == 2 && in.seen == 5);
    }
    ppc_hist_rec_info(h, &ri);
    check("rec.info of an interrupted one: recovered, what was cut of the file and the journal, its counts the buckets'",
          ri.recovered && ri.salvaged_packets == 42 && ri.cut_bytes == 12 && ri.seen == 5 && ri.losses_known);
    ppc_hist_free(h);
    ppc_hist_free(none);
    free(t.b);
}

/* ---- what it costs, here ------------------------------------------------------------------ */

static double ms_now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static void bench(struct sim *m)
{
    static const struct simcfg day = { .dur_ms = 86400000u, .quiet = 50, .frames = 8000, .seg_s = 60, .keep = 300, .hold = 40,
                                       .shed = 40, .behind = 40, .events = 160, .marks = 20, .end = END_DONE };
    static const char *const q[3] = { "hist\t1\t0\t86400000\t120", "hevents\t1\t0\t86400000\t1500", "hflows\t1\t0\t86400000" };
    struct ppc_hist *h = NULL;
    struct text t = { 0 };
    double t0;
    double feed;
    double load;
    double ans[3];
    size_t len;
    uint8_t *j;
    unsigned i;
    unsigned k;
    int torn;

    simulate(m, &day);
    j = bytes_of(&m->v, &len);
    t0 = ms_now();
    for (i = 0; i < 20; i++) {
        ppc_hist_free(h);
        h = ppc_hist_new();
        feed_all(h, &m->v);
    }
    feed = (ms_now() - t0) / 20.0;
    t0 = ms_now();
    for (i = 0; i < 20; i++) {
        ppc_hist_free(h);
        h = ppc_hist_new();
        ppc_hist_load(h, j, len, &torn);
    }
    load = (ms_now() - t0) / 20.0;
    for (k = 0; k < 3; k++) {
        t0 = ms_now();
        for (i = 0; i < 50; i++) {
            t.n = 0;
            ask(h, &t, q[k], 0, 0, 0, 0);
        }
        ans[k] = (ms_now() - t0) / 50.0;
    }
    printf("bench (this host, never a K230's): a day of %u records, %.2f MB of journal: fed in %.2f ms, loaded from its bytes "
           "in %.2f ms; hist of 120 columns %.3f ms, hevents %.3f ms, hflows %.3f ms; ppc_hist_bytes() %u (%.2f MiB)\n",
           (unsigned)m->v.n, (double)len / 1e6, feed, load, ans[0], ans[1], ans[2], (unsigned)ppc_hist_bytes(),
           (double)ppc_hist_bytes() / 1048576.0);
    check("the history is at most 2 MiB", ppc_hist_bytes() <= 2u * 1024u * 1024u);
    ppc_hist_free(h);
    free(t.b);
    free(j);
}

int main(void)
{
    static struct sim m;

    m.s = calloc(SMAX, sizeof(*m.s));
    if (!m.s) {
        abort();
    }
    test_states();
    test_columns();
    test_room();
    test_hostile();
    test_recordings(&m);
    test_answers(&m);
    bench(&m);
    free(m.s);
    free(m.v.r);
    printf("ppc_hist_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
