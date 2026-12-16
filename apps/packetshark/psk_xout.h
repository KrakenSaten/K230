/*
 * PacketShark EVIDENCE OUT in words (docs/apps/packetshark/EVIDENCE.md §2 to
 * §4; ADR-016 amendment 9; DS §59.16): everything the
 * CAPTURES workspace, the EXPORT sheet, the ways to it from the other pages
 * and the filter sheet's EXPRESSION say, from the model and the folder's
 * listing alone.
 *
 * What an export is, in this order: WHAT it holds (the scope in words, the
 * filter it is made with), AS what (PCAPNG, PCAP, CSV or REPORT, and for a
 * CSV which table), WHAT IT HOLDS (the helper's count before it is made:
 * packets in scope, how many keep their bytes and go in the file, how many
 * are summary only and are not in it, how many expired and are gone, an
 * estimated size), PRIVACY (what the file can contain: HEADERS or FULL, no
 * DNS name and no identity in CSV and REPORT, AIR's stations by pseudonym)
 * and WHERE (Captures on this device; nothing is sent; it leaves only by SSH
 * or the card). Nothing missing is reconstructed or claimed: a packet whose
 * bytes left the buffer is said to be summary only, one that is gone to be
 * expired, and a filter the export cannot carry is said, in the warning
 * tone with `!` and words.
 *
 * Every scope is a spec (struct ppc_export_spec) the helper makes the file
 * from: the shell sends it and the helper writes; it never writes a file.
 *
 * Pure C over the model, no LVGL, no allocation, no file
 * (tests/psk_xout_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_XOUT_H
#define PSK_XOUT_H

#include "psk_model.h"
#include "psk_saves.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PSK_XO_HEAD 64
#define PSK_XO_TEXT 576 /* the longest is the packet list's filter: its flow, its chips and its expression */
#define PSK_XO_LINE 160
#define PSK_XO_TERM 48   /* a quick term: "host 2001:db8::1", "port 53" */
#define PSK_XO_TERMS 8
#define PSK_XO_SCOPES 3  /* an entry's own, PINNED beside SHOWN, the whole capture */

/* ---- where an export is asked from ----------------------------------------------------------- */

enum psk_xo_from {
    PSK_XO_SUMMARY = 0, /* the summary after STOP: the whole capture */
    PSK_XO_PACKETS,     /* PACKETS: the packets shown (PINNED when pins exist) */
    PSK_XO_FLOW,        /* a flow's sheet */
    PSK_XO_DEVICE,      /* a NETWORK device's sheet */
    PSK_XO_FINDING,     /* a finding's sheet, or a TO CHECK item's */
    PSK_XO_PORT,        /* PORT: a report or PORT's table */
    PSK_XO_MARK,        /* a mark's evidence: the two minutes around it */
    PSK_XO_CAPTURES,    /* a capture's sheet in CAPTURES: the whole of it */
    PSK_XO_FROMS
};

/* An entry's words: "EXPORT…" and what it would export ("THIS FLOW'S
 * PACKETS, BOTH WAYS, AS A FILE"). Each page has one such control where it
 * already has its actions, and only for a stopped or reopened capture:
 * while capturing it is not offered, as SAVE is not (ADR-016 amendment 9,
 * rule 53). */
const char *psk_xo_entry_title(void);
const char *psk_xo_entry_sub(unsigned from);
/* Whether an export can be asked for now: a capture on the screen that has
 * stopped (not being saved) or a reopened one read to its end. */
bool psk_xo_available(const struct psk_model *m, bool present, bool reopened);

/* ---- a scope ------------------------------------------------------------------------------- */

struct psk_xo_scope {
    struct ppc_export_spec spec;   /* scope, id, from_ms, to_ms, arg, expr (the sheet sets format, table) */
    char chip[24];                 /* its word on the sheet's switch: "SHOWN", "FLOW 9", "WHOLE CAPTURE" */
    char head[PSK_XO_HEAD];        /* "PACKETS SHOWN", "FLOW 9", "DEVICE 192.0.2.7" */
    char detail[PSK_XO_TEXT];      /* "tcp and host 192.0.2.7"; "" for none */
    char warn[PSK_XO_TEXT];        /* what the scope cannot carry, without its "! "; "" for none */
    bool ok;                       /* it can be asked for */
};

/* The view as PACKETS has it. */
struct psk_xo_view {
    uint32_t id;       /* the view's name between the app and the helper; 0: none was asked for */
    bool filtered;     /* a chip, a flow or an expression holds packets back */
    const char *words; /* the chips and the flow in PACKETS' own words */
    const char *expr;  /* the display filter's canonical expression, "" none */
};

