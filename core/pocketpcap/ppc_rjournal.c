/*
 * pocketpcap recording journal: see ppc_rjournal.h.
 *
 * A record is written and read field by field, little-endian, by one pair of
 * functions a type (put_*, get_*) that name the same fields in the same
 * order. What may be written is what may be read: rec_ok() holds both ways,
 * so a record that was put is a record that can be got, and the same.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_rjournal.h"

#include <string.h>

/* The arrays of a bucket are the file's: another count is another version. */
_Static_assert(PPC_CLASS_COUNT == 8 && PPC_SIGNAL_COUNT == 6, "a bucket's layout changed: PPC_RJ_VERSION");

static const uint8_t head_magic[8] = { 'P', 'S', 'J', 'R', 'N', 'L', '1', '\n' };

uint32_t ppc_rj_crc32(uint32_t crc, const uint8_t *p, size_t n)
{
    /* the reflected IEEE polynomial 0xedb88320, four bits at a time */
    static const uint32_t t[16] = { 0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu, 0x76dc4190u, 0x6b6b51f4u,
                                    0x4db26158u, 0x5005713cu, 0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
                                    0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu };
    size_t i;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        crc = (crc >> 4) ^ t[crc & 15u];
        crc = (crc >> 4) ^ t[crc & 15u];
    }
    return ~crc;
}

/* ---- bytes ------------------------------------------------------------------------------- */

struct wr {
    uint8_t *b;
    size_t cap;
    size_t n;
    int bad; /* out of room, or a text that cannot be written */
};

static void p_raw(struct wr *w, const void *p, size_t n)
{
    if (w->bad || n > w->cap - w->n) {
        w->bad = 1;
        return;
    }
    if (n) {
        memcpy(w->b + w->n, p, n);
    }
    w->n += n;
}

static void p8(struct wr *w, uint8_t v)
{
    p_raw(w, &v, 1);
}

static void p16(struct wr *w, uint16_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };

    p_raw(w, b, 2);
}

static void p32(struct wr *w, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };

    p_raw(w, b, 4);
}

static void p64(struct wr *w, uint64_t v)
{
    p32(w, (uint32_t)v);
    p32(w, (uint32_t)(v >> 32));
}

static int plain(const char *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (s[i] < 0x20 || s[i] > 0x7e) {
            return 0;
        }
    }
    return 1;
}

/* A text of a field of cap bytes: its length in a byte, then itself. */
static void p_text(struct wr *w, const char *s, size_t cap)
{
    const char *end = memchr(s, '\0', cap);
    size_t n = end ? (size_t)(end - s) : 0;

    if (!end || !plain(s, n)) {
        w->bad = 1;
        return;
    }
    p8(w, (uint8_t)n);
    p_raw(w, s, n);
}

struct rd {
    const uint8_t *b;
    size_t n;
    size_t at;
    int bad; /* a read past the payload, or a text that is not one */
};

static const uint8_t *g_raw(struct rd *r, size_t n)
{
    const uint8_t *p = r->b + r->at;

    if (r->bad || n > r->n - r->at) {
        r->bad = 1;
        return NULL;
    }
    r->at += n;
    return p;
}

static uint8_t g8(struct rd *r)
{
    const uint8_t *p = g_raw(r, 1);

    return p ? p[0] : 0;
}

