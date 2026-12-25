/*
 * What Pip says about the day. See db_day.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "db_day.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define MINUTE_MS 60000LL

void db_day_init(struct db_day *d, int64_t now)
{
    memset(d, 0, sizeof(*d));
    d->work_ms = now;
    d->mail_start = -1;
    d->soon_seen = -1;
}

static void begin(struct db_day *d, enum db_day_card run, int minutes, int64_t now)
{
    d->run = run;
    d->run_min = minutes;
    d->end_ms = now + minutes * MINUTE_MS;
    d->done = DB_CARD_NONE;
    d->rev++;
}

bool db_day_focus(struct db_day *d, int minutes, int unread, int64_t now)
{
    if (minutes < 1 || minutes > DB_DAY_RUN_MAX_MIN) {
        return false;
    }
    begin(d, DB_CARD_FOCUS, minutes, now);
    d->mail_start = unread;
    return true;
}

bool db_day_break(struct db_day *d, int64_t now)
{
    begin(d, DB_CARD_BREAK, DB_DAY_BREAK_MIN, now);
    return true;
}

bool db_day_extend(struct db_day *d)
{
    if (d->run == DB_CARD_NONE || d->run_min + DB_DAY_EXTEND_MIN > DB_DAY_RUN_MAX_MIN) {
        return false;
    }
    d->run_min += DB_DAY_EXTEND_MIN;
    d->end_ms += DB_DAY_EXTEND_MIN * MINUTE_MS;
    d->rev++;
    return true;
}

void db_day_stop(struct db_day *d, int64_t now)
{
    if (d->run == DB_CARD_NONE) {
        return;
    }
    if (d->run == DB_CARD_BREAK) {
        d->work_ms = now;
    }
    d->run = DB_CARD_NONE;
    d->rev++;
}

bool db_day_quiet(const struct db_day_in *in)
{
    return in->quiet_on && in->hour >= 0 && (in->hour >= DB_DAY_QUIET_FROM || in->hour < DB_DAY_QUIET_TO);
}

void db_day_answer(struct db_day *d, enum db_day_card card, const struct db_day_in *in, int64_t now)
{
    switch (card) {
    case DB_CARD_SOON:
        d->soon_seen = in->alarm_key;
        break;
    case DB_CARD_MAIL:
        d->mail_seen = in->unread > 0 ? in->unread : 0;
        break;
    case DB_CARD_FOCUS_DONE:
        /* What came during the session was on this card. */
        if (in->unread >= 0) {
            d->mail_seen = in->unread;
        }
        d->done = DB_CARD_NONE;
        break;
    case DB_CARD_BREAK_DONE:
        d->done = DB_CARD_NONE;
        break;
    case DB_CARD_REST:
        d->work_ms = now;
        break;
    default:
        return;
    }
    d->rev++;
}

static bool soon(const struct db_day_in *in)
{
    return in->alarm_on && in->alarm_minutes > 0 && in->alarm_minutes <= DB_DAY_SOON_MIN;
}

enum db_day_card db_day_update(struct db_day *d, const struct db_day_in *in, int64_t now)
{
    if (d->run != DB_CARD_NONE && now >= d->end_ms) {
        d->done = d->run == DB_CARD_FOCUS ? DB_CARD_FOCUS_DONE : DB_CARD_BREAK_DONE;
        if (d->run == DB_CARD_BREAK) {
            d->work_ms = now;
        }
        d->run = DB_CARD_NONE;
        d->rev++;
    }
    /* Read in RIFT: what is unread after that is new again. */
    if (in->unread >= 0 && in->unread < d->mail_seen) {
        d->mail_seen = in->unread;
        d->rev++;
    }
    /* The alarm that was answered has rung or gone: next week's is news. */
    if (d->soon_seen >= 0 && !(soon(in) && in->alarm_key == d->soon_seen)) {
        d->soon_seen = -1;
        d->rev++;
    }
    if (d->run != DB_CARD_NONE) {
        return d->run;
    }
    if (d->done != DB_CARD_NONE) {
        return d->done;
    }
    if (db_day_quiet(in)) {
        return DB_CARD_NONE;
    }
    if (soon(in) && in->alarm_key != d->soon_seen) {
        return DB_CARD_SOON;
    }
    if (in->mail_on && in->unread > d->mail_seen) {
        return DB_CARD_MAIL;
    }
    if (in->rest_on && now - d->work_ms >= DB_DAY_REST_MS) {
        return DB_CARD_REST;
    }
    return DB_CARD_NONE;
}

