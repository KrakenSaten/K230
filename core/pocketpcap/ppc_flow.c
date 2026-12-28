/*
 * pocketpcap FLOW. See ppc_flow.h and docs/apps/packetshark/FLOW.md §1-§2.
 *
 * Shape: every table is a fixed array inside struct ppc_flow, made by one
 * calloc in ppc_flow_new() and never grown.
 *   flows     PPC_FLOW_MAX entries, open addressing: a key's hash and the
 *             PPC_FLOW_PROBE places after it. The key is the IP version, the
 *             IP protocol and the two ends (address, then port), the lower
 *             end first, so both directions of a conversation meet in one
 *             entry. Which end began it ("a") is kept beside the key.
 *   talkers   PPC_FLOW_HOSTS entries by address, probed the same way. A flow
 *             keeps the places of its two ends' entries and checks them
 *             before use, so a frame costs one flow probe and no talker
 *             probe while neither end has been let go.
 *   names     PPC_FLOW_NAMES DNS bindings by address, probed the same way.
 *   services  one entry per enum ppc_flow_service.
 *   series    PPC_FLOW_TRACKED rings of PPC_FLOW_SERIES_N seconds, each way.
 *
 * Who began a flow (a):
 *   - a TCP SYN without ACK: its sender, SEEN (PPC_FF_INIT_SEEN, reason 1);
 *   - otherwise INFERRED: the first packet's sender (reason 2), unless the
 *     ports say the sender is the server (reason 3, a the receiver): only
 *     the sender's port is a well-known one (below 1024, or one
 *     ppc_flow_service_of() names), or neither or both are and only the
 *     receiver's is ephemeral (49152 and up). A flow to a broadcast or
 *     multicast address is begun by its sender: a group never sends.
 *   A TCP flow first seen without its SYN is PPC_FF_MIDSTREAM.
 *
 * Ends: TCP FIN both ways (CLOSED) or a RST (RESET) are SEEN; a flow silent
 * PPC_FLOW_IDLE_S at a tick has ended, INFERRED. An idle-ended flow that
 * speaks again is going again (not ended). A SYN without ACK on an ended TCP
 * flow is a new connection on the same ports: the entry starts over as a new
 * flow with a new id (the old one is let go, not counted as replaced).
 *
 * Room: a new flow whose probe window is full lets one go, counted as
 * `replaced`: never a tracked flow while another is in the window, an
 * ended flow before a live one, then the one silent longest. Talkers: the
 * one silent longest (`hosts_replaced`). Names: the oldest binding.
 *
 * Per second (ppc_flow_tick): one pass over the flows makes each one's last
 * second its rate (bytes since the previous tick), its peak and its active
 * seconds, moves its 10-second window, ends idle flows and keeps the
 * PPC_FLOW_TRACKED flows with the most bytes over that window in a heap of
 * that size; then the tracked set is changed (a flow that leaves it loses
 * its series, one that joins starts an empty one) and each tracked flow's
 * last second is put in its series. The seconds are the ticks: the helper
 * calls once a second.
 *
 * Lists (ppc_flow_list, ppc_flow_talkers): one pass over the table, each
 * match pushed into a bounded heap of the best K, whose root is the worst
 * kept; then the heap is sorted in place. O(N log K + K log K) for N table
 * entries, no allocation: the heap is K 16-bit places on the stack (at
 * most PPC_FLOW_MAX, 8 KiB). A first page (ending within LIST_FRONT rows)
 * takes K = offset + max in that one pass; a deeper one counts the matches
 * first (one more pass) and selects from the nearer end, the back half in
 * the reverse order, so K is at most half the matches plus a page and the
 * last page costs what the first does. Ties go to the lower id.
 *
 * A recording's minute (ppc_flow_minute) is what each flow's counts have
 * grown by since the last call: a flow keeps where they stood (snap). One
 * let go meanwhile is weighed as it goes into the PPC_RJ_FLOWS kept of
 * those (gone), so the busiest are the busiest of all. The flows with a
 * packet in a period (ppc_flow_period) are counted as their first packet in
 * it comes, by a number each flow carries.
 *
 * The totals' flows, tcp, udp, icmp, other, own, others, group, bytes,
 * packets, fragments, non_ip, replaced and blinded count since START;
 * active and ended are the table's flows now (active + ended = entries in
 * use); hosts, names and services what the tables hold now.
 *
 * No text but DNS names (printable ASCII, lowercased, cut to
 * PPC_FLOW_NAME) and the rows' addresses, made when a row is asked for. No
 * clock: time is the records' rel_ns.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_flow.h"

#include "ppc_format.h"
#include "ppc_signals.h"
#include "ppc_sni.h"

#include <stdlib.h>
#include <string.h>

#define NS_PER_S 1000000000ull
#define WIN_S 10u                /* the seconds the tracked set is chosen over */
#define EPHEMERAL_MIN 49152u     /* IANA's dynamic ports */
#define DNS_QUESTIONS_MAX 8u
#define DNS_ANSWERS_MAX 64u
#define DNS_LABELS_MAX 128u
#define NO_SLOT 0xffffffffu

static const uint8_t zero16[16];

_Static_assert((PPC_FLOW_MAX & (PPC_FLOW_MAX - 1u)) == 0 && (PPC_FLOW_HOSTS & (PPC_FLOW_HOSTS - 1u)) == 0 &&
                   (PPC_FLOW_NAMES & (PPC_FLOW_NAMES - 1u)) == 0,
               "hashed tables are powers of two");
_Static_assert(PPC_FLOW_MAX <= 65535u && PPC_FLOW_HOSTS <= 65535u, "a table's places fit 16 bits");
_Static_assert(PPC_FLOW_SERIES_N <= 255u && PPC_FLOW_TRACKED <= 255u, "a series' count fits 8 bits");
_Static_assert(PPC_FLOW_PROBE <= PPC_FLOW_NAMES && PPC_FLOW_PROBE <= PPC_FLOW_HOSTS, "a probe stays in its table");

/* ---- the tables -------------------------------------------------------------------------- */

/* The first 64 bytes are what a probe and a list's filter read, the next
 * what a frame counts and a list orders by. */
struct flow {
    uint8_t used;
    uint8_t v6;
    uint8_t l4;
    uint8_t a_hi;         /* a, the end that began it, is the key's higher end */
    uint16_t flags;       /* PPC_FF_* (NAMED is decided when a row is made) */
    uint8_t track;        /* its series' place + 1, 0 none */
    uint8_t service;      /* enum ppc_flow_service */
    uint16_t plo;
    uint16_t phi;
    uint32_t id;
    uint64_t last_ns;
    uint8_t lo[16];       /* the key: the lower end (address, then port); IPv4 in the first 4 bytes */
    uint8_t hi[16];
    uint8_t tcp;          /* enum ppc_flow_tcp */
    uint8_t init_reason;
    uint8_t fin;          /* bit 0: a sent a FIN, bit 1: b did */
    uint8_t idle_end;     /* ENDED by silence (INFERRED): a packet makes it go again */
    uint16_t tal[2];      /* the talkers' places of a and b, checked before use */
    /* counted per frame, ordered by */
    uint64_t bytes[2];    /* 0: a to b, 1: b to a */
    uint64_t first_ns;
    uint32_t pkts[2];
    uint32_t cur_tick;    /* the tick cur[] belongs to */
    uint32_t cur[2];      /* bytes since the last tick, each way */
    uint32_t rate_bps;
    uint64_t win_sum;
    uint32_t last_seq;
    uint32_t retrans;
    uint32_t resets;
    /* the rest */
    uint32_t first_seq;
    uint32_t syn_seq;
    uint32_t synack_seq;
    uint32_t end_seq;
    uint32_t handshake_us;
    uint32_t peak_bps;
    uint32_t active_s;
    uint64_t syn_ns;
    uint32_t win[WIN_S];  /* bytes of each of the last WIN_S seconds */
    uint32_t period;      /* the period its last packet was counted in (ppc_flow_period) */
    uint32_t snap_pkts;   /* the counts at the last ppc_flow_minute(), both ways together */
    uint64_t snap[2];     /* ... and the bytes each way */
};

struct talker {
    uint8_t ip[16];
    uint8_t used;
    uint8_t v6;
    uint8_t tflags;       /* PPC_FTK_OWN, PPC_FTK_GROUP (NAMED is decided when a row is made) */
    uint8_t peers;        /* distinct peers, counted to 255 */
    uint32_t pkts_out;
    uint32_t pkts_in;
    uint32_t flows;
    uint32_t rate_bps;
    uint32_t cur_tick;
    uint32_t cur;         /* bytes in and out since the last tick */
    uint64_t bytes_out;
    uint64_t bytes_in;
    uint64_t first_ns;
    uint64_t last_ns;
    uint8_t peer_bits[32]; /* the peers' addresses hashed to 256 bits: a peer counts once */
};

