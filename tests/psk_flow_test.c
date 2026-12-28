/*
 * PacketShark FLOW in words (apps/packetshark/psk_flow.h), from model states
 * built as the helper words them (protocol 12's structs, put into the model
 * by psk_model_apply): no helper, no screen.
 *
 * What is checked:
 *   - the figures: durations, moments, bytes and rates as the rows say them;
 *   - the list's questions: each sort and filter chip, an address of either
 *     family or none, the page;
 *   - a row: its protocol's class (and so its hue), its service (INFERRED
 *     from a port; a port for the others; ICMP and IP as the frames say),
 *     its title, its figures, its state words, PARTIAL;
 *   - the list's pages and empty states, the talkers' and services' lines;
 *   - the totals: the headline, LIVE's line, the summary's line (and none of
 *     them for AIR);
 *   - the visibility sentence of a switch port, Wi-Fi, a port that saw
 *     others' unicast; the limits;
 *   - the map: around this device, around the busiest address without it,
 *     at most eight around, lines per pair weighted and coloured by their
 *     busiest flow, groups, the scale, the caption;
 *   - a flow's sheet: the ends and which began it (SEEN with a SYN,
 *     INFERRED otherwise), the service and the name INFERRED, ended SEEN
 *     (FIN, RST) or INFERRED (silence), PARTIAL, the TCP timeline, the
 *     evidence while the buffer holds it;
 *   - the ways in: a router's address, a sheet's line to FLOWS;
 *   - singular and plural, and no verdict word anywhere (the lint's list).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_flow.h"
#include "psk_summary.h"

#include <stdio.h>
#include <string.h>

#define DOT " \xc2\xb7 "
#define BOTH " \xe2\x87\x84 "
#define NBSP "\xc2\xa0" /* a count's groups held together (psk_flow.c) */

static int failed;
static int checks;
static int bad_words;
static struct psk_model M;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    } else {
        printf("ok   %s\n", what);
    }
}

/* ---- what every word must be ------------------------------------------------------------- */

static bool word_at(const char *up, const char *at)
{
    return at == up || !((at[-1] >= 'A' && at[-1] <= 'Z') || (at[-1] >= '0' && at[-1] <= '9'));
}

/* A word FLOW never uses (tests/packetshark_lint.sh holds the list over the
 * source): nothing is missing, failed, broken or likely; nothing is scored. */
static const char *verdict_in(const char *text)
{
    static const char *const never[] = { "MISSING", "UNANSWERED", "NOT ANSWERED", "NO REPLY", "NO ANSWER", "FAULT",
                                         "BROKEN",  "FAILED",     "FAILURE",      "SCORE",    "CONFIDENCE", "HEALTH",
                                         "LIKELY",  "PROBABLY",   "DIAGNOS",      "MISCONFIG", "%" };
    char up[1600];
    size_t k;
    unsigned i;

    for (k = 0; text[k] && k + 1 < sizeof(up); k++) {
        up[k] = (char)(text[k] >= 'a' && text[k] <= 'z' ? text[k] - 'a' + 'A' : text[k]);
    }
    up[k] = '\0';
    for (i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
        const char *f;

        for (f = strstr(up, never[i]); f; f = strstr(f + 1, never[i])) {
            if (never[i][0] == '%' || word_at(up, f)) {
                return never[i];
            }
        }
    }
    return NULL;
}

/* Every text the words module makes passes through here. */
static const char *sound(const char *text)
{
    const char *v = verdict_in(text);

    if (v) {
        printf("     verdict word '%s' in '%s'\n", v, text);
        bad_words++;
    }
    return text;
}

/* ---- model states --------------------------------------------------------------------------- */

static void capture(void)
{
    struct ppc_evt e;

    psk_model_init(&M);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_STATE;
    e.u.state.state = PPC_STATE_CAPTURING;
    snprintf(e.u.state.iface, sizeof(e.u.state.iface), "eth0");
    psk_model_apply(&M, &e, 1000);
    M.c.first_seq = 100;
    M.c.last_seq = 5000;
    M.c.elapsed_ms = 250000;
}

static void totals(uint64_t flows, uint64_t active)
{
    struct ppc_evt e;

    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_FLOW_TOTALS;
    e.u.flow_totals.flows = flows;
    e.u.flow_totals.active = active;
    e.u.flow_totals.hosts = 14;
    e.u.flow_totals.bytes = 3100000;
    e.u.flow_totals.rate_bps = 1200000;
    e.u.flow_totals.peak_bps = 4200000;
    psk_model_apply(&M, &e, 2000);
}

static struct ppc_evt_flow_row flow(uint32_t id, const char *a, uint16_t ap, const char *b, uint16_t bp, uint8_t l4,
                                    uint8_t svc, uint64_t bytes)
{
    struct ppc_evt_flow_row r;

    memset(&r, 0, sizeof(r));
    r.id = id;
    r.l4 = l4;
    r.ipv6 = strchr(a, ':') != NULL;
    r.service = svc;
    r.tcp = l4 == 6 ? PPC_FT_OPEN : PPC_FT_NONE;
    snprintf(r.a, sizeof(r.a), "%s", a);
    snprintf(r.b, sizeof(r.b), "%s", b);
    r.a_port = ap;
    r.b_port = bp;
    r.bytes_ab = bytes / 4u;
    r.bytes_ba = bytes - bytes / 4u;
    r.pkts_ab = 300;
    r.pkts_ba = 540;
    r.first_us = 12304000;
    r.last_us = 12304000 + 253000000ull;
    r.rate_bps = 96000;
    r.flags = PPC_FF_OWN | PPC_FF_INIT_SEEN;
    return r;
}

