/*
 * Host tests for FLOW's engine (core/pocketpcap/ppc_flow.h,
 * docs/apps/packetshark/FLOW.md §1-§2): both directions in one flow; who
 * began it, SEEN and INFERRED; mid-stream; every TCP state, resets and
 * FIN both ways; idle ends at a tick and what speaks again; own, group and
 * others; fragments; frames of no flow; names from DNS answers (A and
 * AAAA, cut, newest first, never from what is not an answer); findings
 * counted to their flow; the tracked set and its series (enter, keep,
 * leave); talkers and services against the flows' sums; lists (filters,
 * orders, pages, ties); flowof and the view's flow criterion; frames
 * passing unseen; 20,000 flows through a table of 4,096; a recording's
 * minute (the busiest flows since the last call and how many were active,
 * against a count kept here of every frame, flows let go included) and
 * period; every cut length
 * of a DNS answer, each on the heap for ASan; the tables' size.
 *
 * Every frame goes through the real decoder (tests/ppc_testframes.h,
 * documentation addresses and example names only).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_view.h"
#include "ppc_testframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S 1000000000ull
#define MS 1000000ull

static int failures;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

static const uint8_t MAC_SELF[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x5e };
static const uint8_t MAC_C[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0c };
static const uint8_t MAC_MDNS[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb };
static const uint8_t IP_C[4] = { 198, 51, 100, 7 };
static const uint8_t IP_D[4] = { 198, 51, 100, 8 };
static const uint8_t IP_E[4] = { 198, 51, 100, 9 };
static const uint8_t IP_PRN[4] = { 192, 0, 2, 30 };
static const uint8_t IP_BCAST[4] = { 255, 255, 255, 255 };
static const uint8_t IP_MDNS[4] = { 224, 0, 0, 251 };
static const uint8_t IP6_C[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0c };
static const uint8_t IP6_DNS[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x35 };

static struct fb F;
static struct ppc_flow *FL;
static uint32_t SEQ;
static struct ppc_record LAST;

/* ---- frames ------------------------------------------------------------------------------ */

/* An IPv4 frame smac -> dmac, sip -> dip: TCP (flags), UDP, ICMP (flags is
 * the type) or another protocol, with `payload` bytes after its header. */
static void v4(const uint8_t *smac, const uint8_t *dmac, const uint8_t *sip, const uint8_t *dip, unsigned l4,
               unsigned sp, unsigned dp, unsigned flags, unsigned payload)
{
    uint32_t ip;
    uint32_t u = 0;

    fb_reset(&F);
    fb_eth(&F, dmac, smac, 0x0800);
    ip = fb_ip4(&F, l4, sip, dip, 0, 1);
    if (l4 == 6) {
        fb_tcp(&F, sp, dp, 1000, 2000, flags);
    } else if (l4 == 17) {
        u = fb_udp(&F, sp, dp);
    } else if (l4 == 1) {
        fb_u8(&F, flags);
        fb_u8(&F, 0);
        fb_u16(&F, 0);
        fb_u32(&F, 0x00770001u);
    }
    fb_zero(&F, payload);
    if (l4 == 17) {
        fb_udp_end(&F, u);
    }
    fb_ip4_end(&F, ip);
    fb_pad(&F);
}

static void v6(const uint8_t *smac, const uint8_t *dmac, const uint8_t *sip, const uint8_t *dip, unsigned l4,
               unsigned sp, unsigned dp, unsigned flags, unsigned payload)
{
    uint32_t ip;
    uint32_t u = 0;

    fb_reset(&F);
    fb_eth(&F, dmac, smac, 0x86dd);
    ip = fb_ip6(&F, l4, sip, dip);
    if (l4 == 6) {
        fb_tcp(&F, sp, dp, 1000, 2000, flags);
    } else if (l4 == 17) {
        u = fb_udp(&F, sp, dp);
    } else if (l4 == 58) {
        fb_u8(&F, flags);
        fb_u8(&F, 0);
        fb_u16(&F, 0);
        fb_u32(&F, 0x00770001u);
    }
    fb_zero(&F, payload);
    if (l4 == 17) {
        fb_udp_end(&F, u);
    }
    fb_ip6_end(&F, ip);
    fb_pad(&F);
}

static void tcp4(const uint8_t *sip, const uint8_t *dip, unsigned sp, unsigned dp, unsigned flags, unsigned payload)
{
    v4(MAC_A, MAC_B, sip, dip, 6, sp, dp, flags, payload);
}

static void udp4(const uint8_t *sip, const uint8_t *dip, unsigned sp, unsigned dp, unsigned payload)
{
    v4(MAC_A, MAC_B, sip, dip, 17, sp, dp, 0, payload);
}

/* An IPv4 fragment of a UDP datagram: the first (with its UDP header) or
 * a later one (no header). */
static void frag4(const uint8_t *sip, const uint8_t *dip, int first)
{
    uint32_t ip;

    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    ip = fb_ip4(&F, 17, sip, dip, first ? 0x2000u : 185u, 0x99);
    if (first) {
        uint32_t u = fb_udp(&F, 50000, 5000);

        fb_zero(&F, 200);
        fb_udp_end(&F, u);
    } else {
        fb_zero(&F, 120);
    }
    fb_ip4_end(&F, ip);
    fb_pad(&F);
}

static void arp(void)
{
    fb_reset(&F);
    fb_eth(&F, MAC_BCAST, MAC_A, 0x0806);
    fb_u16(&F, 1);
    fb_u16(&F, 0x0800);
    fb_u8(&F, 6);
    fb_u8(&F, 4);
    fb_u16(&F, 1);
    fb_put(&F, MAC_A, 6);
    fb_put(&F, IP_A, 4);
    fb_zero(&F, 6);
    fb_put(&F, IP_B, 4);
    fb_pad(&F);
}

/* A resource record for dns_msg(): owner NULL points at the question. */
struct rr {
    unsigned type;
    unsigned cls;
    const uint8_t *data;
    unsigned len;
    const char *owner;
};

static void dns_msg(unsigned flags, const char *qname, const struct rr *an, unsigned nan, const struct rr *ad,
                    unsigned nad)
{
    unsigned i;

    fb_u16(&F, 0x1234);
    fb_u16(&F, flags);
    fb_u16(&F, qname ? 1 : 0);
    fb_u16(&F, nan);
    fb_u16(&F, 0);
    fb_u16(&F, nad);
    if (qname) {
        fb_dns_name(&F, qname);
        fb_u16(&F, 1);
        fb_u16(&F, 1);
    }
    for (i = 0; i < nan + nad; i++) {
        const struct rr *x = i < nan ? &an[i] : &ad[i - nan];

        if (x->owner) {
            fb_dns_name(&F, x->owner);
        } else {
            fb_u16(&F, 0xc00c);
        }
        fb_u16(&F, x->type);
        fb_u16(&F, x->cls ? x->cls : 1);
        fb_u32(&F, 60);
        fb_u16(&F, x->len);
        fb_put(&F, x->data, x->len);
    }
}

static void dns4(const uint8_t *sip, unsigned sp, const uint8_t *dip, unsigned dp, unsigned flags, const char *qname,
                 const struct rr *an, unsigned nan, const struct rr *ad, unsigned nad)
{
    uint32_t ip;
    uint32_t u;

    fb_reset(&F);
    fb_eth(&F, MAC_A, MAC_B, 0x0800);
    ip = fb_ip4(&F, 17, sip, dip, 0, 7);
    u = fb_udp(&F, sp, dp);
    dns_msg(flags, qname, an, nan, ad, nad);
    fb_udp4_end(&F, ip, u);
    fb_pad(&F);
}

static void dns6(const uint8_t *sip, unsigned sp, const uint8_t *dip, unsigned dp, unsigned flags, const char *qname,
                 const struct rr *an, unsigned nan)
{
    uint32_t ip;
    uint32_t u;

    fb_reset(&F);
    fb_eth(&F, MAC_A, MAC_B, 0x86dd);
    ip = fb_ip6(&F, 17, sip, dip);
    u = fb_udp(&F, sp, dp);
    dns_msg(flags, qname, an, nan, NULL, 0);
    fb_udp_end(&F, u);
    fb_ip6_end(&F, ip);
}

/* ---- feeding ----------------------------------------------------------------------------- */

static void fresh(void)
{
    ppc_flow_free(FL);
    FL = ppc_flow_new();
    SEQ = 0;
}

/* Decode F and hand it over at ns, as the helper does; returns its seq. */
static uint32_t feed_as(uint64_t ns, uint8_t pkttype, uint16_t signal)
{
    struct ppc_frame fr = { F.b, F.n, F.n, 0, pkttype };
    uint32_t pay = ppc_decode(&fr, &LAST);

    LAST.rel_ns = ns;
    LAST.signal = signal;
    LAST.seq = ++SEQ;
    ppc_flow_frame(FL, &LAST, F.b, F.n, pay, SEQ);
    return SEQ;
}

static uint32_t feed(uint64_t ns)
{
    return feed_as(ns, PPC_PKT_UNKNOWN, 0);
}

static struct ppc_flow_totals T(void)
{
    struct ppc_flow_totals t;

    ppc_flow_totals(FL, &t);
    return t;
}

/* The detail of the last frame's flow; 0 or -1. */
static int last_flow(struct ppc_evt_flow_detail *d)
{
    return ppc_flow_get(FL, ppc_flow_of(FL, &LAST), d, NULL, NULL);
}

static struct ppc_flow_query Q(void)
{
    struct ppc_flow_query q;

    memset(&q, 0, sizeof(q));
    q.count = PPC_FLOW_WIRE_ROWS;
    return q;
}

static uint32_t count_q(const struct ppc_flow_query *q)
{
    uint32_t total = 0;

    ppc_flow_list(FL, q, NULL, 0, &total);
    return total;
}

static int printable(const char *s, size_t cap)
{
    size_t i;

    for (i = 0; i < cap; i++) {
        if (s[i] == 0) {
            return 1;
        }
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] >= 0x7f) {
            return 0;
        }
    }
    return 0;
}

/* ---- the tests --------------------------------------------------------------------------- */

