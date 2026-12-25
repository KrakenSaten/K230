/*
 * Host tests for MIRROR's analysis (core/pocketpcap/ppc_mirror.h and the
 * acknowledged-but-not-seen count of ppc_signals.h; ADR-016 amendment 12,
 * rules 88 and 89): what is a copy and what is not, that copies kept out of
 * the diagnosis leave it as it was, the table's bound, hostile frames, and
 * when bytes are said never to have come by.
 *
 *   ppc_mirror_test [seconds of fuzzing, 1 when not given]
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_mirror.h"
#include "pocketpcap/ppc_signals.h"
#include "pocketpcap/ppc_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MS 1000000ull

static int failures;
static struct ppc_mirror mir;

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

/* A TCP segment in IPv4 (id) or IPv6 (id < 0), behind `tags` VLAN tags. */
static uint32_t seg(uint8_t *b, int id, int tags, unsigned ttl, uint32_t seq, uint8_t last)
{
    uint32_t o = 12;
    int i;

    memset(b, 0, 200);
    b[0] = 0x02;
    b[5] = 0x10;
    b[6] = 0x02;
    b[11] = 0x20;
    for (i = 0; i < tags; i++) {
        b[o] = 0x81;
        b[o + 3] = (uint8_t)(10 + i);
        o += 4;
    }
    b[o] = id < 0 ? 0x86 : 0x08;
    b[o + 1] = id < 0 ? 0xdd : 0x00;
    o += 2;
    if (id < 0) {
        b[o] = 0x60;
        b[o + 5] = 40;
        b[o + 6] = 6;
        b[o + 7] = (uint8_t)ttl;
        b[o + 23] = 1;
        b[o + 39] = 2;
        o += 40;
    } else {
        b[o] = 0x45;
        b[o + 3] = 60;
        b[o + 4] = (uint8_t)(id >> 8);
        b[o + 5] = (uint8_t)id;
        b[o + 8] = (uint8_t)ttl;
        b[o + 9] = 6;
        b[o + 10] = (uint8_t)(0xff - ttl); /* stands for the header checksum, which follows the TTL */
        b[o + 12] = b[o + 16] = 192;
        b[o + 14] = b[o + 18] = 2;
        b[o + 15] = 10;
        b[o + 19] = 20;
        o += 20;
    }
    b[o + 1] = 80;
    b[o + 2] = 0x30;
    b[o + 4] = (uint8_t)(seq >> 24);
    b[o + 5] = (uint8_t)(seq >> 16);
    b[o + 6] = (uint8_t)(seq >> 8);
    b[o + 7] = (uint8_t)seq;
    b[o + 12] = 0x50;
    b[o + 13] = 0x10;
    b[o + 39] = last;
    return o + 40;
}

static int again(uint32_t (*f)(uint8_t *), uint32_t (*g)(uint8_t *), uint64_t apart)
{
    uint8_t b[256];

    ppc_mirror_init(&mir);
    return !ppc_mirror_copy(&mir, b, f(b), 5 * MS) && ppc_mirror_copy(&mir, b, g(b), 5 * MS + apart);
}

static uint32_t v4(uint8_t *b) { return seg(b, 7, 0, 64, 1000, 1); }
static uint32_t v4_hop(uint8_t *b) { uint32_t n = seg(b, 7, 0, 63, 1000, 1); b[5] = 0x99; b[11] = 0x98; return n; }
static uint32_t v4_tag(uint8_t *b) { return seg(b, 7, 1, 64, 1000, 1); }
static uint32_t v4_qinq(uint8_t *b) { return seg(b, 7, 2, 64, 1000, 1); }
static uint32_t v4_pad(uint8_t *b) { return seg(b, 7, 0, 64, 1000, 1) + 6; }
static uint32_t v4_resent(uint8_t *b) { return seg(b, 8, 0, 64, 1000, 1); }
static uint32_t v4_next(uint8_t *b) { return seg(b, 7, 0, 64, 1020, 1); }
static uint32_t v4_data(uint8_t *b) { return seg(b, 7, 0, 64, 1000, 2); }
static uint32_t v6(uint8_t *b) { return seg(b, -1, 0, 64, 1000, 1); }
static uint32_t v6_hop(uint8_t *b) { return seg(b, -1, 1, 63, 1000, 1); }
static uint32_t v6_next(uint8_t *b) { return seg(b, -1, 0, 64, 1020, 1); }
static uint32_t bcast(uint8_t *b) { uint32_t n = v4(b); memset(b, 0xff, 6); return n; }
static uint32_t mcast(uint8_t *b) { uint32_t n = v4(b); b[0] = 0x01; return n; }
static uint32_t arp(uint8_t *b) { memset(b, 0, 60); b[0] = 2; b[12] = 0x08; b[13] = 0x06; return 60; }

