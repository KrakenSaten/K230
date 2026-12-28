/*
 * pocketpcap: the switch's own protocols, parsed (PORT, docs/apps/packetshark/PORT.md §3):
 *   LLDP        IEEE 802.1AB, with the IEEE 802.1, 802.3 and LLDP-MED TLVs PORT shows
 *   CDP         Cisco Discovery Protocol v1/v2 (802.3 LLC/SNAP, OUI 00000c, PID 0x2000)
 *   STP         STP, RSTP and MSTP BPDUs (LLC 42 42 03), PVST+ (SNAP PID 0x010b)
 *   EAPOL       802.1X: packet type and the EAP header only, never its data
 *
 * Stateless parsers over one frame's bytes: no allocation, no clock, no text
 * except fixed fields cut to size and made printable ASCII (ppc_sanitize()).
 * A parser fills what it could read and says what stopped it; it never reads
 * past n. ADR-016 rule 18: helper only (tests/ppc_l2ctl_test.c, the fuzz
 * target).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_L2CTL_H
#define PPC_L2CTL_H

#include <stdint.h>

/* Text sizes, NUL included. Part of the protocol (ppc_proto.h's PORT lines
 * carry them), so changing one changes the protocol version. */
#define PPC_L2C_ID 48      /* a chassis or port id as text */
#define PPC_L2C_NAME 48    /* a system name, a CDP device id */
#define PPC_L2C_DESC 64    /* a port or system description, cut */
#define PPC_L2C_PLAT 32    /* a CDP platform */
#define PPC_L2C_VNAME 24   /* an 802.1 VLAN name */
#define PPC_L2C_VLANS 4u   /* 802.1 VLAN names kept per LLDP frame */
#define PPC_L2C_MST 33     /* an MSTP configuration name (32) */
#define PPC_L2C_VTP 33     /* a VTP domain (32) */

/* Which control protocol a frame carries. Part of the protocol. */
enum ppc_l2c_kind {
    PPC_L2C_NONE = 0,
    PPC_L2C_LLDP,
    PPC_L2C_CDP,
    PPC_L2C_STP,
    PPC_L2C_EAPOL,
    PPC_L2C_COUNT
};

/* Parse outcome flags (each parser's `flags`). */
#define PPC_L2C_F_TRUNC 0x01u    /* the frame ended inside a TLV or field */
#define PPC_L2C_F_BAD 0x02u      /* a length or value that cannot be */
#define PPC_L2C_F_SHUTDOWN 0x04u /* LLDP: TTL 0, the sender withdraws its information */
#define PPC_L2C_F_CUT 0x08u      /* a text field was longer than kept */
#define PPC_L2C_F_MORE 0x10u     /* more TLVs, VLANs or addresses than kept */

/* Address families of a management address (IANA, as LLDP carries them). */
#define PPC_L2C_AF_NONE 0u
#define PPC_L2C_AF_IPV4 1u
#define PPC_L2C_AF_IPV6 2u
#define PPC_L2C_AF_MAC 6u

/* LLDP system capabilities (IEEE 802.1AB 8.5.8; CDP's bits are mapped to
 * these by ppc_cdp_parse()). */
#define PPC_CAP_OTHER 0x0001u
#define PPC_CAP_REPEATER 0x0002u
#define PPC_CAP_BRIDGE 0x0004u
#define PPC_CAP_WLAN_AP 0x0008u
#define PPC_CAP_ROUTER 0x0010u
#define PPC_CAP_PHONE 0x0020u
#define PPC_CAP_DOCSIS 0x0040u
#define PPC_CAP_STATION 0x0080u
#define PPC_CAP_CVLAN 0x0100u
#define PPC_CAP_SVLAN 0x0200u
#define PPC_CAP_TPMR 0x0400u
/* What PORT treats as infrastructure (record privacy rule, PORT.md §6). */
#define PPC_CAP_INFRA (PPC_CAP_REPEATER | PPC_CAP_BRIDGE | PPC_CAP_WLAN_AP | PPC_CAP_ROUTER | PPC_CAP_DOCSIS | \
                       PPC_CAP_CVLAN | PPC_CAP_SVLAN | PPC_CAP_TPMR)

/* Power as a switch advertises it (LLDP 802.3 power via MDI, LLDP-MED
 * extended power, CDP power). Flags in `poe`. */
#define PPC_POE_ADVERTISED 0x01u /* some power TLV was present */
#define PPC_POE_PSE 0x02u        /* the sender is power sourcing equipment */
#define PPC_POE_SUPPORTED 0x04u  /* MDI power supported */
#define PPC_POE_ENABLED 0x08u    /* MDI power enabled */
#define PPC_POE_CLASS 0x10u      /* `poe_class` is valid (0..8: class 0..8) */
#define PPC_POE_ALLOC 0x20u      /* `poe_alloc_dw` is valid */
#define PPC_POE_REQ 0x40u        /* `poe_req_dw` is valid */

