/*
 * Frame builders for PORT's tests (tests/ppc_l2ctl_test.c, ppc_nd6_test.c,
 * ppc_port_test.c, ppc_mkfixtures.c, ppc_fuzz.c): LLDP, CDP, BPDUs, EAPOL,
 * Neighbor Discovery and DHCPv6, laid out as real switches, routers and
 * servers send them. Header-only and static.
 *
 * Documentation values only: MACs 00:00:5e:00:53:xx (RFC 7042) and, for
 * many senders, 02:00:5e:xx:xx:xx; 192.0.2.0/24; 2001:db8::/32 and fe80::;
 * names under example.net.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_PORTFRAMES_H
#define PPC_PORTFRAMES_H

#include "ppc_testframes.h"

#include <stdint.h>
#include <string.h>

static const uint8_t PF_LLDP_DST[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e };
static const uint8_t PF_PAE_DST[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 };
static const uint8_t PF_STP_DST[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 };
static const uint8_t PF_CDP_DST[6] = { 0x01, 0x00, 0x0c, 0xcc, 0xcc, 0xcc };
static const uint8_t PF_PVST_DST[6] = { 0x01, 0x00, 0x0c, 0xcc, 0xcc, 0xcd };
static const uint8_t PF_ALLNODES_MAC[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x01 };
static const uint8_t PF_D6_MAC[6] = { 0x33, 0x33, 0x00, 0x01, 0x00, 0x02 };
static const uint8_t PF_ALLNODES[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
static const uint8_t PF_D6_GROUP[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 2 };
static const uint8_t PF_UNSPEC[16];

/* 00:00:5e:00:53:id for id < 256; 02:00:5e:hh:mm:ll beyond. */
static inline void pf_mac(uint8_t *m, unsigned id)
{
    if (id < 256) {
        m[0] = 0x00;
        m[1] = 0x00;
        m[2] = 0x5e;
        m[3] = 0x00;
        m[4] = 0x53;
        m[5] = (uint8_t)id;
    } else {
        m[0] = 0x02;
        m[1] = 0x00;
        m[2] = 0x5e;
        m[3] = (uint8_t)(id >> 16);
        m[4] = (uint8_t)(id >> 8);
        m[5] = (uint8_t)id;
    }
}

/* fe80::id and 2001:db8:<net>::<id>. */
static inline void pf_ll6(uint8_t *a, unsigned id)
{
    memset(a, 0, 16);
    a[0] = 0xfe;
    a[1] = 0x80;
    a[12] = (uint8_t)(id >> 24);
    a[13] = (uint8_t)(id >> 16);
    a[14] = (uint8_t)(id >> 8);
    a[15] = (uint8_t)id;
}

static inline void pf_gua6(uint8_t *a, unsigned net, unsigned id)
{
    memset(a, 0, 16);
    a[0] = 0x20;
    a[1] = 0x01;
    a[2] = 0x0d;
    a[3] = 0xb8;
    a[4] = (uint8_t)(net >> 8);
    a[5] = (uint8_t)net;
    a[12] = (uint8_t)(id >> 24);
    a[13] = (uint8_t)(id >> 16);
    a[14] = (uint8_t)(id >> 8);
    a[15] = (uint8_t)id;
}

/* An Ethernet header with up to two 802.1Q tags (vid 0: none; prio in the PCP). */
static inline void pf_eth(struct fb *f, const uint8_t *dst, const uint8_t *src, uint32_t et, unsigned vid,
                          unsigned prio)
{
    fb_put(f, dst, 6);
    fb_put(f, src, 6);
    if (vid) {
        fb_u16(f, 0x8100);
        fb_u16(f, (prio & 7u) << 13 | (vid & 0x0fffu));
    }
    fb_u16(f, et);
}

/* ---- LLDP ------------------------------------------------------------------------------ */

static inline void pf_tlv(struct fb *f, unsigned type, const void *v, uint32_t len)
{
    fb_u16(f, type << 9 | (len & 0x1ffu));
    if (len) {
        fb_put(f, v, len);
    }
}

static inline void pf_tlv_text(struct fb *f, unsigned type, const char *s)
{
    pf_tlv(f, type, s, (uint32_t)strlen(s));
}

static inline void pf_tlv_id(struct fb *f, unsigned type, unsigned sub, const void *v, uint32_t len)
{
    fb_u16(f, type << 9 | ((len + 1u) & 0x1ffu));
    fb_u8(f, sub);
    fb_put(f, v, len);
}

static inline void pf_org(struct fb *f, uint32_t oui, unsigned sub, const void *info, uint32_t ilen)
{
    fb_u16(f, 127u << 9 | ((ilen + 4u) & 0x1ffu));
    fb_u8(f, oui >> 16);
    fb_u8(f, oui >> 8);
    fb_u8(f, oui);
    fb_u8(f, sub);
    fb_put(f, info, ilen);
}

