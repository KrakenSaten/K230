/*
 * Host tests for the switch's own protocols (core/pocketpcap/ppc_l2ctl.h,
 * PORT): classification, every field LLDP, CDP, STP/RSTP/MSTP/PVST+ and
 * EAPOL parse from frames laid out as switches send them, what stops a
 * parse, every cut of every frame on the heap (so ASan sees a read past the
 * bytes), text cut and made printable, what HEADERS keeps (never an EAP
 * identity), and the decoder, row and inspector built on them.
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
#include "pocketpcap/ppc_l2ctl.h"
#include "pocketpcap/ppc_view.h"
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

static int printable(const char *s, size_t cap)
{
    size_t i;

    for (i = 0; i < cap; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c == 0) {
            return 1;
        }
        if (c < 0x20 || c >= 0x7f) {
            return 0;
        }
    }
    return 0;
}

static uint32_t decode(const uint8_t *b, uint32_t n, struct ppc_record *r)
{
    struct ppc_frame f = { b, n, n, 0, PPC_PKT_UNKNOWN };

    return ppc_decode(&f, r);
}

static uint32_t stored(const uint8_t *b, uint32_t n, enum ppc_keep keep)
{
    struct ppc_record r;
    uint32_t pay = decode(b, n, &r);

    return ppc_store_len(&r, pay, n, keep);
}

static void row(const uint8_t *b, uint32_t n, struct ppc_row_text *t)
{
    struct ppc_record r;

    decode(b, n, &r);
    ppc_format_row(&r, b, n, t);
}

/* ---- the inspector's walk ---------------------------------------------------------------- */

struct seen {
    int layers;
    char layer[PPC_DS_LAYERS][PPC_DS_NAME];
    struct ppc_ds_item item[PPC_DS_ITEMS];
    int nitems;
    uint32_t n;
    int bad;
    int mac_miss;
    const struct ppc_record *r;
};

static struct seen S;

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
    struct seen *s = ctx;

    if (!clean(it->name, sizeof(it->name)) || !clean(it->text, sizeof(it->text)) ||
        !clean(it->filter, sizeof(it->filter)) ||
        (it->off >= 0 && ((uint32_t)it->off > s->n || it->len > s->n - (uint32_t)it->off))) {
        s->bad++;
    }
    if (strncmp(it->filter, "host:", 5) == 0 && s->r) {
        struct ppc_filter f;

        memset(&f, 0, sizeof(f));
        if (ppc_filter_host(it->filter + 5, f.host) == 6) {
            f.host_len = 6;
            if (!ppc_filter_match(&f, s->r)) {
                s->mac_miss++;
            }
        }
    }
    if (it->kind == PPC_DS_LAYER && s->layers < PPC_DS_LAYERS) {
        snprintf(s->layer[s->layers++], sizeof(s->layer[0]), "%s", it->name);
    }
    if (s->nitems < PPC_DS_ITEMS) {
        s->item[s->nitems++] = *it;
    }
}

static struct ppc_record DR;

static void dissect(const uint8_t *b, uint32_t n)
{
    decode(b, n, &DR);
    memset(&S, 0, sizeof(S));
    S.n = n;
    S.r = &DR;
    ppc_dissect(&DR, b, n, on_item, &S);
}

static const struct ppc_ds_item *field(const char *layer, const char *name)
{
    int li = -1;
    int i;

    for (i = 0; i < S.nitems; i++) {
        const struct ppc_ds_item *it = &S.item[i];

        if (it->kind == PPC_DS_LAYER) {
            li = strcmp(it->name, layer) == 0 ? it->layer : -1;
        } else if (li >= 0 && it->layer == li && strcmp(it->name, name) == 0) {
            return it;
        }
    }
    return NULL;
}

static int is(const char *layer, const char *name, const char *text)
{
    const struct ppc_ds_item *it = field(layer, name);

    if (!it || strcmp(it->text, text) != 0) {
        printf("     %s/%s: \"%s\", want \"%s\"\n", layer, name, it ? it->text : "(none)", text);
        return 0;
    }
    return 1;
}

static int at(const char *layer, const char *name, int32_t off, uint32_t len)
{
    const struct ppc_ds_item *it = field(layer, name);

    return it && it->off == off && it->len == len;
}

