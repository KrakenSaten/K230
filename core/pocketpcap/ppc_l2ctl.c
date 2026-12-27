/*
 * pocketpcap: the switch's own protocols, parsed. See ppc_l2ctl.h.
 *
 * Shape: each parser walks its PDU once from the start; n is the first byte
 * it may not read. Every TLV or field is checked against n before it is
 * read, every loop advances by at least a TLV header and has a fixed bound
 * besides, and nothing recurses. Text is copied cut to its field, ends at
 * its first NUL, is made printable ASCII ('.' for anything else, as
 * ppc_sanitize() does) and is NUL-terminated. Nothing here allocates, reads
 * a clock or formats with the printf family (tests/packetshark_lint.sh).
 *
 * Layouts (DOCUMENTED, from the standards; no hardware is involved):
 *   LLDP     IEEE 802.1AB-2016 clause 8 (TLVs), Annex D (IEEE 802.1
 *            organizationally specific TLVs), IEEE 802.3-2018 clause 79
 *            (IEEE 802.3 TLVs: MAC/PHY, power via MDI with its 802.3at and
 *            802.3bt extensions, maximum frame size), ANSI/TIA-1057 clause 10
 *            (LLDP-MED: capabilities, network policy, extended power)
 *   CDP      Cisco's Discovery Protocol as Cisco and Wireshark's dissector
 *            describe it (header: version, TTL, checksum; TLVs of type,
 *            length including the 4-byte header, value)
 *   BPDUs    IEEE 802.1D-2004 clause 9 (configuration, TCN), 802.1Q-2018
 *            clause 14 (RST and MST BPDUs); PVST+ as Cisco's SSTP: a BPDU in
 *            SNAP (OUI 00000c, PID 0x010b) followed by a TLV of type 0,
 *            length 2, carrying the originating VLAN
 *   EAPOL    IEEE 802.1X-2010 clause 11; EAP's header from RFC 3748 4.1
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ppc_l2ctl.h"

#include "ppc_record.h"

#include <string.h>

#define ETH_HDR 14u
#define VLAN_TAGS_MAX 2
/* At least 2 bytes a TLV: an LLDPDU in a jumbo frame holds fewer than this. */
#define LLDP_TLVS_MAX 512u
#define CDP_TLVS_MAX 256u
#define CDP_ADDRS_MAX 16u
/* An MSTP BPDU's fixed part up to its first MSTI record, and a record. */
#define MST_FIXED 102u
#define MST_V3_MIN 64u
#define MSTI_LEN 16u

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- text, without the printf family ----------------------------------------------- */

static const char hexd[] = "0123456789abcdef";

/* Bytes taken as text: up to the first NUL (devices often send a trailing
 * one), cut to the field, printable ASCII. *flags gets PPC_L2C_F_CUT when
 * text was left out. */
static void put_text(char *out, size_t size, const uint8_t *p, uint32_t len, uint8_t *flags)
{
    uint32_t i;
    uint32_t end = 0;

    while (end < len && p[end] != 0) {
        end++;
    }
    for (i = 0; i < end && i + 1 < size; i++) {
        uint8_t c = p[i];

        out[i] = (c >= 0x20 && c < 0x7f) ? (char)c : '.';
    }
    out[i] = '\0';
    if (i < end) {
        *flags |= PPC_L2C_F_CUT;
    }
}

/* Bytes as "aa:bb:cc", as many whole bytes as fit. */
static void put_hex(char *out, size_t size, const uint8_t *p, uint32_t len, uint8_t *flags)
{
    size_t o = 0;
    uint32_t i;

    for (i = 0; i < len; i++) {
        if (o + (i ? 3u : 2u) + 1u > size) {
            *flags |= PPC_L2C_F_CUT;
            break;
        }
        if (i) {
            out[o++] = ':';
        }
        out[o++] = hexd[p[i] >> 4];
        out[o++] = hexd[p[i] & 15u];
    }
    out[o] = '\0';
}

