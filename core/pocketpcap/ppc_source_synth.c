/*
 * pocketpcap synthetic source: a deterministic traffic generator at a chosen
 * rate, for the benchmark, the simulator and the UI and lifecycle tests. It
 * never touches a network: frames are built in memory.
 *
 * Every address is a documentation address (192.0.2.0/24, 198.51.100.0/24,
 * 2001:db8::/32) or a locally administered MAC (02:...), and every name is
 * under example.net, so nothing it produces can be mistaken for real traffic.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "ppc_source.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define TICK_NS 10000000L
#define SYNTH_PPS_MAX 1000000u

struct synth_src {
    int fd;
    uint32_t pps;
    uint32_t seed;
    uint64_t crash_after;  /* 0: never */
    uint64_t step_after;   /* 0: never */
    int64_t step_ns;
    uint64_t burst_n;      /* burst=<n>,<ms>: n frames more, all due at once */
    uint64_t burst_ms;     /* that long after the start, stamped then */
    uint64_t burst_made;
    uint64_t start_mono;
    uint64_t start_wall;
    uint64_t made;
    int air;               /* synthair: radiotap 802.11 frames (protocol 8) */
    uint8_t buf[1600];
};

static uint64_t clock_ns(clockid_t id)
{
    struct timespec t;

    clock_gettime(id, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

/* ---- frames ----------------------------------------------------------------------- */

static const uint8_t mac_self[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x01 };
static const uint8_t mac_peer[6] = { 0x02, 0x00, 0x5e, 0x10, 0x00, 0x02 };
static const uint8_t mac_bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const uint8_t mac_lldp[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e };
static const uint8_t mac_v6mc[6] = { 0x33, 0x33, 0xff, 0x00, 0x00, 0x02 };

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t eth(uint8_t *b, const uint8_t *dst, const uint8_t *src, uint16_t et)
{
    memcpy(b, dst, 6);
    memcpy(b + 6, src, 6);
    put16(b + 12, et);
    return 14;
}

static uint32_t ip4(uint8_t *b, uint8_t proto, uint32_t l4len, uint8_t s, uint8_t d, int out)
{
    memset(b, 0, 20);
    b[0] = 0x45;
    put16(b + 2, 20 + l4len);
    b[8] = 64;
    b[9] = proto;
    b[12] = 192;
    b[14] = 2;
    b[15] = out ? s : d;
    b[16] = 192;
    b[18] = 2;
    b[19] = out ? d : s;
    return 20;
}

static uint32_t udp(uint8_t *b, uint16_t sp, uint16_t dp, uint32_t paylen)
{
    put16(b, sp);
    put16(b + 2, dp);
    put16(b + 4, 8 + paylen);
    put16(b + 6, 0);
    return 8;
}

/* example.net, www.example.net or api.example.net, type A. */
static uint32_t dns(uint8_t *b, uint16_t id, int response, unsigned which)
{
    static const char *const names[] = { "\3www\7example\3net", "\3api\7example\3net",
                                         "\7example\3net" };
    const char *name = names[which % 3];
    uint32_t n = 12;
    size_t nl = strlen(name) + 1;

    memset(b, 0, 12);
    put16(b, id);
    put16(b + 2, response ? 0x8180 : 0x0100);
    put16(b + 4, 1);
    put16(b + 6, response ? 1 : 0);
    memcpy(b + n, name, nl);
    n += (uint32_t)nl;
    put16(b + n, 1);
    put16(b + n + 2, 1);
    n += 4;
    if (response) {
        put16(b + n, 0xc00c);
        put16(b + n + 2, 1);
        put16(b + n + 4, 1);
        put32(b + n + 6, 300);
        put16(b + n + 10, 4);
        b[n + 12] = 198;
        b[n + 13] = 51;
        b[n + 14] = 100;
        b[n + 15] = (uint8_t)(10 + which % 3);
        n += 16;
    }
    return n;
}

static uint32_t mix(uint64_t n, uint32_t seed)
{
    uint64_t x = n * 0x9e3779b97f4a7c15ull + seed;

    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    return (uint32_t)x;
}

/* One TCP segment between 192.0.2.10 and 192.0.2.<peer>. */
static uint32_t tcp_seg(uint8_t *b, int out, uint8_t peer, uint16_t sp, uint16_t dp, uint32_t seq, uint32_t ack,
                        uint8_t flags, uint32_t pay)
{
    uint32_t l = eth(b, out ? mac_peer : mac_self, out ? mac_self : mac_peer, 0x0800);

    l += ip4(b + l, 6, 20 + pay, 10, peer, out);
    put16(b + l, sp);
    put16(b + l + 2, dp);
    put32(b + l + 4, seq);
    put32(b + l + 8, ack);
    b[l + 12] = 0x50;
    b[l + 13] = flags;
    put16(b + l + 14, 65535);
    put32(b + l + 16, 0);
    l += 20;
    memset(b + l, 'x', pay);
    return l + pay;
}

/* About one frame in a hundred is something PacketShark marks as a finding
 * (M7), so the simulator and the tests have every kind to show: a failed
 * lookup, a reset, a segment sent again, an unreachable, and a SYN nobody
 * answers. Returns 0 for the other frames. */
static uint32_t finding_frame(uint64_t n, uint32_t r, uint8_t *b)
{
    uint32_t l;

    if ((r >> 16) % 97u != 0) {
        return 0;
    }
    switch ((r >> 24) % 5u) {
    case 0: {
        /* NXDOMAIN from the resolver: the query's name, no answer. */
        uint8_t m[128];
        uint32_t dl = dns(m, (uint16_t)(n & 0xffffu), 0, r >> 4);

        put16(m + 2, 0x8183);
        l = eth(b, mac_self, mac_peer, 0x0800);
        l += ip4(b + l, 17, 8 + dl, 1, 53, 0);
        l += udp(b + l, 53, 50000 + (r & 255u), dl);
        memcpy(b + l, m, dl);
        return l + dl;
    }
    case 1:
        return tcp_seg(b, 0, 21, 443, (uint16_t)(49200 + (r & 7u)), (uint32_t)n, 0, 0x14, 0);
    case 2:
        /* The same hundred bytes again and again: every one after the
         * first is a retransmission. */
        return tcp_seg(b, 1, 22, 50001, 443, 1000, 1, 0x18, 100);
    case 3:
        /* Destination unreachable (port), quoting nothing more than zeros. */
        l = eth(b, mac_self, mac_peer, 0x0800);
        l += ip4(b + l, 1, 8 + 28, 10, 1, 0);
        memset(b + l, 0, 36);
        b[l] = 3;
        b[l + 1] = 3;
        return l + 36;
    default:
        /* A SYN to a host that never answers; a new port most times. */
        return tcp_seg(b, 1, 99, (uint16_t)(51000 + ((r >> 4) & 1023u)), 443, (uint32_t)(n * 2654435761u), 0, 0x02, 0);
    }
}

/* One DNS message between the client 192.0.2.1:port and the resolver
 * 192.0.2.53, with a response code. */
static uint32_t dns_frame(uint8_t *b, uint16_t id, uint16_t port, int response, unsigned which, unsigned rcode)
{
    uint8_t m[128];
    uint32_t dl = dns(m, id, response, which);
    uint32_t l = eth(b, response ? mac_self : mac_peer, response ? mac_peer : mac_self, 0x0800);

    if (response && rcode) {
        put16(m + 2, 0x8180u | (rcode & 0xfu));
        put16(m + 6, 0); /* no answer */
        dl -= 16;
    }
    l += ip4(b + l, 17, 8 + dl, 1, 53, !response);
    l += udp(b + l, response ? 53 : port, response ? port : 53, dl);
    memcpy(b + l, m, dl);
    return l + dl;
}

/* Transactions (M11.1): in every 32 frames, a DNS query and its answer one
 * to seven frames later, and a TCP handshake to 192.0.2.23:443. Some
 * answers say NXDOMAIN or SERVFAIL, some queries are asked twice, a few
 * are never answered, and some connections are refused. Returns 0 for the
 * other frames. */
static uint32_t transaction_frame(uint64_t n, uint8_t *b)
{
    uint32_t k = (uint32_t)(n / 32u);
    unsigned slot = (unsigned)(n % 32u);
    uint16_t id = (uint16_t)(0x4000u + (k & 0x3fffu));
    uint16_t port = (uint16_t)(33000u + k % 4096u);
    unsigned answer_at = 1u + k % 7u;
    int unanswered = k % 97u == 2u;
    int asked_twice = k % 61u == 7u;
    unsigned rcode = k % 23u == 11u ? 3u : k % 89u == 40u ? 2u : 0u;
    uint16_t cport = (uint16_t)(40000u + k % 8192u);
    uint32_t isn = k * 2654435761u;
    uint32_t sisn = k * 40503u + 7u;
    int refused = k % 31u == 13u;

    if (slot == 0 || (asked_twice && slot == 8)) {
        return dns_frame(b, id, port, 0, k, 0);
    }
    if (!unanswered && ((!asked_twice && slot == answer_at) || (asked_twice && slot == 9))) {
        return dns_frame(b, id, port, 1, k, rcode);
    }
    if (slot == 16) {
        return tcp_seg(b, 1, 23, cport, 443, isn, 0, PPC_TCP_SYN, 0);
    }
    if (slot == 17u + k % 4u) {
        return refused ? tcp_seg(b, 0, 23, 443, cport, 0, isn + 1u, PPC_TCP_RST | PPC_TCP_ACK, 0)
                       : tcp_seg(b, 0, 23, 443, cport, sisn, isn + 1u, PPC_TCP_SYN | PPC_TCP_ACK, 0);
    }
    if (slot == 21 && !refused) {
        return tcp_seg(b, 1, 23, cport, 443, isn + 1u, sisn + 1u, PPC_TCP_ACK, 0);
    }
    return 0;
}

/* ---- the network's own traffic (M12.1) ---------------------------------------------------- */

static void mac_id(uint8_t *m, uint8_t group, uint8_t id)
{
    m[0] = 0x02;
    m[1] = 0x00;
    m[2] = 0x5e;
    m[3] = group;
    m[4] = 0x00;
    m[5] = id;
}

static void ip_last(uint8_t *p, uint8_t last)
{
    p[0] = 192;
    p[1] = 0;
    p[2] = 2;
    p[3] = last;
}

/* An ARP message for IPv4 over Ethernet. spa 0: no sender address (a
 * probe). A request is broadcast, a reply goes to mac_self. */
static uint32_t arp_frame(uint8_t *b, const uint8_t *eth_src, uint16_t op, const uint8_t *sha, uint8_t spa, uint8_t tpa)
{
    uint32_t l = eth(b, op == 1 ? mac_bcast : mac_self, eth_src, 0x0806);

    memset(b + l, 0, 28);
    put16(b + l, 1);
    put16(b + l + 2, 0x0800);
    b[l + 4] = 6;
    b[l + 5] = 4;
    put16(b + l + 6, op);
    memcpy(b + l + 8, sha, 6);
    if (spa) {
        ip_last(b + l + 14, spa);
    }
    ip_last(b + l + 24, tpa);
    return l + 28;
}

/* A DHCP message of one transaction: the client's (types 1 and 3) from the
 * client, broadcast, asking for a broadcast reply; the server's (2, 5, 6)
 * from 192.0.2.<server>. */
static uint32_t dhcp_frame(uint8_t *b, uint8_t type, uint32_t xid, const uint8_t *client, const uint8_t *server_mac,
                           uint8_t server, uint8_t addr, uint8_t name)
{
    int reply = type == 2 || type == 5 || type == 6;
    uint32_t l = eth(b, mac_bcast, reply ? server_mac : client, 0x0800);
    uint32_t ipo = l;
    uint8_t *p;
    uint32_t o = 240;

    l += 20 + 8;
    p = b + l;
    memset(p, 0, 320);
    p[0] = reply ? 2 : 1;
    p[1] = 1;
    p[2] = 6;
    put32(p + 4, xid);
    put16(p + 10, 0x8000);
    if (reply && type != 6) {
        ip_last(p + 16, addr);
    }
    memcpy(p + 28, client, 6);
    put32(p + 236, 0x63825363u);
    p[o++] = 53;
    p[o++] = 1;
    p[o++] = type;
    if (reply || type == 3) {
        p[o++] = 54;
        p[o++] = 4;
        ip_last(p + o, server);
        o += 4;
    }
    if (type == 3) {
        p[o++] = 50;
        p[o++] = 4;
        ip_last(p + o, addr);
        o += 4;
    }
    if (reply && type != 6) {
        p[o++] = 51;
        p[o++] = 4;
        put32(p + o, server == 1 ? 86400u : 600u);
        o += 4;
        p[o++] = 1;
        p[o++] = 4;
        memset(p + o, 0xff, 3);
        p[o + 3] = 0;
        o += 4;
        p[o++] = 3;
        p[o++] = 4;
        ip_last(p + o, server);
        o += 4;
        p[o++] = 6;
        p[o++] = 4;
        ip_last(p + o, server == 1 ? 53 : server);
        o += 4;
    }
    if (!reply) {
        p[o++] = 12;
        p[o++] = 6;
        memcpy(p + o, "desk-", 5);
        p[o + 5] = (uint8_t)('1' + name);
        o += 6;
    }
    p[o++] = 255;
    ip4(b + ipo, 17, 8 + o, 0, 0, 0);
    if (reply) {
        ip_last(b + ipo + 12, server);
    } else {
        memset(b + ipo + 12, 0, 4);
    }
    memset(b + ipo + 16, 0xff, 4);
    udp(b + ipo + 20, reply ? 67 : 68, reply ? 68 : 67, o);
    return l + o;
}

/* The network's own traffic (M12.1), in the last slots of every sixteenth
 * group of 32 frames: a DHCP exchange between one of six clients and the
 * server at 192.0.2.1 (the peer every other frame comes from), or ARP
 * between stations. Now and then a second server offers too, a request is
 * refused or left unanswered, an address is claimed by two stations in
 * turn or defended against a probe, and this device asks for an address
 * nobody holds. Returns 0 for the other frames. */
static uint32_t network_frame(uint64_t n, uint8_t *b)
{
    uint32_t k = (uint32_t)(n / 32u);
    unsigned slot = (unsigned)(n % 32u);
    uint32_t j = k / 16u;
    unsigned v = j % 16u;
    uint8_t m1[6];
    uint8_t m2[6];

    if (slot < 24 || slot > 28) {
        return 0;
    }
    if (k % 16u == 0) {
        uint8_t c = (uint8_t)(j % 6u);
        uint32_t xid = 0x5e200000u + j;
        uint8_t addr = (uint8_t)(100u + c);

        mac_id(m1, 0x20, (uint8_t)(0x10u + c));
        mac_id(m2, 0x10, 0xfd); /* the second server, 192.0.2.254 */
        switch (slot) {
        case 24:
            return dhcp_frame(b, 1, xid, m1, NULL, 0, 0, c);
        case 25:
            return v == 5 ? 0 : dhcp_frame(b, 2, xid, m1, mac_peer, 1, addr, c);
        case 26:
            return v == 13 ? dhcp_frame(b, 2, xid, m1, m2, 254, (uint8_t)(200u + c), c) : 0;
        case 27:
            return v == 5 ? 0 : dhcp_frame(b, 3, xid, m1, NULL, 1, addr, c);
        default:
            return v == 5 ? 0 : dhcp_frame(b, v == 9 ? 6 : 5, xid, m1, mac_peer, 1, addr, c);
        }
    }
    if (k % 16u != 8) {
        return 0;
    }
    /* A station asks for the router, and the router answers it. */
    mac_id(m1, 0x30, (uint8_t)(0x30u + j % 8u));
    if (slot == 24) {
        return arp_frame(b, m1, 1, m1, (uint8_t)(30u + j % 8u), 1);
    }
    if (slot == 25) {
        return arp_frame(b, mac_peer, 2, mac_peer, 1, (uint8_t)(30u + j % 8u));
    }
    switch (v) {
    case 3: /* a station announces itself */
        mac_id(m1, 0x30, 0x40);
        return slot == 26 ? arp_frame(b, m1, 1, m1, 40, 40) : 0;
    case 6: /* two stations claim 192.0.2.77 in turn */
        mac_id(m1, 0x30, slot == 26 ? 0xa1 : 0xa2);
        return slot <= 27 ? arp_frame(b, m1, 1, m1, 77, 1) : 0;
    case 10: /* a probe for 192.0.2.88, and its holder's defence */
        mac_id(m1, 0x30, 0xb1);
        mac_id(m2, 0x30, 0xb2);
        return slot == 26 ? arp_frame(b, m1, 1, m1, 0, 88) : slot == 27 ? arp_frame(b, m2, 2, m2, 88, 88) : 0;
    case 12: /* this device asks three times for an address nobody holds */
        return arp_frame(b, mac_self, 1, mac_self, 10, 250);
    default:
        return 0;
    }
}

uint32_t ppc_synth_frame(uint64_t n, uint32_t seed, uint8_t *b)
{
    uint32_t r = mix(n, seed);
    unsigned kind = r % 16u;
    int out = (r >> 8) & 1u;
    const uint8_t *src = out ? mac_self : mac_peer;
    const uint8_t *dst = out ? mac_peer : mac_self;
    uint32_t len = finding_frame(n, r, b);

    if (len) {
        return len;
    }
    len = transaction_frame(n, b);
    if (len) {
        if (len < 60) {
            memset(b + len, 0, 60 - len);
            len = 60;
        }
        return len;
    }
    len = network_frame(n, b);
    if (len) {
        if (len < 60) {
            memset(b + len, 0, 60 - len);
            len = 60;
        }
        return len;
    }
    /* The random DNS kinds would be answers without their queries: other
     * UDP instead, the transactions above carry DNS. The same of the random
     * DHCP DISCOVER since M12.1: the exchanges above carry DHCP. */
    if (kind == 9 || kind == 10 || kind == 11) {
        kind = 6;
    }
    switch (kind) {
    case 0:
    case 1:
    case 2:
    case 3:
    case 4:
    case 5: {
        /* TCP: a bulk segment, or an ACK. */
        uint32_t pay = (r >> 9) & 1u ? 1460u : 0u;
        uint32_t l = eth(b, dst, src, 0x0800);

        l += ip4(b + l, 6, 20 + pay, 10, 20, out);
        put16(b + l, out ? 49152 + (r & 7u) : 443);
        put16(b + l + 2, out ? 443 : 49152 + (r & 7u));
        put32(b + l + 4, (uint32_t)(n * 1460u));
        put32(b + l + 8, (uint32_t)(n * 7u));
        b[l + 12] = 0x50;
        b[l + 13] = pay ? 0x18 : 0x10;
        put16(b + l + 14, 65535);
        put32(b + l + 16, 0);
        l += 20;
        memset(b + l, 'x', pay);
        len = l + pay;
        break;
    }
    case 6:
    case 7:
    case 8: {
        uint32_t pay = 64u + (r >> 12) % 400u;
        uint32_t l = eth(b, dst, src, 0x0800);

        l += ip4(b + l, 17, 8 + pay, 30, 40, out);
        l += udp(b + l, 40000 + (r & 15u), 4500, pay);
        memset(b + l, 'u', pay);
        len = l + pay;
        break;
    }
    case 9:
    case 10: {
        uint8_t m[128];
        int resp = kind == 10;
        uint32_t dl = dns(m, (uint16_t)(n & 0xffffu), resp, r >> 4);
        uint32_t l = eth(b, resp ? mac_self : mac_peer, resp ? mac_peer : mac_self, 0x0800);

        /* client 192.0.2.1, resolver 192.0.2.53 */
        l += ip4(b + l, 17, 8 + dl, 1, 53, !resp);
        l += udp(b + l, resp ? 53 : 50000 + (r & 255u), resp ? 50000 + (r & 255u) : 53, dl);
        memcpy(b + l, m, dl);
        len = l + dl;
        break;
    }
    case 11: {
        /* DHCP Discover from a client that has no address yet. */
        uint32_t l = eth(b, mac_bcast, mac_peer, 0x0800);
        uint32_t ipo = l;
        uint32_t pay = 240 + 4;

        l += ip4(b + l, 17, 8 + pay, 0, 0, 0);
        memset(b + ipo + 12, 0, 4);
        memset(b + ipo + 16, 0xff, 4);
        l += udp(b + l, 68, 67, pay);
        memset(b + l, 0, pay);
        b[l] = 1;
        b[l + 1] = 1;
        b[l + 2] = 6;
        put32(b + l + 4, 0x5e100000u | (r & 0xffffu));
        memcpy(b + l + 28, mac_peer, 6);
        put32(b + l + 236, 0x63825363u);
        b[l + 240] = 53;
        b[l + 241] = 1;
        b[l + 242] = 1;
        b[l + 243] = 255;
        len = l + pay;
        break;
    }
    case 12: {
        uint32_t l = eth(b, mac_bcast, mac_peer, 0x0806);

        put16(b + l, 1);
        put16(b + l + 2, 0x0800);
        b[l + 4] = 6;
        b[l + 5] = 4;
        put16(b + l + 6, 1);
        /* The router at 192.0.2.1 asks for one of thirty stations. */
        memcpy(b + l + 8, mac_peer, 6);
        b[l + 14] = 192;
        b[l + 15] = 0;
        b[l + 16] = 2;
        b[l + 17] = 1;
        memset(b + l + 18, 0, 6);
        b[l + 24] = 192;
        b[l + 25] = 0;
        b[l + 26] = 2;
        b[l + 27] = (uint8_t)(2 + r % 30u);
        len = l + 28;
        break;
    }
    case 13: {
        uint32_t l = eth(b, dst, src, 0x0800);

        l += ip4(b + l, 1, 8 + 56, 10, 1, out);
        b[l] = out ? 8 : 0;
        b[l + 1] = 0;
        put16(b + l + 2, 0);
        put16(b + l + 4, 0x5e10);
        put16(b + l + 6, (uint16_t)n);
        memset(b + l + 8, 'p', 56);
        len = l + 64;
        break;
    }
    case 14: {
        /* ICMPv6 neighbour solicitation for 2001:db8::2. */
        uint32_t l = eth(b, mac_v6mc, mac_self, 0x86dd);
        uint8_t *ip = b + l;

        memset(ip, 0, 40);
        ip[0] = 0x60;
        put16(ip + 4, 32);
        ip[6] = 58;
        ip[7] = 255;
        ip[8] = 0x20;
        ip[9] = 0x01;
        ip[10] = 0x0d;
        ip[11] = 0xb8;
        ip[23] = 1;
        ip[24] = 0xff;
        ip[25] = 0x02;
        ip[35] = 1;
        ip[36] = 0xff;
        ip[39] = 2;
        l += 40;
        memset(b + l, 0, 32);
        b[l] = 135;
        b[l + 8] = 0x20;
        b[l + 9] = 0x01;
        b[l + 10] = 0x0d;
        b[l + 11] = 0xb8;
        b[l + 23] = 2;
        b[l + 24] = 1;
        b[l + 25] = 1;
        memcpy(b + l + 26, mac_self, 6);
        len = l + 32;
        break;
    }
    default: {
        /* LLDP from a switch: an ethertype the decoder only names. */
        uint32_t l = eth(b, mac_lldp, mac_peer, 0x88cc);

        memset(b + l, 0, 46);
        len = l + 46;
        break;
    }
    }
    if (len < 60) {
        memset(b + len, 0, 60 - len);
        len = 60;
    }
    return len;
}

/* ---- the source -------------------------------------------------------------------- */

static int synth_fd(struct ppc_source *s)
{
    return ((struct synth_src *)s->impl)->fd;
}

static uint64_t synth_wall(struct ppc_source *s)
{
    struct synth_src *g = s->impl;
    uint64_t w = clock_ns(CLOCK_REALTIME);

    if (g->step_after && g->made >= g->step_after) {
        w = (uint64_t)((int64_t)w + g->step_ns);
    }
    return w;
}

static int synth_dispatch(struct ppc_source *s, int max, ppc_frame_fn fn, void *ctx)
{
    struct synth_src *g = s->impl;
    uint64_t tick;
    uint64_t due = (clock_ns(CLOCK_MONOTONIC) - g->start_mono) * g->pps / 1000000000u;
    int n = 0;

    if (read(g->fd, &tick, sizeof(tick)) < 0 && errno != EAGAIN) {
        /* the next tick reads it */
    }
    /* The test asked for a burst: frames that all arrive at one moment, so
     * that the reader falls behind for a little while and recovers. */
    if (g->burst_made < g->burst_n && clock_ns(CLOCK_MONOTONIC) - g->start_mono >= g->burst_ms * 1000000u) {
        while (g->burst_made < g->burst_n && n < max) {
            struct ppc_frame f;

            f.data = g->buf;
            f.cap_len = g->air ? ppc_synth_air_frame(g->burst_made, g->seed + 1u, g->buf)
                               : ppc_synth_frame(g->burst_made, g->seed + 1u, g->buf);
            f.wire_len = f.cap_len;
            f.ts_ns = g->start_wall + g->burst_ms * 1000000u;
            f.pkttype = PPC_PKT_UNKNOWN;
            g->burst_made++;
            fn(ctx, &f);
            n++;
        }
        if (n == max) {
            return n;
        }
    }
    while (g->made < due && n < max) {
        struct ppc_frame f;
        uint64_t ts = g->start_wall + g->made * 1000000000u / g->pps;

        if (g->crash_after && g->made >= g->crash_after) {
            /* The test asked for a crash: a real one, so the helper's crash
             * handler and the shell's view of a signal are both exercised. */
            raise(SIGSEGV);
        }
        if (g->step_after && g->made >= g->step_after) {
            ts = (uint64_t)((int64_t)ts + g->step_ns);
        }
        f.data = g->buf;
        f.cap_len = g->air ? ppc_synth_air_frame(g->made, g->seed, g->buf) : ppc_synth_frame(g->made, g->seed, g->buf);
        f.wire_len = f.cap_len;
        f.ts_ns = ts;
        f.pkttype = PPC_PKT_UNKNOWN;
        if (g->air && f.cap_len > 8 && g->made % 997u == 996u) {
            /* now and then a frame the capture cut short, as a real
             * snapshot length or a damaged radio would */
            f.wire_len = f.cap_len;
            f.cap_len = 30;
        }
        if (!g->air && memcmp(g->buf + 6, mac_self, 6) == 0) {
            f.pkttype = PPC_PKT_OUTGOING;
        }
        g->made++;
        fn(ctx, &f);
        n++;
    }
    return n;
}

static int synth_stats(struct ppc_source *s, uint64_t *kdrop, uint64_t *ifdrop)
{
    (void)s;
    *kdrop = 0;
    *ifdrop = 0;
    return 0;
}

static void synth_close(struct ppc_source *s)
{
    struct synth_src *g = s->impl;

    if (g) {
        if (g->fd >= 0) {
            close(g->fd);
        }
        free(g);
    }
}

static const struct ppc_source_ops synth_ops = {
    .name = "synth",
    .fd = synth_fd,
    .dispatch = synth_dispatch,
    .stats = synth_stats,
    .wall_ns = synth_wall,
    .close = synth_close,
};

/* synth:<pps>[:<seed>][:crash=<n>][:step=<n>,<s>][:burst=<n>,<ms>] */
enum ppc_open_err ppc_source_open_synth(struct ppc_source *s, const char *arg)
{
    char buf[128];
    char *save = NULL;
    char *tok;
    struct synth_src *g;
    struct itimerspec it = { { 0, TICK_NS }, { 0, TICK_NS } };
    int i = 0;

    if (strlen(arg) >= sizeof(buf)) {
        snprintf(s->err, sizeof(s->err), "synth: arguments too long");
        return PPC_OPEN_BADARG;
    }
    g = calloc(1, sizeof(*g));
    if (!g) {
        snprintf(s->err, sizeof(s->err), "out of memory");
        return PPC_OPEN_NOMEM;
    }
    g->fd = -1;
    g->pps = 100;
    g->seed = 1;
    snprintf(buf, sizeof(buf), "%s", arg);
    for (tok = strtok_r(buf, ":", &save); tok; tok = strtok_r(NULL, ":", &save), i++) {
        char *end = NULL;

        if (strncmp(tok, "crash=", 6) == 0) {
            g->crash_after = strtoull(tok + 6, &end, 10);
        } else if (strncmp(tok, "step=", 5) == 0) {
            g->step_after = strtoull(tok + 5, &end, 10);
            if (end && *end == ',') {
                g->step_ns = strtoll(end + 1, &end, 10) * 1000000000LL;
            } else {
                end = tok; /* refused below */
            }
        } else if (strncmp(tok, "burst=", 6) == 0) {
            g->burst_n = strtoull(tok + 6, &end, 10);
            if (end && *end == ',') {
                g->burst_ms = strtoull(end + 1, &end, 10);
            } else {
                end = tok; /* refused below */
            }
        } else if (i == 0) {
            g->pps = (uint32_t)strtoul(tok, &end, 10);
        } else if (i == 1) {
            g->seed = (uint32_t)strtoul(tok, &end, 10);
        } else {
            end = tok;
        }
        if (!end || *end) {
            snprintf(s->err, sizeof(s->err), "synth: cannot read '%s'", tok);
            free(g);
            return PPC_OPEN_BADARG;
        }
    }
    if (g->pps == 0 || g->pps > SYNTH_PPS_MAX) {
        snprintf(s->err, sizeof(s->err), "synth: rate must be 1..%u", SYNTH_PPS_MAX);
        free(g);
        return PPC_OPEN_BADARG;
    }
    g->fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (g->fd < 0) {
        snprintf(s->err, sizeof(s->err), "timer: %s", strerror(errno));
        free(g);
        return PPC_OPEN_OTHER;
    }
    timerfd_settime(g->fd, 0, &it, NULL);
    g->start_mono = clock_ns(CLOCK_MONOTONIC);
    g->start_wall = clock_ns(CLOCK_REALTIME);
    s->ops = &synth_ops;
    s->impl = g;
    s->live = 0;
    s->linktype = 1;
    return PPC_OPEN_OK;
}

/* synthair:<pps>[:<seed>] (protocol 8): the same generator's clock and
 * options, with radiotap 802.11 frames. */
enum ppc_open_err ppc_source_open_synthair(struct ppc_source *s, const char *arg)
{
    enum ppc_open_err e = ppc_source_open_synth(s, arg);

    if (e == PPC_OPEN_OK) {
        ((struct synth_src *)s->impl)->air = 1;
        s->linktype = 127;
    }
    return e;
}

/* ---- the AIR neighbourhood --------------------------------------------------------- */

/* Six access points and twelve stations, all locally administered addresses
 * made up here. Names are ASCII; one network hides its name. */
static const struct {
    uint8_t bssid[6];
    const char *ssid;
    uint8_t chan;
    uint8_t rsn; /* 0 open, 1 WPA2-PSK, 2 WPA3-SAE, 3 WPA2/3, 4 OWE */
    int8_t rssi;
} synth_aps[6] = {
    { { 0x02, 0xd0, 0x0a, 0x00, 0x00, 0x01 }, "DOORS-LAB", 1, 3, -48 },
    { { 0x02, 0xd0, 0x0a, 0x00, 0x00, 0x02 }, "Cafe Guest", 6, 0, -67 },
    { { 0x02, 0xd0, 0x0a, 0x00, 0x00, 0x03 }, "", 11, 1, -74 },
    { { 0x02, 0xd0, 0x0a, 0x00, 0x00, 0x04 }, "DOORS-LAB-5G", 36, 2, -52 },
    { { 0x02, 0xd0, 0x0a, 0x00, 0x00, 0x05 }, "Neighbour", 44, 1, -80 },
    { { 0x02, 0xd0, 0x0a, 0x00, 0x00, 0x06 }, "Library-OWE", 149, 4, -71 },
};

#define SYNTH_STAS 12u

static void synth_sta(unsigned i, uint8_t m[6])
{
    /* even stations: a universal-looking address (globally administered
     * bit clear); odd ones: a randomised one (locally administered) */
    m[0] = (i & 1u) ? 0x9a : 0x00;
    m[1] = 0x1b;
    m[2] = 0x5e;
    m[3] = 0x70;
    m[4] = 0x00;
    m[5] = (uint8_t)(0x10 + i);
}

static uint32_t synth_rand(uint64_t n, uint32_t seed)
{
    uint64_t x = n * 0x9e3779b97f4a7c15ull ^ ((uint64_t)seed << 32 | seed);

    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    return (uint32_t)x;
}

/* radiotap: TSFT, flags (FCS at the end), rate, channel, antenna signal */
static uint32_t synth_rtap(uint8_t *b, uint64_t n, unsigned chan, unsigned rate, int8_t rssi)
{
    unsigned freq = chan <= 14 ? 2407u + 5u * chan : 5000u + 5u * chan;
    uint64_t tsf = n * 1024u;
    int i;

    memset(b, 0, 24);
    b[0] = 0;
    b[2] = 24; /* length */
    b[4] = 0x2f; /* present: bits 0, 1, 2, 3, 5 */
    for (i = 0; i < 8; i++) {
        b[8 + i] = (uint8_t)(tsf >> (8 * i));
    }
    b[16] = 0x10; /* flags: FCS at the end */
    b[17] = (uint8_t)rate;
    b[18] = (uint8_t)freq;
    b[19] = (uint8_t)(freq >> 8);
    b[20] = (uint8_t)(chan <= 14 ? 0xa0 : 0x40); /* 2 GHz + CCK/OFDM, or 5 GHz OFDM, low byte of flags... */
    b[21] = chan <= 14 ? 0x00 : 0x01;
    b[22] = (uint8_t)rssi;
    return 24;
}

static uint32_t put_hdr(uint8_t *f, unsigned type, unsigned sub, unsigned flags, const uint8_t *a1, const uint8_t *a2,
                        const uint8_t *a3, uint16_t seq)
{
    f[0] = (uint8_t)(type << 2 | sub << 4);
    f[1] = (uint8_t)flags;
    f[2] = 0x3a;
    f[3] = 0x01;
    memcpy(f + 4, a1, 6);
    if (!a2) {
        return 10;
    }
    memcpy(f + 10, a2, 6);
    if (!a3) {
        return 16;
    }
    memcpy(f + 16, a3, 6);
    f[22] = (uint8_t)(seq << 4);
    f[23] = (uint8_t)(seq >> 4);
    return 24;
}

static uint32_t put_ies(uint8_t *f, unsigned ap)
{
    uint32_t o = 0;
    size_t l = strlen(synth_aps[ap].ssid);
    static const uint8_t rates[] = { 1, 8, 0x8c, 0x12, 0x98, 0x24, 0xb0, 0x48, 0x60, 0x6c };

    f[o++] = 0;
    f[o++] = (uint8_t)l;
    memcpy(f + o, synth_aps[ap].ssid, l);
    o += (uint32_t)l;
    memcpy(f + o, rates, sizeof(rates));
    o += sizeof(rates);
    f[o++] = 3;
    f[o++] = 1;
    f[o++] = synth_aps[ap].chan;
    if (synth_aps[ap].rsn) {
        /* RSN: version 1, group CCMP, one pairwise CCMP, the AKMs */
        uint8_t akm[2];
        unsigned na = 0;
        unsigned i;

        switch (synth_aps[ap].rsn) {
        case 1:
            akm[na++] = 2;
            break;
        case 2:
            akm[na++] = 8;
            break;
        case 3:
            akm[na++] = 2;
            akm[na++] = 8;
            break;
        default:
            akm[na++] = 18;
            break;
        }
        f[o++] = 48;
        f[o++] = (uint8_t)(2 + 4 + 2 + 4 + 2 + 4 * na + 2);
        f[o++] = 1;
        f[o++] = 0;
        f[o++] = 0x00;
        f[o++] = 0x0f;
        f[o++] = 0xac;
        f[o++] = 4;
        f[o++] = 1;
        f[o++] = 0;
        f[o++] = 0x00;
        f[o++] = 0x0f;
        f[o++] = 0xac;
        f[o++] = 4;
        f[o++] = (uint8_t)na;
        f[o++] = 0;
        for (i = 0; i < na; i++) {
            f[o++] = 0x00;
            f[o++] = 0x0f;
            f[o++] = 0xac;
            f[o++] = akm[i];
        }
        f[o++] = 0;
        f[o++] = 0;
    }
    f[o++] = 45; /* HT capabilities, zeroed */
    f[o++] = 26;
    memset(f + o, 0, 26);
    o += 26;
    return o;
}

uint32_t ppc_synth_air_frame(uint64_t n, uint32_t seed, uint8_t *buf)
{
    static const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    uint32_t r = synth_rand(n, seed);
    unsigned pick = r % 100u;
    unsigned ap = (r >> 8) % 6u;
    unsigned st = (r >> 12) % SYNTH_STAS;
    uint8_t sta[6];
    uint8_t *f;
    uint32_t o;
    uint16_t seq = (uint16_t)(n & 0xfffu);
    int8_t rssi = (int8_t)(synth_aps[ap].rssi - (int)((r >> 20) % 7u));
    unsigned rate = synth_aps[ap].chan <= 14 ? 2 : 12;

    synth_sta(st, sta);
    /* a station belongs to the access point its number picks */
    if (pick >= 40) {
        ap = st % 6u;
        rssi = (int8_t)(synth_aps[ap].rssi - 6 - (int)(st % 9u));
    }
    o = synth_rtap(buf, n, synth_aps[ap].chan, rate, rssi);
    f = buf + o;
    if (pick < 40) {
        /* a beacon */
        uint32_t h = put_hdr(f, 0, 8, 0, bcast, synth_aps[ap].bssid, synth_aps[ap].bssid, seq);

        memset(f + h, 0, 12);
        f[h + 8] = 100; /* interval: 100 TU */
        f[h + 10] = (uint8_t)(0x01 | (synth_aps[ap].rsn ? 0x10 : 0)); /* ESS, privacy */
        h += 12;
        h += put_ies(f + h, ap);
        o += h;
    } else if (pick < 48) {
        /* a probe request: wildcard SSID or a remembered network's name */
        uint32_t h = put_hdr(f, 0, 4, 0, bcast, sta, bcast, seq);
        const char *want = (st % 3u) == 0 ? "HOME-NETWORK" : "";
        size_t l = strlen(want);

        f[h++] = 0;
        f[h++] = (uint8_t)l;
        memcpy(f + h, want, l);
        h += (uint32_t)l;
        o += h;
    } else if (pick < 54) {
        /* a probe response to it */
        uint32_t h = put_hdr(f, 0, 5, 0, sta, synth_aps[ap].bssid, synth_aps[ap].bssid, seq);

        memset(f + h, 0, 12);
        f[h + 8] = 100;
        f[h + 10] = (uint8_t)(0x01 | (synth_aps[ap].rsn ? 0x10 : 0));
        h += 12;
        h += put_ies(f + h, ap);
        o += h;
    } else if (pick < 79) {
        /* protected data, either way (to-DS from the station, from-DS to it) */
        int up = (r >> 24) & 1u;
        uint32_t h = up ? put_hdr(f, 2, 8, 0x41, synth_aps[ap].bssid, sta, bcast, seq)
                        : put_hdr(f, 2, 8, 0x42, sta, synth_aps[ap].bssid, synth_aps[ap].bssid, seq);
        uint32_t body = 64 + (r >> 16) % 900u;

        f[h++] = 0; /* QoS control */
        f[h++] = 0;
        memset(f + h, 0x5a, body);
        h += body;
        o += h;
    } else if (pick < 82) {
        /* QoS null from the station (power save) */
        uint32_t h = put_hdr(f, 2, 12, 0x11, synth_aps[ap].bssid, sta, synth_aps[ap].bssid, seq);

        f[h++] = 0;
        f[h++] = 0;
        o += h;
    } else if (pick < 94) {
        /* control: RTS from the station, CTS and ACK to it, a block ack */
        unsigned k = (r >> 16) % 4u;

        if (k == 0) {
            o += put_hdr(f, 1, 11, 0, synth_aps[ap].bssid, sta, NULL, 0);
        } else if (k == 1) {
            o += put_hdr(f, 1, 12, 0, sta, NULL, NULL, 0);
        } else if (k == 2) {
            o += put_hdr(f, 1, 13, 0, sta, NULL, NULL, 0);
        } else {
            uint32_t h = put_hdr(f, 1, 9, 0, sta, synth_aps[ap].bssid, NULL, 0);

            memset(f + h, 0, 12); /* BA control, starting sequence, bitmap */
            o += h + 12;
        }
    } else if (pick < 97) {
        /* joining: authentication, then association request and response */
        unsigned k = (r >> 16) % 3u;

        if (k == 0) {
            uint32_t h = put_hdr(f, 0, 11, 0, synth_aps[ap].bssid, sta, synth_aps[ap].bssid, seq);

            memset(f + h, 0, 6);
            f[h + 2] = 1; /* transaction 1, status 0 */
            o += h + 6;
        } else if (k == 1) {
            uint32_t h = put_hdr(f, 0, 0, 0, synth_aps[ap].bssid, sta, synth_aps[ap].bssid, seq);

            f[h] = 0x01;
            f[h + 1] = 0;
            f[h + 2] = 10;
            f[h + 3] = 0;
            h += 4;
            h += put_ies(f + h, ap);
            o += h;
        } else {
            uint32_t h = put_hdr(f, 0, 1, 0, sta, synth_aps[ap].bssid, synth_aps[ap].bssid, seq);

            memset(f + h, 0, 6);
            f[h] = 0x01;
            f[h + 4] = 1; /* AID */
            o += h + 6;
        }
    } else if (pick < 98) {
        /* leaving: a deauthentication from the station, reason 3 */
        uint32_t h = put_hdr(f, 0, 12, 0, synth_aps[ap].bssid, sta, synth_aps[ap].bssid, seq);

        f[h++] = 3;
        f[h++] = 0;
        o += h;
    } else {
        /* an action frame (block ack set-up), from the access point */
        uint32_t h = put_hdr(f, 0, 13, 0, sta, synth_aps[ap].bssid, synth_aps[ap].bssid, seq);

        f[h++] = 3; /* block ack category */
        f[h++] = 0;
        memset(f + h, 0, 7);
        h += 7;
        o += h;
    }
    /* the FCS the radiotap flags announce (not checked by anything here) */
    memset(buf + o, 0, 4);
    o += 4;
    return o;
}
