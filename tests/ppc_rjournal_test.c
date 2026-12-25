/*
 * The recording journal's bytes (core/pocketpcap/ppc_rjournal.h;
 * docs/apps/packetshark/RECORDER.md §2).
 *
 * What is checked:
 *   - the head, the CRC against its published check value and against a
 *     bit-by-bit one, and one record's bytes by hand (little-endian, the
 *     order of its fields);
 *   - every type: what is put is what is got, over many random records and
 *     at the ends of every field;
 *   - every type: every torn length is "no whole record yet", every flipped
 *     bit is never a record, also with more bytes behind it;
 *   - a right CRC over wrong contents: a length that is not its type's, a
 *     field past its range, a text that is not printable ASCII; each
 *     refused both ways, and nothing of it handed on;
 *   - a type of a later version is handed on as its type alone;
 *   - a whole journal read record by record, cut at every byte.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_rjournal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static uint64_t rng = 0x2545f4914f6cdd1dull;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

static uint64_t rnd64(void)
{
    return ((uint64_t)rnd() << 32) | rnd();
}

/* Small, large and edge figures alike. */
static uint32_t any32(void)
{
    switch (rnd() % 4u) {
    case 0:
        return 0;
    case 1:
        return UINT32_MAX;
    case 2:
        return rnd() % 1000u;
    default:
        return rnd();
    }
}

static uint64_t any64(void)
{
    return rnd() % 4u == 0 ? UINT64_MAX : rnd64() >> (rnd() % 64u);
}

static void any_text(char *s, size_t cap)
{
    size_t n = rnd() % 4u == 0 ? cap - 1 : rnd() % cap;
    size_t i;

    for (i = 0; i < n; i++) {
        s[i] = (char)(0x20 + rnd() % 0x5fu);
    }
}

static const char *const type_name[PPC_RJ_TYPES] = { "",     "SESSION",  "BUCKET",    "EVENT",    "FLOWS", "MARK",
                                                     "SEG_OPEN", "SEG_CLOSE", "SEG_GONE", "NOTE",  "END",
                                                     "RECOVERED" };

