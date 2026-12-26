/*
 * PacketShark RECORDER in words. See psk_rec.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_rec.h"

#include "psk_flow.h"
#include "psk_net.h"
#include "psk_port.h"
#include "psk_xout.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define DOT " \xc2\xb7 "
#define CLOCK_SET_FROM 1735689600 /* 2025-01-01, as psk_saves.c */

/* The journal's notes and a bucket's flags as `hist.evt` and `hist.col`
 * carry them: the journal header's values, which the app does not include (it
 * takes nothing of the capture library but the protocol). The test holds
 * each equal to its own. */
enum {
    RN_CLOCK_STEP = 1,
    RN_HOLD_ON,
    RN_HOLD_OFF,
    RN_SHED_ON,
    RN_SHED_OFF,
    RN_UNWRITTEN,
    RN_PROTECT_FULL
};
#define RB_LOSS_UNKNOWN 0x01u
#define RB_SHED 0x02u
#define RB_HOLD 0x04u

/* ---- small helpers -------------------------------------------------------------------------- */

/* A part of a line, after a middle dot when it is not the first; never past
 * the end. */
static void part(char *buf, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void part(char *buf, size_t n, const char *fmt, ...)
{
    size_t len = strlen(buf);
    va_list ap;

    if (len + 1 >= n) {
        return;
    }
    if (len) {
        len += (size_t)snprintf(buf + len, n - len, DOT);
        if (len + 1 >= n) {
            return;
        }
    }
    va_start(ap, fmt);
    vsnprintf(buf + len, n - len, fmt, ap);
    va_end(ap);
}

/* More words at the end of a buffer, as they are. */
static void more(char *buf, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void more(char *buf, size_t n, const char *fmt, ...)
{
    size_t len = strlen(buf);
    va_list ap;

    if (len + 1 >= n) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf + len, n - len, fmt, ap);
    va_end(ap);
}

/* "1 PACKET", "48 417 PACKETS". */
static const char *count_of(uint64_t v, const char *one, const char *many, char *buf, size_t n)
{
    char c[32];

    snprintf(buf, n, "%s %s", psk_fmt_count(v, c, sizeof(c)), v == 1 ? one : many);
    return buf;
}

/* A length as a clock: "1:12:33", "04:13". */
static const char *elapsed(uint64_t ms, char *buf, size_t n)
{
    return psk_fmt_elapsed(ms, buf, n);
}

const char *psk_rec_span(uint64_t s, char *buf, size_t buflen)
{
    uint64_t h = s / 3600u;
    uint64_t m = s / 60u % 60u;

    if (s < 60u) {
        snprintf(buf, buflen, "%u S", (unsigned)s);
    } else if (h == 0) {
        snprintf(buf, buflen, "%u MIN", (unsigned)m);
    } else if (h >= 48u) {
        snprintf(buf, buflen, "%llu DAYS", (unsigned long long)(h / 24u));
    } else if (m == 0) {
        snprintf(buf, buflen, "%u H", (unsigned)h);
    } else {
        snprintf(buf, buflen, "%u H %u MIN", (unsigned)h, (unsigned)m);
    }
    return buf;
}

/* ---- what a recording is asked for ------------------------------------------------------------ */

static const struct {
    uint32_t s;
    const char *word;
} durs[PSK_REC_DURS] = { { 3600u, "1 H" }, { 14400u, "4 H" }, { 28800u, "8 H" }, { 86400u, "24 H" } };

/* MiB nearest the round figure the chip says (477 MiB is 500.2 MB). */
static const struct {
    uint32_t mib;
    const char *word;
} budgets[PSK_REC_BUDGETS] = { { 95u, "100 MB" },  { 238u, "250 MB" },  { 477u, "500 MB" },
                               { 954u, "1 GB" },   { 1907u, "2 GB" },   { 3815u, "4 GB" } };

static const uint32_t rates[PSK_REC_RATES] = { 100u, 1000u, 8000u };

void psk_rec_setup_init(struct psk_rec_setup *r)
{
    memset(r, 0, sizeof(*r));
    r->dur = PSK_REC_DUR_FIRST;
    r->budget = PSK_REC_BUDGET_FIRST;
    r->roll = PPC_REC_ROLL;
}

uint32_t psk_rec_dur_s(unsigned i)
{
    return durs[i < PSK_REC_DURS ? i : PSK_REC_DUR_FIRST].s;
}

const char *psk_rec_dur_word(unsigned i)
{
    return i < PSK_REC_DURS ? durs[i].word : "";
}

uint32_t psk_rec_budget_mib(unsigned i)
{
    return budgets[i < PSK_REC_BUDGETS ? i : PSK_REC_BUDGET_FIRST].mib;
}

const char *psk_rec_budget_word(unsigned i)
{
    return i < PSK_REC_BUDGETS ? budgets[i].word : "";
}

static uint64_t budget_bytes(unsigned i)
{
    return (uint64_t)psk_rec_budget_mib(i) * 1024u * 1024u;
}

const char *psk_rec_budget_text(uint64_t bytes, char *buf, size_t buflen)
{
    unsigned i;

    for (i = 0; i < PSK_REC_BUDGETS; i++) {
        if (bytes == budget_bytes(i)) {
            snprintf(buf, buflen, "%s", budgets[i].word);
            return buf;
        }
    }
    return psk_fmt_bytes(bytes, buf, buflen);
}

const char *psk_rec_full_word(unsigned roll)
{
    return roll == PPC_REC_ROLL ? "KEEP THE NEWEST" : "STOP";
}

const char *psk_rec_full_sub(unsigned roll)
{
    if (roll == PPC_REC_ROLL) {
        return "ITS OWN OLDEST PACKETS ARE REMOVED TO MAKE ROOM" DOT "THEIR TIME STAYS ON THE TIMELINE AS SUMMARY "
               "ONLY" DOT "THE MINUTE EITHER SIDE OF A MARK GOES LAST, FOR UP TO HALF THE STORAGE";
    }
    return "THE RECORDING ENDS AND KEEPS WHAT IT HAS" DOT "NOTHING IS REMOVED";
}

unsigned psk_rec_budgets(uint64_t free_bytes, bool known)
{
    unsigned mask = 0;
    unsigned n = 0;
    unsigned i;

    for (i = PSK_REC_BUDGETS; i-- > 0 && n < 5;) {
        if (!known || (free_bytes > PPC_REC_RESERVE && budget_bytes(i) <= free_bytes - PPC_REC_RESERVE)) {
            mask |= 1u << i;
            n++;
        }
    }
    return mask;
}

void psk_rec_fit(struct psk_rec_setup *r, uint64_t free_bytes, bool known)
{
    unsigned mask = psk_rec_budgets(free_bytes, known);
    unsigned i;

    if (mask == 0 || (mask & (1u << r->budget))) {
        return;
    }
    for (i = r->budget; i-- > 0;) {
        if (mask & (1u << i)) {
            r->budget = (uint8_t)i;
            return;
        }
    }
    for (i = 0; i < PSK_REC_BUDGETS; i++) {
        if (mask & (1u << i)) {
            r->budget = (uint8_t)i;
            return;
        }
    }
}

uint64_t psk_rec_lasts_s(uint32_t budget_mib, uint32_t pps)
{
    uint64_t bytes = (uint64_t)budget_mib * 1024u * 1024u;

    if (pps == 0 || bytes <= PSK_REC_JOURNAL) {
        return 0;
    }
    return (bytes - PSK_REC_JOURNAL) / ((uint64_t)pps * PSK_REC_PKT_BYTES);
}

uint32_t psk_rec_rate(unsigned i)
{
    return i < PSK_REC_RATES ? rates[i] : 0;
}

void psk_rec_lasts_line(const struct psk_rec_setup *r, unsigned i, char *rate, size_t rn, char *lasts, size_t ln)
{
    uint32_t pps = psk_rec_rate(i);
    uint64_t s = psk_rec_lasts_s(psk_rec_budget_mib(r->budget), pps);
    char c[32];

    snprintf(rate, rn, "%s PKT/S", psk_fmt_count(pps, c, sizeof(c)));
    if (s >= psk_rec_dur_s(r->dur)) {
        snprintf(lasts, ln, "ALL %s FIT", psk_rec_dur_word(r->dur));
    } else if (r->roll == PPC_REC_ROLL) {
        snprintf(lasts, ln, "THE NEWEST %s", psk_rec_span(s, c, sizeof(c)));
    } else {
        snprintf(lasts, ln, "FULL AFTER %s", psk_rec_span(s, c, sizeof(c)));
    }
}

const char *psk_rec_lasts_note(char *buf, size_t buflen)
{
    snprintf(buf, buflen, "AN ESTIMATE" DOT "%u BYTES A PACKET, HEADERS ONLY", (unsigned)PSK_REC_PKT_BYTES);
    return buf;
}

const char *psk_rec_row(const struct psk_rec_setup *r, bool air, char *buf, size_t buflen)
{
    if (air) {
        snprintf(buf, buflen, "NOT FOR AIR");
    } else if (!r->on) {
        snprintf(buf, buflen, "OFF");
    } else {
        snprintf(buf, buflen, "%s" DOT "%s", psk_rec_dur_word(r->dur), psk_rec_budget_word(r->budget));
    }
    return buf;
}

const char *psk_rec_start_word(const struct psk_rec_setup *r, bool air)
{
    return r->on && !air ? "START RECORDING" : "START CAPTURE";
}

static const char *hours(unsigned dur)
{
    static const char *const w[PSK_REC_DURS] = { "1 hour", "4 hours", "8 hours", "24 hours" };

    return w[dur < PSK_REC_DURS ? dur : PSK_REC_DUR_FIRST];
}

const char *psk_rec_privacy(const struct psk_rec_setup *r, char *buf, size_t buflen)
{
    snprintf(buf, buflen,
             "The next capture is recorded to the card, in a folder of its own in Captures: the headers of its "
             "packets, no payload, and who talked to whom at which minute. It ends after %s at the latest and takes "
             "at most %s; when that is full %s. The recording stays there when you leave, until you delete it. "
             "Nothing is sent anywhere; files in /root can be read over SSH on this image until a device password "
             "is set.",
             hours(r->dur), psk_rec_budget_word(r->budget),
             r->roll == PPC_REC_ROLL ? "its own oldest packets are removed for new ones" : "it ends");
    return buf;
}

/* The day a moment is on, against now: 0 today, 1 tomorrow, -1 yesterday,
 * 2 any other; -2 when a clock is not set. */
static int day_of(int64_t at, int64_t now, struct tm *t)
{
    time_t a = (time_t)at;
    time_t n = (time_t)now;
    struct tm x;

    if (at < CLOCK_SET_FROM || !localtime_r(&a, t)) {
        return -2;
    }
    if (now < CLOCK_SET_FROM) {
        return 2;
    }
    if (localtime_r(&n, &x) && x.tm_year == t->tm_year && x.tm_yday == t->tm_yday) {
        return 0;
    }
    n = (time_t)(now + 86400);
    if (localtime_r(&n, &x) && x.tm_year == t->tm_year && x.tm_yday == t->tm_yday) {
        return 1;
    }
    n = (time_t)(now - 86400);
    if (localtime_r(&n, &x) && x.tm_year == t->tm_year && x.tm_yday == t->tm_yday) {
        return -1;
    }
    return 2;
}

const char *psk_rec_until(const struct psk_rec_setup *r, int64_t now, char *buf, size_t buflen)
{
    struct tm t;
    int d = day_of(now + (int64_t)psk_rec_dur_s(r->dur), now, &t);

    if (now < CLOCK_SET_FROM || d == -2) {
        snprintf(buf, buflen, "ENDS AFTER %s, OR WHEN YOU STOP IT", psk_rec_dur_word(r->dur));
    } else {
        snprintf(buf, buflen, "ENDS AT %02d:%02d%s, OR WHEN YOU STOP IT", t.tm_hour, t.tm_min,
                 d == 0 ? "" : " TOMORROW");
    }
    return buf;
}

const char *psk_rec_room(uint64_t free_bytes, bool known, bool *warn, char *buf, size_t buflen)
{
    char f[32];
    char k[16];

    *warn = false;
    snprintf(k, sizeof(k), "%u MB", (unsigned)(PPC_REC_RESERVE / 1000000u));
    if (!known) {
        snprintf(buf, buflen, "FREE SPACE NOT KNOWN" DOT "%s ALWAYS LEFT FREE", k);
        return buf;
    }
    if (psk_rec_budgets(free_bytes, true) == 0) {
        *warn = true;
        snprintf(buf, buflen, "! NO ROOM FOR A RECORDING" DOT "%s FREE ON THE CARD" DOT "IT NEEDS %s BESIDE THE %s "
                              "ALWAYS LEFT FREE",
                 psk_fmt_bytes(free_bytes, f, sizeof(f)), budgets[0].word, k);
        return buf;
    }
    snprintf(buf, buflen, "%s FREE ON THE CARD" DOT "%s ALWAYS LEFT FREE", psk_fmt_bytes(free_bytes, f, sizeof(f)), k);
    return buf;
}

const char *psk_rec_taken(const struct psk_files_totals *t, char *buf, size_t buflen)
{
    char b[32];

    if (!t || t->recordings == 0) {
        snprintf(buf, buflen, "NO RECORDING ON THE CARD YET");
    } else {
        snprintf(buf, buflen, "%u RECORDING%s %s %s NOW", (unsigned)t->recordings, t->recordings == 1 ? "" : "S",
                 t->recordings == 1 ? "TAKES" : "TAKE", psk_fmt_bytes(t->rec_bytes, b, sizeof(b)));
    }
    return buf;
}

unsigned psk_rec_holds(bool full, char lines[][PSK_REC_LINE], bool *warn, unsigned max)
{
    unsigned n = 0;

    if (max < 3) {
        return 0;
    }
    warn[0] = warn[1] = warn[2] = false;
    snprintf(lines[n++], PSK_REC_LINE, "HEADERS AND NETWORK PLUMBING ONLY, NO PAYLOAD");
    snprintf(lines[n++], PSK_REC_LINE,
             "ITS WHOLE LENGTH IN COUNTS, ADDRESSES, EVENTS AND MARKS" DOT "NO DNS NAMES");
    if (full) {
        warn[n] = true;
        snprintf(lines[n++], PSK_REC_LINE, "! STORED BYTES IS FULL NOW" DOT "TURN ON SETS IT BACK TO HEADERS");
    }
    return n;
}

unsigned psk_rec_where(char lines[][PSK_REC_LINE], unsigned max)
{
    if (max < 2) {
        return 0;
    }
    snprintf(lines[0], PSK_REC_LINE, "A FOLDER OF ITS OWN IN CAPTURES ON THIS DEVICE" DOT "NOTHING IS SENT");
    snprintf(lines[1], PSK_REC_LINE, "FILES WIRESHARK OPENS" DOT "READABLE OVER SSH ON THIS IMAGE");
    return 2;
}

unsigned psk_rec_runs(char lines[][PSK_REC_LINE], unsigned max)
{
    if (max < 1) {
        return 0;
    }
    snprintf(lines[0], PSK_REC_LINE,
             "A LINK THAT GOES ENDS THE RECORDING" DOT "SO DOES LEAVING PACKETSHARK, UNLESS KEEP RUNNING WHEN I LEAVE IS ON");
    return 1;
}

const char *psk_rec_word(unsigned w)
{
    static const char *const words[PSK_REC_WORDS] = {
        "Record to the card",
        "DURATION",
        "STORAGE",
        "WHEN FULL",
        "HOW LONG IT LASTS",
        "WHAT IT HOLDS",
        "WHERE",
        "WHILE IT RUNS",
        "KEEP OFF",
        "TURN OFF",
        "TURN ON",
        "DONE",
        "RECORDING",
        "TIMELINE",
        "Timeline",
        "BACK",
        "TRAFFIC" DOT "BIT/S",
        "WHAT HAPPENED THEN",
        "EVENTS AND MARKS",
        "BUSIEST FLOWS THEN",
        "OPEN THESE PACKETS",
        "OPENING",
        "WHAT THIS CAN AND CANNOT TELL",
        "OPEN TIMELINE",
        "RECORDING",
        "RECORDING IS TURNED OFF" DOT "AIR IS NOT RECORDED",
        "RECORDED",
        "READING",
    };

    return w < PSK_REC_WORDS ? words[w] : "";
}

/* ---- while it runs, and how it ended -------------------------------------------------------- */

const char *psk_rec_end_text(const struct ppc_evt_rec *r, char *buf, size_t buflen)
{
    char b[32];

    switch (r->why) {
    case PPC_REC_END_USER:
        snprintf(buf, buflen, "ENDED BY YOU");
        break;
    case PPC_REC_END_LIMIT:
        snprintf(buf, buflen, "ENDED AFTER ITS %s", psk_rec_span(r->limit_s, b, sizeof(b)));
        break;
    case PPC_REC_END_BUDGET:
        snprintf(buf, buflen, "ENDED: ITS %s ARE FULL", psk_rec_budget_text(r->budget, b, sizeof(b)));
        break;
    case PPC_REC_END_NOSPACE:
        snprintf(buf, buflen, "ENDED: THE CARD HAD NO ROOM LEFT FOR IT");
        break;
    case PPC_REC_END_IO:
        snprintf(buf, buflen, "ENDED: THE CARD COULD NOT BE WRITTEN");
        break;
    case PPC_REC_END_LINK:
        snprintf(buf, buflen, "ENDED: THE LINK WENT");
        break;
    case PPC_REC_END_LEFT:
        snprintf(buf, buflen, "ENDED: PACKETSHARK WAS LEFT");
        break;
    case PPC_REC_END_HELPER:
        snprintf(buf, buflen, "ENDED: THE CAPTURE HELPER STOPPED");
        break;
    case PPC_REC_END_SOURCE:
        snprintf(buf, buflen, "ENDED WITH ITS SOURCE");
        break;
    case PPC_REC_END_INTERRUPTED:
        snprintf(buf, buflen, "INTERRUPTED: NO END WAS WRITTEN");
        break;
    default:
        snprintf(buf, buflen, "%s", "");
        break;
    }
    return buf;
}

unsigned psk_rec_end_sev(unsigned why)
{
    switch (why) {
    case PPC_REC_END_NOSPACE:
    case PPC_REC_END_IO:
    case PPC_REC_END_LINK:
    case PPC_REC_END_HELPER:
    case PPC_REC_END_INTERRUPTED:
        return PSK_SEV_WARN;
    default:
        return PSK_SEV_NOTE;
    }
}

static void panel_line(struct psk_rec_panel *p, bool warn, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void panel_line(struct psk_rec_panel *p, bool warn, const char *fmt, ...)
{
    va_list ap;

    if (p->n >= PSK_REC_PANEL_LINES) {
        return;
    }
    /* status_warn always with `!` and words (DS §59.2) */
    snprintf(p->line[p->n], sizeof(p->line[0]), "%s", warn ? "! " : "");
    va_start(ap, fmt);
    vsnprintf(p->line[p->n] + strlen(p->line[p->n]), sizeof(p->line[0]) - strlen(p->line[p->n]), fmt, ap);
    va_end(ap);
    p->warn[p->n++] = warn;
}

/* Since when packets are kept, and what that leaves out. */
static void kept_line(const struct psk_model *m, struct psk_rec_panel *p, bool ended)
{
    const struct ppc_evt_rec *r = &m->rc;
    char a[32];
    char b[32];

    if (r->packets_kept == 0) {
        panel_line(p, false, ended ? "NO PACKET WAS KEPT" : "NO PACKET KEPT YET");
    } else if (r->segs_gone && r->kept_from_ms == UINT32_MAX) {
        /* the oldest kept is told without a mark's: there are no others */
        panel_line(p, false, "%s KEPT, AROUND MARKS ALONE" DOT "SUMMARY ONLY ELSEWHERE",
                   count_of(r->packets_kept, "PACKET", "PACKETS", a, sizeof(a)));
    } else if (r->segs_gone == 0) {
        panel_line(p, false, "%s%s KEPT", r->packets_unwritten ? "" : "ALL ",
                   count_of(r->packets_kept, "PACKET", "PACKETS", a, sizeof(a)));
    } else {
        uint32_t len = r->elapsed_ms > r->kept_from_ms ? r->elapsed_ms - r->kept_from_ms : 0;

        panel_line(p, false, "PACKETS KEPT SINCE %s, THE NEWEST %s" DOT "SUMMARY ONLY BEFORE THAT%s",
                   psk_rec_clock(psk_rec_start_wall(m, r->name), r->kept_from_ms, false, a, sizeof(a)),
                   psk_rec_span(len / 1000u, b, sizeof(b)), r->segs_protected ? ", BUT FOR MARKS" : "");
    }
}

/* Packets that were stored in memory and not written, and why: a card that
 * was behind, or one that took no more. */
static const char *unwritten(const struct ppc_evt_rec *r, char *buf, size_t buflen)
{
    char a[48];

    snprintf(buf, buflen, "%s NOT WRITTEN: %s", count_of(r->packets_unwritten, "PACKET", "PACKETS", a, sizeof(a)),
             r->why == PPC_REC_END_NOSPACE || r->why == PPC_REC_END_IO ? "THE CARD TOOK NO MORE" : "THE CARD WAS BEHIND");
    return buf;
}

void psk_rec_panel(const struct psk_model *m, struct psk_rec_panel *p)
{
    const struct ppc_evt_rec *r = &m->rc;
    char a[96];
    char b[32];

    memset(p, 0, sizeof(*p));
    p->ended = r->phase != PPC_RECP_ON;
    elapsed(r->elapsed_ms, p->hero, sizeof(p->hero));
    if (r->limit_s) {
        uint64_t pm = (uint64_t)r->elapsed_ms / r->limit_s;

        p->permille = (uint16_t)(pm > 1000u ? 1000u : pm);
    }
    psk_fmt_bytes(r->bytes_kept, p->size, sizeof(p->size));
    if (!p->ended) {
        snprintf(p->hero_cap, sizeof(p->hero_cap), "OF %s", psk_rec_span(r->limit_s, b, sizeof(b)));
        snprintf(p->size_cap, sizeof(p->size_cap), "OF %s", psk_rec_budget_text(r->budget, b, sizeof(b)));
        if (m->state == PPC_STATE_HOLD) {
            panel_line(p, false, "HOLD" DOT "NOTHING IS RECORDED NOW");
        }
        kept_line(m, p, false);
        /* The card: what it already cost first, then whether it keeps up. */
        if (r->packets_unwritten) {
            panel_line(p, true, "%s", unwritten(r, a, sizeof(a)));
        } else if (r->behind >= 500u) {
            panel_line(p, false, "THE CARD IS BEHIND" DOT "NOTHING IS LOST YET");
        } else {
            panel_line(p, false, "THE CARD KEEPS UP");
        }
        if (r->roll != PPC_REC_ROLL) {
            panel_line(p, false, "WHEN FULL: IT ENDS");
        } else if (r->segs_protected) {
            panel_line(p, false, "WHEN FULL: KEEPS THE NEWEST" DOT "%s KEPT FOR MARKS",
                       count_of(r->segs_protected, "FILE", "FILES", a, sizeof(a)));
        } else {
            panel_line(p, false, "WHEN FULL: KEEPS THE NEWEST");
        }
        snprintf(p->go, sizeof(p->go), "ITS WHOLE LENGTH SO FAR, EVENTS AND MARKS");
        return;
    }
    snprintf(p->hero_cap, sizeof(p->hero_cap), "RECORDED");
    snprintf(p->size_cap, sizeof(p->size_cap), "KEPT");
    psk_rec_end_text(r, a, sizeof(a));
    if (a[0]) {
        panel_line(p, psk_rec_end_sev(r->why) == PSK_SEV_WARN, "%s", a);
    }
    if (r->phase == PPC_RECP_ENDING) {
        panel_line(p, false, "ITS LAST FILE IS BEING CLOSED");
    } else if (r->phase == PPC_RECP_FAILED) {
        panel_line(p, true, "NOT ALL OF IT COULD BE WRITTEN" DOT "WHAT IS ON THE CARD STANDS");
    }
    kept_line(m, p, true);
    if (r->packets_unwritten) {
        panel_line(p, true, "%s", unwritten(r, a, sizeof(a)));
    }
    if (r->phase == PPC_RECP_DONE || r->phase == PPC_RECP_FAILED) {
        panel_line(p, false, "IN CAPTURES ON THIS DEVICE" DOT "%s", r->name);
    }
    snprintf(p->go, sizeof(p->go), "ITS WHOLE LENGTH, AND THE PACKETS IT KEEPS");
}

const char *psk_rec_later(const struct psk_model *m)
{
    return psk_model_recording(m)
               ? "Leaving PacketShark ends the recording. What it has by then stays in Captures on this device."
               : "The recording is in Captures on this device. Leaving PacketShark removes what is in memory; the "
                 "recording stays.";
}

const char *psk_rec_error_text(void)
{
    return "The capture helper stopped while it was recording. The packets it held in memory went with it. The "
           "recording's own writer closes its files: it is in Captures on this device, up to the last few seconds.";
}

void psk_rec_awake(const struct psk_model *m, char *title, size_t tn, char *body, size_t bn)
{
    char a[96];
    char b[32];

    if (!psk_model_recording(m)) {
        psk_rec_end_text(&m->rc, a, sizeof(a));
        snprintf(title, tn, "The recording has ended");
        snprintf(body, bn, "%s" DOT "WHILE THE SCREEN WAS OFF", a[0] ? a : "ENDED: THE CAPTURE HELPER STOPPED");
        return;
    }
    snprintf(title, tn, "%s" DOT "%s OF %s", m->state == PPC_STATE_HOLD ? "Recording on hold" : "Recording",
             elapsed(m->rc.elapsed_ms, a, sizeof(a)), psk_rec_span(m->rc.limit_s, b, sizeof(b)));
    snprintf(body, bn, "It went on while the screen was off. Leaving PacketShark ends it.");
}

const char *psk_rec_hint(const struct psk_model *m, const char *iface, char *buf, size_t buflen)
{
    if (!psk_model_recording(m) || (m->state != PPC_STATE_CAPTURING && m->state != PPC_STATE_HOLD)) {
        snprintf(buf, buflen, "%s", "");
    } else {
        snprintf(buf, buflen, "RECORDING" DOT "%s%s", iface, m->state == PPC_STATE_HOLD ? DOT "HOLD" : "");
    }
    return buf;
}

const char *psk_rec_ask_title(unsigned ask, const struct psk_model *m)
{
    switch (ask) {
    case PSK_REC_ASK_LEAVE:
        return psk_model_recording(m) ? "Leave and end the recording?" : "Leave PacketShark?";
    case PSK_REC_ASK_TURN:
        return "Turn the screen after the recording?";
    case PSK_REC_ASK_OPEN:
        return "Open this stretch?";
    default:
        return "Close this capture?";
    }
}

const char *psk_rec_ask_text(unsigned ask, const struct psk_model *m, char *buf, size_t buflen)
{
    const struct ppc_evt_rec *r = &m->rc;
    bool runs = psk_model_recording(m);
    char a[32];
    char b[32];

    buf[0] = '\0';
    if (runs) {
        snprintf(buf, buflen,
                 "%s ends it after %s of its %s. What it has by then, %s, is closed whole and stays in Captures on "
                 "this device: its timeline, its events and marks, and the packets it keeps. ",
                 ask == PSK_REC_ASK_TURN ? "Turning the screen now" : "Leaving PacketShark",
                 elapsed(r->elapsed_ms, a, sizeof(a)), hours(r->limit_s <= 3600u ? 0 : r->limit_s <= 14400u ? 1 : r->limit_s <= 28800u ? 2 : 3),
                 psk_fmt_bytes(r->bytes_kept, b, sizeof(b)));
    } else {
        snprintf(buf, buflen, "The recording stays in Captures on this device, with its timeline and the packets it "
                              "keeps. ");
        if (r->phase == PPC_RECP_ENDING) {
            more(buf, buflen, "Its last file is still being closed, and is closed whole without PacketShark. ");
        }
    }
    if (ask == PSK_REC_ASK_OPEN) {
        more(buf, buflen,
             "The stretch is read from the card into memory, in place of the capture that is there: its newest "
             "packets and the tables of the whole session go.");
    } else {
        more(buf, buflen, "What is only in memory goes: the tables of the whole session.");
    }
    if (ask == PSK_REC_ASK_TURN) {
        more(buf, buflen, " KEEP RECORDING leaves the screen as it is until the capture ends.");
    }
    return buf;
}

const char *psk_rec_ask_go(unsigned ask)
{
    static const char *const go[PSK_REC_ASKS] = { "LEAVE", "CLOSE", "TURN NOW", "OPEN" };

    return ask < PSK_REC_ASKS ? go[ask] : "";
}

const char *psk_rec_refusal(const char *code, bool opening)
{
    static const struct {
        const char *code;
        const char *start;
        const char *open;
    } map[] = {
        { "nospace", "NOT STARTED: NOT ENOUGH ROOM ON THE CARD FOR THE RECORDING", NULL },
        { "nodir", "NOT STARTED: THE CAPTURES FOLDER CANNOT BE USED", "NOT OPENED: THE CAPTURES FOLDER CANNOT BE USED" },
        { "io", "NOT STARTED: THE CARD COULD NOT BE WRITTEN", "NOT OPENED: THE CARD COULD NOT BE READ" },
        { "privilege", "NOT STARTED: THE RECORDING'S WRITER COULD NOT LET GO OF ITS RIGHTS", NULL },
        { "nofile", NULL, "NOT OPENED: THE RECORDING IS NOT THERE" },
        { "notours", NULL, "NOT OPENED: NOT A FOLDER PACKETSHARK MADE" },
        { "unsafe", NULL, "NOT OPENED: NOT A PLAIN FOLDER ONLY PACKETSHARK MAY WRITE" },
        { "busy", NULL, "NOT OPENED: IT IS STILL BEING WRITTEN" },
        { "badfile", NULL, "NOT OPENED: ITS JOURNAL IS DAMAGED OR NOT ONE" },
        { "toolarge", NULL, "NOT OPENED: LARGER THAN A RECORDING CAN BE" },
        { "nohist", NULL, "NOT OPENED: IT HAS NO TIMELINE" },
        { "nomem", NULL, "NOT OPENED: NOT ENOUGH MEMORY FOR IT" },
        { "badarg", NULL, "NOT OPENED: NOT A RECORDING'S NAME" },
        { "empty", NULL, "NOT OPENED: NO PACKET OF THE STRETCH IS ON THE CARD" },
    };
    unsigned i;

    for (i = 0; code && i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(code, map[i].code) == 0) {
            return opening ? map[i].open : map[i].start;
        }
    }
    return NULL;
}

#define FLOWS_MS 60000u /* a record of the busiest flows (the journal's PPC_RJ_FLOWS_MS; held by the test) */

/* ---- the timeline: its views ------------------------------------------------------------------ */

#define WHOLE_MIN 60u /* a short recording is drawn on ten minutes, not stretched */

const char *psk_rec_zoom_word(unsigned zoom)
{
    static const char *const words[PSK_RZOOMS] = { "WHOLE", "2 H", "20 MIN" };

    return zoom < PSK_RZOOMS ? words[zoom] : "";
}

unsigned psk_rec_zooms(uint32_t dur_ms)
{
    return (1u << PSK_RZ_WHOLE) | (dur_ms > 3u * 3600000u ? 1u << PSK_RZ_HOURS : 0u) |
           (dur_ms > 30u * 60000u ? 1u << PSK_RZ_MINUTES : 0u);
}

static uint32_t buckets_of(uint32_t dur_ms)
{
    return dur_ms / PSK_REC_BUCKET_MS + (dur_ms % PSK_REC_BUCKET_MS ? 1u : 0u);
}

void psk_rec_view_at(uint32_t dur_ms, unsigned zoom, uint32_t at_ms, struct psk_rec_view *v)
{
    uint32_t span;
    uint32_t end;

    memset(v, 0, sizeof(*v));
    if (zoom >= PSK_RZOOMS || !(psk_rec_zooms(dur_ms) & (1u << zoom))) {
        zoom = PSK_RZ_WHOLE;
    }
    v->zoom = (uint8_t)zoom;
    if (zoom == PSK_RZ_WHOLE) {
        uint32_t b = buckets_of(dur_ms);
        uint32_t k;

        b = b < WHOLE_MIN ? WHOLE_MIN : b > PSK_REC_BUCKETS ? PSK_REC_BUCKETS : b;
        k = (b + PPC_HIST_COLS - 1u) / PPC_HIST_COLS;
        /* A question past what a history holds is answered as far as it
         * goes, and its columns would be no whole buckets any more: at the
         * end of a day a few more buckets a column, not the last ones cut. */
        while ((b + k - 1u) / k * k > PSK_REC_BUCKETS) {
            k++;
        }
        v->col_ms = k * PSK_REC_BUCKET_MS;
        v->cols = (b + k - 1u) / k;
        v->to_ms = v->cols * v->col_ms;
        return;
    }
    v->col_ms = zoom == PSK_RZ_HOURS ? 60000u : PSK_REC_BUCKET_MS;
    v->cols = PPC_HIST_COLS;
    span = v->cols * v->col_ms;
    /* the recording's end, as whole columns */
    end = (dur_ms / v->col_ms + (dur_ms % v->col_ms ? 1u : 0u)) * v->col_ms;
    end = end < span ? span : end;
    v->from_ms = at_ms > span / 2u ? (at_ms - span / 2u) / v->col_ms * v->col_ms : 0;
    if (v->from_ms > end - span) {
        v->from_ms = end - span;
    }
    v->to_ms = v->from_ms + span;
}

void psk_rec_view_to(uint32_t dur_ms, uint32_t at_ms, struct psk_rec_view *v)
{
    uint32_t span = v->to_ms - v->from_ms;
    uint32_t centre;

    if (v->zoom == PSK_RZ_WHOLE || span == 0 || (at_ms >= v->from_ms && at_ms < v->to_ms)) {
        return;
    }
    centre = v->from_ms + span / 2u;
    if (at_ms < v->from_ms) {
        centre = centre > span / 2u ? centre - span / 2u : 0;
        centre = at_ms + span / 2u < centre ? at_ms : centre;
    } else {
        centre += span / 2u;
        centre = at_ms > centre + span / 2u - 1u ? at_ms : centre;
    }
    psk_rec_view_at(dur_ms, v->zoom, centre, v);
}

static uint32_t held(uint32_t dur_ms, uint32_t at_ms)
{
    return dur_ms == 0 ? 0 : at_ms >= dur_ms ? dur_ms - 1u : at_ms;
}

void psk_rec_sel(const struct psk_rec_view *v, uint32_t dur_ms, uint32_t at_ms, uint32_t *from_ms, uint32_t *to_ms)
{
    uint32_t end = buckets_of(dur_ms ? dur_ms : 1u) * PSK_REC_BUCKET_MS;
    uint32_t w;
    uint32_t i;

    if (v->cols == 0 || v->col_ms == 0) {
        *from_ms = 0;
        *to_ms = end;
        return;
    }
    at_ms = held(dur_ms, at_ms);
    at_ms = at_ms < v->from_ms ? v->from_ms : at_ms >= v->to_ms ? v->to_ms - 1u : at_ms;
    w = (PSK_REC_SEL_MS + v->col_ms - 1u) / v->col_ms;
    w = w > v->cols ? v->cols : w;
    i = (at_ms - v->from_ms) / v->col_ms;
    i = i > (w - 1u) / 2u ? i - (w - 1u) / 2u : 0;
    i = i > v->cols - w ? v->cols - w : i;
    *from_ms = v->from_ms + i * v->col_ms;
    *to_ms = *from_ms + w * v->col_ms;
    if (*to_ms > end) {
        *to_ms = end;
        if (*from_ms >= end) {
            *from_ms = end - PSK_REC_BUCKET_MS;
        }
    }
}

uint32_t psk_rec_step(const struct psk_rec_view *v, uint32_t dur_ms, uint32_t at_ms, int dir)
{
    uint32_t by = v->col_ms ? v->col_ms : PSK_REC_BUCKET_MS;

    if (dir < 0) {
        return at_ms > by ? at_ms - by : 0;
    }
    return held(dur_ms, at_ms + by);
}

static uint32_t col_ms_of(const struct psk_hist *h)
{
    return h->head.cols ? (h->head.to_ms - h->head.from_ms) / h->head.cols : 0;
}

static uint32_t col_at(const struct psk_hist *h, uint32_t i)
{
    return h->head.from_ms + i * col_ms_of(h) + col_ms_of(h) / 2u;
}

uint32_t psk_rec_first_at(const struct psk_hist *h)
{
    uint32_t n = h->head.cols < PPC_HIST_COLS ? h->head.cols : PPC_HIST_COLS;
    uint32_t i;

    for (i = n; i-- > 0;) {
        if (h->col[i].marks) {
            return held(h->head.dur_ms, col_at(h, i));
        }
    }
    for (i = n; i-- > 0;) {
        if (h->col[i].warns) {
            return held(h->head.dur_ms, col_at(h, i));
        }
    }
    return held(h->head.dur_ms, UINT32_MAX);
}

uint32_t psk_rec_anchor(const struct psk_hist_evts *v, uint32_t from_ms, uint32_t to_ms, uint32_t at_ms)
{
    uint32_t best = at_ms;
    int rank = 0;
    uint32_t i;

    for (i = 0; i < v->n && i < PPC_HIST_EVT_PAGE; i++) {
        const struct ppc_evt_hist_evt *e = &v->e[i];
        int r = e->what == PPC_HW_MARK ? 2 : e->what == PPC_HW_EVENT ? (e->sev == PPC_NS_WARN ? 3 : 1) : 0;

        if (e->t_ms >= from_ms && e->t_ms < to_ms && r > rank) {
            rank = r;
            best = e->t_ms;
        }
    }
    return best;
}

uint32_t psk_rec_near(const struct psk_hist *h, uint32_t from_ms, uint32_t to_ms)
{
    uint32_t mid = from_ms + (to_ms - from_ms) / 2u;
    uint32_t best = UINT32_MAX;
    uint32_t far = UINT32_MAX;
    uint32_t i;

    for (i = 0; i < h->head.cols && i < PPC_HIST_COLS; i++) {
        uint32_t at = col_at(h, i);
        uint32_t d = at > mid ? at - mid : mid - at;

        if (h->col[i].events && (at < from_ms || at >= to_ms) && d < far) {
            far = d;
            best = at;
        }
    }
    return best;
}

int32_t psk_rec_height(uint64_t bps, int32_t band)
{
    double h;

    if (bps == 0) {
        return 0;
    }
    if (bps <= 1000u) {
        return 3;
    }
    h = 3.0 + (double)(band - 3) * log10((double)bps / 1000.0) / 6.0;
    return h >= (double)band ? band : (int32_t)(h + 0.5);
}

uint32_t psk_rec_now(const struct psk_model *m)
{
    uint32_t dur = m->have_hist ? m->hist.head.dur_ms : 0;

    return psk_model_rec_alive(m) ? dur - dur % PSK_REC_BUCKET_MS : PSK_REC_NO_NOW;
}

uint32_t psk_rec_col_len(const struct psk_hist *h, uint32_t now, uint32_t i)
{
    uint32_t w = col_ms_of(h);
    uint32_t at = h->head.from_ms + i * w;
    uint32_t end = now < h->head.dur_ms ? now : h->head.dur_ms;
    uint32_t len;

    if (w < PSK_REC_BUCKET_MS) {
        at -= at % PSK_REC_BUCKET_MS; /* its figures are the bucket's */
        w = PSK_REC_BUCKET_MS;
    }
    if (at >= end) {
        return 0;
    }
    len = end - at < w ? end - at : w;
    return len < 1000u ? 1000u : len; /* the last moment of one that ended: no rate over less than a second */
}

uint64_t psk_rec_col_bps(const struct psk_hist *h, uint32_t now, uint32_t i)
{
    uint32_t len = psk_rec_col_len(h, now, i);

    return len ? h->col[i].bytes * 8000u / len : 0;
}

void psk_rec_add_up(const struct psk_hist *h, uint32_t now, uint32_t from_ms, uint32_t to_ms, struct psk_rec_sum *s)
{
    uint32_t w = col_ms_of(h);
    uint32_t last = UINT32_MAX; /* the bucket counted last, where columns repeat one */
    unsigned came = 0;          /* the states of what packets came in, */
    unsigned quiet = 0;         /* and of what none did (a bit each) */
    uint32_t i;
    unsigned c;

    memset(s, 0, sizeof(*s));
    s->tens = w > 0 && w < PSK_REC_BUCKET_MS;
    s->now = now != PSK_REC_NO_NOW && now < to_ms && from_ms < h->head.dur_ms && to_ms > from_ms;
    for (i = 0; w && i < h->head.cols && i < PPC_HIST_COLS; i++) {
        const struct ppc_evt_hist_col *k = &h->col[i];
        uint32_t at = h->head.from_ms + i * w;

        if (at >= to_ms || at + w <= from_ms) {
            continue;
        }
        s->cols++;
        /* events and marks are each column's own */
        s->events += k->events;
        s->marks += k->marks;
        s->warns += k->warns;
        if (s->tens) {
            if (at / PSK_REC_BUCKET_MS == last) {
                continue;
            }
            last = at / PSK_REC_BUCKET_MS;
        }
        s->frames += k->frames;
        s->bytes += k->bytes;
        for (c = 0; c < PPC_CLASS_COUNT; c++) {
            s->cls[c] += k->cls_bytes[c];
        }
        s->peak_bps = k->peak_bps > s->peak_bps ? k->peak_bps : s->peak_bps;
        s->lost += k->lost;
        s->unwritten += k->unwritten;
        s->flags |= k->flags & (uint8_t)~PPC_HCF_REPEAT;
        s->uncounted |= k->state == PPC_HS_PARTLY && k->frames == 0;
        if (k->frames || k->state == PPC_HS_PARTLY) {
            came |= 1u << k->state;
        } else {
            quiet |= 1u << k->state;
        }
    }
    if (came) {
        /* what came: all of it on the card, some, or none; where nothing
         * came says nothing of it */
        s->state = came == 1u << PPC_HS_KEPT                                        ? PPC_HS_KEPT
                   : came & ((1u << PPC_HS_KEPT) | (1u << PPC_HS_PARTLY))           ? PPC_HS_PARTLY
                   : came & (1u << PPC_HS_SUMMARY)                                  ? PPC_HS_SUMMARY
                                                                                    : PPC_HS_NOT_RECORDED;
    } else {
        s->state = quiet & (1u << PPC_HS_KEPT)      ? PPC_HS_KEPT
                   : quiet & (1u << PPC_HS_SUMMARY) ? PPC_HS_SUMMARY
                                                    : PPC_HS_NOT_RECORDED;
    }
}

/* ---- the timeline: its words ------------------------------------------------------------------ */

const char *psk_rec_state_word(unsigned state)
{
    switch (state) {
    case PPC_HS_KEPT:
        return "KEPT";
    case PPC_HS_PARTLY:
        return "PARTLY";
    case PPC_HS_SUMMARY:
        return "SUMMARY ONLY";
    default:
        return "NOT RECORDED";
    }
}

const char *psk_rec_state_text(unsigned state)
{
    switch (state) {
    case PPC_HS_KEPT:
        return "ITS PACKETS ARE ON THE CARD";
    case PPC_HS_PARTLY:
        return "SOME OF ITS PACKETS ARE ON THE CARD, NOT ALL OF THEM";
    case PPC_HS_SUMMARY:
        return "COUNTED" DOT "ITS PACKETS ARE NOT ON THE CARD";
    default:
        return "NO PACKET OF IT WAS STORED";
    }
}

int64_t psk_rec_start_wall(const struct psk_model *m, const char *name)
{
    int64_t t = m->have_rinfo ? (int64_t)m->ri.start_wall_s : 0;

    return t >= CLOCK_SET_FROM ? t : psk_rec_name_start(name);
}

const char *psk_rec_clock(int64_t start_wall, uint32_t at_ms, bool sec, char *buf, size_t buflen)
{
    time_t t = (time_t)(start_wall + at_ms / 1000u);
    struct tm tm;

    if (start_wall >= CLOCK_SET_FROM && localtime_r(&t, &tm)) {
        if (sec) {
            snprintf(buf, buflen, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        } else {
            snprintf(buf, buflen, "%02d:%02d", tm.tm_hour, tm.tm_min);
        }
        return buf;
    }
    /* how far into it: hours, minutes and seconds, so it never reads as a
     * time of day */
    snprintf(buf, buflen, "%u:%02u:%02u", (unsigned)(at_ms / 3600000u), (unsigned)(at_ms / 60000u % 60u),
             (unsigned)(at_ms / 1000u % 60u));
    return buf;
}

const char *psk_rec_stretch(int64_t start_wall, uint32_t from_ms, uint32_t to_ms, char *buf, size_t buflen)
{
    int64_t a = start_wall + from_ms / 1000u;
    int64_t b = start_wall + to_ms / 1000u;
    bool sec = start_wall < CLOCK_SET_FROM || a % 60 != 0 || b % 60 != 0;
    char x[16];
    char y[16];

    snprintf(buf, buflen, "%s TO %s", psk_rec_clock(start_wall, from_ms, sec, x, sizeof(x)),
             psk_rec_clock(start_wall, to_ms, sec, y, sizeof(y)));
    return buf;
}

const char *psk_rec_day(int64_t at, int64_t now, char *buf, size_t buflen)
{
    static const char *const months[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                            "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    struct tm t;

    switch (day_of(at, now, &t)) {
    case -2:
        snprintf(buf, buflen, "%s", "");
        break;
    case 0:
        snprintf(buf, buflen, "TODAY");
        break;
    case -1:
        snprintf(buf, buflen, "YESTERDAY");
        break;
    default:
        snprintf(buf, buflen, "%d %s %d", t.tm_mday, months[t.tm_mon % 12], t.tm_year + 1900);
        break;
    }
    return buf;
}

const char *psk_rec_into(int64_t start_wall, uint32_t from_ms, int64_t now, char *buf, size_t buflen)
{
    char d[24];
    char e[24];

    buf[0] = '\0';
    if (start_wall >= CLOCK_SET_FROM) {
        part(buf, buflen, "%s", psk_rec_day(start_wall + from_ms / 1000u, now, d, sizeof(d)));
        part(buf, buflen, "%s INTO IT", psk_rec_clock(0, from_ms, true, e, sizeof(e)));
    } else {
        part(buf, buflen, "FROM ITS START" DOT "THE CLOCK WAS NOT SET THEN");
    }
    return buf;
}

unsigned psk_rec_ticks(const struct psk_rec_view *v, int64_t start_wall, unsigned max, struct psk_rec_tick *out)
{
    static const uint32_t steps[] = { 60u, 120u, 300u, 600u, 900u, 1800u, 3600u, 7200u, 10800u, 14400u, 21600u, 43200u };
    bool wall = start_wall >= CLOCK_SET_FROM;
    uint32_t span = (v->to_ms - v->from_ms) / 1000u;
    uint32_t step = steps[sizeof(steps) / sizeof(steps[0]) - 1u];
    uint32_t into;
    uint32_t at;
    unsigned n = 0;
    size_t i;

    max = max > PSK_REC_TICKS ? PSK_REC_TICKS : max;
    if (span == 0 || max == 0) {
        return 0;
    }
    for (i = sizeof(steps) / sizeof(steps[0]); i-- > 0;) {
        if (span / steps[i] < max) {
            step = steps[i];
        }
    }
    into = v->from_ms / 1000u;
    if (wall) {
        time_t t = (time_t)(start_wall + into);
        struct tm tm;

        if (localtime_r(&t, &tm)) {
            into = (uint32_t)(tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec);
        }
    }
    for (at = (step - into % step) % step; at <= span && n < max; at += step) {
        out[n].at_ms = v->from_ms + at * 1000u;
        if (wall) {
            psk_rec_clock(start_wall, out[n].at_ms, false, out[n].text, sizeof(out[n].text));
        } else {
            snprintf(out[n].text, sizeof(out[n].text), "%u:%02u", (unsigned)(out[n].at_ms / 3600000u),
                     (unsigned)(out[n].at_ms / 60000u % 60u));
        }
        n++;
    }
    return n;
}

const char *psk_rec_tl_head(const struct psk_model *m, const char *name, int64_t now, char *buf, size_t buflen)
{
    int64_t start = psk_rec_start_wall(m, name);
    bool read = m->have_rec && m->rc.phase == PPC_RECP_READ;
    uint32_t dur = read && m->have_rinfo ? m->ri.dur_ms : m->have_rec ? m->rc.elapsed_ms : m->hist.head.dur_ms;
    char a[64];
    char b[32];

    buf[0] = '\0';
    if (start) {
        part(buf, buflen, "FROM %s %s", psk_rec_day(start, now, a, sizeof(a)), psk_rec_clock(start, 0, false, b, sizeof(b)));
    } else if (name) {
        part(buf, buflen, "%s", name);
    }
    if (dur) {
        part(buf, buflen, "%s LONG", psk_rec_clock(0, dur, true, a, sizeof(a)));
    }
    if (m->have_rec && !(m->have_rinfo && m->ri.recovered)) { /* an interruption: the notes under it */
        if (psk_model_recording(m)) {
            part(buf, buflen, "STILL RECORDING");
        } else if (psk_rec_end_text(&m->rc, a, sizeof(a))[0]) {
            part(buf, buflen, "%s", a);
        }
    }
    return buf;
}

static unsigned note(char lines[][PSK_REC_LINE], bool *warn, unsigned n, unsigned max, bool w, const char *fmt, ...)
    __attribute__((format(printf, 6, 7)));

static unsigned note(char lines[][PSK_REC_LINE], bool *warn, unsigned n, unsigned max, bool w, const char *fmt, ...)
{
    size_t o;
    va_list ap;

    if (n >= max) {
        return n;
    }
    o = (size_t)snprintf(lines[n], PSK_REC_LINE, "%s", w ? "! " : "");
    va_start(ap, fmt);
    vsnprintf(lines[n] + o, PSK_REC_LINE - o, fmt, ap);
    va_end(ap);
    warn[n] = w;
    return n + 1u;
}

unsigned psk_rec_tl_notes(const struct psk_model *m, char lines[][PSK_REC_LINE], bool *warn, unsigned max)
{
    const struct ppc_evt_rec_info *i = &m->ri;
    unsigned n = 0;
    char a[48];
    char b[48];
    char u[96];

    if (m->have_rinfo && i->recovered) {
        n = note(lines, warn, n, max, true, "INTERRUPTED" DOT "NO END WAS WRITTEN" DOT "ITS LAST SECONDS MAY NOT BE HERE");
        if (i->salvaged_packets || i->cut_bytes) {
            if (i->cut_bytes) {
                snprintf(u, sizeof(u), ", %s CUT OFF ITS TORN END", psk_fmt_bytes(i->cut_bytes, b, sizeof(b)));
            } else {
                u[0] = '\0';
            }
            n = note(lines, warn, n, max, false, "ITS OPEN FILE WAS CLOSED WITH %s%s",
                     count_of(i->salvaged_packets, "PACKET", "PACKETS", a, sizeof(a)), u);
        }
    }
    if (m->have_rinfo && i->missing) {
        n = note(lines, warn, n, max, true, "%s IT NAMES %s NOT IN ITS FOLDER" DOT "%s TIME IS SUMMARY ONLY",
                 count_of(i->missing, "FILE", "FILES", a, sizeof(a)), i->missing == 1 ? "IS" : "ARE",
                 i->missing == 1 ? "ITS" : "THEIR");
    }
    if (m->have_rec && m->rc.packets_unwritten) {
        n = note(lines, warn, n, max, true, "%s", unwritten(&m->rc, u, sizeof(u)));
    }
    if (m->have_rinfo && !i->losses_known) {
        n = note(lines, warn, n, max, true, "LOSSES COULD NOT BE COUNTED FOR ALL OF IT");
    } else if (m->have_rinfo && i->lost) {
        n = note(lines, warn, n, max, true, "%s LOST BEFORE THEY WERE READ",
                 count_of(i->lost, "FRAME WAS", "FRAMES WERE", a, sizeof(a)));
    }
    if (m->have_rinfo && i->events_lost) {
        /* its columns count them (ppc_hist.h); the list does not have them */
        n = note(lines, warn, n, max, true, "%s COUNTED BUT NOT LISTED FOR WANT OF ROOM" DOT "THE OLDEST REPEATS GO FIRST",
                 count_of(i->events_lost, "EVENT IS", "EVENTS ARE", a, sizeof(a)));
    }
    return n;
}

unsigned psk_rec_then(const struct psk_rec_sum *s, char lines[][PSK_REC_LINE], bool *warn, unsigned max)
{
    unsigned n = 0;
    char a[48];
    char b[32];
    char c[32];

    if (s->cols == 0 || (s->state == PPC_HS_NOT_RECORDED && s->frames == 0)) {
        return 0;
    }
    if (s->frames == 0 && s->now) {
        /* nothing is known of it yet: that is not silence */
        return note(lines, warn, n, max, false, "BEING COUNTED NOW" DOT "FIGURES COME EVERY TEN SECONDS");
    }
    if (s->frames == 0 && s->uncounted) {
        return note(lines, warn, n, max, true, "ITS COUNTS WERE NOT WRITTEN BEFORE IT WAS INTERRUPTED");
    }
    if (s->frames == 0) {
        n = note(lines, warn, n, max, false, "NO PACKET CAME THEN");
    } else {
        n = note(lines, warn, n, max, false, "%s" DOT "%s" DOT "PEAK %s",
                 count_of(s->frames, "PACKET", "PACKETS", a, sizeof(a)), psk_fmt_bytes(s->bytes, b, sizeof(b)),
                 psk_fmt_bits(s->peak_bps, c, sizeof(c)));
    }
    if (s->uncounted) {
        n = note(lines, warn, n, max, true, "THE COUNTS OF SOME OF IT WERE NOT WRITTEN BEFORE IT WAS INTERRUPTED");
    }
    if (s->unwritten) {
        n = note(lines, warn, n, max, true, "%s NOT WRITTEN: THE CARD WAS BEHIND",
                 count_of(s->unwritten, "PACKET", "PACKETS", a, sizeof(a)));
    }
    if (s->lost) {
        n = note(lines, warn, n, max, true, "%s NOT STORED: DROPPED, HELD OR ONLY COUNTED",
                 count_of(s->lost, "FRAME", "FRAMES", a, sizeof(a)));
    }
    if (s->flags & RB_LOSS_UNKNOWN) {
        n = note(lines, warn, n, max, true, "LOSSES COULD NOT BE COUNTED THEN");
    } else if (!s->lost && !s->unwritten) {
        n = note(lines, warn, n, max, false, "NO LOSS COUNTED");
    }
    if (s->flags & RB_HOLD) {
        n = note(lines, warn, n, max, false, "HOLD FOR SOME OF IT" DOT "NOTHING WAS STORED THEN");
    } else if (s->flags & RB_SHED) {
        n = note(lines, warn, n, max, false, "TOO FAST TO STORE FOR SOME OF IT" DOT "ONLY COUNTED");
    }
    if (s->tens) {
        n = note(lines, warn, n, max, false, "FIGURES ARE OF WHOLE TEN SECONDS");
    }
    if (s->now) {
        n = note(lines, warn, n, max, false, "ITS NEWEST SECONDS ARE BEING COUNTED");
    }
    return n;
}

unsigned psk_rec_open_state(const struct psk_model *m, const struct psk_rec_sum *s, bool opening)
{
    if (opening || s->cols == 0) {
        return PSK_RO_WAIT;
    }
    if (s->state == PPC_HS_SUMMARY) {
        return PSK_RO_SUMMARY;
    }
    if (s->state == PPC_HS_NOT_RECORDED || (s->frames == 0 && !s->now && !s->uncounted)) {
        return PSK_RO_NOTHING;
    }
    if (m->have_rec && m->rc.phase == PPC_RECP_ON) {
        return PSK_RO_RUNS;
    }
    if (m->have_rec && m->rc.phase == PPC_RECP_ENDING) {
        return PSK_RO_CLOSING;
    }
    return PSK_RO_CAN;
}

const char *psk_rec_open_note(unsigned open, const struct psk_rec_sum *s, char *buf, size_t buflen)
{
    char a[32];
    char b[32];

    switch (open) {
    case PSK_RO_RUNS:
        snprintf(buf, buflen, "THE RECORDING RUNS" DOT "ITS PACKETS OPEN ONCE IT HAS ENDED");
        break;
    case PSK_RO_CLOSING:
        snprintf(buf, buflen, "THE LAST FILE IS BEING CLOSED" DOT "IN A MOMENT");
        break;
    case PSK_RO_SUMMARY:
        snprintf(buf, buflen, "SUMMARY ONLY" DOT "THERE IS NO PACKET TO OPEN");
        break;
    case PSK_RO_NOTHING:
        snprintf(buf, buflen, "NO PACKET OF THIS STRETCH WAS RECORDED");
        break;
    case PSK_RO_WAIT:
        snprintf(buf, buflen, "%s", "");
        break;
    default:
        if (s->frames > PSK_REC_MEMORY) {
            snprintf(buf, buflen, "ABOUT %s PACKETS, MEMORY HOLDS %s" DOT "THE FIRST OF THEM OPEN" DOT "ZOOM IN FOR A "
                                  "SHORTER STRETCH",
                     psk_fmt_count(s->frames, a, sizeof(a)), psk_fmt_count(PSK_REC_MEMORY, b, sizeof(b)));
        } else {
            snprintf(buf, buflen, "AS A CAPTURE" DOT "EVERY TAB, THE INSPECTOR AND EXPORT WORK ON IT");
        }
        break;
    }
    return buf;
}

/* A note of the recording itself, in words: those the history tells. Its
 * title is the EVENTS table's (ppc_export_note_title; the test holds them
 * equal), what it means is under it. */
static void note_words(const struct ppc_evt_hist_evt *e, struct psk_rec_evt *o)
{
    char a[48];

    switch (e->kind) {
    case RN_CLOCK_STEP:
        snprintf(o->title, sizeof(o->title), "THE CLOCK WAS STEPPED");
        snprintf(o->sub, sizeof(o->sub), "BY %s%lld.%03lld S" DOT "TIMES HERE GO ON BY THE CLOCK AS IT WAS AT START",
                 e->value < 0 ? "-" : "+", (long long)((e->value < 0 ? -e->value : e->value) / 1000),
                 (long long)((e->value < 0 ? -e->value : e->value) % 1000));
        break;
    case RN_HOLD_ON:
        snprintf(o->title, sizeof(o->title), "HOLD BEGAN");
        snprintf(o->sub, sizeof(o->sub), "NOTHING IS RECORDED FROM HERE");
        break;
    case RN_HOLD_OFF:
        snprintf(o->title, sizeof(o->title), "HOLD ENDED");
        snprintf(o->sub, sizeof(o->sub), "RECORDING AGAIN FROM HERE");
        break;
    case RN_SHED_ON:
        snprintf(o->title, sizeof(o->title), "COUNTING ONLY BEGAN");
        snprintf(o->sub, sizeof(o->sub), "TOO FAST TO STORE");
        break;
    case RN_SHED_OFF:
        snprintf(o->title, sizeof(o->title), "COUNTING ONLY ENDED");
        snprintf(o->sub, sizeof(o->sub), "STORING AGAIN FROM HERE");
        break;
    case RN_UNWRITTEN:
        snprintf(o->title, sizeof(o->title), "PACKETS NOT WRITTEN");
        snprintf(o->sub, sizeof(o->sub), "%s" DOT "THE CARD WAS BEHIND",
                 count_of(e->value > 0 ? (uint64_t)e->value : 0, "PACKET", "PACKETS", a, sizeof(a)));
        o->sev = PSK_SEV_WARN;
        break;
    case RN_PROTECT_FULL:
        snprintf(o->title, sizeof(o->title), "MARKS NO LONGER KEEP THEIR PACKETS");
        snprintf(o->sub, sizeof(o->sub), "HALF THE STORAGE IS KEPT FOR MARKS" DOT "FROM HERE ON A MARK'S PACKETS GO WHEN THEY ARE THE OLDEST");
        o->sev = PSK_SEV_WARN;
        break;
    default:
        snprintf(o->title, sizeof(o->title), "A NOTE OF THE RECORDING");
        snprintf(o->sub, sizeof(o->sub), "THIS VERSION HAS NO WORDS FOR IT");
        break;
    }
}

const char *psk_rec_reading(uint64_t packets, char *buf, size_t buflen)
{
    char a[48];

    snprintf(buf, buflen, "%s READ FROM THE CARD", count_of(packets, "PACKET", "PACKETS", a, sizeof(a)));
    return buf;
}

static void evt_words(const struct ppc_evt_hist_evt *e, int64_t start_wall, struct psk_rec_evt *o);

void psk_rec_evt_line(const struct ppc_evt_hist_evt *e, int64_t start_wall, struct psk_rec_evt *o)
{
    evt_words(e, start_wall, o);
    snprintf(o->head, sizeof(o->head), "%s" DOT "%s%s%s", o->when,
             o->cls == 1              ? "MARK"
             : o->sev == PSK_SEV_WARN ? "! CHECK"
             : o->cls == 2            ? "THE RECORDING"
                                      : "NOTE",
             o->cls == 2 ? "" : DOT, o->cls == 2 ? "" : psk_rec_state_word(e->state));
}

static void evt_words(const struct ppc_evt_hist_evt *e, int64_t start_wall, struct psk_rec_evt *o)
{
    char a[48];

    memset(o, 0, sizeof(*o));
    psk_rec_clock(start_wall, e->t_ms, true, o->when, sizeof(o->when));
    o->sev = e->sev == PPC_NS_WARN ? PSK_SEV_WARN : PSK_SEV_NOTE;
    if (e->what == PPC_HW_NOTE) {
        o->cls = 2;
        o->sev = PSK_SEV_NOTE;
        note_words(e, o);
        return;
    }
    if (e->what == PPC_HW_MARK) {
        o->cls = 1;
        o->sev = PSK_SEV_OK;
        snprintf(o->title, sizeof(o->title), "MARK %u", (unsigned)e->id);
        part(o->sub, sizeof(o->sub), "YOU MARKED THIS MOMENT");
        return;
    }
    snprintf(o->title, sizeof(o->title), "%s", e->src == 2 ? psk_port_event_title(e->kind) : psk_net_event_title(e->kind));
    if (e->a[0]) {
        part(o->sub, sizeof(o->sub), "%s", e->a);
    }
    if (e->b[0]) {
        part(o->sub, sizeof(o->sub), "%s", e->b);
    }
    if (e->mac[0]) {
        part(o->sub, sizeof(o->sub), "%s", e->mac);
    }
    if (e->mac2[0] && strcmp(e->mac2, e->mac) != 0) {
        part(o->sub, sizeof(o->sub), "%s", e->mac2);
    }
    if (e->count > 1) {
        part(o->sub, sizeof(o->sub), "SEEN %s", count_of(e->count, "TIME", "TIMES", a, sizeof(a)));
    }
}

unsigned psk_rec_evt_way(const struct psk_model *m, const struct ppc_evt_hist_evt *e, bool session, const char **why)
{
    if (why) {
        *why = "";
    }
    if (e->what == PPC_HW_NOTE) {
        return PSK_RW_NONE;
    }
    if (session && e->seq && m->c.first_seq && e->seq >= m->c.first_seq && e->seq <= m->c.last_seq) {
        return PSK_RW_MEMORY;
    }
    if (e->state != PPC_HS_KEPT && e->state != PPC_HS_PARTLY) {
        return PSK_RW_NONE; /* its line says SUMMARY ONLY or NOT RECORDED */
    }
    if (session && psk_model_rec_alive(m)) {
        if (why) {
            *why = "OPENS ONCE IT HAS ENDED";
        }
        return PSK_RW_NONE;
    }
    return PSK_RW_CARD;
}

void psk_rec_evt_stretch(const struct ppc_evt_hist_evt *e, uint64_t frames, uint32_t len_ms, uint32_t *from_ms,
                         uint32_t *to_ms)
{
    uint64_t half = 60000u;

    if (len_ms && frames) {
        /* at twice the rate of the stretch, so a burst still fits */
        uint64_t fits = (uint64_t)PSK_REC_MEMORY * len_ms / (frames * 2u) / 2u;

        half = fits < half ? fits : half;
        half = half < 1000u ? 1000u : half;
    }
    *from_ms = e->t_ms > half ? e->t_ms - (uint32_t)half : 0;
    *to_ms = e->t_ms + (uint32_t)half;
}

const char *psk_rec_evts_head(const struct psk_model *m, uint32_t first, unsigned rows, uint32_t counted, char *buf,
                              size_t buflen)
{
    char c[48];
    const struct psk_hist_evts *v = &m->hevts;
    uint32_t n = v->n < rows ? v->n : rows;

    if (!m->have_hevts) {
        snprintf(buf, buflen, "READING WHAT HAPPENED THEN");
    } else if (v->total == 0 && counted) {
        snprintf(buf, buflen, "%s COUNTED THEN" DOT "NOT LISTED FOR WANT OF ROOM",
                 count_of(counted, "REPEAT WAS", "REPEATS WERE", c, sizeof(c)));
    } else if (v->total == 0) {
        snprintf(buf, buflen, "NONE IN THIS STRETCH");
    } else if (v->total > n) {
        snprintf(buf, buflen, "%u TO %u OF %u", (unsigned)(first + 1u), (unsigned)(first + n), (unsigned)v->total);
    } else {
        snprintf(buf, buflen, "%s", "");
    }
    return buf;
}

const char *psk_rec_near_text(int64_t start_wall, uint32_t at_ms, char *buf, size_t buflen)
{
    char a[16];

    snprintf(buf, buflen, "THE NEAREST IS AT %s", psk_rec_clock(start_wall, at_ms, false, a, sizeof(a)));
    return buf;
}

static void flow_row(const struct ppc_evt_hist_flow *f, struct ppc_evt_flow_row *r)
{
    memset(r, 0, sizeof(*r));
    r->id = f->id;
    r->l4 = f->l4;
    r->service = f->service;
    r->a_port = f->a_port;
    r->b_port = f->b_port;
    snprintf(r->a, sizeof(r->a), "%s", f->a);
    snprintf(r->b, sizeof(r->b), "%s", f->b);
}

uint32_t psk_rec_flows_from(uint32_t from_ms)
{
    return from_ms - from_ms % FLOWS_MS;
}

void psk_rec_flow_lines(const struct ppc_evt_hist_flow *f, uint32_t minutes, char *l1, size_t n1, char *l2, size_t n2)
{
    struct ppc_evt_flow_row r;
    char a[48];
    char b[32];

    flow_row(f, &r);
    psk_flow_title(&r, l1, n1);
    /* the port a began from: what tells two conversations of the same ends
     * and service apart */
    l2[0] = '\0';
    if (f->a_port) {
        snprintf(l2, n2, "PORT %u" DOT, (unsigned)f->a_port);
    }
    snprintf(l2 + strlen(l2), n2 - strlen(l2), "%s" DOT "%s", psk_fmt_bytes(f->bytes_ab + f->bytes_ba, b, sizeof(b)),
             count_of(f->packets, "PACKET", "PACKETS", a, sizeof(a)));
    if (minutes > 1) {
        part(l2, n2, "IN %u OF %u MIN", (unsigned)f->minutes, (unsigned)minutes);
    }
}

unsigned psk_rec_flow_class(const struct ppc_evt_hist_flow *f)
{
    return psk_flow_class(f->l4, f->service);
}

const char *psk_rec_flows_note(const struct psk_model *m, uint32_t to_ms, char *buf, size_t buflen)
{
    uint32_t now = psk_rec_now(m);
    /* a minute's flows are written when it is full */
    bool open = now != PSK_REC_NO_NOW && to_ms > now - now % FLOWS_MS;

    if (!m->have_hflows) {
        snprintf(buf, buflen, "READING WHAT HAPPENED THEN");
    } else if (m->hflows.n == 0) {
        snprintf(buf, buflen, "%s", open ? "THIS MINUTE IS BEING COUNTED" DOT "ITS FLOWS COME WHEN IT IS FULL"
                                         : "NO FLOW WAS WRITTEN FOR THIS STRETCH");
    } else {
        snprintf(buf, buflen, "%s" DOT "A QUIETER FLOW IS NOT HERE%s",
                 m->hflows.minutes > 1 ? "THE EIGHT BUSIEST OF EACH MINUTE, ADDED UP" : "THE EIGHT BUSIEST IN THIS MINUTE",
                 open ? DOT "NOR THE MINUTE BEING COUNTED" : "");
    }
    return buf;
}

const char *psk_rec_limits(char *buf, size_t buflen)
{
    char c[32];

    snprintf(buf, buflen,
             "COUNTS ARE OF WHAT REACHED THIS PORT" DOT "FLOWS ARE THE EIGHT BUSIEST OF EACH MINUTE" DOT
             "AN EVENT THAT GOES ON IS WRITTEN AT MOST ONCE A MINUTE, AND IN A LONG RECORDING ITS OLDEST REPEATS GO" DOT
             "SUMMARY ONLY: COUNTED, AND NEVER SHOWN AS PACKETS" DOT "A STRETCH OPENS AS FAR AS MEMORY HOLDS, %s PACKETS" DOT
             "ITS TABLES ARE THEN THE STRETCH'S OWN",
             psk_fmt_count(PSK_REC_MEMORY, c, sizeof(c)));
    return buf;
}

const char *psk_rec_legend_word(unsigned l)
{
    static const char *const words[PSK_RLEGENDS] = {
        "KEPT", "PARTLY", "SUMMARY ONLY", "NOT RECORDED", "NOW", "BUSIEST SECOND", "MARK", "TO CHECK", "EVENT", "LOSS",
    };

    return l < PSK_RLEGENDS ? words[l] : "";
}

unsigned psk_rec_legend(const struct psk_hist *h, uint32_t now)
{
    unsigned mask = 0;
    uint32_t w = col_ms_of(h);
    uint32_t i;

    for (i = 0; i < h->head.cols && i < PPC_HIST_COLS; i++) {
        const struct ppc_evt_hist_col *c = &h->col[i];

        if (h->head.from_ms + i * w >= h->head.dur_ms) {
            break; /* past its end: no state of it */
        }
        mask |= c->state == PPC_HS_KEPT      ? 1u << PSK_RL_KEPT
                : c->state == PPC_HS_PARTLY  ? 1u << PSK_RL_PARTLY
                : c->state == PPC_HS_SUMMARY ? 1u << PSK_RL_SUMMARY
                                             : 1u << PSK_RL_NOT;
        mask |= now != PSK_REC_NO_NOW && h->head.from_ms + i * w + w > now ? 1u << PSK_RL_NOW : 0u;
        mask |= c->peak_bps > psk_rec_col_bps(h, now, i) ? 1u << PSK_RL_PEAK : 0u;
        mask |= c->marks ? 1u << PSK_RL_MARK : 0u;
        mask |= c->warns ? 1u << PSK_RL_WARN : 0u;
        mask |= c->events > (uint32_t)c->marks + c->warns ? 1u << PSK_RL_EVENT : 0u;
        mask |= c->lost || c->unwritten ? 1u << PSK_RL_LOST : 0u;
    }
    return mask;
}

/* ---- a stretch opened ------------------------------------------------------------------------- */

const char *psk_rec_window_minutes(const struct psk_model *m, char *buf, size_t buflen)
{
    if (!m->have_rwin) {
        snprintf(buf, buflen, "%s", "");
        return buf;
    }
    return psk_rec_stretch(psk_rec_start_wall(m, m->rc.name), m->rw.from_ms, m->rw.to_ms, buf, buflen);
}

const char *psk_rec_window_hint(const struct psk_model *m, char *buf, size_t buflen)
{
    char a[40];

    snprintf(buf, buflen, "RECORDED" DOT "%s", m->have_rwin ? psk_rec_window_minutes(m, a, sizeof(a)) : "READING");
    return buf;
}

const char *psk_rec_window_banner(const struct psk_model *m, int64_t now, bool asked_seq, bool *warn, char *buf,
                                  size_t buflen)
{
    const struct ppc_evt_rec_window *w = &m->rw;
    int64_t start = psk_rec_start_wall(m, m->rc.name);
    char a[64];
    char b[32];
    char c[48];

    *warn = false;
    if (!m->have_rwin) {
        snprintf(buf, buflen, "READING A STRETCH OF THE RECORDING FROM THE CARD");
        return buf;
    }
    buf[0] = '\0';
    if (w->packets == 0) {
        *warn = true;
        part(buf, buflen, "! NO PACKET OF THIS STRETCH IS ON THE CARD");
    } else if (w->cut) {
        *warn = true;
        part(buf, buflen, "! MEMORY WAS FULL AT %s: LATER PACKETS OF THE STRETCH ARE NOT HERE",
             psk_rec_clock(start, w->to_ms, true, b, sizeof(b)));
    } else if (asked_seq && w->seq == 0) {
        *warn = true;
        part(buf, buflen, "! THE EVENT'S OWN PACKET IS NOT ON THE CARD");
    } else if (w->state == PPC_HS_PARTLY) {
        *warn = true;
        part(buf, buflen, "! SOME PACKETS OF THIS STRETCH ARE NOT ON THE CARD");
    }
    if (start) {
        part(buf, buflen, "FROM THE RECORDING OF %s %s", psk_rec_day(start, now, a, sizeof(a)),
             psk_rec_clock(start, 0, false, b, sizeof(b)));
    } else {
        part(buf, buflen, "FROM %s", m->rc.name);
    }
    part(buf, buflen, "%s", psk_rec_stretch(start, w->from_ms, w->to_ms, a, sizeof(a)));
    part(buf, buflen, "%s", count_of(w->packets, "PACKET", "PACKETS", c, sizeof(c)));
    return buf;
}

void psk_rec_window_summary(const struct psk_model *m, struct psk_sum *o)
{
    struct psk_sum_setup set;
    const struct ppc_evt_rec_window *w = &m->rw;
    int64_t start = psk_rec_start_wall(m, m->rc.name);
    char a[48];
    char b[48];

    memset(&set, 0, sizeof(set));
    set.reopened = true;
    set.ro = m->reopened ? &m->ro : NULL;
    psk_summary(m, &set, o);
    if (!m->have_rwin) {
        snprintf(o->text[PSK_SUM_DURATION], sizeof(o->text[0]), "READING THE STRETCH");
        o->text[PSK_SUM_COVERAGE][0] = o->text[PSK_SUM_MARKS][0] = '\0';
        snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "%s", "");
        return;
    }
    snprintf(o->text[PSK_SUM_DURATION], sizeof(o->text[0]), "%s OF THE RECORDING" DOT "%s",
             elapsed(w->to_ms - w->from_ms, a, sizeof(a)), psk_rec_stretch(start, w->from_ms, w->to_ms, b, sizeof(b)));
    o->sev[PSK_SUM_DURATION] = PSK_SEV_OK;
    snprintf(o->text[PSK_SUM_COVERAGE], sizeof(o->text[0]), "%s%s READ" DOT "%s", w->cut ? "! " : "",
             count_of(w->packets, "PACKET", "PACKETS", a, sizeof(a)),
             w->cut ? "MEMORY WAS FULL BEFORE ITS END" : psk_rec_state_text(w->state));
    o->sev[PSK_SUM_COVERAGE] = w->cut ? PSK_SEV_WARN : PSK_SEV_OK;
    snprintf(o->text[PSK_SUM_FINDINGS], sizeof(o->text[0]), "%s TO CHECK" DOT "READ AGAIN FROM THE STRETCH",
             psk_fmt_count(m->nt.events_warn, a, sizeof(a)));
    snprintf(o->text[PSK_SUM_MARKS], sizeof(o->text[0]), "ON THE TIMELINE");
    snprintf(o->text[PSK_SUM_LIMITS], sizeof(o->text[0]),
             "THE TABLES ARE OF THIS STRETCH, NOT OF THE RECORDING" DOT "HEADERS ONLY" DOT "DIRECTION NOT KNOWN");
    snprintf(o->text[PSK_SUM_RECORD], sizeof(o->text[0]), "A STRETCH OF %s", m->rc.name);
    o->sev[PSK_SUM_RECORD] = PSK_SEV_OK;
}

const char *psk_rec_sum_record(const struct psk_model *m, char *buf, size_t buflen)
{
    char b[32];

    snprintf(buf, buflen, "RECORDED TO THE CARD" DOT "%s" DOT "%s", m->rc.name, psk_fmt_bytes(m->rc.bytes_kept, b, sizeof(b)));
    return buf;
}

/* ---- CAPTURES --------------------------------------------------------------------------------- */

const char *psk_rec_file_what(const struct psk_file *f, char *buf, size_t buflen)
{
    char a[32];

    snprintf(buf, buflen, "RECORDING");
    if (f->dur_s) {
        part(buf, buflen, "ABOUT %s", psk_rec_span(f->dur_s, a, sizeof(a)));
    }
    part(buf, buflen, "%s", psk_fmt_bytes(f->bytes, a, sizeof(a)));
    part(buf, buflen, "%s", count_of(f->segs, "FILE", "FILES", a, sizeof(a)));
    return buf;
}

const char *psk_rec_file_title(void)
{
    return "Recording";
}

const char *psk_rec_file_opens(void)
{
    return "OPEN TIMELINE SHOWS ITS WHOLE LENGTH, ITS EVENTS AND MARKS, AND OPENS THE PACKETS IT KEEPS" DOT
           "WIRESHARK OPENS EACH OF ITS FILES ON A COMPUTER";
}

const char *psk_rec_file_note(unsigned state, bool running)
{
    if (running) {
        return "IT IS BEING RECORDED NOW";
    }
    switch (state) {
    case PSK_XO_OPEN_IS_OPEN:
        return "OPEN NOW" DOT "CLOSE IT BEFORE DELETING IT";
    case PSK_XO_OPEN_BUSY:
        return "A CAPTURE IS IN MEMORY" DOT "OPEN IT AFTER NEW CAPTURE OR DISCARD";
    default:
        return "";
    }
}

const char *psk_rec_delete_title(void)
{
    return "Delete this recording?";
}

const char *psk_rec_delete_text(const struct psk_file *f, char *buf, size_t buflen)
{
    char a[32];
    char b[32];
    char len[64] = "";

    if (f->dur_s) {
        char *c;

        snprintf(len, sizeof(len), "about %s, ", psk_rec_span(f->dur_s, a, sizeof(a)));
        for (c = len; *c; c++) {
            *c = (char)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
        }
    }
    snprintf(buf, buflen,
             "%s is removed from this device whole: %s%s in %u packet file%s, with its timeline, events and marks. "
             "What you exported from it stays. This cannot be undone.",
             f->name, len, psk_fmt_bytes(f->bytes, b, sizeof(b)), (unsigned)f->segs, f->segs == 1 ? "" : "s");
    return buf;
}

const char *psk_rec_deleted(unsigned del, const char *name, const char *foreign, char *buf, size_t buflen)
{
    switch (del) {
    case PSK_RDEL_LEFT:
        snprintf(buf, buflen, "! THE RECORDING'S FILES ARE REMOVED" DOT "THE FOLDER %s STAYS: IT ALSO HOLDS %s", name ? name : "",
                 foreign && foreign[0] ? foreign : "SOMETHING ELSE");
        break;
    case PSK_RDEL_WRITING:
        snprintf(buf, buflen, "! NOT DELETED" DOT "IT IS STILL BEING WRITTEN");
        break;
    case PSK_RDEL_FAILED:
        snprintf(buf, buflen, "! NOT ALL OF IT COULD BE DELETED");
        break;
    default:
        snprintf(buf, buflen, "%s", "");
        break;
    }
    return buf;
}