static int has_layer(const char *name)
{
    int i;

    for (i = 0; i < S.layers; i++) {
        if (strcmp(S.layer[i], name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Every cut of a frame on the heap: classify, parse, keep, decode, row and
 * inspector, none reading past the cut (ASan in packetshark-san-test). */
static int all_cuts(const uint8_t *b, uint32_t n)
{
    int ok = 1;
    uint32_t cut;

    for (cut = 0; cut <= n; cut++) {
        uint8_t *h = malloc(cut ? cut : 1);
        uint32_t pdu = 0;
        enum ppc_l2c_kind k;
        struct ppc_record r;
        struct ppc_row_text t;
        uint32_t pay;

        memcpy(h, b, cut);
        k = ppc_l2c_classify(h, cut, &pdu);
        if (k != PPC_L2C_NONE) {
            union {
                struct ppc_lldp l;
                struct ppc_cdp c;
                struct ppc_stp s;
                struct ppc_eapol e;
            } u;

            ok &= pdu <= cut;
            switch (k) {
            case PPC_L2C_LLDP:
                ppc_lldp_parse(h + pdu, cut - pdu, &u.l);
                ok &= printable(u.l.chassis, sizeof(u.l.chassis)) && printable(u.l.port, sizeof(u.l.port)) &&
                      printable(u.l.sys_name, sizeof(u.l.sys_name)) && printable(u.l.sys_desc, sizeof(u.l.sys_desc)) &&
                      printable(u.l.port_desc, sizeof(u.l.port_desc)) && u.l.vlans_n <= PPC_L2C_VLANS;
                break;
            case PPC_L2C_CDP:
                ppc_cdp_parse(h + pdu, cut - pdu, &u.c);
                ok &= printable(u.c.device_id, sizeof(u.c.device_id)) && printable(u.c.port, sizeof(u.c.port)) &&
                      printable(u.c.platform, sizeof(u.c.platform)) && printable(u.c.vtp_domain, sizeof(u.c.vtp_domain));
                break;
            case PPC_L2C_STP:
                ppc_stp_parse(h + pdu, cut - pdu, pdu >= 2 && h[pdu - 1] == 0x0b, &u.s);
                ok &= printable(u.s.mst_name, sizeof(u.s.mst_name));
                break;
            default:
                ppc_eapol_parse(h + pdu, cut - pdu, &u.e);
                break;
            }
            ok &= ppc_l2c_keep_len(k, h, cut, pdu) <= cut;
        }
        pay = decode(h, cut, &r);
        ok &= pay <= cut && ppc_store_len(&r, pay, cut, PPC_KEEP_HEADERS) <= cut;
        ppc_format_row(&r, h, cut, &t);
        ok &= printable(t.info, sizeof(t.info)) && printable(t.word, sizeof(t.word));
        memset(&S, 0, sizeof(S));
        S.n = cut;
        S.r = &r;
        ppc_dissect(&r, h, cut, on_item, &S);
        ok &= S.bad == 0 && S.mac_miss == 0;
        free(h);
    }
    return ok;
}

/* ---- classification ---------------------------------------------------------------------- */

static void test_classify(void)
{
    struct pf_lldp x = { 1, 0, "Gi1/0/14", 120, "sw-access-12.example.net", NULL, 0x14, 0x04, 20, 0, 0, 0 };
    struct pf_bpdu bp;
    uint32_t pdu = 99;
    uint8_t b[64];

    pf_lldp_frame(&F, &x);
    check("LLDP by its ethertype, its PDU right after the Ethernet header",
          ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_LLDP && pdu == 14);
    x.vid = 20;
    pf_lldp_frame(&F, &x);
    check("LLDP under an 802.1Q tag", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_LLDP && pdu == 18);
    /* Two tags, as the decoder walks them; a third is not looked through. */
    memset(b, 0, sizeof(b));
    memcpy(b, PF_LLDP_DST, 6);
    b[11] = 1;
    b[12] = 0x88;
    b[13] = 0xa8;
    b[16] = 0x81;
    b[17] = 0x00;
    b[20] = 0x88;
    b[21] = 0xcc;
    check("two tags (802.1ad, 802.1Q)", ppc_l2c_classify(b, 60, &pdu) == PPC_L2C_LLDP && pdu == 22);
    b[20] = 0x81;
    b[21] = 0x00;
    b[24] = 0x88;
    b[25] = 0xcc;
    check("a third tag is not looked through, as the decoder does not", ppc_l2c_classify(b, 60, &pdu) == PPC_L2C_NONE);
    check("a tag cut short is no control frame", ppc_l2c_classify(b, 16, &pdu) == PPC_L2C_NONE && pdu == 0);
    check("a runt, NULL and no pdu_off are refused quietly",
          ppc_l2c_classify(b, 13, &pdu) == PPC_L2C_NONE && ppc_l2c_classify(NULL, 60, &pdu) == PPC_L2C_NONE &&
              ppc_l2c_classify(F.b, F.n, NULL) == PPC_L2C_LLDP);
    memset(&bp, 0, sizeof(bp));
    bp.src = 1;
    bp.root = 1;
    bp.bridge = 1;
    pf_bpdu_frame(&F, &bp);
    check("STP: 802.3 length, LLC 42 42 03", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_STP && pdu == 17);
    bp.pvst_vlan = 20;
    pf_bpdu_frame(&F, &bp);
    check("PVST+: SNAP OUI 00000c PID 0x010b", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_STP && pdu == 22);
    F.b[21] = 0x04;
    F.b[20] = 0x20;
    check("SNAP with another Cisco PID (DTP 0x2004) is none of PORT's",
          ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_NONE);
    F.b[20] = 0x20;
    F.b[21] = 0x00;
    check("SNAP PID 0x2000 is CDP", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_CDP && pdu == 22);
    F.b[19] = 0x0d;
    check("another OUI is not Cisco's", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_NONE);
    pf_eapol_frame(&F, 1, 1, 0, 0, 0, NULL, 0, 0);
    check("EAPOL by its ethertype", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_EAPOL && pdu == 14);
    fb_reset(&F);
    fb_eth(&F, MAC_B, MAC_A, 0x0800);
    fb_zero(&F, 46);
    check("IPv4 is none of them", ppc_l2c_classify(F.b, F.n, &pdu) == PPC_L2C_NONE);
    memset(b, 0, sizeof(b));
    b[12] = 0x00;
    b[13] = 0x02; /* an 802.3 length shorter than an LLC header */
    b[14] = 0x42;
    b[15] = 0x42;
    b[16] = 0x03;
    check("an 802.3 length too short for its LLC header", ppc_l2c_classify(b, 60, &pdu) == PPC_L2C_NONE);
    check("words", strcmp(ppc_l2c_word(PPC_L2C_LLDP), "LLDP") == 0 && strcmp(ppc_l2c_word(PPC_L2C_CDP), "CDP") == 0 &&
                       strcmp(ppc_l2c_word(PPC_L2C_STP), "STP") == 0 && strcmp(ppc_l2c_word(PPC_L2C_EAPOL), "EAPOL") == 0 &&
                       strcmp(ppc_l2c_word(PPC_L2C_NONE), "?") == 0 && strcmp(ppc_l2c_word(PPC_L2C_COUNT), "?") == 0 &&
                       strcmp(ppc_stp_version_word(0), "STP") == 0 && strcmp(ppc_stp_version_word(2), "RSTP") == 0 &&
                       strcmp(ppc_stp_version_word(3), "MSTP") == 0 && strcmp(ppc_stp_version_word(9), "STP") == 0);
    check("id subtype words differ for chassis and port",
          strcmp(ppc_lldp_id_word(1, 4), "MAC") == 0 && strcmp(ppc_lldp_id_word(0, 3), "MAC") == 0 &&
              strcmp(ppc_lldp_id_word(1, 5), "NETADDR") == 0 && strcmp(ppc_lldp_id_word(0, 4), "NETADDR") == 0 &&
              strcmp(ppc_lldp_id_word(0, 5), "IFNAME") == 0 && strcmp(ppc_lldp_id_word(1, 7), "LOCAL") == 0 &&
              strcmp(ppc_lldp_id_word(1, 1), "CHASSISCOMP") == 0 && strcmp(ppc_lldp_id_word(0, 6), "CIRCUIT") == 0 &&
              strcmp(ppc_lldp_id_word(0, 8), "?") == 0 && strcmp(ppc_lldp_id_word(1, 0), "?") == 0);
    check("EAP type words", strcmp(ppc_eap_type_word(1), "IDENTITY") == 0 && strcmp(ppc_eap_type_word(25), "PEAP") == 0 &&
                                strcmp(ppc_eap_type_word(13), "TLS") == 0 && strcmp(ppc_eap_type_word(21), "TTLS") == 0 &&
                                strcmp(ppc_eap_type_word(43), "FAST") == 0 && strcmp(ppc_eap_type_word(4), "MD5") == 0 &&
                                strcmp(ppc_eap_type_word(26), "MSCHAPV2") == 0 && strcmp(ppc_eap_type_word(3), "?") == 0);
}

/* ---- LLDP -------------------------------------------------------------------------------- */

/* An access switch's LLDPDU with every TLV PORT reads. */
static void lldp_full(void)
{
    static const uint8_t mg[12] = { 5, 1, 192, 0, 2, 2, 2, 0, 0, 0, 1, 0 };
    static const uint8_t pvid[2] = { 0, 20 };
    static const uint8_t vn1[7] = { 0, 20, 4, 'd', 'a', 't', 'a' };
    static const uint8_t vn2[8] = { 0, 30, 5, 'v', 'o', 'i', 'c', 'e' };
    static const uint8_t macphy[5] = { 0x03, 0x6c, 0x01, 0x00, 30 };
    /* PSE, supported, enabled, pairs controllable; signal pair; class 4;
     * type 2 PSE, primary source, low priority; 25.5 W asked and given */
    static const uint8_t power[8] = { 0x0f, 0x01, 0x05, 0x13, 0x00, 0xff, 0x00, 0xff };
    static const uint8_t maxf[2] = { 0x05, 0xf2 };
    static const uint8_t medcaps[3] = { 0x00, 0x0f, 0x04 };
    static const uint8_t video[4] = { 6, 0x40, 0x50, 0x00 };
    static const uint8_t other[3] = { 1, 2, 3 };
    uint8_t m[6];
    uint8_t b[4];
    uint32_t bits = 1u << 22 | 30u << 9 | 5u << 6 | 46u;

    fb_reset(&F);
    pf_mac(m, 1);
    pf_eth(&F, PF_LLDP_DST, m, 0x88cc, 0, 0);
    pf_mac(m, 0);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 5, "Gi1/0/14", 8);
    b[0] = 0;
    b[1] = 120;
    pf_tlv(&F, 3, b, 2);
    pf_tlv_text(&F, 4, "desk 3.14");
    pf_tlv_text(&F, 5, "sw-access-12.example.net");
    pf_tlv_text(&F, 6, "Example switch software 1.0");
    b[0] = 0;
    b[1] = 0x14;
    b[2] = 0;
    b[3] = 0x04;
    pf_tlv(&F, 7, b, 4);
    pf_tlv(&F, 8, mg, sizeof(mg));
    pf_org(&F, 0x0080c2, 1, pvid, 2);
    pf_org(&F, 0x0080c2, 3, vn1, sizeof(vn1));
    pf_org(&F, 0x0080c2, 3, vn2, sizeof(vn2));
    pf_org(&F, 0x00120f, 1, macphy, sizeof(macphy));
    pf_org(&F, 0x00120f, 2, power, sizeof(power));
    pf_org(&F, 0x00120f, 4, maxf, 2);
    pf_org(&F, 0x0012bb, 1, medcaps, 3);
    {
        uint8_t pol[4] = { 1, (uint8_t)(bits >> 16), (uint8_t)(bits >> 8), (uint8_t)bits };

        pf_org(&F, 0x0012bb, 2, pol, 4);
    }
    pf_org(&F, 0x0012bb, 2, video, 4);
    pf_org(&F, 0x00005e, 1, other, 3);
    pf_tlv(&F, 0, NULL, 0);
    fb_pad(&F);
}

static void test_lldp(void)
{
    struct ppc_lldp l;
    struct ppc_record r;
    struct ppc_row_text t;
    uint8_t *h;
    uint32_t pdu;
    int rc;

    lldp_full();
    ppc_l2c_classify(F.b, F.n, &pdu);
    h = malloc(F.n - pdu);
    memcpy(h, F.b + pdu, F.n - pdu);
    rc = ppc_lldp_parse(h, F.n - pdu, &l);
    check("an access switch's LLDPDU parses whole", rc == 0 && l.flags == 0 && l.tlvs == 19);
    check("chassis id: a MAC", l.chassis_sub == 4 && strcmp(l.chassis, "00:00:5e:00:53:00") == 0);
    check("port id: an interface name", l.port_sub == 5 && strcmp(l.port, "Gi1/0/14") == 0);
    check("TTL, descriptions and the system name",
          l.ttl_s == 120 && strcmp(l.port_desc, "desk 3.14") == 0 && strcmp(l.sys_name, "sw-access-12.example.net") == 0 &&
              strcmp(l.sys_desc, "Example switch software 1.0") == 0);
    check("capabilities: bridge and router available, bridge enabled",
          l.caps == (PPC_CAP_BRIDGE | PPC_CAP_ROUTER) && l.caps_on == PPC_CAP_BRIDGE);
    check("management address 192.0.2.2", l.mgmt_af == PPC_L2C_AF_IPV4 && l.mgmt[0] == 192 && l.mgmt[3] == 2);
    check("802.1: PVID 20, VLAN names 20 data and 30 voice",
          l.pvid == 20 && l.vlans_n == 2 && l.vlan_id[0] == 20 && strcmp(l.vlan_name[0], "data") == 0 &&
              l.vlan_id[1] == 30 && strcmp(l.vlan_name[1], "voice") == 0);
    check("802.3 MAC/PHY: autonegotiation supported and enabled, MAU type 30",
          l.macphy == 7 && l.mau_type == 30);
    check("802.3 power via MDI with 802.3at: PSE, supported, enabled, class 4, 25.5 W asked and given",
          l.poe == (PPC_POE_ADVERTISED | PPC_POE_PSE | PPC_POE_SUPPORTED | PPC_POE_ENABLED | PPC_POE_CLASS | PPC_POE_REQ |
                    PPC_POE_ALLOC) &&
              l.poe_class == 4 && l.poe_req_dw == 255 && l.poe_alloc_dw == 255);
    check("802.3 maximum frame size 1522", l.max_frame == 1522);
    check("LLDP-MED: capabilities, network connectivity class", l.med_caps == 0x0f && l.med_class == 4);
    check("LLDP-MED voice policy: VLAN 30 tagged, priority 5, DSCP 46; the video policy after it ignored",
          l.voice == 3 && l.voice_vlan == 30 && l.voice_prio == 5 && l.voice_dscp == 46);
    free(h);

    rc = decode(F.b, F.n, &r);
    check("the decoder names it, class OTHER, the TTL in b, the PDU's start returned",
          r.info == PPC_INFO_L2CTL && r.a == PPC_L2C_LLDP && r.b == (0x10000u | 120u) && r.cls == PPC_CLASS_OTHER &&
              r.l3 == PPC_L3_OTHER && rc == 14 && strcmp(ppc_proto_word(&r), "LLDP") == 0);
    check("HEADERS keeps the whole LLDPDU (amendment 7, rule 43)",
          stored(F.b, F.n, PPC_KEEP_HEADERS) == F.n && stored(F.b, F.n, PPC_KEEP_FULL) == F.n &&
              ppc_l2c_keep_len(PPC_L2C_LLDP, F.b, F.n, 14) == F.n);
    row(F.b, F.n, &t);
    check("its row: system name, port, VLAN, TTL",
          strcmp(t.info, "LLDP sw-access-12.example.net, port Gi1/0/14, VLAN 20, TTL 120") == 0 &&
              strcmp(t.word, "LLDP") == 0 && strcmp(t.src, "00:00:5e:00:53:01") == 0 &&
              strcmp(t.dst, "01:80:c2:00:00:0e") == 0 && strcmp(t.dir, "mcast") == 0);
    if (strcmp(t.info, "LLDP sw-access-12.example.net, port Gi1/0/14, VLAN 20, TTL 120") != 0) {
        printf("     row: %s\n", t.info);
    }
    ppc_format_row(&r, F.b, 0, &t);
    check("its row from the record alone (the bytes left the buffer)", strcmp(t.info, "LLDP, TTL 120") == 0);

    dissect(F.b, F.n);
    check("INSPECT: Frame, Ethernet, LLDP; every field inside the bytes and clean",
          S.bad == 0 && S.mac_miss == 0 && has_layer("LLDP") && is("Ethernet", "TYPE", "0x88cc LLDP"));
    check("INSPECT: chassis and port id with their subtype and bytes",
          is("LLDP", "CHASSIS ID", "00:00:5e:00:53:00 \xc2\xb7 MAC") && at("LLDP", "CHASSIS ID", 14, 9) &&
              is("LLDP", "PORT ID", "Gi1/0/14 \xc2\xb7 IFNAME") && at("LLDP", "PORT ID", 23, 11) &&
              is("LLDP", "TTL", "120 s") && at("LLDP", "TTL", 34, 4));
    check("INSPECT: a chassis MAC the record does not keep offers no filter",
          field("LLDP", "CHASSIS ID") && field("LLDP", "CHASSIS ID")->filter[0] == '\0');
    check("INSPECT: names, capabilities, address, VLANs",
          is("LLDP", "SYSTEM NAME", "sw-access-12.example.net") && is("LLDP", "PORT DESCRIPTION", "desk 3.14") &&
              is("LLDP", "CAPABILITIES", "bridge, router \xc2\xb7 enabled bridge") &&
              is("LLDP", "MANAGEMENT ADDRESS", "192.0.2.2") && is("LLDP", "PORT VLAN ID", "20") &&
              is("LLDP", "VLAN NAME", "20 \xc2\xb7 data"));
    check("INSPECT: MAC/PHY, power, frame size, MED",
          is("LLDP", "MAC/PHY", "autonegotiation supported, enabled \xc2\xb7 MAU type 30") &&
              is("LLDP", "POWER VIA MDI",
                 "PSE \xc2\xb7 supported \xc2\xb7 enabled \xc2\xb7 pair signal \xc2\xb7 class 4") &&
              is("LLDP", "POWER 802.3AT",
                 "type 2 PSE \xc2\xb7 priority low \xc2\xb7 requested 25.5 W \xc2\xb7 allocated 25.5 W") &&
              is("LLDP", "MAX FRAME SIZE", "1522") && is("LLDP", "MED CAPABILITIES", "network connectivity \xc2\xb7 0x000f") &&
              is("LLDP", "NETWORK POLICY",
                 "voice \xc2\xb7 VLAN 30 \xc2\xb7 tagged \xc2\xb7 priority 5 \xc2\xb7 DSCP 46") &&
              is("LLDP", "ORGANIZATION TLV", "OUI 00:00:5e \xc2\xb7 subtype 1 \xc2\xb7 3 bytes") &&
              is("LLDP", "END", "end of the LLDPDU"));
    check("every cut of it, on the heap", all_cuts(F.b, F.n));
}

static void test_lldp_edges(void)
{
    struct ppc_lldp l;
    struct pf_lldp x = { 1, 1, "Gi1/0/1", 0, NULL, NULL, 0, 0, 0, 0, 0, 0 };
    uint8_t m[6];
    uint8_t b[600];
    char longname[200];
    int i;

    pf_lldp_frame(&F, &x);
    check("TTL 0: a shutdown, read whole", ppc_lldp_parse(F.b + 14, F.n - 14, &l) == 0 &&
                                              (l.flags & PPC_L2C_F_SHUTDOWN) && l.ttl_s == 0);
    {
        struct ppc_row_text t;
        struct pf_lldp y = { 1, 1, "Gi1/0/1", 0, "sw-a.example.net", NULL, 0, 0, 0, 0, 0, 0 };

        pf_lldp_frame(&F, &y);
        row(F.b, F.n, &t);
        check("a shutdown's row", strcmp(t.info, "LLDP 00:00:5e:00:53:01, port Gi1/0/1, shutdown") == 0);
    }
    /* The mandatory three out of order. */
    fb_reset(&F);
    pf_mac(m, 1);
    pf_tlv_id(&F, 2, 5, "Gi1/0/1", 7);
    pf_tlv_id(&F, 1, 4, m, 6);
    check("port id before chassis id: refused, BAD", ppc_lldp_parse(F.b, F.n, &l) == -1 && (l.flags & PPC_L2C_F_BAD));
    fb_reset(&F);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 5, "Gi1/0/1", 7);
    pf_tlv(&F, 0, NULL, 0);
    check("no TTL: refused", ppc_lldp_parse(F.b, F.n, &l) == -1 && strcmp(l.port, "Gi1/0/1") == 0);
    fb_reset(&F);
    pf_tlv_id(&F, 1, 4, m, 6);
    check("the bytes end after the chassis id: refused, TRUNC",
          ppc_lldp_parse(F.b, F.n, &l) == -1 && (l.flags & PPC_L2C_F_TRUNC) && strcmp(l.chassis, "00:00:5e:00:53:01") == 0);
    check("nothing at all", ppc_lldp_parse(NULL, 100, &l) == -1 && ppc_lldp_parse(F.b, 0, &l) == -1);
    /* A TLV that says it is longer than the frame. */
    fb_reset(&F);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 5, "Gi1/0/1", 7);
    b[0] = 0;
    b[1] = 30;
    pf_tlv(&F, 3, b, 2);
    fb_u16(&F, 5u << 9 | 511u);
    fb_put(&F, "sw", 2);
    check("a TLV of 511 bytes in 2: TRUNC, the rest stands", ppc_lldp_parse(F.b, F.n, &l) == 0 &&
                                                                 (l.flags & PPC_L2C_F_TRUNC) && l.sys_name[0] == '\0' &&
                                                                 l.ttl_s == 30);
    /* Zero-length TLVs, a long name, NULs and control bytes, more VLAN names than kept. */
    fb_reset(&F);
    pf_tlv_id(&F, 1, 5, "\x01\xc0\x00\x02\x09", 5); /* network address: IPv4 192.0.2.9 */
    pf_tlv_id(&F, 2, 3, "\x00\x00\x5e\x00\x53\x07", 6);
    pf_tlv(&F, 3, b, 2);
    pf_tlv(&F, 4, NULL, 0);
    for (i = 0; i < 199; i++) {
        longname[i] = (char)('a' + i % 26);
    }
    longname[199] = '\0';
    pf_tlv_text(&F, 5, longname);
    pf_tlv(&F, 6, "line one\nline\ttwo\x7f\xff\0\0", 21);
    pf_tlv(&F, 7, NULL, 0);
    for (i = 0; i < 6; i++) {
        uint8_t vn[6] = { 0, (uint8_t)(10 + i), 3, 'v', 'l', (uint8_t)('0' + i) };

        pf_org(&F, 0x0080c2, 3, vn, 6);
    }
    pf_org(&F, 0x0080c2, 3, "\x00\x63\x20xx", 5); /* a name longer than the TLV */
    pf_tlv(&F, 127, "\x00\x80", 2);              /* an org TLV too short for its OUI and subtype */
    pf_tlv(&F, 0, NULL, 0);
    pf_tlv_text(&F, 5, "after the end");
    check("a network-address chassis id as an address, a MAC port id as a MAC",
          ppc_lldp_parse(F.b, F.n, &l) == 0 && l.chassis_sub == 5 && strcmp(l.chassis, "192.0.2.9") == 0 &&
              l.port_sub == 3 && strcmp(l.port, "00:00:5e:00:53:07") == 0);
    check("a zero-length description is empty; a zero-length capabilities TLV is BAD",
          l.port_desc[0] == '\0' && l.caps == 0 && (l.flags & PPC_L2C_F_BAD));
    check("a 199-byte name cut to 47 with CUT",
          strlen(l.sys_name) == PPC_L2C_NAME - 1 && strncmp(l.sys_name, longname, PPC_L2C_NAME - 1) == 0 &&
              (l.flags & PPC_L2C_F_CUT));
    check("text ends at its NUL; control and high bytes become dots",
          strcmp(l.sys_desc, "line one.line.two..") == 0);
    check("four VLAN names kept, MORE for the rest", l.vlans_n == PPC_L2C_VLANS && l.vlan_id[3] == 13 &&
                                                         strcmp(l.vlan_name[3], "vl3") == 0 && (l.flags & PPC_L2C_F_MORE));
    check("nothing after the End TLV is read", strcmp(l.sys_name, "after the end") != 0);
    /* An IPv6 chassis id, a port id of an unknown subtype, an IPv6 management address. */
    fb_reset(&F);
    {
        uint8_t ip6[17] = { 2, 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
        uint8_t mg[24] = { 17, 2, 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 0, 0, 0, 1, 0 };

        pf_tlv_id(&F, 1, 5, ip6, 17);
        pf_tlv_id(&F, 2, 7, "port\x01name", 9);
        pf_tlv(&F, 3, b, 2);
        pf_tlv(&F, 8, mg, 24);
        pf_tlv(&F, 8, "\x05\x01\xc0\x00\x02\x03\x02\x00\x00\x00\x01\x00", 12); /* a second: the first stands */
        pf_tlv(&F, 0, NULL, 0);
    }
    check("an IPv6 chassis id, a local port id made printable, the first management address",
          ppc_lldp_parse(F.b, F.n, &l) == 0 && strcmp(l.chassis, "2001:db8::1") == 0 &&
              strcmp(l.port, "port.name") == 0 && l.mgmt_af == PPC_L2C_AF_IPV6 && l.mgmt[15] == 2);
    /* 802.3bt power with class 8; LLDP-MED extended power from a PD. */
    fb_reset(&F);
    pf_mac(m, 9);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 3, m, 6);
    pf_tlv(&F, 3, b, 2);
    {
        uint8_t bt[25];

        memset(bt, 0, sizeof(bt));
        bt[0] = 0x07;
        bt[1] = 2;
        bt[2] = 5;
        bt[3] = 0x10;
        bt[5] = 200;
        bt[7] = 199;
        bt[16] = 0x00;
        bt[17] = 0x08; /* power class ext: class 8 */
        pf_org(&F, 0x00120f, 2, bt, 25);
        pf_org(&F, 0x0012bb, 4, "\x42\x00\x41", 3);
        pf_org(&F, 0x0012bb, 1, "\x00\x01\x09", 3); /* a device class that cannot be */
    }
    pf_tlv(&F, 0, NULL, 0);
    check("802.3bt: class 8; a PD's extended power is what it asks for; a bad MED class is BAD",
          ppc_lldp_parse(F.b, F.n, &l) == 0 && (l.poe & PPC_POE_CLASS) && l.poe_class == 8 && l.poe_req_dw == 200 &&
              l.poe_alloc_dw == 199 && l.med_class == 0 && (l.flags & PPC_L2C_F_BAD));
    fb_reset(&F);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 3, m, 6);
    pf_tlv(&F, 3, b, 2);
    pf_org(&F, 0x00120f, 2, "\x00\x01\x03\x51\x00\x3f\x00\x3f", 8); /* a PD: 6.3 W asked, and given to it */
    pf_tlv(&F, 0, NULL, 0);
    check("802.3at from a PD: what it asks for, and nothing allocated by it",
          ppc_lldp_parse(F.b, F.n, &l) == 0 && l.poe == (PPC_POE_ADVERTISED | PPC_POE_CLASS | PPC_POE_REQ) &&
              l.poe_req_dw == 63 && l.poe_alloc_dw == 0);
    fb_reset(&F);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 3, m, 6);
    pf_tlv(&F, 3, b, 2);
    pf_org(&F, 0x0012bb, 4, "\x02\x00\x9a", 3); /* a PSE: 15.4 W given */
    pf_org(&F, 0x0012bb, 2, "\x01\xc0\x00\x00", 4); /* voice: unknown policy */
    pf_tlv(&F, 0, NULL, 0);
    check("LLDP-MED extended power from a PSE; an unknown voice policy says so",
          ppc_lldp_parse(F.b, F.n, &l) == 0 && (l.poe & PPC_POE_PSE) && (l.poe & PPC_POE_ALLOC) && l.poe_alloc_dw == 154 &&
              l.voice == (1 | 2 | 4));
    /* The TLV bound: 600 bytes of zero-length unknown TLVs. */
    fb_reset(&F);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 3, m, 6);
    pf_tlv(&F, 3, b, 2);
    for (i = 0; i < 600; i++) {
        pf_tlv(&F, 9, NULL, 0);
    }
    check("more TLVs than the walk's bound: MORE, stopped", ppc_lldp_parse(F.b, F.n, &l) == 0 &&
                                                               (l.flags & PPC_L2C_F_MORE) && l.tlvs == 512);
    /* A frame past 1,024 bytes of PDU: HEADERS keeps 1,024 of it. */
    fb_reset(&F);
    pf_mac(m, 1);
    pf_eth(&F, PF_LLDP_DST, m, 0x88cc, 0, 0);
    pf_tlv_id(&F, 1, 4, m, 6);
    pf_tlv_id(&F, 2, 3, m, 6);
    pf_tlv(&F, 3, b, 2);
    memset(b, 'd', sizeof(b));
    pf_tlv(&F, 6, b, 500);
    pf_tlv(&F, 6, b, 500);
    pf_tlv(&F, 6, b, 300);
    pf_tlv(&F, 0, NULL, 0);
    check("HEADERS keeps 1,024 bytes of a longer LLDPDU, FULL all of it",
          F.n > 14 + 1024 && stored(F.b, F.n, PPC_KEEP_HEADERS) == 14 + 1024 && stored(F.b, F.n, PPC_KEEP_FULL) == F.n);
}

