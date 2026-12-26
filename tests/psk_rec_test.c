/*
 * PacketShark RECORDER in words (apps/packetshark/psk_rec.h) and the
 * recordings in the captures folder (apps/packetshark/psk_saves.h), from
 * model states built from protocol 14's lines as a helper words them and a
 * captures folder the test fills: no helper, no screen.
 *
 * What is checked:
 *   - the model takes a recording's figures any time, and each answer of the
 *     timeline whole for the request asked last, dropping the rest; a
 *     stretch read into the buffer makes it a reopened capture, HEADERS; the
 *     timeline outlives a helper until it is let go;
 *   - the setup's choices: OFF, 8 H, 1 GB, KEEP THE NEWEST; the budgets that
 *     fit the free space beside the reserve; how long one lasts at a rate,
 *     and against the duration; when it ends; what setup says before START
 *     (rule 58);
 *   - the running recording: the hours of its duration, kept of its budget,
 *     since when, HOLD, a card that is behind, packets that were not
 *     written; every reason it can end for, in words, and what is kept;
 *   - the timeline: views of whole buckets, the stretch a finger chooses,
 *     a step, the fixed ladder, what was counted in a stretch and its state
 *     by word, ticks on the clock, every event, mark and note in words,
 *     what can be opened and why not, the flows;
 *   - a stretch opened: the header, the banner, the summary;
 *   - the folder: recordings listed with captures and exports, their size,
 *     files and length by names and dates; never a link, never a folder of
 *     nothing; one deleted whole, a foreign file left and named, one being
 *     written refused;
 *   - the constants the app repeats are the protocol library's own;
 *   - no verdict word anywhere.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "psk_rec.h"

#include "pocketpcap/ppc_export.h"   /* the CSV tables' words, */
#include "pocketpcap/ppc_hist.h"     /* what a history answers, */
#include "pocketpcap/ppc_rec.h"      /* the recorder's own limits, and */
#include "pocketpcap/ppc_rjournal.h" /* the journal's notes and flags: held against the app's copies */
#include "psk_xout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define DOT " \xc2\xb7 "
#define NAME "recording-20261215-211500"
#define START 1797369300ll /* 2026-12-15 21:15:00 UTC */

static int failed;
static int checks;
static struct psk_model M;
static int verdicts;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    } else {
        printf("ok   %s\n", what);
    }
}

/* Every word that passes here: no verdict, and nothing scored. */
static const char *w(const char *s)
{
    static const char *const bad[] = { "MISSING", "BROKEN", "FAULT", "FAILED", "SCORE", "HEALTH", "LIKELY",
                                       "PROBABLY", "missing", "failed", "broken", "%" };
    size_t i;

    for (i = 0; s && i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (strstr(s, bad[i])) {
            printf("     a verdict word in '%s'\n", s);
            verdicts++;
        }
    }
    return s ? s : "";
}

static int is(const char *got, const char *want)
{
    w(got);
    if (strcmp(got, want) != 0) {
        printf("     '%s', not '%s'\n", got, want);
        return 0;
    }
    return 1;
}

static int has(const char *got, const char *needle)
{
    w(got);
    if (!strstr(got, needle)) {
        printf("     '%s' does not say '%s'\n", got, needle);
        return 0;
    }
    return 1;
}

/* A line as the helper words it, into the model. */
static uint64_t line(const char *l)
{
    struct ppc_evt e;

    if (ppc_evt_parse(l, &e) == PPC_EVT_BAD) {
        printf("     not a line: %s", l);
        return 0;
    }
    return psk_model_apply(&M, &e, 1000);
}

static struct ppc_evt_rec rec_of(unsigned phase)
{
    struct ppc_evt_rec r;

    memset(&r, 0, sizeof(r));
    r.phase = (uint8_t)phase;
    r.roll = PPC_REC_ROLL;
    snprintf(r.name, sizeof(r.name), "%s", NAME);
    r.elapsed_ms = 4353000;
    r.limit_s = 28800;
    r.budget = 954ull * 1024 * 1024;
    r.bytes_kept = 312400000;
    r.bytes_written = 312400000;
    r.free_bytes = 3400000000ull;
    r.segs = 27;
    r.packets_kept = 2400000;
    r.packets_written = 2400000;
    return r;
}

static uint64_t rec_line(const struct ppc_evt_rec *r)
{
    char l[PPC_LINE_MAX];

    return ppc_evt_format_rec(l, sizeof(l), r) > 0 ? line(l) : 0;
}

/* ---- the model ------------------------------------------------------------------------------ */

static uint64_t hist_line(uint32_t req, uint32_t from, uint32_t to, uint32_t cols, uint32_t dur)
{
    struct ppc_evt_hist_head h = { req, from, to, cols, dur, 10000 };
    char l[PPC_LINE_MAX];

    ppc_evt_format_hist_begin(l, sizeof(l), &h);
    return line(l);
}

static uint64_t col_line(const struct ppc_evt_hist_col *c)
{
    char l[PPC_LINE_MAX];

    return ppc_evt_format_hist_col(l, sizeof(l), c) > 0 ? line(l) : 0;
}

static void test_model(void)
{
    struct ppc_evt_rec r = rec_of(PPC_RECP_ON);
    struct ppc_evt_hist_col c;
    char l[PPC_LINE_MAX];

    psk_model_init(&M);
    check("no recording is known before a helper says one", !M.have_rec && !psk_model_recording(&M) && !psk_model_rec_alive(&M));
    M.running = true;
    check("rec: taken as it stands", rec_line(&r) == PSK_CHANGED_REC && M.have_rec && M.rc.segs == 27 &&
                                         psk_model_recording(&M) && psk_model_rec_alive(&M));
    r.phase = PPC_RECP_ENDING;
    rec_line(&r);
    check("closing its last file: alive, and recording nothing more", !psk_model_recording(&M) && psk_model_rec_alive(&M));
    check("an answer nobody asked for is dropped", hist_line(5, 0, 600000, 60, 600000) == 0 && !M.hist_open);
    M.want_hist = 7;
    memset(&c, 0, sizeof(c));
    c.req = 7;
    c.i = 3;
    c.frames = 10;
    c.state = PPC_HS_KEPT;
    hist_line(7, 0, 600000, 60, 600000);
    col_line(&c);
    c.i = 60; /* past the columns it said */
    col_line(&c);
    check("half an answer is not shown", !M.have_hist);
    check("hist: whole, at its end", line("hist.end\t7\n") == PSK_CHANGED_HIST && M.have_hist && M.hist.n == 1 &&
                                         M.hist.col[3].frames == 10 && M.hist.head.cols == 60);
    M.want_hist = 8;
    hist_line(7, 0, 600000, 60, 600000);
    check("and the one before the newest request's is dropped", !M.hist_open && line("hist.end\t7\n") == 0 && M.hist.n == 1);

    M.want_hevts = 9;
    line("hist.evt\t9\t0\t0\t2\t14\t0\t3\t5\t600\t600\t1\t77\t0\t0\tGi1/0/14\t-\t-\t-\n");
    line("hist.evt\t8\t0\t1\t0\t0\t0\t3\t1\t600\t600\t1\t0\t0\t0\t-\t-\t-\t-\n");
    check("hevents: its own lines, whole at the end with how many there are",
          line("hist.evts.end\t9\t40\n") == PSK_CHANGED_HEVTS && M.hevts.n == 1 && M.hevts.total == 40 &&
              M.hevts.e[0].seq == 77);
    M.want_hevts = 10;
    check("a stretch with none: an empty page, not the one before",
          line("hist.evts.end\t10\t0\n") == PSK_CHANGED_HEVTS && M.hevts.n == 0 && M.hevts.total == 0 && M.have_hevts);
    M.want_hflows = 11;
    line("hist.flow\t11\t4\t6\t0\t1\t192.0.2.10\t51514\t198.51.100.7\t443\t1000\t2000\t30\t2\n");
    check("hflows: the same, with the minutes read", line("hist.flows.end\t11\t3\n") == PSK_CHANGED_HFLOWS &&
                                                          M.hflows.n == 1 && M.hflows.minutes == 3);

    r.phase = PPC_RECP_READ;
    rec_line(&r);
    snprintf(l, sizeof(l), "rec.window\t60000\t180000\t4711\t2\t12\t0\t3\n");
    check("rec.window: the stretch is a reopened capture, HEADERS, by its recording's name",
          line(l) == (PSK_CHANGED_RECWIN | PSK_CHANGED_REOPEN | PSK_CHANGED_STATE) && M.have_rwin && M.reopened &&
              M.ro.keep == PPC_KEEP_HEADERS && strcmp(M.ro.name, NAME) == 0 && M.rw.seq == 12);
    psk_model_helper_stopped(&M, PSK_EXIT_NORMAL, 0, 0);
    check("a helper that went: its recording's figures and its timeline stay, nothing is awaited",
          M.have_rec && M.have_hist && M.want_hist == 0 && M.want_hevts == 0 && M.want_hflows == 0 && !psk_model_rec_alive(&M));
    psk_model_helper_started(&M, 0);
    check("a new helper: no recording and no stretch until it says so; the timeline is still the recording's",
          !M.have_rec && !M.have_rwin && !M.reopened && M.have_hist);
    psk_model_clear_hist(&M);
    check("and it goes when the app lets it go", !M.have_hist && !M.have_hevts && !M.have_hflows && M.hist.n == 0);
}

/* ---- setup ---------------------------------------------------------------------------------- */

