/*
 * pocketpcap reference. See ppc_ref.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_ref.h"

#include "ppc_intel.h"

#include <cjson/cJSON.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- from the tables ---------------------------------------------------------------------- */

static int own(const uint8_t mac[6])
{
    return !(mac[0] & 0x03u); /* neither a group's nor locally administered */
}

static void add_dev(struct ppc_ref *r, const struct ppc_net_host *h)
{
    struct ppc_ref_dev *d;

    r->dev_total++;
    if (!own(h->mac) && !(h->flags & (PPC_NH_ROUTER | PPC_NH_DHCP))) {
        r->dev_random++;
        return;
    }
    if (r->ndev >= PPC_REF_SEEN) {
        return;
    }
    d = &r->dev[r->ndev++];
    memcpy(d->mac, h->mac, 6);
    d->have_ip = (h->flags & PPC_NH_IP) != 0;
    if (d->have_ip) {
        memcpy(d->ip, h->ip, 4);
    }
    d->roles = h->flags & (PPC_NH_SELF | PPC_NH_ROUTER | PPC_NH_DHCP);
}

static int more_bytes(const struct ppc_net_host *a, const struct ppc_net_host *b)
{
    return a->bytes != b->bytes ? a->bytes > b->bytes : memcmp(a->mac, b->mac, 6) < 0;
}

void ppc_ref_make(struct ppc_ref *r, const struct ppc_signals *sig, const struct ppc_net *net)
{
    static const struct ppc_net_host *order[PPC_NET_HOSTS];
    const struct ppc_net_server *srv[PPC_NET_SERVERS];
    static const uint8_t none[4];
    unsigned out = ppc_cfilter_excludes((enum ppc_cfilter)r->cfilter);
    unsigned n = 0;
    unsigned i;
    unsigned j;

    r->dns_ok = sig != NULL && !(out & 1u << PPC_CLASS_DNS);
    r->net_ok = net != NULL && !(out & 1u << PPC_CLASS_DHCP) && !(out & 1u << PPC_CLASS_ARP);
    if (sig) {
        struct ppc_diag d;

        ppc_signals_diag(sig, &d);
        r->dns_answered = d.dns_answered + d.dns_late;
        r->dns_noreply = d.dns_noreply;
        r->dns_failed = sig->dns_said_no;
        memcpy(r->hist, sig->rtt_bins, sizeof(r->hist));
    }
    if (!net) {
        return;
    }
    r->discovers = net->st.dhcp_discover;
    r->nsrv = ppc_net_servers(net, srv, PPC_NET_SERVERS);
    for (i = 0; i < r->nsrv; i++) {
        memcpy(r->srv[i].ip, srv[i]->ip, 4);
        memcpy(r->srv[i].mac, srv[i]->mac, 6);
        r->srv[i].relayed = srv[i]->relayed != 0;
        if (!r->have_gw && memcmp(srv[i]->router, none, 4) != 0) {
            memcpy(r->gw_ip, srv[i]->router, 4);
            r->have_gw = 1;
        }
    }
    for (i = 0; r->have_gw && i < PPC_NET_BINDS; i++) {
        const struct ppc_net_bind *b = &net->binds[i];

        if (b->used && b->have && memcmp(b->ip, r->gw_ip, 4) == 0) {
            memcpy(r->gw_mac, b->mac, 6);
            r->have_gw_mac = 1;
            break;
        }
    }
    for (i = 0; i < PPC_NET_HOSTS; i++) {
        const struct ppc_net_host *h = &net->hosts[i];

        if (!h->used) {
            continue;
        }
        for (j = n; j > 0 && more_bytes(h, order[j - 1]); j--) {
            order[j] = order[j - 1];
        }
        order[j] = h;
        n++;
    }
    for (i = 0; i < n; i++) {
        add_dev(r, order[i]);
    }
}

const char *ppc_ref_keepable(const struct ppc_ref *r)
{
    if (r->dur_s < PPC_REF_MIN_S) {
        return "short";
    }
    return r->dns_ok || r->net_ok ? NULL : "nothing";
}

/* ---- the file ------------------------------------------------------------------------------- */

struct jw {
    char *b;
    size_t n;
    size_t at;
    int full;
};