static void test_services(void)
{
    unsigned i;
    int words_ok = 1;

    check("443/TCP is HTTPS, 443/UDP QUIC, 80 and 8080 HTTP",
          ppc_flow_service_of(6, 50000, 443) == PPC_SVC_HTTPS && ppc_flow_service_of(17, 443, 50000) == PPC_SVC_QUIC &&
              ppc_flow_service_of(6, 80, 61000) == PPC_SVC_HTTP && ppc_flow_service_of(6, 40000, 8080) == PPC_SVC_HTTP);
    check("the lower well-known port of the two decides",
          ppc_flow_service_of(17, 5353, 53) == PPC_SVC_DNS && ppc_flow_service_of(6, 443, 22) == PPC_SVC_SSH &&
              ppc_flow_service_of(17, 123, 123) == PPC_SVC_NTP && ppc_flow_service_of(17, 68, 67) == PPC_SVC_DHCP);
    check("no well-known port: OTHER TCP or OTHER UDP; port 0 is none",
          ppc_flow_service_of(6, 40000, 50000) == PPC_SVC_OTHER_TCP &&
              ppc_flow_service_of(17, 0, 0) == PPC_SVC_OTHER_UDP && ppc_flow_service_of(6, 0, 61000) == PPC_SVC_OTHER_TCP);
    check("ICMP, ICMPv6 and other protocols by their number",
          ppc_flow_service_of(1, 0, 0) == PPC_SVC_ICMP && ppc_flow_service_of(58, 0, 0) == PPC_SVC_ICMP6 &&
              ppc_flow_service_of(47, 0, 0) == PPC_SVC_OTHER_IP && ppc_flow_service_of(2, 80, 443) == PPC_SVC_OTHER_IP);
    check("a database, MQTT, IPP and RDP by their ports",
          ppc_flow_service_of(6, 50000, 5432) == PPC_SVC_DB && ppc_flow_service_of(6, 8883, 50000) == PPC_SVC_MQTT &&
              ppc_flow_service_of(6, 50000, 9100) == PPC_SVC_IPP && ppc_flow_service_of(6, 50000, 3389) == PPC_SVC_RDP);
    for (i = 0; i < PPC_SVC_COUNT; i++) {
        const char *w = ppc_flow_service_word(i);
        size_t j;

        words_ok &= w && w[0] && strlen(w) <= 12 && strcmp(w, "?") != 0;
        for (j = 0; w && w[j]; j++) {
            words_ok &= (w[j] >= 'A' && w[j] <= 'Z') || (w[j] >= '0' && w[j] <= '9') || w[j] == ' ';
        }
    }
    check("every service has a short upper-case word, \"?\" past the end",
          words_ok && strcmp(ppc_flow_service_word(PPC_SVC_HTTPS), "HTTPS") == 0 &&
              strcmp(ppc_flow_service_word(PPC_SVC_OTHER_TCP), "OTHER TCP") == 0 &&
              strcmp(ppc_flow_service_word(PPC_SVC_COUNT), "?") == 0 && strcmp(ppc_flow_service_word(9999), "?") == 0);
}

static void test_directions(void)
{
    struct ppc_evt_flow_row row[4];
    struct ppc_flow_query q = Q();
    struct ppc_evt_flow_detail d;
    uint64_t ab = 0;
    uint64_t ba = 0;
    uint32_t total = 0;
    uint32_t n;

    fresh();
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(1 * S);
    ab += LAST.wire_len;
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_SYN | PPC_TCP_ACK, 0);
    feed(1 * S + 10 * MS);
    ba += LAST.wire_len;
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    feed(1 * S + 30 * MS);
    ab += LAST.wire_len;
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK | PPC_TCP_PSH, 100);
    feed(1 * S + 40 * MS);
    ab += LAST.wire_len;
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_ACK | PPC_TCP_PSH, 1000);
    feed(1 * S + 60 * MS);
    ba += LAST.wire_len;
    n = ppc_flow_list(FL, &q, row, 4, &total);
    check("both directions of a conversation are one flow", n == 1 && total == 1 && T().flows == 1 && T().tcp == 1);
    check("its ends as text, the one that began it first",
          n == 1 && strcmp(row[0].a, "192.0.2.10") == 0 && strcmp(row[0].b, "198.51.100.7") == 0 &&
              row[0].a_port == 50000 && row[0].b_port == 443 && row[0].l4 == 6 && !row[0].ipv6 &&
              row[0].service == PPC_SVC_HTTPS);
    check("bytes and packets each way",
          n == 1 && row[0].bytes_ab == ab && row[0].bytes_ba == ba && row[0].pkts_ab == 3 && row[0].pkts_ba == 2 &&
              T().bytes == ab + ba && T().packets == 5);
    check("first and last packet, in microseconds",
          n == 1 && row[0].first_us == 1000000u && row[0].last_us == 1060000u && row[0].id != 0);
    check("evidence: first and last packet's numbers",
          ppc_flow_get(FL, row[0].id, &d, NULL, NULL) == 0 && d.first_seq == 1 && d.last_seq == 5);

    fresh();
    v6(MAC_A, MAC_B, IP6_A, IP6_C, 6, 51000, 22, PPC_TCP_ACK, 10);
    feed(2 * S);
    v6(MAC_B, MAC_A, IP6_C, IP6_A, 6, 22, 51000, PPC_TCP_ACK, 40);
    feed(2 * S + MS);
    n = ppc_flow_list(FL, &q, row, 4, &total);
    check("IPv6: both directions one flow, its addresses as text",
          n == 1 && row[0].ipv6 && strcmp(row[0].a, "2001:db8::a") == 0 && strcmp(row[0].b, "2001:db8::c") == 0 &&
              row[0].a_port == 51000 && row[0].b_port == 22 && row[0].service == PPC_SVC_SSH && row[0].pkts_ab == 1 &&
              row[0].pkts_ba == 1);
    check("an IPv4 and an IPv6 conversation are two flows",
          (tcp4(IP_A, IP_C, 51000, 22, PPC_TCP_ACK, 0), feed(3 * S), T().flows == 2));
}

static void test_initiator(void)
{
    struct ppc_evt_flow_detail d;

    fresh();
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(S);
    check("a SYN's sender began it: SEEN",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && (d.row.flags & PPC_FF_INIT_SEEN) &&
              d.init_reason == 1 && !(d.row.flags & PPC_FF_MIDSTREAM) && d.row.tcp == PPC_FT_SYN);

    fresh();
    udp4(IP_A, IP_DNS, 40000, 53, 30);
    feed(S);
    check("the first packet's sender, INFERRED (a query to a server port)",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && !(d.row.flags & PPC_FF_INIT_SEEN) &&
              d.init_reason == 2 && d.row.a_port == 40000);

    fresh();
    udp4(IP_DNS, IP_A, 53, 40000, 30);
    feed(S);
    check("an answer seen first: the server's port makes its receiver the one that began it",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && strcmp(d.row.b, "192.0.2.53") == 0 &&
              d.init_reason == 3 && d.row.a_port == 40000 && d.row.b_port == 53);

    fresh();
    udp4(IP_A, IP_B, 40000, 50000, 30);
    feed(S);
    check("no server port: only the receiver's port is ephemeral, so the receiver began it",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.20") == 0 && d.init_reason == 3 && d.row.a_port == 50000);

    fresh();
    udp4(IP_A, IP_B, 50000, 40000, 30);
    feed(S);
    check("the sender's port ephemeral: the sender",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && d.init_reason == 2);

    fresh();
    udp4(IP_A, IP_B, 50000, 60000, 30);
    feed(S);
    check("both ephemeral: the sender", last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && d.init_reason == 2);

    fresh();
    udp4(IP_A, IP_B, 123, 123, 48);
    feed(S);
    check("both well-known (NTP to NTP): the sender",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && d.init_reason == 2 && d.row.service == PPC_SVC_NTP);

    fresh();
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_ACK | PPC_TCP_PSH, 500);
    feed(S);
    check("TCP without its SYN: mid-stream, the client side by its port, INFERRED",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && (d.row.flags & PPC_FF_MIDSTREAM) &&
              !(d.row.flags & PPC_FF_INIT_SEEN) && d.init_reason == 3 && d.row.tcp == PPC_FT_OPEN &&
              d.row.bytes_ba == LAST.wire_len && d.row.bytes_ab == 0);

    fresh();
    v4(MAC_A, MAC_BCAST, IP_DNS, IP_BCAST, 17, 53, 40000, 0, 20);
    feed(S);
    check("to a broadcast address: its sender, whatever its port",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.53") == 0 && d.init_reason == 2 &&
              (d.row.flags & PPC_FF_GROUP));

    fresh();
    v4(MAC_A, MAC_B, IP_A, IP_C, 1, 0, 0, 8, 32);
    feed(S);
    v4(MAC_B, MAC_A, IP_C, IP_A, 1, 0, 0, 0, 32);
    feed(S + MS);
    check("ICMP: one flow without ports, the first sender",
          last_flow(&d) == 0 && strcmp(d.row.a, "192.0.2.10") == 0 && d.row.a_port == 0 && d.row.b_port == 0 &&
              d.row.pkts_ab == 1 && d.row.pkts_ba == 1 && d.row.service == PPC_SVC_ICMP && d.row.tcp == PPC_FT_NONE &&
              T().icmp == 1 && T().flows == 1);
    v4(MAC_A, MAC_B, IP_A, IP_C, 1, 0, 0, 8, 32);
    F.b[14 + 20 + 4] = 0x55; /* another echo id */
    feed(S + 2 * MS);
    check("ICMP is not split by its echo id", T().flows == 1);
    v6(MAC_A, MAC_B, IP6_A, IP6_C, 58, 0, 0, 128, 16);
    feed(S + 3 * MS);
    check("ICMPv6: its own flow, counted with ICMP",
          last_flow(&d) == 0 && d.row.l4 == 58 && d.row.service == PPC_SVC_ICMP6 && T().icmp == 2);
}