static void test_setup(void)
{
    struct psk_rec_setup r;
    struct psk_files_totals t;
    char a[PSK_REC_TEXT];
    char b[PSK_REC_TEXT];
    char lines[4][PSK_REC_LINE];
    bool warn[4];
    unsigned i;
    unsigned n;
    int ok = 1;

    check("the app's copies of the library's limits are the library's own",
          PSK_REC_JOURNAL == PPC_REC_JOURNAL_MAX && PSK_REC_MEMORY == PPC_REC_SEG_PACKETS &&
              PSK_REC_BUCKET_MS == PPC_RJ_BUCKET_MS && PSK_REC_SEG_S * 1000u == PPC_REC_SEG_MS);
    psk_rec_setup_init(&r);
    check("a recording is OFF until it is chosen; 8 H, 1 GB, KEEP THE NEWEST when it is",
          !r.on && psk_rec_dur_s(r.dur) == 28800 && is(psk_rec_budget_word(r.budget), "1 GB") && r.roll == PPC_REC_ROLL);
    check("the row: OFF, what is chosen, and not for AIR",
          is(psk_rec_row(&r, false, a, sizeof(a)), "OFF") && (r.on = true, is(psk_rec_row(&r, false, a, sizeof(a)), "8 H" DOT "1 GB")) &&
              is(psk_rec_row(&r, true, a, sizeof(a)), "NOT FOR AIR"));
    check("START says what it does", is(psk_rec_start_word(&r, false), "START RECORDING") &&
                                         is(psk_rec_start_word(&r, true), "START CAPTURE") &&
                                         (r.on = false, is(psk_rec_start_word(&r, false), "START CAPTURE")));
    for (i = 0; i < PSK_REC_DURS; i++) {
        ok = ok && psk_rec_dur_s(i) >= PPC_REC_LIMIT_MIN_S && psk_rec_dur_s(i) <= PPC_REC_LIMIT_MAX_S;
    }
    for (i = 0; i < PSK_REC_BUDGETS; i++) {
        uint64_t bytes = (uint64_t)psk_rec_budget_mib(i) * 1024u * 1024u;
        double says = atof(psk_rec_budget_word(i)) * (strstr(psk_rec_budget_word(i), "GB") ? 1e9 : 1e6);

        ok = ok && psk_rec_budget_mib(i) >= PPC_REC_BUDGET_MIN_MIB && psk_rec_budget_mib(i) <= PPC_REC_BUDGET_MAX_MIB;
        ok = ok && (double)bytes > says * 0.995 && (double)bytes < says * 1.005 &&
             is(psk_rec_budget_text(bytes, a, sizeof(a)), psk_rec_budget_word(i));
    }
    check("every choice is one the helper takes, and a budget's bytes are what its chip says, to half a percent", ok);
    check("and any other size is said as a size", is(psk_rec_budget_text(1300000000ull, a, sizeof(a)), "1.3 GB"));

    check("budgets: with room the five largest; those that fit beside the reserve; none without room",
          psk_rec_budgets(0, false) == 0x3e && psk_rec_budgets(900000000000ull, true) == 0x3e &&
              psk_rec_budgets(PPC_REC_RESERVE + 477ull * 1024 * 1024, true) == 0x07 &&
              psk_rec_budgets(PPC_REC_RESERVE + 477ull * 1024 * 1024 - 1, true) == 0x03 &&
              psk_rec_budgets(PPC_REC_RESERVE + 95ull * 1024 * 1024 - 1, true) == 0 && psk_rec_budgets(1000, true) == 0);
    psk_rec_fit(&r, PPC_REC_RESERVE + 600ull * 1024 * 1024, true);
    check("the budget chosen is brought to one that fits", is(psk_rec_budget_word(r.budget), "500 MB"));
    r.budget = 0;
    psk_rec_fit(&r, 900000000000ull, true);
    check("and up when it is no longer offered", is(psk_rec_budget_word(r.budget), "250 MB"));
    r.budget = PSK_REC_BUDGET_FIRST;

    check("how long: (budget - the journal's share) / (rate x 130 bytes)",
          psk_rec_lasts_s(954, 1000) == (954ull - 16) * 1048576 / 130000 && psk_rec_lasts_s(954, 0) == 0 &&
              psk_rec_lasts_s(16, 100) == 0);
    psk_rec_lasts_line(&r, 0, a, sizeof(a), b, sizeof(b));
    check("at 100 a second 8 H fit in 1 GB", is(a, "100 PKT/S") && is(b, "ALL 8 H FIT"));
    psk_rec_lasts_line(&r, 1, a, sizeof(a), b, sizeof(b));
    check("at 1 000, the newest two hours", is(a, "1 000 PKT/S") && is(b, "THE NEWEST 2 H 6 MIN"));
    r.roll = PPC_REC_STOP;
    psk_rec_lasts_line(&r, 2, a, sizeof(a), b, sizeof(b));
    check("STOP: when it is full", is(b, "FULL AFTER 15 MIN"));
    check("and it is said to be an estimate, and what it rests on",
          is(psk_rec_lasts_note(a, sizeof(a)), "AN ESTIMATE" DOT "130 BYTES A PACKET, HEADERS ONLY"));
    check("WHEN FULL, each choice", has(psk_rec_full_sub(PPC_REC_STOP), "NOTHING IS REMOVED") &&
                                        has(psk_rec_full_sub(PPC_REC_ROLL), "OLDEST PACKETS ARE REMOVED") &&
                                        is(psk_rec_full_word(PPC_REC_ROLL), "KEEP THE NEWEST") &&
                                        is(psk_rec_full_word(PPC_REC_STOP), "STOP"));
    check("when it ends: today, tomorrow, or by its length without a clock",
          is(psk_rec_until(&r, START - 36000, a, sizeof(a)), "ENDS AT 19:15, OR WHEN YOU STOP IT") &&
              is(psk_rec_until(&r, START, a, sizeof(a)), "ENDS AT 05:15 TOMORROW, OR WHEN YOU STOP IT") &&
              is(psk_rec_until(&r, 1000, a, sizeof(a)), "ENDS AFTER 8 H, OR WHEN YOU STOP IT"));
    check("the room: what is free and what is always left", has(psk_rec_room(3400000000ull, true, warn, a, sizeof(a)), "3.4 GB FREE") &&
                                                                 has(a, "67 MB ALWAYS LEFT FREE") && !warn[0]);
    check("no room, said", has(psk_rec_room(120000000, true, warn, a, sizeof(a)), "! NO ROOM FOR A RECORDING") && warn[0] &&
                               has(a, "IT NEEDS 100 MB"));
    check("free space not known", has(psk_rec_room(0, false, warn, a, sizeof(a)), "NOT KNOWN") && !warn[0]);
    memset(&t, 0, sizeof(t));
    check("what recordings take", is(psk_rec_taken(&t, a, sizeof(a)), "NO RECORDING ON THE CARD YET") &&
                                      (t.recordings = 1, t.rec_bytes = 812000000,
                                       is(psk_rec_taken(&t, a, sizeof(a)), "1 RECORDING TAKES 812 MB NOW")) &&
                                      (t.recordings = 3, is(psk_rec_taken(&t, a, sizeof(a)), "3 RECORDINGS TAKE 812 MB NOW")));
    n = psk_rec_holds(false, lines, warn, 4);
    check("what it holds: headers, no payload; no DNS name", n == 2 && has(lines[0], "NO PAYLOAD") &&
                                                                  has(lines[1], "NO DNS NAMES") && !warn[1]);
    n = psk_rec_holds(true, lines, warn, 4);
    check("with FULL chosen: what turning it on does to it", n == 3 && warn[2] && has(lines[2], "! STORED BYTES IS FULL NOW"));
    n = psk_rec_where(lines, 4);
    check("where it goes, and who can read it", n == 2 && has(lines[0], "NOTHING IS SENT") && has(lines[1], "OVER SSH"));
    check("what ends it", psk_rec_runs(lines, 4) == 1 && has(lines[0], "A LINK THAT GOES ENDS THE RECORDING") &&
                               has(lines[0], "UNLESS KEEP RUNNING WHEN I LEAVE IS ON"));
    /* rule 58: how long, how much, when full, where, what: on setup itself */
    r.roll = PPC_REC_ROLL;
    psk_rec_privacy(&r, a, sizeof(a));
    check("setup's PRIVACY before START RECORDING says all of rule 58",
          has(a, "after 8 hours at the latest") && has(a, "at most 1 GB") && has(a, "oldest packets are removed") &&
              has(a, "a folder of its own in Captures") && has(a, "no payload") && has(a, "until you delete it") && strlen(a) < sizeof(a) - 1);
    for (i = 0; i < PSK_REC_WORDS; i++) {
        w(psk_rec_word(i));
    }
    check("a word for every part, and none past them", psk_rec_word(PSK_REC_W_AIR_OFF)[0] && psk_rec_word(PSK_REC_WORDS)[0] == '\0');
}

/* ---- while it runs, and how it ended --------------------------------------------------------- */