/* Append v in decimal at out[o]; returns the new end (out stays terminated). */
static size_t put_dec(char *out, size_t size, size_t o, uint32_t v)
{
    char t[10];
    unsigned k = 0;

    do {
        t[k++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v && k < sizeof(t));
    while (k && o + 1 < size) {
        out[o++] = t[--k];
    }
    out[o] = '\0';
    return o;
}

static void put_ip4(char *out, size_t size, const uint8_t *a)
{
    size_t o = 0;
    unsigned i;

    out[0] = '\0';
    for (i = 0; i < 4; i++) {
        if (i && o + 1 < size) {
            out[o++] = '.';
            out[o] = '\0';
        }
        o = put_dec(out, size, o, a[i]);
    }
}

/* RFC 5952 text: lower-case hex without leading zeros, the longest run of
 * two or more zero groups (the first of equal ones) as "::". */
static void put_ip6(char *out, size_t size, const uint8_t *a)
{
    uint16_t g[8];
    int best = -1;
    int best_len = 0;
    int i;
    size_t o = 0;

    for (i = 0; i < 8; i++) {
        g[i] = rd16(a + 2 * i);
    }
    for (i = 0; i < 8;) {
        int j = i;

        while (j < 8 && g[j] == 0) {
            j++;
        }
        if (j - i > best_len && j - i >= 2) {
            best = i;
            best_len = j - i;
        }
        i = j > i ? j : i + 1;
    }
    out[0] = '\0';
    for (i = 0; i < 8; i++) {
        int s;
        int started = 0;

        if (i == best) {
            if (o + 2 < size) {
                out[o++] = ':';
                out[o++] = ':';
            }
            i += best_len - 1;
            continue;
        }
        if (i && i != best + best_len && o + 1 < size) {
            out[o++] = ':';
        }
        for (s = 12; s >= 0; s -= 4) {
            unsigned nib = (g[i] >> s) & 15u;

            if (nib || started || s == 0) {
                started = 1;
                if (o + 1 < size) {
                    out[o++] = hexd[nib];
                }
            }
        }
    }
    out[o < size ? o : size - 1] = '\0';
}

/* ---- classification ------------------------------------------------------------------ */

enum ppc_l2c_kind ppc_l2c_classify(const uint8_t *d, uint32_t n, uint32_t *pdu_off)
{
    uint32_t off = ETH_HDR;
    uint16_t et;
    int tags = 0;

    if (pdu_off) {
        *pdu_off = 0;
    }
    if (!d || n < ETH_HDR) {
        return PPC_L2C_NONE;
    }
    /* The tags as ppc_decode() walks them: at most two. */
    et = rd16(d + 12);
    while ((et == 0x8100 || et == 0x88a8 || et == 0x9100) && tags < VLAN_TAGS_MAX) {
        if (n < off + 4) {
            return PPC_L2C_NONE;
        }
        et = rd16(d + off + 2);
        off += 4;
        tags++;
    }
    if (et == 0x88cc || et == 0x888e) {
        if (pdu_off) {
            *pdu_off = off;
        }
        return et == 0x88cc ? PPC_L2C_LLDP : PPC_L2C_EAPOL;
    }
    if (et >= 0x0600 || et < 3 || n < off + 3) {
        return PPC_L2C_NONE;
    }
    /* An 802.3 length frame: its LLC header, and for SNAP the OUI and PID. */
    if (d[off] == 0x42 && d[off + 1] == 0x42 && d[off + 2] == 0x03) {
        if (pdu_off) {
            *pdu_off = off + 3;
        }
        return PPC_L2C_STP;
    }
    if (et >= 8 && n >= off + 8 && d[off] == 0xaa && d[off + 1] == 0xaa && d[off + 2] == 0x03 && d[off + 3] == 0 &&
        d[off + 4] == 0 && d[off + 5] == 0x0c) {
        uint16_t pid = rd16(d + off + 6);

        if (pid == 0x2000 || pid == 0x010b) {
            if (pdu_off) {
                *pdu_off = off + 8;
            }
            return pid == 0x2000 ? PPC_L2C_CDP : PPC_L2C_STP;
        }
    }
    return PPC_L2C_NONE;
}

/* ---- LLDP ---------------------------------------------------------------------------- */

/* A chassis or port id by its subtype: a MAC as aa:bb:.., a network
 * address as its family writes it, anything else as text. */
static void lldp_id(char *out, size_t size, int chassis, uint8_t sub, const uint8_t *v, uint32_t len, uint8_t *flags)
{
    int mac = chassis ? sub == 4 : sub == 3;
    int net = chassis ? sub == 5 : sub == 4;

    if (mac) {
        put_hex(out, size, v, len, flags);
        if (len != 6) {
            *flags |= PPC_L2C_F_BAD;
        }
    } else if (net) {
        /* IANA address family, then the address. */
        if (len == 5 && v[0] == PPC_L2C_AF_IPV4) {
            put_ip4(out, size, v + 1);
        } else if (len == 17 && v[0] == PPC_L2C_AF_IPV6) {
            put_ip6(out, size, v + 1);
        } else if (len == 7 && v[0] == PPC_L2C_AF_MAC) {
            put_hex(out, size, v + 1, 6, flags);
        } else {
            put_hex(out, size, v, len, flags);
        }
    } else {
        put_text(out, size, v, len, flags);
    }
}

/* The first management address of a family PORT knows (IPv4, IPv6, 802). */
static void lldp_mgmt(const uint8_t *v, uint32_t len, struct ppc_lldp *out)
{
    uint32_t slen;
    uint32_t alen;

    /* address string length (the family byte and the address), family,
     * address, interface numbering subtype, interface number, OID length */
    if (len < 9 || v[0] < 2 || v[0] > 32 || len < (uint32_t)v[0] + 7u) {
        out->flags |= PPC_L2C_F_BAD;
        return;
    }
    if (out->mgmt_af != PPC_L2C_AF_NONE) {
        return;
    }
    slen = v[0];
    alen = slen - 1u;
    if ((v[1] == PPC_L2C_AF_IPV4 && alen == 4) || (v[1] == PPC_L2C_AF_IPV6 && alen == 16) ||
        (v[1] == PPC_L2C_AF_MAC && alen == 6)) {
        out->mgmt_af = v[1];
        memcpy(out->mgmt, v + 2, alen);
    }
}

static void lldp_8021(uint8_t sub, const uint8_t *info, uint32_t ilen, struct ppc_lldp *out)
{
    switch (sub) {
    case 1: /* port VLAN id */
        if (ilen < 2) {
            out->flags |= PPC_L2C_F_BAD;
        } else if (rd16(info) >= 1 && rd16(info) <= 4094) {
            out->pvid = rd16(info);
        }
        break;
    case 3: { /* VLAN name: VLAN id, name length, name */
        uint32_t nl;

        if (ilen < 3 || ilen < 3u + info[2]) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        nl = info[2];
        if (out->vlans_n >= PPC_L2C_VLANS) {
            out->flags |= PPC_L2C_F_MORE;
            break;
        }
        out->vlan_id[out->vlans_n] = rd16(info) & 0x0fffu;
        put_text(out->vlan_name[out->vlans_n], sizeof(out->vlan_name[0]), info + 3, nl, &out->flags);
        out->vlans_n++;
        break;
    }
    default:
        break;
    }
}

static void lldp_8023(uint8_t sub, const uint8_t *info, uint32_t ilen, struct ppc_lldp *out)
{
    switch (sub) {
    case 1: /* MAC/PHY: autonegotiation support and status, advertised capability, operational MAU type */
        if (ilen < 5) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        out->macphy = (uint8_t)(1u | ((info[0] & 1u) ? 2u : 0u) | ((info[0] & 2u) ? 4u : 0u));
        out->mau_type = rd16(info + 3);
        break;
    case 2: /* power via MDI (802.3-2018 79.3.2) */
        if (ilen < 3) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        /* MDI power support: bit 0 port class PSE, bit 1 PSE MDI power
         * supported, bit 2 PSE MDI power enabled; then the power pair, then
         * the class (1..5: class 0..4). */
        out->poe |= PPC_POE_ADVERTISED;
        if (info[0] & 1u) {
            out->poe |= PPC_POE_PSE;
        }
        if (info[0] & 2u) {
            out->poe |= PPC_POE_SUPPORTED;
        }
        if (info[0] & 4u) {
            out->poe |= PPC_POE_ENABLED;
        }
        if (info[2] >= 1 && info[2] <= 5) {
            out->poe |= PPC_POE_CLASS;
            out->poe_class = (uint8_t)(info[2] - 1u);
        }
        if (ilen >= 8) {
            /* 802.3at: type, source and priority; the PD's requested and
             * the PSE's allocated power, in tenths of a watt. A PD repeats
             * what its own PSE gave it: no power it gives this port. */
            out->poe |= PPC_POE_REQ;
            out->poe_req_dw = rd16(info + 4);
            if (info[0] & 1u) {
                out->poe |= PPC_POE_ALLOC;
                out->poe_alloc_dw = rd16(info + 6);
            }
        }
        if (ilen >= 25) {
            /* 802.3bt: the power status's low four bits are the class
             * (1..8), 15 a dual-signature PD. */
            unsigned cls = rd16(info + 16) & 0x0fu;

            if (cls >= 1 && cls <= 8) {
                out->poe |= PPC_POE_CLASS;
                out->poe_class = (uint8_t)cls;
            }
        }
        break;
    case 4: /* maximum frame size */
        if (ilen < 2) {
            out->flags |= PPC_L2C_F_BAD;
        } else {
            out->max_frame = rd16(info);
        }
        break;
    default:
        break;
    }
}

static void lldp_med(uint8_t sub, const uint8_t *info, uint32_t ilen, struct ppc_lldp *out)
{
    switch (sub) {
    case 1: /* capabilities, device class */
        if (ilen < 3) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        out->med_caps = rd16(info);
        if (info[2] <= 4) {
            out->med_class = info[2];
        } else {
            out->flags |= PPC_L2C_F_BAD;
        }
        break;
    case 2: { /* network policy: application type, then U T X, VLAN (12), L2 priority (3), DSCP (6) */
        uint32_t bits;

        if (ilen < 4) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        if (info[0] != 1 || (out->voice & 1u)) {
            break; /* not voice, or a voice policy was read already */
        }
        bits = (uint32_t)info[1] << 16 | (uint32_t)info[2] << 8 | info[3];
        out->voice = (uint8_t)(1u | ((bits >> 22) & 1u ? 2u : 0u) | ((bits >> 23) & 1u ? 4u : 0u));
        out->voice_vlan = (uint16_t)((bits >> 9) & 0x0fffu);
        out->voice_prio = (uint8_t)((bits >> 6) & 7u);
        out->voice_dscp = (uint8_t)(bits & 0x3fu);
        break;
    }
    case 4: { /* extended power via MDI: type, source, priority; the value in tenths of a watt */
        unsigned type;
        uint16_t value;

        if (ilen < 3) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        type = info[0] >> 6;
        value = rd16(info + 1);
        out->poe |= PPC_POE_ADVERTISED;
        if (type == 0) { /* a PSE device: what it gives */
            out->poe |= PPC_POE_PSE;
            if (!(out->poe & PPC_POE_ALLOC)) {
                out->poe |= PPC_POE_ALLOC;
                out->poe_alloc_dw = value;
            }
        } else if (type == 1 && !(out->poe & PPC_POE_REQ)) { /* a PD: what it asks for */
            out->poe |= PPC_POE_REQ;
            out->poe_req_dw = value;
        }
        break;
    }
    default:
        break;
    }
}

int ppc_lldp_parse(const uint8_t *p, uint32_t n, struct ppc_lldp *out)
{
    uint32_t off = 0;
    unsigned i;
    unsigned have = 0; /* 1 chassis, 2 port, 4 TTL */
    int ended = 0;

    memset(out, 0, sizeof(*out));
    if (!p) {
        n = 0;
    }
    for (i = 0; i < LLDP_TLVS_MAX && !ended; i++) {
        unsigned type;
        uint32_t len;
        const uint8_t *v;

        if (n - off < 2) {
            out->flags |= PPC_L2C_F_TRUNC; /* no End TLV before the bytes ran out */
            break;
        }
        type = p[off] >> 1;
        len = (uint32_t)(p[off] & 1u) << 8 | p[off + 1];
        if (len > n - off - 2u) {
            out->flags |= PPC_L2C_F_TRUNC;
            break;
        }
        /* Chassis id, port id and TTL come first, in that order. */
        if (i < 3 && type != i + 1u) {
            out->flags |= PPC_L2C_F_BAD;
            break;
        }
        v = p + off + 2;
        out->tlvs++;
        switch (type) {
        case 0:
            ended = 1;
            break;
        case 1:
        case 2:
            if (i >= 3) {
                break; /* a second chassis or port id: the first one stands */
            }
            if (len < 2 || len > 256) {
                out->flags |= PPC_L2C_F_BAD;
                break;
            }
            if (type == 1) {
                out->chassis_sub = v[0];
                lldp_id(out->chassis, sizeof(out->chassis), 1, v[0], v + 1, len - 1u, &out->flags);
                have |= 1u;
            } else {
                out->port_sub = v[0];
                lldp_id(out->port, sizeof(out->port), 0, v[0], v + 1, len - 1u, &out->flags);
                have |= 2u;
            }
            break;
        case 3:
            if (i >= 3) {
                break;
            }
            if (len < 2) {
                out->flags |= PPC_L2C_F_BAD;
                break;
            }
            out->ttl_s = rd16(v);
            if (out->ttl_s == 0) {
                out->flags |= PPC_L2C_F_SHUTDOWN;
            }
            have |= 4u;
            break;
        case 4:
            put_text(out->port_desc, sizeof(out->port_desc), v, len, &out->flags);
            break;
        case 5:
            put_text(out->sys_name, sizeof(out->sys_name), v, len, &out->flags);
            break;
        case 6:
            put_text(out->sys_desc, sizeof(out->sys_desc), v, len, &out->flags);
            break;
        case 7:
            if (len < 4) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                out->caps = rd16(v);
                out->caps_on = rd16(v + 2);
            }
            break;
        case 8:
            lldp_mgmt(v, len, out);
            break;
        case 127:
            if (len < 4) {
                out->flags |= PPC_L2C_F_BAD;
            } else if (v[0] == 0x00 && v[1] == 0x80 && v[2] == 0xc2) {
                lldp_8021(v[3], v + 4, len - 4u, out);
            } else if (v[0] == 0x00 && v[1] == 0x12 && v[2] == 0x0f) {
                lldp_8023(v[3], v + 4, len - 4u, out);
            } else if (v[0] == 0x00 && v[1] == 0x12 && v[2] == 0xbb) {
                lldp_med(v[3], v + 4, len - 4u, out);
            }
            break;
        default:
            break;
        }
        off += 2u + len;
    }
    if (i == LLDP_TLVS_MAX && !ended) {
        out->flags |= PPC_L2C_F_MORE;
    }
    return have == 7u ? 0 : -1;
}

