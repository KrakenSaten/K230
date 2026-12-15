/*
 * pocketpcap: filter expressions (docs/apps/packetshark/EVIDENCE.md §2), the
 * display and export filter. Text in, a bounded program out; a program and a
 * record in, a match out. Terms read the record only (never stored bytes),
 * so a packet whose bytes left the buffer is judged as before it left.
 *
 * Grammar (keywords lower case; case-insensitive on input):
 *   expr  := or
 *   or    := and { "or" and }
 *   and   := not { ["and"] not }
 *   not   := ["not"] atom
 *   atom  := "(" expr ")" | term
 *   term  := [src|dst] host <ipv4|ipv6> | net <ipv4|ipv6>/<len>
 *          | [src|dst] mac <mac> | [src|dst] port <n> | portrange <n>-<m>
 *          | vlan <n> | in | out | <proto> | flow <id>
 *          | len (<|<=|>|>=|=) <n> | len <n>-<m> | time <from>-<to>
 *          | finding [<name>] | pinned
 *   proto := tcp udp icmp icmp6 arp ip ip6 dns dhcp dhcp6 mdns ntp lldp cdp
 *            stp eapol other
 *   finding names: retrans rst dnsfail unreach synunanswered dnsnoreply
 *                  (PPC_SIG_RETRANS .. PPC_SIG_DNS_NOREPLY, in their order)
 *
 * Words are separated by spaces; "(", ")" and the comparisons stand alone
 * without them ("len<=64", "(tcp)"). Any other byte - a tab, a control
 * character, anything not ASCII - is refused where it stands.
 *
 * What each term means, on struct ppc_record (an AIR record, PPC_F_AIR, is
 * an 802.11 frame: ppc_air.h):
 *   host      an IPv4 address: an IPv4 packet's source or destination, or an
 *             ARP packet's sender or target protocol address (the first 4
 *             bytes of src and dst); an IPv6 address: an IPv6 packet's.
 *             src: the source (ARP: the sender), dst: the destination
 *   net       the same addresses inside a prefix (bits past the prefix are
 *             cleared: "net 10.1.2.3/8" is "net 10.0.0.0/8")
 *   mac       the frame's Ethernet source (smac) or destination (dmac). AIR:
 *             smac is the transmitter (TA) and dmac the receiver (RA), as
 *             stored, so a station appears by its pseudonym (ADR-016
 *             amendment 4, rule 24); `mac` without src or dst also matches
 *             the access point the frame names (its BSSID), as the view's
 *             MAC filter does. A runt has no MAC
 *   port      a TCP or UDP port (sport, dport); never a later fragment's
 *   portrange either port inside n..m
 *   vlan      the outer 802.1Q or 802.1ad tag's VLAN id (PPC_F_VLAN set)
 *   in        the source knew the direction and the frame was not sent by
 *             this device (PPC_F_DIRKNOWN set, PPC_F_OUT clear): received,
 *             to this device, to a group, or to another host
 *   out       sent by this device (PPC_F_OUT). A source that does not know
 *             (a replay without POCKETOS_CAPTURE_SELF_MAC, an AIR capture)
 *             gives packets that are neither in nor out
 *   tcp udp   the IP protocol (6, 17), first fragments and later ones
 *   icmp      IPv4 and IP protocol 1; icmp6: IPv6 and IP protocol 58
 *   arp ip ip6  the network layer: ARP, IPv4, IPv6 (behind any VLAN tags)
 *   dns dhcp dhcp6 mdns ntp
 *             the application the record took from the ports (enum ppc_app:
 *             DNS is port 53 over UDP or TCP, as the record says)
 *   lldp cdp stp eapol
 *             the switch's own protocols (PPC_INFO_L2CTL)
 *   other     a frame no other protocol word names: neither IPv4, IPv6 nor
 *             ARP, nor LLDP, CDP, STP or EAPOL (another ethertype, a runt);
 *             every AIR frame is `other`
 *   flow      the packet's flow, as `flowof` finds it (ppc_flow_of(), one
 *             hash probe): it matches while that flow is in the table, and
 *             nothing without ctx->flow
 *   len       the length on the wire (wire_len)
 *   time      rel_ns, in seconds since the capture began, from <= t < to;
 *             decimals to the nanosecond ("time 1.5-3")
 *   finding   a packet with a finding (PPC_SIG_*): any, or the one named
 *   pinned    a pinned packet: the caller says (the store's pins)
 *
 * Bounded: at most PPC_EXPR_TERMS terms and PPC_EXPR_DEPTH nesting; text
 * at most PPC_EXPR_TEXT bytes, and so is its canonical text. No allocation,
 * no clock. The helper compiles (the shell never parses packets, only sends
 * the text); errors come back with a position and a reason the app shows
 * under the field.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_EXPR_H
#define PPC_EXPR_H

#include "ppc_record.h"

#include <stddef.h>
#include <stdint.h>

#define PPC_EXPR_TEXT 256u
#define PPC_EXPR_TERMS 32u
#define PPC_EXPR_DEPTH 8u
#define PPC_EXPR_OPS (2u * PPC_EXPR_TERMS) /* terms and operators in postfix order */

