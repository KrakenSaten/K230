/*
 * pocketpcap AIR: radiotap, 802.11 decode, pseudonyms and the nearby
 * tables (ppc_air.h; ADR-016 amendment 4).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_air.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

static const uint8_t zero6[6];

/* ---- radiotap ------------------------------------------------------------------------ */

/* Alignment and size of the radiotap fields 0..27 (radiotap.org, "defined
 * fields"). Field 28 (TLV) and anything past it end the walk. */
static const struct {
    uint8_t align;
    uint8_t size;
} rt_fields[28] = {
    { 8, 8 },  /*  0 TSFT */
    { 1, 1 },  /*  1 flags */
    { 1, 1 },  /*  2 rate */
    { 2, 4 },  /*  3 channel */
    { 1, 2 },  /*  4 FHSS */
    { 1, 1 },  /*  5 dBm antenna signal */
    { 1, 1 },  /*  6 dBm antenna noise */
    { 2, 2 },  /*  7 lock quality */
    { 2, 2 },  /*  8 TX attenuation */
    { 2, 2 },  /*  9 dB TX attenuation */
    { 1, 1 },  /* 10 dBm TX power */
    { 1, 1 },  /* 11 antenna */
    { 1, 1 },  /* 12 dB antenna signal */
    { 1, 1 },  /* 13 dB antenna noise */
    { 2, 2 },  /* 14 RX flags */
    { 2, 2 },  /* 15 TX flags */
    { 1, 1 },  /* 16 RTS retries */
    { 1, 1 },  /* 17 data retries */
    { 4, 8 },  /* 18 XChannel */
    { 1, 3 },  /* 19 MCS */
    { 4, 8 },  /* 20 A-MPDU status */
    { 2, 12 }, /* 21 VHT */
    { 8, 12 }, /* 22 timestamp */
    { 2, 12 }, /* 23 HE */
    { 2, 12 }, /* 24 HE-MU */
    { 2, 6 },  /* 25 HE-MU-other-user */
    { 1, 1 },  /* 26 0-length PSDU */
    { 2, 4 },  /* 27 L-SIG */
};

#define RT_WORDS_MAX 8u

int ppc_rtap_parse(const uint8_t *b, uint32_t n, struct ppc_rtap *rt)
{
    uint32_t present[RT_WORDS_MAX];
    uint32_t nw = 0;
    uint32_t pos;
    uint32_t w;
    int radiotap_ns = 1;

    memset(rt, 0, sizeof(*rt));
    if (!b || n < 8 || b[0] != 0) {
        return -1;
    }
    rt->len = le16(b + 2);
    if (rt->len < 8 || rt->len > n) {
        return -1;
    }
    /* The present words: each with bit 31 set is followed by another. */
    for (;;) {
        uint32_t at = 4 + 4 * nw;

        if (at + 4 > rt->len) {
            return -1;
        }
        present[nw] = le32(b + at);
        nw++;
        if (!(present[nw - 1] & 0x80000000u)) {
            break;
        }
        if (nw == RT_WORDS_MAX) {
            /* more words than this walk follows: where the fields begin is
             * not known (the words go on), so no field is read at all */
            rt->words = (uint8_t)nw;
            rt->present0 = present[0];
            rt->partial = 1;
            return 0;
        }
    }
    rt->words = (uint8_t)nw;
    rt->present0 = present[0];
    pos = 4 + 4 * nw;
    for (w = 0; w < nw; w++) {
        uint32_t bits = present[w];
        unsigned bit;

        if (!radiotap_ns) {
            rt->partial = 1; /* a vendor namespace: its fields' sizes are its own */
            break;
        }
        for (bit = 0; bit < 29; bit++) {
            uint32_t align;
            uint32_t size;
            const uint8_t *p;

            if (!(bits & (1u << bit))) {
                continue;
            }
            if (bit >= 28) {
                rt->partial = 1;
                return 0;
            }
            align = rt_fields[bit].align;
            size = rt_fields[bit].size;
            pos = (pos + align - 1) & ~(align - 1);
            if (pos + size > rt->len) {
                rt->partial = 1;
                return 0;
            }
            p = b + pos;
            if (w == 0) {
                switch (bit) {
                case 0:
                    rt->has_tsft = 1;
                    rt->tsft = le64(p);
                    break;
                case 1:
                    rt->has_flags = 1;
                    rt->flags = p[0];
                    rt->flags_off = (uint16_t)pos;
                    break;
                case 2:
                    rt->has_rate = 1;
                    rt->rate = p[0];
                    break;
                case 3:
                    rt->has_chan = 1;
                    rt->freq = le16(p);
                    rt->chan_flags = le16(p + 2);
                    break;
                case 5:
                    rt->has_signal = 1;
                    rt->signal = (int8_t)p[0];
                    break;
                case 19:
                    rt->has_mcs = 1;
                    rt->mcs_known = p[0];
                    rt->mcs_flags = p[1];
                    rt->mcs_index = p[2];
                    break;
                case 21:
                    rt->has_vht = 1;
                    rt->vht_known = le16(p);
                    rt->vht_flags = p[2];
                    rt->vht_bw = p[3];
                    rt->vht_mcs = (uint8_t)(p[4] >> 4);
                    rt->vht_nss = (uint8_t)(p[4] & 0x0f);
                    break;
                default:
                    break;
                }
            } else if (bit == 5 && rt->chains < 4) {
                /* a later radiotap-namespace word: one antenna's signal */
                rt->chain_signal[rt->chains++] = (int8_t)p[0];
            }
            pos += size;
        }
        if (bits & (1u << 29)) {
            radiotap_ns = 1; /* the next word starts the radiotap namespace again, at bit 0 */
        } else if (bits & (1u << 30)) {
            radiotap_ns = 0;
        } else if ((bits & 0x80000000u) && w + 1 < nw && present[w + 1] & 0x1fffffffu) {
            /* the radiotap namespace's bits 32 and up: no defined field is
             * there that this walk knows the size of */
            rt->partial = 1;
            break;
        }
    }
    return 0;
}

/* ---- pseudonyms ---------------------------------------------------------------------- */

#define ROTL(x, b) (uint64_t)(((x) << (b)) | ((x) >> (64 - (b))))
#define SIPROUND                                                                                                  \
    do {                                                                                                          \
        v0 += v1;                                                                                                 \
        v1 = ROTL(v1, 13);                                                                                        \
        v1 ^= v0;                                                                                                 \
        v0 = ROTL(v0, 32);                                                                                        \
        v2 += v3;                                                                                                 \
        v3 = ROTL(v3, 16);                                                                                        \
        v3 ^= v2;                                                                                                 \
        v0 += v3;                                                                                                 \
        v3 = ROTL(v3, 21);                                                                                        \
        v3 ^= v0;                                                                                                 \
        v2 += v1;                                                                                                 \
        v1 = ROTL(v1, 17);                                                                                        \
        v1 ^= v2;                                                                                                 \
        v2 = ROTL(v2, 32);                                                                                        \
    } while (0)

/* SipHash-2-4 (Aumasson and Bernstein, 2012), as its reference describes it. */
uint64_t ppc_siphash24(const uint8_t key[PPC_AIR_KEY], const uint8_t *in, size_t n)
{
    uint64_t k0 = le64(key);
    uint64_t k1 = le64(key + 8);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;
    uint64_t b = (uint64_t)n << 56;
    size_t i;
    size_t full = n - n % 8;

    for (i = 0; i < full; i += 8) {
        uint64_t m = le64(in + i);

        v3 ^= m;
        SIPROUND;
        SIPROUND;
        v0 ^= m;
    }
    for (i = 0; i < n % 8; i++) {
        b |= (uint64_t)in[full + i] << (8 * i);
    }
    v3 ^= b;
    SIPROUND;
    SIPROUND;
    v0 ^= b;
    v2 ^= 0xff;
    SIPROUND;
    SIPROUND;
    SIPROUND;
    SIPROUND;
    return v0 ^ v1 ^ v2 ^ v3;
}

void ppc_air_pseudonym(const uint8_t key[PPC_AIR_KEY], const uint8_t mac[6], uint8_t out[6])
{
    uint64_t h = ppc_siphash24(key, mac, 6);
    int i;

    out[0] = PPC_AIR_PSEUDO_OCTET;
    for (i = 1; i < 6; i++) {
        out[i] = (uint8_t)(h >> (8 * (i - 1)));
    }
}

int ppc_air_is_pseudo(const uint8_t m[6])
{
    return m[0] == PPC_AIR_PSEUDO_OCTET;
}

/* A network name's pseudonym: SipHash-2-4 under the session key of a tag,
 * a block number and the name (the tag keeps it apart from an address's
 * hash, which is of 6 bytes alone), 12 letters of 5 bits per block. */