static void put(struct jw *w, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(struct jw *w, const char *fmt, ...)
{
    va_list ap;
    int k;

    if (w->full) {
        return;
    }
    va_start(ap, fmt);
    k = vsnprintf(w->b + w->at, w->n - w->at, fmt, ap);
    va_end(ap);
    if (k < 0 || (size_t)k >= w->n - w->at) {
        w->full = 1;
        return;
    }
    w->at += (size_t)k;
}

static void put_ip(struct jw *w, const char *k, const uint8_t ip[4], int have)
{
    if (have) {
        put(w, "\"%s\": \"%u.%u.%u.%u\"", k, ip[0], ip[1], ip[2], ip[3]);
    } else {
        put(w, "\"%s\": null", k);
    }
}

static void put_mac(struct jw *w, const char *k, const uint8_t m[6], int have)
{
    if (have) {
        put(w, "\"%s\": \"%02x:%02x:%02x:%02x:%02x:%02x\"", k, m[0], m[1], m[2], m[3], m[4], m[5]);
    } else {
        put(w, "\"%s\": null", k);
    }
}

static const char *yes(int v)
{
    return v ? "true" : "false";
}

int ppc_ref_write(const struct ppc_ref *r, const char *place, char *buf, size_t n)
{
    struct jw w = { buf, n, 0, 0 };
    uint32_t dev = r->ndev < PPC_REF_DEVICES ? r->ndev : PPC_REF_DEVICES;
    uint32_t i;
    int first = 1;

    if (!ppc_ref_place_ok(place)) {
        return -1;
    }
    /* the place is a file name's part: no character of it needs escaping */
    put(&w, "{\n\"schema\": \"%s\",\n\"schema_version\": %u,\n\"place\": \"%s\",\n", PPC_REF_SCHEMA, PPC_REF_VERSION, place);
    put(&w, "\"started_s\": %llu,\n\"duration_s\": %u,\n\"wireless\": %s,\n\"capture_filter\": \"%s\",\n",
        (unsigned long long)r->at_s, (unsigned)r->dur_s, yes(r->wireless), ppc_cfilter_id((enum ppc_cfilter)r->cfilter));
    put(&w, "\"losses_known\": %s,\n\"frames_seen\": %llu,\n\"frames_lost\": %llu,\n", yes(r->losses_known),
        (unsigned long long)r->seen, (unsigned long long)r->lost);
    put(&w, "\"dns\": {\"analysed\": %s, \"answered\": %u, \"not_answered\": %u, \"failed\": %u, \"answer_time_bins\": [",
        yes(r->dns_ok), (unsigned)r->dns_answered, (unsigned)r->dns_noreply, (unsigned)r->dns_failed);
    /* [bin, count] of the bins that have any */
    for (i = 0; i < PPC_RTT_BINS; i++) {
        if (r->hist[i]) {
            put(&w, "%s[%u, %u]", first ? "" : ", ", (unsigned)i, (unsigned)r->hist[i]);
            first = 0;
        }
    }
    put(&w, "]},\n\"network\": {\"analysed\": %s, \"discovers\": %u,\n\"gateway\": {", yes(r->net_ok), (unsigned)r->discovers);
    put_ip(&w, "ipv4", r->gw_ip, r->have_gw);
    put(&w, ", ");
    put_mac(&w, "mac", r->gw_mac, r->have_gw_mac);
    put(&w, "},\n\"dhcp_servers\": [");
    for (i = 0; i < r->nsrv; i++) {
        put(&w, "%s{", i ? ", " : "");
        put_ip(&w, "ipv4", r->srv[i].ip, 1);
        put(&w, ", ");
        put_mac(&w, "mac", r->srv[i].mac, 1);
        put(&w, ", \"relayed\": %s}", yes(r->srv[i].relayed));
    }
    put(&w, "],\n\"devices_total\": %u,\n\"devices_random\": %u,\n\"devices\": [", (unsigned)r->dev_total, (unsigned)r->dev_random);
    for (i = 0; i < dev; i++) {
        put(&w, "%s\n{", i ? "," : "");
        put_mac(&w, "mac", r->dev[i].mac, 1);
        put(&w, ", ");
        put_ip(&w, "ipv4", r->dev[i].ip, r->dev[i].have_ip);
        put(&w, ", \"roles\": %u}", (unsigned)r->dev[i].roles);
    }
    put(&w, "]}\n}\n");
    return w.full ? -1 : (int)w.at;
}

static int num(const cJSON *o, const char *k, uint64_t max, uint64_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);

    if (!cJSON_IsNumber(v) || !(v->valuedouble >= 0.0) || v->valuedouble > (double)max ||
        v->valuedouble != (double)(uint64_t)v->valuedouble) {
        return -1;
    }
    *out = (uint64_t)v->valuedouble;
    return 0;
}