static void any_record(unsigned type, struct ppc_rj_rec *r)
{
    unsigned i;
    unsigned k;

    memset(r, 0, sizeof(*r));
    r->type = (uint8_t)type;
    switch (type) {
    case PPC_RJ_SESSION: {
        struct ppc_rj_session *s = &r->u.session;

        s->start_wall_ns = any64();
        s->budget = rnd64() % (((uint64_t)PPC_REC_BUDGET_MAX_MIB << 20) + 1u);
        s->limit_s = rnd() % (PPC_REC_LIMIT_MAX_S + 1u);
        s->lead_ms = any32();
        s->proto = (uint16_t)rnd();
        s->roll = (uint8_t)(rnd() % PPC_REC_FULLS);
        s->cfilter = (uint8_t)(rnd() % PPC_CFILTER_COUNT);
        s->live = rnd() & 1u;
        s->wireless = rnd() & 1u;
        s->mirror = !s->wireless && (rnd() & 1u);
        snprintf(s->iface, sizeof(s->iface), "%s", rnd() % 3u == 0 ? "" : rnd() & 1u ? "eth0" : "wlx0123456789ab");
        any_text(s->version, sizeof(s->version));
        break;
    }
    case PPC_RJ_BUCKET: {
        struct ppc_rj_bucket *b = &r->u.bucket;

        b->index = rnd() & 1u ? rnd() % 8640u : UINT32_MAX / PPC_RJ_BUCKET_MS - 1u;
        b->frames = any32();
        b->bytes = any64();
        for (i = 0; i < PPC_CLASS_COUNT; i++) {
            b->cls_bytes[i] = any32();
        }
        b->peak_bytes = any32();
        b->peak_frames = any32();
        b->written = any32();
        b->unwritten = any32();
        b->shed = any32();
        b->held = any32();
        b->kdrop = any32();
        b->ifdrop = any32();
        for (i = 0; i < PPC_SIGNAL_COUNT; i++) {
            b->findings[i] = (uint16_t)rnd();
        }
        b->flows_active = (uint16_t)rnd();
        b->flows_new = (uint16_t)rnd();
        b->flags = (uint8_t)(rnd() & 0x1fu);
        break;
    }
    case PPC_RJ_EVENT: {
        struct ppc_rj_event *e = &r->u.event;

        e->id = any32();
        e->t_ms = any32();
        e->first_ms = any32();
        e->count = any32();
        e->seq = any32();
        e->seq2 = any32();
        e->src = rnd() & 1u ? PPC_RJ_SRC_NET : PPC_RJ_SRC_PORT;
        e->kind = (uint8_t)(1u + rnd() % ((e->src == PPC_RJ_SRC_NET ? (unsigned)PPC_NK_COUNT : (unsigned)PPC_PK_COUNT) - 1u));
        e->sev = rnd() & 1u;
        any_text(e->a, sizeof(e->a));
        any_text(e->b, sizeof(e->b));
        any_text(e->mac, sizeof(e->mac));
        any_text(e->mac2, sizeof(e->mac2));
        break;
    }
    case PPC_RJ_FLOWS_T: {
        struct ppc_rj_flows *f = &r->u.flows;

        f->index = rnd() & 1u ? rnd() % 1440u : UINT32_MAX / PPC_RJ_FLOWS_MS - 1u;
        f->active = any32();
        f->n = (uint8_t)(rnd() % (PPC_RJ_FLOWS + 1u));
        for (i = 0; i < f->n; i++) {
            struct ppc_rj_flow *x = &f->f[i];

            x->id = any32();
            x->l4 = (uint8_t)rnd();
            x->alen = rnd() & 1u ? 4 : 16;
            for (k = 0; k < x->alen; k++) {
                x->a[k] = (uint8_t)rnd();
                x->b[k] = (uint8_t)rnd();
            }
            x->a_port = (uint16_t)rnd();
            x->b_port = (uint16_t)rnd();
            x->bytes_ab = any32();
            x->bytes_ba = any32();
            x->packets = any32();
        }
        break;
    }
    case PPC_RJ_MARK:
        r->u.mark.id = any32();
        r->u.mark.at_ms = any32();
        break;
    case PPC_RJ_SEG_OPEN:
    case PPC_RJ_SEG_CLOSE:
    case PPC_RJ_SEG_GONE: {
        struct ppc_rj_seg *s = &r->u.seg;

        s->n = 1u + rnd() % 999999u;
        s->t0_ms = any32();
        s->first_seq = any32();
        if (type != PPC_RJ_SEG_OPEN) {
            s->t1_ms = any32();
            s->last_seq = any32();
            s->packets = any32();
            s->bytes = any64();
            s->flags = (uint8_t)(rnd() & 3u);
        }
        break;
    }
    case PPC_RJ_NOTE:
        r->u.note.t_ms = any32();
        r->u.note.note = (uint8_t)rnd(); /* one this version does not know is kept */
        r->u.note.value = (int64_t)rnd64();
        break;
    case PPC_RJ_END: {
        struct ppc_rj_end *e = &r->u.end;

        e->t_ms = any32();
        e->why = (uint8_t)(1u + rnd() % (PPC_REC_ENDS - 1u));
        e->losses_known = rnd() & 1u;
        e->seen = any64();
        e->stored = any64();
        e->held = any64();
        e->shed = any64();
        e->kdrop = any64();
        e->ifdrop = any64();
        e->written = any64();
        e->unwritten = any64();
        e->removed = any64();
        e->segments = any32();
        e->segments_gone = any32();
        e->bytes_kept = any64();
        e->bytes_written = any64();
        break;
    }
    default:
        r->u.recovered.t_ms = any32();
        r->u.recovered.salvaged_seg = any32();
        r->u.recovered.salvaged_packets = any32();
        r->u.recovered.cut_bytes = any32();
        r->u.recovered.journal_cut = any32();
        r->u.recovered.missing = any32();
        break;
    }
}

/* Give bytes that were changed the length and CRC a whole record has. */
static void seal(uint8_t *b, uint32_t len)
{
    uint32_t crc;

    b[2] = (uint8_t)len;
    b[3] = (uint8_t)(len >> 8);
    crc = ppc_rj_crc32(ppc_rj_crc32(0, b, 4), b + PPC_RJ_REC_HEAD, len);
    b[4] = (uint8_t)crc;
    b[5] = (uint8_t)(crc >> 8);
    b[6] = (uint8_t)(crc >> 16);
    b[7] = (uint8_t)(crc >> 24);
}

