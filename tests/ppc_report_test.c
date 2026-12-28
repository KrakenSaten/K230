/*
 * PacketShark's session record (core/pocketpcap/ppc_report.c; R1.0;
 * docs/apps/packetshark/SESSION_RECORD.md; ADR-016 amendment 5, proposed).
 *
 * What is checked: the record is valid JSON (a strict parser here, not the
 * writer's own idea of it) for an empty capture, an Ethernet capture with
 * every analysis, and an AIR capture; the same tables give the same bytes;
 * evidence references say in_file, not_in_file or expired as the buffer has
 * it; nothing the record must never hold is in it (an AIR station's real
 * address, a network name under HEADERS (FULL keeps names, amendment 5), a
 * probed name, a DHCP host name, a WHEN
 * verdict); a station entry that is not a pseudonym is withheld and counted;
 * with every table full the record still fits PPC_REPORT_MAX, and a buffer
 * one byte short is refused whole, leaving nothing; the record's file name
 * follows the capture's; where a loss is counted and where it cannot be
 * (R3, schema version 2): a live interface's record says its losses are
 * counted at the capture socket, names what is not counted (the radio for
 * Wi-Fi and AIR, a mirror port's source when promiscuous, the interface,
 * its driver and its bus) and has the limitation for it; a replay names
 * none; no record claims every frame was seen. FLOW (schema version 4): a
 * flows object from a real engine fed frames - totals, the top flows with
 * their service marked inferred, who began them, their evidence as
 * references the file resolves, talkers and services - and no name a DNS
 * answer gave; null for AIR and without FLOW; with FLOW full the record
 * still fits.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_air.h"
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_evid.h"
#include "pocketpcap/ppc_intel.h"
#include "pocketpcap/ppc_net.h"
#include "pocketpcap/ppc_port.h"
#include "pocketpcap/ppc_report.h"
#include "pocketpcap/ppc_signals.h"
#include "pocketpcap/ppc_source.h"
#include "pocketpcap/ppc_stats.h"
#include "pocketpcap/ppc_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ppc_portframes.h"

static int failed;
static struct ppc_flow *flow_saturated(void);

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failed++;
    }
}

/* ---- a strict JSON parser: is it JSON, and only printable ASCII ------------------------ */

struct jp {
    const char *s;
    int depth;
    int bad;
};

static void ws(struct jp *p)
{
    while (*p->s == ' ' || *p->s == '\n' || *p->s == '\t' || *p->s == '\r') {
        p->s++;
    }
}

static void value(struct jp *p);

static void string(struct jp *p)
{
    if (*p->s != '"') {
        p->bad = 1;
        return;
    }
    p->s++;
    while (*p->s && *p->s != '"') {
        unsigned char c = (unsigned char)*p->s;

        if (c == '\\') {
            p->s++;
            if (*p->s != '"' && *p->s != '\\') {
                p->bad = 1;
                return;
            }
        } else if (c < 0x20 || c >= 0x7f) {
            p->bad = 1;
            return;
        }
        p->s++;
    }
    if (*p->s != '"') {
        p->bad = 1;
        return;
    }
    p->s++;
}

static void number(struct jp *p)
{
    int digits = 0;

    if (*p->s == '-') {
        p->s++;
    }
    if (*p->s == '0' && p->s[1] >= '0' && p->s[1] <= '9') {
        p->bad = 1; /* no leading zero */
        return;
    }
    while (*p->s >= '0' && *p->s <= '9') {
        p->s++;
        digits++;
    }
    if (!digits || *p->s == '.' || *p->s == 'e' || *p->s == 'E') {
        p->bad = 1; /* integers only */
    }
}

static void container(struct jp *p, char open, char close)
{
    int first = 1;

    p->s++;
    if (++p->depth > 32) {
        p->bad = 1;
        return;
    }
    ws(p);
    if (*p->s == close) {
        p->s++;
        p->depth--;
        return;
    }
    while (!p->bad) {
        if (!first) {
            if (*p->s != ',') {
                p->bad = 1;
                return;
            }
            p->s++;
            ws(p);
        }
        first = 0;
        if (open == '{') {
            string(p);
            ws(p);
            if (*p->s != ':') {
                p->bad = 1;
                return;
            }
            p->s++;
            ws(p);
        }
        value(p);
        ws(p);
        if (*p->s == close) {
            p->s++;
            p->depth--;
            return;
        }
    }
}

static void value(struct jp *p)
{
    if (p->bad) {
        return;
    }
    ws(p);
    switch (*p->s) {
    case '{':
        container(p, '{', '}');
        break;
    case '[':
        container(p, '[', ']');
        break;
    case '"':
        string(p);
        break;
    case 't':
        p->bad |= strncmp(p->s, "true", 4) != 0;
        p->s += 4;
        break;
    case 'f':
        p->bad |= strncmp(p->s, "false", 5) != 0;
        p->s += 5;
        break;
    case 'n':
        p->bad |= strncmp(p->s, "null", 4) != 0;
        p->s += 4;
        break;
    default:
        number(p);
        break;
    }
}

static int json_ok(const char *s)
{
    struct jp p = { s, 0, 0 };

    value(&p);
    ws(&p);
    return !p.bad && *p.s == '\0';
}

/* ---- the evidence references ----------------------------------------------------------- */

struct locator {
    const struct ppc_store *store;
    unsigned calls;
};

/* As the helper decides it: a packet with bytes is in the file, numbered
 * from the oldest packet with bytes; one whose bytes are gone is not; one
 * whose summary is gone has expired. */
static void locate(void *ctx, uint32_t seq, struct ppc_report_ref *out)
{
    struct locator *l = ctx;
    const struct ppc_record *r;
    uint32_t s;
    uint32_t frame = 0;

    l->calls++;
    out->where = PPC_RW_EXPIRED;
    out->frame = 0;
    r = l->store ? ppc_store_get(l->store, seq) : NULL;
    if (!r) {
        return;
    }
    if (r->cap_len == 0 || !ppc_store_has_bytes(l->store, r)) {
        out->where = PPC_RW_NOT_IN_FILE;
        return;
    }
    for (s = l->store->first_seq; s <= seq; s++) {
        const struct ppc_record *x = ppc_store_get(l->store, s);

        frame += x && x->cap_len > 0 && ppc_store_has_bytes(l->store, x);
    }
    out->where = PPC_RW_IN_FILE;
    out->frame = frame;
}

static char buf[PPC_REPORT_MAX];
static char buf2[PPC_REPORT_MAX];

static void base_in(struct ppc_report_in *in, const struct ppc_stats *st)
{
    memset(in, 0, sizeof(*in));
    in->stem = "capture-20261201-101500";
    in->version = "0.5.0";
    in->build = "r1test";
    in->iface = "eth0";
    in->speed = 100;
    in->keep = PPC_KEEP_HEADERS;
    in->cfilter = PPC_CFILTER_ALL;
    in->limit_s = 900;
    in->clock_set = 1;
    in->start_wall_s = 1796119200; /* 2026-12-01T10:00:00Z */
    in->stop_wall_s = 1796119260;
    in->duration_ms = 60000;
    in->reason = PPC_REASON_USER;
    in->losses_known = 1;
    in->st = st;
}

/* ---- an empty capture ------------------------------------------------------------------- */

