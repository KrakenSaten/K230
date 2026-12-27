/*
 * pocketpcap PORT (docs/apps/packetshark/PORT.md §4): what the switch's own
 * protocols and IPv6's infrastructure messages say about the port this
 * capture listens on.
 *   neighbours   LLDP and CDP senders: identity, VLANs, power, capabilities
 *   bridges      BPDU senders: root, cost, flags, topology changes
 *   802.1X       EAPOL seen, EAP codes and methods, the authenticator
 *   VLANs        ids on frames, tagged and untagged counts
 *   IPv6         routers (RA), prefixes, DHCPv6 servers and exchanges,
 *                address claims (NS/NA) and DAD probes
 *   events       what disagrees or changes, in a ring
 *
 * Passive (ADR-016 rule 2): it reads frames the capture already has. It is
 * evidence from one interface: on a switch port other stations' unicast
 * never arrives, so nothing is judged that would need it, and absence is
 * never a fault (amendment 7, rule 45). Nothing waiting is judged once
 * frames pass unseen (ppc_port_blind()).
 *
 * One allocation at ppc_port_new(), never grown; bounds-checked; no text
 * beyond the parsers' fixed fields; no clock of its own (time is the
 * records' rel_ns). Helper only (tests/ppc_port_test.c, the fuzz target).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_PORT_H
#define PPC_PORT_H

#include "ppc_l2ctl.h"
#include "ppc_nd6.h"
#include "ppc_proto.h"
#include "ppc_record.h"

#include <stdint.h>

#define PPC_PORT_NBRS 8u        /* LLDP and CDP neighbours */
#define PPC_PORT_BRIDGES 4u     /* BPDU senders */
#define PPC_PORT_VLANS 16u      /* VLAN ids seen on frames */
#define PPC_PORT_ROUTERS 8u     /* IPv6 routers */
#define PPC_PORT_PREFIXES 16u
#define PPC_PORT_D6SRV 4u       /* DHCPv6 servers */
#define PPC_PORT_D6TX 32u       /* DHCPv6 exchanges, a power of two */
#define PPC_PORT_ADDR6 64u      /* IPv6 address claims, a power of two */
#define PPC_PORT_EVENTS 24u

/* Two MACs that claim one IPv6 address within this long are both alive. */
#define PPC_PORT_DUP_NS 60000000000ull
/* This device's neighbour solicitations (RFC 4861 10: three, a second apart)
 * are unanswered this long after the third or later, or, while it goes on
 * asking, this long after the first; forgotten when it has not asked again. */
#define PPC_PORT_NS_WAITS 8u
#define PPC_PORT_NS_TRIES 3u
#define PPC_PORT_NS_WAIT_NS 2000000000ull
#define PPC_PORT_NS_ASK_NS 5000000000ull
#define PPC_PORT_NS_FORGET_NS 10000000000ull
/* A claim this soon after a duplicate address probe answers it. */
#define PPC_PORT_DAD_PROBES 8u
#define PPC_PORT_DAD_NS 3000000000ull
/* Three router solicitations, four seconds apart (RFC 4861 10), and no
 * advertisement. */
#define PPC_PORT_RS_WAIT_NS 10000000000ull
/* A frame to this device this long after 802.1X was first asked for came
 * through a port that had time to close. */
#define PPC_PORT_X_SETTLE_NS 1000000000ull
/* A neighbour silent this much longer than its TTL has left. */
#define PPC_PORT_TTL_GRACE_NS 5000000000ull

struct ppc_port;

/* The tables in one allocation. NULL when it fails (the capture runs
 * without PORT, and says so). */
struct ppc_port *ppc_port_new(void);
void ppc_port_free(struct ppc_port *pt);

/* This device's MAC (its own frames are told apart), or NULL: not known
 * (a replay without POCKETOS_CAPTURE_SELF_MAC). */
void ppc_port_set_self(struct ppc_port *pt, const uint8_t *mac);
/* The groups the source joined (PPC_PJ_*), for the totals and the answer. */
void ppc_port_set_joined(struct ppc_port *pt, uint8_t joined);

/* One stored frame: r as ppc_decode() filled it (rel_ns set), the frame's
 * captured bytes d and n, pay_off as ppc_decode() returned it, and the
 * store's number for the packet. Cheap for anything that is not a control
 * frame, ICMPv6 ND or DHCPv6: one classification and the VLAN count. */
void ppc_port_frame(struct ppc_port *pt, const struct ppc_record *r, const uint8_t *d, uint32_t n,
                    uint32_t pay_off, uint32_t seq);
/* Frames pass unjudged from now on (HOLD, shedding): waits are let go and
 * counted. */
void ppc_port_blind(struct ppc_port *pt);
/* Time passes (now_ns as the records' rel_ns): neighbours past their TTL
 * and the grace leave, waits close. Call at least once a second. */
void ppc_port_tick(struct ppc_port *pt, uint64_t now_ns);

void ppc_port_totals(const struct ppc_port *pt, struct ppc_port_totals *t);

/* What PORT headlines: the primary neighbour (LLDP before CDP, an
 * infrastructure sender before a station, the most recently heard). Fills
 * *id (src PPC_PS_NONE when there is none) and returns a generation that
 * changes whenever any field of it changes, so the helper sends `port.id`
 * only then. */
uint32_t ppc_port_identity(const struct ppc_port *pt, struct ppc_evt_port_id *id);

/* The answer's rows, i from 0, as the wire carries them; 0 filled, -1 past
 * the end. Orders: neighbours primary first, then by last heard; bridges by
 * first heard; VLANs by id; routers and prefixes by first seen; DHCPv6
 * servers by first seen; events warnings first, then the newest first. */
int ppc_port_nbr(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_nbr *out);
int ppc_port_stp(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_stp *out);
/* -1 when no EAPOL frame was seen. */
int ppc_port_dot1x(const struct ppc_port *pt, struct ppc_evt_port_dot1x *out);
int ppc_port_vlan(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_vlan *out);
int ppc_port_rtr(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_rtr *out);
int ppc_port_pfx(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_pfx *out);
int ppc_port_d6(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_d6 *out);
int ppc_port_event(const struct ppc_port *pt, uint32_t i, struct ppc_evt_port_event *out);

/* Rule 44 (ADR-016 amendment 7) for an event's a and b, as the session record
 * and every export write them. The neighbour events (NBR_CHANGED, NBR_LEFT,
 * NBR_MANY, VLAN_MISMATCH) carry a neighbour's port id, chassis or name: each
 * is written only when every neighbour heard from its MAC (mac for a, mac2
 * for b; NBR_CHANGED and NBR_LEFT: mac for both) advertises an infrastructure
 * capability, or when full is set (the capture kept FULL); otherwise *a or *b
 * points at "withheld". Every other kind's a and b are addresses, written as
 * they are. Returns how many it withheld (0 to 2). */
unsigned ppc_port_event_names(const struct ppc_port *pt, int full, const struct ppc_evt_port_event *e,
                              const char **a, const char **b);

/* Bytes the tables take (the bench's line, the record). */
uint32_t ppc_port_bytes(void);

#endif
