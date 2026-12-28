/*
 * PacketShark's model in the shell: what its screens show, and nothing more
 * (DESIGN_DECISIONS D1, accepted: the helper owns the packets; the shell is
 * a viewport with a cache of at most PSK_ROW_CACHE rows).
 *
 * It is filled from the helper's lines (core/pocketpcap/ppc_proto.h) by
 * psk_session_poll() and read by the screens. It holds no packet bytes:
 * counters, the class bins, the last error, how the helper ended, the text
 * of the rows a window last brought (the list, M5), and the text of the one
 * packet the inspector shows (M6) - its fields and the hex lines the helper
 * formatted, never the bytes themselves.
 *
 * Pure C, no LVGL, no allocation (tests/psk_model_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_MODEL_H
#define PSK_MODEL_H

#include "pocketpcap/ppc_proto.h"
#include "psk_in.h"

#include <stdbool.h>
#include <stdint.h>

#define PSK_ROW_CACHE 48
#define PSK_BINS 120
#define PSK_STEP_MS 1500 /* bin_found, bin_lost: the longest step placed in a second */
#define PSK_LAYERS 8
#define PSK_FIELDS 64
#define PSK_HEX_LINES 64
#define PSK_FINDINGS 4
#define PSK_DETAILS 6     /* what the DNS and TCP diagnosis says of the packet (M11.1) */
#define PSK_DIAG_LINES 16 /* the diagnosis sheet's lines, at most */

/* How the helper ended, as the app shows it. */
enum psk_exit {
    PSK_EXIT_NONE = 0,  /* still running, or never started */
    PSK_EXIT_NORMAL,    /* it left when asked (quit, discard) */
    PSK_EXIT_START,     /* it could not be started: no helper at that path */
    PSK_EXIT_CRASHED,   /* a signal */
    PSK_EXIT_HUNG,      /* no hello in time, or silent while capturing: killed */
    PSK_EXIT_PROTOCOL,  /* it said things that do not parse: killed */
    PSK_EXIT_UNEXPECTED,/* it left on its own while a capture was alive */
    PSK_EXIT_VERSION,   /* its hello named another protocol than this shell's: killed;
                           exit_value is the protocol it named (ppc_proto.h, lockstep) */
};

/* What changed in one poll, so the screens repaint only that. */
#define PSK_CHANGED_HELLO 0x01u
#define PSK_CHANGED_STATE 0x02u
#define PSK_CHANGED_STATS 0x04u
#define PSK_CHANGED_BIN 0x08u
#define PSK_CHANGED_ERROR 0x10u
#define PSK_CHANGED_EXITED 0x20u
#define PSK_CHANGED_ROWS 0x40u
#define PSK_CHANGED_NOTE 0x80u
#define PSK_CHANGED_PACKET 0x100u /* the inspector's packet arrived whole */
#define PSK_CHANGED_PINS 0x200u
#define PSK_CHANGED_MARKS 0x400u /* where the view's findings are (M7) */
#define PSK_CHANGED_SAVE 0x800u  /* SAVE's progress or outcome (M8) */
#define PSK_CHANGED_DIAG 0x1000u /* the DNS and TCP diagnosis (M11.1) */
#define PSK_CHANGED_NET 0x2000u  /* the network intelligence's totals (M12.1) */
#define PSK_CHANGED_NETLIST 0x4000u /* its devices, servers, leases and events arrived whole */
#define PSK_CHANGED_MARK 0x8000u    /* a mark was set (N1.0) */
#define PSK_CHANGED_EVID 0x10000u   /* a mark's evidence arrived whole (N1.0) */
#define PSK_CHANGED_INTEL 0x20000u  /* a mark's comparisons arrived whole (N1.2, protocol 7) */
#define PSK_CHANGED_MEDIUM 0x40000u /* the capture said what it is: Ethernet-framed or AIR (protocol 8) */
#define PSK_CHANGED_AIR 0x80000u    /* AIR's totals */
#define PSK_CHANGED_AIRLIST 0x100000u /* AIR's access points, stations and channels arrived whole */
#define PSK_CHANGED_REOPEN 0x200000u /* a saved capture was read to its end, and what its record said (R5) */
#define PSK_CHANGED_PORT 0x400000u   /* PORT's totals or its identity (protocol 11) */
#define PSK_CHANGED_PORTLIST 0x800000u /* PORT's lists arrived whole (protocol 11) */
#define PSK_CHANGED_FLOW 0x1000000u     /* FLOW's totals (protocol 12) */
#define PSK_CHANGED_FLOWS 0x2000000u    /* a page of flows arrived whole: the list's or the map's */
#define PSK_CHANGED_FLOWONE 0x4000000u  /* one flow's detail (and series) arrived whole */
#define PSK_CHANGED_FLOWOF 0x8000000u   /* the flow a packet belongs to (flow.of) */
#define PSK_CHANGED_TALKERS 0x10000000u /* the top talkers arrived whole */
#define PSK_CHANGED_SERVICES 0x20000000u /* the services arrived whole */
#define PSK_CHANGED_FLOWANY (PSK_CHANGED_FLOW | PSK_CHANGED_FLOWS | PSK_CHANGED_FLOWONE | PSK_CHANGED_FLOWOF | \
                             PSK_CHANGED_TALKERS | PSK_CHANGED_SERVICES)
