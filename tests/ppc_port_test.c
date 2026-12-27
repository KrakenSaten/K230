/*
 * Host tests for PORT's tables and events (core/pocketpcap/ppc_port.h,
 * docs/apps/packetshark/PORT.md §4): every event and what must not be one,
 * neighbours (keys, changes, withdrawal, TTL expiry, the primary), bridges,
 * 802.1X, VLANs, IPv6 routers, prefixes, address claims and DAD, DHCPv6
 * servers and exchanges; frames passing unseen; the identity's generation;
 * the rows' order and text; and every table's bound under 5,000 senders.
 *
 * Every frame goes through the real decoder (tests/ppc_portframes.h,
 * documentation values only).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pocketpcap/ppc_decode.h"
#include "pocketpcap/ppc_port.h"
#include "ppc_portframes.h"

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

static struct fb F;
static struct ppc_port *P;
static uint32_t SEQ;

/* Decode F and hand it over at ns, as the helper does. */
static void feed_as(uint64_t ns, int own, uint16_t extra_flags)
{
    struct ppc_frame fr = { F.b, F.n, F.n, 0, own ? PPC_PKT_OUTGOING : PPC_PKT_UNKNOWN };
    struct ppc_record r;
    uint32_t pay = ppc_decode(&fr, &r);

    r.rel_ns = ns;
    r.flags |= extra_flags;
    ppc_port_frame(P, &r, F.b, F.n, pay, ++SEQ);
}

static void feed(uint64_t ns)
{
    feed_as(ns, 0, 0);
}

static struct ppc_port_totals T(void)
{
    struct ppc_port_totals t;

    ppc_port_totals(P, &t);
    return t;
}

/* How many events of a kind there are; the first (in the answer's order) into out. */
static int events(unsigned kind, struct ppc_evt_port_event *out)
{
    struct ppc_evt_port_event e;
    int n = 0;
    uint32_t i;

    for (i = 0; ppc_port_event(P, i, &e) == 0; i++) {
        if (e.kind == kind) {
            if (!n && out) {
                *out = e;
            }
            n++;
        }
    }
    return n;
}

static int count_of(unsigned kind)
{
    struct ppc_evt_port_event e;

    return events(kind, &e) ? (int)e.count : 0;
}

static void fresh(void)
{
    ppc_port_free(P);
    P = ppc_port_new();
    SEQ = 0;
}

static void lldp(unsigned src, unsigned chassis, const char *port, unsigned ttl, const char *name, uint16_t caps,
                 unsigned pvid, unsigned voice, uint64_t at)
{
    struct pf_lldp x;

    memset(&x, 0, sizeof(x));
    x.src = src;
    x.chassis = chassis;
    x.port = port;
    x.ttl = ttl;
    x.name = name;
    x.port_desc = "desk 3.14";
    x.caps = caps;
    x.caps_on = caps;
    x.pvid = pvid;
    x.voice = voice;
    x.mgmt4 = 1 + (src & 0x7fu); /* one address per switch */
    pf_lldp_frame(&F, &x);
    feed(at);
}