void ppc_air_ssid_pseudonym(const uint8_t key[PPC_AIR_KEY], const uint8_t *ssid, unsigned n, uint8_t *out)
{
    static const char abc[] = "abcdefghijklmnopqrstuvwxyz234567";
    uint8_t in[2 + PPC_AIR_SSID];
    uint64_t h = 0;
    unsigned i;

    if (n > PPC_AIR_SSID) {
        n = PPC_AIR_SSID;
    }
    in[0] = 0xa1; /* "a network name" */
    memcpy(in + 2, ssid, n);
    for (i = 0; i < n; i++) {
        if (i % 12u == 0) {
            in[1] = (uint8_t)(i / 12u);
            h = ppc_siphash24(key, in, 2u + n);
        }
        out[i] = (uint8_t)abc[h & 31u];
        h >>= 5;
    }
}

/* ---- channels ------------------------------------------------------------------------ */

unsigned ppc_air_freq_chan(unsigned f)
{
    if (f == 2484) {
        return 14;
    }
    if (f >= 2412 && f <= 2472 && (f - 2407) % 5 == 0) {
        return (f - 2407) / 5;
    }
    if (f >= 5160 && f <= 5885 && f % 5 == 0) {
        return (f - 5000) / 5;
    }
    if (f >= 4910 && f <= 4980 && f % 5 == 0) {
        return (f - 4000) / 5;
    }
    if (f >= 5955 && f <= 7115 && (f - 5950) % 5 == 0) {
        return (f - 5950) / 5;
    }
    return 0;
}

unsigned ppc_air_chan_freq(unsigned c)
{
    if (c >= 1 && c <= 13) {
        return 2407 + 5 * c;
    }
    if (c == 14) {
        return 2484;
    }
    if (c >= 32 && c <= 177) {
        return 5000 + 5 * c;
    }
    return 0;
}

/* ---- the tables ---------------------------------------------------------------------- */

#define BSS_SLOTS (2u * PPC_AIR_BSS)
#define STA_SLOTS (2u * PPC_AIR_STA)

static uint32_t mac_hash(const uint8_t m[6])
{
    uint32_t h = 2166136261u;
    int i;

    for (i = 0; i < 6; i++) {
        h = (h ^ m[i]) * 16777619u;
    }
    return h;
}

int ppc_air_init(struct ppc_air *a)
{
    size_t bss = sizeof(struct ppc_air_bss) * PPC_AIR_BSS;
    size_t sta = sizeof(struct ppc_air_sta) * PPC_AIR_STA;
    size_t slots = sizeof(uint16_t) * (BSS_SLOTS + STA_SLOTS);
    uint8_t *m;

    memset(a, 0, sizeof(*a));
    m = calloc(1, bss + sta + slots);
    if (!m) {
        return -1;
    }
    a->mem = m;
    a->bss = (struct ppc_air_bss *)(void *)m;
    a->sta = (struct ppc_air_sta *)(void *)(m + bss);
    a->bss_slot = (uint16_t *)(void *)(m + bss + sta);
    a->sta_slot = a->bss_slot + BSS_SLOTS;
    return 0;
}

void ppc_air_free(struct ppc_air *a)
{
    free(a->mem);
    memset(a, 0, sizeof(*a));
}

void ppc_air_set_key(struct ppc_air *a, const uint8_t key[PPC_AIR_KEY])
{
    memcpy(a->key, key, PPC_AIR_KEY);
}

void ppc_air_listen(struct ppc_air *a, ppc_air_said_fn fn, void *ctx)
{
    a->said = fn;
    a->said_ctx = ctx;
}

void ppc_air_blind(struct ppc_air *a)
{
    a->blind = 1;
}

void ppc_air_set_full(struct ppc_air *a, int full)
{
    a->full = full ? 1u : 0u;
}

/* The slot of mac in an index of n slots (a power of two): where it is, or
 * the empty slot where it would go. -1 when the index is full and it is not
 * there (never, at most half full). */
static int slot_of(const uint16_t *slots, uint32_t n, const uint8_t m[6], const void *entries, size_t entry_size)
{
    uint32_t i = mac_hash(m) & (n - 1);
    uint32_t k;

    for (k = 0; k < n; k++, i = (i + 1) & (n - 1)) {
        const uint8_t *e;

        if (!slots[i]) {
            return (int)i;
        }
        e = (const uint8_t *)entries + (size_t)(slots[i] - 1) * entry_size;
        if (memcmp(e, m, 6) == 0) { /* both entries begin with their address */
            return (int)i;
        }
    }
    return -1;
}

const struct ppc_air_bss *ppc_air_find_bss(const struct ppc_air *a, const uint8_t bssid[6])
{
    int s;

    if (!a || !a->mem) {
        return NULL;
    }
    s = slot_of(a->bss_slot, BSS_SLOTS, bssid, a->bss, sizeof(struct ppc_air_bss));
    return s >= 0 && a->bss_slot[s] ? &a->bss[a->bss_slot[s] - 1] : NULL;
}

static struct ppc_air_bss *bss_get(struct ppc_air *a, const uint8_t bssid[6], int *created)
{
    int s = slot_of(a->bss_slot, BSS_SLOTS, bssid, a->bss, sizeof(struct ppc_air_bss));
    struct ppc_air_bss *e;

    *created = 0;
    if (s < 0) {
        return NULL;
    }
    if (a->bss_slot[s]) {
        return &a->bss[a->bss_slot[s] - 1];
    }
    if (a->nbss >= PPC_AIR_BSS) {
        a->t.bss_unlisted++;
        return NULL;
    }
    e = &a->bss[a->nbss];
    memset(e, 0, sizeof(*e));
    memcpy(e->bssid, bssid, 6);
    e->used = 1;
    e->rssi_min = 127;
    e->rssi_max = -128;
    a->bss_slot[s] = (uint16_t)(++a->nbss);
    *created = 1;
    return e;
}

static struct ppc_air_sta *sta_get(struct ppc_air *a, const uint8_t mac[6], int *created)
{
    int s = slot_of(a->sta_slot, STA_SLOTS, mac, a->sta, sizeof(struct ppc_air_sta));
    struct ppc_air_sta *e;

    *created = 0;
    if (s < 0) {
        return NULL;
    }
    if (a->sta_slot[s]) {
        return &a->sta[a->sta_slot[s] - 1];
    }
    if (a->nsta >= PPC_AIR_STA) {
        a->t.sta_unlisted++;
        return NULL;
    }
    e = &a->sta[a->nsta];
    memset(e, 0, sizeof(*e));
    memcpy(e->mac, mac, 6);
    e->used = 1;
    e->rssi_min = 127;
    e->rssi_max = -128;
    a->sta_slot[s] = (uint16_t)(++a->nsta);
    *created = 1;
    return e;
}

static struct ppc_air_chan *chan_get(struct ppc_air *a, unsigned freq)
{
    unsigned i;

    if (!freq) {
        return NULL;
    }
    for (i = 0; i < PPC_AIR_CHANS; i++) {
        if (a->chans[i].used && a->chans[i].freq == freq) {
            return &a->chans[i];
        }
    }
    for (i = 0; i < PPC_AIR_CHANS; i++) {
        if (!a->chans[i].used) {
            memset(&a->chans[i], 0, sizeof(a->chans[i]));
            a->chans[i].used = 1;
            a->chans[i].freq = (uint16_t)freq;
            a->chans[i].rssi_max = -128;
            return &a->chans[i];
        }
    }
    return NULL;
}

void ppc_air_tuned(struct ppc_air *a, unsigned prev_freq, uint64_t dwell_ms, unsigned freq)
{
    struct ppc_air_chan *c = chan_get(a, prev_freq);
    unsigned i;

    if (c) {
        c->dwell_ms += dwell_ms;
        /* HEARD, by whole visits (rule 112): an access point is counted from
         * the visit after the one it was first heard in, since that one was
         * chosen by hearing it; not while frames pass unread, nor once it
         * has been silent for a while (silence is no finding, rule 111). */
        for (i = 0; i < a->nbss; i++) {
            struct ppc_air_bss *b = &a->bss[i];

            if (!b->own_chan || b->own_chan != ppc_air_freq_chan(prev_freq)) {
                continue;
            }
            if (b->counting && b->bint && !a->unseen && !a->visit_unseen &&
                a->last_us - b->last_us < PPC_AIR_RECENT_US) {
                b->heard += b->visit;
                b->exp_milli += dwell_ms * 1000000u / (b->bint * 1024u);
            }
            b->counting = 1;
            b->visit = 0;
        }
        a->visit_unseen = a->unseen;
    }
    if (freq != a->t.cur_freq && a->t.cur_freq) {
        a->t.hops++;
    }
    a->t.cur_freq = freq;
    chan_get(a, freq); /* listed from the moment it is listened to */
}

void ppc_air_totals(const struct ppc_air *a, struct ppc_air_totals *t)
{
    unsigned i;

    *t = a->t;
    t->bss = a->nbss;
    t->sta = a->nsta;
    t->chans = 0;
    for (i = 0; i < PPC_AIR_CHANS; i++) {
        t->chans += a->chans[i].used;
    }
}

void ppc_air_unseen(struct ppc_air *a, int on)
{
    a->unseen = on ? 1u : 0u;
    a->visit_unseen = 1;
}