/* What one LLDPDU of the tests says. */
struct pf_lldp {
    unsigned src;          /* the frame's source MAC id */
    unsigned chassis;      /* chassis id: a MAC id */
    const char *port;      /* port id: an interface name */
    unsigned ttl;
    const char *name;      /* system name; NULL none */
    const char *port_desc;
    uint16_t caps;
    uint16_t caps_on;
    unsigned pvid;         /* 0 none */
    unsigned voice;        /* LLDP-MED voice VLAN, tagged, priority 5, DSCP 46; 0 none */
    unsigned mgmt4;        /* 192.0.2.<mgmt4>; 0 none */
    unsigned vid;          /* an 802.1Q tag on the frame; 0 none */
};

static inline void pf_lldp_frame(struct fb *f, const struct pf_lldp *x)
{
    uint8_t m[6];
    uint8_t b[16];

    fb_reset(f);
    pf_mac(m, x->src);
    pf_eth(f, PF_LLDP_DST, m, 0x88cc, x->vid, 0);
    pf_mac(m, x->chassis);
    pf_tlv_id(f, 1, 4, m, 6);
    pf_tlv_id(f, 2, 5, x->port, (uint32_t)strlen(x->port));
    b[0] = (uint8_t)(x->ttl >> 8);
    b[1] = (uint8_t)x->ttl;
    pf_tlv(f, 3, b, 2);
    if (x->ttl) {
        if (x->port_desc) {
            pf_tlv_text(f, 4, x->port_desc);
        }
        if (x->name) {
            pf_tlv_text(f, 5, x->name);
        }
        b[0] = (uint8_t)(x->caps >> 8);
        b[1] = (uint8_t)x->caps;
        b[2] = (uint8_t)(x->caps_on >> 8);
        b[3] = (uint8_t)x->caps_on;
        pf_tlv(f, 7, b, 4);
        if (x->mgmt4) {
            /* address string length, IPv4, 192.0.2.x, ifIndex numbering, ifIndex 1, no OID */
            const uint8_t mg[12] = { 5, 1, 192, 0, 2, (uint8_t)x->mgmt4, 2, 0, 0, 0, 1, 0 };

            pf_tlv(f, 8, mg, sizeof(mg));
        }
        if (x->pvid) {
            b[0] = (uint8_t)(x->pvid >> 8);
            b[1] = (uint8_t)x->pvid;
            pf_org(f, 0x0080c2, 1, b, 2);
        }
        if (x->voice) {
            uint32_t bits = 1u << 22 | (x->voice & 0x0fffu) << 9 | 5u << 6 | 46u;

            b[0] = 1;
            b[1] = (uint8_t)(bits >> 16);
            b[2] = (uint8_t)(bits >> 8);
            b[3] = (uint8_t)bits;
            pf_org(f, 0x0012bb, 2, b, 4);
        }
    }
    pf_tlv(f, 0, NULL, 0);
    fb_pad(f);
}

/* ---- CDP ------------------------------------------------------------------------------- */

static inline void pf_cdp_tlv(struct fb *f, unsigned type, const void *v, uint32_t len)
{
    fb_u16(f, type);
    fb_u16(f, len + 4u);
    fb_put(f, v, len);
}

struct pf_cdp {
    unsigned src;
    const char *device;
    const char *port;
    uint32_t caps;         /* CDP's bits */
    unsigned native;       /* 0 none */
    unsigned voice;        /* 0 none */
    unsigned ttl;
    unsigned mgmt4;        /* 0 none */
    unsigned avail_mw;     /* Power Available (0x001a), mW; 0 none */
    unsigned used_mw;      /* Power Consumption (0x0010), mW; 0 none */
};

static inline void pf_cdp_frame(struct fb *f, const struct pf_cdp *x)
{
    uint8_t m[6];
    uint8_t b[24];
    uint32_t len_at;

    fb_reset(f);
    pf_mac(m, x->src);
    fb_put(f, PF_CDP_DST, 6);
    fb_put(f, m, 6);
    len_at = f->n;
    fb_u16(f, 0);
    fb_u8(f, 0xaa);
    fb_u8(f, 0xaa);
    fb_u8(f, 0x03);
    fb_u8(f, 0x00);
    fb_u8(f, 0x00);
    fb_u8(f, 0x0c);
    fb_u16(f, 0x2000);
    fb_u8(f, 2);
    fb_u8(f, x->ttl ? x->ttl : 180);
    fb_u16(f, 0x1234); /* a checksum: not verified */
    pf_cdp_tlv(f, 0x0001, x->device, (uint32_t)strlen(x->device));
    if (x->mgmt4) {
        const uint8_t a[13] = { 0, 0, 0, 1, 1, 1, 0xcc, 0, 4, 192, 0, 2, (uint8_t)x->mgmt4 };

        pf_cdp_tlv(f, 0x0002, a, sizeof(a));
    }
    pf_cdp_tlv(f, 0x0003, x->port, (uint32_t)strlen(x->port));
    b[0] = (uint8_t)(x->caps >> 24);
    b[1] = (uint8_t)(x->caps >> 16);
    b[2] = (uint8_t)(x->caps >> 8);
    b[3] = (uint8_t)x->caps;
    pf_cdp_tlv(f, 0x0004, b, 4);
    pf_cdp_tlv(f, 0x0006, "example-platform", 16);
    if (x->native) {
        b[0] = (uint8_t)(x->native >> 8);
        b[1] = (uint8_t)x->native;
        pf_cdp_tlv(f, 0x000a, b, 2);
    }
    if (x->voice) {
        b[0] = 1;
        b[1] = (uint8_t)(x->voice >> 8);
        b[2] = (uint8_t)x->voice;
        pf_cdp_tlv(f, 0x000e, b, 3);
    }
    if (x->used_mw) {
        b[0] = (uint8_t)(x->used_mw >> 8);
        b[1] = (uint8_t)x->used_mw;
        pf_cdp_tlv(f, 0x0010, b, 2);
    }
    if (x->avail_mw) {
        /* request id, management id, available, most available (mW) */
        const uint8_t a[12] = { 0, 1, 0, 1, (uint8_t)(x->avail_mw >> 24), (uint8_t)(x->avail_mw >> 16),
                                (uint8_t)(x->avail_mw >> 8), (uint8_t)x->avail_mw, 0, 0, 0x75, 0x30 };

        pf_cdp_tlv(f, 0x001a, a, sizeof(a));
    }
    fb_set16(f, len_at, f->n - len_at - 2u);
    fb_pad(f);
}