static void test_tcp(void)
{
    struct ppc_evt_flow_detail d;
    uint32_t syn;
    uint32_t synack;
    uint32_t fin2;
    uint32_t rst;
    uint32_t first_id;

    fresh();
    syn = (tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0), feed(S));
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(2 * S);
    check("SYN, and a SYN again: SYN, the first one's number kept",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_SYN && d.syn_seq == syn && d.synack_seq == 0);
    synack = (tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_SYN | PPC_TCP_ACK, 0), feed(2 * S + 20 * MS));
    check("SYN-ACK", last_flow(&d) == 0 && d.row.tcp == PPC_FT_SYNACK && d.synack_seq == synack);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    feed(2 * S + 25 * MS);
    check("the handshake's last ACK: OPEN, timed from the first SYN",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_OPEN && d.handshake_us == 1025000u &&
              !(d.row.flags & PPC_FF_ENDED));
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_FIN | PPC_TCP_ACK, 0);
    feed(3 * S);
    check("a FIN one way: CLOSING, not ended",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_CLOSING && !(d.row.flags & PPC_FF_ENDED) && d.end_seq == 0);
    fin2 = (tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_FIN | PPC_TCP_ACK, 0), feed(3 * S + MS));
    check("FIN both ways: CLOSED and ended (SEEN), the second FIN its end",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_CLOSED && (d.row.flags & PPC_FF_ENDED) && d.end_seq == fin2 &&
              T().ended == 1 && T().active == 0);
    first_id = d.row.id;
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    feed(3 * S + 2 * MS);
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_RST, 0);
    feed(3 * S + 3 * MS);
    check("the last ACK and a reset after the close: counted, still CLOSED",
          last_flow(&d) == 0 && d.row.id == first_id && d.row.tcp == PPC_FT_CLOSED && d.end_seq == fin2 &&
              d.row.pkts_ab == 5 && d.row.pkts_ba == 3);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    syn = feed(4 * S);
    check("a SYN on the ports of a closed flow: a new flow with a new id",
          last_flow(&d) == 0 && d.row.id != first_id && d.row.tcp == PPC_FT_SYN && d.syn_seq == syn &&
              d.first_seq == syn && T().flows == 2 && T().replaced == 0 &&
              ppc_flow_get(FL, first_id, NULL, NULL, NULL) == -1);
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_RST | PPC_TCP_ACK, 0);
    rst = feed_as(4 * S + MS, PPC_PKT_UNKNOWN, PPC_SIG_RST);
    check("a reset: RESET and ended (SEEN), the reset its end, counted from the finding",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_RESET && (d.row.flags & PPC_FF_ENDED) && d.end_seq == rst &&
              d.row.resets == 1 && (d.row.flags & PPC_FF_RESET) && d.handshake_us == 0);

    fresh();
    tcp4(IP_A, IP_C, 50001, 443, PPC_TCP_SYN, 0);
    feed(S);
    tcp4(IP_A, IP_C, 50001, 443, PPC_TCP_ACK, 0);
    feed(S + 30 * MS);
    check("the SYN-ACK unseen: OPEN, the handshake not timed",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_OPEN && d.handshake_us == 0 && d.synack_seq == 0);

    fresh();
    tcp4(IP_C, IP_A, 443, 50002, PPC_TCP_SYN | PPC_TCP_ACK, 0);
    feed(S);
    check("a SYN-ACK first: SYNACK, mid-stream (its SYN unseen)",
          last_flow(&d) == 0 && d.row.tcp == PPC_FT_SYNACK && (d.row.flags & PPC_FF_MIDSTREAM) &&
              strcmp(d.row.a, "192.0.2.10") == 0);
    tcp4(IP_A, IP_C, 50002, 443, PPC_TCP_ACK, 0);
    feed(S + MS);
    check("then the ACK: OPEN, not timed", last_flow(&d) == 0 && d.row.tcp == PPC_FT_OPEN && d.handshake_us == 0);

    fresh();
    tcp4(IP_A, IP_C, 50003, 443, PPC_TCP_FIN | PPC_TCP_ACK, 0);
    feed(S);
    check("a FIN first: CLOSING, mid-stream", last_flow(&d) == 0 && d.row.tcp == PPC_FT_CLOSING &&
                                                  (d.row.flags & PPC_FF_MIDSTREAM));
    tcp4(IP_A, IP_C, 50004, 443, PPC_TCP_RST, 0);
    feed(S);
    check("a reset first: RESET and ended", last_flow(&d) == 0 && d.row.tcp == PPC_FT_RESET &&
                                                (d.row.flags & PPC_FF_ENDED) && T().ended == 1);
    udp4(IP_A, IP_DNS, 40000, 53, 20);
    feed(S);
    check("not TCP: no TCP state", last_flow(&d) == 0 && d.row.tcp == PPC_FT_NONE && d.row.l4 == 17);
}

static void test_findings(void)
{
    struct ppc_evt_flow_detail d;

    fresh();
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK | PPC_TCP_PSH, 500);
    feed(S);
    check("no finding: nothing counted",
          last_flow(&d) == 0 && d.row.retrans == 0 && !(d.row.flags & (PPC_FF_RETRANS | PPC_FF_RESET)));
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK | PPC_TCP_PSH, 500);
    feed_as(S + MS, PPC_PKT_UNKNOWN, PPC_SIG_RETRANS);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK | PPC_TCP_PSH, 500);
    feed_as(S + 2 * MS, PPC_PKT_UNKNOWN, (uint16_t)(PPC_SIG_RETRANS | (PPC_DIAG_TCP_RETRANS << PPC_DIAG_SHIFT)));
    check("retransmissions the findings marked, counted to their flow",
          last_flow(&d) == 0 && d.row.retrans == 2 && (d.row.flags & PPC_FF_RETRANS) && d.row.resets == 0 &&
              !(d.row.flags & PPC_FF_RESET));
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_RST, 0);
    feed_as(S + 3 * MS, PPC_PKT_UNKNOWN, PPC_SIG_RST);
    check("a reset the findings marked", last_flow(&d) == 0 && d.row.resets == 1 && (d.row.flags & PPC_FF_RESET));
    udp4(IP_A, IP_DNS, 40000, 53, 20);
    feed_as(S, PPC_PKT_UNKNOWN, PPC_SIG_DNS_FAIL | PPC_SIG_UNREACH);
    check("other findings are not a flow's retransmissions or resets",
          last_flow(&d) == 0 && d.row.retrans == 0 && d.row.resets == 0 &&
              !(d.row.flags & (PPC_FF_RETRANS | PPC_FF_RESET)));
}

static void test_idle(void)
{
    struct ppc_evt_flow_detail d;
    uint32_t id;

    fresh();
    udp4(IP_A, IP_DNS, 40000, 53, 20);
    feed(S);
    id = ppc_flow_of(FL, &LAST);
    ppc_flow_tick(FL, 100 * S);
    check("silent 99 s: not ended", ppc_flow_get(FL, id, &d, NULL, NULL) == 0 && !(d.row.flags & PPC_FF_ENDED));
    ppc_flow_tick(FL, 121 * S);
    check("silent 120 s at a tick: ended (INFERRED), the end has no packet",
          ppc_flow_get(FL, id, &d, NULL, NULL) == 0 && (d.row.flags & PPC_FF_ENDED) && d.end_seq == 0 &&
              T().ended == 1 && T().active == 0);
    udp4(IP_A, IP_DNS, 40000, 53, 20);
    feed(130 * S);
    check("it speaks again: going again, the same flow",
          ppc_flow_get(FL, id, &d, NULL, NULL) == 0 && !(d.row.flags & PPC_FF_ENDED) && T().ended == 0 &&
              T().active == 1 && T().flows == 1 && d.row.pkts_ab == 2);

    fresh();
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    feed(S);
    id = ppc_flow_of(FL, &LAST);
    ppc_flow_tick(FL, 121 * S);
    check("an open TCP flow silent 120 s: ended, still OPEN",
          ppc_flow_get(FL, id, &d, NULL, NULL) == 0 && (d.row.flags & PPC_FF_ENDED) && d.row.tcp == PPC_FT_OPEN);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(122 * S);
    check("a SYN on its ports then: a new flow",
          last_flow(&d) == 0 && d.row.id != id && d.row.tcp == PPC_FT_SYN && !(d.row.flags & PPC_FF_ENDED) &&
              T().flows == 2 && T().ended == 0);
    ppc_flow_tick(FL, 122 * S + 120 * S);
    check("silent exactly 120 s: ended", last_flow(&d) == 0 && (d.row.flags & PPC_FF_ENDED));
}