/* The whole capture; file is a reopened capture's name, or NULL. */
void psk_xo_scope_all(struct psk_xo_scope *s, const char *file);
/* The packets PACKETS shows: the view by its id, which the helper exports by
 * the very filter the list is made with - every chip, the flow and the
 * expression - or refuses ("view") when the list is another by then. Never
 * a retelling that could hold more than is shown. Nothing filtered: the
 * whole capture, which is what is shown. */
void psk_xo_scope_shown(struct psk_xo_scope *s, const struct psk_xo_view *v);
void psk_xo_scope_pinned(struct psk_xo_scope *s, uint32_t pins);
/* One flow, both ways: "FLOW 9", "192.0.2.7:51514 ⇄ 198.51.100.4:443 · TCP". */
void psk_xo_scope_flow(struct psk_xo_scope *s, const struct ppc_evt_flow_row *r);
/* A device by its address, or by its MAC when it has none. */
void psk_xo_scope_device(struct psk_xo_scope *s, const char *ip, const char *mac);
/* A finding, by the spec the helper reads ("net:<kind>:<seq>",
 * "port:<kind>:<seq>", "sig:<index>") and its title and evidence. */
void psk_xo_scope_finding(struct psk_xo_scope *s, const char *arg, const char *title, const char *sub);
const char *psk_xo_finding_net(const struct ppc_evt_net_event *e, char *buf, size_t buflen);
const char *psk_xo_finding_port(const struct ppc_evt_port_event *e, char *buf, size_t buflen);
const char *psk_xo_finding_sig(unsigned index, char *buf, size_t buflen);
/* The two minutes around a mark: a minute either side of it. */
void psk_xo_scope_mark(struct psk_xo_scope *s, uint32_t id, uint64_t at_ms);

/* ---- the EXPORT sheet ---------------------------------------------------------------------- */

struct psk_xo_sheet {
    uint8_t from;       /* enum psk_xo_from */
    uint8_t nscopes;    /* the switch's choices: the entry's own first, the whole capture last */
    uint8_t pick;
    struct psk_xo_scope scopes[PSK_XO_SCOPES];
    uint8_t format;     /* enum ppc_export_format */
    uint8_t table;      /* enum ppc_export_table */
    bool air;           /* an AIR capture's */
    bool rec;           /* RECORDER: a recording is open, its history exports too */
    uint8_t keep;       /* enum ppc_keep, or PPC_REOPEN_KEEP_UNKNOWN */
};

/* The sheet as an entry opens it: its scope, PINNED beside SHOWN when pins
 * exist, the whole capture last; PCAPNG (REPORT from PORT) and the table
 * the entry names. */
void psk_xo_open(struct psk_xo_sheet *x, unsigned from, const struct psk_xo_scope *entry, uint32_t pins, bool air,
                 unsigned keep, const char *file);
/* RECORDER: a recording is open in the helper (one this session made, or a
 * stretch of a stored one), so its HISTORY and its EVENTS are offered beside
 * the capture's own tables. They are the whole recording's, whatever is in
 * memory. After psk_xo_open(). */
void psk_xo_recording(struct psk_xo_sheet *x, bool open);
/* The scope chosen now; a CSV or a REPORT describes the whole capture, so
 * psk_xo_spec() asks for that whatever is chosen. */
const struct psk_xo_scope *psk_xo_scope_now(const struct psk_xo_sheet *x);
/* The formats and the tables offered (bit masks of their enums), and the
 * choices that change the question (each a new count). */
unsigned psk_xo_formats(const struct psk_xo_sheet *x);
unsigned psk_xo_tables(const struct psk_xo_sheet *x);
void psk_xo_pick(struct psk_xo_sheet *x, unsigned pick);
void psk_xo_format(struct psk_xo_sheet *x, unsigned format);
void psk_xo_table(struct psk_xo_sheet *x, unsigned table);
/* What the helper is asked: the chosen scope's spec with the format and the
 * table; a CSV or a REPORT, the whole capture's. false when it cannot be. */
bool psk_xo_spec(const struct psk_xo_sheet *x, struct ppc_export_spec *out);
/* A session summary: CSV or REPORT. */
bool psk_xo_summary_format(unsigned format);

/* The words, top to bottom. Each fills its lines and returns how many;
 * warn[i] marks a line in the warning tone (it starts with "! "). */
/* WHAT: the head and the detail of the scope asked for, and a note when a
 * CSV or a REPORT describes more than the entry's scope. */
