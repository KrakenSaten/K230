/*
 * pocketpcap exports (EVIDENCE OUT, docs/apps/packetshark/EVIDENCE.md §3;
 * ADR-016 amendment 9): what a stopped or reopened capture holds,
 * as a file a person asked for.
 *
 *   PCAPNG   the scope's packets whose bytes the buffer still holds, through
 *            ppc_pcapng: the section says the scope, the mode, what the file
 *            leaves out and where losses are and are not counted; each
 *            packet carries SAVE's comments (gaps, marks, findings) and, on
 *            the packets a FINDING or FLOW scope names, the evidence it is
 *   PCAP     the same packets, classic, through ppc_pcapfile, no comments
 *   CSV      one table (enum ppc_export_table), RFC 4180, a header row, a
 *            few leading lines that start with "# " (see below)
 *   REPORT   one standalone HTML file: inline CSS, no script, no external
 *            resource, every text escaped
 *
 * Scopes resolve to a compiled expression (ppc_expr.h) or, for a finding
 * of the network or of PORT, to the packets its evidence names:
 *   ALL      every packet held
 *   SHOWN    xs.expr (the display filter), compiled here
 *   FLOW     `flow <xs.id>`: a flow the table holds
 *   DEVICE   `host <xs.arg>`, or `mac <xs.arg>`
 *   TIME     `time <from>-<to>`, xs.from_ms .. xs.to_ms since the first packet
 *   PINNED   `pinned`
 *   FINDING  xs.arg: "sig:<i>" (i 0..5, PPC_SIG_* by bit index, or the
 *            expression's name: retrans rst dnsfail unreach synunanswered
 *            dnsnoreply) is `finding <name>`; "net:<kind>:<seq>" is the
 *            network event of that kind (enum ppc_net_kind, a number) whose
 *            evidence is packet <seq>, the one the NETWORK page names
 *            (EVIDENCE · PACKET #<seq>); "port:<kind>:<seq>" the PORT event
 *            (enum ppc_port_kind) whose latest packet is <seq>, and the
 *            earlier packet it is weighed against
 * Anything else, a flow or an event the tables do not hold, or a scope the
 * capture cannot have (FLOW without FLOW, a finding in AIR) is BADSCOPE.
 *
 * Tables are the analyses' rows. ALL (and SHOWN without an expression)
 * writes each table whole. Any other scope keeps the rows the scope's
 * packets still held touch: the flows they belong to, those flows' ends
 * (talkers) and services, the devices that sent or received them, the
 * findings and PORT rows whose evidence is one of them; a FLOW scope always
 * keeps its flow, a FINDING scope its finding. Packets that left the buffer
 * are not checked, and the file says so.
 *
 * HISTORY and EVENTS (RECORDER, protocol 14) are a recording's and not the
 * buffer's: the whole of it, whatever stretch of it is open, from what its
 * journal says (ppc_hist.h). Scope ALL only; without a history, or with
 * another scope, BADSCOPE. Their times count from START.
 *
 * Privacy, the session record's rules (ADR-016 amendment 5, rules 30-35;
 * amendment 7, rule 44), whatever the format:
 *   - no DNS name (a flow's or a talker's name is never read), no DHCP host
 *     name, no EAP identity, no free text from a packet in a table, a
 *     report or a comment; a PORT neighbour's names only when it advertises
 *     an infrastructure capability or the capture kept FULL;
 *   - AIR stations by their pseudonym (an entry not in a pseudonym's form is
 *     withheld and counted); network names as the capture file has them:
 *     the session's pseudonym under HEADERS, the name under FULL;
 *   - a packet file holds only what the store held, under HEADERS each
 *     network name pseudonymised as SAVE does.
 *
 * The CSV's leading "# " lines say the scope, the mode, the limits, the
 * kinds (ADVERTISED, SEEN, INFERRED) and the privacy rules before the
 * header row. RFC 4180 has no comments: a strict reader must skip lines
 * that start with "# " (Python: filter them before csv.reader); pandas
 * reads the file with comment='#', and a spreadsheet shows them as rows
 * above the table. No field holds '#'. Records end with CRLF (RFC 4180).
 *
 * Bounded and allocation-free: the engine's tables and buffers are in
 * struct ppc_export (the helper keeps one, static); begin resolves and
 * counts; each step writes at most `budget` packets or rows; finish writes
 * the end; abort forgets. It writes only to the descriptor it is given (a
 * part file the helper made); it opens, renames and syncs nothing, and
 * reads no clock (times come from the capture's own timebase).
 * Helper only (tests/ppc_export_test.c, tests/pos_capture_export_test.sh).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_EXPORT_H
#define PPC_EXPORT_H

#include "ppc_air.h"
#include "ppc_evid.h"
#include "ppc_expr.h"
#include "ppc_flow.h"
#include "ppc_hist.h"
#include "ppc_net.h"
#include "ppc_pcapng.h"
#include "ppc_port.h"
#include "ppc_proto.h"
#include "ppc_signals.h"
#include "ppc_stats.h"
#include "ppc_store.h"
#include "ppc_view.h"

#include <stddef.h>
#include <stdint.h>

/* No export is larger: the store's bytes and every summary's overhead fit
 * well under it; an estimate past it is refused (TOOLARGE). */