#define PSK_CHANGED_VEXPR 0x40000000u   /* the view's expression: vexpr.ok or vexpr.bad (protocol 13) */
#define PSK_CHANGED_EXPORT 0x80000000u  /* an export's count, progress or outcome (xcount, export.*) */
/* RECORDER (protocol 14): past 32 bits, so what changed is a uint64_t. */
#define PSK_CHANGED_REC 0x100000000ull     /* a recording's figures, its end, or what one that was opened is (rec, rec.info) */
#define PSK_CHANGED_RECWIN 0x200000000ull  /* a stretch of a recording was read into the buffer (rec.window) */
#define PSK_CHANGED_HIST 0x400000000ull    /* the timeline's columns arrived whole */
#define PSK_CHANGED_HEVTS 0x800000000ull   /* a page of its events and marks arrived whole */
#define PSK_CHANGED_HFLOWS 0x1000000000ull /* a stretch's busiest flows arrived whole */
#define PSK_CHANGED_LIVE 0x2000000000ull   /* the live stream's account, or how it ended */
#define PSK_CHANGED_REF 0x4000000000ull    /* a reference was looked at, kept, or compared with whole */
#define PSK_CHANGED_HISTANY (PSK_CHANGED_HIST | PSK_CHANGED_HEVTS | PSK_CHANGED_HFLOWS)

/* An export as the app follows it (EVIDENCE OUT, protocol 13): asked, being
 * written, written, or refused (export.fail and its code). */
enum psk_xp { PSK_XP_NONE = 0, PSK_XP_ASKED, PSK_XP_RUN, PSK_XP_DONE, PSK_XP_FAIL };

/* The inspector's packet, as text (M6). */
struct psk_layer {
    int cls;                       /* -1: none */
    char name[PPC_FIELD_NAME];
    char text[PPC_FIELD_TEXT];
};

struct psk_field {
    uint8_t layer;
    char name[PPC_FIELD_NAME];
    char text[PPC_FIELD_TEXT];
    int32_t off;                   /* -1: no bytes */
    uint32_t len;
    char filter[PPC_FILTER_TEXT];  /* "" when it filters nothing */
};

/* A finding of the inspected packet, under one of its layers (M7). */
struct psk_finding {
    uint8_t layer;
    char text[PPC_FIELD_TEXT];
};

struct psk_hex {
    uint32_t off;
    char hex[PPC_HEX_TEXT];
    char ascii[PPC_ASCII_TEXT];
};

struct psk_packet {
    struct ppc_evt_pkt head;
    struct ppc_evt_end src;
    struct ppc_evt_end dst;
    uint32_t nlayers;
    struct psk_layer layer[PSK_LAYERS];
    uint32_t nfields;
    struct psk_field field[PSK_FIELDS];
    uint32_t nhex;
    struct psk_hex hex[PSK_HEX_LINES];
    uint32_t nfindings;
    struct psk_finding finding[PSK_FINDINGS];
    uint32_t ndetails;                    /* M11.1: not faults, said plainly */
    struct psk_finding detail[PSK_DETAILS];
};

/* The network intelligence as the helper last told it (M12.1): the totals
 * from its `net` line, and the lists of one whole answer to `net`. Text and
 * figures only, like the rest of the model. */
struct psk_net_lists {
    uint32_t nhosts;
    struct ppc_evt_net_host host[PPC_NET_WIRE_HOSTS];
    uint32_t nservers;
    struct ppc_evt_net_srv srv[PPC_NET_WIRE_SERVERS];
    uint32_t nleases;
    struct ppc_evt_net_lease lease[PPC_NET_WIRE_LEASES];
    uint32_t nevents;
    struct ppc_evt_net_event evt[PPC_NET_WIRE_EVENTS];
};