/* ---- CDP ----------------------------------------------------------------------------- */

static uint16_t cdp_caps(uint32_t c)
{
    uint16_t caps = 0;

    if (c & 0x01u) {
        caps |= PPC_CAP_ROUTER;
    }
    if (c & (0x02u | 0x04u | 0x08u)) { /* transparent bridge, source-route bridge, switch */
        caps |= PPC_CAP_BRIDGE;
    }
    if (c & 0x10u) {
        caps |= PPC_CAP_STATION; /* host */
    }
    if (c & 0x40u) {
        caps |= PPC_CAP_REPEATER;
    }
    if (c & 0x80u) {
        caps |= PPC_CAP_PHONE;
    }
    if (c & 0x400u) {
        caps |= PPC_CAP_TPMR; /* two-port MAC relay */
    }
    return caps;
}

/* The first IPv4 (NLPID 0xcc) or IPv6 (802.2 SNAP, ethertype 0x86dd) address. */
static void cdp_addrs(const uint8_t *v, uint32_t len, struct ppc_cdp *out)
{
    static const uint8_t ip6_proto[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00, 0x86, 0xdd };
    uint32_t count;
    uint32_t o = 4;
    uint32_t k;

    if (len < 4) {
        out->flags |= PPC_L2C_F_BAD;
        return;
    }
    count = rd32(v);
    for (k = 0; k < count && k < CDP_ADDRS_MAX; k++) {
        uint32_t plen;
        uint32_t alen;
        const uint8_t *a;

        if (len - o < 2 || len - o - 2u < (uint32_t)v[o + 1] + 2u) {
            out->flags |= PPC_L2C_F_BAD;
            return;
        }
        plen = v[o + 1];
        alen = rd16(v + o + 2 + plen);
        if (len - o - 4u - plen < alen) {
            out->flags |= PPC_L2C_F_BAD;
            return;
        }
        a = v + o + 4 + plen;
        if (out->mgmt_af == PPC_L2C_AF_NONE) {
            if (v[o] == 1 && plen == 1 && v[o + 2] == 0xcc && alen == 4) {
                out->mgmt_af = PPC_L2C_AF_IPV4;
                memcpy(out->mgmt, a, 4);
            } else if (v[o] == 2 && plen == 8 && memcmp(v + o + 2, ip6_proto, 8) == 0 && alen == 16) {
                out->mgmt_af = PPC_L2C_AF_IPV6;
                memcpy(out->mgmt, a, 16);
            }
        }
        o += 4u + plen + alen;
    }
    if (count > CDP_ADDRS_MAX) {
        out->flags |= PPC_L2C_F_MORE;
    }
}