static int num32(const cJSON *o, const char *k, uint32_t *out)
{
    uint64_t v;

    if (num(o, k, UINT32_MAX, &v) != 0) {
        return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

static int flag(const cJSON *o, const char *k, uint8_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);

    if (!cJSON_IsBool(v)) {
        return -1;
    }
    *out = cJSON_IsTrue(v) ? 1 : 0;
    return 0;
}

static const char *text(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);

    return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* 1 read, 0 null, -1 anything else. Written again it must be the same text,
 * so there is one spelling. */
static int get_ip(const cJSON *o, const char *k, uint8_t ip[4])
{
    const char *s = text(o, k);
    unsigned v[4];
    char again[16];
    int i;

    if (!s) {
        return cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(o, k)) ? 0 : -1;
    }
    if (strlen(s) > 15 || sscanf(s, "%3u.%3u.%3u.%3u", &v[0], &v[1], &v[2], &v[3]) != 4 || v[0] > 255 || v[1] > 255 ||
        v[2] > 255 || v[3] > 255) {
        return -1;
    }
    snprintf(again, sizeof(again), "%u.%u.%u.%u", v[0], v[1], v[2], v[3]);
    if (strcmp(again, s) != 0) {
        return -1;
    }
    for (i = 0; i < 4; i++) {
        ip[i] = (uint8_t)v[i];
    }
    return 1;
}

static int get_mac(const cJSON *o, const char *k, uint8_t m[6])
{
    const char *s = text(o, k);
    int i;

    if (!s) {
        return cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(o, k)) ? 0 : -1;
    }
    if (strlen(s) != 17) {
        return -1;
    }
    for (i = 0; i < 17; i++) {
        char c = s[i];
        int hex = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;

        if (i % 3 == 2) {
            if (c != ':') {
                return -1;
            }
            continue;
        }
        if (hex < 0) {
            return -1;
        }
        m[i / 3] = (uint8_t)(i % 3 ? m[i / 3] << 4 | hex : hex);
    }
    return 1;
}

static int read_dns(const cJSON *d, struct ppc_ref *r)
{
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(d, "answer_time_bins");
    const cJSON *e;
    int64_t last = -1;
    uint64_t sum = 0;

    if (!cJSON_IsObject(d) || !cJSON_IsArray(b) || flag(d, "analysed", &r->dns_ok) != 0 ||
        num32(d, "answered", &r->dns_answered) != 0 || num32(d, "not_answered", &r->dns_noreply) != 0 ||
        num32(d, "failed", &r->dns_failed) != 0) {
        return -1;
    }
    cJSON_ArrayForEach(e, b) {
        const cJSON *i = cJSON_GetArrayItem(e, 0);
        const cJSON *n = cJSON_GetArrayItem(e, 1);

        if (!cJSON_IsArray(e) || cJSON_GetArraySize(e) != 2 || !cJSON_IsNumber(i) || !cJSON_IsNumber(n) ||
            !(i->valuedouble > (double)last) || !(i->valuedouble < PPC_RTT_BINS) || i->valuedouble != (int)i->valuedouble ||
            !(n->valuedouble >= 1.0) || n->valuedouble > UINT32_MAX || n->valuedouble != (double)(uint32_t)n->valuedouble) {
            return -1;
        }
        last = (int64_t)i->valuedouble;
        r->hist[last] = (uint32_t)n->valuedouble;
        sum += r->hist[last];
    }
    return sum <= r->dns_answered && r->dns_failed <= r->dns_answered ? 0 : -1;
}

