/*
 * PacketShark FLOW in words. See psk_flow.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_flow.h"

#include <arpa/inet.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "
#define BOTH " \xe2\x87\x84 " /* ⇄ */
#define TO " \xe2\x86\x92 "   /* → */

/* ---- small helpers ----------------------------------------------------------------------------- */

/* A count, its groups of three held together by no-break spaces (U+00A0):
 * a wrapping line never breaks "1 251" between its groups. */
static const char *count(uint64_t n, char *buf, size_t buflen)
{
    char plain[32];
    size_t o = 0;
    const char *s;

    psk_fmt_count(n, plain, sizeof(plain));
    for (s = plain; *s && o + 3 < buflen; s++) {
        if (*s == ' ') {
            buf[o++] = '\xc2';
            buf[o++] = '\xa0';
        } else {
            buf[o++] = *s;
        }
    }
    buf[o] = '\0';
    return buf;
}

/* More words at the end of a buffer, cut where it is full. */
static void more(char *buf, size_t buflen, const char *fmt, ...)
{
    size_t len = strlen(buf);
    va_list ap;

    if (len + 1 >= buflen) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf + len, buflen - len, fmt, ap);
    va_end(ap);
}

/* A part of a line, after a middle dot when it is not the first. */
static void part(char *buf, size_t buflen, const char *fmt, ...)
{
    size_t len = strlen(buf);
    va_list ap;

    if (len + 1 >= buflen) {
        return;
    }
    if (len) {
        snprintf(buf + len, buflen - len, DOT);
        len = strlen(buf);
        if (len + 1 >= buflen) {
            return;
        }
    }
    va_start(ap, fmt);
    vsnprintf(buf + len, buflen - len, fmt, ap);
    va_end(ap);
}

/* ---- lines in parts ------------------------------------------------------------------------------ */

static void parts_init(struct psk_flow_parts *ps, const char *sep)
{
    memset(ps, 0, sizeof(*ps));
    snprintf(ps->sep, sizeof(ps->sep), "%s", sep);
}

static void parts_add(struct psk_flow_parts *ps, const char *fmt, ...)
{
    va_list ap;

    if (ps->n >= PSK_FLOW_PARTS) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(ps->p[ps->n], sizeof(ps->p[0]), fmt, ap);
    va_end(ap);
    ps->n++;
}

const char *psk_flow_join(const struct psk_flow_parts *ps, char *buf, size_t buflen)
{
    unsigned i;

    buf[0] = '\0';
    for (i = 0; i < ps->n; i++) {
        more(buf, buflen, "%s%s", i ? ps->sep : "", ps->p[i]);
    }
    return buf;
}

static bool in_buffer(const struct psk_model *m, uint32_t seq)
{
    return seq != 0 && m->c.first_seq != 0 && seq >= m->c.first_seq && seq <= m->c.last_seq;
}

static const char *plural(uint64_t n, const char *one, const char *many)
{
    return n == 1 ? one : many;
}

const char *psk_flow_kind_word(unsigned tag)
{
    return tag == PSK_TAG_SEEN ? "SEEN" : tag == PSK_TAG_INFERRED ? "INFERRED" : tag == PSK_TAG_ADVERTISED ? "ADVERTISED" : "";
}

/* ---- figures ----------------------------------------------------------------------------------- */

const char *psk_flow_fmt_dur(uint64_t us, char *buf, size_t buflen)
{
    uint64_t s = us / 1000000u;

    if (us < 10000000ull) {
        return psk_fmt_ms(us, buf, buflen); /* "0.4 MS", "23 MS", "4.2 S" */
    }
    if (s < 60u) {
        snprintf(buf, buflen, "%u S", (unsigned)s);
    } else if (s < 3600u) {
        if (s % 60u) {
            snprintf(buf, buflen, "%u MIN %u S", (unsigned)(s / 60u), (unsigned)(s % 60u));
        } else {
            snprintf(buf, buflen, "%u MIN", (unsigned)(s / 60u));
        }
    } else {
        snprintf(buf, buflen, "%u H %02u MIN", (unsigned)(s / 3600u), (unsigned)(s / 60u % 60u));
    }
    return buf;
}

const char *psk_flow_fmt_at(uint64_t us, char *buf, size_t buflen)
{
    uint64_t ms = us / 1000u;

    snprintf(buf, buflen, "%02llu:%02llu.%03llu", (unsigned long long)(ms / 60000u),
             (unsigned long long)(ms / 1000u % 60u), (unsigned long long)(ms % 1000u));
    return buf;
}

/* ---- the list's questions ---------------------------------------------------------------------- */

const char *psk_flow_sort_word(unsigned chip)
{
    static const char *const w[PSK_FSORTS] = { "BYTES", "RATE", "RECENT", "LONGEST" };

    return chip < PSK_FSORTS ? w[chip] : "BYTES";
}

const char *psk_flow_filt_word(unsigned chip)
{
    static const char *const w[PSK_FFILTS] = { "ALL", "TCP", "UDP", "MINE", "ENDED" };

    return chip < PSK_FFILTS ? w[chip] : "ALL";
}

void psk_flow_query(unsigned sort, unsigned filt, const char *host, uint32_t offset, struct ppc_flow_query *q)
{
    static const uint8_t order[PSK_FSORTS] = { PPC_FS_BYTES, PPC_FS_RATE, PPC_FS_RECENT, PPC_FS_DURATION };

    memset(q, 0, sizeof(*q));
    q->sort = order[sort < PSK_FSORTS ? sort : 0];
    q->scope = PPC_FSC_ALL;
    q->state = PPC_FST_ALL;
    switch (filt) {
    case PSK_FFILT_TCP:
        q->l4 = 6;
        break;
    case PSK_FFILT_UDP:
        q->l4 = 17;
        break;
    case PSK_FFILT_MINE:
        q->scope = PPC_FSC_OWN;
        break;
    case PSK_FFILT_ENDED:
        q->state = PPC_FST_ENDED;
        break;
    default:
        break;
    }
    if (host && host[0]) {
        if (inet_pton(AF_INET, host, q->host) == 1) {
            q->host_len = 4;
        } else if (inet_pton(AF_INET6, host, q->host) == 1) {
            q->host_len = 16;
        } else {
            memset(q->host, 0, sizeof(q->host));
        }
    }
    q->offset = offset;
    q->count = PPC_FLOW_WIRE_ROWS;
}