int ppc_cdp_parse(const uint8_t *p, uint32_t n, struct ppc_cdp *out)
{
    uint32_t off = 4;
    unsigned i;

    memset(out, 0, sizeof(*out));
    if (!p) {
        n = 0;
    }
    if (n >= 1) {
        out->version = p[0];
    }
    if (n >= 2) {
        out->ttl_s = p[1];
    }
    if (n < 4) {
        out->flags |= PPC_L2C_F_TRUNC;
        return -1;
    }
    if (out->version != 1 && out->version != 2) {
        out->flags |= PPC_L2C_F_BAD;
    }
    for (i = 0; i < CDP_TLVS_MAX && off < n; i++) {
        uint16_t type;
        uint32_t len;
        const uint8_t *v;
        uint32_t vl;

        if (n - off < 4) {
            /* Ethernet padding is zeros; anything else is a TLV cut short. */
            while (off < n && p[off] == 0) {
                off++;
            }
            if (off < n) {
                out->flags |= PPC_L2C_F_TRUNC;
            }
            break;
        }
        type = rd16(p + off);
        len = rd16(p + off + 2);
        if (len < 4) {
            if (type != 0 || len != 0) {
                out->flags |= PPC_L2C_F_BAD;
            }
            break;
        }
        if (len > n - off) {
            out->flags |= PPC_L2C_F_TRUNC;
            break;
        }
        v = p + off + 4;
        vl = len - 4u;
        out->tlvs++;
        switch (type) {
        case 0x0001:
            put_text(out->device_id, sizeof(out->device_id), v, vl, &out->flags);
            break;
        case 0x0002:
            cdp_addrs(v, vl, out);
            break;
        case 0x0003:
            put_text(out->port, sizeof(out->port), v, vl, &out->flags);
            break;
        case 0x0004:
            if (vl < 4) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                out->caps = cdp_caps(rd32(v));
            }
            break;
        case 0x0006:
            put_text(out->platform, sizeof(out->platform), v, vl, &out->flags);
            break;
        case 0x0009:
            put_text(out->vtp_domain, sizeof(out->vtp_domain), v, vl, &out->flags);
            break;
        case 0x000a:
            if (vl < 2) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                out->native_vlan = rd16(v) & 0x0fffu;
            }
            break;
        case 0x000b:
            if (vl < 1) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                out->duplex = v[0] ? 2 : 1;
            }
            break;
        case 0x000e: /* VoIP VLAN reply: a data byte, then the VLAN */
            if (vl < 3) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                out->voice_vlan = rd16(v + 1) & 0x0fffu;
            }
            break;
        case 0x0010: /* Power Consumption: what the sender itself draws, mW. It
                      * says nothing of power the switch gives this port (audit M7). */
            if (vl < 2) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                out->power_used_mw = rd16(v);
            }
            break;
        case 0x001a: /* Power Available: request id, management id, then the power
                      * available to the port and the most available, each 4 bytes
                      * in mW (Wireshark packet-cdp.c, TYPE_POWER_AVAILABLE). The
                      * switch's answer in Cisco's power negotiation: what it set
                      * aside for this port. */
            if (vl < 8) {
                out->flags |= PPC_L2C_F_BAD;
            } else {
                uint32_t mw = rd32(v + 4);

                out->poe |= PPC_POE_ADVERTISED | PPC_POE_ALLOC;
                out->poe_avail_mw = mw;
                out->poe_alloc_dw = (uint16_t)(mw / 100u > 0xffffu ? 0xffffu : mw / 100u);
                if (vl >= 12) {
                    out->poe_avail_max_mw = rd32(v + 8);
                }
            }
            break;
        default:
            break;
        }
        off += len;
    }
    if (i == CDP_TLVS_MAX && off < n) {
        out->flags |= PPC_L2C_F_MORE;
    }
    return 0;
}

