/*
 * PacketShark RECORDER in words (docs/apps/packetshark/RECORDER.md §6;
 * ADR-016 amendment 10; DS §59.17): every word, figure
 * and choice of the recording's screens, from the model and the folder's
 * listing alone.
 *
 *   - the setup's row and its sheet: the duration, the storage, WHEN FULL,
 *     how long that storage lasts, what it holds and where it goes - all of
 *     it readable before START (rule 58);
 *   - the RECORDING panel on LIVE while it runs and once it has ended, and
 *     why it ended;
 *   - the timeline: what stretch a zoom shows, the moment a finger chose,
 *     what was counted then, the events and marks, the busiest flows, and
 *     whether its packets can be opened;
 *   - a recording's row, sheet and DELETE in CAPTURES, and what the screens
 *     say of a stretch opened from one.
 *
 * Three states of any moment, never mixed and always by word (rule 66):
 * KEPT, SUMMARY ONLY, NOT RECORDED (and PARTLY, where a stretch has
 * more than one). What was counted is said as counted, the busiest flows as
 * the eight busiest of each minute, an estimate as an estimate with what it
 * rests on. No verdict: nothing is missing, at fault or scored.
 *
 * Times are the device's own, in its time zone, when the recording knows
 * when it started, and how far into it otherwise.
 *
 * Pure C over the model, no LVGL, no allocation, no file
 * (tests/psk_rec_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_REC_H
#define PSK_REC_H

#include "psk_model.h"
#include "psk_saves.h"
#include "psk_summary.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PSK_REC_LINE 200
#define PSK_REC_TEXT 480

/* ---- what a recording is asked for (setup) ------------------------------------------------- */

#define PSK_REC_DURS 4    /* 1 H, 4 H, 8 H, 24 H */
#define PSK_REC_BUDGETS 6 /* 100 MB to 4 GB */
#define PSK_REC_DUR_FIRST 2    /* 8 H: a night */
#define PSK_REC_BUDGET_FIRST 3 /* 1 GB, or the largest that fits */

/* Of a budget, set aside for everything but the packets (ppc_rec.h
 * PPC_REC_JOURNAL_MAX; the test holds the two equal). */
#define PSK_REC_JOURNAL (16ull * 1024u * 1024u)
/* What a packet takes in a recording's files, for the estimate: its headers
 * as HEADERS keeps them and pcapng's block around them. A round figure, and
 * the screen says it: the writer's bench had 124 and the synthetic source's
 * night 112 on the build host (RECORDER.md §7). */
#define PSK_REC_PKT_BYTES 130u
/* The packets memory holds, so the most a stretch opens at once (ppc_rec.h
 * PPC_REC_SEG_PACKETS; the test holds the two equal). */
#define PSK_REC_MEMORY 65536u

/* The choice on setup: for the next START alone (rule 58), never kept. */
struct psk_rec_setup {
    bool on;
    uint8_t dur;    /* an index of the durations */
    uint8_t budget; /* an index of the budgets */
    uint8_t roll;   /* enum ppc_rec_full: KEEP THE NEWEST first */
};
/* OFF, 8 H, 1 GB, KEEP THE NEWEST. */
void psk_rec_setup_init(struct psk_rec_setup *r);
uint32_t psk_rec_dur_s(unsigned i);
const char *psk_rec_dur_word(unsigned i);      /* "8 H" */
/* A budget in the MiB the helper is asked for, chosen so that its bytes are
 * the round figure the chip says, to half a percent: sizes on these screens
 * are in thousands, as psk_fmt_bytes writes them. */
uint32_t psk_rec_budget_mib(unsigned i);
const char *psk_rec_budget_word(unsigned i);   /* "1 GB" */
/* Bytes of a budget in the chips' words when they are one of them ("1 GB"),
 * else as a size ("1.3 GB"). */
const char *psk_rec_budget_text(uint64_t bytes, char *buf, size_t buflen);
const char *psk_rec_full_word(unsigned roll);  /* "KEEP THE NEWEST", "STOP" */
const char *psk_rec_full_sub(unsigned roll);

/* The budgets offered (a bit each): those the card has room for beside the
 * reserve that is always left free, at most the five largest. All of them
 * when the free space is not known. 0: there is no room for any. */
unsigned psk_rec_budgets(uint64_t free_bytes, bool known);
/* The budget brought to one that is offered: the same, else the largest
 * below it, else the smallest there is. */
void psk_rec_fit(struct psk_rec_setup *r, uint64_t free_bytes, bool known);