unsigned psk_flow_talk_sort(unsigned sort)
{
    return sort == PSK_FSORT_RATE ? PPC_FS_RATE : sort == PSK_FSORT_RECENT ? PPC_FS_RECENT : PPC_FS_BYTES;
}

/* ---- a flow in a row ---------------------------------------------------------------------------- */

unsigned psk_flow_class(uint8_t l4, uint8_t service)
{
    switch (service) {
    case PPC_SVC_DNS:
    case PPC_SVC_MDNS:
    case PPC_SVC_LLMNR:
    case PPC_SVC_DOT:
        return PPC_CLASS_DNS;
    case PPC_SVC_DHCP:
    case PPC_SVC_DHCP6:
        return PPC_CLASS_DHCP;
    default:
        break;
    }
    switch (l4) {
    case 6:
        return PPC_CLASS_TCP;
    case 17:
        return PPC_CLASS_UDP;
    case 1:
        return PPC_CLASS_ICMP;
    case 58:
        return PPC_CLASS_IPV6; /* ICMPv6 is drawn in IPv6's green (DS §59.2) */
    default:
        return PPC_CLASS_OTHER;
    }
}

/* The server's port: b's, the end that did not begin it; a's without one. */
static unsigned server_port(const struct ppc_evt_flow_row *r)
{
    return r->b_port ? r->b_port : r->a_port;
}

const char *psk_flow_service(const struct ppc_evt_flow_row *r, char *buf, size_t buflen)
{
    unsigned s = r->service;

    if (r->l4 == 1 || s == PPC_SVC_ICMP) {
        snprintf(buf, buflen, "ICMP");
    } else if (r->l4 == 58 || s == PPC_SVC_ICMP6) {
        snprintf(buf, buflen, "ICMPV6");
    } else if (s == PPC_SVC_OTHER_TCP || (s == PPC_SVC_NONE && r->l4 == 6)) {
        snprintf(buf, buflen, "TCP %u", server_port(r));
    } else if (s == PPC_SVC_OTHER_UDP || (s == PPC_SVC_NONE && r->l4 == 17)) {
        snprintf(buf, buflen, "UDP %u", server_port(r));
    } else if (s == PPC_SVC_OTHER_IP || s == PPC_SVC_NONE || s >= PPC_SVC_COUNT) {
        snprintf(buf, buflen, "IP %u", (unsigned)r->l4);
    } else {
        snprintf(buf, buflen, "%s", ppc_flow_service_word(s));
    }
    return buf;
}

bool psk_flow_service_inferred(const struct ppc_evt_flow_row *r)
{
    return r->l4 == 6 || r->l4 == 17;
}

void psk_flow_title_parts(const struct ppc_evt_flow_row *r, struct psk_flow_parts *out)
{
    char s[32];

    parts_init(out, " ");
    parts_add(out, "%s \xe2\x87\x84", r->a);
    parts_add(out, "%s", r->b);
    parts_add(out, "\xc2\xb7 %s", psk_flow_service(r, s, sizeof(s)));
}

const char *psk_flow_title(const struct ppc_evt_flow_row *r, char *buf, size_t buflen)
{
    struct psk_flow_parts ps;

    psk_flow_title_parts(r, &ps);
    return psk_flow_join(&ps, buf, buflen);
}

const char *psk_flow_state_word(const struct ppc_evt_flow_row *r)
{
    switch (r->tcp) {
    case PPC_FT_SYN:
    case PPC_FT_SYNACK:
        return r->flags & PPC_FF_ENDED ? "ENDED" : "OPENING";
    case PPC_FT_OPEN:
        return r->flags & PPC_FF_ENDED ? "ENDED" : "OPEN";
    case PPC_FT_CLOSING:
        return r->flags & PPC_FF_ENDED ? "ENDED" : "CLOSING";
    case PPC_FT_CLOSED:
        return "CLOSED";
    case PPC_FT_RESET:
        return "RESET";
    default:
        return r->flags & PPC_FF_ENDED ? "ENDED" : "ACTIVE";
    }
}

void psk_flow_figure_parts(const struct ppc_evt_flow_row *r, struct psk_flow_parts *out)
{
    char a[32];

    parts_init(out, DOT);
    parts_add(out, "%s", psk_fmt_bytes(r->bytes_ab + r->bytes_ba, a, sizeof(a)));
    parts_add(out, "%s PKT", count((uint64_t)r->pkts_ab + r->pkts_ba, a, sizeof(a)));
    if (r->rate_bps && !(r->flags & PPC_FF_ENDED)) {
        parts_add(out, "%s", psk_fmt_bits(r->rate_bps, a, sizeof(a)));
    }
    parts_add(out, "%s", psk_flow_fmt_dur(r->last_us >= r->first_us ? r->last_us - r->first_us : 0, a, sizeof(a)));
    parts_add(out, "%s", psk_flow_state_word(r));
    if (r->flags & PPC_FF_PARTIAL) {
        parts_add(out, "PARTIAL");
    }
}

const char *psk_flow_figures(const struct ppc_evt_flow_row *r, char *buf, size_t buflen)
{
    struct psk_flow_parts ps;

    psk_flow_figure_parts(r, &ps);
    return psk_flow_join(&ps, buf, buflen);
}

