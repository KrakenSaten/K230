/*
 * DNS over TCP (core/pocketpcap/ppc_dnstcp.h) and what the findings make of
 * it (ppc_signals.h): messages however the segments fall, what is not
 * followed, damaged and foreign streams, transactions and their times.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_dnstcp.h"
#include "pocketpcap/ppc_signals.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLIENT 40000u

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

static struct ppc_dnstcp T;
static uint32_t got[8192];
static unsigned ngot;

static void on_msg(void *ctx, const struct ppc_record *r, uint32_t a, uint32_t b)
{
    (void)ctx;
    (void)r;
    (void)b;
    if (ngot < sizeof(got) / sizeof(got[0])) {
        got[ngot++] = a;
    }
}

static struct ppc_record rec(int server, uint32_t seq, unsigned flags, uint64_t ms, unsigned cport)
{
    static const uint8_t cli[4] = { 192, 0, 2, 7 };
    static const uint8_t srv[4] = { 192, 0, 2, 53 };
    struct ppc_record r;

    memset(&r, 0, sizeof(r));
    r.l3 = PPC_L3_IPV4;
    r.l4 = 6;
    r.info = PPC_INFO_TCP;
    r.app = PPC_APP_DNS;
    r.a = seq;
    r.tcp_flags = (uint8_t)flags;
    r.sport = (uint16_t)(server ? 53u : cport);
    r.dport = (uint16_t)(server ? cport : 53u);
    memcpy(r.src, server ? srv : cli, 4);
    memcpy(r.dst, server ? cli : srv, 4);
    r.rel_ns = ms * 1000000u;
    return r;
}

static void seg(int server, uint32_t seq, unsigned flags, const uint8_t *p, uint32_t len, uint32_t have)
{
    struct ppc_record r = rec(server, seq, flags, 0, CLIENT);

    ppc_dnstcp_frame(&T, &r, len, p, have, on_msg, NULL);
}

static void open_conn(uint32_t cs, uint32_t ss)
{
    seg(0, cs, PPC_TCP_SYN, NULL, 0, 0);
    seg(1, ss, PPC_TCP_SYN | PPC_TCP_ACK, NULL, 0, 0);
    ngot = 0;
}

/* One message of `body` bytes after its header, with its length before it. */
static uint32_t msg(uint8_t *p, unsigned id, unsigned flags, uint32_t body)
{
    memset(p, 0x5a, 14 + body);
    p[0] = (uint8_t)((12 + body) >> 8), p[1] = (uint8_t)(12 + body);
    p[2] = (uint8_t)(id >> 8), p[3] = (uint8_t)id;
    p[4] = (uint8_t)(flags >> 8), p[5] = (uint8_t)flags;
    p[6] = 0, p[7] = 1;
    memset(p + 8, 0, 6);
    return 14 + body;
}

static uint8_t buf[200000];
static uint8_t one[200000];