/* How long a budget lasts at so many packets a second, in seconds. */
uint64_t psk_rec_lasts_s(uint32_t budget_mib, uint32_t pps);
/* The packet rates the sheet says it for, and their lines: "1 000 PKT/S" and
 * "ALL 8 H FIT", "THE NEWEST 2 H 6 MIN" (KEEP THE NEWEST) or
 * "FULL AFTER 2 H 6 MIN" (STOP). */
#define PSK_REC_RATES 3
uint32_t psk_rec_rate(unsigned i);
void psk_rec_lasts_line(const struct psk_rec_setup *r, unsigned i, char *rate, size_t rn, char *lasts, size_t ln);
/* "AN ESTIMATE: 130 BYTES A PACKET, HEADERS ONLY". */
const char *psk_rec_lasts_note(char *buf, size_t buflen);

/* A length in words: "45 S", "12 MIN", "2 H 6 MIN", "8 H". */
const char *psk_rec_span(uint64_t s, char *buf, size_t buflen);

/* The setup row's value: "OFF", "8 H · 1 GB", "NOT FOR AIR". */
const char *psk_rec_row(const struct psk_rec_setup *r, bool air, char *buf, size_t buflen);
/* START's word: "START CAPTURE", "START RECORDING". */
const char *psk_rec_start_word(const struct psk_rec_setup *r, bool air);
/* Setup's PRIVACY panel for a START that records: how long, how much, what
 * happens when that is full, what it holds, where it goes and who can read
 * it (rule 58), in sentences. */
const char *psk_rec_privacy(const struct psk_rec_setup *r, char *buf, size_t buflen);

/* The sheet. "ENDS AT 06:15 TOMORROW, OR WHEN YOU STOP IT"; by its length
 * while the clock is not set. */
const char *psk_rec_until(const struct psk_rec_setup *r, int64_t now, char *buf, size_t buflen);
/* "3.4 GB FREE ON THE CARD · 67 MB ALWAYS LEFT FREE"; why there is no
 * room for a recording, with *warn set. */
const char *psk_rec_room(uint64_t free_bytes, bool known, bool *warn, char *buf, size_t buflen);
/* "2 RECORDINGS TAKE 1.2 GB NOW"; "NO RECORDING ON THE CARD YET". */
const char *psk_rec_taken(const struct psk_files_totals *t, char *buf, size_t buflen);
/* WHAT IT HOLDS, WHERE and WHILE IT RUNS: how many lines, warn[i] as
 * psk_xout.h's. full: stored bytes is FULL now. */
unsigned psk_rec_holds(bool full, char lines[][PSK_REC_LINE], bool *warn, unsigned max);
unsigned psk_rec_where(char lines[][PSK_REC_LINE], unsigned max);
unsigned psk_rec_runs(char lines[][PSK_REC_LINE], unsigned max);

const char *psk_rec_word(unsigned w);
enum {
    PSK_REC_W_ROW = 0,    /* "Record to the card": setup's row and the sheet's title */
    PSK_REC_W_DURATION,   /* "DURATION" */
    PSK_REC_W_STORAGE,    /* "STORAGE" */
    PSK_REC_W_FULL,       /* "WHEN FULL" */
    PSK_REC_W_LASTS,      /* "HOW LONG IT LASTS" */
    PSK_REC_W_HOLDS,      /* "WHAT IT HOLDS" */
    PSK_REC_W_WHERE,      /* "WHERE" */
    PSK_REC_W_RUNS,       /* "WHILE IT RUNS" */
    PSK_REC_W_KEEP_OFF,   /* "KEEP OFF": the sheet's way out when it is off */
    PSK_REC_W_TURN_OFF,   /* "TURN OFF" */
    PSK_REC_W_TURN_ON,    /* "TURN ON" */
    PSK_REC_W_DONE,       /* "DONE" */
    PSK_REC_W_PANEL,      /* "RECORDING": LIVE's panel */
    PSK_REC_W_TIMELINE,   /* "TIMELINE" */
    PSK_REC_W_PAGE,       /* "Timeline": the face's title */
    PSK_REC_W_BACK,       /* "BACK" */
    PSK_REC_W_TRAFFIC,    /* "TRAFFIC · BIT/S" */
    PSK_REC_W_THEN,       /* "WHAT HAPPENED THEN" */
    PSK_REC_W_EVENTS,     /* "EVENTS AND MARKS" */
    PSK_REC_W_FLOWS,      /* "BUSIEST FLOWS THEN" */
    PSK_REC_W_OPEN,       /* "OPEN THESE PACKETS" */
    PSK_REC_W_OPENING,    /* "OPENING" */
    PSK_REC_W_LIMITS,     /* "WHAT THIS CAN AND CANNOT TELL" */
    PSK_REC_W_OPEN_TL,    /* "OPEN TIMELINE" */
    PSK_REC_W_CHIP,       /* "RECORDING": the state's chip */
    PSK_REC_W_AIR_OFF,    /* setup's banner when AIR is chosen over a recording */
    PSK_REC_W_RECORDED,   /* "RECORDED": the state's chip over a stretch that was opened, */
    PSK_REC_W_READING,    /* "READING": and while it is read */
    PSK_REC_WORDS
};