static int blank(const struct ppc_rj_rec *r)
{
    static const struct ppc_rj_rec none;

    return memcmp(r, &none, sizeof(none)) == 0;
}

/* Exactly n bytes on the heap, so a read past them is a finding under ASan. */
static int get_exact(const uint8_t *b, size_t n, struct ppc_rj_rec *r)
{
    uint8_t *h = malloc(n ? n : 1);
    int rc;

    if (!h) {
        abort();
    }
    memcpy(h, b, n);
    rc = ppc_rj_get(h, n, r);
    free(h);
    return rc;
}

/* ---- the fixed bytes ------------------------------------------------------------------------ */

static uint32_t crc_by_bit(const uint8_t *p, size_t n)
{
    uint32_t c = 0xffffffffu;
    int k;

    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++) {
            c = (c >> 1) ^ ((c & 1u) ? 0xedb88320u : 0);
        }
    }
    return ~c;
}

static void fixed_bytes(void)
{
    static const uint8_t head[16] = { 'P', 'S', 'J', 'R', 'N', 'L', '1', '\n', 1, 0, 0, 0, 0, 0, 0, 0 };
    /* SEG_CLOSE: n, t0, first_seq, t1, last_seq, packets, bytes, flags */
    static const uint8_t seg[8 + 33] = { 7,    0,    33,   0,    0,    0,    0,    0,    /* CRC below */
                                         0x40, 0xe2, 0x01, 0x00, 0x04, 0x03, 0x02, 0x01, 0x0d, 0x0c, 0x0b, 0x0a,
                                         0x08, 0x07, 0x06, 0x05, 0x11, 0x10, 0x0f, 0x0e, 0x15, 0x14, 0x13, 0x12,
                                         0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x03 };
    uint8_t b[PPC_RJ_REC_MAX];
    struct ppc_rj_rec r;
    uint8_t random[600];
    int ok = 1;
    unsigned i;

    check("the head: 16 bytes, its magic, version 1 and zeros",
          ppc_rj_head(b, sizeof(b)) == 16 && memcmp(b, head, 16) == 0 && ppc_rj_head(b, 15) == -1);
    ppc_rj_head(b, sizeof(b));
    check("the head is read back", ppc_rj_head_ok(b, 16) == 0 && ppc_rj_head_ok(b, sizeof(b)) == 0);
    for (i = 0; i < 16; i++) {
        ok &= ppc_rj_head_ok(b, i) == -1;
        b[i] ^= 1u;
        ok &= ppc_rj_head_ok(b, 16) == -1;
        b[i] ^= 1u;
    }
    check("a head cut short or with any byte another (a later version, bytes in its zeros) is not one", ok);
    check("CRC-32 of \"123456789\" is 0xcbf43926", ppc_rj_crc32(0, (const uint8_t *)"123456789", 9) == 0xcbf43926u);
    for (i = 0; i < sizeof(random); i++) {
        random[i] = (uint8_t)rnd();
    }
    ok = 1;
    for (i = 0; i <= sizeof(random); i++) {
        ok &= ppc_rj_crc32(ppc_rj_crc32(0, random, i), random + i, sizeof(random) - i) ==
              crc_by_bit(random, sizeof(random));
    }
    check("the CRC is the bit-by-bit one, whole or in two parts cut anywhere", ok);
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SEG_CLOSE;
    r.u.seg.n = 123456;
    r.u.seg.t0_ms = 0x01020304;
    r.u.seg.first_seq = 0x0a0b0c0d;
    r.u.seg.t1_ms = 0x05060708;
    r.u.seg.last_seq = 0x0e0f1011;
    r.u.seg.packets = 0x12131415;
    r.u.seg.bytes = 0x1122334455667788ull;
    r.u.seg.flags = PPC_RJS_PROTECTED | PPC_RJS_SALVAGED;
    ok = ppc_rj_put(b, sizeof(b), &r) == (int)sizeof(seg) && memcmp(b, seg, 4) == 0 && memcmp(b + 8, seg + 8, 33) == 0;
    {
        uint8_t crc_of[4 + 33];
        uint32_t c;

        memcpy(crc_of, seg, 4);
        memcpy(crc_of + 4, seg + 8, 33);
        c = crc_by_bit(crc_of, sizeof(crc_of));
        ok = ok && b[4] == (uint8_t)c && b[5] == (uint8_t)(c >> 8) && b[6] == (uint8_t)(c >> 16) && b[7] == (uint8_t)(c >> 24);
    }
    check("one record by hand: type, flags, length, CRC over them and the payload, its fields little-endian in order", ok);
}