static uint16_t g16(struct rd *r)
{
    const uint8_t *p = g_raw(r, 2);

    return p ? (uint16_t)(p[0] | (p[1] << 8)) : 0;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t g32(struct rd *r)
{
    const uint8_t *p = g_raw(r, 4);

    return p ? le32(p) : 0;
}

static uint64_t g64(struct rd *r)
{
    uint64_t lo = g32(r);

    return lo | ((uint64_t)g32(r) << 32);
}

static void g_text(struct rd *r, char *s, size_t cap)
{
    size_t n = g8(r);
    const uint8_t *p;

    if (n >= cap) {
        r->bad = 1;
        return;
    }
    p = g_raw(r, n);
    if (!p || !plain((const char *)p, n)) {
        r->bad = 1;
        return;
    }
    memcpy(s, p, n);
    s[n] = '\0';
}

/* ---- each type ---------------------------------------------------------------------------- */

static void put_session(struct wr *w, const struct ppc_rj_session *s)
{
    p64(w, s->start_wall_ns);
    p64(w, s->budget);
    p32(w, s->limit_s);
    p32(w, s->lead_ms);
    p16(w, s->proto);
    p8(w, s->roll);
    p8(w, s->cfilter);
    p8(w, s->live);
    p8(w, s->mirror ? 2u : s->wireless); /* the link: 0 wired, 1 Wi-Fi, 2 a mirror port (protocol 15) */
    p_text(w, s->iface, sizeof(s->iface));
    p_text(w, s->version, sizeof(s->version));
}

static void get_session(struct rd *r, struct ppc_rj_session *s)
{
    s->start_wall_ns = g64(r);
    s->budget = g64(r);
    s->limit_s = g32(r);
    s->lead_ms = g32(r);
    s->proto = g16(r);
    s->roll = g8(r);
    s->cfilter = g8(r);
    s->live = g8(r);
    s->wireless = g8(r);
    s->mirror = s->wireless == 2;
    if (s->mirror) {
        s->wireless = 0;
    }
    g_text(r, s->iface, sizeof(s->iface));
    g_text(r, s->version, sizeof(s->version));
}

static void put_bucket(struct wr *w, const struct ppc_rj_bucket *b)
{
    unsigned i;

    p32(w, b->index);
    p32(w, b->frames);
    p64(w, b->bytes);
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        p32(w, b->cls_bytes[i]);
    }
    p32(w, b->peak_bytes);
    p32(w, b->peak_frames);
    p32(w, b->written);
    p32(w, b->unwritten);
    p32(w, b->shed);
    p32(w, b->held);
    p32(w, b->kdrop);
    p32(w, b->ifdrop);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        p16(w, b->findings[i]);
    }
    p16(w, b->flows_active);
    p16(w, b->flows_new);
    p8(w, b->flags);
}

static void get_bucket(struct rd *r, struct ppc_rj_bucket *b)
{
    unsigned i;

    b->index = g32(r);
    b->frames = g32(r);
    b->bytes = g64(r);
    for (i = 0; i < PPC_CLASS_COUNT; i++) {
        b->cls_bytes[i] = g32(r);
    }
    b->peak_bytes = g32(r);
    b->peak_frames = g32(r);
    b->written = g32(r);
    b->unwritten = g32(r);
    b->shed = g32(r);
    b->held = g32(r);
    b->kdrop = g32(r);
    b->ifdrop = g32(r);
    for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
        b->findings[i] = g16(r);
    }
    b->flows_active = g16(r);
    b->flows_new = g16(r);
    b->flags = g8(r);
}

static void put_event(struct wr *w, const struct ppc_rj_event *e)
{
    p32(w, e->id);
    p32(w, e->t_ms);
    p32(w, e->first_ms);
    p32(w, e->count);
    p32(w, e->seq);
    p32(w, e->seq2);
    p8(w, e->src);
    p8(w, e->kind);
    p8(w, e->sev);
    p_text(w, e->a, sizeof(e->a));
    p_text(w, e->b, sizeof(e->b));
    p_text(w, e->mac, sizeof(e->mac));
    p_text(w, e->mac2, sizeof(e->mac2));
}

static void get_event(struct rd *r, struct ppc_rj_event *e)
{
    e->id = g32(r);
    e->t_ms = g32(r);
    e->first_ms = g32(r);
    e->count = g32(r);
    e->seq = g32(r);
    e->seq2 = g32(r);
    e->src = g8(r);
    e->kind = g8(r);
    e->sev = g8(r);
    g_text(r, e->a, sizeof(e->a));
    g_text(r, e->b, sizeof(e->b));
    g_text(r, e->mac, sizeof(e->mac));
    g_text(r, e->mac2, sizeof(e->mac2));
}

/* An address takes its own 4 or 16 bytes, so an IPv4 minute is short. */
static void put_flows(struct wr *w, const struct ppc_rj_flows *f)
{
    unsigned i;

    p32(w, f->index);
    p32(w, f->active);
    p8(w, f->n);
    for (i = 0; i < f->n; i++) {
        const struct ppc_rj_flow *x = &f->f[i];

        p32(w, x->id);
        p8(w, x->l4);
        p8(w, x->alen);
        p_raw(w, x->a, x->alen);
        p_raw(w, x->b, x->alen);
        p16(w, x->a_port);
        p16(w, x->b_port);
        p32(w, x->bytes_ab);
        p32(w, x->bytes_ba);
        p32(w, x->packets);
    }
}

