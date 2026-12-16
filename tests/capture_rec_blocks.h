/*
 * The bytes of a recording, for tests/capture_rec_test.c and
 * tests/capture_rec_bench.c: a segment's blocks and the journal's records as
 * the recorder (ppc_rec.h) gives them to its sink, from a packet's number
 * alone. Packet n comes at PKT_MS(n) and its bytes are a function of n, so a
 * file can be checked packet by packet for anything lost, changed or made
 * up.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef CAPTURE_REC_BLOCKS_H
#define CAPTURE_REC_BLOCKS_H

#include "pocketpcap/ppc_pcapng.h"
#include "pocketpcap/ppc_rec.h"

#include <stdint.h>
#include <string.h>

#define PKT_MS(n) ((uint32_t)(n) * 10u)            /* on the session's clock */
#define WALL0 1797408000000000000ull               /* START, on the wall: 2026-12-16 08:00 UTC, in ns */
#define PKT_NS(n) (WALL0 + (uint64_t)PKT_MS(n) * 1000000ull)

/* What HEADERS keeps of most packets is 54 to 94 bytes. */
static inline uint32_t pkt_len(uint32_t n)
{
    static const uint8_t lens[8] = { 54, 66, 54, 78, 42, 66, 94, 74 };

    return lens[n % 8u];
}

static inline uint8_t pkt_byte(uint32_t n, uint32_t i)
{
    return (uint8_t)(n * 31u + i * 7u + (n >> 8));
}

static inline void bb32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

/* Packet n as an Enhanced Packet Block: its time, its data, epb_flags and
 * epb_packetid. */
static inline uint32_t blk_packet(uint8_t *b, uint32_t n, uint64_t ts_ns)
{
    uint32_t len = pkt_len(n);
    uint32_t pad = (len + 3u) & ~3u;
    uint32_t total = 28u + pad + 8u + 12u + 4u + 4u;
    uint32_t i;

    memset(b, 0, total);
    bb32(b, 6);
    bb32(b + 4, total);
    bb32(b + 12, (uint32_t)(ts_ns >> 32));
    bb32(b + 16, (uint32_t)ts_ns);
    bb32(b + 20, len);
    bb32(b + 24, 1514);
    for (i = 0; i < len; i++) {
        b[28 + i] = pkt_byte(n, i);
    }
    b += 28u + pad;
    b[0] = 2; /* epb_flags: inbound */
    b[2] = 4;
    b[4] = 1;
    b[8] = 5; /* epb_packetid */
    b[10] = 8;
    bb32(b + 12, n);
    bb32(b + 24, total);
    return total;
}

static inline uint32_t blk_head(uint8_t *b, size_t cap)
{
    static const char *const lines[] = { "PacketShark: a recording, HEADERS" };
    struct ppc_pcapng_section s = { "Doors", "PacketShark", lines, 1 };
    struct ppc_pcapng_iface i = { 1, 65535, "eth0", "HEADERS", NULL };
    int a = ppc_pcapng_section(b, cap, &s);
    int c = a > 0 ? ppc_pcapng_iface(b + a, cap - (size_t)a, &i) : -1;

    return c > 0 ? (uint32_t)(a + c) : 0;
}

static inline uint32_t blk_tail(uint8_t *b, size_t cap, uint32_t packets, uint64_t ts_ns)
{
    struct ppc_pcapng_stats st;
    int n;

    memset(&st, 0, sizeof(st));
    st.end_ns = ts_ns;
    st.usrdeliv = packets;
    st.have_usrdeliv = 1;
    n = ppc_pcapng_stats(b, cap, ts_ns, &st);
    return n > 0 ? (uint32_t)n : 0;
}

/* The recorder in little: it gives the sink what ppc_rec.c would, in its
 * order, and keeps what it gave. */
struct tape {
    struct ppc_rec_sink k;
    uint32_t n;          /* the open segment; 0 none */
    uint32_t next;       /* the number the next one gets */
    uint32_t t0, first, last, packets;
    uint64_t bytes;
    uint32_t refused;    /* packets the sink did not take */
    uint32_t written;
    uint64_t journal;    /* bytes of records taken */
    struct ppc_rj_seg segs[64]; /* as their SEG_CLOSE had them, by number */
};

static inline int tape_rec(struct tape *t, const struct ppc_rj_rec *r)
{
    uint8_t b[PPC_RJ_REC_MAX];
    int n = ppc_rj_put(b, sizeof(b), r);

    if (n <= 0 || t->k.journal(t->k.ctx, b, (uint32_t)n) != 0) {
        return -1;
    }
    t->journal += (uint32_t)n;
    return 0;
}

