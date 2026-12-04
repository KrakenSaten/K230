/*
 * PocketClock's alert sounds as arithmetic: which notes fall due when.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "clock_chime.h"

#include "audio_effects/effects.h"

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

/* Every note of c between two moments, as a count. */
static int due(const struct clock_chime *c, long from, long to)
{
    uint8_t out[CLOCK_CHIME_NOTES];

    return clock_chime_due(c, from, to, out, CLOCK_CHIME_NOTES);
}

int main(void)
{
    const struct clock_chime *chime = clock_chime_alarm(0);
    const struct clock_chime *timer = clock_chime_timer();
    uint8_t out[CLOCK_CHIME_NOTES];
    unsigned i;

    /* ---- the sounds themselves ---- */
    check("there are four alarm sounds", CLOCK_SOUND_COUNT == 4);
    for (i = 0; i < CLOCK_SOUND_COUNT; i++) {
        const struct clock_chime *c = clock_chime_alarm(i);
        char what[96];
        int j, ok = 1, order = 1;

        snprintf(what, sizeof(what), "sound %u has a name and an id", i);
        check(what, c->name && c->name[0] && c->id && c->id[0]);
        snprintf(what, sizeof(what), "sound %u has one to six notes", i);
        check(what, c->notes >= 1 && c->notes <= CLOCK_CHIME_NOTES);
        for (j = 0; j < c->notes; j++) {
            /* Clock's own notes, appended to the bank: never a game's cue. */
            ok = ok && c->note[j].effect >= AUDIO_EFFECT_ALERT_CHIME_LOW &&
                 c->note[j].effect < AUDIO_EFFECT_KINDS && c->note[j].at_ms < c->period_ms;
            order = order && (j == 0 || c->note[j].at_ms > c->note[j - 1].at_ms);
        }
        snprintf(what, sizeof(what), "sound %u plays only Clock's notes, inside its turn", i);
        check(what, ok);
        snprintf(what, sizeof(what), "sound %u's notes are in order, the first at 0", i);
        check(what, order && c->note[0].at_ms == 0);
        /* One audio session for the whole alert: the client lets a session
         * go 2.5 s after the last note asked for. */
        snprintf(what, sizeof(what), "sound %u's turn is under the client's 2.5 s idle release", i);
        check(what, c->period_ms >= 1000 && c->period_ms < 2500);
        /* And the last note has rung out before the next turn begins: a
         * note is at most 0.4 s (AUDIO_EFFECT_FRAMES at 48 kHz). */
        snprintf(what, sizeof(what), "sound %u rests between turns", i);
        check(what, c->period_ms - c->note[c->notes - 1].at_ms >= 400);
        snprintf(what, sizeof(what), "sound %u's id reads back as itself", i);
        check(what, clock_chime_from_id(clock_chime_id(i)) == i);
    }
    check("the ids are all different", strcmp(clock_chime_id(0), clock_chime_id(1)) != 0 &&
                                           strcmp(clock_chime_id(1), clock_chime_id(2)) != 0 &&
                                           strcmp(clock_chime_id(2), clock_chime_id(3)) != 0 &&
                                           strcmp(clock_chime_id(0), clock_chime_id(3)) != 0);
    check("a sound that does not exist is the default", clock_chime_alarm(99) == clock_chime_alarm(CLOCK_SOUND_DEFAULT));
    check("so is an id nobody knows", clock_chime_from_id("klaxon") == CLOCK_SOUND_DEFAULT &&
                                          clock_chime_from_id("") == CLOCK_SOUND_DEFAULT &&
                                          clock_chime_from_id(NULL) == CLOCK_SOUND_DEFAULT);
    check("the timer's sound is none of the alarms'",
          timer != clock_chime_alarm(0) && timer != clock_chime_alarm(1) && timer != clock_chime_alarm(2) &&
              timer != clock_chime_alarm(3) && timer->notes == 3 && timer->period_ms < 2500);
    check("the bank kept every id it had: Clock's begin after Radar's last",
          AUDIO_EFFECT_ALERT_CHIME_LOW == 37 && AUDIO_EFFECT_RADAR_OVER == 36 && AUDIO_EFFECT_FLEET_KEY == 17 &&
              AUDIO_EFFECT_ROTOR_GUN == 10 && AUDIO_EFFECT_KINDS == 43 &&
              AUDIO_EFFECT_ALERT_WOOD_HIGH == AUDIO_EFFECT_KINDS - 1);

    /* ---- which notes are due ---- */
    /* Chime: 0 and 380, every 2000. */
    check("the alert's first instant is a note's time", due(chime, -1, 0) == 1);
    check("and it is the low one", clock_chime_due(chime, -1, 0, out, 6) == 1 && out[0] == AUDIO_EFFECT_ALERT_CHIME_LOW);
    check("nothing more until the second note", due(chime, 0, 379) == 0);
    check("the second note at 380", clock_chime_due(chime, 379, 380, out, 6) == 1 && out[0] == AUDIO_EFFECT_ALERT_CHIME_HIGH);
    check("a note is due once, not at both ends of two polls", due(chime, 380, 430) == 0);
    check("then the rest of the turn is silence", due(chime, 380, 1999) == 0);
    check("the second turn begins at 2000", due(chime, 1999, 2000) == 1);
    check("a poll that spans both notes gets both, in order",
          clock_chime_due(chime, -1, 400, out, 6) == 2 && out[0] == AUDIO_EFFECT_ALERT_CHIME_LOW &&
              out[1] == AUDIO_EFFECT_ALERT_CHIME_HIGH);
    check("and one across a turn's end gets the next turn's first", due(chime, 1950, 2050) == 1);
    {
        /* Polled every 50 ms for a minute: each turn's notes exactly once. */
        long t;
        int total = 0;

        for (t = 0; t <= 60000; t += 50) {
            total += due(chime, t - 50, t);
        }
        check("a minute of 50 ms polls is 30 turns and the 31st's first note", total == 30 * 2 + 1);
        total = 0;
        for (t = 0; t <= 60000; t += 37) {
            total += due(chime, t - 37, t);
        }
        /* 37 does not divide a minute: the last poll is at 59 977, short of
         * the 31st turn. */
        check("and at an awkward poll period, thirty whole turns", total == 30 * 2);
    }
    /* Held up for a long time: one turn's worth, never a burst. */
    check("ten seconds late is one turn's notes, not five", due(chime, 0, 10000) == 2);
    check("an hour late likewise", due(chime, 100, 3600000) <= chime->notes);
    check("far into a ring the arithmetic still holds", due(chime, 86400000L - 1, 86400000L) == 1);
    /* Beacon: four notes at 0, 150, 300, 450. */
    check("four beeps in the first half second", due(clock_chime_alarm(1), -1, 500) == 4);
    check("the timer's three", due(timer, -1, 600) == 3);

    /* ---- what is refused ---- */
    check("no pattern, no notes", clock_chime_due(NULL, -1, 100, out, 6) == 0);
    check("nowhere to write, none", clock_chime_due(chime, -1, 100, NULL, 6) == 0);
    check("no room, none", clock_chime_due(chime, -1, 100, out, 0) == 0);
    check("an empty span", due(chime, 100, 100) == 0);
    check("a span that runs backwards", due(chime, 500, 100) == 0);
    check("before the beginning", due(chime, -500, -1) == 0);
    check("room for one gives the first only",
          clock_chime_due(chime, -1, 400, out, 1) == 1 && out[0] == AUDIO_EFFECT_ALERT_CHIME_LOW);

    printf("clock_chime_test: %d checks, %d failure(s)\n", checks, failed);
    return failed ? 1 : 0;
}
