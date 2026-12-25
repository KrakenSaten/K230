/*
 * pocketpcap live. See ppc_live.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_live.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ppc_live_init(struct ppc_live *l, uint32_t queue)
{
    memset(l, 0, offsetof(struct ppc_live, block));
    l->cap = queue ? queue : PPC_LIVE_QUEUE;
    l->q = malloc(l->cap);
    return l->q ? 0 : -1;
}

void ppc_live_free(struct ppc_live *l)
{
    free(l->q);
    l->q = NULL;
    l->len = 0;
    l->cap = 0;
}

/* A whole block, or nothing. */
static int put(struct ppc_live *l, const uint8_t *b, int n, uint32_t reserve)
{
    uint32_t len = (uint32_t)n;
    uint32_t at;
    uint32_t first;

    if (n <= 0 || !l->q || l->cap < reserve || len > l->cap - reserve || l->len > l->cap - reserve - len) {
        return -1;
    }
    at = (uint32_t)(((uint64_t)l->head + l->len) % l->cap);
    first = l->cap - at < len ? l->cap - at : len;
    memcpy(l->q + at, b, first);
    memcpy(l->q, b + first, len - first);
    l->len += len;
    return 0;
}

int ppc_live_begin(struct ppc_live *l, const struct ppc_pcapng_section *s, const struct ppc_pcapng_iface *i)
{
    if (put(l, l->block, ppc_pcapng_section(l->block, sizeof(l->block), s), 0) != 0) {
        return -1;
    }
    return put(l, l->block, ppc_pcapng_iface(l->block, sizeof(l->block), i), 0);
}

int ppc_live_packet(struct ppc_live *l, uint64_t ts_ns, const uint8_t *data, uint32_t caplen, uint32_t origlen,
                    unsigned dir)
{
    char text[200];
    const char *comment = text;
    uint64_t gap = l->gap_full + l->gap_held;
    int n;

    if (gap) {
        int k = snprintf(text, sizeof(text), "PacketShark: %llu %s before this one not in this stream",
                         (unsigned long long)gap, gap == 1 ? "packet" : "packets");

        if (l->gap_full && k > 0 && (size_t)k < sizeof(text)) {
            k += snprintf(text + k, sizeof(text) - (size_t)k, "; %llu not sent, the receiver was slow",
                          (unsigned long long)l->gap_full);
        }
        if (l->gap_held && k > 0 && (size_t)k < sizeof(text)) {
            snprintf(text + k, sizeof(text) - (size_t)k, "; %llu counted only (HOLD, or the capture fell behind)",
                     (unsigned long long)l->gap_held);
        }
    }
    n = ppc_pcapng_packet(l->block, sizeof(l->block), ts_ns, data, caplen, origlen, dir, &comment, gap ? 1u : 0u);
    if (put(l, l->block, n, PPC_LIVE_RESERVE) != 0) {
        l->unsent++;
        l->gap_full++;
        return 0;
    }
    l->sent++;
    l->gap_full = 0;
    l->gap_held = 0;
    return 1;
}

void ppc_live_held(struct ppc_live *l)
{
    l->gap_held++;
}

int ppc_live_end(struct ppc_live *l, uint64_t ts_ns, struct ppc_pcapng_stats *st)
{
    st->usrdeliv = l->sent;
    st->have_usrdeliv = 1;
    return put(l, l->block, ppc_pcapng_stats(l->block, sizeof(l->block), ts_ns, st), 0);
}

const uint8_t *ppc_live_peek(const struct ppc_live *l, uint32_t *n)
{
    uint32_t to_end = l->cap - l->head;

    *n = l->len < to_end ? l->len : to_end;
    return l->len ? l->q + l->head : NULL;
}

void ppc_live_took(struct ppc_live *l, uint32_t n)
{
    n = n < l->len ? n : l->len;
    l->len -= n;
    l->bytes += n;
    l->head = l->len ? (uint32_t)(((uint64_t)l->head + n) % l->cap) : 0;
}

/* An address, written out again in the one form inet_ntop gives. Its family,
 * or 0. IPv4 inside IPv6 (::ffff:192.0.2.1) is IPv4: so it is on the wire. */
static int address(const char *s, char out[INET6_ADDRSTRLEN])
{
    struct in6_addr a6;
    struct in_addr a4;

    if (s && inet_pton(AF_INET, s, &a4) == 1) {
        return inet_ntop(AF_INET, &a4, out, INET6_ADDRSTRLEN) ? AF_INET : 0;
    }
    if (!s || inet_pton(AF_INET6, s, &a6) != 1) {
        return 0;
    }
    if (IN6_IS_ADDR_V4MAPPED(&a6)) {
        return inet_ntop(AF_INET, &a6.s6_addr[12], out, INET6_ADDRSTRLEN) ? AF_INET : 0;
    }
    return inet_ntop(AF_INET6, &a6, out, INET6_ADDRSTRLEN) ? AF_INET6 : 0;
}

int ppc_live_exclude(char *buf, size_t n, const char *client, uint32_t cport, const char *server, uint32_t sport)
{
    char c[INET6_ADDRSTRLEN];
    char s[INET6_ADDRSTRLEN];
    int fc;
    int k;

    if (!client || strcmp(client, "-") == 0) {
        k = snprintf(buf, n, "not tcp port 22");
        return k > 0 && (size_t)k < n ? 0 : -1;
    }
    fc = address(client, c);
    if (!fc || address(server, s) != fc || cport == 0 || cport > 65535u || sport == 0 || sport > 65535u) {
        return -1;
    }
    k = snprintf(buf, n, "not (tcp and host %s and host %s and port %u and port %u)", c, s, (unsigned)cport,
                 (unsigned)sport);
    return k > 0 && (size_t)k < n ? 0 : -1;
}
