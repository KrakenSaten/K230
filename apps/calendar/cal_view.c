/*
 * PocketCalendar's state. See cal_view.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cal_view.h"

#include <stdio.h>
#include <string.h>

/* What the selected line says when the selected day is also today. The grid
 * says it with an accent and a dot; this says it in words (DS section 2). */
#define TODAY_SUFFIX " - Today"

static void go_to(struct cal_view *v, const struct cal_date *d)
{
    v->view_year = d->year;
    v->view_month = d->month;
    v->have_selection = true;
    v->selected = *d;
}

void cal_view_init(struct cal_view *v, int64_t system_day)
{
    struct cal_date today;

    if (!v) {
        return;
    }
    memset(v, 0, sizeof(*v));
    v->view_year = CAL_FALLBACK_YEAR;
    v->view_month = CAL_FALLBACK_MONTH;
    if (cal_date_from_day(system_day, &today)) {
        v->have_today = true;
        v->today = today;
        go_to(v, &today);
    }
}

bool cal_view_set_system_day(struct cal_view *v, int64_t system_day)
{
    struct cal_date today;

    if (!v) {
        return false;
    }
    if (!cal_date_from_day(system_day, &today)) {
        /* The clock is not set, or has stopped being believable. Drop today
         * so no cell is marked; leave the month on screen and the selection
         * alone, because the user may be reading them. */
        if (!v->have_today) {
            return false;
        }
        v->have_today = false;
        memset(&v->today, 0, sizeof(v->today));
        return true;
    }
    if (!v->have_today) {
        /* The board has just learned the date. */
        v->have_today = true;
        v->today = today;
        go_to(v, &today);
        return true;
    }
    if (cal_date_equal(&v->today, &today)) {
        return false;
    }
    /* A new day. Only the mark moves. */
    v->today = today;
    return true;
}

void cal_view_prev_month(struct cal_view *v)
{
    if (v && cal_view_can_step(v, -1)) {
        cal_month_add(&v->view_year, &v->view_month, -1);
    }
}

void cal_view_next_month(struct cal_view *v)
{
    if (v && cal_view_can_step(v, 1)) {
        cal_month_add(&v->view_year, &v->view_month, 1);
    }
}

void cal_view_today(struct cal_view *v)
{
    if (!v || !v->have_today) {
        return;
    }
    go_to(v, &v->today);
}

void cal_view_select(struct cal_view *v, int day_of_month)
{
    if (!v) {
        return;
    }
    if (day_of_month < 1 ||
        day_of_month > cal_days_in_month(v->view_year, v->view_month)) {
        return;
    }
    v->have_selection = true;
    v->selected.year = v->view_year;
    v->selected.month = v->view_month;
    v->selected.day = day_of_month;
}

void cal_view_grid(const struct cal_view *v, struct cal_cell out[CAL_CELLS])
{
    uint8_t days[CAL_CELLS];
    int i;

    if (!out) {
        return;
    }
    memset(out, 0, sizeof(struct cal_cell) * CAL_CELLS);
    if (!v) {
        return;
    }
    cal_month_grid(v->view_year, v->view_month, days);
    for (i = 0; i < CAL_CELLS; i++) {
        struct cal_date d;

        out[i].day = days[i];
        if (days[i] == 0) {
            continue;
        }
        d.year = v->view_year;
        d.month = v->view_month;
        d.day = days[i];
        /* have_today is checked first and on every cell: while the date is
         * not set there is no today anywhere, in this month or any other. */
        out[i].is_today = v->have_today && cal_date_equal(&v->today, &d);
        out[i].is_selected = v->have_selection && cal_date_equal(&v->selected, &d);
    }
}

void cal_view_month_text(const struct cal_view *v, char *out, size_t out_len)
{
    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (!v) {
        return;
    }
    cal_format_month(v->view_year, v->view_month, out, out_len);
}

void cal_view_selected_text(const struct cal_view *v, char *out, size_t out_len)
{
    size_t len;

    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (!v || !v->have_selection) {
        return;
    }
    cal_format_date(&v->selected, out, out_len);
    if (!v->have_today || !cal_date_equal(&v->selected, &v->today)) {
        return;
    }
    len = strlen(out);
    if (len == 0 || len + sizeof(TODAY_SUFFIX) > out_len) {
        return;
    }
    memcpy(out + len, TODAY_SUFFIX, sizeof(TODAY_SUFFIX));
}