struct name {
    uint8_t ip[16];
    uint8_t used;
    uint8_t v6;
    uint32_t seq;         /* the DNS answer's packet */
    char text[PPC_FLOW_NAME];
};

/* The server name a flow's client asked for (amendment 16), found by the
 * flow's id. All of it apart, made only when it was chosen. */
struct asked {
    uint32_t id;          /* 0 none */
    uint32_t seq;         /* the packet that ended the name */
    char text[PPC_SNI_NAME];
};
struct server_names {
    struct ppc_sni sni;
    struct asked asked[PPC_FLOW_ASKED];
};
_Static_assert((PPC_FLOW_ASKED & (PPC_FLOW_ASKED - 1u)) == 0, "a power of two");

struct svc {
    uint64_t bytes;
    uint64_t packets;
    uint32_t flows;
};

struct series {
    uint8_t used;
    uint8_t n;            /* seconds held, at most PPC_FLOW_SERIES_N */
    uint8_t head;         /* where the next second goes */
    uint16_t slot;        /* the flow's place */
    uint32_t bytes[2][PPC_FLOW_SERIES_N];
};

struct ppc_flow {
    struct flow flows[PPC_FLOW_MAX];
    struct talker talkers[PPC_FLOW_HOSTS];
    struct name names[PPC_FLOW_NAMES];
    struct svc svcs[PPC_SVC_COUNT];
    struct series series[PPC_FLOW_TRACKED];
    struct ppc_flow_totals st; /* the running counts; what the tables hold now is below */
    uint32_t next_id;
    uint32_t tick;        /* 1 + ticks so far: a flow's cur[] counts while its cur_tick is this */
    uint32_t live;        /* flows in the table */
    uint32_t ended_now;   /* of them, ended */
    uint32_t hosts_now;
    uint32_t names_now;
    uint64_t cur_bytes;   /* since the last tick */
    uint64_t cur_pkts;
    uint32_t period;      /* this period's number, and the flows with a packet in it */
    uint32_t period_flows;
    struct ppc_rj_flow gone[PPC_RJ_FLOWS]; /* the busiest of the flows let go since the last ppc_flow_minute() */
    uint32_t ngone;
    uint32_t gone_active; /* how many let go had a packet since then */
    uint8_t self[6];
    uint8_t have_self;
    struct server_names *sn; /* NULL: not chosen */
};

/* ---- small helpers ----------------------------------------------------------------------- */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

/* A hash over n bytes (a multiple of 4) a word at a time: the per-frame
 * key is 12 or 36 bytes, so a byte-wise hash's chain of multiplies would
 * be most of a frame's cost. */
static uint32_t hash_words(uint32_t h, const uint8_t *p, unsigned n)
{
    unsigned i;

    for (i = 0; i + 4u <= n; i += 4u) {
        uint32_t w;

        memcpy(&w, p + i, 4);
        h = (h ^ w) * 0x9e3779b1u;
        h ^= h >> 15;
    }
    return h;
}

static uint32_t mix(uint32_t h)
{
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    return h;
}

static uint32_t sat32(uint64_t v)
{
    return v > 0xffffffffu ? 0xffffffffu : (uint32_t)v;
}

static void inc32(uint32_t *v)
{
    if (*v != 0xffffffffu) {
        (*v)++;
    }
}

static void add32(uint32_t *v, uint32_t n)
{
    *v = sat32((uint64_t)*v + n);
}

/* Copy a name, cut to the buffer. */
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

/* a (which 0) or b (1) of a flow. */
static const uint8_t *end_addr(const struct flow *f, int which)
{
    return (f->a_hi ^ (which != 0)) ? f->hi : f->lo;
}

static uint16_t end_port(const struct flow *f, int which)
{
    return (f->a_hi ^ (which != 0)) ? f->phi : f->plo;
}

/* A port a server listens on: below 1024, or one a service is named for. */
static int server_port(uint8_t l4, uint16_t p)
{
    return p != 0 && (p < 1024u || ppc_flow_service_of(l4, p, 0) > PPC_SVC_OTHER_IP);
}

/* ---- keys -------------------------------------------------------------------------------- */

struct key {
    uint8_t lo[16];
    uint8_t hi[16];
    uint16_t plo;
    uint16_t phi;
    uint8_t v6;
    uint8_t l4;
    uint8_t from_hi;      /* the record's source is the higher end */
    uint8_t alen;
};

/* The flow key of a record: -1 when it is in no flow (not IP, an AIR
 * frame, or no address was read). TCP and UDP carry ports, except a later
 * fragment, which has none; ICMP and the rest never do. */
static int key_of(const struct ppc_record *r, struct key *k)
{
    uint16_t sp = 0;
    uint16_t dp = 0;
    unsigned alen;
    int c;

    if ((r->flags & PPC_F_AIR) || (r->l3 != PPC_L3_IPV4 && r->l3 != PPC_L3_IPV6)) {
        return -1;
    }
    alen = r->l3 == PPC_L3_IPV6 ? 16u : 4u;
    if (memcmp(r->src, zero16, alen) == 0 && memcmp(r->dst, zero16, alen) == 0) {
        return -1;
    }
    if ((r->l4 == 6 || r->l4 == 17) && !(r->flags & PPC_F_NONFIRST)) {
        sp = r->sport;
        dp = r->dport;
    }
    memset(k, 0, sizeof(*k));
    k->v6 = r->l3 == PPC_L3_IPV6;
    k->l4 = r->l4;
    k->alen = (uint8_t)alen;
    c = memcmp(r->src, r->dst, alen);
    if (c < 0 || (c == 0 && sp <= dp)) {
        memcpy(k->lo, r->src, alen);
        memcpy(k->hi, r->dst, alen);
        k->plo = sp;
        k->phi = dp;
        k->from_hi = 0;
    } else {
        memcpy(k->lo, r->dst, alen);
        memcpy(k->hi, r->src, alen);
        k->plo = dp;
        k->phi = sp;
        k->from_hi = 1;
    }
    return 0;
}

static uint32_t hash_key(const struct key *k)
{
    uint8_t tail[8];

    tail[0] = (uint8_t)(k->plo >> 8);
    tail[1] = (uint8_t)k->plo;
    tail[2] = (uint8_t)(k->phi >> 8);
    tail[3] = (uint8_t)k->phi;
    tail[4] = k->l4;
    tail[5] = k->v6;
    tail[6] = 0;
    tail[7] = 0;
    return mix(hash_words(hash_words(hash_words(2166136261u, k->lo, k->alen), k->hi, k->alen), tail, sizeof(tail)));
}

static int same_key(const struct flow *f, const struct key *k)
{
    return f->used && f->plo == k->plo && f->phi == k->phi && f->l4 == k->l4 && f->v6 == k->v6 &&
           memcmp(f->lo, k->lo, 16) == 0 && memcmp(f->hi, k->hi, 16) == 0;
}

/* Which of two places to let go first: a free one; never a tracked flow
 * while there is another; an ended flow before a live one; the one silent
 * longest. */
static int let_go_before(const struct flow *x, const struct flow *y)
{
    if (!x->used || !y->used) {
        return !x->used && y->used;
    }
    if ((x->track != 0) != (y->track != 0)) {
        return x->track == 0;
    }
    if (((x->flags & PPC_FF_ENDED) != 0) != ((y->flags & PPC_FF_ENDED) != 0)) {
        return (x->flags & PPC_FF_ENDED) != 0;
    }
    return x->last_ns < y->last_ns;
}

/* The key's place, or NO_SLOT; *spare (when not NULL) the place a new flow
 * would take. */
static uint32_t probe(const struct ppc_flow *fl, const struct key *k, uint32_t *spare)
{
    uint32_t h = hash_key(k);
    uint32_t best = NO_SLOT;
    uint32_t i;

    for (i = 0; i < PPC_FLOW_PROBE; i++) {
        uint32_t s = (h + i) & (PPC_FLOW_MAX - 1u);

        if (same_key(&fl->flows[s], k)) {
            return s;
        }
        if (best == NO_SLOT || let_go_before(&fl->flows[s], &fl->flows[best])) {
            best = s;
        }
    }
    if (spare) {
        *spare = best;
    }
    return NO_SLOT;
}

static uint32_t slot_of_id(const struct ppc_flow *fl, uint32_t id)
{
    uint32_t i;

    for (i = 0; id && i < PPC_FLOW_MAX; i++) {
        if (fl->flows[i].used && fl->flows[i].id == id) {
            return i;
        }
    }
    return NO_SLOT;
}