int64_t db_day_left_ms(const struct db_day *d, int64_t now)
{
    return d->run == DB_CARD_NONE || now >= d->end_ms ? 0 : d->end_ms - now;
}

int db_day_left_pm(const struct db_day *d, int64_t now)
{
    int64_t whole = d->run_min * MINUTE_MS;
    int64_t left = db_day_left_ms(d, now);

    return whole <= 0 ? 0 : (int)((left > whole ? whole : left) * 1000 / whole);
}

int db_day_mail_since(const struct db_day *d, int unread)
{
    return unread > 0 && d->mail_start >= 0 && unread > d->mail_start ? unread - d->mail_start : 0;
}

void db_day_set_away(struct db_day *d, bool on, int64_t wall, int64_t now)
{
    if (on == d->away) {
        return;
    }
    d->away = on;
    if (on) {
        d->away_ms = now;
        d->away_wall = wall;
    }
    d->rev++;
}

int db_day_format(const struct db_day *d, int64_t offset, char *out, size_t len)
{
    int n = snprintf(out, len,
                     "run=%d %" PRId64 " %d\ndone=%d\nmail=%d %d\nsoon=%d\nwork=%" PRId64 "\naway=%d %" PRId64
                     " %" PRId64 "\n",
                     (int)d->run, d->end_ms + offset, d->run_min, (int)d->done, d->mail_seen, d->mail_start,
                     d->soon_seen, d->work_ms + offset, d->away ? 1 : 0, d->away_ms + offset, d->away_wall);

    return n < 0 || (size_t)n >= len ? -1 : n;
}

void db_day_parse(struct db_day *d, const char *text, int64_t offset, int64_t now)
{
    while (text && *text) {
        int64_t a;
        int64_t b;
        int p;
        int q;

        if (sscanf(text, "run=%d %" SCNd64 " %d", &p, &a, &q) == 3) {
            a -= offset;
            /* Also of a session that is over: its end says how long it was. */
            if (q >= 1 && q <= DB_DAY_RUN_MAX_MIN) {
                d->run_min = q;
            }
            if ((p == DB_CARD_FOCUS || p == DB_CARD_BREAK) && q >= 1 && q <= DB_DAY_RUN_MAX_MIN &&
                a - now <= q * MINUTE_MS && now - a < DB_DAY_STALE_MS) {
                d->run = (enum db_day_card)p;
                d->end_ms = a;
            }
        } else if (sscanf(text, "done=%d", &p) == 1) {
            if (p == DB_CARD_FOCUS_DONE || p == DB_CARD_BREAK_DONE) {
                d->done = (enum db_day_card)p;
            }
        } else if (sscanf(text, "mail=%d %d", &p, &q) == 2) {
            if (p >= 0 && q >= -1) {
                d->mail_seen = p;
                d->mail_start = q;
            }
        } else if (sscanf(text, "soon=%d", &p) == 1) {
            if (p >= -1 && p < 7 * 24 * 60) {
                d->soon_seen = p;
            }
        } else if (sscanf(text, "work=%" SCNd64, &a) == 1) {
            if (a - offset <= now) {
                d->work_ms = a - offset;
            }
        } else if (sscanf(text, "away=%d %" SCNd64 " %" SCNd64, &p, &a, &b) == 3) {
            if (p == 1 && a - offset <= now && b >= 0) {
                d->away = true;
                d->away_ms = a - offset;
                d->away_wall = b;
            }
        }
        text += strcspn(text, "\n");
        if (*text == '\n') {
            text++;
        }
    }
}