#define PPC_EXPORT_MAX_BYTES (64ull * 1024u * 1024u)
/* The free-space floor's margin above the estimate (as SAVE's). */
#define PPC_EXPORT_MARGIN (4u * 1024u * 1024u)
/* Rows the REPORT lists of each list, at most (the record's bounds). */
#define PPC_EXPORT_REPORT_FLOWS 32u
#define PPC_EXPORT_REPORT_TALKERS 16u
#define PPC_EXPORT_REPORT_DEVICES 64u
#define PPC_EXPORT_SIG_REFS 4u   /* packets named for each per-packet finding */
#define PPC_EXPORT_FLOW_PAGE 64u
#define PPC_EXPORT_OUT_BUF (16u * 1024u)
#define PPC_EXPORT_LINE 512u
#define PPC_EXPORT_SCOPE_TEXT 160u
#define PPC_EXPORT_DEVS (PPC_AIR_BSS + PPC_AIR_STA) /* more than PPC_NET_HOSTS */

/* Why an export is refused or failed: the export.fail codes. */
enum ppc_export_err {
    PPC_XE_OK = 0,
    PPC_XE_BADSCOPE,  /* a scope that does not parse or that the capture cannot have */
    PPC_XE_EMPTY,     /* nothing to write: no packet (or no row) of the scope */
    PPC_XE_TOOLARGE,  /* past PPC_EXPORT_MAX_BYTES */
    PPC_XE_IO,        /* a write failed */
    PPC_XE_NOSPACE,   /* the disk is full */
    PPC_XE_VIEW,      /* SHOWN: the view the spec names is not the one the helper shows */
};
/* "badscope", "empty", "toolarge", "io", "nospace"; "" for OK. */
const char *ppc_export_err_code(unsigned e);

/* What the export reads: the helper's tables, read only, as they stand
 * when the capture has stopped. NULL tables did not run. */
/* What the capture was, when the packets are a reopened saved capture or a
 * recording opened again (audit 2026-12-17, H2): taken from its session
 * record or journal, never from the replay that read it. Each figure that
 * the record does not give is marked unknown and written as "not known";
 * nothing is filled in by default. */