/* A page of flows put into the model as the helper answers it. */
static void page(uint32_t req, const struct ppc_evt_flow_row *rows, unsigned n, uint32_t total, uint32_t offset)
{
    struct ppc_evt e;
    unsigned i;

    M.want_flows = req;
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_FLOWS_BEGIN;
    e.u.flows_head.req = req;
    e.u.flows_head.total = total;
    e.u.flows_head.offset = offset;
    psk_model_apply(&M, &e, 3000);
    for (i = 0; i < n; i++) {
        memset(&e, 0, sizeof(e));
        e.kind = PPC_EVT_FLOWS_ROW;
        e.u.flow_row = rows[i];
        psk_model_apply(&M, &e, 3000);
    }
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_FLOWS_END;
    e.u.flows_head.req = req;
    psk_model_apply(&M, &e, 3000);
}

static void talkers(uint32_t req, const char *own)
{
    struct ppc_evt e;

    M.want_talk = req;
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_TALK_BEGIN;
    e.u.flows_head.req = req;
    psk_model_apply(&M, &e, 3000);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_TALK_ROW;
    snprintf(e.u.flow_talker.ip, sizeof(e.u.flow_talker.ip), "%s", own);
    e.u.flow_talker.flags = PPC_FTK_OWN;
    e.u.flow_talker.bytes_out = 1200000;
    e.u.flow_talker.bytes_in = 340000;
    e.u.flow_talker.flows = 12;
    e.u.flow_talker.peers = 4;
    e.u.flow_talker.rate_bps = 96000;
    psk_model_apply(&M, &e, 3000);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_TALK_ROW;
    snprintf(e.u.flow_talker.ip, sizeof(e.u.flow_talker.ip), "255.255.255.255");
    e.u.flow_talker.flags = PPC_FTK_GROUP;
    e.u.flow_talker.bytes_in = 4000;
    e.u.flow_talker.flows = 1;
    e.u.flow_talker.peers = 1;
    psk_model_apply(&M, &e, 3000);
    memset(&e, 0, sizeof(e));
    e.kind = PPC_EVT_TALK_END;
    e.u.flows_head.req = req;
    psk_model_apply(&M, &e, 3000);
}

/* ---- the parts -------------------------------------------------------------------------------- */

static void figures(void)
{
    char b[64];

    check("a duration under 10 s in milliseconds or tenths",
          strcmp(psk_flow_fmt_dur(23000, b, sizeof(b)), "23 MS") == 0 &&
              strcmp(psk_flow_fmt_dur(4200000, b, sizeof(b)), "4.2 S") == 0);
    check("then seconds, minutes and seconds, hours and minutes",
          strcmp(psk_flow_fmt_dur(42000000, b, sizeof(b)), "42 S") == 0 &&
              strcmp(psk_flow_fmt_dur(253000000, b, sizeof(b)), "4 MIN 13 S") == 0 &&
              strcmp(psk_flow_fmt_dur(240000000, b, sizeof(b)), "4 MIN") == 0 &&
              strcmp(psk_flow_fmt_dur(3720000000ull, b, sizeof(b)), "1 H 02 MIN") == 0);
    check("a moment of the capture: 00:12.304", strcmp(psk_flow_fmt_at(12304000, b, sizeof(b)), "00:12.304") == 0);
    check("bytes and rates as the app writes them",
          strcmp(psk_fmt_bytes(1200000, b, sizeof(b)), "1.2 MB") == 0 &&
              strcmp(psk_fmt_bits(1200000, b, sizeof(b)), "1.2 MBIT/S") == 0);
}

static void questions(void)
{
    struct ppc_flow_query q;

    psk_flow_query(PSK_FSORT_BYTES, PSK_FFILT_ALL, "", 0, &q);
    check("BYTES, ALL: every flow, the most bytes first, a page of 24",
          q.sort == PPC_FS_BYTES && q.l4 == 0 && q.scope == PPC_FSC_ALL && q.state == PPC_FST_ALL && q.host_len == 0 &&
              q.offset == 0 && q.count == PPC_FLOW_WIRE_ROWS);
    psk_flow_query(PSK_FSORT_RATE, PSK_FFILT_TCP, "192.0.2.10", 24, &q);
    check("RATE, TCP, an address, the second page",
          q.sort == PPC_FS_RATE && q.l4 == 6 && q.host_len == 4 && q.host[0] == 192 && q.host[3] == 10 && q.offset == 24);
    psk_flow_query(PSK_FSORT_RECENT, PSK_FFILT_UDP, "2001:db8::1", 0, &q);
    check("RECENT, UDP, an IPv6 address", q.sort == PPC_FS_RECENT && q.l4 == 17 && q.host_len == 16 && q.host[0] == 0x20 &&
                                              q.host[15] == 1);
    psk_flow_query(PSK_FSORT_LONGEST, PSK_FFILT_MINE, "not.an.address", 0, &q);
    check("LONGEST, MINE; an address that is not one asks for any",
          q.sort == PPC_FS_DURATION && q.scope == PPC_FSC_OWN && q.host_len == 0);
    psk_flow_query(PSK_FSORT_BYTES, PSK_FFILT_ENDED, NULL, 0, &q);
    check("ENDED", q.state == PPC_FST_ENDED && q.scope == PPC_FSC_ALL);
    check("the chips' words",
          strcmp(psk_flow_sort_word(PSK_FSORT_LONGEST), "LONGEST") == 0 && strcmp(psk_flow_filt_word(PSK_FFILT_MINE), "MINE") == 0);
    check("the talkers' order follows the sort (LONGEST is bytes)",
          psk_flow_talk_sort(PSK_FSORT_RATE) == PPC_FS_RATE && psk_flow_talk_sort(PSK_FSORT_LONGEST) == PPC_FS_BYTES);
}