uint32_t ppc_air_due(const struct ppc_air_bss *b)
{
    uint64_t due = (b->exp_milli + 500u) / 1000u;

    return due > UINT32_MAX ? UINT32_MAX : (uint32_t)due;
}

int ppc_air_chan_load(const struct ppc_air *a, unsigned chan, unsigned *n)
{
    uint32_t have[256];
    unsigned total = 0;
    unsigned upto = 0;
    unsigned i;

    memset(have, 0, sizeof(have));
    for (i = 0; i < a->nbss; i++) {
        const struct ppc_air_bss *b = &a->bss[i];

        if (b->has_load && b->chan == chan && a->last_us - b->last_us < PPC_AIR_RECENT_US) {
            have[b->load]++;
            total++;
        }
    }
    *n = total;
    for (i = 0; i < 256 && total; i++) {
        upto += have[i];
        if (2u * upto >= total) {
            return (int)i;
        }
    }
    return -1;
}

static unsigned sec_group(unsigned s)
{
    switch (s) {
    case PPC_AIR_SEC_OPEN:
    case PPC_AIR_SEC_OWE:
        return 1;
    case PPC_AIR_SEC_WEP:
        return 2;
    case PPC_AIR_SEC_WPA:
    case PPC_AIR_SEC_WPA2:
    case PPC_AIR_SEC_WPA3:
    case PPC_AIR_SEC_WPA23:
        return 3;
    case PPC_AIR_SEC_ENT:
        return 4;
    default:
        return 0;
    }
}

int ppc_air_sec_differ(unsigned a, unsigned b)
{
    return sec_group(a) && sec_group(b) && sec_group(a) != sec_group(b);
}

const char *ppc_air_fact_id(unsigned kind)
{
    static const char *const n[PPC_AFK_COUNT] = { "none", "same_name_other_security", "changed_channel",
                                                  "changed_security", "answers_for_several_names" };

    return kind < PPC_AFK_COUNT ? n[kind] : "unknown";
}

/* ---- the decoder --------------------------------------------------------------------- */

/* Where a frame's addresses are, and which of them is its BSSID. */
struct hdr {
    uint32_t hl;       /* the MAC header's length */
    int addr[4];       /* offsets of addr1..addr4, -1 absent */
    int bssid;         /* the offset of the BSSID among them, -1 none */
    int ta;            /* the transmitter's, -1 none */
    int ra;            /* the receiver's */
    int seq;           /* the sequence control's, -1 none */
};

static void header_of(unsigned type, unsigned sub, unsigned fl, struct hdr *h)
{
    int i;

    for (i = 0; i < 4; i++) {
        h->addr[i] = -1;
    }
    h->bssid = h->ta = h->seq = -1;
    h->ra = 4;
    h->addr[0] = 4;
    switch (type) {
    case PPC_AIR_T_MGMT:
        h->hl = 24 + ((fl & 0x80) ? 4u : 0u); /* +HTC with the order bit */
        h->addr[1] = 10;
        h->addr[2] = 16;
        h->ta = 10;
        h->bssid = 16;
        h->seq = 22;
        break;
    case PPC_AIR_T_CTRL:
        switch (sub) {
        case 12: /* CTS */
        case 13: /* ACK */
            h->hl = 10;
            break;
        case 7: /* control wrapper: RA, then the carried frame's fields
                 * (wrapper_of places them, from the carried frame control) */
            h->hl = 10;
            break;
        case 10: /* PS-poll: addr1 is the BSSID */
            h->hl = 16;
            h->addr[1] = 10;
            h->ta = 10;
            h->bssid = 4;
            break;
        case 14: /* CF-End */
        case 15:
            h->hl = 16;
            h->addr[1] = 10;
            h->bssid = 10;
            break;
        default: /* RTS, BAR, BA, beamforming report poll, NDP announcement */
            h->hl = 16;
            h->addr[1] = 10;
            h->ta = 10;
            break;
        }
        break;
    case PPC_AIR_T_DATA: {
        unsigned ds = fl & 0x03u;

        h->hl = 24;
        h->addr[1] = 10;
        h->addr[2] = 16;
        h->ta = 10;
        h->seq = 22;
        if (ds == 3) {
            h->addr[3] = 24;
            h->hl += 6;
        }
        if (sub & 0x08u) { /* QoS */
            h->hl += 2;
            if (fl & 0x80u) {
                h->hl += 4; /* +HTC */
            }
        }
        h->bssid = ds == 0 ? 16 : ds == 1 ? 4 : ds == 2 ? 10 : -1;
        break;
    }
    default:
        h->hl = 10;
        break;
    }
}

/* A control wrapper (control subtype 7) carries another control frame:
 * after its own frame control, duration and RA come the carried frame's
 * control (2) and an HT control (4), then the carried frame's fields after
 * its own Address 1. For a carried frame with a second address (RTS, BAR,
 * BA, PS-Poll, beamforming report poll, NDP announcement: its TA; CF-End:
 * the BSSID) that address is at offset 16, and the header is 22 bytes.
 * Without this the carried TA would be kept as sent (rule 24). */
static void wrapper_of(const uint8_t *f, uint32_t fl, struct hdr *h)
{
    unsigned ctype;
    unsigned csub;

    if (fl < 12) {
        return;
    }
    ctype = (f[10] >> 2) & 0x03u;
    csub = (f[10] >> 4) & 0x0fu;
    h->hl = 16;
    if (ctype != PPC_AIR_T_CTRL || csub == 12 || csub == 13 || csub == 7) {
        return; /* CTS, ACK, or nothing this knows: no second address */
    }
    h->hl = 22;
    h->addr[1] = 16;
    if (csub == 14 || csub == 15) {
        h->bssid = 16;
    } else {
        h->ta = 16;
    }
}

static int is_group(const uint8_t *m)
{
    return m[0] & 0x01u;
}

/* 1 when the address names an access point in this frame: its own BSSID
 * (rule 24). An address that has beaconed is not exempt by that alone: a
 * beacon is anyone's to send, so one forged with a station's address as
 * BSSID would otherwise keep that station's address as sent in all its
 * frames (the 2026-12-01 review). The cost: an access point's address in
 * a control frame, which has no BSSID field, is pseudonymised. */
static int is_ap(const uint8_t *m, const uint8_t *frame_bssid)
{
    return frame_bssid && memcmp(m, frame_bssid, 6) == 0 && memcmp(m, zero6, 6) != 0;
}

static unsigned air_class(unsigned type, unsigned sub, unsigned fl)
{
    switch (type) {
    case PPC_AIR_T_MGMT:
        if (sub == PPC_AIR_ST_BEACON) {
            return PPC_AC_BEACON;
        }
        if (sub == PPC_AIR_ST_PROBE_REQ || sub == PPC_AIR_ST_PROBE_RESP) {
            return PPC_AC_PROBE;
        }
        if (sub == PPC_AIR_ST_DEAUTH || sub == PPC_AIR_ST_DISASSOC) {
            return PPC_AC_LEAVE;
        }
        return PPC_AC_MGMT;
    case PPC_AIR_T_CTRL:
        return PPC_AC_CTRL;
    case PPC_AIR_T_DATA:
        return (fl & 0x40u) ? PPC_AC_PROTECTED : PPC_AC_DATA;
    default:
        return PPC_AC_OTHER;
    }
}

/* What a beacon's or probe response's IEs say. */
struct ies {
    uint8_t ssid_present, ssid_len;
    const uint8_t *ssid;
    uint8_t ds_chan;
    uint8_t ht_chan; /* HT operation's primary channel: what 5 GHz says instead of a DS set */
    uint8_t rsn, wpa, ht, vht;
    uint8_t cut;     /* the elements do not end where the frame ends */
    uint8_t has_load, load; /* BSS load: channel use, of 255 */
    uint16_t load_sta;
    uint8_t akm_psk, akm_sae, akm_8021x, akm_owe;
};

static void rsn_akms(const uint8_t *p, uint32_t len, struct ies *ie)
{
    uint32_t o = 2 + 4; /* version, group cipher */
    uint32_t n;
    uint32_t i;

    if (len < o + 2) {
        return;
    }
    n = le16(p + o);
    o += 2;
    if (n > 32 || o + 4 * n + 2 > len) {
        return;
    }
    o += 4 * n;
    n = le16(p + o);
    o += 2;
    for (i = 0; i < n && i < 32 && o + 4 <= len; i++, o += 4) {
        if (p[o] != 0x00 || p[o + 1] != 0x0f || p[o + 2] != 0xac) {
            continue;
        }
        switch (p[o + 3]) {
        case 1:
        case 3:
        case 5:
        case 12:
        case 13:
            ie->akm_8021x = 1;
            break;
        case 2:
        case 4:
        case 6:
            ie->akm_psk = 1;
            break;
        case 8:
        case 9:
        case 24:
        case 25:
            ie->akm_sae = 1;
            break;
        case 18:
            ie->akm_owe = 1;
            break;
        default:
            break;
        }
    }
}