static void test_panel(void)
{
    struct ppc_evt_rec r = rec_of(PPC_RECP_ON);
    struct psk_rec_panel p;
    char b[PSK_REC_TEXT];
    unsigned i;
    int ok = 1;

    psk_model_init(&M);
    M.running = true;
    M.state = PPC_STATE_CAPTURING;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("running: how long of how long, how much of how much",
          is(p.hero, "1:12:33") && is(p.hero_cap, "OF 8 H") && is(p.size, "312 MB") && is(p.size_cap, "OF 1 GB") &&
              p.permille == 151 && !p.ended);
    check("all of it kept, the card keeping up, and what happens when it is full",
          p.n == 3 && is(p.line[0], "ALL 2 400 000 PACKETS KEPT") && is(p.line[1], "THE CARD KEEPS UP") &&
              is(p.line[2], "WHEN FULL: KEEPS THE NEWEST") && !p.warn[0]);
    r.segs_protected = 3;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("what is kept for marks, beside what happens when it is full",
          is(p.line[2], "WHEN FULL: KEEPS THE NEWEST" DOT "3 FILES KEPT FOR MARKS"));
    /* the one file there is, a mark's: there is no oldest but marks' */
    r.kept_from_ms = UINT32_MAX;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("every file a mark's: what is kept is kept", has(p.line[0], "ALL ") && has(p.line[0], "PACKETS KEPT"));
    r.segs_gone = 4;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("and where the others went, said", has(p.line[0], "AROUND MARKS ALONE" DOT "SUMMARY ONLY ELSEWHERE"));
    r.segs_gone = 0;
    r.kept_from_ms = 0;
    r.segs_protected = 0;
    rec_line(&r);
    r.segs_gone = 12;
    r.segs_protected = 2;
    r.kept_from_ms = 1800000;
    r.packets_unwritten = 1204;
    r.behind = 900;
    rec_line(&r);
    M.state = PPC_STATE_HOLD;
    psk_rec_panel(&M, &p);
    check("since when, what that leaves out, HOLD, and what the card cost",
          p.n == 4 && is(p.line[0], "HOLD" DOT "NOTHING IS RECORDED NOW") &&
              is(p.line[1], "PACKETS KEPT SINCE 21:45, THE NEWEST 42 MIN" DOT "SUMMARY ONLY BEFORE THAT, BUT FOR MARKS") &&
              is(p.line[2], "! 1 204 PACKETS NOT WRITTEN: THE CARD WAS BEHIND") && p.warn[2]);
    r.packets_unwritten = 0;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("a card that is behind and has lost nothing yet", is(p.line[2], "THE CARD IS BEHIND" DOT "NOTHING IS LOST YET") && !p.warn[2]);
    r = rec_of(PPC_RECP_ON);
    r.packets_kept = 0;
    r.kept_from_ms = UINT32_MAX;
    r.roll = PPC_REC_STOP;
    rec_line(&r);
    M.state = PPC_STATE_CAPTURING;
    psk_rec_panel(&M, &p);
    check("nothing kept yet; STOP when full", is(p.line[0], "NO PACKET KEPT YET") && is(p.line[2], "WHEN FULL: IT ENDS"));
    check("the header: RECORDING, where, and HOLD with it",
          is(psk_rec_hint(&M, "ETH0", b, sizeof(b)), "RECORDING" DOT "ETH0") &&
              (M.state = PPC_STATE_HOLD, is(psk_rec_hint(&M, "ETH0", b, sizeof(b)), "RECORDING" DOT "ETH0" DOT "HOLD")));
    {
        char title[64];

        psk_rec_awake(&M, title, sizeof(title), b, sizeof(b));
        check("the screen back on over it: HOLD, how long, and that leaving ends it",
              is(title, "Recording on hold" DOT "1:12:33 OF 8 H") && has(b, "went on while the screen was off") &&
                  has(b, "Leaving PacketShark ends it"));
        M.state = PPC_STATE_CAPTURING;
        psk_rec_awake(&M, title, sizeof(title), b, sizeof(b));
        check("and recording", is(title, "Recording" DOT "1:12:33 OF 8 H"));
        r.phase = PPC_RECP_DONE;
        r.why = PPC_REC_END_NOSPACE;
        rec_line(&r);
        psk_rec_awake(&M, title, sizeof(title), b, sizeof(b));
        check("one that ended under it: that it did, and why",
              is(title, "The recording has ended") && is(b, "ENDED: THE CARD HAD NO ROOM LEFT FOR IT" DOT "WHILE THE SCREEN WAS OFF"));
        r.phase = PPC_RECP_ON;
        r.why = PPC_REC_END_NONE;
        rec_line(&r);
        M.state = PPC_STATE_HOLD;
    }
    check("what leaving does", has(psk_rec_later(&M), "Leaving PacketShark ends the recording"));
    check("Back asks, and says it ends it and what stays",
          is(psk_rec_ask_title(PSK_REC_ASK_LEAVE, &M), "Leave and end the recording?") &&
              has(psk_rec_ask_text(PSK_REC_ASK_LEAVE, &M, b, sizeof(b)), "Leaving PacketShark ends it after 1:12:33 of its 8 hours") &&
              has(b, "312 MB") && has(b, "stays in Captures") && is(psk_rec_ask_go(PSK_REC_ASK_LEAVE), "LEAVE"));
    check("turning the screen asks the same", has(psk_rec_ask_text(PSK_REC_ASK_TURN, &M, b, sizeof(b)), "Turning the screen now ends it") &&
                                                  has(b, "KEEP RECORDING"));

    /* every end, in words */
    for (i = 1; i < PPC_REC_ENDS; i++) {
        r = rec_of(PPC_RECP_DONE);
        r.why = (uint8_t)i;
        ok = ok && strlen(w(psk_rec_end_text(&r, b, sizeof(b)))) > 8;
    }
    r = rec_of(PPC_RECP_DONE);
    check("why it ended, for each reason, and nothing while it runs",
          ok && psk_rec_end_text(&r, b, sizeof(b))[0] == '\0' &&
              (r.why = PPC_REC_END_USER, is(psk_rec_end_text(&r, b, sizeof(b)), "ENDED BY YOU")) &&
              (r.why = PPC_REC_END_LIMIT, is(psk_rec_end_text(&r, b, sizeof(b)), "ENDED AFTER ITS 8 H")) &&
              (r.why = PPC_REC_END_BUDGET, is(psk_rec_end_text(&r, b, sizeof(b)), "ENDED: ITS 1 GB ARE FULL")) &&
              (r.why = PPC_REC_END_LINK, is(psk_rec_end_text(&r, b, sizeof(b)), "ENDED: THE LINK WENT")));
    check("a warning only where it ended before it was asked to",
          psk_rec_end_sev(PPC_REC_END_USER) == PSK_SEV_NOTE && psk_rec_end_sev(PPC_REC_END_LIMIT) == PSK_SEV_NOTE &&
              psk_rec_end_sev(PPC_REC_END_BUDGET) == PSK_SEV_NOTE && psk_rec_end_sev(PPC_REC_END_IO) == PSK_SEV_WARN &&
              psk_rec_end_sev(PPC_REC_END_INTERRUPTED) == PSK_SEV_WARN);
    r = rec_of(PPC_RECP_ENDING);
    r.why = PPC_REC_END_USER;
    rec_line(&r);
    M.state = PPC_STATE_STOPPED;
    psk_rec_panel(&M, &p);
    check("just stopped: why, and its last file closing", p.ended && is(p.hero_cap, "RECORDED") && is(p.size_cap, "KEPT") &&
                                                              is(p.line[0], "ENDED BY YOU") &&
                                                              is(p.line[1], "ITS LAST FILE IS BEING CLOSED"));
    check("leaving then: its file is closed without PacketShark",
          is(psk_rec_ask_title(PSK_REC_ASK_LEAVE, &M), "Leave PacketShark?") &&
              has(psk_rec_ask_text(PSK_REC_ASK_LEAVE, &M, b, sizeof(b)), "closed whole without PacketShark"));
    r.phase = PPC_RECP_DONE;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("done: what is kept, and where", is(p.line[1], "ALL 2 400 000 PACKETS KEPT") &&
                                              is(p.line[2], "IN CAPTURES ON THIS DEVICE" DOT NAME));
    r.phase = PPC_RECP_FAILED;
    r.why = PPC_REC_END_IO;
    r.packets_kept = r.packets_written = 2300000;
    r.packets_unwritten = 100000;
    M.have_hist = M.have_hevts = M.have_hflows = true;
    rec_line(&r);
    psk_rec_panel(&M, &p);
    check("the card could not be written: said, what stands by the card's own figures, not all of it, why, and where",
          p.warn[0] && is(p.line[0], "! ENDED: THE CARD COULD NOT BE WRITTEN") && p.warn[1] && has(p.line[1], "WHAT IS ON THE CARD STANDS") &&
              is(p.line[2], "2 300 000 PACKETS KEPT") && p.warn[3] && is(p.line[3], "! 100 000 PACKETS NOT WRITTEN: THE CARD TOOK NO MORE") &&
              is(p.line[4], "IN CAPTURES ON THIS DEVICE" DOT NAME));
    check("and what the timeline had answered before it is let go: it was of figures the card does not have",
          !M.have_hist && !M.have_hevts && !M.have_hflows);
    M.have_hist = true;
    rec_line(&r);
    check("once", M.have_hist);
    M.have_hist = false;
    r.packets_kept = r.packets_written = 2400000;
    r.packets_unwritten = 0;
    check("closing it, and opening a stretch over it: what goes and what stays",
          has(psk_rec_ask_text(PSK_REC_ASK_CLOSE, &M, b, sizeof(b)), "What is only in memory goes") &&
              has(psk_rec_ask_text(PSK_REC_ASK_OPEN, &M, b, sizeof(b)), "in place of the capture that is there") &&
              is(psk_rec_ask_go(PSK_REC_ASK_OPEN), "OPEN"));
    check("the summary's RECORD line", is(psk_rec_sum_record(&M, b, sizeof(b)), "RECORDED TO THE CARD" DOT NAME DOT "312 MB"));
    ok = 1;
    {
        static const char *const codes[] = { "nospace", "nodir", "io", "privilege", "nofile", "notours", "unsafe", "busy",
                                             "badfile", "toolarge", "nohist", "nomem", "badarg", "empty" };

        for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
            const char *s = psk_rec_refusal(codes[i], false);
            const char *o = psk_rec_refusal(codes[i], true);

            /* the banner's notice is 96 bytes with its "! " */
            ok = ok && (s || o) && (!s || strlen(w(s)) < 94) && (!o || strlen(w(o)) < 94);
        }
    }
    check("every refusal in words that fit the banner, and none for another code",
          ok && psk_rec_refusal("nodev", false) == NULL && has(psk_rec_refusal("nospace", false), "NOT STARTED") &&
              has(psk_rec_refusal("busy", true), "STILL BEING WRITTEN"));
}

/* ---- the timeline ---------------------------------------------------------------------------- */