/* ---- while it runs, and how it ended -------------------------------------------------------- */

/* Why a recording ended: "ENDED BY YOU", "ENDED AFTER ITS 8 H", "ENDED: THE
 * LINK WENT"; "" while it runs. Its severity (enum psk_sev): a warning where
 * it ended before it was asked to. */
const char *psk_rec_end_text(const struct ppc_evt_rec *r, char *buf, size_t buflen);
unsigned psk_rec_end_sev(unsigned why);

/* LIVE's RECORDING panel. */
#define PSK_REC_PANEL_LINES 5
struct psk_rec_panel {
    char hero[24];       /* "1:12:33" */
    char hero_cap[32];   /* "OF 8 H", "RECORDED" */
    char size[24];       /* "312 MB" */
    char size_cap[32];   /* "OF 1 GB", "KEPT" */
    uint16_t permille;   /* of its duration */
    unsigned n;
    char line[PSK_REC_PANEL_LINES][PSK_REC_LINE];
    bool warn[PSK_REC_PANEL_LINES];
    char go[PSK_REC_LINE]; /* under TIMELINE: what it shows */
    bool ended;
};
void psk_rec_panel(const struct psk_model *m, struct psk_rec_panel *p);
/* Under LIVE's panels, what leaving does: a recording's words. */
const char *psk_rec_later(const struct psk_model *m);
/* The error panel's sentence when the helper went while it recorded. */
const char *psk_rec_error_text(void);
/* What is said when the screen comes back on after the owner put it out over
 * a recording (ADR-016 amendment 10, rule 64): that it runs and for how
 * long, or that it ended meanwhile and why. */
void psk_rec_awake(const struct psk_model *m, char *title, size_t tn, char *body, size_t bn);
/* The header's hint: "RECORDING · ETH0" (the interface in upper case), HOLD
 * said with it; "" when this helper records nothing now. */
const char *psk_rec_hint(const struct psk_model *m, const char *iface, char *buf, size_t buflen);

/* A confirmation where a recording is at stake: its title, its sentence and
 * its button. */
enum psk_rec_ask {
    PSK_REC_ASK_LEAVE = 0, /* Back while it runs, or with it in memory */
    PSK_REC_ASK_CLOSE,     /* CLOSE or NEW CAPTURE after it ended */
    PSK_REC_ASK_TURN,      /* TURN NOW while it runs */
    PSK_REC_ASK_OPEN,      /* a stretch opened over what is in memory */
    PSK_REC_ASKS
};
const char *psk_rec_ask_title(unsigned ask, const struct psk_model *m);
const char *psk_rec_ask_text(unsigned ask, const struct psk_model *m, char *buf, size_t buflen);
const char *psk_rec_ask_go(unsigned ask);

/* Why a recording could not be started or opened, from the helper's error
 * code, as setup's banner says it; NULL for a code that is not one of its
 * own. */
const char *psk_rec_refusal(const char *code, bool opening);

/* ---- the timeline --------------------------------------------------------------------------- */

#define PSK_REC_BUCKET_MS 10000u /* a bucket of the history (the journal's PPC_RJ_BUCKET_MS; held by the test) */
#define PSK_REC_SEL_MS 60000u    /* the least a finger chooses: a minute */
/* The buckets a history holds at most, and the mark of a column that repeats
 * one (ppc_hist.h PPC_HIST_BUCKETS, ppc_proto.h PPC_HCF_REPEAT): no view asks
 * for more, so a column is the whole buckets it was asked as. */
#define PSK_REC_BUCKETS 8646u

/* A stretch on the screen: the whole length, two hours, twenty minutes. Each
 * column is a whole number of buckets. */