static void get_flows(struct rd *r, struct ppc_rj_flows *f)
{
    unsigned i;

    f->index = g32(r);
    f->active = g32(r);
    f->n = g8(r);
    if (f->n > PPC_RJ_FLOWS) {
        r->bad = 1;
        return;
    }
    for (i = 0; i < f->n; i++) {
        struct ppc_rj_flow *x = &f->f[i];
        const uint8_t *p;

        x->id = g32(r);
        x->l4 = g8(r);
        x->alen = g8(r);
        if (x->alen != 4 && x->alen != 16) {
            r->bad = 1;
            return;
        }
        p = g_raw(r, x->alen * 2u);
        if (!p) {
            return;
        }
        memcpy(x->a, p, x->alen);
        memcpy(x->b, p + x->alen, x->alen);
        x->a_port = g16(r);
        x->b_port = g16(r);
        x->bytes_ab = g32(r);
        x->bytes_ba = g32(r);
        x->packets = g32(r);
    }
}

static void put_seg(struct wr *w, const struct ppc_rj_seg *s, int whole)
{
    p32(w, s->n);
    p32(w, s->t0_ms);
    p32(w, s->first_seq);
    if (whole) {
        p32(w, s->t1_ms);
        p32(w, s->last_seq);
        p32(w, s->packets);
        p64(w, s->bytes);
        p8(w, s->flags);
    }
}

static void get_seg(struct rd *r, struct ppc_rj_seg *s, int whole)
{
    s->n = g32(r);
    s->t0_ms = g32(r);
    s->first_seq = g32(r);
    if (whole) {
        s->t1_ms = g32(r);
        s->last_seq = g32(r);
        s->packets = g32(r);
        s->bytes = g64(r);
        s->flags = g8(r);
    }
}

static void put_end(struct wr *w, const struct ppc_rj_end *e)
{
    p32(w, e->t_ms);
    p8(w, e->why);
    p8(w, e->losses_known);
    p64(w, e->seen);
    p64(w, e->stored);
    p64(w, e->held);
    p64(w, e->shed);
    p64(w, e->kdrop);
    p64(w, e->ifdrop);
    p64(w, e->written);
    p64(w, e->unwritten);
    p64(w, e->removed);
    p32(w, e->segments);
    p32(w, e->segments_gone);
    p64(w, e->bytes_kept);
    p64(w, e->bytes_written);
}

static void get_end(struct rd *r, struct ppc_rj_end *e)
{
    e->t_ms = g32(r);
    e->why = g8(r);
    e->losses_known = g8(r);
    e->seen = g64(r);
    e->stored = g64(r);
    e->held = g64(r);
    e->shed = g64(r);
    e->kdrop = g64(r);
    e->ifdrop = g64(r);
    e->written = g64(r);
    e->unwritten = g64(r);
    e->removed = g64(r);
    e->segments = g32(r);
    e->segments_gone = g32(r);
    e->bytes_kept = g64(r);
    e->bytes_written = g64(r);
}

static void put_recovered(struct wr *w, const struct ppc_rj_recovered *v)
{
    p32(w, v->t_ms);
    p32(w, v->salvaged_seg);
    p32(w, v->salvaged_packets);
    p32(w, v->cut_bytes);
    p32(w, v->journal_cut);
    p32(w, v->missing);
}

static void get_recovered(struct rd *r, struct ppc_rj_recovered *v)
{
    v->t_ms = g32(r);
    v->salvaged_seg = g32(r);
    v->salvaged_packets = g32(r);
    v->cut_bytes = g32(r);
    v->journal_cut = g32(r);
    v->missing = g32(r);
}

/* ---- what may be in one ------------------------------------------------------------------- */

#define BUCKET_FLAGS (PPC_RJB_LOSS_UNKNOWN | PPC_RJB_SHED | PPC_RJB_HOLD | PPC_RJB_UNWRITTEN | PPC_RJB_SHORT)
#define SEG_FLAGS (PPC_RJS_PROTECTED | PPC_RJS_SALVAGED)