static void cdp(unsigned src, const char *device, const char *port, uint32_t caps, unsigned native, uint64_t at)
{
    struct pf_cdp x;

    memset(&x, 0, sizeof(x));
    x.src = src;
    x.device = device;
    x.port = port;
    x.caps = caps;
    x.native = native;
    x.voice = 0;
    x.mgmt4 = 3;
    pf_cdp_frame(&F, &x);
    feed(at);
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

/* ---- neighbours -------------------------------------------------------------------------- */

static void test_neighbours(void)
{
    struct ppc_evt_port_id id;
    struct ppc_evt_port_nbr nb;
    struct ppc_evt_port_vlan v;
    struct ppc_evt_port_event e;
    uint32_t g0;
    uint32_t g1;
    uint32_t g2;

    fresh();
    g0 = ppc_port_identity(P, &id);
    check("before anything: no identity", id.src == PPC_PS_NONE && id.nbrs == 0 && id.name[0] == '\0' && g0 != 0);
    lldp(1, 0, "Gi1/0/14", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE | PPC_CAP_ROUTER, 20, 30, 1 * S);
    g1 = ppc_port_identity(P, &id);
    check("an LLDP neighbour: counted, the identity filled and its generation moved",
          T().lldp == 1 && T().nbrs == 1 && g1 != g0 && id.src == PPC_PS_LLDP && id.seq == 1 && id.last_us == 1000000 &&
              id.ttl_s == 120 && strcmp(id.name, "sw-access-12.example.net") == 0 &&
              strcmp(id.chassis, "00:00:5e:00:53:00") == 0 && strcmp(id.port, "Gi1/0/14") == 0 &&
              strcmp(id.port_desc, "desk 3.14") == 0 && id.vlan == 20 && id.voice_vlan == 30 && id.nbrs == 1);
    check("asked again, the same generation", ppc_port_identity(P, &id) == g1);
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    fb_zero(&F, 46);
    feed(2 * S);
    ppc_port_tick(P, 3 * S);
    check("other frames and a tick change nothing of it", ppc_port_identity(P, &id) == g1 && T().untagged == 2);
    lldp(1, 0, "Gi1/0/14", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE | PPC_CAP_ROUTER, 20, 30, 31 * S);
    g2 = ppc_port_identity(P, &id);
    check("heard again: one neighbour, counted twice, the generation moved (its time did)",
          T().nbrs == 1 && g2 != g1 && id.last_us == 31000000 && events(PPC_PK_NBR_CHANGED, NULL) == 0);
    check("its row: everything it said",
          ppc_port_nbr(P, 0, &nb) == 0 && nb.proto == PPC_L2C_LLDP && nb.nflags == PPC_PN_PRIMARY &&
              strcmp(nb.mac, "00:00:5e:00:53:01") == 0 && nb.count == 2 && nb.seq == 3 && nb.first_us == 1000000 &&
              nb.last_us == 31000000 && nb.ttl_s == 120 && nb.chassis_sub == 4 &&
              strcmp(nb.chassis, "00:00:5e:00:53:00") == 0 && nb.port_sub == 5 && strcmp(nb.port, "Gi1/0/14") == 0 &&
              strcmp(nb.port_desc, "desk 3.14") == 0 && strcmp(nb.name, "sw-access-12.example.net") == 0 &&
              nb.caps == (PPC_CAP_BRIDGE | PPC_CAP_ROUTER) && strcmp(nb.mgmt, "192.0.2.2") == 0 && nb.pvid == 20 &&
              nb.voice_vlan == 30 && nb.voice_prio == 5 && nb.voice_dscp == 46 && ppc_port_nbr(P, 1, &nb) == -1);
    check("the VLANs it advertises are in the VLAN table, with no frames",
          ppc_port_vlan(P, 0, &v) == 0 && v.vid == 20 && v.advertised == 0x01 && v.frames == 0 &&
              ppc_port_vlan(P, 1, &v) == 0 && v.vid == 30 && v.advertised == 0x08 && ppc_port_vlan(P, 2, &v) == -1);

    lldp(1, 0, "Gi1/0/15", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE, 20, 0, 61 * S);
    check("the same MAC names another port: NBR_CHANGED, updated in place",
          T().nbrs == 1 && events(PPC_PK_NBR_CHANGED, &e) == 1 && strcmp(e.a, "Gi1/0/15") == 0 &&
              strcmp(e.b, "Gi1/0/14") == 0 && strcmp(e.mac, "00:00:5e:00:53:01") == 0 && e.sev == PPC_NS_NOTE &&
              e.seq == 4 && e.seq2 == 3 && ppc_port_nbr(P, 0, &nb) == 0 && (nb.nflags & PPC_PN_CHANGED) &&
              strcmp(nb.port, "Gi1/0/15") == 0);
    lldp(2, 0, "Gi1/0/16", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE, 20, 0, 91 * S);
    check("the same chassis from another port's MAC: a re-patch, NBR_CHANGED, still one neighbour",
          T().nbrs == 1 && events(PPC_PK_NBR_CHANGED, NULL) == 2 && ppc_port_nbr(P, 0, &nb) == 0 &&
              strcmp(nb.mac, "00:00:5e:00:53:02") == 0 && strcmp(nb.port, "Gi1/0/16") == 0);
    lldp(2, 0, "Gi1/0/16", 0, NULL, 0, 0, 0, 100 * S);
    lldp(2, 0, "Gi1/0/16", 0, NULL, 0, 0, 0, 101 * S);
    ppc_port_identity(P, &id);
    check("TTL 0: SHUTDOWN and NBR_LEFT, once; what it said before stays",
          events(PPC_PK_NBR_LEFT, &e) == 1 && e.count == 1 && strcmp(e.a, "Gi1/0/16") == 0 &&
              strcmp(e.mac, "00:00:5e:00:53:02") == 0 && ppc_port_nbr(P, 0, &nb) == 0 && (nb.nflags & PPC_PN_SHUTDOWN) &&
              nb.ttl_s == 0 && strcmp(nb.name, "sw-access-12.example.net") == 0 && id.ttl_s == 0 &&
              strcmp(id.name, "sw-access-12.example.net") == 0);
    lldp(2, 0, "Gi1/0/16", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE, 20, 0, 110 * S);
    check("heard again: no longer shut down", ppc_port_nbr(P, 0, &nb) == 0 && !(nb.nflags & PPC_PN_SHUTDOWN));
    ppc_port_tick(P, 110 * S + 125 * S);
    check("silent for its TTL and the grace exactly: not yet gone",
          ppc_port_nbr(P, 0, &nb) == 0 && !(nb.nflags & PPC_PN_EXPIRED) && count_of(PPC_PK_NBR_LEFT) == 1);
    ppc_port_tick(P, 110 * S + 125 * S + 1);
    ppc_port_tick(P, 400 * S);
    check("past it: EXPIRED and NBR_LEFT, once",
          ppc_port_nbr(P, 0, &nb) == 0 && (nb.nflags & PPC_PN_EXPIRED) && count_of(PPC_PK_NBR_LEFT) == 2 &&
              events(PPC_PK_NBR_LEFT, NULL) == 1);
    lldp(2, 0, "Gi1/0/16", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE, 20, 0, 500 * S);
    ppc_port_blind(P);
    ppc_port_tick(P, 900 * S);
    check("frames passed unseen: its silence is not judged",
          T().blinded == 1 && ppc_port_nbr(P, 0, &nb) == 0 && !(nb.nflags & PPC_PN_EXPIRED) &&
              count_of(PPC_PK_NBR_LEFT) == 2);
    lldp(2, 0, "Gi1/0/16", 120, "sw-access-12.example.net", PPC_CAP_BRIDGE, 20, 0, 1000 * S);
    ppc_port_tick(P, 1200 * S);
    check("heard again, it is judged again", ppc_port_nbr(P, 0, &nb) == 0 && (nb.nflags & PPC_PN_EXPIRED) &&
                                                 count_of(PPC_PK_NBR_LEFT) == 3);
    /* A frame from this device, and a broken one. */
    {
        uint8_t self[6];

        pf_mac(self, 2);
        ppc_port_set_self(P, self);
        lldp(2, 0, "Gi1/0/17", 120, "x", 0, 0, 0, 1300 * S);
        check("this device's own LLDP makes no neighbour", T().lldp == 10 && events(PPC_PK_NBR_CHANGED, NULL) == 2);
        ppc_port_set_self(P, NULL);
    }
    fb_reset(&F);
    pf_eth(&F, PF_LLDP_DST, MAC_B, 0x88cc, 0, 0);
    fb_zero(&F, 46);
    feed(1400 * S);
    check("an LLDPDU that does not parse is counted bad, nothing else", T().bad == 1 && T().lldp == 11 && T().nbrs == 1);
}

static void test_primary(void)
{
    struct ppc_evt_port_id id;
    struct ppc_evt_port_nbr nb;
    uint32_t g;

    fresh();
    cdp(5, "sw-b.example.net", "GigabitEthernet1/0/3", 0x08, 30, 1 * S);
    ppc_port_identity(P, &id);
    check("a CDP neighbour alone is headlined", id.src == PPC_PS_CDP && strcmp(id.name, "sw-b.example.net") == 0 &&
                                                    strcmp(id.port, "GigabitEthernet1/0/3") == 0 && id.vlan == 30);
    lldp(7, 7, "eth0", 120, "pc-7.example.net", PPC_CAP_STATION, 0, 0, 2 * S);
    lldp(8, 8, "Gi2/0/1", 120, "sw-c.example.net", PPC_CAP_BRIDGE, 0, 0, 3 * S);
    lldp(7, 7, "eth0", 120, "pc-7.example.net", PPC_CAP_STATION, 0, 0, 4 * S);
    g = ppc_port_identity(P, &id);
    check("LLDP before CDP, infrastructure before a station heard later",
          id.src == PPC_PS_LLDP && strcmp(id.name, "sw-c.example.net") == 0 && id.nbrs == 3);
    check("the rows: the primary first, then the most recently heard",
          ppc_port_nbr(P, 0, &nb) == 0 && strcmp(nb.name, "sw-c.example.net") == 0 && (nb.nflags & PPC_PN_PRIMARY) &&
              ppc_port_nbr(P, 1, &nb) == 0 && strcmp(nb.name, "pc-7.example.net") == 0 && !(nb.nflags & PPC_PN_PRIMARY) &&
              ppc_port_nbr(P, 2, &nb) == 0 && nb.proto == PPC_L2C_CDP && strcmp(nb.platform, "example-platform") == 0 &&
              strcmp(nb.mgmt, "192.0.2.3") == 0 && nb.port_sub == 0 && ppc_port_nbr(P, 3, &nb) == -1);
    lldp(9, 9, "Gi3/0/1", 120, "sw-d.example.net", PPC_CAP_BRIDGE, 0, 0, 5 * S);
    ppc_port_identity(P, &id);
    check("of two LLDP bridges, the most recently heard", strcmp(id.name, "sw-d.example.net") == 0);
    lldp(9, 9, "Gi3/0/1", 0, NULL, 0, 0, 0, 6 * S);
    ppc_port_identity(P, &id);
    check("one that withdrew gives way to one still there", strcmp(id.name, "sw-c.example.net") == 0 && g != 0);
}

static void test_many_and_vlans(void)
{
    struct ppc_evt_port_event e;
    struct ppc_evt_port_id id;

    fresh();
    lldp(10, 10, "Gi1/0/1", 120, "sw-a.example.net", PPC_CAP_BRIDGE, 0, 0, 0);
    lldp(11, 11, "Gi1/0/2", 120, "sw-b.example.net", PPC_CAP_BRIDGE, 0, 0, 10 * S);
    check("a second bridge appears: not two yet (the first may have been unplugged)",
          events(PPC_PK_NBR_MANY, NULL) == 0 && T().nbrs == 2);
    lldp(10, 10, "Gi1/0/1", 120, "sw-a.example.net", PPC_CAP_BRIDGE, 0, 0, 30 * S);
    check("the first speaks again: NBR_MANY, a note naming both",
          events(PPC_PK_NBR_MANY, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.a, "sw-a.example.net") == 0 &&
              strcmp(e.b, "sw-b.example.net") == 0 && strcmp(e.mac, "00:00:5e:00:53:0a") == 0 &&
              strcmp(e.mac2, "00:00:5e:00:53:0b") == 0);
    lldp(11, 11, "Gi1/0/2", 120, "sw-b.example.net", PPC_CAP_BRIDGE, 0, 0, 40 * S);
    lldp(10, 10, "Gi1/0/1", 120, "sw-a.example.net", PPC_CAP_BRIDGE, 0, 0, 60 * S);
    check("once per pair", count_of(PPC_PK_NBR_MANY) == 1);

    fresh();
    lldp(10, 10, "Gi1/0/1", 120, "sw-a.example.net", PPC_CAP_BRIDGE, 0, 0, 0);
    lldp(11, 11, "Gi1/0/2", 120, "sw-b.example.net", PPC_CAP_BRIDGE, 0, 0, 10 * S);
    lldp(11, 11, "Gi1/0/2", 120, "sw-b.example.net", PPC_CAP_BRIDGE, 0, 0, 40 * S);
    lldp(11, 11, "Gi1/0/2", 120, "sw-b.example.net", PPC_CAP_BRIDGE, 0, 0, 70 * S);
    check("re-patched to another switch, the first silent: not two", events(PPC_PK_NBR_MANY, NULL) == 0);
    lldp(12, 12, "eth0", 120, "pc.example.net", PPC_CAP_STATION, 0, 0, 80 * S);
    lldp(11, 11, "Gi1/0/2", 120, "sw-b.example.net", PPC_CAP_BRIDGE, 0, 0, 90 * S);
    check("a station beside a bridge: not two", events(PPC_PK_NBR_MANY, NULL) == 0);

    fresh();
    lldp(13, 13, "Gi1/0/5", 120, "sw-c.example.net", PPC_CAP_BRIDGE, 20, 0, 0);
    cdp(13, "sw-c", "GigabitEthernet1/0/5", 0x08, 20, 1 * S);
    lldp(13, 13, "Gi1/0/5", 120, "sw-c.example.net", PPC_CAP_BRIDGE, 20, 0, 30 * S);
    cdp(13, "sw-c", "GigabitEthernet1/0/5", 0x08, 20, 31 * S);
    check("one switch speaking LLDP and CDP: neither NBR_MANY nor a VLAN mismatch",
          T().nbrs == 2 && events(PPC_PK_NBR_MANY, NULL) == 0 && events(PPC_PK_VLAN_MISMATCH, NULL) == 0);
    cdp(13, "sw-c", "GigabitEthernet1/0/5", 0x08, 30, 61 * S);
    check("its CDP native VLAN differs from its LLDP PVID: VLAN_MISMATCH, a warning",
          events(PPC_PK_VLAN_MISMATCH, &e) == 1 && e.sev == PPC_NS_WARN && e.v1 == 20 && e.v2 == 30 &&
              strcmp(e.mac, "00:00:5e:00:53:0d") == 0);
    lldp(13, 13, "Gi1/0/5", 120, "sw-c.example.net", PPC_CAP_BRIDGE, 20, 0, 62 * S);
    check("seen again, counted on the same event", events(PPC_PK_VLAN_MISMATCH, NULL) == 1 &&
                                                       count_of(PPC_PK_VLAN_MISMATCH) == 2);
    ppc_port_identity(P, &id);
    check("the identity: LLDP's, its PVID", id.src == PPC_PS_LLDP && id.vlan == 20);

    /* A small switch in VLAN 1 that passes on the CDP of the switch behind it. */
    fresh();
    lldp(14, 14, "3", 120, "sw-desk.example.net", PPC_CAP_BRIDGE, 1, 0, 0);
    cdp(15, "sw-d", "GigabitEthernet1/0/7", 0x08, 10, 1 * S);
    lldp(14, 14, "3", 120, "sw-desk.example.net", PPC_CAP_BRIDGE, 1, 0, 30 * S);
    cdp(15, "sw-d", "GigabitEthernet1/0/7", 0x08, 10, 31 * S);
    check("one LLDP and one CDP speaker that are two devices: no VLAN mismatch",
          T().nbrs == 2 && events(PPC_PK_VLAN_MISMATCH, NULL) == 0);

    /* VLAN tags on frames. */
    fresh();
    fb_reset(&F);
    pf_eth(&F, MAC_B, MAC_A, 0x0800, 0, 0);
    fb_zero(&F, 46);
    feed(1 * S);
    check("an untagged frame: counted, no event", T().untagged == 1 && T().tagged == 0 &&
                                                     events(PPC_PK_VLAN_TAGGED, NULL) == 0);
    fb_reset(&F);
    pf_eth(&F, MAC_B, MAC_A, 0x0800, 30, 5);
    fb_zero(&F, 46);
    feed(2 * S);
    fb_reset(&F);
    pf_eth(&F, MAC_B, MAC_A, 0x0800, 40, 0);
    fb_zero(&F, 46);
    feed(3 * S);
    feed(4 * S);
    {
        struct ppc_evt_port_vlan v;

        check("tagged frames: VLAN_TAGGED once, its count rising, the first VLAN kept",
              T().tagged == 3 && events(PPC_PK_VLAN_TAGGED, &e) == 1 && e.count == 3 && e.v1 == 30 &&
                  e.sev == PPC_NS_NOTE && e.seq == 4);
        check("the VLANs by id with their priorities and frames",
              ppc_port_vlan(P, 0, &v) == 0 && v.vid == 30 && v.prios == 1u << 5 && v.frames == 1 && v.seq == 2 &&
                  ppc_port_vlan(P, 1, &v) == 0 && v.vid == 40 && v.prios == 1 && v.frames == 2 &&
                  v.last_us == 4000000 && ppc_port_vlan(P, 2, &v) == -1 && T().vlans == 2);
        fb_reset(&F);
        pf_eth(&F, MAC_B, MAC_A, 0x0800, 0, 0);
        F.n = 12;
        fb_u16(&F, 0x8100);
        fb_u16(&F, 6u << 13);
        fb_u16(&F, 0x0800);
        fb_zero(&F, 46);
        feed(5 * S);
        check("a priority-tagged frame is VLAN 0", ppc_port_vlan(P, 0, &v) == 0 && v.vid == 0 && v.prios == 1u << 6);
        cdp(14, "sw-e", "Gi1/0/1", 0x08, 40, 6 * S);
        check("CDP's native VLAN marks the entry seen on frames",
              ppc_port_vlan(P, 2, &v) == 0 && v.vid == 40 && v.advertised == 0x04 && v.frames == 2);
    }
}

/* ---- spanning tree, 802.1X ---------------------------------------------------------------- */

static void bpdu(unsigned src, unsigned version, unsigned type, unsigned flags, unsigned root, unsigned bridge_prio,
                 unsigned bridge, unsigned pvst, uint64_t at)
{
    struct pf_bpdu b;

    memset(&b, 0, sizeof(b));
    b.src = src;
    b.version = version;
    b.type = type;
    b.flags = flags;
    b.root_prio = 0x8000;
    b.root = root;
    b.cost = 4;
    b.bridge_prio = bridge_prio;
    b.bridge = bridge;
    b.port_id = 0x8001;
    b.pvst_vlan = pvst;
    pf_bpdu_frame(&F, &b);
    feed(at);
}

static void test_stp(void)
{
    struct ppc_evt_port_event e;
    struct ppc_evt_port_stp s;

    fresh();
    bpdu(20, 0, 0, 0, 1, 0x8000, 20, 0, 0);
    bpdu(20, 0, 0, 0, 1, 0x8000, 20, 0, 2 * S);
    check("a bridge's BPDUs: one bridge, no event", T().stp == 2 && T().bridges == 1 && events(PPC_PK_NONE, NULL) == 0 &&
                                                       ppc_port_event(P, 0, &e) == -1);
    bpdu(20, 0, 0, 0, 2, 0x8000, 20, 0, 4 * S);
    check("its root changes: STP_ROOT, a warning, the new root and the old",
          events(PPC_PK_STP_ROOT, &e) == 1 && e.sev == PPC_NS_WARN && strcmp(e.a, "8000.00:00:5e:00:53:02") == 0 &&
              strcmp(e.b, "8000.00:00:5e:00:53:01") == 0 && e.seq == 3 && e.seq2 == 2);
    bpdu(20, 0, 0, PPC_STP_FLAG_TC, 2, 0x8000, 20, 0, 6 * S);
    bpdu(20, 0, 0, PPC_STP_FLAG_TC, 2, 0x8000, 20, 0, 8 * S);
    check("topology change flagged twice: one STP_TC, count 2",
          T().stp_tc == 2 && events(PPC_PK_STP_TC, &e) == 1 && e.count == 2 && e.sev == PPC_NS_NOTE &&
              strcmp(e.a, "8000.00:00:5e:00:53:14") == 0);
    bpdu(21, 2, 2, 0x3c, 2, 0x8000, 21, 0, 10 * S);
    check("BPDUs from a second bridge: STP_BRIDGES, a note naming both",
          events(PPC_PK_STP_BRIDGES, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.a, "8000.00:00:5e:00:53:14") == 0 &&
              strcmp(e.b, "8000.00:00:5e:00:53:15") == 0 && T().bridges == 2);
    bpdu(20, 2, 2, 0x3c, 2, 0x8000 + 20, 20, 20, 12 * S);
    check("PVST+ from the first bridge, its VLAN in the priority: another entry, not another bridge",
          T().bridges == 3 && events(PPC_PK_STP_BRIDGES, NULL) == 1);
    {
        uint8_t self[6];

        pf_mac(self, 22);
        ppc_port_set_self(P, self);
        bpdu(22, 0, 0, 0, 2, 0x8000, 22, 0, 13 * S);
        check("this device's own BPDU is counted, not a bridge", T().stp == 8 && T().bridges == 3);
        ppc_port_set_self(P, NULL);
    }
    bpdu(20, 0, 0x80, 0, 0, 0, 0, 0, 14 * S);
    check("a TCN: a topology change", T().stp_tc == 3);
    check("the bridges by first heard, with their figures",
          ppc_port_stp(P, 0, &s) == 0 && strcmp(s.bridge, "8000.00:00:5e:00:53:14") == 0 &&
              strcmp(s.root, "8000.00:00:5e:00:53:02") == 0 && strcmp(s.mac, "00:00:5e:00:53:14") == 0 &&
              s.root_cost == 4 && s.port_id == 0x8001 && s.version == 0 && s.count == 5 && s.tc == 2 &&
              s.hello_ms == 2000 && s.max_age_ms == 20000 && s.fwd_delay_ms == 15000 && s.first_us == 0 &&
              ppc_port_stp(P, 1, &s) == 0 && strcmp(s.bridge, "8000.00:00:5e:00:53:15") == 0 && s.version == 2 &&
              s.bflags == 0x3c && ppc_port_stp(P, 2, &s) == 0 && s.pvst == 1 && s.pvst_vlan == 20 &&
              strcmp(s.bridge, "8014.00:00:5e:00:53:14") == 0 && s.tc == 1 && ppc_port_stp(P, 3, &s) == -1);
}

static void test_dot1x(void)
{
    struct ppc_evt_port_dot1x x;
    struct ppc_evt_port_event e;
    uint8_t self[6];

    fresh();
    check("no EAPOL: no 802.1X summary", ppc_port_dot1x(P, &x) == -1);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_REQUEST, 1, 1, NULL, 0, 0);
    feed(1 * S);
    check("EAP-Request/Identity from the switch: DOT1X_ASKED, a note",
          events(PPC_PK_DOT1X_ASKED, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.mac, "00:00:5e:00:53:1e") == 0 &&
              T().eapol == 1 && T().eap_req == 1);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_REQUEST, 2, 25, "\x20", 1, 0);
    feed(2 * S);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_REQUEST, 3, 13, "\x20", 1, 0);
    feed(3 * S);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_REQUEST, 4, 25, "\x20", 1, 0);
    feed(4 * S);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_REQUEST, 5, 2, "hello", 5, 0);
    feed(5 * S);
    pf_mac(self, 0x40);
    ppc_port_set_self(P, self);
    pf_eapol_frame(&F, 0x40, PPC_EAPOL_START, 0, 0, 0, NULL, 0, 0);
    feed(6 * S);
    pf_eapol_frame(&F, 0x40, 0, PPC_EAP_RESPONSE, 1, 1, "alice@example.net", 17, 0);
    feed_as(7 * S, 1, 0);
    pf_eapol_frame(&F, 0x40, 0, PPC_EAP_REQUEST, 9, 1, NULL, 0, 0);
    feed(8 * S);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_FAILURE, 5, 0, NULL, 0, 0);
    feed(9 * S);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_SUCCESS, 6, 0, NULL, 0, 0);
    feed(10 * S);
    pf_eapol_frame(&F, 30, PPC_EAPOL_KEY, 0, 0, 0, "\x02\x00", 2, 0);
    feed(11 * S);
    pf_eapol_frame(&F, 0x40, PPC_EAPOL_LOGOFF, 0, 0, 0, NULL, 0, 0);
    feed(12 * S);
    check("the summary: every type and code counted, this device's own apart",
          ppc_port_dot1x(P, &x) == 0 && x.frames == 12 && x.starts == 1 && x.logoffs == 1 && x.keys == 1 &&
              x.requests == 5 && x.id_requests == 1 && x.responses == 1 && x.successes == 1 && x.failures == 1 &&
              x.own == 4 && x.seq == 12 && x.first_us == 1000000 && x.last_us == 12000000);
    check("the methods asked for, first seen first (not Identity, not a Notification)",
          x.methods_n == 2 && x.method[0] == 25 && x.method[1] == 13);
    check("the authenticator is the switch, never this device", strcmp(x.auth_mac, "00:00:5e:00:53:1e") == 0 &&
                                                                     T().eap_req == 5);
    check("EAP-Failure: DOT1X_FAILURE, a note", events(PPC_PK_DOT1X_FAILURE, &e) == 1 && e.sev == PPC_NS_NOTE &&
                                                    T().eap_fail == 1 && strcmp(e.mac, "00:00:5e:00:53:1e") == 0);
    ppc_port_set_self(P, NULL);
}

