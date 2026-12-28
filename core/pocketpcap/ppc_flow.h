/*
 * pocketpcap FLOW (docs/apps/packetshark/FLOW.md): the conversations a
 * capture saw.
 *   flows      one entry per IP conversation, both directions: addresses,
 *              ports, IP protocol, who began it (SEEN or INFERRED), bytes and
 *              packets each way, first and last packet, TCP state, the last
 *              second's rate, retransmissions and resets the findings
 *              marked, the packets that are its evidence
 *   series     the last PPC_FLOW_SERIES_N seconds of the busiest flows
 *              (PPC_FLOW_TRACKED of them, chosen again each second)
 *   talkers    one entry per IP address: bytes and packets in and out,
 *              flows, peers
 *   services   bytes, packets and flows by the service a port is taken for
 *              (INFERRED)
 *   names      the address-to-name bindings DNS answers in this capture gave
 *              (INFERRED; session-local, never in the record)
 *
 * Passive and session-local (ADR-016 rule 2). What one interface saw: on a
 * switch port that is this device's conversations and other stations'
 * broadcast and multicast; other stations' unicast arrives only through a
 * mirror port (SPAN, not offered). Nothing is judged; it counts.
 *
 * One allocation at ppc_flow_new(), never grown. Work per frame: one hash
 * probe of at most PPC_FLOW_PROBE entries in the flow table and one in the
 * talkers' table; ppc_flow_tick() does the per-second work (rates, series,
 * idle ends) in time bounded by the table sizes. No clock of its own (time
 * is the records' rel_ns), no text but names cut to PPC_FLOW_NAME.
 * Helper only (tests/ppc_flow_test.c, the fuzz target).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_FLOW_H
#define PPC_FLOW_H

#include "ppc_proto.h"
#include "ppc_record.h"
#include "ppc_rjournal.h"
#include "ppc_view.h"

#include <stdint.h>

#define PPC_FLOW_MAX 4096u      /* flows, a power of two */
#define PPC_FLOW_PROBE 8u       /* hash probes before the oldest idle entry is let go */
#define PPC_FLOW_HOSTS 512u     /* talkers, a power of two */
#define PPC_FLOW_NAMES 256u     /* DNS bindings, a power of two */
#define PPC_FLOW_ASKED 256u     /* server names TLS clients asked for, a power of two */
#define PPC_FLOW_TRACKED 16u    /* flows with a series */
/* A flow that is not TCP, or TCP without a FIN or RST, has ended once it has
 * been silent this long; a closed TCP flow is let go first when room is
 * needed. */
#define PPC_FLOW_IDLE_S 120u

struct ppc_flow;

/* The tables in one allocation. NULL when it fails (the capture runs
 * without FLOW, and says so). */
struct ppc_flow *ppc_flow_new(void);
void ppc_flow_free(struct ppc_flow *fl);

/* Read the server names TLS clients ask for (ppc_sni.h), from now on: only for
 * a capture a person chose it for (ADR-016 amendment 16, rule 105). Without
 * it there is no table for them. 0, or -1 without the memory. */
int ppc_flow_ask_names(struct ppc_flow *fl);
/* This device's MAC: a frame from it or to it makes its flow PPC_FF_OWN.
 * NULL: not known (a replay without POCKETOS_CAPTURE_SELF_MAC). */
void ppc_flow_set_self(struct ppc_flow *fl, const uint8_t *mac);

/* One frame as ppc_decode() filled r (rel_ns set; signal as the findings
 * left it, so retransmissions and resets are counted to their flow), its
 * captured bytes d and n (the whole frame: a DNS answer is read for names
 * before HEADERS cuts it), pay_off as ppc_decode() returned it, and the
 * store's number for the packet. Counted (stored) frames only. */
void ppc_flow_frame(struct ppc_flow *fl, const struct ppc_record *r, const uint8_t *d, uint32_t n, uint32_t pay_off,
                    uint32_t seq);
/* Frames pass unseen from now on (HOLD, shedding): flows active now are
 * marked PPC_FF_PARTIAL. */
void ppc_flow_blind(struct ppc_flow *fl);
/* The second boundary (now_ns as the records' rel_ns): rates, series, the
 * tracked set, idle ends. Call once a second while capturing, and at STOP. */
void ppc_flow_tick(struct ppc_flow *fl, uint64_t now_ns);

void ppc_flow_totals(const struct ppc_flow *fl, struct ppc_flow_totals *t);

/* A page of the flows a query keeps, in its order (a stable tie-break by
 * id). Fills at most max rows from q->offset; *total the rows that match.
 * Returns the rows filled. Bounded: one pass over the table and a partial
 * selection, no allocation. */
uint32_t ppc_flow_list(const struct ppc_flow *fl, const struct ppc_flow_query *q, struct ppc_evt_flow_row *out,
                       uint32_t max, uint32_t *total);
/* One flow by id: 0, or -1 when it is not in the table (never was, or let
 * go). Its series, when tracked, into ab and ba (each may be NULL). */
int ppc_flow_get(const struct ppc_flow *fl, uint32_t id, struct ppc_evt_flow_detail *out,
                 struct ppc_evt_flow_series *ab, struct ppc_evt_flow_series *ba);
/* The flow a stored record belongs to (its addresses, ports and protocol);
 * 0 when none is in the table. */
uint32_t ppc_flow_of(const struct ppc_flow *fl, const struct ppc_record *r);
/* The view filter that keeps a flow's packets, both ways: 0, or -1 when the
 * flow is not in the table. Sets only the flow criterion of f. */
int ppc_flow_filter(const struct ppc_flow *fl, uint32_t id, struct ppc_filter *f);
/* The top talkers in a sort's order (PPC_FS_BYTES, _PACKETS, _RATE, _RECENT;
 * others as bytes), at most max; *total the addresses in the table. */
uint32_t ppc_flow_talkers(const struct ppc_flow *fl, unsigned sort, struct ppc_evt_flow_talker *out, uint32_t max,
                          uint32_t *total);
/* The services by bytes, at most max; *total the services seen. */
uint32_t ppc_flow_services(const struct ppc_flow *fl, struct ppc_evt_flow_svc *out, uint32_t max, uint32_t *total);

/* For a recording (RECORDER; ppc_rec.h): the flows with the most bytes since
 * the last call (since START at the first), the most first, at most max and
 * at most PPC_RJ_FLOWS: each with its bytes and packets since then, a flow
 * let go meanwhile included. *active: how many flows had a packet since
 * then. Returns how many were filled. One pass over the table; each flow
 * keeps where its counts stood at the call, and there is no other table. */
uint32_t ppc_flow_minute(struct ppc_flow *fl, struct ppc_rj_flow *out, uint32_t max, uint32_t *active);
/* How many flows had a packet since the last call of this one. */
uint32_t ppc_flow_period(struct ppc_flow *fl);

/* Bytes the tables take (the bench's line, the record). */
uint32_t ppc_flow_bytes(void);

#endif
