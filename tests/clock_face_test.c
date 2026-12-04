/*
 * PocketClock's faces and instruments as arithmetic: where a hand points,
 * which segments a digit lights, how full a gauge is, and when the next
 * alarm rings - all from a reading that is handed in.
 *
 * The last part holds the next-alarm answer to the engine itself: for a
 * spread of alarms and moments, the engine is stepped forward a minute at a
 * time and must ring the alarm this file said would be next, at the minute
 * it said. Needs TZ=UTC, which the Makefile sets.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "clock_face.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int checks;

static void check(const char *what, int ok)
{
    checks++;
    if (!ok) {
        failed++;
        printf("FAIL %s\n", what);
    }
}

static void eq_int(const char *what, int got, int want)
{
    checks++;
    if (got != want) {
        failed++;
        printf("FAIL %s: got %d, want %d\n", what, got, want);
    }
}

static void eq_str(const char *what, const char *got, const char *want)
{
    checks++;
    if (strcmp(got, want) != 0) {
        failed++;
        printf("FAIL %s: got \"%s\", want \"%s\"\n", what, got, want);
    }
}

/* A reading: a weekday (0 = Sunday), a time, a day number that only has to
 * differ from day to day, and a monotonic time. */
static struct clock_now at(int day, int wday, int hour, int minute)
{
    struct clock_now n;

    memset(&n, 0, sizeof(n));
    n.wall.valid = true;
    n.wall.day = 20260900 + day;
    n.wall.wday = wday;
    n.wall.hour = hour;
    n.wall.minute = minute;
    n.wall.epoch = CLOCK_WALL_VALID_FROM + (int64_t)day * 86400 + hour * 3600 + minute * 60;
    n.mono_ms = ((int64_t)day * 1440 + hour * 60 + minute) * 60000;
    return n;
}

/* A minute later. */
static void tick(struct clock_now *n)
{
    n->mono_ms += 60000;
    n->wall.epoch += 60;
    if (++n->wall.minute == 60) {
        n->wall.minute = 0;
        if (++n->wall.hour == 24) {
            n->wall.hour = 0;
            n->wall.day++;
            n->wall.wday = (n->wall.wday + 1) % 7;
        }
    }
}