static void test_stream(void)
{
    uint32_t n;
    uint32_t at;
    unsigned i;
    unsigned round;
    unsigned bad = 0;

    printf("-- messages and segments --\n");
    memset(&T, 0, sizeof(T));
    n = msg(buf, 0x1234, 0x0100, 20);
    open_conn(99, 499);
    seg(0, 100, PPC_TCP_ACK | PPC_TCP_PSH, buf, n, n);
    check(ngot == 1 && got[0] == 0x12340100u, "one message in one segment");
    seg(0, 100, PPC_TCP_ACK | PPC_TCP_PSH, buf, n, n);
    check(ngot == 1 && T.not_followed == 0, "sent again: read once");
    seg(0, 99 + n, PPC_TCP_ACK, buf, 1, 1);
    check(ngot == 1 && T.not_followed == 0, "a keep-alive's old byte is nothing");
    n = msg(buf, 0x1234, 0x8180, 3000);
    seg(1, 500, PPC_TCP_ACK, buf, 2, 2);
    check(ngot == 1, "a length alone is no message yet");
    seg(1, 502, PPC_TCP_ACK, buf + 2, 1400, 1024);
    check(ngot == 2 && got[1] == 0x12348180u, "its header in the next segment, captured in part, is");
    seg(1, 1902, PPC_TCP_ACK, buf + 1402, n - 1402, 1024);
    n = msg(buf, 0x1235, 0x8183, 40);
    n += msg(buf + n, 0x1236, 0x8180, 0);
    seg(1, 500 + 3014, PPC_TCP_ACK, buf, n, n);
    check(ngot == 4 && got[3] == 0x12368180u && T.not_followed == 0, "two in one segment, after one that filled three");
    /* any cut of a stream gives the same messages, whatever is sent again */
    for (round = 0; round < 400; round++) {
        uint32_t base = round % 2 ? 0xfffff000u : (uint32_t)rand();
        uint32_t total = 0;
        unsigned want = 1u + (unsigned)rand() % 40u;

        for (i = 0; i < want; i++) {
            total += msg(buf + total, i + 1u, 0x0100, (uint32_t)rand() % (i % 7u ? 60u : 3000u));
        }
        memset(&T, 0, sizeof(T));
        open_conn(base - 1u, 7);
        for (at = 0; at < total;) {
            uint32_t k = 1u + (uint32_t)rand() % (rand() % 3 ? 1460u : 5u);
            uint32_t back = rand() % 8 ? 0 : (uint32_t)rand() % (at + 1u);

            k = k < total - at ? k : total - at;
            seg(0, base + at - back, PPC_TCP_ACK, buf + at - back, k + back, k + back);
            at += k;
        }
        bad += ngot != want || T.not_followed != 0;
        for (i = 0; i < ngot; i++) {
            bad += got[i] != ((i + 1u) << 16 | 0x0100u);
        }
    }
    check(bad == 0, "400 streams cut anywhere, with repeats and over the sequence's wrap: the same messages");
}

static void test_let_go(void)
{
    uint32_t n = msg(buf, 1, 0x0100, 20);
    uint32_t m;
    unsigned i;

    printf("-- what is not followed --\n");
    memset(&T, 0, sizeof(T));
    ngot = 0;
    seg(0, 100, PPC_TCP_ACK, buf, n, n);
    seg(1, 900, PPC_TCP_ACK, buf, n, n);
    seg(0, 100 + n, PPC_TCP_ACK, buf, n, n);
    check(ngot == 0 && T.not_followed == 1, "begun before the capture: nothing read, one connection counted");
    open_conn(4999, 5999);
    seg(0, 5000, PPC_TCP_ACK, buf, n, n);
    check(ngot == 1, "a new SYN on the same ports: read again");
    seg(0, 5000 + 2 * n, PPC_TCP_ACK, buf, n, n);
    seg(0, 5000 + n, PPC_TCP_ACK, buf, n, n);
    check(ngot == 1 && T.not_followed == 2, "a segment missing: let go, also when it comes later");
    m = msg(one, 9, 0x8180, 0);
    seg(1, 6000, PPC_TCP_ACK, one, m, m);
    check(ngot == 2, "the other direction goes on");
    memset(&T, 0, sizeof(T));
    open_conn(99, 499);
    seg(0, 100, PPC_TCP_ACK, buf, n, 13);
    check(ngot == 0 && T.not_followed == 1, "a header that was not captured whole: let go");
    memset(&T, 0, sizeof(T));
    open_conn(99, 499);
    m = msg(buf, 1, 0x0100, 2000);
    m += msg(buf + m, 2, 0x0100, 10);
    seg(0, 100, PPC_TCP_ACK, buf, m, 1024);
    check(ngot == 1 && T.not_followed == 1, "a second message past what HEADERS keeps: the first is read, and it is said");
    memset(&T, 0, sizeof(T));
    open_conn(99, 499);
    seg(0, 100, PPC_TCP_ACK, NULL, 40, 40);
    check(ngot == 0 && T.not_followed == 1, "no bytes at all: let go");
    memset(&T, 0, sizeof(T));
    open_conn(99, 499);
    n = msg(buf, 1, 0x0100, 20);
    seg(0, 100, PPC_TCP_ACK, buf, n, n);
    ppc_dnstcp_blind(&T);
    check(T.not_followed == 0, "frames unseen: no count while nothing more comes");
    seg(0, 100 + n, PPC_TCP_ACK, buf, n, n);
    check(ngot == 1 && T.not_followed == 1, "and let go when it does");

    printf("-- not DNS --\n");
    for (i = 0; i < 7; i++) {
        static const struct {
            uint8_t at, to;
            const char *what;
        } e[7] = { { 1, 11, "a length shorter than a header" }, { 4, 0x81, "an answer from the client" },
                   { 4, 0x19, "an operation that is none" },    { 5, 0x40, "the reserved bit set" },
                   { 5, 0x02, "an error code in a query" },     { 7, 2, "two questions" },
                   { 7, 0, "a query without one" } };

        n = msg(buf, 1, 0x0100, 0);
        buf[e[i].at] = e[i].to;
        memset(&T, 0, sizeof(T));
        open_conn(99, 499);
        seg(0, 100, PPC_TCP_ACK, buf, n, n);
        check(ngot == 0 && T.not_followed == 1, e[i].what);
    }
    {
        static const uint8_t tls[] = { 0x16, 0x03, 0x01, 0x02, 0x00, 0x01, 0x00, 0x01, 0xfc, 0x03, 0x03, 0x11, 0x22, 0x33, 0x44, 0x55 };
        static const char http[] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";

        memset(&T, 0, sizeof(T));
        open_conn(99, 499);
        seg(0, 100, PPC_TCP_ACK, tls, sizeof(tls), sizeof(tls));
        open_conn(199, 599);
        seg(0, 200, PPC_TCP_ACK, (const uint8_t *)http, sizeof(http) - 1, sizeof(http) - 1);
        check(ngot == 0 && T.not_followed == 2, "TLS and HTTP on port 53");
    }
}