/* ---- LLDP and CDP in the shapes of several vendors ---------------------------------------- *
 *
 * SYNTHETIC. No frame here was captured, and none is copied from a capture, a
 * vendor's document or another project's test data: each is built below from
 * the standards' layouts (IEEE 802.1AB with its 802.1, 802.3 and LLDP-MED
 * TLVs; CDP as this parser reads it), with documentation addresses and made-up
 * names. "in the manner of" says which family of equipment is commonly seen
 * to choose such identifiers, order and optional parts. That is ASSUMED: it
 * is a reason to test the shape, no claim about a product, and passing is no
 * hardware test. One is modelled on what a unit did hear (HP 2530,
 * docs/hardware/PACKETSHARK_ACCEPTANCE.md 10.4): port "7", VLAN 1, class 0. */
struct pf_vendor {
    const char *what;      /* the shape, for a test's line */
    int cdp;
    const char *chassis;   /* as PORT writes it; CDP: the device id */
    const char *port;
    const char *port_desc; /* CDP: the platform */
    const char *name;
    unsigned caps;         /* LLDP's bits, available */
    const char *mgmt;      /* the first management address of a known family; "" none */
    unsigned vlan;         /* PVID or native VLAN; 0 none */
    unsigned voice;        /* 0 none */
    unsigned flags;        /* PPC_L2C_F_* expected: CUT 0x08, MORE 0x10 */
};

#define PF_VENDORS 13u
static const struct pf_vendor PF_VENDOR[PF_VENDORS] = {
    { "IOS manner: the name before the port's description, a description of three lines, a TLV of its own", 0,
      "00:00:5e:00:53:80", "Gi1/0/24", "GigabitEthernet1/0/24", "sw-ios.example.net", 0x14, "192.0.2.11", 20, 30, 0x08 },
    { "ProCurve manner: a local port id that is only a number, class 0 power in the short TLV", 0,
      "00:00:5e:00:53:81", "7", "7", "sw-procurve", 0x04, "192.0.2.12", 1, 0, 0 },
    { "Junos manner: a local port id that is an index, the interface in the description, an OID after the address", 0,
      "00:00:5e:00:53:82", "513", "ge-0/0/1.0", "sw-junos", 0x14, "192.0.2.13", 40, 0, 0 },
    { "EOS manner: an IPv6 management address first, PVID 0, a 9236-byte frame size, link aggregation", 0,
      "00:00:5e:00:53:83", "Ethernet12", "", "sw-eos.example.net", 0x14, "2001:db8::14", 0, 0, 0 },
    { "RouterOS manner: a port inside its bridge, two addresses, nothing of 802.1 or 802.3", 0,
      "00:00:5e:00:53:84", "bridge/ether3", "", "rb-attic", 0x14, "192.0.2.15", 0, 0, 0 },
    { "small web-managed manner: the three TLVs the standard asks for and no more, the port id a MAC", 0,
      "00:00:5e:00:53:85", "00:00:5e:00:53:a5", "", "", 0, "", 0, 0, 0 },
    { "controller-managed manner: a port id with a space, a name in UTF-8, LLDP-MED capabilities", 0,
      "00:00:5e:00:53:86", "Port 5", "Port 5", "Kontor ..st", 0x04, "192.0.2.17", 0, 0, 0 },
    { "Comware manner: a MAC as management address, a protocol VLAN and protocol identities, five VLAN names", 0,
      "00:00:5e:00:53:87", "GigabitEthernet1/0/5", "GigabitEthernet1/0/5 Interface", "sw-comware", 0x14,
      "00:00:5e:00:53:87", 1, 0, 0x10 },
    { "a chassis named by its component, a long description, bytes after the End TLV", 0,
      "slot-1", "1/1/c1/1", "", "sw-modular", 0x10, "192.0.2.19", 0, 0, 0x08 },
    { "IOS CDPv2 manner: many TLVs PORT does not show, two addresses", 1,
      "sw-ios.example.net(EXAMPLE0001)", "GigabitEthernet1/0/24", "example WS-X", "sw-ios.example.net(EXAMPLE0001)", 0x04,
      "192.0.2.11", 20, 30, 0 },
    { "CDPv1 manner of an old switch: version 1, no VLAN, no duplex, the frame padded", 1,
      "old-switch", "3", "example 1900", "old-switch", 0x04, "", 0, 0, 0 },
    { "RouterOS CDP manner: version 1, an IPv6 address after an IPv4 one", 1,
      "rb-attic", "bridge/ether3", "ExampleBoard", "rb-attic", 0x10, "192.0.2.15", 0, 0, 0 },
    { "a CDP device id of six raw bytes that starts with a zero: text ends there, so none", 1,
      "", "7", "", "", 0x04, "", 0, 0, 0 },
};