/* Each field inside its own range: the enums, the flags, a file's number,
 * and an index whose end is still a time in 32 bits of ms. How two fields
 * or two records stand to each other is the history's to weigh. */
static int rec_ok(const struct ppc_rj_rec *r)
{
    switch (r->type) {
    case PPC_RJ_SESSION:
        return r->u.session.limit_s <= PPC_REC_LIMIT_MAX_S &&
               r->u.session.budget <= (uint64_t)PPC_REC_BUDGET_MAX_MIB << 20 && r->u.session.roll < PPC_REC_FULLS &&
               r->u.session.cfilter < PPC_CFILTER_COUNT && r->u.session.live <= 1 && r->u.session.wireless <= 1 &&
               r->u.session.mirror <= 1 && !(r->u.session.mirror && r->u.session.wireless) &&
               (r->u.session.iface[0] == '\0' || ppc_iface_ok(r->u.session.iface));
    case PPC_RJ_BUCKET:
        return r->u.bucket.index < UINT32_MAX / PPC_RJ_BUCKET_MS && (r->u.bucket.flags & ~BUCKET_FLAGS) == 0;
    case PPC_RJ_EVENT:
        return (r->u.event.src == PPC_RJ_SRC_NET || r->u.event.src == PPC_RJ_SRC_PORT) && r->u.event.kind != 0 &&
               r->u.event.kind < (r->u.event.src == PPC_RJ_SRC_NET ? (int)PPC_NK_COUNT : (int)PPC_PK_COUNT) &&
               r->u.event.sev <= PPC_NS_WARN;
    case PPC_RJ_FLOWS_T:
        return r->u.flows.index < UINT32_MAX / PPC_RJ_FLOWS_MS; /* n and alen: where they are read */
    case PPC_RJ_SEG_OPEN:
    case PPC_RJ_SEG_CLOSE:
    case PPC_RJ_SEG_GONE:
        return r->u.seg.n >= 1 && r->u.seg.n <= 999999u && (r->u.seg.flags & ~SEG_FLAGS) == 0;
    case PPC_RJ_END:
        return r->u.end.why != PPC_REC_END_NONE && r->u.end.why < PPC_REC_ENDS && r->u.end.losses_known <= 1;
    default:
        return 1; /* MARK, NOTE, RECOVERED: any figure, and any note */
    }
}

/* ---- records ------------------------------------------------------------------------------ */

int ppc_rj_head(uint8_t *buf, size_t cap)
{
    if (!buf || cap < PPC_RJ_HEAD_LEN) {
        return -1;
    }
    memset(buf, 0, PPC_RJ_HEAD_LEN);
    memcpy(buf, head_magic, sizeof(head_magic));
    buf[8] = (uint8_t)PPC_RJ_VERSION;
    buf[9] = (uint8_t)(PPC_RJ_VERSION >> 8);
    return (int)PPC_RJ_HEAD_LEN;
}

int ppc_rj_head_ok(const uint8_t *buf, size_t n)
{
    uint8_t want[PPC_RJ_HEAD_LEN];

    ppc_rj_head(want, sizeof(want));
    return buf && n >= PPC_RJ_HEAD_LEN && memcmp(buf, want, sizeof(want)) == 0 ? 0 : -1;
}