/* ---- names ------------------------------------------------------------------------------- */

static uint32_t addr_hash(int v6, const uint8_t *ip)
{
    return mix(hash_words(v6 ? 0x5bd1e995u : 2166136261u, ip, v6 ? 16u : 4u));
}

static const struct name *name_find(const struct ppc_flow *fl, int v6, const uint8_t *ip)
{
    uint32_t h = addr_hash(v6, ip);
    uint32_t i;

    for (i = 0; i < PPC_FLOW_PROBE; i++) {
        const struct name *e = &fl->names[(h + i) & (PPC_FLOW_NAMES - 1u)];

        if (e->used && e->v6 == (v6 != 0) && memcmp(e->ip, ip, v6 ? 16u : 4u) == 0) {
            return e;
        }
    }
    return NULL;
}

/* ip (4 or 16 bytes) is `text`, as the DNS answer `seq` said: the newest
 * answer wins. */
static void bind_name(struct ppc_flow *fl, int v6, const uint8_t *ip, const char *text, uint32_t seq)
{
    unsigned alen = v6 ? 16u : 4u;
    uint32_t h;
    struct name *spare = NULL;
    uint8_t key[16];
    uint32_t i;
    size_t j;

    memset(key, 0, sizeof(key));
    memcpy(key, ip, alen);
    if (memcmp(key, zero16, sizeof(key)) == 0) {
        return; /* a resolver's "blocked": no address to name */
    }
    h = addr_hash(v6, key);
    for (i = 0; i < PPC_FLOW_PROBE; i++) {
        struct name *e = &fl->names[(h + i) & (PPC_FLOW_NAMES - 1u)];

        if (e->used && e->v6 == (v6 != 0) && memcmp(e->ip, key, 16) == 0) {
            spare = e;
            break;
        }
        if (!spare || (spare->used && (!e->used || e->seq < spare->seq))) {
            spare = e;
        }
    }
    if (!spare->used || spare->v6 != (v6 != 0) || memcmp(spare->ip, key, 16) != 0) {
        if (!spare->used) {
            fl->names_now++;
        }
        memset(spare, 0, sizeof(*spare));
        memcpy(spare->ip, key, 16);
        spare->v6 = (uint8_t)(v6 != 0);
        spare->used = 1;
    }
    spare->seq = seq;
    tcopy(spare->text, sizeof(spare->text), text);
    /* DNS names have no case; a resolver's 0x20 mixing is not shown. */
    for (j = 0; j < sizeof(spare->text) && spare->text[j]; j++) {
        if (spare->text[j] >= 'A' && spare->text[j] <= 'Z') {
            spare->text[j] = (char)(spare->text[j] - 'A' + 'a');
        }
    }
}

/* Past a DNS name at off: 0 and *next, or -1 when it runs out of the bytes. */
static int skip_name(const uint8_t *m, uint32_t len, uint32_t off, uint32_t *next)
{
    unsigned i;

    for (i = 0; i <= DNS_LABELS_MAX && off < len; i++) {
        uint8_t l = m[off];

        if (l == 0) {
            *next = off + 1u;
            return 0;
        }
        if ((l & 0xc0u) == 0xc0u) {
            if (off + 1u >= len) {
                return -1;
            }
            *next = off + 2u;
            return 0;
        }
        if (l & 0xc0u) {
            return -1;
        }
        off += 1u + l;
    }
    return -1;
}

static int name_ok(const char *s)
{
    return s[0] != '\0' && strcmp(s, "<Root>") != 0;
}

/* A DNS or mDNS response (from port 53 or 5353) read for names: each A or
 * AAAA record of its answer section binds its address to the question's
 * name (an mDNS response without a question: to the record's own name).
 * Authority and additional records never name anything. Bounded: at most
 * DNS_QUESTIONS_MAX questions and DNS_ANSWERS_MAX answers are read, every
 * read inside the message. */
static void names_from(struct ppc_flow *fl, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t pay,
                       uint32_t seq)
{
    const uint8_t *m;
    uint32_t len;
    uint32_t off = 12;
    uint32_t next = 0;
    unsigned flags;
    unsigned qd;
    unsigned an;
    unsigned i;
    char qname[PPC_FLOW_NAME];
    char oname[PPC_FLOW_NAME];
    int have_q = 0;

    if (pay < 8u || pay > n || n - pay < 12u) {
        return;
    }
    len = n - pay;
    {
        /* The UDP length, when it is shorter than what was captured
         * (Ethernet padding): the message ends there. */
        uint32_t ulen = rd16(d + pay - 4u);

        if (ulen >= 8u + 12u && ulen - 8u < len) {
            len = ulen - 8u;
        }
    }
    m = d + pay;
    flags = rd16(m + 2);
    if (!(flags & 0x8000u) || ((flags >> 11) & 0xfu) != 0) {
        return; /* a query, or not a standard query's answer */
    }
    if (r->app == PPC_APP_DNS && (flags & 0xfu) != 0) {
        return; /* NXDOMAIN, SERVFAIL ... name nothing */
    }
    qd = rd16(m + 4);
    an = rd16(m + 6);
    if (an == 0 || qd > DNS_QUESTIONS_MAX) {
        return;
    }
    qname[0] = '\0';
    for (i = 0; i < qd; i++) {
        if (i == 0) {
            if (ppc_dns_name(m, len, off, qname, sizeof(qname), &next) != 0) {
                return;
            }
            have_q = name_ok(qname);
        } else if (skip_name(m, len, off, &next) != 0) {
            return;
        }
        if (next > len || len - next < 4u) {
            return;
        }
        off = next + 4u;
    }
    for (i = 0; i < an && i < DNS_ANSWERS_MAX; i++) {
        unsigned type;
        unsigned cls;
        uint32_t rdlen;
        uint32_t at = off;

        if (skip_name(m, len, off, &next) != 0 || next > len || len - next < 10u) {
            return;
        }
        type = rd16(m + next);
        cls = rd16(m + next + 2u) & 0x7fffu; /* mDNS's cache-flush bit aside */
        rdlen = rd16(m + next + 8u);
        if (rdlen > len - next - 10u) {
            return;
        }
        if (cls == 1u && ((type == 1u && rdlen == 4u) || (type == 28u && rdlen == 16u))) {
            if (have_q) {
                bind_name(fl, type == 28u, m + next + 10u, qname, seq);
            } else if (ppc_dns_name(m, len, at, oname, sizeof(oname), NULL) == 0 && name_ok(oname)) {
                bind_name(fl, type == 28u, m + next + 10u, oname, seq);
            }
        }
        off = next + 10u + rdlen;
    }
}

static int is_dns_answer(const struct ppc_record *r)
{
    return r->l4 == 17 && r->info == PPC_INFO_DNS && !(r->flags & PPC_F_NONFIRST) && (r->a & 0x8000u) &&
           ((r->app == PPC_APP_DNS && r->sport == 53) || (r->app == PPC_APP_MDNS && r->sport == 5353));
}

/* ---- talkers ----------------------------------------------------------------------------- */

/* The talker of ip, found by the flow's cached place *cache, else probed,
 * else made (letting go of the one silent longest, never `keep`). */
static struct talker *talker_of(struct ppc_flow *fl, uint16_t *cache, const uint8_t *ip, int v6, uint64_t now,
                                const struct talker *keep)
{
    struct talker *t = &fl->talkers[*cache & (PPC_FLOW_HOSTS - 1u)];
    struct talker *spare = NULL;
    uint32_t h;
    uint32_t i;

    if (t->used && t->v6 == (v6 != 0) && memcmp(t->ip, ip, 16) == 0) {
        return t;
    }
    h = addr_hash(v6, ip);
    for (i = 0; i < PPC_FLOW_PROBE; i++) {
        uint32_t s = (h + i) & (PPC_FLOW_HOSTS - 1u);
        struct talker *e = &fl->talkers[s];

        if (e->used && e->v6 == (v6 != 0) && memcmp(e->ip, ip, 16) == 0) {
            *cache = (uint16_t)s;
            return e;
        }
        if (e == keep) {
            continue;
        }
        if (!spare || (spare->used && (!e->used || e->last_ns < spare->last_ns))) {
            spare = e;
        }
    }
    if (!spare) {
        return NULL;
    }
    if (spare->used) {
        fl->st.hosts_replaced++;
    } else {
        fl->hosts_now++;
    }
    memset(spare, 0, sizeof(*spare));
    memcpy(spare->ip, ip, 16);
    spare->v6 = (uint8_t)(v6 != 0);
    spare->used = 1;
    spare->first_ns = now;
    spare->last_ns = now;
    spare->cur_tick = fl->tick;
    *cache = (uint16_t)(spare - fl->talkers);
    return spare;
}