static void rows(void)
{
    struct ppc_evt_flow_row r = flow(12, "192.0.2.10", 51234, "198.51.100.7", 443, 6, PPC_SVC_HTTPS, 1200000);
    char b[256];
    char want[256];

    check("a protocol's class, so its hue (DS §59.2): TCP, UDP, DNS by service, DHCP, ICMP, ICMPv6 as IPv6, other",
          psk_flow_class(6, PPC_SVC_HTTPS) == PPC_CLASS_TCP && psk_flow_class(17, PPC_SVC_QUIC) == PPC_CLASS_UDP &&
              psk_flow_class(17, PPC_SVC_DNS) == PPC_CLASS_DNS && psk_flow_class(17, PPC_SVC_MDNS) == PPC_CLASS_DNS &&
              psk_flow_class(17, PPC_SVC_DHCP) == PPC_CLASS_DHCP && psk_flow_class(1, PPC_SVC_ICMP) == PPC_CLASS_ICMP &&
              psk_flow_class(58, PPC_SVC_ICMP6) == PPC_CLASS_IPV6 && psk_flow_class(47, PPC_SVC_OTHER_IP) == PPC_CLASS_OTHER);
    check("the title: the two ends and the service",
          strcmp(sound(psk_flow_title(&r, b, sizeof(b))), "192.0.2.10" BOTH "198.51.100.7" DOT "HTTPS") == 0);
    check("the figures: bytes, packets, rate, how long, its state",
          strcmp(sound(psk_flow_figures(&r, b, sizeof(b))), "1.2 MB" DOT "840 PKT" DOT "96.0 KBIT/S" DOT "4 MIN 13 S" DOT "OPEN") ==
              0);
    {
        struct psk_flow_parts ps;
        unsigned i;
        bool whole = true;

        psk_flow_title_parts(&r, &ps);
        check("the title in parts never broken inside: an end and its arrow, the other end, the service",
              ps.n == 3 && strcmp(ps.sep, " ") == 0 && strcmp(ps.p[0], "192.0.2.10 \xe2\x87\x84") == 0 &&
                  strcmp(ps.p[1], "198.51.100.7") == 0 && strcmp(ps.p[2], "\xc2\xb7 HTTPS") == 0);
        psk_flow_figure_parts(&r, &ps);
        for (i = 0; i < ps.n; i++) {
            whole = whole && !strstr(ps.p[i], "\xc2\xb7");
        }
        check("the figures in parts: each a figure with its unit, joined by middle dots",
              ps.n == 5 && strcmp(ps.sep, DOT) == 0 && strcmp(ps.p[2], "96.0 KBIT/S") == 0 && whole &&
                  strcmp(psk_flow_join(&ps, b, sizeof(b)), psk_flow_figures(&r, want, sizeof(want))) == 0);
    }
    r.flags |= PPC_FF_PARTIAL | PPC_FF_ENDED;
    r.tcp = PPC_FT_CLOSED;
    check("an ended flow has no rate; PARTIAL is said",
          strcmp(sound(psk_flow_figures(&r, b, sizeof(b))), "1.2 MB" DOT "840 PKT" DOT "4 MIN 13 S" DOT "CLOSED" DOT "PARTIAL") == 0);
    r.tcp = PPC_FT_SYN;
    r.flags = 0;
    check("TCP's states in words", strcmp(psk_flow_state_word(&r), "OPENING") == 0);
    r.tcp = PPC_FT_RESET;
    check("a reset", strcmp(psk_flow_state_word(&r), "RESET") == 0);
    r.tcp = PPC_FT_OPEN;
    r.flags = PPC_FF_ENDED;
    check("a TCP flow silent past the idle time: ENDED", strcmp(psk_flow_state_word(&r), "ENDED") == 0);
    r = flow(13, "192.0.2.10", 40000, "198.51.100.9", 8081, 6, PPC_SVC_OTHER_TCP, 1000);
    check("another TCP service by the server's port", strcmp(psk_flow_service(&r, b, sizeof(b)), "TCP 8081") == 0 &&
                                                          psk_flow_service_inferred(&r));
    r = flow(14, "192.0.2.10", 40000, "198.51.100.9", 9999, 17, PPC_SVC_OTHER_UDP, 1000);
    check("another UDP service by the server's port", strcmp(psk_flow_service(&r, b, sizeof(b)), "UDP 9999") == 0 &&
                                                          strcmp(psk_flow_state_word(&r), "ACTIVE") == 0);
    r = flow(15, "192.0.2.10", 0, "198.51.100.9", 0, 1, PPC_SVC_ICMP, 1000);
    check("ICMP is what the frames say, not an inference",
          strcmp(psk_flow_service(&r, b, sizeof(b)), "ICMP") == 0 && !psk_flow_service_inferred(&r));
    r = flow(16, "2001:db8::10", 0, "2001:db8::1", 0, 58, PPC_SVC_ICMP6, 1000);
    check("ICMPv6", strcmp(psk_flow_service(&r, b, sizeof(b)), "ICMPV6") == 0);
    r = flow(17, "192.0.2.10", 0, "203.0.113.5", 0, 47, PPC_SVC_OTHER_IP, 1000);
    check("another IP protocol by its number", strcmp(psk_flow_service(&r, b, sizeof(b)), "IP 47") == 0);
    r = flow(18, "192.0.2.10", 53001, "192.0.2.1", 53, 17, PPC_SVC_DNS, 1000);
    snprintf(want, sizeof(want), "%s", ppc_flow_service_word(PPC_SVC_DNS));
    check("a named service in the shared word (ppc_flow_service_word)",
          strcmp(psk_flow_service(&r, b, sizeof(b)), want) == 0 && strcmp(want, "DNS") == 0);
    check("the list's filter in words", strcmp(sound(psk_flow_filter_words(&r, b, sizeof(b))),
                                               "FLOW 18" DOT "192.0.2.10" BOTH "192.0.2.1") == 0);
}