static void test_scope(void)
{
    struct ppc_evt_flow_detail d;
    struct ppc_flow_query q = Q();
    struct ppc_evt_flow_talker tk[8];
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;
    int self_out = 0;
    int self_in = 0;
    int bcast = 0;

    fresh();
    ppc_flow_set_self(FL, MAC_SELF);
    v4(MAC_SELF, MAC_B, IP_A, IP_C, 6, 50000, 443, PPC_TCP_SYN, 0);
    feed(S);
    check("from this device's MAC: own", last_flow(&d) == 0 && (d.row.flags & PPC_FF_OWN));
    v4(MAC_B, MAC_SELF, IP_D, IP_A, 17, 53, 40000, 0, 20);
    feed(S);
    check("to this device's MAC: own", last_flow(&d) == 0 && (d.row.flags & PPC_FF_OWN));
    v4(MAC_B, MAC_C, IP_A, IP_E, 17, 40001, 123, 0, 48);
    feed_as(S, PPC_PKT_OUTGOING, 0);
    check("sent by this device (outgoing): own", last_flow(&d) == 0 && (d.row.flags & PPC_FF_OWN));
    v4(MAC_B, MAC_C, IP_B, IP_C, 6, 50000, 80, PPC_TCP_SYN, 0);
    feed(S);
    check("between two other stations: neither own nor group",
          last_flow(&d) == 0 && !(d.row.flags & (PPC_FF_OWN | PPC_FF_GROUP)));
    v4(MAC_B, MAC_BCAST, IP_B, IP_BCAST, 17, 68, 67, 0, 240);
    feed(S);
    check("to the broadcast address: group, not own",
          last_flow(&d) == 0 && (d.row.flags & PPC_FF_GROUP) && !(d.row.flags & PPC_FF_OWN));
    check("the totals: 3 own, 1 between others, 1 group",
          T().own == 3 && T().others == 1 && T().group == 1 && T().flows == 5);
    q.scope = PPC_FSC_OWN;
    check("a list of this device's flows", count_q(&q) == 3);
    q.scope = PPC_FSC_OTHERS;
    check("a list of other stations' unicast", count_q(&q) == 1);
    q.scope = PPC_FSC_GROUP;
    check("a list of group flows", count_q(&q) == 1);
    q.scope = PPC_FSC_ALL;
    check("all of them", count_q(&q) == 5);
    v4(MAC_C, MAC_SELF, IP_C, IP_B, 6, 80, 50000, PPC_TCP_SYN | PPC_TCP_ACK, 0);
    feed(S);
    check("the others' flow answered to this device's MAC: it is own now, counted once",
          last_flow(&d) == 0 && (d.row.flags & PPC_FF_OWN) && T().own == 4 && T().others == 0);
    n = ppc_flow_talkers(FL, PPC_FS_BYTES, tk, 8, &total);
    for (i = 0; i < n; i++) {
        if (strcmp(tk[i].ip, "192.0.2.10") == 0) {
            self_out = (tk[i].flags & PPC_FTK_OWN) != 0;
        }
        if (strcmp(tk[i].ip, "192.0.2.20") == 0) {
            self_in = (tk[i].flags & PPC_FTK_OWN) != 0;
        }
        if (strcmp(tk[i].ip, "255.255.255.255") == 0) {
            bcast = (tk[i].flags & PPC_FTK_GROUP) && !(tk[i].flags & PPC_FTK_OWN);
        }
    }
    check("talkers: this device's addresses own, the broadcast address group",
          self_out && self_in && bcast && total == n && n == 6);

    fresh();
    ppc_flow_set_self(FL, MAC_SELF);
    ppc_flow_set_self(FL, NULL);
    v4(MAC_SELF, MAC_B, IP_A, IP_C, 6, 50000, 443, PPC_TCP_SYN, 0);
    feed(S);
    check("the MAC forgotten: a frame from it is not own", last_flow(&d) == 0 && !(d.row.flags & PPC_FF_OWN));
}

static void test_fragments(void)
{
    struct ppc_evt_flow_detail d;
    struct ppc_flow_query q = Q();
    uint32_t first_id;

    fresh();
    frag4(IP_A, IP_C, 1);
    feed(S);
    first_id = ppc_flow_of(FL, &LAST);
    check("a first fragment: its datagram's flow, with ports",
          ppc_flow_get(FL, first_id, &d, NULL, NULL) == 0 && d.row.a_port == 50000 && d.row.b_port == 5000 &&
              T().fragments == 0);
    frag4(IP_A, IP_C, 0);
    feed(S + MS);
    check("a later fragment: the address pair's flow without ports, same protocol",
          last_flow(&d) == 0 && d.row.id != first_id && d.row.a_port == 0 && d.row.b_port == 0 && d.row.l4 == 17 &&
              d.row.service == PPC_SVC_OTHER_UDP && T().fragments == 1 && T().flows == 2 && T().udp == 2);
    frag4(IP_A, IP_C, 0);
    feed(S + 2 * MS);
    check("the next later fragment: the same flow", last_flow(&d) == 0 && d.row.pkts_ab == 2 && T().flows == 2 &&
                                                      T().fragments == 2);
    q.l4 = 17;
    check("both are UDP flows", count_q(&q) == 2);
}

static void test_non_ip(void)
{
    fresh();
    arp();
    feed(S);
    fb_reset(&F);
    fb_eth(&F, MAC_BCAST, MAC_A, 0x88b5); /* a local experimental ethertype */
    fb_zero(&F, 46);
    feed(S);
    check("ARP and other link-layer frames: in no flow, counted", T().non_ip == 2 && T().flows == 0 &&
                                                                      ppc_flow_of(FL, &LAST) == 0);
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    fb_u8(&F, 0x45);
    fb_zero(&F, 5);
    feed(S);
    check("an IPv4 header cut before its addresses: in no flow", T().non_ip == 3 && T().flows == 0);
    v4(MAC_A, MAC_B, IP_A, IP_C, 47, 0, 0, 0, 24);
    feed(S);
    check("another IP protocol (GRE): a flow of its own, OTHER IP",
          T().flows == 1 && T().other == 1 && ppc_flow_of(FL, &LAST) != 0);
    {
        struct ppc_record r = LAST;

        r.flags |= PPC_F_AIR;
        ppc_flow_frame(FL, &r, F.b, F.n, 0, ++SEQ);
        check("an AIR record is not looked at", T().flows == 1 && T().packets == 1 && T().non_ip == 3 &&
                                                    ppc_flow_of(FL, &r) == 0);
    }
}

static void test_names(void)
{
    static const uint8_t c4[4] = { 198, 51, 100, 7 };
    static const uint8_t d4[4] = { 198, 51, 100, 8 };
    static const uint8_t e4[4] = { 198, 51, 100, 9 };
    static const uint8_t cname[] = { 3, 'c', 'd', 'n', 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'o', 'r', 'g', 0 };
    struct rr a = { 1, 1, c4, 4, NULL };
    struct ppc_evt_flow_detail d;
    struct ppc_evt_flow_talker tk[16];
    uint32_t dns_seq;
    uint32_t n;
    uint32_t i;
    int named = 0;

    fresh();
    dns4(IP_DNS, 53, IP_A, 40000, 0x8180, "www.example.net", &a, 1, NULL, 0);
    dns_seq = feed(S);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(S + 10 * MS);
    check("an A answer names its address: the flow's b, INFERRED, with the answer's number",
          last_flow(&d) == 0 && (d.row.flags & PPC_FF_NAMED) && strcmp(d.row.name, "www.example.net") == 0 &&
              d.name_seq == dns_seq && T().names == 1);
    udp4(IP_A, IP_DNS, 40000, 53, 20);
    feed(S + 20 * MS);
    check("the resolver's own flow is not named by it", last_flow(&d) == 0 && !(d.row.flags & PPC_FF_NAMED) &&
                                                            d.row.name[0] == '\0' && d.name_seq == 0);
    {
        struct rr b = { 1, 1, c4, 4, NULL };

        dns4(IP_DNS, 53, IP_A, 40001, 0x8180, "cdn.example.org", &b, 1, NULL, 0);
        dns_seq = feed(2 * S);
    }
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    feed(2 * S + MS);
    check("the newest answer wins", last_flow(&d) == 0 && strcmp(d.row.name, "cdn.example.org") == 0 &&
                                        d.name_seq == dns_seq && T().names == 1);
    {
        struct rr six = { 28, 1, IP6_C, 16, NULL };

        dns6(IP6_DNS, 53, IP6_A, 40002, 0x8180, "v6.example.net", &six, 1);
        dns_seq = feed(3 * S);
    }
    v6(MAC_A, MAC_B, IP6_A, IP6_C, 6, 50001, 443, PPC_TCP_SYN, 0);
    feed(3 * S + MS);
    check("an AAAA answer names an IPv6 address", last_flow(&d) == 0 && strcmp(d.row.name, "v6.example.net") == 0 &&
                                                      d.name_seq == dns_seq && T().names == 2);
    {
        static const char *longname = "a-label-of-twenty-five-ch.another-label-of-26-chars.example.net";
        struct rr x = { 1, 1, d4, 4, NULL };

        dns4(IP_DNS, 53, IP_A, 40003, 0x8180, longname, &x, 1, NULL, 0);
        feed(4 * S);
        tcp4(IP_A, IP_D, 50002, 80, PPC_TCP_SYN, 0);
        feed(4 * S + MS);
        check("a long name is cut to the field, printable",
              last_flow(&d) == 0 && strlen(d.row.name) == PPC_FLOW_NAME - 1 &&
                  strncmp(d.row.name, longname, PPC_FLOW_NAME - 1) == 0 && printable(d.row.name, sizeof(d.row.name)));
    }
    {
        struct rr x = { 1, 1, e4, 4, NULL };
        struct rr cn = { 5, 1, cname, sizeof(cname), NULL };
        struct rr chain[2];

        dns4(IP_DNS, 53, IP_A, 40004, 0x0100, "query.example.net", &x, 1, NULL, 0);
        feed(5 * S);
        tcp4(IP_A, IP_E, 50003, 80, PPC_TCP_SYN, 0);
        feed(5 * S + MS);
        check("a query (QR clear) names nothing, even with an answer section", last_flow(&d) == 0 &&
                                                                                 !(d.row.flags & PPC_FF_NAMED));
        dns4(IP_DNS, 53, IP_A, 40005, 0x8183, "gone.example.net", &x, 1, NULL, 0);
        feed(5 * S + 2 * MS);
        dns4(IP_A, 40006, IP_DNS, 53, 0x8180, "spoof.example.net", &x, 1, NULL, 0);
        feed(5 * S + 3 * MS);
        dns4(IP_DNS, 53, IP_A, 40007, 0x8180, "extra.example.net", &cn, 1, &x, 1);
        feed(5 * S + 4 * MS);
        x.cls = 3;
        dns4(IP_DNS, 53, IP_A, 40008, 0x8180, "chaos.example.net", &x, 1, NULL, 0);
        feed(5 * S + 5 * MS);
        tcp4(IP_A, IP_E, 50003, 80, PPC_TCP_ACK, 0);
        feed(6 * S);
        check("an error answer, a response to port 53, an additional record, another class: no name",
              last_flow(&d) == 0 && !(d.row.flags & PPC_FF_NAMED) && T().names == 3);
        x.cls = 1;
        chain[0] = cn;
        chain[1] = (struct rr){ 1, 1, e4, 4, "cdn.example.org" };
        dns4(IP_DNS, 53, IP_A, 40009, 0x8180, "WwW.ExAmPlE.NeT", chain, 2, NULL, 0);
        dns_seq = feed(7 * S);
        tcp4(IP_A, IP_E, 50003, 80, PPC_TCP_ACK, 0);
        feed(7 * S + MS);
        check("through a CNAME: the address takes the question's name, lowercased",
              last_flow(&d) == 0 && strcmp(d.row.name, "www.example.net") == 0 && d.name_seq == dns_seq);
    }
    {
        struct rr m = { 1, 0x8001, IP_PRN, 4, "printer.local" };

        dns4(IP_PRN, 5353, IP_MDNS, 5353, 0x8400, NULL, &m, 1, NULL, 0);
        memcpy(F.b, MAC_MDNS, 6);
        feed(8 * S);
        n = ppc_flow_talkers(FL, PPC_FS_BYTES, tk, 16, NULL);
        for (i = 0; i < n; i++) {
            if (strcmp(tk[i].ip, "192.0.2.30") == 0) {
                named = (tk[i].flags & PPC_FTK_NAMED) && strcmp(tk[i].name, "printer.local") == 0;
            }
        }
        check("an mDNS answer without a question: its record's own name (cache-flush bit aside)", named);
    }
    {
        static const uint8_t z4[4];
        struct rr z = { 1, 1, z4, 4, NULL };
        uint64_t before = T().names;

        dns4(IP_DNS, 53, IP_A, 40010, 0x8180, "blocked.example.net", &z, 1, NULL, 0);
        feed(9 * S);
        check("an answer of 0.0.0.0 (a resolver's block) names nothing", T().names == before);
    }
}

