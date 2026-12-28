/*
 * PacketShark FLOW in words (docs/apps/packetshark/FLOW.md §1, §5; DS
 * §59.15): everything the FLOWS tab, a flow's sheet, LIVE's FLOWS
 * line and the session summary say of a capture's conversations, from the
 * model alone - the totals the helper sends by itself and the newest whole
 * answers to `flows`, `flow`, `talkers` and `services`.
 *
 * Every statement that is not read straight from the frames says so, in
 * words:
 *   SEEN       addresses, ports, protocol, bytes and packets each way, first
 *              and last packet, TCP flags in order; the end that began a TCP
 *              flow when its SYN was captured; an end by FIN or RST
 *   INFERRED   the end that began a flow without a SYN; the service (a port
 *              says what usually runs there); a name (from a DNS answer this
 *              capture saw); an end by silence
 * Counts are never claimed complete: a flow whose frames passed unseen is
 * PARTIAL, and the page says what a switch port without a mirror cannot
 * see. No verdict: nothing is called missing, failed, broken or likely, and
 * nothing is scored (tests/packetshark_lint.sh).
 *
 * Pure C over the model, no LVGL, no allocation (tests/psk_flow_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_FLOW_H
#define PSK_FLOW_H

#include "psk_model.h"
#include "psk_port.h" /* enum psk_port_tag: the kinds of statement, shared with PORT */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* "SEEN", "INFERRED"; "" for none (PORT's words, psk_port_tag_word). */
const char *psk_flow_kind_word(unsigned tag);

/* ---- figures -------------------------------------------------------------------------------- */

/* A flow's length: "23 MS", "4.2 S", "42 S", "4 MIN 13 S", "1 H 02 MIN". */
const char *psk_flow_fmt_dur(uint64_t us, char *buf, size_t buflen);
/* A moment of the capture: "00:12.304" (minutes past 99 grow the field). */
const char *psk_flow_fmt_at(uint64_t us, char *buf, size_t buflen);

/* ---- the list's questions ------------------------------------------------------------------- */

enum psk_flow_sort_chip { PSK_FSORT_BYTES = 0, PSK_FSORT_RATE, PSK_FSORT_RECENT, PSK_FSORT_LONGEST, PSK_FSORTS };
enum psk_flow_filt_chip { PSK_FFILT_ALL = 0, PSK_FFILT_TCP, PSK_FFILT_UDP, PSK_FFILT_MINE, PSK_FFILT_ENDED, PSK_FFILTS };
/* "BYTES", "RATE", "RECENT", "LONGEST"; "ALL", "TCP", "UDP", "MINE", "ENDED". */
const char *psk_flow_sort_word(unsigned chip);
const char *psk_flow_filt_word(unsigned chip);
/* The question a sort chip, a filter chip, an address ("" any) and a page's
 * first row make: at most PPC_FLOW_WIRE_ROWS rows. An address that is not
 * one asks for any. */
void psk_flow_query(unsigned sort, unsigned filt, const char *host, uint32_t offset, struct ppc_flow_query *q);
/* The talkers' order for a sort chip (bytes, rate, recent; LONGEST is bytes). */
unsigned psk_flow_talk_sort(unsigned sort);

/* ---- lines in parts ------------------------------------------------------------------------- */

/* A line in parts: each a figure with its unit, an address or a phrase that
 * is never broken across lines (DS §46.5); the view joins them with sep and
 * starts a new line where the next part does not fit, so "1.2 MBIT/S" never
 * reads "1." over "2 MBIT/S" (LVGL breaks lines at a dot). Counts keep
 * their groups together with no-break spaces. */
#define PSK_FLOW_PARTS 8
#define PSK_FLOW_PART 64
struct psk_flow_parts {
    unsigned n;
    char sep[8];          /* " · " or " " */
    char p[PSK_FLOW_PARTS][PSK_FLOW_PART];
};
/* The parts joined with their separator on one line. */
const char *psk_flow_join(const struct psk_flow_parts *ps, char *buf, size_t buflen);

/* ---- a flow in a row ------------------------------------------------------------------------ */

/* The protocol class whose hue (DS §59.2) a flow is drawn in: TCP, UDP, DNS
 * (DNS, mDNS, LLMNR, DoT), DHCP (DHCP, DHCPv6), ICMP, IPv6 (ICMPv6), OTHER. */
unsigned psk_flow_class(uint8_t l4, uint8_t service);
/* The service a row is taken for: "HTTPS", "DNS", "QUIC"; another TCP or
 * UDP flow by the server's port, "TCP 8081"; "ICMP", "ICMPV6"; another IP
 * protocol by its number, "IP 47". INFERRED, but for ICMP and IP. */
const char *psk_flow_service(const struct ppc_evt_flow_row *r, char *buf, size_t buflen);
/* Whether the service is an inference from a port (it is not for ICMP and
 * another IP protocol, which the frames say). */
bool psk_flow_service_inferred(const struct ppc_evt_flow_row *r);
/* "192.0.2.10 ⇄ 198.51.100.7 · HTTPS"; in parts: "192.0.2.10 ⇄",
 * "198.51.100.7", "· HTTPS", joined by spaces. */
const char *psk_flow_title(const struct ppc_evt_flow_row *r, char *buf, size_t buflen);
void psk_flow_title_parts(const struct ppc_evt_flow_row *r, struct psk_flow_parts *out);
/* "1.2 MB · 840 PKT · 96 KBIT/S · 4 MIN 13 S · OPEN" (the rate only while it
 * has one; PARTIAL last when frames of its time passed unseen). */
const char *psk_flow_figures(const struct ppc_evt_flow_row *r, char *buf, size_t buflen);
void psk_flow_figure_parts(const struct ppc_evt_flow_row *r, struct psk_flow_parts *out);
/* Its state: "OPENING", "OPEN", "CLOSING", "CLOSED", "RESET", "ACTIVE",
 * "ENDED". */
const char *psk_flow_state_word(const struct ppc_evt_flow_row *r);

/* ---- the list's state, the talkers, the services --------------------------------------------- */

/* Under the list: "1-24 OF 130", or "" when the page holds every row. */
const char *psk_flow_page_words(const struct psk_flow_page *p, char *buf, size_t buflen);
/* What an empty list, talkers or services say: "NO FLOW SEEN YET", "NO FLOW
 * MATCHES: TCP · 192.0.2.10", "READING WHAT THE CAPTURE HAS SEEN"; "" when
 * it is not empty. */
const char *psk_flow_list_empty(const struct psk_model *m, unsigned filt, const char *host, char *buf, size_t buflen);
const char *psk_flow_talk_empty(const struct psk_model *m, char *buf, size_t buflen);
const char *psk_flow_svc_empty(const struct psk_model *m, char *buf, size_t buflen);
/* A talker's two lines: "192.0.2.10 · THIS DEVICE" and "OUT 1.2 MB · IN 340
 * KB · 12 FLOWS · 4 PEERS · 96 KBIT/S". */
void psk_flow_talker_lines(const struct ppc_evt_flow_talker *t, char *l1, size_t n1, char *l2, size_t n2);
void psk_flow_talker_parts(const struct ppc_evt_flow_talker *t, struct psk_flow_parts *l1, struct psk_flow_parts *l2);
/* A service's two lines: "HTTPS" and "4.1 MB · 12 FLOWS · 2 300 PKT". Its
 * kind is always INFERRED: a port says what usually runs there. */
void psk_flow_svc_lines(const struct ppc_evt_flow_svc *s, char *l1, size_t n1, char *l2, size_t n2);
void psk_flow_svc_parts(const struct ppc_evt_flow_svc *s, struct psk_flow_parts *l2);
/* A service's kind: INFERRED from a port (HTTPS, DNS, OTHER TCP ...); SEEN
 * for ICMP, ICMPv6 and another IP protocol, which the frames say. */
unsigned psk_flow_svc_kind(unsigned service);
/* The busiest talker's bytes (in and out), and the services' busiest, for
 * the bars' scale. */
uint64_t psk_flow_talk_max(const struct psk_model *m);

/* ---- the totals ---------------------------------------------------------------------------- */

/* MIRROR: how long LIVE waits for traffic between others before it asks
 * whether the cable is in the mirror's port. */
#define PSK_MIRROR_ASK_MS 15000u

/* The tab's headline figures: "42" active flows and "1.2 MBIT/S" now, and a
 * line under them: "118 FLOWS SEEN · 14 HOSTS · 3.1 MB · PEAK 4.2 MBIT/S". */
void psk_flow_headline(const struct psk_model *m, char *active, size_t na, char *rate, size_t nr, char *line,
                       size_t nl);
void psk_flow_headline_parts(const struct psk_model *m, struct psk_flow_parts *line);
/* The captions under the two figures: "ACTIVE FLOWS" and "NOW" while the
 * capture runs; once it has stopped, "ACTIVE AT THE END" and "PEAK" (the
 * rate figure is then the busiest second's). */
void psk_flow_headline_captions(const struct psk_model *m, const char **active, const char **rate);
/* LIVE's FLOWS line: "42 ACTIVE · 1.2 MBIT/S"; "NO FLOW SEEN YET"; "" for
 * AIR (no FLOWS). From the totals alone: no request. */
const char *psk_flow_live(const struct psk_model *m, char *buf, size_t buflen);
/* The session summary's FLOWS line: "118 FLOWS · 14 HOSTS · 3.1 MB · PEAK
 * 4.2 MBIT/S"; "NONE SEEN"; "" for AIR. */
const char *psk_flow_summary(const struct psk_model *m, char *buf, size_t buflen);

/* ---- what this can and cannot tell ---------------------------------------------------------- */

/* The visibility sentence of a switch port, and what else bounds the
 * figures: unseen frames, the table's room, HOLD, the capture filter,
 * services and names inferred. cfilter: the capture's enum ppc_cfilter. */
const char *psk_flow_limits(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen);
/* The visibility sentence alone: "THIS PORT SEES THIS DEVICE'S CONVERSATIONS
 * AND OTHERS' BROADCAST AND MULTICAST · OTHERS' UNICAST NEEDS A MIRROR PORT". */
const char *psk_flow_visibility(const struct psk_model *m, char *buf, size_t buflen);

/* ---- the map -------------------------------------------------------------------------------- */

#define PSK_MAP_RING 8                 /* addresses around the centre, at most */
#define PSK_MAP_RING_WIDE 6            /* in the wide shape's shorter map: a hexagon */
#define PSK_MAP_NODES (PSK_MAP_RING + 1)
#define PSK_MAP_EDGES PPC_FLOW_WIRE_ROWS

struct psk_map_node {
    char addr[PPC_ADDR_TEXT];
    uint64_t bytes;       /* in the flows the map was drawn from */
    bool own;             /* this device (a talker the helper marked as its own) */
    bool group;           /* a broadcast or multicast address */
};

struct psk_map_edge {
    uint8_t a;            /* node indexes */
    uint8_t b;
    uint8_t cls;          /* the busiest flow's class: its hue */
    uint8_t flows;
    uint64_t bytes;       /* both ways, every flow between the two */
};

struct psk_flow_map {
    unsigned ring;        /* the slots around the centre the map was made for */
    unsigned nn;          /* node 0 is the centre */
    struct psk_map_node node[PSK_MAP_NODES];
    unsigned ne;
    struct psk_map_edge edge[PSK_MAP_EDGES];
    uint64_t node_max;    /* for the circles' scale */
    uint64_t edge_max;    /* for the lines' */
    bool around_own;      /* the centre is this device */
    unsigned shown;       /* flows of the page drawn */
    unsigned of;          /* flows in the page */
};
/* The map of a page of flows (the busiest first): up to `ring` (at most
 * PSK_MAP_RING) of the busiest addresses around this device, or around the
 * busiest address when this device is not in them; a line for each pair
 * with flows, as heavy as their bytes, in the busiest one's protocol.
 * Talkers say which address is this device's (may be NULL). */
void psk_flow_map(const struct psk_flow_page *p, const struct psk_flow_talk *talk, unsigned ring,
                  struct psk_flow_map *out);
/* A circle's radius from its bytes, between min and max px, by the square
 * root of its share of the largest (its area follows the bytes); a line's
 * width the same way. */
int32_t psk_flow_map_scale(uint64_t v, uint64_t max, int32_t min_px, int32_t max_px);
/* Under the map: "THIS DEVICE AND THE 6 ADDRESSES IT TALKS TO MOST · 11 OF 24
 * FLOWS DRAWN", "AROUND 192.0.2.10, THE BUSIEST: THIS DEVICE IS NOT IN THE
 * BUSIEST FLOWS", "NO FLOW SEEN YET". */
const char *psk_flow_map_caption(const struct psk_model *m, const struct psk_flow_map *mp, char *buf, size_t buflen);

/* ---- a flow's sheet -------------------------------------------------------------------------- */

#define PSK_FLOW_TL 4         /* SYN, SYN-ACK, the handshake, FIN or RST */

struct psk_flow_end {
    char addr[PPC_ADDR_TEXT + 8]; /* "192.0.2.10:51234", "[2001:db8::1]:443" */
    char role[48];        /* "BEGAN IT", "THE OTHER END" */
    uint8_t tag;          /* the role's kind: PSK_TAG_SEEN, PSK_TAG_INFERRED, PSK_TAG_NONE */
    char why[120];        /* "ITS SYN WAS SEEN", "IT SENT THE FIRST PACKET SEEN: THE FLOW MAY HAVE BEGUN EARLIER" */
};

struct psk_flow_tl {
    char what[48];        /* "SYN", "SYN-ACK", "HANDSHAKE", "FIN", "RESET" */
    char when[64];        /* "00:12.304 · PACKET #1 204", "24 MS" */
    uint32_t seq;         /* its packet while the buffer holds it; 0 none */
};

struct psk_flow_sheet {
    char title[128];      /* "192.0.2.10 ⇄ 198.51.100.7" */
    char sub[96];         /* "TCP · FLOW 12 · FIRST AT 00:12.304" */
    struct psk_flow_end end[2];
    char service[64];     /* "HTTPS" */
    uint8_t service_tag;
    char service_why[96]; /* "INFERRED FROM PORT 443: A PORT SAYS WHAT USUALLY RUNS THERE" */
    char name[PPC_FLOW_ASK_NAME]; /* the server name its client asked for, else the DNS name of b, "" none */
    uint8_t name_tag;     /* PSK_TAG_SEEN for the first, PSK_TAG_INFERRED for the second */
    char name_why[160];   /* "NAMED BY A DNS ANSWER · ANOTHER NAME MAY MAP TO IT TOO" */
    uint32_t name_seq;    /* the answer, while held */
    char dir[2][PPC_ADDR_TEXT * 2 + 16]; /* "192.0.2.10 → 198.51.100.7" */
    char dir_fig[2][64];  /* "1.2 MB · 840 PKT" */
    uint64_t dir_bytes[2];
    uint32_t dir_pkts[2];
    unsigned ntl;
    struct psk_flow_tl tl[PSK_FLOW_TL];
    char state[64];       /* "ENDED", "STILL ACTIVE" */
    uint8_t state_tag;
    char state_why[128];  /* "SEEN: A FIN EACH WAY", "INFERRED: SILENT FOR 120 S" */
    char partial[96];     /* "FRAMES PASSED UNSEEN: COUNTS ARE LOW"; "" when whole */
    char marks[96];       /* "2 RETRANSMISSIONS · 1 RESET MARKED"; "NONE MARKED" */
    char series[128];     /* "THE LAST 60 S, EACH WAY" / why there is none */
    char first[64];       /* "#1 204 AT 00:12.304" */
    uint32_t first_seq;   /* 0 when it has left the buffer */
    char last[64];
    uint32_t last_seq;
    char all[96];         /* "EVERY PACKET OF IT, BOTH WAYS, IN PACKETS" */
    char limits[480];
};
void psk_flow_sheet(const struct psk_model *m, unsigned cfilter, const struct psk_flow_one *f,
                    struct psk_flow_sheet *s);
/* Over the sheet while its detail is not here, or no longer comes:
 * "READING THE FLOW", "THE FLOW HAS LEFT THE HELPER'S TABLE · AS IT WAS
 * LAST"; "" when the detail is here. */
const char *psk_flow_sheet_state(bool have, bool gone);
/* The flow in the filter's words, for PACKETS: "FLOW 12 · 192.0.2.10 ⇄
 * 198.51.100.7". */
const char *psk_flow_filter_words(const struct ppc_evt_flow_row *r, char *buf, size_t buflen);

/* ---- ways in from other pages ---------------------------------------------------------------- */

/* The IPv4 router a DHCP server named, else the first IPv6 router PORT
 * heard; NULL when none is known. */
const char *psk_flow_router(const struct psk_model *m);
/* A sheet's line to FLOWS filtered by an address: a device's "ITS FLOWS",
 * a router's "FLOWS OF THE ROUTER" (PSK_GO_FLOWS; its kind SEEN: flows are
 * what passed here). */
void psk_flow_go_line(struct psk_diag_line *l, bool router, const char *host);

#endif