static inline void pf_vendor_mgmt4(struct fb *f, unsigned host, unsigned oid)
{
    /* the address, ifIndex numbering, ifIndex 1, an OID of `oid` bytes */
    uint8_t v[12 + 16] = { 5, 1, 192, 0, 2, (uint8_t)host, 2, 0, 0, 0, 1, (uint8_t)oid };

    memset(v + 12, 0x2b, sizeof(v) - 12);
    pf_tlv(f, 8, v, 12u + (oid < 16u ? oid : 16u));
}

static inline void pf_vendor_caps(struct fb *f, unsigned avail, unsigned on)
{
    const uint8_t b[4] = { (uint8_t)(avail >> 8), (uint8_t)avail, (uint8_t)(on >> 8), (uint8_t)on };

    pf_tlv(f, 7, b, 4);
}

/* The mandatory three, the chassis a MAC. */
static inline void pf_vendor_lldp(struct fb *f, unsigned i, unsigned port_sub, const char *port)
{
    uint8_t m[6];

    pf_mac(m, 0x80u + i);
    pf_eth(f, PF_LLDP_DST, m, 0x88cc, 0, 0);
    pf_tlv_id(f, 1, 4, m, 6);
    pf_tlv_id(f, 2, port_sub, port, (uint32_t)strlen(port));
    pf_tlv(f, 3, "\x00\x78", 2);
}

static inline uint32_t pf_vendor_cdp(struct fb *f, unsigned i, unsigned version)
{
    static const uint8_t snap[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x0c, 0x20, 0x00 };
    uint8_t m[6];
    uint32_t at;

    pf_mac(m, 0x80u + i);
    fb_put(f, PF_CDP_DST, 6);
    fb_put(f, m, 6);
    at = f->n;
    fb_u16(f, 0);
    fb_put(f, snap, 8);
    fb_u8(f, version);
    fb_u8(f, version == 1 ? 120 : 180);
    fb_u16(f, 0x1234); /* a checksum: not verified */
    return at;
}

