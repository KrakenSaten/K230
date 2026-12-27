/*
 * pocketpcap PORT. See ppc_port.h and docs/apps/packetshark/PORT.md §4.
 *
 * Shape: every table is a fixed array inside struct ppc_port, made by one
 * calloc in ppc_port_new() and never grown. The small tables are searched
 * whole; the DHCPv6 exchanges and the address claims are hashed with at most
 * PROBES places tried. A full table lets its least useful entry go and
 * counts it (`replaced`). Text in the tables is only the parsers' fixed,
 * sanitized fields and the events' fixed fields; the wire's text is made
 * when a row is asked for. No clock: time is the records' rel_ns.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_port.h"

#include "ppc_format.h"

#include <stdlib.h>
#include <string.h>

#define ETH_HDR 14u
#define VLAN_TAGS_MAX 2
#define PROBES 8u
#define PORT_AUTHS 4u
#define NS_PER_S 1000000000ull
/* A router is weighed against another while its latest advertisement is
 * this recent: RFC 4861 lets MaxRtrAdvInterval reach 1800 s. */
#define RA_FRESH_NS (1800ull * NS_PER_S)

static const uint8_t zero16[16];

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint32_t fnv(uint32_t h, const uint8_t *p, unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h ^ (h >> 15);
}

static uint64_t since(uint64_t now, uint64_t then)
{
    return now >= then ? now - then : 0;
}