static void test_views(void)
{
    struct psk_rec_view v;
    struct psk_rec_tick t[PSK_REC_TICKS];
    uint32_t a;
    uint32_t b;
    uint32_t dur;
    unsigned n;
    unsigned z;
    int ok = 1;

    psk_rec_view_at(28800000, PSK_RZ_WHOLE, 0, &v);
    check("8 H whole: 120 columns of four minutes", v.cols == 120 && v.col_ms == 240000 && v.from_ms == 0 && v.to_ms == 28800000);
    psk_rec_view_at(4353000, PSK_RZ_WHOLE, 0, &v);
    check("a length that is no round one: whole buckets, reaching just past its end",
          v.col_ms == 40000 && v.cols == 109 && v.to_ms == 4360000);
    psk_rec_view_at(95000, PSK_RZ_WHOLE, 0, &v);
    check("a short one is drawn on ten minutes", v.cols == 60 && v.col_ms == 10000 && v.to_ms == 600000);
    for (dur = 1000; dur <= 86400000 && ok; dur += 777000) {
        psk_rec_view_at(dur, PSK_RZ_WHOLE, 0, &v);
        ok = v.cols >= 60 && v.cols <= PPC_HIST_COLS && v.col_ms % 10000 == 0 && v.to_ms >= dur && v.to_ms <= dur + 600000;
    }
    check("any length up to 24 H: within the helper's columns, all of it shown", ok);
    check("the zooms a length has", psk_rec_zooms(600000) == 1 && psk_rec_zooms(3600000) == 5 && psk_rec_zooms(28800000) == 7 &&
                                        is(psk_rec_zoom_word(0), "WHOLE") && is(psk_rec_zoom_word(1), "2 H") &&
                                        is(psk_rec_zoom_word(2), "20 MIN"));
    psk_rec_view_at(28800000, PSK_RZ_HOURS, 18000000, &v);
    check("2 H around a moment, minute by minute", v.to_ms - v.from_ms == 7200000 && v.col_ms == 60000 && v.from_ms == 14400000);
    psk_rec_view_at(28800000, PSK_RZ_HOURS, 28799999, &v);
    check("held at the end", v.to_ms == 28800000);
    psk_rec_view_at(28800000, PSK_RZ_MINUTES, 100, &v);
    check("and at the start, ten seconds a column", v.from_ms == 0 && v.col_ms == 10000 && v.to_ms == 1200000);
    psk_rec_view_to(28800000, 1200000, &v);
    check("a moment past the edge moves the view by half", v.from_ms == 600000 && v.to_ms == 1800000);
    psk_rec_view_to(28800000, 20000000, &v);
    check("one far away is brought to the middle", 20000000 >= v.from_ms && 20000000 < v.to_ms && v.zoom == PSK_RZ_MINUTES);
    psk_rec_view_to(28800000, 10, &v);
    check("and back", v.from_ms == 0);

    psk_rec_view_at(28800000, PSK_RZ_WHOLE, 0, &v);
    psk_rec_sel(&v, 28800000, 18000000, &a, &b);
    check("a finger chooses the column it is on", a == 18000000 && b == 18240000);
    psk_rec_view_at(28800000, PSK_RZ_MINUTES, 18000000, &v);
    psk_rec_sel(&v, 28800000, 18000000, &a, &b);
    check("where a column is shorter than a minute, the minute around it", b - a == 60000 && a <= 18000000 && b > 18000000);
    psk_rec_sel(&v, 28800000, 0, &a, &b);
    check("held in the view", a == v.from_ms);
    psk_rec_view_at(95000, PSK_RZ_WHOLE, 0, &v);
    psk_rec_sel(&v, 95000, 600000, &a, &b);
    check("and never past the bucket it ends in", b == 100000 && a < b);
    ok = 1;
    for (z = 0; z < PSK_RZOOMS; z++) {
        uint32_t at;

        for (at = 0; at < 28800000; at += 333333) {
            psk_rec_view_at(28800000, z, at, &v);
            psk_rec_sel(&v, 28800000, at, &a, &b);
            ok = ok && a <= at && b > at && a >= v.from_ms && b <= v.to_ms && b - a >= 60000 && a % 10000 == 0 && b % 10000 == 0;
        }
    }
    check("at every zoom and moment: whole buckets, a minute at least, the moment in it", ok);
    psk_rec_view_at(28800000, PSK_RZ_HOURS, 0, &v);
    check("a step is a column, held inside the length", psk_rec_step(&v, 28800000, 90000, 1) == 150000 &&
                                                            psk_rec_step(&v, 28800000, 30000, -1) == 0 &&
                                                            psk_rec_step(&v, 28800000, 28799000, 1) == 28799999);

    psk_rec_view_at(28800000, PSK_RZ_WHOLE, 0, &v);
    n = psk_rec_ticks(&v, START, 5, t);
    check("the axis on the clock's round times", n == 4 && is(t[0].text, "22:00") && t[0].at_ms == 2700000 && is(t[3].text, "04:00"));
    n = psk_rec_ticks(&v, START, 9, t);
    check("closer where there is room", n == 8 && is(t[0].text, "22:00") && is(t[1].text, "23:00"));
    n = psk_rec_ticks(&v, 0, 5, t);
    check("by its length while the clock is not known", n == 5 && is(t[0].text, "0:00") && is(t[1].text, "2:00"));
    ok = 1;
    for (dur = 60000; dur <= 86400000 && ok; dur += 1234000) {
        for (z = 0; z < PSK_RZOOMS; z++) {
            psk_rec_view_at(dur, z, dur / 2, &v);
            n = psk_rec_ticks(&v, START + dur / 7000, 5, t);
            ok = ok && n >= 1 && n <= 5 && t[n - 1].at_ms <= v.to_ms && t[0].at_ms >= v.from_ms;
        }
    }
    check("at any length: one to five of them, inside the view", ok);

    check("the ladder: fixed, by the logarithm, 1 KBIT/S to 1 GBIT/S",
          psk_rec_height(0, 132) == 0 && psk_rec_height(1, 132) == 3 && psk_rec_height(1000, 132) == 3 &&
              psk_rec_height(1000000, 132) == 68 && psk_rec_height(1000000000ull, 132) == 132 &&
              psk_rec_height(90000000000ull, 132) == 132);
}

/* A timeline of 20 columns of a minute: kept from the 8th, a mark at 12, a
 * warning at 4, a hold at 15, a loss at 10. */
static void a_hist(void)
{
    unsigned i;

    memset(&M.hist, 0, sizeof(M.hist));
    M.have_hist = true;
    M.hist.head.cols = 20;
    M.hist.head.to_ms = 1200000;
    M.hist.head.dur_ms = 1150000;
    for (i = 0; i < 20; i++) {
        struct ppc_evt_hist_col *c = &M.hist.col[i];

        c->i = i;
        c->frames = 100 * (i + 1);
        c->bytes = 12000 * (i + 1);
        c->cls_bytes[PPC_CLASS_TCP] = c->bytes;
        c->peak_bps = 64000 + i;
        c->state = i < 8 ? PPC_HS_SUMMARY : PPC_HS_KEPT;
    }
    M.hist.col[12].marks = 1;
    M.hist.col[12].events = 2;
    M.hist.col[4].warns = 1;
    M.hist.col[4].events = 1;
    M.hist.col[10].lost = 7;
    M.hist.col[15].state = PPC_HS_NOT_RECORDED;
    M.hist.col[15].frames = 0;
    M.hist.col[15].bytes = 0;
    M.hist.col[15].flags = PPC_RJB_HOLD;
}

static void test_then(void)
{
    struct ppc_evt_rec r = rec_of(PPC_RECP_READ);
    struct psk_rec_sum s;
    char l[6][PSK_REC_LINE];
    bool warn[6];
    char b[PSK_REC_TEXT];
    unsigned n;
    unsigned i;
    int ok = 1;

    psk_model_init(&M);
    M.running = true;
    rec_line(&r);
    a_hist();
    check("the cursor stands at the newest mark first, else at a warning, else at the end",
          psk_rec_first_at(&M.hist) == 750000 && (M.hist.col[12].marks = 0, psk_rec_first_at(&M.hist) == 270000) &&
              (M.hist.col[4].warns = 0, psk_rec_first_at(&M.hist) == 1149999));
    a_hist();
    check("the nearest event outside a stretch", psk_rec_near(&M.hist, 720000, 780000) == 270000 &&
                                                     psk_rec_near(&M.hist, 0, 60000) == 270000 &&
                                                     psk_rec_near(&M.hist, 0, 1200000) == UINT32_MAX);
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 480000, 600000, &s);
    check("a stretch added up", s.cols == 2 && s.frames == 1900 && s.bytes == 228000 && s.cls[PPC_CLASS_TCP] == 228000 &&
                                    s.peak_bps == 64009 && s.state == PPC_HS_KEPT);
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 420000, 540000, &s);
    check("kept and summary only together are PARTLY", s.state == PPC_HS_PARTLY);
    M.hist.col[8].frames = 0;
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 420000, 540000, &s);
    check("where nothing came says nothing of what did: a quiet stretch does not keep what was removed", s.state == PPC_HS_SUMMARY);
    M.hist.col[8].frames = 900;
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 840000, 960000, &s);
    check("what was not recorded takes nothing from what was kept, and the hold is said",
          s.state == PPC_HS_KEPT && (n = psk_rec_then(&s, l, warn, 6)) == 3 && has(l[2], "HOLD FOR SOME OF IT"));
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 600000, 660000, &s);
    n = psk_rec_then(&s, l, warn, 6);
    check("the figures of a stretch, and its losses by what they are",
          n == 2 && is(l[0], "1 100 PACKETS" DOT "132 KB" DOT "PEAK 64.0 KBIT/S") &&
              is(l[1], "! 7 FRAMES NOT STORED: DROPPED, HELD OR ONLY COUNTED") && warn[1] && !warn[0]);
    s.lost = 0;
    n = psk_rec_then(&s, l, warn, 6);
    check("no loss is said as counted", is(l[1], "NO LOSS COUNTED") && !warn[1]);
    s.flags = PPC_RJB_LOSS_UNKNOWN | PPC_RJB_SHED;
    s.unwritten = 12;
    n = psk_rec_then(&s, l, warn, 6);
    check("packets not written, losses not known, only counted: each said",
          n == 4 && has(l[1], "! 12 PACKETS NOT WRITTEN") && has(l[2], "! LOSSES COULD NOT BE COUNTED") && has(l[3], "TOO FAST TO STORE"));
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 900000, 960000, &s);
    check("a moment that was not recorded has no figures", s.state == PPC_HS_NOT_RECORDED && psk_rec_then(&s, l, warn, 6) == 0);
    for (i = 0; i < PPC_HS_COUNT; i++) {
        ok = ok && psk_rec_state_word(i)[0] && w(psk_rec_state_text(i))[0];
    }
    check("the states, by word", ok && is(psk_rec_state_word(PPC_HS_KEPT), "KEPT") &&
                                     is(psk_rec_state_word(PPC_HS_SUMMARY), "SUMMARY ONLY") &&
                                     is(psk_rec_state_word(PPC_HS_NOT_RECORDED), "NOT RECORDED") &&
                                     is(psk_rec_state_word(PPC_HS_PARTLY), "PARTLY"));
    ok = 1;
    for (i = 0; i < PPC_HS_COUNT; i++) {
        ok = ok && is(psk_rec_state_word(i), ppc_export_state_word(i));
    }
    check("and they are the CSV tables'", ok);
    check("the chart's legend names what is in view", psk_rec_legend(&M.hist, PSK_REC_NO_NOW) ==
                                                          ((1u << PSK_RL_KEPT) | (1u << PSK_RL_SUMMARY) | (1u << PSK_RL_NOT) |
                                                           (1u << PSK_RL_PEAK) | (1u << PSK_RL_MARK) | (1u << PSK_RL_WARN) |
                                                           (1u << PSK_RL_EVENT) | (1u << PSK_RL_LOST)));
    for (i = 0; i < PSK_RLEGENDS; i++) {
        w(psk_rec_legend_word(i));
    }

    /* what can be opened, and why not */
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 480000, 600000, &s);
    check("kept: it opens, as a capture", psk_rec_open_state(&M, &s, false) == PSK_RO_CAN &&
                                              has(psk_rec_open_note(PSK_RO_CAN, &s, b, sizeof(b)), "EXPORT"));
    s.frames = 240000;
    check("more than memory holds: how many, and what to do", has(psk_rec_open_note(PSK_RO_CAN, &s, b, sizeof(b)),
                                                                   "ABOUT 240 000 PACKETS, MEMORY HOLDS 65 536") &&
                                                                  has(b, "ZOOM IN"));
    check("while one is being opened it waits", psk_rec_open_state(&M, &s, true) == PSK_RO_WAIT);
    r.phase = PPC_RECP_ON;
    rec_line(&r);
    check("while the recording runs, said", psk_rec_open_state(&M, &s, false) == PSK_RO_RUNS &&
                                                has(psk_rec_open_note(PSK_RO_RUNS, &s, b, sizeof(b)), "ONCE IT HAS ENDED"));
    r.phase = PPC_RECP_ENDING;
    rec_line(&r);
    check("and while its last file closes", psk_rec_open_state(&M, &s, false) == PSK_RO_CLOSING);
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 0, 60000, &s);
    check("summary only: there is nothing to open", psk_rec_open_state(&M, &s, false) == PSK_RO_SUMMARY &&
                                                        has(psk_rec_open_note(PSK_RO_SUMMARY, &s, b, sizeof(b)), "SUMMARY ONLY"));
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 900000, 960000, &s);
    check("not recorded", psk_rec_open_state(&M, &s, false) == PSK_RO_NOTHING);
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 5000000, 5060000, &s);
    check("a stretch that is not in what is here waits", s.cols == 0 && psk_rec_open_state(&M, &s, false) == PSK_RO_WAIT);
}