/* AIR's lists as the helper last told them (protocol 8): one whole answer
 * to `air`. Stations are pseudonyms (ADR-016 amendment 4, rule 24). */
struct psk_air_lists {
    uint32_t nbss;
    struct ppc_evt_air_bss bss[PPC_AIR_WIRE_BSS];
    uint32_t nsta;
    struct ppc_evt_air_sta sta[PPC_AIR_WIRE_STA];
    uint32_t nch;
    struct ppc_evt_air_ch ch[PPC_AIR_WIRE_CHANS];
    uint32_t facts; /* how many there are; nfact of them told */
    uint32_t nfact;
    struct ppc_evt_air_fact fact[PPC_AIR_WIRE_FACTS];
};

/* PORT's lists as the helper last told them (protocol 11,
 * docs/apps/packetshark/PORT.md §5): one whole answer to `port`, its head
 * and its rows in the helper's order. Text and figures only. */
struct psk_port_lists {
    struct ppc_evt_port_head head;
    uint32_t nnbr;
    struct ppc_evt_port_nbr nbr[PPC_PORT_WIRE_NBRS];
    uint32_t nstp;
    struct ppc_evt_port_stp stp[PPC_PORT_WIRE_STP];
    bool have_dot1x;                    /* an EAPOL frame was seen */
    struct ppc_evt_port_dot1x dot1x;
    uint32_t nvlan;
    struct ppc_evt_port_vlan vlan[PPC_PORT_WIRE_VLANS];
    uint32_t nrtr;
    struct ppc_evt_port_rtr rtr[PPC_PORT_WIRE_RTRS];
    uint32_t npfx;
    struct ppc_evt_port_pfx pfx[PPC_PORT_WIRE_PFX];
    uint32_t nd6;
    struct ppc_evt_port_d6 d6[PPC_PORT_WIRE_D6];
    uint32_t nevt;
    struct ppc_evt_port_event evt[PPC_PORT_WIRE_EVENTS];
};

/* FLOW's lists as the helper last told them (protocol 12,
 * docs/apps/packetshark/FLOW.md §3): one whole page of flows, one flow's
 * detail with its series, the top talkers, the services. Text and figures
 * only, as the rest of the model; each taken whole for the newest request. */
struct psk_flow_page {
    struct ppc_evt_flows_head head;   /* total: rows that match; offset: this page's first */
    uint32_t nrows;
    struct ppc_evt_flow_row row[PPC_FLOW_WIRE_ROWS];
};

struct psk_flow_one {
    struct ppc_evt_flow_detail d;
    uint8_t have_series;              /* bit 0: a to b, bit 1: b to a */
    struct ppc_evt_flow_series series[2];
};

struct psk_flow_talk {
    struct ppc_evt_flows_head head;
    uint32_t n;
    struct ppc_evt_flow_talker t[PPC_FLOW_WIRE_TALKERS];
};

struct psk_flow_svcs {
    struct ppc_evt_flows_head head;
    uint32_t n;
    struct ppc_evt_flow_svc s[PPC_FLOW_WIRE_SVC];
};

/* RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md §5): the timeline
 * as the helper last told it - the columns of one whole answer to `hist`, a
 * page of a stretch's events and marks, its busiest flows. Counts, addresses
 * and times only: no packet is in them. */
struct psk_hist {
    struct ppc_evt_hist_head head;    /* as answered: whole buckets */
    uint32_t n;                       /* columns filled, each at its own index */
    struct ppc_evt_hist_col col[PPC_HIST_COLS];
};

struct psk_hist_evts {
    uint32_t n;
    uint32_t total;                   /* in the stretch, shown or not */
    struct ppc_evt_hist_evt e[PPC_HIST_EVT_PAGE];
};

struct psk_hist_flows {
    uint32_t n;
    uint32_t minutes;                 /* minutes read: the eight busiest of each */
    struct ppc_evt_hist_flow f[PPC_HIST_FLOW_MAX];
};

/* A mark's evidence as the helper last told it (N1.0, docs/apps/
 * PACKETSHARK.md §4d): one whole answer to `evid`. Figures and the helper's
 * own address text only, like the rest of the model. */