static void walk_ies(const uint8_t *p, uint32_t len, struct ies *ie)
{
    uint32_t o = 0;
    unsigned k;

    memset(ie, 0, sizeof(*ie));
    for (k = 0; k < 256 && o + 2 <= len; k++) {
        uint8_t id = p[o];
        uint8_t l = p[o + 1];
        const uint8_t *v = p + o + 2;

        if (o + 2 + l > len) {
            break;
        }
        switch (id) {
        case 0:
            if (!ie->ssid_present && l <= PPC_AIR_SSID) {
                ie->ssid_present = 1;
                ie->ssid_len = l;
                ie->ssid = v;
            }
            break;
        case 3:
            if (l >= 1) {
                ie->ds_chan = v[0];
            }
            break;
        case 11:
            if (l >= 3) {
                ie->has_load = 1;
                ie->load_sta = (uint16_t)le16(v);
                ie->load = v[2];
            }
            break;
        case 45:
            ie->ht = 1;
            break;
        case 61:
            if (l >= 1) {
                ie->ht_chan = v[0];
            }
            break;
        case 191:
            ie->vht = 1;
            break;
        case 48:
            ie->rsn = 1;
            rsn_akms(v, l, ie);
            break;
        case 221:
            if (l >= 4 && v[0] == 0x00 && v[1] == 0x50 && v[2] == 0xf2 && v[3] == 1) {
                ie->wpa = 1;
            }
            break;
        default:
            break;
        }
        o += 2u + l;
    }
    ie->cut = o != len;
}

static unsigned security_of(const struct ies *ie, unsigned capability)
{
    if (ie->rsn) {
        if (ie->akm_owe && !ie->akm_psk && !ie->akm_sae && !ie->akm_8021x) {
            return PPC_AIR_SEC_OWE;
        }
        if (ie->akm_sae && ie->akm_psk) {
            return PPC_AIR_SEC_WPA23;
        }
        if (ie->akm_sae) {
            return PPC_AIR_SEC_WPA3;
        }
        if (ie->akm_psk) {
            return PPC_AIR_SEC_WPA2;
        }
        if (ie->akm_8021x) {
            return PPC_AIR_SEC_ENT;
        }
        return PPC_AIR_SEC_WPA2;
    }
    if (ie->wpa) {
        return PPC_AIR_SEC_WPA;
    }
    return (capability & 0x0010u) ? PPC_AIR_SEC_WEP : PPC_AIR_SEC_OPEN;
}

static int ssid_hidden(const uint8_t *s, unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++) {
        if (s[i]) {
            return 0;
        }
    }
    return 1;
}

/* Rule 25 under HEADERS: the fixed fields of a management body, the part
 * kept of every subtype (before any element). An encrypted body (a
 * protected deauthentication, disassociation or action frame) keeps none. */
static uint32_t mgmt_fixed(unsigned sub, unsigned fcfl)
{
    if (fcfl & 0x40u) {
        return 0;
    }
    switch (sub) {
    case PPC_AIR_ST_ASSOC_REQ:
    case PPC_AIR_ST_REASSOC_REQ: /* capability, listen interval; not the previous access point */
        return 4;
    case PPC_AIR_ST_ASSOC_RESP:
    case PPC_AIR_ST_REASSOC_RESP: /* capability, status, association id */
        return 6;
    case PPC_AIR_ST_BEACON:
    case PPC_AIR_ST_PROBE_RESP: /* timestamp, interval, capability; the elements follow */
        return 12;
    case PPC_AIR_ST_AUTH: /* algorithm, sequence, status */
        return 6;
    case PPC_AIR_ST_DEAUTH:
    case PPC_AIR_ST_DISASSOC: /* reason */
        return 2;
    case PPC_AIR_ST_ACTION: /* category and action code */
    case PPC_AIR_ST_ACTION_NOACK:
        return 2;
    default: /* probe request (the names searched for), ATIM, timing advertisement */
        return 0;
    }
}

/* 1 when an element of a beacon or probe response is kept under HEADERS:
 * the ones that describe the network and carry no station's address or
 * name. Everything else, vendor elements but WPA and WMM included, is cut. */
static int ie_kept(const uint8_t *e, uint8_t l)
{
    switch (e[0]) {
    case 0:   /* SSID */
    case 1:   /* supported rates */
    case 3:   /* DS parameter set: the channel */
    case 5:   /* TIM */
    case 7:   /* country */
    case 11:  /* BSS load */
    case 32:  /* power constraint */
    case 35:  /* TPC report */
    case 37:  /* channel switch announcement */
    case 42:  /* ERP */
    case 45:  /* HT capabilities */
    case 48:  /* RSN */
    case 50:  /* extended supported rates */
    case 54:  /* mobility domain */
    case 61:  /* HT operation */
    case 70:  /* RM enabled capabilities */
    case 74:  /* overlapping BSS scan parameters */
    case 127: /* extended capabilities */
    case 191: /* VHT capabilities */
    case 192: /* VHT operation */
    case 195: /* transmit power envelope */
        return 1;
    case 221: /* vendor: WPA (00:50:f2 type 1) and WMM (type 2) only */
        return l >= 4 && e[2] == 0x00 && e[3] == 0x50 && e[4] == 0xf2 && (e[5] == 1 || e[5] == 2);
    case 255: /* extension: HE and EHT capabilities and operation, MU EDCA, spatial reuse, HE 6 GHz */
        return l >= 1 && (e[2] == 35 || e[2] == 36 || e[2] == 38 || e[2] == 39 || e[2] == 59 || e[2] == 106 ||
                          e[2] == 108);
    default:
        return 0;
    }
}

/* Keep only the listed elements of p[0..len), moved together in place; a
 * last element cut by the capture is dropped. Returns the length kept. */
static uint32_t ies_minimise(uint8_t *p, uint32_t len)
{
    uint32_t o = 0;
    uint32_t w = 0;
    unsigned k;

    for (k = 0; k < 256 && o + 2 <= len; k++) {
        uint8_t l = p[o + 1];

        if (o + 2u + l > len) {
            break;
        }
        if (ie_kept(p + o, l)) {
            memmove(p + w, p + o, 2u + l);
            w += 2u + l;
        }
        o += 2u + l;
    }
    return w;
}

/* The scratch a decode without tables uses (the decode command, the bench,
 * the tests): one thread. */
static uint8_t scratch_frame[PPC_AIR_FRAME_MAX + PPC_AIR_RTAP_MAX];

void ppc_air_decode(struct ppc_air *a, const uint8_t *data, uint32_t cap_len, uint32_t wire_len,
                    struct ppc_record *r, struct ppc_air_frame *out)
{
    static const uint8_t no_key[PPC_AIR_KEY];
    const uint8_t *key = a ? a->key : no_key;
    uint8_t *cp = a ? a->frame : scratch_frame;
    struct ppc_rtap rt;
    struct hdr h;
    uint32_t fl;   /* frame bytes captured, without the FCS */
    uint32_t wl;   /* frame bytes on the wire, without the FCS */
    uint32_t keep;
    uint8_t *f;
    unsigned type;
    unsigned sub;
    unsigned fcfl;
    uint8_t bssid[6];
    int has_bssid = 0;
    uint8_t bw;        /* this address is a bandwidth signalling TA */
    int bw_ta = 0;     /* the TA was one, and is now a pseudonym */
    int i;
    uint32_t rate = 0;
    int8_t rssi = 0;