/* ---- the list's state, the talkers, the services ------------------------------------------------- */

const char *psk_flow_page_words(const struct psk_flow_page *p, char *buf, size_t buflen)
{
    char a[24];
    char b[24];
    char c[24];

    if (p->nrows == 0) {
        buf[0] = '\0';
    } else if (p->head.offset == 0 && p->head.total <= p->nrows) {
        snprintf(buf, buflen, "%s %s", count(p->nrows, a, sizeof(a)), plural(p->nrows, "FLOW", "FLOWS"));
    } else {
        snprintf(buf, buflen, "%s-%s OF %s", count((uint64_t)p->head.offset + 1u, a, sizeof(a)),
                 count((uint64_t)p->head.offset + p->nrows, b, sizeof(b)), count(p->head.total, c, sizeof(c)));
    }
    return buf;
}

const char *psk_flow_list_empty(const struct psk_model *m, unsigned filt, const char *host, char *buf, size_t buflen)
{
    buf[0] = '\0';
    if (m->have_flows && m->flows.nrows > 0) {
        return buf;
    }
    if (!m->have_flows) {
        snprintf(buf, buflen, "READING WHAT THE CAPTURE HAS SEEN");
    } else if (!m->have_flow || m->ft.flows == 0) {
        snprintf(buf, buflen, "NO FLOW SEEN YET");
    } else {
        snprintf(buf, buflen, "NO FLOW MATCHES");
        if (filt != PSK_FFILT_ALL) {
            more(buf, buflen, ": %s", psk_flow_filt_word(filt));
        }
        if (host && host[0]) {
            more(buf, buflen, "%s%s", filt != PSK_FFILT_ALL ? DOT : ": ", host);
        }
    }
    return buf;
}

const char *psk_flow_talk_empty(const struct psk_model *m, char *buf, size_t buflen)
{
    buf[0] = '\0';
    if (!m->have_talk) {
        snprintf(buf, buflen, "READING WHAT THE CAPTURE HAS SEEN");
    } else if (m->talk.n == 0) {
        snprintf(buf, buflen, "NO ADDRESS SEEN YET");
    }
    return buf;
}

const char *psk_flow_svc_empty(const struct psk_model *m, char *buf, size_t buflen)
{
    buf[0] = '\0';
    if (!m->have_svc) {
        snprintf(buf, buflen, "READING WHAT THE CAPTURE HAS SEEN");
    } else if (m->svc.n == 0) {
        snprintf(buf, buflen, "NO FLOW SEEN YET");
    }
    return buf;
}

void psk_flow_talker_parts(const struct ppc_evt_flow_talker *t, struct psk_flow_parts *l1, struct psk_flow_parts *l2)
{
    char a[32];

    parts_init(l1, " ");
    parts_add(l1, "%s", t->ip);
    if (t->flags & PPC_FTK_OWN) {
        parts_add(l1, "\xc2\xb7 THIS DEVICE");
    } else if (t->flags & PPC_FTK_GROUP) {
        parts_add(l1, "\xc2\xb7 BROADCAST OR MULTICAST");
    }
    parts_init(l2, DOT);
    parts_add(l2, "OUT %s", psk_fmt_bytes(t->bytes_out, a, sizeof(a)));
    parts_add(l2, "IN %s", psk_fmt_bytes(t->bytes_in, a, sizeof(a)));
    parts_add(l2, "%s %s", count(t->flows, a, sizeof(a)), plural(t->flows, "FLOW", "FLOWS"));
    parts_add(l2, "%s %s", count(t->peers, a, sizeof(a)), plural(t->peers, "PEER", "PEERS"));
    if (t->rate_bps) {
        parts_add(l2, "%s", psk_fmt_bits(t->rate_bps, a, sizeof(a)));
    }
}

void psk_flow_talker_lines(const struct ppc_evt_flow_talker *t, char *l1, size_t n1, char *l2, size_t n2)
{
    struct psk_flow_parts p1;
    struct psk_flow_parts p2;

    psk_flow_talker_parts(t, &p1, &p2);
    psk_flow_join(&p1, l1, n1);
    psk_flow_join(&p2, l2, n2);
}

void psk_flow_svc_parts(const struct ppc_evt_flow_svc *s, struct psk_flow_parts *l2)
{
    char a[32];

    parts_init(l2, DOT);
    parts_add(l2, "%s", psk_fmt_bytes(s->bytes, a, sizeof(a)));
    parts_add(l2, "%s %s", count(s->flows, a, sizeof(a)), plural(s->flows, "FLOW", "FLOWS"));
    parts_add(l2, "%s PKT", count(s->packets, a, sizeof(a)));
}

unsigned psk_flow_svc_kind(unsigned service)
{
    return service == PPC_SVC_ICMP || service == PPC_SVC_ICMP6 || service == PPC_SVC_OTHER_IP ? PSK_TAG_SEEN
                                                                                              : PSK_TAG_INFERRED;
}

void psk_flow_svc_lines(const struct ppc_evt_flow_svc *s, char *l1, size_t n1, char *l2, size_t n2)
{
    struct psk_flow_parts p2;

    snprintf(l1, n1, "%s", ppc_flow_service_word(s->service));
    psk_flow_svc_parts(s, &p2);
    psk_flow_join(&p2, l2, n2);
}

uint64_t psk_flow_talk_max(const struct psk_model *m)
{
    uint64_t max = 0;
    uint32_t i;

    for (i = 0; i < m->talk.n && i < PPC_FLOW_WIRE_TALKERS; i++) {
        uint64_t v = m->talk.t[i].bytes_in > m->talk.t[i].bytes_out ? m->talk.t[i].bytes_in : m->talk.t[i].bytes_out;

        max = v > max ? v : max;
    }
    return max;
}

