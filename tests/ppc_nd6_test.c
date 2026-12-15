/*
 * Host tests for IPv6's infrastructure messages (core/pocketpcap/ppc_nd6.h,
 * PORT): router advertisements with every option PORT reads, neighbor
 * solicitations and advertisements, DHCPv6 client, server and relay
 * messages; what stops a walk (an option of length 0, one past the end);
 * every cut on the heap; and the rows and inspector fields built on them.
 *
 * Documentation values only (tests/ppc_portframes.h).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_dissect.h"
#include "pocketpcap/ppc_format.h"
#include "pocketpcap/ppc_nd6.h"
#include "ppc_portframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static struct fb F;

static uint32_t decode(const uint8_t *b, uint32_t n, struct ppc_record *r)
{
    struct ppc_frame f = { b, n, n, 0, PPC_PKT_UNKNOWN };

    return ppc_decode(&f, r);
}

static void row(struct ppc_row_text *t)
{
    struct ppc_record r;

    decode(F.b, F.n, &r);
    ppc_format_row(&r, F.b, F.n, t);
}

static int row_is(const char *want)
{
    struct ppc_row_text t;

    row(&t);
    if (strcmp(t.info, want) != 0) {
        printf("     row \"%s\", want \"%s\"\n", t.info, want);
        return 0;
    }
    return 1;
}

static int ip6_is(const uint8_t *a, unsigned net, unsigned id)
{
    uint8_t w[16];

    pf_gua6(w, net, id);
    return memcmp(a, w, 16) == 0;
}

/* ---- the inspector ----------------------------------------------------------------------- */

static struct ppc_ds_item items[PPC_DS_ITEMS];
static int nitems;
static int bad;
static uint32_t walk_n;

static int clean(const char *s, size_t cap)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;

    while (i < cap && p[i]) {
        if (p[i] == 0xc2 && i + 1 < cap && p[i + 1] == 0xb7) {
            i += 2;
        } else if (p[i] == 0xe2 && i + 2 < cap && p[i + 1] == 0x86 && p[i + 2] == 0x92) {
            i += 3;
        } else if (p[i] < 0x20 || p[i] >= 0x7f) {
            return 0;
        } else {
            i++;
        }
    }
    return i < cap;
}

static void on_item(void *ctx, const struct ppc_ds_item *it)
{
    (void)ctx;
    if (!clean(it->name, sizeof(it->name)) || !clean(it->text, sizeof(it->text)) ||
        !clean(it->filter, sizeof(it->filter)) ||
        (it->off >= 0 && ((uint32_t)it->off > walk_n || it->len > walk_n - (uint32_t)it->off))) {
        bad++;
    }
    if (nitems < PPC_DS_ITEMS) {
        items[nitems++] = *it;
    }
}

static void dissect(const uint8_t *b, uint32_t n)
{
    struct ppc_record r;

    decode(b, n, &r);
    nitems = 0;
    bad = 0;
    walk_n = n;
    ppc_dissect(&r, b, n, on_item, NULL);
}

/* The k-th field of that name (0: the first). */
static const struct ppc_ds_item *field_k(const char *name, int k)
{
    int i;

    for (i = 0; i < nitems; i++) {
        if (items[i].kind == PPC_DS_FIELD && strcmp(items[i].name, name) == 0 && k-- == 0) {
            return &items[i];
        }
    }
    return NULL;
}

static int is_k(const char *name, int k, const char *text)
{
    const struct ppc_ds_item *it = field_k(name, k);

    if (!it || strcmp(it->text, text) != 0) {
        printf("     %s[%d]: \"%s\", want \"%s\"\n", name, k, it ? it->text : "(none)", text);
        return 0;
    }
    return 1;
}

static int is(const char *name, const char *text)
{
    return is_k(name, 0, text);
}

/* Every cut of the frame on the heap, through the parsers, the decoder, the
 * row and the inspector. */
static int all_cuts(int (*parse)(const uint8_t *, uint32_t, uint32_t))
{
    int ok = 1;
    uint32_t cut;

    for (cut = 0; cut <= F.n; cut++) {
        uint8_t *h = malloc(cut ? cut : 1);
        struct ppc_record r;
        struct ppc_row_text t;
        uint32_t pay;

        memcpy(h, F.b, cut);
        pay = decode(h, cut, &r);
        ok &= pay <= cut && parse(h, cut, pay) == 0;
        ppc_format_row(&r, h, cut, &t);
        ok &= clean(t.info, sizeof(t.info));
        nitems = 0;
        bad = 0;
        walk_n = cut;
        ppc_dissect(&r, h, cut, on_item, NULL);
        ok &= bad == 0;
        free(h);
    }
    return ok;
}