static void peer_add(struct talker *t, const uint8_t *peer, int v6)
{
    uint32_t b = addr_hash(v6, peer) & 255u;

    if (!(t->peer_bits[b >> 3] & (1u << (b & 7u)))) {
        t->peer_bits[b >> 3] = (uint8_t)(t->peer_bits[b >> 3] | (1u << (b & 7u)));
        if (t->peers < 255u) {
            t->peers++;
        }
    }
}

static void talker_count(struct ppc_flow *fl, struct talker *t, uint32_t len, int out, uint64_t now)
{
    if (out) {
        t->bytes_out += len;
        inc32(&t->pkts_out);
    } else {
        t->bytes_in += len;
        inc32(&t->pkts_in);
    }
    if (t->cur_tick != fl->tick) {
        t->cur_tick = fl->tick;
        t->cur = 0;
    }
    add32(&t->cur, len);
    if (now > t->last_ns) {
        t->last_ns = now;
    }
}

/* ---- flows ------------------------------------------------------------------------------- */

/* The scope counts (own, others, group) as a flow's flags go from was to now. */
static void scope_count(struct ppc_flow *fl, unsigned was, unsigned now, int fresh)
{
    int was_other = !fresh && !(was & (PPC_FF_OWN | PPC_FF_GROUP));
    int now_other = !(now & (PPC_FF_OWN | PPC_FF_GROUP));

    if ((now & PPC_FF_OWN) && (fresh || !(was & PPC_FF_OWN))) {
        fl->st.own++;
    }
    if ((now & PPC_FF_GROUP) && (fresh || !(was & PPC_FF_GROUP))) {
        fl->st.group++;
    }
    if (now_other && (fresh || !was_other)) {
        fl->st.others++;
    }
    if (was_other && !now_other && fl->st.others) {
        fl->st.others--;
    }
}

static void untrack(struct ppc_flow *fl, struct flow *f)
{
    if (f->track) {
        memset(&fl->series[f->track - 1u], 0, sizeof(fl->series[0]));
        f->track = 0;
    }
    f->flags = (uint16_t)(f->flags & ~PPC_FF_TRACKED);
}

static void mark_ended(struct ppc_flow *fl, struct flow *f, uint32_t seq, int idle)
{
    if (!(f->flags & PPC_FF_ENDED)) {
        f->flags |= PPC_FF_ENDED;
        fl->ended_now++;
        if (!idle) {
            f->end_seq = seq;
        }
    }
    f->idle_end = (uint8_t)(idle != 0);
}

/* What a flow has counted since the last ppc_flow_minute(). */
static uint64_t minute_bytes(const struct flow *f)
{
    return f->bytes[0] + f->bytes[1] - f->snap[0] - f->snap[1];
}

static uint32_t minute_pkts(const struct flow *f)
{
    return f->pkts[0] + f->pkts[1] - f->snap_pkts;
}

static void minute_row(const struct flow *f, struct ppc_rj_flow *o)
{
    memset(o, 0, sizeof(*o));
    o->id = f->id;
    o->l4 = f->l4;
    o->alen = f->v6 ? 16u : 4u;
    memcpy(o->a, end_addr(f, 0), o->alen);
    memcpy(o->b, end_addr(f, 1), o->alen);
    o->a_port = end_port(f, 0);
    o->b_port = end_port(f, 1);
    o->bytes_ab = sat32(f->bytes[0] - f->snap[0]);
    o->bytes_ba = sat32(f->bytes[1] - f->snap[1]);
    o->packets = minute_pkts(f);
}

/* Put a row in its place among the n best (the most bytes first, then the
 * lower id), at most max. Returns how many there are then. */
static uint32_t minute_place(struct ppc_rj_flow *v, uint32_t n, uint32_t max, const struct ppc_rj_flow *x)
{
    uint64_t bytes = (uint64_t)x->bytes_ab + x->bytes_ba;
    uint32_t at = n;
    uint32_t i;

    while (at > 0) {
        uint64_t other = (uint64_t)v[at - 1u].bytes_ab + v[at - 1u].bytes_ba;

        if (other > bytes || (other == bytes && v[at - 1u].id < x->id)) {
            break;
        }
        at--;
    }
    if (at >= max) {
        return n;
    }
    n = n < max ? n + 1u : max;
    for (i = n - 1u; i > at; i--) {
        v[i] = v[i - 1u];
    }
    v[at] = *x;
    return n;
}

/* A flow leaves the table (room, or a new connection on its ports). */
static void let_go(struct ppc_flow *fl, struct flow *f)
{
    if (!f->used) {
        return;
    }
    if (minute_pkts(f) > 0) {
        struct ppc_rj_flow row;

        minute_row(f, &row);
        fl->ngone = minute_place(fl->gone, fl->ngone, PPC_RJ_FLOWS, &row);
        fl->gone_active++;
    }
    untrack(fl, f);
    if (f->flags & PPC_FF_ENDED) {
        fl->ended_now--;
    }
    fl->live--;
    f->used = 0;
}

/* A new flow at its first frame: the key, who began it, its service. */
static void flow_start(struct ppc_flow *fl, struct flow *f, const struct key *k, const struct ppc_record *r, int group,
                       int tcp_frame, uint32_t seq)
{
    int sender_a = 1;

    memset(f, 0, sizeof(*f));
    memcpy(f->lo, k->lo, 16);
    memcpy(f->hi, k->hi, 16);
    f->plo = k->plo;
    f->phi = k->phi;
    f->v6 = k->v6;
    f->l4 = k->l4;
    f->used = 1;
    f->id = fl->next_id;
    fl->next_id = fl->next_id == 0xffffffffu ? 1u : fl->next_id + 1u;
    f->first_ns = r->rel_ns;
    f->last_ns = r->rel_ns;
    f->first_seq = seq;
    f->cur_tick = fl->tick;
    f->tal[0] = f->tal[1] = 0;
    if (tcp_frame && (r->tcp_flags & (PPC_TCP_SYN | PPC_TCP_ACK | PPC_TCP_RST)) == PPC_TCP_SYN) {
        f->flags |= PPC_FF_INIT_SEEN;
        f->init_reason = 1;
    } else {
        f->init_reason = 2;
        if (!group && (k->plo | k->phi) != 0) {
            int ws = server_port(k->l4, r->sport);
            int wd = server_port(k->l4, r->dport);

            if ((ws && !wd) || (ws == wd && r->dport >= EPHEMERAL_MIN && r->sport < EPHEMERAL_MIN)) {
                sender_a = 0;
                f->init_reason = 3;
            }
        }
        if (tcp_frame) {
            f->flags |= PPC_FF_MIDSTREAM;
        }
    }
    f->a_hi = (uint8_t)(sender_a ? k->from_hi : !k->from_hi);
    f->service = (uint8_t)ppc_flow_service_of(f->l4, end_port(f, 0), end_port(f, 1));
    if (f->service >= PPC_SVC_COUNT) {
        f->service = PPC_SVC_NONE;
    }
    fl->live++;
    fl->st.flows++;
    switch (f->l4) {
    case 6:
        fl->st.tcp++;
        break;
    case 17:
        fl->st.udp++;
        break;
    case 1:
    case 58:
        fl->st.icmp++;
        break;
    default:
        fl->st.other++;
        break;
    }
    fl->svcs[f->service].flows++;
}