/* PF_VENDOR[i]'s frame. */
static inline void pf_vendor_frame(struct fb *f, unsigned i)
{
    static const uint8_t macphy[5] = { 0x03, 0x6c, 0x01, 0x00, 30 };
    static const uint8_t cdp4[] = { 1, 1, 0xcc, 0, 4, 192, 0, 2 };
    static const uint8_t cdp6[] = { 2, 8, 0xaa, 0xaa, 0x03, 0, 0, 0, 0x86, 0xdd, 0, 16 };
    uint8_t b[32];
    uint8_t a6[16];
    uint32_t at = 0;
    unsigned k;

    fb_reset(f);
    switch (i) {
    case 0:
        pf_vendor_lldp(f, i, 5, "Gi1/0/24");
        pf_tlv_text(f, 5, "sw-ios.example.net");
        pf_tlv_text(f, 6, "Example Software, Version 15.2\r\nTechnical Support: http://www.example.net\nCompiled");
        pf_tlv_text(f, 4, "GigabitEthernet1/0/24");
        pf_vendor_caps(f, 0x14, 0x04);
        pf_vendor_mgmt4(f, 11, 0);
        pf_org(f, 0x0080c2, 1, "\x00\x14", 2);
        pf_org(f, 0x00120f, 1, macphy, 5);
        pf_org(f, 0x0012bb, 1, "\x00\x0f\x04", 3);
        /* voice, tagged, VLAN 30, priority 5, DSCP 46 */
        pf_org(f, 0x0012bb, 2, "\x01\x40\x3d\x6e", 4);
        pf_org(f, 0x000142, 1, "\x01", 1); /* the vendor's own */
        break;
    case 1:
        pf_vendor_lldp(f, i, 7, "7");
        pf_tlv_text(f, 4, "7");
        pf_tlv_text(f, 5, "sw-procurve");
        pf_tlv_text(f, 6, "Example 2530-48G Switch, revision YA.16");
        pf_vendor_caps(f, 0x04, 0x04);
        pf_vendor_mgmt4(f, 12, 0);
        pf_org(f, 0x0080c2, 1, "\x00\x01", 2);
        pf_org(f, 0x00120f, 1, macphy, 5);
        pf_org(f, 0x00120f, 2, "\x07\x01\x01", 3); /* PSE, supported, enabled; signal pair; class 0 */
        break;
    case 2:
        pf_vendor_lldp(f, i, 7, "513");
        pf_tlv_text(f, 4, "ge-0/0/1.0");
        pf_tlv_text(f, 5, "sw-junos");
        pf_tlv_text(f, 6, "Example Networks ex, kernel 20.4");
        pf_vendor_caps(f, 0x14, 0x14);
        pf_vendor_mgmt4(f, 13, 12);
        pf_org(f, 0x009069, 1, "EXAMPLE0002", 11); /* the vendor's own: a serial number */
        pf_org(f, 0x00120f, 1, macphy, 5);
        pf_org(f, 0x00120f, 3, "\x01\x00\x00\x00\x00", 5); /* 802.3's old link aggregation */
        pf_org(f, 0x00120f, 4, "\x05\xea", 2);
        pf_org(f, 0x0080c2, 1, "\x00\x28", 2);
        pf_org(f, 0x0080c2, 3, "\x00\x28\x07offices", 10);
        break;
    case 3:
        pf_vendor_lldp(f, i, 5, "Ethernet12");
        pf_tlv_text(f, 5, "sw-eos.example.net");
        pf_tlv_text(f, 6, "Example Networks EOS manner");
        pf_vendor_caps(f, 0x14, 0x14);
        pf_gua6(a6, 0, 0x14);
        b[0] = 17;
        b[1] = 2;
        memcpy(b + 2, a6, 16);
        memcpy(b + 18, "\x02\x00\x0f\x42\x40\x00", 6);
        pf_tlv(f, 8, b, 24);
        pf_vendor_mgmt4(f, 14, 0);
        pf_org(f, 0x0080c2, 1, "\x00\x00", 2); /* no port VLAN */
        pf_org(f, 0x0080c2, 7, "\x01\x00\x00\x00\x00", 5); /* 802.1's link aggregation */
        pf_org(f, 0x00120f, 4, "\x24\x14", 2);
        break;
    case 4:
        pf_vendor_lldp(f, i, 5, "bridge/ether3");
        pf_tlv_text(f, 5, "rb-attic");
        pf_tlv_text(f, 6, "Example RouterOS manner 7.1");
        pf_vendor_mgmt4(f, 15, 0);
        pf_vendor_mgmt4(f, 16, 0);
        pf_vendor_caps(f, 0x14, 0x14);
        break;
    case 5:
        pf_mac(b, 0x80u + i);
        pf_eth(f, PF_LLDP_DST, b, 0x88cc, 0, 0);
        pf_tlv_id(f, 1, 4, b, 6);
        pf_mac(b, 0xa5);
        pf_tlv_id(f, 2, 3, b, 6);
        pf_tlv(f, 3, "\x00\x78", 2);
        break;
    case 6:
        pf_vendor_lldp(f, i, 7, "Port 5");
        pf_tlv_text(f, 4, "Port 5");
        pf_tlv_text(f, 5, "Kontor \xc3\x98st");
        pf_tlv_text(f, 6, "Example-24, 6.5");
        pf_vendor_caps(f, 0x04, 0x04);
        pf_vendor_mgmt4(f, 17, 0);
        pf_org(f, 0x0012bb, 1, "\x00\x01\x04", 3);
        break;
    case 7:
        pf_vendor_lldp(f, i, 5, "GigabitEthernet1/0/5");
        pf_tlv_text(f, 4, "GigabitEthernet1/0/5 Interface");
        pf_tlv_text(f, 5, "sw-comware");
        pf_tlv_text(f, 6, "Example Platform Software");
        pf_vendor_caps(f, 0x14, 0x14);
        b[0] = 7;
        b[1] = 6;
        pf_mac(b + 2, 0x87);
        memcpy(b + 8, "\x02\x00\x00\x00\x05\x00", 6);
        pf_tlv(f, 8, b, 14);
        pf_org(f, 0x0080c2, 1, "\x00\x01", 2);
        pf_org(f, 0x0080c2, 2, "\x00\x00\x00", 3); /* port and protocol VLAN: neither */
        for (k = 1; k <= 5; k++) {
            uint8_t vn[9] = { 0, (uint8_t)k, 6, 'v', 'l', 'a', 'n', ' ', (uint8_t)('0' + k) };

            pf_org(f, 0x0080c2, 3, vn, 9);
        }
        pf_org(f, 0x0080c2, 4, "\x02\x88\xcc", 3); /* a protocol identity */
        break;
    case 8:
        pf_mac(b, 0x80u + i);
        pf_eth(f, PF_LLDP_DST, b, 0x88cc, 0, 0);
        pf_tlv_id(f, 1, 1, "slot-1", 6);
        pf_tlv_id(f, 2, 5, "1/1/c1/1", 8);
        pf_tlv(f, 3, "\x00\x79", 2);
        pf_tlv_text(f, 5, "sw-modular");
        pf_tlv_text(f, 6, "A description longer than what is kept of one, which is sixty-three characters of it, and so cut");
        pf_vendor_caps(f, 0x10, 0x10);
        pf_vendor_mgmt4(f, 19, 0);
        pf_tlv(f, 0, NULL, 0);
        fb_put(f, "\x0a\x05stale", 7); /* what follows the End TLV is not LLDP */
        fb_pad(f);
        return;
    case 9:
        at = pf_vendor_cdp(f, i, 2);
        pf_cdp_tlv(f, 0x0001, "sw-ios.example.net(EXAMPLE0001)", 31);
        pf_cdp_tlv(f, 0x0005, "Example Software, Version 15.2\nCompiled", 39);
        pf_cdp_tlv(f, 0x0006, "example WS-X", 12);
        memcpy(b, "\x00\x00\x00\x01", 4);
        memcpy(b + 4, cdp4, 8);
        b[12] = 11;
        pf_cdp_tlv(f, 0x0002, b, 13);
        pf_cdp_tlv(f, 0x0003, "GigabitEthernet1/0/24", 21);
        pf_cdp_tlv(f, 0x0004, "\x00\x00\x00\x28", 4);
        pf_cdp_tlv(f, 0x0008, "\x00\x00\x0c\x01\x12\x00\x00\x00\x00", 9); /* protocol hello */
        pf_cdp_tlv(f, 0x0009, "", 0);                                            /* an empty VTP domain */
        pf_cdp_tlv(f, 0x000a, "\x00\x14", 2);
        pf_cdp_tlv(f, 0x000b, "\x01", 1);
        pf_cdp_tlv(f, 0x000e, "\x01\x00\x1e", 3);
        pf_cdp_tlv(f, 0x0012, "\x00", 1); /* extended trust */
        pf_cdp_tlv(f, 0x0013, "\x00", 1); /* CoS for untrusted */
        b[12] = 111;
        pf_cdp_tlv(f, 0x0016, b, 13); /* management addresses */
        break;
    case 10:
        at = pf_vendor_cdp(f, i, 1);
        pf_cdp_tlv(f, 0x0001, "old-switch", 10);
        pf_cdp_tlv(f, 0x0003, "3", 1);
        pf_cdp_tlv(f, 0x0004, "\x00\x00\x00\x0a", 4);
        pf_cdp_tlv(f, 0x0005, "V8.01", 5);
        pf_cdp_tlv(f, 0x0006, "example 1900", 12);
        break;
    case 11:
        at = pf_vendor_cdp(f, i, 1);
        pf_cdp_tlv(f, 0x0001, "rb-attic", 8);
        memcpy(b, cdp4, 8);
        b[8] = 15;
        pf_gua6(a6, 0, 0x15);
        fb_u16(f, 0x0002);
        fb_u16(f, 4 + 4 + 9 + 28);
        fb_u32(f, 2);
        fb_put(f, b, 9);
        fb_put(f, cdp6, 12);
        fb_put(f, a6, 16);
        pf_cdp_tlv(f, 0x0003, "bridge/ether3", 13);
        pf_cdp_tlv(f, 0x0004, "\x00\x00\x00\x01", 4);
        pf_cdp_tlv(f, 0x0005, "7.1", 3);
        pf_cdp_tlv(f, 0x0006, "ExampleBoard", 12);
        break;
    default:
        at = pf_vendor_cdp(f, i, 2);
        pf_mac(b, 0x80u + i);
        pf_cdp_tlv(f, 0x0001, b, 6);
        pf_cdp_tlv(f, 0x0003, "7", 1);
        pf_cdp_tlv(f, 0x0004, "\x00\x00\x00\x02", 4);
        break;
    }
    if (at) {
        fb_set16(f, at, f->n - at - 2u);
    } else {
        pf_tlv(f, 0, NULL, 0);
    }
    fb_pad(f);
}