static void test_empty(void)
{
    static struct ppc_stats st;
    struct ppc_report_in in;
    int n;

    ppc_stats_init(&st);
    base_in(&in, &st);
    in.in_file = 0;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("empty: a record is written", n > 0 && (size_t)n == strlen(buf));
    check("empty: it is JSON", json_ok(buf));
    check("empty: schema and version first",
          strncmp(buf, "{\"schema\":\"doors.packetshark.session\",\"schema_version\":6,", 57) == 0);
    check("empty: the session's id and both file names, the capture pcapng (schema 5)",
          strstr(buf, "\"id\":\"capture-20261201-101500\"") &&
              strstr(buf, "\"capture_file\":\"capture-20261201-101500.pcapng\"") &&
              strstr(buf, "\"record_file\":\"capture-20261201-101500.json\"") &&
              strstr(buf, "\"capture_format\":\"pcapng-ethernet\"") &&
              strstr(buf, "\"stopped_by\":\"user\",\"format\":\"pcapng\"}"));
    in.format = PPC_XF_PCAP;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("empty: a classic save names its .pcap and says pcap",
          n > 0 && json_ok(buf) && strstr(buf, "\"capture_file\":\"capture-20261201-101500.pcap\"") &&
              strstr(buf, "\"capture_format\":\"pcap-ethernet\"") && strstr(buf, "\"format\":\"pcap\"}") &&
              !strstr(buf, "pcapng"));
    in.format = PPC_XF_PCAPNG;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("empty: the wall clock in UTC", strstr(buf, "\"started_utc\":\"2026-12-01T10:00:00Z\"") &&
                                              strstr(buf, "\"stopped_utc\":\"2026-12-01T10:01:00Z\""));
    check("empty: no analysis says so, marks are null",
          strstr(buf, "\"analysis_unavailable\"") && strstr(buf, "\"marks\":null") &&
              strstr(buf, "\"not_analyzed\":[\"dns\",\"dhcp\",\"arp\",\"tcp\",\"marks\"]"));
    check("empty: the buffer is empty and nothing is in the file",
          strstr(buf, "\"first_packet\":0,\"last_packet\":0") && strstr(buf, "\"in_file\":0"));
    check("empty: ends with the object and a newline", buf[n - 2] == '}' && buf[n - 1] == '\n');
    in.stem = "../etc/passwd";
    check("a stem the helper does not make is refused", ppc_report_write(&in, buf, sizeof(buf)) < 0 && buf[0] == 0);
    in.stem = "capture-1";
    in.clock_set = 0;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("clock not set: no UTC, and it is a limitation",
          n > 0 && strstr(buf, "\"started_utc\":null") && strstr(buf, "\"clock_not_set\""));
    in.iface = "eth0;rm -rf /";
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("an interface name that is not plain is not written", n > 0 && strstr(buf, "\"interface\":null"));
}

/* ---- where losses are counted, and where not (R3) ------------------------------------------ */

static void test_loss_scope(void)
{
    static struct ppc_stats st;
    struct ppc_report_in in;
    int n;

    ppc_stats_init(&st);
    base_in(&in, &st);
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("loss scope: Ethernet counts at the socket, not in the NIC, driver or bus",
          n > 0 && json_ok(buf) &&
              strstr(buf, "\"losses_known\":true,\"loss_counted_at\":\"capture_socket\","
                          "\"losses_not_counted\":[\"nic\",\"driver\",\"bus\"]"));
    check("loss scope: and says so among the limitations, after the vantage",
          strstr(buf, "\"switch_port_view\",\"losses_before_capture_not_counted\"") != NULL);
    check("loss scope: nothing claims every frame", !strcasestr(buf, "every"));
    in.wireless = 1;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("loss scope: managed Wi-Fi adds the radio",
          n > 0 && strstr(buf, "\"losses_not_counted\":[\"radio\",\"nic\",\"driver\",\"bus\"]"));
    in.wireless = 0;
    in.promisc = 1;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("loss scope: promiscuous adds a mirror port's source, and is no switch-port view",
          n > 0 && strstr(buf, "\"losses_not_counted\":[\"mirror_source\",\"nic\",\"driver\",\"bus\"]") &&
              !strstr(buf, "\"switch_port_view\"") && strstr(buf, "\"losses_before_capture_not_counted\""));
    in.promisc = 0;
    in.air = 1;
    in.iface = "psk-mon0";
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("loss scope: AIR adds the radio",
          n > 0 && json_ok(buf) && strstr(buf, "\"losses_not_counted\":[\"radio\",\"nic\",\"driver\",\"bus\"]") &&
              strstr(buf, "\"losses_before_capture_not_counted\""));
    in.air = 0;
    in.replay = 1;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("loss scope: a replay counts nowhere and names nothing",
          n > 0 && strstr(buf, "\"loss_counted_at\":null,\"losses_not_counted\":[]") &&
              !strstr(buf, "\"losses_before_capture_not_counted\""));
}

/* ---- Ethernet ---------------------------------------------------------------------------- */

struct eth {
    struct ppc_store store;
    struct ppc_stats st;
    struct ppc_signals sig;
    struct ppc_net net;
    struct ppc_evid ev;
    struct ppc_intel in;
};

static void eth_said(void *ctx, const struct ppc_net_said *s)
{
    struct eth *e = ctx;
    struct ppc_ev_obs o;

    if (ppc_evid_from_net(s, 0, NULL, &o)) {
        ppc_evid_note(&e->ev, &o);
        ppc_intel_note(&e->in, &o);
    }
}

static void eth_build(struct eth *e, uint32_t frames, uint32_t summaries, uint64_t ring)
{
    static uint8_t b[2048];
    uint32_t i;

    check("ethernet: the tables allocate",
          ppc_store_init(&e->store, summaries, ring) == 0 && ppc_signals_init(&e->sig, PPC_SIG_FLOWS) == 0 &&
              ppc_net_init(&e->net) == 0 && ppc_evid_init(&e->ev) == 0 && ppc_intel_init(&e->in) == 0);
    ppc_stats_init(&e->st);
    ppc_net_listen(&e->net, eth_said, e);
    ppc_evid_coverage(&e->ev, PPC_CFILTER_ALL, 0);
    ppc_intel_coverage(&e->in, PPC_CFILTER_ALL, 0);
    for (i = 0; i < frames; i++) {
        struct ppc_frame f;
        struct ppc_record r;
        uint32_t pay;
        uint32_t seq;
        uint32_t ms;

        memset(&f, 0, sizeof(f));
        f.data = b;
        f.cap_len = f.wire_len = ppc_synth_frame(i, 1, b);
        f.pkttype = PPC_PKT_UNKNOWN;
        pay = ppc_decode(&f, &r);
        r.rel_ns = (uint64_t)i * 2000000u; /* 500 frames a second */
        ms = (uint32_t)(r.rel_ns / 1000000u);
        ppc_intel_frame(&e->in, ms, PPC_PKT_UNKNOWN, 0);
        r.signal = ppc_signals_frame(&e->sig, &r, ppc_tcp_payload_len(b, f.cap_len, pay), e->store.last_seq + 1u);
        seq = ppc_store_add(&e->store, &r, b, ppc_store_len(&r, pay, f.cap_len, PPC_KEEP_HEADERS));
        ppc_net_frame(&e->net, &r, b, f.cap_len, pay, seq);
        ppc_stats_frame(&e->st, r.cls, r.wire_len, PPC_FATE_STORED);
        {
            unsigned bit;

            for (bit = 0; bit < 6; bit++) {
                e->st.signals[bit] += (r.signal >> bit) & 1u;
            }
        }
        if ((i % 500u) == 0) {
            ppc_evid_tick(&e->ev, ms, PPC_EVS_WATCHED);
            ppc_intel_tick(&e->in, ms, PPC_EVS_WATCHED);
            ppc_evid_counters(&e->ev, ms, 1, 0);
            ppc_intel_counters(&e->in, ms, 1, 0);
            ppc_net_expire(&e->net, r.rel_ns);
        }
        if (i == frames / 3 || i == frames / 2) {
            const struct ppc_ev_mark *m = ppc_evid_mark(&e->ev, ms, PPC_STATE_CAPTURING, seq, 0);

            ppc_intel_mark(&e->in, m->id, ms);
        }
    }
    ppc_evid_stop(&e->ev, (uint32_t)((uint64_t)frames * 2u), 0);
    ppc_intel_stop(&e->in, (uint32_t)((uint64_t)frames * 2u));
}

static void eth_free(struct eth *e)
{
    ppc_store_free(&e->store);
    ppc_signals_free(&e->sig);
    ppc_net_free(&e->net);
    ppc_evid_free(&e->ev);
    ppc_intel_free(&e->in);
}