/* TCP as seen, from one segment's flags (from_a: a sent it). */
static void tcp_step(struct ppc_flow *fl, struct flow *f, const struct ppc_record *r, int from_a, uint32_t seq)
{
    uint8_t fl4 = r->tcp_flags;
    uint64_t now = r->rel_ns;

    if (f->tcp == PPC_FT_NONE) {
        /* Its first segment. */
        if (fl4 & PPC_TCP_RST) {
            f->tcp = PPC_FT_RESET;
            mark_ended(fl, f, seq, 0);
        } else if ((fl4 & (PPC_TCP_SYN | PPC_TCP_ACK)) == PPC_TCP_SYN) {
            f->tcp = PPC_FT_SYN;
            f->syn_seq = seq;
            f->syn_ns = now;
        } else if (fl4 & PPC_TCP_SYN) {
            f->tcp = PPC_FT_SYNACK;
            f->synack_seq = seq;
        } else if (fl4 & PPC_TCP_FIN) {
            f->tcp = PPC_FT_CLOSING;
            f->fin = (uint8_t)(from_a ? 1u : 2u);
        } else {
            f->tcp = PPC_FT_OPEN;
        }
        return;
    }
    if (fl4 & PPC_TCP_RST) {
        if (f->tcp != PPC_FT_CLOSED) {
            f->tcp = PPC_FT_RESET;
        }
        mark_ended(fl, f, seq, 0);
        return;
    }
    if (fl4 & PPC_TCP_SYN) {
        /* Another SYN of a's (sent again) changes nothing; b's SYN-ACK to
         * a waiting SYN moves the handshake on. */
        if ((fl4 & PPC_TCP_ACK) && f->tcp == PPC_FT_SYN && !from_a) {
            f->tcp = PPC_FT_SYNACK;
            f->synack_seq = seq;
        }
        return;
    }
    if ((fl4 & PPC_TCP_ACK) && (f->tcp == PPC_FT_SYNACK || f->tcp == PPC_FT_SYN)) {
        /* The handshake's last segment (from SYN: its SYN-ACK passed
         * unseen; the handshake is not timed then). */
        if (f->tcp == PPC_FT_SYNACK && from_a && f->syn_seq) {
            uint64_t us = now > f->syn_ns ? (now - f->syn_ns) / 1000u : 0;

            f->handshake_us = us ? sat32(us) : 1u;
        }
        if (f->tcp == PPC_FT_SYN || from_a) {
            f->tcp = PPC_FT_OPEN;
        }
    }
    if (fl4 & PPC_TCP_FIN) {
        f->fin = (uint8_t)(f->fin | (from_a ? 1u : 2u));
        if (f->fin == 3u) {
            if (f->tcp != PPC_FT_RESET && f->tcp != PPC_FT_CLOSED) {
                f->tcp = PPC_FT_CLOSED;
                mark_ended(fl, f, seq, 0);
            }
        } else if (f->tcp != PPC_FT_RESET && f->tcp != PPC_FT_CLOSED) {
            f->tcp = PPC_FT_CLOSING;
        }
    }
}

/* ---- server names ----------------------------------------------------------------------- */

static struct asked *asked_of(const struct ppc_flow *fl, uint32_t id, struct asked **spare)
{
    uint32_t h = mix(id);
    unsigned i;

    for (i = 0; i < PPC_FLOW_PROBE; i++) {
        struct asked *e = &fl->sn->asked[(h + i) & (PPC_FLOW_ASKED - 1u)];

        if (e->id == id) {
            return e;
        }
        if (spare && (!*spare || ((*spare)->id && (!e->id || e->seq < (*spare)->seq)))) {
            *spare = e;
        }
    }
    return NULL;
}

/* One TCP frame of f, from the end that began it. */
static void server_name(struct ppc_flow *fl, const struct flow *f, const struct ppc_record *r, const uint8_t *d, uint32_t n,
                        uint32_t pay, uint32_t seq)
{
    uint32_t at = r->a;
    const char *name;
    struct asked *e = NULL;

    if (r->tcp_flags & PPC_TCP_RST) {
        return;
    }
    if ((r->tcp_flags & (PPC_TCP_SYN | PPC_TCP_ACK)) == PPC_TCP_SYN) {
        ppc_sni_begin(&fl->sn->sni, f->id, ++at, r->rel_ns);
    }
    name = pay < n ? ppc_sni_segment(&fl->sn->sni, f->id, at, ppc_tcp_payload_len(d, n, pay), d + pay, n - pay, r->rel_ns)
                   : NULL;
    if (name) {
        struct asked *had = asked_of(fl, f->id, &e);

        e = had ? had : e;
    }
    if (e) {
        e->id = f->id; /* of the places it could have, the oldest gives way */
        e->seq = seq;
        tcopy(e->text, sizeof(e->text), name);
    }
}

int ppc_flow_ask_names(struct ppc_flow *fl)
{
    if (fl && !fl->sn) {
        fl->sn = calloc(1, sizeof(*fl->sn));
    }
    return fl && fl->sn ? 0 : -1;
}

/* ---- the engine -------------------------------------------------------------------------- */

struct ppc_flow *ppc_flow_new(void)
{
    struct ppc_flow *fl = calloc(1, sizeof(struct ppc_flow));

    if (fl) {
        fl->next_id = 1;
        fl->tick = 1;
        fl->period = 1;
    }
    return fl;
}

void ppc_flow_free(struct ppc_flow *fl)
{
    if (fl) {
        free(fl->sn);
    }
    free(fl);
}

uint32_t ppc_flow_bytes(void)
{
    return (uint32_t)sizeof(struct ppc_flow);
}

void ppc_flow_set_self(struct ppc_flow *fl, const uint8_t *mac)
{
    if (!fl) {
        return;
    }
    fl->have_self = mac != NULL;
    if (mac) {
        memcpy(fl->self, mac, 6);
    } else {
        memset(fl->self, 0, 6);
    }
}

void ppc_flow_frame(struct ppc_flow *fl, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t pay_off,
                    uint32_t seq)
{
    struct key k;
    struct flow *f;
    struct talker *ts;
    struct talker *td;
    uint32_t slot;
    uint32_t spare = NO_SLOT;
    uint32_t len;
    uint64_t now;
    unsigned was;
    int own_src;
    int own_dst;
    int group;
    int tcp_frame;
    int fresh = 0;
    int dir;

    if (!fl || !r || (r->flags & PPC_F_AIR)) {
        return;
    }
    if (key_of(r, &k) != 0) {
        fl->st.non_ip++;
        return;
    }
    if (!d) {
        n = 0;
    }
    now = r->rel_ns;
    len = r->wire_len;
    own_src = (r->flags & PPC_F_OUT) || (fl->have_self && n >= 12u && memcmp(d + 6, fl->self, 6) == 0);
    own_dst = fl->have_self && n >= 6u && memcmp(d, fl->self, 6) == 0;
    group = (r->flags & (PPC_F_BROADCAST | PPC_F_MULTICAST)) != 0;
    tcp_frame = r->l4 == 6 && r->info == PPC_INFO_TCP && !(r->flags & PPC_F_NONFIRST);
    if (n && is_dns_answer(r)) {
        names_from(fl, r, d, n, pay_off, seq);
    }
    if (r->flags & PPC_F_NONFIRST) {
        fl->st.fragments++;
    }
    slot = probe(fl, &k, &spare);
    if (slot == NO_SLOT) {
        slot = spare;
        f = &fl->flows[slot];
        if (f->used) {
            let_go(fl, f);
            fl->st.replaced++;
        }
        flow_start(fl, f, &k, r, group, tcp_frame, seq);
        fresh = 1;
    } else {
        f = &fl->flows[slot];
        if ((f->flags & PPC_FF_ENDED) && tcp_frame &&
            (r->tcp_flags & (PPC_TCP_SYN | PPC_TCP_ACK | PPC_TCP_RST)) == PPC_TCP_SYN) {
            /* A new connection on the ports of one that ended. */
            let_go(fl, f);
            flow_start(fl, f, &k, r, group, tcp_frame, seq);
            fresh = 1;
        } else if ((f->flags & PPC_FF_ENDED) && f->idle_end) {
            /* Silent, not over: it speaks again. */
            f->flags = (uint16_t)(f->flags & ~PPC_FF_ENDED);
            f->idle_end = 0;
            fl->ended_now--;
        }
    }
    dir = k.from_hi == f->a_hi ? 0 : 1;

    /* Whose it is. */
    was = f->flags;
    if (own_src || own_dst) {
        f->flags |= PPC_FF_OWN;
    }
    if (group) {
        f->flags |= PPC_FF_GROUP;
    }
    if (fresh || f->flags != was) {
        scope_count(fl, was, f->flags, fresh);
    }

    /* How much. */
    f->bytes[dir] += len;
    inc32(&f->pkts[dir]);
    if (f->cur_tick != fl->tick) {
        f->cur_tick = fl->tick;
        f->cur[0] = f->cur[1] = 0;
    }
    add32(&f->cur[dir], len);
    if (f->period != fl->period) {
        f->period = fl->period;
        fl->period_flows++;
    }
    if (now > f->last_ns) {
        f->last_ns = now;
    }
    f->last_seq = seq;
    fl->st.bytes += len;
    fl->st.packets++;
    fl->cur_bytes += len;
    fl->cur_pkts++;
    fl->svcs[f->service].bytes += len;
    fl->svcs[f->service].packets++;

    /* Who: the sender's and the receiver's talkers. */
    ts = talker_of(fl, &f->tal[dir], end_addr(f, dir), f->v6, now, NULL);
    td = talker_of(fl, &f->tal[!dir], end_addr(f, !dir), f->v6, now, ts);
    if (ts) {
        talker_count(fl, ts, len, 1, now);
        if (own_src) {
            ts->tflags |= PPC_FTK_OWN;
        }
    }
    if (td) {
        talker_count(fl, td, len, 0, now);
        if (own_dst) {
            td->tflags |= PPC_FTK_OWN;
        }
        if (group) {
            td->tflags |= PPC_FTK_GROUP;
        }
    }
    if (fresh && ts && td) {
        inc32(&ts->flows);
        if (td != ts) {
            inc32(&td->flows);
            peer_add(ts, td->ip, f->v6);
            peer_add(td, ts->ip, f->v6);
        }
    }

    /* TCP as seen, and what the findings marked. */
    if (tcp_frame) {
        tcp_step(fl, f, r, dir == 0, seq);
        if (fl->sn && dir == 0 && n) {
            server_name(fl, f, r, d, n, pay_off, seq);
        }
    }
    if (r->signal & PPC_SIG_RETRANS) {
        inc32(&f->retrans);
        f->flags |= PPC_FF_RETRANS;
    }
    if (r->signal & PPC_SIG_RST) {
        inc32(&f->resets);
        f->flags |= PPC_FF_RESET;
    }
}