static int read_net(const cJSON *n, struct ppc_ref *r)
{
    const cJSON *gw = cJSON_GetObjectItemCaseSensitive(n, "gateway");
    const cJSON *srv = cJSON_GetObjectItemCaseSensitive(n, "dhcp_servers");
    const cJSON *dev = cJSON_GetObjectItemCaseSensitive(n, "devices");
    const cJSON *e;
    int a;
    int b;

    if (!cJSON_IsObject(n) || !cJSON_IsObject(gw) || !cJSON_IsArray(srv) || !cJSON_IsArray(dev) ||
        flag(n, "analysed", &r->net_ok) != 0 || num32(n, "discovers", &r->discovers) != 0 ||
        num32(n, "devices_total", &r->dev_total) != 0 || num32(n, "devices_random", &r->dev_random) != 0) {
        return -1;
    }
    a = get_ip(gw, "ipv4", r->gw_ip);
    b = get_mac(gw, "mac", r->gw_mac);
    if (a < 0 || b < 0 || (b && !a)) {
        return -1;
    }
    r->have_gw = (uint8_t)a;
    r->have_gw_mac = (uint8_t)b;
    cJSON_ArrayForEach(e, srv) {
        struct ppc_ref_srv *s = &r->srv[r->nsrv];

        if (r->nsrv >= PPC_NET_SERVERS || !cJSON_IsObject(e) || get_ip(e, "ipv4", s->ip) != 1 ||
            get_mac(e, "mac", s->mac) != 1 || flag(e, "relayed", &s->relayed) != 0) {
            return -1;
        }
        r->nsrv++;
    }
    cJSON_ArrayForEach(e, dev) {
        struct ppc_ref_dev *d = &r->dev[r->ndev];
        uint64_t roles;

        if (r->ndev >= PPC_REF_DEVICES || !cJSON_IsObject(e) || get_mac(e, "mac", d->mac) != 1 ||
            (a = get_ip(e, "ipv4", d->ip)) < 0 || num(e, "roles", PPC_NH_ALL, &roles) != 0) {
            return -1;
        }
        d->have_ip = (uint8_t)a;
        d->roles = (uint8_t)roles;
        r->ndev++;
    }
    return (uint64_t)r->ndev + r->dev_random <= r->dev_total ? 0 : -1;
}

int ppc_ref_read(const char *buf, size_t len, const char *place, struct ppc_ref *r)
{
    cJSON *root;
    const char *s;
    uint64_t v;
    int cf;
    int ok = 0;

    memset(r, 0, sizeof(*r));
    if (!buf || len == 0 || len > PPC_REF_MAX || !ppc_ref_place_ok(place)) {
        return -1;
    }
    root = cJSON_ParseWithLength(buf, len);
    if (cJSON_IsObject(root) && (s = text(root, "schema")) != NULL && strcmp(s, PPC_REF_SCHEMA) == 0 &&
        num(root, "schema_version", PPC_REF_VERSION, &v) == 0 && v == PPC_REF_VERSION && (s = text(root, "place")) != NULL &&
        strcmp(s, place) == 0 && num(root, "started_s", 253402300799ull, &r->at_s) == 0 &&
        num32(root, "duration_s", &r->dur_s) == 0 && flag(root, "wireless", &r->wireless) == 0 &&
        (s = text(root, "capture_filter")) != NULL && (cf = ppc_cfilter_parse(s)) >= 0 &&
        flag(root, "losses_known", &r->losses_known) == 0 && num(root, "frames_seen", 1ull << 53, &r->seen) == 0 &&
        num(root, "frames_lost", 1ull << 53, &r->lost) == 0) {
        r->cfilter = (uint8_t)cf;
        ok = read_dns(cJSON_GetObjectItemCaseSensitive(root, "dns"), r) == 0 &&
             read_net(cJSON_GetObjectItemCaseSensitive(root, "network"), r) == 0;
    }
    cJSON_Delete(root);
    if (!ok) {
        memset(r, 0, sizeof(*r));
        return -1;
    }
    return 0;
}

/* ---- the comparison --------------------------------------------------------------------------- */

static void loss_of(const struct ppc_ref *r, double f[2])
{
    double all = (double)r->seen + (double)r->lost;

    f[0] = all > 0.0 ? (double)r->lost / all : 0.0;
    f[1] = r->losses_known ? f[0] : 1.0;
}