static void test_hostile(void)
{
    unsigned i;
    unsigned bad = 0;

    printf("-- hostile --\n");
    memset(&T, 0, sizeof(T));
    for (i = 0; i < 400000; i++) {
        struct ppc_record r = rec(rand() & 1, (uint32_t)rand() % 3000u, (unsigned)rand() & 0x3fu, i, 1u + (unsigned)rand() % 300u);
        uint32_t len = (uint32_t)rand() % 80u;
        uint32_t have = (uint32_t)rand() % (len + 1u);
        uint8_t *p = malloc(have ? have : 1u); /* its own block: a read past it is seen by the sanitizers */
        uint32_t k;

        if (!p) {
            return;
        }
        for (k = 0; k < have; k++) {
            p[k] = (uint8_t)(rand() % 4 ? (k % 14u == 1 ? 12 + rand() % 9 : k % 14u == 7) : rand());
        }
        ngot = 0;
        ppc_dnstcp_frame(&T, &r, len, p, have, on_msg, NULL);
        bad += ngot > len / 1u;
        (void)ppc_dnstcp_at(p, have, len, rand() & 1);
        free(p);
    }
    for (i = 0; i < PPC_DNSTCP_CONNS; i++) {
        bad += T.conn[i].d[0].have >= PPC_DNSTCP_HEAD || T.conn[i].d[1].have >= PPC_DNSTCP_HEAD;
    }
    printf("     %u messages, %u not followed\n", T.messages, T.not_followed);
    check(bad == 0 && T.messages > 100, "400,000 random segments over 300 ports: in bounds, the table no larger");
}

static struct ppc_signals S;
static unsigned told;
static unsigned told_answers;
static uint32_t told_rtt;
static void on_told(void *ctx, const struct ppc_record *m, unsigned diag, uint32_t rtt_us)
{
    (void)ctx;
    told += m->info == PPC_INFO_DNS && m->l4 == 6;
    if (diag == PPC_DIAG_DNS_ANSWER) {
        told_answers++;
        told_rtt = rtt_us;
    }
}
static unsigned number;
static uint16_t sig(int server, uint32_t seq, unsigned flags, uint64_t ms, const uint8_t *p, uint32_t len)
{
    struct ppc_record r = rec(server, seq, flags, ms, CLIENT);

    return ppc_signals_segment(&S, &r, len, p, len, ++number);
}
static uint32_t late_seq;
static uint16_t late_sig;
static void on_late(void *ctx, uint32_t seq, uint16_t s)
{
    (void)ctx;
    late_seq = seq;
    late_sig = s;
}