static void eth_in(struct ppc_report_in *in, struct eth *e, struct locator *l)
{
    base_in(in, &e->st);
    in->store = &e->store;
    in->sig = &e->sig;
    in->net = &e->net;
    in->ev = &e->ev;
    in->intl = &e->in;
    l->store = &e->store;
    l->calls = 0;
    in->locate = locate;
    in->ctx = l;
    in->in_file = 1; /* the figure is the caller's; only written */
}

static void test_ethernet(void)
{
    static struct eth e;
    struct ppc_report_in in;
    struct locator l;
    unsigned i;
    int names = 0;
    int n;
    int n2;

    memset(&e, 0, sizeof(e));
    /* A small buffer, so the oldest packets expire and the oldest bytes
     * go before their summaries. */
    eth_build(&e, 30000, 8192, 512u * 1024u);
    eth_in(&in, &e, &l);
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("ethernet: a record is written", n > 0);
    check("ethernet: it is JSON", json_ok(buf));
    printf("     %d bytes, %u references located\n", n, l.calls);
    n2 = ppc_report_write(&in, buf2, sizeof(buf2));
    check("ethernet: the same tables give the same bytes", n == n2 && memcmp(buf, buf2, (size_t)n) == 0);
    check("ethernet: medium, interface, link, keep, filter",
          strstr(buf, "\"medium\":\"ethernet\"") && strstr(buf, "\"interface\":\"eth0\"") &&
              strstr(buf, "\"link_mbit\":100") && strstr(buf, "\"keep\":\"headers\"") &&
              strstr(buf, "\"capture_filter\":\"all\""));
    check("ethernet: the diagnosis, the network, its devices", strstr(buf, "\"diagnosis\":{\"dns\":{") &&
                                                                  strstr(buf, "\"network\":{\"totals\":{") &&
                                                                  strstr(buf, "\"devices\":{\"total\":"));
    check("ethernet: findings from the packets, each with its evidence",
          strstr(buf, "\"source\":\"packets\",\"kind\":\"tcp_reset\",\"severity\":\"observation\"") &&
              strstr(buf, "\"evidence\":[{\"packet\":"));
    check("ethernet: the packets left the buffer and it says so",
          e.store.first_seq > 1 && strstr(buf, "\"packets_expired\"") && strstr(buf, "\"records_expired\":"));
    check("ethernet: a reference to a packet in the file has its frame number",
          strstr(buf, "\"state\":\"in_file\",\"frame\":") != NULL);
    check("ethernet: a reference to a packet gone has no frame",
          strstr(buf, "\"state\":\"expired\",\"frame\":null") != NULL);
    check("ethernet: two marks, each with two windows, counts and WHEN",
          strstr(buf, "\"marks\":{\"total\":2,\"listed\":2") && strstr(buf, "\"side\":\"before\"") &&
              strstr(buf, "\"side\":\"after\"") && strstr(buf, "\"counts\":{\"dhcp_discover\":") &&
              strstr(buf, "\"when\":[{\"pair\":\"after_vs_before\"") &&
              strstr(buf, "{\"pair\":\"before_vs_reference\"") && strstr(buf, "\"metric\":\"seeing\""));
    check("ethernet: WHEN is written without a verdict", strstr(buf, "\"verdict\":") == NULL &&
                                                            strstr(buf, "\"quality\":") != NULL);
    for (i = 0; i < PPC_NET_HOSTS; i++) {
        if (e.net.hosts[i].used && e.net.hosts[i].name[0] && strlen(e.net.hosts[i].name) >= 3) {
            char q[PPC_NET_NAME + 4];

            snprintf(q, sizeof(q), "\"%s\"", e.net.hosts[i].name);
            names += strstr(buf, q) != NULL;
        }
    }
    check("ethernet: no DHCP host name is written", names == 0);
    /* every reference states one of the three states */
    {
        const char *p = buf;
        unsigned refs = 0;
        unsigned odd = 0;

        while ((p = strstr(p, "{\"packet\":")) != NULL) {
            const char *st = strstr(p, "\"state\":\"");

            refs++;
            if (!st || (strncmp(st + 9, "in_file\",\"frame\":", 17) != 0 &&
                        strncmp(st + 9, "not_in_file\",\"frame\":null}", 26) != 0 &&
                        strncmp(st + 9, "expired\",\"frame\":null}", 22) != 0)) {
                odd++;
            }
            p++;
        }
        check("ethernet: every reference is in_file with a frame, or not_in_file or expired without", refs > 0 &&
                                                                                                         odd == 0);
    }
    /* the locate function's answer is what is written */
    in.locate = NULL;
    n = ppc_report_write(&in, buf2, sizeof(buf2));
    check("ethernet: without a locate function every reference is expired",
          n > 0 && strstr(buf2, "\"state\":\"in_file\"") == NULL && strstr(buf2, "\"state\":\"expired\""));
    in.locate = locate;
    /* refused whole when it does not fit */
    n = ppc_report_write(&in, buf, sizeof(buf));
    n2 = ppc_report_write(&in, buf2, (size_t)n); /* one byte short: no room for the NUL */
    check("ethernet: one byte short is refused, and nothing is left in the buffer", n2 < 0 && buf2[0] == '\0');
    n2 = ppc_report_write(&in, buf2, (size_t)n + 1u);
    check("ethernet: exactly enough fits", n2 == n);
    /* frames lost, counting only, held, a filter: each is a limitation */
    e.st.kdrop = 7;
    e.st.shed = 3;
    e.st.held = 2;
    in.cfilter = PPC_CFILTER_NAMES;
    in.losses_known = 0;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("ethernet: losses, counting only, HOLD and the filter are limitations",
          n > 0 && strstr(buf, "\"frames_lost\"") && strstr(buf, "\"losses_unknown\"") &&
              strstr(buf, "\"counted_only\",\"held\"") && strstr(buf, "\"capture_filter\",") &&
              strstr(buf, "\"excluded_by_filter\":[\"arp\"]") && strstr(buf, "\"losses_known\":false"));
    eth_free(&e);
}

/* ---- AIR --------------------------------------------------------------------------------- */

static void real_sta(unsigned i, uint8_t m[6])
{
    m[0] = (i & 1u) ? 0x9a : 0x00;
    m[1] = 0x1b;
    m[2] = 0x5e;
    m[3] = 0x70;
    m[4] = 0x00;
    m[5] = (uint8_t)(0x10 + i);
}