static void lists(void)
{
    struct ppc_evt_flow_row r[3];
    char b[256];
    char l1[128];
    char l2[160];
    struct ppc_evt_flow_svc s;

    capture();
    check("before any answer: reading", strcmp(sound(psk_flow_list_empty(&M, 0, "", b, sizeof(b))),
                                               "READING WHAT THE CAPTURE HAS SEEN") == 0);
    page(5, r, 0, 0, 0);
    check("no flow at all: none seen yet", strcmp(sound(psk_flow_list_empty(&M, 0, "", b, sizeof(b))), "NO FLOW SEEN YET") == 0);
    totals(118, 42);
    page(6, r, 0, 0, 0);
    check("flows, but none the question matches: the question said",
          strcmp(sound(psk_flow_list_empty(&M, PSK_FFILT_TCP, "192.0.2.10", b, sizeof(b))),
                 "NO FLOW MATCHES: TCP" DOT "192.0.2.10") == 0);
    r[0] = flow(1, "192.0.2.10", 51234, "198.51.100.7", 443, 6, PPC_SVC_HTTPS, 1200000);
    r[1] = flow(2, "192.0.2.10", 51235, "198.51.100.8", 443, 6, PPC_SVC_HTTPS, 600000);
    r[2] = flow(3, "192.0.2.10", 53001, "192.0.2.1", 53, 17, PPC_SVC_DNS, 800);
    page(7, r, 3, 3, 0);
    check("a page holding every row: how many", M.have_flows && M.flows.nrows == 3 &&
                                                    strcmp(psk_flow_page_words(&M.flows, b, sizeof(b)), "3 FLOWS") == 0 &&
                                                    !psk_flow_list_empty(&M, 0, "", b, sizeof(b))[0]);
    page(8, r, 3, 130, 24);
    check("a page of more: where it is", strcmp(psk_flow_page_words(&M.flows, b, sizeof(b)), "25-27 OF 130") == 0);
    check("talkers before an answer, and none", strcmp(psk_flow_talk_empty(&M, b, sizeof(b)), "READING WHAT THE CAPTURE HAS SEEN") == 0);
    talkers(9, "192.0.2.10");
    psk_flow_talker_lines(&M.talk.t[0], l1, sizeof(l1), l2, sizeof(l2));
    check("a talker: its address, THIS DEVICE; out, in, flows, peers, rate",
          strcmp(sound(l1), "192.0.2.10" DOT "THIS DEVICE") == 0 &&
              strcmp(sound(l2), "OUT 1.2 MB" DOT "IN 340 KB" DOT "12 FLOWS" DOT "4 PEERS" DOT "96.0 KBIT/S") == 0);
    psk_flow_talker_lines(&M.talk.t[1], l1, sizeof(l1), l2, sizeof(l2));
    check("a group, in the singular", strcmp(sound(l1), "255.255.255.255" DOT "BROADCAST OR MULTICAST") == 0 &&
                                          strstr(sound(l2), "1 FLOW" DOT "1 PEER") != NULL);
    check("the talkers' scale: the busiest one way", psk_flow_talk_max(&M) == 1200000);
    memset(&s, 0, sizeof(s));
    s.service = PPC_SVC_HTTPS;
    s.bytes = 4100000;
    s.flows = 12;
    s.packets = 2300;
    psk_flow_svc_lines(&s, l1, sizeof(l1), l2, sizeof(l2));
    check("a service's lines", strcmp(l1, "HTTPS") == 0 && strcmp(sound(l2), "4.1 MB" DOT "12 FLOWS" DOT "2" NBSP "300 PKT") == 0);
    check("services before an answer", strcmp(psk_flow_svc_empty(&M, b, sizeof(b)), "READING WHAT THE CAPTURE HAS SEEN") == 0);
    check("a service from a port is INFERRED; ICMP, ICMPv6 and another IP protocol are what the frames say (SEEN)",
          psk_flow_svc_kind(PPC_SVC_HTTPS) == PSK_TAG_INFERRED && psk_flow_svc_kind(PPC_SVC_OTHER_UDP) == PSK_TAG_INFERRED &&
              psk_flow_svc_kind(PPC_SVC_ICMP) == PSK_TAG_SEEN && psk_flow_svc_kind(PPC_SVC_ICMP6) == PSK_TAG_SEEN &&
              psk_flow_svc_kind(PPC_SVC_OTHER_IP) == PSK_TAG_SEEN);
}