#define PPC_XO_UNKNOWN 0xffu
struct ppc_export_orig {
    uint8_t known;          /* 1: a record or journal was read; 0: nothing is known of how it was made */
    uint8_t recording;      /* 1: a recording's journal (RECORDER), 0: a saved capture's record */
    uint8_t keep;           /* enum ppc_keep, or PPC_XO_UNKNOWN */
    uint8_t cfilter;        /* enum ppc_cfilter, or PPC_XO_UNKNOWN */
    uint8_t live;           /* 1 an interface, 0 a replay or the generator, or PPC_XO_UNKNOWN */
    uint8_t promisc;        /* 0, 1 or PPC_XO_UNKNOWN */
    uint8_t losses_known;   /* 0, 1 or PPC_XO_UNKNOWN */
    uint8_t have_duration;
    char iface[PPC_IFACE_MAX]; /* a plain name, or "" */
    uint64_t start_wall_s;  /* 0: not known, or the clock was not set */
    uint64_t stop_wall_s;
    uint64_t duration_ms;
    uint64_t kernel_dropped;
    uint64_t interface_dropped;
    uint64_t frames_seen;   /* what its interface or source gave while it was captured */
    uint64_t counted_only;  /* frames counted, not stored, while it was captured */
    uint64_t held;
    uint8_t have_counts;    /* the five above are the record's */
};

struct ppc_export_view {
    const struct ppc_store *store;
    const struct ppc_stats *st;
    const struct ppc_timebase *tb;
    const struct ppc_signals *sig;
    const struct ppc_net *net;
    const struct ppc_port *port;
    const struct ppc_flow *flow;
    const struct ppc_evid *ev;       /* the marks */
    const struct ppc_air *airt;      /* AIR: the pseudonym key and the tables */
    unsigned keep;                   /* enum ppc_keep: how the packets were stored. Of a reopened capture that is
                                      * how its file was read, and orig says what it kept: an export follows orig,
                                      * and HEADERS where orig does not say (audit H1) */
    int air;                         /* radiotap 802.11 (link type 127) */
    const char *iface;               /* what the person chose; written only when plain */
    int live;                        /* a live interface (else a replay or the generator) */
    int wireless;                    /* a live Wi-Fi interface in managed mode */
    int promisc;
    unsigned cfilter;                /* enum ppc_cfilter the source applied */
    int losses_known;                /* the last reading of the drop counters succeeded */
    uint32_t lead_ms;                /* the first packet, ms since START (marks are on START's clock) */
    uint64_t start_wall_s;           /* 0: the clock was not set */
    uint64_t stop_wall_s;
    uint64_t duration_ms;
    const char *source;              /* the saved or reopened capture's name; NULL or "": not saved */
    int reopened;
    const char *version;             /* the helper's ("0.6.0") */
    const struct ppc_view *view;     /* the packet list: SHOWN is what it shows; NULL none */
    const struct ppc_hist *hist;     /* RECORDER: the recording's history (HISTORY, EVENTS); NULL none */
    /* Audit H2. Set by the caller; the engine reads no clock. */
    const struct ppc_export_orig *orig; /* how a reopened capture was made; NULL: this capture is its own */
    uint64_t opened_wall_s;          /* when it was reopened (orig set); 0 not known */
    uint64_t export_wall_s;          /* when this export was asked for; 0 the clock is not set */
};

/* What a scope holds (xcount). */
struct ppc_export_counts {
    uint32_t packets;      /* in the scope and held: summary or bytes */
    uint32_t whole;        /* of them, with their bytes: what a packet file holds */
    uint32_t summary_only; /* of them, whose bytes left the buffer (or never were stored) */
    uint32_t expired;      /* a FINDING's named packets gone from the store; 0 for other scopes */
    uint32_t rows;         /* CSV: the table's rows in the scope; REPORT: its rows; 0 for packet files */
    uint64_t bytes;        /* the file's size, at most (an upper bound) */
};

/* Where the bytes go: a descriptor the caller made (not owned), what has
 * been written to it, and the errno of the first write that failed. */
struct ppc_export_out {
    int fd;
    uint64_t bytes;
    int err;
};