enum psk_rec_zoom { PSK_RZ_WHOLE = 0, PSK_RZ_HOURS, PSK_RZ_MINUTES, PSK_RZOOMS };
struct psk_rec_view {
    uint32_t from_ms;
    uint32_t to_ms;   /* from + cols * col_ms: may reach past the recording's end */
    uint32_t cols;
    uint32_t col_ms;
    uint8_t zoom;
};
const char *psk_rec_zoom_word(unsigned zoom); /* "WHOLE", "2 H", "20 MIN" */
/* The zooms a recording of this length has (a bit each): WHOLE always, and
 * those that show clearly less than it. */
unsigned psk_rec_zooms(uint32_t dur_ms);
/* The view at a zoom around a moment, held inside the recording. */
void psk_rec_view_at(uint32_t dur_ms, unsigned zoom, uint32_t at_ms, struct psk_rec_view *v);
/* The same view moved so that a moment is in it, by half its length. */
void psk_rec_view_to(uint32_t dur_ms, uint32_t at_ms, struct psk_rec_view *v);

/* The stretch a moment chooses in a view: its column, or the minute around
 * it where a column is shorter; never past the bucket the recording ends
 * in. */
void psk_rec_sel(const struct psk_rec_view *v, uint32_t dur_ms, uint32_t at_ms, uint32_t *from_ms, uint32_t *to_ms);
/* The moment a step either side of it (a column), held inside the length. */
uint32_t psk_rec_step(const struct psk_rec_view *v, uint32_t dur_ms, uint32_t at_ms, int dir);
/* Where the cursor stands when a timeline opens: the newest mark's column,
 * else the newest warning's, else the end. */
uint32_t psk_rec_first_at(const struct psk_hist *h);
/* Where a closer look at a stretch is taken: its first warning, else its
 * first mark, else its first event; else the moment as it was. */
uint32_t psk_rec_anchor(const struct psk_hist_evts *v, uint32_t from_ms, uint32_t to_ms, uint32_t at_ms);
/* The nearest column with an event or a mark outside a stretch: its moment,
 * UINT32_MAX none. */
uint32_t psk_rec_near(const struct psk_hist *h, uint32_t from_ms, uint32_t to_ms);

/* A column's height for a rate, by its logarithm: 3 px at 1 kbit/s and
 * under, the band's whole height at 1 Gbit/s; 0 for none. Fixed, never
 * rescaled, as LIVE's graph (DS §59.5). */
int32_t psk_rec_height(uint64_t bps, int32_t band);
/* Where a running recording is now: the start of the ten seconds it is
 * counting, which the history answers as KEPT with counts of 0 until they are
 * full; UINT32_MAX for one that has ended. Never drawn as silence. */
#define PSK_REC_NO_NOW UINT32_MAX
uint32_t psk_rec_now(const struct psk_model *m);
/* How much of a column was counted, ms: what its figures are of (a whole
 * bucket's where the column is shorter); 0: nothing yet, it is now. */
uint32_t psk_rec_col_len(const struct psk_hist *h, uint32_t now, uint32_t i);
/* Its average rate over that, in bits a second. */
uint64_t psk_rec_col_bps(const struct psk_hist *h, uint32_t now, uint32_t i);

/* What was counted in a stretch: its columns added up, a bucket that several
 * of them repeat once, its states brought together as the history brings
 * them (of what came: all on the card KEPT, some PARTLY, none SUMMARY
 * ONLY). */
struct psk_rec_sum {
    uint64_t frames;
    uint64_t bytes;
    uint64_t cls[PPC_CLASS_COUNT];
    uint32_t peak_bps;
    uint64_t lost;
    uint64_t unwritten;
    uint32_t events;
    uint32_t marks;
    uint32_t warns;
    uint8_t state;   /* enum ppc_hist_state */
    uint8_t flags;   /* PPC_RJB_* of its columns together */
    unsigned cols;   /* columns read; 0: the stretch is not in what is here */
    bool now;        /* it holds the ten seconds still being counted */
    bool uncounted;  /* packets of it are on the card and no count of them: the journal was cut before it */
    bool tens;       /* its columns are finer than what is counted: the figures are of whole ten seconds */
};
void psk_rec_add_up(const struct psk_hist *h, uint32_t now, uint32_t from_ms, uint32_t to_ms, struct psk_rec_sum *s);

/* "KEPT", "PARTLY", "SUMMARY ONLY", "NOT RECORDED", the words of the CSV
 * tables (ppc_export_state_word; the test holds them equal); and what that
 * means. */