/* An ARP reply from src to dst (0: to everyone). */
static void arp_to(unsigned src, unsigned dst)
{
    uint8_t m[6];
    unsigned i;

    memset(F.b, 0, 60);
    F.n = 60;
    if (dst) {
        pf_mac(m, dst);
        memcpy(F.b, m, 6);
    } else {
        memset(F.b, 0xff, 6);
    }
    pf_mac(m, src);
    memcpy(F.b + 6, m, 6);
    F.b[12] = 8, F.b[13] = 6;
    F.b[15] = 1, F.b[16] = 8, F.b[18] = 6, F.b[19] = 4, F.b[21] = 2;
    memcpy(F.b + 22, m, 6);
    for (i = 0; i < 4; i++) {
        F.b[28 + i] = (uint8_t)(i ? 0 : 10);
    }
}

static void ask(unsigned src, unsigned eap_type, uint64_t at)
{
    pf_eapol_frame(&F, src, 0, PPC_EAP_REQUEST, 1, eap_type, NULL, 0, 0);
    feed(at);
}

/* Phase 6: traffic though 802.1X was not answered, a success, a second
 * authenticator, MACsec key agreement. */
static void test_dot1x_open(void)
{
    struct ppc_evt_port_event e;
    uint8_t self[6];

    printf("-- 802.1X: what the port does --\n");
    pf_mac(self, 0x40);

    fresh();
    ppc_port_set_self(P, self);
    arp_to(7, 0x40);
    feed(0);
    ask(30, 1, 1 * S);
    arp_to(7, 0x40);
    feed(1 * S + PPC_PORT_X_SETTLE_NS - 1);
    arp_to(7, 0);
    feed(5 * S);
    arp_to(7, 0x41);
    feed(5 * S);
    arp_to(0x40, 0x40);
    feed(5 * S);
    check("before it asks, within a second, to everyone, to another device, from itself: nothing said", events(PPC_PK_DOT1X_OPEN, NULL) == 0);
    ask(30, 1, 6 * S);
    arp_to(7, 0x40);
    feed(7 * S);
    arp_to(8, 0x40);
    feed(8 * S);
    check("a frame to this device after it asked: a note, once, with the authenticator, the sender and both packets",
          events(PPC_PK_DOT1X_OPEN, &e) == 1 && e.sev == PPC_NS_NOTE && e.count == 1 &&
              strcmp(e.mac, "00:00:5e:00:53:1e") == 0 && strcmp(e.mac2, "00:00:5e:00:53:07") == 0 && e.seq == 8 && e.seq2 == 7);

    fresh();
    ppc_port_set_self(P, self);
    ask(30, 1, 0);
    pf_eapol_frame(&F, 0x40, PPC_EAPOL_START, 0, 0, 0, NULL, 0, 0);
    feed(1 * S);
    arp_to(7, 0x40);
    feed(9 * S);
    check("this device spoke 802.1X itself: not judged", events(PPC_PK_DOT1X_OPEN, NULL) == 0);

    fresh();
    ppc_port_set_self(P, self);
    ask(30, 1, 0);
    ppc_port_blind(P);
    arp_to(7, 0x40);
    feed(9 * S);
    check("frames passed unseen: its question is let go", events(PPC_PK_DOT1X_OPEN, NULL) == 0);
    ask(30, 1, 10 * S);
    arp_to(7, 0x40);
    feed(12 * S);
    check("until it asks again", events(PPC_PK_DOT1X_OPEN, NULL) == 1);

    fresh();
    ask(30, 1, 0);
    arp_to(7, 0x40);
    feed(9 * S);
    check("this device's MAC not known: not judged", events(PPC_PK_DOT1X_OPEN, NULL) == 0);

    fresh();
    ppc_port_set_self(P, self);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_SUCCESS, 6, 0, NULL, 0, 0);
    feed(0);
    check("an EAP-Success nobody here asked for: a note", events(PPC_PK_DOT1X_SUCCESS, &e) == 1 && e.sev == PPC_NS_NOTE &&
                                                              strcmp(e.mac, "00:00:5e:00:53:1e") == 0 && e.v1 == 0);
    pf_eapol_frame(&F, 0x40, PPC_EAPOL_START, 0, 0, 0, NULL, 0, 0);
    feed(1 * S);
    pf_eapol_frame(&F, 30, 0, PPC_EAP_SUCCESS, 7, 0, NULL, 0, 0);
    feed(2 * S);
    check("the same again is counted, and says that this device sent EAPOL",
          events(PPC_PK_DOT1X_SUCCESS, &e) == 1 && e.count == 2 && e.v1 == 1);

    fresh();
    ask(30, 1, 0);
    ask(30, 25, 1 * S);
    check("one authenticator, asking twice: one", events(PPC_PK_DOT1X_AUTHS, NULL) == 0);
    ask(20, 1, 2 * S);
    ask(30, 1, 3 * S);
    ask(20, 1, 4 * S);
    check("two: a note, once, the lower MAC first", events(PPC_PK_DOT1X_AUTHS, &e) == 1 && e.count == 1 && e.sev == PPC_NS_NOTE &&
                                                       strcmp(e.mac, "00:00:5e:00:53:14") == 0 &&
                                                       strcmp(e.mac2, "00:00:5e:00:53:1e") == 0 && e.seq == 3);
    ask(21, 1, 5 * S);
    check("a third: one pair more, with the one heard last", events(PPC_PK_DOT1X_AUTHS, NULL) == 2);

    fresh();
    ppc_port_set_self(P, self);
    pf_eapol_frame(&F, 0x40, PPC_EAPOL_MKA, 0, 0, 0, "\x01", 1, 0);
    feed(0);
    check("MKA from this device: nothing", events(PPC_PK_DOT1X_MKA, NULL) == 0);
    pf_eapol_frame(&F, 30, PPC_EAPOL_MKA, 0, 0, 0, "\x01", 1, 0);
    feed(1 * S);
    feed(3 * S);
    check("MKA from the switch: one note, its count rising, and no request", events(PPC_PK_DOT1X_MKA, &e) == 1 && e.count == 2 &&
                                                                                 strcmp(e.mac, "00:00:5e:00:53:1e") == 0 &&
                                                                                 T().eap_req == 0 && T().eapol == 3);
    ppc_port_set_self(P, NULL);
}