/* ---- spanning tree ------------------------------------------------------------------- */

int ppc_stp_parse(const uint8_t *p, uint32_t n, int pvst, struct ppc_stp *out)
{
    uint32_t need;

    memset(out, 0, sizeof(*out));
    if (!p) {
        n = 0;
    }
    out->pvst = pvst ? 1 : 0;
    if (n < 4) {
        out->flags |= PPC_L2C_F_TRUNC;
        return -1;
    }
    if (rd16(p) != 0) {
        out->flags |= PPC_L2C_F_BAD; /* protocol identifier 0: spanning tree */
        return -1;
    }
    out->version = p[2];
    out->type = p[3];
    if (out->type == PPC_STP_TYPE_TCN) {
        return 0;
    }
    if (out->type != PPC_STP_TYPE_CONFIG && out->type != PPC_STP_TYPE_RST) {
        out->flags |= PPC_L2C_F_BAD;
        return -1;
    }
    /* As far as the bytes go: flags, root, cost, bridge, port, timers. */
    if (n >= 5) {
        out->bflags = p[4];
    }
    if (n >= 13) {
        memcpy(out->root, p + 5, 8);
    }
    if (n >= 17) {
        out->root_cost = rd32(p + 13);
    }
    if (n >= 25) {
        memcpy(out->bridge, p + 17, 8);
    }
    if (n >= 27) {
        out->port_id = rd16(p + 25);
    }
    if (n >= 35) {
        out->msg_age = rd16(p + 27);
        out->max_age = rd16(p + 29);
        out->hello = rd16(p + 31);
        out->fwd_delay = rd16(p + 33);
    }
    need = out->type == PPC_STP_TYPE_RST ? 36u : 35u;
    if (n < need) {
        out->flags |= PPC_L2C_F_TRUNC;
        return -1;
    }
    if (pvst) {
        /* Cisco's originating VLAN TLV (type 0, length 2, the VLAN) is at
         * offset 36 of the BPDU whatever its type: a classic configuration
         * BPDU of 35 bytes is followed by one pad byte, an RST BPDU by its
         * version 1 length. Wireshark's packet-stp.c reads it there for
         * both (audit 2026-12-17, M6: it was read one byte early for STP). */
        if (n >= PPC_STP_PVST_TLV + 6u && rd16(p + PPC_STP_PVST_TLV) == 0 && rd16(p + PPC_STP_PVST_TLV + 2) == 2) {
            out->pvst_vlan = rd16(p + PPC_STP_PVST_TLV + 4) & 0x0fffu;
        } else if (n < PPC_STP_PVST_TLV + 6u) {
            out->flags |= PPC_L2C_F_TRUNC;
        }
    } else if (out->type == PPC_STP_TYPE_RST && out->version >= 3) {
        /* MSTP: version 3 length, the MST configuration id (selector,
         * name, revision, digest), the CIST internal cost, the CIST bridge
         * id (the sender's own: the field at 17 is the regional root's),
         * remaining hops, then 16 bytes per MSTI. */
        uint32_t v3;
        uint32_t msti;
        uint32_t avail;

        if (n < 38) {
            out->flags |= PPC_L2C_F_TRUNC;
            return 0;
        }
        v3 = rd16(p + 36);
        if (n >= 71) {
            put_text(out->mst_name, sizeof(out->mst_name), p + 39, 32, &out->flags);
        }
        if (n >= 73) {
            out->mst_rev = rd16(p + 71);
        }
        if (v3 < MST_V3_MIN || (v3 - MST_V3_MIN) % MSTI_LEN) {
            out->flags |= PPC_L2C_F_BAD;
        }
        if (n >= 101) {
            memcpy(out->bridge, p + 93, 8);
        }
        if (n < 36u + 2u + v3 || n < MST_FIXED) {
            out->flags |= PPC_L2C_F_TRUNC;
        }
        msti = v3 >= MST_V3_MIN ? (v3 - MST_V3_MIN) / MSTI_LEN : 0;
        avail = n >= MST_FIXED ? (n - MST_FIXED) / MSTI_LEN : 0;
        if (msti > avail) {
            msti = avail;
        }
        out->mst_msti = (uint8_t)(msti > 255 ? 255 : msti);
    }
    return 0;
}