/* ---- every type ----------------------------------------------------------------------------- */

static void round_trips(void)
{
    char what[200];
    unsigned type;

    for (type = 1; type < PPC_RJ_TYPES; type++) {
        struct ppc_rj_rec in;
        struct ppc_rj_rec out;
        uint8_t b[PPC_RJ_REC_MAX];
        int same = 1;
        int torn = 1;
        int flips = 1;
        int small = 1;
        int longest = 0;
        unsigned i;

        for (i = 0; i < 4000; i++) {
            int n;
            int k;

            any_record(type, &in);
            n = ppc_rj_put(b, sizeof(b), &in);
            longest = n > longest ? n : longest;
            same &= n >= (int)PPC_RJ_REC_HEAD && get_exact(b, (size_t)n, &out) == n && memcmp(&in, &out, sizeof(in)) == 0;
            if (i >= 12) {
                continue;
            }
            for (k = 0; k < n; k++) {
                uint8_t s[PPC_RJ_REC_MAX];

                torn &= get_exact(b, (size_t)k, &out) == 0 && blank(&out);
                small &= ppc_rj_put(s, (size_t)k, &in) == -1;
            }
            small &= ppc_rj_put(b, (size_t)n, &in) == n;
            for (k = 0; k < n * 8; k++) {
                uint8_t s[PPC_RJ_REC_MAX * 3];
                uint8_t keep = b[k / 8];
                size_t tail;

                b[k / 8] ^= (uint8_t)(1u << (k % 8));
                flips &= get_exact(b, (size_t)n, &out) <= 0 && blank(&out);
                /* with a longer journal behind it, so a length that grew is there */
                memcpy(s, b, (size_t)n);
                for (tail = (size_t)n; tail < sizeof(s); tail++) {
                    s[tail] = (uint8_t)rnd();
                }
                flips &= get_exact(s, sizeof(s), &out) <= 0 && blank(&out);
                b[k / 8] = keep;
            }
        }
        snprintf(what, sizeof(what), "%s: 4,000 records put and got the same, at most %d bytes", type_name[type], longest);
        check(what, same && longest <= (int)PPC_RJ_REC_MAX);
        snprintf(what, sizeof(what), "%s: at every torn length there is no whole record yet, and a buffer too small is refused",
                 type_name[type]);
        check(what, torn && small);
        snprintf(what, sizeof(what), "%s: with any one bit flipped it is no record, whatever follows it", type_name[type]);
        check(what, flips);
    }
}

