/*
 * pocketpcap reference: a capture kept from a named place, and a later one
 * held against it (ADR-016 amendment 14; docs/apps/packetshark/REFERENCE.md).
 *
 *   make      what a capture's tables hold that can be compared: DNS counts
 *             and a histogram of its answer times, DHCP servers, the
 *             gateway, devices
 *   write     that as one small JSON file; read, as hostile input
 *   compare   five rows, each SAME, DIFFERS or CAN'T TELL with a reason
 *
 * The tests and bounds are the intelligence engine's (ppc_intel.h). Nothing
 * here says why something differs, or that it is worse: the reference is only
 * what the person kept.
 *
 * A device whose address is locally administered may change it by itself:
 * those are counted, never kept or listed, unless one is the gateway or a
 * DHCP server. No DNS name, packet, port, station name or flow is kept.
 *
 * Helper only (it links cJSON to read a file, and the engine). No allocation
 * of its own; the caller holds the structs.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_REF_H
#define PPC_REF_H

#include "ppc_net.h"
#include "ppc_proto.h"
#include "ppc_signals.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_REF_SCHEMA "doors.packetshark.reference"
#define PPC_REF_VERSION 1u
#define PPC_REF_MAX (64u * 1024u) /* a file, at most */
#define PPC_REF_DEVICES 128u      /* kept in a file */
#define PPC_REF_SEEN PPC_NET_HOSTS /* held of the capture at hand */
#define PPC_REF_MIN_S 300u        /* a reference is of five minutes at least */

struct ppc_ref_dev {
    uint8_t mac[6];
    uint8_t ip[4];
    uint8_t have_ip;
    uint8_t roles;       /* PPC_NH_SELF, PPC_NH_ROUTER, PPC_NH_DHCP */
};

struct ppc_ref_srv {
    uint8_t ip[4];
    uint8_t mac[6];
    uint8_t relayed;     /* mac is the relay's */
};

struct ppc_ref {
    uint64_t at_s;       /* when the capture began, seconds since 1970; 0 not known */
    uint32_t dur_s;
    uint8_t wireless;
    uint8_t cfilter;     /* enum ppc_cfilter */
    uint8_t losses_known;
    uint8_t dns_ok;      /* analysed, and not kept out by the filter */
    uint8_t net_ok;      /* DHCP and ARP, the same */
    uint64_t seen;
    uint64_t lost;       /* dropped, or counted only */
    /* DNS */
    uint32_t dns_answered; /* late answers among them */
    uint32_t dns_noreply;
    uint32_t dns_failed;   /* of dns_answered: SERVFAIL, REFUSED and the rest; NXDOMAIN is an answer like another here */
    uint32_t hist[PPC_RTT_BINS];
    /* DHCP and the gateway */
    uint32_t discovers;
    uint32_t nsrv;
    struct ppc_ref_srv srv[PPC_NET_SERVERS];
    uint8_t have_gw;
    uint8_t have_gw_mac;
    uint8_t gw_ip[4];
    uint8_t gw_mac[6];
    /* devices with an address of their own, most bytes first */
    uint32_t ndev;       /* in dev */
    uint32_t dev_total;  /* there were */
    uint32_t dev_random; /* and these, with an address that may change by itself */
    struct ppc_ref_dev dev[PPC_REF_SEEN];
};

/* From a capture's tables; the caller has set at_s, dur_s, wireless,
 * cfilter, losses_known, seen and lost, and gw_ip with have_gw when it knows
 * this device's own route. sig or net NULL: not analysed. */
void ppc_ref_make(struct ppc_ref *r, const struct ppc_signals *sig, const struct ppc_net *net);
/* Whether it can be kept: NULL, or the code why not ("short", "nothing"). */
const char *ppc_ref_keepable(const struct ppc_ref *r);

/* The file's text, at most PPC_REF_DEVICES devices. Its length, or -1. */
int ppc_ref_write(const struct ppc_ref *r, const char *place, char *buf, size_t n);
/* A file read back. 0 and r whole, or -1 and r empty. place is what the
 * file's name says; the text must say the same. */
int ppc_ref_read(const char *buf, size_t len, const char *place, struct ppc_ref *r);

/* The same gateway: address and MAC, both known in both. */
int ppc_ref_same_gateway(const struct ppc_ref *a, const struct ppc_ref *b);

/* The five rows, in enum ppc_ref_row's order. then: the reference. */
void ppc_ref_compare(const struct ppc_ref *then, const struct ppc_ref *now, struct ppc_ref_cmp out[PPC_RFR_COUNT]);
/* What the lists of a row that differs name: servers, the gateway and
 * devices, each new or not seen now. How many were given to fn, at most
 * PPC_REF_NAMED a row and direction; the row's counts say how many there are. */
typedef void (*ppc_ref_named_fn)(void *ctx, const struct ppc_ref_named *n);
unsigned ppc_ref_names(const struct ppc_ref *then, const struct ppc_ref *now, ppc_ref_named_fn fn, void *ctx);

#endif