/* ---- the totals ------------------------------------------------------------------------------------ */

void psk_flow_headline_parts(const struct psk_model *m, struct psk_flow_parts *line)
{
    const struct ppc_flow_totals *t = &m->ft;
    char a[32];

    parts_init(line, DOT);
    if (!m->have_flow) {
        parts_add(line, "COUNTING FROM THE FIRST SECOND");
        return;
    }
    parts_add(line, "%s %s SEEN", count(t->flows, a, sizeof(a)), plural(t->flows, "FLOW", "FLOWS"));
    parts_add(line, "%s %s", count(t->hosts, a, sizeof(a)), plural(t->hosts, "HOST", "HOSTS"));
    parts_add(line, "%s", psk_fmt_bytes(t->bytes, a, sizeof(a)));
    parts_add(line, "PEAK %s", psk_fmt_bits(t->peak_bps, a, sizeof(a)));
}

static bool capturing(const struct psk_model *m)
{
    return m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;
}

void psk_flow_headline(const struct psk_model *m, char *active, size_t na, char *rate, size_t nr, char *line,
                       size_t nl)
{
    struct psk_flow_parts ps;

    count(m->have_flow ? m->ft.active : 0, active, na);
    psk_fmt_bits(!m->have_flow ? 0 : capturing(m) ? m->ft.rate_bps : m->ft.peak_bps, rate, nr);
    psk_flow_headline_parts(m, &ps);
    psk_flow_join(&ps, line, nl);
}

void psk_flow_headline_captions(const struct psk_model *m, const char **active, const char **rate)
{
    bool now = capturing(m);

    *active = now ? "ACTIVE FLOWS" : "ACTIVE AT THE END";
    *rate = now ? "NOW" : "PEAK";
}

const char *psk_flow_live(const struct psk_model *m, char *buf, size_t buflen)
{
    char a[32];
    char b[32];
    bool running = m->state == PPC_STATE_CAPTURING || m->state == PPC_STATE_HOLD;

    buf[0] = '\0';
    if (m->air) {
        return buf;
    }
    if (m->mirror && m->ft.others == 0) {
        /* MIRROR (ADR-016 amendment 12, rule 90): what the port has shown so
         * far, and after a while the question it raises; not a verdict */
        snprintf(buf, buflen, "%s",
                 m->c.elapsed_ms < PSK_MIRROR_ASK_MS ? "NO TRAFFIC BETWEEN OTHERS YET"
                                                     : "NONE BETWEEN OTHERS YET" DOT "IS THIS THE MIRROR'S PORT?");
        return buf;
    }
    if (!m->have_flow || m->ft.flows == 0) {
        snprintf(buf, buflen, "NO FLOW SEEN YET");
    } else if (running) {
        snprintf(buf, buflen, "%s ACTIVE" DOT "%s", count(m->ft.active, a, sizeof(a)),
                 psk_fmt_bits(m->ft.rate_bps, b, sizeof(b)));
    } else {
        snprintf(buf, buflen, "%s %s SEEN" DOT "PEAK %s", count(m->ft.flows, a, sizeof(a)),
                 plural(m->ft.flows, "FLOW", "FLOWS"), psk_fmt_bits(m->ft.peak_bps, b, sizeof(b)));
    }
    return buf;
}

const char *psk_flow_summary(const struct psk_model *m, char *buf, size_t buflen)
{
    const struct ppc_flow_totals *t = &m->ft;
    char a[32];

    buf[0] = '\0';
    if (m->air) {
        return buf;
    }
    if (!m->have_flow) {
        snprintf(buf, buflen, "NOT COUNTED");
        return buf;
    }
    if (t->flows == 0) {
        snprintf(buf, buflen, "NONE SEEN");
        return buf;
    }
    part(buf, buflen, "%s %s", count(t->flows, a, sizeof(a)), plural(t->flows, "FLOW", "FLOWS"));
    part(buf, buflen, "%s %s", count(t->hosts, a, sizeof(a)), plural(t->hosts, "HOST", "HOSTS"));
    part(buf, buflen, "%s", psk_fmt_bytes(t->bytes, a, sizeof(a)));
    part(buf, buflen, "PEAK %s", psk_fmt_bits(t->peak_bps, a, sizeof(a)));
    if (t->blinded) {
        part(buf, buflen, "SOME FLOWS PARTIAL");
    }
    return buf;
}

/* ---- what this can and cannot tell ----------------------------------------------------------------- */

const char *psk_flow_visibility(const struct psk_model *m, char *buf, size_t buflen)
{
    if (m->mirror) {
        snprintf(buf, buflen,
                 "AS THE SWITCH COPIED IT: WHAT IT DID NOT COPY, OR LOST WHEN THE COPIES CAME FASTER THAN THIS PORT'S LINK, "
                 "IS NOT COUNTED HERE");
    } else if (m->have_flow && m->ft.others > 0) {
        snprintf(buf, buflen,
                 "UNICAST BETWEEN OTHER DEVICES WAS SEEN HERE" DOT "THIS PORT MAY BE A MIRROR PORT OR A HUB'S");
    } else if (strncmp(m->iface, "wlan", 4) == 0) {
        snprintf(buf, buflen,
                 "ON WI-FI THIS DEVICE SEES ITS OWN CONVERSATIONS AND THE NETWORK'S BROADCAST AND MULTICAST" DOT
                 "OTHERS' UNICAST DOES NOT REACH IT");
    } else {
        snprintf(buf, buflen,
                 "THIS PORT SEES THIS DEVICE'S CONVERSATIONS AND OTHERS' BROADCAST AND MULTICAST" DOT
                 "OTHERS' UNICAST NEEDS A MIRROR PORT");
    }
    return buf;
}