/* ---- the shapes of several vendors (synthetic: ppc_portframes.h) ------------------------------ */

static void test_vendors(void)
{
    char what[240];
    unsigned i;

    for (i = 0; i < PF_VENDORS; i++) {
        const struct pf_vendor *v = &PF_VENDOR[i];
        struct ppc_lldp l;
        struct ppc_cdp c;
        uint32_t pdu;
        enum ppc_l2c_kind k;
        int ok;

        pf_vendor_frame(&F, i);
        k = ppc_l2c_classify(F.b, F.n, &pdu);
        if (v->cdp) {
            ok = k == PPC_L2C_CDP && ppc_cdp_parse(F.b + pdu, F.n - pdu, &c) == 0 && c.flags == v->flags &&
                 strcmp(c.device_id, v->chassis) == 0 && strcmp(c.port, v->port) == 0 && strcmp(c.platform, v->port_desc) == 0 &&
                 c.caps == v->caps && c.native_vlan == v->vlan && c.voice_vlan == v->voice;
        } else {
            ok = k == PPC_L2C_LLDP && ppc_lldp_parse(F.b + pdu, F.n - pdu, &l) == 0 && l.flags == v->flags &&
                 strcmp(l.chassis, v->chassis) == 0 && strcmp(l.port, v->port) == 0 && strcmp(l.port_desc, v->port_desc) == 0 &&
                 strcmp(l.sys_name, v->name) == 0 && l.caps == v->caps && l.pvid == v->vlan &&
                 ((l.voice & 7u) == 3u ? l.voice_vlan : 0) == v->voice;
        }
        snprintf(what, sizeof(what), "synthetic, %s: read whole", v->what);
        check(what, ok);
        if (!ok) {
            printf("     kind %d, %s\n", (int)k, v->cdp ? c.device_id : l.chassis);
        }
        snprintf(what, sizeof(what), "synthetic %u: every cut of it, on the heap", i);
        check(what, all_cuts(F.b, F.n));
        /* one byte wrong anywhere: read or refused, never past the end */
        {
            uint32_t at;

            for (at = 14, ok = 1; at < F.n && ok; at++) {
                uint8_t *h = malloc(F.n);
                struct ppc_record r;
                struct ppc_row_text t;
                uint32_t pay;

                memcpy(h, F.b, F.n);
                h[at] ^= 0xffu;
                pay = decode(h, F.n, &r);
                ppc_format_row(&r, h, F.n, &t);
                memset(&S, 0, sizeof(S));
                S.n = F.n;
                S.r = &r;
                ppc_dissect(&r, h, F.n, on_item, &S);
                ok = pay <= F.n && printable(t.info, sizeof(t.info)) && S.bad == 0;
                free(h);
            }
            snprintf(what, sizeof(what), "synthetic %u: any one byte turned over is read or refused inside the frame", i);
            check(what, ok);
        }
    }
}

