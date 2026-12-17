/*
 * pocketpcap synthetic source: a deterministic traffic generator at a chosen
 * rate, for the benchmark, the simulator and the UI and lifecycle tests. It
 * never touches a network: frames are built in memory.
 *
 * Every address is a documentation address (192.0.2.0/24, 198.51.100.0/24,
 * 203.0.113.0/24, 2001:db8::/32, and the MACs 00:00:5e:00:53:xx of RFC
 * 7042), a locally
 * administered MAC (02:...), an IPv6 link-local address (fe80::/64), or a
 * protocol's own group address, and every name is under example.net, so
 * nothing it produces can be mistaken for real traffic.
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
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define TICK_NS 10000000L
#define SYNTH_PPS_MAX 1000000u
#define OWN_STEP_NS 50000000ull /* what its own clock moves on by, each time it is read */

struct synth_src {
    int fd;
    uint32_t pps;
    uint32_t seed;
    uint64_t crash_after;  /* 0: never */
    uint64_t step_after;   /* 0: never */
    int64_t step_ns;
    uint64_t step_queue;   /* step=<n>,<s>,<q>: the clock steps q frames before the stamps do */
    uint64_t burst_n;      /* burst=<n>,<ms>: n frames more, all due at once */
    uint64_t burst_ms;     /* that long after the start, stamped then */
    uint64_t burst_made;
    uint64_t start_mono;
    uint64_t start_wall;
    uint64_t made;
    int own;               /* its clock is its own (a test's option): */
    uint64_t own_ns;       /* how far it has come since the start */
    int air;               /* synthair: radiotap 802.11 frames (protocol 8) */
    int mirror;            /* FLOW's MIRROR fixture (flow_frame()): Ethernet only */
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

/* ---- PORT: the switch's own protocols and IPv6's infrastructure (protocol 11) -------- */

/* The port this capture is patched into (docs/apps/packetshark/PORT.md):
 * the access switch sw-access-12.example.net, its port Gi1/0/14 ("desk 3.14
 * east", VLAN 20, voice VLAN 30, PoE class 4 with 25.5 W), the root bridge
 * behind it, two IPv6 routers (fe80::1 is the IPv4 router's MAC; fe80::2
 * says M=1 where fe80::1 says M=0), two DHCPv6 servers and their clients,
 * and two stations that claim one IPv6 address. Documentation MACs
 * (00:00:5e:00:53:xx, RFC 7042, and 02:00:5e:...) and addresses only. */
static const uint8_t mac_swport[6] = { 0x00, 0x00, 0x5e, 0x00, 0x53, 0x12 };  /* the port's own MAC: the source */
static const uint8_t mac_chassis[6] = { 0x00, 0x00, 0x5e, 0x00, 0x53, 0x10 }; /* the switch's chassis id */
static const uint8_t mac_root[6] = { 0x00, 0x00, 0x5e, 0x00, 0x53, 0x01 };    /* the root bridge */
static const uint8_t mac_rtr2[6] = { 0x00, 0x00, 0x5e, 0x00, 0x53, 0x02 };    /* the second IPv6 router */
static const uint8_t mac_d6srv[2][6] = { { 0x00, 0x00, 0x5e, 0x00, 0x53, 0x35 }, { 0x00, 0x00, 0x5e, 0x00, 0x53, 0x36 } };
static const uint8_t grp_stp[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 };
static const uint8_t grp_pae[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 };
static const uint8_t grp_cdp[6] = { 0x01, 0x00, 0x0c, 0xcc, 0xcc, 0xcc };
static const uint8_t grp_d6[6] = { 0x33, 0x33, 0x00, 0x01, 0x00, 0x02 };  /* ff02::1:2 */
static const uint8_t grp_all6[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x01 }; /* ff02::1 */

/* fe80::<last> */
static void ip6_ll(uint8_t *a, uint16_t last)
{
    memset(a, 0, 16);
    a[0] = 0xfe;
    a[1] = 0x80;
    put16(a + 14, last);
}

/* fe80:: with the modified EUI-64 of a MAC */
static void ip6_eui(uint8_t *a, const uint8_t *mac)
{
    memset(a, 0, 16);
    a[0] = 0xfe;
    a[1] = 0x80;
    a[8] = (uint8_t)(mac[0] ^ 0x02u);
    a[9] = mac[1];
    a[10] = mac[2];
    a[11] = 0xff;
    a[12] = 0xfe;
    a[13] = mac[3];
    a[14] = mac[4];
    a[15] = mac[5];
}

/* 2001:db8:1::<last> */
static void ip6_db8(uint8_t *a, uint16_t last)
{
    memset(a, 0, 16);
    a[0] = 0x20;
    a[1] = 0x01;
    a[2] = 0x0d;
    a[3] = 0xb8;
    a[5] = 0x01;
    put16(a + 14, last);
}

/* ff02::<last> */
static void ip6_mc(uint8_t *a, uint16_t last)
{
    memset(a, 0, 16);
    a[0] = 0xff;
    a[1] = 0x02;
    put16(a + 14, last);
}

static uint32_t sum16(uint32_t sum, const uint8_t *p, uint32_t n)
{
    uint32_t i;

    for (i = 0; i + 1 < n; i += 2) {
        sum += (uint32_t)p[i] << 8 | p[i + 1];
    }
    if (n & 1u) {
        sum += (uint32_t)p[n - 1] << 8;
    }
    return sum;
}

static uint16_t fold16(uint32_t sum)
{
    while (sum >> 16) {
        sum = (sum & 0xffffu) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

/* An IPv6 header at b and its upper layer of len bytes after it, with the
 * upper layer's checksum (at csum_at within it) over the pseudo-header. */
static uint32_t ip6_wrap(uint8_t *b, const uint8_t *src, const uint8_t *dst, uint8_t nh, uint8_t hops, uint32_t len,
                         uint32_t csum_at)
{
    uint8_t ph[8] = { 0 };
    uint32_t s;

    memset(b, 0, 40);
    b[0] = 0x60;
    put16(b + 4, len);
    b[6] = nh;
    b[7] = hops;
    memcpy(b + 8, src, 16);
    memcpy(b + 24, dst, 16);
    put32(ph, len);
    ph[7] = nh;
    put16(b + 40 + csum_at, 0);
    s = sum16(0, b + 8, 32);
    s = sum16(s, ph, 8);
    s = sum16(s, b + 40, len);
    put16(b + 40 + csum_at, fold16(s));
    return 40 + len;
}

/* An LLDP TLV: 7 bits of type, 9 of length. */
static uint32_t lldp_tlv(uint8_t *p, unsigned type, const void *v, uint32_t len)
{
    put16(p, (uint32_t)type << 9 | len);
    memcpy(p + 2, v, len);
    return 2 + len;
}

/* An organizationally specific LLDP TLV (127): OUI, subtype, data. */
static uint32_t lldp_org(uint8_t *p, uint32_t oui, uint8_t sub, const void *v, uint32_t len)
{
    put16(p, 127u << 9 | (4 + len));
    p[2] = (uint8_t)(oui >> 16);
    p[3] = (uint8_t)(oui >> 8);
    p[4] = (uint8_t)oui;
    p[5] = sub;
    memcpy(p + 6, v, len);
    return 6 + len;
}

/* The switch's LLDPDU (IEEE 802.1AB with the 802.1, 802.3 and LLDP-MED TLVs
 * PORT reads), to the nearest-bridge group. */
static uint32_t lldp_frame(uint8_t *b)
{
    static const char sys_name[] = "sw-access-12.example.net";
    static const char sys_desc[] = "ExampleOS 4.2 access switch (synthetic)";
    static const char port_desc[] = "desk 3.14 east";
    uint32_t l = eth(b, mac_lldp, mac_swport, 0x88cc);
    uint8_t v[32];
    uint32_t pol;

    v[0] = 4; /* chassis id: a MAC */
    memcpy(v + 1, mac_chassis, 6);
    l += lldp_tlv(b + l, 1, v, 7);
    v[0] = 5; /* port id: an interface name */
    memcpy(v + 1, "Gi1/0/14", 8);
    l += lldp_tlv(b + l, 2, v, 9);
    put16(v, 120); /* TTL */
    l += lldp_tlv(b + l, 3, v, 2);
    l += lldp_tlv(b + l, 4, port_desc, sizeof(port_desc) - 1);
    l += lldp_tlv(b + l, 5, sys_name, sizeof(sys_name) - 1);
    l += lldp_tlv(b + l, 6, sys_desc, sizeof(sys_desc) - 1);
    put16(v, 0x0014);     /* bridge and router available */
    put16(v + 2, 0x0004); /* bridge enabled */
    l += lldp_tlv(b + l, 7, v, 4);
    v[0] = 5;             /* management address: length of subtype and address */
    v[1] = 1;             /* IPv4 */
    ip_last(v + 2, 2);    /* 192.0.2.2 */
    v[6] = 2;             /* ifIndex numbering */
    put32(v + 7, 14);
    v[11] = 0;            /* no OID */
    l += lldp_tlv(b + l, 8, v, 12);
    /* IEEE 802.1: the port VLAN id and two VLAN names */
    put16(v, 20);
    l += lldp_org(b + l, 0x0080c2, 1, v, 2);
    put16(v, 20);
    v[2] = 4;
    memcpy(v + 3, "DATA", 4);
    l += lldp_org(b + l, 0x0080c2, 3, v, 7);
    put16(v, 30);
    v[2] = 5;
    memcpy(v + 3, "VOICE", 5);
    l += lldp_org(b + l, 0x0080c2, 3, v, 8);
    /* IEEE 802.3: MAC/PHY (autonegotiation supported and on, 1000BASE-T
     * full duplex), power via MDI (a PSE, class 4, 25.5 W asked for and
     * allocated), the largest frame */
    v[0] = 0x03;
    put16(v + 1, 0x6c01);
    put16(v + 3, 30);
    l += lldp_org(b + l, 0x00120f, 1, v, 5);
    v[0] = 0x0f; /* PSE, MDI power supported, enabled, pairs controllable */
    v[1] = 0x01; /* the signal pairs */
    v[2] = 0x05; /* class 4 */
    v[3] = 0x13; /* type 2 PSE, primary source, low priority */
    put16(v + 4, 255);
    put16(v + 6, 255);
    l += lldp_org(b + l, 0x00120f, 2, v, 8);
    put16(v, 1522);
    l += lldp_org(b + l, 0x00120f, 4, v, 2);
    /* LLDP-MED: capabilities of a network connectivity device, the voice
     * policy (VLAN 30, tagged, priority 5, DSCP 46), extended power */
    put16(v, 0x002f);
    v[2] = 4;
    l += lldp_org(b + l, 0x0012bb, 1, v, 3);
    pol = 1u << 22 | 30u << 9 | 5u << 6 | 46u;
    v[0] = 1; /* voice */
    v[1] = (uint8_t)(pol >> 16);
    v[2] = (uint8_t)(pol >> 8);
    v[3] = (uint8_t)pol;
    l += lldp_org(b + l, 0x0012bb, 2, v, 4);
    v[0] = 0x13; /* PSE, primary source, low priority */
    put16(v + 1, 255);
    l += lldp_org(b + l, 0x0012bb, 4, v, 3);
    put16(b + l, 0); /* end */
    return l + 2;
}

/* A CDP TLV: type, length with its own four bytes, value. */
static uint32_t cdp_tlv(uint8_t *p, uint16_t type, const void *v, uint32_t len)
{
    put16(p, type);
    put16(p + 2, 4 + len);
    memcpy(p + 4, v, len);
    return 4 + len;
}

/* The same switch's CDPv2, over 802.3 LLC/SNAP (OUI 00000c, PID 0x2000):
 * native VLAN 20, voice VLAN 30, full duplex, 25.5 W. */
static uint32_t cdp_frame(uint8_t *b)
{
    static const char dev[] = "sw-access-12.example.net";
    static const char port[] = "GigabitEthernet1/0/14";
    static const char sw[] = "ExampleOS 4.2 (synthetic)";
    static const char plat[] = "Example AS-48";
    static const char vtp[] = "example";
    uint32_t l = eth(b, grp_cdp, mac_swport, 0);
    uint32_t llc = l;
    uint32_t c;
    uint8_t v[16];

    memcpy(b + l, "\xaa\xaa\x03\x00\x00\x0c\x20\x00", 8);
    l += 8;
    c = l;
    b[l] = 2;    /* version */
    b[l + 1] = 180; /* TTL */
    put16(b + l + 2, 0);
    l += 4;
    l += cdp_tlv(b + l, 0x0001, dev, sizeof(dev) - 1);
    put32(v, 1); /* one address: NLPID, IP, 192.0.2.2 */
    v[4] = 1;
    v[5] = 1;
    v[6] = 0xcc;
    put16(v + 7, 4);
    ip_last(v + 9, 2);
    l += cdp_tlv(b + l, 0x0002, v, 13);
    l += cdp_tlv(b + l, 0x0003, port, sizeof(port) - 1);
    put32(v, 0x28); /* switch, IGMP */
    l += cdp_tlv(b + l, 0x0004, v, 4);
    l += cdp_tlv(b + l, 0x0005, sw, sizeof(sw) - 1);
    l += cdp_tlv(b + l, 0x0006, plat, sizeof(plat) - 1);
    l += cdp_tlv(b + l, 0x0009, vtp, sizeof(vtp) - 1);
    put16(v, 20);
    l += cdp_tlv(b + l, 0x000a, v, 2);
    v[0] = 1; /* full duplex */
    l += cdp_tlv(b + l, 0x000b, v, 1);
    v[0] = 1; /* VoIP VLAN reply */
    put16(v + 1, 30);
    l += cdp_tlv(b + l, 0x000e, v, 3);
    put16(v, 25500); /* power, mW */
    l += cdp_tlv(b + l, 0x0010, v, 2);
    put32(v, 1);
    v[4] = 1;
    v[5] = 1;
    v[6] = 0xcc;
    put16(v + 7, 4);
    ip_last(v + 9, 2);
    l += cdp_tlv(b + l, 0x0016, v, 13);
    put16(b + c + 2, fold16(sum16(0, b + c, l - c)));
    put16(b + 12, l - llc); /* 802.3 length */
    return l;
}

/* An RSTP BPDU from the switch: designated, learning and forwarding, root
 * 8000.00:00:5e:00:53:01 at cost 20000 behind it; tc sets topology change. */
static uint32_t bpdu_frame(uint8_t *b, int tc)
{
    uint32_t l = eth(b, grp_stp, mac_swport, 3 + 36);
    uint8_t *p;

    b[l] = 0x42; /* LLC: the spanning tree SAP */
    b[l + 1] = 0x42;
    b[l + 2] = 0x03;
    l += 3;
    p = b + l;
    memset(p, 0, 36);
    p[2] = 2;                           /* version: RSTP */
    p[3] = 0x02;                        /* a RST BPDU */
    p[4] = (uint8_t)(0x3cu | (tc ? 0x01u : 0u)); /* designated, learning, forwarding */
    p[5] = 0x80;                        /* root: priority 32768 */
    memcpy(p + 7, mac_root, 6);
    put32(p + 13, 20000);               /* root path cost */
    p[17] = 0x80;                       /* bridge: priority 32768 */
    memcpy(p + 19, mac_chassis, 6);
    put16(p + 25, 0x800e);              /* port 14, priority 128 */
    put16(p + 27, 1 * 256);             /* message age 1 s */
    put16(p + 29, 20 * 256);            /* max age */
    put16(p + 31, 2 * 256);             /* hello time */
    put16(p + 33, 15 * 256);            /* forward delay */
    p[35] = 0;                          /* version 1 length */
    return l + 36;
}

/* The switch asks for 802.1X: EAP-Request/Identity, no identity data. */
static uint32_t eap_identity_frame(uint8_t *b, uint8_t id)
{
    uint32_t l = eth(b, grp_pae, mac_swport, 0x888e);

    b[l] = 2; /* EAPOL version */
    b[l + 1] = 0; /* EAP packet */
    put16(b + l + 2, 5);
    b[l + 4] = 1; /* Request */
    b[l + 5] = id;
    put16(b + l + 6, 5);
    b[l + 8] = 1; /* Identity */
    return l + 9;
}

/* A Router Advertisement to all nodes. Router 0 (fe80::1): M=0 O=1, the
 * prefix 2001:db8:1::/64, RDNSS 2001:db8:1::53, MTU 1500. Router 1
 * (fe80::2): M=1 O=1 for the same prefix, so the two disagree. */
static uint32_t ra_frame(uint8_t *b, unsigned router)
{
    const uint8_t *mac = router ? mac_rtr2 : mac_peer;
    uint32_t l = eth(b, grp_all6, mac, 0x86dd);
    uint8_t src[16];
    uint8_t dst[16];
    uint8_t *p = b + l + 40;
    uint32_t o = 16;

    ip6_ll(src, (uint16_t)(router ? 2 : 1));
    ip6_mc(dst, 1);
    memset(p, 0, 16);
    p[0] = 134;
    p[4] = 64; /* hop limit */
    p[5] = router ? 0xc0 : 0x40;
    put16(p + 6, 1800); /* router lifetime */
    p[o] = 1; /* source link-layer address */
    p[o + 1] = 1;
    memcpy(p + o + 2, mac, 6);
    o += 8;
    p[o] = 5; /* MTU */
    p[o + 1] = 1;
    put16(p + o + 2, 0);
    put32(p + o + 4, 1500);
    o += 8;
    memset(p + o, 0, 32); /* prefix information */
    p[o] = 3;
    p[o + 1] = 4;
    p[o + 2] = 64;
    p[o + 3] = 0xc0; /* on-link, autonomous */
    put32(p + o + 4, 2592000);
    put32(p + o + 8, 604800);
    ip6_db8(p + o + 16, 0);
    o += 32;
    if (!router) {
        memset(p + o, 0, 24); /* RDNSS */
        p[o] = 25;
        p[o + 1] = 3;
        put32(p + o + 4, 1800);
        ip6_db8(p + o + 8, 0x53);
        o += 24;
    }
    return l + ip6_wrap(b + l, src, dst, 58, 255, o, 2);
}

/* An unsolicited Neighbor Advertisement for 2001:db8:1::77 (override) from
 * one of two stations that both claim it. */
static uint32_t na_frame(uint8_t *b, unsigned which)
{
    uint8_t mac[6];
    uint8_t src[16];
    uint8_t dst[16];
    uint32_t l;
    uint8_t *p;

    mac_id(mac, 0x50, (uint8_t)(0xa1u + which));
    l = eth(b, grp_all6, mac, 0x86dd);
    ip6_db8(src, 0x77);
    ip6_mc(dst, 1);
    p = b + l + 40;
    memset(p, 0, 32);
    p[0] = 136;
    p[4] = 0x20; /* override */
    ip6_db8(p + 8, 0x77);
    p[24] = 2; /* target link-layer address */
    p[25] = 1;
    memcpy(p + 26, mac, 6);
    return l + ip6_wrap(b + l, src, dst, 58, 255, 32, 2);
}

/* A DHCPv6 option. */
static uint32_t d6_opt(uint8_t *p, uint16_t code, const void *v, uint32_t len)
{
    put16(p, code);
    put16(p + 2, len);
    memcpy(p + 4, v, len);
    return 4 + len;
}

/* One message of a DHCPv6 exchange between client c (02:00:5e:40:00:1c,
 * its EUI-64 link-local address, a DUID-LL) and server s (fe80::35 with a
 * DUID-LLT, or fe80::36 with a DUID-LL): SOLICIT and REQUEST to
 * All_DHCP_Relay_Agents_and_Servers, ADVERTISE and REPLY back to the
 * client, offering 2001:db8:1::1xx (or ::2xx from the second server) and
 * the DNS server 2001:db8:1::53 (::54). */
static uint32_t d6_frame(uint8_t *b, uint8_t type, unsigned c, unsigned s, uint32_t xid)
{
    int from_server = type == 2 || type == 7;
    uint8_t cmac[6];
    uint8_t src[16];
    uint8_t dst[16];
    uint8_t v[48];
    uint8_t duid[14];
    uint32_t dlen;
    uint32_t l;
    uint8_t *p;
    uint32_t o = 4;

    mac_id(cmac, 0x40, (uint8_t)(0x10u + c));
    l = eth(b, from_server ? cmac : grp_d6, from_server ? mac_d6srv[s] : cmac, 0x86dd);
    if (from_server) {
        ip6_ll(src, (uint16_t)(0x35u + s));
        ip6_eui(dst, cmac);
    } else {
        ip6_eui(src, cmac);
        ip6_mc(dst, 2);
        dst[13] = 1; /* ff02::1:2 */
    }
    p = b + l + 40 + 8;
    put32(p, xid & 0xffffffu);
    p[0] = type;
    /* the client's DUID-LL */
    put16(v, 3);
    put16(v + 2, 1);
    memcpy(v + 4, cmac, 6);
    o += d6_opt(p + o, 1, v, 10);
    if (type != 1) {
        /* the server's: DUID-LLT for the first, DUID-LL for the second */
        if (s == 0) {
            put16(duid, 1);
            put16(duid + 2, 1);
            put32(duid + 4, 0x2d1e5f00u);
            memcpy(duid + 8, mac_d6srv[0], 6);
            dlen = 14;
        } else {
            put16(duid, 3);
            put16(duid + 2, 1);
            memcpy(duid + 4, mac_d6srv[1], 6);
            dlen = 10;
        }
        o += d6_opt(p + o, 2, duid, dlen);
    }
    if (!from_server) {
        put16(v, 0);
        o += d6_opt(p + o, 8, v, 2); /* elapsed time */
        put16(v, 23);
        o += d6_opt(p + o, 6, v, 2); /* asks for DNS servers */
    }
    /* IA_NA: IAID, T1, T2, and the address in all but a SOLICIT */
    put32(v, c + 1u);
    put32(v + 4, from_server ? 3600u : 0u);
    put32(v + 8, from_server ? 5400u : 0u);
    if (type == 1) {
        o += d6_opt(p + o, 3, v, 12);
    } else {
        put16(v + 12, 5); /* IAADDR */
        put16(v + 14, 24);
        ip6_db8(v + 16, (uint16_t)((s ? 0x200u : 0x100u) + c));
        put32(v + 32, from_server ? 7200u : 0u);
        put32(v + 36, from_server ? 10800u : 0u);
        o += d6_opt(p + o, 3, v, 40);
    }
    if (from_server) {
        ip6_db8(v, (uint16_t)(s ? 0x54 : 0x53));
        o += d6_opt(p + o, 23, v, 16);
    }
    udp(b + l + 40, from_server ? 547 : 546, from_server ? 546 : 547, o);
    return l + ip6_wrap(b + l, src, dst, 17, from_server ? 64 : 1, 8 + o, 6);
}

/* PORT's scenes, in slots the other scenes never use (10..15, 29..31 of
 * each group of 32 frames), so every DNS, TCP, DHCP and ARP scene above
 * keeps its frames and its timing; a finding still wins its frame. At the
 * default 100 frames a second a group is 0.32 s:
 *   slot 31, every 6th group (1.9 s): an RSTP BPDU, every 40th with TC;
 *   slot 30, every 96th group (31 s): LLDP; every 192nd (61 s): CDP;
 *            every 288th (92 s): EAP-Request/Identity;
 *   slot 29, every 32nd group (10 s): an RA from fe80::1; every 320th
 *            (102 s): one from fe80::2 with M=1;
 *   slots 10..13, every 64th group (20 s): a DHCPv6 SOLICIT, ADVERTISE,
 *            REQUEST and REPLY of one of four clients; every 640th, slot
 *            14 adds an ADVERTISE from a second server;
 *   slots 14..15, every 640th group (205 s), offset: two stations claim
 *            2001:db8:1::77 in two NAs.
 * Returns 0 for the other frames. */
static uint32_t port_frame(uint64_t n, uint8_t *b)
{
    uint32_t k = (uint32_t)(n / 32u);
    unsigned slot = (unsigned)(n % 32u);

    switch (slot) {
    case 10:
    case 11:
    case 12:
    case 13:
    case 14:
    case 15:
        if (k % 64u == 20u) {
            unsigned c = (k / 64u) % 4u;
            uint32_t xid = 0x5e0000u + k;

            switch (slot) {
            case 10:
                return d6_frame(b, 1, c, 0, xid);
            case 11:
                return d6_frame(b, 2, c, 0, xid);
            case 12:
                return d6_frame(b, 3, c, 0, xid + 0x10000u);
            case 13:
                return d6_frame(b, 7, c, 0, xid + 0x10000u);
            case 14:
                return k % 640u == 404u ? d6_frame(b, 2, c, 1, xid) : 0;
            default:
                return 0;
            }
        }
        if (k % 640u == 250u && slot >= 14) {
            return na_frame(b, slot - 14u);
        }
        return 0;
    case 29:
        if (k % 32u == 3u) {
            return ra_frame(b, 0);
        }
        return k % 320u == 179u ? ra_frame(b, 1) : 0;
    case 30:
        if (k % 96u == 2u) {
            return lldp_frame(b);
        }
        if (k % 192u == 5u) {
            return cdp_frame(b);
        }
        return k % 288u == 11u ? eap_identity_frame(b, (uint8_t)(k / 288u + 1u)) : 0;
    case 31:
        return k % 6u == 1u ? bpdu_frame(b, (k / 6u) % 40u == 7u) : 0;
    default:
        return 0;
    }
}

/* ---- FLOW: conversations (protocol 12) ------------------------------------------------ */

/* What FLOW shows needs conversations with a shape: a bulk download, a
 * steady stream begun before the capture, an interactive SSH session,
 * short HTTP fetches that end with FIN, connections a server resets or that
 * go quiet, NTP exchanges, a ping, IPv6 over TCP and QUIC, and other
 * stations' broadcast and multicast. They take only frames no scene above
 * takes (the random filler's), in lanes of fixed slots of each group of 32,
 * so every scene above keeps its frames, its slots and its timing:
 *   slots 11..14 (4 a group):   the bulk download;
 *   slots 26..27 (2 a group):   the stream;
 *   slots 22..23 (2 a group):   eight sub-lanes, one a group in turn (k % 8):
 *                               SSH, HTTP, NTP, ping, IPv6 HTTPS, QUIC, the
 *                               resets and silences, and the group traffic.
 * A lane's frame j counts every slot of it, taken or not, so a frame a scene
 * or a finding wins is a frame FLOW never sees (a hole in its sequence
 * numbers), as on a real wire.
 *
 * The servers are documentation addresses reached through the router
 * (mac_peer): 198.51.100.10 and .11 are www and api.example.net, which the
 * DNS transactions name. This device is 192.0.2.10 and 2001:db8:1::10.
 *
 * MIRROR (synth:<pps>:<seed>:mirror, a fixture for the tests: nothing in
 * the app offers it, and nothing is captured live): what a mirror port
 * would deliver. The conversations belong to other stations (192.0.2.31 to
 * .36, 02:00:5e:60:00:xx) but two, SSH and NTP, which stay this device's
 * (now 192.0.2.250 with mac_self); every frame of the scenes above that
 * carries this device's MAC carries the mirrored host's instead
 * (02:00:5e:60:00:10, 192.0.2.10). So nearly every unicast flow is between
 * others, and this device still owns a few. */

static const uint8_t mac_mirrored[6] = { 0x02, 0x00, 0x5e, 0x60, 0x00, 0x10 };

enum { END_FIN = 0, END_RST, END_IDLE };

struct conv {
    uint8_t l4;          /* 6 TCP, 17 UDP, 1 an ICMP echo (ICMPv6 on IPv6) */
    uint8_t v6;          /* 2001:db8:1::<client> to 2001:db8:4::<srv[3]> */
    uint8_t mhost;       /* MIRROR: the client 192.0.2.<mhost>; 0: this device */
    uint8_t mid;         /* the first episode began before the capture */
    uint8_t srv[4];
    uint16_t cport;      /* the client's port of the first episode; the next, +1 */
    uint16_t sport;
    uint8_t up_n;        /* a cycle of data frames: up_n client to server, then */
    uint8_t down_n;      /* down_n back */
    uint16_t first_up;   /* bytes of the first frame up (a request) */
    uint16_t up;         /* bytes of the others up (0: an ACK) */
    uint16_t down;
    uint32_t len;        /* frames of an episode; 0: one that never ends */
    uint32_t period;     /* frames from an episode's start to the next one's */
    uint8_t end[4];      /* how an episode ends, by episode in turn */
};

static const struct conv conv_bulk = { 6, 0, 31, 0, { 198, 51, 100, 80 }, 50000, 443, 1, 3, 320, 0, 1460,
                                       1600, 1792, { END_FIN, END_FIN, END_RST, END_FIN } };
static const struct conv conv_stream = { 6, 0, 32, 1, { 198, 51, 100, 10 }, 49800, 443, 1, 1, 0, 0, 1200,
                                         0, 0, { END_IDLE, END_IDLE, END_IDLE, END_IDLE } };
static const struct conv conv_lane[7] = {
    { 6, 0, 0, 0, { 203, 0, 113, 5 }, 51022, 22, 1, 1, 48, 48, 48, 600, 640, { END_FIN, END_FIN, END_FIN, END_FIN } },
    { 6, 0, 33, 0, { 198, 51, 100, 20 }, 52080, 80, 1, 5, 410, 0, 1460, 24, 64, { END_FIN, END_FIN, END_FIN, END_FIN } },
    { 17, 0, 0, 0, { 203, 0, 113, 123 }, 40123, 123, 1, 1, 48, 48, 48, 2, 32, { END_IDLE, END_IDLE, END_IDLE, END_IDLE } },
    { 1, 0, 34, 0, { 203, 0, 113, 1 }, 0x7e00, 0, 1, 1, 56, 56, 56, 0, 0, { END_IDLE, END_IDLE, END_IDLE, END_IDLE } },
    { 6, 1, 35, 0, { 0, 0, 0, 0x20 }, 53443, 443, 1, 3, 517, 0, 1200, 200, 256, { END_FIN, END_FIN, END_FIN, END_RST } },
    { 17, 1, 35, 0, { 0, 0, 0, 0x20 }, 54443, 443, 1, 1, 1200, 120, 1200, 0, 0, { END_IDLE, END_IDLE, END_IDLE, END_IDLE } },
    { 6, 0, 36, 0, { 198, 51, 100, 11 }, 55443, 8443, 1, 2, 300, 0, 900, 12, 48, { END_RST, END_IDLE, END_RST, END_IDLE } },
};

/* The two ends of a conversation's frames. */
struct ends {
    uint8_t v6;
    uint8_t cmac[6];
    uint8_t smac[6];
    uint8_t cip[16];
    uint8_t sip[16];
};

static void conv_ends(const struct conv *c, int mirror, struct ends *e)
{
    uint8_t host = mirror ? c->mhost : 0;

    memset(e, 0, sizeof(*e));
    e->v6 = c->v6;
    if (host) {
        mac_id(e->cmac, 0x60, host);
    } else {
        memcpy(e->cmac, mac_self, 6);
    }
    memcpy(e->smac, mac_peer, 6); /* the servers are past the router */
    if (c->v6) {
        ip6_db8(e->cip, host ? host : 0x10);
        ip6_db8(e->sip, c->srv[3]);
        e->sip[5] = 0x04; /* 2001:db8:4:: */
    } else {
        ip_last(e->cip, host ? host : mirror ? 250 : 10);
        memcpy(e->sip, c->srv, 4);
    }
}

/* Ethernet and IP around an upper layer of len bytes already at
 * b + 14 + the IP header's size; up: client to server. IPv6 gets its upper
 * layer's checksum at csum_at; IPv4 leaves it 0, as every frame here does. */
static uint32_t conv_wrap(uint8_t *b, const struct ends *e, int up, uint8_t proto, uint32_t len, uint32_t csum_at)
{
    uint32_t l = eth(b, up ? e->smac : e->cmac, up ? e->cmac : e->smac, e->v6 ? 0x86dd : 0x0800);

    if (e->v6) {
        return l + ip6_wrap(b + l, up ? e->cip : e->sip, up ? e->sip : e->cip, proto, 64, len, csum_at);
    }
    memset(b + l, 0, 20);
    b[l] = 0x45;
    put16(b + l + 2, 20 + len);
    b[l + 8] = 64;
    b[l + 9] = proto;
    memcpy(b + l + 12, up ? e->cip : e->sip, 4);
    memcpy(b + l + 16, up ? e->sip : e->cip, 4);
    return l + 20 + len;
}

static uint32_t conv_tcp(uint8_t *b, const struct ends *e, int up, uint16_t cport, uint16_t sport, uint32_t seq,
                         uint32_t ack, uint8_t flags, uint32_t pay)
{
    uint8_t *p = b + 14 + (e->v6 ? 40u : 20u);

    put16(p, up ? cport : sport);
    put16(p + 2, up ? sport : cport);
    put32(p + 4, seq);
    put32(p + 8, ack);
    p[12] = 0x50;
    p[13] = flags;
    put16(p + 14, 65535);
    put32(p + 16, 0);
    memset(p + 20, up ? 'c' : 's', pay);
    return conv_wrap(b, e, up, 6, 20 + pay, 16);
}

/* Data frames before d of a cycle of up_n then down_n, and their bytes. */
static void conv_count(const struct conv *c, uint64_t d, uint64_t *up_bytes, uint64_t *down_bytes)
{
    uint64_t cyc = (uint64_t)c->up_n + c->down_n;
    uint64_t q = d / cyc;
    uint64_t r = d % cyc;
    uint64_t ups = q * c->up_n + (r < c->up_n ? r : c->up_n);
    uint64_t downs = q * c->down_n + (r > c->up_n ? r - c->up_n : 0);

    *up_bytes = ups ? c->first_up + (ups - 1) * c->up : 0;
    *down_bytes = downs * c->down;
}

/* Frame j of a conversation's lane: 0 between its episodes. */
static uint32_t conv_frame(uint8_t *b, const struct conv *c, uint32_t salt, int mirror, uint64_t j)
{
    uint64_t e = c->period ? j / c->period : 0;
    uint64_t i = c->period ? j % c->period : j;
    uint16_t cport = (uint16_t)(c->cport + e % 4096u);
    uint32_t isn_c = mix(e * 977u + salt, 0x5eedu);
    uint32_t isn_s = mix(e * 31u + salt, 0xc0deu);
    struct ends en;

    if (c->len && i >= c->len) {
        return 0;
    }
    conv_ends(c, mirror, &en);
    if (c->l4 == 6) {
        int mid = c->mid && e == 0;
        uint8_t end = c->end[e % 4u];
        uint64_t hs = mid ? 0 : 3;
        uint64_t tail = end == END_FIN ? 3 : end == END_RST ? 1 : 0;
        uint64_t data_n = c->len ? c->len - hs - tail : UINT64_MAX;
        uint64_t ub;
        uint64_t db;
        uint32_t sc;
        uint32_t ss;

        if (i < hs) {
            if (i == 0) {
                return conv_tcp(b, &en, 1, cport, c->sport, isn_c, 0, PPC_TCP_SYN, 0);
            }
            if (i == 1) {
                return conv_tcp(b, &en, 0, cport, c->sport, isn_s, isn_c + 1u, PPC_TCP_SYN | PPC_TCP_ACK, 0);
            }
            return conv_tcp(b, &en, 1, cport, c->sport, isn_c + 1u, isn_s + 1u, PPC_TCP_ACK, 0);
        }
        i -= hs;
        conv_count(c, i < data_n ? i : data_n, &ub, &db);
        sc = isn_c + 1u + (uint32_t)ub;
        ss = isn_s + 1u + (uint32_t)db;
        if (i < data_n) {
            uint64_t r = i % ((uint64_t)c->up_n + c->down_n);
            uint32_t pay = r < c->up_n ? (ub == 0 ? c->first_up : c->up) : c->down;

            if (r < c->up_n) {
                return conv_tcp(b, &en, 1, cport, c->sport, sc, ss, pay ? PPC_TCP_PSH | PPC_TCP_ACK : PPC_TCP_ACK, pay);
            }
            return conv_tcp(b, &en, 0, cport, c->sport, ss, sc, PPC_TCP_PSH | PPC_TCP_ACK, pay);
        }
        i -= data_n;
        if (end == END_RST) {
            return conv_tcp(b, &en, 0, cport, c->sport, ss, sc, PPC_TCP_RST | PPC_TCP_ACK, 0);
        }
        if (i == 0) {
            return conv_tcp(b, &en, 1, cport, c->sport, sc, ss, PPC_TCP_FIN | PPC_TCP_ACK, 0);
        }
        if (i == 1) {
            return conv_tcp(b, &en, 0, cport, c->sport, ss, sc + 1u, PPC_TCP_FIN | PPC_TCP_ACK, 0);
        }
        return conv_tcp(b, &en, 1, cport, c->sport, sc + 1u, ss + 1u, PPC_TCP_ACK, 0);
    }
    {
        uint64_t r = i % ((uint64_t)c->up_n + c->down_n);
        int up = r < c->up_n;
        uint32_t pay = up ? (i == 0 ? c->first_up : c->up) : c->down;
        uint8_t *p = b + 14 + (en.v6 ? 40u : 20u);

        if (c->l4 == 17) {
            udp(p, up ? cport : c->sport, up ? c->sport : cport, pay);
            memset(p + 8, up ? 'q' : 'r', pay);
            return conv_wrap(b, &en, up, 17, 8 + pay, 6);
        }
        /* an echo request up and its reply down: one id, a sequence */
        memset(p, 0, 8);
        p[0] = en.v6 ? (up ? 128 : 129) : (up ? 8 : 0);
        put16(p + 4, c->cport);
        put16(p + 6, (uint16_t)(i / 2u));
        memset(p + 8, 'p', pay);
        return conv_wrap(b, &en, up, en.v6 ? 58 : 1, 8 + pay, 2);
    }
}

/* Sub-lane 7: other stations' broadcast and multicast, as a switch port
 * delivers them without a mirror: SSDP from 192.0.2.21 to 239.255.255.250,
 * a NetBIOS datagram broadcast from 192.0.2.22, and SSDP over IPv6 from
 * 2001:db8:1::23 to ff02::c. */
static uint32_t group_frame(uint8_t *b, uint64_t j)
{
    static const char notify[] = "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nNT: upnp:rootdevice\r\n"
                                 "NTS: ssdp:alive\r\nLOCATION: http://192.0.2.21/desc.xml\r\n\r\n";
    static const uint8_t mc_ssdp[6] = { 0x01, 0x00, 0x5e, 0x7f, 0xff, 0xfa };
    static const uint8_t mc_ssdp6[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x0c };
    uint32_t pay = sizeof(notify) - 1;
    uint8_t mac[6];
    uint8_t src[16];
    uint8_t dst[16];
    uint32_t l;

    if (j % 2u == 0) {
        mac_id(mac, 0x60, 21);
        l = eth(b, mc_ssdp, mac, 0x0800);
        memset(b + l, 0, 20);
        b[l] = 0x45;
        put16(b + l + 2, 20 + 8 + pay);
        b[l + 8] = 4;
        b[l + 9] = 17;
        ip_last(b + l + 12, 21);
        b[l + 16] = 239;
        b[l + 17] = 255;
        b[l + 18] = 255;
        b[l + 19] = 250;
        udp(b + l + 20, 1900, 1900, pay);
        memcpy(b + l + 28, notify, pay);
        return l + 28 + pay;
    }
    if (j % 4u == 1) {
        mac_id(mac, 0x60, 22);
        l = eth(b, mac_bcast, mac, 0x0800);
        memset(b + l, 0, 20);
        b[l] = 0x45;
        put16(b + l + 2, 20 + 8 + 120);
        b[l + 8] = 64;
        b[l + 9] = 17;
        ip_last(b + l + 12, 22);
        ip_last(b + l + 16, 255);
        udp(b + l + 20, 138, 138, 120);
        memset(b + l + 28, 'n', 120);
        return l + 28 + 120;
    }
    mac_id(mac, 0x60, 23);
    l = eth(b, mc_ssdp6, mac, 0x86dd);
    ip6_db8(src, 0x23);
    ip6_mc(dst, 0x0c);
    udp(b + l + 40, 1900, 1900, pay);
    memcpy(b + l + 48, notify, pay);
    return l + ip6_wrap(b + l, src, dst, 17, 1, 8 + pay, 6);
}

/* FLOW's frame n, when one of its lanes has one there: 0 otherwise (the
 * filler's). Called only for frames no scene above takes. */
static uint32_t flow_frame(uint64_t n, int mirror, uint8_t *b)
{
    uint64_t k = n / 32u;
    unsigned slot = (unsigned)(n % 32u);

    if (slot >= 11 && slot <= 14) {
        return conv_frame(b, &conv_bulk, 1, mirror, 4u * k + (slot - 11u));
    }
    if (slot == 26 || slot == 27) {
        return conv_frame(b, &conv_stream, 2, mirror, 2u * k + (slot - 26u));
    }
    if (slot == 22 || slot == 23) {
        unsigned s = (unsigned)(k % 8u);
        uint64_t j = 2u * (k / 8u) + (slot - 22u);

        if (s == 7) {
            return group_frame(b, j);
        }
        return conv_frame(b, &conv_lane[s], 3u + s, mirror, j);
    }
    return 0;
}

/* MIRROR: the frames of the scenes above that carry this device's MAC
 * carry the mirrored host's: its address wherever it is in the frame (the
 * Ethernet header, ARP, an ND option). */
static void mirror_self(uint8_t *b, uint32_t len)
{
    uint32_t i;

    for (i = 0; i + 6 <= len; i++) {
        if (b[i] == mac_self[0] && memcmp(b + i, mac_self, 6) == 0) {
            memcpy(b + i, mac_mirrored, 6);
            i += 5;
        }
    }
}

static uint32_t synth_frame(uint64_t n, uint32_t seed, int mirror, uint8_t *b);

uint32_t ppc_synth_frame(uint64_t n, uint32_t seed, uint8_t *b)
{
    return synth_frame(n, seed, 0, b);
}

static uint32_t synth_frame(uint64_t n, uint32_t seed, int mirror, uint8_t *b)
{
    uint32_t r = mix(n, seed);
    unsigned kind = r % 16u;
    int out = (r >> 8) & 1u;
    const uint8_t *src = out ? mac_self : mac_peer;
    const uint8_t *dst = out ? mac_peer : mac_self;
    uint32_t len = finding_frame(n, r, b);

    if (len) {
        if (mirror) {
            mirror_self(b, len);
        }
        return len;
    }
    len = transaction_frame(n, b);
    if (len) {
        if (len < 60) {
            memset(b + len, 0, 60 - len);
            len = 60;
        }
        if (mirror) {
            mirror_self(b, len);
        }
        return len;
    }
    len = network_frame(n, b);
    if (!len) {
        len = port_frame(n, b);
    }
    if (len && mirror) {
        mirror_self(b, len);
    }
    if (!len) {
        len = flow_frame(n, mirror, b);
    }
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
        /* A PTPv2 Sync over Ethernet, to the peer-delay group (the
         * nearest-bridge address): an ethertype the decoder only names.
         * Until PORT this frame said LLDP with nothing in it; LLDP is now
         * the switch's own, every 31 s (port_frame()). */
        uint32_t l = eth(b, mac_lldp, mac_peer, 0x88f7);

        memset(b + l, 0, 46);
        b[l + 1] = 2;        /* versionPTP */
        put16(b + l + 2, 44); /* messageLength of a Sync */
        len = l + 46;
        break;
    }
    }
    if (len < 60) {
        memset(b + len, 0, 60 - len);
        len = 60;
    }
    if (mirror) {
        mirror_self(b, len);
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
    uint64_t w = g->own ? g->start_wall + g->own_ns : clock_ns(CLOCK_REALTIME);

    /* The clock is stepped step_queue frames before the stamps show it:
     * those frames stand for what the kernel stamped before the step and
     * the helper reads after it (audit H3). */
    if (g->step_after && g->made + g->step_queue >= g->step_after) {
        w = (uint64_t)((int64_t)w + g->step_ns);
    }
    return w;
}

static int synth_dispatch(struct ppc_source *s, int max, ppc_frame_fn fn, void *ctx)
{
    struct synth_src *g = s->impl;
    uint64_t tick;
    uint64_t gone = g->own ? g->own_ns : clock_ns(CLOCK_MONOTONIC) - g->start_mono;
    uint64_t due = gone / 1000000000u * g->pps + gone % 1000000000u * g->pps / 1000000000u;
    int n = 0;

    if (g->own && g->made >= due) {
        /* everything due has been given: its clock moves on */
        g->own_ns += OWN_STEP_NS;
        due = g->own_ns / 1000000000u * g->pps + g->own_ns % 1000000000u * g->pps / 1000000000u;
    }
    if (!g->own && read(g->fd, &tick, sizeof(tick)) < 0 && errno != EAGAIN) {
        /* the next tick reads it */
    }
    /* The test asked for a burst: frames that all arrive at one moment, so
     * that the reader falls behind for a little while and recovers. */
    if (g->burst_made < g->burst_n && clock_ns(CLOCK_MONOTONIC) - g->start_mono >= g->burst_ms * 1000000u) {
        while (g->burst_made < g->burst_n && n < max) {
            struct ppc_frame f;

            f.data = g->buf;
            f.cap_len = g->air ? ppc_synth_air_frame(g->burst_made, g->seed + 1u, g->buf)
                               : synth_frame(g->burst_made, g->seed + 1u, g->mirror, g->buf);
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
        uint64_t ts = g->start_wall + g->made / g->pps * 1000000000u + g->made % g->pps * 1000000000u / g->pps;

        if (g->crash_after && g->made >= g->crash_after) {
            /* The test asked for a crash: a real one, so the helper's crash
             * handler and the shell's view of a signal are both exercised. */
            raise(SIGSEGV);
        }
        if (g->step_after && g->made >= g->step_after) {
            ts = (uint64_t)((int64_t)ts + g->step_ns);
        }
        f.data = g->buf;
        f.cap_len = g->air ? ppc_synth_air_frame(g->made, g->seed, g->buf)
                           : synth_frame(g->made, g->seed, g->mirror, g->buf);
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

uint64_t ppc_synth_own_ns(const struct ppc_source *s)
{
    const struct synth_src *g = s && s->ops == &synth_ops ? s->impl : NULL;

    return g && g->own ? g->own_ns : 0;
}

/* synth:<pps>[:<seed>][:crash=<n>][:step=<n>,<s>[,<q>]][:burst=<n>,<ms>][:mirror][:own]
 * step: from frame n on the stamps are s seconds off; with q, the clock is
 * so q frames earlier, while frames stamped before it still wait.
 * mirror: FLOW's fixture of what a mirror port delivers (flow_frame()).
 * own: its clock is its own and moves on as it is read, so hours pass in
 * seconds (RECORDER's tests; only a test build of the helper follows it).
 * Both are a test's options, which nothing in the app offers. */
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
                if (end && *end == ',') {
                    g->step_queue = strtoull(end + 1, &end, 10);
                    if (g->step_queue >= g->step_after) {
                        end = tok; /* refused below */
                    }
                }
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
        } else if (strcmp(tok, "mirror") == 0 && i > 0) {
            g->mirror = 1;
            end = tok + 6;
        } else if (strcmp(tok, "own") == 0 && i > 0) {
            g->own = 1;
            end = tok + 3;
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
    /* its own clock: always readable, as a replay is */
    g->fd = g->own ? eventfd(1, EFD_NONBLOCK | EFD_CLOEXEC) : timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (g->fd < 0) {
        snprintf(s->err, sizeof(s->err), "timer: %s", strerror(errno));
        free(g);
        return PPC_OPEN_OTHER;
    }
    if (!g->own) {
        timerfd_settime(g->fd, 0, &it, NULL);
    }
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
