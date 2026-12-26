/*
 * pocketpcap DNS over TCP. See ppc_dnstcp.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_dnstcp.h"

#include <string.h>

enum { NOT_BEGUN = 0, FOLLOWED, LET_GO };

static uint32_t rd16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

/* A DNS header (12 bytes) this side could have sent: a query or an answer by
 * the side, an operation that is defined, the reserved bit clear, no error
 * code in a query, and at most one question (two are allowed and never used). */
static int reads_as_dns(const uint8_t *h, int from_server)
{
    uint32_t flags = rd16(h + 2);
    uint32_t op = flags >> 11 & 15u;

    return (flags >> 15) == (uint32_t)(from_server != 0) && op <= 6u && op != 3u && !(flags & 0x40u) &&
           (from_server || (flags & 15u) == 0) && rd16(h + 4) <= 1u && (from_server || rd16(h + 4) == 1u || op == 6u);
}

int ppc_dnstcp_at(const uint8_t *p, uint32_t have, uint32_t len, int from_server)
{
    if (have >= PPC_DNSTCP_HEAD && len >= PPC_DNSTCP_HEAD && rd16(p) >= 12u && reads_as_dns(p + 2, from_server)) {
        return 2;
    }
    if (have >= 12u && len >= 12u && reads_as_dns(p, from_server)) {
        return 0;
    }
    return -1;
}

static uint32_t hash_of(const uint8_t *cli, const uint8_t *srv, uint32_t cport)
{
    uint32_t h = 2166136261u;
    unsigned i;

    for (i = 0; i < 16; i++) {
        h = (h ^ cli[i]) * 16777619u;
        h = (h ^ srv[i]) * 16777619u;
    }
    h = (h ^ cport) * 16777619u;
    return h ^ (h >> 15);
}

static struct ppc_dnstcp_conn *conn_of(struct ppc_dnstcp *t, const struct ppc_record *r, int from_server)
{
    unsigned len = r->l3 == PPC_L3_IPV6 ? 16u : 4u;
    uint16_t cport = from_server ? r->dport : r->sport;
    uint8_t cli[16] = { 0 };
    uint8_t srv[16] = { 0 };
    struct ppc_dnstcp_conn *spare = NULL;
    uint32_t h;
    uint32_t i;

    memcpy(cli, from_server ? r->dst : r->src, len);
    memcpy(srv, from_server ? r->src : r->dst, len);
    h = hash_of(cli, srv, cport);
    for (i = 0; i < PPC_DNSTCP_PROBES; i++) {
        struct ppc_dnstcp_conn *c = &t->conn[(h + i) % PPC_DNSTCP_CONNS];

        if (c->used && c->cport == cport && c->v6 == (len == 16u) && memcmp(c->cli, cli, 16) == 0 &&
            memcmp(c->srv, srv, 16) == 0) {
            return c;
        }
        if (!spare || (spare->used && (!c->used || c->last_ns < spare->last_ns))) {
            spare = c;
        }
    }
    /* the one silent longest gives way */
    memset(spare, 0, sizeof(*spare));
    memcpy(spare->cli, cli, 16);
    memcpy(spare->srv, srv, 16);
    spare->cport = cport;
    spare->v6 = len == 16u;
    spare->used = 1;
    return spare;
}

static void let_go(struct ppc_dnstcp *t, struct ppc_dnstcp_conn *c, struct ppc_dnstcp_dir *d)
{
    d->state = LET_GO;
    d->left = 0;
    d->have = 0;
    if (!c->lost) {
        c->lost = 1;
        t->not_followed++;
    }
}

static void begin(struct ppc_dnstcp_dir *d, uint32_t next)
{
    memset(d, 0, sizeof(*d));
    d->state = FOLLOWED;
    d->next = next;
}

/* A header is whole. A server that answers one query in many messages (a zone
 * transfer) has answered it with the first. */