struct psk_evidence {
    uint8_t air;                              /* an AIR capture's mark (protocol 8): AIR's groups and words */
    struct ppc_evt_ev_head head;
    struct ppc_evt_ev_win win[2];             /* before the mark, after it */
    uint32_t nobs[2];
    struct ppc_evt_ev_obs obs[2][PPC_EV_KEEP]; /* oldest first */
};

/* SAVE as the app shows it (M8). */
enum psk_save { PSK_SAVE_NONE = 0, PSK_SAVE_RUNNING, PSK_SAVE_DONE, PSK_SAVE_FAILED };

/* COMPARE (protocol 17, ADR-016 amendment 14): what the helper answered. */
enum psk_ref_state { PSK_REF_NONE = 0, PSK_REF_ASKED, PSK_REF_COMING, PSK_REF_DONE, PSK_REF_REFUSED };
#define PSK_REF_NAMES (2u + 4u * PPC_REF_NAMED)
struct psk_ref {
    uint8_t state;             /* of the comparison: enum psk_ref_state */
    uint8_t rows;              /* which came, a bit each */
    uint8_t nitem;
    uint8_t nnamed;
    struct ppc_evt_ref at;     /* what it is with; its code when refused */
    struct ppc_ref_cmp row[PPC_RFR_COUNT];
    struct ppc_ref_named name[PSK_REF_NAMES];
    struct ppc_evt_ref item[PPC_REF_FILES]; /* the places looked at */
    char saved_code[16];
};

struct psk_model {
    /* the helper */
    bool running;
    bool hello;
    char version[32];
    char backend[16];
    enum psk_exit exit;
    int exit_value;           /* exit status, or 128 + signal; for VERSION the helper's protocol */
    bool had_capture;         /* a start was accepted in this helper's life */
    char caps[64];            /* the helper's privilege note, for the docs and the gate */
    bool shed;

    /* the session */
    enum ppc_state state;
    enum ppc_reason reason;
    char iface[PPC_IFACE_MAX];
    uint32_t speed;
    bool clock_set;
    bool have_stats;
    struct ppc_counters c;
    int64_t stats_ms;         /* when the last stats line came */

    /* the graph's bins, by elapsed second (M4 draws them) */
    uint32_t bins[PSK_BINS][PPC_CLASS_COUNT];
    uint32_t bin_held[PSK_BINS];
    /* What the stats lines counted since the one before, by the second they
     * were read in: findings (SIGNALS), and packets the kernel or the
     * interface dropped. Not from a step longer than PSK_STEP_MS (a missed
     * line, a file being replayed): which second it was is not known then. */
    uint32_t bin_found[PSK_BINS];
    uint32_t bin_lost[PSK_BINS];
    uint32_t step_found;      /* counted in a second that has no bin yet */
    uint32_t step_lost;
    uint64_t bin_next;        /* the second after the newest bin */

    /* the last refusal */
    char err_code[16];
    char err_text[PPC_TEXT_MAX];
    int64_t err_ms;

    /* the row cache (M5 fills it); a window answer is taken only for the
     * request asked last, so a late answer to an older one is dropped */
    uint32_t want_req;
    bool rows_open;
    uint32_t row_count;
    uint32_t rows_first_seq;
    uint32_t rows_last_seq;
    uint32_t rows_filter_id;  /* the view the rows belong to */
    uint32_t rows_first_rank; /* rows[i] is at rank rows_first_rank + i */
    uint32_t rows_match;      /* packets in that view */
    uint32_t rows_anchor;     /* the rank the window was anchored at */
    struct ppc_evt_row rows[PSK_ROW_CACHE];

    /* the inspector's packet: filled in pkt_next while its lines arrive,
     * copied to pkt when the last one has (a half packet is never shown);
     * only the answer to the newest request is taken */
    uint32_t want_pkt;
    bool pkt_open;
    bool have_pkt;
    struct psk_packet pkt;
    struct psk_packet pkt_next;

    /* pins: how many the helper holds, and the last change */
    uint32_t pins;
    uint32_t pin_seq;
    bool pin_on;

    /* the rail's marks (M7): the view cut into marks_buckets parts, a bit
     * for each part that holds a finding; only the newest request's answer */
    uint32_t want_marks;
    uint32_t marks_view;
    uint32_t marks_match;
    uint32_t marks_buckets;
    uint64_t marks_mask;