static void tcopy(char *dst, size_t size, const char *src)
{
    size_t i = 0;

    if (size == 0) {
        return;
    }
    while (src && i + 1 < size && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int mac_ok(const uint8_t *m)
{
    static const uint8_t none[6];

    return !(m[0] & 1u) && memcmp(m, none, 6) != 0;
}

static int bits8(unsigned v)
{
    int c = 0;

    for (; v; v &= v - 1u) {
        c++;
    }
    return c;
}

/* ---- the tables -------------------------------------------------------------------------- */

struct nbr {
    uint8_t used;
    uint8_t proto;       /* PPC_L2C_LLDP or PPC_L2C_CDP */
    uint8_t nflags;      /* PPC_PN_SHUTDOWN, _EXPIRED, _CHANGED (PRIMARY is decided when asked) */
    uint8_t left;        /* NBR_LEFT was said for its present departure */
    uint8_t unjudged;    /* frames passed unseen since it was heard: its silence is not judged */
    uint8_t many;        /* bit j: NBR_MANY was said for it and neighbour j */
    uint8_t mac[6];
    uint32_t seq;
    uint32_t count;
    uint64_t first_ns;
    uint64_t last_ns;
    union {
        struct ppc_lldp l;
        struct ppc_cdp c;
    } u;
};

struct brg {
    uint8_t used;
    uint8_t bridge[8];
    uint8_t root[8];
    uint8_t mac[6];
    uint8_t version;
    uint8_t bflags;
    uint8_t pvst;
    uint16_t pvst_vlan;
    uint16_t port_id;
    uint16_t hello;      /* 1/256 s */
    uint16_t max_age;
    uint16_t fwd_delay;
    uint16_t mst_rev;
    uint32_t root_cost;
    uint32_t count;
    uint32_t tc;
    uint32_t seq;
    uint64_t first_ns;
    uint64_t last_ns;
    char mst_name[PPC_L2C_MST];
};

struct vlan {
    uint8_t used;
    uint8_t prios;
    uint8_t advertised;
    uint16_t vid;
    uint32_t frames;
    uint32_t seq;
    uint64_t last_ns;
};

struct auth {
    uint8_t used;
    uint8_t mac[6];
    uint32_t requests;
    uint64_t last_ns;
};

struct dot1x {
    uint32_t frames;
    uint32_t starts;
    uint32_t logoffs;
    uint32_t keys;
    uint32_t requests;
    uint32_t id_requests;
    uint32_t responses;
    uint32_t successes;
    uint32_t failures;
    uint32_t own;
    uint8_t asked;       /* an identity was asked for, and no frame passed unseen since */
    uint8_t open_said;   /* DOT1X_OPEN is said once a capture */
    uint8_t asker[6];
    uint32_t asked_seq;
    uint64_t asked_ns;   /* the first time */
    uint8_t methods_n;
    uint8_t method[PPC_PORT_EAP_METHODS];
    uint32_t seq;
    uint64_t first_ns;
    uint64_t last_ns;
};

struct rtr {
    uint8_t used;
    uint8_t ip[16];
    uint8_t mac[6];
    uint8_t raflags;
    uint8_t rflags;      /* PPC_PR_* */
    uint8_t hop_limit;
    uint8_t prefixes_n;
    uint8_t dns_n;
    uint8_t dns[16];
    uint16_t lifetime_s;
    uint32_t mtu;
    uint32_t count;
    uint32_t seq;
    uint64_t first_ns;
    uint64_t last_ns;
};

struct pfx {
    uint8_t used;
    uint8_t len;
    uint8_t pflags;
    uint8_t live;        /* bit i: router i advertises it with a non-zero valid lifetime */
    uint8_t dead;        /* bit i: router i advertises it with a valid lifetime of 0 */
    uint8_t prefix[16];
    uint8_t router[16];  /* who advertised it last */
    uint32_t valid_s;
    uint32_t preferred_s;
    uint32_t seq;
    uint64_t first_ns;
    uint64_t last_ns;
};

struct d6srv {
    uint8_t used;
    uint8_t duid_len;
    uint8_t duid[PPC_DUID_MAX];
    uint8_t ip[16];
    uint8_t mac[6];
    uint8_t has_dns;
    uint8_t dns[16];
    uint32_t advertises;
    uint32_t replies;
    uint32_t seq;
    uint64_t first_ns;
};

struct d6tx {
    uint8_t used;
    uint8_t complete;
    uint8_t client_len;
    uint8_t client[PPC_DUID_MAX];
    uint32_t xid;
    uint64_t last_ns;
};

struct claim {
    uint8_t used;
    uint8_t fresh;       /* every frame since it was made was seen: a change of MAC may be judged */
    uint8_t ip[16];
    uint8_t mac[6];
    uint32_t seq;
    uint64_t last_ns;
};

/* This device's neighbour solicitations for an address, unanswered so far. */
struct nswait {
    uint8_t used;
    uint8_t judged;
    uint8_t tries;
    uint8_t ip[16];
    uint32_t seq;        /* the first */
    uint64_t first_ns;
    uint64_t last_ns;
};

/* A duplicate address probe seen, for the claim that may answer it. */
struct probe6 {
    uint8_t used;
    uint8_t ip[16];
    uint8_t mac[6];
    uint32_t seq;
    uint64_t ns;
};

struct pevt {
    uint8_t used;
    uint8_t kind;
    uint8_t sev;
    uint8_t mac[6];
    uint8_t mac2[6];
    uint32_t count;
    uint32_t seq;
    uint32_t seq2;
    uint32_t v1;
    uint32_t v2;
    uint64_t first_ns;
    uint64_t last_ns;
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
};

/* The last root each BPDU sender (bridge id and port) named, kept apart
 * from the PPC_PORT_BRIDGES the screen lists: a trunk with more PVST+ VLANs
 * or MSTIs than that list holds turned every BPDU into a new entry and no
 * root change was ever seen (audit 2026-12-17, M8). Fixed size; when full
 * the sender heard least recently gives up its place, and is counted. */
#define PORT_ROOTS 64u
struct rootmem {
    uint8_t used;
    uint8_t bridge[8];
    uint16_t port_id;
    uint8_t root[8];
    uint32_t seq;
    uint64_t last_ns;
};

struct ppc_port {
    struct nbr nbrs[PPC_PORT_NBRS];
    struct brg bridges[PPC_PORT_BRIDGES];
    struct rootmem roots[PORT_ROOTS];
    struct vlan vlans[PPC_PORT_VLANS];
    struct dot1x x;
    struct auth auths[PORT_AUTHS];
    struct rtr routers[PPC_PORT_ROUTERS];
    struct pfx prefixes[PPC_PORT_PREFIXES];
    struct d6srv d6srv[PPC_PORT_D6SRV];
    struct d6tx d6tx[PPC_PORT_D6TX];
    struct claim addr6[PPC_PORT_ADDR6];
    struct nswait nswaits[PPC_PORT_NS_WAITS];
    struct probe6 probes6[PPC_PORT_DAD_PROBES];
    uint8_t rs_wait;     /* this device asked for a router: 1 waiting, 2 said */
    uint32_t rs_seq;     /* the first solicitation */
    uint64_t rs_ns;
    struct pevt events[PPC_PORT_EVENTS];
    struct ppc_port_totals st;
    struct ppc_evt_port_id id; /* what ppc_port_identity() hands out */
    uint32_t id_gen;
    uint8_t self[6];
    uint8_t have_self;
    uint8_t tagged_ev;   /* the VLAN_TAGGED event's place + 1, 0 none */
};

_Static_assert(PPC_PORT_NBRS <= 8 && PPC_PORT_ROUTERS <= 8, "neighbour and router sets are 8-bit masks");
_Static_assert(PPC_PORT_NBRS <= PPC_PORT_EVENTS && PPC_PORT_BRIDGES <= PPC_PORT_EVENTS &&
                   PPC_PORT_VLANS <= PPC_PORT_EVENTS && PPC_PORT_ROUTERS <= PPC_PORT_EVENTS &&
                   PPC_PORT_PREFIXES <= PPC_PORT_EVENTS && PPC_PORT_D6SRV <= PPC_PORT_EVENTS,
               "nth() orders at most PPC_PORT_EVENTS places");
_Static_assert((PPC_PORT_D6TX & (PPC_PORT_D6TX - 1u)) == 0 && (PPC_PORT_ADDR6 & (PPC_PORT_ADDR6 - 1u)) == 0,
               "hashed tables are powers of two");

struct ppc_port *ppc_port_new(void)
{
    struct ppc_port *pt = calloc(1, sizeof(struct ppc_port));

    if (pt) {
        pt->id_gen = 1;
    }
    return pt;
}

void ppc_port_free(struct ppc_port *pt)
{
    free(pt);
}

void ppc_port_set_self(struct ppc_port *pt, const uint8_t *mac)
{
    if (!pt) {
        return;
    }
    pt->have_self = mac != NULL;
    if (mac) {
        memcpy(pt->self, mac, 6);
    } else {
        memset(pt->self, 0, 6);
    }
}

void ppc_port_set_joined(struct ppc_port *pt, uint8_t joined)
{
    if (pt) {
        pt->st.joined = joined;
    }
}

uint32_t ppc_port_bytes(void)
{
    return (uint32_t)sizeof(struct ppc_port);
}

/* ---- text for the wire and the events, without the printf family --------------------- */

static const char hexd[] = "0123456789abcdef";

/* A bridge id as PPC_BRIDGE_TEXT: "8000.aa:bb:cc:dd:ee:ff". */
static void bridge_text(const uint8_t id[8], char *out)
{
    unsigned i;
    size_t o = 0;

    for (i = 0; i < 2; i++) {
        out[o++] = hexd[id[i] >> 4];
        out[o++] = hexd[id[i] & 15u];
    }
    out[o++] = '.';
    for (i = 2; i < 8; i++) {
        if (i > 2) {
            out[o++] = ':';
        }
        out[o++] = hexd[id[i] >> 4];
        out[o++] = hexd[id[i] & 15u];
    }
    out[o] = '\0';
}

static void mac_text(const uint8_t *m, char *out, size_t size)
{
    if (memcmp(m, zero16, 6) == 0) {
        out[0] = '\0';
    } else {
        ppc_format_addr(out, size, m, 6);
    }
}

static void ip6_text(const uint8_t *a, char *out, size_t size)
{
    ppc_format_addr(out, size, a, 16);
}

/* ---- events ------------------------------------------------------------------------------ */

static uint8_t kind_sev(unsigned kind)
{
    switch (kind) {
    case PPC_PK_RA_CONFLICT:
    case PPC_PK_D6_SERVERS:
    case PPC_PK_ND_DUPLICATE:
    case PPC_PK_ND_DAD:
    case PPC_PK_STP_ROOT:
    case PPC_PK_VLAN_MISMATCH:
        return PPC_NS_WARN;
    default:
        return PPC_NS_NOTE;
    }
}

/* The MAC part of a bridge id's text ("8000.aa:bb:.." from its fifth character). */
static const char *bridge_mac(const char *t)
{
    return strlen(t) > 5 ? t + 5 : t;
}

/* What makes two events of a kind the same thing seen again. */
static int same_event(const struct pevt *e, unsigned kind, const char *a, const char *b, const uint8_t *mac,
                      const uint8_t *mac2, uint32_t v1, uint32_t v2)
{
    if (!e->used || e->kind != kind) {
        return 0;
    }
    switch (kind) {
    case PPC_PK_RA_SECOND:
    case PPC_PK_RA_ZERO:
    case PPC_PK_D6_SERVERS:
    case PPC_PK_NBR_LEFT:
        return strcmp(e->a, a) == 0 && memcmp(e->mac, mac, 6) == 0;
    case PPC_PK_RA_CONFLICT:
        return strcmp(e->a, a) == 0 && strcmp(e->b, b) == 0 && e->v1 == v1;
    case PPC_PK_ND_DUPLICATE:
    case PPC_PK_ND_DAD:
    case PPC_PK_STP_TC:
        return strcmp(e->a, a) == 0;
    case PPC_PK_STP_BRIDGES:
        /* Two bridges, whatever priority (a PVST+ VLAN, an MSTI) their ids carry. */
        return strcmp(bridge_mac(e->a), bridge_mac(a)) == 0 && strcmp(bridge_mac(e->b), bridge_mac(b)) == 0;
    case PPC_PK_STP_ROOT:
    case PPC_PK_NBR_MANY:
        return strcmp(e->a, a) == 0 && strcmp(e->b, b) == 0;
    case PPC_PK_NBR_CHANGED:
        return memcmp(e->mac, mac, 6) == 0 && strcmp(e->a, a) == 0 && strcmp(e->b, b) == 0;
    case PPC_PK_VLAN_MISMATCH:
        return e->v1 == v1 && e->v2 == v2;
    case PPC_PK_VLAN_TAGGED:
        return 1;
    case PPC_PK_DOT1X_ASKED:
    case PPC_PK_DOT1X_FAILURE:
    case PPC_PK_DOT1X_SUCCESS:
    case PPC_PK_DOT1X_MKA:
        return memcmp(e->mac, mac, 6) == 0;
    case PPC_PK_DOT1X_AUTHS:
        return memcmp(e->mac, mac, 6) == 0 && memcmp(e->mac2, mac2, 6) == 0;
    case PPC_PK_DOT1X_OPEN:
        return 1;
    default:
        return 0;
    }
}

/* Tell an event. The same thing seen again is counted on the event that is
 * there; a new one takes a free place, else the oldest note's, else the
 * oldest warning's (events_lost). Returns its place. */
static unsigned event(struct ppc_port *pt, unsigned kind, const char *a, const char *b, const uint8_t *mac,
                      const uint8_t *mac2, uint32_t v1, uint32_t v2, uint64_t now, uint32_t seq, uint32_t seq2)
{
    uint8_t m[6];
    struct pevt *spare = NULL;
    struct pevt *e;
    unsigned i;

    if (!a) {
        a = "";
    }
    if (!b) {
        b = "";
    }
    if (mac) {
        memcpy(m, mac, 6);
    } else {
        memset(m, 0, 6);
    }
    for (i = 0; i < PPC_PORT_EVENTS; i++) {
        e = &pt->events[i];
        if (same_event(e, kind, a, b, m, mac2 ? mac2 : zero16, v1, v2)) {
            if (e->count < 0xffffffffu) {
                e->count++;
            }
            e->last_ns = now;
            e->seq = seq;
            if (seq2) {
                e->seq2 = seq2;
            }
            memcpy(e->mac, m, 6);
            if (mac2) {
                memcpy(e->mac2, mac2, 6);
            }
            tcopy(e->b, sizeof(e->b), b);
            if (kind != PPC_PK_VLAN_TAGGED) {
                e->v1 = v1; /* VLAN_TAGGED keeps the first VLAN it saw */
                e->v2 = v2;
            }
            return i;
        }
        if (!spare || (spare->used && (!e->used || e->sev < spare->sev ||
                                       (e->sev == spare->sev && e->last_ns < spare->last_ns)))) {
            spare = e;
        }
    }
    if (spare->used) {
        pt->st.events_lost++;
        if ((unsigned)pt->tagged_ev == (unsigned)(spare - pt->events) + 1u) {
            pt->tagged_ev = 0;
        }
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    spare->kind = (uint8_t)kind;
    spare->sev = kind_sev(kind);
    spare->count = 1;
    spare->seq = seq;
    spare->seq2 = seq2;
    spare->first_ns = now;
    spare->last_ns = now;
    spare->v1 = v1;
    spare->v2 = v2;
    memcpy(spare->mac, m, 6);
    if (mac2) {
        memcpy(spare->mac2, mac2, 6);
    }
    tcopy(spare->a, sizeof(spare->a), a);
    tcopy(spare->b, sizeof(spare->b), b);
    return (unsigned)(spare - pt->events);
}

/* Two texts in a stable order, so a pair is one event whichever spoke first. */
static void pair_order(const char **a, const char **b)
{
    if (strcmp(*a, *b) > 0) {
        const char *t = *a;

        *a = *b;
        *b = t;
    }
}

/* ---- neighbours -------------------------------------------------------------------------- */

static int nbr_gone(const struct nbr *e)
{
    return (e->nflags & (PPC_PN_SHUTDOWN | PPC_PN_EXPIRED)) != 0;
}

static const char *nbr_chassis(const struct nbr *e)
{
    return e->proto == PPC_L2C_LLDP ? e->u.l.chassis : e->u.c.device_id;
}

static const char *nbr_port(const struct nbr *e)
{
    return e->proto == PPC_L2C_LLDP ? e->u.l.port : e->u.c.port;
}

static const char *nbr_name(const struct nbr *e)
{
    return e->proto == PPC_L2C_LLDP ? e->u.l.sys_name : e->u.c.device_id;
}

static const char *nbr_label(const struct nbr *e)
{
    return nbr_name(e)[0] ? nbr_name(e) : nbr_chassis(e);
}

static uint16_t nbr_caps(const struct nbr *e)
{
    return e->proto == PPC_L2C_LLDP ? e->u.l.caps : e->u.c.caps;
}

static uint16_t nbr_ttl(const struct nbr *e)
{
    return e->proto == PPC_L2C_LLDP ? e->u.l.ttl_s : e->u.c.ttl_s;
}

static uint16_t nbr_vlan(const struct nbr *e)
{
    return e->proto == PPC_L2C_LLDP ? e->u.l.pvid : e->u.c.native_vlan;
}

/* LLDP-MED's voice VLAN counts only for a known, tagged policy. */
static uint16_t nbr_voice(const struct nbr *e)
{
    if (e->proto == PPC_L2C_CDP) {
        return e->u.c.voice_vlan;
    }
    return (e->u.l.voice & 7u) == 3u ? e->u.l.voice_vlan : 0;
}

static uint8_t nbr_mgmt(const struct nbr *e, const uint8_t **addr)
{
    *addr = e->proto == PPC_L2C_LLDP ? e->u.l.mgmt : e->u.c.mgmt;
    return e->proto == PPC_L2C_LLDP ? e->u.l.mgmt_af : e->u.c.mgmt_af;
}

static unsigned af_len(uint8_t af)
{
    return af == PPC_L2C_AF_IPV4 ? 4u : af == PPC_L2C_AF_IPV6 ? 16u : af == PPC_L2C_AF_MAC ? 6u : 0u;
}

/* Two host names for one device: equal up to the first dot, case aside
 * ("sw-access-12" and "SW-ACCESS-12.example.net"). */
static int host_same(const char *a, const char *b)
{
    size_t i;

    if (!a[0] || !b[0]) {
        return 0;
    }
    for (i = 0; i < PPC_L2C_NAME; i++) {
        char x = a[i] == '.' ? '\0' : a[i];
        char y = b[i] == '.' ? '\0' : b[i];

        if (x >= 'A' && x <= 'Z') {
            x = (char)(x - 'A' + 'a');
        }
        if (y >= 'A' && y <= 'Z') {
            y = (char)(y - 'A' + 'a');
        }
        if (x != y) {
            return 0;
        }
        if (!x) {
            return 1;
        }
    }
    return 1;
}

/* Whether two neighbours are one device speaking LLDP and CDP, or the same
 * protocol from two of its ports: one MAC, one name or one management
 * address. */
static int same_device(const struct nbr *a, const struct nbr *b)
{
    const uint8_t *ma;
    const uint8_t *mb;
    uint8_t fa = nbr_mgmt(a, &ma);
    uint8_t fb = nbr_mgmt(b, &mb);

    if (memcmp(a->mac, b->mac, 6) == 0 || host_same(nbr_name(a), nbr_name(b))) {
        return 1;
    }
    return fa != PPC_L2C_AF_NONE && fa == fb && memcmp(ma, mb, af_len(fa)) == 0;
}

/* Whether a should be headlined before b: one still there before one that
 * left, LLDP before CDP, infrastructure before a station, the most
 * recently heard. */
static int primary_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    const struct nbr *x = &pt->nbrs[a];
    const struct nbr *y = &pt->nbrs[b];
    int ix = (nbr_caps(x) & PPC_CAP_INFRA) != 0;
    int iy = (nbr_caps(y) & PPC_CAP_INFRA) != 0;

    if (nbr_gone(x) != nbr_gone(y)) {
        return !nbr_gone(x);
    }
    if (x->proto != y->proto) {
        return x->proto == PPC_L2C_LLDP;
    }
    if (ix != iy) {
        return ix;
    }
    if (x->last_ns != y->last_ns) {
        return x->last_ns > y->last_ns;
    }
    return a < b;
}

static int primary_of(const struct ppc_port *pt)
{
    int best = -1;
    unsigned i;

    for (i = 0; i < PPC_PORT_NBRS; i++) {
        if (pt->nbrs[i].used && (best < 0 || primary_before(pt, i, (unsigned)best))) {
            best = (int)i;
        }
    }
    return best;
}

/* The same device in the other protocol, for what the primary does not say. */
static const struct nbr *other_of(const struct ppc_port *pt, const struct nbr *e)
{
    unsigned i;

    for (i = 0; i < PPC_PORT_NBRS; i++) {
        const struct nbr *o = &pt->nbrs[i];

        if (o->used && o != e && o->proto != e->proto && !nbr_gone(o) && same_device(e, o)) {
            return o;
        }
    }
    return NULL;
}

/* Remake what port.id carries; its generation moves when anything in it does. */
static void id_refresh(struct ppc_port *pt)
{
    struct ppc_evt_port_id id;
    int p = primary_of(pt);
    unsigned i;

    memset(&id, 0, sizeof(id));
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        id.nbrs = (uint8_t)(id.nbrs + (pt->nbrs[i].used ? 1u : 0u));
    }
    if (p >= 0) {
        const struct nbr *e = &pt->nbrs[p];
        const struct nbr *o = other_of(pt, e);

        id.src = e->proto == PPC_L2C_LLDP ? PPC_PS_LLDP : PPC_PS_CDP;
        id.seq = e->seq;
        id.last_us = e->last_ns / 1000u;
        id.ttl_s = nbr_ttl(e);
        tcopy(id.name, sizeof(id.name), nbr_name(e));
        tcopy(id.chassis, sizeof(id.chassis), nbr_chassis(e));
        tcopy(id.port, sizeof(id.port), nbr_port(e));
        if (e->proto == PPC_L2C_LLDP) {
            tcopy(id.port_desc, sizeof(id.port_desc), e->u.l.port_desc);
            id.poe = e->u.l.poe;
            id.poe_class = e->u.l.poe_class;
            id.poe_alloc_dw = e->u.l.poe_alloc_dw;
        } else {
            id.poe = e->u.c.poe;
            id.poe_alloc_dw = e->u.c.poe_alloc_dw;
        }
        id.vlan = nbr_vlan(e);
        id.voice_vlan = nbr_voice(e);
        if (o) {
            if (!id.vlan) {
                id.vlan = nbr_vlan(o);
            }
            if (!id.voice_vlan) {
                id.voice_vlan = nbr_voice(o);
            }
            if (!id.poe && o->proto == PPC_L2C_CDP) {
                id.poe = o->u.c.poe;
                id.poe_alloc_dw = o->u.c.poe_alloc_dw;
            } else if (!id.poe && o->proto == PPC_L2C_LLDP) {
                id.poe = o->u.l.poe;
                id.poe_class = o->u.l.poe_class;
                id.poe_alloc_dw = o->u.l.poe_alloc_dw;
            }
        }
    }
    if (memcmp(&id, &pt->id, sizeof(id)) != 0) {
        memcpy(&pt->id, &id, sizeof(id));
        if (++pt->id_gen == 0) {
            pt->id_gen = 1;
        }
    }
}

/* ---- VLANs ------------------------------------------------------------------------------- */

static struct vlan *vlan_of(struct ppc_port *pt, uint16_t vid)
{
    struct vlan *spare = NULL;
    unsigned i;

    for (i = 0; i < PPC_PORT_VLANS; i++) {
        struct vlan *v = &pt->vlans[i];

        if (v->used && v->vid == vid) {
            return v;
        }
        /* A free place, else one nothing advertises, the longest unseen. */
        if (!spare || (spare->used && (!v->used || (!v->advertised && spare->advertised) ||
                                       (!v->advertised == !spare->advertised && v->last_ns < spare->last_ns)))) {
            spare = v;
        }
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    spare->vid = vid;
    return spare;
}

static void vlan_advertised(struct ppc_port *pt, uint16_t vid, uint8_t bit)
{
    if (vid >= 1 && vid <= 4094) {
        vlan_of(pt, vid)->advertised |= bit;
    }
}

static void vlan_frame(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t seq)
{
    struct vlan *v;
    uint16_t tci;
    unsigned at;

    if (!(r->flags & PPC_F_VLAN)) {
        pt->st.untagged++;
        return;
    }
    pt->st.tagged++;
    if (n < ETH_HDR + 4u) {
        return;
    }
    /* The outer tag: the one the switch port puts on. */
    tci = rd16(d + ETH_HDR);
    v = vlan_of(pt, tci & 0x0fffu);
    if (v->frames < 0xffffffffu) {
        v->frames++;
    }
    v->prios |= (uint8_t)(1u << (tci >> 13));
    v->seq = seq;
    v->last_ns = r->rel_ns;
    at = pt->tagged_ev;
    if (at && pt->events[at - 1u].used && pt->events[at - 1u].kind == PPC_PK_VLAN_TAGGED) {
        struct pevt *e = &pt->events[at - 1u];

        if (e->count < 0xffffffffu) {
            e->count++;
        }
        e->last_ns = r->rel_ns;
        e->seq = seq;
        return;
    }
    pt->tagged_ev = (uint8_t)(event(pt, PPC_PK_VLAN_TAGGED, NULL, NULL, NULL, NULL, tci & 0x0fffu, 0, r->rel_ns, seq, 0) +
                              1u);
}

/* ---- LLDP and CDP ---------------------------------------------------------------------- */

static void nbr_reset_many(struct ppc_port *pt, unsigned i)
{
    unsigned j;

    for (j = 0; j < PPC_PORT_NBRS; j++) {
        pt->nbrs[j].many &= (uint8_t)~(1u << i);
    }
}

/* The neighbour a frame comes from. *changed: an entry of the same
 * protocol whose MAC, or whose chassis from another MAC, now names another
 * chassis or port. */
static struct nbr *nbr_of(struct ppc_port *pt, unsigned proto, const uint8_t *mac, const char *chassis,
                          const char *port, int *changed)
{
    struct nbr *by_mac = NULL;
    struct nbr *by_chassis = NULL;
    struct nbr *spare = NULL;
    unsigned i;

    *changed = 0;
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        struct nbr *e = &pt->nbrs[i];

        if (e->used && e->proto == proto) {
            int same_mac = memcmp(e->mac, mac, 6) == 0;
            int same_chassis = strcmp(nbr_chassis(e), chassis) == 0;

            if (same_mac && same_chassis && strcmp(nbr_port(e), port) == 0) {
                return e;
            }
            if (same_mac && !by_mac) {
                by_mac = e;
            } else if (same_chassis && chassis[0] && !by_chassis) {
                /* (two that give no id are not one for it; one that gives none
                 * is itself again by its MAC and port, above) */
                by_chassis = e;
            }
        }
        /* A free place, else one that left, the longest unheard. */
        if (!spare || (spare->used && (!e->used || (nbr_gone(e) && !nbr_gone(spare)) ||
                                       (nbr_gone(e) == nbr_gone(spare) && e->last_ns < spare->last_ns)))) {
            spare = e;
        }
    }
    if (by_mac || by_chassis) {
        *changed = 1;
        return by_mac ? by_mac : by_chassis;
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    nbr_reset_many(pt, (unsigned)(spare - pt->nbrs));
    memset(spare, 0, sizeof(*spare));
    spare->proto = (uint8_t)proto;
    memcpy(spare->mac, mac, 6);
    return spare;
}

/* Two bridges heard together: the one that appeared later was heard while
 * the other still spoke after it appeared. A re-patch, where the old one
 * falls silent as the new one appears, is not two. */
static int heard_together(const struct nbr *a, const struct nbr *b)
{
    const struct nbr *later = a->first_ns >= b->first_ns ? a : b;
    const struct nbr *earlier = later == a ? b : a;

    return earlier->last_ns > later->first_ns;
}

static void nbr_judge(struct ppc_port *pt, struct nbr *x, uint64_t now, uint32_t seq)
{
    unsigned xi = (unsigned)(x - pt->nbrs);
    unsigned i;
    unsigned j;

    if (!nbr_gone(x) && (nbr_caps(x) & PPC_CAP_BRIDGE)) {
        for (i = 0; i < PPC_PORT_NBRS; i++) {
            struct nbr *y = &pt->nbrs[i];
            const char *a;
            const char *b;

            if (!y->used || y == x || nbr_gone(y) || !(nbr_caps(y) & PPC_CAP_BRIDGE) || (x->many & (1u << i)) ||
                same_device(x, y) || !heard_together(x, y)) {
                continue;
            }
            x->many |= (uint8_t)(1u << i);
            y->many |= (uint8_t)(1u << xi);
            a = nbr_label(x);
            b = nbr_label(y);
            pair_order(&a, &b);
            /* mac goes with a, mac2 with b */
            event(pt, PPC_PK_NBR_MANY, a, b, a == nbr_label(x) ? x->mac : y->mac, a == nbr_label(x) ? y->mac : x->mac,
                  0, 0, now, seq, y->seq);
        }
    }
    /* LLDP's port VLAN against CDP's native VLAN, for one device. That each
     * protocol has one speaker does not make the two one: a small switch
     * passes on the CDP of the switch behind it. */
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        const struct nbr *l = &pt->nbrs[i];

        if (!l->used || l->proto != PPC_L2C_LLDP || nbr_gone(l) || !l->u.l.pvid) {
            continue;
        }
        for (j = 0; j < PPC_PORT_NBRS; j++) {
            const struct nbr *c = &pt->nbrs[j];

            if (!c->used || c->proto != PPC_L2C_CDP || nbr_gone(c) || !c->u.c.native_vlan ||
                c->u.c.native_vlan == l->u.l.pvid || (l != x && c != x) || !same_device(l, c)) {
                continue;
            }
            event(pt, PPC_PK_VLAN_MISMATCH, nbr_label(l), nbr_label(c), l->mac, c->mac, l->u.l.pvid,
                  c->u.c.native_vlan, now, seq, l == x ? c->seq : l->seq);
        }
    }
}

static void nbr_frame(struct ppc_port *pt, unsigned proto, const struct ppc_lldp *l, const struct ppc_cdp *c,
                      const uint8_t *mac, uint64_t now, uint32_t seq)
{
    const char *chassis = proto == PPC_L2C_LLDP ? l->chassis : c->device_id;
    const char *port = proto == PPC_L2C_LLDP ? l->port : c->port;
    int shutdown = proto == PPC_L2C_LLDP && (l->flags & PPC_L2C_F_SHUTDOWN);
    int changed;
    struct nbr *e = nbr_of(pt, proto, mac, chassis, port, &changed);
    uint32_t prev_seq = e->seq;

    if (changed) {
        /* Say which changed: the port, else the chassis. */
        const char *now_txt = strcmp(nbr_port(e), port) != 0 ? port : chassis;
        const char *was_txt = strcmp(nbr_port(e), port) != 0 ? nbr_port(e) : nbr_chassis(e);

        event(pt, PPC_PK_NBR_CHANGED, now_txt, was_txt, mac, e->mac, 0, 0, now, seq, prev_seq);
        e->nflags |= PPC_PN_CHANGED;
        memcpy(e->mac, mac, 6);
    }
    if (!e->used) {
        e->used = 1;
        e->first_ns = now;
    }
    if (shutdown && e->count && !changed) {
        /* A withdrawal carries the ids and TTL alone: what was said before stays. */
        e->u.l.ttl_s = 0;
    } else if (proto == PPC_L2C_LLDP) {
        e->u.l = *l;
    } else {
        e->u.c = *c;
    }
    if (e->count < 0xffffffffu) {
        e->count++;
    }
    e->seq = seq;
    e->last_ns = now;
    e->unjudged = 0;
    if (shutdown) {
        e->nflags = (uint8_t)((e->nflags & ~PPC_PN_EXPIRED) | PPC_PN_SHUTDOWN);
        if (!e->left) {
            e->left = 1;
            event(pt, PPC_PK_NBR_LEFT, nbr_port(e), NULL, e->mac, NULL, 0, 0, now, seq, prev_seq);
        }
    } else {
        e->nflags &= (uint8_t)~(PPC_PN_SHUTDOWN | PPC_PN_EXPIRED);
        e->left = 0;
        if (proto == PPC_L2C_LLDP) {
            unsigned k;

            vlan_advertised(pt, l->pvid, 0x01u);
            for (k = 0; k < l->vlans_n && k < PPC_L2C_VLANS; k++) {
                vlan_advertised(pt, l->vlan_id[k], 0x02u);
            }
        } else {
            vlan_advertised(pt, c->native_vlan, 0x04u);
        }
        vlan_advertised(pt, nbr_voice(e), 0x08u);
    }
    nbr_judge(pt, e, now, seq);
    id_refresh(pt);
}

/* ---- spanning tree ----------------------------------------------------------------------- */

static struct brg *brg_of(struct ppc_port *pt, const uint8_t *bridge, uint16_t port_id, int *fresh)
{
    struct brg *spare = NULL;
    unsigned i;

    *fresh = 0;
    for (i = 0; i < PPC_PORT_BRIDGES; i++) {
        struct brg *b = &pt->bridges[i];

        if (b->used && b->port_id == port_id && memcmp(b->bridge, bridge, 8) == 0) {
            return b;
        }
        if (!spare || (spare->used && (!b->used || b->last_ns < spare->last_ns))) {
            spare = b;
        }
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    memset(spare, 0, sizeof(*spare));
    *fresh = 1;
    return spare;
}

static struct rootmem *root_of(struct ppc_port *pt, const uint8_t *bridge, uint16_t port_id, int *fresh)
{
    struct rootmem *spare = NULL;
    unsigned i;

    *fresh = 0;
    for (i = 0; i < PORT_ROOTS; i++) {
        struct rootmem *r = &pt->roots[i];

        if (r->used && r->port_id == port_id && memcmp(r->bridge, bridge, 8) == 0) {
            return r;
        }
        if (!spare || (spare->used && (!r->used || r->last_ns < spare->last_ns))) {
            spare = r;
        }
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    memcpy(spare->bridge, bridge, 8);
    spare->port_id = port_id;
    *fresh = 1;
    return spare;
}

static void stp_frame(struct ppc_port *pt, const struct ppc_stp *s, const uint8_t *mac, uint64_t now, uint32_t seq)
{
    struct rootmem *rm;
    int rfresh;
    char t1[PPC_BRIDGE_TEXT];
    char t2[PPC_BRIDGE_TEXT];
    int tc = s->type == PPC_STP_TYPE_TCN || (s->bflags & PPC_STP_FLAG_TC);
    struct brg *b;
    int fresh;
    unsigned i;

    if (tc) {
        pt->st.stp_tc++;
    }
    if (s->type == PPC_STP_TYPE_TCN) {
        /* A notification names no bridge: the latest one heard from its source. */
        struct brg *by = NULL;

        for (i = 0; i < PPC_PORT_BRIDGES; i++) {
            if (pt->bridges[i].used && memcmp(pt->bridges[i].mac, mac, 6) == 0 &&
                (!by || pt->bridges[i].last_ns > by->last_ns)) {
                by = &pt->bridges[i];
            }
        }
        if (by) {
            by->count++;
            by->tc++;
            by->seq = seq;
            by->last_ns = now;
            bridge_text(by->bridge, t1);
        } else {
            ppc_format_addr(t1, sizeof(t1), mac, 6);
        }
        event(pt, PPC_PK_STP_TC, t1, NULL, mac, NULL, 0, 0, now, seq, 0);
        return;
    }
    b = brg_of(pt, s->bridge, s->port_id, &fresh);
    rm = root_of(pt, s->bridge, s->port_id, &rfresh);
    if (!rfresh && memcmp(rm->root, s->root, 8) != 0) {
        bridge_text(s->root, t1);
        bridge_text(rm->root, t2);
        event(pt, PPC_PK_STP_ROOT, t1, t2, mac, NULL, 0, 0, now, seq, rm->seq);
    }
    memcpy(rm->root, s->root, 8);
    rm->seq = seq;
    rm->last_ns = now;
    if (fresh) {
        for (i = 0; i < PPC_PORT_BRIDGES; i++) {
            const struct brg *o = &pt->bridges[i];
            const char *a = t1;
            const char *z = t2;

            /* Another bridge, not the same one under another priority
             * (PVST+ and MSTP put a VLAN or an instance in it). */
            if (!o->used || o == b || memcmp(o->bridge + 2, s->bridge + 2, 6) == 0) {
                continue;
            }
            bridge_text(s->bridge, t1);
            bridge_text(o->bridge, t2);
            if (strcmp(bridge_mac(a), bridge_mac(z)) > 0) {
                a = t2; /* ordered by the bridges' MACs: one pair, one event */
                z = t1;
            }
            event(pt, PPC_PK_STP_BRIDGES, a, z, mac, o->mac, 0, 0, now, seq, o->seq);
        }
        b->used = 1;
        memcpy(b->bridge, s->bridge, 8);
        b->port_id = s->port_id;
        b->first_ns = now;
    }
    memcpy(b->root, s->root, 8);
    memcpy(b->mac, mac, 6);
    b->version = s->version;
    b->bflags = s->bflags;
    b->pvst = s->pvst;
    b->pvst_vlan = s->pvst_vlan;
    b->root_cost = s->root_cost;
    b->hello = s->hello;
    b->max_age = s->max_age;
    b->fwd_delay = s->fwd_delay;
    memcpy(b->mst_name, s->mst_name, sizeof(b->mst_name));
    b->mst_name[sizeof(b->mst_name) - 1] = '\0';
    b->mst_rev = s->mst_rev;
    if (b->count < 0xffffffffu) {
        b->count++;
    }
    b->seq = seq;
    b->last_ns = now;
    if (tc) {
        b->tc++;
        bridge_text(b->bridge, t1);
        event(pt, PPC_PK_STP_TC, t1, NULL, mac, NULL, 0, 0, now, seq, 0);
    }
}

/* ---- 802.1X ------------------------------------------------------------------------------ */

static void eapol_frame(struct ppc_port *pt, const struct ppc_eapol *e, const uint8_t *mac, int own, uint64_t now,
                        uint32_t seq)
{
    struct dot1x *x = &pt->x;

    if (!x->frames) {
        x->first_ns = now;
    }
    x->frames++;
    x->seq = seq;
    x->last_ns = now;
    if (own) {
        x->own++;
    }
    switch (e->type) {
    case PPC_EAPOL_START:
        x->starts++;
        return;
    case PPC_EAPOL_LOGOFF:
        x->logoffs++;
        return;
    case PPC_EAPOL_KEY:
        x->keys++;
        return;
    case PPC_EAPOL_MKA:
        if (!own) {
            event(pt, PPC_PK_DOT1X_MKA, NULL, NULL, mac, NULL, 0, 0, now, seq, 0);
        }
        return;
    case PPC_EAPOL_EAP:
        break;
    default:
        return;
    }
    switch (e->eap_code) {
    case PPC_EAP_REQUEST: {
        struct auth *spare = NULL;
        struct auth *a = NULL;
        const struct auth *other = NULL;
        unsigned i;

        if (own) {
            return; /* this device asks nothing of anyone */
        }
        x->requests++;
        pt->st.eap_req++;
        for (i = 0; i < PORT_AUTHS; i++) {
            struct auth *c = &pt->auths[i];

            if (c->used && memcmp(c->mac, mac, 6) == 0) {
                a = c;
                break;
            }
            if (!spare || (spare->used && (!c->used || c->last_ns < spare->last_ns))) {
                spare = c;
            }
        }
        if (!a) {
            if (spare->used) {
                pt->st.replaced++;
            }
            a = spare;
            memset(a, 0, sizeof(*a));
            a->used = 1;
            memcpy(a->mac, mac, 6);
            for (i = 0; i < PORT_AUTHS; i++) {
                const struct auth *c = &pt->auths[i];

                if (c != a && c->used && (!other || c->last_ns > other->last_ns)) {
                    other = c;
                }
            }
            if (other) { /* one pair, with the one heard last: many can't fill the ring */
                int lower = memcmp(mac, other->mac, 6) < 0;

                event(pt, PPC_PK_DOT1X_AUTHS, NULL, NULL, lower ? mac : other->mac, lower ? other->mac : mac, 0, 0, now,
                      seq, 0);
            }
        }
        a->requests++;
        a->last_ns = now;
        if (e->eap_type == 1) {
            x->id_requests++;
            if (!x->asked) {
                x->asked = 1;
                x->asked_ns = now;
            }
            x->asked_seq = seq;
            memcpy(x->asker, mac, 6);
            event(pt, PPC_PK_DOT1X_ASKED, NULL, NULL, mac, NULL, 0, 0, now, seq, 0);
        } else if (e->eap_type > 2) {
            /* A method the authenticator asks for (not Identity, not a
             * Notification): its number, never its data. */
            for (i = 0; i < x->methods_n && x->method[i] != e->eap_type; i++) {
            }
            if (i == x->methods_n && x->methods_n < PPC_PORT_EAP_METHODS) {
                x->method[x->methods_n++] = e->eap_type;
            }
        }
        return;
    }
    case PPC_EAP_RESPONSE:
        x->responses++;
        return;
    case PPC_EAP_SUCCESS:
        x->successes++;
        if (!own) {
            event(pt, PPC_PK_DOT1X_SUCCESS, NULL, NULL, mac, NULL, x->own != 0, 0, now, seq, 0);
        }
        return;
    case PPC_EAP_FAILURE:
        x->failures++;
        pt->st.eap_fail++;
        event(pt, PPC_PK_DOT1X_FAILURE, NULL, NULL, mac, NULL, 0, 0, now, seq, 0);
        return;
    default:
        return;
    }
}

static int is_own(const struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d)
{
    return (r->flags & PPC_F_OUT) || (pt->have_self && memcmp(d + 6, pt->self, 6) == 0);
}

/* An ARP or IP frame to this device's own MAC, though the switch asked for
 * 802.1X and this device sent no EAPOL: the port is not closed to it. A
 * group's frames say nothing, since a closed port may still send those. */
static void open_port(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t seq)
{
    struct dot1x *x = &pt->x;

    if (!x->asked || x->open_said || x->own || !pt->have_self || memcmp(d, pt->self, 6) != 0 || is_own(pt, r, d) ||
        (r->l3 != PPC_L3_IPV4 && r->l3 != PPC_L3_IPV6 && r->l3 != PPC_L3_ARP) || (r->flags & PPC_F_MALFORMED) ||
        since(r->rel_ns, x->asked_ns) < PPC_PORT_X_SETTLE_NS) {
        return;
    }
    x->open_said = 1;
    event(pt, PPC_PK_DOT1X_OPEN, NULL, NULL, x->asker, d + 6, 0, 0, r->rel_ns, seq, x->asked_seq);
}

static void control(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t seq)
{
    uint32_t pdu;
    enum ppc_l2c_kind k = ppc_l2c_classify(d, n, &pdu);
    const uint8_t *mac = d + 6;
    int own = is_own(pt, r, d);
    uint64_t now = r->rel_ns;

    switch (k) {
    case PPC_L2C_LLDP: {
        struct ppc_lldp l;

        pt->st.lldp++;
        if (ppc_lldp_parse(d + pdu, n - pdu, &l) != 0) {
            pt->st.bad++;
        } else if (!own && mac_ok(mac)) {
            nbr_frame(pt, PPC_L2C_LLDP, &l, NULL, mac, now, seq);
        }
        break;
    }
    case PPC_L2C_CDP: {
        struct ppc_cdp c;

        pt->st.cdp++;
        if (ppc_cdp_parse(d + pdu, n - pdu, &c) != 0) {
            pt->st.bad++;
        } else if (!own && mac_ok(mac)) {
            nbr_frame(pt, PPC_L2C_CDP, NULL, &c, mac, now, seq);
        }
        break;
    }
    case PPC_L2C_STP: {
        struct ppc_stp s;
        /* SNAP (PVST+) ends in the PID 0x010b; LLC in its control byte 0x03. */
        int pvst = pdu >= 2 && d[pdu - 2] == 0x01 && d[pdu - 1] == 0x0b;

        pt->st.stp++;
        if (ppc_stp_parse(d + pdu, n - pdu, pvst, &s) != 0) {
            pt->st.bad++;
        } else if (!own) {
            stp_frame(pt, &s, mac, now, seq);
        }
        break;
    }
    case PPC_L2C_EAPOL: {
        struct ppc_eapol e;

        pt->st.eapol++;
        if (ppc_eapol_parse(d + pdu, n - pdu, &e) != 0) {
            pt->st.bad++;
        } else {
            eapol_frame(pt, &e, mac, own, now, seq);
        }
        break;
    }
    default:
        break;
    }
}

/* ---- IPv6: routers, prefixes, address claims ------------------------------------------- */

static int ip6_unspec(const uint8_t *a)
{
    return memcmp(a, zero16, 16) == 0;
}

static int ip6_linklocal(const uint8_t *a)
{
    return a[0] == 0xfe && (a[1] & 0xc0u) == 0x80u;
}

static void rtr_forget(struct ppc_port *pt, unsigned i)
{
    unsigned k;

    for (k = 0; k < PPC_PORT_PREFIXES; k++) {
        pt->prefixes[k].live &= (uint8_t)~(1u << i);
        pt->prefixes[k].dead &= (uint8_t)~(1u << i);
    }
}

static struct rtr *rtr_of(struct ppc_port *pt, const uint8_t *ip, const uint8_t *mac, uint64_t now)
{
    struct rtr *spare = NULL;
    unsigned i;

    for (i = 0; i < PPC_PORT_ROUTERS; i++) {
        struct rtr *x = &pt->routers[i];

        if (x->used && memcmp(x->ip, ip, 16) == 0 && memcmp(x->mac, mac, 6) == 0) {
            return x;
        }
        if (!spare || (spare->used && (!x->used || x->last_ns < spare->last_ns))) {
            spare = x;
        }
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    rtr_forget(pt, (unsigned)(spare - pt->routers));
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    memcpy(spare->ip, ip, 16);
    memcpy(spare->mac, mac, 6);
    spare->first_ns = now;
    return spare;
}

static void ra_conflict(struct ppc_port *pt, struct rtr *x, struct rtr *o, uint32_t what, uint64_t now, uint32_t seq)
{
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
    const char *pa = a;
    const char *pb = b;

    x->rflags |= PPC_PR_CONFLICT;
    o->rflags |= PPC_PR_CONFLICT;
    ip6_text(x->ip, a, sizeof(a));
    ip6_text(o->ip, b, sizeof(b));
    pair_order(&pa, &pb);
    event(pt, PPC_PK_RA_CONFLICT, pa, pb, x->mac, o->mac, what, 0, now, seq, o->seq);
}

static struct pfx *pfx_of(struct ppc_port *pt, const struct ppc_ra_prefix *p, uint64_t now)
{
    struct pfx *spare = NULL;
    uint8_t want[16];
    unsigned i;
    unsigned len = p->len > 128 ? 128u : p->len;

    /* The prefix as its length says: bits past it do not make another one. */
    memset(want, 0, sizeof(want));
    memcpy(want, p->prefix, len / 8u);
    if (len % 8u) {
        want[len / 8u] = (uint8_t)(p->prefix[len / 8u] & (0xffu << (8u - len % 8u)));
    }
    for (i = 0; i < PPC_PORT_PREFIXES; i++) {
        struct pfx *x = &pt->prefixes[i];

        if (x->used && x->len == p->len && memcmp(x->prefix, want, 16) == 0) {
            return x;
        }
        if (!spare || (spare->used && (!x->used || x->last_ns < spare->last_ns))) {
            spare = x;
        }
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    spare->len = p->len;
    memcpy(spare->prefix, want, 16);
    spare->first_ns = now;
    return spare;
}

static void ra_frame(struct ppc_port *pt, const struct ppc_record *r, const struct ppc_ra *ra, const uint8_t *mac,
                     uint32_t seq)
{
    uint64_t now = r->rel_ns;
    struct rtr *x = rtr_of(pt, r->src, mac, now);
    unsigned xi = (unsigned)(x - pt->routers);
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];
    int second = 0;
    unsigned i;
    unsigned k;

    ip6_text(x->ip, a, sizeof(a));
    x->raflags = ra->raflags;
    x->hop_limit = ra->hop_limit;
    x->lifetime_s = ra->lifetime_s;
    x->mtu = ra->mtu;
    x->prefixes_n = ra->prefixes_n;
    x->dns_n = ra->dns_n;
    memset(x->dns, 0, 16);
    if (ra->dns_n) {
        memcpy(x->dns, ra->dns[0], 16);
    }
    if (x->count < 0xffffffffu) {
        x->count++;
    }
    x->seq = seq;
    x->last_ns = now;
    if (ra->lifetime_s == 0) {
        x->rflags |= PPC_PR_ZERO;
        event(pt, PPC_PK_RA_ZERO, a, NULL, mac, NULL, 0, 0, now, seq, 0);
    }
    for (i = 0; i < PPC_PORT_ROUTERS; i++) {
        struct rtr *o = &pt->routers[i];

        if (!o->used || o == x || since(now, o->last_ns) > RA_FRESH_NS) {
            continue;
        }
        /* A second default router: this one appeared after one that is
         * still a default router. */
        if (!second && ra->lifetime_s && o->lifetime_s && o->first_ns < x->first_ns &&
            since(now, o->last_ns) <= (uint64_t)o->lifetime_s * NS_PER_S) {
            second = 1;
            ip6_text(o->ip, b, sizeof(b));
            event(pt, PPC_PK_RA_SECOND, a, b, mac, o->mac, 0, 0, now, seq, o->seq);
        }
        if ((o->raflags ^ ra->raflags) & (PPC_RA_M | PPC_RA_O)) {
            ra_conflict(pt, x, o, 1, now, seq);
        }
        if (o->mtu && ra->mtu && o->mtu != ra->mtu) {
            ra_conflict(pt, x, o, 3, now, seq);
        }
    }
    for (k = 0; k < ra->prefixes_n && k < PPC_RA_PREFIXES; k++) {
        const struct ppc_ra_prefix *p = &ra->prefix[k];
        struct pfx *f = pfx_of(pt, p, now);
        uint8_t others;

        f->pflags = p->pflags;
        f->valid_s = p->valid_s;
        f->preferred_s = p->preferred_s;
        memcpy(f->router, x->ip, 16);
        f->seq = seq;
        f->last_ns = now;
        if (p->valid_s) {
            f->live |= (uint8_t)(1u << xi);
            f->dead &= (uint8_t)~(1u << xi);
            others = f->dead;
        } else {
            f->dead |= (uint8_t)(1u << xi);
            f->live &= (uint8_t)~(1u << xi);
            others = f->live;
        }
        /* One router advertises the prefix, another withdraws it. */
        for (i = 0; i < PPC_PORT_ROUTERS; i++) {
            if ((others & (1u << i)) && i != xi && pt->routers[i].used) {
                ra_conflict(pt, x, &pt->routers[i], 2, now, seq);
            }
        }
    }
}

static struct claim *claim_of(struct ppc_port *pt, const uint8_t *ip, int make)
{
    uint32_t h = fnv(2166136261u, ip, 16);
    struct claim *spare = NULL;
    unsigned i;

    for (i = 0; i < PROBES; i++) {
        struct claim *c = &pt->addr6[(h + i) & (PPC_PORT_ADDR6 - 1u)];

        if (c->used && memcmp(c->ip, ip, 16) == 0) {
            return c;
        }
        if (!spare || (spare->used && (!c->used || c->last_ns < spare->last_ns))) {
            spare = c;
        }
    }
    if (!make) {
        return NULL;
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    memcpy(spare->ip, ip, 16);
    return spare;
}

/* An answer for ip was seen, or it was heard of: nothing waits for it. */
static void ns_answered(struct ppc_port *pt, const uint8_t *ip)
{
    unsigned i;

    for (i = 0; i < PPC_PORT_NS_WAITS; i++) {
        if (pt->nswaits[i].used && memcmp(pt->nswaits[i].ip, ip, 16) == 0) {
            pt->nswaits[i].used = 0;
        }
    }
}

/* This device asked who has ip. Only its own questions are waited for: the
 * answers to others are unicast and may never pass here. */
static void ns_asked(struct ppc_port *pt, const uint8_t *ip, uint64_t now, uint32_t seq)
{
    struct nswait *spare = &pt->nswaits[0];
    unsigned i;

    for (i = 0; i < PPC_PORT_NS_WAITS; i++) {
        struct nswait *w = &pt->nswaits[i];

        if (w->used && memcmp(w->ip, ip, 16) == 0) {
            if (since(now, w->last_ns) > PPC_PORT_NS_FORGET_NS) {
                break; /* another round */
            }
            w->last_ns = now;
            w->tries = (uint8_t)(w->tries < 255u ? w->tries + 1u : 255u);
            return;
        }
        if (spare->used && (!w->used || w->last_ns < spare->last_ns)) {
            spare = w;
        }
    }
    if (i < PPC_PORT_NS_WAITS) {
        spare = &pt->nswaits[i];
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    spare->tries = 1;
    memcpy(spare->ip, ip, 16);
    spare->seq = seq;
    spare->first_ns = spare->last_ns = now;
}

static void probed(struct ppc_port *pt, const uint8_t *ip, const uint8_t *mac, uint64_t now, uint32_t seq)
{
    struct probe6 *spare = &pt->probes6[0];
    unsigned i;

    for (i = 0; i < PPC_PORT_DAD_PROBES; i++) {
        struct probe6 *p = &pt->probes6[i];

        if (p->used && memcmp(p->ip, ip, 16) == 0 && memcmp(p->mac, mac, 6) == 0) {
            spare = p;
            break;
        }
        if (spare->used && (!p->used || p->ns < spare->ns)) {
            spare = p;
        }
    }
    spare->used = 1;
    memcpy(spare->ip, ip, 16);
    memcpy(spare->mac, mac, 6);
    spare->seq = seq;
    spare->ns = now;
}

/* A redirect (RFC 4861 4.5, 8.1): from a router's link-local address, about
 * a destination that is no group, to a link-local hop or the destination. */
static int redirect(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *p, uint32_t n, const uint8_t *mac,
                    uint32_t seq)
{
    const uint8_t *hop = p + 8;
    const uint8_t *dst = p + 24;
    char a[PPC_ADDR_TEXT];
    char b[PPC_ADDR_TEXT];

    if (n < 40u || p[1] != 0 || !ip6_linklocal(r->src) || !mac_ok(mac) || dst[0] == 0xff || ip6_unspec(dst) ||
        (!ip6_linklocal(hop) && memcmp(hop, dst, 16) != 0)) {
        return -1;
    }
    ip6_text(dst, a, sizeof(a));
    ip6_text(hop, b, sizeof(b));
    event(pt, PPC_PK_ND_REDIRECT, a, b, mac, NULL, 0, 0, r->rel_ns, seq, 0);
    return 0;
}

/* A link-layer option says ip is at mac. */
static void claim(struct ppc_port *pt, const uint8_t *ip, const uint8_t *mac, uint64_t now, uint32_t seq)
{
    struct claim *c;
    unsigned i;

    if (ip6_unspec(ip) || ip[0] == 0xff || !mac_ok(mac)) {
        return;
    }
    ns_answered(pt, ip);
    for (i = 0; i < PPC_PORT_DAD_PROBES; i++) {
        struct probe6 *p = &pt->probes6[i];

        /* Another device holds the address that was probed for: the probe
         * did what it is for (RFC 4862 5.4). */
        if (p->used && memcmp(p->ip, ip, 16) == 0 && memcmp(p->mac, mac, 6) != 0) {
            p->used = 0;
            if (since(now, p->ns) <= PPC_PORT_DAD_NS) {
                char a[PPC_ADDR_TEXT];

                ip6_text(ip, a, sizeof(a));
                event(pt, PPC_PK_ND_DEFENDED, a, NULL, mac, p->mac, 0, 0, now, seq, p->seq);
            }
        }
    }
    c = claim_of(pt, ip, 1);
    if (memcmp(c->mac, zero16, 6) != 0 && memcmp(c->mac, mac, 6) != 0 && c->fresh &&
        since(now, c->last_ns) <= PPC_PORT_DUP_NS) {
        char a[PPC_ADDR_TEXT];

        ip6_text(ip, a, sizeof(a));
        event(pt, PPC_PK_ND_DUPLICATE, a, NULL, mac, c->mac, 0, 0, now, seq, c->seq);
    }
    memcpy(c->mac, mac, 6);
    c->fresh = 1;
    c->seq = seq;
    c->last_ns = now;
}

/* The ICMPv6 message's end: the IPv6 payload length, else what was captured. */
static uint32_t ip6_end(const uint8_t *d, uint32_t n, uint32_t *l3)
{
    uint32_t off = ETH_HDR;
    uint16_t et = rd16(d + 12);
    int tags = 0;
    uint32_t end;

    while ((et == 0x8100 || et == 0x88a8 || et == 0x9100) && tags < VLAN_TAGS_MAX && n >= off + 4) {
        et = rd16(d + off + 2);
        off += 4;
        tags++;
    }
    *l3 = off;
    if (n < off + 40) {
        return n;
    }
    end = off + 40u + rd16(d + off + 4);
    return rd16(d + off + 4) == 0 || end > n ? n : end;
}

static void nd(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t pay,
               uint32_t seq)
{
    unsigned type = (r->a >> 8) & 0xffu;
    const uint8_t *mac = d + 6;
    uint64_t now = r->rel_ns;
    uint32_t l3;
    uint32_t end;
    int hop255;

    if (type < 133 || type > 137) {
        return;
    }
    end = ip6_end(d, n, &l3);
    if (pay >= end || l3 + 40 > n) {
        return;
    }
    /* RFC 4861: a hop limit of 255, else it came from off the link. */
    hop255 = d[l3 + 7] == 255;
    switch (type) {
    case 133:
        pt->st.rs++;
        if ((r->flags & PPC_F_OUT) && !pt->rs_wait) {
            pt->rs_wait = 1;
            pt->rs_seq = seq;
            pt->rs_ns = now;
        }
        return;
    case 137:
        if (!hop255 || redirect(pt, r, d + pay, end - pay, mac, seq) != 0) {
            pt->st.bad++;
        }
        return;
    case 134: {
        struct ppc_ra ra;

        pt->st.ra++;
        if (!hop255 || !ip6_linklocal(r->src) || !mac_ok(mac) || ppc_ra_parse(d + pay, end - pay, &ra) != 0) {
            pt->st.bad++;
            return;
        }
        pt->rs_wait = 0;
        ra_frame(pt, r, &ra, mac, seq);
        return;
    }
    default: {
        struct ppc_nsna x;

        if (type == 135) {
            pt->st.ns++;
        } else {
            pt->st.na++;
        }
        if (!hop255 || ppc_nsna_parse(d + pay, end - pay, &x) != 0) {
            pt->st.bad++;
            return;
        }
        if (type == 135 && ip6_unspec(r->src)) {
            /* Duplicate address detection: someone wants x.target. */
            struct claim *c = claim_of(pt, x.target, 0);

            pt->st.dad++;
            if (c && c->fresh && memcmp(c->mac, mac, 6) != 0 && memcmp(c->mac, zero16, 6) != 0 &&
                since(now, c->last_ns) <= PPC_PORT_DUP_NS) {
                char a[PPC_ADDR_TEXT];

                ip6_text(x.target, a, sizeof(a));
                event(pt, PPC_PK_ND_DAD, a, NULL, c->mac, mac, 0, 0, now, seq, c->seq);
            }
            if (mac_ok(mac) && !ip6_unspec(x.target) && x.target[0] != 0xff) {
                probed(pt, x.target, mac, now, seq);
            }
            return;
        }
        if (type == 136) {
            ns_answered(pt, x.target); /* with or without its MAC */
        } else if ((r->flags & PPC_F_OUT) && !ip6_unspec(x.target) && x.target[0] != 0xff) {
            ns_asked(pt, x.target, now, seq);
        }
        if (x.has_ll) {
            claim(pt, type == 135 ? r->src : x.target, x.ll, now, seq);
        }
        return;
    }
    }
}

/* ---- DHCPv6 ------------------------------------------------------------------------------ */

static struct d6tx *d6tx_of(struct ppc_port *pt, const struct ppc_dhcp6 *m)
{
    uint8_t x[4] = { (uint8_t)(m->xid >> 24), (uint8_t)(m->xid >> 16), (uint8_t)(m->xid >> 8), (uint8_t)m->xid };
    unsigned keep = m->client_len < PPC_DUID_MAX ? m->client_len : PPC_DUID_MAX;
    uint32_t h = fnv(fnv(2166136261u, x, 4), m->client, keep);
    struct d6tx *spare = NULL;
    unsigned i;

    for (i = 0; i < PROBES; i++) {
        struct d6tx *t = &pt->d6tx[(h + i) & (PPC_PORT_D6TX - 1u)];

        if (t->used && t->xid == m->xid && ppc_duid_same(t->client, t->client_len, m->client, m->client_len)) {
            return t;
        }
        if (!spare || (spare->used && (!t->used || t->last_ns < spare->last_ns))) {
            spare = t;
        }
    }
    if (spare->used) {
        pt->st.replaced++;
    }
    memset(spare, 0, sizeof(*spare));
    spare->used = 1;
    spare->xid = m->xid;
    spare->client_len = m->client_len;
    memcpy(spare->client, m->client, keep);
    pt->st.d6_tx++;
    return spare;
}

static struct d6srv *d6srv_of(struct ppc_port *pt, const struct ppc_record *r, const struct ppc_dhcp6 *m,
                              const uint8_t *mac, uint32_t seq)
{
    struct d6srv *s = NULL;
    struct d6srv *first = NULL;
    unsigned i;

    for (i = 0; i < PPC_PORT_D6SRV; i++) {
        struct d6srv *x = &pt->d6srv[i];

        if (x->used && ppc_duid_same(x->duid, x->duid_len, m->server, m->server_len)) {
            return x;
        }
        if (x->used && (!first || x->first_ns < first->first_ns)) {
            first = x;
        }
        if (!x->used && !s) {
            s = x;
        }
    }
    if (first) {
        /* Another server answers here: two may be meant, or one is not. */
        char a[PPC_ADDR_TEXT];
        char b[PPC_ADDR_TEXT];

        ip6_text(r->src, a, sizeof(a));
        ip6_text(first->ip, b, sizeof(b));
        event(pt, PPC_PK_D6_SERVERS, a, b, mac, first->mac, 0, 0, r->rel_ns, seq, first->seq);
    }
    if (!s) {
        return NULL; /* four places taken: the event says it, the table keeps the first four */
    }
    s->used = 1;
    s->duid_len = m->server_len;
    memcpy(s->duid, m->server, m->server_len < PPC_DUID_MAX ? m->server_len : PPC_DUID_MAX);
    s->first_ns = r->rel_ns;
    return s;
}

static void dhcp6(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t pay,
                  uint32_t seq)
{
    struct ppc_dhcp6 m;
    const uint8_t *mac = d + 6;
    uint64_t now = r->rel_ns;
    uint32_t end = n;
    int server_msg;

    pt->st.d6_msgs++;
    /* The UDP length bounds the message. */
    if (pay >= 8 && pay <= n) {
        uint32_t ulen = rd16(d + pay - 4);

        if (ulen >= 8 && pay - 8u + ulen <= n) {
            end = pay - 8u + ulen;
        }
    }
    if (pay > end || ppc_dhcp6_parse(d + pay, end - pay, &m) != 0) {
        pt->st.bad++;
        return;
    }
    server_msg = m.msg == PPC_D6_ADVERTISE || m.msg == PPC_D6_REPLY || m.msg == PPC_D6_RECONFIGURE ||
                 (m.msg == PPC_D6_RELAY_REPL && m.relayed);
    if (server_msg && m.server_len) {
        struct d6srv *s = d6srv_of(pt, r, &m, mac, seq);

        if (s) {
            memcpy(s->ip, r->src, 16);
            memcpy(s->mac, mac, 6);
            s->seq = seq;
            if (m.msg == PPC_D6_ADVERTISE) {
                s->advertises++;
            } else if (m.msg == PPC_D6_REPLY) {
                s->replies++;
            }
            if (m.dns_n && !s->has_dns) {
                s->has_dns = 1;
                memcpy(s->dns, m.dns[0], 16);
            }
        }
    }
    if (m.relayed || !m.client_len) {
        return; /* a relay's message has no transaction id of its own */
    }
    {
        struct d6tx *t = d6tx_of(pt, &m);

        t->last_ns = now;
        if (m.msg == PPC_D6_REPLY && !t->complete) {
            t->complete = 1;
            pt->st.d6_complete++;
        }
    }
}

/* ---- the frame --------------------------------------------------------------------------- */

void ppc_port_frame(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t pay_off,
                    uint32_t seq)
{
    if (!pt || !r || !d || n < ETH_HDR || (r->flags & PPC_F_AIR)) {
        return;
    }
    vlan_frame(pt, r, d, n, seq);
    if (r->info == PPC_INFO_L2CTL) {
        control(pt, r, d, n, seq);
        return;
    }
    open_port(pt, r, d, seq);
    if (r->l3 != PPC_L3_IPV6 || (r->flags & (PPC_F_MALFORMED | PPC_F_NONFIRST)) || pay_off > n) {
        return;
    }
    if (r->info == PPC_INFO_ICMP6 && r->l4 == 58) {
        nd(pt, r, d, n, pay_off, seq);
    } else if (r->info == PPC_INFO_DHCP6 && r->l4 == 17) {
        dhcp6(pt, r, d, n, pay_off, seq);
    }
}

void ppc_port_blind(struct ppc_port *pt)
{
    unsigned i;

    if (!pt) {
        return;
    }
    pt->st.blinded++;
    /* A neighbour's frames may pass unseen: its silence proves nothing
     * until it is heard again. A claim's next change of MAC may be a
     * hand-over that passed unseen. */
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        if (pt->nbrs[i].used) {
            pt->nbrs[i].unjudged = 1;
        }
    }
    for (i = 0; i < PPC_PORT_ADDR6; i++) {
        pt->addr6[i].fresh = 0;
    }
    /* an answer may have passed unseen */
    memset(pt->nswaits, 0, sizeof(pt->nswaits));
    memset(pt->probes6, 0, sizeof(pt->probes6));
    pt->rs_wait = pt->rs_wait == 1 ? 0 : pt->rs_wait;
    pt->x.asked = 0;
}

void ppc_port_tick(struct ppc_port *pt, uint64_t now_ns)
{
    int changed = 0;
    unsigned i;

    if (!pt) {
        return;
    }
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        struct nbr *e = &pt->nbrs[i];

        if (!e->used || nbr_gone(e) || e->unjudged ||
            since(now_ns, e->last_ns) <= (uint64_t)nbr_ttl(e) * NS_PER_S + PPC_PORT_TTL_GRACE_NS) {
            continue;
        }
        e->nflags |= PPC_PN_EXPIRED;
        changed = 1;
        if (!e->left) {
            e->left = 1;
            event(pt, PPC_PK_NBR_LEFT, nbr_port(e), NULL, e->mac, NULL, 0, 0, now_ns, e->seq, 0);
        }
    }
    if (changed) {
        id_refresh(pt);
    }
    for (i = 0; i < PPC_PORT_NS_WAITS; i++) {
        struct nswait *w = &pt->nswaits[i];
        char a[PPC_ADDR_TEXT];
        unsigned k;
        unsigned router = 0;

        if (!w->used) {
            continue;
        }
        if (!w->judged && ((w->tries >= PPC_PORT_NS_TRIES && since(now_ns, w->last_ns) >= PPC_PORT_NS_WAIT_NS) ||
                           (w->tries >= PPC_PORT_NS_TRIES && since(now_ns, w->first_ns) >= PPC_PORT_NS_ASK_NS))) {
            w->judged = 1;
            for (k = 0; k < PPC_PORT_ROUTERS; k++) {
                router |= pt->routers[k].used && memcmp(pt->routers[k].ip, w->ip, 16) == 0;
            }
            ip6_text(w->ip, a, sizeof(a));
            event(pt, PPC_PK_ND_NO_REPLY, a, NULL, NULL, NULL, router, 0, now_ns, w->seq, 0);
        }
        if (since(now_ns, w->last_ns) > PPC_PORT_NS_FORGET_NS) {
            w->used = 0;
        }
    }
    if (pt->rs_wait == 1 && since(now_ns, pt->rs_ns) >= PPC_PORT_RS_WAIT_NS) {
        pt->rs_wait = 2; /* said once, until a router is heard */
        event(pt, PPC_PK_RS_NO_RA, NULL, NULL, NULL, NULL, 0, 0, now_ns, pt->rs_seq, 0);
    }
}

/* ---- reading it -------------------------------------------------------------------------- */

void ppc_port_totals(const struct ppc_port *pt, struct ppc_port_totals *t)
{
    unsigned i;

    memset(t, 0, sizeof(*t));
    if (!pt) {
        return;
    }
    *t = pt->st;
    t->nbrs = t->bridges = t->vlans = t->routers = t->prefixes = t->d6_servers = 0;
    t->events_warn = t->events_note = 0;
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        t->nbrs += pt->nbrs[i].used;
    }
    for (i = 0; i < PPC_PORT_BRIDGES; i++) {
        t->bridges += pt->bridges[i].used;
    }
    for (i = 0; i < PPC_PORT_VLANS; i++) {
        t->vlans += pt->vlans[i].used;
    }
    for (i = 0; i < PPC_PORT_ROUTERS; i++) {
        t->routers += pt->routers[i].used;
    }
    for (i = 0; i < PPC_PORT_PREFIXES; i++) {
        t->prefixes += pt->prefixes[i].used;
    }
    for (i = 0; i < PPC_PORT_D6SRV; i++) {
        t->d6_servers += pt->d6srv[i].used;
    }
    for (i = 0; i < PPC_PORT_EVENTS; i++) {
        if (pt->events[i].used) {
            if (pt->events[i].sev == PPC_NS_WARN) {
                t->events_warn++;
            } else {
                t->events_note++;
            }
        }
    }
}

uint32_t ppc_port_identity(const struct ppc_port *pt, struct ppc_evt_port_id *id)
{
    if (!pt) {
        memset(id, 0, sizeof(*id));
        return 0;
    }
    memcpy(id, &pt->id, sizeof(*id));
    return pt->id_gen;
}

/* The i-th of a table's used places in an order: a small insertion sort,
 * made afresh for each row asked for (the tables hold at most 24). */
typedef int (*used_fn)(const struct ppc_port *pt, unsigned i);
typedef int (*before_fn)(const struct ppc_port *pt, unsigned a, unsigned b);

static int nth(const struct ppc_port *pt, unsigned size, used_fn used, before_fn before, uint32_t want)
{
    unsigned idx[PPC_PORT_EVENTS];
    unsigned k = 0;
    unsigned i;

    for (i = 0; i < size && i < PPC_PORT_EVENTS; i++) {
        unsigned j;

        if (!used(pt, i)) {
            continue;
        }
        j = k++;
        while (j > 0 && before(pt, i, idx[j - 1])) {
            idx[j] = idx[j - 1];
            j--;
        }
        idx[j] = i;
    }
    return want < k ? (int)idx[want] : -1;
}

static int nbr_used(const struct ppc_port *pt, unsigned i)
{
    return pt->nbrs[i].used;
}

static int nbr_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    int p = primary_of(pt);

    if ((int)a == p || (int)b == p) {
        return (int)a == p;
    }
    if (pt->nbrs[a].last_ns != pt->nbrs[b].last_ns) {
        return pt->nbrs[a].last_ns > pt->nbrs[b].last_ns;
    }
    return a < b;
}

int ppc_port_nbr(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_nbr *out)
{
    const struct nbr *e;
    const uint8_t *ma;
    uint8_t af;
    int at;
    unsigned k;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_NBRS, nbr_used, nbr_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    e = &pt->nbrs[at];
    out->proto = e->proto;
    out->nflags = (uint8_t)(e->nflags | (at == primary_of(pt) ? PPC_PN_PRIMARY : 0u));
    mac_text(e->mac, out->mac, sizeof(out->mac));
    out->seq = e->seq;
    out->count = e->count;
    out->first_us = e->first_ns / 1000u;
    out->last_us = e->last_ns / 1000u;
    out->ttl_s = nbr_ttl(e);
    tcopy(out->chassis, sizeof(out->chassis), nbr_chassis(e));
    tcopy(out->port, sizeof(out->port), nbr_port(e));
    tcopy(out->name, sizeof(out->name), nbr_name(e));
    out->caps = nbr_caps(e);
    out->pvid = nbr_vlan(e);
    out->voice_vlan = nbr_voice(e);
    af = nbr_mgmt(e, &ma);
    if (af_len(af)) {
        ppc_format_addr(out->mgmt, sizeof(out->mgmt), ma, af_len(af));
    }
    if (e->proto == PPC_L2C_LLDP) {
        const struct ppc_lldp *l = &e->u.l;

        out->chassis_sub = l->chassis_sub;
        out->port_sub = l->port_sub;
        tcopy(out->port_desc, sizeof(out->port_desc), l->port_desc);
        tcopy(out->sys_desc, sizeof(out->sys_desc), l->sys_desc);
        out->caps_on = l->caps_on;
        if (out->voice_vlan) {
            out->voice_prio = l->voice_prio;
            out->voice_dscp = l->voice_dscp;
        }
        out->vlans_n = l->vlans_n > PPC_L2C_VLANS ? PPC_L2C_VLANS : l->vlans_n;
        for (k = 0; k < out->vlans_n; k++) {
            out->vlan_id[k] = l->vlan_id[k];
            tcopy(out->vlan_name[k], sizeof(out->vlan_name[k]), l->vlan_name[k]);
        }
        out->poe = l->poe;
        out->poe_class = l->poe_class;
        out->poe_req_dw = l->poe_req_dw;
        out->poe_alloc_dw = l->poe_alloc_dw;
        out->mau_type = l->mau_type;
        out->macphy = l->macphy;
        out->max_frame = l->max_frame;
        out->med_class = l->med_class;
    } else {
        const struct ppc_cdp *c = &e->u.c;

        tcopy(out->platform, sizeof(out->platform), c->platform);
        tcopy(out->vtp, sizeof(out->vtp), c->vtp_domain);
        out->caps_on = c->caps;
        out->poe = c->poe;
        out->poe_alloc_dw = c->poe_alloc_dw;
        out->duplex = c->duplex;
    }
    return 0;
}

static int brg_used(const struct ppc_port *pt, unsigned i)
{
    return pt->bridges[i].used;
}

static int brg_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    if (pt->bridges[a].first_ns != pt->bridges[b].first_ns) {
        return pt->bridges[a].first_ns < pt->bridges[b].first_ns;
    }
    return a < b;
}

/* 1/256 s as milliseconds, held to 16 bits. */
static uint16_t stp_ms(uint16_t t)
{
    uint32_t ms = (uint32_t)t * 1000u / 256u;

    return (uint16_t)(ms > 0xffffu ? 0xffffu : ms);
}

int ppc_port_stp(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_stp *out)
{
    const struct brg *b;
    int at;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_BRIDGES, brg_used, brg_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    b = &pt->bridges[at];
    bridge_text(b->bridge, out->bridge);
    bridge_text(b->root, out->root);
    mac_text(b->mac, out->mac, sizeof(out->mac));
    out->root_cost = b->root_cost;
    out->port_id = b->port_id;
    out->version = b->version;
    out->bflags = b->bflags;
    out->pvst = b->pvst;
    out->pvst_vlan = b->pvst_vlan;
    out->hello_ms = stp_ms(b->hello);
    out->max_age_ms = stp_ms(b->max_age);
    out->fwd_delay_ms = stp_ms(b->fwd_delay);
    out->count = b->count;
    out->tc = b->tc;
    out->seq = b->seq;
    out->first_us = b->first_ns / 1000u;
    out->last_us = b->last_ns / 1000u;
    tcopy(out->mst_name, sizeof(out->mst_name), b->mst_name);
    out->mst_rev = b->mst_rev;
    return 0;
}

int ppc_port_dot1x(const struct ppc_port *pt, struct ppc_evt_port_dot1x *out)
{
    const struct dot1x *x;
    const struct auth *last = NULL;
    unsigned i;

    memset(out, 0, sizeof(*out));
    if (!pt || !pt->x.frames) {
        return -1;
    }
    x = &pt->x;
    out->frames = x->frames;
    out->starts = x->starts;
    out->logoffs = x->logoffs;
    out->keys = x->keys;
    out->requests = x->requests;
    out->id_requests = x->id_requests;
    out->responses = x->responses;
    out->successes = x->successes;
    out->failures = x->failures;
    out->own = x->own;
    out->methods_n = x->methods_n;
    memcpy(out->method, x->method, sizeof(out->method));
    for (i = 0; i < PORT_AUTHS; i++) {
        if (pt->auths[i].used && (!last || pt->auths[i].last_ns > last->last_ns)) {
            last = &pt->auths[i];
        }
    }
    if (last) {
        mac_text(last->mac, out->auth_mac, sizeof(out->auth_mac));
    }
    out->seq = x->seq;
    out->first_us = x->first_ns / 1000u;
    out->last_us = x->last_ns / 1000u;
    return 0;
}

static int vlan_used(const struct ppc_port *pt, unsigned i)
{
    return pt->vlans[i].used;
}

static int vlan_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    return pt->vlans[a].vid < pt->vlans[b].vid;
}