static void copies(void)
{
    uint8_t b[256];
    uint32_t i;
    uint32_t n;
    int ok = 1;

    check("the same packet 20 us later is a copy", again(v4, v4, 20000));
    check("so it is a hop further: other MACs, TTL and header checksum", again(v4, v4_hop, 20000));
    check("with a VLAN tag, with two, and with Ethernet padding",
          again(v4, v4_tag, 20000) && again(v4_tag, v4_qinq, 20000) && again(v4, v4_pad, 20000));
    check("IPv6: the same, a hop further and tagged", again(v6, v6, 20000) && again(v6, v6_hop, 20000));
    check("stamped before the first one, it is a copy too", again(v4, v4, (uint64_t)-20000));
    check("2 ms later or more it is none", !again(v4, v4, 2 * MS) && again(v4, v4, 2 * MS - 1));
    check("a segment sent again has another IPv4 identification: no copy", !again(v4, v4_resent, 20000));
    check("the next segment, and other data, are none",
          !again(v4, v4_next, 20000) && !again(v6, v6_next, 20000) && !again(v4, v4_data, 20000));
    check("broadcast and multicast are never called copies: they can be a loop",
          !again(bcast, bcast, 20000) && !again(mcast, mcast, 20000));
    check("nor is ARP", !again(arp, arp, 20000));

    ppc_mirror_init(&mir);
    for (i = 0; i < 3; i++) {
        n = v4(b);
        ppc_mirror_copy(&mir, b, n, i * 1000u);
    }
    check("three of one packet: two copies counted", mir.copies == 2);

    /* 3,000 packets between a packet and its copy, well inside the table */
    ppc_mirror_init(&mir);
    for (i = 0; i < 100000u; i++) {
        n = seg(b, (int)(i & 0xffff), 0, 64, i * 20u, 1);
        ok = ok && !ppc_mirror_copy(&mir, b, n, (uint64_t)i * 500u);
    }
    check("100,000 packets at 2 million a second, all different: none is a copy", ok && mir.copies == 0);
    for (i = 99999u; i >= 90000u; i--) { /* the newest first: 4,000 of them inside the window */
        n = seg(b, (int)(i & 0xffff), 0, 64, i * 20u, 1);
        ppc_mirror_copy(&mir, b, n, 100000u * 500u);
    }
    check("the table is bounded: of 10,000 repeated at once the latest are known, the rest judged as traffic",
          mir.copies > 1000u && mir.copies <= PPC_MIRROR_SETS * PPC_MIRROR_WAYS);
}

/* The synthetic traffic, once and with every frame twice: the diagnosis. */
static void through(int twice, int mirror, struct ppc_diag *d)
{
    static uint8_t b[4096];
    struct ppc_signals sg;
    uint32_t seq = 0;
    uint32_t i;
    int k;

    ppc_mirror_init(&mir);
    ppc_signals_init(&sg, PPC_SIG_FLOWS);
    sg.mirror = (uint8_t)mirror;
    for (i = 0; i < 20000; i++) {
        uint32_t n = ppc_synth_frame(i, 1, b);

        for (k = 0; k <= twice; k++) {
            struct ppc_frame f;
            struct ppc_record r;
            uint32_t pay;

            memset(&f, 0, sizeof(f));
            f.data = b;
            f.cap_len = f.wire_len = n;
            pay = ppc_decode(&f, &r);
            r.rel_ns = (uint64_t)i * 500000u + (uint64_t)k * 20000u;
            seq++;
            if (mirror && ppc_mirror_copy(&mir, b, n, r.rel_ns)) {
                continue;
            }
            ppc_signals_frame(&sg, &r, r.info == PPC_INFO_TCP ? ppc_tcp_payload_len(b, n, pay) : 0, seq);
        }
    }
    ppc_signals_diag(&sg, d);
    ppc_signals_free(&sg);
}