    /* SAVE (M8): the last save of this capture */
    enum psk_save save;
    uint32_t save_packets;
    uint32_t save_total;
    uint64_t save_bytes;
    char save_name[PPC_SAVE_NAME]; /* the file's name once it is whole */
    char save_fail[16];            /* why it failed: nospace, nodir, io, empty, name */
    /* its session record (R1.0, protocol 9): DONE with its name, FAILED
     * with why (nospace, io, toolarge, refs), NONE until SAVE says */
    enum psk_save rec;
    uint64_t rec_bytes;
    char rec_name[PPC_SAVE_NAME];
    char rec_fail[16];

    /* R5: a saved capture reopened - this helper replays it read-only;
     * reopened once it has been read to its end, with what its record said
     * (protocol 10, `reopened`) */
    bool reopening;
    bool reopened;
    struct ppc_evt_reopened ro;

    /* the DNS and TCP diagnosis (M11.1): the helper's last diag line */
    bool have_diag;
    struct ppc_diag d;

    /* the network intelligence (M12.1): the last totals, and the lists of
     * the newest request's answer, filled in net_next while its lines come
     * and copied when the last one has (half an answer is never shown) */
    bool have_net;
    struct ppc_net_totals nt;
    uint32_t want_net;
    bool net_open;
    bool have_net_lists;
    struct psk_net_lists net;
    struct psk_net_lists net_next;

    /* marks and their evidence (N1.0): how many marks this capture has and
     * which are still held, the newest one and when the app heard of it;
     * and the evidence of the newest request's answer, filled in ev_next
     * while its lines come and copied when the last one has */
    uint32_t nmarks;          /* marks set in this capture: the newest id */
    uint32_t first_mark;      /* the oldest still held */
    struct ppc_evt_mark last_mark;
    int64_t last_mark_ms;
    uint32_t want_ev;
    bool ev_open;
    bool have_ev;
    struct psk_evidence ev;

    /* AIR (protocol 8): what the capture is, its totals, and the lists of
     * the newest `air` request's answer (filled in air_next, copied whole) */
    bool air;
    /* MIRROR (protocol 15): a mirror port's traffic, live or read back */
    bool mirror;
    /* LIVE TO WIRESHARK (protocol 16): enum ppc_live_state, and its account */
    uint8_t live;
    uint64_t live_sent;
    uint64_t live_unsent;
    struct psk_ref ref;       /* COMPARE (protocol 17) */
    struct ppc_air_plan plan; /* n 0: a replayed file */
    bool have_air;
    struct ppc_air_totals at;
    uint32_t want_air;
    bool air_open;
    bool have_air_lists;
    struct psk_air_lists airl;
    struct psk_air_lists air_next;
    struct psk_evidence ev_next;
    /* A mark's comparisons (N1.2, protocol 7), by pair (0 before the mark,
     * 1 after it): the newest request's answer, filled in in_next[] and
     * kept whole in insight[] at in.end. */
    uint32_t want_in[2];
    int8_t in_open;          /* the pair being filled, -1 none */
    bool have_in[2];
    struct psk_insight insight[2];
    struct psk_insight in_next;

    /* PORT (protocol 11): the totals the helper sends by itself, the
     * identity it headlines (sent whole whenever it changes, so LIVE's line
     * and the summary need no request), and the lists of the newest `port`
     * request's answer, filled in port_next and copied whole at port.end. The
     * lists name packets: they go with the helper, as the network's do; the
     * totals and the identity stay with the last session's figures. */
    bool have_port;
    struct ppc_port_totals pt;
    bool have_port_id;
    struct ppc_evt_port_id pid;
    int64_t port_id_ms;       /* when the identity last changed */
    uint32_t want_port;
    bool port_open;
    bool have_port_lists;
    struct psk_port_lists port;
    struct psk_port_lists port_next;

    /* FLOW (protocol 12): the totals the helper sends by itself (LIVE's line
     * and the summary need no request), and the answers to `flows` - the
     * list's page and the map's, each by its own request - `flow`, `flowof`,
     * `talkers` and `services`, each filled in its _next and copied whole at
     * its end line for the newest request only. Everything of FLOW names a
     * capture's flows and packets: it all goes with the helper. */
    bool have_flow;
    struct ppc_flow_totals ft;
    uint32_t want_flows;      /* the list's page */
    uint32_t want_fmap;       /* the map's page (every flow, the busiest first) */
    uint8_t flows_open;       /* 0 none, 1 the list's, 2 the map's */
    bool have_flows;
    bool have_fmap;
    struct psk_flow_page flows;
    struct psk_flow_page fmap;
    struct psk_flow_page flows_next;
    uint32_t want_flow;
    bool flow_open;
    bool have_flow_one;
    struct psk_flow_one flow1;
    struct psk_flow_one flow1_next;
    uint32_t want_flowof;
    bool have_flowof;
    struct ppc_evt_flow_of flowof;
    uint32_t want_talk;
    bool talk_open;
    bool have_talk;
    struct psk_flow_talk talk;
    struct psk_flow_talk talk_next;
    uint32_t want_svc;
    bool svc_open;
    bool have_svc;
    struct psk_flow_svcs svc;
    struct psk_flow_svcs svc_next;

