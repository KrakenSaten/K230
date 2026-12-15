/*
 * FLOW's engine on this host (docs/apps/packetshark/FLOW.md §6): the cost
 * of ppc_flow_frame() per frame over a synthetic mix (TCP, UDP and ICMP,
 * IPv4 and IPv6, one frame in a hundred a DNS answer) with 64, 1,024 and
 * 10,000 conversations going at once and new ones replacing old ones, so
 * the 10,000 case lets flows go all the time; ppc_flow_tick() over a full
 * table; ppc_flow_list() of a full table in every order, a first page and
 * a deep one; the talkers, the services and flowof; and ppc_flow_bytes().
 *
 * These are HOST figures. None of them is a K230 figure: the C908 ran the
 * decoder and the store at about 5 to 8 times the host's cost
 * (PACKETSHARK.md §9.2), and any device figure waits for H-ETH.
 *
 *   ppc_flow_bench [-frames N]
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_flow.h"
#include "ppc_testframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define S 1000000000ull

static uint64_t mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * S + (uint64_t)ts.tv_nsec;
}

static uint64_t rng = 0x9e3779b97f4a7c15ull;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

/* One synthetic conversation (documentation addresses only). */
struct conv {
    uint8_t v6;
    uint8_t l4;
    uint8_t fresh;
    uint8_t a[16];
    uint8_t b[16];
    uint16_t pa;
    uint16_t pb;
};

static void conv_new(struct conv *c, uint32_t serial)
{
    uint32_t k = rnd() % 100u;

    memset(c, 0, sizeof(*c));
    c->v6 = rnd() % 4u == 0;
    c->l4 = k < 60 ? 6 : k < 90 ? 17 : (c->v6 ? 58 : 1);
    c->fresh = 1;
    if (c->v6) {
        static const uint8_t p6[16] = { 0x20, 0x01, 0x0d, 0xb8 };

        memcpy(c->a, p6, 16);
        memcpy(c->b, p6, 16);
        c->a[8] = 1;
        c->a[12] = (uint8_t)(serial >> 8);
        c->a[13] = (uint8_t)serial;
        c->a[15] = (uint8_t)(rnd() % 32u);
        c->b[8] = 2;
        c->b[15] = (uint8_t)(rnd() % 200u);
    } else {
        c->a[0] = 192;
        c->a[1] = 0;
        c->a[2] = 2;
        c->a[3] = (uint8_t)(1u + rnd() % 64u);
        c->b[0] = rnd() & 1u ? 198 : 203;
        c->b[1] = c->b[0] == 198 ? 51 : 0;
        c->b[2] = c->b[0] == 198 ? 100 : 113;
        c->b[3] = (uint8_t)(1u + rnd() % 250u);
    }
    if (c->l4 == 6 || c->l4 == 17) {
        static const uint16_t servers[] = { 443, 80, 53, 22, 8080, 5353, 123, 3389 };

        c->pa = (uint16_t)(32768u + (serial * 7919u + rnd()) % 28000u);
        c->pb = servers[rnd() % (sizeof(servers) / sizeof(servers[0]))];
    }
}

static void conv_record(struct ppc_record *r, struct conv *c, uint64_t t, uint32_t seq)
{
    int back = !c->fresh && (rnd() & 1u);
    unsigned alen = c->v6 ? 16u : 4u;

    memset(r, 0, sizeof(*r));
    r->rel_ns = t;
    r->seq = seq;
    r->wire_len = 60u + rnd() % 1440u;
    r->l3 = c->v6 ? PPC_L3_IPV6 : PPC_L3_IPV4;
    r->l4 = c->l4;
    r->flags = c->v6 ? PPC_F_IPV6 : 0;
    memcpy(r->src, back ? c->b : c->a, alen);
    memcpy(r->dst, back ? c->a : c->b, alen);
    if (c->l4 == 6 || c->l4 == 17) {
        r->sport = back ? c->pb : c->pa;
        r->dport = back ? c->pa : c->pb;
        r->info = c->l4 == 6 ? PPC_INFO_TCP : PPC_INFO_UDP;
        r->cls = c->l4 == 6 ? PPC_CLASS_TCP : PPC_CLASS_UDP;
    } else {
        r->info = c->l4 == 1 ? PPC_INFO_ICMP : PPC_INFO_ICMP6;
    }
    if (c->l4 == 6) {
        r->tcp_flags = c->fresh ? PPC_TCP_SYN : PPC_TCP_ACK;
    }
    if (back) {
        r->flags |= PPC_F_OUT;
    }
    c->fresh = 0;
}

struct frame {
    struct ppc_record r;
    uint8_t dns; /* the DNS answer's bytes, not the Ethernet stub */
};