const char *psk_flow_limits(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen)
{
    const struct ppc_flow_totals *t = &m->ft;
    char a[32];

    psk_flow_visibility(m, buf, buflen);
    more(buf, buflen,
         "\nServices are inferred from ports: a port says what usually runs there, not what a flow carries. Names "
         "come from DNS answers this capture saw; another name may map to the same address. Which end began a flow "
         "is seen only when its SYN was captured; otherwise it is inferred. A flow silent for 120 s is taken as "
         "ended.");
    if (m->have_flow && (t->asked || t->not_asked)) {
        more(buf, buflen, " SERVER NAMES: %s read from TLS connections,", count(t->asked, a, sizeof(a)));
        more(buf, buflen, " %s without one (none said, or its message was not seen whole).", count(t->not_asked, a, sizeof(a)));
    }
    if (m->have_flow && t->blinded) {
        more(buf, buflen, " Frames passed unseen %s %s (HOLD, shedding, kernel drops): flows of those moments are "
                          "PARTIAL and their counts are low.",
             count(t->blinded, a, sizeof(a)), plural(t->blinded, "time", "times"));
    } else {
        more(buf, buflen, " No count is claimed complete.");
    }
    if (m->have_flow && t->replaced) {
        more(buf, buflen, " %s %s let go for room; the table holds 4 096.", count(t->replaced, a, sizeof(a)),
             plural(t->replaced, "flow was", "flows were"));
    }
    if (m->have_flow && t->non_ip) {
        more(buf, buflen, " %s %s in no flow (ARP, LLDP and others).", count(t->non_ip, a, sizeof(a)),
             plural(t->non_ip, "frame was", "frames were"));
    }
    if (cfilter != PPC_CFILTER_ALL) {
        more(buf, buflen, " The capture filter %s keeps other traffic out.", psk_cfilter_label((enum ppc_cfilter)cfilter));
    }
    return buf;
}

/* ---- the map ------------------------------------------------------------------------------------------- */

#define MAP_ADDRS (2 * PPC_FLOW_WIRE_ROWS)

struct map_addr {
    const char *addr;
    uint64_t bytes;
    bool group;
};

static int addr_index(struct map_addr *v, unsigned *n, const char *addr)
{
    unsigned i;

    for (i = 0; i < *n; i++) {
        if (strcmp(v[i].addr, addr) == 0) {
            return (int)i;
        }
    }
    if (*n >= MAP_ADDRS || !addr[0]) {
        return -1;
    }
    v[*n].addr = addr;
    v[*n].bytes = 0;
    v[*n].group = false;
    return (int)(*n)++;
}

static bool talker_own(const struct psk_flow_talk *talk, const char *addr)
{
    uint32_t i;

    for (i = 0; talk && i < talk->n && i < PPC_FLOW_WIRE_TALKERS; i++) {
        if ((talk->t[i].flags & PPC_FTK_OWN) && strcmp(talk->t[i].ip, addr) == 0) {
            return true;
        }
    }
    return false;
}

static int node_of(const struct psk_flow_map *mp, const char *addr)
{
    unsigned i;

    for (i = 0; i < mp->nn; i++) {
        if (strcmp(mp->node[i].addr, addr) == 0) {
            return (int)i;
        }
    }
    return -1;
}

void psk_flow_map(const struct psk_flow_page *p, const struct psk_flow_talk *talk, unsigned ring,
                  struct psk_flow_map *out)
{
    struct map_addr v[MAP_ADDRS];
    uint64_t edge_flow_max[PSK_MAP_EDGES];
    bool taken[MAP_ADDRS];
    unsigned n = 0;
    unsigned i;
    int centre = -1;

    memset(out, 0, sizeof(*out));
    memset(taken, 0, sizeof(taken));
    out->ring = ring < PSK_MAP_RING ? ring : PSK_MAP_RING;
    if (!p) {
        return;
    }
    out->of = p->nrows < PPC_FLOW_WIRE_ROWS ? p->nrows : PPC_FLOW_WIRE_ROWS;
    for (i = 0; i < out->of; i++) {
        const struct ppc_evt_flow_row *r = &p->row[i];
        uint64_t bytes = r->bytes_ab + r->bytes_ba;
        int ia = addr_index(v, &n, r->a);
        int ib = addr_index(v, &n, r->b);

        if (ia >= 0) {
            v[ia].bytes += bytes;
        }
        if (ib >= 0) {
            v[ib].bytes += bytes;
            if (r->flags & PPC_FF_GROUP) {
                v[ib].group = true;
            }
        }
    }
    /* The centre: this device's busiest address, else the busiest. */
    for (i = 0; i < n; i++) {
        if (talker_own(talk, v[i].addr) && (centre < 0 || v[i].bytes > v[centre].bytes)) {
            centre = (int)i;
        }
    }
    out->around_own = centre >= 0;
    if (centre < 0) {
        for (i = 0; i < n; i++) {
            if (centre < 0 || v[i].bytes > v[centre].bytes) {
                centre = (int)i;
            }
        }
    }
    if (centre < 0) {
        return;
    }
    /* The centre first, then the busiest others, at most `ring`. */
    for (i = 0; i <= out->ring; i++) {
        int best = -1;
        unsigned k;

        if (i == 0) {
            best = centre;
        } else {
            for (k = 0; k < n; k++) {
                if (!taken[k] && (best < 0 || v[k].bytes > v[best].bytes)) {
                    best = (int)k;
                }
            }
        }
        if (best < 0) {
            break;
        }
        taken[best] = true;
        snprintf(out->node[out->nn].addr, sizeof(out->node[0].addr), "%s", v[best].addr);
        out->node[out->nn].bytes = v[best].bytes;
        out->node[out->nn].own = talker_own(talk, v[best].addr);
        out->node[out->nn].group = v[best].group;
        if (v[best].bytes > out->node_max) {
            out->node_max = v[best].bytes;
        }
        out->nn++;
    }
    /* A line for each pair of shown addresses with flows between them. */
    memset(edge_flow_max, 0, sizeof(edge_flow_max));
    for (i = 0; i < out->of; i++) {
        const struct ppc_evt_flow_row *r = &p->row[i];
        uint64_t bytes = r->bytes_ab + r->bytes_ba;
        int a = node_of(out, r->a);
        int b = node_of(out, r->b);
        unsigned k;

        if (a < 0 || b < 0 || a == b) {
            continue;
        }
        if (a > b) {
            int t = a;

            a = b;
            b = t;
        }
        for (k = 0; k < out->ne; k++) {
            if (out->edge[k].a == a && out->edge[k].b == b) {
                break;
            }
        }
        if (k == out->ne) {
            if (out->ne >= PSK_MAP_EDGES) {
                continue;
            }
            out->ne++;
            out->edge[k].a = (uint8_t)a;
            out->edge[k].b = (uint8_t)b;
        }
        out->edge[k].bytes += bytes;
        out->edge[k].flows++;
        if (bytes >= edge_flow_max[k]) {
            edge_flow_max[k] = bytes;
            out->edge[k].cls = (uint8_t)psk_flow_class(r->l4, r->service);
        }
        out->shown++;
    }
    for (i = 0; i < out->ne; i++) {
        if (out->edge[i].bytes > out->edge_max) {
            out->edge_max = out->edge[i].bytes;
        }
    }
}