int ppc_port_vlan(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_vlan *out)
{
    const struct vlan *v;
    int at;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_VLANS, vlan_used, vlan_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    v = &pt->vlans[at];
    out->vid = v->vid;
    out->prios = v->prios;
    out->advertised = v->advertised;
    out->frames = v->frames;
    out->seq = v->seq;
    out->last_us = v->last_ns / 1000u;
    return 0;
}

static int rtr_used(const struct ppc_port *pt, unsigned i)
{
    return pt->routers[i].used;
}

static int rtr_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    if (pt->routers[a].first_ns != pt->routers[b].first_ns) {
        return pt->routers[a].first_ns < pt->routers[b].first_ns;
    }
    return a < b;
}

int ppc_port_rtr(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_rtr *out)
{
    const struct rtr *x;
    int at;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_ROUTERS, rtr_used, rtr_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    x = &pt->routers[at];
    ip6_text(x->ip, out->ip, sizeof(out->ip));
    mac_text(x->mac, out->mac, sizeof(out->mac));
    out->raflags = x->raflags;
    out->rflags = x->rflags;
    out->hop_limit = x->hop_limit;
    out->lifetime_s = x->lifetime_s;
    out->mtu = x->mtu;
    out->prefixes_n = x->prefixes_n;
    out->dns_n = x->dns_n;
    if (x->dns_n) {
        ip6_text(x->dns, out->dns, sizeof(out->dns));
    }
    out->count = x->count;
    out->seq = x->seq;
    out->first_us = x->first_ns / 1000u;
    out->last_us = x->last_ns / 1000u;
    return 0;
}