    memset(r, 0, sizeof(*r));
    memset(out, 0, sizeof(*out));
    r->flags = PPC_F_AIR;
    r->info = PPC_INFO_AIR;
    r->cls = PPC_AC_OTHER;
    r->l3 = PPC_L3_NONE;
    r->wire_len = wire_len;
    out->bytes = cp;
    if (ppc_rtap_parse(data, cap_len, &rt) != 0) {
        /* No radiotap to stand on: the 802.11 header cannot be found, so
         * nothing of the frame is stored (its addresses could not be
         * pseudonymised). */
        r->flags |= PPC_F_MALFORMED;
        return;
    }
    if (rt.len > PPC_AIR_RTAP_MAX) {
        r->flags |= PPC_F_MALFORMED; /* longer than the copy holds: nothing stored, as above */
        return;
    }
    fl = cap_len - rt.len;
    wl = wire_len >= rt.len ? wire_len - rt.len : fl;
    if (rt.has_flags && (rt.flags & PPC_RT_F_FCS)) {
        r->b |= PPC_AIRF_FCS;
        wl = wl >= 4 ? wl - 4 : 0;
        if (cap_len >= wire_len && fl >= 4) {
            fl -= 4; /* the FCS was captured: it is not stored */
        } else if (fl > wl) {
            fl = wl;
        }
    }
    if (rt.has_flags && (rt.flags & PPC_RT_F_BADFCS)) {
        r->b |= PPC_AIRF_BAD_FCS;
    }
    if (rt.partial) {
        r->b |= PPC_AIRF_RT_PARTIAL;
    }
    if (fl > PPC_AIR_FRAME_MAX) {
        fl = PPC_AIR_FRAME_MAX;
        r->flags |= PPC_F_TRUNCATED;
    } else if (cap_len < wire_len) {
        r->flags |= PPC_F_TRUNCATED;
    }
    r->wire_len = wl;
    /* The copy: radiotap as received, with the FCS flag cleared (the FCS is
     * not in the copy), then the frame. */
    memcpy(cp, data, rt.len);
    if (rt.has_flags && (r->b & PPC_AIRF_FCS)) {
        cp[rt.flags_off] = (uint8_t)(cp[rt.flags_off] & ~PPC_RT_F_FCS);
    }
    f = cp + rt.len;
    memcpy(f, data + rt.len, fl);
    out->len = rt.len + fl;
    keep = rt.len + fl;
    /* the radio's facts */
    if (rt.has_chan) {
        r->sport = rt.freq;
    }
    if (rt.has_signal) {
        rssi = rt.signal;
    } else if (rt.chains) {
        rssi = rt.chain_signal[0];
        for (i = 1; i < rt.chains; i++) {
            if (rt.chain_signal[i] > rssi) {
                rssi = rt.chain_signal[i];
            }
        }
    }
    if (rt.has_vht) {
        rate = PPC_AIR_RATE_VHT | (rt.vht_mcs & 0x0fu) | (uint32_t)(rt.vht_nss & 0x07u) << 4;
    } else if (rt.has_mcs) {
        rate = PPC_AIR_RATE_MCS | (rt.mcs_index & 0x7fu);
    } else if (rt.has_rate) {
        rate = rt.rate;
    }
    r->a = (uint32_t)(uint8_t)rssi << 24 | (uint32_t)(ppc_air_freq_chan(rt.freq) & 0xffu) << 16 | (rate & 0xffffu);
    if (fl < 10) {
        r->flags |= PPC_F_MALFORMED;
        /* nothing of the frame's addresses can be shown: store radiotap only */
        out->len = rt.len;
        out->keep_headers = rt.len;
        return;
    }
    type = (f[0] >> 2) & 0x03u;
    sub = (f[0] >> 4) & 0x0fu;
    fcfl = f[1];
    r->app = (uint8_t)(type << 4 | sub);
    r->tcp_flags = (uint8_t)fcfl;
    if (fcfl & 0x40u) {
        r->b |= PPC_AIRF_PROTECTED;
    }
    if (fcfl & 0x08u) {
        r->b |= PPC_AIRF_RETRY;
    }
    if ((f[0] & 0x03u) != 0) {
        /* protocol version other than 0: not a frame this knows */
        r->flags |= PPC_F_MALFORMED;
        out->len = rt.len;
        out->keep_headers = rt.len;
        return;
    }
    r->cls = (uint8_t)air_class(type, sub, fcfl);
    header_of(type, sub, fcfl, &h);
    if (type == PPC_AIR_T_CTRL && sub == 7) {
        wrapper_of(f, fl, &h);
    }
    if (h.bssid >= 0 && (uint32_t)h.bssid + 6 <= fl) {
        memcpy(bssid, f + h.bssid, 6);
        has_bssid = !is_group(bssid) && memcmp(bssid, zero6, 6) != 0;
    }
    /* Rule 24: every unicast address that is not an access point becomes
     * its pseudonym, in the copy, before anything else reads it. An address
     * cut off by the capture is removed with the rest of the header. */
    for (i = 0; i < 4; i++) {
        uint8_t *m;

        if (h.addr[i] < 0) {
            continue;
        }
        if ((uint32_t)h.addr[i] + 6 > fl) {
            /* the capture ends inside an address: keep nothing past the last
             * whole one */
            fl = (uint32_t)h.addr[i];
            out->len = rt.len + fl;
            keep = rt.len + fl;
            r->flags |= PPC_F_MALFORMED;
            break;
        }
        m = f + h.addr[i];
        bw = 0;
        if (type == PPC_AIR_T_CTRL && h.addr[i] == h.ta && is_group(m)) {
            /* A control frame's TA with the group bit set is a bandwidth
             * signalling TA (VHT and later): an individual address with
             * that bit set, never a group. It is the station's own address
             * but for one bit, so it is judged, and pseudonymised, without
             * it, and the bit is set again on the pseudonym. */
            bw = 1;
            m[0] &= (uint8_t)~0x01u;
        }
        if (is_group(m) || is_ap(m, has_bssid ? bssid : NULL)) {
            m[0] |= (uint8_t)bw;
            continue;
        }
        if (h.addr[i] == h.ta && (m[0] & 0x02u)) {
            r->b |= PPC_AIRF_TA_RANDOM;
        }
        ppc_air_pseudonym(key, m, m);
        if (bw) {
            bw_ta = 1;
            m[0] |= 0x01u;
        }
        if (h.addr[i] == h.ta) {
            r->b |= PPC_AIRF_TA_PSEUDO;
        }
        if (h.addr[i] == h.ra) {
            r->b |= PPC_AIRF_RA_PSEUDO;
        }
    }
    if (fl >= 10) {
        memcpy(r->dst, f + 4, 6);
        memcpy(r->dmac, r->dst, 6); /* the filter's `mac` (EVIDENCE OUT): the receiver, as stored */
    }
    if (h.ta >= 0 && (uint32_t)h.ta + 6 <= fl) {
        memcpy(r->src, f + h.ta, 6);
        if (bw_ta) {
            r->src[0] &= (uint8_t)~0x01u; /* the station's pseudonym, as its other frames have it */
        }
        memcpy(r->smac, r->src, 6); /* the transmitter, as stored */
        if (has_bssid && memcmp(f + h.ta, bssid, 6) == 0) {
            r->b |= PPC_AIRF_TA_AP; /* the only address kept as sent (is_ap) */
        }
    }
    if (has_bssid) {
        memcpy(r->src + 8, bssid, 6);
        r->src[14] = 1;
    }
    if (h.seq >= 0 && (uint32_t)h.seq + 2 <= fl) {
        r->dport = (uint16_t)(le16(f + h.seq) >> 4);
    }
    if (h.hl > fl) {
        r->flags |= PPC_F_MALFORMED;
        out->keep_headers = keep;
        return;
    }
    /* the body's facts */
    if (type == PPC_AIR_T_MGMT) {
        const uint8_t *body = f + h.hl;
        uint32_t bl = fl - h.hl;

        switch (sub) {
        case PPC_AIR_ST_BEACON:
        case PPC_AIR_ST_PROBE_RESP:
            if (bl >= 12) {
                struct ies ie;

                walk_ies(body + 12, bl - 12, &ie);
                r->b |= (uint32_t)security_of(&ie, le16(body + 10)) << PPC_AIR_SEC_SHIFT;
                if (!ie.ssid_present || ie.ssid_len == 0 || ssid_hidden(ie.ssid, ie.ssid_len)) {
                    r->b |= PPC_AIRF_HIDDEN;
                }
                if (ie.cut) {
                    r->b |= PPC_AIRF_IES_CUT;
                }
                if (ie.ds_chan || ie.ht_chan) {
                    /* the access point's own channel, which a 2.4 GHz
                     * receiver can hear one channel over, and which the
                     * radio's label misses just after a hop (heard_at) */
                    r->a = (r->a & 0xff00ffffu) | (uint32_t)(ie.ds_chan ? ie.ds_chan : ie.ht_chan) << 16;
                }
            }
            break;
        case PPC_AIR_ST_DEAUTH:
        case PPC_AIR_ST_DISASSOC:
            if (bl >= 2 && !(fcfl & 0x40u)) {
                r->b |= (uint32_t)le16(body) << 16;
            }
            break;
        case PPC_AIR_ST_AUTH:
            if (bl >= 6 && !(fcfl & 0x40u)) {
                r->b |= (uint32_t)le16(body + 4) << 16;
            }
            break;
        case PPC_AIR_ST_ASSOC_RESP:
        case PPC_AIR_ST_REASSOC_RESP:
            if (bl >= 4) {
                r->b |= (uint32_t)le16(body + 2) << 16;
            }
            break;
        default:
            break;
        }
        /* Rule 25: under HEADERS a management body keeps only what carries
         * no station address. Elements can (Wi-Fi 7's Multi-Link: a
         * client's MLD address; Wi-Fi Direct's Group Info: its clients;
         * WPS: device names), and a reassociation names the previous
         * access point; a probe request's body is the names a device
         * searches for. The facts above are read first. */
        keep = rt.len + h.hl + (bl < mgmt_fixed(sub, fcfl) ? bl : mgmt_fixed(sub, fcfl));
        if ((sub == PPC_AIR_ST_BEACON || sub == PPC_AIR_ST_PROBE_RESP) && bl > 12 && !(a && a->full)) {
            uint32_t kept = ies_minimise(f + h.hl + 12, bl - 12);

            out->len = rt.len + h.hl + 12 + kept; /* what followed was moved up: the copy ends here */
            keep = out->len;
        }
    } else if (type == PPC_AIR_T_DATA) {
        keep = rt.len + h.hl; /* never a data body under HEADERS */
    } else if (type == PPC_AIR_T_CTRL) {
        keep = rt.len + fl; /* control frames are all header */
    } else {
        keep = rt.len + (fl < h.hl ? fl : h.hl); /* an extension frame: its first header only */
    }
    out->keep_headers = keep < out->len ? keep : out->len;
}