/* The engine. Opaque but fixed-size: one lives in the helper. */
struct ppc_export {
    /* the question and the capture */
    struct ppc_export_spec xs;
    const struct ppc_export_view *v;
    /* the scope, resolved */
    uint8_t all;                     /* every packet: no expression, no named set */
    uint8_t none;                    /* no packet: a TIME that ends before the first packet */
    uint8_t byview;                  /* SHOWN: shown decides, as the list's own matcher does */
    struct ppc_filter shown;         /* the view's filter when it began: every chip, the flow and the expression */
    struct ppc_expr expr;
    struct ppc_expr_ctx ctx;
    uint32_t named[2];               /* FINDING of the network or PORT: its packets (0: none) */
    uint8_t nnamed;
    uint8_t sig_bit;                 /* FINDING sig: the bit index; 0xff none */
    uint8_t ev_src;                  /* FINDING: 1 network, 2 PORT, 3 per packet */
    uint8_t ev_kind;
    struct ppc_pin pin[PPC_PINS];    /* the pins when it began, their records and bytes, by seq */
    uint8_t npin;
    uint8_t nold;                    /* PINNED, and SHOWN with PINNED: of them, those that left the store (the first
                                      * nold): in the scope all the same, as the list shows them */
    char words[PPC_EXPORT_SCOPE_TEXT];   /* "FLOW 9: one conversation, both ways" */
    char canon[PPC_EXPR_TEXT];       /* the canonical expression, "" none */
    char chips[PPC_VIEW_FTEXT];     /* SHOWN: the view's criteria in words, "" none */
    char evid[96];                   /* "evidence · FLOW 9", "evidence · NETWORK ..." */
    struct ppc_export_counts cnt;
    /* rows touched by the scope's packets (tables of a scope that is not ALL) */
    uint32_t fset[2u * PPC_FLOW_MAX]; /* flow ids, open addressing, 0 empty */
    uint32_t nfset;
    /* devices: Ethernet the network's hosts by slot; AIR the access points
     * (0 ..) then the stations (PPC_AIR_BSS ..) */
    uint8_t dev_in[PPC_EXPORT_DEVS];
    uint16_t dev_sorted[PPC_EXPORT_DEVS]; /* by address while scanning, then in the table's order */
    uint32_t ndev;
    uint32_t nap;                    /* AIR: of them, access points (listed first) */
    uint32_t withheld;               /* AIR: station entries not in a pseudonym's form, never written */
    uint32_t sig_n[PPC_SIGNAL_COUNT];
    uint32_t sig_ref[PPC_SIGNAL_COUNT][PPC_EXPORT_SIG_REFS];
    uint8_t sig_nref[PPC_SIGNAL_COUNT];
    uint32_t nobytes;                /* of the scope's summary-only packets, those that never had bytes stored */
    const struct ppc_net_event *nevs[PPC_NET_EVENTS];
    uint32_t nnev;                   /* the network's events, in its order */
    uint32_t npev;                   /* PORT's events */
    /* the work */
    struct ppc_export_out out;
    int phase;
    int part;                        /* a report section's place */
    uint8_t sect_open;
    uint32_t sect_rows;              /* rows the open section wrote */
    uint32_t next;                   /* the next packet (a place in the pass, not a seq) or row */
    uint32_t last;
    uint32_t done;                   /* packets or rows written */
    uint32_t total;
    uint32_t omitted;                /* packets of the scope not in the file */
    uint8_t err;                     /* enum ppc_export_err once failed */
    uint8_t html;                    /* the report: cells are HTML */
    uint16_t col;                    /* the CSV row's next column */
    uint64_t rec_wall_ns;            /* HISTORY, EVENTS: the recording's START on the wall; 0 not set */
    uint32_t hev_at;                 /* EVENTS: hev holds hev_n of them from this one */
    uint32_t hev_n;
    /* pcapng's comments */
    uint32_t gap;                    /* packets of the scope since the last written one whose bytes are gone */
    uint32_t gap_empty;              /* ... that had no bytes stored at all */
    uint32_t nmarks;
    uint32_t mark_id[PPC_EV_MARKS];
    uint32_t mark_ms[PPC_EV_MARKS];
    uint32_t mark_seq[PPC_EV_MARKS];
    uint64_t last_ns;
    struct ppc_evt_flow_detail fdet; /* FLOW: its evidence packets */
    /* tables */
    struct ppc_evt_flow_row rows[PPC_EXPORT_FLOW_PAGE];
    uint32_t nrows;
    uint32_t rowi;
    struct ppc_evt_flow_talker tk[PPC_FLOW_HOSTS];
    uint32_t ntk;
    uint8_t tk_in[PPC_FLOW_HOSTS];
    uint16_t tk_sorted[PPC_FLOW_HOSTS];
    struct ppc_evt_flow_svc svc[PPC_SVC_COUNT];
    uint32_t nsvc;
    uint64_t svc_bytes;
    struct ppc_evt_hist_evt hev[PPC_HIST_EVT_PAGE];
    /* buffers */
    uint8_t blk[PPC_PCAPNG_BLOCK_MAX];
    uint8_t pkt[65536];
    char obuf[PPC_EXPORT_OUT_BUF];
    uint32_t olen;
    char line[PPC_EXPORT_LINE];
};