/* What the engine found, in this page's three words. */
static void word_of(struct ppc_ref_cmp *o, const struct ppc_in_cmp *c)
{
    o->reason = PPC_RFW_NONE;
    switch (c->verdict) {
    case PPC_INV_WORSE:
    case PPC_INV_BETTER:
        o->verdict = PPC_RFV_DIFFERS;
        return;
    case PPC_INV_NO_CHANGE:
        o->verdict = PPC_RFV_SAME;
        return;
    case PPC_INV_SMALL:
        o->verdict = PPC_RFV_SAME;
        o->reason = PPC_RFW_SMALL;
        return;
    default:
        o->verdict = PPC_RFV_CANT_TELL;
        o->reason = c->reason == PPC_INR_WEAK ? PPC_RFW_FEW : c->reason == PPC_INR_UNSEEN ? PPC_RFW_UNSEEN : PPC_RFW_LOSS;
    }
}

/* Why DNS cannot be weighed at all; PPC_RFW_NONE when it can. */
static unsigned dns_bar(const struct ppc_ref *a, const struct ppc_ref *b)
{
    if (a->wireless != b->wireless) {
        return PPC_RFW_LINK;
    }
    if (a->cfilter != b->cfilter) {
        return PPC_RFW_FILTER;
    }
    return a->dns_ok && b->dns_ok ? PPC_RFW_NONE : PPC_RFW_NOT_ANALYSED;
}

static unsigned net_bar(const struct ppc_ref *a, const struct ppc_ref *b)
{
    if (!a->net_ok || !b->net_ok) {
        return PPC_RFW_NOT_ANALYSED;
    }
    return PPC_RFW_NONE;
}

static void cant(struct ppc_ref_cmp *o, unsigned why)
{
    o->verdict = PPC_RFV_CANT_TELL;
    o->reason = (uint8_t)why;
}

static uint32_t timed(const struct ppc_ref *r)
{
    uint64_t n = 0;
    unsigned i;

    for (i = 0; i < PPC_RTT_BINS; i++) {
        n += r->hist[i];
    }
    return n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
}

static void compare_dns(const struct ppc_ref *a, const struct ppc_ref *b, struct ppc_ref_cmp *out)
{
    struct ppc_ref_cmp *t = &out[PPC_RFR_DNS_TIME];
    struct ppc_ref_cmp *s = &out[PPC_RFR_DNS_ANSWERED];
    struct ppc_ref_cmp *x = &out[PPC_RFR_DNS_FAILED];
    unsigned bar = dns_bar(a, b);
    double f[2][2];
    static const double none[2][2];
    static const uint32_t zero[2];
    struct ppc_in_cmp c;
    struct ppc_in_cmp bare;

    t->n[0] = timed(a);
    t->n[1] = timed(b);
    s->n[0] = a->dns_answered + a->dns_noreply;
    s->n[1] = b->dns_answered + b->dns_noreply;
    s->v[0] = a->dns_answered;
    s->v[1] = b->dns_answered;
    x->n[0] = a->dns_answered;
    x->n[1] = b->dns_answered;
    x->v[0] = a->dns_failed;
    x->v[1] = b->dns_failed;
    if (bar != PPC_RFW_NONE) {
        cant(t, bar);
        cant(s, bar);
        cant(x, bar);
        return;
    }
    if (t->n[0] < PPC_IN_MIN_PAIRS || t->n[1] < PPC_IN_MIN_PAIRS) {
        cant(t, PPC_RFW_FEW);
    } else {
        ppc_in_time_bins(a->hist, a->dns_noreply, b->hist, b->dns_noreply, &c);
        t->v[0] = c.stat[0];
        t->v[1] = c.stat[1];
        word_of(t, &c);
    }
    loss_of(a, f[0]);
    loss_of(b, f[1]);
    if (s->n[0] < PPC_IN_MIN_QUESTIONS || s->n[1] < PPC_IN_MIN_QUESTIONS) {
        cant(s, PPC_RFW_FEW);
    } else {
        ppc_in_share(s->v[0], s->n[0], s->v[1], s->n[1], -1, f, a->losses_known && b->losses_known, zero, &c);
        word_of(s, &c);
        /* The engine corrects for the frames lost. Where that turns what the
         * counts say - two unlike shares alike, or the lower one the better -
         * the loss is why it can't be told: a person reads the counts. */
        if (f[0][1] > 0.0 || f[1][1] > 0.0) {
            ppc_in_share(s->v[0], s->n[0], s->v[1], s->n[1], -1, none, 1, zero, &bare);
            if (bare.verdict != c.verdict && (bare.verdict == PPC_INV_WORSE || bare.verdict == PPC_INV_BETTER ||
                                              c.verdict == PPC_INV_WORSE || c.verdict == PPC_INV_BETTER)) {
                cant(s, PPC_RFW_LOSS);
            }
        }
    }
    if (x->n[0] < PPC_IN_MIN_ANSWERS || x->n[1] < PPC_IN_MIN_ANSWERS) {
        cant(x, PPC_RFW_FEW);
    } else {
        ppc_in_share(x->v[0], x->n[0], x->v[1], x->n[1], 1, none, 1, zero, &c);
        word_of(x, &c);
    }
}