void ppc_flow_blind(struct ppc_flow *fl)
{
    uint32_t i;

    if (!fl) {
        return;
    }
    fl->st.blinded++;
    if (fl->sn) {
        ppc_sni_blind(&fl->sn->sni);
    }
    for (i = 0; i < PPC_FLOW_MAX; i++) {
        struct flow *f = &fl->flows[i];

        if (f->used && !(f->flags & PPC_FF_ENDED)) {
            f->flags |= PPC_FF_PARTIAL;
        }
    }
}

/* ---- bounded selection ------------------------------------------------------------------- */

/* Whether place x goes before place y in a list's order (a strict order:
 * ties are broken, so two places never compare equal). */
typedef int (*before_fn)(const struct ppc_flow *fl, unsigned sort, uint16_t x, uint16_t y);

/* The best k of a stream in h[0..m): a heap whose root is the worst kept. */
struct sel {
    uint16_t *h;
    uint32_t m;
    uint32_t k;
    before_fn before;
    const struct ppc_flow *fl;
    unsigned sort;
};

static void sel_down(struct sel *s, uint32_t i, uint32_t m)
{
    while (2u * i + 1u < m) {
        uint32_t l = 2u * i + 1u;
        uint32_t w = i;
        uint16_t t;

        if (s->before(s->fl, s->sort, s->h[w], s->h[l])) {
            w = l;
        }
        if (l + 1u < m && s->before(s->fl, s->sort, s->h[w], s->h[l + 1u])) {
            w = l + 1u;
        }
        if (w == i) {
            return;
        }
        t = s->h[i];
        s->h[i] = s->h[w];
        s->h[w] = t;
        i = w;
    }
}

static void sel_push(struct sel *s, uint16_t x)
{
    if (s->m < s->k) {
        uint32_t i = s->m++;

        s->h[i] = x;
        while (i > 0) {
            uint32_t p = (i - 1u) / 2u;
            uint16_t t;

            if (!s->before(s->fl, s->sort, s->h[p], s->h[i])) {
                return;
            }
            t = s->h[p];
            s->h[p] = s->h[i];
            s->h[i] = t;
            i = p;
        }
        return;
    }
    if (s->k > 0 && s->before(s->fl, s->sort, x, s->h[0])) {
        s->h[0] = x;
        sel_down(s, 0, s->m);
    }
}

/* Sort the kept places best first. */
static void sel_finish(struct sel *s)
{
    uint32_t e;

    for (e = s->m; e > 1u; e--) {
        uint16_t t = s->h[0];

        s->h[0] = s->h[e - 1u];
        s->h[e - 1u] = t;
        sel_down(s, 0, e - 1u);
    }
}

static uint64_t flow_key64(const struct flow *f, unsigned sort)
{
    switch (sort) {
    case PPC_FS_PACKETS:
        return (uint64_t)f->pkts[0] + f->pkts[1];
    case PPC_FS_RATE:
        return f->rate_bps;
    case PPC_FS_RECENT:
        return f->last_ns;
    case PPC_FS_DURATION:
        return f->last_ns - f->first_ns;
    case PPC_FS_START:
        return f->first_ns;
    default:
        return f->bytes[0] + f->bytes[1];
    }
}

static int flow_before(const struct ppc_flow *fl, unsigned sort, uint16_t x, uint16_t y)
{
    const struct flow *a = &fl->flows[x];
    const struct flow *b = &fl->flows[y];
    uint64_t ka = flow_key64(a, sort);
    uint64_t kb = flow_key64(b, sort);

    if (ka != kb) {
        return sort == PPC_FS_START ? ka < kb : ka > kb;
    }
    return a->id < b->id;
}

/* The tracked set's order: bytes over the window, then the flows tracked
 * now (no churn between equals), then the lower id. */
static int track_before(const struct ppc_flow *fl, unsigned sort, uint16_t x, uint16_t y)
{
    const struct flow *a = &fl->flows[x];
    const struct flow *b = &fl->flows[y];

    (void)sort;
    if (a->win_sum != b->win_sum) {
        return a->win_sum > b->win_sum;
    }
    if ((a->track != 0) != (b->track != 0)) {
        return a->track != 0;
    }
    return a->id < b->id;
}

static uint64_t talker_key64(const struct talker *t, unsigned sort)
{
    switch (sort) {
    case PPC_FS_PACKETS:
        return (uint64_t)t->pkts_out + t->pkts_in;
    case PPC_FS_RATE:
        return t->rate_bps;
    case PPC_FS_RECENT:
        return t->last_ns;
    default:
        return t->bytes_out + t->bytes_in;
    }
}

static int talker_before(const struct ppc_flow *fl, unsigned sort, uint16_t x, uint16_t y)
{
    const struct talker *a = &fl->talkers[x];
    const struct talker *b = &fl->talkers[y];
    uint64_t ka = talker_key64(a, sort);
    uint64_t kb = talker_key64(b, sort);
    int c;

    if (ka != kb) {
        return ka > kb;
    }
    if (a->first_ns != b->first_ns) {
        return a->first_ns < b->first_ns;
    }
    if (a->v6 != b->v6) {
        return a->v6 < b->v6;
    }
    c = memcmp(a->ip, b->ip, 16);
    return c != 0 ? c < 0 : x < y;
}

/* ---- the second -------------------------------------------------------------------------- */

void ppc_flow_tick(struct ppc_flow *fl, uint64_t now_ns)
{
    uint16_t top[PPC_FLOW_TRACKED];
    struct sel s;
    uint32_t pos;
    uint32_t i;
    uint32_t j;

    if (!fl) {
        return;
    }
    memset(&s, 0, sizeof(s));
    s.h = top;
    s.k = PPC_FLOW_TRACKED;
    s.before = track_before;
    s.fl = fl;
    pos = fl->tick % WIN_S;
    for (i = 0; i < PPC_FLOW_MAX; i++) {
        struct flow *f = &fl->flows[i];
        uint64_t sec;

        if (!f->used) {
            continue;
        }
        sec = f->cur_tick == fl->tick ? (uint64_t)f->cur[0] + f->cur[1] : 0;
        f->rate_bps = sat32(sec * 8u);
        if (f->rate_bps > f->peak_bps) {
            f->peak_bps = f->rate_bps;
        }
        if (f->cur_tick == fl->tick) {
            inc32(&f->active_s);
        }
        f->win_sum -= f->win[pos];
        f->win[pos] = sat32(sec);
        f->win_sum += f->win[pos];
        if (!(f->flags & PPC_FF_ENDED) && now_ns >= f->last_ns &&
            now_ns - f->last_ns >= (uint64_t)PPC_FLOW_IDLE_S * NS_PER_S) {
            mark_ended(fl, f, 0, 1);
        }
        if (f->win_sum > 0) {
            sel_push(&s, (uint16_t)i);
        }
    }
    /* The tracked set: who left it loses its series, who joined starts one. */
    for (j = 0; j < PPC_FLOW_TRACKED; j++) {
        struct series *x = &fl->series[j];
        uint32_t m;
        int kept = 0;

        if (!x->used) {
            continue;
        }
        for (m = 0; m < s.m; m++) {
            kept |= top[m] == x->slot;
        }
        if (!kept) {
            untrack(fl, &fl->flows[x->slot]);
        }
    }
    for (i = 0; i < s.m; i++) {
        struct flow *f = &fl->flows[top[i]];

        if (f->track) {
            continue;
        }
        for (j = 0; j < PPC_FLOW_TRACKED; j++) {
            if (!fl->series[j].used) {
                memset(&fl->series[j], 0, sizeof(fl->series[j]));
                fl->series[j].used = 1;
                fl->series[j].slot = top[i];
                f->track = (uint8_t)(j + 1u);
                f->flags |= PPC_FF_TRACKED;
                break;
            }
        }
    }
    /* Each tracked flow's second. */
    for (j = 0; j < PPC_FLOW_TRACKED; j++) {
        struct series *x = &fl->series[j];
        const struct flow *f;
        int hit;

        if (!x->used) {
            continue;
        }
        f = &fl->flows[x->slot];
        hit = f->cur_tick == fl->tick;
        x->bytes[0][x->head] = hit ? f->cur[0] : 0;
        x->bytes[1][x->head] = hit ? f->cur[1] : 0;
        x->head = (uint8_t)((x->head + 1u) % PPC_FLOW_SERIES_N);
        if (x->n < PPC_FLOW_SERIES_N) {
            x->n++;
        }
    }
    for (i = 0; i < PPC_FLOW_HOSTS; i++) {
        struct talker *t = &fl->talkers[i];

        if (t->used) {
            t->rate_bps = sat32((t->cur_tick == fl->tick ? (uint64_t)t->cur : 0) * 8u);
        }
    }
    fl->st.rate_bps = fl->cur_bytes * 8u;
    fl->st.rate_pps = fl->cur_pkts;
    if (fl->st.rate_bps > fl->st.peak_bps) {
        fl->st.peak_bps = fl->st.rate_bps;
    }
    fl->cur_bytes = 0;
    fl->cur_pkts = 0;
    /* Every cur[] belongs to the second that just closed. */
    fl->tick = fl->tick == 0xffffffffu ? 1u : fl->tick + 1u;
}

