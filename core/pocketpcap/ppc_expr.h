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
 *
 * Bounded: at most PPC_EXPR_TERMS terms and PPC_EXPR_DEPTH nesting; text
 * at most PPC_EXPR_TEXT bytes. No allocation, no clock. The helper compiles
 * (the shell never parses packets, only sends the text); errors come back
 * with a position and a reason the app shows under the field.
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
 * everything. */
int ppc_expr_compile(const char *text, struct ppc_expr *out, uint32_t *err_pos, char *why, size_t whylen);

/* Whether a record matches. pinned: the record is pinned (the store
 * knows). Cost: O(nops). */
int ppc_expr_match(const struct ppc_expr *e, const struct ppc_record *r, int pinned, const struct ppc_expr_ctx *c);

/* The canonical text of a program (lower-case keywords, single spaces), for
 * the export's section comment and the record. Returns buf. */
const char *ppc_expr_text(const struct ppc_expr *e, char *buf, size_t n);

#endif