/* The same server: its address, and its MAC unless a relay stood between. */
static int same_srv(const struct ppc_ref_srv *a, const struct ppc_ref_srv *b)
{
    return memcmp(a->ip, b->ip, 4) == 0 && (a->relayed || b->relayed || memcmp(a->mac, b->mac, 6) == 0);
}

static int has_srv(const struct ppc_ref *r, const struct ppc_ref_srv *s)
{
    uint32_t i;

    for (i = 0; i < r->nsrv; i++) {
        if (same_srv(&r->srv[i], s)) {
            return 1;
        }
    }
    return 0;
}

static const struct ppc_ref_dev *find_dev(const struct ppc_ref *r, const uint8_t mac[6])
{
    uint32_t i;

    for (i = 0; i < r->ndev; i++) {
        if (memcmp(r->dev[i].mac, mac, 6) == 0) {
            return &r->dev[i];
        }
    }
    return NULL;
}

/* Of a list entry: may it be called new, or missing? This device's own
 * address is no news (its adapter may get another at every start). */
static int listed(const struct ppc_ref_dev *d)
{
    return own(d->mac) && !(d->roles & PPC_NH_SELF);
}

/* The reference saw for longer than twice as long: what is not seen now may
 * only not have spoken yet. */
static int too_short(const struct ppc_ref *a, const struct ppc_ref *b)
{
    return (uint64_t)b->dur_s * 2u < a->dur_s;
}

static void compare_net(const struct ppc_ref *a, const struct ppc_ref *b, struct ppc_ref_cmp *out)
{
    struct ppc_ref_cmp *h = &out[PPC_RFR_DHCP];
    struct ppc_ref_cmp *g = &out[PPC_RFR_GATEWAY];
    struct ppc_ref_cmp *d = &out[PPC_RFR_DEVICES];
    unsigned bar = net_bar(a, b);
    uint32_t i;

    h->n[0] = a->nsrv;
    h->n[1] = b->nsrv;
    d->n[0] = a->dev_total;
    d->n[1] = b->dev_total;
    d->random[0] = a->dev_random;
    d->random[1] = b->dev_random;
    if (bar != PPC_RFW_NONE) {
        cant(h, bar);
        cant(g, bar);
        cant(d, bar);
        return;
    }
    if (!a->nsrv || !b->nsrv) {
        cant(h, PPC_RFW_NOT_SEEN);
    } else {
        for (i = 0; i < b->nsrv; i++) {
            h->v[0] += !has_srv(a, &b->srv[i]);
        }
        for (i = 0; i < a->nsrv; i++) {
            h->v[1] += !has_srv(b, &a->srv[i]);
        }
        h->verdict = h->v[0] || h->v[1] ? PPC_RFV_DIFFERS : PPC_RFV_SAME;
        if (!h->v[0] && h->v[1] && !b->discovers) {
            cant(h, PPC_RFW_NOT_ASKED); /* a renewal asks one server; only a DISCOVER asks them all */
        }
    }
    if (!a->have_gw || !b->have_gw) {
        cant(g, PPC_RFW_NOT_SEEN);
    } else if (memcmp(a->gw_ip, b->gw_ip, 4) != 0) {
        g->verdict = PPC_RFV_DIFFERS;
    } else if (!a->have_gw_mac || !b->have_gw_mac) {
        cant(g, PPC_RFW_NO_MAC);
    } else {
        g->verdict = memcmp(a->gw_mac, b->gw_mac, 6) == 0 ? PPC_RFV_SAME : PPC_RFV_DIFFERS;
    }
    if (a->wireless != b->wireless || a->cfilter != b->cfilter) {
        cant(d, a->wireless != b->wireless ? PPC_RFW_LINK : PPC_RFW_FILTER);
        return;
    }
    for (i = 0; i < b->ndev; i++) {
        d->v[0] += listed(&b->dev[i]) && !find_dev(a, b->dev[i].mac);
    }
    for (i = 0; i < a->ndev; i++) {
        d->v[1] += listed(&a->dev[i]) && !find_dev(b, a->dev[i].mac);
    }
    if (d->v[1] && too_short(a, b)) {
        d->reason = PPC_RFW_SHORT; /* counted, and not called missing */
    }
    if (d->v[0] || (d->v[1] && d->reason != PPC_RFW_SHORT)) {
        d->verdict = PPC_RFV_DIFFERS;
    } else if (d->reason == PPC_RFW_SHORT) {
        d->verdict = PPC_RFV_CANT_TELL;
    } else {
        d->verdict = PPC_RFV_SAME;
    }
    if (d->v[0] && a->dev_total - a->dev_random > a->ndev) {
        d->partly = 1; /* the reference had more than it keeps: a new one may have been among them */
    }
}