int32_t psk_flow_map_scale(uint64_t v, uint64_t max, int32_t min_px, int32_t max_px)
{
    double f;

    if (v == 0 || max == 0) {
        return min_px;
    }
    if (v >= max) {
        return max_px;
    }
    /* By the square root: a circle's area (a line's weight) follows the
     * bytes, so the busiest stand apart and a trickle stays visible. */
    f = sqrt((double)v / (double)max);
    return min_px + (int32_t)((double)(max_px - min_px) * f + 0.5);
}

const char *psk_flow_map_caption(const struct psk_model *m, const struct psk_flow_map *mp, char *buf, size_t buflen)
{
    char a[24];
    char b[24];

    buf[0] = '\0';
    if (mp->nn == 0) {
        snprintf(buf, buflen, "%s", m->have_flow && m->ft.flows ? "READING WHAT THE CAPTURE HAS SEEN" : "NO FLOW SEEN YET");
        return buf;
    }
    if (mp->around_own) {
        snprintf(buf, buflen, "THIS DEVICE AT THE CENTRE");
    } else {
        snprintf(buf, buflen, "AROUND %s, THE BUSIEST" DOT "THIS DEVICE IS NOT IN THE BUSIEST FLOWS", mp->node[0].addr);
    }
    part(buf, buflen, "%s OF %s %s DRAWN", count(mp->shown, a, sizeof(a)), count(mp->of, b, sizeof(b)),
         plural(mp->of, "FLOW", "FLOWS"));
    part(buf, buflen, "LINES BY BYTES");
    return buf;
}

/* ---- a flow's sheet ------------------------------------------------------------------------------------ */

static void end_addr(char *buf, size_t n, const char *addr, unsigned port, bool v6)
{
    if (!port) {
        snprintf(buf, n, "%s", addr);
    } else if (v6) {
        snprintf(buf, n, "[%s]:%u", addr, port);
    } else {
        snprintf(buf, n, "%s:%u", addr, port);
    }
}

static const char *proto_word(const struct ppc_evt_flow_row *r, char *buf, size_t buflen)
{
    switch (r->l4) {
    case 6:
        return "TCP";
    case 17:
        return "UDP";
    case 1:
        return "ICMP";
    case 58:
        return "ICMPV6";
    default:
        snprintf(buf, buflen, "IP %u", (unsigned)r->l4);
        return buf;
    }
}

static void tl_add(struct psk_flow_sheet *s, const struct psk_model *m, const char *what, uint32_t seq)
{
    struct psk_flow_tl *t;
    char a[24];

    if (s->ntl >= PSK_FLOW_TL || !seq) {
        return;
    }
    t = &s->tl[s->ntl++];
    snprintf(t->what, sizeof(t->what), "%s", what);
    if (in_buffer(m, seq)) {
        snprintf(t->when, sizeof(t->when), "PACKET #%s", count(seq, a, sizeof(a)));
        t->seq = seq;
    } else {
        snprintf(t->when, sizeof(t->when), "PACKET #%s" DOT "LEFT THE BUFFER", count(seq, a, sizeof(a)));
        t->seq = 0;
    }
}

static void evidence(const struct psk_model *m, char *buf, size_t n, uint32_t *out_seq, uint32_t seq, uint64_t us)
{
    char a[24];
    char b[24];

    *out_seq = 0;
    if (!seq) {
        snprintf(buf, n, "NOT KNOWN");
        return;
    }
    snprintf(buf, n, "#%s AT %s", count(seq, a, sizeof(a)), psk_flow_fmt_at(us, b, sizeof(b)));
    if (in_buffer(m, seq)) {
        *out_seq = seq;
    } else {
        more(buf, n, DOT "LEFT THE BUFFER");
    }
}

void psk_flow_sheet(const struct psk_model *m, unsigned cfilter, const struct psk_flow_one *f,
                    struct psk_flow_sheet *s)
{
    const struct ppc_evt_flow_detail *d = &f->d;
    const struct ppc_evt_flow_row *r = &d->row;
    bool v6 = r->ipv6 != 0;
    char a[32];
    char b[32];

    memset(s, 0, sizeof(*s));
    snprintf(s->title, sizeof(s->title), "%s" BOTH "%s", r->a, r->b);
    snprintf(s->sub, sizeof(s->sub), "%s" DOT "FLOW %u" DOT "FIRST AT %s", proto_word(r, a, sizeof(a)), (unsigned)r->id,
             psk_flow_fmt_at(r->first_us, b, sizeof(b)));