const char *psk_rec_state_word(unsigned state);
const char *psk_rec_state_text(unsigned state);

/* When the recording started, seconds since 1970: as it says itself
 * (rec.info), else as its name does; 0 not known. */
int64_t psk_rec_start_wall(const struct psk_model *m, const char *name);
/* A moment as the screen says it: "03:12" or "03:12:40" (sec), and how far
 * into it while the clock is not known ("4:57:00"). */
const char *psk_rec_clock(int64_t start_wall, uint32_t at_ms, bool sec, char *buf, size_t buflen);
/* A stretch: "03:12 TO 03:16", with its seconds where it has any. */
const char *psk_rec_stretch(int64_t start_wall, uint32_t from_ms, uint32_t to_ms, char *buf, size_t buflen);
/* Under it: "TODAY · 4:57:00 INTO IT", "16 DEC 2026 · ...". */
const char *psk_rec_into(int64_t start_wall, uint32_t from_ms, int64_t now, char *buf, size_t buflen);
/* The day a moment is on: "TODAY", "YESTERDAY", "14 DEC 2026". */
const char *psk_rec_day(int64_t at, int64_t now, char *buf, size_t buflen);

/* The axis: times at round steps of the clock (or of the length), at most
 * max, as far apart as room (in columns) asks. */
#define PSK_REC_TICKS 9
struct psk_rec_tick {
    uint32_t at_ms;
    char text[12];
};
unsigned psk_rec_ticks(const struct psk_rec_view *v, int64_t start_wall, unsigned max, struct psk_rec_tick *out);

/* Under the title: which recording, how long, whether it still runs or how
 * it ended. */
const char *psk_rec_tl_head(const struct psk_model *m, const char *name, int64_t now, char *buf, size_t buflen);
/* What a person should know before reading it: an interruption and what it
 * cost, losses that could not be counted, files that are not there, events
 * there was no room for. warn[i] as psk_xout.h's. */
unsigned psk_rec_tl_notes(const struct psk_model *m, char lines[][PSK_REC_LINE], bool *warn, unsigned max);

/* WHAT HAPPENED THEN: the state, the figures, the losses. */
unsigned psk_rec_then(const struct psk_rec_sum *s, char lines[][PSK_REC_LINE], bool *warn, unsigned max);

/* Whether OPEN THESE PACKETS can be tapped, and why not or what it does. */
enum psk_rec_open {
    PSK_RO_CAN = 0,
    PSK_RO_RUNS,     /* its recording runs: memory is the capture's */
    PSK_RO_CLOSING,  /* its last file is being closed */
    PSK_RO_SUMMARY,
    PSK_RO_NOTHING,  /* not recorded, or no packet in it */
    PSK_RO_WAIT      /* not read yet, or a stretch is being opened */
};
unsigned psk_rec_open_state(const struct psk_model *m, const struct psk_rec_sum *s, bool opening);
const char *psk_rec_open_note(unsigned open, const struct psk_rec_sum *s, char *buf, size_t buflen);

/* A line of the events and marks: when, what, and the rest of it. */
struct psk_rec_evt {
    char when[16];
    char head[56];   /* "02:12:40 · ! CHECK · KEPT", "· NOTE · SUMMARY ONLY", "· MARK · ...", "· THE RECORDING" */
    char title[96];
    char sub[PSK_REC_LINE];
    uint8_t sev;     /* enum psk_sev */
    uint8_t cls;     /* 0 an event, 1 a mark, 2 a note of the recording itself */
};
void psk_rec_evt_line(const struct ppc_evt_hist_evt *e, int64_t start_wall, struct psk_rec_evt *out);
/* Where an event's line leads: nowhere, its packet in memory (the capture
 * that records still holds it), or the stretch around it on the card. why
 * (may be NULL) gets why it leads nowhere, "" otherwise. */
enum psk_rec_way { PSK_RW_NONE = 0, PSK_RW_MEMORY, PSK_RW_CARD };
unsigned psk_rec_evt_way(const struct psk_model *m, const struct ppc_evt_hist_evt *e, bool session, const char **why);
/* The stretch opened for an event's packet: up to a minute either side, less
 * where so many packets would not fit in memory. */
void psk_rec_evt_stretch(const struct ppc_evt_hist_evt *e, uint64_t frames, uint32_t len_ms, uint32_t *from_ms,
                         uint32_t *to_ms);