int ppc_ref_same_gateway(const struct ppc_ref *a, const struct ppc_ref *b)
{
    return a->have_gw && b->have_gw && a->have_gw_mac && b->have_gw_mac && memcmp(a->gw_ip, b->gw_ip, 4) == 0 &&
           memcmp(a->gw_mac, b->gw_mac, 6) == 0;
}

void ppc_ref_compare(const struct ppc_ref *then, const struct ppc_ref *now, struct ppc_ref_cmp out[PPC_RFR_COUNT])
{
    unsigned i;

    memset(out, 0, sizeof(*out) * PPC_RFR_COUNT);
    for (i = 0; i < PPC_RFR_COUNT; i++) {
        out[i].row = (uint8_t)i;
    }
    compare_dns(then, now, out);
    compare_net(then, now, out);
}

static unsigned tell(ppc_ref_named_fn fn, void *ctx, unsigned row, unsigned now, const uint8_t ip[4], const uint8_t mac[6])
{
    struct ppc_ref_named n;

    memset(&n, 0, sizeof(n));
    n.row = (uint8_t)row;
    n.now = (uint8_t)now;
    if (ip) {
        snprintf(n.ip, sizeof(n.ip), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    }
    if (mac) {
        snprintf(n.mac, sizeof(n.mac), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    fn(ctx, &n);
    return 1;
}

unsigned ppc_ref_names(const struct ppc_ref *then, const struct ppc_ref *now, ppc_ref_named_fn fn, void *ctx)
{
    struct ppc_ref_cmp c[PPC_RFR_COUNT];
    const struct ppc_ref *side[2] = { then, now };
    unsigned total = 0;
    unsigned k;
    uint32_t i;

    ppc_ref_compare(then, now, c);
    if (c[PPC_RFR_GATEWAY].verdict != PPC_RFV_CANT_TELL) {
        for (k = 0; k < 2; k++) {
            total += tell(fn, ctx, PPC_RFR_GATEWAY, k, side[k]->gw_ip, side[k]->have_gw_mac ? side[k]->gw_mac : NULL);
        }
    }
    for (k = 2; k-- > 0;) { /* what is new first */
        const struct ppc_ref *r = side[k];
        const struct ppc_ref *o = side[!k];
        unsigned n = 0;

        for (i = 0; c[PPC_RFR_DHCP].verdict == PPC_RFV_DIFFERS && i < r->nsrv; i++) {
            if (!has_srv(o, &r->srv[i])) {
                total += tell(fn, ctx, PPC_RFR_DHCP, k, r->srv[i].ip, r->srv[i].mac);
            }
        }
        if (c[PPC_RFR_DEVICES].verdict != PPC_RFV_DIFFERS || (!k && c[PPC_RFR_DEVICES].reason == PPC_RFW_SHORT)) {
            continue;
        }
        for (i = 0; i < r->ndev && n < PPC_REF_NAMED; i++) {
            if (listed(&r->dev[i]) && !find_dev(o, r->dev[i].mac)) {
                n += tell(fn, ctx, PPC_RFR_DEVICES, k, r->dev[i].have_ip ? r->dev[i].ip : NULL, r->dev[i].mac);
            }
        }
        total += n;
    }
    return total;
}