struct ppc_lldp {
    uint8_t chassis_sub;           /* LLDP chassis id subtype (4 = MAC, 5 = network address, 7 = local ...) */
    char chassis[PPC_L2C_ID];      /* a MAC as aa:bb:.., an address dotted, else printable text */
    uint8_t port_sub;              /* LLDP port id subtype (3 = MAC, 5 = interface name, 7 = local ...) */
    char port[PPC_L2C_ID];
    uint16_t ttl_s;
    char port_desc[PPC_L2C_DESC];
    char sys_name[PPC_L2C_NAME];
    char sys_desc[PPC_L2C_DESC];
    uint16_t caps;                 /* PPC_CAP_* available */
    uint16_t caps_on;              /* PPC_CAP_* enabled */
    uint8_t mgmt_af;               /* PPC_L2C_AF_*: the first management address */
    uint8_t mgmt[16];
    /* IEEE 802.1 (OUI 00-80-c2) */
    uint16_t pvid;                 /* port VLAN id; 0: not advertised */
    uint8_t vlans_n;
    uint16_t vlan_id[PPC_L2C_VLANS];
    char vlan_name[PPC_L2C_VLANS][PPC_L2C_VNAME];
    /* IEEE 802.3 (OUI 00-12-0f) */
    uint8_t macphy;                /* bit 0: the TLV was present, bit 1: autoneg supported, bit 2: enabled */
    uint16_t mau_type;             /* operational MAU type (RFC 4836); 0 none */
    uint8_t poe;                   /* PPC_POE_* */
    uint8_t poe_class;             /* 0..8 with PPC_POE_CLASS */
    uint16_t poe_req_dw;           /* requested power, tenths of a watt */
    uint16_t poe_alloc_dw;         /* allocated power, tenths of a watt */
    uint16_t max_frame;            /* maximum frame size; 0 none */
    /* LLDP-MED (OUI 00-12-bb) */
    uint8_t med_class;             /* device class 0..4; 0 none */
    uint16_t med_caps;
    uint8_t voice;                 /* bit 0: a voice network policy was present, bit 1: tagged, bit 2: unknown policy */
    uint16_t voice_vlan;
    uint8_t voice_prio;            /* 802.1p */
    uint8_t voice_dscp;
    uint16_t tlvs;                 /* TLVs read */
    uint8_t flags;                 /* PPC_L2C_F_* */
};

struct ppc_cdp {
    uint8_t version;
    uint8_t ttl_s;
    char device_id[PPC_L2C_NAME];
    char port[PPC_L2C_ID];
    char platform[PPC_L2C_PLAT];
    char vtp_domain[PPC_L2C_VTP];
    uint16_t caps;                 /* mapped to PPC_CAP_* (router, bridge, repeater, phone, station ...) */
    uint8_t mgmt_af;               /* PPC_L2C_AF_IPV4 or _IPV6: the first address */
    uint8_t mgmt[16];
    uint16_t native_vlan;          /* 0: not advertised */
    uint16_t voice_vlan;           /* 0: not advertised */
    uint8_t duplex;                /* 0 not advertised, 1 half, 2 full */
    uint8_t poe;                   /* PPC_POE_* (ADVERTISED, ALLOC): from Power Available (0x001a) only */
    uint16_t poe_alloc_dw;         /* Power Available: what the switch allocates the port, tenths of a watt */
    uint32_t poe_avail_mw;         /* Power Available as sent, mW; 0 none */
    uint32_t poe_avail_max_mw;     /* its second figure (the most it could give), mW; 0 none */
    uint16_t power_used_mw;        /* Power Consumption (0x0010): what the sender itself draws, mW; never an
                                    * allocation (audit M7); 0 none */
    uint16_t tlvs;
    uint8_t flags;
};

/* BPDU types and flags. */
#define PPC_STP_TYPE_CONFIG 0x00u
#define PPC_STP_TYPE_TCN 0x80u
#define PPC_STP_TYPE_RST 0x02u
#define PPC_STP_FLAG_TC 0x01u
#define PPC_STP_FLAG_PROPOSAL 0x02u
#define PPC_STP_FLAG_ROLE 0x0cu      /* (flags & ROLE) >> 2: 1 alternate/backup, 2 root, 3 designated */
#define PPC_STP_FLAG_LEARNING 0x10u
#define PPC_STP_FLAG_FORWARDING 0x20u
#define PPC_STP_FLAG_AGREEMENT 0x40u
#define PPC_STP_FLAG_TCACK 0x80u