/* ---- accounting ---------------------------------------------------------------------- */

static void say(struct ppc_air *a, enum ppc_air_event ev, const struct ppc_record *r, uint32_t seq, uint64_t rel_ns,
                const uint8_t *mac, const uint8_t *bssid, uint16_t code)
{
    struct ppc_air_said s;

    if (!a->said) {
        return;
    }
    memset(&s, 0, sizeof(s));
    s.ev = ev;
    s.seq = seq;
    s.rel_ns = rel_ns;
    if (mac) {
        memcpy(s.mac, mac, 6);
    }
    if (bssid) {
        memcpy(s.bssid, bssid, 6);
    }
    s.group = is_group(r->dst);
    s.subtype = (uint8_t)(r->app & 0x0f);
    s.code = code;
    s.freq = a->at_freq;
    s.rssi = (int8_t)(r->a >> 24);
    a->said(a->said_ctx, &s);
}

static void rssi_note(int8_t v, int8_t *last, int8_t *mn, int8_t *mx)
{
    if (!v) {
        return; /* unknown */
    }
    *last = v;
    if (v < *mn) {
        *mn = v;
    }
    if (v > *mx) {
        *mx = v;
    }
}

/* The SSID of a stored beacon or probe response, into ie (none: 0). */
static int stored_ies(const uint8_t *b, uint32_t n, struct ies *ie)
{
    uint32_t rtl;
    uint32_t hl;

    memset(ie, 0, sizeof(*ie));
    if (n < 4) {
        return 0;
    }
    rtl = le16(b + 2);
    if (rtl + 24 + 12 > n) {
        return 0;
    }
    hl = 24 + ((b[rtl + 1] & 0x80u) ? 4u : 0u);
    if (rtl + hl + 12 > n) {
        return 0;
    }
    walk_ies(b + rtl + hl + 12, n - rtl - hl - 12, ie);
    return 1;
}

uint32_t ppc_air_minimise(uint8_t *b, uint32_t n)
{
    struct ppc_air_frame af;
    struct ppc_record r;
    uint32_t body;

    if (n < 4) {
        return 0;
    }
    ppc_air_decode(NULL, b, n, n, &r, &af);
    if (af.keep_headers > n) {
        return 0; /* cannot be: a copy is never longer than the frame */
    }
    body = (uint32_t)le16(b + 2) + 24u;
    if (((unsigned)r.app >> 4) == PPC_AIR_T_MGMT && body < n) {
        body += (b[body - 23u] & 0x80u) ? 4u : 0u;
        if (body < af.keep_headers) {
            memcpy(b + body, af.bytes + body, af.keep_headers - body);
        }
    }
    return af.keep_headers;
}

void ppc_air_export(const struct ppc_air *a, uint8_t *b, uint32_t n)
{
    uint32_t rtl;
    uint32_t hl;
    uint32_t o;
    unsigned type;
    unsigned sub;
    unsigned k;

    if (!a || n < 4) {
        return;
    }
    rtl = le16(b + 2);
    if (rtl + 24 + 12 > n) {
        return;
    }
    type = (b[rtl] >> 2) & 0x03u;
    sub = (b[rtl] >> 4) & 0x0fu;
    if (type != PPC_AIR_T_MGMT || (sub != PPC_AIR_ST_BEACON && sub != PPC_AIR_ST_PROBE_RESP)) {
        return; /* HEADERS keeps a network name in these alone */
    }
    hl = 24 + ((b[rtl + 1] & 0x80u) ? 4u : 0u);
    o = rtl + hl + 12;
    for (k = 0; k < 256 && o + 2 <= n; k++) {
        uint8_t l = b[o + 1];

        if (o + 2u + l > n) {
            break;
        }
        if (b[o] == 0 && l > 0 && !ssid_hidden(b + o + 2, l)) {
            /* an over-long name (not valid, but sent) is masked whole too */
            ppc_air_ssid_pseudonym(a->key, b + o + 2, l, b + o + 2);
            if (l > PPC_AIR_SSID) {
                memset(b + o + 2 + PPC_AIR_SSID, '-', l - PPC_AIR_SSID);
            }
        }
        o += 2u + l;
    }
}

/* The frequency a frame was heard on. The driver labels a frame with the
 * channel it is on when it hands the frame up, so the last frames before a
 * hop can carry the next channel's label (VERIFIED on Unit B, 2026-12-28).
 * Within PPC_AIR_SETTLE_US of a new label, a frame of an access point whose
 * own channel is the one just left is booked there. Any other keeps the
 * radio's label: nothing says where it was heard. */
static unsigned heard_at(struct ppc_air *a, const struct ppc_record *r, const uint8_t *bssid, uint64_t us)
{
    unsigned sub = (unsigned)r->app & 0x0fu;
    unsigned chan = 0;

    if (r->sport && r->sport != a->label_freq) {
        a->prev_freq = a->label_freq;
        a->label_freq = r->sport;
        a->label_us = us;
    }
    if (!a->prev_freq || !bssid || (r->flags & PPC_F_MALFORMED) || us - a->label_us > PPC_AIR_SETTLE_US) {
        return r->sport;
    }
    if (((unsigned)r->app >> 4) == PPC_AIR_T_MGMT && (sub == PPC_AIR_ST_BEACON || sub == PPC_AIR_ST_PROBE_RESP)) {
        chan = (r->a >> 16) & 0xffu;
    } else {
        const struct ppc_air_bss *e = ppc_air_find_bss(a, bssid);

        chan = e ? e->chan : 0;
    }
    return chan && chan == ppc_air_freq_chan(a->prev_freq) ? a->prev_freq : r->sport;
}

/* A fact of an access point: one entry a kind and access point, counted when
 * it happens again. */
static void fact(struct ppc_air *a, unsigned kind, const struct ppc_air_bss *b, const uint8_t *other, unsigned from,
                 unsigned to, const struct ppc_record *r, uint32_t seq, uint64_t rel_ns)
{
    struct ppc_air_fact *f = NULL;
    uint64_t us = rel_ns / 1000u;
    unsigned i;

    for (i = 0; i < a->nfacts; i++) {
        if (a->fact[i].kind == kind && memcmp(a->fact[i].bssid, b->bssid, 6) == 0) {
            f = &a->fact[i];
        }
    }
    if (!f && a->nfacts < PPC_AIR_FACTS) {
        f = &a->fact[a->nfacts++];
        memset(f, 0, sizeof(*f));
    } else if (!f) {
        f = &a->fact[0];
        for (i = 1; i < PPC_AIR_FACTS; i++) {
            if (a->fact[i].last_us < f->last_us) {
                f = &a->fact[i];
            }
        }
        memset(f, 0, sizeof(*f));
        a->facts_gone++;
    }
    if (!f->count) {
        f->kind = (uint8_t)kind;
        memcpy(f->bssid, b->bssid, 6);
        f->first_us = us;
    }
    if (other) {
        memcpy(f->other, other, 6);
    }
    f->from = (uint8_t)from;
    f->to = (uint8_t)to;
    f->seq = seq;
    f->count++;
    f->last_us = us;
    say(a, PPC_AIR_EV_FACT, r, seq, rel_ns, b->bssid, b->bssid, (uint16_t)kind);
}

/* A value believed when two beacons running say it: 1 it changed (*from the
 * one before), 0 not. */
static int settled(uint8_t *own, uint8_t *next, uint8_t v, uint8_t *from)
{
    if (v == *own) {
        *next = 0;
        return 0;
    }
    if (v != *next) {
        *next = v;
        return 0;
    }
    *from = *own;
    *own = v;
    *next = 0;
    return *from != 0;
}

/* What an access point's own beacon or probe response says of it (W2). A
 * frame cut short, or whose elements do not add up, supports no fact: a
 * missing element would read as another security. */