    /* EVIDENCE OUT (protocol 13; docs/apps/packetshark/EVIDENCE.md): the
     * answer to the newest `vexpr` (by the view id it named), to the newest
     * `xcount` (its counts, or the code of the export.fail that answered it)
     * and to the newest `export` (its progress, its file or its code). Each
     * is taken for the request asked last only; an answer to it may be
     * replaced by a later one for the same request. All of it goes with the
     * helper. */
    uint32_t want_vexpr;
    bool have_vexpr;
    struct ppc_evt_vexpr vx;
    uint32_t want_xcount;
    bool have_xcount;
    struct ppc_evt_xcount xc;
    char xc_fail[16];         /* "" when the count came; else export.fail's code */
    uint32_t want_export;
    uint8_t xp_phase;         /* enum psk_xp */
    struct ppc_evt_export xp; /* the last export.* line of the newest export */

    /* RECORDER (protocol 14; docs/apps/packetshark/RECORDER.md): the
     * recording this helper makes or has opened (its `rec` line, once a
     * second while it runs), what one that was opened is (rec.info) and the
     * stretch of it in the buffer (rec.window). The figures stay when the
     * helper goes, for the panel that says how it ended: what they count is
     * on the card. */
    bool have_rec;
    struct ppc_evt_rec rc;
    bool have_rinfo;
    struct ppc_evt_rec_info ri;
    bool have_rwin;
    struct ppc_evt_rec_window rw;
    /* The timeline: each answer whole, for the newest request of its kind
     * only. It is of a recording on the card and outlives a helper: the app
     * lets it go when another recording is opened or one is started
     * (psk_model_clear_hist). */
    uint32_t want_hist;
    bool hist_open;
    bool have_hist;
    struct psk_hist hist;
    struct psk_hist hist_next;
    uint32_t want_hevts;
    bool have_hevts;
    struct psk_hist_evts hevts;
    struct psk_hist_evts hevts_next;
    uint32_t hevts_req;       /* the request hevts_next is filled for */
    uint32_t want_hflows;
    bool have_hflows;
    struct psk_hist_flows hflows;
    struct psk_hist_flows hflows_next;
    uint32_t hflows_req;
};

/* Forget the timeline: another recording is opened, or one is started. */
void psk_model_clear_hist(struct psk_model *m);

/* This helper records now (its recording runs, or is closing its last
 * file); it is recording packets (not only closing). */
bool psk_model_rec_alive(const struct psk_model *m);
bool psk_model_recording(const struct psk_model *m);

/* Forget everything of FLOW: a new capture, a helper gone. */
void psk_model_clear_flow(struct psk_model *m);

void psk_model_init(struct psk_model *m);

/* A new helper is starting: the session's figures are kept (they are the
 * LAST SESSION the error panel shows) until its hello. */
void psk_model_helper_started(struct psk_model *m, int64_t now_ms);
void psk_model_helper_stopped(struct psk_model *m, enum psk_exit why, int value, int64_t now_ms);

/* Apply one parsed line. Returns PSK_CHANGED_* bits. */
uint64_t psk_model_apply(struct psk_model *m, const struct ppc_evt *e, int64_t now_ms);

/* Forget the rows and the inspected packet (a new capture, a helper gone). */
void psk_model_clear_packets(struct psk_model *m);

/* The session is in a state where its packets are in the helper. */
bool psk_model_has_packets(const struct psk_model *m);

/* "CRASHED (SIG 11)", "NOT RESPONDING", "HELPER MISSING", ... upper case.
 * VERSION says what each side speaks and what to do: "HELPER PROTOCOL 9 ·
 * THIS SHELL NEEDS 10 · INSTALL THEM TOGETHER"; PSK_EXIT_TEXT_MAX holds any. */
#define PSK_EXIT_TEXT_MAX 96
const char *psk_exit_text(enum psk_exit e, int value, char *buf, size_t buflen);