/* ---- IPv6 -------------------------------------------------------------------------------- */

static void ra(unsigned id, unsigned flags, unsigned lifetime, unsigned net, uint32_t valid, uint32_t mtu, uint64_t at)
{
    pf_ra_frame(&F, id, flags, lifetime, net, valid, mtu);
    feed(at);
}

static void test_routers(void)
{
    struct ppc_evt_port_event e;
    struct ppc_evt_port_rtr rt;
    struct ppc_evt_port_pfx pf;
    uint8_t src[16];

    fresh();
    ra(1, 0, 1800, 1, 86400, 1500, 0);
    check("one router: no event", T().ra == 1 && T().routers == 1 && T().prefixes == 1 && ppc_port_event(P, 0, &e) == -1);
    ra(2, 0, 1800, 1, 86400, 1500, 10 * S);
    check("a second router with a lifetime: RA_SECOND, a note naming both",
          events(PPC_PK_RA_SECOND, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.a, "fe80::2") == 0 &&
              strcmp(e.b, "fe80::1") == 0 && strcmp(e.mac, "00:00:5e:00:53:02") == 0 && T().routers == 2);
    ra(1, 0, 1800, 1, 86400, 1500, 20 * S);
    check("the first router again: not a second", count_of(PPC_PK_RA_SECOND) == 1);
    ra(2, 0, 1800, 1, 86400, 1500, 30 * S);
    check("the second again: counted", count_of(PPC_PK_RA_SECOND) == 2);
    ra(3, 0, 0, 0, 0, 0, 40 * S);
    check("lifetime 0: RA_ZERO and the router's flag, not a second default router",
          events(PPC_PK_RA_ZERO, &e) == 1 && strcmp(e.a, "fe80::3") == 0 && count_of(PPC_PK_RA_SECOND) == 2 &&
              ppc_port_rtr(P, 2, &rt) == 0 && (rt.rflags & PPC_PR_ZERO) && rt.lifetime_s == 0);
    check("agreeing routers: no conflict", events(PPC_PK_RA_CONFLICT, NULL) == 0);
    ra(2, PPC_RA_M, 1800, 1, 86400, 1500, 50 * S);
    check("one says M, the others not: RA_CONFLICT (flags), a warning for each pair",
          events(PPC_PK_RA_CONFLICT, &e) == 2 && e.sev == PPC_NS_WARN && e.v1 == 1 && ppc_port_rtr(P, 1, &rt) == 0 &&
              (rt.rflags & PPC_PR_CONFLICT));
    ra(3, 0, 0, 1, 0, 0, 60 * S);
    {
        int prefix_conflicts = 0;
        uint32_t i;

        for (i = 0; ppc_port_event(P, i, &e) == 0; i++) {
            prefix_conflicts += e.kind == PPC_PK_RA_CONFLICT && e.v1 == 2;
        }
        check("one withdraws a prefix the others advertise: RA_CONFLICT (prefix) with each", prefix_conflicts == 2);
    }
    ra(1, 0, 1800, 1, 86400, 1400, 70 * S);
    {
        int mtu = 0;
        uint32_t i;

        for (i = 0; ppc_port_event(P, i, &e) == 0; i++) {
            mtu += e.kind == PPC_PK_RA_CONFLICT && e.v1 == 3;
        }
        check("different MTUs: RA_CONFLICT (MTU)", mtu == 1);
    }
    check("the routers by first seen, with their figures",
          ppc_port_rtr(P, 0, &rt) == 0 && strcmp(rt.ip, "fe80::1") == 0 && strcmp(rt.mac, "00:00:5e:00:53:01") == 0 &&
              rt.lifetime_s == 1800 && rt.mtu == 1400 && rt.hop_limit == 64 && rt.prefixes_n == 1 && rt.count == 3 &&
              rt.first_us == 0 && rt.last_us == 70000000 && ppc_port_rtr(P, 1, &rt) == 0 &&
              strcmp(rt.ip, "fe80::2") == 0 && rt.raflags == PPC_RA_M && ppc_port_rtr(P, 3, &rt) == -1);
    check("the prefix: its routers, who said it last",
          ppc_port_pfx(P, 0, &pf) == 0 && strcmp(pf.prefix, "2001:db8:1::") == 0 && pf.len == 64 && pf.routers == 3 &&
              pf.valid_s == 86400 && pf.preferred_s == 43200 && pf.pflags == 0xc0 && strcmp(pf.router, "fe80::1") == 0 &&
              ppc_port_pfx(P, 1, &pf) == -1);
    pf_ll6(src, 9);
    {
        uint32_t ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 9, src, PF_ALLNODES, 64, 0);

        pf_ra_fixed(&F, 0, 1800);
        pf_icmp6_end(&F, ip);
        feed(80 * S);
        pf_gua6(src, 1, 9);
        ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 9, src, PF_ALLNODES, 255, 0);
        pf_ra_fixed(&F, 0, 1800);
        pf_icmp6_end(&F, ip);
        feed(81 * S);
        check("an RA with hop limit 64, or from a global address, is no router's: bad",
              T().bad == 2 && T().routers == 3 && T().ra == 10);
        pf_ll6(src, 9);
        ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, 9, src, PF_ALLNODES, 255, 0);
        fb_put(&F, "\x85\x00\x00\x00\x00\x00\x00\x00", 8);
        pf_icmp6_end(&F, ip);
        feed(82 * S);
        check("a router solicitation is counted", T().rs == 1);
    }
}