/* ---- 802.1X -------------------------------------------------------------------------- */

const char *ppc_eapol_type_word(uint8_t type)
{
    static const char *const word[] = { "EAP", "Start", "Logoff", "Key", "ASF alert", "MKA", "Announcement",
                                        "Announcement (specific)", "Announcement request" };

    return type < sizeof(word) / sizeof(word[0]) ? word[type] : "";
}

int ppc_eapol_parse(const uint8_t *p, uint32_t n, struct ppc_eapol *out)
{
    memset(out, 0, sizeof(*out));
    if (!p) {
        n = 0;
    }
    if (n >= 1) {
        out->version = p[0];
    }
    if (n >= 2) {
        out->type = p[1];
    }
    if (n < 4) {
        out->flags |= PPC_L2C_F_TRUNC;
        return -1;
    }
    out->body_len = rd16(p + 2);
    if (out->body_len > n - 4u) {
        out->flags |= PPC_L2C_F_TRUNC;
    }
    if (out->type != PPC_EAPOL_EAP) {
        return 0;
    }
    /* EAP's header only: code, identifier, length, and for a request or a
     * response its type. Nothing after it is read. */
    if (out->body_len < 4) {
        out->flags |= PPC_L2C_F_BAD;
        return 0;
    }
    if (n < 8) {
        out->flags |= PPC_L2C_F_TRUNC;
        return 0;
    }
    out->eap_code = p[4];
    out->eap_id = p[5];
    out->eap_len = rd16(p + 6);
    if (out->eap_code == 0 || out->eap_len < 4 || out->eap_len > out->body_len) {
        out->flags |= PPC_L2C_F_BAD;
    }
    if ((out->eap_code == PPC_EAP_REQUEST || out->eap_code == PPC_EAP_RESPONSE) && out->eap_len >= 5 &&
        out->body_len >= 5) {
        if (n < 9) {
            out->flags |= PPC_L2C_F_TRUNC;
        } else {
            out->eap_type = p[8];
        }
    }
    return 0;
}