static int nd_any(const uint8_t *h, uint32_t n, uint32_t pay)
{
    struct ppc_ra ra;
    struct ppc_nsna x;

    if (pay <= n) {
        ppc_ra_parse(h + pay, n - pay, &ra);
        ppc_nsna_parse(h + pay, n - pay, &x);
        if (ra.prefixes_n > PPC_RA_PREFIXES || ra.dns_n > PPC_RA_DNS) {
            return -1;
        }
    }
    return 0;
}

static int d6_any(const uint8_t *h, uint32_t n, uint32_t pay)
{
    struct ppc_dhcp6 m;

    if (pay <= n) {
        ppc_dhcp6_parse(h + pay, n - pay, &m);
        if (m.addrs_n > PPC_D6_ADDRS || m.dns_n > PPC_D6_DNS) {
            return -1;
        }
    }
    return 0;
}

/* ---- router advertisements --------------------------------------------------------------- */

static uint32_t ra_full(void)
{
    uint8_t src[16];
    uint8_t p[16];
    uint32_t ip;
    uint32_t icmp;

    pf_ll6(src, 1);
    ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 1, src, PF_ALLNODES, 255, 0);
    icmp = F.n;
    pf_ra_fixed(&F, PPC_RA_M | PPC_RA_O | 0x08, 1800); /* managed, other, high preference */
    pf_opt_ll(&F, 1, 1);
    pf_gua6(p, 1, 0);
    pf_opt_prefix(&F, p, 64, PPC_PFX_L | PPC_PFX_A, 2592000, 604800);
    pf_gua6(p, 2, 0);
    pf_opt_prefix(&F, p, 64, PPC_PFX_A, 0xffffffffu, 0xffffffffu);
    pf_opt_mtu(&F, 1500);
    /* RDNSS: lifetime 1800, two servers */
    fb_u8(&F, 25);
    fb_u8(&F, 5);
    fb_u16(&F, 0);
    fb_u32(&F, 1800);
    pf_gua6(p, 0, 0x53);
    fb_put(&F, p, 16);
    pf_gua6(p, 0, 0x54);
    fb_put(&F, p, 16);
    /* DNSSL: example.net */
    fb_u8(&F, 31);
    fb_u8(&F, 3);
    fb_u16(&F, 0);
    fb_u32(&F, 1800);
    fb_dns_name(&F, "example.net");
    fb_zero(&F, 3);
    /* route information: 2001:db8:100::/48 */
    fb_u8(&F, 24);
    fb_u8(&F, 2);
    fb_u8(&F, 48);
    fb_u8(&F, 0);
    fb_u32(&F, 3600);
    fb_put(&F, "\x20\x01\x0d\xb8\x01\x00\x00\x00", 8);
    pf_icmp6_end(&F, ip);
    return icmp;
}

