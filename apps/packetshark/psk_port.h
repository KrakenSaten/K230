/*
 * PacketShark PORT in words (docs/apps/packetshark/PORT.md §1, §7; ADR-016
 * amendment 7, accepted 2026-12-15): what the PORT tab, LIVE's PORT line and the
 * session summary say of the switch port this capture listens on, from the
 * model alone - the identity the helper headlines (port.id), its totals
 * (port) and the newest whole answer to `port`.
 *
 * Every line is one of three kinds of statement, and says which:
 *   ADVERTISED  what a device says about itself; it may be wrong or stale
 *   SEEN        what this capture observed: frames, tags, counts, timing,
 *               the interface's own state
 *   INFERRED    a correlation of the two, worded with "may" and its reason
 * Absence is never a fault (rule 45): no LLDP, no BPDU, no 802.1X, no
 * router advertisement and no IPv6 are said as what was not heard and what
 * that may mean, never as missing, failed or misconfigured. Severity is in
 * words, as the findings' ("! CHECK", "NOTE"), and an event keeps apart what
 * was observed, what it rests on, what the capture could not see and what
 * else it could be.
 *
 * Pure C over the model, no LVGL, no allocation (tests/psk_port_test.c);
 * tests/packetshark_lint.sh holds the words free of verdicts.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_PORT_H
#define PSK_PORT_H

#include "pocketpcap/ppc_nd6.h" /* the RA and prefix flags the answer carries: constants only */
#include "psk_model.h"
#include "psk_net.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The three kinds of statement (PORT.md §1). */
enum psk_port_tag { PSK_TAG_NONE = 0, PSK_TAG_ADVERTISED, PSK_TAG_SEEN, PSK_TAG_INFERRED };
/* "ADVERTISED", "SEEN", "INFERRED"; "" for none. */
const char *psk_port_tag_word(unsigned tag);

/* What PORT can say of this capture at all. */
enum psk_port_state {
    PSK_PS_NONE = 0,  /* AIR: no PORT (the tab is not offered) */
    PSK_PS_LISTENING, /* wired, nothing heard from the switch yet */
    PSK_PS_HEARD,     /* a neighbour is headlined (port.id) */
    PSK_PS_WIFI,      /* managed Wi-Fi: switch protocols do not cross it; routers only */
    PSK_PS_FILTERED,  /* the capture filter keeps every layer 2 control frame out */
};
/* cfilter: the enum ppc_cfilter the capture was started with (the answer's
 * own head says it once one has come). */
unsigned psk_port_state(const struct psk_model *m, unsigned cfilter);
/* How long the capture has listened, in ms: the helper's watched time from
 * the answer, the elapsed time before one has come. */
uint64_t psk_port_listened_ms(const struct psk_model *m);

/* ---- CONNECTED TO: the headline ------------------------------------------------------------ */

struct psk_port_hero {
    uint8_t state;        /* enum psk_port_state */
    char port[PPC_L2C_ID]; /* the port id as advertised, large: "Gi1/0/14"; "" when there is none */
    char name[96];        /* the switch: its name, else its chassis; "LISTENING FOR THE SWITCH", "WI-FI" ... */
    char desc[112];       /* its port description; listening: the time listened and what to expect */
    char from[128];       /* "ADVERTISED BY LLDP · 12 S AGO · PACKET 1 204"; "" when nothing was heard */
    uint32_t seq;         /* the packet `from` opens; 0: none, or it has left the buffer */
    char note[224];       /* what else needs saying: a station, not a switch; nothing heard in 01:35 ... */
};
void psk_port_hero(const struct psk_model *m, unsigned cfilter, struct psk_port_hero *h);

/* ---- the chips: VLAN, VOICE, POWER, 802.1X ------------------------------------------------- */

enum psk_port_chip { PSK_CHIP_VLAN = 0, PSK_CHIP_VOICE, PSK_CHIP_POWER, PSK_CHIP_DOT1X, PSK_PORT_CHIPS };
/* Each chip's word ("VLAN 20", "VOICE 30", "POE 15.4 W", "802.1X"), "" when
 * it has nothing to say (the chip is not shown); and the tile a chip opens. */
void psk_port_chips(const struct psk_model *m, char out[PSK_PORT_CHIPS][24]);
unsigned psk_port_chip_tile(unsigned chip);

/* ---- the tiles ----------------------------------------------------------------------------- */

enum psk_port_tile_id {
    PSK_TILE_LINK = 0,
    PSK_TILE_VLAN,
    PSK_TILE_POWER,
    PSK_TILE_ACCESS,
    PSK_TILE_STP,
    PSK_TILE_ROUTERS,
    PSK_PORT_TILES
};
struct psk_port_tile {
    uint8_t tag;          /* enum psk_port_tag of its value */
    uint8_t sev;          /* enum psk_sev: PSK_SEV_WARN when a warning event concerns it */
    char title[16];       /* "LINK", "SPANNING TREE" */
    char value[48];       /* "1000 MBIT/S", "VLAN 20", "NONE ADVERTISED" */
    char sub[120];        /* one supporting line */
};
void psk_port_tile(const struct psk_model *m, unsigned cfilter, unsigned id, struct psk_port_tile *t);

