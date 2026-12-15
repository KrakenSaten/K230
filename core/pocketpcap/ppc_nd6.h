/*
 * pocketpcap: IPv6 infrastructure messages, parsed (PORT, docs/apps/packetshark/PORT.md §3):
 *   ND        Router Solicitation, Router Advertisement (RFC 4861, RFC 8106
 *             RDNSS/DNSSL, RFC 4191 route information), Neighbor
 *             Solicitation and Advertisement, Redirect
 *   DHCPv6    RFC 8415 messages: type, transaction id, client and server
 *             DUID, IA_NA addresses, DNS servers, status code; a relay
 *             message's outer layer
 *
 * Stateless, bounded, allocation-free; helper only (ADR-016 rule 18;
 * tests/ppc_nd6_test.c, the fuzz target).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_ND6_H
#define PPC_ND6_H

#include <stdint.h>

#define PPC_RA_PREFIXES 4u
#define PPC_RA_DNS 3u
#define PPC_DUID_MAX 20u        /* a DUID longer than this is kept cut (its length is kept whole) */
#define PPC_D6_ADDRS 2u
#define PPC_D6_DNS 2u

/* Flags of a parse (`flags`). */
#define PPC_ND_F_TRUNC 0x01u    /* the message ended inside an option */
#define PPC_ND_F_BAD 0x02u      /* an option of length 0, or a length that cannot be */
#define PPC_ND_F_MORE 0x04u     /* more prefixes, servers or addresses than kept */

/* RA flags byte (RFC 4861 4.2, RFC 4191 2.2): M 0x80, O 0x40, H 0x20,
 * preference in 0x18 (01 high, 00 medium, 11 low, 10 reserved). */
#define PPC_RA_M 0x80u
#define PPC_RA_O 0x40u
#define PPC_RA_PRF_MASK 0x18u

/* Prefix information flags (RFC 4861 4.6.2): L 0x80, A 0x40. */
#define PPC_PFX_L 0x80u
#define PPC_PFX_A 0x40u

struct ppc_ra_prefix {
    uint8_t len;
    uint8_t pflags;             /* PPC_PFX_* */
    uint32_t valid_s;           /* 0xffffffff: infinite */
    uint32_t preferred_s;
    uint8_t prefix[16];
};

struct ppc_ra {
    uint8_t hop_limit;
    uint8_t raflags;            /* PPC_RA_* */
    uint16_t lifetime_s;        /* router lifetime: 0 = not a default router */
    uint32_t reachable_ms;
    uint32_t retrans_ms;
    uint8_t has_sll;
    uint8_t sll[6];             /* source link-layer address option */
    uint32_t mtu;               /* 0: none */
    uint8_t prefixes_n;
    struct ppc_ra_prefix prefix[PPC_RA_PREFIXES];
    uint8_t dns_n;
    uint8_t dns[PPC_RA_DNS][16];
    uint32_t dns_life_s;
    uint8_t dnssl;              /* a DNSSL option was present */
    uint8_t routes;             /* route information options */
    uint8_t flags;              /* PPC_ND_F_* */
};

/* Neighbor Solicitation (135) and Advertisement (136). NA flags: R 0x80,
 * S 0x40, O 0x20 (the first byte after the checksum). */
#define PPC_NA_R 0x80u
#define PPC_NA_S 0x40u
#define PPC_NA_O 0x20u

struct ppc_nsna {
    uint8_t type;               /* 135 or 136 */
    uint8_t naflags;            /* PPC_NA_* for an NA */
    uint8_t target[16];
    uint8_t has_ll;             /* NS: source, NA: target link-layer address option */
    uint8_t ll[6];
    uint8_t flags;              /* PPC_ND_F_* */
};

/* DHCPv6 message types (RFC 8415 7.3). */
#define PPC_D6_SOLICIT 1u
#define PPC_D6_ADVERTISE 2u
#define PPC_D6_REQUEST 3u
#define PPC_D6_CONFIRM 4u
#define PPC_D6_RENEW 5u
#define PPC_D6_REBIND 6u
#define PPC_D6_REPLY 7u
#define PPC_D6_RELEASE 8u
#define PPC_D6_DECLINE 9u
#define PPC_D6_RECONFIGURE 10u
#define PPC_D6_INFO_REQUEST 11u
#define PPC_D6_RELAY_FORW 12u
#define PPC_D6_RELAY_REPL 13u

struct ppc_dhcp6 {
    uint8_t msg;                /* PPC_D6_* */
    uint32_t xid;               /* 24 bits; 0 for relay messages */
    uint8_t relayed;            /* a RELAY-FORW or RELAY-REPL: the fields below are its inner message's, when one was carried */
    uint8_t client_len;         /* the DUID's whole length; 0: no client id */
    uint8_t client[PPC_DUID_MAX];
    uint8_t server_len;
    uint8_t server[PPC_DUID_MAX];
    uint8_t addrs_n;            /* IA_NA addresses */
    uint8_t addr[PPC_D6_ADDRS][16];
    uint8_t dns_n;
    uint8_t dns[PPC_D6_DNS][16];
    uint16_t status;            /* status code option; 0xffff: none */
    uint8_t flags;              /* PPC_ND_F_* */
};

/* p and n: the ICMPv6 message from its type byte. 0 when the fixed part
 * was read, else -1; filled as far as the bytes go either way. */
int ppc_ra_parse(const uint8_t *p, uint32_t n, struct ppc_ra *out);
int ppc_nsna_parse(const uint8_t *p, uint32_t n, struct ppc_nsna *out);
/* p and n: the UDP payload. Reads one level of relay encapsulation. */
int ppc_dhcp6_parse(const uint8_t *p, uint32_t n, struct ppc_dhcp6 *out);

/* "SOLICIT", "ADVERTISE", ... "RELAY-REPL", "?" */
const char *ppc_dhcp6_word(uint8_t msg);
/* Two DUIDs are the same one: equal length and the bytes kept equal. */
int ppc_duid_same(const uint8_t *a, uint8_t alen, const uint8_t *b, uint8_t blen);

#endif