static int has_real_sta(const char *t)
{
    unsigned i;

    for (i = 0; i < 12; i++) {
        uint8_t m[6];
        char a[24];

        real_sta(i, m);
        snprintf(a, sizeof(a), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
        if (strstr(t, a)) {
            return 1;
        }
    }
    return 0;
}

struct air {
    struct ppc_air a;
    struct ppc_store store;
    struct ppc_stats st;
    struct ppc_evid ev;
};

static void air_said(void *ctx, const struct ppc_air_said *s)
{
    struct air *x = ctx;
    struct ppc_ev_obs o;

    if (ppc_evid_from_air(s, 0, &o)) {
        ppc_evid_note(&x->ev, &o);
    }
}

static void air_build(struct air *x, int full)
{
    static uint8_t b[2048];
    uint8_t key[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    uint32_t i;

    check("air: the tables allocate", ppc_air_init(&x->a) == 0 && ppc_store_init(&x->store, 32768, 4u << 20) == 0 &&
                                          ppc_evid_init(&x->ev) == 0);
    ppc_air_set_key(&x->a, key);
    ppc_air_set_full(&x->a, full);
    ppc_air_listen(&x->a, air_said, x);
    ppc_stats_init(&x->st);
    ppc_evid_coverage(&x->ev, PPC_CFILTER_ALL, 0);
    for (i = 0; i < 20000; i++) {
        uint32_t n = ppc_synth_air_frame(i, 1, b);
        struct ppc_record r;
        struct ppc_air_frame f;
        uint32_t seq;

        ppc_air_decode(&x->a, b, n, n, &r, &f);
        r.rel_ns = (uint64_t)i * 1000000u;
        seq = ppc_store_add(&x->store, &r, f.bytes, full ? f.len : f.keep_headers);
        ppc_air_account(&x->a, &r, &f, seq, r.rel_ns);
        ppc_stats_frame(&x->st, r.cls, r.wire_len, PPC_FATE_STORED);
        if (i == 5000) {
            ppc_evid_tick(&x->ev, i, PPC_EVS_WATCHED);
            ppc_evid_mark(&x->ev, i, PPC_STATE_CAPTURING, seq, 0);
        }
    }
    ppc_evid_stop(&x->ev, 20000, 0);
}

static void air_free(struct air *x)
{
    ppc_air_free(&x->a);
    ppc_store_free(&x->store);
    ppc_evid_free(&x->ev);
}

static void test_air(int full)
{
    static struct air x;
    static const struct ppc_air_plan plan = { 3, { 1, 6, 11 }, 20, 250 };
    struct ppc_report_in in;
    struct locator l;
    char what[96];
    char want[64];
    uint8_t ps[16];
    const char *tag = full ? "air full" : "air headers";
    unsigned i;
    int n;

    memset(&x, 0, sizeof(x));
    air_build(&x, full);
    base_in(&in, &x.st);
    in.air = 1;
    in.iface = "psk-mon0";
    in.speed = 0;
    in.keep = full ? PPC_KEEP_FULL : PPC_KEEP_HEADERS;
    in.plan = &plan;
    in.replay = 1;
    in.store = &x.store;
    in.ev = &x.ev;
    in.airt = &x.a;
    l.store = &x.store;
    l.calls = 0;
    in.locate = locate;
    in.ctx = &l;
    n = ppc_report_write(&in, buf, sizeof(buf));
    snprintf(what, sizeof(what), "%s: a record is written, and it is JSON", tag);
    check(what, n > 0 && json_ok(buf));
    printf("     %d bytes\n", n);
    snprintf(what, sizeof(what), "%s: medium, plan, and no Ethernet section", tag);
    check(what, strstr(buf, "\"medium\":\"air\"") && strstr(buf, "\"channels\":[1,6,11]") &&
                    strstr(buf, "\"ethernet\":null") && strstr(buf, "\"access_points\":{\"total\":6"));
    snprintf(what, sizeof(what), "%s: rule 24: no real station address", tag);
    check(what, !has_real_sta(buf));
    snprintf(what, sizeof(what), "%s: never a probed network name", tag);
    check(what, !strstr(buf, "HOME-NETWORK"));
    if (!full) {
        snprintf(what, sizeof(what), "%s: rule 26: no network name", tag);
        check(what, !strstr(buf, "DOORS-LAB") && !strstr(buf, "Cafe Guest") && !strcasestr(buf, "doors-lab") &&
                        strstr(buf, "\"network_names\":\"pseudonyms\"") &&
                        strstr(buf, "\"air_network_names_pseudonymous\""));
        ppc_air_ssid_pseudonym(x.a.key, (const uint8_t *)"DOORS-LAB", 9, ps);
        snprintf(want, sizeof(want), "\"length\":9,\"pseudonym\":\"%.9s\",\"name\":null", (const char *)ps);
        snprintf(what, sizeof(what), "%s: the name is the session's pseudonym of it, as the export writes it", tag);
        check(what, strstr(buf, want) != NULL);
    } else {
        /* ADR-016 amendment 5 (owner, 2026-12-01): FULL keeps names, as its file does */
        snprintf(what, sizeof(what), "%s: the names, as the FULL file has them, and no pseudonym", tag);
        check(what, strstr(buf, "\"length\":9,\"pseudonym\":null,\"name\":\"DOORS-LAB\"") &&
                        strstr(buf, "\"name\":\"Cafe Guest\"") && strstr(buf, "\"network_names\":\"names\"") &&
                        !strstr(buf, "\"air_network_names_pseudonymous\""));
    }
    snprintf(what, sizeof(what), "%s: a hidden network stays hidden, with neither", tag);
    check(what, strstr(buf, "\"ssid\":{\"hidden\":true,\"length\":0,\"pseudonym\":null,\"name\":null}") != NULL);
    snprintf(what, sizeof(what), "%s: stations by pseudonym (0e:), the randomised flagged", tag);
    check(what, strstr(buf, "\"stations\":{\"total\":12,") && strstr(buf, "\"pseudonym\":\"0e:") &&
                    strstr(buf, "\"randomised\":true"));
    snprintf(what, sizeof(what), "%s: the AIR limitations, and no conclusion", tag);
    check(what, strstr(buf, full ? "\"air_channel_hopping\",\"air_stations_pseudonymous\",\"air_no_conclusions\""
                                 : "\"air_channel_hopping\",\"air_stations_pseudonymous\","
                                   "\"air_network_names_pseudonymous\",\"air_no_conclusions\"") != NULL &&
                    strstr(buf, "\"findings\":[]"));
    snprintf(what, sizeof(what), "%s: the mark's AIR observations, by pseudonym or BSSID", tag);
    check(what, strstr(buf, "\"counts\":{\"air_ap_new\":") && strstr(buf, "\"when\":null"));
    /* a station entry that is not a pseudonym is never written */
    for (i = 0; i < x.a.nsta; i++) {
        if (x.a.sta[i].used) {
            real_sta(0, x.a.sta[i].mac);
            break;
        }
    }
    n = ppc_report_write(&in, buf, sizeof(buf));
    snprintf(what, sizeof(what), "%s: a station that is not a pseudonym is withheld and counted", tag);
    check(what, n > 0 && !has_real_sta(buf) && strstr(buf, "\"stations\":{\"total\":11,") &&
                    strstr(buf, "\"stations_withheld\":1"));
    air_free(&x);
}

/* ---- every table full --------------------------------------------------------------------- */

static void fill_obs(struct ppc_ev_obs *o, unsigned kind)
{
    memset(o, 0xff, sizeof(*o));
    o->kind = (uint8_t)kind;
    o->flags = PPC_EVF_ALL & ~PPC_EVF_V6;
    o->t_ms = 4000000000u;
    o->seq = 4000000000u;
}

static void fill_marks(struct ppc_evid *ev, int air)
{
    unsigned m;

    for (m = 0; m < 12; m++) {
        ppc_evid_mark(ev, m * 1000u, PPC_STATE_CAPTURING, 4000000000u - m, 0);
    }
    for (m = 0; m < PPC_EV_MARKS; m++) {
        struct ppc_ev_mark *mk = &ev->marks[m];
        unsigned s;

        mk->wall_s = 0;
        mk->edge = PPC_EV_EDGE_COUNTED;
        mk->edge_lost = UINT64_MAX;
        mk->edge_from_ms = UINT32_MAX;
        mk->edge_to_ms = UINT32_MAX;
        for (s = 0; s < 2; s++) {
            struct ppc_ev_side *sd = &mk->side[s];
            unsigned k;

            memset(sd, 0xff, sizeof(*sd));
            sd->flags = PPC_EVW_ALL;
            sd->unknown = 1;
            sd->nkept = PPC_EV_KEEP;
            for (k = 0; k < PPC_EV_KEEP; k++) {
                fill_obs(&sd->kept[k], air ? PPC_EV_AIR_LEAVE : PPC_EV_DNS_FAILURE);
            }
        }
    }
}

static void test_bounds(void)
{
    static struct ppc_stats st;
    static struct ppc_net net;
    static struct ppc_signals sig;
    static struct ppc_evid ev;
    static struct ppc_intel intl;
    static struct ppc_air a;
    static const struct ppc_air_plan plan = { 16, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 36, 40, 44, 48, 52 }, 20, 100 };
    struct ppc_report_in in;
    struct locator l;
    unsigned i;
    int n;
    int fits;
    int flowless;
    int ok;

    ppc_stats_init(&st);
    memset(&st, 0xff, sizeof(st));
    check("bounds: the tables allocate", ppc_net_init(&net) == 0 && ppc_signals_init(&sig, PPC_SIG_FLOWS) == 0 &&
                                              ppc_evid_init(&ev) == 0 && ppc_intel_init(&intl) == 0 &&
                                              ppc_air_init(&a) == 0);
    for (i = 0; i < PPC_NET_HOSTS; i++) {
        struct ppc_net_host *h = &net.hosts[i];

        h->used = 1;
        memset(h->mac, 0xab, 6);
        h->mac[5] = (uint8_t)i;
        h->flags = PPC_NH_ALL;
        memset(h->ip, 0xff, 4);
        h->pkts = UINT32_MAX;
        h->bytes = UINT64_MAX - i;
        h->first_ns = h->last_ns = UINT64_MAX / 2;
        snprintf(h->name, sizeof(h->name), "secret-host-%u", i);
    }
    for (i = 0; i < PPC_NET_EVENTS; i++) {
        struct ppc_net_event *e = &net.events[i];

        e->used = 1;
        e->kind = PPC_NK_ARP_SENDER;
        e->sev = PPC_NS_WARN;
        memset(e->ip, 0xff, 4);
        memset(e->ip2, 0xff, 4);
        memset(e->mac, 0xff, 6);
        memset(e->mac2, 0xff, 6);
        e->count = UINT32_MAX;
        e->seq = UINT32_MAX - i;
        e->first_ns = e->last_ns = UINT64_MAX / 2;
    }
    for (i = 0; i < PPC_NET_SERVERS; i++) {
        memset(&net.servers[i], 0xff, sizeof(net.servers[i]));
        net.servers[i].used = 1;
        net.servers[i].first_ns = UINT64_MAX / 2;
    }
    for (i = 0; i < PPC_NET_LEASES; i++) {
        memset(&net.leases[i], 0xff, sizeof(net.leases[i]));
        net.leases[i].used = 1;
        net.leases[i].ns = UINT64_MAX / 2;
        snprintf(net.leases[i].name, sizeof(net.leases[i].name), "secret-lease");
    }
    memset(&net.st, 0xff, sizeof(net.st));
    for (i = 0; i < 12; i++) {
        ppc_intel_mark(&intl, i + 1u, i * 1000u);
    }
    fill_marks(&ev, 0);
    memset(&l, 0, sizeof(l));
    base_in(&in, &st);
    in.stem = "capture-20261201-101500-9999";
    in.version = "0.5.0-rc.123456789";
    in.build = "0123456789abcdef0123456789abcdef01234567";
    in.in_file = UINT32_MAX;
    in.pcap_bytes = UINT64_MAX;
    in.duration_ms = UINT64_MAX;
    in.lead_ms = UINT32_MAX;
    in.clock_steps = UINT32_MAX;
    in.clock_set = 0;
    in.sig = &sig;
    in.net = &net;
    in.ev = &ev;
    in.intl = &intl;
    in.locate = locate;
    in.ctx = &l;
    in.flow = NULL;
    n = ppc_report_write(&in, buf, sizeof(buf));
    flowless = n;
    in.flow = flow_saturated();
    n = ppc_report_write(&in, buf, sizeof(buf));
    fits = n > 0;
    check("bounds: Ethernet with every table full fits PPC_REPORT_MAX", fits && json_ok(buf));
    printf("     %d of %u bytes (FLOW's object %d of them)\n", n, PPC_REPORT_MAX, n - flowless);
    check("bounds: 64 devices of 256 listed, no host name", strstr(buf, "\"devices\":{\"total\":256,\"listed\":64") &&
                                                              !strstr(buf, "secret-"));
    {
        char want[64];

        const char *top = strstr(buf, "\"top\":");
        const char *tk = strstr(buf, "\"talkers\":");
        unsigned total = 0;
        unsigned listed = 0;

        snprintf(want, sizeof(want), "\"top\":{\"by\":\"bytes\",\"total\":%%u,\"listed\":%%u,");
        ok = in.flow && top && sscanf(top, want, &total, &listed) == 2 && total + 8u >= PPC_FLOW_MAX && listed == 32 &&
             strstr(buf, "\"talkers\":{\"total\":512,\"listed\":16") != NULL;
        if (!ok) {
            printf("     %.60s | %.50s\n", top ? top : "-", tk ? tk : "-");
        }
        check("bounds: FLOW full: 32 flows of a full table listed, 16 talkers of a full table", ok);
    }
    /* A full PORT is not built here; its object at its widest (PORT.md §6:
     * 8 neighbours, 4 bridges, 16 VLANs, 8 routers, 16 prefixes, 4 DHCPv6
     * servers, 12 events) is under 40 KB: the record keeps room for it. */
    check("bounds: with FLOW full the record leaves 40 KB for a full PORT", fits && n + 40 * 1024 < (int)PPC_REPORT_MAX);
    if (in.flow) {
        ppc_flow_free((struct ppc_flow *)in.flow);
        in.flow = NULL;
    }
    /* AIR, every table full */
    for (i = 0; i < PPC_AIR_BSS; i++) {
        struct ppc_air_bss *b = &a.bss[i];

        b->used = 1;
        memset(b->bssid, 0x02, 6);
        b->bssid[4] = (uint8_t)(i >> 8);
        b->bssid[5] = (uint8_t)i;
        b->ssid_len = PPC_AIR_SSID;
        memset(b->ssid, 'S', PPC_AIR_SSID);
        b->ssid[PPC_AIR_SSID] = '\0';
        b->sec = PPC_AIR_SEC_WPA23;
        b->chan = 165;
        b->freq = 5825;
        b->bint = 65535;
        b->rssi_last = b->rssi_min = b->rssi_max = -128;
        b->stations = 65535;
        b->beacons = b->probe_resps = b->frames = b->leaves = UINT32_MAX;
        b->first_us = b->last_us = UINT64_MAX / 2;
        b->heard = UINT32_MAX;
        b->exp_milli = UINT64_MAX / 2;
        b->has_load = 1;
        b->load = 255;
        b->load_sta = 65535;
    }
    a.nbss = PPC_AIR_BSS;
    for (i = 0; i < PPC_AIR_STA; i++) {
        struct ppc_air_sta *s = &a.sta[i];

        s->used = 1;
        s->mac[0] = PPC_AIR_PSEUDO_OCTET;
        s->mac[4] = (uint8_t)(i >> 8);
        s->mac[5] = (uint8_t)i;
        s->randomised = 1;
        memset(s->bssid, 0x02, 6);
        s->has_bssid = 1;
        s->rssi_last = s->rssi_min = s->rssi_max = -128;
        s->freq = 5825;
        s->frames = s->bytes = s->probes = s->joins = s->leaves = UINT32_MAX;
        s->first_us = s->last_us = UINT64_MAX / 2;
    }
    a.nsta = PPC_AIR_STA;
    for (i = 0; i < PPC_AIR_CHANS; i++) {
        struct ppc_air_chan *c = &a.chans[i];

        memset(c, 0xff, sizeof(*c));
        c->used = 1;
        c->freq = (uint16_t)(5000 + i * 5);
        c->rssi_max = -128;
    }
    for (i = 0; i < PPC_AIR_FACTS; i++) {
        struct ppc_air_fact *f = &a.fact[i];

        memset(f, 0xff, sizeof(*f));
        f->kind = PPC_AFK_NAME_SEC;
        f->from = PPC_AIR_SEC_WPA23;
        f->to = PPC_AIR_SEC_ENT;
        memcpy(f->bssid, a.bss[i].bssid, 6);
        f->first_us = f->last_us = UINT64_MAX / 2;
    }
    a.nfacts = PPC_AIR_FACTS;
    a.facts_gone = UINT32_MAX;
    memset(&a.t, 0xff, sizeof(a.t));
    a.t.tuner = PPC_AIR_TUNER_READY;
    ppc_evid_free(&ev);
    memset(&ev, 0, sizeof(ev));
    check("bounds: the history allocates again", ppc_evid_init(&ev) == 0);
    fill_marks(&ev, 1);
    in.air = 1;
    in.iface = "psk-mon0";
    in.plan = &plan;
    in.sig = NULL;
    in.net = NULL;
    in.intl = NULL;
    in.airt = &a;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("bounds: AIR with every table full fits PPC_REPORT_MAX", n > 0 && json_ok(buf));
    printf("     %d of %u bytes\n", n, PPC_REPORT_MAX);
    in.keep = PPC_KEEP_FULL;
    ppc_report_write(&in, buf, sizeof(buf));
    check("facts: under FULL a name is in the record", strstr(buf, "SSSSSSSS") != NULL);
    in.keep = PPC_KEEP_HEADERS;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("facts: under HEADERS none is, a fact of a name carries its pseudonym (rule 117)",
          strstr(buf, "SSSSSSSS") == NULL && strstr(buf, "\"kind\":\"same_name_other_security\"") != NULL);
    check("bounds: 64 access points of 256 and 64 stations of 1024 listed",
          strstr(buf, "\"facts\":{\"listed\":64") && strstr(buf, "\"access_points\":{\"total\":256,\"listed\":64") &&
              strstr(buf, "\"stations\":{\"total\":1024,\"listed\":64"));
    ppc_net_free(&net);
    ppc_signals_free(&sig);
    ppc_evid_free(&ev);
    ppc_intel_free(&intl);
    ppc_air_free(&a);
}

/* ---- names ---------------------------------------------------------------------------------- */

static void test_names(void)
{
    char out[PPC_SAVE_NAME];

    check("names: a capture's record is its name with .json",
          ppc_record_name_of("capture-20261201-101500.pcap", out, sizeof(out)) == 0 &&
              strcmp(out, "capture-20261201-101500.json") == 0);
    check("names: the numbered form too", ppc_record_name_of("capture-0007.pcap", out, sizeof(out)) == 0 &&
                                              strcmp(out, "capture-0007.json") == 0 && ppc_record_name_ok(out));
    check("names: only a name the helper makes has a record",
          ppc_record_name_of("../capture-1.pcap", out, sizeof(out)) != 0 && out[0] == '\0' &&
              ppc_record_name_of("capture-1.json", out, sizeof(out)) != 0 &&
              ppc_record_name_of("capture-x.pcap", out, sizeof(out)) != 0);
    check("names: a record's name is checked like a capture's",
          ppc_record_name_ok("capture-20261201-101500.json") && !ppc_record_name_ok("capture-1.pcap") &&
              !ppc_record_name_ok(".capture-1.json.part") && !ppc_record_name_ok("capture-1.json/x") &&
              !ppc_record_name_ok("x.json") && !ppc_record_name_ok(NULL));
    check("names: no room, no name", ppc_record_name_of("capture-1.pcap", out, 5) != 0);
    check("names: a pcapng capture's record is its stem with .json too (EVIDENCE OUT)",
          ppc_record_name_of("capture-20261201-101500.pcapng", out, sizeof(out)) == 0 &&
              strcmp(out, "capture-20261201-101500.json") == 0 &&
              ppc_record_name_of("capture-0007.pcapng", out, sizeof(out)) == 0 && strcmp(out, "capture-0007.json") == 0 &&
              ppc_record_name_of("capture-1.pcapng", out, 15) == 0 && ppc_record_name_of("capture-1.pcapng", out, 14) != 0);
    check("words: every evidence kind and every network event has a word",
          strcmp(ppc_report_kind_id(PPC_EV_AIR_LEAVE), "air_leave") == 0 &&
              strcmp(ppc_report_kind_id(PPC_EV_KINDS), "unknown") == 0 &&
              strcmp(ppc_report_event_id(PPC_NK_ARP_SENDER), "arp_sender_mismatch") == 0 &&
              strcmp(ppc_report_event_id(PPC_NK_COUNT), "unknown") == 0);
}

/* ---- PORT (schema version 3, ADR-016 amendment 7 rule 44) ------------------------------- */

static struct fb PF;
static uint32_t PSEQ;

static void port_feed(struct ppc_port *p, uint64_t ns)
{
    struct ppc_frame fr = { PF.b, PF.n, PF.n, 0, PPC_PKT_UNKNOWN };
    struct ppc_record r;
    uint32_t pay = ppc_decode(&fr, &r);

    r.rel_ns = ns;
    ppc_port_frame(p, &r, PF.b, PF.n, pay, ++PSEQ);
}

static void port_lldp_on(struct ppc_port *p, unsigned src, const char *name, uint16_t caps, const char *port, uint64_t at)
{
    struct pf_lldp x;

    memset(&x, 0, sizeof(x));
    x.src = src;
    x.chassis = src;
    x.port = port;
    x.ttl = 120;
    x.name = name;
    x.port_desc = "desk 3.14 east";
    x.caps = caps;
    x.caps_on = caps;
    x.pvid = 20;
    x.voice = 30;
    x.mgmt4 = 2;
    pf_lldp_frame(&PF, &x);
    port_feed(p, at);
}

static void port_lldp(struct ppc_port *p, unsigned src, const char *name, uint16_t caps, uint64_t at)
{
    port_lldp_on(p, src, name, caps, "Gi1/0/14", at);
}

static void test_port(void)
{
    static const char identity[] = "someone@corp.example.net";
    struct ppc_stats st;
    struct ppc_report_in in;
    struct ppc_port *p = ppc_port_new();
    int n;

    check("port: the tables", p != NULL);
    if (!p) {
        return;
    }
    ppc_stats_init(&st);
    PSEQ = 0;
    port_lldp(p, 10, "sw-access-12.example.net", PPC_CAP_BRIDGE | PPC_CAP_ROUTER, 1000000000ull);
    port_lldp(p, 60, "desk-laptop-77.example.net", PPC_CAP_STATION, 2000000000ull);
    pf_eapol_frame(&PF, 10, PPC_EAPOL_EAP, PPC_EAP_REQUEST, 1, 1, identity, (uint32_t)strlen(identity), 0);
    port_feed(p, 3000000000ull);
    pf_ra_frame(&PF, 1, PPC_RA_O, 1800, 1, 86400, 1500);
    port_feed(p, 4000000000ull);

    base_in(&in, &st);
    in.port = p;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("port: a record, JSON, schema 6", n > 0 && json_ok(buf) && strstr(buf, "\"schema_version\":6,") != NULL);
    check("port: the object and its groups", strstr(buf, "\"port\":{\"memberships_tried\":false,\"groups_joined\":[]") != NULL);
    check("port: an infrastructure neighbour is named (rule 44)",
          strstr(buf, "\"system_name\":\"sw-access-12.example.net\"") && strstr(buf, "\"port_id\":\"Gi1/0/14\"") &&
              strstr(buf, "\"port_vlan\":20"));
    check("port: a station's names are withheld under HEADERS, and counted",
          !strstr(buf, "desk-laptop-77") && strstr(buf, "\"names\":\"withheld\"") &&
              strstr(buf, "\"neighbour_names_withheld\":1") && strstr(buf, "\"neighbour_names\":\"infrastructure_only\""));
    check("port: 802.1X counted, never its identity",
          strstr(buf, "\"dot1x\":{") && strstr(buf, "\"identity_requests\":1") && !strstr(buf, "someone") &&
              !strstr(buf, "corp.example"));
    check("port: the router and its evidence", strstr(buf, "\"routers\":[{\"address\":\"fe80::") &&
                                                   strstr(buf, "\"other_config\":true"));
    check("port: a neighbour rests on its packet", strstr(buf, "\"evidence\":{\"packet\":1,") != NULL);

    in.keep = PPC_KEEP_FULL;
    n = ppc_report_write(&in, buf2, sizeof(buf2));
    check("port: under FULL a station is named as the file names it",
          n > 0 && strstr(buf2, "desk-laptop-77.example.net") && strstr(buf2, "\"neighbour_names\":\"names\"") &&
              !strstr(buf2, "someone"));

    in.keep = PPC_KEEP_HEADERS;
    /* Rule 44 for the neighbour events: the switch moves to another port
     * and the station's agent names another; only the switch's port ids are
     * written under HEADERS. */
    port_lldp_on(p, 10, "sw-access-12.example.net", PPC_CAP_BRIDGE | PPC_CAP_ROUTER, "Gi1/0/15", 5000000000ull);
    port_lldp_on(p, 60, "desk-laptop-77.example.net", PPC_CAP_STATION, "eth-desk-77", 6000000000ull);
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("port: an infrastructure neighbour's change is written with its port ids (rule 44)",
          n > 0 && json_ok(buf) && strstr(buf, "\"kind\":\"neighbour_changed\"") &&
              strstr(buf, "\"a\":\"Gi1/0/15\",\"b\":\"Gi1/0/14\""));
    check("port: a station's change is written with its port ids withheld (rule 44)",
          !strstr(buf, "eth-desk-77") && !strstr(buf, "desk-laptop-77") &&
              strstr(buf, "\"a\":\"withheld\",\"b\":\"withheld\""));
    in.keep = PPC_KEEP_FULL;
    n = ppc_report_write(&in, buf2, sizeof(buf2));
    check("port: under FULL the station's change names its ports", n > 0 && strstr(buf2, "\"a\":\"eth-desk-77\""));
    in.keep = PPC_KEEP_HEADERS;
    in.air = 1;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("port: AIR has none", n > 0 && strstr(buf, "\"port\":null") != NULL);
    in.air = 0;
    in.port = NULL;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("port: not running is null", n > 0 && strstr(buf, "\"port\":null") != NULL);
    ppc_port_free(p);
}

/* ---- FLOW (schema version 4; docs/apps/packetshark/FLOW.md §4) ------------------------- */

static const uint8_t fl_self[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x01 };
static const uint8_t fl_router[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x02 };

/* A capture in miniature: the store and FLOW, fed frame by frame. */
struct fl_cap {
    struct ppc_store store;
    struct ppc_flow *fl;
    uint64_t ns;
};

static void be16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void be32(uint8_t *p, uint32_t v)
{
    be16(p, v >> 16);
    be16(p + 2, v & 0xffffu);
}

/* Ethernet and IPv4 (v6: IPv6) around l4 bytes; out: from this device. */
static uint32_t fl_ip(uint8_t *b, int out, int v6, uint8_t proto, const uint8_t *s, const uint8_t *d, const uint8_t *l4,
                      uint32_t n)
{
    uint32_t h = v6 ? 40u : 20u;

    memcpy(b, out ? fl_router : fl_self, 6);
    memcpy(b + 6, out ? fl_self : fl_router, 6);
    be16(b + 12, v6 ? 0x86dd : 0x0800);
    memset(b + 14, 0, h);
    if (v6) {
        b[14] = 0x60;
        be16(b + 18, n);
        b[20] = proto;
        b[21] = 64;
        memcpy(b + 22, s, 16);
        memcpy(b + 38, d, 16);
    } else {
        b[14] = 0x45;
        be16(b + 16, 20 + n);
        b[22] = 64;
        b[23] = proto;
        memcpy(b + 26, s, 4);
        memcpy(b + 30, d, 4);
    }
    memcpy(b + 14 + h, l4, n);
    return 14 + h + n;
}

static uint32_t fl_tcp(uint8_t *p, uint16_t sp, uint16_t dp, uint32_t seq, uint32_t ack, uint8_t flags, uint32_t pay)
{
    memset(p, 0, 20 + pay);
    be16(p, sp);
    be16(p + 2, dp);
    be32(p + 4, seq);
    be32(p + 8, ack);
    p[12] = 0x50;
    p[13] = flags;
    be16(p + 14, 65535);
    memset(p + 20, 'x', pay);
    return 20 + pay;
}

static uint32_t fl_feed(struct fl_cap *c, const uint8_t *b, uint32_t n, int out, uint32_t wire)
{
    struct ppc_frame f = { b, n, wire ? wire : n, 0, out ? PPC_PKT_OUTGOING : PPC_PKT_HOST };
    struct ppc_record r;
    uint32_t pay = ppc_decode(&f, &r);

    c->ns += 10000000u; /* 10 ms apart */
    r.rel_ns = c->ns;
    ppc_flow_frame(c->fl, &r, b, n, pay, c->store.last_seq + 1u);
    return ppc_store_add(&c->store, &r, b, ppc_store_len(&r, pay, n, PPC_KEEP_HEADERS));
}

static const uint8_t fl_me[4] = { 192, 0, 2, 10 };
static const uint8_t fl_dns[4] = { 192, 0, 2, 53 };
static const uint8_t fl_srv[4] = { 198, 51, 100, 80 };

/* A DNS answer that names 198.51.100.80: the one name of this capture. */
static uint32_t fl_dns_frame(uint8_t *b, int answer)
{
    static const char qname[] = "\13secret-name\7example\3net";
    uint8_t m[128];
    uint32_t o = 12;
    uint32_t l;

    memset(m, 0, sizeof(m));
    be16(m, 0x1234);
    be16(m + 2, answer ? 0x8180 : 0x0100);
    be16(m + 4, 1);
    be16(m + 6, answer ? 1 : 0);
    memcpy(m + o, qname, sizeof(qname));
    o += sizeof(qname);
    be16(m + o, 1);
    be16(m + o + 2, 1);
    o += 4;
    if (answer) {
        be16(m + o, 0xc00c);
        be16(m + o + 2, 1);
        be16(m + o + 4, 1);
        be32(m + o + 6, 300);
        be16(m + o + 10, 4);
        memcpy(m + o + 12, fl_srv, 4);
        o += 16;
    }
    {
        uint8_t u[160];

        be16(u, answer ? 53 : 40000);
        be16(u + 2, answer ? 40000 : 53);
        be16(u + 4, 8 + o);
        be16(u + 6, 0);
        memcpy(u + 8, m, o);
        l = fl_ip(b, !answer, 0, 17, answer ? fl_dns : fl_me, answer ? fl_me : fl_dns, u, 8 + o);
    }
    return l;
}

static void test_flow(void)
{
    static struct fl_cap c;
    static uint8_t b[2048];
    uint8_t t[1600];
    struct ppc_stats st;
    struct ppc_report_in in;
    struct locator l;
    struct ppc_evt_flow_row rows[8];
    struct ppc_flow_query q;
    uint32_t total = 0;
    uint32_t syn = 0;
    uint32_t i;
    uint32_t isn = 1000;
    uint32_t sisn = 9000;
    char want[64];
    int named = 0;
    int n;
    int n2;

    memset(&c, 0, sizeof(c));
    c.fl = ppc_flow_new();
    check("flows: the tables", c.fl != NULL && ppc_store_init(&c.store, 4096, 1u << 20) == 0);
    if (!c.fl) {
        return;
    }
    ppc_flow_set_self(c.fl, fl_self);
    ppc_stats_init(&st);
    /* a lookup that names the server, then a connection to it, whole */
    fl_feed(&c, b, fl_dns_frame(b, 0), 1, 0);
    fl_feed(&c, b, fl_dns_frame(b, 1), 0, 0);
    syn = fl_feed(&c, b, fl_ip(b, 1, 0, 6, fl_me, fl_srv, t, fl_tcp(t, 50000, 443, isn, 0, PPC_TCP_SYN, 0)), 1, 0);
    fl_feed(&c, b, fl_ip(b, 0, 0, 6, fl_srv, fl_me, t, fl_tcp(t, 443, 50000, sisn, isn + 1, PPC_TCP_SYN | PPC_TCP_ACK, 0)), 0, 0);
    fl_feed(&c, b, fl_ip(b, 1, 0, 6, fl_me, fl_srv, t, fl_tcp(t, 50000, 443, isn + 1, sisn + 1, PPC_TCP_ACK, 0)), 1, 0);
    fl_feed(&c, b, fl_ip(b, 1, 0, 6, fl_me, fl_srv, t, fl_tcp(t, 50000, 443, isn + 1, sisn + 1, PPC_TCP_PSH | PPC_TCP_ACK, 300)), 1, 0);
    for (i = 0; i < 3; i++) {
        fl_feed(&c, b, fl_ip(b, 0, 0, 6, fl_srv, fl_me, t, fl_tcp(t, 443, 50000, sisn + 1 + i * 1460, isn + 301, PPC_TCP_ACK, 1460)), 0, 0);
    }
    fl_feed(&c, b, fl_ip(b, 1, 0, 6, fl_me, fl_srv, t, fl_tcp(t, 50000, 443, isn + 301, sisn + 4381, PPC_TCP_FIN | PPC_TCP_ACK, 0)), 1, 0);
    fl_feed(&c, b, fl_ip(b, 0, 0, 6, fl_srv, fl_me, t, fl_tcp(t, 443, 50000, sisn + 4381, isn + 302, PPC_TCP_FIN | PPC_TCP_ACK, 0)), 0, 0);
    fl_feed(&c, b, fl_ip(b, 1, 0, 6, fl_me, fl_srv, t, fl_tcp(t, 50000, 443, isn + 302, sisn + 4382, PPC_TCP_ACK, 0)), 1, 0);
    /* QUIC over IPv6, and a ping */
    {
        uint8_t a6[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10 };
        uint8_t s6[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x20 };
        uint8_t u[1300];
        static const uint8_t ping_to[4] = { 203, 0, 113, 1 };

        memset(u, 'q', sizeof(u));
        be16(u, 54443);
        be16(u + 2, 443);
        be16(u + 4, 8 + 1200);
        be16(u + 6, 0);
        fl_feed(&c, b, fl_ip(b, 1, 1, 17, a6, s6, u, 8 + 1200), 1, 0);
        be16(u, 443);
        be16(u + 2, 54443);
        fl_feed(&c, b, fl_ip(b, 0, 1, 17, s6, a6, u, 8 + 1200), 0, 0);
        memset(u, 0, 64);
        u[0] = 8;
        be16(u + 4, 0x7e00);
        fl_feed(&c, b, fl_ip(b, 1, 0, 1, fl_me, ping_to, u, 64), 1, 0);
        u[0] = 0;
        fl_feed(&c, b, fl_ip(b, 0, 0, 1, ping_to, fl_me, u, 64), 0, 0);
    }
    ppc_flow_tick(c.fl, c.ns + 1000000000u);
    /* the engine did learn the name: what the record leaves out is there */
    memset(&q, 0, sizeof(q));
    q.count = 8;
    n = (int)ppc_flow_list(c.fl, &q, rows, 8, &total);
    for (i = 0; i < (uint32_t)n; i++) {
        named += strstr(rows[i].name, "secret-name") != NULL;
    }
    check("flows: the engine holds the flows, and a name a DNS answer gave", total >= 4 && named == 1);

    base_in(&in, &st);
    in.store = &c.store;
    in.flow = c.fl;
    l.store = &c.store;
    l.calls = 0;
    in.locate = locate;
    in.ctx = &l;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("flows: a record, JSON, schema 6", n > 0 && json_ok(buf) && strstr(buf, "\"schema_version\":6,") != NULL);
    printf("     %d bytes\n", n);
    n2 = ppc_report_write(&in, buf2, sizeof(buf2));
    check("flows: the same tables give the same bytes", n == n2 && memcmp(buf, buf2, (size_t)n) == 0);
    check("flows: the object says what one interface sees, and never that its counts are whole",
          strstr(buf, "\"flows\":{\"seen_here\":\"this_device_and_broadcast_multicast\","
                      "\"other_stations_unicast\":\"only_through_a_mirror_port\",\"counts\":\"as_seen_never_complete\"") != NULL);
    check("flows: its totals", strstr(buf, "\"totals\":{\"flows\":") && strstr(buf, "\"this_device\":") &&
                                   strstr(buf, "\"times_unseen\":0"));
    check("flows: the top flows by bytes, the connection with its service as inferred",
          strstr(buf, "\"top\":{\"by\":\"bytes\",\"total\":") &&
              strstr(buf, "\"protocol\":\"tcp\",\"service\":{\"id\":7,\"word\":\"HTTPS\",\"inferred\":true},"
                          "\"a\":\"192.0.2.10\",\"a_port\":50000,\"b\":\"198.51.100.80\",\"b_port\":443"));
    check("flows: who began it seen (its SYN), its bytes each way, ended as seen, closed",
          strstr(buf, "\"initiator_kind\":\"seen\",\"bytes_ab\":") &&
              strstr(buf, "\"state\":\"ended\",\"ended_kind\":\"seen\",\"tcp_state\":\"closed\"") &&
              strstr(buf, "\"flags\":[\"this_device\""));
    snprintf(want, sizeof(want), "\"syn\":{\"packet\":%u,\"state\":\"in_file\",\"frame\":", (unsigned)syn);
    check("flows: its evidence (first, last, SYN, end) as references the file resolves",
          strstr(buf, "\"evidence\":{\"first\":{\"packet\":") && strstr(buf, want) && strstr(buf, "\"end\":{\"packet\":"));
    check("flows: QUIC over IPv6 and the ping, without ports",
          strstr(buf, "\"ip_version\":6,\"l4\":17,\"protocol\":\"udp\",\"service\":{\"id\":8,\"word\":\"QUIC\"") &&
              strstr(buf, "\"protocol\":\"icmp\",\"service\":{\"id\":3,\"word\":\"ICMP\",\"inferred\":true},"
                          "\"a\":\"192.0.2.10\",\"a_port\":null"));
    check("flows: the talkers and the services", strstr(buf, "\"talkers\":{\"total\":") &&
                                                     strstr(buf, "\"address\":\"198.51.100.80\",\"this_device\":false") &&
                                                     strstr(buf, "\"services\":[{\"id\":") &&
                                                     strstr(buf, "\"word\":\"DNS\",\"inferred\":true"));
    check("flows: no name a DNS answer gave anywhere, and the record says it withheld them",
          !strstr(buf, "secret") && strstr(buf, "\"flow_names\":\"withheld\""));
    in.air = 1;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("flows: AIR has none", n > 0 && strstr(buf, "\"flows\":null") != NULL);
    in.air = 0;
    in.flow = NULL;
    n = ppc_report_write(&in, buf, sizeof(buf));
    check("flows: not running is null", n > 0 && strstr(buf, "\"flows\":null") != NULL);
    ppc_flow_free(c.fl);
    ppc_store_free(&c.store);
}

/* FLOW's tables full: more flows than the table holds, IPv6 addresses of
 * the longest text, every service; with the rest of a full record (bounds). */
static struct ppc_flow *flow_saturated(void)
{
    static struct fl_cap c;
    static uint8_t b[2048];
    struct ppc_flow *fl = ppc_flow_new();
    uint8_t t[64];
    uint8_t s6[16];
    uint8_t d6[16];
    uint32_t i;

    if (!fl) {
        return NULL;
    }
    memset(&c, 0, sizeof(c));
    c.fl = fl;
    c.ns = 1ull << 50;
    if (ppc_store_init(&c.store, 1024, 1u << 18) != 0) {
        ppc_flow_free(fl);
        return NULL;
    }
    ppc_flow_set_self(fl, fl_self);
    for (i = 0; i < PPC_FLOW_MAX + 1024u; i++) {
        uint16_t sp = (uint16_t)(1024u + i);
        uint16_t dp = (uint16_t)(i < 64u ? (i % 2u ? 443u : 53u) : 50000u + i % 1000u);
        unsigned k;

        memset(s6, 0xee, 16);
        memset(d6, 0xdd, 16);
        s6[14] = (uint8_t)(i >> 8);
        s6[15] = (uint8_t)i;
        d6[15] = (uint8_t)(i % 509u);
        for (k = 0; k < 3; k++) {
            uint8_t proto = i % 3u == 0 ? 6 : 17;
            uint32_t n4;

            if (proto == 6) {
                n4 = fl_tcp(t, sp, dp, 1000u + k * 1460u, 1, PPC_TCP_ACK, 0);
            } else {
                memset(t, 0, 8);
                be16(t, sp);
                be16(t + 2, dp);
                be16(t + 4, 8);
                n4 = 8;
            }
            fl_feed(&c, b, fl_ip(b, k != 1, 1, proto, k != 1 ? s6 : d6, k != 1 ? d6 : s6, t, n4), k != 1, 65535);
        }
        if (i % 512u == 511u) {
            ppc_flow_tick(fl, c.ns);
        }
    }
    ppc_store_free(&c.store);
    return fl;
}

int main(void)
{
    test_empty();
    test_loss_scope();
    test_ethernet();
    test_air(0);
    test_air(1);
    test_bounds();
    test_names();
    test_port();
    test_flow();
    printf("ppc_report_test: %d failure(s)\n", failed);
    return failed > 0;
}