/* ---- TO CHECK: PORT's events in the findings' three lines ------------------------------------ */

struct psk_port_find {
    uint8_t sev;          /* PSK_SEV_NOTE or PSK_SEV_WARN, as the helper decided */
    uint8_t tag;          /* SEEN, or INFERRED where the event is a correlation */
    uint8_t evd;          /* enum psk_fevd: its packet, gone, or none */
    struct ppc_evt_port_event ev;
    char observed[72];    /* "TWO IPV6 ROUTERS DISAGREE" */
    char evidence[112];   /* "fe80::2 · PACKET #812 · 3 TIMES · LAST AT 00:42" */
    char limits[112];     /* "FROM ONE SWITCH PORT · SOME FRAMES PASSED UNJUDGED" */
    char doubt[112];      /* "ONE OF THEM MAY BE UNINTENDED, OR A CHANGE UNDER WAY" */
};
/* Warnings first, in the helper's order; fills at most max, returns how
 * many there are. */
unsigned psk_port_finds(const struct psk_model *m, struct psk_port_find *out, unsigned max);
/* Under the list: reading, nothing to check from what this port showed,
 * what kept the list from being complete. "" when nothing needs saying. */
const char *psk_port_finds_state(const struct psk_model *m, unsigned cfilter, unsigned total, char *buf,
                                 size_t buflen);
/* An event's title: "A SECOND IPV6 ROUTER ADVERTISES". */
const char *psk_port_event_title(unsigned kind);
/* The event the model holds now that is the same as e (an older copy), or
 * NULL when it has left the helper's ring. */
const struct ppc_evt_port_event *psk_port_event_same(const struct psk_model *m, const struct ppc_evt_port_event *e);

/* ---- NEIGHBOURS and IPv6 ------------------------------------------------------------------- */

/* NEIGHBOURS is shown when there is more than one, or the one there is
 * advertises as a station. */
bool psk_port_nbrs_shown(const struct psk_model *m);
/* "LLDP · SW-ACCESS-12 · Gi1/0/14" and "aa:bb:cc:dd:ee:ff · BRIDGE, ROUTER · LAST AT 01:30". */
void psk_port_nbr_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2);
/* A router's two lines: "fe80::1" and "LIFETIME 30 MIN · M 0 O 1 · 2 PREFIXES · 12 ADVERTISEMENTS". */
void psk_port_rtr_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2);
/* The prefixes and DHCPv6 servers, a line each, or what not hearing any
 * means. */
const char *psk_port_ipv6_text(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen);

/* ---- WHAT THIS CAN AND CANNOT TELL ---------------------------------------------------------- */

const char *psk_port_limits(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen);

/* ---- a sheet: a tile, an event, a neighbour or a router, with its evidence ------------------- */

enum psk_port_sheet { PSK_PSH_TILE = 0, PSK_PSH_EVENT, PSK_PSH_NBR, PSK_PSH_RTR };
struct psk_port_ref {
    uint8_t what;                 /* enum psk_port_sheet */
    uint8_t tile;                 /* TILE: enum psk_port_tile_id */
    struct ppc_evt_port_event ev; /* EVENT: as it was when opened */
    char key[PPC_ADDR_TEXT];      /* NBR: its MAC; RTR: its address */
};
/* "Link", "Spanning tree", "Event", "Neighbour", "IPv6 router". */
const char *psk_port_sheet_title(const struct psk_port_ref *r);
/* What the sheet rests on and how far it can be trusted. */
const char *psk_port_sheet_note(const struct psk_model *m, unsigned cfilter, const struct psk_port_ref *r, char *buf,
                                size_t buflen);
/* Its lines: the observation, the evidence - each to its packet (OPEN) or
 * its packets (LIST: the sender's MAC or the router's address) - and the
 * limits; each tagged with its kind. How many. */
unsigned psk_port_sheet_lines(const struct psk_model *m, unsigned cfilter, const struct psk_port_ref *r,
                              struct psk_diag_line *out, unsigned max);

/* ---- LIVE and the summary -------------------------------------------------------------------- */

/* LIVE's PORT line: "SW-ACCESS-12 · Gi1/0/14 · VLAN 20", "LISTENING FOR
 * THE SWITCH · 00:42", "WI-FI · ROUTERS ONLY"; "" for AIR. *word is its
 * severity in words ("! CHECK", "NOTE", "OK", "" while listening). Returns
 * enum psk_sev. Needs no request: the totals and the identity only. */
unsigned psk_port_live(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen, const char **word);
/* The session summary's PORT line; "" for AIR. Returns enum psk_sev. */
unsigned psk_port_summary(const struct psk_model *m, unsigned cfilter, char *buf, size_t buflen);

#endif