static void test_ra(void)
{
    struct ppc_ra ra;
    uint32_t icmp = ra_full();
    uint8_t *h = malloc(F.n - icmp);
    uint8_t p[16];
    uint32_t ip;
    int i;

    memcpy(h, F.b + icmp, F.n - icmp);
    check("a router's RA parses whole", ppc_ra_parse(h, F.n - icmp, &ra) == 0 && ra.flags == 0);
    check("hop limit, M, O, high preference, lifetime, timers",
          ra.hop_limit == 64 && ra.raflags == (PPC_RA_M | PPC_RA_O | 0x08) && (ra.raflags & PPC_RA_PRF_MASK) == 0x08 &&
              ra.lifetime_s == 1800 && ra.reachable_ms == 30000 && ra.retrans_ms == 1000);
    check("its link-layer address", ra.has_sll && ra.sll[0] == 0 && ra.sll[2] == 0x5e && ra.sll[5] == 1);
    check("two prefixes with their flags and lifetimes",
          ra.prefixes_n == 2 && ra.prefix[0].len == 64 && ra.prefix[0].pflags == (PPC_PFX_L | PPC_PFX_A) &&
              ra.prefix[0].valid_s == 2592000 && ra.prefix[0].preferred_s == 604800 && ip6_is(ra.prefix[0].prefix, 1, 0) &&
              ra.prefix[1].pflags == PPC_PFX_A && ra.prefix[1].valid_s == 0xffffffffu && ip6_is(ra.prefix[1].prefix, 2, 0));
    check("MTU, two DNS servers and their lifetime, DNSSL, one route",
          ra.mtu == 1500 && ra.dns_n == 2 && ip6_is(ra.dns[0], 0, 0x53) && ip6_is(ra.dns[1], 0, 0x54) &&
              ra.dns_life_s == 1800 && ra.dnssl == 1 && ra.routes == 1);
    free(h);
    check("its row says lifetime, flags, prefixes, MTU and DNS",
          row_is("Router advertisement, lifetime 1800 s, M O, 2 prefixes, MTU 1500, DNS 2001:db8::53"));
    dissect(F.b, F.n);
    check("INSPECT: the RA's fields and each option, at its bytes",
          bad == 0 && is("CUR HOP LIMIT", "64") && is("FLAGS", "managed, other \xc2\xb7 preference high") &&
              is("ROUTER LIFETIME", "1800 s") && is("REACHABLE TIME", "30000 ms") && is("RETRANS TIMER", "1000 ms") &&
              is("SOURCE LINK-LAYER", "00:00:5e:00:53:01") &&
              is_k("PREFIX", 0, "2001:db8:1::/64 \xc2\xb7 on-link \xc2\xb7 autonomous \xc2\xb7 valid 2592000 s "
                                "\xc2\xb7 preferred 604800 s") &&
              is_k("PREFIX", 1, "2001:db8:2::/64 \xc2\xb7 autonomous \xc2\xb7 valid infinite \xc2\xb7 preferred infinite") &&
              is("MTU", "1500") && is("RDNSS", "2001:db8::53 and more \xc2\xb7 lifetime 1800 s") &&
              is("DNSSL", "example.net") && is("ROUTE", "2001:db8:100::/48 \xc2\xb7 lifetime 3600 s") &&
              field_k("SOURCE LINK-LAYER", 0)->off == 70 && field_k("SOURCE LINK-LAYER", 0)->len == 8);
    check("every cut of it, on the heap", all_cuts(nd_any));

    /* Five prefixes and four DNS servers: four and three kept, MORE. */
    pf_ll6(p, 2);
    ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 2, p, PF_ALLNODES, 255, 0);
    icmp = F.n;
    pf_ra_fixed(&F, 0, 0);
    for (i = 0; i < 5; i++) {
        pf_gua6(p, 10 + i, 0);
        pf_opt_prefix(&F, p, 64, PPC_PFX_A, 100, 50);
    }
    fb_u8(&F, 25);
    fb_u8(&F, 9);
    fb_u16(&F, 0);
    fb_u32(&F, 60);
    for (i = 0; i < 4; i++) {
        pf_gua6(p, 0, 0x60 + i);
        fb_put(&F, p, 16);
    }
    pf_icmp6_end(&F, ip);
    check("five prefixes and four DNS servers: four and three kept, MORE",
          ppc_ra_parse(F.b + icmp, F.n - icmp, &ra) == 0 && ra.prefixes_n == 4 && ra.dns_n == 3 &&
              ip6_is(ra.dns[2], 0, 0x62) && (ra.flags & PPC_ND_F_MORE) && ip6_is(ra.prefix[3].prefix, 13, 0));
    check("lifetime 0 in the row; the prefixes kept counted",
          row_is("Router advertisement, not a default router, 4 prefixes, DNS 2001:db8::60"));
    /* An option of length 0 stops the walk; one past the end too. */
    pf_ll6(p, 3);
    ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 3, p, PF_ALLNODES, 255, 0);
    icmp = F.n;
    pf_ra_fixed(&F, 0, 600);
    fb_u8(&F, 5);
    fb_u8(&F, 0);
    fb_zero(&F, 6);
    pf_opt_mtu(&F, 1280);
    pf_icmp6_end(&F, ip);
    check("an option of length 0 is BAD and ends the walk",
          ppc_ra_parse(F.b + icmp, F.n - icmp, &ra) == 0 && (ra.flags & PPC_ND_F_BAD) && ra.mtu == 0);
    dissect(F.b, F.n);
    check("INSPECT says so", bad == 0 && is("OPTION", "type 5 \xc2\xb7 length 0, invalid") && !field_k("MTU", 0));
    pf_ll6(p, 3);
    ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 3, p, PF_ALLNODES, 255, 0);
    icmp = F.n;
    pf_ra_fixed(&F, 0, 600);
    pf_opt_mtu(&F, 1280);
    fb_u8(&F, 3);
    fb_u8(&F, 4);
    fb_zero(&F, 10);
    pf_icmp6_end(&F, ip);
    check("an option past the end is TRUNC; what came before stands",
          ppc_ra_parse(F.b + icmp, F.n - icmp, &ra) == 0 && (ra.flags & PPC_ND_F_TRUNC) && ra.mtu == 1280 &&
              ra.prefixes_n == 0);
    pf_ll6(p, 3);
    ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 3, p, PF_ALLNODES, 255, 0);
    icmp = F.n;
    pf_ra_fixed(&F, 0, 600);
    fb_put(&F, "\x03\x02\x40\xc0\x00\x00\x00\x10\x00\x00\x00\x08\x00\x00\x00\x00", 16); /* a prefix of 16 bytes */
    fb_put(&F, "\x05\x02\x00\x00\x00\x00\x05\xdc\x00\x00\x00\x00\x00\x00\x00\x00", 16); /* an MTU of 16 */
    fb_put(&F, "\x19\x02\x00\x00\x00\x00\x00\x3c\x00\x00\x00\x00\x00\x00\x00\x00", 16); /* RDNSS without a whole address */
    pf_icmp6_end(&F, ip);
    check("options of the wrong size are BAD, skipped, the walk goes on",
          ppc_ra_parse(F.b + icmp, F.n - icmp, &ra) == 0 && (ra.flags & PPC_ND_F_BAD) && ra.prefixes_n == 0 &&
              ra.mtu == 0 && ra.dns_n == 0 && !(ra.flags & PPC_ND_F_TRUNC));
    check("the fixed part cut short is refused, read as far as it goes",
          ppc_ra_parse(F.b + icmp, 9, &ra) == -1 && (ra.flags & PPC_ND_F_TRUNC) && ra.lifetime_s == 600 &&
              ra.hop_limit == 64);
    check("another type is BAD", (F.b[icmp] = 133, ppc_ra_parse(F.b + icmp, F.n - icmp, &ra)) == -1 &&
                                     (ra.flags & PPC_ND_F_BAD));
    check("nothing at all", ppc_ra_parse(NULL, 40, &ra) == -1 && ppc_ra_parse(F.b, 0, &ra) == -1);
}