/* Under OPEN THESE PACKETS while a stretch is read: "12 400 PACKETS READ". */
const char *psk_rec_reading(uint64_t packets, char *buf, size_t buflen);
/* Over the list: "NONE IN THIS STRETCH", "1 TO 8 OF 14", ""; and the way to
 * the nearest: "THE NEAREST IS AT 03:12". */
/* counted: the events of the stretch's columns, which also count those the
 * list has no room for. */
const char *psk_rec_evts_head(const struct psk_model *m, uint32_t first, unsigned rows, uint32_t counted, char *buf,
                              size_t buflen);
const char *psk_rec_near_text(int64_t start_wall, uint32_t at_ms, char *buf, size_t buflen);

/* The busiest flows are of whole minutes, so they are asked from the start of
 * the minute a stretch begins in: those of every minute it touches. */
uint32_t psk_rec_flows_from(uint32_t from_ms);
/* A flow's two lines: "192.0.2.10 ⇄ 198.51.100.7 · HTTPS" and "1.2 MB · 840
 * PACKETS · IN 4 OF 4 MIN" (the minutes only where there are several);
 * and what the list is ("THE EIGHT BUSIEST OF EACH MINUTE, ADDED UP ...",
 * "THE EIGHT BUSIEST IN THIS MINUTE ..."), or that there is none. */
void psk_rec_flow_lines(const struct ppc_evt_hist_flow *f, uint32_t minutes, char *l1, size_t n1, char *l2, size_t n2);
unsigned psk_rec_flow_class(const struct ppc_evt_hist_flow *f);
const char *psk_rec_flows_note(const struct psk_model *m, uint32_t to_ms, char *buf, size_t buflen);
/* WHAT THIS CAN AND CANNOT TELL. */
const char *psk_rec_limits(char *buf, size_t buflen);
/* The chart's marks in words, for its legend. */
enum {
    PSK_RL_KEPT = 0,
    PSK_RL_PARTLY,
    PSK_RL_SUMMARY,
    PSK_RL_NOT,
    PSK_RL_NOW,      /* the ten seconds being counted */
    PSK_RL_PEAK,
    PSK_RL_MARK,
    PSK_RL_WARN,
    PSK_RL_EVENT,
    PSK_RL_LOST,
    PSK_RLEGENDS
};
const char *psk_rec_legend_word(unsigned l);
/* Which of them a view holds (a bit each); its states of rule 66 always when the
 * recording has more than one. */
unsigned psk_rec_legend(const struct psk_hist *h, uint32_t now);

/* ---- a stretch opened ----------------------------------------------------------------------- */

/* The header: "RECORDED · 03:12 TO 03:16"; LIVE's banner: which recording,
 * which minutes, and where memory was full (then *warn). */
const char *psk_rec_window_hint(const struct psk_model *m, char *buf, size_t buflen);
/* The minutes alone, beside the state's chip: "03:12 TO 03:16"; "" while it
 * is read. */
const char *psk_rec_window_minutes(const struct psk_model *m, char *buf, size_t buflen);
const char *psk_rec_window_banner(const struct psk_model *m, int64_t now, bool asked_seq, bool *warn, char *buf,
                                  size_t buflen);
/* The summary of a stretch: psk_summary()'s lines, with what the recording
 * says where a saved capture's record would. */
void psk_rec_window_summary(const struct psk_model *m, struct psk_sum *o);
/* The session summary's RECORD line after a recording. */
const char *psk_rec_sum_record(const struct psk_model *m, char *buf, size_t buflen);

/* ---- CAPTURES ------------------------------------------------------------------------------- */

/* A recording's row and sheet: "RECORDING · ABOUT 6 H 12 MIN · 812 MB · 84
 * FILES" (the length only where the folder tells it); what OPEN TIMELINE shows and how its files open elsewhere. */
const char *psk_rec_file_what(const struct psk_file *f, char *buf, size_t buflen);
const char *psk_rec_file_title(void);
const char *psk_rec_file_opens(void);
/* Why OPEN TIMELINE or DELETE cannot be tapped now (enum psk_xo_open_state);
 * running: it is the one being written. */
const char *psk_rec_file_note(unsigned state, bool running);
const char *psk_rec_delete_title(void);
const char *psk_rec_delete_text(const struct psk_file *f, char *buf, size_t buflen);
/* What became of a DELETE (enum psk_rec_del): "" when it is gone. */
const char *psk_rec_deleted(unsigned del, const char *name, const char *foreign, char *buf, size_t buflen);

#endif