static int pfx_used(const struct ppc_port *pt, unsigned i)
{
    return pt->prefixes[i].used;
}

static int pfx_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    if (pt->prefixes[a].first_ns != pt->prefixes[b].first_ns) {
        return pt->prefixes[a].first_ns < pt->prefixes[b].first_ns;
    }
    return a < b;
}

int ppc_port_pfx(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_pfx *out)
{
    const struct pfx *f;
    int at;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_PREFIXES, pfx_used, pfx_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    f = &pt->prefixes[at];
    ip6_text(f->prefix, out->prefix, sizeof(out->prefix));
    out->len = f->len;
    out->pflags = f->pflags;
    out->valid_s = f->valid_s;
    out->preferred_s = f->preferred_s;
    ip6_text(f->router, out->router, sizeof(out->router));
    out->routers = (uint8_t)bits8((unsigned)(f->live | f->dead));
    out->seq = f->seq;
    out->last_us = f->last_ns / 1000u;
    return 0;
}

static int d6_used(const struct ppc_port *pt, unsigned i)
{
    return pt->d6srv[i].used;
}

static int d6_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    if (pt->d6srv[a].first_ns != pt->d6srv[b].first_ns) {
        return pt->d6srv[a].first_ns < pt->d6srv[b].first_ns;
    }
    return a < b;
}