/* ---- neighbor solicitation and advertisement -------------------------------------------- */

static void test_nsna(void)
{
    struct ppc_nsna x;
    uint8_t src[16];
    uint8_t tgt[16];
    uint32_t icmp = 14 + 40;

    pf_gua6(src, 0, 0x10);
    pf_gua6(tgt, 0, 0x20);
    pf_nsna_frame(&F, 135, 0x10, src, tgt, 0x10, 0, 255);
    check("an NS: its target and source link-layer address",
          ppc_nsna_parse(F.b + icmp, F.n - icmp, &x) == 0 && x.type == 135 && ip6_is(x.target, 0, 0x20) && x.has_ll &&
              x.ll[5] == 0x10 && x.flags == 0);
    check("its row", row_is("Neighbor solicitation for 2001:db8::20, from 00:00:5e:00:53:10"));
    dissect(F.b, F.n);
    check("INSPECT: target and option", bad == 0 && is("TARGET", "2001:db8::20") &&
                                           is("SOURCE LINK-LAYER", "00:00:5e:00:53:10"));
    check("every cut of it, on the heap", all_cuts(nd_any));
    pf_nsna_frame(&F, 135, 0x11, PF_UNSPEC, tgt, 0, 0, 255);
    check("a DAD probe from :: says so", row_is("Neighbor solicitation for 2001:db8::20, duplicate address detection"));
    pf_nsna_frame(&F, 136, 0x20, tgt, tgt, 0x20, PPC_NA_R | PPC_NA_S | PPC_NA_O, 255);
    check("an NA: flags R S O and the target's link-layer address",
          ppc_nsna_parse(F.b + icmp, F.n - icmp, &x) == 0 && x.type == 136 &&
              x.naflags == (PPC_NA_R | PPC_NA_S | PPC_NA_O) && x.has_ll && x.ll[5] == 0x20);
    check("its row", row_is("Neighbor advertisement of 2001:db8::20 at 00:00:5e:00:53:20, flags R S O"));
    dissect(F.b, F.n);
    check("INSPECT: flags and option", bad == 0 && is("FLAGS", "router, solicited, override") &&
                                          is("TARGET LINK-LAYER", "00:00:5e:00:53:20"));
    pf_nsna_frame(&F, 136, 0x20, tgt, tgt, 0, 0, 255);
    check("an NA with nothing more reads as before", row_is("Neighbor advertisement of 2001:db8::20"));
    pf_nsna_frame(&F, 136, 0x20, tgt, tgt, 0, PPC_NA_O, 255);
    fb_u8(&F, 1); /* a source link-layer option in an NA: not the one an NA carries */
    fb_u8(&F, 1);
    fb_zero(&F, 6);
    fb_u8(&F, 2);
    fb_u8(&F, 0);
    fb_ip6_end(&F, 14);
    check("an NA keeps the target's option only; a length-0 option is BAD",
          ppc_nsna_parse(F.b + icmp, F.n - icmp, &x) == 0 && !x.has_ll && (x.flags & PPC_ND_F_BAD));
    check("cut before its target: refused", ppc_nsna_parse(F.b + icmp, 23, &x) == -1 && (x.flags & PPC_ND_F_TRUNC) &&
                                                x.type == 136 && x.naflags == PPC_NA_O);
    F.b[icmp] = 137;
    check("a redirect is not parsed here", ppc_nsna_parse(F.b + icmp, F.n - icmp, &x) == -1 && (x.flags & PPC_ND_F_BAD));
}