/* Every cut length of a DNS answer, each copied to a heap block of exactly
 * that size, so ASan sees any read past the captured bytes. An address is
 * named only when its whole record was captured. */
static void test_dns_cuts(void)
{
    static const uint8_t six[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0d };
    static const uint8_t cname[] = { 3, 'c', 'd', 'n', 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'o', 'r', 'g', 0 };
    struct rr an[3] = { { 5, 1, cname, sizeof(cname), NULL }, { 1, 1, IP_C, 4, NULL }, { 28, 1, six, 16, NULL } };
    struct fb whole;
    uint32_t a_end;
    uint32_t six_end;
    uint32_t len;
    int ok = 1;
    int named_whole = 0;

    dns4(IP_DNS, 53, IP_A, 40000, 0x8180, "cut.example.net", an, 3, NULL, 0);
    whole = F;
    /* Where the A and the AAAA records end in the frame (no padding: the
     * message is longer than Ethernet's minimum). */
    six_end = whole.n;
    a_end = six_end - (2u + 10u + 16u);
    for (len = 0; len <= whole.n; len++) {
        uint8_t *b = malloc(len ? len : 1u);
        struct ppc_frame fr;
        struct ppc_record r;
        uint32_t pay;
        struct ppc_flow_totals t;

        if (!b) {
            ok = 0;
            break;
        }
        memcpy(b, whole.b, len);
        fr.data = b;
        fr.cap_len = len;
        fr.wire_len = whole.n;
        fr.ts_ns = 0;
        fr.pkttype = PPC_PKT_UNKNOWN;
        pay = ppc_decode(&fr, &r);
        r.rel_ns = S;
        fresh();
        ppc_flow_frame(FL, &r, b, len, pay, 1);
        ppc_flow_totals(FL, &t);
        ok &= t.names == (uint64_t)(len >= six_end ? 2 : len >= a_end ? 1 : 0);
        named_whole = len == whole.n && t.names == 2;
        free(b);
    }
    check("every cut length of a DNS answer, on the heap: nothing read past it, a name only for a whole record",
          ok && named_whole);
}

static void test_series(void)
{
    uint32_t id[20];
    struct ppc_evt_flow_detail d;
    struct ppc_evt_flow_series ab;
    struct ppc_evt_flow_series ba;
    uint64_t t = S;
    unsigned i;
    unsigned sec;
    int ok;
    uint32_t sent19 = 0;
    uint32_t back19 = 0;

    fresh();
    /* 20 flows; flow i sends (i + 1) x 100 payload bytes a second. */
    for (i = 0; i < 20; i++) {
        udp4(IP_A, IP_C, 40000 + i, 5000, 100 * (i + 1));
        feed(t);
        id[i] = ppc_flow_of(FL, &LAST);
        if (i == 19) {
            sent19 = LAST.wire_len;
        }
    }
    udp4(IP_C, IP_A, 5000, 40019, 10);
    feed(t);
    back19 = LAST.wire_len;
    ppc_flow_tick(FL, t + S);
    ok = 1;
    for (i = 0; i < 20; i++) {
        int tracked = ppc_flow_get(FL, id[i], &d, NULL, NULL) == 0 && (d.row.flags & PPC_FF_TRACKED);

        ok &= tracked == (i >= 4);
    }
    check("the 16 flows with the most bytes over the last seconds are tracked", ok);
    check("a newly tracked flow's series starts at that tick, each way",
          ppc_flow_get(FL, id[19], &d, &ab, &ba) == 0 && ab.n == 1 && ba.n == 1 && ab.dir == 0 && ba.dir == 1 &&
              ab.id == id[19] && ab.bytes[0] == sent19 && ba.bytes[0] == back19 && d.row.rate_bps == (sent19 + back19) * 8u);
    check("an untracked flow has no series",
          ppc_flow_get(FL, id[0], &d, &ab, &ba) == 0 && ab.n == 0 && ba.n == 0 && ab.id == id[0]);
    for (sec = 1; sec <= 3; sec++) {
        t += S;
        for (i = 0; i < 20; i++) {
            udp4(IP_A, IP_C, 40000 + i, 5000, 100 * (i + 1));
            feed(t);
        }
        ppc_flow_tick(FL, t + S);
    }
    check("kept: its series grows a second a tick, oldest first, the newest last",
          ppc_flow_get(FL, id[19], &d, &ab, &ba) == 0 && ab.n == 4 && ab.bytes[0] == sent19 && ab.bytes[3] == sent19 &&
              ba.bytes[0] == back19 && ba.bytes[3] == 0 && (d.row.flags & PPC_FF_TRACKED) && d.active_s == 4);
    t += S;
    udp4(IP_A, IP_C, 40000, 5000, 1400);
    for (i = 0; i < 30; i++) {
        feed(t);
    }
    ppc_flow_tick(FL, t + S);
    check("a busier flow joins: its series starts empty at this tick",
          ppc_flow_get(FL, id[0], &d, &ab, &ba) == 0 && (d.row.flags & PPC_FF_TRACKED) && ab.n == 1);
    check("the least busy tracked flow leaves the set and loses its series",
          ppc_flow_get(FL, id[4], &d, &ab, &ba) == 0 && !(d.row.flags & PPC_FF_TRACKED) && ab.n == 0 && ba.n == 0);
    for (sec = 0; sec < 70; sec++) {
        t += S;
        udp4(IP_A, IP_C, 40019, 5000, 100 * 20);
        feed(t);
        ppc_flow_tick(FL, t + S);
    }
    check("a series holds the last 60 seconds", ppc_flow_get(FL, id[19], &d, &ab, &ba) == 0 &&
                                                    ab.n == PPC_FLOW_SERIES_N && ab.bytes[PPC_FLOW_SERIES_N - 1] == sent19);
    check("flows silent for the window are not tracked",
          ppc_flow_get(FL, id[0], &d, &ab, NULL) == 0 && !(d.row.flags & PPC_FF_TRACKED) && ab.n == 0);
    check("the peak is the busiest second", ppc_flow_get(FL, id[0], &d, NULL, NULL) == 0 &&
                                                d.peak_bps >= 30u * 1400u * 8u && d.row.rate_bps == 0);
}

/* Mixed traffic: TCP, UDP, ICMP, IPv6, a broadcast. */
static void mixed(void)
{
    unsigned i;

    for (i = 0; i < 6; i++) {
        tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 200 * i);
        feed(S + i * MS);
        tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_ACK, 1000);
        feed(S + i * MS);
    }
    tcp4(IP_A, IP_B, 50001, 22, PPC_TCP_SYN, 0);
    feed(2 * S);
    tcp4(IP_A, IP_B, 50002, 80, PPC_TCP_SYN, 0);
    feed(2 * S);
    udp4(IP_A, IP_DNS, 40000, 53, 30);
    feed(3 * S);
    udp4(IP_DNS, IP_A, 53, 40000, 90);
    feed(3 * S);
    v4(MAC_A, MAC_B, IP_A, IP_C, 1, 0, 0, 8, 56);
    feed(4 * S);
    v6(MAC_A, MAC_B, IP6_A, IP6_C, 6, 50003, 443, PPC_TCP_ACK, 300);
    feed(5 * S);
    v6(MAC_A, MAC_B, IP6_A, IP6_C, 58, 0, 0, 128, 8);
    feed(5 * S);
    v4(MAC_B, MAC_BCAST, IP_B, IP_BCAST, 17, 68, 67, 0, 240);
    feed(6 * S);
    v4(MAC_A, MAC_B, IP_A, IP_C, 47, 0, 0, 0, 24);
    feed(6 * S);
}