int ppc_port_d6(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_d6 *out)
{
    const struct d6srv *s;
    int at;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_D6SRV, d6_used, d6_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    s = &pt->d6srv[at];
    /* The DUID's type and length, never its bytes (amendment 7, rule 44). */
    out->duid_type = s->duid_len >= 2 ? rd16(s->duid) : 0;
    out->duid_len = s->duid_len;
    ip6_text(s->ip, out->ip, sizeof(out->ip));
    mac_text(s->mac, out->mac, sizeof(out->mac));
    out->advertises = s->advertises;
    out->replies = s->replies;
    if (s->has_dns) {
        ip6_text(s->dns, out->dns, sizeof(out->dns));
    }
    out->seq = s->seq;
    out->first_us = s->first_ns / 1000u;
    return 0;
}

static int evt_used(const struct ppc_port *pt, unsigned i)
{
    return pt->events[i].used;
}

static int evt_before(const struct ppc_port *pt, unsigned a, unsigned b)
{
    const struct pevt *x = &pt->events[a];
    const struct pevt *y = &pt->events[b];

    if (x->sev != y->sev) {
        return x->sev > y->sev;
    }
    if (x->last_ns != y->last_ns) {
        return x->last_ns > y->last_ns;
    }
    return a < b;
}

int ppc_port_event(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_event *out)
{
    const struct pevt *e;
    int at;

    memset(out, 0, sizeof(*out));
    at = pt ? nth(pt, PPC_PORT_EVENTS, evt_used, evt_before, i) : -1;
    if (at < 0) {
        return -1;
    }
    e = &pt->events[at];
    out->kind = e->kind;
    out->sev = e->sev;
    out->count = e->count;
    out->seq = e->seq;
    out->seq2 = e->seq2;
    out->first_us = e->first_ns / 1000u;
    out->last_us = e->last_ns / 1000u;
    tcopy(out->a, sizeof(out->a), e->a);
    tcopy(out->b, sizeof(out->b), e->b);
    mac_text(e->mac, out->mac, sizeof(out->mac));
    mac_text(e->mac2, out->mac2, sizeof(out->mac2));
    out->v1 = e->v1;
    out->v2 = e->v2;
    return 0;
}