static struct fb dns_frame;
static struct ppc_record dns_rec;
static uint32_t dns_pay;
static const uint8_t eth_stub[14] = { 0x02, 0, 0, 0, 0, 0x0b, 0x02, 0, 0, 0, 0, 0x0a, 0x08, 0x00 };

static void make_dns(void)
{
    struct ppc_frame fr;
    static const uint8_t dns_ip[4] = { 192, 0, 2, 53 };
    static const uint8_t cli[4] = { 192, 0, 2, 10 };
    uint32_t ip;
    uint32_t u;

    fb_reset(&dns_frame);
    fb_eth(&dns_frame, MAC_A, MAC_B, 0x0800);
    ip = fb_ip4(&dns_frame, 17, dns_ip, cli, 0, 1);
    u = fb_udp(&dns_frame, 53, 40000);
    fb_dns(&dns_frame, 0x1234, 0x8180, "www.example.net", 1, 1);
    fb_udp4_end(&dns_frame, ip, u);
    fb_pad(&dns_frame);
    fr.data = dns_frame.b;
    fr.cap_len = dns_frame.n;
    fr.wire_len = dns_frame.n;
    fr.ts_ns = 0;
    fr.pkttype = PPC_PKT_UNKNOWN;
    dns_pay = ppc_decode(&fr, &dns_rec);
}

/* N frames over `concurrent` conversations, one in 32 replaced by a new
 * one before it speaks. */
static void make_mix(struct frame *fr, uint32_t n, uint32_t concurrent, uint64_t t0)
{
    struct conv *pool = calloc(concurrent, sizeof(*pool));
    uint32_t serial = 0;
    uint32_t i;

    if (!pool) {
        fprintf(stderr, "ppc_flow_bench: out of memory\n");
        exit(1);
    }
    for (i = 0; i < concurrent; i++) {
        conv_new(&pool[i], serial++);
    }
    for (i = 0; i < n; i++) {
        uint64_t t = t0 + (uint64_t)i * 1000u; /* a frame each microsecond */

        if (i % 100u == 99u) {
            fr[i].r = dns_rec;
            fr[i].r.rel_ns = t;
            fr[i].dns = 1;
            continue;
        }
        {
            struct conv *c = &pool[rnd() % concurrent];

            if (rnd() % 32u == 0) {
                conv_new(c, serial++);
            }
            conv_record(&fr[i].r, c, t, i + 1u);
            fr[i].dns = 0;
        }
    }
    free(pool);
}

static double run_frames(struct ppc_flow *fl, const struct frame *fr, uint32_t n)
{
    uint64_t t0 = mono_ns();
    uint32_t i;

    for (i = 0; i < n; i++) {
        if (fr[i].dns) {
            ppc_flow_frame(fl, &fr[i].r, dns_frame.b, dns_frame.n, dns_pay, i + 1u);
        } else {
            ppc_flow_frame(fl, &fr[i].r, eth_stub, sizeof(eth_stub), 14, i + 1u);
        }
    }
    return (double)(mono_ns() - t0) / n;
}

