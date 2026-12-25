/*
 * What Pip says about the day: which card, if any, stands beside him, and
 * the focus session behind it. Pure C, as the brain is: no LVGL, no I/O and
 * no clock of its own (tests/db_day_test.c).
 *
 * WHAT HE KNOWS. The next alarm and a count of unread RIFT messages, both
 * from the shell (app.h pocketos_shell_next_alarm, pocketos_shell_unread).
 * The count is a number and nothing else: no name, channel or word of a
 * message reaches DeskBuddy, because the desk is where others look.
 *
 * ONE CARD. At most one, in this order:
 *   FOCUS, BREAK            a session runs: Pip is quiet and holds the rest back
 *   FOCUS_DONE, BREAK_DONE  it ended; stays until answered
 *   SOON                    an alarm rings within DB_DAY_SOON_MIN minutes
 *   MAIL                    more is unread than was last answered
 *   REST                    DB_DAY_REST_MS without a break (off by default)
 * A card is said once: answered, it does not come back for the same alarm or
 * the same messages. In the quiet hours SOON, MAIL and REST stay away. The
 * alarm itself is Clock's and rings whatever Pip does.
 *
 * AWAY is GUARD without a camera: a sign for the desk and a time, not a
 * guard. It claims nothing about who came by.
 *
 * Times are the app's monotonic ms. db_day_format() writes them as boot
 * time, so a session outlives the app being closed and the shell's restart
 * when the display turns, and a reboot forgets it (db_store.h).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DB_DAY_H
#define DB_DAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DB_DAY_SOON_MIN 10
#define DB_DAY_REST_MS (90 * 60000LL)
#define DB_DAY_BREAK_MIN 5
#define DB_DAY_EXTEND_MIN 5
#define DB_DAY_RUN_MAX_MIN 180
#define DB_DAY_QUIET_FROM 22 /* the quiet hours: from 22:00 */
#define DB_DAY_QUIET_TO 7    /* to 07:00 */
/* A session that ended while DeskBuddy was closed is still told within this
 * long; older is no news. */
#define DB_DAY_STALE_MS (30 * 60000LL)
#define DB_DAY_TEXT_MAX 256

enum db_day_card {
    DB_CARD_NONE = 0,
    DB_CARD_SOON,
    DB_CARD_MAIL,
    DB_CARD_FOCUS,
    DB_CARD_FOCUS_DONE,
    DB_CARD_BREAK,
    DB_CARD_BREAK_DONE,
    DB_CARD_REST,
    DB_CARD_COUNT
};

/* What the screen knows now. */
struct db_day_in {
    int hour;          /* 0-23, or -1: the wall clock is not set */
    bool alarm_on;     /* the owner wants it told, and one is set */
    int alarm_minutes; /* until it rings */
    int alarm_key;     /* which one: its minute of the week */
    bool mail_on;
    int unread;        /* -1: not known (RIFT is not running) */
    bool rest_on;
    bool quiet_on;
};

struct db_day {
    enum db_day_card run;  /* FOCUS, BREAK, or NONE */
    int64_t end_ms;
    int run_min;           /* its whole length, extensions included */
    enum db_day_card done; /* FOCUS_DONE, BREAK_DONE, or NONE */
    int64_t work_ms;       /* the 90 minutes count from here */
    int mail_seen;         /* unread when last answered */
    int mail_start;        /* unread when the session began, -1 unknown */
    int soon_seen;         /* the alarm answered, -1 none */
    bool away;
    int64_t away_ms;
    int64_t away_wall;     /* 0: the clock was not set */
    unsigned rev;          /* bumped when what db_day_format writes changes */
};

void db_day_init(struct db_day *d, int64_t now);
/* false for a length outside 1..DB_DAY_RUN_MAX_MIN. */
bool db_day_focus(struct db_day *d, int minutes, int unread, int64_t now);
bool db_day_break(struct db_day *d, int64_t now);
/* The running session, DB_DAY_EXTEND_MIN longer; false when none runs or it
 * would pass DB_DAY_RUN_MAX_MIN. */
bool db_day_extend(struct db_day *d);
/* END: the session stops and nothing is said about it. */
void db_day_stop(struct db_day *d, int64_t now);
/* Answer the card on screen: it goes, and is not said again. */
void db_day_answer(struct db_day *d, enum db_day_card card, const struct db_day_in *in, int64_t now);
/* The card for now. Ends a session whose time is up. */
enum db_day_card db_day_update(struct db_day *d, const struct db_day_in *in, int64_t now);
/* Milliseconds left of the running session, 0 when none runs. */
int64_t db_day_left_ms(const struct db_day *d, int64_t now);
/* How much of it is left, per-mille. */
int db_day_left_pm(const struct db_day *d, int64_t now);
/* Messages that came while the session ran; 0 when that cannot be told. */
int db_day_mail_since(const struct db_day *d, int unread);
bool db_day_quiet(const struct db_day_in *in);

void db_day_set_away(struct db_day *d, bool on, int64_t wall, int64_t now);

/* offset: boot time minus the app's time. format returns the length, or -1;
 * parse skips what this build could not have written. */
int db_day_format(const struct db_day *d, int64_t offset, char *out, size_t len);
void db_day_parse(struct db_day *d, const char *text, int64_t offset, int64_t now);

#endif