/* Figures as the screens print them, all upper case and ASCII:
 *   count    48 417            (groups of three, a space between)
 *   bytes    980 B, 12.4 KB, 31.4 MB, 2.1 GB
 *   bits     0 BIT/S, 812 KBIT/S, 3.4 MBIT/S
 *   elapsed  00:07, 04:13, 1:02:03 */
const char *psk_fmt_count(uint64_t n, char *buf, size_t buflen);
const char *psk_fmt_bytes(uint64_t n, char *buf, size_t buflen);
const char *psk_fmt_bits(uint64_t bps, char *buf, size_t buflen);
const char *psk_fmt_elapsed(uint64_t ms, char *buf, size_t buflen);
/* A capture-filter preset as the setup screen and the evidence name it:
 * "EVERYTHING", "IP AND ARP", "DNS AND DHCP", "NOT MY SSH". */
const char *psk_cfilter_label(enum ppc_cfilter f);

/* ---- the graph and the protocol distribution (M4, DS §59.2, §59.5) -------- */

#define PSK_GRAPH_SECONDS 60
#define PSK_GRAPH_BAND 208 /* px above the baseline */

/* Column height on the fixed logarithmic ladder: round(4 + 50 * log10 n),
 * capped at PSK_GRAPH_BAND; 0 for none. 1 -> 4, 10 -> 54, 100 -> 104,
 * 1,000 -> 154, 10,000 -> 204. */
int32_t psk_graph_height_of(uint64_t n);

/* The class's identity hue (DS §59.2: TCP 6, UDP 5, DNS 4, DHCP 1, ARP 2,
 * ICMP 7, IPv6 3), or -1 for OTHER, which is drawn in text_secondary. */
int psk_class_hue(unsigned cls);
/* "TCP", "UDP", "DNS", "DHCP", "ARP", "ICMP", "IPV6", "OTHER". */
const char *psk_class_word(unsigned cls);
/* The class words of AIR captures (BEACON, PROBE, MGMT, CTRL, DATA,
 * ENCRYPTED, LEAVE, OTHER) from the `medium` line on, Ethernet's before and
 * after it: one legend at a time, the capture's (protocol 8). */
void psk_class_legend(bool air);
bool psk_class_legend_air(void);

/* The last PSK_GRAPH_SECONDS bins, oldest first: per-class counts, held
 * counts, whether the second was watched at all (a second before the capture
 * started was not), and the absolute second of the newest column. */
struct psk_graph_window {
    uint32_t cls[PSK_GRAPH_SECONDS][PPC_CLASS_COUNT];
    uint32_t held[PSK_GRAPH_SECONDS];
    uint32_t found[PSK_GRAPH_SECONDS]; /* findings counted in it (bin_found) */
    uint32_t lost[PSK_GRAPH_SECONDS];  /* packets dropped in it (bin_lost) */
    uint8_t watched[PSK_GRAPH_SECONDS];
    int64_t newest;     /* -1 before the first second has been binned */
};

void psk_model_graph(const struct psk_model *m, struct psk_graph_window *w);

/* The readout of one second (DS §59.5): "03:55 · 6 885 PKT · TCP 99%", or
 * "03:56 · HELD · 1 204 PASSED" for a held second. sec < 0: the newest. */
const char *psk_model_readout(const struct psk_model *m, int64_t sec, char *buf, size_t buflen);

/* Packets per second of a class in the newest complete second, and its share
 * of the session in tenths of a percent (from the stats line's totals). */
uint32_t psk_model_class_rate(const struct psk_model *m, unsigned cls);
uint32_t psk_model_class_share_permille(const struct psk_model *m, unsigned cls);

/* ---- the list and the inspector (M5, M6) ------------------------------------- */

/* A row's time and gap as the list prints them: "04:11.902114" (minutes
 * past 99 grow the field) and "+0.210447". */
const char *psk_fmt_rel(uint64_t us, char *buf, size_t buflen);
const char *psk_fmt_gap(uint64_t us, char *buf, size_t buflen);
/* The direction glyph of a row: up for out, down for in, a dot for
 * broadcast and multicast (UTF-8). */
const char *psk_dir_glyph(const char *dir);

/* The word of a finding by its bit's index (PPC_SIG_*): "RETRANS",
 * "TCP RST", "DNS FAIL", "UNREACH", "NO ANSWER", "NO DNS REPLY"; and the
 * plural a filter is named by: "RETRANSMISSIONS", "RESETS", "DNS FAILURES",
 * "UNREACHABLES", "UNANSWERED SYNS", "UNANSWERED DNS QUERIES". */