static void test_sums(void)
{
    struct ppc_evt_flow_row rows[PPC_FLOW_WIRE_ROWS];
    struct ppc_evt_flow_talker tk[16];
    struct ppc_evt_flow_svc sv[PPC_SVC_COUNT];
    struct ppc_flow_query q = Q();
    struct ppc_flow_totals t;
    uint64_t fb_sum = 0;
    uint64_t fp_sum = 0;
    uint64_t out = 0;
    uint64_t in = 0;
    uint64_t sb = 0;
    uint64_t sp = 0;
    uint32_t sflows = 0;
    uint32_t permille = 0;
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;
    int ordered = 1;
    int a_ok = 0;

    fresh();
    mixed();
    t = T();
    n = ppc_flow_list(FL, &q, rows, PPC_FLOW_WIRE_ROWS, &total);
    for (i = 0; i < n; i++) {
        fb_sum += rows[i].bytes_ab + rows[i].bytes_ba;
        fp_sum += rows[i].pkts_ab + rows[i].pkts_ba;
    }
    check("the flows' bytes and packets are the totals'", n == total && n == t.flows && fb_sum == t.bytes &&
                                                              fp_sum == t.packets && t.flows == 9);
    check("the protocols' counts add up to the flows", t.tcp + t.udp + t.icmp + t.other == t.flows && t.tcp == 4 &&
                                                           t.udp == 2 && t.icmp == 2 && t.other == 1);
    n = ppc_flow_talkers(FL, PPC_FS_BYTES, tk, 16, &total);
    for (i = 0; i < n; i++) {
        out += tk[i].bytes_out;
        in += tk[i].bytes_in;
        if (i > 0 && tk[i].bytes_out + tk[i].bytes_in > tk[i - 1].bytes_out + tk[i - 1].bytes_in) {
            ordered = 0;
        }
        if (strcmp(tk[i].ip, "192.0.2.10") == 0) {
            a_ok = tk[i].flows == 6 && tk[i].peers == 3 && i == 0;
        }
    }
    check("the talkers' bytes out and in are each the flows' bytes, busiest first",
          n == total && n == t.hosts && n == 7 && out == t.bytes && in == t.bytes && ordered);
    check("a talker's flows and distinct peers", a_ok);
    n = ppc_flow_services(FL, sv, PPC_SVC_COUNT, &total);
    ordered = 1;
    for (i = 0; i < n; i++) {
        sb += sv[i].bytes;
        sp += sv[i].packets;
        sflows += sv[i].flows;
        permille += sv[i].permille;
        if (i > 0 && sv[i].bytes > sv[i - 1].bytes) {
            ordered = 0;
        }
    }
    check("the services' bytes, packets and flows are the flows'",
          n == total && n == t.services && sb == t.bytes && sp == t.packets && sflows == t.flows && ordered);
    check("the shares add up to at most 1000 permille, losing at most one each to rounding",
          permille <= 1000u && permille + n >= 1000u);
    check("HTTPS carries the most here", n > 0 && sv[0].service == PPC_SVC_HTTPS && sv[0].flows == 2);
    check("a shorter answer than there are services", ppc_flow_services(FL, sv, 2, &total) == 2 && total == n);
    ppc_flow_tick(FL, 7 * S);
    n = ppc_flow_talkers(FL, PPC_FS_RATE, tk, 16, &total);
    check("a talker's rate: its bytes in and out of the last second", n == 7 && tk[0].rate_bps > 0 &&
                                                                          tk[0].rate_bps >= tk[n - 1].rate_bps);
    check("the totals' rate and peak", T().rate_bps == t.bytes * 8u && T().rate_pps == t.packets &&
                                            T().peak_bps == T().rate_bps);
    ppc_flow_tick(FL, 8 * S);
    check("a second without frames: no rate, the peak kept", T().rate_bps == 0 && T().peak_bps == t.bytes * 8u);
    n = ppc_flow_talkers(FL, PPC_FS_RECENT, tk, 3, &total);
    check("talkers by the newest packet, cut to what was asked", n == 3 && total == 7 && tk[0].last_us >= tk[1].last_us &&
                                                                     tk[1].last_us >= tk[2].last_us);
    n = ppc_flow_talkers(FL, PPC_FS_PACKETS, tk, 16, &total);
    check("talkers by packets", n == 7 && tk[0].pkts_in + tk[0].pkts_out >= tk[1].pkts_in + tk[1].pkts_out);
}

/* The rows of a query, every page of `page` rows joined. */
static uint32_t all_pages(struct ppc_flow_query q, uint32_t page, struct ppc_evt_flow_row *out, uint32_t cap)
{
    uint32_t got = 0;
    uint32_t total = 0;
    unsigned guard;

    q.offset = 0;
    for (guard = 0; guard < 1000 && got < cap; guard++) {
        uint32_t n = ppc_flow_list(FL, &q, out + got, page < cap - got ? page : cap - got, &total);

        got += n;
        q.offset += n;
        if (n == 0 || q.offset >= total) {
            break;
        }
    }
    return got;
}

static void test_list(void)
{
    struct ppc_evt_flow_row rows[64];
    struct ppc_evt_flow_row whole[64];
    struct ppc_flow_query q = Q();
    uint32_t total = 0;
    uint32_t n;
    uint32_t i;
    unsigned s;
    int ok;

    fresh();
    mixed();
    /* Five flows of the same size, for ties. */
    for (i = 0; i < 5; i++) {
        udp4(IP_B, IP_C, 41000 + i, 9999, 100);
        feed(10 * S + i * MS);
    }
    q.l4 = 6;
    check("TCP only", count_q(&q) == 4);
    q.l4 = 17;
    check("UDP only", count_q(&q) == 7);
    q.l4 = 1;
    check("ICMP and ICMPv6", count_q(&q) == 2);
    q.l4 = 255;
    check("the rest (another IP protocol)", count_q(&q) == 1);
    q.l4 = 0;
    check("every protocol", count_q(&q) == 14);
    q.service = PPC_SVC_HTTPS;
    check("by service", count_q(&q) == 2);
    q.service = 0;
    q.host_len = 4;
    memcpy(q.host, IP_C, 4);
    check("by an IPv4 host at either end", count_q(&q) == 8);
    q.host_len = 16;
    memset(q.host, 0, 16);
    memcpy(q.host, IP6_C, 16);
    check("by an IPv6 host", count_q(&q) == 2);
    q.host_len = 6;
    check("a MAC host matches no flow", count_q(&q) == 0);
    q.host_len = 0;
    tcp4(IP_A, IP_B, 50001, 22, PPC_TCP_RST, 0);
    feed(11 * S);
    q.state = PPC_FST_ENDED;
    check("ended flows", count_q(&q) == 1);
    q.state = PPC_FST_ACTIVE;
    check("active flows", count_q(&q) == 13);
    q.state = PPC_FST_ALL;
    for (s = 0; s < PPC_FS_COUNT; s++) {
        q.sort = (uint8_t)s;
        n = ppc_flow_list(FL, &q, whole, 64, &total);
        ok = n == 14 && total == 14;
        for (i = 1; i < n; i++) {
            const struct ppc_evt_flow_row *p = &whole[i - 1];
            const struct ppc_evt_flow_row *c = &whole[i];
            uint64_t kp;
            uint64_t kc;

            switch (s) {
            case PPC_FS_PACKETS:
                kp = (uint64_t)p->pkts_ab + p->pkts_ba;
                kc = (uint64_t)c->pkts_ab + c->pkts_ba;
                break;
            case PPC_FS_RATE:
                kp = p->rate_bps;
                kc = c->rate_bps;
                break;
            case PPC_FS_RECENT:
                kp = p->last_us;
                kc = c->last_us;
                break;
            case PPC_FS_DURATION:
                kp = p->last_us - p->first_us;
                kc = c->last_us - c->first_us;
                break;
            case PPC_FS_START:
                kp = c->first_us; /* oldest first: reversed */
                kc = p->first_us;
                break;
            default:
                kp = p->bytes_ab + p->bytes_ba;
                kc = c->bytes_ab + c->bytes_ba;
                break;
            }
            ok &= kp > kc || (kp == kc && p->id < c->id);
        }
        n = all_pages(q, 3, rows, 64);
        ok &= n == 14 && memcmp(rows, whole, sizeof(rows[0]) * 14) == 0;
        check(s == PPC_FS_BYTES      ? "by bytes, ties by id; pages of 3 join to the whole list"
              : s == PPC_FS_PACKETS  ? "by packets, ties by id; pages join"
              : s == PPC_FS_RATE     ? "by rate, ties by id; pages join"
              : s == PPC_FS_RECENT   ? "by the newest packet, ties by id; pages join"
              : s == PPC_FS_DURATION ? "by duration, ties by id; pages join"
                                     : "by the first packet, oldest first, ties by id; pages join",
              ok);
    }
    q.sort = PPC_FS_BYTES;
    ppc_flow_list(FL, &q, whole, 64, &total);
    q.offset = 13;
    n = ppc_flow_list(FL, &q, rows, 24, &total);
    check("the last page holds what is left", n == 1 && total == 14 && rows[0].id == whole[13].id);
    q.offset = 14;
    check("a page past the end is empty, the total still told", ppc_flow_list(FL, &q, rows, 24, &total) == 0 &&
                                                                    total == 14);
    q.offset = 0xffffffffu;
    check("an offset past every table is empty", ppc_flow_list(FL, &q, rows, 24, &total) == 0 && total == 14);
    q.offset = 0;
    q.sort = 200;
    n = ppc_flow_list(FL, &q, rows, 24, &total);
    check("an unknown order is bytes'", n == 14 && rows[0].id == whole[0].id);
    q.sort = PPC_FS_BYTES;
    n = ppc_flow_list(FL, &q, rows, 0, &total);
    check("no room: no rows, the total told", n == 0 && total == 14);
    ok = 1;
    n = ppc_flow_list(FL, &q, rows, 24, &total);
    for (i = 0; i < n; i++) {
        ok &= printable(rows[i].a, sizeof(rows[i].a)) && printable(rows[i].b, sizeof(rows[i].b)) &&
              printable(rows[i].name, sizeof(rows[i].name)) && rows[i].service < PPC_SVC_COUNT &&
              rows[i].tcp < PPC_FT_COUNT;
    }
    check("every row's text printable, its words in range", ok);
}

static unsigned ref_sort;

/* The list's order, written out again for qsort: the reference. */
static int ref_cmp(const void *x, const void *y)
{
    const struct ppc_evt_flow_row *a = x;
    const struct ppc_evt_flow_row *b = y;
    uint64_t ka = ref_sort == PPC_FS_START ? a->first_us : a->bytes_ab + a->bytes_ba;
    uint64_t kb = ref_sort == PPC_FS_START ? b->first_us : b->bytes_ab + b->bytes_ba;

    if (ka != kb) {
        return ref_sort == PPC_FS_START ? (ka < kb ? -1 : 1) : (ka > kb ? -1 : 1);
    }
    return a->id < b->id ? -1 : a->id > b->id ? 1 : 0;
}

/* Pages deeper than the first rows: counted first, then selected from the
 * nearer end (the back half in the reverse order). Every page of 300 flows
 * in two orders, with ties, against a qsort of every row. */