static void test_claims(void)
{
    struct ppc_evt_port_event e;
    uint8_t a10[16];
    uint8_t a20[16];
    uint8_t a30[16];

    fresh();
    pf_gua6(a10, 0, 0x10);
    pf_gua6(a20, 0, 0x20);
    pf_gua6(a30, 0, 0x30);
    pf_nsna_frame(&F, 136, 0x10, a10, a10, 0x10, PPC_NA_O, 255);
    feed(0);
    pf_nsna_frame(&F, 136, 0x10, a10, a10, 0x10, PPC_NA_O, 255);
    feed(5 * S);
    check("one MAC claims an address: no event", T().na == 2 && ppc_port_event(P, 0, &e) == -1);
    pf_nsna_frame(&F, 136, 0x11, a10, a10, 0x11, PPC_NA_O, 255);
    feed(30 * S);
    check("another MAC claims it within a minute: ND_DUPLICATE, a warning",
          events(PPC_PK_ND_DUPLICATE, &e) == 1 && e.sev == PPC_NS_WARN && strcmp(e.a, "2001:db8::10") == 0 &&
              strcmp(e.mac, "00:00:5e:00:53:11") == 0 && strcmp(e.mac2, "00:00:5e:00:53:10") == 0 && e.seq2 == 2);
    pf_nsna_frame(&F, 136, 0x12, a10, a10, 0x12, PPC_NA_O, 255);
    feed(30 * S + PPC_PORT_DUP_NS + 1);
    check("a third after more than a minute of silence: a hand-over, not a duplicate", count_of(PPC_PK_ND_DUPLICATE) == 1);
    pf_nsna_frame(&F, 135, 0x13, PF_UNSPEC, a10, 0, 0, 255);
    feed(100 * S);
    check("a DAD probe from another MAC for a claimed address: ND_DAD, a warning",
          events(PPC_PK_ND_DAD, &e) == 1 && e.sev == PPC_NS_WARN && strcmp(e.a, "2001:db8::10") == 0 &&
              strcmp(e.mac, "00:00:5e:00:53:12") == 0 && strcmp(e.mac2, "00:00:5e:00:53:13") == 0 && T().dad == 1);
    pf_nsna_frame(&F, 135, 0x12, PF_UNSPEC, a10, 0, 0, 255);
    feed(101 * S);
    pf_nsna_frame(&F, 135, 0x13, PF_UNSPEC, a30, 0, 0, 255);
    feed(102 * S);
    check("its own probe, or one for an address nobody claims: counted, no event",
          T().dad == 3 && count_of(PPC_PK_ND_DAD) == 1);
    pf_nsna_frame(&F, 135, 0x20, a20, a10, 0x20, 0, 255);
    feed(110 * S);
    pf_nsna_frame(&F, 136, 0x21, a20, a20, 0x21, 0, 255);
    feed(115 * S);
    check("an NS's source link-layer option claims its source address", events(PPC_PK_ND_DUPLICATE, NULL) == 2);
    ppc_port_blind(P);
    pf_nsna_frame(&F, 136, 0x22, a20, a20, 0x22, 0, 255);
    feed(120 * S);
    check("after frames passed unseen, a change of MAC is not judged", events(PPC_PK_ND_DUPLICATE, NULL) == 2);
    pf_nsna_frame(&F, 136, 0x23, a20, a20, 0x23, 0, 64);
    feed(125 * S);
    check("an NA with hop limit 64 is bad, claims nothing", T().bad == 1 && events(PPC_PK_ND_DUPLICATE, NULL) == 2);
}

/* A redirect as a router at link-local fe80::<id> sends one. */
static void redirect(unsigned id, const uint8_t *src, const uint8_t *hop, const uint8_t *dst, unsigned hops, unsigned cut)
{
    uint32_t ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, id, src, PF_ALLNODES, hops, 0);
    unsigned i;

    fb_u8(&F, 137);
    for (i = 0; i < 7u; i++) {
        fb_u8(&F, 0);
    }
    for (i = 0; i < 16u; i++) {
        fb_u8(&F, hop[i]);
    }
    for (i = 0; i < 16u - cut; i++) {
        fb_u8(&F, dst[i]);
    }
    pf_icmp6_end(&F, ip);
}

static void solicit(unsigned id, const uint8_t *src)
{
    uint32_t ip = pf_icmp6_begin(&F, PF_ALLNODES_MAC, id, src, PF_ALLNODES, 255, 0);
    unsigned i;

    fb_u8(&F, 133);
    for (i = 0; i < 7u; i++) {
        fb_u8(&F, 0);
    }
    pf_icmp6_end(&F, ip);
}