    /* The two ends, and which began it: SEEN only with its SYN. */
    end_addr(s->end[0].addr, sizeof(s->end[0].addr), r->a, r->a_port, v6);
    end_addr(s->end[1].addr, sizeof(s->end[1].addr), r->b, r->b_port, v6);
    switch (d->init_reason ? d->init_reason : (r->flags & PPC_FF_INIT_SEEN) ? 1u : 0u) {
    case 1:
        snprintf(s->end[0].role, sizeof(s->end[0].role), "BEGAN IT");
        s->end[0].tag = PSK_TAG_SEEN;
        snprintf(s->end[0].why, sizeof(s->end[0].why), "ITS SYN WAS SEEN");
        break;
    case 2:
        snprintf(s->end[0].role, sizeof(s->end[0].role), "BEGAN IT");
        s->end[0].tag = PSK_TAG_INFERRED;
        snprintf(s->end[0].why, sizeof(s->end[0].why),
                 "IT SENT THE FIRST PACKET SEEN" DOT "THE FLOW MAY HAVE BEGUN BEFORE THE CAPTURE");
        break;
    case 3:
        snprintf(s->end[0].role, sizeof(s->end[0].role), "BEGAN IT");
        s->end[0].tag = PSK_TAG_INFERRED;
        snprintf(s->end[0].why, sizeof(s->end[0].why), "IT USES AN EPHEMERAL PORT, AS A CLIENT DOES");
        break;
    default:
        snprintf(s->end[0].role, sizeof(s->end[0].role), "ONE END");
        s->end[0].tag = PSK_TAG_NONE;
        snprintf(s->end[0].why, sizeof(s->end[0].why), "WHICH END BEGAN IT IS NOT KNOWN");
        break;
    }
    snprintf(s->end[1].role, sizeof(s->end[1].role), "THE OTHER END");
    s->end[1].tag = PSK_TAG_SEEN;
    if (r->flags & PPC_FF_GROUP) {
        snprintf(s->end[1].why, sizeof(s->end[1].why), "A BROADCAST OR MULTICAST ADDRESS: MANY MAY HEAR IT");
    } else if (r->pkts_ba) {
        snprintf(s->end[1].why, sizeof(s->end[1].why), "%s %s FROM IT SEEN", count(r->pkts_ba, a, sizeof(a)),
                 plural(r->pkts_ba, "PACKET", "PACKETS"));
    } else {
        snprintf(s->end[1].why, sizeof(s->end[1].why), "NO PACKET FROM IT SEEN HERE");
    }

    /* The service: what a port usually carries. */
    psk_flow_service(r, s->service, sizeof(s->service));
    if (psk_flow_service_inferred(r)) {
        s->service_tag = PSK_TAG_INFERRED;
        if (r->service == PPC_SVC_OTHER_TCP || r->service == PPC_SVC_OTHER_UDP || r->service == PPC_SVC_NONE) {
            snprintf(s->service_why, sizeof(s->service_why), "NO SERVICE IS USUALLY TAKEN FOR PORT %u", server_port(r));
        } else {
            snprintf(s->service_why, sizeof(s->service_why), "INFERRED FROM PORT %u" DOT "A PORT SAYS WHAT USUALLY RUNS THERE",
                     server_port(r));
        }
    } else {
        s->service_tag = PSK_TAG_SEEN;
        snprintf(s->service_why, sizeof(s->service_why), "THE IP PROTOCOL, AS THE FRAMES SAY");
    }

    /* The name its client asked for (amendment 16, rule 109), else one from
     * a DNS answer this capture saw. */
    s->name_tag = PSK_TAG_INFERRED;
    if (d->asked[0]) {
        s->name_tag = PSK_TAG_SEEN;
        snprintf(s->name, sizeof(s->name), "%s", d->asked);
        snprintf(s->name_why, sizeof(s->name_why),
                 "ASKED FOR BY %s" DOT "THE CLIENT'S OWN WORDS" DOT "ENCRYPTED CLIENTHELLO MAY HIDE ANOTHER NAME", r->a);
        s->name_seq = in_buffer(m, d->asked_seq) ? d->asked_seq : 0;
    } else if ((r->flags & PPC_FF_NAMED) && r->name[0]) {
        snprintf(s->name, sizeof(s->name), "%s", r->name);
        snprintf(s->name_why, sizeof(s->name_why), "NAMED BY A DNS ANSWER" DOT "INFERRED: ANOTHER NAME MAY MAP TO IT");
        s->name_seq = in_buffer(m, d->name_seq) ? d->name_seq : 0;
    }

    /* Each way. */
    snprintf(s->dir[0], sizeof(s->dir[0]), "%s" TO "%s", r->a, r->b);
    snprintf(s->dir[1], sizeof(s->dir[1]), "%s" TO "%s", r->b, r->a);
    s->dir_bytes[0] = r->bytes_ab;
    s->dir_bytes[1] = r->bytes_ba;
    s->dir_pkts[0] = r->pkts_ab;
    s->dir_pkts[1] = r->pkts_ba;
    snprintf(s->dir_fig[0], sizeof(s->dir_fig[0]), "%s" DOT "%s PKT", psk_fmt_bytes(r->bytes_ab, a, sizeof(a)),
             count(r->pkts_ab, b, sizeof(b)));
    snprintf(s->dir_fig[1], sizeof(s->dir_fig[1]), "%s" DOT "%s PKT", psk_fmt_bytes(r->bytes_ba, a, sizeof(a)),
             count(r->pkts_ba, b, sizeof(b)));