/* ---- CDP --------------------------------------------------------------------------------- */

static void test_cdp(void)
{
    struct ppc_cdp c;
    struct ppc_row_text t;
    struct ppc_record r;
    uint32_t pdu;
    uint32_t len_at;
    uint8_t m[6];

    /* A switch's CDPv2: device, addresses (IPv4 then IPv6), port, caps,
     * software, platform, VTP domain, native VLAN, duplex, VoIP VLAN, power. */
    fb_reset(&F);
    pf_mac(m, 1);
    fb_put(&F, PF_CDP_DST, 6);
    fb_put(&F, m, 6);
    len_at = F.n;
    fb_u16(&F, 0);
    fb_put(&F, "\xaa\xaa\x03\x00\x00\x0c\x20\x00", 8);
    fb_u8(&F, 2);
    fb_u8(&F, 180);
    fb_u16(&F, 0xbeef);
    pf_cdp_tlv(&F, 0x0001, "sw-access-12.example.net", 24);
    {
        static const uint8_t addrs[] = { 0, 0, 0, 2,
                                         1, 1, 0xcc, 0, 4, 192, 0, 2, 2,
                                         2, 8, 0xaa, 0xaa, 0x03, 0, 0, 0, 0x86, 0xdd, 0, 16,
                                         0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 };

        pf_cdp_tlv(&F, 0x0002, addrs, sizeof(addrs));
    }
    pf_cdp_tlv(&F, 0x0003, "GigabitEthernet1/0/14", 21);
    pf_cdp_tlv(&F, 0x0004, "\x00\x00\x00\x28", 4); /* switch, IGMP */
    pf_cdp_tlv(&F, 0x0005, "Example software, Version 1.0", 29);
    pf_cdp_tlv(&F, 0x0006, "example-platform", 16);
    pf_cdp_tlv(&F, 0x0009, "example-vtp", 11);
    pf_cdp_tlv(&F, 0x000a, "\x00\x14", 2);
    pf_cdp_tlv(&F, 0x000b, "\x01", 1);
    pf_cdp_tlv(&F, 0x000e, "\x01\x00\x1e", 3);
    pf_cdp_tlv(&F, 0x0010, "\x3c\x28", 2); /* 15400 mW */
    fb_set16(&F, len_at, F.n - len_at - 2u);
    ppc_l2c_classify(F.b, F.n, &pdu);
    check("a switch's CDPv2 parses whole", ppc_cdp_parse(F.b + pdu, F.n - pdu, &c) == 0 && c.flags == 0 &&
                                               c.version == 2 && c.ttl_s == 180 && c.tlvs == 11);
    check("device id, port, platform, VTP domain",
          strcmp(c.device_id, "sw-access-12.example.net") == 0 && strcmp(c.port, "GigabitEthernet1/0/14") == 0 &&
              strcmp(c.platform, "example-platform") == 0 && strcmp(c.vtp_domain, "example-vtp") == 0);
    check("capabilities: a switch is a bridge", c.caps == PPC_CAP_BRIDGE);
    check("the first address, IPv4", c.mgmt_af == PPC_L2C_AF_IPV4 && c.mgmt[0] == 192 && c.mgmt[3] == 2);
    /* Audit M7: 0x0010 is Power Consumption, the sender's own draw (Wireshark
     * packet-cdp.c TYPE_POWER, "Power Consumption"): it was read as power the
     * switch allocates this port. It is no power advertised for the port. */
    check("native VLAN 20, voice VLAN 30, full duplex; 15.4 W is what the switch itself draws, not an allocation (M7)",
          c.native_vlan == 20 && c.voice_vlan == 30 && c.duplex == 2 && c.power_used_mw == 15400 && c.poe == 0 &&
              c.poe_alloc_dw == 0);
    decode(F.b, F.n, &r);
    check("the decoder: CDP, version and TTL in b, the PDU after SNAP",
          r.info == PPC_INFO_L2CTL && r.a == PPC_L2C_CDP && r.b == (2u << 8 | 180u) &&
              strcmp(ppc_proto_word(&r), "CDP") == 0 && stored(F.b, F.n, PPC_KEEP_HEADERS) == F.n);
    row(F.b, F.n, &t);
    check("its row", strcmp(t.info, "CDP sw-access-12.example.net, port GigabitEthernet1/0/14, native VLAN 20, "
                                    "voice VLAN 30") == 0);
    dissect(F.b, F.n);
    check("INSPECT: SNAP, CDP's header and TLVs",
          S.bad == 0 && S.mac_miss == 0 && is("Ethernet", "SNAP", "OUI 00:00:0c \xc2\xb7 PID 0x2000") &&
              is("CDP", "VERSION", "2") && is("CDP", "TTL", "180 s") && is("CDP", "DEVICE ID", "sw-access-12.example.net") &&
              is("CDP", "ADDRESSES", "2 \xc2\xb7 192.0.2.2") && is("CDP", "PORT ID", "GigabitEthernet1/0/14") &&
              is("CDP", "CAPABILITIES", "switch, IGMP") && is("CDP", "NATIVE VLAN", "20") &&
              is("CDP", "DUPLEX", "full") && is("CDP", "VOICE VLAN", "30") && is("CDP", "POWER CONSUMPTION", "15400 mW") &&
              at("CDP", "DEVICE ID", 26, 28));
    check("every cut of it, on the heap", all_cuts(F.b, F.n));

    /* The address list with IPv6 first; capabilities of a router, a phone, a host. */
    fb_reset(&F);
    fb_put(&F, "\x02\xff\x00\x00", 4);
    pf_cdp_tlv(&F, 0x0002,
               "\x00\x00\x00\x01\x02\x08\xaa\xaa\x03\x00\x00\x00\x86\xdd\x00\x10"
               "\x20\x01\x0d\xb8\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x05",
               32);
    pf_cdp_tlv(&F, 0x0004, "\x00\x00\x05\x91", 4); /* router, host, phone, remotely managed, TPMR */
    check("an IPv6 address; router, station, phone and TPMR from CDP's bits",
          ppc_cdp_parse(F.b, F.n, &c) == 0 && c.mgmt_af == PPC_L2C_AF_IPV6 && c.mgmt[15] == 5 &&
              c.caps == (PPC_CAP_ROUTER | PPC_CAP_STATION | PPC_CAP_PHONE | PPC_CAP_TPMR) && c.ttl_s == 255);
    /* Version 9, a TLV of length 2, padding, a TLV past the end, an address list that lies. */
    fb_reset(&F);
    fb_put(&F, "\x09\x10\x00\x00", 4);
    pf_cdp_tlv(&F, 0x0001, "a", 1);
    check("an unknown version is BAD, the TLVs still read", ppc_cdp_parse(F.b, F.n, &c) == 0 &&
                                                              (c.flags & PPC_L2C_F_BAD) && strcmp(c.device_id, "a") == 0);
    fb_reset(&F);
    fb_put(&F, "\x02\x10\x00\x00", 4);
    pf_cdp_tlv(&F, 0x0001, "sw", 2);
    fb_zero(&F, 7);
    check("Ethernet padding after the TLVs is no fault", ppc_cdp_parse(F.b, F.n, &c) == 0 && c.flags == 0);
    F.n -= 4;
    F.b[F.n - 1] = 1;
    check("but bytes that are not padding are a TLV cut short", ppc_cdp_parse(F.b, F.n, &c) == 0 &&
                                                                   (c.flags & PPC_L2C_F_TRUNC));
    fb_reset(&F);
    fb_put(&F, "\x02\x10\x00\x00\x00\x01\x00\x02", 8);
    check("a TLV length under its own header is BAD", ppc_cdp_parse(F.b, F.n, &c) == 0 && (c.flags & PPC_L2C_F_BAD));
    fb_reset(&F);
    fb_put(&F, "\x02\x10\x00\x00\x00\x01\x01\x00sw", 10);
    check("a TLV longer than the frame is TRUNC", ppc_cdp_parse(F.b, F.n, &c) == 0 && (c.flags & PPC_L2C_F_TRUNC));
    fb_reset(&F);
    fb_put(&F, "\x02\x10\x00\x00", 4);
    pf_cdp_tlv(&F, 0x0002, "\xff\xff\xff\xff\x01\x01\xcc\x00\x04\xc0\x00\x02", 12);
    check("an address list that claims more than it holds is BAD", ppc_cdp_parse(F.b, F.n, &c) == 0 &&
                                                                      (c.flags & PPC_L2C_F_BAD) && c.mgmt_af == 0);
    check("a header cut short is refused", ppc_cdp_parse(F.b, 3, &c) == -1 && (c.flags & PPC_L2C_F_TRUNC) &&
                                               c.version == 2);
    /* Audit M7: Power Available (0x001a), the switch's answer in Cisco's
     * power negotiation, byte by byte as Wireshark's packet-cdp.c reads it:
     * request id (2), management id (2), power available (4, mW), then the
     * most it could give (4, mW). */
    fb_reset(&F);
    fb_put(&F, PF_CDP_DST, 6);
    fb_put(&F, m, 6);
    len_at = F.n;
    fb_u16(&F, 0);
    fb_put(&F, "\xaa\xaa\x03\x00\x00\x0c\x20\x00", 8);
    fb_u8(&F, 2);
    fb_u8(&F, 180);
    fb_u16(&F, 0xbeef);
    pf_cdp_tlv(&F, 0x0001, "sw-access-12.example.net", 24);
    pf_cdp_tlv(&F, 0x001a, "\x00\x05\x00\x01\x00\x00\x3c\x28\x00\x00\x75\x30", 12); /* 15400 of 30000 mW */
    fb_set16(&F, len_at, F.n - len_at - 2u);
    fb_pad(&F);
    ppc_l2c_classify(F.b, F.n, &pdu);
    check("M7: Power Available: advertised, allocated 15.4 W of at most 30 W",
          ppc_cdp_parse(F.b + pdu, F.n - pdu, &c) == 0 && c.flags == 0 && c.poe == (PPC_POE_ADVERTISED | PPC_POE_ALLOC) &&
              c.poe_alloc_dw == 154 && c.poe_avail_mw == 15400 && c.poe_avail_max_mw == 30000 && c.power_used_mw == 0);
    dissect(F.b, F.n);
    check("M7: INSPECT names Power Available as the switch sends it",
          is("CDP", "POWER AVAILABLE", "15400 mW (most 30000 mW)"));
    F.b[pdu + 4 + 28 + 2] = 0;
    F.b[pdu + 4 + 28 + 3] = 4 + 6; /* six bytes: too short to hold a figure */
    check("M7: a Power Available too short is BAD, and no power is made of it",
          ppc_cdp_parse(F.b + pdu, 4 + 28 + 10, &c) == 0 && (c.flags & PPC_L2C_F_BAD) && c.poe == 0);
}