static void message(struct ppc_dnstcp *t, struct ppc_dnstcp_conn *c, const struct ppc_dnstcp_dir *d,
                    const struct ppc_record *r, int from_server, ppc_dnstcp_fn fn, void *ctx)
{
    const uint8_t *h = d->head + 2;
    uint16_t id = (uint16_t)rd16(h);

    if (from_server) {
        if (c->have_said && c->said == id) {
            return;
        }
        c->said = id;
        c->have_said = 1;
    } else if (c->have_said && c->said == id) {
        c->have_said = 0;
    }
    t->messages++;
    if (fn) {
        fn(ctx, r, rd16(h) << 16 | rd16(h + 2), rd16(h + 4) << 16 | rd16(h + 6));
    }
}

void ppc_dnstcp_frame(struct ppc_dnstcp *t, const struct ppc_record *r, uint32_t len, const uint8_t *p, uint32_t have,
                      ppc_dnstcp_fn fn, void *ctx)
{
    int from_server = r->sport == 53 && r->dport != 53;
    struct ppc_dnstcp_conn *c;
    struct ppc_dnstcp_dir *d;
    uint32_t seq = r->a;
    uint32_t at = 0;
    int syn = (r->tcp_flags & (PPC_TCP_SYN | PPC_TCP_RST)) == PPC_TCP_SYN;

    if (r->l4 != 6 || (r->sport != 53 && r->dport != 53) || (r->l3 != PPC_L3_IPV4 && r->l3 != PPC_L3_IPV6) ||
        (r->tcp_flags & PPC_TCP_RST) || (!syn && len == 0)) {
        return;
    }
    if (!p) {
        have = 0;
    }
    if (have > len) {
        have = len;
    }
    c = conn_of(t, r, from_server);
    c->last_ns = r->rel_ns;
    d = &c->d[from_server];
    if (syn) {
        seq++;
        if (!(r->tcp_flags & PPC_TCP_ACK) && (d->state != FOLLOWED || d->next != seq)) {
            /* a new connection on these ports; the same SYN again is not one */
            memset(c->d, 0, sizeof(c->d));
            c->lost = c->have_said = 0;
            begin(d, seq);
        } else if ((r->tcp_flags & PPC_TCP_ACK) && d->state == NOT_BEGUN) {
            begin(d, seq);
        }
        if (len == 0) {
            return;
        }
    }
    if (d->state != FOLLOWED) {
        let_go(t, c, d); /* it began before the capture, or was let go */
        return;
    }
    if ((int32_t)(d->next - seq) < 0) {
        let_go(t, c, d); /* bytes before these were not seen */
        return;
    }
    at = d->next - seq; /* sent before, and read then */
    if (at >= len) {
        return;
    }
    d->next = seq + len;
    /* Each turn takes a byte or more: at most len of them. */
    while (at < len) {
        if (d->left) {
            uint32_t n = len - at < d->left ? len - at : d->left;

            d->left = (uint16_t)(d->left - n);
            at += n;
            continue;
        }
        if (at >= have) {
            let_go(t, c, d); /* a header is here, and was not captured */
            return;
        }
        d->head[d->have++] = p[at++];
        if (d->have == 2 && rd16(d->head) < 12u) {
            let_go(t, c, d);
            return;
        }
        if (d->have == PPC_DNSTCP_HEAD) {
            if (!reads_as_dns(d->head + 2, from_server)) {
                let_go(t, c, d);
                return;
            }
            message(t, c, d, r, from_server, fn, ctx);
            d->left = (uint16_t)(rd16(d->head) - 12u);
            d->have = 0;
        }
    }
}

void ppc_dnstcp_blind(struct ppc_dnstcp *t)
{
    unsigned i;

    for (i = 0; i < PPC_DNSTCP_CONNS; i++) {
        struct ppc_dnstcp_conn *c = &t->conn[i];

        /* counted when more of it comes, not for having been there */
        if (c->used) {
            c->d[0].state = c->d[1].state = LET_GO;
        }
    }
}