/* ---- BPDUs ----------------------------------------------------------------------------- */

static inline void pf_bridge_id(uint8_t *id, unsigned prio, unsigned mac_id)
{
    id[0] = (uint8_t)(prio >> 8);
    id[1] = (uint8_t)prio;
    pf_mac(id + 2, mac_id);
}

struct pf_bpdu {
    unsigned src;
    unsigned version;      /* 0 STP, 2 RSTP, 3 MSTP */
    unsigned type;         /* 0 config, 2 RST, 0x80 TCN */
    unsigned flags;
    unsigned root_prio;
    unsigned root;         /* MAC id */
    uint32_t cost;
    unsigned bridge_prio;
    unsigned bridge;       /* MAC id */
    unsigned port_id;
    unsigned pvst_vlan;    /* PVST+ (SNAP, its VLAN TLV); 0 IEEE LLC */
    unsigned mstis;        /* MSTP: MSTI records */
    const char *mst_name;
};

static inline void pf_bpdu_frame(struct fb *f, const struct pf_bpdu *x)
{
    uint8_t m[6];
    uint8_t id[8];
    uint32_t len_at;
    uint32_t i;

    fb_reset(f);
    pf_mac(m, x->src);
    fb_put(f, x->pvst_vlan ? PF_PVST_DST : PF_STP_DST, 6);
    fb_put(f, m, 6);
    len_at = f->n;
    fb_u16(f, 0);
    if (x->pvst_vlan) {
        const uint8_t snap[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x0c, 0x01, 0x0b };

        fb_put(f, snap, 8);
    } else {
        fb_u8(f, 0x42);
        fb_u8(f, 0x42);
        fb_u8(f, 0x03);
    }
    fb_u16(f, 0);
    fb_u8(f, x->version);
    fb_u8(f, x->type);
    if (x->type != 0x80) {
        fb_u8(f, x->flags);
        pf_bridge_id(id, x->root_prio, x->root);
        fb_put(f, id, 8);
        fb_u32(f, x->cost);
        pf_bridge_id(id, x->bridge_prio, x->bridge);
        fb_put(f, id, 8);
        fb_u16(f, x->port_id);
        fb_u16(f, 1 * 256);
        fb_u16(f, 20 * 256);
        fb_u16(f, 2 * 256);
        fb_u16(f, 15 * 256);
        if (x->type == 2) {
            fb_u8(f, 0); /* version 1 length */
        } else if (x->pvst_vlan) {
            fb_u8(f, 0); /* PVST+ pads a 35-byte configuration BPDU: its VLAN TLV is at 36 (audit M6) */
        }
        if (x->version >= 3 && x->type == 2 && !x->pvst_vlan) {
            char name[32];

            fb_u16(f, 64 + 16 * x->mstis);
            fb_u8(f, 0);
            memset(name, 0, sizeof(name));
            if (x->mst_name) {
                memcpy(name, x->mst_name, strlen(x->mst_name) < 32 ? strlen(x->mst_name) : 32);
            }
            fb_put(f, name, 32);
            fb_u16(f, 7);
            fb_zero(f, 16);
            fb_u32(f, 0);
            pf_bridge_id(id, x->bridge_prio, x->bridge);
            fb_put(f, id, 8);
            fb_u8(f, 20);
            for (i = 0; i < x->mstis; i++) {
                fb_u8(f, 0x7c);
                pf_bridge_id(id, 0x8000 + i + 1, x->bridge);
                fb_put(f, id, 8);
                fb_u32(f, 0);
                fb_u8(f, 0x80);
                fb_u8(f, 0x80);
                fb_u8(f, 20);
            }
        }
        if (x->pvst_vlan) {
            fb_u16(f, 0);
            fb_u16(f, 2);
            fb_u16(f, x->pvst_vlan);
        }
    }
    fb_set16(f, len_at, f->n - len_at - 2u);
    fb_pad(f);
}