/* ---- spanning tree ----------------------------------------------------------------------- */

static void test_stp(void)
{
    struct pf_bpdu bp;
    struct ppc_stp s;
    struct ppc_record r;
    struct ppc_row_text t;
    uint32_t pdu;

    memset(&bp, 0, sizeof(bp));
    bp.src = 1;
    bp.flags = PPC_STP_FLAG_TC;
    bp.root_prio = 0x8000;
    bp.root = 0;
    bp.cost = 4;
    bp.bridge_prio = 0x8000;
    bp.bridge = 1;
    bp.port_id = 0x8001;
    pf_bpdu_frame(&F, &bp);
    ppc_l2c_classify(F.b, F.n, &pdu);
    check("an 802.1D configuration BPDU", ppc_stp_parse(F.b + pdu, F.n - pdu, 0, &s) == 0 && s.flags == 0 &&
                                              s.version == 0 && s.type == 0 && s.bflags == PPC_STP_FLAG_TC);
    check("root, cost, bridge, port, timers",
          s.root[0] == 0x80 && s.root[7] == 0 && s.root_cost == 4 && s.bridge[7] == 1 && s.port_id == 0x8001 &&
              s.msg_age == 256 && s.max_age == 20 * 256 && s.hello == 512 && s.fwd_delay == 15 * 256 && !s.pvst);
    decode(F.b, F.n, &r);
    row(F.b, F.n, &t);
    check("the decoder: STP, version, type and flags in b; HEADERS keeps the BPDU",
          r.info == PPC_INFO_L2CTL && r.a == PPC_L2C_STP && r.b == PPC_STP_FLAG_TC &&
              strcmp(ppc_proto_word(&r), "STP") == 0 && stored(F.b, F.n, PPC_KEEP_HEADERS) == F.n);
    check("its row", strcmp(t.info, "STP root 8000.00:00:5e:00:53:00 cost 4, bridge 8000.00:00:5e:00:53:01 port "
                                    "0x8001, TC") == 0);
    dissect(F.b, F.n);
    check("INSPECT: LLC, the BPDU's fields",
          S.bad == 0 && is("Ethernet", "LLC", "DSAP 0x42 \xc2\xb7 SSAP 0x42 \xc2\xb7 UI") &&
              is("STP", "FLAGS", "topology change") &&
              is("STP", "ROOT", "8000.00:00:5e:00:53:00 \xc2\xb7 priority 32768") && is("STP", "ROOT PATH COST", "4") &&
              is("STP", "PORT", "0x8001 \xc2\xb7 priority 128 \xc2\xb7 number 1") && is("STP", "HELLO TIME", "2.00 s") &&
              at("STP", "ROOT", 22, 8));
    check("every cut of it, on the heap", all_cuts(F.b, F.n));

    bp.version = 2;
    bp.type = 2;
    bp.flags = 0x3c; /* designated, learning, forwarding */
    pf_bpdu_frame(&F, &bp);
    row(F.b, F.n, &t);
    decode(F.b, F.n, &r);
    check("an RST BPDU: RSTP, its role and state in the row",
          ppc_stp_parse(F.b + 17, F.n - 17, 0, &s) == 0 && s.version == 2 && strcmp(ppc_proto_word(&r), "RSTP") == 0 &&
              strcmp(t.info, "RSTP root 8000.00:00:5e:00:53:00 cost 4, bridge 8000.00:00:5e:00:53:01 port 0x8001, "
                             "designated forwarding") == 0);

    bp.version = 3;
    bp.mstis = 2;
    bp.mst_name = "region-a";
    bp.bridge = 5;
    pf_bpdu_frame(&F, &bp);
    decode(F.b, F.n, &r);
    check("an MST BPDU: name, revision, the CIST bridge, two MSTIs",
          ppc_stp_parse(F.b + 17, F.n - 17, 0, &s) == 0 && s.flags == 0 && strcmp(s.mst_name, "region-a") == 0 &&
              s.mst_rev == 7 && s.mst_msti == 2 && s.bridge[7] == 5 && strcmp(ppc_proto_word(&r), "MSTP") == 0);
    dissect(F.b, F.n);
    check("INSPECT: the MST configuration", S.bad == 0 && is("MSTP", "MST CONFIG NAME", "region-a") &&
                                               is("MSTP", "MSTI", "2 instances") && is("MSTP", "MST REVISION", "7"));
    check("every cut of it, on the heap", all_cuts(F.b, F.n));
    F.b[17 + 37] = 70; /* version 3 length not 64 + 16n */
    check("an MSTI length that is no whole record is BAD", ppc_stp_parse(F.b + 17, F.n - 17, 0, &s) == 0 &&
                                                              (s.flags & PPC_L2C_F_BAD));
    F.b[17 + 37] = 96;
    check("MSTP cut in its MSTI records: TRUNC, the whole ones counted",
          ppc_stp_parse(F.b + 17, 102 + 16 + 3, 0, &s) == 0 && (s.flags & PPC_L2C_F_TRUNC) && s.mst_msti == 1);

    memset(&bp, 0, sizeof(bp));
    bp.src = 1;
    bp.version = 2;
    bp.type = 2;
    bp.root_prio = 0x8000 + 20;
    bp.bridge_prio = 0x8000 + 20;
    bp.bridge = 1;
    bp.port_id = 0x8001;
    bp.pvst_vlan = 20;
    pf_bpdu_frame(&F, &bp);
    decode(F.b, F.n, &r);
    check("PVST+: its VLAN TLV after the BPDU; PVST+ in b",
          ppc_stp_parse(F.b + 22, F.n - 22, 1, &s) == 0 && s.pvst && s.pvst_vlan == 20 && (r.b & 0x1000000u));
    row(F.b, F.n, &t);
    dissect(F.b, F.n);
    check("its row and INSPECT name the VLAN", strstr(t.info, ", PVST+ VLAN 20") != NULL && S.bad == 0 &&
                                                   is("RSTP", "PVST+ VLAN", "20"));
    check("every cut of it, on the heap", all_cuts(F.b, F.n));

    /* Audit M6: a classic (802.1D) PVST+ configuration BPDU, made byte by
     * byte as a Cisco switch sends it and not by pf_bpdu_frame(): the SNAP
     * header, the 35-byte BPDU, one pad byte, then the originating VLAN TLV
     * (type 0x0000, length 2, VLAN 30) at offset 36 of the BPDU, where
     * Wireshark's packet-stp.c reads it for STP and RSTP alike. */
    {
        static const uint8_t cisco[] = {
            0x01, 0x00, 0x0c, 0xcc, 0xcc, 0xcd,             /* PVST+ group address */
            0x00, 0x00, 0x5e, 0x00, 0x53, 0x01,             /* source */
            0x00, 0x32,                                     /* 802.3 length: 8 + 36 + 6 */
            0xaa, 0xaa, 0x03, 0x00, 0x00, 0x0c, 0x01, 0x0b, /* SNAP, OUI 00000c, PID 010b */
            0x00, 0x00, 0x00, 0x00,                         /* BPDU 0: protocol 0, version 0, type 0 (config) */
            0x00,                                           /* 4: flags */
            0x80, 0x1e, 0x00, 0x00, 0x5e, 0x00, 0x53, 0x01, /* 5: root, priority 32768 + VLAN 30 */
            0x00, 0x00, 0x00, 0x04,                         /* 13: root path cost */
            0x80, 0x1e, 0x00, 0x00, 0x5e, 0x00, 0x53, 0x01, /* 17: bridge */
            0x80, 0x01,                                     /* 25: port */
            0x01, 0x00, 0x14, 0x00, 0x02, 0x00, 0x0f, 0x00, /* 27: message age, max age, hello, forward delay */
            0x00,                                           /* 35: PVST+'s pad */
            0x00, 0x00, 0x00, 0x02, 0x00, 0x1e,             /* 36: originating VLAN TLV: 30 */
            0x00, 0x00, 0x00, 0x00,                         /* to 60 bytes */
        };

        memset(&s, 0, sizeof(s));
        decode(cisco, sizeof(cisco), &r);
        check("M6: a Cisco PVST+ configuration BPDU: its VLAN is read at offset 36 (30), not one byte early (0)",
              ppc_stp_parse(cisco + 22, sizeof(cisco) - 22, 1, &s) == 0 && s.pvst && s.pvst_vlan == 30 &&
                  !(s.flags & PPC_L2C_F_TRUNC) && (r.b & 0x1000000u));
        row(cisco, sizeof(cisco), &t);
        dissect(cisco, sizeof(cisco));
        check("M6: its row and INSPECT name VLAN 30", strstr(t.info, ", PVST+ VLAN 30") != NULL && S.bad == 0 &&
                                                         is("STP", "PVST+ VLAN", "30"));
        check("M6: a PVST+ configuration BPDU cut before its TLV is truncated, never VLAN 0",
              ppc_stp_parse(cisco + 22, 36 + 3, 1, &s) == 0 && s.pvst_vlan == 0 && (s.flags & PPC_L2C_F_TRUNC));
    }
    {
        struct pf_bpdu cb;

        memset(&cb, 0, sizeof(cb));
        cb.src = 1;
        cb.root = 1;
        cb.bridge = 1;
        cb.pvst_vlan = 40;
        pf_bpdu_frame(&F, &cb);
    }
    check("M6: the fixture's PVST+ configuration BPDU is Cisco's layout too (VLAN 40 at 36)",
          ppc_stp_parse(F.b + 22, F.n - 22, 1, &s) == 0 && s.pvst_vlan == 40 && F.b[22 + 36 + 5] == 40);

    bp.type = 0x80;
    bp.version = 0;
    bp.pvst_vlan = 0;
    pf_bpdu_frame(&F, &bp);
    decode(F.b, F.n, &r);
    row(F.b, F.n, &t);
    check("a TCN BPDU: four bytes", ppc_stp_parse(F.b + 17, 4, 0, &s) == 0 && s.type == PPC_STP_TYPE_TCN &&
                                        strcmp(t.info, "STP topology change notification") == 0);
    F.b[17] = 1;
    check("a protocol id other than 0 is BAD", ppc_stp_parse(F.b + 17, 4, 0, &s) == -1 && (s.flags & PPC_L2C_F_BAD));
    F.b[17] = 0;
    F.b[20] = 0x55;
    check("an unknown BPDU type is BAD", ppc_stp_parse(F.b + 17, 40, 0, &s) == -1 && (s.flags & PPC_L2C_F_BAD));
    bp.type = 0;
    bp.root_prio = 0x8000;
    bp.cost = 19;
    pf_bpdu_frame(&F, &bp);
    check("a configuration BPDU cut short is refused, read as far as it goes",
          ppc_stp_parse(F.b + 17, 30, 0, &s) == -1 && (s.flags & PPC_L2C_F_TRUNC) && s.root_cost == 19 &&
              s.root[0] == 0x80 && s.port_id == 0x8001 && s.hello == 0);
}