bool cal_view_date_set(const struct cal_view *v)
{
    return v && v->have_today;
}

/* ---- Calendar 2.0 -------------------------------------------------------- */

bool cal_view_can_step(const struct cal_view *v, int delta)
{
    int year;
    int month;

    if (!v) {
        return false;
    }
    year = v->view_year;
    month = v->view_month;
    cal_month_add(&year, &month, delta);
    return year >= CAL_YEAR_MIN && year <= CAL_YEAR_MAX;
}

/* The Monday the grid starts on: the first of the month, back by however
 * many days its weekday is past Monday. */
static bool grid_origin(const struct cal_view *v, struct cal_date *out)
{
    struct cal_date first;

    first.year = v->view_year;
    first.month = v->view_month;
    first.day = 1;
    return cal_date_add_days(&first, -cal_weekday(&first), out);
}

void cal_view_days(const struct cal_view *v, struct cal_day out[CAL_CELLS])
{
    struct cal_date origin;
    int i;

    if (!out) {
        return;
    }
    memset(out, 0, sizeof(struct cal_day) * CAL_CELLS);
    if (!v || !grid_origin(v, &origin)) {
        return;
    }
    for (i = 0; i < CAL_CELLS; i++) {
        struct cal_day *c = &out[i];

        cal_date_add_days(&origin, i, &c->date);
        if (c->date.year != v->view_year || c->date.month != v->view_month) {
            c->outside = (int8_t)((c->date.year < v->view_year ||
                                   (c->date.year == v->view_year && c->date.month < v->view_month))
                                      ? -1
                                      : 1);
        }
        c->is_weekend = i % CAL_COLS >= 5;
        /* have_today first, on every cell, as in cal_view_grid: no cell of
         * any month is today while the date is not set. */
        c->is_today = v->have_today && cal_date_equal(&v->today, &c->date);
        c->is_selected = v->have_selection && cal_date_equal(&v->selected, &c->date);
    }
}

int cal_view_row_week(const struct cal_view *v, int row)
{
    struct cal_date origin;
    struct cal_date monday;

    if (!v || row < 0 || row >= CAL_ROWS || !grid_origin(v, &origin)) {
        return 0;
    }
    cal_date_add_days(&origin, row * CAL_COLS, &monday);
    return cal_iso_week(&monday, NULL);
}

void cal_view_select_date(struct cal_view *v, const struct cal_date *d)
{
    if (!v || !cal_date_valid(d) || d->year < CAL_YEAR_MIN || d->year > CAL_YEAR_MAX) {
        return;
    }
    go_to(v, d);
}

void cal_view_goto(struct cal_view *v, int year, int month)
{
    if (!v || month < 1 || month > 12) {
        return;
    }
    if (year < CAL_YEAR_MIN) {
        year = CAL_YEAR_MIN;
    }
    if (year > CAL_YEAR_MAX) {
        year = CAL_YEAR_MAX;
    }
    v->view_year = year;
    v->view_month = month;
}

void cal_view_week_text(const struct cal_view *v, char *out, size_t out_len)
{
    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (!v || !v->have_selection) {
        return;
    }
    snprintf(out, out_len, "Week %d - Day %d", cal_iso_week(&v->selected, NULL), cal_day_of_year(&v->selected));
}

void cal_view_relative_text(const struct cal_view *v, char *out, size_t out_len)
{
    int64_t n;

    if (!out || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (!v || !v->have_selection || !v->have_today) {
        return;
    }
    n = cal_days_between(&v->today, &v->selected);
    if (n == 0) {
        snprintf(out, out_len, "Today");
    } else if (n == 1) {
        snprintf(out, out_len, "Tomorrow");
    } else if (n == -1) {
        snprintf(out, out_len, "Yesterday");
    } else if (n > 0) {
        snprintf(out, out_len, "In %lld days", (long long)n);
    } else {
        snprintf(out, out_len, "%lld days ago", (long long)-n);
    }
}