/* What this device asks and nobody answers, a probe that is answered, and
 * redirects (phase 6). */
static void test_nd(void)
{
    struct ppc_evt_port_event e;
    uint8_t me[16];
    uint8_t x[16];
    uint8_t y[16];
    uint8_t ll[16];
    uint8_t ll2[16];
    unsigned i;

    printf("-- neighbour discovery --\n");
    pf_gua6(me, 0, 1);
    pf_gua6(x, 0, 0x50);
    pf_gua6(y, 0, 0x51);
    memset(ll, 0, 16), ll[0] = 0xfe, ll[1] = 0x80, ll[15] = 9;
    memcpy(ll2, ll, 16), ll2[15] = 10;

    fresh();
    for (i = 0; i < 3; i++) {
        pf_nsna_frame(&F, 135, 1, me, x, 1, 0, 255);
        feed_as(i * S, 1, 0);
    }
    ppc_port_tick(P, 3 * S);
    check("three solicitations, a second after the last: not judged yet", count_of(PPC_PK_ND_NO_REPLY) == 0);
    ppc_port_tick(P, 4 * S);
    check("two seconds after: no reply, a note, with the first of them",
          events(PPC_PK_ND_NO_REPLY, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.a, "2001:db8::50") == 0 && e.seq == 1 && e.v1 == 0);
    ppc_port_tick(P, 6 * S);
    check("said once", count_of(PPC_PK_ND_NO_REPLY) == 1);
    for (i = 0; i < 3; i++) {
        pf_nsna_frame(&F, 135, 1, me, y, 1, 0, 255);
        feed_as((20 + i) * S, 1, 0);
    }
    pf_nsna_frame(&F, 136, 0x51, y, y, 0, PPC_NA_S, 255);
    feed(23 * S);
    ppc_port_tick(P, 30 * S);
    check("answered, without its MAC in it: nothing", events(PPC_PK_ND_NO_REPLY, NULL) == 1);
    for (i = 0; i < 4; i++) {
        pf_nsna_frame(&F, 135, 0x60, x, y, 0x60, 0, 255);
        feed((40 + i) * S);
    }
    ppc_port_tick(P, 50 * S);
    check("another device's questions are not judged: their answers do not pass here", events(PPC_PK_ND_NO_REPLY, NULL) == 1);
    for (i = 0; i < 2; i++) {
        pf_nsna_frame(&F, 135, 1, me, y, 1, 0, 255);
        feed_as((60 + i) * S, 1, 0);
    }
    ppc_port_tick(P, 70 * S);
    check("asked twice: not enough to say", events(PPC_PK_ND_NO_REPLY, NULL) == 1);
    for (i = 0; i < 3; i++) {
        pf_nsna_frame(&F, 135, 1, me, y, 1, 0, 255);
        feed_as((80 + i) * S, 1, 0);
    }
    ppc_port_blind(P);
    ppc_port_tick(P, 90 * S);
    check("frames passed unseen: let go", events(PPC_PK_ND_NO_REPLY, NULL) == 1);

    fresh();
    ra(1, 0, 1800, 0, 1800, 1500, 0);
    for (i = 0; i < 9; i++) { /* it goes on asking */
        pf_nsna_frame(&F, 135, 1, me, x, 1, 0, 255);
        feed_as((1 + i) * S, 1, 0);
        ppc_port_tick(P, (1 + i) * S);
    }
    check("asked without a pause: said while it asks", count_of(PPC_PK_ND_NO_REPLY) == 1);

    fresh();
    pf_nsna_frame(&F, 135, 0x71, PF_UNSPEC, x, 0, 0, 255);
    feed(0);
    pf_nsna_frame(&F, 136, 0x72, x, x, 0x72, PPC_NA_O, 255);
    feed(1 * S);
    check("a probe answered: the address is in use, a note with both MACs and both packets",
          events(PPC_PK_ND_DEFENDED, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.a, "2001:db8::50") == 0 &&
              strcmp(e.mac, "00:00:5e:00:53:72") == 0 && strcmp(e.mac2, "00:00:5e:00:53:71") == 0 && e.seq == 2 && e.seq2 == 1);
    pf_nsna_frame(&F, 135, 0x71, PF_UNSPEC, y, 0, 0, 255);
    feed(10 * S);
    pf_nsna_frame(&F, 136, 0x71, y, y, 0x71, PPC_NA_O, 255);
    feed(11 * S);
    check("the prober's own claim after its probe: ordinary", events(PPC_PK_ND_DEFENDED, NULL) == 1);
    pf_nsna_frame(&F, 135, 0x73, PF_UNSPEC, me, 0, 0, 255);
    feed(20 * S);
    pf_nsna_frame(&F, 136, 0x74, me, me, 0x74, PPC_NA_O, 255);
    feed(20 * S + PPC_PORT_DAD_NS + 1);
    check("a claim long after a probe does not answer it", events(PPC_PK_ND_DEFENDED, NULL) == 1);

    fresh();
    solicit(1, me);
    feed(0);
    ppc_port_tick(P, 30 * S);
    check("another device asks for a router: not judged", T().rs == 1 && count_of(PPC_PK_RS_NO_RA) == 0);
    feed_as(40 * S, 1, 0);
    feed_as(44 * S, 1, 0);
    ppc_port_tick(P, 49 * S);
    check("this device asks: not judged before ten seconds", count_of(PPC_PK_RS_NO_RA) == 0);
    ppc_port_tick(P, 50 * S);
    ppc_port_tick(P, 90 * S);
    check("then no router answered: a note, once", events(PPC_PK_RS_NO_RA, &e) == 1 && e.sev == PPC_NS_NOTE && e.count == 1 && e.seq == 2);
    fresh();
    solicit(1, me);
    feed_as(0, 1, 0);
    ra(1, 0, 1800, 0, 1800, 1500, 3 * S);
    ppc_port_tick(P, 60 * S);
    check("a router answered: nothing", count_of(PPC_PK_RS_NO_RA) == 0);

    fresh();
    redirect(9, ll, ll2, x, 255, 0);
    feed(0);
    check("a redirect: a note with the destination, the hop and the router's MAC",
          events(PPC_PK_ND_REDIRECT, &e) == 1 && e.sev == PPC_NS_NOTE && strcmp(e.a, "2001:db8::50") == 0 &&
              strcmp(e.b, "fe80::a") == 0 && strcmp(e.mac, "00:00:5e:00:53:09") == 0 && T().bad == 0);
    redirect(9, ll, x, x, 255, 0);
    feed(1 * S);
    check("one that says the destination is on the link", events(PPC_PK_ND_REDIRECT, NULL) == 2);
    redirect(9, ll, ll2, x, 64, 0);
    feed(2 * S);
    redirect(9, me, ll2, x, 255, 0);
    feed(3 * S);
    redirect(9, ll, me, x, 255, 0);
    feed(4 * S);
    redirect(9, ll, ll2, PF_ALLNODES, 255, 0);
    feed(5 * S);
    redirect(9, ll, ll2, x, 255, 1);
    feed(6 * S);
    check("from off the link, from no router's address, to a hop that can't be, about a group, and cut: bad, no event",
          T().bad == 5 && events(PPC_PK_ND_REDIRECT, NULL) == 2);
}

static void test_dhcp6(void)
{
    struct ppc_evt_port_event e;
    struct ppc_evt_port_d6 d;

    fresh();
    pf_d6_frame(&F, PPC_D6_SOLICIT, 1, 0x31, 0, 0, 0);
    feed(0);
    pf_d6_frame(&F, PPC_D6_ADVERTISE, 1, 0x31, 0x41, 0x100, 1);
    feed(10 * MS);
    pf_d6_frame(&F, PPC_D6_REQUEST, 2, 0x31, 0x41, 0x100, 0);
    feed(20 * MS);
    pf_d6_frame(&F, PPC_D6_REPLY, 2, 0x31, 0x41, 0x100, 1);
    feed(30 * MS);
    pf_d6_frame(&F, PPC_D6_REPLY, 2, 0x31, 0x41, 0x100, 1);
    feed(40 * MS);
    check("SOLICIT, ADVERTISE, REQUEST, REPLY: two exchanges, one completed, one server, no event",
          T().d6_msgs == 5 && T().d6_tx == 2 && T().d6_complete == 1 && T().d6_servers == 1 &&
              ppc_port_event(P, 0, &e) == -1);
    check("the server's row: its DUID's type and length only, its address, what it gave",
          ppc_port_d6(P, 0, &d) == 0 && d.duid_type == 3 && d.duid_len == 10 && strcmp(d.ip, "fe80::41") == 0 &&
              strcmp(d.mac, "00:00:5e:00:53:41") == 0 && d.advertises == 1 && d.replies == 2 &&
              strcmp(d.dns, "2001:db8::53") == 0 && d.seq == 5 && d.first_us == 10000 && ppc_port_d6(P, 1, &d) == -1);
    pf_d6_frame(&F, PPC_D6_ADVERTISE, 1, 0x31, 0x42, 0x200, 0);
    feed(50 * MS);
    check("a second server DUID answers: D6_SERVERS, a warning naming both",
          events(PPC_PK_D6_SERVERS, &e) == 1 && e.sev == PPC_NS_WARN && strcmp(e.a, "fe80::42") == 0 &&
              strcmp(e.b, "fe80::41") == 0 && strcmp(e.mac, "00:00:5e:00:53:42") == 0 && T().d6_servers == 2);
    pf_d6_frame(&F, PPC_D6_ADVERTISE, 1, 0x31, 0x43, 0, 0);
    feed(60 * MS);
    pf_d6_frame(&F, PPC_D6_ADVERTISE, 1, 0x31, 0x44, 0, 0);
    feed(70 * MS);
    pf_d6_frame(&F, PPC_D6_ADVERTISE, 1, 0x31, 0x45, 0, 0);
    feed(80 * MS);
    check("a fifth server: told, the table keeps the first four",
          T().d6_servers == 4 && events(PPC_PK_D6_SERVERS, NULL) == 4 && ppc_port_d6(P, 3, &d) == 0 &&
              strcmp(d.ip, "fe80::44") == 0 && ppc_port_d6(P, 4, &d) == -1);
    fb_reset(&F);
    {
        uint8_t src[16];
        uint32_t ip;
        uint32_t udp;

        pf_ll6(src, 0x31);
        udp = pf_d6_begin(&F, 0x31, src, PF_D6_MAC, PF_D6_GROUP, 0, &ip);
        fb_u8(&F, 0);
        fb_zero(&F, 3);
        pf_d6_end(&F, ip, udp);
        feed(90 * MS);
    }
    check("a DHCPv6 message that does not parse is bad", T().bad == 1 && T().d6_msgs == 10);
}