/* What the history says of the ten seconds being counted, of columns finer
 * than them, and of what was not counted (RECORDER.md §5). */
static void test_now(void)
{
    struct ppc_evt_rec r = rec_of(PPC_RECP_ON);
    struct psk_rec_sum s;
    char l[6][PSK_REC_LINE];
    bool warn[6];
    unsigned n;
    unsigned i;
    int ok;

    psk_model_init(&M);
    M.running = true;
    rec_line(&r);
    a_hist();
    M.hist.head.dur_ms = 1153700; /* in column 19, which counted 1 140 to 1 150 s so far */
    check("now is the start of the ten seconds being counted, while it runs", psk_rec_now(&M) == 1150000);
    check("a column's rate is over what was counted of it", psk_rec_col_len(&M.hist, 1150000, 18) == 60000 &&
                                                                psk_rec_col_len(&M.hist, 1150000, 19) == 10000 &&
                                                                psk_rec_col_bps(&M.hist, 1150000, 19) == 240000ull * 8 / 10);
    psk_rec_add_up(&M.hist, 1150000, 1140000, 1200000, &s);
    n = psk_rec_then(&s, l, warn, 6);
    check("a stretch with now in it: its figures, and that its newest seconds are not in them",
          s.now && n == 3 && has(l[0], "2 000 PACKETS") && is(l[2], "ITS NEWEST SECONDS ARE BEING COUNTED") && !warn[2]);
    check("the legend says NOW", psk_rec_legend(&M.hist, 1150000) & (1u << PSK_RL_NOW));
    psk_rec_add_up(&M.hist, 1150000, 1080000, 1140000, &s);
    check("one before it says nothing of now", !s.now && psk_rec_then(&s, l, warn, 6) == 2);

    /* ten seconds a column: the one being counted has no figures yet */
    M.hist.head.cols = 60;
    M.hist.head.to_ms = 600000;
    M.hist.head.dur_ms = 73000;
    for (i = 0; i < 60; i++) {
        M.hist.col[i].frames = i < 7 ? 10 : 0;
        M.hist.col[i].bytes = i < 7 ? 12500 : 0;
        M.hist.col[i].state = i <= 7 ? PPC_HS_KEPT : PPC_HS_NOT_RECORDED;
    }
    check("the column being counted has no rate", psk_rec_now(&M) == 70000 && psk_rec_col_len(&M.hist, 70000, 7) == 0 &&
                                                      psk_rec_col_bps(&M.hist, 70000, 7) == 0 && psk_rec_col_bps(&M.hist, 70000, 6) == 10000);
    psk_rec_add_up(&M.hist, 70000, 70000, 80000, &s);
    n = psk_rec_then(&s, l, warn, 6);
    check("it is said to be counted now: no silence, no loss counted, nothing to open yet",
          s.state == PPC_HS_KEPT && n == 1 && has(l[0], "BEING COUNTED NOW") && !warn[0] && psk_rec_open_state(&M, &s, false) == PSK_RO_RUNS);
    r.phase = PPC_RECP_DONE;
    rec_line(&r);
    check("an ended one has no now, and its last seconds are rated over what they were",
          psk_rec_now(&M) == PSK_REC_NO_NOW && psk_rec_col_len(&M.hist, PSK_REC_NO_NOW, 7) == 3000);

    /* after an interruption: packets on the card, and no count of them */
    M.hist.col[7].state = PPC_HS_PARTLY;
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 70000, 80000, &s);
    n = psk_rec_then(&s, l, warn, 6);
    check("packets on the card that were never counted: said, and they open",
          s.state == PPC_HS_PARTLY && n == 1 && warn[0] && has(l[0], "! ITS COUNTS WERE NOT WRITTEN") &&
              psk_rec_open_state(&M, &s, false) == PSK_RO_CAN);
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 20000, 80000, &s);
    n = psk_rec_then(&s, l, warn, 6);
    check("beside some that were: both", s.frames == 50 && s.state == PPC_HS_PARTLY && warn[1] && has(l[1], "! THE COUNTS OF SOME OF IT"));

    /* HOLD's frames were counted and not stored */
    M.hist.col[7].state = PPC_HS_NOT_RECORDED;
    M.hist.col[7].frames = 5;
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 60000, 80000, &s);
    ok = s.state == PPC_HS_PARTLY;
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 70000, 80000, &s);
    check("what came on HOLD is not on the card: PARTLY beside what is, NOT RECORDED alone", ok && s.state == PPC_HS_NOT_RECORDED);

    /* columns finer than ten seconds repeat them */
    for (i = 0; i < 60; i++) {
        M.hist.col[i].frames = 100;
        M.hist.col[i].bytes = 12500;
        M.hist.col[i].state = PPC_HS_KEPT;
        M.hist.col[i].events = 1;
        M.hist.col[i].flags = i % 5 ? PPC_HCF_REPEAT : 0;
    }
    M.hist.head.to_ms = 120000;
    M.hist.head.dur_ms = 120000;
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 0, 120000, &s);
    n = psk_rec_then(&s, l, warn, 6);
    check("columns that repeat a bucket: it is counted once, their events each, and said to be of ten seconds",
          s.tens && s.frames == 1200 && s.events == 60 && !(s.flags & PPC_HCF_REPEAT) && is(l[n - 1], "FIGURES ARE OF WHOLE TEN SECONDS") &&
              psk_rec_col_bps(&M.hist, PSK_REC_NO_NOW, 3) == 10000);
    psk_rec_add_up(&M.hist, PSK_REC_NO_NOW, 4000, 24000, &s);
    check("from the middle of one alike", s.frames == 300);

    /* the flows are of whole minutes */
    check("the flows asked for are of every minute a stretch touches", psk_rec_flows_from(17860000) == 17820000 &&
                                                                           psk_rec_flows_from(60000) == 60000 && PPC_RJ_FLOWS_MS == 60000u);
}

/* Every view of every length is answered as it was asked: whole buckets. */
static void test_views_answered(void)
{
    struct ppc_hist *h = ppc_hist_new();
    static struct ppc_evt_hist_col col[PPC_HIST_COLS];
    uint32_t dur;
    int ok = h != NULL;

    for (dur = 1; ok && dur <= PPC_HIST_MAX_MS; dur += dur < 86390000u ? 997001u : 1000u) {
        unsigned z;

        for (z = 0; ok && z < PSK_RZOOMS; z++) {
            struct psk_rec_view v;
            uint32_t from;
            uint32_t to;
            uint32_t n;
            uint32_t i;

            psk_rec_view_at(dur, z, dur - 1u, &v);
            from = v.from_ms;
            to = v.to_ms;
            n = ppc_hist_cols(h, &from, &to, v.cols, col);
            ok = n == v.cols && from == v.from_ms && to == v.to_ms && v.to_ms - v.from_ms == v.cols * v.col_ms && v.to_ms >= dur;
            for (i = 0; ok && i < n; i++) {
                ok = !(col[i].flags & PPC_HCF_REPEAT);
            }
            if (!ok) {
                printf("     %u ms, zoom %u: asked %u to %u, answered %u to %u\n", (unsigned)dur, z, (unsigned)v.from_ms,
                       (unsigned)v.to_ms, (unsigned)from, (unsigned)to);
            }
        }
    }
    check("every view of every length, a full day and its last second too, is answered as asked: whole buckets, none repeated", ok);
    check("the history's room is the app's copy", PSK_REC_BUCKETS == PPC_HIST_BUCKETS);
    ppc_hist_free(h);
}