/* A right CRC over contents that are wrong. */
static void wrong_contents(void)
{
    struct ppc_rj_rec in;
    struct ppc_rj_rec out;
    uint8_t b[PPC_RJ_REC_MAX + 8];
    char what[200];
    unsigned type;
    int ok;

    for (type = 1; type < PPC_RJ_TYPES; type++) {
        int n;

        any_record(type, &in);
        if (type == PPC_RJ_FLOWS_T) {
            in.u.flows.n = 0; /* so one byte more is not a flow begun */
        }
        n = ppc_rj_put(b, PPC_RJ_REC_MAX, &in);
        ok = n > 0;
        b[n] = 0;
        seal(b, (uint32_t)n - PPC_RJ_REC_HEAD + 1u);
        ok &= get_exact(b, (size_t)n + 1u, &out) == -1 && blank(&out);
        seal(b, (uint32_t)n - PPC_RJ_REC_HEAD - 1u);
        ok &= get_exact(b, (size_t)n - 1u, &out) == -1 && blank(&out);
        seal(b, 0);
        ok &= get_exact(b, PPC_RJ_REC_HEAD, &out) == -1 && blank(&out);
        seal(b, (uint32_t)n - PPC_RJ_REC_HEAD);
        ok &= get_exact(b, (size_t)n, &out) == n;
        snprintf(what, sizeof(what), "%s: one byte more, one less or none at all is not its length, CRC or no", type_name[type]);
        check(what, ok);
    }
    {
        /* where a field stands in a record's payload, and what it may not be */
        static const struct {
            const char *what;
            uint8_t type;
            uint16_t at;
            uint8_t size;
            uint32_t value;
            uint32_t fine; /* the last one that may be */
        } bad[] = {
            { "a duration past 24 hours", PPC_RJ_SESSION, 16, 4, PPC_REC_LIMIT_MAX_S + 1u, PPC_REC_LIMIT_MAX_S },
            { "a budget past 4 GiB (its upper word)", PPC_RJ_SESSION, 12, 4, 2, 0 },
            { "a WHEN FULL that is none", PPC_RJ_SESSION, 26, 1, PPC_REC_FULLS, PPC_REC_FULLS - 1 },
            { "a capture filter that is none", PPC_RJ_SESSION, 27, 1, PPC_CFILTER_COUNT, PPC_CFILTER_COUNT - 1 },
            { "live neither 0 nor 1", PPC_RJ_SESSION, 28, 1, 2, 1 },
            { "a link that is none (wired, Wi-Fi, a mirror port)", PPC_RJ_SESSION, 29, 1, 3, 2 },
            { "a bucket that ends past 32 bits of ms", PPC_RJ_BUCKET, 0, 4, UINT32_MAX / PPC_RJ_BUCKET_MS,
              UINT32_MAX / PPC_RJ_BUCKET_MS - 1u },
            { "a bucket's flag that is none", PPC_RJ_BUCKET, 96, 1, 0x20, 0x1f },
            { "an event's source 0", PPC_RJ_EVENT, 24, 1, 0, PPC_RJ_SRC_PORT },
            { "an event's source that is none", PPC_RJ_EVENT, 24, 1, 3, PPC_RJ_SRC_PORT },
            { "an event's kind 0", PPC_RJ_EVENT, 25, 1, 0, 1 },
            { "an event's kind past PORT's", PPC_RJ_EVENT, 25, 1, PPC_PK_COUNT, PPC_PK_COUNT - 1 },
            { "a severity that is none", PPC_RJ_EVENT, 26, 1, PPC_NS_WARN + 1, PPC_NS_WARN },
            { "a minute that ends past 32 bits of ms", PPC_RJ_FLOWS_T, 0, 4, UINT32_MAX / PPC_RJ_FLOWS_MS,
              UINT32_MAX / PPC_RJ_FLOWS_MS - 1u },
            { "nine flows", PPC_RJ_FLOWS_T, 8, 1, PPC_RJ_FLOWS + 1, 0 },
            { "a segment 0", PPC_RJ_SEG_OPEN, 0, 4, 0, 1 },
            { "a segment past its six digits", PPC_RJ_SEG_CLOSE, 0, 4, 1000000u, 999999u },
            { "a segment's flag that is none", PPC_RJ_SEG_GONE, 32, 1, 4, 3 },
            { "an end for no reason", PPC_RJ_END, 4, 1, PPC_REC_END_NONE, PPC_REC_END_USER },
            { "an end for a reason that is none", PPC_RJ_END, 4, 1, PPC_REC_ENDS, PPC_REC_ENDS - 1 },
            { "losses neither known nor unknown", PPC_RJ_END, 5, 1, 2, 1 },
        };
        unsigned i;
        unsigned k;

        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            int n;
            int rc[2];

            any_record(bad[i].type, &in);
            if (bad[i].type == PPC_RJ_FLOWS_T) {
                in.u.flows.n = 0;
            }
            if (bad[i].type == PPC_RJ_EVENT) {
                in.u.event.src = PPC_RJ_SRC_PORT;
                in.u.event.kind = 1;
            }
            in.u.session.budget = bad[i].type == PPC_RJ_SESSION ? 0 : in.u.session.budget;
            n = ppc_rj_put(b, PPC_RJ_REC_MAX, &in);
            for (k = 0; k < 2; k++) {
                uint32_t v = k ? bad[i].fine : bad[i].value;
                unsigned j;

                for (j = 0; j < bad[i].size; j++) {
                    b[PPC_RJ_REC_HEAD + bad[i].at + j] = (uint8_t)(v >> (8u * j));
                }
                seal(b, (uint32_t)n - PPC_RJ_REC_HEAD);
                rc[k] = get_exact(b, (size_t)n, &out);
                if (k == 0) {
                    rc[0] = rc[0] == -1 && blank(&out);
                }
            }
            snprintf(what, sizeof(what), "%s: %s is refused, the last one in range is not", type_name[bad[i].type], bad[i].what);
            check(what, n > 0 && rc[0] == 1 && rc[1] == n);
        }
    }
    /* texts: in the file */
    memset(&in, 0, sizeof(in));
    in.type = PPC_RJ_EVENT;
    in.u.event.src = PPC_RJ_SRC_NET;
    in.u.event.kind = 1;
    snprintf(in.u.event.a, sizeof(in.u.event.a), "192.0.2.10");
    {
        int n = ppc_rj_put(b, PPC_RJ_REC_MAX, &in);
        size_t at = PPC_RJ_REC_HEAD + 27u; /* a's length, then a */
        unsigned v;

        ok = n > 0 && b[at] == 10 && memcmp(b + at + 1, "192.0.2.10", 10) == 0;
        for (v = 0; v < 256; v++) {
            int rc;

            b[at + 3] = (uint8_t)v;
            seal(b, (uint32_t)n - PPC_RJ_REC_HEAD);
            rc = get_exact(b, (size_t)n, &out);
            ok &= rc == (v >= 0x20 && v <= 0x7e ? n : -1);
        }
        check("a text's byte that is not printable ASCII (a tab, a NUL, 8 bits) is refused, every printable one is read", ok);
        b[at + 3] = '2';
        b[at] = PPC_ADDR_TEXT; /* longer than its field, in a payload long enough to hold it */
        memset(b + at + 1, 'x', 200);
        seal(b, 227);
        check("a text longer than its field is refused", get_exact(b, PPC_RJ_REC_HEAD + 227u, &out) == -1 && blank(&out));
    }
    /* flows: an address neither 4 nor 16 long, and one more flow than there are bytes for */
    any_record(PPC_RJ_FLOWS_T, &in);
    in.u.flows.n = 1;
    in.u.flows.f[0].alen = 4;
    {
        int n = ppc_rj_put(b, PPC_RJ_REC_MAX, &in);
        unsigned v;

        ok = n > 0;
        for (v = 0; v < 256; v++) {
            b[PPC_RJ_REC_HEAD + 9 + 5] = (uint8_t)v;
            seal(b, (uint32_t)n - PPC_RJ_REC_HEAD);
            ok &= get_exact(b, (size_t)n, &out) == (v == 4 ? n : -1);
        }
        check("a flow's address is 4 or 16 bytes long, as many as are there", ok);
        b[PPC_RJ_REC_HEAD + 9 + 5] = 4;
        b[PPC_RJ_REC_HEAD + 8] = 2;
        seal(b, (uint32_t)n - PPC_RJ_REC_HEAD);
        check("two flows said and one there is refused", get_exact(b, (size_t)n, &out) == -1 && blank(&out));
    }
}