/* ---- reading it -------------------------------------------------------------------------- */

void ppc_flow_totals(const struct ppc_flow *fl, struct ppc_flow_totals *t)
{
    unsigned i;

    if (!t) {
        return;
    }
    memset(t, 0, sizeof(*t));
    if (!fl) {
        return;
    }
    *t = fl->st;
    t->active = fl->live - fl->ended_now;
    t->ended = fl->ended_now;
    t->hosts = fl->hosts_now;
    t->names = fl->names_now;
    t->asked = fl->sn ? fl->sn->sni.names : 0;
    t->not_asked = fl->sn ? fl->sn->sni.missed : 0;
    t->services = 0;
    for (i = 0; i < PPC_SVC_COUNT; i++) {
        t->services += fl->svcs[i].flows > 0;
    }
}

static void row_fill(const struct ppc_flow *fl, const struct flow *f, struct ppc_evt_flow_row *o, uint32_t *name_seq)
{
    unsigned alen = f->v6 ? 16u : 4u;
    const struct name *nm = name_find(fl, f->v6, end_addr(f, 1));

    memset(o, 0, sizeof(*o));
    o->id = f->id;
    o->l4 = f->l4;
    o->ipv6 = f->v6;
    o->flags = f->flags;
    o->service = f->service;
    o->tcp = f->tcp;
    ppc_format_addr(o->a, sizeof(o->a), end_addr(f, 0), alen);
    ppc_format_addr(o->b, sizeof(o->b), end_addr(f, 1), alen);
    o->a_port = end_port(f, 0);
    o->b_port = end_port(f, 1);
    if (nm) {
        tcopy(o->name, sizeof(o->name), nm->text);
        o->flags |= PPC_FF_NAMED;
        if (name_seq) {
            *name_seq = nm->seq;
        }
    }
    o->bytes_ab = f->bytes[0];
    o->bytes_ba = f->bytes[1];
    o->pkts_ab = f->pkts[0];
    o->pkts_ba = f->pkts[1];
    o->first_us = f->first_ns / 1000u;
    o->last_us = f->last_ns / 1000u;
    o->rate_bps = f->rate_bps;
    o->retrans = f->retrans;
    o->resets = f->resets;
}

/* Whether a query keeps a flow. */
static int keeps(const struct ppc_flow_query *q, const struct flow *f)
{
    switch (q->l4) {
    case 0:
        break;
    case 1:
        if (f->l4 != 1 && f->l4 != 58) {
            return 0;
        }
        break;
    case 255:
        if (f->l4 == 6 || f->l4 == 17 || f->l4 == 1 || f->l4 == 58) {
            return 0;
        }
        break;
    default:
        if (f->l4 != q->l4) {
            return 0;
        }
        break;
    }
    switch (q->scope) {
    case PPC_FSC_OWN:
        if (!(f->flags & PPC_FF_OWN)) {
            return 0;
        }
        break;
    case PPC_FSC_OTHERS:
        if (f->flags & (PPC_FF_OWN | PPC_FF_GROUP)) {
            return 0;
        }
        break;
    case PPC_FSC_GROUP:
        if (!(f->flags & PPC_FF_GROUP)) {
            return 0;
        }
        break;
    default:
        break;
    }
    if ((q->state == PPC_FST_ACTIVE && (f->flags & PPC_FF_ENDED)) ||
        (q->state == PPC_FST_ENDED && !(f->flags & PPC_FF_ENDED))) {
        return 0;
    }
    if (q->service && f->service != q->service) {
        return 0;
    }
    if (q->host_len) {
        if ((q->host_len != 4 && q->host_len != 16) || (q->host_len == 16) != (f->v6 != 0)) {
            return 0;
        }
        if (memcmp(f->lo, q->host, q->host_len) != 0 && memcmp(f->hi, q->host, q->host_len) != 0) {
            return 0;
        }
    }
    return 1;
}

/* The reverse of a list's order. */
static int flow_after(const struct ppc_flow *fl, unsigned sort, uint16_t x, uint16_t y)
{
    return flow_before(fl, sort, y, x);
}

/* A page that ends within this many rows of the front is selected in one
 * pass; a deeper one counts first and selects from the nearer end. */
#define LIST_FRONT 64u

uint32_t ppc_flow_list(const struct ppc_flow *fl, const struct ppc_flow_query *q, struct ppc_evt_flow_row *out,
                       uint32_t max, uint32_t *total)
{
    uint16_t heap[PPC_FLOW_MAX];
    struct sel s;
    uint32_t matched = 0;
    uint32_t want = 0;
    int counted = 0;
    int back = 0;
    uint32_t i;

    if (total) {
        *total = 0;
    }
    if (!fl || !q) {
        return 0;
    }
    if (!out) {
        max = 0;
    }
    memset(&s, 0, sizeof(s));
    s.h = heap;
    s.before = flow_before;
    s.fl = fl;
    s.sort = q->sort < PPC_FS_COUNT ? q->sort : PPC_FS_BYTES;
    if (max > 0 && (uint64_t)q->offset + max > LIST_FRONT) {
        /* A deep page: the rows from q->offset to the end, taken in the
         * reverse order, are fewer when the page is in the back half. */
        for (i = 0; i < PPC_FLOW_MAX; i++) {
            matched += fl->flows[i].used && keeps(q, &fl->flows[i]);
        }
        counted = 1;
        if (q->offset < matched) {
            uint32_t front;
            uint32_t rest = matched - q->offset;

            want = max < rest ? max : rest;
            front = q->offset + want;
            back = rest < front;
            s.k = back ? rest : front;
            if (back) {
                s.before = flow_after;
            }
        }
    } else if (max > 0) {
        s.k = q->offset + max;
    }
    if (s.k > 0 || !counted) {
        for (i = 0; i < PPC_FLOW_MAX; i++) {
            const struct flow *f = &fl->flows[i];

            if (f->used && keeps(q, f)) {
                if (!counted) {
                    matched++;
                }
                sel_push(&s, (uint16_t)i);
            }
        }
    }
    if (total) {
        *total = matched;
    }
    sel_finish(&s);
    if (!counted) {
        want = s.m > q->offset ? s.m - q->offset : 0;
        want = want < max ? want : max;
    }
    for (i = 0; i < want; i++) {
        uint32_t at = back ? s.m - 1u - i : q->offset + i;

        row_fill(fl, &fl->flows[s.h[at]], &out[i], NULL);
    }
    return want;
}

int ppc_flow_get(const struct ppc_flow *fl, uint32_t id, struct ppc_evt_flow_detail *out,
                 struct ppc_evt_flow_series *ab, struct ppc_evt_flow_series *ba)
{
    const struct flow *f;
    uint32_t slot;
    uint32_t name_seq = 0;
    int dir;