static void totals_words(void)
{
    char a[32];
    char r[32];
    char line[200];
    char b[200];
    struct psk_sum_setup set;
    struct psk_sum sum;

    capture();
    check("LIVE before the totals: none seen yet", strcmp(psk_flow_live(&M, b, sizeof(b)), "NO FLOW SEEN YET") == 0);
    psk_flow_headline(&M, a, sizeof(a), r, sizeof(r), line, sizeof(line));
    check("the headline before the totals", strcmp(a, "0") == 0 && strcmp(line, "COUNTING FROM THE FIRST SECOND") == 0);
    totals(118, 42);
    check("LIVE's line while capturing: active and the rate",
          strcmp(sound(psk_flow_live(&M, b, sizeof(b))), "42 ACTIVE" DOT "1.2 MBIT/S") == 0);
    psk_flow_headline(&M, a, sizeof(a), r, sizeof(r), line, sizeof(line));
    check("the headline: active large, the rate, the totals' line",
          strcmp(a, "42") == 0 && strcmp(r, "1.2 MBIT/S") == 0 &&
              strcmp(sound(line), "118 FLOWS SEEN" DOT "14 HOSTS" DOT "3.1 MB" DOT "PEAK 4.2 MBIT/S") == 0);
    {
        const char *c1;
        const char *c2;

        psk_flow_headline_captions(&M, &c1, &c2);
        check("capturing: the active flows and the rate NOW", strcmp(c1, "ACTIVE FLOWS") == 0 && strcmp(c2, "NOW") == 0);
        M.state = PPC_STATE_STOPPED;
        psk_flow_headline_captions(&M, &c1, &c2);
        psk_flow_headline(&M, a, sizeof(a), r, sizeof(r), line, sizeof(line));
        check("stopped: the flows active at the end, and the peak in the rate's place",
              strcmp(c1, "ACTIVE AT THE END") == 0 && strcmp(c2, "PEAK") == 0 && strcmp(r, "4.2 MBIT/S") == 0);
    }
    check("LIVE's line once stopped: seen and the peak",
          strcmp(sound(psk_flow_live(&M, b, sizeof(b))), "118 FLOWS SEEN" DOT "PEAK 4.2 MBIT/S") == 0);
    check("the summary's line", strcmp(sound(psk_flow_summary(&M, b, sizeof(b))),
                                       "118 FLOWS" DOT "14 HOSTS" DOT "3.1 MB" DOT "PEAK 4.2 MBIT/S") == 0);
    M.ft.blinded = 2;
    check("frames passed unseen: some flows partial", strstr(psk_flow_summary(&M, b, sizeof(b)), "SOME FLOWS PARTIAL") != NULL);
    memset(&set, 0, sizeof(set));
    psk_summary(&M, &set, &sum);
    check("the session summary has a FLOWS line after PORT",
          strcmp(sum.caption[PSK_SUM_FLOWS], "FLOWS") == 0 && strstr(sum.text[PSK_SUM_FLOWS], "118 FLOWS") != NULL &&
              PSK_SUM_FLOWS == PSK_SUM_PORT + 1);
    M.air = true;
    psk_summary(&M, &set, &sum);
    check("AIR: no FLOWS line on LIVE or in the summary",
          !psk_flow_live(&M, b, sizeof(b))[0] && !psk_flow_summary(&M, b, sizeof(b))[0] && !sum.text[PSK_SUM_FLOWS][0]);
    M.air = false;
    M.ft.flows = 0;
    check("nothing seen: NONE SEEN", strcmp(psk_flow_summary(&M, b, sizeof(b)), "NONE SEEN") == 0);
    M.have_flow = false;
    check("no totals from the helper: not counted", strcmp(psk_flow_summary(&M, b, sizeof(b)), "NOT COUNTED") == 0);
}

static void limits(void)
{
    char b[1400];

    capture();
    totals(118, 42);
    check("a switch port's visibility, in its own words",
          strcmp(sound(psk_flow_visibility(&M, b, sizeof(b))),
                 "THIS PORT SEES THIS DEVICE'S CONVERSATIONS AND OTHERS' BROADCAST AND MULTICAST" DOT
                 "OTHERS' UNICAST NEEDS A MIRROR PORT") == 0);
    snprintf(M.iface, sizeof(M.iface), "wlan0");
    check("Wi-Fi's", strncmp(psk_flow_visibility(&M, b, sizeof(b)), "ON WI-FI THIS DEVICE SEES ITS OWN", 33) == 0);
    snprintf(M.iface, sizeof(M.iface), "eth0");
    M.ft.others = 3;
    check("a port that saw others' unicast may be a mirror (INFERRED: worded with may)",
          strstr(psk_flow_visibility(&M, b, sizeof(b)), "MAY BE A MIRROR PORT") != NULL);
    M.ft.others = 0;
    M.ft.blinded = 1;
    M.ft.replaced = 7;
    M.ft.non_ip = 40;
    psk_flow_limits(&M, PPC_CFILTER_IP, b, sizeof(b));
    check("the limits: the visibility first, services and names inferred, the ends, silence",
          strncmp(sound(b), "THIS PORT SEES", 14) == 0 && strstr(b, "Services are inferred from ports") &&
              strstr(b, "Names come from DNS answers") && strstr(b, "seen only when its SYN was captured") &&
              strstr(b, "silent for 120 s is taken as ended"));
    check("and what bounded the counts: unseen frames once, flows let go, frames in no flow, the filter",
          strstr(b, "Frames passed unseen 1 time ") && strstr(b, "PARTIAL and their counts are low") &&
              strstr(b, "7 flows were let go for room") && strstr(b, "40 frames were in no flow") &&
              strstr(b, "The capture filter IP AND ARP keeps other traffic out."));
    M.ft.blinded = 0;
    psk_flow_limits(&M, PPC_CFILTER_ALL, b, sizeof(b));
    check("no count is claimed complete", strstr(b, "No count is claimed complete.") != NULL && !strstr(b, "capture filter"));
}

