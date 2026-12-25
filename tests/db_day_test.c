/*
 * What Pip says about the day (apps/deskbuddy/db_day.h): the one card, the
 * order, once each, the quiet hours, the focus session's ends, and what
 * survives the app being closed.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "db_day.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int checks;
#define MIN 60000LL

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

static struct db_day_in base(void)
{
    struct db_day_in in = { .hour = 10, .alarm_on = true, .alarm_minutes = 600, .alarm_key = 100, .mail_on = true,
                            .unread = 0, .quiet_on = true };

    return in;
}

static void test_soon(void)
{
    struct db_day d;
    struct db_day_in in = base();

    db_day_init(&d, 0);
    check("an ordinary day: no card", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.alarm_minutes = 11;
    check("11 minutes: not yet", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.alarm_minutes = 10;
    check("10 minutes: said", db_day_update(&d, &in, 0) == DB_CARD_SOON);
    db_day_answer(&d, DB_CARD_SOON, &in, 0);
    in.alarm_minutes = 3;
    check("answered: not said again", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.alarm_key = 104;
    check("another alarm close behind is news", db_day_update(&d, &in, 0) == DB_CARD_SOON);
    in = base();
    db_day_init(&d, 0);
    in.alarm_minutes = 5;
    db_day_answer(&d, DB_CARD_SOON, &in, 0);
    in.alarm_minutes = 10080;
    db_day_update(&d, &in, 0);
    in.alarm_minutes = 5;
    check("the same alarm next week is said again", db_day_update(&d, &in, 0) == DB_CARD_SOON);
    in.alarm_minutes = 0;
    check("ringing now: Clock's, not a card", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.alarm_minutes = 5;
    in.alarm_on = false;
    check("switched off: nothing", db_day_update(&d, &in, 0) == DB_CARD_NONE);
}

static void test_mail(void)
{
    struct db_day d;
    struct db_day_in in = base();

    db_day_init(&d, 0);
    in.unread = -1;
    check("RIFT not running: no card", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.unread = 2;
    check("two unread: mail", db_day_update(&d, &in, 0) == DB_CARD_MAIL);
    db_day_answer(&d, DB_CARD_MAIL, &in, 0);
    check("LATER: gone", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.unread = 3;
    check("a third: said again", db_day_update(&d, &in, 0) == DB_CARD_MAIL);
    db_day_answer(&d, DB_CARD_MAIL, &in, 0);
    in.unread = 0;
    db_day_update(&d, &in, 0);
    in.unread = 1;
    check("read, and then one more: new again", db_day_update(&d, &in, 0) == DB_CARD_MAIL);
    in.unread = -1;
    db_day_update(&d, &in, 0);
    in.unread = 1;
    in.mail_on = false;
    check("switched off: nothing", db_day_update(&d, &in, 0) == DB_CARD_NONE);
    in.mail_on = true;
    in.alarm_minutes = 5;
    check("an alarm soon comes before mail", db_day_update(&d, &in, 0) == DB_CARD_SOON);
}

static void test_quiet(void)
{
    struct db_day d;
    struct db_day_in in = base();
    int h;
    int ok = 1;

    db_day_init(&d, 0);
    in.unread = 4;
    in.alarm_minutes = 4;
    in.rest_on = true;
    for (h = 0; h < 24; h++) {
        in.hour = h;
        ok &= (db_day_update(&d, &in, 100 * MIN) == DB_CARD_NONE) == (h >= 22 || h < 7);
    }
    check("22 to 07 is quiet, and no other hour", ok);
    in.hour = -1;
    check("a clock that is not set is never quiet hours", db_day_update(&d, &in, 0) != DB_CARD_NONE);
    in.hour = 23;
    in.quiet_on = false;
    check("nor when the switch is off", db_day_update(&d, &in, 0) != DB_CARD_NONE);
    in.quiet_on = true;
    db_day_focus(&d, 25, 0, 0);
    check("a session the owner starts runs at night too", db_day_update(&d, &in, 1) == DB_CARD_FOCUS);
    check("and its end is told", db_day_update(&d, &in, 25 * MIN) == DB_CARD_FOCUS_DONE);
}

static void test_focus(void)
{
    struct db_day d;
    struct db_day_in in = base();

    db_day_init(&d, 0);
    check("no length, no session", !db_day_focus(&d, 0, 0, 0) && !db_day_focus(&d, 181, 0, 0) && d.run == DB_CARD_NONE);
    in.unread = 1;
    db_day_focus(&d, 25, 1, 1000);
    in.unread = 3;
    in.alarm_minutes = 2;
    check("a session holds mail and alarms back", db_day_update(&d, &in, 1000) == DB_CARD_FOCUS);
    check("all of it left", db_day_left_ms(&d, 1000) == 25 * MIN && db_day_left_pm(&d, 1000) == 1000);
    check("half way", db_day_left_pm(&d, 1000 + 25 * MIN / 2) == 500);
    check("+ 5 min", db_day_extend(&d) && db_day_left_ms(&d, 1000) == 30 * MIN && db_day_left_pm(&d, 1000) == 1000);
    check("a ms before the end it runs", db_day_update(&d, &in, 1000 + 30 * MIN - 1) == DB_CARD_FOCUS);
    in.alarm_minutes = 600;
    check("then it is done, and stays so", db_day_update(&d, &in, 1000 + 30 * MIN) == DB_CARD_FOCUS_DONE &&
                                               db_day_update(&d, &in, 1000 + 300 * MIN) == DB_CARD_FOCUS_DONE);
    check("two came meanwhile", db_day_mail_since(&d, 3) == 2 && db_day_mail_since(&d, -1) == 0);
    db_day_answer(&d, DB_CARD_FOCUS_DONE, &in, 1000 + 31 * MIN);
    check("answered: they are not told a second time", db_day_update(&d, &in, 1000 + 31 * MIN) == DB_CARD_NONE);
    db_day_focus(&d, 25, 3, 0);
    db_day_stop(&d, MIN);
    check("END: nothing is said about it", db_day_update(&d, &in, MIN) == DB_CARD_NONE && db_day_left_ms(&d, MIN) == 0);
    check("nothing to extend", !db_day_extend(&d));
    db_day_focus(&d, DB_DAY_RUN_MAX_MIN, 0, 0);
    check("no session past the longest", !db_day_extend(&d));
    db_day_init(&d, 0);
    db_day_break(&d, 0);
    check("a break runs five minutes", db_day_update(&d, &in, 5 * MIN - 1) == DB_CARD_BREAK &&
                                           db_day_update(&d, &in, 5 * MIN) == DB_CARD_BREAK_DONE);
}

static void test_rest(void)
{
    struct db_day d;
    struct db_day_in in = base();

    db_day_init(&d, 0);
    check("off: never", db_day_update(&d, &in, 1000 * MIN) == DB_CARD_NONE);
    in.rest_on = true;
    check("on: after 90 minutes", db_day_update(&d, &in, 90 * MIN - 1) == DB_CARD_NONE &&
                                      db_day_update(&d, &in, 90 * MIN) == DB_CARD_REST);
    db_day_answer(&d, DB_CARD_REST, &in, 90 * MIN);
    check("answered: another 90", db_day_update(&d, &in, 179 * MIN) == DB_CARD_NONE &&
                                      db_day_update(&d, &in, 180 * MIN) == DB_CARD_REST);
    db_day_break(&d, 180 * MIN);
    db_day_update(&d, &in, 185 * MIN);
    db_day_answer(&d, DB_CARD_BREAK_DONE, &in, 185 * MIN);
    check("a break counts as one", db_day_update(&d, &in, 274 * MIN) == DB_CARD_NONE &&
                                       db_day_update(&d, &in, 275 * MIN) == DB_CARD_REST);
}

static void test_kept(void)
{
    struct db_day d;
    struct db_day e;
    struct db_day_in in = base();
    char text[DB_DAY_TEXT_MAX];
    unsigned rev;

    db_day_init(&d, 0);
    db_day_focus(&d, 25, 2, 10 * MIN);
    db_day_set_away(&d, true, 1798200000, 11 * MIN);
    rev = d.rev;
    db_day_set_away(&d, true, 5, 12 * MIN);
    check("away twice is once", d.rev == rev && d.away_ms == 11 * MIN);
    check("it is written", db_day_format(&d, 1000 * MIN, text, sizeof(text)) > 0);
    /* The app opened again: its clock starts at 0, boot time went on. */
    db_day_init(&e, 0);
    db_day_parse(&e, text, 1020 * MIN, 0);
    check("reopened ten minutes in: 15 left", db_day_update(&e, &in, 0) == DB_CARD_FOCUS && db_day_left_ms(&e, 0) == 15 * MIN);
    check("and away since the same time", e.away && e.away_ms == -9 * MIN && e.away_wall == 1798200000);
    db_day_init(&e, 0);
    db_day_parse(&e, text, 1040 * MIN, 0);
    check("reopened just after the end: told", db_day_update(&e, &in, 0) == DB_CARD_FOCUS_DONE);
    db_day_format(&e, 1040 * MIN, text, sizeof(text));
    db_day_init(&e, 0);
    db_day_parse(&e, text, 1041 * MIN, 0);
    check("reopened once more, unanswered: still told, and how long it was",
          db_day_update(&e, &in, 0) == DB_CARD_FOCUS_DONE && e.run_min == 25);
    db_day_format(&d, 1000 * MIN, text, sizeof(text));
    db_day_init(&e, 0);
    db_day_parse(&e, text, 1100 * MIN, 0);
    check("an hour later: no news", db_day_update(&e, &in, 0) == DB_CARD_NONE);
    db_day_init(&e, 0);
    db_day_parse(&e, "run=9 1 1\nrun=3 99999999999 5\ndone=44\nmail=-4 2\nsoon=999999\naway=1 99999999999 3\nx\n\n=\n", 0, 0);
    check("nonsense changes nothing", e.run == DB_CARD_NONE && e.done == DB_CARD_NONE && e.mail_seen == 0 &&
                                          e.soon_seen == -1 && !e.away);
    check("a buffer too small is said", db_day_format(&d, 0, text, 10) == -1);
}

int main(void)
{
    test_soon();
    test_mail();
    test_quiet();
    test_focus();
    test_rest();
    test_kept();
    printf("db_day_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