const char *psk_signal_word(unsigned index);
const char *psk_signal_plural(unsigned index);

/* ---- the DNS and TCP diagnosis (M11.1, docs/apps/PACKETSHARK.md §4b) --------- */

/* How a line of the diagnosis reads: nothing found to look at, worth
 * knowing, or worth a look (status_ok, text_secondary, status_warn with `!`;
 * DS §59.2); or nothing observed at all, which is no verdict either way and
 * is never drawn as health (neutral, "NOT SEEN"; audit 2026-12-17, M10). */
enum psk_sev { PSK_SEV_OK = 0, PSK_SEV_NOTE, PSK_SEV_WARN, PSK_SEV_NONE };
/* A severity's word on a badge: "NO FINDINGS", "NOTE", "! CHECK" or
 * "NOT SEEN" (M10: never "OK", which reads as health). */
const char *psk_sev_word(unsigned sev);
/* Where a line leads: nowhere, the packets it counts, the packet it names,
 * the packets of a class and a host (M12.1). */
enum psk_go { PSK_GO_NONE = 0, PSK_GO_LIST, PSK_GO_OPEN, PSK_GO_HOST, PSK_GO_FLOWS /* FLOWS, by host (protocol 12) */,
              PSK_GO_EXPORT /* the EXPORT sheet, the sheet's scope set (EVIDENCE OUT) */ };
enum psk_diag_kind { PSK_DIAG_DNS = 0, PSK_DIAG_TCP, PSK_DIAG_KINDS };
/* M12.1: what else the same sheet shows (psk_net.h). LIVE's own two lines
 * stay the two above; these are reached from the network overview. */
enum {
    PSK_DIAG_DHCP = PSK_DIAG_KINDS,
    PSK_DIAG_ARP,
    PSK_DIAG_NET,     /* the overview's summary: a line, no sheet of its own */
    PSK_DIAG_FINDING, /* one event and its evidence */
    PSK_DIAG_DEVICE,  /* one device and what names it (R4) */
    PSK_DIAG_PORT,    /* PORT: a tile, an event or a neighbour, and its evidence (psk_port.h) */
    PSK_DIAG_ALL
};

struct psk_diag_line {
    uint8_t sev;       /* enum psk_sev */
    uint8_t go;        /* enum psk_go */
    uint8_t signals;   /* PSK_GO_LIST: the findings to show (PPC_SIG_*), or 0 */
    uint8_t diag;      /* PSK_GO_LIST: the diagnosis to show (enum ppc_diag_code), or 0 */
    uint8_t tag;       /* PORT: what kind of statement it is (enum psk_port_tag, psk_port.h); 0 none */
    uint32_t seq;      /* PSK_GO_OPEN: the packet */
    uint8_t classes;   /* PSK_GO_HOST: the classes to show (a mask), */
    char host[PPC_HOST_TEXT]; /* and the host, "" for any (M12.1) */
    char text[64];     /* "2 NAME NOT FOUND (NXDOMAIN)", upper case */
    char why[288];     /* the explanation, a sentence or two */
};

/* The line on LIVE: "12 ANSWERED · AVG 23 MS · 2 FAILED". Returns its
 * severity (enum psk_sev). */
unsigned psk_diag_summary(const struct psk_model *m, unsigned kind, char *buf, size_t buflen);
/* The diagnosis sheet's lines, the summary first; how many. */
unsigned psk_diag_lines(const struct psk_model *m, unsigned kind, struct psk_diag_line *out, unsigned max);
/* How far the diagnosis can be trusted: what it rests on, what passed
 * unseen, what the tables had to forget. */
const char *psk_diag_confidence(const struct psk_model *m, unsigned kind, char *buf, size_t buflen);
/* A diagnosis's plural, as a filter is named by: "REFUSED CONNECTIONS". */
const char *psk_diag_plural(unsigned diag);
/* A duration in microseconds: "0.4 MS", "23 MS", "1.2 S". */
const char *psk_fmt_ms(uint64_t us, char *buf, size_t buflen);
/* Why a save failed, as a sentence in upper case. */
const char *psk_save_fail_text(const char *code);

/* A filter token from a field ("host:ADDR", "port:N", "class:N") applied to
 * a view's parts. Returns 0, or -1 for a token it does not know. */
int psk_filter_token(const char *token, uint8_t *classes, char *host, size_t hostlen, uint16_t *port);

#endif