    /* TCP's timeline, as its flags were seen. */
    if (r->l4 == 6) {
        tl_add(s, m, "SYN", d->syn_seq);
        tl_add(s, m, "SYN-ACK", d->synack_seq);
        if (d->handshake_us && s->ntl < PSK_FLOW_TL) {
            struct psk_flow_tl *t = &s->tl[s->ntl++];

            snprintf(t->what, sizeof(t->what), "HANDSHAKE");
            snprintf(t->when, sizeof(t->when), "%s", psk_fmt_ms(d->handshake_us, a, sizeof(a)));
        }
        tl_add(s, m, r->tcp == PPC_FT_RESET || (r->flags & PPC_FF_RESET) ? "RESET" : "FIN", d->end_seq);
        if ((r->flags & PPC_FF_MIDSTREAM) && s->ntl < PSK_FLOW_TL) {
            struct psk_flow_tl *t = &s->tl[s->ntl++];

            snprintf(t->what, sizeof(t->what), "MID-STREAM");
            snprintf(t->when, sizeof(t->when), "NO HANDSHAKE SEEN: BEGUN EARLIER OR UNSEEN");
        }
    }

    /* Ended, and how that is known. */
    if (r->flags & PPC_FF_ENDED) {
        snprintf(s->state, sizeof(s->state), "ENDED");
        if (r->tcp == PPC_FT_CLOSED) {
            s->state_tag = PSK_TAG_SEEN;
            snprintf(s->state_why, sizeof(s->state_why), "A FIN EACH WAY WAS SEEN");
        } else if (r->tcp == PPC_FT_RESET || (r->flags & PPC_FF_RESET)) {
            s->state_tag = PSK_TAG_SEEN;
            snprintf(s->state_why, sizeof(s->state_why), "A RESET WAS SEEN");
        } else {
            s->state_tag = PSK_TAG_INFERRED;
            snprintf(s->state_why, sizeof(s->state_why), "SILENT FOR 120 S: TAKEN AS ENDED");
        }
    } else {
        snprintf(s->state, sizeof(s->state), "STILL ACTIVE");
        s->state_tag = PSK_TAG_SEEN;
        snprintf(s->state_why, sizeof(s->state_why), "%s" DOT "LAST PACKET AT %s", psk_flow_state_word(r),
                 psk_flow_fmt_at(r->last_us, a, sizeof(a)));
    }
    if (r->flags & PPC_FF_PARTIAL) {
        snprintf(s->partial, sizeof(s->partial), "FRAMES PASSED UNSEEN: COUNTS ARE LOW");
    }
    if (r->retrans || r->resets) {
        s->marks[0] = '\0';
        if (r->retrans) {
            part(s->marks, sizeof(s->marks), "%s %s", count(r->retrans, a, sizeof(a)),
                 plural(r->retrans, "RETRANSMISSION", "RETRANSMISSIONS"));
        }
        if (r->resets) {
            part(s->marks, sizeof(s->marks), "%s %s", count(r->resets, a, sizeof(a)), plural(r->resets, "RESET", "RESETS"));
        }
        more(s->marks, sizeof(s->marks), " MARKED");
    } else {
        snprintf(s->marks, sizeof(s->marks), "NO RETRANSMISSION OR RESET MARKED");
    }
    if ((r->flags & PPC_FF_TRACKED) && f->have_series) {
        snprintf(s->series, sizeof(s->series), "THE LAST 60 S, EACH WAY" DOT "PEAK %s",
                 psk_fmt_bits(d->peak_bps, a, sizeof(a)));
    } else {
        snprintf(s->series, sizeof(s->series),
                 "NOT FOLLOWED SECOND BY SECOND NOW" DOT "THE 16 BUSIEST FLOWS OF THE LAST 10 S ARE");
    }
    evidence(m, s->first, sizeof(s->first), &s->first_seq, d->first_seq, r->first_us);
    evidence(m, s->last, sizeof(s->last), &s->last_seq, d->last_seq, r->last_us);
    snprintf(s->all, sizeof(s->all), "EVERY PACKET OF IT THE BUFFER HOLDS, BOTH WAYS");
    psk_flow_limits(m, cfilter, s->limits, sizeof(s->limits));
}

const char *psk_flow_sheet_state(bool have, bool gone)
{
    if (gone) {
        return "THE FLOW HAS LEFT THE HELPER'S TABLE" DOT "AS IT WAS LAST";
    }
    return have ? "" : "READING THE FLOW";
}

const char *psk_flow_filter_words(const struct ppc_evt_flow_row *r, char *buf, size_t buflen)
{
    snprintf(buf, buflen, "FLOW %u" DOT "%s" BOTH "%s", (unsigned)r->id, r->a, r->b);
    return buf;
}

/* ---- ways in from other pages ------------------------------------------------------------------------- */

const char *psk_flow_router(const struct psk_model *m)
{
    uint32_t i;

    for (i = 0; m->have_net_lists && i < m->net.nservers && i < PPC_NET_WIRE_SERVERS; i++) {
        if (m->net.srv[i].router[0]) {
            return m->net.srv[i].router;
        }
    }
    if (m->have_port_lists && m->port.nrtr > 0 && m->port.rtr[0].ip[0]) {
        return m->port.rtr[0].ip;
    }
    return NULL;
}

void psk_flow_go_line(struct psk_diag_line *l, bool router, const char *host)
{
    memset(l, 0, sizeof(*l));
    l->sev = PSK_SEV_NOTE;
    l->go = PSK_GO_FLOWS;
    l->tag = PSK_TAG_SEEN;
    snprintf(l->text, sizeof(l->text), "%s", router ? "FLOWS OF THE ROUTER" : "ITS FLOWS");
    snprintf(l->why, sizeof(l->why), "The conversations of %s in FLOWS: who it talked to, how much and over what, as seen here.",
             host);
    snprintf(l->host, sizeof(l->host), "%s", host);
}
