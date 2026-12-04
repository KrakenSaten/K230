/*
 * PocketClock's faces and instruments as arithmetic. See clock_face.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "clock_face.h"

#include <stdio.h>
#include <string.h>

static const struct {
    const char *id;
    const char *name;
} faces[CLOCK_FACE_COUNT] = {
    { "minimal", "Minimal" },       { "precision", "Precision" }, { "chrono", "Chrono" },
    { "retro", "Retro" },           { "instrument", "Instrument" }, { "bedside", "Bedside" },
};

const char *clock_face_name(unsigned face)
{
    return faces[face < CLOCK_FACE_COUNT ? face : CLOCK_FACE_DEFAULT].name;
}

const char *clock_face_id(unsigned face)
{
    return faces[face < CLOCK_FACE_COUNT ? face : CLOCK_FACE_DEFAULT].id;
}

unsigned clock_face_from_id(const char *id)
{
    unsigned i;

    for (i = 0; id && i < CLOCK_FACE_COUNT; i++) {
        if (strcmp(id, faces[i].id) == 0) {
            return i;
        }
    }
    return CLOCK_FACE_DEFAULT;
}

unsigned clock_face_next(unsigned face)
{
    return face + 1 < CLOCK_FACE_COUNT ? face + 1 : 0;
}

unsigned clock_face_prev(unsigned face)
{
    return face > 0 && face < CLOCK_FACE_COUNT ? face - 1 : CLOCK_FACE_COUNT - 1;
}

/* ---- hands ---- */

static int wrap(int tenths)
{
    tenths %= 3600;
    return tenths < 0 ? tenths + 3600 : tenths;
}

int clock_face_hour_angle(int hour, int minute)
{
    /* Thirty degrees an hour, half a degree a minute. */
    return wrap((hour % 12) * 300 + minute * 5);
}

int clock_face_minute_angle(int minute, int second)
{
    /* Six degrees a minute, a tenth of a degree a second. */
    return wrap(minute * 60 + second);
}

int clock_face_second_angle(int second)
{
    return wrap(second * 60);
}

/* sin(a) * 1024 for a in whole degrees 0-90. A table, so the faces need no
 * libm and draw the same on every build. */
static const int16_t sin1024[91] = {
    0,    18,   36,   54,   71,   89,   107,  125,  143,  160,  178,  195,  213,  230,  248,  265,
    282,  299,  316,  333,  350,  367,  384,  400,  416,  433,  449,  465,  481,  496,  512,  527,
    543,  558,  573,  587,  602,  616,  630,  644,  658,  672,  685,  698,  711,  724,  737,  749,
    761,  773,  784,  796,  807,  818,  828,  839,  849,  859,  868,  878,  887,  896,  904,  912,
    920,  928,  935,  943,  949,  956,  962,  968,  974,  979,  984,  989,  994,  998,  1002, 1005,
    1008, 1011, 1014, 1016, 1018, 1020, 1022, 1023, 1023, 1024, 1024,
};

/* sin of an angle in tenths of a degree, * 1024, interpolated between whole
 * degrees. */
static int sin_tenths(int tenths)
{
    int sign = 1;
    int deg;
    int frac;

    tenths = wrap(tenths);
    if (tenths >= 1800) {
        tenths -= 1800;
        sign = -1;
    }
    if (tenths > 900) {
        tenths = 1800 - tenths;
    }
    deg = tenths / 10;
    frac = tenths % 10;
    if (deg >= 90) {
        return sign * 1024;
    }
    return sign * (sin1024[deg] * (10 - frac) + sin1024[deg + 1] * frac) / 10;
}

void clock_face_point(int cx, int cy, int r, int angle, int *x, int *y)
{
    /* Clockwise from twelve: x grows with the sine, y falls with the
     * cosine. Rounded to the nearest pixel, away from the centre. */
    int sx = sin_tenths(angle) * r;
    int cy1024 = sin_tenths(angle + 900) * r;

    if (x) {
        *x = cx + (sx >= 0 ? sx + 512 : sx - 512) / 1024;
    }
    if (y) {
        *y = cy - (cy1024 >= 0 ? cy1024 + 512 : cy1024 - 512) / 1024;
    }
}

/* ---- seven segments ---- */