/* ---- EAPOL ----------------------------------------------------------------------------- */

/* EAPOL of a type; for EAP its code, id, type and data (an identity or a
 * method's bytes) after the header. */
static inline void pf_eapol_frame(struct fb *f, unsigned src, unsigned eapol_type, unsigned code, unsigned id,
                                  unsigned eap_type, const void *data, uint32_t dlen, unsigned vid)
{
    uint8_t m[6];

    fb_reset(f);
    pf_mac(m, src);
    pf_eth(f, PF_PAE_DST, m, 0x888e, vid, 0);
    fb_u8(f, 2);
    fb_u8(f, eapol_type);
    if (eapol_type != 0) {
        fb_u16(f, dlen);
        if (dlen) {
            fb_put(f, data, dlen);
        }
    } else {
        uint32_t elen = 4u + (eap_type ? 1u : 0u) + dlen;

        fb_u16(f, elen);
        fb_u8(f, code);
        fb_u8(f, id);
        fb_u16(f, elen);
        if (eap_type) {
            fb_u8(f, eap_type);
        }
        if (dlen) {
            fb_put(f, data, dlen);
        }
    }
    fb_pad(f);
}

/* ---- IPv6: Neighbor Discovery and DHCPv6 ---------------------------------------------- */

/* An IPv6 ICMPv6 frame around the message builder's bytes: begin, write
 * the message (from its type byte), end. */
static inline uint32_t pf_icmp6_begin(struct fb *f, const uint8_t *dmac, unsigned smac, const uint8_t *src,
                                      const uint8_t *dst, unsigned hop, unsigned vid)
{
    uint8_t m[6];
    uint32_t ip;

    fb_reset(f);
    pf_mac(m, smac);
    pf_eth(f, dmac, m, 0x86dd, vid, 0);
    ip = fb_ip6(f, 58, src, dst);
    f->b[ip + 7] = (uint8_t)hop;
    return ip;
}

static inline void pf_icmp6_end(struct fb *f, uint32_t ip)
{
    fb_ip6_end(f, ip);
}

/* An RA: hop limit 64, flags, lifetime, reachable 30000 ms, retrans 1000 ms. */
static inline void pf_ra_fixed(struct fb *f, unsigned flags, unsigned lifetime)
{
    fb_u8(f, 134);
    fb_u8(f, 0);
    fb_u16(f, 0);
    fb_u8(f, 64);
    fb_u8(f, flags);
    fb_u16(f, lifetime);
    fb_u32(f, 30000);
    fb_u32(f, 1000);
}

static inline void pf_opt_ll(struct fb *f, unsigned type, unsigned mac_id)
{
    uint8_t m[6];

    pf_mac(m, mac_id);
    fb_u8(f, type);
    fb_u8(f, 1);
    fb_put(f, m, 6);
}

static inline void pf_opt_prefix(struct fb *f, const uint8_t *prefix, unsigned len, unsigned flags, uint32_t valid,
                                 uint32_t preferred)
{
    fb_u8(f, 3);
    fb_u8(f, 4);
    fb_u8(f, len);
    fb_u8(f, flags);
    fb_u32(f, valid);
    fb_u32(f, preferred);
    fb_u32(f, 0);
    fb_put(f, prefix, 16);
}

static inline void pf_opt_mtu(struct fb *f, uint32_t mtu)
{
    fb_u8(f, 5);
    fb_u8(f, 1);
    fb_u16(f, 0);
    fb_u32(f, mtu);
}