/* What a scope holds, without writing: resolves xs into x (which it uses as
 * scratch; not while an export runs in it) and counts. PPC_XE_OK with *c,
 * or PPC_XE_BADSCOPE. One pass over the store, and for a table of a scope
 * that is not ALL, the flows its packets belong to. */
int ppc_export_count(struct ppc_export *x, const struct ppc_export_view *v, const struct ppc_export_spec *xs,
                     struct ppc_export_counts *c);

/* Begin an export into fd: resolve, count, and refuse what cannot be
 * written (BADSCOPE, EMPTY, TOOLARGE) before a byte is. x->cnt holds the
 * counts (its bytes the estimate the caller's free-space floor uses),
 * x->total what the steps will write. v must stay valid until it ends.
 * fd may be -1, so the caller can check the floor and make its file once
 * the export is known to be writable: ppc_export_output() gives it then,
 * before the first step. */
int ppc_export_begin(struct ppc_export *x, const struct ppc_export_view *v, const struct ppc_export_spec *xs, int fd);
void ppc_export_output(struct ppc_export *x, int fd);
/* Write at most budget packets or rows (a scan of the store counts a
 * packet as one): 1 while there is more, 0 when the body is written, -1 on
 * a failed write (x->err IO or NOSPACE, x->out.err its errno). */
int ppc_export_step(struct ppc_export *x, uint32_t budget);
/* The end (pcapng's statistics, the report's last section), every byte
 * handed to the descriptor: 0, or -1 as step. Syncing and naming the file
 * are the caller's. */
int ppc_export_finish(struct ppc_export *x);
/* Forget an export: nothing more is written (the caller removes its part). */
void ppc_export_abort(struct ppc_export *x);

/* The file's extension without the dot ("pcapng", "pcap", "csv", "html"). */
const char *ppc_export_ext(unsigned format);
/* A scope's word in a file name ("all", "shown", "flow" ...). */
const char *ppc_export_scope_name(unsigned scope);
/* The screens' title of an event: source 0 the network's (enum
 * ppc_net_kind), 1 PORT's (enum ppc_port_kind); "?" past the end. */
const char *ppc_export_event_title(unsigned source, unsigned kind);
/* EVENTS' words of a recording's own notes (enum ppc_rj_note), and the state
 * of a moment (enum ppc_hist_state): "KEPT", "PARTLY", "SUMMARY ONLY", "NOT
 * RECORDED"; "?" past the end. */
const char *ppc_export_note_title(unsigned note);
const char *ppc_export_state_word(unsigned state);

#endif