static inline int tape_session(struct tape *t)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SESSION;
    r.u.session.start_wall_ns = WALL0;
    r.u.session.budget = 256u << 20;
    r.u.session.limit_s = PPC_REC_LIMIT_MAX_S;
    r.u.session.proto = PPC_PROTO_VERSION;
    r.u.session.roll = PPC_REC_ROLL;
    r.u.session.live = 1;
    memcpy(r.u.session.iface, "eth0", 5);
    memcpy(r.u.session.version, "0.6.0", 6);
    return tape_rec(t, &r);
}

static inline int tape_bucket(struct tape *t, uint32_t index, uint32_t written, uint32_t unwritten)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_BUCKET;
    r.u.bucket.index = index;
    r.u.bucket.frames = written + unwritten;
    r.u.bucket.written = written;
    r.u.bucket.unwritten = unwritten;
    r.u.bucket.flags = unwritten ? PPC_RJB_UNWRITTEN : 0;
    return tape_rec(t, &r);
}

/* A new segment whose first packet is seq. */
static inline int tape_open_as(struct tape *t, uint32_t seq, int with_packet)
{
    struct ppc_rj_rec r;
    uint8_t b[1024 + 256];
    uint32_t len = blk_head(b, 1024);
    int rc;

    t->n = t->next ? t->next : 1u;
    t->next = t->n + 1u;
    t->t0 = PKT_MS(seq);
    t->first = seq;
    t->packets = 0;
    if (with_packet) {
        len += blk_packet(b + len, seq, PKT_NS(seq));
    }
    t->bytes = len;
    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SEG_OPEN;
    r.u.seg.n = t->n;
    r.u.seg.t0_ms = t->t0;
    r.u.seg.first_seq = seq;
    rc = tape_rec(t, &r);
    rc |= t->k.open(t->k.ctx, t->n);
    rc |= t->k.data(t->k.ctx, b, len);
    if (with_packet && rc == 0) {
        t->packets = 1;
        t->written++;
        t->last = seq;
    }
    return rc;
}

static inline int tape_open(struct tape *t, uint32_t seq)
{
    return tape_open_as(t, seq, 0);
}

/* As the recorder opens one: its head and its first packet in one piece, so
 * a full queue cannot refuse the packet the SEG_OPEN record names. */
static inline int tape_open_with(struct tape *t, uint32_t seq)
{
    return tape_open_as(t, seq, 1);
}

static inline int tape_packet(struct tape *t, uint32_t seq)
{
    uint8_t b[256];
    uint32_t len = blk_packet(b, seq, PKT_NS(seq));

    if (t->k.data(t->k.ctx, b, len) != 0) {
        t->refused++;
        return -1;
    }
    t->packets++;
    t->written++;
    t->bytes += len;
    t->last = seq;
    return 0;
}

static inline int tape_close(struct tape *t)
{
    struct ppc_rj_rec r;
    uint8_t b[256];
    uint32_t len = blk_tail(b, sizeof(b), t->packets, PKT_NS(t->last));
    int rc = t->k.close(t->k.ctx, t->n, b, len);

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SEG_CLOSE;
    r.u.seg.n = t->n;
    r.u.seg.t0_ms = t->t0;
    r.u.seg.t1_ms = PKT_MS(t->last);
    r.u.seg.first_seq = t->first;
    r.u.seg.last_seq = t->last;
    r.u.seg.packets = t->packets;
    r.u.seg.bytes = t->bytes + len;
    if (t->n < 64u) {
        t->segs[t->n] = r.u.seg;
    }
    t->n = 0;
    return rc | tape_rec(t, &r);
}

static inline int tape_drop(struct tape *t, uint32_t n)
{
    struct ppc_rj_rec r;
    int rc;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SEG_GONE;
    r.u.seg = t->segs[n];
    rc = tape_rec(t, &r);
    return rc | t->k.drop(t->k.ctx, n);
}

/* A mark came to keep segment n: its close said again, with the flag. */
static inline int tape_protect(struct tape *t, uint32_t n)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_SEG_CLOSE;
    r.u.seg = t->segs[n];
    r.u.seg.flags |= PPC_RJS_PROTECTED;
    return tape_rec(t, &r);
}

static inline int tape_end(struct tape *t, unsigned why, uint32_t t_ms)
{
    struct ppc_rj_rec r;

    memset(&r, 0, sizeof(r));
    r.type = PPC_RJ_END;
    r.u.end.t_ms = t_ms;
    r.u.end.why = (uint8_t)why;
    r.u.end.written = t->written;
    return tape_rec(t, &r);
}

#endif