/* ---- DHCPv6 ------------------------------------------------------------------------------ */

static void test_dhcp6(void)
{
    struct ppc_dhcp6 m;
    uint8_t src[16];
    uint8_t d[30];
    uint32_t ip;
    uint32_t udp;
    uint32_t pay = 14 + 40 + 8;
    int i;

    pf_d6_frame(&F, PPC_D6_SOLICIT, 0x123456, 0x31, 0, 0, 0);
    check("a SOLICIT: transaction id, client DUID, no server",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.msg == 1 && m.xid == 0x123456 && m.client_len == 10 &&
              m.client[1] == 3 && m.client[9] == 0x31 && m.server_len == 0 && m.addrs_n == 0 && m.status == 0xffffu &&
              !m.relayed && m.flags == 0);
    check("its row as before", row_is("Solicit, transaction 0x123456"));
    pf_d6_frame(&F, PPC_D6_ADVERTISE, 0x123456, 0x31, 0x41, 0x100, 1);
    check("an ADVERTISE: server DUID, an IA_NA address, a DNS server",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.msg == 2 && m.server_len == 10 && m.server[9] == 0x41 &&
              m.addrs_n == 1 && ip6_is(m.addr[0], 0, 0x100) && m.dns_n == 1 && ip6_is(m.dns[0], 0, 0x53) &&
              ppc_duid_same(m.client, m.client_len, m.client, m.client_len));
    check("its row names the address and the DNS server",
          row_is("Advertise, transaction 0x123456, address 2001:db8::100, DNS 2001:db8::53"));
    dissect(F.b, F.n);
    check("INSPECT: each option at its bytes",
          bad == 0 && is("CLIENT ID", "DUID-LL \xc2\xb7 00:00:5e:00:53:31") &&
              is("SERVER ID", "DUID-LL \xc2\xb7 00:00:5e:00:53:41") && is("IA_NA", "IAID 0x00000001 \xc2\xb7 T1 3600 s \xc2\xb7 T2 5400 s") &&
              is("IA ADDRESS", "2001:db8::100 \xc2\xb7 valid 7500 s") && is("DNS SERVERS", "2001:db8::53") &&
              field_k("CLIENT ID", 0)->off == (int32_t)pay + 4 && field_k("CLIENT ID", 0)->len == 14);
    check("every cut of it, on the heap", all_cuts(d6_any));

    /* A REPLY with a status, Rapid Commit (length 0, valid), three DNS servers. */
    pf_ll6(src, 0x41);
    udp = pf_d6_begin(&F, 0x41, src, MAC_A, IP6_A, 1, &ip);
    fb_put(&F, "\x07\xab\xcd\xef", 4);
    pf_duid_ll(d, 0x31);
    pf_d6opt(&F, 1, d, 10);
    pf_d6opt(&F, 14, NULL, 0);
    pf_d6opt(&F, 13, "\x00\x02no addresses", 14);
    {
        uint8_t three[48];

        pf_gua6(three, 0, 0x53);
        pf_gua6(three + 16, 0, 0x54);
        pf_gua6(three + 32, 0, 0x55);
        pf_d6opt(&F, 23, three, 48);
    }
    pf_d6_end(&F, ip, udp);
    check("a REPLY: status, Rapid Commit no fault, two of three DNS servers and MORE",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.msg == 7 && m.xid == 0xabcdef && m.status == 2 &&
              m.dns_n == 2 && (m.flags & PPC_ND_F_MORE) && !(m.flags & PPC_ND_F_BAD));
    check("its row names the status", row_is("Reply, transaction 0xabcdef, status NoAddrsAvail, DNS 2001:db8::53"));
    dissect(F.b, F.n);
    check("INSPECT: status text and Rapid Commit", bad == 0 && is("STATUS", "2 \xc2\xb7 no addresses") &&
                                                      is("RAPID COMMIT", "yes"));
    /* A status inside the IA only; a top-level one later wins. */
    pf_ll6(src, 0x41);
    udp = pf_d6_begin(&F, 0x41, src, MAC_A, IP6_A, 1, &ip);
    fb_put(&F, "\x07\x00\x00\x01", 4);
    fb_put(&F, "\x00\x03\x00\x12\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x0d\x00\x02\x00\x04", 22);
    pf_d6_end(&F, ip, udp);
    check("a status inside the IA_NA when there is no other",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.status == 4);
    pf_ll6(src, 0x41);
    udp = pf_d6_begin(&F, 0x41, src, MAC_A, IP6_A, 1, &ip);
    fb_put(&F, "\x07\x00\x00\x01", 4);
    fb_put(&F, "\x00\x03\x00\x12\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x0d\x00\x02\x00\x04", 22);
    fb_put(&F, "\x00\x0d\x00\x02\x00\x00", 6);
    pf_d6_end(&F, ip, udp);
    check("the message's own status wins over the IA's", ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.status == 0);
    /* A DUID longer than kept, BAD options, an option past the end. */
    pf_ll6(src, 0x31);
    udp = pf_d6_begin(&F, 0x31, src, PF_D6_MAC, PF_D6_GROUP, 0, &ip);
    fb_put(&F, "\x01\x00\x00\x02", 4);
    for (i = 0; i < 30; i++) {
        d[i] = (uint8_t)(i + 1);
    }
    d[0] = 0;
    d[1] = 2; /* DUID-EN */
    pf_d6opt(&F, 1, d, 30);
    pf_d6opt(&F, 2, "\x00", 1);
    pf_d6opt(&F, 23, d, 17);
    pf_d6opt(&F, 13, "\x00", 1);
    pf_d6opt(&F, 3, d, 8);
    fb_put(&F, "\x00\x05\x00\x30", 4);
    pf_d6_end(&F, ip, udp);
    check("a 30-byte DUID: its length whole, 20 bytes kept",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.client_len == 30 && m.client[19] == 20);
    check("a server id of one byte, DNS of 17, a status of one, an IA_NA of 8: BAD, none taken",
          (m.flags & PPC_ND_F_BAD) && m.server_len == 0 && m.dns_n == 0 && m.status == 0xffffu && m.addrs_n == 0);
    check("an option past the end: TRUNC", (m.flags & PPC_ND_F_TRUNC) != 0);
    {
        uint8_t other[30];

        memcpy(other, d, 30);
        other[25] ^= 1; /* beyond the 20 kept: the same DUID as far as anyone can tell */
        other[5] ^= 1;
        check("ppc_duid_same: length and the kept bytes",
              ppc_duid_same(m.client, 30, d, 30) && !ppc_duid_same(m.client, 30, other, 30) &&
                  !ppc_duid_same(m.client, 30, d, 29) && !ppc_duid_same(m.client, 0, d, 0) &&
                  !ppc_duid_same(NULL, 10, d, 10));
    }
    check("a message of 3 bytes is refused", ppc_dhcp6_parse(F.b + pay, 3, &m) == -1 && (m.flags & PPC_ND_F_TRUNC) &&
                                                 m.msg == 1);
    check("message type 0 is BAD", (F.b[pay] = 0, ppc_dhcp6_parse(F.b + pay, F.n - pay, &m)) == -1 &&
                                       (m.flags & PPC_ND_F_BAD));

    /* RELAY-FORW carrying a SOLICIT; RELAY-REPL carrying an ADVERTISE. */
    pf_ll6(src, 0x51);
    udp = pf_d6_begin(&F, 0x51, src, PF_D6_MAC, PF_D6_GROUP, 0, &ip);
    fb_u8(&F, PPC_D6_RELAY_FORW);
    fb_u8(&F, 0);
    pf_gua6(src, 7, 1);
    fb_put(&F, src, 16);
    pf_ll6(src, 0x31);
    fb_put(&F, src, 16);
    pf_d6opt(&F, 18, "eth0", 4);
    fb_u16(&F, 9);
    fb_u16(&F, 4 + 14);
    fb_put(&F, "\x01\x11\x22\x33", 4);
    pf_duid_ll(d, 0x31);
    pf_d6opt(&F, 1, d, 10);
    pf_d6_end(&F, ip, udp);
    check("RELAY-FORW: no transaction id, the relayed SOLICIT's client",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.msg == PPC_D6_RELAY_FORW && m.relayed && m.xid == 0 &&
              m.client_len == 10 && m.client[9] == 0x31);
    check("its row", row_is("Relay-forward, hop count 0"));
    dissect(F.b, F.n);
    check("INSPECT: link and peer address, the relay message",
          bad == 0 && is("HOP COUNT", "0") && is("LINK ADDRESS", "2001:db8:7::1") && is("PEER ADDRESS", "fe80::31") &&
              is("RELAY MESSAGE", "Solicit \xc2\xb7 18 bytes"));
    check("every cut of it, on the heap", all_cuts(d6_any));
    /* A relay inside the relay: its own options read, not opened. */
    pf_ll6(src, 0x51);
    udp = pf_d6_begin(&F, 0x51, src, PF_D6_MAC, PF_D6_GROUP, 0, &ip);
    fb_u8(&F, PPC_D6_RELAY_FORW);
    fb_u8(&F, 1);
    fb_zero(&F, 32);
    fb_u16(&F, 9);
    fb_u16(&F, 34 + 14 + 4 + 18);
    fb_u8(&F, PPC_D6_RELAY_FORW);
    fb_u8(&F, 0);
    fb_zero(&F, 32);
    pf_d6opt(&F, 1, d, 10);
    fb_u16(&F, 9);
    fb_u16(&F, 18);
    fb_put(&F, "\x01\x11\x22\x33", 4);
    pf_duid_ll(d, 0x77);
    pf_d6opt(&F, 2, d, 10);
    pf_d6_end(&F, ip, udp);
    check("a relay in a relay: the inner one's options, its relay message not opened",
          ppc_dhcp6_parse(F.b + pay, F.n - pay, &m) == 0 && m.relayed && m.client_len == 10 && m.client[9] == 0x31 &&
              m.server_len == 0);
    check("a relay message cut before its options is refused",
          ppc_dhcp6_parse(F.b + pay, 20, &m) == -1 && (m.flags & PPC_ND_F_TRUNC));
    check("words", strcmp(ppc_dhcp6_word(1), "SOLICIT") == 0 && strcmp(ppc_dhcp6_word(7), "REPLY") == 0 &&
                       strcmp(ppc_dhcp6_word(11), "INFO-REQUEST") == 0 && strcmp(ppc_dhcp6_word(12), "RELAY-FORW") == 0 &&
                       strcmp(ppc_dhcp6_word(13), "RELAY-REPL") == 0 && strcmp(ppc_dhcp6_word(0), "?") == 0 &&
                       strcmp(ppc_dhcp6_word(14), "?") == 0 && strcmp(ppc_dhcp6_word(255), "?") == 0);
}

int main(void)
{
    test_ra();
    test_nsna();
    test_dhcp6();
    printf("ppc_nd6_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