void psk_xo_what(const struct psk_xo_sheet *x, char *head, size_t hn, char *detail, size_t dn, char *note, size_t nn);
/* What the chosen scope cannot carry, without its "! ": "" when nothing (a
 * CSV or a REPORT describes the whole capture, so nothing then). */
const char *psk_xo_warn(const struct psk_xo_sheet *x);
const char *psk_xo_format_word(unsigned format);    /* "PCAPNG", "PCAP", "CSV", "REPORT" */
const char *psk_xo_format_sub(unsigned format);     /* what it is and where it opens */
const char *psk_xo_table_word(unsigned table);      /* "FLOWS", "TALKERS", "DEVICES", "FINDINGS", "PORT" */
const char *psk_xo_table_sub(unsigned table);
/* WHAT IT HOLDS, from the newest xcount answer (or that it is being
 * counted, or why it was not). */
unsigned psk_xo_holds(const struct psk_xo_sheet *x, const struct psk_model *m, char lines[][PSK_XO_LINE], bool *warn,
                      unsigned max);
/* Whether EXPORT can be tapped: the scope can be asked for, the count did
 * not say there is nothing to write, and no export is being made. */
bool psk_xo_can_export(const struct psk_xo_sheet *x, const struct psk_model *m);
unsigned psk_xo_privacy(const struct psk_xo_sheet *x, char lines[][PSK_XO_LINE], bool *warn, unsigned max);
unsigned psk_xo_where(char lines[][PSK_XO_LINE], unsigned max);
/* The export being made, made or refused: its lines (warn as above) and
 * whether CAPTURES is offered under them (once it is written). */
unsigned psk_xo_outcome(const struct psk_model *m, char lines[][PSK_XO_LINE], bool *warn, unsigned max, bool *to_captures);
/* export.fail's codes (nospace io empty toolarge state badscope) in words. */
const char *psk_xo_fail_text(const char *code);
/* Headings and buttons of the sheet. */
const char *psk_xo_word(unsigned w);
enum {
    PSK_XO_W_TITLE = 0,   /* "Export" */
    PSK_XO_W_WHAT,        /* "WHAT" */
    PSK_XO_W_AS,          /* "AS" */
    PSK_XO_W_TABLE,       /* "TABLE" */
    PSK_XO_W_HOLDS,       /* "WHAT IT HOLDS" */
    PSK_XO_W_PRIVACY,     /* "PRIVACY" */
    PSK_XO_W_WHERE,       /* "WHERE" */
    PSK_XO_W_EXPORT,      /* "EXPORT" */
    PSK_XO_W_EXPORTING,   /* "EXPORTING" */
    PSK_XO_W_CLOSE,       /* "CLOSE" */
    PSK_XO_W_CANCEL,      /* "CANCEL" */
    PSK_XO_W_CAPTURES,    /* "CAPTURES" */
    PSK_XO_W_TO_CAPTURES, /* "OPEN CAPTURES" */
    PSK_XO_W_OPEN,        /* "OPEN" */
    PSK_XO_W_DELETE,      /* "DELETE" */
    PSK_XO_W_BACK,        /* "BACK" */
    PSK_XO_W_PAGE,        /* "Captures": the page's title */
    PSK_XO_W_GO,          /* "EXPORT": a sheet line's way on */
    PSK_XO_WORDS
};
/* A button's own words where the page gives it one line: "EXPORT THESE 2
 * MINUTES…" on a mark's page. */
const char *psk_xo_entry_button(unsigned from);
/* Under the list: where the files are and who can read them. */
const char *psk_xo_files_note(void);

/* ---- CAPTURES ------------------------------------------------------------------------------ */

/* "3 CAPTURES · 1 RECORDING · 2 EXPORTS · 41.2 MB"; "NOTHING SAVED OR
 * EXPORTED YET". A recording's own words are psk_rec.h's. */
const char *psk_xo_files_head(const struct psk_files_totals *t, char *buf, size_t buflen);
/* "34.2 GB FREE ON THIS DEVICE"; "" when the folder is not there yet. */
const char *psk_xo_files_free(const struct psk_files_totals *t, char *buf, size_t buflen);
/* The setup panel's value: "NONE", "3 · 41.2 MB" (captures and exports). */
const char *psk_xo_files_count(const struct psk_files_totals *t, char *buf, size_t buflen);
/* The switch's words: "ALL", "CAPTURES", "EXPORTS", "RECORDINGS"; whether
 * it is offered (more than one kind is in the folder), and whether a kind
 * has a chip on it (it is there). */