/* ---- the bounds, the order, the API ---------------------------------------------------- */

static int rows_clean(void)
{
    struct ppc_evt_port_nbr nb;
    struct ppc_evt_port_stp st;
    struct ppc_evt_port_vlan vl;
    struct ppc_evt_port_rtr rt;
    struct ppc_evt_port_pfx pf;
    struct ppc_evt_port_d6 d6;
    struct ppc_evt_port_event ev;
    struct ppc_evt_port_dot1x x;
    uint32_t i;
    int ok = 1;
    uint32_t k;

    for (i = 0; i < 40; i++) {
        if (ppc_port_nbr(P, i, &nb) == 0) {
            ok &= i < PPC_PORT_WIRE_NBRS && printable(nb.mac, sizeof(nb.mac)) && printable(nb.chassis, sizeof(nb.chassis)) &&
                  printable(nb.port, sizeof(nb.port)) && printable(nb.name, sizeof(nb.name)) &&
                  printable(nb.port_desc, sizeof(nb.port_desc)) && printable(nb.sys_desc, sizeof(nb.sys_desc)) &&
                  printable(nb.platform, sizeof(nb.platform)) && printable(nb.mgmt, sizeof(nb.mgmt)) &&
                  printable(nb.vtp, sizeof(nb.vtp)) && nb.vlans_n <= PPC_L2C_VLANS;
            for (k = 0; k < PPC_L2C_VLANS; k++) {
                ok &= printable(nb.vlan_name[k], sizeof(nb.vlan_name[k]));
            }
        }
        if (ppc_port_stp(P, i, &st) == 0) {
            ok &= i < PPC_PORT_WIRE_STP && printable(st.bridge, sizeof(st.bridge)) && printable(st.root, sizeof(st.root)) &&
                  printable(st.mac, sizeof(st.mac)) && printable(st.mst_name, sizeof(st.mst_name));
        }
        if (ppc_port_vlan(P, i, &vl) == 0) {
            ok &= i < PPC_PORT_WIRE_VLANS && vl.vid <= 4095;
        }
        if (ppc_port_rtr(P, i, &rt) == 0) {
            ok &= i < PPC_PORT_WIRE_RTRS && printable(rt.ip, sizeof(rt.ip)) && printable(rt.mac, sizeof(rt.mac)) &&
                  printable(rt.dns, sizeof(rt.dns));
        }
        if (ppc_port_pfx(P, i, &pf) == 0) {
            ok &= i < PPC_PORT_WIRE_PFX && printable(pf.prefix, sizeof(pf.prefix)) &&
                  printable(pf.router, sizeof(pf.router)) && pf.routers <= PPC_PORT_ROUTERS;
        }
        if (ppc_port_d6(P, i, &d6) == 0) {
            ok &= i < PPC_PORT_WIRE_D6 && printable(d6.ip, sizeof(d6.ip)) && printable(d6.dns, sizeof(d6.dns));
        }
        if (ppc_port_event(P, i, &ev) == 0) {
            ok &= i < PPC_PORT_EVENTS && ev.kind > PPC_PK_NONE && ev.kind < PPC_PK_COUNT && ev.sev <= PPC_NS_WARN &&
                  ev.count >= 1 && printable(ev.a, sizeof(ev.a)) && printable(ev.b, sizeof(ev.b)) &&
                  printable(ev.mac, sizeof(ev.mac)) && printable(ev.mac2, sizeof(ev.mac2));
        }
    }
    if (ppc_port_dot1x(P, &x) == 0) {
        ok &= printable(x.auth_mac, sizeof(x.auth_mac)) && x.methods_n <= PPC_PORT_EAP_METHODS;
    }
    return ok;
}

static void test_bounds(void)
{
    struct ppc_port_totals t;
    struct ppc_evt_port_event ev[PPC_PORT_EVENTS];
    uint32_t i;
    uint32_t n;
    char name[48];

    fresh();
    for (i = 0; i < 5000; i++) {
        snprintf(name, sizeof(name), "sw-%u.example.net", i);
        lldp(1000 + i, 1000 + i, "Gi1/0/1", 120, name, PPC_CAP_BRIDGE, 1 + i % 4094, 0, (uint64_t)i * MS);
    }
    t = T();
    check("5,000 LLDP senders through 8 places: the rest let go and counted",
          t.nbrs == PPC_PORT_NBRS && t.lldp == 5000 && t.replaced >= 5000 - PPC_PORT_NBRS && t.vlans <= PPC_PORT_VLANS);
    for (i = 0; i < 5000; i++) {
        bpdu(1000 + i, 0, 0, 0, 1, 0x8000, 1000 + i, 0, 10 * S + i * MS);
    }
    check("5,000 bridges through 4 places", T().bridges == PPC_PORT_BRIDGES && T().stp == 5000);
    for (i = 0; i < 5000; i++) {
        fb_reset(&F);
        pf_eth(&F, MAC_B, MAC_A, 0x0800, 1 + i % 4094, i & 7u);
        fb_zero(&F, 46);
        feed(20 * S + i * MS);
    }
    check("5,000 tagged frames on 4,094 VLANs through 16 places", T().vlans == PPC_PORT_VLANS && T().tagged == 5000);
    for (i = 0; i < 5000; i++) {
        ra(1000 + i, i & 1 ? PPC_RA_O : 0, 1800, 1000 + i, 600, 1280 + i % 7, 30 * S + i * MS);
    }
    check("5,000 routers and prefixes through 8 and 16 places",
          T().routers == PPC_PORT_ROUTERS && T().prefixes == PPC_PORT_PREFIXES && T().ra == 5000);
    for (i = 0; i < 5000; i++) {
        uint8_t a[16];

        pf_gua6(a, 0, 0x1000 + i);
        pf_nsna_frame(&F, 136, 1000 + i, a, a, 1000 + i, 0, 255);
        feed(40 * S + i * MS);
        pf_gua6(a, 0, 0x1000 + (i * 7919u) % 5000u);
        pf_nsna_frame(&F, 136, 9000 + i, a, a, 9000 + i, 0, 255);
        feed(40 * S + i * MS + 1);
    }
    check("10,000 address claims through 64 places", T().na == 10000);
    for (i = 0; i < 5000; i++) {
        pf_d6_frame(&F, PPC_D6_SOLICIT, i, 1000 + i, 0, 0, 0);
        feed(50 * S + i * MS);
        pf_d6_frame(&F, PPC_D6_REPLY, i, 1000 + i, 2000 + i, 0, 0);
        feed(50 * S + i * MS + 1);
    }
    t = T();
    check("5,000 exchanges through 32 places, 5,000 servers through 4",
          t.d6_tx == 5000 && t.d6_complete == 5000 && t.d6_servers == PPC_PORT_D6SRV);
    for (i = 0; i < 5000; i++) {
        pf_eapol_frame(&F, 1000 + i, 0, PPC_EAP_REQUEST, 1, i & 1 ? 1 : 25 + i % 30, NULL, 0, 0);
        feed(60 * S + i * MS);
    }
    {
        struct ppc_evt_port_dot1x x;

        check("5,000 authenticators: the summary holds, four methods at most",
              ppc_port_dot1x(P, &x) == 0 && x.requests == 5000 && x.methods_n == PPC_PORT_EAP_METHODS);
    }
    t = T();
    check("the events are a ring of 24: the rest counted lost",
          t.events_warn + t.events_note == PPC_PORT_EVENTS && t.events_lost > 0);
    for (n = 0; n < PPC_PORT_EVENTS && ppc_port_event(P, n, &ev[n]) == 0; n++) {
    }
    {
        int ordered = n == PPC_PORT_EVENTS;

        for (i = 1; i < n; i++) {
            ordered &= ev[i - 1].sev > ev[i].sev || (ev[i - 1].sev == ev[i].sev && ev[i - 1].last_us >= ev[i].last_us);
        }
        check("warnings first, then the newest first", ordered && ev[0].sev == PPC_NS_WARN);
    }
    check("every row inside the wire's sizes, every text printable", rows_clean());
    ppc_port_blind(P);
    ppc_port_tick(P, 1000 * S);
    check("blind and tick over full tables", T().blinded == 1 && rows_clean());
}