static void map(void)
{
    struct ppc_evt_flow_row r[12];
    struct psk_flow_map mp;
    char b[256];
    unsigned i;
    unsigned n = 0;

    capture();
    totals(20, 12);
    r[n++] = flow(1, "192.0.2.10", 51234, "198.51.100.7", 443, 6, PPC_SVC_HTTPS, 9000000);
    r[n++] = flow(2, "192.0.2.10", 51235, "198.51.100.7", 80, 6, PPC_SVC_HTTP, 1000);
    r[n++] = flow(3, "192.0.2.10", 53001, "192.0.2.1", 53, 17, PPC_SVC_DNS, 4000);
    r[n++] = flow(4, "192.0.2.10", 443, "198.51.100.20", 443, 17, PPC_SVC_QUIC, 700000);
    r[n] = flow(5, "192.0.2.33", 68, "255.255.255.255", 67, 17, PPC_SVC_DHCP, 3000);
    r[n++].flags = PPC_FF_GROUP;
    for (i = 0; i < 7; i++) {
        char addr[32];

        snprintf(addr, sizeof(addr), "203.0.113.%u", i + 1);
        r[n++] = flow(10 + i, "192.0.2.10", (uint16_t)(40000 + i), addr, 22, 6, PPC_SVC_SSH, 100u + i);
    }
    page(20, r, n, n, 0);
    talkers(21, "192.0.2.10");
    psk_flow_map(&M.flows, &M.talk, PSK_MAP_RING, &mp);
    check("around this device: it is the centre", mp.around_own && mp.nn >= 1 && strcmp(mp.node[0].addr, "192.0.2.10") == 0 &&
                                                       mp.node[0].own);
    check("at most eight around it, the busiest first",
          mp.nn == PSK_MAP_NODES && mp.ring == PSK_MAP_RING && strcmp(mp.node[1].addr, "198.51.100.7") == 0 &&
              strcmp(mp.node[2].addr, "198.51.100.20") == 0);
    {
        struct psk_flow_map six;
        unsigned k;
        bool inside = true;

        psk_flow_map(&M.flows, &M.talk, PSK_MAP_RING_WIDE, &six);
        for (k = 0; k < six.ne; k++) {
            inside = inside && six.edge[k].a < six.nn && six.edge[k].b < six.nn;
        }
        check("the wide shape's six around: the busiest six, no line to an address not drawn",
              six.nn == PSK_MAP_RING_WIDE + 1 && six.ring == PSK_MAP_RING_WIDE && inside && six.shown < mp.shown &&
                  strcmp(six.node[1].addr, mp.node[1].addr) == 0);
    }
    {
        int e7 = -1;
        bool group_line = false;

        for (i = 0; i < mp.ne; i++) {
            if (mp.edge[i].a == 0 && mp.edge[i].b == 1) {
                e7 = (int)i;
            }
            group_line |= mp.node[mp.edge[i].a].group || mp.node[mp.edge[i].b].group;
        }
        check("two flows between the same pair are one line, its bytes both's, its hue the busiest's (HTTPS: TCP)",
              e7 >= 0 && mp.edge[e7].flows == 2 && mp.edge[e7].bytes == 9001000 && mp.edge[e7].cls == PPC_CLASS_TCP);
        check("a line weighs its bytes: the heaviest is the scale's top", mp.edge_max == 9001000 && mp.node_max >= 9001000);
        (void)group_line;
    }
    check("the scale: least at nothing, most at the top, the square root between (a quarter of the bytes, half the way)",
          psk_flow_map_scale(0, 1000, 12, 28) == 12 && psk_flow_map_scale(1000, 1000, 12, 28) == 28 &&
              psk_flow_map_scale(250, 1000, 12, 28) == 20 && psk_flow_map_scale(100, 1000, 12, 28) > 12 &&
              psk_flow_map_scale(1, 1000000, 12, 28) == 12);
    psk_flow_map_caption(&M, &mp, b, sizeof(b));
    check("the caption: around whom, how many flows drawn, what the lines mean",
          strncmp(sound(b), "THIS DEVICE AT THE CENTRE", 25) == 0 && strstr(b, "OF 12 FLOWS DRAWN") && strstr(b, "LINES BY BYTES"));
    /* Without this device among the flows: around the busiest address. */
    talkers(22, "192.0.2.99");
    psk_flow_map(&M.flows, &M.talk, PSK_MAP_RING, &mp);
    psk_flow_map_caption(&M, &mp, b, sizeof(b));
    check("this device not in the busiest flows: around the busiest address, said so",
          !mp.around_own && strcmp(mp.node[0].addr, "192.0.2.10") == 0 &&
              strstr(sound(b), "AROUND 192.0.2.10, THE BUSIEST") && strstr(b, "THIS DEVICE IS NOT IN THE BUSIEST FLOWS"));
    {
        struct ppc_evt_flow_row g = r[4];
        struct psk_flow_page p;

        memset(&p, 0, sizeof(p));
        p.nrows = 1;
        p.row[0] = g;
        psk_flow_map(&p, NULL, PSK_MAP_RING, &mp);
        check("a broadcast address is a group's node", mp.nn == 2 && (mp.node[0].group || mp.node[1].group) && mp.ne == 1 &&
                                                         mp.edge[0].cls == PPC_CLASS_DHCP);
    }
    psk_flow_map(NULL, NULL, PSK_MAP_RING, &mp);
    check("no page: no map, and the caption says why", mp.nn == 0 &&
                                                       strcmp(psk_flow_map_caption(&M, &mp, b, sizeof(b)),
                                                              "READING WHAT THE CAPTURE HAS SEEN") == 0);
}