const char *psk_xo_show_word(unsigned show);
bool psk_xo_show_offered(const struct psk_files_totals *t);
bool psk_xo_show_has(unsigned show, const struct psk_files_totals *t);
/* What a list shows when it has nothing, and what more there is. */
const char *psk_xo_files_empty(unsigned show, const struct psk_files_totals *t, char *buf, size_t buflen);
const char *psk_xo_files_more(unsigned show, const struct psk_files_totals *t, int listed, char *buf, size_t buflen);
/* A row: when (a human date and time, in the device's time zone),
 * "TODAY · 15:30", "YESTERDAY · 09:12", "14 DEC 2026 · 09:12", or "CLOCK
 * NOT SET WHEN IT WAS WRITTEN"; and what: "CAPTURE · PCAPNG · 1.2 MB · WITH
 * ITS RECORD", "EXPORT · FLOW · CSV · 12 KB". */
const char *psk_xo_file_when(int64_t mtime, int64_t now, char *buf, size_t buflen);
const char *psk_xo_file_what(const struct psk_file *f, char *buf, size_t buflen);
/* Its sheet: the title ("Capture", "Export"), where it opens and how it
 * leaves the device. */
const char *psk_xo_file_title(const struct psk_file *f);
const char *psk_xo_file_opens(const struct psk_file *f);
const char *psk_xo_file_leaves(void);
/* A capture's OPEN and EXPORT… when another capture is in memory, or this
 * one is open already: why they cannot, or what they do. */
enum psk_xo_open_state { PSK_XO_OPEN_CAN = 0, PSK_XO_OPEN_IS_OPEN, PSK_XO_OPEN_BUSY };
const char *psk_xo_file_open_note(unsigned state);
/* DELETE's question: a capture goes with its record, an export alone. */
const char *psk_xo_delete_text(const struct psk_file *f, char *buf, size_t buflen);
const char *psk_xo_delete_title(const struct psk_file *f);
/* SAVE's two formats (protocol 13, `save [pcapng|pcap]`): what each keeps
 * and who reads it. */
const char *psk_xo_save_sub(unsigned format);
/* The summary's two ways on: EXPORT… and CAPTURES. */
const char *psk_xo_sum_captures_sub(void);

/* ---- the display filter in words (EVIDENCE.md §2) ----------------------------------------- */

/* The filter bar's words: the chips', then the expression's canonical text. */
const char *psk_xo_list_words(const char *chips, const char *expr, char *buf, size_t buflen);
/* vexpr.bad in words, its place marked: "UNKNOWN WORD AT CHARACTER 10 ·
 * hots". The caret goes to pos (a byte of the expression). */
const char *psk_xo_vexpr_bad(const char *why, uint32_t pos, const char *expr, char *buf, size_t buflen);
/* vexpr.ok: "SHOWN IN PACKETS · tcp and port 53"; cleared: "NO EXPRESSION". */
const char *psk_xo_vexpr_ok(const char *canonical, char *buf, size_t buflen);
/* The words an expression knows, on one help line. */
const char *psk_xo_expr_help(void);
/* Terms from the context, each a whole term: INSPECT's packet ("host A",
 * "port 53", "vlan 20", "dns"), the flow it is in or the list is held to
 * ("flow 9"). How many. */
unsigned psk_xo_terms(const struct psk_model *m, uint32_t flow, char out[][PSK_XO_TERM], unsigned max);
/* A term appended to what the field holds: "tcp" + "port 53" is "tcp and
 * port 53". */
const char *psk_xo_append(const char *field, const char *term, char *buf, size_t buflen);
/* The three filters, told apart: the capture filter chosen at START (the
 * preset in force), the display filter (what PACKETS shows), and an export
 * of the packets shown (it uses the display filter). keys and values. */
unsigned psk_xo_filters(const char *cfilter, bool air, bool reopened, const char *display, char keys[][32],
                        char values[][PSK_XO_LINE], unsigned max);
const char *psk_xo_expr_word(unsigned w);
enum {
    PSK_XO_E_HEAD = 0, /* "EXPRESSION" */
    PSK_XO_E_HINT,     /* the field's placeholder */
    PSK_XO_E_APPLY,    /* "APPLY" */
    PSK_XO_E_CLEAR,    /* "CLEAR" */
    PSK_XO_E_TERMS,    /* "ADD A TERM" */
    PSK_XO_E_FILTERS,  /* "THREE FILTERS" */
    PSK_XO_E_CHECKING, /* "CHECKING…" */
    PSK_XO_E_UNSENT,   /* a text the line cannot carry: "BAD CHARACTER" */
    PSK_XO_E_WORDS
};

#endif