int ppc_rj_put(uint8_t *buf, size_t cap, const struct ppc_rj_rec *r)
{
    struct wr w;
    uint32_t len;
    uint32_t crc;

    if (!buf || !r || cap < PPC_RJ_REC_HEAD) {
        return -1;
    }
    memset(&w, 0, sizeof(w));
    w.b = buf;
    w.cap = cap < PPC_RJ_REC_MAX ? cap : PPC_RJ_REC_MAX;
    w.n = PPC_RJ_REC_HEAD;
    switch (r->type) {
    case PPC_RJ_SESSION:
        put_session(&w, &r->u.session);
        break;
    case PPC_RJ_BUCKET:
        put_bucket(&w, &r->u.bucket);
        break;
    case PPC_RJ_EVENT:
        put_event(&w, &r->u.event);
        break;
    case PPC_RJ_FLOWS_T: {
        unsigned i;

        if (r->u.flows.n > PPC_RJ_FLOWS) {
            return -1;
        }
        for (i = 0; i < r->u.flows.n; i++) {
            if (r->u.flows.f[i].alen != 4 && r->u.flows.f[i].alen != 16) {
                return -1;
            }
        }
        put_flows(&w, &r->u.flows);
        break;
    }
    case PPC_RJ_MARK:
        p32(&w, r->u.mark.id);
        p32(&w, r->u.mark.at_ms);
        break;
    case PPC_RJ_SEG_OPEN:
    case PPC_RJ_SEG_CLOSE:
    case PPC_RJ_SEG_GONE:
        put_seg(&w, &r->u.seg, r->type != PPC_RJ_SEG_OPEN);
        break;
    case PPC_RJ_NOTE:
        p32(&w, r->u.note.t_ms);
        p8(&w, r->u.note.note);
        p64(&w, (uint64_t)r->u.note.value);
        break;
    case PPC_RJ_END:
        put_end(&w, &r->u.end);
        break;
    case PPC_RJ_RECOVERED:
        put_recovered(&w, &r->u.recovered);
        break;
    default:
        return -1;
    }
    /* the texts are whole once they are written, so rec_ok() may read them */
    if (w.bad || !rec_ok(r)) {
        return -1;
    }
    len = (uint32_t)(w.n - PPC_RJ_REC_HEAD);
    buf[0] = r->type;
    buf[1] = 0;
    buf[2] = (uint8_t)len;
    buf[3] = (uint8_t)(len >> 8);
    crc = ppc_rj_crc32(ppc_rj_crc32(0, buf, 4), buf + PPC_RJ_REC_HEAD, len);
    buf[4] = (uint8_t)crc;
    buf[5] = (uint8_t)(crc >> 8);
    buf[6] = (uint8_t)(crc >> 16);
    buf[7] = (uint8_t)(crc >> 24);
    return (int)w.n;
}

int ppc_rj_get(const uint8_t *buf, size_t n, struct ppc_rj_rec *r)
{
    struct rd d;
    uint32_t len;

    memset(r, 0, sizeof(*r));
    if (!buf || n < PPC_RJ_REC_HEAD) {
        return 0;
    }
    len = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    if (buf[0] == 0 || buf[1] != 0 || len > PPC_RJ_REC_MAX - PPC_RJ_REC_HEAD) {
        return -1;
    }
    if (len > n - PPC_RJ_REC_HEAD) {
        return 0;
    }
    if (ppc_rj_crc32(ppc_rj_crc32(0, buf, 4), buf + PPC_RJ_REC_HEAD, len) != le32(buf + 4)) {
        return -1;
    }
    r->type = buf[0];
    if (r->type >= PPC_RJ_TYPES) {
        return (int)(PPC_RJ_REC_HEAD + len); /* a later version's: the caller skips it */
    }
    memset(&d, 0, sizeof(d));
    d.b = buf + PPC_RJ_REC_HEAD;
    d.n = len;
    switch (r->type) {
    case PPC_RJ_SESSION:
        get_session(&d, &r->u.session);
        break;
    case PPC_RJ_BUCKET:
        get_bucket(&d, &r->u.bucket);
        break;
    case PPC_RJ_EVENT:
        get_event(&d, &r->u.event);
        break;
    case PPC_RJ_FLOWS_T:
        get_flows(&d, &r->u.flows);
        break;
    case PPC_RJ_MARK:
        r->u.mark.id = g32(&d);
        r->u.mark.at_ms = g32(&d);
        break;
    case PPC_RJ_SEG_OPEN:
    case PPC_RJ_SEG_CLOSE:
    case PPC_RJ_SEG_GONE:
        get_seg(&d, &r->u.seg, r->type != PPC_RJ_SEG_OPEN);
        break;
    case PPC_RJ_NOTE:
        r->u.note.t_ms = g32(&d);
        r->u.note.note = g8(&d);
        r->u.note.value = (int64_t)g64(&d);
        break;
    case PPC_RJ_END:
        get_end(&d, &r->u.end);
        break;
    default: /* PPC_RJ_RECOVERED */
        get_recovered(&d, &r->u.recovered);
        break;
    }
    /* Its type's length: every byte read, and none left over. */
    if (d.bad || d.at != d.n || !rec_ok(r)) {
        memset(r, 0, sizeof(*r));
        return -1;
    }
    return (int)(PPC_RJ_REC_HEAD + len);
}