static void test_signals(void)
{
    struct ppc_diag d;
    uint32_t n;
    uint32_t m;
    uint32_t q;
    uint16_t s;

    printf("-- transactions --\n");
    if (ppc_signals_init(&S, 64) != 0) {
        check(0, "the tables");
        return;
    }
    S.dns_fn = on_told;
    sig(0, 99, PPC_TCP_SYN, 0, NULL, 0);
    sig(1, 499, PPC_TCP_SYN | PPC_TCP_ACK, 5, NULL, 0);
    sig(0, 100, PPC_TCP_ACK, 6, NULL, 0);
    n = msg(buf, 7, 0x0100, 20);
    s = sig(0, 100, PPC_TCP_ACK | PPC_TCP_PSH, 10, buf, n);
    check(ppc_sig_diag(s) == PPC_DIAG_DNS_QUERY && !ppc_sig_findings(s), "a query");
    q = 100 + n;
    m = msg(buf, 7, 0x8183, 100);
    s = sig(1, 500, PPC_TCP_ACK | PPC_TCP_PSH, 35, buf, m);
    check(ppc_sig_diag(s) == PPC_DIAG_DNS_ANSWER && ppc_sig_findings(s) == PPC_SIG_DNS_FAIL, "its answer, that the name does not exist");
    ppc_signals_diag(&S, &d);
    check(d.dns_queries == 1 && d.dns_answered == 1 && d.dns_nxdomain == 1 && d.dns_rtt_max_us == 25000 && d.dns_tcp == 2 &&
              d.dns_tcp_lost == 0 && S.rtt_bins[ppc_rtt_bin(25000)] == 1, "timed and counted as one over UDP");
    check(told == 2 && told_answers == 1 && told_rtt == 25000, "and told to the evidence");
    /* the same id and ports over UDP are another transaction */
    {
        struct ppc_record u = rec(1, 0, 0, 40, CLIENT);

        n = msg(buf, 8, 0x0100, 0);
        sig(0, q, PPC_TCP_ACK, 40, buf, n);
        q += n;
        u.l4 = 17, u.info = PPC_INFO_DNS, u.a = 8u << 16 | 0x8180u;
        s = ppc_signals_frame(&S, &u, 0, ++number);
        check(ppc_sig_diag(s) == PPC_DIAG_DNS_ORPHAN, "an answer over UDP does not answer a query over TCP");
    }
    /* a transfer: many answers to one query */
    m = 500 + m;
    n = msg(buf, 8, 0x8180, 1000);
    s = sig(1, m, PPC_TCP_ACK, 50, buf, n);
    sig(1, m + n, PPC_TCP_ACK, 51, buf, n);
    sig(1, m + 2 * n, PPC_TCP_ACK, 52, buf, n);
    ppc_signals_diag(&S, &d);
    check(ppc_sig_diag(s) == PPC_DIAG_DNS_ANSWER && d.dns_answered == 2 && d.dns_orphan == 1 && d.dns_tcp == 4,
          "a transfer in three messages is one answer");
    n = msg(buf, 9, 0x0100, 0);
    sig(0, q, PPC_TCP_ACK, 100, buf, n);
    ppc_signals_expire(&S, 5200000000ull, on_late, NULL);
    check(late_sig == PPC_SIG_DNS_NOREPLY && late_seq == number, "no answer in 5 s: said of the segment that asked");
    ppc_signals_free(&S);
}

static void test_at(void)
{
    uint32_t n = msg(buf, 0x0100, 0x0100, 20);

    printf("-- one segment alone --\n");
    check(ppc_dnstcp_at(buf, n, n, 0) == 2, "a length and a query");
    check(ppc_dnstcp_at(buf + 2, n - 2, n - 2, 0) == 0, "a query whose length came before it");
    check(ppc_dnstcp_at(buf, n, n, 1) == -1, "not as an answer");
    check(ppc_dnstcp_at(buf, 11, n, 0) == -1, "nor when cut");
    memset(buf, 'x', 40);
    check(ppc_dnstcp_at(buf, 40, 40, 0) == -1 && ppc_dnstcp_at(buf, 40, 40, 1) == -1, "nor the middle of a name");
}

int main(void)
{
    srand(7);
    test_stream();
    test_let_go();
    test_hostile();
    test_signals();
    test_at();
    printf("ppc_dnstcp_test: %d failure(s)\n", fails);
    return fails != 0;
}