static void sweep(const struct psk_flow_sheet *s)
{
    unsigned i;

    sound(s->title);
    sound(s->sub);
    for (i = 0; i < 2; i++) {
        sound(s->end[i].addr);
        sound(s->end[i].role);
        sound(s->end[i].why);
        sound(s->dir[i]);
        sound(s->dir_fig[i]);
    }
    sound(s->service);
    sound(s->service_why);
    sound(s->name);
    sound(s->name_why);
    for (i = 0; i < s->ntl; i++) {
        sound(s->tl[i].what);
        sound(s->tl[i].when);
    }
    sound(s->state);
    sound(s->state_why);
    sound(s->partial);
    sound(s->marks);
    sound(s->series);
    sound(s->first);
    sound(s->last);
    sound(s->all);
    sound(s->limits);
}

static void sheet(void)
{
    struct psk_flow_one f;
    struct psk_flow_sheet s;

    capture();
    totals(20, 12);
    memset(&f, 0, sizeof(f));
    f.d.row = flow(12, "192.0.2.10", 51234, "198.51.100.7", 443, 6, PPC_SVC_HTTPS, 1200000);
    f.d.init_reason = 1;
    f.d.first_seq = 1204;
    f.d.last_seq = 4800;
    f.d.syn_seq = 1204;
    f.d.synack_seq = 1206;
    f.d.handshake_us = 24000;
    f.d.peak_bps = 2400000;
    psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &s);
    sweep(&s);
    check("the sheet's head: the two ends, the protocol, the flow, when it began",
          strcmp(s.title, "192.0.2.10" BOTH "198.51.100.7") == 0 && strcmp(s.sub, "TCP" DOT "FLOW 12" DOT "FIRST AT 00:12.304") == 0);
    check("a SYN seen: the end that began it is SEEN",
          strcmp(s.end[0].addr, "192.0.2.10:51234") == 0 && strcmp(s.end[0].role, "BEGAN IT") == 0 &&
              s.end[0].tag == PSK_TAG_SEEN && strcmp(s.end[0].why, "ITS SYN WAS SEEN") == 0 &&
              strcmp(s.end[1].addr, "198.51.100.7:443") == 0 && strcmp(s.end[1].why, "540 PACKETS FROM IT SEEN") == 0);
    check("the service INFERRED from its port, saying a port is not what a flow carries",
          strcmp(s.service, "HTTPS") == 0 && s.service_tag == PSK_TAG_INFERRED &&
              strcmp(s.service_why, "INFERRED FROM PORT 443" DOT "A PORT SAYS WHAT USUALLY RUNS THERE") == 0);
    check("each way: bytes and packets", s.dir_bytes[0] == 300000 && s.dir_bytes[1] == 900000 && s.dir_pkts[1] == 540 &&
                                             strcmp(s.dir_fig[1], "900 KB" DOT "540 PKT") == 0);
    check("TCP's timeline: SYN, SYN-ACK and the handshake time, each packet while held",
          s.ntl == 3 && strcmp(s.tl[0].what, "SYN") == 0 && s.tl[0].seq == 1204 && strcmp(s.tl[1].what, "SYN-ACK") == 0 &&
              strcmp(s.tl[2].what, "HANDSHAKE") == 0 && strcmp(s.tl[2].when, "24 MS") == 0);
    check("still active: SEEN, its last packet", strcmp(s.state, "STILL ACTIVE") == 0 && s.state_tag == PSK_TAG_SEEN &&
                                                     strstr(s.state_why, "LAST PACKET AT ") != NULL);
    check("the evidence while the buffer holds it", s.first_seq == 1204 && s.last_seq == 4800 &&
                                                        strcmp(s.first, "#1" NBSP "204 AT 00:12.304") == 0 && !s.partial[0]);
    check("not tracked: why there is no last minute", strstr(s.series, "THE 16 BUSIEST FLOWS OF THE LAST 10 S") != NULL);
    check("no retransmission or reset marked", strcmp(s.marks, "NO RETRANSMISSION OR RESET MARKED") == 0);

    f.d.init_reason = 2;
    f.d.row.flags |= PPC_FF_NAMED | PPC_FF_TRACKED | PPC_FF_ENDED | PPC_FF_PARTIAL | PPC_FF_RESET;
    f.d.row.tcp = PPC_FT_RESET;
    snprintf(f.d.row.name, sizeof(f.d.row.name), "www.example.net");
    f.d.name_seq = 1190;
    f.d.end_seq = 6000; /* past the buffer */
    f.d.first_seq = 20; /* gone */
    f.d.row.retrans = 2;
    f.d.row.resets = 1;
    f.have_series = 3;
    psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &s);
    sweep(&s);
    check("the first packet seen began it: INFERRED, and it may have begun earlier",
          s.end[0].tag == PSK_TAG_INFERRED && strstr(s.end[0].why, "MAY HAVE BEGUN BEFORE THE CAPTURE") != NULL);
    check("a name from a DNS answer: INFERRED, and its answer opens",
          strcmp(s.name, "www.example.net") == 0 && strstr(s.name_why, "INFERRED") && s.name_seq == 1190);
    {
        struct psk_flow_sheet n;

        snprintf(f.d.asked, sizeof(f.d.asked), "shop.example.test");
        f.d.asked_seq = 1300;
        psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &n);
        sweep(&n);
        check("the name its client asked for goes before it: SEEN, whose words they are, and its packet opens",
              strcmp(n.name, "shop.example.test") == 0 && n.name_tag == PSK_TAG_SEEN && s.name_tag == PSK_TAG_INFERRED &&
                  strstr(n.name_why, "ASKED FOR BY ") && strstr(n.name_why, "MAY HIDE ANOTHER NAME") && n.name_seq == 1300);
        f.d.asked[0] = '\0';
        f.d.asked_seq = 0;
    }
    check("ended by a reset: SEEN", strcmp(s.state, "ENDED") == 0 && s.state_tag == PSK_TAG_SEEN &&
                                        strcmp(s.state_why, "A RESET WAS SEEN") == 0);
    check("PARTIAL: frames passed unseen, counts are low", strcmp(s.partial, "FRAMES PASSED UNSEEN: COUNTS ARE LOW") == 0);
    check("its marks counted", strcmp(s.marks, "2 RETRANSMISSIONS" DOT "1 RESET MARKED") == 0);
    check("a packet that has left the buffer opens nothing and says so",
          s.first_seq == 0 && strstr(s.first, "LEFT THE BUFFER") != NULL && s.tl[s.ntl - 1].seq == 0 &&
              strcmp(s.tl[s.ntl - 1].what, "RESET") == 0);
    check("tracked: the last 60 s each way, with its peak", strstr(s.series, "THE LAST 60 S, EACH WAY") != NULL &&
                                                                strstr(s.series, "PEAK 2.4 MBIT/S") != NULL);

    f.d.init_reason = 3;
    f.d.row.flags = PPC_FF_ENDED;
    f.d.row.tcp = PPC_FT_OPEN;
    psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &s);
    sweep(&s);
    check("an ephemeral port: INFERRED; silent: ended INFERRED",
          s.end[0].tag == PSK_TAG_INFERRED && strstr(s.end[0].why, "EPHEMERAL PORT") && s.state_tag == PSK_TAG_INFERRED &&
              strcmp(s.state_why, "SILENT FOR 120 S: TAKEN AS ENDED") == 0);
    f.d.row.tcp = PPC_FT_CLOSED;
    psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &s);
    check("a FIN each way: ended SEEN", s.state_tag == PSK_TAG_SEEN && strcmp(s.state_why, "A FIN EACH WAY WAS SEEN") == 0);

    memset(&f, 0, sizeof(f));
    f.d.row = flow(30, "2001:db8::10", 5353, "ff02::fb", 5353, 17, PPC_SVC_MDNS, 900);
    f.d.row.flags = PPC_FF_GROUP;
    f.d.row.pkts_ba = 0;
    psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &s);
    sweep(&s);
    check("IPv6 ends with ports in brackets; a group's end; no timeline but TCP's; which end began it not known",
          strcmp(s.end[0].addr, "[2001:db8::10]:5353") == 0 && strstr(s.end[1].why, "MANY MAY HEAR IT") && s.ntl == 0 &&
              s.end[0].tag == PSK_TAG_NONE && strcmp(s.end[0].why, "WHICH END BEGAN IT IS NOT KNOWN") == 0);
    f.d.row.flags = 0;
    psk_flow_sheet(&M, PPC_CFILTER_ALL, &f, &s);
    check("nothing from the other end: said as what was seen", strcmp(s.end[1].why, "NO PACKET FROM IT SEEN HERE") == 0);
    check("the sheet's state over it", strcmp(psk_flow_sheet_state(false, false), "READING THE FLOW") == 0 &&
                                           strncmp(psk_flow_sheet_state(true, true), "THE FLOW HAS LEFT", 17) == 0 &&
                                           !psk_flow_sheet_state(true, false)[0]);
}

