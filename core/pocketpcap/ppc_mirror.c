/*
 * pocketpcap mirror. See ppc_mirror.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_mirror.h"

#include <string.h>

#define ETH_HDR 14u
#define VLAN_TAGS_MAX 2

static uint32_t rd16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

void ppc_mirror_init(struct ppc_mirror *m)
{
    memset(m, 0, sizeof(*m));
}

/* The packet's hash, or 0 for a frame that is never called a copy. */
static uint64_t hash_of(const uint8_t *d, uint32_t n)
{
    uint64_t h = 14695981039346656037ull;
    uint32_t off = ETH_HDR;
    uint32_t et;
    uint32_t len;
    uint32_t i;
    int v4;
    int tags = 0;

    if (n < ETH_HDR || (d[0] & 1u)) {
        return 0; /* a runt; broadcast and multicast */
    }
    et = rd16(d + 12);
    while ((et == 0x8100 || et == 0x88a8 || et == 0x9100) && tags < VLAN_TAGS_MAX) {
        if (n < off + 4u) {
            return 0;
        }
        et = rd16(d + off + 2);
        off += 4;
        tags++;
    }
    v4 = et == 0x0800;
    if ((!v4 && et != 0x86dd) || n < off + (v4 ? 20u : 40u) || d[off] >> 4 != (v4 ? 4 : 6)) {
        return 0;
    }
    /* The packet's own length: a short frame is padded, and one of the
     * copies may carry a tag where the other has padding. */
    len = v4 ? rd16(d + off + 2) : 40u + rd16(d + off + 4);
    if (len > n - off) {
        len = n - off;
    }
    if (len > PPC_MIRROR_BYTES) {
        len = PPC_MIRROR_BYTES;
    }
    for (i = 0; i < len; i++) {
        uint8_t c = d[off + i];

        if (v4 ? (i == 8 || i == 10 || i == 11) : i == 7) {
            c = 0; /* what a hop changes */
        }
        h = (h ^ c) * 1099511628211ull;
    }
    h ^= h >> 32;
    return h ? h : 1;
}

int ppc_mirror_copy(struct ppc_mirror *m, const uint8_t *d, uint32_t n, uint64_t now_ns)
{
    uint64_t h;
    unsigned set;
    unsigned old = 0;
    unsigned i;

    h = d ? hash_of(d, n) : 0;
    if (!h) {
        return 0;
    }
    set = (unsigned)(h & (PPC_MIRROR_SETS - 1u));
    for (i = 0; i < PPC_MIRROR_WAYS; i++) {
        /* A stamp behind the first one's (two receive queues, a stepped
         * clock) is as near as one after it. */
        uint64_t t = m->t[set][i].ns;
        uint64_t apart = now_ns >= t ? now_ns - t : t - now_ns;

        if (m->t[set][i].hash == h && apart < PPC_MIRROR_COPY_NS) {
            if (m->copies < UINT32_MAX) {
                m->copies++;
            }
            return 1;
        }
        if (t < m->t[set][old].ns || (!m->t[set][i].hash && m->t[set][old].hash)) {
            old = i;
        }
    }
    m->t[set][old].hash = h;
    m->t[set][old].ns = now_ns;
    return 0;
}