    if (!fl || (slot = slot_of_id(fl, id)) == NO_SLOT) {
        return -1;
    }
    f = &fl->flows[slot];
    if (out) {
        memset(out, 0, sizeof(*out));
        row_fill(fl, f, &out->row, &name_seq);
        out->first_seq = f->first_seq;
        out->last_seq = f->last_seq;
        out->syn_seq = f->syn_seq;
        out->synack_seq = f->synack_seq;
        out->end_seq = f->end_seq;
        out->name_seq = name_seq;
        out->handshake_us = f->handshake_us;
        out->peak_bps = f->peak_bps;
        out->active_s = f->active_s;
        out->init_reason = f->init_reason;
        if (fl->sn) {
            const struct asked *e = asked_of(fl, f->id, NULL);

            if (e) {
                tcopy(out->asked, sizeof(out->asked), e->text);
                out->asked_seq = e->seq;
            }
        }
    }
    for (dir = 0; dir < 2; dir++) {
        struct ppc_evt_flow_series *x = dir ? ba : ab;
        uint32_t i;

        if (!x) {
            continue;
        }
        memset(x, 0, sizeof(*x));
        x->id = f->id;
        x->dir = (uint8_t)dir;
        if (f->track) {
            const struct series *se = &fl->series[f->track - 1u];
            uint32_t first = (se->head + PPC_FLOW_SERIES_N - se->n) % PPC_FLOW_SERIES_N;

            x->n = se->n;
            for (i = 0; i < se->n; i++) {
                x->bytes[i] = se->bytes[dir][(first + i) % PPC_FLOW_SERIES_N];
            }
        }
    }
    return 0;
}

uint32_t ppc_flow_of(const struct ppc_flow *fl, const struct ppc_record *r)
{
    struct key k;
    uint32_t slot;

    if (!fl || !r || key_of(r, &k) != 0) {
        return 0;
    }
    slot = probe(fl, &k, NULL);
    return slot == NO_SLOT ? 0 : fl->flows[slot].id;
}

int ppc_flow_filter(const struct ppc_flow *fl, uint32_t id, struct ppc_filter *f)
{
    const struct flow *x;
    uint32_t slot;
    unsigned alen;

    if (!fl || !f || (slot = slot_of_id(fl, id)) == NO_SLOT) {
        return -1;
    }
    x = &fl->flows[slot];
    alen = x->v6 ? 16u : 4u;
    f->flow_alen = (uint8_t)alen;
    f->flow_l4 = x->l4;
    memset(f->flow_a, 0, sizeof(f->flow_a));
    memset(f->flow_b, 0, sizeof(f->flow_b));
    memcpy(f->flow_a, end_addr(x, 0), alen);
    memcpy(f->flow_b, end_addr(x, 1), alen);
    f->flow_pa = end_port(x, 0);
    f->flow_pb = end_port(x, 1);
    return 0;
}

/* A minute's order: the most bytes since the last one, then the lower id. */
static int minute_before(const struct ppc_flow *fl, unsigned sort, uint16_t x, uint16_t y)
{
    const struct flow *a = &fl->flows[x];
    const struct flow *b = &fl->flows[y];
    uint64_t ka = minute_bytes(a);
    uint64_t kb = minute_bytes(b);

    (void)sort;
    return ka != kb ? ka > kb : a->id < b->id;
}

uint32_t ppc_flow_minute(struct ppc_flow *fl, struct ppc_rj_flow *out, uint32_t max, uint32_t *active)
{
    uint16_t top[PPC_RJ_FLOWS];
    struct ppc_rj_flow row;
    struct sel s;
    uint32_t n = 0;
    uint32_t i;

    if (active) {
        *active = 0;
    }
    if (!fl) {
        return 0;
    }
    max = !out ? 0 : max < PPC_RJ_FLOWS ? max : PPC_RJ_FLOWS;
    memset(&s, 0, sizeof(s));
    s.h = top;
    s.k = max;
    s.before = minute_before;
    s.fl = fl;
    for (i = 0; i < PPC_FLOW_MAX; i++) {
        if (fl->flows[i].used && minute_pkts(&fl->flows[i]) > 0) {
            if (active) {
                (*active)++;
            }
            sel_push(&s, (uint16_t)i);
        }
    }
    for (i = 0; i < s.m; i++) {
        minute_row(&fl->flows[top[i]], &row);
        n = minute_place(out, n, max, &row);
    }
    for (i = 0; i < fl->ngone && max > 0; i++) {
        n = minute_place(out, n, max, &fl->gone[i]);
    }
    if (active) {
        *active += fl->gone_active;
    }
    /* the next minute counts from here */
    for (i = 0; i < PPC_FLOW_MAX; i++) {
        struct flow *f = &fl->flows[i];

        if (f->used) {
            f->snap[0] = f->bytes[0];
            f->snap[1] = f->bytes[1];
            f->snap_pkts = f->pkts[0] + f->pkts[1];
        }
    }
    fl->ngone = 0;
    fl->gone_active = 0;
    return n;
}

uint32_t ppc_flow_period(struct ppc_flow *fl)
{
    uint32_t n;

    if (!fl) {
        return 0;
    }
    n = fl->period_flows;
    fl->period_flows = 0;
    fl->period = fl->period == 0xffffffffu ? 1u : fl->period + 1u;
    return n;
}

uint32_t ppc_flow_talkers(const struct ppc_flow *fl, unsigned sort, struct ppc_evt_flow_talker *out, uint32_t max,
                          uint32_t *total)
{
    uint16_t heap[PPC_FLOW_HOSTS];
    struct sel s;
    uint32_t i;

    if (total) {
        *total = 0;
    }
    if (!fl) {
        return 0;
    }
    if (total) {
        *total = fl->hosts_now;
    }
    if (!out) {
        max = 0;
    }
    memset(&s, 0, sizeof(s));
    s.h = heap;
    s.k = max > PPC_FLOW_HOSTS ? PPC_FLOW_HOSTS : max;
    s.before = talker_before;
    s.fl = fl;
    s.sort = sort == PPC_FS_PACKETS || sort == PPC_FS_RATE || sort == PPC_FS_RECENT ? sort : PPC_FS_BYTES;
    for (i = 0; i < PPC_FLOW_HOSTS; i++) {
        if (fl->talkers[i].used) {
            sel_push(&s, (uint16_t)i);
        }
    }
    sel_finish(&s);
    for (i = 0; i < s.m; i++) {
        const struct talker *t = &fl->talkers[s.h[i]];
        struct ppc_evt_flow_talker *o = &out[i];
        const struct name *nm = name_find(fl, t->v6, t->ip);

        memset(o, 0, sizeof(*o));
        ppc_format_addr(o->ip, sizeof(o->ip), t->ip, t->v6 ? 16u : 4u);
        o->flags = t->tflags;
        if (nm) {
            tcopy(o->name, sizeof(o->name), nm->text);
            o->flags |= PPC_FTK_NAMED;
        }
        o->bytes_out = t->bytes_out;
        o->bytes_in = t->bytes_in;
        o->pkts_out = t->pkts_out;
        o->pkts_in = t->pkts_in;
        o->flows = t->flows;
        o->peers = t->peers;
        o->rate_bps = t->rate_bps;
        o->first_us = t->first_ns / 1000u;
        o->last_us = t->last_ns / 1000u;
    }
    return s.m;
}

uint32_t ppc_flow_services(const struct ppc_flow *fl, struct ppc_evt_flow_svc *out, uint32_t max, uint32_t *total)
{
    uint8_t order[PPC_SVC_COUNT];
    uint64_t sum = 0;
    uint32_t seen = 0;
    uint32_t got;
    unsigned i;
    unsigned shift = 0;

    if (total) {
        *total = 0;
    }
    if (!fl) {
        return 0;
    }
    /* The services seen, by bytes, most first (ties: the lower service). */
    for (i = 0; i < PPC_SVC_COUNT; i++) {
        uint32_t at;

        if (!fl->svcs[i].flows) {
            continue;
        }
        sum += fl->svcs[i].bytes;
        at = seen++;
        while (at > 0 && fl->svcs[order[at - 1u]].bytes < fl->svcs[i].bytes) {
            order[at] = order[at - 1u];
            at--;
        }
        order[at] = (uint8_t)i;
    }
    if (total) {
        *total = seen;
    }
    if (!out) {
        return 0;
    }
    while (shift < 63u && (sum >> shift) > (0xffffffffffffffffull / 1000u)) {
        shift++;
    }
    got = seen < max ? seen : max;
    for (i = 0; i < got; i++) {
        const struct svc *v = &fl->svcs[order[i]];

        memset(&out[i], 0, sizeof(out[i]));
        out[i].service = order[i];
        out[i].bytes = v->bytes;
        out[i].packets = sat32(v->packets);
        out[i].flows = v->flows;
        out[i].permille = (uint16_t)(sum ? ((v->bytes >> shift) * 1000u) / (sum >> shift ? sum >> shift : 1u) : 0);
    }
    return got;
}