static struct ppc_evt_hist_evt an_evt(unsigned what, unsigned src, unsigned kind)
{
    struct ppc_evt_hist_evt e;

    memset(&e, 0, sizeof(e));
    e.what = (uint8_t)what;
    e.src = (uint8_t)src;
    e.kind = (uint8_t)kind;
    e.state = PPC_HS_KEPT;
    e.id = 2;
    e.t_ms = 17860000;
    e.count = 1;
    e.seq = 4711;
    return e;
}

static void test_events(void)
{
    struct ppc_evt_rec r = rec_of(PPC_RECP_READ);
    struct ppc_evt_hist_evt e;
    struct ppc_evt_hist_flow f;
    struct psk_rec_evt o;
    const char *why = NULL;
    char a[PSK_REC_LINE];
    char b[PSK_REC_LINE];
    uint32_t from;
    uint32_t to;
    unsigned k;
    int ok = 1;

    psk_model_init(&M);
    M.running = true;
    rec_line(&r);
    for (k = 1; k < PPC_NK_COUNT; k++) {
        e = an_evt(PPC_HW_EVENT, 1, k);
        psk_rec_evt_line(&e, START, &o);
        ok = ok && o.title[0] && o.title[0] != '?' && o.cls == 0;
    }
    for (k = 1; k < PPC_PK_COUNT; k++) {
        e = an_evt(PPC_HW_EVENT, 2, k);
        psk_rec_evt_line(&e, START, &o);
        ok = ok && o.title[0] && o.title[0] != '?';
    }
    check("every event of NETWORK and PORT by the title its page gives it", ok);
    e = an_evt(PPC_HW_EVENT, 2, PPC_PK_NBR_CHANGED);
    e.sev = PPC_NS_WARN;
    e.count = 3;
    snprintf(e.a, sizeof(e.a), "Gi1/0/15");
    snprintf(e.b, sizeof(e.b), "withheld");
    snprintf(e.mac, sizeof(e.mac), "00:00:5e:00:53:01");
    snprintf(e.mac2, sizeof(e.mac2), "00:00:5e:00:53:01");
    psk_rec_evt_line(&e, START, &o);
    check("when, what, its addresses once, how often, and its state",
          is(o.when, "02:12:40") && is(o.head, "02:12:40" DOT "! CHECK" DOT "KEPT") && is(o.title, "THE NEIGHBOUR CHANGED") &&
              o.sev == PSK_SEV_WARN &&
              is(o.sub, "Gi1/0/15" DOT "withheld" DOT "00:00:5e:00:53:01" DOT "SEEN 3 TIMES"));
    e = an_evt(PPC_HW_MARK, 0, 0);
    e.state = PPC_HS_SUMMARY;
    psk_rec_evt_line(&e, 0, &o);
    check("a mark, without a clock: how far into it", is(o.when, "4:57:40") && is(o.title, "MARK 2") && o.cls == 1 && is(o.head, "4:57:40" DOT "MARK" DOT "SUMMARY ONLY"));
    ok = PPC_RJN_CLOCK_STEP == 1 && PPC_RJN_PROTECT_FULL == 7;
    for (k = 1; k <= PPC_RJN_PROTECT_FULL; k++) {
        e = an_evt(PPC_HW_NOTE, 0, k);
        e.value = 1204;
        psk_rec_evt_line(&e, START, &o);
        ok = ok && o.cls == 2 && w(o.sub)[0] && is(o.title, ppc_export_note_title(k));
    }
    check("every note the history tells, by the EVENTS table's title, and what it means", ok);
    e = an_evt(PPC_HW_NOTE, 0, PPC_RJN_UNWRITTEN);
    e.value = 1204;
    psk_rec_evt_line(&e, START, &o);
    ok = is(o.title, "PACKETS NOT WRITTEN") && is(o.sub, "1 204 PACKETS" DOT "THE CARD WAS BEHIND") && o.sev == PSK_SEV_WARN;
    e = an_evt(PPC_HW_NOTE, 0, PPC_RJN_CLOCK_STEP);
    e.value = -3250;
    psk_rec_evt_line(&e, START, &o);
    ok = ok && has(o.sub, "BY -3.250 S");
    e = an_evt(PPC_HW_NOTE, 0, PPC_RJN_HOLD_ON);
    psk_rec_evt_line(&e, START, &o);
    ok = ok && is(o.title, "HOLD BEGAN") && has(o.sub, "NOTHING IS RECORDED FROM HERE");
    e = an_evt(PPC_HW_NOTE, 0, PPC_RJN_PROTECT_FULL);
    psk_rec_evt_line(&e, START, &o);
    ok = ok && is(o.title, "MARKS NO LONGER KEEP THEIR PACKETS");
    e = an_evt(PPC_HW_NOTE, 0, 99);
    psk_rec_evt_line(&e, START, &o);
    check("each note by its own number, and a newer helper's as one without words", ok && is(o.title, "A NOTE OF THE RECORDING"));

    /* where a line leads */
    e = an_evt(PPC_HW_EVENT, 1, PPC_NK_DHCP_NAK);
    check("a stored recording's event: its packet on the card", psk_rec_evt_way(&M, &e, false, &why) == PSK_RW_CARD && why && !why[0]);
    e.state = PPC_HS_SUMMARY;
    check("summary only: nowhere, and its line says so", psk_rec_evt_way(&M, &e, false, &why) == PSK_RW_NONE && !why[0]);
    r.phase = PPC_RECP_ON;
    rec_line(&r);
    M.c.first_seq = 4000;
    M.c.last_seq = 5000;
    check("while it runs: the packet in memory, when memory still has it", psk_rec_evt_way(&M, &e, true, &why) == PSK_RW_MEMORY);
    e.state = PPC_HS_KEPT;
    e.seq = 12;
    check("and one only on the card once it has ended", psk_rec_evt_way(&M, &e, true, &why) == PSK_RW_NONE &&
                                                            is(why, "OPENS ONCE IT HAS ENDED"));
    r.phase = PPC_RECP_DONE;
    rec_line(&r);
    check("then from the card", psk_rec_evt_way(&M, &e, true, &why) == PSK_RW_CARD);
    e = an_evt(PPC_HW_NOTE, 0, 2);
    check("a note leads nowhere", psk_rec_evt_way(&M, &e, false, &why) == PSK_RW_NONE);
    e = an_evt(PPC_HW_MARK, 0, 0);
    psk_rec_evt_stretch(&e, 1000, 240000, &from, &to);
    check("around an event: a minute either side", from == 17800000 && to == 17920000);
    psk_rec_evt_stretch(&e, 8000ull * 240, 240000, &from, &to);
    check("less at a high rate, so its packet fits in memory", to - from < 8200 && to - from > 1900 && from < e.t_ms && to > e.t_ms);
    e.t_ms = 10;
    psk_rec_evt_stretch(&e, 0, 0, &from, &to);
    check("never before the start", from == 0 && to == 60010);

    M.hevts.n = 3;
    M.hevts.e[0] = an_evt(PPC_HW_EVENT, 1, 1);
    M.hevts.e[0].t_ms = 1000;
    M.hevts.e[1] = an_evt(PPC_HW_MARK, 0, 0);
    M.hevts.e[1].t_ms = 2000;
    M.hevts.e[2] = an_evt(PPC_HW_EVENT, 2, 1);
    M.hevts.e[2].t_ms = 3000;
    M.hevts.e[2].sev = PPC_NS_WARN;
    check("a closer look: at the warning, else the mark, else the event, else where it was",
          psk_rec_anchor(&M.hevts, 0, 5000, 4000) == 3000 && psk_rec_anchor(&M.hevts, 0, 2500, 4000) == 2000 &&
              psk_rec_anchor(&M.hevts, 0, 1500, 4000) == 1000 && psk_rec_anchor(&M.hevts, 3500, 5000, 4000) == 4000);
    M.hevts.n = 0;
    M.have_hevts = false;
    ok = has(psk_rec_evts_head(&M, 0, 8, 0, a, sizeof(a)), "READING");
    M.have_hevts = true;
    ok = ok && is(psk_rec_evts_head(&M, 0, 8, 0, a, sizeof(a)), "NONE IN THIS STRETCH");
    ok = ok && is(psk_rec_evts_head(&M, 0, 8, 12, a, sizeof(a)), "12 REPEATS WERE COUNTED THEN" DOT "NOT LISTED FOR WANT OF ROOM");
    M.hevts.n = 32;
    M.hevts.total = 40;
    ok = ok && is(psk_rec_evts_head(&M, 8, 8, 0, a, sizeof(a)), "9 TO 16 OF 40");
    M.hevts.n = M.hevts.total = 3;
    check("the list's head: reading, none, a page of them, or nothing to add",
          ok && psk_rec_evts_head(&M, 0, 8, 0, a, sizeof(a))[0] == '\0' && is(psk_rec_near_text(START, 17860000, a, sizeof(a)), "THE NEAREST IS AT 02:12"));

    memset(&f, 0, sizeof(f));
    f.l4 = 6;
    f.service = PPC_SVC_HTTPS;
    snprintf(f.a, sizeof(f.a), "192.0.2.10");
    snprintf(f.b, sizeof(f.b), "198.51.100.7");
    f.a_port = 51514;
    f.b_port = 443;
    f.bytes_ab = 200000;
    f.bytes_ba = 1000000;
    f.packets = 840;
    f.minutes = 3;
    psk_rec_flow_lines(&f, 4, a, sizeof(a), b, sizeof(b));
    check("a flow: its ends, what its port is taken for, and the minutes it was among the busiest",
          is(a, "192.0.2.10 \xe2\x87\x84 198.51.100.7 \xc2\xb7 HTTPS") && is(b, "PORT 51514" DOT "1.2 MB" DOT "840 PACKETS" DOT "IN 3 OF 4 MIN") &&
              psk_rec_flow_class(&f) == PPC_CLASS_TCP);
    M.have_hflows = true;
    ok = has(psk_rec_flows_note(&M, 600000, a, sizeof(a)), "NO FLOW WAS WRITTEN");
    M.hflows.n = 1;
    M.hflows.minutes = 4;
    check("and the list says what it is", ok && has(psk_rec_flows_note(&M, 600000, a, sizeof(a)), "THE EIGHT BUSIEST OF EACH MINUTE") &&
                                              has(a, "A QUIETER FLOW IS NOT HERE"));
    M.hflows.minutes = 1;
    psk_rec_flow_lines(&f, 1, a, sizeof(a), b, sizeof(b));
    ok = is(b, "PORT 51514" DOT "1.2 MB" DOT "840 PACKETS");
    f.a_port = 0;
    psk_rec_flow_lines(&f, 1, a, sizeof(a), b, sizeof(b));
    ok = ok && is(b, "1.2 MB" DOT "840 PACKETS");
    check("of one minute: in this minute, and no count of minutes", ok && has(psk_rec_flows_note(&M, 600000, a, sizeof(a)), "IN THIS MINUTE"));
    r.phase = PPC_RECP_ON;
    rec_line(&r);
    M.have_hist = true;
    M.hist.head.dur_ms = 605000;
    ok = has(psk_rec_flows_note(&M, 610000, a, sizeof(a)), "NOR THE MINUTE BEING COUNTED") &&
         !strstr(psk_rec_flows_note(&M, 600000, a, sizeof(a)), "COUNTED");
    M.hflows.n = 0;
    check("the minute being counted has none yet: said", ok && has(psk_rec_flows_note(&M, 610000, a, sizeof(a)), "THIS MINUTE IS BEING COUNTED"));
    M.have_hist = false;
    r.phase = PPC_RECP_DONE;
    rec_line(&r);
    {
        char lim[PSK_REC_TEXT];

        psk_rec_limits(lim, sizeof(lim));
        check("what this can and cannot tell", has(lim, "EIGHT BUSIEST") && has(lim, "SUMMARY ONLY") && has(lim, "65 536") &&
                                                   strlen(lim) < sizeof(lim) - 1);
    }
}

