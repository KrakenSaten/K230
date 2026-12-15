/*
 * The filter expressions on this host (docs/apps/packetshark/EVIDENCE.md
 * §2): ppc_expr_match() over 65,536 records (PPC_STORE_SUMMARIES, a full
 * store) for 32-term expressions, and the view's refresh with them - one
 * pass over the store, the chips and the expression, with the flow table
 * and the pins as the helper gives them (ppc_view_set()).
 *
 * The records come from the real decoder: TCP, UDP and DNS over IPv4 and
 * IPv6, ARP, VLAN-tagged frames and another ethertype, between a few
 * hundred documentation addresses, a frame every 50 us, findings on some,
 * every IP frame fed to a flow table first.
 *
 * Three expressions (an expression is at most 255 bytes of canonical text,
 * so 32 terms are short ones):
 *   cheap   32 protocol and direction words
 *   flows   12 `flow` terms and 20 words: the dearest 32 terms that fit in
 *           the text (one flow-table probe a record, however many ask)
 *   real    a display filter of addresses, ports, length and time
 * Every term is judged for every record (no short cut), so the cost is the
 * terms' sum whatever the logic.
 *
 * These are HOST figures, never a K230 figure: the C908 ran the decoder and
 * the store at about 5 to 8 times the host's cost (PACKETSHARK.md §9.2).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_expr.h"
#include "pocketpcap/ppc_flow.h"
#include "pocketpcap/ppc_store.h"
#include "pocketpcap/ppc_view.h"
#include "ppc_testframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define S 1000000000ull
#define N PPC_STORE_SUMMARIES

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

static struct fb F;

/* Frame i of the mix, into F. */
static void frame(uint32_t i)
{
    uint8_t a4[4] = { 192, 0, 2, (uint8_t)(1 + rnd() % 200) };
    uint8_t b4[4] = { 198, 51, 100, (uint8_t)(1 + rnd() % 200) };
    uint8_t a6[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, (uint8_t)(rnd() % 100) };
    uint8_t b6[16] = { 0x20, 0x01, 0x0d, 0xb8, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, (uint8_t)(rnd() % 100) };
    uint8_t ma[6] = { 0x02, 0, 0, 0, 0, (uint8_t)(rnd() % 64) };
    uint32_t kind = rnd() % 20u;
    uint32_t ip;
    uint32_t u;

    fb_reset(&F);
    if (kind == 0) {
        fb_eth(&F, MAC_BCAST, ma, 0x0806);
        fb_u16(&F, 1);
        fb_u16(&F, 0x0800);
        fb_u8(&F, 6);
        fb_u8(&F, 4);
        fb_u16(&F, 1);
        fb_put(&F, ma, 6);
        fb_put(&F, a4, 4);
        fb_zero(&F, 6);
        fb_put(&F, b4, 4);
    } else if (kind == 1) {
        fb_eth(&F, MAC_BCAST, ma, 0x88b5);
        fb_zero(&F, 46);
    } else if (kind < 5) {
        fb_eth(&F, MAC_B, ma, 0x86dd);
        ip = fb_ip6(&F, kind == 2 ? 17 : 6, a6, b6);
        if (kind == 2) {
            u = fb_udp(&F, 40000 + i % 1000, 443);
            fb_zero(&F, rnd() % 1200);
            fb_udp_end(&F, u);
        } else {
            fb_tcp(&F, 40000 + i % 1000, 443, i, 0, PPC_TCP_ACK);
            fb_zero(&F, rnd() % 1400);
        }
        fb_ip6_end(&F, ip);
    } else {
        if (kind == 5) {
            fb_eth(&F, MAC_B, ma, 0x8100);
            fb_vlan(&F, 1 + rnd() % 10, 0x0800);
        } else {
            fb_eth(&F, MAC_B, ma, 0x0800);
        }
        ip = fb_ip4(&F, kind < 9 ? 17 : 6, a4, b4, 0, 1);
        if (kind < 9) {
            u = fb_udp(&F, 30000 + i % 2000, kind < 7 ? 53 : 123);
            fb_zero(&F, 20 + rnd() % 200);
            fb_udp_end(&F, u);
        } else {
            fb_tcp(&F, 30000 + i % 2000, kind < 15 ? 443 : 80, i, 0, PPC_TCP_ACK);
            fb_zero(&F, rnd() % 1400);
        }
        fb_ip4_end(&F, ip);
    }
    fb_pad(&F);
}

static const char *const cheap =
    "tcp or udp or ip or ip6 or arp or dns or ntp or in or out or stp or cdp or dhcp or mdns or icmp or lldp or "
    "other or eapol or icmp6 or dhcp6 or pinned or finding or tcp or udp or ip or ip6 or arp or dns or ntp or in or "
    "out or stp or cdp";
static const char *const flows =
    "flow 1 or flow 2 or flow 3 or flow 4 or flow 5 or flow 6 or flow 7 or flow 8 or flow 9 or flow 10 or flow 11 or "
    "flow 12 or in or ip or in or ip or in or ip or in or ip or in or ip or in or ip or in or ip or in or ip or in or "
    "ip or in or ip";
