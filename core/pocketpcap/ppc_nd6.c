/*
 * pocketpcap: IPv6 infrastructure messages, parsed. See ppc_nd6.h.
 *
 * Shape: as ppc_l2ctl.c. Each parser reads its fixed part, then walks its
 * options once: every option is checked against n before it is read, every
 * loop advances by at least an option header and has a fixed bound, nothing
 * recurses (a DHCPv6 relay's inner message is a second, flat walk). No
 * allocation, no clock, no text (tests/packetshark_lint.sh).
 *
 * Layouts (DOCUMENTED): RFC 4861 4.1-4.4 and 4.6 (RS, RA, NS, NA and their
 * options; an option of length 0 is invalid and ends the walk), RFC 4191
 * 2.3 (route information), RFC 8106 5 (RDNSS, DNSSL); RFC 8415 8-9 and 21
 * (DHCPv6 messages, relay messages, options). In DHCPv6 a length of 0 is
 * valid (Rapid Commit, Reconfigure Accept): it is BAD only for an option
 * this parser needs data from.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_nd6.h"

#include <string.h>

#define RA_FIXED 16u
#define NSNA_FIXED 24u
/* At least 8 bytes an ND option, 4 a DHCPv6 option. */
#define ND_OPTS_MAX 256u
#define D6_OPTS_MAX 256u
#define D6_FIXED 4u
#define D6_RELAY_FIXED 34u

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- Neighbor Discovery ---------------------------------------------------------------- */

static void ra_option(const uint8_t *o, uint32_t len, struct ppc_ra *out)
{
    uint32_t len8 = len / 8u;

    switch (o[0]) {
    case 1: /* source link-layer address */
        if (!out->has_sll) {
            out->has_sll = 1;
            memcpy(out->sll, o + 2, 6);
        }
        break;
    case 3: { /* prefix information: length, flags, valid, preferred, reserved, prefix */
        struct ppc_ra_prefix *x;

        if (len8 != 4) {
            out->flags |= PPC_ND_F_BAD;
            break;
        }
        if (out->prefixes_n >= PPC_RA_PREFIXES) {
            out->flags |= PPC_ND_F_MORE;
            break;
        }
        x = &out->prefix[out->prefixes_n++];
        x->len = o[2];
        x->pflags = o[3];
        x->valid_s = rd32(o + 4);
        x->preferred_s = rd32(o + 8);
        memcpy(x->prefix, o + 16, 16);
        break;
    }
    case 5: /* MTU */
        if (len8 != 1) {
            out->flags |= PPC_ND_F_BAD;
        } else if (!out->mtu) {
            out->mtu = rd32(o + 4);
        }
        break;
    case 24: /* route information */
        if (out->routes < 255) {
            out->routes++;
        }
        break;
    case 25: { /* RDNSS: reserved, lifetime, then the addresses */
        uint32_t k;
        uint32_t cnt;

        if (len8 < 3 || (len8 - 1u) % 2u) {
            out->flags |= PPC_ND_F_BAD;
            break;
        }
        cnt = (len8 - 1u) / 2u;
        if (out->dns_n == 0) {
            out->dns_life_s = rd32(o + 4);
        }
        for (k = 0; k < cnt; k++) {
            if (out->dns_n >= PPC_RA_DNS) {
                out->flags |= PPC_ND_F_MORE;
                break;
            }
            memcpy(out->dns[out->dns_n++], o + 8 + 16 * k, 16);
        }
        break;
    }
    case 31: /* DNSSL */
        out->dnssl = 1;
        break;
    default:
        break;
    }
}

/* Walk ND options from off; want: the link-layer option type to keep (1 or
 * 2) for NS/NA, 0 for an RA (whose options go to ra_option). */
static void nd_options(const uint8_t *p, uint32_t n, uint32_t off, uint8_t *flags, struct ppc_ra *ra,
                       struct ppc_nsna *ns, unsigned want)
{
    unsigned i;

    for (i = 0; i < ND_OPTS_MAX && off < n; i++) {
        uint32_t len;

        if (n - off < 2) {
            *flags |= PPC_ND_F_TRUNC;
            return;
        }
        if (p[off + 1] == 0) {
            *flags |= PPC_ND_F_BAD; /* RFC 4861 4.6: a node must discard it */
            return;
        }
        len = (uint32_t)p[off + 1] * 8u;
        if (len > n - off) {
            *flags |= PPC_ND_F_TRUNC;
            return;
        }
        if (ra) {
            ra_option(p + off, len, ra);
        } else if (ns && p[off] == want && !ns->has_ll) {
            ns->has_ll = 1;
            memcpy(ns->ll, p + off + 2, 6);
        }
        off += len;
    }
    if (off < n) {
        *flags |= PPC_ND_F_MORE;
    }
}