static void test_heads(void)
{
    struct ppc_evt_rec r = rec_of(PPC_RECP_READ);
    struct ppc_evt_rec_info i;
    struct psk_sum sum;
    char l[6][PSK_REC_LINE];
    char b[PSK_REC_TEXT];
    char raw[PPC_LINE_MAX];
    bool warn[6];
    unsigned n;

    psk_model_init(&M);
    M.running = true;
    r.why = PPC_REC_END_LIMIT;
    rec_line(&r);
    check("the start: from the name, until the recording says it", psk_rec_start_wall(&M, NAME) == START &&
                                                                        psk_rec_start_wall(&M, "recording-0007") == 0);
    memset(&i, 0, sizeof(i));
    i.start_wall_s = START + 1;
    i.dur_ms = 28800000;
    i.losses_known = 1;
    i.live = 1;
    ppc_evt_format_rec_info(raw, sizeof(raw), &i);
    check("rec.info is taken", line(raw) == PSK_CHANGED_REC && M.have_rinfo && psk_rec_start_wall(&M, NAME) == START + 1);
    check("the head: which, how long, how it ended",
          is(psk_rec_tl_head(&M, NAME, START + 40000, b, sizeof(b)), "FROM YESTERDAY 21:15" DOT "8:00:00 LONG" DOT "ENDED AFTER ITS 8 H"));
    check("nothing to say first", psk_rec_tl_notes(&M, l, warn, 6) == 0);
    i.recovered = 1;
    i.salvaged_packets = 1204;
    i.cut_bytes = 312;
    i.missing = 2;
    i.losses_known = 0;
    i.events_lost = 5;
    ppc_evt_format_rec_info(raw, sizeof(raw), &i);
    line(raw);
    r.why = PPC_REC_END_INTERRUPTED;
    r.packets_unwritten = 9;
    rec_line(&r);
    n = psk_rec_tl_notes(&M, l, warn, 6);
    check("an interruption and what it cost, files that are not there, packets not written, losses not known, events without room",
          n == 6 && has(l[0], "! INTERRUPTED" DOT "NO END WAS WRITTEN") && has(l[1], "CLOSED WITH 1 204 PACKETS, 312 B CUT OFF") &&
              is(l[2], "! 2 FILES IT NAMES ARE NOT IN ITS FOLDER" DOT "THEIR TIME IS SUMMARY ONLY") && has(l[3], "9 PACKETS NOT WRITTEN") &&
              has(l[4], "LOSSES COULD NOT BE COUNTED") && has(l[5], "5 EVENTS ARE COUNTED BUT NOT LISTED") && warn[0] && !warn[1] && warn[2]);
    check("never more than asked for", psk_rec_tl_notes(&M, l, warn, 2) == 2);
    i.losses_known = 1;
    i.lost = 312;
    i.recovered = 0;
    i.missing = 0;
    i.events_lost = 0;
    ppc_evt_format_rec_info(raw, sizeof(raw), &i);
    line(raw);
    n = psk_rec_tl_notes(&M, l, warn, 6);
    check("frames lost, counted", n == 2 && has(l[1], "! 312 FRAMES WERE LOST BEFORE THEY WERE READ"));
    check("a stretch by the clock, with seconds where it has any",
          is(psk_rec_stretch(START, 17820000, 18060000, b, sizeof(b)), "02:12 TO 02:16") &&
              is(psk_rec_stretch(START, 17830000, 17890000, b, sizeof(b)), "02:12:10 TO 02:13:10") &&
              is(psk_rec_stretch(0, 17820000, 18060000, b, sizeof(b)), "4:57:00 TO 5:01:00"));
    check("under it: the day and how far into it", is(psk_rec_into(START, 17820000, START + 20000, b, sizeof(b)), "TODAY" DOT "4:57:00 INTO IT") &&
                                                       has(psk_rec_into(0, 17820000, START, b, sizeof(b)), "THE CLOCK WAS NOT SET"));
    check("the days", is(psk_rec_day(START, START, b, sizeof(b)), "TODAY") && is(psk_rec_day(START, START + 86400, b, sizeof(b)), "YESTERDAY") &&
                          is(psk_rec_day(START, START + 9 * 86400, b, sizeof(b)), "15 DEC 2026") && psk_rec_day(5, START, b, sizeof(b))[0] == '\0');

    /* a stretch opened */
    check("being read", is(psk_rec_window_hint(&M, b, sizeof(b)), "RECORDED" DOT "READING") &&
                            has(psk_rec_window_banner(&M, START, false, warn, b, sizeof(b)), "READING A STRETCH"));
    i.start_wall_s = START;
    ppc_evt_format_rec_info(raw, sizeof(raw), &i);
    line(raw);
    line("rec.window\t17820000\t18060000\t48417\t2\t0\t0\t3\n");
    check("the header says which minutes, and fits its line", is(psk_rec_window_hint(&M, b, sizeof(b)), "RECORDED" DOT "02:12 TO 02:16") &&
                                                                  strlen(b) < 47 && is(psk_rec_window_minutes(&M, b, sizeof(b)), "02:12 TO 02:16"));
    check("the banner: which recording and which minutes",
          is(psk_rec_window_banner(&M, START + 40000, false, warn, b, sizeof(b)),
             "FROM THE RECORDING OF YESTERDAY 21:15" DOT "02:12 TO 02:16" DOT "48 417 PACKETS") && !warn[0]);
    check("the event's packet that is not there, said", has(psk_rec_window_banner(&M, START, true, warn, b, sizeof(b)), "! THE EVENT'S OWN PACKET") && warn[0]);
    psk_rec_window_summary(&M, &sum);
    check("its summary says it is a stretch, and that the tables are its own",
          is(sum.text[PSK_SUM_DURATION], "04:00 OF THE RECORDING" DOT "02:12 TO 02:16") &&
              has(sum.text[PSK_SUM_COVERAGE], "48 417 PACKETS READ") && has(sum.text[PSK_SUM_LIMITS], "OF THIS STRETCH, NOT OF THE RECORDING") &&
              is(sum.text[PSK_SUM_RECORD], "A STRETCH OF " NAME) && is(sum.text[PSK_SUM_MARKS], "ON THE TIMELINE"));
    line("rec.window\t17820000\t17950000\t65536\t2\t0\t1\t3\n");
    check("memory was full before its end: where, in the warning tone",
          has(psk_rec_window_banner(&M, START, false, warn, b, sizeof(b)), "! MEMORY WAS FULL AT 02:14:10") && warn[0] &&
              (psk_rec_window_summary(&M, &sum), sum.sev[PSK_SUM_COVERAGE] == PSK_SEV_WARN));
    line("rec.window\t17820000\t18060000\t0\t0\t0\t0\t1\n");
    check("no packet of it there", has(psk_rec_window_banner(&M, START, false, warn, b, sizeof(b)), "! NO PACKET OF THIS STRETCH"));
    {
        struct psk_xo_scope s;

        psk_xo_scope_all(&s, M.ro.name);
        check("and an export of it says it is the stretch", is(s.detail, "EVERY PACKET OF THE STRETCH OPENED" DOT NAME));
    }
}

/* ---- the folder ------------------------------------------------------------------------------ */

static char caps[400];

static void touch(const char *name, size_t bytes, int64_t mtime)
{
    char path[700];
    FILE *f;
    struct timeval tv[2];

    snprintf(path, sizeof(path), "%s/%s", caps, name);
    f = fopen(path, "w");
    if (f) {
        while (bytes--) {
            fputc('x', f);
        }
        fclose(f);
    }
    tv[0].tv_sec = tv[1].tv_sec = (time_t)mtime;
    tv[0].tv_usec = tv[1].tv_usec = 0;
    utimes(path, tv);
}

static void folder(const char *name)
{
    char path[700];

    snprintf(path, sizeof(path), "%s/%s", caps, name);
    mkdir(path, 0700);
}

static bool exists(const char *name)
{
    char path[700];

    snprintf(path, sizeof(path), "%s/%s", caps, name);
    return access(path, F_OK) == 0;
}

static const struct psk_file *of(const struct psk_file *l, int n, const char *name)
{
    int i;

    for (i = 0; i < n; i++) {
        if (strcmp(l[i].name, name) == 0) {
            return &l[i];
        }
    }
    return NULL;
}

