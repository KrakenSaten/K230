/*
 * What PocketClock's faces and instruments show, as arithmetic.
 *
 * Pure. No LVGL, no I/O, no clock. Every angle a hand points at, every
 * segment a digit lights, how full a ring is and when the next alarm will
 * ring is worked out here from a reading that is handed in - the wall clock
 * for the faces, elapsed monotonic time for the stopwatch and the timer - so
 * the drawing (clock_draw.c) only puts ink where it is told and a picture
 * can never be the source of a time. An animation frame that comes late
 * draws the hand where the reading puts it; nothing is counted in frames.
 *
 * Angles are tenths of a degree clockwise from twelve o'clock, 0 to 3599.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETCLOCK_FACE_H
#define POCKETCLOCK_FACE_H

#include "clock_engine.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The faces. Appended to, never reordered: the stored choice is the id
 * string, but the tests and the pictures name them in this order. */
enum clock_face_kind {
    CLOCK_FACE_MINIMAL = 0, /* large digits and a hairline of the minute */
    CLOCK_FACE_PRECISION,   /* an analog dial: sixty marks, three hands */
    CLOCK_FACE_CHRONO,      /* a chronograph: two sub-dials and a minute track */
    CLOCK_FACE_RETRO,       /* seven-segment digits with their unlit segments */
    CLOCK_FACE_INSTRUMENT,  /* three concentric gauges: hours, minutes, seconds */
    CLOCK_FACE_BEDSIDE,     /* the largest digits the room allows, and little else */
    CLOCK_FACE_COUNT
};
#define CLOCK_FACE_DEFAULT CLOCK_FACE_MINIMAL

const char *clock_face_name(unsigned face); /* "Minimal"; the default's for one that is not a face */
const char *clock_face_id(unsigned face);   /* "minimal": what is stored */
unsigned clock_face_from_id(const char *id);
/* The face after this one, round to the first, and the one before. */
unsigned clock_face_next(unsigned face);
unsigned clock_face_prev(unsigned face);

/* ---- hands ---- */

/* The hour hand moves with the minutes: 3:30 is halfway from 3 to 4. */
int clock_face_hour_angle(int hour, int minute);
/* The minute hand moves with the seconds, a tenth of a degree a second. */
int clock_face_minute_angle(int minute, int second);
/* The seconds hand steps once a second, as a quartz movement's does. */
int clock_face_second_angle(int second);
/* A hand's tip: the point r from (cx, cy) at angle, in whole pixels. */
void clock_face_point(int cx, int cy, int r, int angle, int *x, int *y);

/* ---- seven segments ---- */

/* Which of a digit's segments are lit, bit 0 = a (top) clockwise to f, bit
 * 6 = g (middle). 0 for anything that is not 0-9: blank. */
uint8_t clock_face_segments(int digit);

/* ---- gauges ---- */

/* How much of a turn, in tenths of a degree (0-3600), part is of whole.
 * Held to the ends; 0 when whole is not positive. */
int clock_face_sweep(int64_t part, int64_t whole);
/* The stopwatch's sweep hand: where in its minute elapsed_ms is. */
int clock_face_stopwatch_angle(int64_t elapsed_ms);

/* ---- the next alarm ---- */

struct clock_next_alarm {
    int index;       /* which alarm */
    int minutes;     /* from now until it rings; 0 when it is due this minute */
    int wday;        /* the day it rings on, 0 = Sunday */
    int hour;
    int minute;
    bool snoozed;    /* it is a snooze that is next, not a set time */
};

/* The alarm that will ring next, by the engine's own rules: switched on, on
 * a day its repeat covers, and not already fired that day. A snooze in
 * flight comes before any set time. Returns false - and there is nothing to
 * say - when no alarm is on, or when the wall clock is not set, because then
 * no alarm can ring at all and none may be promised. */
bool clock_face_next_alarm(const struct clock_engine *e, const struct clock_now *now,
                           struct clock_next_alarm *out);
/* "Mon 07:00 - in 13 h 2 min", "Today 18:30 - in 45 min", "Snoozed - in 9
 * min", "Now". */
void clock_face_next_alarm_text(const struct clock_next_alarm *n, const struct clock_now *now, char *out,
                                size_t out_len);
#define CLOCK_NEXT_TEXT_MAX 48

#endif