/* ---- what HEADERS keeps --------------------------------------------------------------- */

uint32_t ppc_l2c_keep_len(enum ppc_l2c_kind k, const uint8_t *d, uint32_t n, uint32_t pdu_off)
{
    uint32_t keep;

    if (!d || pdu_off > n) {
        return 0;
    }
    switch (k) {
    case PPC_L2C_LLDP:
    case PPC_L2C_CDP:
    case PPC_L2C_STP:
        keep = n - pdu_off < PPC_PLUMBING_MAX ? n - pdu_off : PPC_PLUMBING_MAX;
        return pdu_off + keep;
    case PPC_L2C_EAPOL:
        /* The EAPOL header, and of an EAP packet its header: code,
         * identifier, length, and a request's or response's type. Never
         * an identity, a method's data or a key descriptor. */
        keep = 4;
        if (n - pdu_off >= 5 && d[pdu_off + 1] == PPC_EAPOL_EAP) {
            uint32_t body = rd16(d + pdu_off + 2);
            uint32_t eap = (d[pdu_off + 4] == PPC_EAP_REQUEST || d[pdu_off + 4] == PPC_EAP_RESPONSE) ? 5u : 4u;

            keep += body < eap ? body : eap;
        }
        return n - pdu_off < keep ? n : pdu_off + keep;
    default:
        return 0;
    }
}