static void ways(void)
{
    struct psk_diag_line l;

    capture();
    check("no router known: none", psk_flow_router(&M) == NULL);
    M.have_port_lists = true;
    M.port.nrtr = 1;
    snprintf(M.port.rtr[0].ip, sizeof(M.port.rtr[0].ip), "fe80::1");
    check("an IPv6 router PORT heard", psk_flow_router(&M) && strcmp(psk_flow_router(&M), "fe80::1") == 0);
    M.have_net_lists = true;
    M.net.nservers = 1;
    snprintf(M.net.srv[0].router, sizeof(M.net.srv[0].router), "192.0.2.1");
    check("the IPv4 router a DHCP server named comes first", strcmp(psk_flow_router(&M), "192.0.2.1") == 0);
    psk_flow_go_line(&l, false, "192.0.2.33");
    check("a device's line to its flows", l.go == PSK_GO_FLOWS && strcmp(l.text, "ITS FLOWS") == 0 &&
                                               strcmp(l.host, "192.0.2.33") == 0 && l.tag == PSK_TAG_SEEN &&
                                               !verdict_in(l.why));
    psk_flow_go_line(&l, true, "192.0.2.1");
    check("a router's", strcmp(l.text, "FLOWS OF THE ROUTER") == 0 && strstr(l.why, "192.0.2.1") != NULL);
    check("the kinds in words", strcmp(psk_flow_kind_word(PSK_TAG_SEEN), "SEEN") == 0 &&
                                    strcmp(psk_flow_kind_word(PSK_TAG_INFERRED), "INFERRED") == 0 &&
                                    !psk_flow_kind_word(PSK_TAG_NONE)[0]);
}

int main(void)
{
    figures();
    questions();
    rows();
    lists();
    totals_words();
    limits();
    map();
    sheet();
    ways();
    check("no verdict word anywhere FLOW speaks", bad_words == 0);
    printf("psk_flow_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