int ppc_ra_parse(const uint8_t *p, uint32_t n, struct ppc_ra *out)
{
    memset(out, 0, sizeof(*out));
    if (!p) {
        n = 0;
    }
    if (n >= 1 && p[0] != 134) {
        out->flags |= PPC_ND_F_BAD;
        return -1;
    }
    /* As far as the bytes go: hop limit, flags, lifetime, timers. */
    if (n >= 5) {
        out->hop_limit = p[4];
    }
    if (n >= 6) {
        out->raflags = p[5];
    }
    if (n >= 8) {
        out->lifetime_s = rd16(p + 6);
    }
    if (n >= 12) {
        out->reachable_ms = rd32(p + 8);
    }
    if (n < RA_FIXED) {
        out->flags |= PPC_ND_F_TRUNC;
        return -1;
    }
    out->retrans_ms = rd32(p + 12);
    nd_options(p, n, RA_FIXED, &out->flags, out, NULL, 0);
    return 0;
}

int ppc_nsna_parse(const uint8_t *p, uint32_t n, struct ppc_nsna *out)
{
    memset(out, 0, sizeof(*out));
    if (!p) {
        n = 0;
    }
    if (n >= 1) {
        if (p[0] != 135 && p[0] != 136) {
            out->flags |= PPC_ND_F_BAD;
            return -1;
        }
        out->type = p[0];
    }
    if (n >= 5 && out->type == 136) {
        out->naflags = p[4] & (PPC_NA_R | PPC_NA_S | PPC_NA_O);
    }
    if (n < NSNA_FIXED) {
        out->flags |= PPC_ND_F_TRUNC;
        return -1;
    }
    memcpy(out->target, p + 8, 16);
    /* NS: the source link-layer address (type 1); NA: the target's (2). */
    nd_options(p, n, NSNA_FIXED, &out->flags, NULL, out, out->type == 135 ? 1u : 2u);
    return 0;
}

/* ---- DHCPv6 ----------------------------------------------------------------------------- */

struct d6walk {
    struct ppc_dhcp6 *out;
    int top_status;        /* a status code option at the message's own level was read */
    uint32_t relay_off;    /* the relay message option's data, 0 none */
    uint32_t relay_len;
};

static void d6_duid(uint8_t *dst, uint8_t *dst_len, const uint8_t *v, uint32_t len, uint8_t *flags)
{
    if (len < 2) {
        *flags |= PPC_ND_F_BAD; /* a DUID is its 2-byte type and more */
        return;
    }
    if (*dst_len) {
        return; /* the first one stands */
    }
    *dst_len = (uint8_t)(len > 255u ? 255u : len);
    memcpy(dst, v, len < PPC_DUID_MAX ? len : PPC_DUID_MAX);
}

static void d6_addr(struct ppc_dhcp6 *out, const uint8_t *a)
{
    if (out->addrs_n >= PPC_D6_ADDRS) {
        out->flags |= PPC_ND_F_MORE;
        return;
    }
    memcpy(out->addr[out->addrs_n++], a, 16);
}

/* IA_NA: IAID, T1, T2, then its own options: IAADDR (address, preferred
 * and valid lifetimes, options not read) and a status code. */
static void d6_ia_na(const uint8_t *v, uint32_t len, struct d6walk *w)
{
    struct ppc_dhcp6 *out = w->out;
    uint32_t off = 12;
    unsigned i;

    if (len < 12) {
        out->flags |= PPC_ND_F_BAD;
        return;
    }
    for (i = 0; i < D6_OPTS_MAX && off < len; i++) {
        uint16_t code;
        uint32_t olen;

        if (len - off < 4) {
            out->flags |= PPC_ND_F_TRUNC;
            return;
        }
        code = rd16(v + off);
        olen = rd16(v + off + 2);
        if (olen > len - off - 4u) {
            out->flags |= PPC_ND_F_TRUNC;
            return;
        }
        if (code == 5) {
            if (olen < 24) {
                out->flags |= PPC_ND_F_BAD;
            } else {
                d6_addr(out, v + off + 4);
            }
        } else if (code == 13) {
            if (olen < 2) {
                out->flags |= PPC_ND_F_BAD;
            } else if (!w->top_status && out->status == 0xffffu) {
                out->status = rd16(v + off + 4);
            }
        }
        off += 4u + olen;
    }
}

/* One message's options, p[0..n) after its fixed part; relay: the relay
 * message option is noted for the second walk. */