static void diagnosis(void)
{
    struct ppc_diag one;
    struct ppc_diag twice;
    struct ppc_diag seen;

    through(0, 0, &one);
    through(1, 0, &twice);
    printf("     once: %u sent again; every frame twice: %u; ", one.tcp_retrans + one.tcp_retrans_acked,
           twice.tcp_retrans + twice.tcp_retrans_acked);
    through(1, 1, &seen);
    printf("copies recognised: %u (%u copies)\n", seen.tcp_retrans + seen.tcp_retrans_acked, mir.copies);
    check("every frame twice makes thousands of retransmissions that never were",
          twice.tcp_retrans + twice.tcp_retrans_acked > 50u * (one.tcp_retrans + one.tcp_retrans_acked + 1u));
    seen.tcp_ack_unseen = 0; /* counted in MIRROR alone */
    /* packets are named by their number, and the copies have numbers too */
    seen.tcp_hs_max_seq = one.tcp_hs_max_seq;
    seen.dns_rtt_max_seq = one.dns_rtt_max_seq;
    if (memcmp(&one, &seen, sizeof(one)) != 0) {
        const uint32_t *x = (const uint32_t *)(const void *)&one;
        const uint32_t *y = (const uint32_t *)(const void *)&seen;
        unsigned i;

        for (i = 0; i < sizeof(one) / 4; i++) {
            if (x[i] != y[i]) {
                printf("     word %u: %u, %u\n", i, x[i], y[i]);
            }
        }
    }
    check("copies recognised, the diagnosis is what one of each gives", memcmp(&one, &seen, sizeof(one)) == 0);
}

/* ---- acknowledged, but not seen ------------------------------------------------------- */

static struct ppc_signals sg;

static void tcp(int out, uint32_t seq, uint32_t ack, uint8_t flags, uint32_t len, uint64_t at_ms)
{
    struct ppc_record r;

    memset(&r, 0, sizeof(r));
    r.l3 = PPC_L3_IPV4;
    r.l4 = 6;
    r.info = PPC_INFO_TCP;
    r.cls = PPC_CLASS_TCP;
    r.src[3] = out ? 10 : 20;
    r.dst[3] = out ? 20 : 10;
    r.sport = out ? 40000 : 443;
    r.dport = out ? 443 : 40000;
    r.a = seq;
    r.b = ack;
    r.tcp_flags = flags;
    r.rel_ns = at_ms * MS;
    ppc_signals_frame(&sg, &r, len, 1);
}

static void open_conn(int mirror)
{
    ppc_signals_free(&sg);
    ppc_signals_init(&sg, 64);
    sg.mirror = (uint8_t)mirror;
    tcp(1, 1000, 0, PPC_TCP_SYN, 0, 0);
    tcp(0, 5000, 1001, PPC_TCP_SYN | PPC_TCP_ACK, 0, 1);
    tcp(1, 1001, 5001, PPC_TCP_ACK, 0, 2);
}

static uint32_t missed(void)
{
    struct ppc_diag d;

    ppc_signals_diag(&sg, &d);
    return d.tcp_ack_unseen;
}

