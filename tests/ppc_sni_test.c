/*
 * Server names (core/pocketpcap/ppc_sni.h) and FLOWS' use of them
 * (ppc_flow.h): handshakes made byte by byte, whole, cut, over several
 * segments and records, out of order, without a name, and foreign ones.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_sni.h"

#include <stdio.h>
#include <string.h>

#define MS 1000000ull

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

static struct ppc_sni T;
static uint8_t B[8192];
static uint32_t N;

static void u8(unsigned v)
{
    B[N++] = (uint8_t)v;
}
static void u16(unsigned v)
{
    u8(v >> 8);
    u8(v);
}
static void put16(uint32_t at, uint32_t v)
{
    B[at] = (uint8_t)(v >> 8);
    B[at + 1] = (uint8_t)v;
}

/* A ClientHello in one record: `before` bytes of another extension, then the
 * name (NULL: no such extension) with its type. */
static void hello(const char *name, unsigned len, unsigned before, unsigned type)
{
    uint32_t hs;
    uint32_t ex;
    unsigned i;

    N = 0;
    u8(22), u16(0x0301), u16(0);
    u8(1), u8(0), u16(0);
    hs = N;
    u16(0x0303);
    for (i = 0; i < 32; i++) {
        u8(i);
    }
    u8(32);
    for (i = 0; i < 32; i++) {
        u8(0xa0 + i);
    }
    u16(6), u16(0x1301), u16(0x1302), u16(0x1303);
    u8(1), u8(0);
    u16(0);
    ex = N;
    u16(51), u16(before);
    for (i = 0; i < before; i++) {
        u8(i * 7u);
    }
    if (name) {
        u16(0), u16(len + 5u), u16(len + 3u), u8(type), u16(len);
        for (i = 0; i < len; i++) {
            u8((unsigned char)name[i]);
        }
    }
    u16(16), u16(5), u16(3), u8(2), u8('h'), u8('2');
    put16(ex - 2, N - ex);
    put16(hs - 2, N - hs);
    put16(3, N - 5u);
}

static const char *seg(uint32_t id, uint32_t seq, const uint8_t *p, uint32_t len, uint32_t have, uint64_t ms)
{
    return ppc_sni_segment(&T, id, seq, len, p, have, ms * MS);
}

static const char *one(void)
{
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 7, 1000, 0);
    return seg(7, 1000, B, N, N, 1);
}

static int is(const char *got, const char *want)
{
    return got && strcmp(got, want) == 0;
}

/* A TCP frame from (or to) 192.0.2.7:port, into b. */
static uint32_t frame(uint8_t *b, int server, unsigned port, unsigned sport, uint32_t seq, unsigned flags, const uint8_t *p, uint32_t n)
{
    static const uint8_t mac[12] = { 0, 0, 0x5e, 0, 0x53, 1, 0, 0, 0x5e, 0, 0x53, 7 };
    uint8_t *q = b;
    uint32_t len = 40u + n;
    unsigned sp = server ? sport : port;
    unsigned dp = server ? port : sport;

    memcpy(q, mac + (server ? 6 : 0), 6);
    memcpy(q + 6, mac + (server ? 0 : 6), 6);
    q += 12;
    *q++ = 8, *q++ = 0;
    memset(q, 0, 40);
    q[0] = 0x45, q[2] = (uint8_t)(len >> 8), q[3] = (uint8_t)len, q[8] = 64, q[9] = 6;
    q[12] = 192, q[14] = 2, q[15] = server ? 44 : 7;
    q[16] = 192, q[18] = 2, q[19] = server ? 7 : 44;
    q += 20;
    q[0] = (uint8_t)(sp >> 8), q[1] = (uint8_t)sp, q[2] = (uint8_t)(dp >> 8), q[3] = (uint8_t)dp;
    q[4] = (uint8_t)(seq >> 24), q[5] = (uint8_t)(seq >> 16), q[6] = (uint8_t)(seq >> 8), q[7] = (uint8_t)seq;
    q[12] = 5 << 4, q[13] = (uint8_t)flags;
    q += 20;
    if (n) {
        memcpy(q, p, n);
    }
    return 14u + len;
}

static void feed(struct ppc_flow *fl, int server, unsigned port, unsigned sport, uint32_t seq, unsigned flags, const uint8_t *p,
                 uint32_t n, uint32_t no)
{
    static uint8_t b[9000];
    struct ppc_frame fr = { b, frame(b, server, port, sport, seq, flags, p, n), 0, 0, PPC_PKT_UNKNOWN };
    struct ppc_record r;
    uint32_t pay;

    fr.wire_len = fr.cap_len;
    pay = ppc_decode(&fr, &r);
    r.rel_ns = no * MS;
    ppc_flow_frame(fl, &r, b, fr.cap_len, pay, no);
}