static void d6_options(const uint8_t *p, uint32_t n, struct d6walk *w, int relay, uint32_t base)
{
    struct ppc_dhcp6 *out = w->out;
    uint32_t off = 0;
    unsigned i;

    for (i = 0; i < D6_OPTS_MAX && off < n; i++) {
        uint16_t code;
        uint32_t len;
        const uint8_t *v;

        if (n - off < 4) {
            out->flags |= PPC_ND_F_TRUNC;
            return;
        }
        code = rd16(p + off);
        len = rd16(p + off + 2);
        if (len > n - off - 4u) {
            out->flags |= PPC_ND_F_TRUNC;
            return;
        }
        v = p + off + 4;
        switch (code) {
        case 1:
            d6_duid(out->client, &out->client_len, v, len, &out->flags);
            break;
        case 2:
            d6_duid(out->server, &out->server_len, v, len, &out->flags);
            break;
        case 3:
            d6_ia_na(v, len, w);
            break;
        case 9:
            if (relay && !w->relay_off) {
                w->relay_off = base + off + 4u;
                w->relay_len = len;
            }
            break;
        case 13:
            if (len < 2) {
                out->flags |= PPC_ND_F_BAD;
            } else if (!w->top_status) {
                w->top_status = 1;
                out->status = rd16(v);
            }
            break;
        case 23: {
            uint32_t k;

            if (len == 0 || len % 16u) {
                out->flags |= PPC_ND_F_BAD;
                break;
            }
            for (k = 0; k < len / 16u; k++) {
                if (out->dns_n >= PPC_D6_DNS) {
                    out->flags |= PPC_ND_F_MORE;
                    break;
                }
                memcpy(out->dns[out->dns_n++], v + 16u * k, 16);
            }
            break;
        }
        default:
            break;
        }
        off += 4u + len;
    }
    if (off < n) {
        out->flags |= PPC_ND_F_MORE;
    }
}

int ppc_dhcp6_parse(const uint8_t *p, uint32_t n, struct ppc_dhcp6 *out)
{
    struct d6walk w;

    memset(out, 0, sizeof(*out));
    memset(&w, 0, sizeof(w));
    w.out = out;
    out->status = 0xffffu;
    if (!p) {
        n = 0;
    }
    if (n >= 1) {
        out->msg = p[0];
    }
    if (n < D6_FIXED) {
        out->flags |= PPC_ND_F_TRUNC;
        return -1;
    }
    if (out->msg == 0) {
        out->flags |= PPC_ND_F_BAD;
        return -1;
    }
    if (out->msg != PPC_D6_RELAY_FORW && out->msg != PPC_D6_RELAY_REPL) {
        out->xid = (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        d6_options(p + D6_FIXED, n - D6_FIXED, &w, 0, D6_FIXED);
        return 0;
    }
    /* A relay message: hop count, link and peer address, options. Its
     * relay message option carries the message it relays, read once: a
     * relay message inside it is read for its own options, not opened. */
    if (n < D6_RELAY_FIXED) {
        out->flags |= PPC_ND_F_TRUNC;
        return -1;
    }
    d6_options(p + D6_RELAY_FIXED, n - D6_RELAY_FIXED, &w, 1, D6_RELAY_FIXED);
    if (w.relay_off) {
        const uint8_t *in = p + w.relay_off;
        uint32_t len = w.relay_len;
        uint32_t fixed;

        out->relayed = 1;
        /* What the relay's own level said gives way to the message it carries. */
        out->client_len = 0;
        out->server_len = 0;
        out->addrs_n = 0;
        out->dns_n = 0;
        out->status = 0xffffu;
        w.top_status = 0;
        if (len < D6_FIXED || in[0] == 0) {
            out->flags |= len < D6_FIXED ? PPC_ND_F_TRUNC : PPC_ND_F_BAD;
            return 0;
        }
        fixed = (in[0] == PPC_D6_RELAY_FORW || in[0] == PPC_D6_RELAY_REPL) ? D6_RELAY_FIXED : D6_FIXED;
        if (len < fixed) {
            out->flags |= PPC_ND_F_TRUNC;
            return 0;
        }
        d6_options(in + fixed, len - fixed, &w, 0, 0);
    }
    return 0;
}

const char *ppc_dhcp6_word(uint8_t msg)
{
    static const char *const words[] = { "?",       "SOLICIT", "ADVERTISE",    "REQUEST",    "CONFIRM",
                                         "RENEW",   "REBIND",  "REPLY",        "RELEASE",    "DECLINE",
                                         "RECONFIGURE", "INFO-REQUEST", "RELAY-FORW", "RELAY-REPL" };

    return msg < sizeof(words) / sizeof(words[0]) ? words[msg] : "?";
}

int ppc_duid_same(const uint8_t *a, uint8_t alen, const uint8_t *b, uint8_t blen)
{
    if (!a || !b || alen == 0 || alen != blen) {
        return 0;
    }
    return memcmp(a, b, alen < PPC_DUID_MAX ? alen : PPC_DUID_MAX) == 0;
}