static void bss_says(struct ppc_air *a, struct ppc_air_bss *e, const struct ies *ie, int beacon,
                     const struct ppc_record *r, uint32_t seq, uint64_t rel_ns)
{
    uint8_t chan = ie->ds_chan ? ie->ds_chan : ie->ht_chan;
    uint8_t from = 0;
    uint64_t id = 0;
    unsigned i;

    if (ie->has_load) {
        e->has_load = 1;
        e->load = ie->load;
        e->load_sta = ie->load_sta;
    }
    if ((r->flags & PPC_F_TRUNCATED) || (r->b & PPC_AIRF_IES_CUT)) {
        return;
    }
    if (ie->ssid_present && ie->ssid_len && !ssid_hidden(ie->ssid, ie->ssid_len)) {
        id = ppc_siphash24(a->key, ie->ssid, ie->ssid_len);
        id += id == 0;
    }
    if (!beacon) {
        for (i = 0; i < e->nanswers && e->answers[i] != id; i++) {
        }
        if (id && i == e->nanswers && i < PPC_AIR_NAMES) {
            e->answers[e->nanswers++] = id;
            if (e->nanswers == PPC_AIR_NAMES) {
                fact(a, PPC_AFK_NAMES, e, NULL, 0, PPC_AIR_NAMES, r, seq, rel_ns);
            }
        }
        return;
    }
    if (chan) {
        uint8_t was = e->own_chan;

        if (settled(&e->own_chan, &e->next_chan, chan, &from)) {
            fact(a, PPC_AFK_CHANNEL, e, NULL, from, chan, r, seq, rel_ns);
        }
        if (e->own_chan != was) { /* how well it is heard is per channel */
            e->exp_milli = 0;
            e->heard = e->visit = 0;
            e->counting = 0;
        }
        if (chan == e->own_chan && chan == ppc_air_freq_chan(a->at_freq)) {
            e->visit++;
        }
    }
    if (settled(&e->own_sec, &e->next_sec, e->sec, &from)) {
        fact(a, PPC_AFK_SECURITY, e, NULL, from, e->sec, r, seq, rel_ns);
    }
    if (id && id != e->name_id) {
        e->name_id = id;
        e->name_sec = 0;
        e->name_said = 0;
    }
    if (e->name_id && e->own_sec && e->name_sec != e->own_sec) {
        const struct ppc_air_bss *o = NULL;
        int said = 0;

        e->name_sec = e->own_sec;
        for (i = 0; i < a->nbss; i++) {
            const struct ppc_air_bss *x = &a->bss[i];

            if (x == e || x->name_id != e->name_id) {
                continue;
            }
            said |= x->name_said;
            if (!o && ppc_air_sec_differ(x->own_sec, e->own_sec)) {
                o = x;
            }
        }
        if (o && !said && !e->name_said) { /* once a name */
            e->name_said = 1;
            fact(a, PPC_AFK_NAME_SEC, e, o->bssid, o->own_sec, e->own_sec, r, seq, rel_ns);
        }
    }
}

void ppc_air_account(struct ppc_air *a, const struct ppc_record *r, const struct ppc_air_frame *f, uint32_t seq,
                     uint64_t rel_ns)
{
    unsigned type = (unsigned)r->app >> 4;
    unsigned sub = (unsigned)r->app & 0x0fu;
    int8_t rssi = (int8_t)(r->a >> 24);
    uint64_t us = rel_ns / 1000u;
    struct ppc_air_chan *c;
    const uint8_t *bssid = r->src[14] ? r->src + 8 : NULL;
    const uint8_t *station = NULL; /* the end that is not the access point, by pseudonym */
    int station_sends = 0;
    int created;

    if (!a->mem) {
        return;
    }
    a->t.frames++;
    if (us > a->last_us) {
        a->last_us = us;
    }
    if (r->b & PPC_AIRF_BAD_FCS) {
        a->t.bad_fcs++;
        return; /* the radio says the bytes are wrong: counted, not believed */
    }
    if (r->flags & PPC_F_MALFORMED) {
        a->t.malformed++;
    }
    if (r->flags & PPC_F_TRUNCATED) {
        a->t.truncated++;
    }
    if (r->b & PPC_AIRF_RT_PARTIAL) {
        a->t.rt_partial++;
    }
    a->at_freq = (uint16_t)heard_at(a, r, bssid, us);
    c = chan_get(a, a->at_freq);
    if (c) {
        c->frames++;
        c->bytes += r->wire_len;
        c->airtime_us += ppc_air_airtime_us(r, r->wire_len);
        if (rssi && rssi > c->rssi_max) {
            c->rssi_max = rssi;
        }
    }
    if (r->flags & PPC_F_MALFORMED) {
        return;
    }
    switch (type) {
    case PPC_AIR_T_MGMT:
        a->t.mgmt++;
        if (c) {
            c->mgmt++;
        }
        break;
    case PPC_AIR_T_CTRL:
        a->t.ctrl++;
        break;
    case PPC_AIR_T_DATA:
        /* null frames (power save, keep-alive) carry no body: neither
         * data nor encrypted (found on Unit B: they made the share look low) */
        if (!(sub & 0x04u)) {
            a->t.data++;
            if (r->b & PPC_AIRF_PROTECTED) {
                a->t.protected_data++;
            }
            if (c) {
                c->data++;
                c->retries += (r->b & PPC_AIRF_RETRY) != 0;
            }
        }
        break;
    default:
        break;
    }
    /* Access points: from their beacons and probe responses. */
    if (type == PPC_AIR_T_MGMT && (sub == PPC_AIR_ST_BEACON || sub == PPC_AIR_ST_PROBE_RESP) && bssid &&
        memcmp(r->src, bssid, 6) == 0) {
        struct ppc_air_bss *e = bss_get(a, bssid, &created);

        if (sub == PPC_AIR_ST_BEACON) {
            a->t.beacons++;
            if (c) {
                c->beacons++;
            }
        } else {
            a->t.probe_resp++;
        }
        if (e) {
            struct ies ie;

            if (created) {
                e->first_us = us;
            }
            e->last_us = us;
            e->freq = a->at_freq;
            if (sub == PPC_AIR_ST_BEACON) {
                e->beacons++;
            } else {
                e->probe_resps++;
            }
            e->sec = (uint8_t)((r->b >> PPC_AIR_SEC_SHIFT) & 0x0fu);
            e->chan = (uint8_t)(r->a >> 16);
            rssi_note(rssi, &e->rssi_last, &e->rssi_min, &e->rssi_max);
            if (stored_ies(f->bytes, f->len, &ie)) {
                e->ht = ie.ht;
                e->vht = ie.vht;
                if (ie.ssid_present && !ssid_hidden(ie.ssid, ie.ssid_len) && ie.ssid_len) {
                    unsigned i;

                    e->hidden = 0;
                    e->ssid_len = ie.ssid_len;
                    for (i = 0; i < ie.ssid_len; i++) {
                        e->ssid[i] = (ie.ssid[i] >= 0x20 && ie.ssid[i] < 0x7f && ie.ssid[i] != '\t') ? (char)ie.ssid[i]
                                                                                                         : '.';
                    }
                    e->ssid[ie.ssid_len] = '\0';
                } else if (!e->ssid_len) {
                    e->hidden = 1;
                }
            }
            if (f->len >= 4) {
                uint32_t rtl = le16(f->bytes + 2);
                uint32_t hl = rtl + 1 < f->len && (f->bytes[rtl + 1] & 0x80u) ? 28u : 24u; /* +HTC */

                if (rtl + hl + 12 <= f->len) {
                    e->bint = le16(f->bytes + rtl + hl + 8);
                }
            }
            if (created) {
                say(a, PPC_AIR_EV_BSS_NEW, r, seq, rel_ns, bssid, bssid, 0);
            }
            if (stored_ies(f->bytes, f->len, &ie)) {
                bss_says(a, e, &ie, sub == PPC_AIR_ST_BEACON, r, seq, rel_ns);
            }
        }
        return;
    }
    if (bssid) {
        struct ppc_air_bss *e = (struct ppc_air_bss *)ppc_air_find_bss(a, bssid);

        if (e) {
            e->frames++;
            if (r->b & PPC_AIRF_TA_AP) {
                e->last_us = us;
            }
        }
    }
    /* Stations: the end of a management or data frame that is not the
     * access point. Control frames carry no BSSID and may come from an
     * access point not yet heard, so they only update stations listed. */
    if (r->b & PPC_AIRF_TA_PSEUDO) {
        station = r->src;
        station_sends = 1;
    } else if ((r->b & PPC_AIRF_RA_PSEUDO) && type != PPC_AIR_T_CTRL) {
        station = r->dst;
    }
    if (type == PPC_AIR_T_MGMT && sub == PPC_AIR_ST_PROBE_REQ) {
        a->t.probe_req++;
    }
    if (station) {
        struct ppc_air_sta *s;

        if (type == PPC_AIR_T_CTRL) {
            int slot = slot_of(a->sta_slot, STA_SLOTS, station, a->sta, sizeof(struct ppc_air_sta));

            s = slot >= 0 && a->sta_slot[slot] ? &a->sta[a->sta_slot[slot] - 1] : NULL;
            created = 0;
        } else {
            s = sta_get(a, station, &created);
        }
        if (s) {
            if (created) {
                s->first_us = us;
                s->randomised = station_sends && (r->b & PPC_AIRF_TA_RANDOM) ? 1 : 0;
                say(a, PPC_AIR_EV_STA_NEW, r, seq, rel_ns, station, bssid, 0);
            }
            if (station_sends && (r->b & PPC_AIRF_TA_RANDOM)) {
                s->randomised = 1;
            }
            s->last_us = us;
            s->frames++;
            s->bytes += r->wire_len;
            s->freq = a->at_freq;
            if (station_sends) {
                rssi_note(rssi, &s->rssi_last, &s->rssi_min, &s->rssi_max);
            }
            if (bssid && (type == PPC_AIR_T_DATA ||
                          (type == PPC_AIR_T_MGMT && sub != PPC_AIR_ST_PROBE_REQ && sub != PPC_AIR_ST_DEAUTH &&
                           sub != PPC_AIR_ST_DISASSOC))) {
                if (!s->has_bssid || memcmp(s->bssid, bssid, 6) != 0) {
                    memcpy(s->bssid, bssid, 6);
                    s->has_bssid = 1;
                }
            }
            if (type == PPC_AIR_T_MGMT && sub == PPC_AIR_ST_PROBE_REQ) {
                s->probes++;
            }
        }
    }
    if (type == PPC_AIR_T_MGMT) {
        uint16_t code = (uint16_t)(r->b >> 16);

        switch (sub) {
        case PPC_AIR_ST_AUTH:
        case PPC_AIR_ST_ASSOC_REQ:
        case PPC_AIR_ST_ASSOC_RESP:
        case PPC_AIR_ST_REASSOC_REQ:
        case PPC_AIR_ST_REASSOC_RESP:
            a->t.joins++;
            if (station) {
                struct ppc_air_sta *s = sta_get(a, station, &created);

                if (s) {
                    s->joins++;
                }
            }
            say(a, PPC_AIR_EV_JOIN, r, seq, rel_ns, station, bssid, code);
            break;
        case PPC_AIR_ST_DEAUTH:
        case PPC_AIR_ST_DISASSOC:
            a->t.leaves++;
            if (station) {
                struct ppc_air_sta *s = sta_get(a, station, &created);

                if (s) {
                    s->leaves++;
                }
            }
            if (bssid) {
                struct ppc_air_bss *e = (struct ppc_air_bss *)ppc_air_find_bss(a, bssid);

                if (e) {
                    e->leaves++;
                }
            }
            say(a, PPC_AIR_EV_LEAVE, r, seq, rel_ns, station, bssid, code);
            break;
        default:
            break;
        }
    }
}