static void test_api(void)
{
    struct ppc_port_totals t;
    struct ppc_evt_port_id id;
    struct ppc_evt_port_nbr nb;
    struct ppc_evt_port_dot1x x;
    struct ppc_record r;
    uint32_t b = ppc_port_bytes();

    memset(&r, 0, sizeof(r));

    check("the tables' size is told, one allocation of it", b > 1000 && b < 65536 && b == ppc_port_bytes());
    ppc_port_frame(NULL, &r, F.b, F.n, 0, 1);
    ppc_port_tick(NULL, 1);
    ppc_port_blind(NULL);
    ppc_port_set_self(NULL, NULL);
    ppc_port_set_joined(NULL, 1);
    ppc_port_totals(NULL, &t);
    check("NULL is no PORT, quietly",
          t.lldp == 0 && ppc_port_identity(NULL, &id) == 0 && id.src == 0 && ppc_port_nbr(NULL, 0, &nb) == -1 &&
              ppc_port_dot1x(NULL, &x) == -1);
    ppc_port_free(NULL);
    fresh();
    ppc_port_set_joined(P, PPC_PJ_ALL | PPC_PJ_TRIED);
    check("the groups joined are in the totals", T().joined == (PPC_PJ_ALL | PPC_PJ_TRIED));
    lldp(1, 1, "Gi1/0/1", 120, "sw.example.net", PPC_CAP_BRIDGE, 0, 0, 0);
    {
        struct ppc_frame fr = { F.b, F.n, F.n, 0, PPC_PKT_UNKNOWN };

        ppc_decode(&fr, &r);
        r.flags |= PPC_F_AIR;
        ppc_port_frame(P, &r, F.b, F.n, 14, 99);
        r.flags &= (uint16_t)~PPC_F_AIR;
        ppc_port_frame(P, &r, F.b, 13, 14, 100);
        ppc_port_frame(P, &r, NULL, F.n, 14, 101);
    }
    check("an AIR record, a runt and no bytes are not looked at", T().lldp == 1 && T().untagged == 1);
}

/* Audit M7: a port that speaks CDP alone. Power Available (0x001a) is power
 * the switch allocated this port; Power Consumption (0x0010) is the switch's
 * own draw and no power advertised for the port. */
static void test_cdp_power(void)
{
    struct ppc_evt_port_id id;
    struct ppc_evt_port_nbr nb;
    struct pf_cdp x;

    fresh();
    memset(&x, 0, sizeof(x));
    x.src = 5;
    x.device = "sw-b.example.net";
    x.port = "GigabitEthernet1/0/3";
    x.caps = 0x08;
    x.native = 30;
    x.mgmt4 = 3;
    x.avail_mw = 15400;
    pf_cdp_frame(&F, &x);
    feed(1 * S);
    ppc_port_identity(P, &id);
    check("M7: CDP's Power Available: power ADVERTISED, 15.4 W allocated to the port",
          id.src == PPC_PS_CDP && (id.poe & PPC_POE_ADVERTISED) && (id.poe & PPC_POE_ALLOC) && id.poe_alloc_dw == 154 &&
              ppc_port_nbr(P, 0, &nb) == 0 && (nb.poe & PPC_POE_ALLOC) && nb.poe_alloc_dw == 154);
    fresh();
    x.avail_mw = 0;
    x.used_mw = 15400;
    pf_cdp_frame(&F, &x);
    feed(1 * S);
    ppc_port_identity(P, &id);
    check("M7: CDP's Power Consumption alone: no power advertised for the port, nothing allocated",
          id.src == PPC_PS_CDP && id.poe == 0 && id.poe_alloc_dw == 0);
}

/* Audit M8: a trunk where one switch sends PVST+ BPDUs for more VLANs than
 * the bridge list holds (PPC_PORT_BRIDGES), each VLAN's root id carrying the
 * VLAN in its priority, as PVST+ does. Every VLAN's root then changes. */
static int pvst_roots(unsigned vlans)
{
    struct pf_bpdu b;
    unsigned round;
    unsigned v;
    uint64_t at = 0;

    fresh();
    for (round = 0; round < 3; round++) {
        for (v = 1; v <= vlans; v++) {
            memset(&b, 0, sizeof(b));
            b.src = 20;
            b.version = 0;
            b.type = 0;
            b.root_prio = 0x8000 + 10 * v;
            b.root = round < 2 ? 1 : 2; /* the third round: a new root on every VLAN */
            b.cost = 4;
            b.bridge_prio = 0x8000 + 10 * v;
            b.bridge = 20;
            b.port_id = 0x8001;
            b.pvst_vlan = 10 * v;
            pf_bpdu_frame(&F, &b);
            feed(at);
            at += S / 10;
        }
    }
    return events(PPC_PK_STP_ROOT, NULL);
}

static void test_stp_many_vlans(void)
{
    struct ppc_evt_port_event e;
    int n4 = pvst_roots(4);
    int n5 = pvst_roots(5);
    int n12 = pvst_roots(12);

    check("M8: PVST+ on 4 VLANs: 4 root changes", n4 == 4);
    check("M8: on 5 VLANs, more than the bridge list holds: still 5 root changes, not 0", n5 == 5);
    check("M8: on 12 VLANs: 12 root changes, each naming its VLAN's new and old root",
          n12 == 12 && events(PPC_PK_STP_ROOT, &e) == 12 && strncmp(e.a, e.b, 5) == 0 && strcmp(e.a, e.b) != 0 &&
              e.seq2 != 0 && e.seq2 < e.seq);
    check("M8: and the bridge list stays as long as it is, one bridge", T().bridges == PPC_PORT_BRIDGES);
}

/* Each vendor's shape as the only neighbour: what PORT's row and identity say. */
static void test_vendors(void)
{
    char what[240];
    unsigned i;

    for (i = 0; i < PF_VENDORS; i++) {
        const struct pf_vendor *v = &PF_VENDOR[i];
        struct ppc_evt_port_nbr nb;
        struct ppc_evt_port_event e;
        struct ppc_evt_port_id id;

        fresh();
        pf_vendor_frame(&F, i);
        feed(1 * S);
        pf_vendor_frame(&F, i);
        feed(31 * S);
        memset(&id, 0, sizeof(id));
        ppc_port_identity(P, &id);
        snprintf(what, sizeof(what), "synthetic, %s: one neighbour, its row and its identity, no event of it said twice", v->what);
        check(what, ppc_port_nbr(P, 0, &nb) == 0 && ppc_port_nbr(P, 1, &nb) != 0 && ppc_port_nbr(P, 0, &nb) == 0 &&
                        nb.proto == (v->cdp ? PPC_L2C_CDP : PPC_L2C_LLDP) && nb.count == 2 &&
                        strcmp(nb.chassis, v->chassis) == 0 && strcmp(nb.port, v->port) == 0 && strcmp(nb.name, v->name) == 0 &&
                        strcmp(nb.mgmt, v->mgmt) == 0 && nb.pvid == v->vlan && nb.voice_vlan == v->voice && nb.caps == v->caps &&
                        strcmp(id.port, v->port) == 0 && T().bad == 0 && !events(PPC_PK_NBR_CHANGED, &e));
        if (i == 1) {
            check("synthetic, ProCurve manner: PSE power, class 0, no watt made up",
                  (nb.poe & (PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_CLASS)) ==
                          (PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_CLASS) &&
                      nb.poe_class == 0 && !(nb.poe & PPC_POE_ALLOC));
        }
        if (i == 5) {
            check("synthetic, a neighbour that says nothing of what it is, is not called infrastructure", !(nb.caps & PPC_CAP_INFRA));
        }
    }
    /* one switch heard over both protocols */
    fresh();
    pf_vendor_frame(&F, 0);
    feed(1 * S);
    pf_vendor_frame(&F, 9);
    feed(2 * S);
    pf_vendor_frame(&F, 0);
    feed(31 * S);
    {
        struct ppc_evt_port_event e;

        check("synthetic, IOS manner over LLDP and CDP: the same VLAN from both is no mismatch, and it is not two switches",
              !events(PPC_PK_VLAN_MISMATCH, &e) && !events(PPC_PK_NBR_MANY, &e));
    }
}

int main(void)
{
    test_vendors();
    test_neighbours();
    test_primary();
    test_cdp_power();
    test_stp_many_vlans();
    test_many_and_vlans();
    test_stp();
    test_dot1x();
    test_dot1x_open();
    test_routers();
    test_claims();
    test_nd();
    test_dhcp6();
    test_bounds();
    test_api();
    ppc_port_free(P);
    printf("ppc_port_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