/* ---- words --------------------------------------------------------------------------- */

const char *ppc_l2c_word(enum ppc_l2c_kind k)
{
    switch (k) {
    case PPC_L2C_LLDP:
        return "LLDP";
    case PPC_L2C_CDP:
        return "CDP";
    case PPC_L2C_STP:
        return "STP";
    case PPC_L2C_EAPOL:
        return "EAPOL";
    default:
        return "?";
    }
}

const char *ppc_stp_version_word(uint8_t version)
{
    switch (version) {
    case 2:
        return "RSTP";
    case 3:
        return "MSTP";
    default:
        return "STP";
    }
}

const char *ppc_lldp_id_word(int chassis, uint8_t sub)
{
    static const char *const cw[] = { "?", "CHASSISCOMP", "IFALIAS", "PORTCOMP", "MAC", "NETADDR", "IFNAME", "LOCAL" };
    static const char *const pw[] = { "?", "IFALIAS", "PORTCOMP", "MAC", "NETADDR", "IFNAME", "CIRCUIT", "LOCAL" };

    if (sub >= sizeof(cw) / sizeof(cw[0])) {
        return "?";
    }
    return chassis ? cw[sub] : pw[sub];
}

const char *ppc_eap_type_word(uint8_t type)
{
    switch (type) {
    case 1:
        return "IDENTITY";
    case 4:
        return "MD5";
    case 13:
        return "TLS";
    case 21:
        return "TTLS";
    case 25:
        return "PEAP";
    case 26:
        return "MSCHAPV2";
    case 43:
        return "FAST";
    default:
        return "?";
    }
}