static void test_reader(void)
{
    static const char *const bad[] = { "", ".", "a..b", ".a", "a.", "192.0.2.1", "a b", "ex\x01mple", "caf\xc3\xa9.test", "a/b", "<b>" };
    char name[300];
    unsigned i;
    int ok;

    hello("Example.TEST", 12, 40, 0);
    check(is(one(), "example.test") && T.names == 1 && T.missed == 0, "a name, in lower case");
    check(seg(7, 1000, B, N, N, 2) == NULL && T.names == 1, "the same segment again: read once");
    ok = 1;
    for (i = 1; i < N; i++) {
        const char *got;

        memset(&T, 0, sizeof(T));
        ppc_sni_begin(&T, 7, 0xfffffff0u, 0); /* over the end of the sequence numbers */
        got = seg(7, 0xfffffff0u, B, i, i, 1);
        got = got ? got : seg(7, 0xfffffff0u + i, B + i, N - i, N - i, 2);
        ok &= is(got, "example.test") && T.names == 1 && T.missed == 0;
    }
    check(ok, "in two segments, cut at every byte");
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 7, 0, 0);
    for (i = 0, ok = 0; i < N; i++) {
        ok += is(seg(7, i, B + i, 1, 1, 1), "example.test");
    }
    check(ok == 1 && T.names == 1, "a byte at a time");
    hello("large.example.test", 18, 3000, 0);
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 7, 0, 0);
    check(!seg(7, 0, B, 1400, 1400, 1) && !seg(7, 0, B, 1400, 1400, 1) && !seg(7, 1400, B + 1400, 1400, 1400, 2) &&
              is(seg(7, 2000, B + 2000, N - 2000, N - 2000, 3), "large.example.test"),
          "behind a large extension, over three segments, one sent again and one that overlaps");
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 7, 0, 0);
    check(!seg(7, 0, B, 1400, 1400, 1) && !seg(7, 2800, B + 2800, N - 2800, N - 2800, 2) && T.names == 0 && T.missed == 1 &&
              !seg(7, 1400, B + 1400, 1400, 1400, 3) && T.missed == 1,
          "out of order: let go, and counted once");
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 7, 0, 0);
    check(!seg(7, 0, B, 1400, 60, 1) && T.missed == 1, "not captured whole: let go");

    /* one message in two records */
    hello("split.example.test", 18, 10, 0);
    memmove(B + 65, B + 60, N - 60);
    memcpy(B + 60, "\x16\x03\x01", 3);
    put16(63, N - 60);
    put16(3, 55);
    N += 5;
    check(is(one(), "split.example.test"), "a message over two records");

    hello(NULL, 0, 40, 0);
    check(!one() && T.names == 0 && T.missed == 1, "no name in it: counted");
    hello("example.test", 12, 40, 1);
    check(!one() && T.missed == 1, "a name of another type: not taken");
    ok = 1;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        hello(bad[i], (unsigned)strlen(bad[i]), 4, 0);
        ok &= !one() && T.names == 0 && T.missed == 1 && !ppc_sni_host_ok(bad[i]);
    }
    hello("a\0b.test", 8, 4, 0);
    ok &= !one() && T.names == 0;
    check(ok, "what is not a host name (empty, an address, a NUL, control and other bytes): not taken, and counted");
    memset(name, 'a', sizeof(name));
    for (i = 63; i < sizeof(name); i += 64) {
        name[i] = '.';
    }
    hello(name, 253, 4, 0);
    ok = one() != NULL && T.names == 1;
    hello(name, 254, 4, 0);
    ok &= !one() && T.missed == 1;
    name[63] = 'a';
    hello(name, 100, 4, 0);
    check(ok && !one(), "253 characters and labels of 63 fit, and no more");

    ok = 1;
    for (i = 0; i < 256; i++) {
        hello("example.test", 12, 4, 0);
        B[0] = (uint8_t)i;
        ok &= (one() != NULL) == (i == 22);
        ok &= i == 22 || T.missed == 0;
    }
    check(ok, "not a TLS handshake: let go, and not called TLS");
    /* every byte with every bit turned: whatever is said is a host name */
    ok = 1;
    for (i = 0; i < 8u * 200u; i++) {
        const char *got;

        hello("example.test", 12, 40, 0);
        if (i / 8u >= N) {
            break;
        }
        B[i / 8u] ^= (uint8_t)(1u << (i % 8u));
        got = one();
        ok &= !got || ppc_sni_host_ok(got);
        ok &= T.names + T.missed <= 1u;
    }
    check(ok, "every bit turned: a host name or nothing");
}