/* ---- airtime ------------------------------------------------------------------------- */

/* 20 MHz, one stream, long guard interval, kb/s: HT MCS 0..7 and VHT MCS 0..9. */
static const uint32_t ht20_kbps[10] = { 6500, 13000, 19500, 26000, 39000, 52000, 58500, 65000, 78000, 86700 };

uint32_t ppc_air_airtime_us(const struct ppc_record *r, uint32_t len)
{
    uint32_t rate = r->a & 0xffffu;
    uint64_t bits = 8ull * len;

    if (rate & PPC_AIR_RATE_VHT) {
        unsigned mcs = rate & 0x0fu;
        unsigned nss = (rate >> 4) & 0x07u;
        uint64_t kbps = (uint64_t)ht20_kbps[mcs > 9 ? 9 : mcs] * (nss ? nss : 1);

        return (uint32_t)(40 + bits * 1000u / kbps);
    }
    if (rate & PPC_AIR_RATE_MCS) {
        unsigned mcs = rate & 0x7fu;
        uint64_t kbps = (uint64_t)ht20_kbps[mcs % 8] * (mcs / 8 + 1);

        return (uint32_t)(36 + bits * 1000u / kbps);
    }
    if (rate == 2 || rate == 4 || rate == 11 || rate == 22) {
        /* DSSS/CCK, long preamble */
        return (uint32_t)(192 + bits * 2u / rate);
    }
    if (!rate) {
        rate = 12; /* unknown: counted as 6 Mb/s, the lowest OFDM rate */
    }
    /* OFDM: 20 us of preamble and header, 4 us symbols of 2 x rate bits */
    return (uint32_t)(20 + 4 * ((16 + bits + 6 + 2u * rate - 1) / (2u * rate)));
}

/* ---- words --------------------------------------------------------------------------- */

const char *ppc_air_sec_name(unsigned sec)
{
    static const char *const n[PPC_AIR_SEC_COUNT] = { "?", "OPEN", "WEP", "WPA", "WPA2", "WPA3", "WPA2/3", "OWE",
                                                      "ENT" };

    return sec < PPC_AIR_SEC_COUNT ? n[sec] : "?";
}

const char *ppc_air_word(const struct ppc_record *r)
{
    /* at most six letters, as the list's protocol column has room for */
    static const char *const mgmt[16] = { "ASSOC",  "ASSRSP", "REASSC", "REASRP", "PRBREQ", "PRBRSP", "TIMADV", "MGMT",
                                          "BEACON", "ATIM",   "DISASC", "AUTH",   "DEAUTH", "ACTION", "ACTNAK", "MGMT" };
    static const char *const ctrl[16] = { "CTRL", "CTRL", "CTRL",   "CTRL", "BFPOLL", "NDPA", "CTLEXT", "WRAPPR",
                                          "BAR",  "BA",   "PSPOLL", "RTS",  "CTS",    "ACK",  "CFEND",  "CFENDA" };
    unsigned type = (unsigned)r->app >> 4;
    unsigned sub = (unsigned)r->app & 0x0fu;

    if ((r->flags & PPC_F_MALFORMED) && r->cls == PPC_AC_OTHER) {
        return "802.11";
    }
    switch (type) {
    case PPC_AIR_T_MGMT:
        return mgmt[sub];
    case PPC_AIR_T_CTRL:
        return ctrl[sub];
    case PPC_AIR_T_DATA:
        switch (sub) {
        case 4:
            return "NULL";
        case 8:
            return "QDATA";
        case 12:
            return "QNULL";
        default:
            return "DATA";
        }
    default:
        return "EXT";
    }
}

const char *ppc_air_subtype_name(unsigned type, unsigned sub)
{
    static const char *const mgmt[16] = { "Association request",   "Association response", "Reassociation request",
                                          "Reassociation response", "Probe request",       "Probe response",
                                          "Timing advertisement",  "Management",          "Beacon",
                                          "ATIM",                  "Disassociation",      "Authentication",
                                          "Deauthentication",      "Action",              "Action, no ack",
                                          "Management" };
    static const char *const ctrl[16] = { "Control",        "Control",   "Control", "Control",
                                          "Beamforming report poll", "VHT NDP announcement", "Control frame extension",
                                          "Control wrapper", "Block ack request", "Block ack", "PS-poll", "RTS",
                                          "CTS",            "ACK",       "CF-End",  "CF-End + CF-ACK" };

    sub &= 0x0fu;
    switch (type) {
    case PPC_AIR_T_MGMT:
        return mgmt[sub];
    case PPC_AIR_T_CTRL:
        return ctrl[sub];
    case PPC_AIR_T_DATA:
        switch (sub) {
        case 4:
            return "Null (no data)";
        case 8:
            return "QoS data";
        case 12:
            return "QoS null (no data)";
        default:
            return "Data";
        }
    default:
        return "Extension";
    }
}

const char *ppc_air_class_name(unsigned cls)
{
    static const char *const n[8] = { "BEACON", "PROBE", "MGMT", "CTRL", "DATA", "ENCRYPTED", "LEAVE", "OTHER" };

    return cls < 8 ? n[cls] : "?";
}

const char *ppc_air_reason_text(unsigned code)
{
    switch (code) {
    case 1:
        return "unspecified";
    case 2:
        return "previous authentication no longer valid";
    case 3:
        return "leaving";
    case 4:
        return "inactivity";
    case 5:
        return "access point full";
    case 6:
        return "class 2 frame from a station not authenticated";
    case 7:
        return "class 3 frame from a station not associated";
    case 8:
        return "leaving (disassociated)";
    case 9:
        return "not authenticated";
    case 14:
        return "message integrity failure";
    case 15:
        return "4-way handshake timeout";
    case 16:
        return "group key handshake timeout";
    case 23:
        return "802.1X authentication failed";
    case 34:
        return "too many unacknowledged frames";
    default:
        return "other";
    }
}

void ppc_air_addr_text(const uint8_t m[6], char *out, size_t outlen)
{
    if (ppc_air_is_pseudo(m)) {
        snprintf(out, outlen, "sta-%02x%02x%02x", m[3], m[4], m[5]);
    } else if (memcmp(m, "\xff\xff\xff\xff\xff\xff", 6) == 0) {
        snprintf(out, outlen, "broadcast");
    } else {
        snprintf(out, outlen, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    }
}

void ppc_air_rate_text(uint32_t a, char *out, size_t outlen)
{
    uint32_t rate = a & 0xffffu;

    if (rate & PPC_AIR_RATE_VHT) {
        snprintf(out, outlen, "VHT %u/%u", rate & 0x0fu, (rate >> 4) & 0x07u);
    } else if (rate & PPC_AIR_RATE_MCS) {
        snprintf(out, outlen, "MCS %u", rate & 0x7fu);
    } else if (rate) {
        if (rate % 2) {
            snprintf(out, outlen, "%u.5 Mb/s", rate / 2);
        } else {
            snprintf(out, outlen, "%u Mb/s", rate / 2);
        }
    } else {
        out[0] = '\0';
    }
}