static const char *const real =
    "(src host 192.0.2.10 or net 198.51.100.0/24 or net 2001:db8::/32) and (port 53 or port 443 or portrange 1-1023) "
    "and not arp and len > 60 and len < 1500 and time 0-3600 and not finding rst and not vlan 7";

int main(void)
{
    static struct ppc_store st;
    static struct ppc_view v;
    struct ppc_flow *fl = ppc_flow_new();
    const char *const texts[] = { cheap, flows, real };
    const char *const names[] = { "cheap (32 words)", "flows (12 flow + 20)", "real (12 terms)" };
    uint64_t sink = 0;
    uint32_t i;
    unsigned k;

    if (!fl || ppc_store_init(&st, N, PPC_STORE_RING_BYTES) != 0 || ppc_view_init(&v, N) != 0) {
        fprintf(stderr, "ppc_expr_bench: out of memory\n");
        return 1;
    }
    for (i = 0; i < N; i++) {
        struct ppc_frame f;
        struct ppc_record r;
        uint32_t pay;

        frame(i);
        f.data = F.b;
        f.cap_len = F.n;
        f.wire_len = F.n;
        f.ts_ns = 0;
        f.pkttype = (uint8_t)(i % 3u == 0 ? PPC_PKT_OUTGOING : PPC_PKT_HOST);
        pay = ppc_decode(&f, &r);
        r.rel_ns = (uint64_t)i * 50000u;
        r.signal = (uint16_t)(i % 97u == 0 ? PPC_SIG_RETRANS : i % 89u == 0 ? PPC_SIG_RST : 0u);
        ppc_flow_frame(fl, &r, F.b, F.n, pay, st.last_seq + 1u);
        ppc_store_add(&st, &r, F.b, ppc_store_len(&r, pay, F.n, PPC_KEEP_HEADERS));
    }
    for (i = 1; i <= 8; i++) {
        ppc_store_pin(&st, i * 4096u);
    }
    v.ctx.flow = fl;
    printf("PacketShark filter expressions bench: HOST figures (this machine), NOT a K230 figure.\n");
    printf("The K230's C908 ran decode and store at about 5-8x the host's cost (PACKETSHARK.md 9.2).\n");
    printf("store: %u records of %zu bytes held (%.2f MiB of summaries), flow table %u bytes\n\n", ppc_store_count(&st),
           sizeof(struct ppc_record), (double)N * sizeof(struct ppc_record) / 1048576.0, ppc_flow_bytes());
    printf("| expression            | terms | ops | ppc_expr_match ns/record | 65,536 records | view refresh (ppc_view_set) | in view |\n");
    printf("|-----------------------|-------|-----|--------------------------|----------------|-----------------------------|---------|\n");
    for (k = 0; k < sizeof(texts) / sizeof(texts[0]); k++) {
        struct ppc_filter f;
        struct ppc_expr_ctx cx;
        char why[64];
        uint32_t pos = 0;
        uint64_t best = UINT64_MAX;
        uint64_t best_view = UINT64_MAX;
        unsigned rep;

        memset(&f, 0, sizeof(f));
        f.classes = PPC_CLASSES_ALL;
        if (ppc_expr_compile(texts[k], &f.expr, &pos, why, sizeof(why)) != 0) {
            fprintf(stderr, "ppc_expr_bench: %s refused at %u: %s\n", names[k], (unsigned)pos, why);
            return 1;
        }
        memset(&cx, 0, sizeof(cx));
        cx.flow = fl;
        for (rep = 0; rep < 5; rep++) {
            uint64_t t0 = mono_ns();

            for (i = st.first_seq; i <= st.last_seq; i++) {
                const struct ppc_record *r = ppc_store_get(&st, i);

                sink += (uint64_t)ppc_expr_match(&f.expr, r, 0, &cx);
            }
            t0 = mono_ns() - t0;
            best = t0 < best ? t0 : best;
            t0 = mono_ns();
            ppc_view_set(&v, &st, k + 1u, PPC_SORT_TIME, &f);
            t0 = mono_ns() - t0;
            best_view = t0 < best_view ? t0 : best_view;
            sink += ppc_view_count(&v);
        }
        printf("| %-21s | %5u | %3u | %24.1f | %11.2f ms | %24.2f ms | %7u |\n", names[k], (unsigned)f.expr.nterms,
               (unsigned)f.expr.nops, (double)best / N, (double)best / 1e6, (double)best_view / 1e6, ppc_view_count(&v));
    }
    {
        struct ppc_filter f;
        uint64_t best = UINT64_MAX;
        unsigned rep;

        memset(&f, 0, sizeof(f));
        f.classes = PPC_CLASSES_ALL;
        for (rep = 0; rep < 5; rep++) {
            uint64_t t0 = mono_ns();

            ppc_view_set(&v, &st, 9, PPC_SORT_TIME, &f);
            t0 = mono_ns() - t0;
            best = t0 < best ? t0 : best;
        }
        printf("| %-21s | %5u | %3u | %24s | %14s | %24.2f ms | %7u |\n", "none (the chips only)", 0u, 0u, "-", "-",
               (double)best / 1e6, ppc_view_count(&v));
    }
    printf("\nbest of 5 runs each; (checksum %llu)\n", (unsigned long long)sink);
    ppc_view_free(&v);
    ppc_store_free(&st);
    ppc_flow_free(fl);
    return 0;
}