/* A compiled program: postfix operations over terms. Opaque to callers but
 * fixed-size, so it lives in the view and the export without allocation. */
struct ppc_expr_term {
    uint8_t kind;        /* internal */
    uint8_t side;        /* 0 either, 1 src, 2 dst */
    uint8_t len;         /* address length or prefix length */
    uint8_t op;
    uint8_t a[16];
    uint64_t lo;
    uint64_t hi;
};

struct ppc_expr {
    uint8_t nops;
    uint8_t ops[PPC_EXPR_OPS];    /* index into terms, or an operator code */
    uint8_t nterms;
    struct ppc_expr_term terms[PPC_EXPR_TERMS];
    uint8_t empty;                /* no expression: every packet matches */
};

/* Context a term may need that is not in the record. */
struct ppc_expr_ctx {
    const void *flow;             /* struct ppc_flow *, for `flow <id>`; NULL: flow terms match nothing */
    uint64_t first_ns;            /* the capture's first packet (rel_ns 0) - `time` is relative already */
};

/* Compile text (NUL-terminated, at most PPC_EXPR_TEXT). 0, or -1 with the
 * byte position of the error in *err_pos and a short reason (upper-case
 * words, e.g. "UNKNOWN WORD", "PORT OUT OF RANGE", "TOO MANY TERMS") in
 * why. An empty or all-space text compiles to the program that matches
 * everything; so does a failed compile leave *out. A zeroed struct ppc_expr
 * (nops 0) is the empty program too. */
int ppc_expr_compile(const char *text, struct ppc_expr *out, uint32_t *err_pos, char *why, size_t whylen);

/* Whether a record matches. pinned: the record is pinned (the store
 * knows). Cost: O(nops). */
int ppc_expr_match(const struct ppc_expr *e, const struct ppc_record *r, int pinned, const struct ppc_expr_ctx *c);

/* The canonical text of a program (lower-case keywords, single spaces), for
 * the export's section comment and the record. "" for the empty program,
 * and when it does not fit in n. Returns buf. */
const char *ppc_expr_text(const struct ppc_expr *e, char *buf, size_t n);

/* What a program reads beyond the record's own fields, so a caller that
 * keeps a list knows when to build it again: PPC_EXPR_NEEDS_* bits. */
#define PPC_EXPR_NEEDS_PINNED 0x01u  /* `pinned`: the store's pins */
#define PPC_EXPR_NEEDS_FLOW 0x02u    /* `flow`: the flow table */
#define PPC_EXPR_NEEDS_FINDING 0x04u /* `finding`: findings added after a packet was stored */
unsigned ppc_expr_needs(const struct ppc_expr *e);

#endif