/* ---- 802.1X ------------------------------------------------------------------------------ */

static int contains(const void *hay, size_t n, const char *needle)
{
    return memmem(hay, n, needle, strlen(needle)) != NULL;
}

static void test_eapol(void)
{
    static const char ident[] = "alice@example.net";
    struct ppc_eapol e;
    struct ppc_record r;
    struct ppc_row_text t;
    uint32_t keep;
    int i;

    pf_eapol_frame(&F, 1, 0, PPC_EAP_REQUEST, 1, 1, NULL, 0, 0);
    decode(F.b, F.n, &r);
    row(F.b, F.n, &t);
    check("EAP-Request/Identity: the header and the type",
          ppc_eapol_parse(F.b + 14, F.n - 14, &e) == 0 && e.version == 2 && e.type == 0 && e.body_len == 5 &&
              e.eap_code == 1 && e.eap_id == 1 && e.eap_len == 5 && e.eap_type == 1 && e.flags == 0);
    check("the decoder: EAPOL, type, code and EAP type in b",
          r.info == PPC_INFO_L2CTL && r.a == PPC_L2C_EAPOL && r.b == (1u << 8 | 1u) &&
              strcmp(ppc_proto_word(&r), "EAPOL") == 0 && strcmp(t.info, "EAPOL EAP Request, Identity, id 1") == 0);

    pf_eapol_frame(&F, 2, 0, PPC_EAP_RESPONSE, 1, 1, ident, sizeof(ident) - 1, 0);
    keep = stored(F.b, F.n, PPC_KEEP_HEADERS);
    check("EAP-Response/Identity: HEADERS keeps 4 + 5 bytes, not one of the identity",
          keep == 14 + 9 && !contains(F.b, keep, "alice") && contains(F.b, F.n, "alice"));
    check("the parser reads no byte of it",
          ppc_eapol_parse(F.b + 14, F.n - 14, &e) == 0 && e.eap_type == 1 && e.eap_len == 5 + 17 &&
              !contains(&e, sizeof(e), "alice"));
    row(F.b, F.n, &t);
    check("its row, under FULL too, names no identity", strcmp(t.info, "EAPOL EAP Response, Identity, id 1") == 0);
    dissect(F.b, F.n);
    {
        int leak = 0;

        for (i = 0; i < S.nitems; i++) {
            leak |= strstr(S.item[i].text, "alice") != NULL || strstr(S.item[i].text, "example.net") != NULL;
        }
        check("INSPECT under FULL: the EAP header's fields, the data's size, never its text",
              !leak && S.bad == 0 && S.mac_miss == 0 && is("EAPOL", "TYPE", "0 EAP") && is("EAP", "CODE", "2 response") &&
                  is("EAP", "TYPE", "1 IDENTITY") && is("EAP", "PAYLOAD", "17 B \xc2\xb7 stored") &&
                  at("EAP", "TYPE", 22, 1));
    }
    dissect(F.b, keep);
    check("INSPECT under HEADERS: the data not stored", S.bad == 0 && is("EAP", "PAYLOAD", "17 B \xc2\xb7 not stored"));
    check("every cut of it, on the heap", all_cuts(F.b, F.n));

    pf_eapol_frame(&F, 1, 0, PPC_EAP_REQUEST, 2, 25, "\x20", 1, 30);
    check("a PEAP request under a VLAN tag: 4 + 5 kept",
          stored(F.b, F.n, PPC_KEEP_HEADERS) == 18 + 9 && ppc_eapol_parse(F.b + 18, F.n - 18, &e) == 0 &&
              e.eap_type == 25);
    pf_eapol_frame(&F, 1, 0, PPC_EAP_SUCCESS, 2, 0, NULL, 0, 0);
    row(F.b, F.n, &t);
    check("EAP-Success: 4 + 4 kept, no type", stored(F.b, F.n, PPC_KEEP_HEADERS) == 14 + 8 &&
                                                  ppc_eapol_parse(F.b + 14, F.n - 14, &e) == 0 && e.eap_type == 0 &&
                                                  strcmp(t.info, "EAPOL EAP Success, id 2") == 0);
    pf_eapol_frame(&F, 1, 0, PPC_EAP_FAILURE, 3, 0, NULL, 0, 0);
    row(F.b, F.n, &t);
    check("EAP-Failure", strcmp(t.info, "EAPOL EAP Failure, id 3") == 0);
    pf_eapol_frame(&F, 2, PPC_EAPOL_START, 0, 0, 0, NULL, 0, 0);
    row(F.b, F.n, &t);
    check("EAPOL-Start: its header only", stored(F.b, F.n, PPC_KEEP_HEADERS) == 18 && strcmp(t.info, "EAPOL Start") == 0);
    {
        uint8_t key[95];

        memset(key, 0x5a, sizeof(key));
        pf_eapol_frame(&F, 1, PPC_EAPOL_KEY, 0, 0, 0, key, sizeof(key), 0);
        row(F.b, F.n, &t);
        check("EAPOL-Key: its header only, never the key descriptor",
              stored(F.b, F.n, PPC_KEEP_HEADERS) == 18 && strcmp(t.info, "EAPOL Key") == 0 &&
                  ppc_eapol_parse(F.b + 14, F.n - 14, &e) == 0 && e.body_len == 95);
    }
    pf_eapol_frame(&F, 2, PPC_EAPOL_LOGOFF, 0, 0, 0, NULL, 0, 0);
    row(F.b, F.n, &t);
    check("EAPOL-Logoff", strcmp(t.info, "EAPOL Logoff") == 0);
    pf_eapol_frame(&F, 2, PPC_EAPOL_MKA, 0, 0, 0, "\x01\x10secret", 8, 0);
    row(F.b, F.n, &t);
    check("MACsec key agreement is named, and HEADERS keeps its EAPOL header only",
          strcmp(t.info, "EAPOL MKA") == 0 && stored(F.b, F.n, PPC_KEEP_HEADERS) == 14 + 4);
    pf_eapol_frame(&F, 2, PPC_EAPOL_ANN_REQ, 0, 0, 0, NULL, 0, 0);
    row(F.b, F.n, &t);
    check("an EAPOL announcement request", strcmp(t.info, "EAPOL Announcement request") == 0);
    pf_eapol_frame(&F, 2, 9, 0, 0, 0, NULL, 0, 0);
    row(F.b, F.n, &t);
    check("an unknown EAPOL type", strcmp(t.info, "EAPOL type 9") == 0);
    pf_eapol_frame(&F, 1, 0, PPC_EAP_REQUEST, 1, 1, NULL, 0, 0);
    F.b[17] = 2; /* EAP body shorter than an EAP header */
    check("an EAP body under four bytes is BAD", ppc_eapol_parse(F.b + 14, F.n - 14, &e) == 0 &&
                                                    (e.flags & PPC_L2C_F_BAD) && e.eap_code == 0);
    F.b[17] = 200;
    check("a body longer than the frame is TRUNC", ppc_eapol_parse(F.b + 14, F.n - 14, &e) == 0 &&
                                                      (e.flags & PPC_L2C_F_TRUNC) && e.eap_code == 1);
    check("a header cut short is refused", ppc_eapol_parse(F.b + 14, 3, &e) == -1 && (e.flags & PPC_L2C_F_TRUNC));
    F.b[17] = 5;
    check("EAP cut inside its header: TRUNC, read", ppc_eapol_parse(F.b + 14, 7, &e) == 0 && (e.flags & PPC_L2C_F_TRUNC));
    check("keep length: 0 for none, bounded by the bytes",
          ppc_l2c_keep_len(PPC_L2C_NONE, F.b, F.n, 14) == 0 && ppc_l2c_keep_len(PPC_L2C_EAPOL, F.b, 16, 14) == 16 &&
              ppc_l2c_keep_len(PPC_L2C_EAPOL, F.b, 10, 14) == 0 && ppc_l2c_keep_len(PPC_L2C_EAPOL, NULL, 60, 14) == 0);
}

int main(void)
{
    test_classify();
    test_lldp();
    test_lldp_edges();
    test_vendors();
    test_cdp();
    test_stp();
    test_eapol();
    printf("ppc_l2ctl_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