/* What ppc_rj_put() refuses, and the record's own head. */
static void refused(void)
{
    struct ppc_rj_rec in;
    struct ppc_rj_rec out;
    uint8_t b[PPC_RJ_REC_MAX * 2];
    int ok;
    unsigned v;

    any_record(PPC_RJ_EVENT, &in);
    memset(in.u.event.a, 'a', sizeof(in.u.event.a));
    ok = ppc_rj_put(b, sizeof(b), &in) == -1;
    any_record(PPC_RJ_EVENT, &in);
    snprintf(in.u.event.mac, sizeof(in.u.event.mac), "a\tb");
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    any_record(PPC_RJ_SESSION, &in);
    snprintf(in.u.session.version, sizeof(in.u.session.version), "0.6.0\xc3\xa5");
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    any_record(PPC_RJ_SESSION, &in);
    snprintf(in.u.session.iface, sizeof(in.u.session.iface), "../eth0");
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    check("a text with no end, with a tab or 8 bits, or an interface that is no name is not written", ok);
    any_record(PPC_RJ_FLOWS_T, &in);
    in.u.flows.n = PPC_RJ_FLOWS + 1;
    ok = ppc_rj_put(b, sizeof(b), &in) == -1;
    in.u.flows.n = 1;
    in.u.flows.f[0].alen = 6;
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    any_record(PPC_RJ_END, &in);
    in.u.end.why = PPC_REC_END_NONE;
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    any_record(PPC_RJ_SEG_CLOSE, &in);
    in.u.seg.n = 0;
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    in.type = 0;
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    in.type = PPC_RJ_TYPES;
    ok &= ppc_rj_put(b, sizeof(b), &in) == -1;
    check("nine flows, an address of 6 bytes, an end for no reason, a segment 0 and a type that is none are not written", ok);

    /* a later version's types, and what is not a record at all */
    ok = 1;
    for (v = PPC_RJ_TYPES; v < 256; v++) {
        memset(b, 0x5a, 64);
        b[0] = (uint8_t)v;
        b[1] = 0;
        seal(b, 40);
        ok &= get_exact(b, 48, &out) == 48 && out.type == v;
        out.type = 0;
        ok &= blank(&out);
    }
    check("a type this version does not know, its CRC right, is handed on as its type and nothing else", ok);
    memset(b, 0, sizeof(b));
    ok = get_exact(b, 64, &out) == -1; /* zeros, as a card may leave at a torn end */
    seal(b, 8);
    ok &= get_exact(b, 64, &out) == -1; /* type 0 with a right CRC */
    b[0] = PPC_RJ_MARK;
    b[1] = 1;
    seal(b, 8);
    ok &= get_exact(b, 64, &out) == -1;
    b[1] = 0;
    seal(b, 8);
    ok &= get_exact(b, 64, &out) == 16 && out.type == PPC_RJ_MARK;
    check("zeros, a type 0 and flags that are not 0 are not records", ok);
    memset(b, 0, sizeof(b));
    b[0] = PPC_RJ_TYPES;
    seal(b, PPC_RJ_REC_MAX - PPC_RJ_REC_HEAD + 1u);
    ok = ppc_rj_get(b, sizeof(b), &out) == -1 && ppc_rj_get(b, PPC_RJ_REC_HEAD, &out) == -1;
    seal(b, PPC_RJ_REC_MAX - PPC_RJ_REC_HEAD);
    ok &= ppc_rj_get(b, sizeof(b), &out) == (int)PPC_RJ_REC_MAX;
    check("a length past PPC_RJ_REC_MAX is refused at once, also when its bytes are not there yet", ok);
}