static void test_folder(void)
{
    struct psk_file list[16];
    const struct psk_file *f;
    struct psk_files_totals t;
    char cwd[256];
    char path[700];
    char b[PSK_REC_TEXT];
    char foreign[64];
    uint64_t fr = 0;
    int64_t now = START + 100000;
    int n;

    snprintf(caps, sizeof(caps), "%s/psk-rec-captures-%ld/Captures", getcwd(cwd, sizeof(cwd)) ? cwd : ".", (long)getpid());
    setenv("POCKETOS_CAPTURES_DIR", caps, 1);
    check("free space before the folder is made: the one above it", psk_saves_free(&fr) && fr > 0);
    snprintf(path, sizeof(path), "mkdir -p '%s'", caps);
    if (system(path) != 0) {
        printf("note: no folder made\n");
    }

    check("a name's start, UTC, and none without a stamp",
          psk_rec_name_start(NAME) == START && psk_rec_name_start(NAME "-2") == START &&
              psk_rec_name_start("recording-20240229-000000") == 0 && psk_rec_name_start("recording-0007") == 0 &&
              psk_rec_name_start("recording-20261315-211500") == 0 && psk_rec_name_start("capture-20261215-211500.pcap") == 0 &&
              psk_rec_name_start("recording-20280229-120000") == 1835438400 && psk_rec_name_start(NULL) == 0);

    /* one whole, of two hours: a file each ten minutes */
    folder(NAME);
    touch(NAME "/journal.psj", 500, START + 7200);
    for (n = 1; n <= 12; n++) {
        char name[80];

        snprintf(name, sizeof(name), NAME "/seg-%06d.pcapng", n);
        touch(name, 1000, START + n * 600);
    }
    /* one that was interrupted and closed the next morning */
    folder("recording-20261214-200000");
    touch("recording-20261214-200000/journal.psj", 100, START - 30000);
    touch("recording-20261214-200000/seg-000001.pcapng", 1000, START - 90900 + 600);
    touch("recording-20261214-200000/seg-000002.pcapng", 700, START - 30000);
    /* one still open, long ago; one without a clock */
    folder("recording-20261213-200000");
    touch("recording-20261213-200000/journal.psj", 100, START - 170000);
    touch("recording-20261213-200000/.seg-000001.pcapng.part", 900, START - 170000);
    folder("recording-0007");
    touch("recording-0007/journal.psj", 100, START - 200000);
    /* a folder by the name that holds nothing of ours, a file by it, a link */
    folder("recording-0008");
    touch("recording-0008/notes.txt", 5, START);
    touch("recording-0009", 5, START);
    snprintf(path, sizeof(path), "%s/recording-0010", caps);
    if (symlink(NAME, path) != 0) {
        printf("note: no link made\n");
    }
    touch("capture-20261212-100000.pcap", 300, START - 1000);
    touch("export-20261213-110000-flow.csv", 40, START - 2000);

    n = psk_files_list(list, 16, PSK_FILES_ALL, &t);
    check("recordings with captures and exports; never a file, a link, or a folder of nothing of ours",
          n == 6 && t.recordings == 4 && t.captures == 1 && t.exports == 1 && !of(list, n, "recording-0008") &&
              !of(list, n, "recording-0009") && !of(list, n, "recording-0010"));
    f = of(list, n, NAME);
    check("one's size, files, start and about how long",
          f && f->kind == PSK_FILE_RECORDING && f->bytes == 12500 && f->segs == 12 && !f->unclosed && f->mtime == START && f->dur_s == 7200);
    check("its row", f && is(psk_rec_file_what(f, b, sizeof(b)), "RECORDING" DOT "ABOUT 2 H" DOT "12.5 KB" DOT "12 FILES"));
    check("DELETE says how long and how large it is", f && has(psk_rec_delete_text(f, b, sizeof(b)), "about 2 h, 12.5 KB in 12 packet files") &&
                                                          has(b, "This cannot be undone") && is(psk_rec_delete_title(), "Delete this recording?"));
    f = of(list, n, "recording-20261214-200000");
    check("a last file touched since says nothing of the length, so none is said",
          f && f->dur_s == 0 && is(psk_rec_file_what(f, b, sizeof(b)), "RECORDING" DOT "1.8 KB" DOT "2 FILES"));
    f = of(list, n, "recording-20261213-200000");
    check("one with an open file", f && f->unclosed && f->segs == 1);
    f = of(list, n, "recording-0007");
    check("one without a clock: when it was last written", f && f->mtime == START - 200000 && f->dur_s == 0);
    check("the totals: all kinds, and the recordings' own", t.bytes == 12500 + 1800 + 1000 + 100 + 340 && t.rec_bytes == t.bytes - 340 && t.free_known);
    check("the folder's head and count", is(psk_xo_files_head(&t, b, sizeof(b)), "1 CAPTURE" DOT "4 RECORDINGS" DOT "1 EXPORT" DOT "15.7 KB") &&
                                             has(psk_xo_files_count(&t, b, sizeof(b)), "6" DOT));
    check("the switch: offered, and a chip for each kind that is there",
          psk_xo_show_offered(&t) && psk_xo_show_has(PSK_FILES_RECORDINGS, &t) && is(psk_xo_show_word(PSK_FILES_RECORDINGS), "RECORDINGS") &&
              (t.exports = 0, !psk_xo_show_has(PSK_FILES_EXPORTS, &t) && psk_xo_show_offered(&t)));
    n = psk_files_list(list, 16, PSK_FILES_RECORDINGS, &t);
    check("RECORDINGS alone, newest first", n == 4 && strcmp(list[0].name, NAME) == 0 && strcmp(list[3].name, "recording-0007") == 0);
    check("a kind with nothing says how one is made", has(psk_xo_files_empty(PSK_FILES_RECORDINGS, &t, b, sizeof(b)), "Record to the card"));
    check("it opens here and in Wireshark", has(psk_rec_file_opens(), "OPEN TIMELINE") && has(psk_rec_file_opens(), "WIRESHARK") &&
                                                is(psk_rec_file_title(), "Recording"));
    check("why it cannot be opened now", has(psk_rec_file_note(PSK_XO_OPEN_BUSY, false), "A CAPTURE IS IN MEMORY") &&
                                             has(psk_rec_file_note(PSK_XO_OPEN_CAN, true), "BEING RECORDED NOW") &&
                                             psk_rec_file_note(PSK_XO_OPEN_CAN, false)[0] == '\0');

    check("a recording is never deleted as a file", psk_files_delete(NAME) != 0 && exists(NAME "/journal.psj"));
    check("nor the one this app records", psk_rec_delete(NAME, NAME, now, foreign, sizeof(foreign)) == PSK_RDEL_WRITING && exists(NAME "/journal.psj"));
    touch("recording-20261213-200000/journal.psj", 100, now - 4);
    check("nor one whose writer is still at work: an open file, written just now",
          psk_rec_delete("recording-20261213-200000", "", now, foreign, sizeof(foreign)) == PSK_RDEL_WRITING &&
              exists("recording-20261213-200000/.seg-000001.pcapng.part"));
    touch("recording-20261213-200000/journal.psj", 100, now - 4000);
    check("one that was interrupted goes, its open file with it",
          psk_rec_delete("recording-20261213-200000", NULL, now, foreign, sizeof(foreign)) == PSK_RDEL_GONE &&
              !exists("recording-20261213-200000"));
    check("a recording goes whole", psk_rec_delete(NAME, NULL, now, foreign, sizeof(foreign)) == PSK_RDEL_GONE && !exists(NAME));
    touch("recording-20261214-200000/notes.txt", 5, START);
    snprintf(path, sizeof(path), "%s/recording-20261214-200000/seg-000003.pcapng", caps);
    if (symlink("/etc/passwd", path) != 0) {
        printf("note: no link made\n");
    }
    check("a folder that holds anything else keeps that, and loses what is ours",
          psk_rec_delete("recording-20261214-200000", NULL, now, foreign, sizeof(foreign)) == PSK_RDEL_LEFT &&
              exists("recording-20261214-200000/notes.txt") && !exists("recording-20261214-200000/journal.psj") &&
              !exists("recording-20261214-200000/seg-000001.pcapng") && access("/etc/passwd", F_OK) == 0 && foreign[0]);
    check("said, with its name", has(psk_rec_deleted(PSK_RDEL_LEFT, NAME, foreign, b, sizeof(b)), foreign) && has(b, "THE FOLDER " NAME " STAYS") &&
                                     has(psk_rec_deleted(PSK_RDEL_WRITING, NAME, NULL, b, sizeof(b)), "STILL BEING WRITTEN") &&
                                     has(psk_rec_deleted(PSK_RDEL_FAILED, NAME, NULL, b, sizeof(b)), "NOT ALL OF IT") &&
                                     psk_rec_deleted(PSK_RDEL_GONE, NAME, NULL, b, sizeof(b))[0] == '\0');
    n = psk_files_list(list, 16, PSK_FILES_RECORDINGS, &t);
    check("and what is left is no recording", n == 1 && strcmp(list[0].name, "recording-0007") == 0);
    check("never a file, a link, a path or another name",
          psk_rec_delete("recording-0009", NULL, now, NULL, 0) == PSK_RDEL_FAILED &&
              psk_rec_delete("recording-0010", NULL, now, NULL, 0) == PSK_RDEL_FAILED &&
              psk_rec_delete("../recording-1", NULL, now, NULL, 0) == PSK_RDEL_FAILED &&
              psk_rec_delete("capture-20261212-100000.pcap", NULL, now, NULL, 0) == PSK_RDEL_FAILED &&
              psk_rec_delete(NULL, NULL, now, NULL, 0) == PSK_RDEL_FAILED && exists("recording-0009") &&
              exists("capture-20261212-100000.pcap"));
    snprintf(b, sizeof(b), "rm -rf '%.*s'", (int)(strlen(caps) - strlen("/Captures")), caps);
    if (system(b) != 0) {
        printf("note: could not remove %s\n", caps);
    }
}

int main(void)
{
    setenv("TZ", "UTC", 1);
    tzset();
    test_model();
    test_setup();
    test_panel();
    test_views();
    test_then();
    test_now();
    test_views_answered();
    test_events();
    test_heads();
    test_folder();
    check("no verdict word in RECORDER's words", verdicts == 0);
    printf("psk_rec_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