uint8_t clock_face_segments(int digit)
{
    /*        a
     *      f   b
     *        g
     *      e   c
     *        d      bits: a=0 b=1 c=2 d=3 e=4 f=5 g=6 */
    static const uint8_t lit[10] = {
        0x3F, /* 0: a b c d e f   */
        0x06, /* 1:   b c         */
        0x5B, /* 2: a b   d e   g */
        0x4F, /* 3: a b c d     g */
        0x66, /* 4:   b c     f g */
        0x6D, /* 5: a   c d   f g */
        0x7D, /* 6: a   c d e f g */
        0x07, /* 7: a b c         */
        0x7F, /* 8: all           */
        0x6F, /* 9: a b c d   f g */
    };

    return digit >= 0 && digit <= 9 ? lit[digit] : 0;
}

/* ---- gauges ---- */

int clock_face_sweep(int64_t part, int64_t whole)
{
    if (whole <= 0 || part <= 0) {
        return 0;
    }
    if (part >= whole) {
        return 3600;
    }
    return (int)(part * 3600 / whole);
}

int clock_face_stopwatch_angle(int64_t elapsed_ms)
{
    if (elapsed_ms < 0) {
        elapsed_ms = 0;
    }
    /* A turn a minute: 3600 tenths in 60 000 ms. */
    return (int)((elapsed_ms % 60000) * 3600 / 60000);
}

/* ---- the next alarm ---- */

static bool covers(uint8_t repeat, int wday)
{
    /* The engine's own rule (clock_engine.c, repeat_covers_day): weekdays
     * are Monday to Friday; once and daily cover every day. */
    return repeat != CLOCK_REPEAT_WEEKDAYS || (wday >= 1 && wday <= 5);
}

bool clock_face_next_alarm(const struct clock_engine *e, const struct clock_now *now,
                           struct clock_next_alarm *out)
{
    int now_min;
    int best = -1;
    struct clock_next_alarm found;
    int i;

    if (!e || !now || !out || !now->wall.valid) {
        return false;
    }
    memset(&found, 0, sizeof(found));
    now_min = now->wall.hour * 60 + now->wall.minute;
    for (i = 0; i < e->alarm_count; i++) {
        const struct clock_alarm *a = &e->alarms[i];
        int at = a->hour * 60 + a->minute;
        int d;

        if (!a->enabled) {
            continue;
        }
        if (a->snooze_until > 0) {
            /* A snooze is elapsed time, measured on the monotonic clock. */
            int64_t left = a->snooze_until - now->mono_ms;
            int minutes = left <= 0 ? 0 : (int)((left + 59999) / 60000);

            if (best < 0 || minutes < best) {
                best = minutes;
                found.index = i;
                found.minutes = minutes;
                found.wday = now->wall.wday;
                found.hour = a->hour;
                found.minute = a->minute;
                found.snoozed = true;
            }
            continue;
        }
        for (d = 0; d <= 7; d++) {
            int wday = (now->wall.wday + d) % 7;
            int minutes;

            if (!covers(a->repeat, wday)) {
                continue;
            }
            if (d == 0) {
                /* Today: only if it has not fired today. Its time may
                 * already have come - then it is due on the next step. */
                if (a->fired_day == now->wall.day) {
                    continue;
                }
                minutes = at > now_min ? at - now_min : 0;
            } else {
                minutes = d * 1440 + at - now_min;
            }
            if (best < 0 || minutes < best) {
                best = minutes;
                found.index = i;
                found.minutes = minutes;
                found.wday = wday;
                found.hour = a->hour;
                found.minute = a->minute;
                found.snoozed = false;
            }
            break;
        }
    }
    if (best < 0) {
        return false;
    }
    *out = found;
    return true;
}

void clock_face_next_alarm_text(const struct clock_next_alarm *n, const struct clock_now *now, char *out,
                                size_t out_len)
{
    static const char *const days[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    char in[24];
    char when[16];

    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (!n) {
        return;
    }
    if (n->minutes <= 0) {
        snprintf(out, out_len, "Now");
        return;
    }
    if (n->minutes < 60) {
        snprintf(in, sizeof(in), "in %d min", n->minutes);
    } else if (n->minutes % 60 == 0) {
        snprintf(in, sizeof(in), "in %d h", n->minutes / 60);
    } else {
        snprintf(in, sizeof(in), "in %d h %d min", n->minutes / 60, n->minutes % 60);
    }
    if (n->snoozed) {
        snprintf(out, out_len, "Snoozed - %s", in);
        return;
    }
    if (now && now->wall.valid && n->wday == now->wall.wday && n->minutes < 1440) {
        snprintf(when, sizeof(when), "Today");
    } else {
        snprintf(when, sizeof(when), "%s", days[((n->wday % 7) + 7) % 7]);
    }
    snprintf(out, out_len, "%s %02d:%02d - %s", when, n->hour, n->minute, in);
}