/* ---- a journal ------------------------------------------------------------------------------- */

static void whole_journal(void)
{
    static uint8_t j[64 * 1024];
    static struct ppc_rj_rec in[200];
    static size_t ends[201];
    struct ppc_rj_rec out;
    size_t n = PPC_RJ_HEAD_LEN;
    size_t cut;
    unsigned i;
    int ok = 1;

    ppc_rj_head(j, sizeof(j));
    ends[0] = n;
    for (i = 0; i < 200; i++) {
        int k;

        any_record(1u + rnd() % (PPC_RJ_TYPES - 1u), &in[i]);
        k = ppc_rj_put(j + n, sizeof(j) - n, &in[i]);
        ok &= k > 0;
        n += (size_t)(k > 0 ? k : 0);
        ends[i + 1] = n;
    }
    check("200 records one after another are written", ok);
    for (cut = PPC_RJ_HEAD_LEN; cut <= n; cut++) {
        size_t at = PPC_RJ_HEAD_LEN;
        unsigned got = 0;
        int rc;

        while ((rc = ppc_rj_get(j + at, cut - at, &out)) > 0) {
            ok &= got < 200 && memcmp(&out, &in[got], sizeof(out)) == 0;
            got++;
            at += (size_t)rc;
        }
        /* what is whole before the cut, all of it, and nothing more */
        ok &= rc == 0 && at == ends[got] && (got == 200 || ends[got + 1] > cut);
    }
    check("cut at any byte, every record before the cut is read as it was and none after it", ok);
}

int main(void)
{
    fixed_bytes();
    round_trips();
    wrong_contents();
    refused();
    whole_journal();
    printf("ppc_rjournal_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