/* A whole RA frame from router id (fe80::id, MAC id): flags, lifetime, one
 * prefix 2001:db8:<net>::/64 (net 0: none) valid for `valid`, an MTU (0 none). */
static inline void pf_ra_frame(struct fb *f, unsigned id, unsigned flags, unsigned lifetime, unsigned net,
                               uint32_t valid, uint32_t mtu)
{
    uint8_t src[16];
    uint8_t pfx[16];
    uint32_t ip;

    pf_ll6(src, id);
    ip = pf_icmp6_begin(f, PF_ALLNODES_MAC, id, src, PF_ALLNODES, 255, 0);
    pf_ra_fixed(f, flags, lifetime);
    pf_opt_ll(f, 1, id);
    if (net) {
        pf_gua6(pfx, net, 0);
        pf_opt_prefix(f, pfx, 64, 0xc0, valid, valid / 2u);
    }
    if (mtu) {
        pf_opt_mtu(f, mtu);
    }
    pf_icmp6_end(f, ip);
}

/* NS (135) or NA (136) for target, from src (IPv6), MAC smac; ll: the link-
 * layer option's MAC id (0 none); flags for an NA. */
static inline void pf_nsna_frame(struct fb *f, unsigned type, unsigned smac, const uint8_t *src,
                                 const uint8_t *target, unsigned ll, unsigned flags, unsigned hop)
{
    uint32_t ip = pf_icmp6_begin(f, PF_ALLNODES_MAC, smac, src, PF_ALLNODES, hop, 0);

    fb_u8(f, type);
    fb_u8(f, 0);
    fb_u16(f, 0);
    fb_u8(f, type == 136 ? flags : 0);
    fb_zero(f, 3);
    fb_put(f, target, 16);
    if (ll) {
        pf_opt_ll(f, type == 135 ? 1 : 2, ll);
    }
    pf_icmp6_end(f, ip);
}

/* A DHCPv6 option. */
static inline void pf_d6opt(struct fb *f, unsigned code, const void *v, uint32_t len)
{
    fb_u16(f, code);
    fb_u16(f, len);
    if (len) {
        fb_put(f, v, len);
    }
}

/* DUID-LL (type 3, Ethernet) of a MAC id. */
static inline void pf_duid_ll(uint8_t *d, unsigned mac_id)
{
    d[0] = 0;
    d[1] = 3;
    d[2] = 0;
    d[3] = 1;
    pf_mac(d + 4, mac_id);
}

/* A UDP/IPv6 DHCPv6 frame: begin returns the UDP header's place; write the
 * message; end. */
static inline uint32_t pf_d6_begin(struct fb *f, unsigned smac, const uint8_t *src, const uint8_t *dmac,
                                   const uint8_t *dst, int from_server, uint32_t *ip)
{
    uint8_t m[6];

    fb_reset(f);
    pf_mac(m, smac);
    pf_eth(f, dmac, m, 0x86dd, 0, 0);
    *ip = fb_ip6(f, 17, src, dst);
    return fb_udp(f, from_server ? 547 : 546, from_server ? 546 : 547);
}

static inline void pf_d6_end(struct fb *f, uint32_t ip, uint32_t udp)
{
    fb_udp_end(f, udp);
    fb_ip6_end(f, ip);
}

/* A client or server message: type, xid, client DUID-LL of client id,
 * server DUID-LL of server id (0 none), one IA_NA address 2001:db8::<addr>
 * (0 none), one DNS server 2001:db8::53 when dns. */
static inline void pf_d6_frame(struct fb *f, unsigned type, uint32_t xid, unsigned client, unsigned server,
                               unsigned addr, int dns)
{
    int from_server = type == 2 || type == 7 || type == 10;
    unsigned smac = from_server ? server : client;
    uint8_t src[16];
    uint8_t d[10];
    uint32_t ip;
    uint32_t udp;

    pf_ll6(src, smac);
    udp = pf_d6_begin(f, smac, src, from_server ? MAC_A : PF_D6_MAC, from_server ? IP6_A : PF_D6_GROUP, from_server,
                      &ip);
    fb_u8(f, type);
    fb_u8(f, xid >> 16);
    fb_u8(f, xid >> 8);
    fb_u8(f, xid);
    pf_duid_ll(d, client);
    pf_d6opt(f, 1, d, 10);
    if (server) {
        pf_duid_ll(d, server);
        pf_d6opt(f, 2, d, 10);
    }
    if (addr) {
        uint8_t a[16];

        pf_gua6(a, 0, addr);
        fb_u16(f, 3);
        fb_u16(f, 12 + 28);
        fb_u32(f, 1);
        fb_u32(f, 3600);
        fb_u32(f, 5400);
        fb_u16(f, 5);
        fb_u16(f, 24);
        fb_put(f, a, 16);
        fb_u32(f, 7200);
        fb_u32(f, 7500);
    } else if (!from_server) {
        fb_u16(f, 3);
        fb_u16(f, 12);
        fb_u32(f, 1);
        fb_u32(f, 0);
        fb_u32(f, 0);
    }
    if (dns) {
        uint8_t a[16];

        pf_gua6(a, 0, 0x53);
        pf_d6opt(f, 23, a, 16);
    }
    pf_d6_end(f, ip, udp);
}

#endif