int main(int argc, char **argv)
{
    static const uint32_t concurrent[] = { 64, 1024, 10000 };
    static const char *const sorts[PPC_FS_COUNT] = { "bytes", "packets", "rate", "recent", "duration", "start" };
    uint32_t nframes = 500000;
    struct frame *fr;
    struct ppc_flow *fl = NULL;
    struct ppc_flow_totals t;
    struct ppc_evt_flow_row rows[PPC_FLOW_WIRE_ROWS];
    struct ppc_evt_flow_talker tk[PPC_FLOW_WIRE_TALKERS];
    struct ppc_evt_flow_svc sv[PPC_SVC_COUNT];
    struct ppc_flow_query q;
    uint64_t last_t = 0;
    uint64_t t0;
    uint32_t total = 0;
    uint64_t sink = 0;
    unsigned c;
    unsigned i;
    int a;

    for (a = 1; a + 1 < argc; a += 2) {
        if (strcmp(argv[a], "-frames") == 0) {
            nframes = (uint32_t)strtoul(argv[a + 1], NULL, 10);
        }
    }
    if (nframes < 1000) {
        nframes = 1000;
    }
    fr = malloc((size_t)nframes * sizeof(*fr));
    if (!fr) {
        fprintf(stderr, "ppc_flow_bench: out of memory\n");
        return 1;
    }
    make_dns();
    printf("PacketShark FLOW engine bench: HOST figures (this machine), NOT a K230 figure.\n");
    printf("The K230's C908 ran decode and store at about 5-8x the host's cost (PACKETSHARK.md 9.2).\n");
    printf("tables: ppc_flow_bytes() = %u bytes (%.2f MiB) of ADR-016 rule 8's 32 MiB\n\n", ppc_flow_bytes(),
           ppc_flow_bytes() / 1048576.0);
    printf("| ppc_flow_frame()       | frames  | ns/frame | flows seen | let go (replaced) | in table | talkers let go |\n");
    printf("|------------------------|---------|----------|------------|-------------------|----------|----------------|\n");
    for (c = 0; c < sizeof(concurrent) / sizeof(concurrent[0]); c++) {
        double ns;

        ppc_flow_free(fl);
        fl = ppc_flow_new();
        if (!fl) {
            fprintf(stderr, "ppc_flow_bench: no tables\n");
            return 1;
        }
        ppc_flow_set_self(fl, MAC_A);
        make_mix(fr, nframes, concurrent[c], S);
        ns = run_frames(fl, fr, nframes);
        last_t = fr[nframes - 1].r.rel_ns;
        ppc_flow_totals(fl, &t);
        printf("| %6u concurrent      | %7u | %8.1f | %10llu | %17llu | %8llu | %14llu |\n", concurrent[c], nframes, ns,
               (unsigned long long)t.flows, (unsigned long long)t.replaced, (unsigned long long)(t.active + t.ended),
               (unsigned long long)t.hosts_replaced);
    }
    /* The table is full now (the 10,000 case). */
    printf("\n| with the table full (%llu flows, %llu talkers) | cost |\n", (unsigned long long)(t.active + t.ended),
           (unsigned long long)t.hosts);
    printf("|---------------------------------------------|------|\n");
    {
        const unsigned reps = 200;

        t0 = mono_ns();
        for (i = 0; i < reps; i++) {
            ppc_flow_tick(fl, last_t + (uint64_t)(i + 1u) * (S / 4u));
        }
        printf("| ppc_flow_tick()                             | %.1f us |\n", (double)(mono_ns() - t0) / reps / 1000.0);
        memset(&q, 0, sizeof(q));
        for (c = 0; c < PPC_FS_COUNT; c++) {
            q.sort = (uint8_t)c;
            q.offset = 0;
            t0 = mono_ns();
            for (i = 0; i < reps; i++) {
                sink += ppc_flow_list(fl, &q, rows, PPC_FLOW_WIRE_ROWS, &total);
            }
            printf("| ppc_flow_list() by %-8s, first 24 rows   | %.1f us |\n", sorts[c],
                   (double)(mono_ns() - t0) / reps / 1000.0);
        }
        q.sort = PPC_FS_BYTES;
        q.offset = total > PPC_FLOW_WIRE_ROWS ? total - PPC_FLOW_WIRE_ROWS : 0;
        t0 = mono_ns();
        for (i = 0; i < reps; i++) {
            sink += ppc_flow_list(fl, &q, rows, PPC_FLOW_WIRE_ROWS, &total);
        }
        printf("| ppc_flow_list() by bytes, the last 24 rows  | %.1f us |\n", (double)(mono_ns() - t0) / reps / 1000.0);
        q.offset = 0;
        q.l4 = 6;
        q.scope = PPC_FSC_OWN;
        t0 = mono_ns();
        for (i = 0; i < reps; i++) {
            sink += ppc_flow_list(fl, &q, rows, PPC_FLOW_WIRE_ROWS, &total);
        }
        printf("| ppc_flow_list() TCP and own, first 24 rows  | %.1f us |\n", (double)(mono_ns() - t0) / reps / 1000.0);
        t0 = mono_ns();
        for (i = 0; i < reps; i++) {
            sink += ppc_flow_talkers(fl, PPC_FS_BYTES, tk, PPC_FLOW_WIRE_TALKERS, &total);
        }
        printf("| ppc_flow_talkers(), 16 rows                 | %.1f us |\n", (double)(mono_ns() - t0) / reps / 1000.0);
        t0 = mono_ns();
        for (i = 0; i < reps; i++) {
            sink += ppc_flow_services(fl, sv, PPC_FLOW_WIRE_SVC, &total);
        }
        printf("| ppc_flow_services(), 16 rows                | %.2f us |\n", (double)(mono_ns() - t0) / reps / 1000.0);
        t0 = mono_ns();
        for (i = 0; i < nframes; i++) {
            sink += ppc_flow_of(fl, &fr[i].r);
        }
        printf("| ppc_flow_of()                               | %.1f ns |\n", (double)(mono_ns() - t0) / nframes);
        t0 = mono_ns();
        for (i = 0; i < reps; i++) {
            ppc_flow_totals(fl, &t);
            sink += t.flows;
        }
        printf("| ppc_flow_totals()                           | %.2f us |\n", (double)(mono_ns() - t0) / reps / 1000.0);
    }
    printf("\n(checksum %llu)\n", (unsigned long long)sink);
    ppc_flow_free(fl);
    free(fr);
    return 0;
}