struct ppc_stp {
    uint8_t version;               /* 0 STP, 2 RSTP, 3 MSTP */
    uint8_t type;                  /* PPC_STP_TYPE_* */
    uint8_t bflags;                /* PPC_STP_FLAG_* */
    uint8_t pvst;                  /* carried in PVST+ SNAP */
    uint16_t pvst_vlan;            /* PVST+ originating VLAN TLV; 0 none */
    uint8_t root[8];               /* priority (2 bytes) and MAC */
    uint32_t root_cost;
    uint8_t bridge[8];
    uint16_t port_id;
    uint16_t msg_age;              /* 1/256 s, as on the wire */
    uint16_t max_age;
    uint16_t hello;
    uint16_t fwd_delay;
    char mst_name[PPC_L2C_MST];
    uint16_t mst_rev;
    uint8_t mst_msti;              /* MSTI records present */
    uint8_t flags;                 /* PPC_L2C_F_* */
};

/* EAPOL packet types (802.1X-2010 11.3.2). */
#define PPC_EAPOL_EAP 0u
#define PPC_EAPOL_START 1u
#define PPC_EAPOL_LOGOFF 2u
#define PPC_EAPOL_KEY 3u
#define PPC_EAPOL_ASF 4u
#define PPC_EAPOL_MKA 5u           /* MACsec key agreement */
#define PPC_EAPOL_ANN 6u           /* announcement, generic */
#define PPC_EAPOL_ANN_SPECIFIC 7u
#define PPC_EAPOL_ANN_REQ 8u
/* EAP codes (RFC 3748). */
#define PPC_EAP_REQUEST 1u
#define PPC_EAP_RESPONSE 2u
#define PPC_EAP_SUCCESS 3u
#define PPC_EAP_FAILURE 4u

struct ppc_eapol {
    uint8_t version;
    uint8_t type;                  /* PPC_EAPOL_* */
    uint16_t body_len;
    uint8_t eap_code;              /* PPC_EAP_*; 0: not an EAP packet */
    uint8_t eap_id;
    uint16_t eap_len;
    uint8_t eap_type;              /* 1 Identity, 4 MD5, 13 TLS, 21 TTLS, 25 PEAP, 43 FAST ...; 0 none */
    uint8_t flags;                 /* PPC_L2C_F_* */
};

/* What a frame carries. d and n are the whole frame (Ethernet header at 0);
 * VLAN tags are walked as ppc_decode() does. Sets *pdu_off to where the
 * protocol's own bytes start (after the LLC/SNAP header for CDP and STP).
 * Returns PPC_L2C_NONE for anything else, a runt or a malformed header. */
enum ppc_l2c_kind ppc_l2c_classify(const uint8_t *d, uint32_t n, uint32_t *pdu_off);

/* Parse the PDU (p, n from pdu_off to the end of the frame). 0 when the
 * required part was read (LLDP: chassis id, port id and TTL; CDP: its
 * header; STP: a whole configuration, TCN or RST BPDU; EAPOL: its header),
 * else -1. The struct is zeroed first and filled as far as the bytes go
 * either way; `flags` says what stopped it. */
int ppc_lldp_parse(const uint8_t *p, uint32_t n, struct ppc_lldp *out);
int ppc_cdp_parse(const uint8_t *p, uint32_t n, struct ppc_cdp *out);
/* Where PVST+'s originating VLAN TLV starts in the BPDU, for STP and RSTP
 * alike (Wireshark packet-stp.c; audit M6). */
#define PPC_STP_PVST_TLV 36u
/* pvst: the frame came in Cisco's PVST+ SNAP encapsulation. */
int ppc_stp_parse(const uint8_t *p, uint32_t n, int pvst, struct ppc_stp *out);
/* A packet type's word ("Start", "MKA" ...); "" for one not known. */
const char *ppc_eapol_type_word(uint8_t type);
int ppc_eapol_parse(const uint8_t *p, uint32_t n, struct ppc_eapol *out);

/* HEADERS (ADR-016 rule 7, amendment 7): how many of the frame's bytes are
 * kept of a control frame. LLDP, CDP and STP whole, up to PPC_PLUMBING_MAX
 * after the PDU's start; EAPOL its header and the EAP header (code, id,
 * length, type) only. 0 for PPC_L2C_NONE. */
uint32_t ppc_l2c_keep_len(enum ppc_l2c_kind k, const uint8_t *d, uint32_t n, uint32_t pdu_off);

/* Short words, upper case, at most 7 characters: "LLDP", "CDP", "STP",
 * "RSTP", "MSTP", "EAPOL". */
const char *ppc_l2c_word(enum ppc_l2c_kind k);
const char *ppc_stp_version_word(uint8_t version);
/* "MAC", "IFNAME", "LOCAL", "NETADDR", "IFALIAS", "PORTCOMP", "CHASSISCOMP",
 * "CIRCUIT", "?" for an LLDP chassis (chassis=1) or port (chassis=0) id
 * subtype. */
const char *ppc_lldp_id_word(int chassis, uint8_t sub);
/* "IDENTITY", "MD5", "TLS", "TTLS", "PEAP", "FAST", "MSCHAPV2", "?" */
const char *ppc_eap_type_word(uint8_t type);

#endif