/* Whether the neighbours heard from this MAC (as text) may be named under
 * HEADERS: at least one, and every one advertises an infrastructure
 * capability. A neighbour no longer in the table is not named. */
static int mac_named(const struct ppc_port *pt, const char *mac)
{
    char t[PPC_MAC_TEXT];
    unsigned i;
    int seen = 0;

    if (!pt || !mac || !mac[0]) {
        return 0;
    }
    for (i = 0; i < PPC_PORT_NBRS; i++) {
        const struct nbr *n = &pt->nbrs[i];

        if (!n->used) {
            continue;
        }
        mac_text(n->mac, t, sizeof(t));
        if (strcmp(t, mac) != 0) {
            continue;
        }
        if (!(nbr_caps(n) & PPC_CAP_INFRA)) {
            return 0;
        }
        seen = 1;
    }
    return seen;
}

unsigned ppc_port_event_names(const struct ppc_port *pt, int full, const struct ppc_evt_port_event *e,
                              const char **a, const char **b)
{
    int named_a;
    int named_b;
    unsigned n = 0;

    *a = e->a;
    *b = e->b;
    if (full) {
        return 0;
    }
    switch (e->kind) {
    case PPC_PK_NBR_CHANGED:
    case PPC_PK_NBR_LEFT:
        named_a = named_b = mac_named(pt, e->mac);
        break;
    case PPC_PK_NBR_MANY:
    case PPC_PK_VLAN_MISMATCH:
        named_a = mac_named(pt, e->mac);
        named_b = mac_named(pt, e->mac2);
        break;
    default:
        return 0;
    }
    if (!named_a && e->a[0]) {
        *a = "withheld";
        n++;
    }
    if (!named_b && e->b[0]) {
        *b = "withheld";
        n++;
    }
    return n;
}