static void test_deep_pages(void)
{
    static struct ppc_evt_flow_row ref[300];
    static struct ppc_evt_flow_row page[PPC_FLOW_WIRE_ROWS];
    static const uint32_t offsets[] = { 0, 1, 23, 40, 41, 64, 100, 149, 150, 151, 200, 276, 277, 299 };
    struct ppc_flow_query q = Q();
    uint32_t total = 0;
    uint32_t i;
    unsigned s;
    int ok = 1;

    fresh();
    for (i = 0; i < 300; i++) {
        udp4(IP_A, IP_C, 20000 + i, 7000, 10u * (i % 37u));
        feed(S + (uint64_t)((i * 7919u) % 300u) * MS);
    }
    for (i = 0; i < 300; i++) {
        struct ppc_evt_flow_detail d;

        ok &= ppc_flow_get(FL, i + 1u, &d, NULL, NULL) == 0;
        ref[i] = d.row;
    }
    check("300 flows, ids 1 to 300", ok && T().flows == 300);
    for (s = 0; s < 2; s++) {
        ref_sort = s ? PPC_FS_START : PPC_FS_BYTES;
        qsort(ref, 300, sizeof(ref[0]), ref_cmp);
        q.sort = (uint8_t)ref_sort;
        ok = 1;
        for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            uint32_t want = 300u - offsets[i] < PPC_FLOW_WIRE_ROWS ? 300u - offsets[i] : PPC_FLOW_WIRE_ROWS;
            uint32_t n;
            uint32_t j;

            q.offset = offsets[i];
            n = ppc_flow_list(FL, &q, page, PPC_FLOW_WIRE_ROWS, &total);
            ok &= n == want && total == 300;
            for (j = 0; j < n && j < want; j++) {
                ok &= page[j].id == ref[offsets[i] + j].id;
            }
        }
        for (i = 0; i < 300; i += 24) {
            uint32_t n;
            uint32_t j;

            q.offset = i;
            n = ppc_flow_list(FL, &q, page, 24, &total);
            for (j = 0; j < n; j++) {
                ok &= page[j].id == ref[i + j].id;
            }
            ok &= n == (300u - i < 24u ? 300u - i : 24u);
        }
        check(s ? "every deep page by the first packet (oldest first) is the reference's"
                : "every deep page by bytes, ties by id, front and back half, is the reference's",
              ok);
    }
    q.sort = PPC_FS_BYTES;
    q.offset = 0;
    check("a whole list of 300 rows at once is the reference's order",
          ppc_flow_list(FL, &q, ref, 300, &total) == 300 && total == 300 &&
              (ref_sort = PPC_FS_BYTES, 1));
    {
        static struct ppc_evt_flow_row again[300];

        memcpy(again, ref, sizeof(again));
        qsort(again, 300, sizeof(again[0]), ref_cmp);
        check("(sorted already)", memcmp(again, ref, sizeof(again)) == 0);
    }
    q.offset = 299;
    check("the last row alone", ppc_flow_list(FL, &q, page, 24, &total) == 1 && page[0].id == ref[299].id);
    q.offset = 300;
    check("a deep page past the end: none, the total told", ppc_flow_list(FL, &q, page, 24, &total) == 0 &&
                                                               total == 300);
    q.offset = 100;
    q.service = PPC_SVC_DNS;
    check("a deep page of a query that keeps nothing", ppc_flow_list(FL, &q, page, 24, &total) == 0 && total == 0);
}

static void test_flowof_filter(void)
{
    struct ppc_record recs[32];
    uint32_t ids[32];
    struct ppc_filter f;
    struct ppc_filter keep;
    uint32_t n = 0;
    uint32_t i;
    uint32_t tcp_id;
    uint32_t matched = 0;
    int ok = 1;

    fresh();
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(S);
    recs[n++] = LAST;
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_SYN | PPC_TCP_ACK, 0);
    feed(S);
    recs[n++] = LAST;
    tcp4(IP_A, IP_C, 50001, 443, PPC_TCP_SYN, 0); /* another port: another flow */
    feed(S);
    recs[n++] = LAST;
    tcp4(IP_C, IP_A, 50000, 443, PPC_TCP_ACK, 0); /* the ports the other way round: another flow */
    feed(S);
    recs[n++] = LAST;
    udp4(IP_A, IP_C, 50000, 443, 20); /* UDP on the same ports */
    feed(S);
    recs[n++] = LAST;
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 100);
    feed(S);
    recs[n++] = LAST;
    frag4(IP_A, IP_C, 0);
    feed(S);
    recs[n++] = LAST;
    v4(MAC_A, MAC_B, IP_A, IP_C, 1, 0, 0, 8, 8);
    feed(S);
    recs[n++] = LAST;
    arp();
    feed(S);
    recs[n++] = LAST;
    for (i = 0; i < n; i++) {
        ids[i] = ppc_flow_of(FL, &recs[i]);
    }
    tcp_id = ids[0];
    check("flowof: a stored packet's flow, either way; none for ARP",
          tcp_id != 0 && ids[1] == tcp_id && ids[5] == tcp_id && ids[2] != tcp_id && ids[3] != tcp_id &&
              ids[4] != tcp_id && ids[4] != 0 && ids[6] != 0 && ids[7] != 0 && ids[8] == 0 && ids[6] != ids[4]);
    memset(&f, 0, sizeof(f));
    f.classes = PPC_CLASSES_ALL;
    f.port = 7;
    keep = f;
    check("an unknown flow: -1, the filter untouched",
          ppc_flow_filter(FL, 999999, &f) == -1 && memcmp(&f, &keep, sizeof(f)) == 0 &&
              ppc_flow_filter(FL, 0, &f) == -1);
    f.port = 0;
    check("the filter of a flow: its protocol, ends and ports, a first",
          ppc_flow_filter(FL, tcp_id, &f) == 0 && f.flow_alen == 4 && f.flow_l4 == 6 &&
              memcmp(f.flow_a, IP_A, 4) == 0 && memcmp(f.flow_b, IP_C, 4) == 0 && f.flow_pa == 50000 &&
              f.flow_pb == 443 && f.classes == PPC_CLASSES_ALL && f.host_len == 0);
    for (i = 0; i < n; i++) {
        int m = ppc_filter_match(&f, &recs[i]);

        matched += (uint32_t)m;
        ok &= m == (ids[i] == tcp_id);
    }
    check("the view keeps exactly its packets, both ways", ok && matched == 3);
    ok = ppc_flow_filter(FL, ids[7], &f) == 0 && f.flow_l4 == 1 && f.flow_pa == 0 && f.flow_pb == 0;
    for (i = 0; i < n; i++) {
        ok &= ppc_filter_match(&f, &recs[i]) == (ids[i] == ids[7]);
    }
    check("an ICMP flow's filter keeps its packets alone", ok);
    ok = ppc_flow_filter(FL, ids[6], &f) == 0 && f.flow_l4 == 17 && f.flow_pa == 0 && f.flow_pb == 0;
    for (i = 0; i < n; i++) {
        ok &= ppc_filter_match(&f, &recs[i]) == (i == 6);
    }
    check("a later fragments' flow keeps the fragments, not the ported datagrams", ok);
    ok = ppc_flow_filter(FL, ids[4], &f) == 0;
    for (i = 0; i < n; i++) {
        ok &= ppc_filter_match(&f, &recs[i]) == (i == 4 || i == 6);
    }
    check("a UDP flow's filter keeps its datagrams and the pair's later fragments", ok);
    {
        struct ppc_record r6;

        fresh();
        v6(MAC_A, MAC_B, IP6_A, IP6_C, 17, 40000, 53, 0, 20);
        feed(S);
        r6 = LAST;
        check("IPv6: flowof and the filter",
              ppc_flow_filter(FL, ppc_flow_of(FL, &r6), &f) == 0 && f.flow_alen == 16 &&
                  memcmp(f.flow_a, IP6_A, 16) == 0 && ppc_filter_match(&f, &r6) && !ppc_filter_match(&f, &recs[4]));
    }
}

static void test_blind(void)
{
    struct ppc_evt_flow_detail d;
    uint32_t live;
    uint32_t over;

    fresh();
    udp4(IP_A, IP_DNS, 40000, 53, 20);
    feed(S);
    live = ppc_flow_of(FL, &LAST);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_RST, 0);
    feed(S);
    over = ppc_flow_of(FL, &LAST);
    ppc_flow_blind(FL);
    check("frames passing unseen: active flows are partial",
          ppc_flow_get(FL, live, &d, NULL, NULL) == 0 && (d.row.flags & PPC_FF_PARTIAL) && T().blinded == 1);
    check("an ended flow is not", ppc_flow_get(FL, over, &d, NULL, NULL) == 0 && !(d.row.flags & PPC_FF_PARTIAL));
    udp4(IP_A, IP_DNS, 40001, 53, 20);
    feed(2 * S);
    check("a flow first seen afterwards is not", last_flow(&d) == 0 && !(d.row.flags & PPC_FF_PARTIAL));
    ppc_flow_blind(FL);
    check("each time is counted", T().blinded == 2);
}

/* 16 busy flows tracked, then 20,000 more (over IPv6, 20,000 addresses)
 * through the table of 4,096. */
static void test_eviction(void)
{
    uint32_t heavy[PPC_FLOW_TRACKED];
    struct ppc_evt_flow_detail d;
    struct ppc_flow_totals t;
    uint8_t src[16];
    unsigned i;
    int ok = 1;

    fresh();
    for (i = 0; i < PPC_FLOW_TRACKED; i++) {
        udp4(IP_A, IP_C, 30000 + i, 6000, 1400);
        feed(S);
        heavy[i] = ppc_flow_of(FL, &LAST);
    }
    ppc_flow_tick(FL, 2 * S);
    memcpy(src, IP6_A, 16);
    for (i = 0; i < 20000; i++) {
        src[12] = (uint8_t)(i >> 8);
        src[13] = (uint8_t)i;
        v6(MAC_A, MAC_B, src, IP6_C, 17, 40000 + (i % 1000), 7000, 0, 10);
        feed(3 * S + i * MS);
    }
    t = T();
    check("20,016 flows through 4,096 places: bounded, each let go counted",
          t.flows == 20016 && t.active + t.ended <= PPC_FLOW_MAX && t.replaced == t.flows - (t.active + t.ended) &&
              t.replaced >= 20016 - PPC_FLOW_MAX);
    for (i = 0; i < PPC_FLOW_TRACKED; i++) {
        ok &= ppc_flow_get(FL, heavy[i], &d, NULL, NULL) == 0 && (d.row.flags & PPC_FF_TRACKED);
    }
    check("the tracked flows stay, though silent longest", ok);
    check("the talkers bounded, each let go counted", t.hosts <= PPC_FLOW_HOSTS && t.hosts_replaced > 0 &&
                                                          t.hosts_replaced + t.hosts >= 20000);
    check("the newest flow is there", ppc_flow_of(FL, &LAST) != 0);
    for (i = 0; i < 4000; i++) {
        tcp4(IP_A, IP_C, 20000 + (i % 3000), 8000, PPC_TCP_RST, 0);
        feed(30 * S);
    }
    t = T();
    check("ended flows go before live ones", t.ended > 0 && t.active + t.ended <= PPC_FLOW_MAX);
}