static void test_table(void)
{
    unsigned i;
    int ok = 1;

    hello("example.test", 12, 40, 0);
    memset(&T, 0, sizeof(T));
    for (i = 1; i <= PPC_SNI_CONNS; i++) {
        ppc_sni_begin(&T, i, i * 10u, 0);
        ok &= !seg(i, i * 10u, B, 50, 50, 1);
    }
    for (i = 1; i <= PPC_SNI_CONNS; i++) {
        ok &= is(seg(i, i * 10u + 50u, B + 50, N - 50, N - 50, 2), "example.test");
    }
    check(ok && T.names == PPC_SNI_CONNS && T.missed == 0, "as many at once as there are places, each its own");
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 1, 0, 0);
    seg(1, 0, B, 50, 50, 1);
    ppc_sni_begin(&T, 1 + PPC_SNI_CONNS, 0, 0);
    check(T.missed == 1 && !seg(1, 50, B + 50, N - 50, N - 50, 2) && is(seg(1 + PPC_SNI_CONNS, 0, B, N, N, 2), "example.test"),
          "one more: the older gives way, and is counted");
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 1, 0, 0);
    seg(1, 0, B, 50, 50, 1);
    check(!seg(1, 50, B + 50, N - 50, N - 50, 10002) && T.missed == 1, "more than ten seconds: let go");
    memset(&T, 0, sizeof(T));
    ppc_sni_begin(&T, 1, 0, 0);
    seg(1, 0, B, 50, 50, 1);
    ppc_sni_begin(&T, 2, 0, 0);
    ppc_sni_blind(&T);
    check(T.missed == 1 && !seg(1, 50, B + 50, N - 50, N - 50, 2) && !seg(2, 0, B, N, N, 2),
          "frames passed unseen: those that wait are let go, and only what was TLS is counted");
    check(!seg(9, 0, B, N, N, 1) && T.names == 0, "a connection whose SYN was not seen: nothing");
    /* a message that promises more than is read */
    memset(&T, 0, sizeof(T));
    hello(NULL, 0, 4000, 0);
    B[6] = 0, put16(7, 60000), put16(3, 16384);
    ppc_sni_begin(&T, 1, 0, 0);
    for (i = 0; i < 40; i++) {
        seg(1, i * 1000u, B, 1000, 1000, 1);
    }
    check(T.names == 0 && T.missed <= 1u && T.conn[1].id == 0, "no end in sight: let go");
}

static void test_flow(void)
{
    struct ppc_flow *fl = ppc_flow_new();
    struct ppc_evt_flow_detail d;
    struct ppc_flow_totals t;
    unsigned i;
    int ok;

    hello("example.test", 12, 40, 0);
    feed(fl, 0, 50000, 443, 99, PPC_TCP_SYN, NULL, 0, 1);
    feed(fl, 1, 50000, 443, 499, PPC_TCP_SYN | PPC_TCP_ACK, NULL, 0, 2);
    feed(fl, 0, 50000, 443, 100, PPC_TCP_ACK, B, N, 3);
    ppc_flow_totals(fl, &t);
    check(ppc_flow_get(fl, 1, &d, NULL, NULL) == 0 && !d.asked[0] && !d.asked_seq && t.asked == 0 && t.not_asked == 0,
          "FLOWS: not chosen, nothing is read");
    ppc_flow_free(fl);

    fl = ppc_flow_new();
    check(ppc_flow_ask_names(fl) == 0 && ppc_flow_ask_names(fl) == 0 && ppc_flow_ask_names(NULL) == -1, "FLOWS: chosen");
    feed(fl, 0, 50000, 8443, 99, PPC_TCP_SYN, NULL, 0, 1);
    feed(fl, 1, 50000, 8443, 499, PPC_TCP_SYN | PPC_TCP_ACK, NULL, 0, 2);
    feed(fl, 0, 50000, 8443, 100, PPC_TCP_ACK, B, 100, 3);
    feed(fl, 0, 50000, 8443, 200, PPC_TCP_ACK, B + 100, N - 100, 4);
    ppc_flow_totals(fl, &t);
    check(ppc_flow_get(fl, 1, &d, NULL, NULL) == 0 && is(d.asked, "example.test") && d.asked_seq == 4 && t.asked == 1 &&
              t.not_asked == 0 && !d.row.name[0] && !(d.row.flags & PPC_FF_NAMED),
          "FLOWS: the name on its flow, whatever the port, with its packet; the row carries none");
    feed(fl, 1, 50001, 443, 99, PPC_TCP_SYN, NULL, 0, 5); /* a client at the well-known port, told by its SYN */
    feed(fl, 0, 50001, 443, 499, PPC_TCP_SYN | PPC_TCP_ACK, NULL, 0, 6);
    feed(fl, 0, 50001, 443, 500, PPC_TCP_ACK, B, N, 7);
    ppc_flow_get(fl, 2, &d, NULL, NULL);
    check(!d.asked[0], "FLOWS: the end that did not begin it asks for nothing");
    for (i = 0; i < 1000; i++) {
        feed(fl, 0, 10000 + i, 443, 99, PPC_TCP_SYN, NULL, 0, 10 + i * 2u);
        feed(fl, 0, 10000 + i, 443, 100, PPC_TCP_ACK, B, N, 11 + i * 2u);
    }
    for (i = 0, ok = 0; i < 1002; i++) {
        ok += ppc_flow_get(fl, i + 1u, &d, NULL, NULL) == 0 && is(d.asked, "example.test");
    }
    check(ok <= (int)PPC_FLOW_ASKED && ok > 200 && ppc_flow_get(fl, 1002, &d, NULL, NULL) == 0 && d.asked[0],
          "FLOWS: 256 names at most, the newest kept");
    ppc_flow_blind(fl);
    ppc_flow_free(fl);
}

int main(void)
{
    test_reader();
    test_table();
    test_flow();
    printf("ppc_sni_test: %d failure(s)\n", fails);
    return fails != 0;
}