static void unseen(void)
{
    open_conn(1);
    tcp(1, 1001, 5001, PPC_TCP_ACK, 100, 10);
    tcp(0, 5001, 1101, PPC_TCP_ACK, 0, 11);
    tcp(1, 1101, 5001, PPC_TCP_ACK, 100, 900);
    check("bytes that came by and were acknowledged: nothing missed", missed() == 0);

    open_conn(1);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 11);
    tcp(1, 1001, 5001, PPC_TCP_ACK, 200, 12); /* the mirror gave the answer first */
    tcp(1, 1201, 5001, PPC_TCP_ACK, 100, 900);
    check("an acknowledgement a moment before its bytes: only their order", missed() == 0);

    open_conn(1);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 11);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 150);
    check("not said before the wait is over", missed() == 0);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 300);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 900);
    check("bytes acknowledged that never came: counted, once", missed() == 1);
    tcp(1, 1201, 5001, PPC_TCP_ACK, 100, 1000);
    tcp(0, 5001, 1301, PPC_TCP_ACK, 0, 1001);
    tcp(1, 1301, 5001, PPC_TCP_ACK, 100, 2000);
    check("and what comes after is not counted against it", missed() == 1);

    open_conn(1);
    tcp(1, 1001, 5001, PPC_TCP_ACK, 100, 10);
    tcp(1, 1201, 5001, PPC_TCP_ACK, 100, 11); /* 1101 to 1200 is not here */
    tcp(0, 5001, 1301, PPC_TCP_ACK, 0, 12);
    tcp(0, 5001, 1301, PPC_TCP_ACK, 0, 400);
    check("a gap inside what was acknowledged: counted", missed() == 1);

    open_conn(1);
    tcp(1, 1001, 5001, PPC_TCP_ACK, 100, 10);
    tcp(1, 1201, 5001, PPC_TCP_ACK, 100, 11);
    tcp(0, 5001, 1101, PPC_TCP_ACK, 0, 12); /* the receiver has not got it either */
    tcp(1, 1101, 5001, PPC_TCP_ACK, 100, 300);
    tcp(0, 5001, 1301, PPC_TCP_ACK, 0, 301);
    tcp(1, 1301, 5001, PPC_TCP_ACK, 100, 900);
    check("a gap the receiver had too, filled later: a loss of the network's, not of the mirror's", missed() == 0);

    ppc_signals_free(&sg);
    ppc_signals_init(&sg, 64);
    sg.mirror = 1;
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 11);
    tcp(0, 5001, 9201, PPC_TCP_ACK, 0, 900);
    tcp(0, 5001, 19201, PPC_TCP_ACK, 0, 1900);
    check("one direction alone is copied: nothing is said of the other", missed() == 0);

    open_conn(1);
    ppc_signals_blind(&sg); /* HOLD */
    tcp(0, 5001, 3001, PPC_TCP_ACK, 0, 100);
    tcp(0, 5001, 3001, PPC_TCP_ACK, 0, 900);
    tcp(1, 4001, 5001, PPC_TCP_ACK, 100, 1000);
    tcp(0, 5001, 4101, PPC_TCP_ACK, 0, 1001);
    tcp(0, 5001, 4101, PPC_TCP_ACK, 0, 1900);
    check("what passed while the capture was on HOLD is not the mirror's loss", missed() == 0);

    open_conn(0);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 11);
    tcp(0, 5001, 1201, PPC_TCP_ACK, 0, 900);
    check("an ordinary capture counts none of it", missed() == 0);

    ppc_signals_free(&sg);
    ppc_signals_init(&sg, 64);
    sg.mirror = 1;
    tcp(1, 0xffffff00u, 1, PPC_TCP_ACK, 100, 0);
    tcp(0, 1, 0x100u, PPC_TCP_ACK, 0, 1);
    tcp(0, 1, 0x100u, PPC_TCP_ACK, 0, 900);
    check("sequence numbers that wrap", missed() == 1);
    ppc_signals_free(&sg);
}

/* Frames of every length and any bytes, in buffers of exactly that length. */
static void fuzz(double seconds)
{
    clock_t end = clock() + (clock_t)(seconds * CLOCKS_PER_SEC);
    unsigned long n = 0;
    uint64_t t = 0;

    srand(20261225);
    ppc_mirror_init(&mir);
    do {
        uint32_t len = (uint32_t)rand() % 200u;
        uint8_t *b = malloc(len ? len : 1u);
        uint32_t i;

        if (!b) {
            break;
        }
        for (i = 0; i < len; i++) {
            b[i] = (uint8_t)rand();
        }
        if (len > 18 && (n & 3u)) {
            b[0] &= 0xfe;
            b[12] = n & 1u ? 0x08 : n & 4u ? 0x86 : 0x81;
            b[13] = n & 1u ? 0x00 : n & 4u ? 0xdd : 0x00;
            b[14] = n & 1u ? 0x45 : 0x60;
        }
        t += (uint64_t)rand() % 3000000u;
        ppc_mirror_copy(&mir, b, len, n % 97u ? t : (uint64_t)rand() << 33);
        ppc_mirror_copy(&mir, b, len, t);
        free(b);
        n++;
    } while (clock() < end);
    printf("     %lu frames of any bytes\n", n);
    check("frames of any bytes and length: no reading past their end", n > 1000);
}

int main(int argc, char **argv)
{
    copies();
    diagnosis();
    unseen();
    fuzz(argc > 1 ? atof(argv[1]) : 1.0);
    printf("ppc_mirror_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