/* ---- a recording's minute and period (RECORDER) ------------------------------------------- */

#define REF_MAX 60000u

struct ref {
    uint64_t bytes;
    uint32_t pkts;
};

static struct ref REFS[REF_MAX]; /* by flow id, since the last call */

/* The minute's rows against what was counted here: the same flows in the
 * same order with the same figures, and the same number active. */
static int minute_is(uint32_t max)
{
    struct ppc_rj_flow f[PPC_RJ_FLOWS];
    uint32_t active = 0;
    uint32_t want_active = 0;
    uint32_t n = ppc_flow_minute(FL, f, max, &active);
    uint32_t i;
    uint32_t k;
    int ok = 1;

    for (i = 0; i < REF_MAX; i++) {
        want_active += REFS[i].pkts > 0;
    }
    ok &= active == want_active && n == (want_active < max ? want_active : max);
    for (k = 0; k < n; k++) {
        uint32_t best = 0;

        for (i = 1; i < REF_MAX; i++) {
            if (REFS[i].pkts && (!best || REFS[i].bytes > REFS[best].bytes)) {
                best = i;
            }
        }
        ok &= best != 0 && f[k].id == best && (uint64_t)f[k].bytes_ab + f[k].bytes_ba == REFS[best].bytes &&
              f[k].packets == REFS[best].pkts;
        REFS[best].pkts = 0;
        REFS[best].bytes = 0;
    }
    memset(REFS, 0, sizeof(REFS));
    return ok;
}

static void ref_feed(uint64_t ns)
{
    uint32_t id;

    feed(ns);
    id = ppc_flow_of(FL, &LAST);
    if (id < REF_MAX) {
        REFS[id].pkts++;
        REFS[id].bytes += LAST.wire_len;
    }
}

static void test_minute(void)
{
    struct ppc_rj_flow f[PPC_RJ_FLOWS + 1];
    struct ppc_flow_totals before;
    uint32_t active = 99;
    uint32_t seen_replaced;
    uint8_t src[16];
    unsigned r;
    unsigned i;
    int ok = 1;

    fresh();
    check("a minute: no engine, an empty table", ppc_flow_minute(NULL, f, 8, &active) == 0 && active == 0 &&
                                                      ppc_flow_period(NULL) == 0 &&
                                                      ppc_flow_minute(FL, f, 8, &active) == 0 && active == 0 &&
                                                      ppc_flow_period(FL) == 0);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
    feed(S);
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_SYN | PPC_TCP_ACK, 0);
    feed(S + MS);
    tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_ACK, 1000);
    feed(S + 2 * MS);
    memset(f, 0xee, sizeof(f));
    i = ppc_flow_minute(FL, f, 8, &active);
    check("a minute: a flow's ends as FLOW has them (a began it), its bytes each way, its packets, no padding left unset",
          i == 1 && active == 1 && f[0].id == 1 && f[0].l4 == 6 && f[0].alen == 4 && memcmp(f[0].a, IP_A, 4) == 0 &&
              memcmp(f[0].b, IP_C, 4) == 0 && f[0].a[4] == 0 && f[0].b[15] == 0 && f[0].a_port == 50000 &&
              f[0].b_port == 443 && f[0].bytes_ab > 0 && f[0].bytes_ba > 1000 && f[0].packets == 3);
    check("a minute: counted from the last call: nothing since is nothing",
          ppc_flow_minute(FL, f, 8, &active) == 0 && active == 0);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    feed(2 * S);
    i = ppc_flow_minute(FL, f, 8, &active);
    check("a minute: only what came since", i == 1 && f[0].packets == 1 && f[0].bytes_ba == 0 && f[0].bytes_ab == F.n);
    check("a minute: no room is asked for: the count alone",
          (feed(2 * S), ppc_flow_minute(FL, NULL, 8, &active) == 0 && active == 1) &&
              (feed(2 * S), ppc_flow_minute(FL, f, 0, &active) == 0 && active == 1));
    before = T();
    ppc_flow_minute(FL, f, 8, NULL);
    ppc_flow_period(FL);
    {
        struct ppc_flow_totals after = T();

        check("a minute: reading it changes no figure of FLOW's", memcmp(&before, &after, sizeof(before)) == 0);
    }

    /* a period's flows: each once, whatever it sends */
    fresh();
    for (i = 0; i < 40; i++) {
        udp4(IP_A, IP_C, 30000 + i % 10, 6000, 100);
        feed(S + i * MS);
    }
    check("a period: ten flows, four packets each: ten", ppc_flow_period(FL) == 10 && ppc_flow_period(FL) == 0);
    udp4(IP_A, IP_C, 30003, 6000, 100);
    feed(2 * S);
    check("a period: then one of them", ppc_flow_period(FL) == 1);

    /* the same connection's ports used again: the one that went is not lost */
    fresh();
    memset(REFS, 0, sizeof(REFS));
    for (i = 0; i < 12; i++) {
        tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_SYN, 0);
        ref_feed(S + i * 3 * MS);
        tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 100 + 37 * ((i * 7) % 12));
        ref_feed(S + i * 3 * MS + 1);
        tcp4(IP_C, IP_A, 443, 50000, PPC_TCP_RST, 0);
        ref_feed(S + i * 3 * MS + 2);
    }
    check("a minute: twelve connections one after another on the same ports: the eight busiest of them all, twelve active",
          T().flows == 12 && minute_is(8));

    /* many more flows than places, some busy, over several minutes, every
     * answer against the reference */
    fresh();
    memset(REFS, 0, sizeof(REFS));
    memcpy(src, IP6_A, 16);
    for (r = 0; r < 5 && ok; r++) {
        for (i = 0; i < 9000; i++) {
            uint32_t k = (r * 9000u + i) * 2654435761u;

            if (k % 5u == 0) {
                udp4(IP_A, IP_C, 30000 + (k >> 8) % 40u, 6000, 60 + (k >> 16) % 900u);
            } else {
                src[12] = (uint8_t)(k >> 24);
                src[13] = (uint8_t)(k >> 16);
                v6(MAC_A, MAC_B, src, IP6_C, 17, 40000 + (k >> 4) % 1000u, 7000, 0, 10 + (k >> 8) % 1000u);
            }
            ref_feed((uint64_t)(60 * r) * S + i * MS);
            if (i % 1000 == 0) {
                ppc_flow_tick(FL, (uint64_t)(60 * r) * S + i * MS);
            }
        }
        ok &= minute_is(r == 3 ? 3 : 8);
    }
    seen_replaced = T().replaced;
    check("a minute: 45,000 frames of far more flows than places, five minutes: the busiest of all, let go or not", ok &&
                                                                                                                seen_replaced > 5000);
}

static void test_api(void)
{
    struct ppc_flow_totals t;
    struct ppc_flow_query q = Q();
    struct ppc_evt_flow_row row;
    struct ppc_evt_flow_talker tk;
    struct ppc_evt_flow_svc sv;
    struct ppc_filter f;
    uint32_t total = 7;
    uint32_t b = ppc_flow_bytes();

    printf("note ppc_flow_bytes() = %u (%.2f MiB)\n", b, b / 1048576.0);
    check("the tables' size is told, well under ADR-016's 32 MiB", b > 100000u && b < 4u * 1048576u &&
                                                                       b == ppc_flow_bytes());
    memset(&t, 0xff, sizeof(t));
    ppc_flow_totals(NULL, &t);
    check("no engine: zero totals, empty answers",
          t.flows == 0 && t.bytes == 0 && ppc_flow_list(NULL, &q, &row, 1, &total) == 0 && total == 0 &&
              ppc_flow_get(NULL, 1, NULL, NULL, NULL) == -1 && ppc_flow_of(NULL, &LAST) == 0 &&
              ppc_flow_filter(NULL, 1, &f) == -1 && ppc_flow_talkers(NULL, 0, &tk, 1, &total) == 0 &&
              ppc_flow_services(NULL, &sv, 1, &total) == 0);
    ppc_flow_frame(NULL, &LAST, F.b, F.n, 0, 1);
    ppc_flow_tick(NULL, S);
    ppc_flow_blind(NULL);
    ppc_flow_set_self(NULL, MAC_A);
    ppc_flow_free(NULL);
    fresh();
    ppc_flow_frame(FL, NULL, F.b, F.n, 0, 1);
    tcp4(IP_A, IP_C, 50000, 443, PPC_TCP_ACK, 0);
    {
        struct ppc_frame fr = { F.b, F.n, F.n, 0, PPC_PKT_UNKNOWN };
        struct ppc_record r;
        uint32_t pay = ppc_decode(&fr, &r);

        ppc_flow_frame(FL, &r, NULL, 0, pay, 1);
    }
    check("a record without its bytes is still counted", T().flows == 1 && T().packets == 1);
    check("an empty table: empty lists",
          (fresh(), ppc_flow_list(FL, &q, &row, 1, &total) == 0 && total == 0 &&
                        ppc_flow_talkers(FL, 0, &tk, 1, &total) == 0 && total == 0 &&
                        ppc_flow_services(FL, &sv, 1, &total) == 0 && total == 0));
    ppc_flow_tick(FL, S);
    check("a tick of an empty table", T().rate_bps == 0 && T().active == 0);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_services();
    test_directions();
    test_initiator();
    test_tcp();
    test_findings();
    test_idle();
    test_scope();
    test_fragments();
    test_non_ip();
    test_names();
    test_dns_cuts();
    test_series();
    test_sums();
    test_list();
    test_deep_pages();
    test_flowof_filter();
    test_blind();
    test_eviction();
    test_minute();
    test_api();
    ppc_flow_free(FL);
    printf("ppc_flow_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