int main(void)
{
    struct clock_engine e;
    struct clock_next_alarm next;
    struct clock_now now;
    char text[CLOCK_NEXT_TEXT_MAX];
    int x, y, i;

    /* ---- the faces ---- */
    eq_int("six faces", CLOCK_FACE_COUNT, 6);
    for (i = 0; i < CLOCK_FACE_COUNT; i++) {
        char what[64];

        snprintf(what, sizeof(what), "face %d has a name and reads back from its id", i);
        check(what, clock_face_name((unsigned)i)[0] && clock_face_from_id(clock_face_id((unsigned)i)) == (unsigned)i);
    }
    eq_str("the first is Minimal", clock_face_name(0), "Minimal");
    eq_str("stored as its id", clock_face_id(CLOCK_FACE_BEDSIDE), "bedside");
    eq_int("an id nobody knows is the default", (int)clock_face_from_id("sundial"), CLOCK_FACE_DEFAULT);
    eq_int("so is none", (int)clock_face_from_id(NULL), CLOCK_FACE_DEFAULT);
    eq_str("a face that does not exist is named as the default", clock_face_name(99), "Minimal");
    eq_int("next goes on", (int)clock_face_next(0), 1);
    eq_int("and round", (int)clock_face_next(CLOCK_FACE_COUNT - 1), 0);
    eq_int("previous goes back", (int)clock_face_prev(1), 0);
    eq_int("and round", (int)clock_face_prev(0), CLOCK_FACE_COUNT - 1);
    eq_int("from nowhere, next is the first", (int)clock_face_next(99), 0);

    /* ---- hands ---- */
    eq_int("12:00, the hour hand at twelve", clock_face_hour_angle(12, 0), 0);
    eq_int("midnight too", clock_face_hour_angle(0, 0), 0);
    eq_int("3:00 at a quarter turn", clock_face_hour_angle(3, 0), 900);
    eq_int("15:00 the same", clock_face_hour_angle(15, 0), 900);
    eq_int("3:30 halfway to four", clock_face_hour_angle(3, 30), 1050);
    eq_int("11:59 just short of twelve", clock_face_hour_angle(23, 59), 3595);
    eq_int("the minute hand at :00", clock_face_minute_angle(0, 0), 0);
    eq_int("at :15", clock_face_minute_angle(15, 0), 900);
    eq_int("it creeps with the seconds", clock_face_minute_angle(15, 30), 930);
    eq_int("at :59:59", clock_face_minute_angle(59, 59), 3599);
    eq_int("the seconds hand at :30", clock_face_second_angle(30), 1800);
    eq_int("at :59", clock_face_second_angle(59), 3540);
    eq_int("a leap second is drawn at twelve", clock_face_second_angle(60), 0);
    clock_face_point(100, 100, 50, 0, &x, &y);
    check("a hand at twelve points up", x == 100 && y == 50);
    clock_face_point(100, 100, 50, 900, &x, &y);
    check("at three, right", x == 150 && y == 100);
    clock_face_point(100, 100, 50, 1800, &x, &y);
    check("at six, down", x == 100 && y == 150);
    clock_face_point(100, 100, 50, 2700, &x, &y);
    check("at nine, left", x == 50 && y == 100);
    clock_face_point(0, 0, 1000, 450, &x, &y);
    check("halfway to three, up and right alike", x == 707 && y == -707);
    clock_face_point(0, 0, 1000, 300, &x, &y);
    check("at one o'clock: sin 30 and cos 30", x == 500 && y == -866);
    clock_face_point(0, 0, 100, -900, &x, &y);
    check("an angle below zero wraps", x == -100 && y == 0);
    clock_face_point(0, 0, 100, 3600 + 900, &x, &y);
    check("and one past a turn", x == 100 && y == 0);
    {
        /* Every tip is on its circle, to a pixel, all the way round. */
        int off = 0;
        int a;

        for (a = 0; a < 3600; a += 7) {
            long d2;

            clock_face_point(0, 0, 500, a, &x, &y);
            d2 = (long)x * x + (long)y * y;
            off += d2 < 498L * 498 || d2 > 502L * 502;
        }
        eq_int("every tip is on its circle", off, 0);
    }
    clock_face_point(5, 5, 10, 0, NULL, NULL);

    /* ---- seven segments ---- */
    {
        static const int count[10] = { 6, 2, 5, 5, 4, 5, 6, 3, 7, 6 };
        int wrong = 0;
        int d;

        for (d = 0; d < 10; d++) {
            uint8_t s = clock_face_segments(d);
            int n = 0;
            int b;

            for (b = 0; b < 7; b++) {
                n += (s >> b) & 1;
            }
            wrong += n != count[d] || (s & 0x80);
        }
        eq_int("each digit lights the right number of segments", wrong, 0);
    }
    eq_int("8 lights them all", clock_face_segments(8), 0x7F);
    eq_int("1 is the two on the right", clock_face_segments(1), 0x06);
    eq_int("0 is all but the middle", clock_face_segments(0), 0x3F);
    eq_int("what is not a digit is blank", clock_face_segments(10), 0);
    eq_int("nor a negative one", clock_face_segments(-1), 0);
    {
        int same = 0;
        int a, b;

        for (a = 0; a < 10; a++) {
            for (b = a + 1; b < 10; b++) {
                same += clock_face_segments(a) == clock_face_segments(b);
            }
        }
        eq_int("no two digits look alike", same, 0);
    }

    /* ---- gauges ---- */
    eq_int("nothing of something", clock_face_sweep(0, 60), 0);
    eq_int("half", clock_face_sweep(30, 60), 1800);
    eq_int("all", clock_face_sweep(60, 60), 3600);
    eq_int("more than all is all", clock_face_sweep(90, 60), 3600);
    eq_int("less than nothing is nothing", clock_face_sweep(-5, 60), 0);
    eq_int("of nothing, nothing", clock_face_sweep(5, 0), 0);
    eq_int("a day of milliseconds does not overflow", clock_face_sweep(43200000LL, 86400000LL), 1800);
    eq_int("the stopwatch hand at 0", clock_face_stopwatch_angle(0), 0);
    eq_int("at fifteen seconds", clock_face_stopwatch_angle(15000), 900);
    eq_int("it moves within a second", clock_face_stopwatch_angle(15500), 930);
    eq_int("a minute is a turn", clock_face_stopwatch_angle(60000), 0);
    eq_int("ten hours on, still within its turn", clock_face_stopwatch_angle(36000000LL + 30000), 1800);
    eq_int("before the start is the start", clock_face_stopwatch_angle(-10), 0);

    /* ---- the next alarm ---- */
    clock_engine_init(&e);
    now = at(1, 2, 10, 0); /* a Tuesday, 10:00 */
    check("no alarms, nothing next", !clock_face_next_alarm(&e, &now, &next));
    clock_alarm_add(&e, 18, 30, CLOCK_REPEAT_DAILY, "Tea", &now);
    check("one alarm later today", clock_face_next_alarm(&e, &now, &next) && next.index == 0);
    eq_int("in eight and a half hours", next.minutes, 510);
    eq_int("today", next.wday, 2);
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("said so", text, "Today 18:30 - in 8 h 30 min");
    clock_alarm_add(&e, 7, 0, CLOCK_REPEAT_DAILY, NULL, &now);
    clock_face_next_alarm(&e, &now, &next);
    eq_int("an earlier time already gone by today is tomorrow's, so the first is still next", next.index, 0);
    now = at(1, 2, 19, 0);
    clock_engine_step(&e, &now);          /* 18:30 has gone by: it rings */
    clock_alarm_acknowledge(&e, &now);
    check("after it has rung, the next is tomorrow's 07:00", clock_face_next_alarm(&e, &now, &next) && next.index == 1);
    eq_int("in twelve hours", next.minutes, 720);
    eq_int("on Wednesday", next.wday, 3);
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("named by its day", text, "Wed 07:00 - in 12 h");

    /* Weekdays skip the weekend. */
    clock_engine_init(&e);
    now = at(4, 5, 9, 0); /* Friday 09:00 */
    clock_alarm_add(&e, 8, 0, CLOCK_REPEAT_WEEKDAYS, NULL, &now);
    check("a weekday alarm, Friday after its time", clock_face_next_alarm(&e, &now, &next));
    eq_int("is Monday's", next.wday, 1);
    eq_int("three days less an hour away", next.minutes, 3 * 1440 - 60);
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("said by day", text, "Mon 08:00 - in 71 h");
    now = at(5, 6, 7, 0); /* Saturday 07:00: before its time, and still not today */
    clock_face_next_alarm(&e, &now, &next);
    eq_int("on a Saturday before 08:00 it is still Monday's", next.wday, 1);

    /* Off is off; no time is no promise. */
    clock_alarm_set_enabled(&e, 0, false, &now);
    check("an alarm switched off is not next", !clock_face_next_alarm(&e, &now, &next));
    clock_alarm_set_enabled(&e, 0, true, &now);
    now.wall.valid = false;
    check("with no time set nothing is promised", !clock_face_next_alarm(&e, &now, &next));
    check("nor to nobody", !clock_face_next_alarm(NULL, &now, &next) && !clock_face_next_alarm(&e, NULL, &next) &&
                               !clock_face_next_alarm(&e, &now, NULL));

    /* A snooze comes first, and is measured on the monotonic clock. */
    clock_engine_init(&e);
    now = at(1, 2, 6, 59);
    clock_alarm_add(&e, 7, 0, CLOCK_REPEAT_DAILY, NULL, &now);
    clock_alarm_add(&e, 7, 5, CLOCK_REPEAT_DAILY, NULL, &now);
    clock_engine_step(&e, &now); /* the engine has seen a real clock */
    tick(&now);
    clock_engine_step(&e, &now);
    check("07:00 rings", e.ringing == CLOCK_RING_ALARM && e.ringing_alarm == 0);
    clock_alarm_snooze(&e, &now);
    check("snoozed: the other alarm, five minutes off, is next", clock_face_next_alarm(&e, &now, &next) && next.index == 1 && next.minutes == 5);
    for (i = 0; i < 5; i++) {
        tick(&now);
        clock_engine_step(&e, &now);
    }
    clock_alarm_acknowledge(&e, &now);
    check("then the snooze is, four minutes off", clock_face_next_alarm(&e, &now, &next) && next.index == 0 && next.snoozed && next.minutes == 4);
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("and says it is one", text, "Snoozed - in 4 min");

    /* The words. */
    memset(&next, 0, sizeof(next));
    next.minutes = 0;
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("due now", text, "Now");
    next.minutes = 45;
    next.wday = now.wall.wday;
    next.hour = 9;
    next.minute = 5;
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("under an hour", text, "Today 09:05 - in 45 min");
    next.minutes = 7 * 1440;
    clock_face_next_alarm_text(&next, &now, text, sizeof(text));
    eq_str("a week on is named by its day, not Today", text, "Tue 09:05 - in 168 h");
    clock_face_next_alarm_text(NULL, &now, text, sizeof(text));
    eq_str("nothing, for nothing", text, "");
    clock_face_next_alarm_text(&next, &now, NULL, 0);

    /* ---- held to the engine ---- *
     * Whatever this file says is next must be what the engine rings next,
     * at the minute it said: stepped a minute at a time from a spread of
     * starting moments, for each repeat. */
    {
        static const struct {
            int hour, minute, repeat;
        } alarms[] = {
            { 7, 0, CLOCK_REPEAT_DAILY }, { 12, 30, CLOCK_REPEAT_WEEKDAYS }, { 23, 59, CLOCK_REPEAT_ONCE },
            { 0, 0, CLOCK_REPEAT_WEEKDAYS }, { 18, 45, CLOCK_REPEAT_DAILY },
        };
        int disagreements = 0;
        int runs = 0;
        int start;

        for (start = 0; start < 7 * 24; start += 5) {
            size_t k;

            clock_engine_init(&e);
            now = at(1 + start / 24, (2 + start / 24) % 7, start % 24, 17);
            for (k = 0; k < sizeof(alarms) / sizeof(alarms[0]); k++) {
                clock_alarm_add(&e, alarms[k].hour, alarms[k].minute, (enum clock_repeat)alarms[k].repeat, NULL,
                                &now);
            }
            /* The engine has to have seen a valid clock once before it
             * will ring anything. */
            clock_engine_step(&e, &now);
            if (e.ringing != CLOCK_RING_NONE) {
                clock_alarm_acknowledge(&e, &now);
            }
            for (i = 0; i < 4; i++) {
                int minutes;
                int waited = 0;

                if (!clock_face_next_alarm(&e, &now, &next)) {
                    break;
                }
                minutes = next.minutes;
                while (e.ringing == CLOCK_RING_NONE && waited < 9 * 1440) {
                    tick(&now);
                    waited++;
                    clock_engine_step(&e, &now);
                }
                runs++;
                if (e.ringing != CLOCK_RING_ALARM || e.ringing_alarm != next.index || waited != minutes) {
                    disagreements++;
                    if (disagreements <= 3) {
                        printf("     start %d ring %d: said alarm %d in %d min, engine rang %d after %d\n", start, i,
                               next.index, minutes, e.ringing_alarm, waited);
                    }
                }
                clock_alarm_acknowledge(&e, &now);
            }
        }
        check("the next alarm was asked about often enough to mean something", runs > 100);
        eq_int("and every time the engine rang the alarm that was said, at the minute that was said", disagreements, 0);
    }

    printf("clock_face_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
