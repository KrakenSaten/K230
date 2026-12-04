/*
 * PocketCalendar: a month, and which day it is. A calendar, not a scheduler
 * - there are no events, no reminders and nothing to sync, and
 * tests/calendar_lint.sh fails the build if any appear.
 *
 * This file is the screen and nothing else. Every date decision belongs to
 * cal_date.c and cal_view.c, which are pure and tested; what is here is the
 * month's cells, the date in large, the month and year picker and the
 * once-a-second question to the shell. It reads no clock: the system date
 * arrives through pocketos_shell_system_day(), so there is one reader of the
 * wall clock and one rule about whether the board knows the date (app.h).
 *
 * CALENDAR 2.0 (DS section 65). The month is drawn as a page rather than as
 * a table of boxes: the month's name in display type, numerals on the bare
 * ground, a filled disc for today and a ring for the selected day, the
 * neighbouring months' days muted in the cells they occupy, and the ISO week
 * of each row in a gutter down the side. What the month says about the
 * selected day is said large: the day's number, its weekday, its week and
 * how far it is from today.
 *
 * Motion. A month change slides the page in from the side it came from, in
 * 160 ms; the dates are already the new ones when it starts, so nothing is
 * decided by the animation, and with reduced motion on (DS section 12) the
 * change is applied at once.
 *
 * LAYOUT. One screen in two shapes, chosen from the box the app is given and
 * chosen again whenever that box changes size: tall, the month over what is
 * said about the day, and wide, the two side by side (see "the layout"
 * below). The orientation is the system's (DS section 21.2); nothing here
 * asks for it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cal_app.h"
#include "cal_view.h"

#include "app.h"
#include "pocketui.h"

#include <stdio.h>
#include <string.h>

/* The month's own measures. Seven columns share what the week gutter leaves
 * of the body: on the reference panel 66 or 67 px each, over the 64 px
 * minimum touch target of C1, and 92 px tall - a larger target than the 72
 * px squares Calendar had before the gutter was added. */
#define CELL_GAP 4
#define CELL_H 92
#define WEEK_GUTTER_W 32
#define WEEKDAY_ROW_H 36
#define NAV_H 64
#define NAV_BUTTON 64
#define NAV_GAP 8
/* The marks. Today's disc and the selection's ring are circles in the middle
 * of the cell, the ring outside the disc so a day can be both at once. */
#define MARK_MARGIN 6
#define MARK_MAX 62
#define RING_W 2
#define DISC_INSET 6
/* The year meter: a hairline of the year with the part gone by filled. */
#define METER_H 4
/* A month in the picker, when there is height to choose it. */
#define PICK_ROW_H 96
/* A page turn. */
#define SLIDE_MS 160
#define SLIDE_PX 28

/* The wide shape: what is said about the day in a column of its own beside
 * the month. Chosen only when that column keeps the room its title needs,
 * the month keeps seven 64 px columns and the weeks stay at least as tall as
 * DS section 7's paired buttons. */
#define CAL_SIDE_W 480
#define WIDE_WEEKDAY_ROW_H 24
#define WIDE_CELL_MIN_H 56
#define WIDE_MONTH_MIN_W (WEEK_GUTTER_W + CELL_GAP + CAL_COLS * POCKETUI_TOUCH_MIN + (CAL_COLS - 1) * CELL_GAP)
#define WIDE_MONTH_MIN_H (WIDE_WEEKDAY_ROW_H + CAL_ROWS * (CELL_GAP + WIDE_CELL_MIN_H))
/* The tall shape with room to spare gives the rest to the panel and keeps
 * Today at the foot, under the thumb. Without that room it is one column
 * that scrolls. */
#define TALL_PANEL_MIN_H 200
#define TALL_MONTH_H (WEEKDAY_ROW_H + CAL_ROWS * (CELL_GAP + CELL_H))
#define TALL_MIN_H (NAV_H + TALL_MONTH_H + TALL_PANEL_MIN_H + POCKETUI_ROW_H + 3 * POCKETUI_PAD)

struct cal_app {
    struct cal_view view;
    lv_obj_t *screen;
    lv_obj_t *frame;    /* the app's own box in the body: everything below */
    /* What the layout in force was chosen from, and the one place that
     * decides whether a pass is needed at all (pocketui.h). */
    struct pocketui_layout_guard layout_guard;
    bool wide;
    lv_obj_t *nav;   /* the month's name, previous and next */
    lv_obj_t *prev;
    lv_obj_t *next;
    lv_obj_t *title; /* the month and the year: a tap opens the picker */
    lv_obj_t *month_label;
    lv_obj_t *year_label;
    lv_obj_t *month; /* the weekday headings over the six weeks */
    lv_obj_t *headings;
    lv_obj_t *heading[CAL_COLS];
    lv_obj_t *week[CAL_ROWS];
    lv_obj_t *cell[CAL_CELLS];
    lv_obj_t *cell_label[CAL_CELLS];
    lv_obj_t *panel; /* the notice and the selected day in large */
    lv_obj_t *notice;
    lv_obj_t *notice_title;
    lv_obj_t *hero;
    lv_obj_t *hero_day;
    lv_obj_t *hero_weekday;
    lv_obj_t *hero_month;
    lv_obj_t *hero_week;
    lv_obj_t *hero_meter;
    lv_obj_t *hero_relative;
    lv_obj_t *today_button;
    /* The month and year picker, built once and shown over the frame. */
    lv_obj_t *picker;
    lv_obj_t *picker_year;
    lv_obj_t *picker_months;
    lv_obj_t *picker_month[12];
    int picker_view_year;
    /* What the cells were last painted as, so a tick that changes nothing
     * touches nothing. */
    struct cal_day drawn[CAL_CELLS];
    bool drawn_valid;
    int today_look; /* enum today_look, or -1 before the first paint */
    bool hero_compact;
};

static void set_text(lv_obj_t *label, const char *text)
{
    if (label && strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (!obj) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Today has three looks. With no date it is disabled, the treatment every
 * app uses: the disabled role and no taps, so a button that cannot act also
 * cannot be pressed (DS §9). With the screen already on today it is at rest,
 * a quiet key that changes nothing. Away from today - another month, or
 * another day picked - it is the one filled key on the screen, because then
 * it is the way back. */
enum today_look {
    TODAY_DISABLED = 0,
    TODAY_AT_REST,
    TODAY_WAY_BACK
};

static void today_set_look(struct cal_app *a, enum today_look look)
{
    static const enum pos_style_role role[] = { POS_STYLE_BUTTON_DISABLED, POS_STYLE_BUTTON_SECONDARY,
                                                POS_STYLE_BUTTON_PRIMARY };
    lv_obj_t *button = a->today_button;
    int i;

    if (!button || a->today_look == (int)look) {
        return;
    }
    a->today_look = (int)look;
    for (i = 0; i < 3; i++) {
        lv_obj_remove_style(button, pos_style(role[i]), 0);
    }
    pos_style_add(button, role[look], 0);
    if (look == TODAY_DISABLED) {
        lv_obj_remove_flag(button, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_invalidate(button);
}

/* ---- painting ---------------------------------------------------------- */

/* A numeral's colour says what kind of day it is: today's is drawn on its
 * disc and a neighbouring month's is muted. Neither is the only thing that
 * says so - the disc is a shape, and a neighbouring month's days are outside
 * the run of 1 to 31. The weekend is not a colour at all: it is the band the
 * month draws behind Saturday and Sunday. */
static enum pos_color_token cell_ink(const struct cal_day *c)
{
    if (c->is_today) {
        return POS_COLOR_TEXT_ON_ACCENT;
    }
    if (c->outside) {
        return POS_COLOR_TEXT_MUTED;
    }
    return POS_COLOR_TEXT_PRIMARY;
}

static void paint_cell(struct cal_app *a, int i, const struct cal_day *c)
{
    lv_obj_t *label = a->cell_label[i];
    char num[4];

    /* Every cell is a date and keeps its place in the row: a neighbouring
     * month's day is drawn muted rather than hidden, which is also what
     * keeps the first of the month in its own column. */
    snprintf(num, sizeof(num), "%d", c->date.day);
    set_text(label, num);
    pos_obj_paint(label, POS_PAINT_TEXT, cell_ink(c), 0, 0);
}

static void paint_hero(struct cal_app *a, bool date_set)
{
    const struct cal_view *v = &a->view;
    char buf[CAL_DATE_TEXT_MAX];
    bool compact = !date_set;

    set_hidden(a->hero, !v->have_selection);
    if (!v->have_selection) {
        return;
    }
    snprintf(buf, sizeof(buf), "%d", v->selected.day);
    set_text(a->hero_day, buf);
    /* The numeral shares the panel with the notice while the date is not
     * set, and gives way to it: the smaller of the two display sizes. */
    if (compact != a->hero_compact) {
        a->hero_compact = compact;
        lv_obj_remove_style(a->hero_day, pos_style(compact ? POS_STYLE_ENV_CLOCK_LARGE : POS_STYLE_ENV_CLOCK), 0);
        pos_style_add(a->hero_day, compact ? POS_STYLE_ENV_CLOCK : POS_STYLE_ENV_CLOCK_LARGE, 0);
    }
    pos_obj_paint(a->hero_day, POS_PAINT_TEXT,
                  date_set && cal_date_equal(&v->selected, &v->today) ? POS_COLOR_ACCENT_PRIMARY
                                                                      : POS_COLOR_TEXT_PRIMARY,
                  0, 0);
    set_text(a->hero_weekday, cal_weekday_name(cal_weekday(&v->selected)));
    cal_format_month(v->selected.year, v->selected.month, buf, sizeof(buf));
    set_text(a->hero_month, buf);
    pos_obj_paint(a->hero_month, POS_PAINT_TEXT, POS_COLOR_TEXT_SECONDARY, 0, 0);
    cal_view_week_text(v, buf, sizeof(buf));
    set_text(a->hero_week, buf);
    cal_view_relative_text(v, buf, sizeof(buf));
    set_text(a->hero_relative, buf);
    set_hidden(a->hero_relative, buf[0] == '\0');
    lv_obj_invalidate(a->hero_meter);
}

static void paint_picker(struct cal_app *a)
{
    char year[12];
    int m;

    if (lv_obj_has_flag(a->picker, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    snprintf(year, sizeof(year), "%d", a->picker_view_year);
    set_text(a->picker_year, year);
    for (m = 0; m < 12; m++) {
        lv_obj_t *button = a->picker_month[m];
        lv_obj_t *label = lv_obj_get_child(button, 0);
        bool shown = a->picker_view_year == a->view.view_year && m + 1 == a->view.view_month;
        bool now = a->view.have_today && a->picker_view_year == a->view.today.year &&
                   m + 1 == a->view.today.month;

        lv_obj_remove_style(button, pos_style(POS_STYLE_SLAB), 0);
        lv_obj_remove_style(button, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
        /* The month on screen is the filled one; this month, when it is
         * another, is named in the accent. */
        pos_style_add(button, shown ? POS_STYLE_BUTTON_PRIMARY : POS_STYLE_SLAB, 0);
        pos_obj_paint(label, POS_PAINT_TEXT, shown ? POS_COLOR_TEXT_ON_ACCENT : POS_COLOR_TEXT_PRIMARY, 0, 0);
        if (now && !shown) {
            pos_obj_paint(label, POS_PAINT_TEXT, POS_COLOR_ACCENT_PRIMARY, 0, 0);
        }
    }
}

static void refresh(struct cal_app *a)
{
    struct cal_day cells[CAL_CELLS];
    char buf[16];
    bool date_set;
    bool marks = !a->drawn_valid;
    int i;

    set_text(a->month_label, cal_month_name(a->view.view_month));
    snprintf(buf, sizeof(buf), "%d", a->view.view_year);
    set_text(a->year_label, buf);

    cal_view_days(&a->view, cells);
    for (i = 0; i < CAL_CELLS; i++) {
        const struct cal_day *was = &a->drawn[i];

        if (a->drawn_valid && cal_date_equal(&was->date, &cells[i].date) && was->outside == cells[i].outside &&
            was->is_today == cells[i].is_today && was->is_selected == cells[i].is_selected) {
            continue;
        }
        marks = true;
        paint_cell(a, i, &cells[i]);
    }
    memcpy(a->drawn, cells, sizeof(cells));
    a->drawn_valid = true;
    if (marks) {
        /* The disc, the ring and the week numbers are drawn by the month
         * itself, under the numerals. */
        lv_obj_invalidate(a->month);
    }

    date_set = cal_view_date_set(&a->view);
    /* The notice is up whenever the board does not know the date; the day in
     * large is up whenever one is selected. Both can be, and while the clock
     * is unset both usually are. */
    paint_hero(a, date_set);
    set_hidden(a->notice, date_set);

    today_set_look(a, !date_set ? TODAY_DISABLED
                                : a->view.view_year == a->view.today.year &&
                                          a->view.view_month == a->view.today.month && a->view.have_selection &&
                                          cal_date_equal(&a->view.selected, &a->view.today)
                                      ? TODAY_AT_REST
                                      : TODAY_WAY_BACK);
    paint_picker(a);
}

/* A theme, a display mode or a text size changed: the colours put on single
 * objects by name are theirs and do not follow by themselves (pos_styles.h). */
static void on_theme(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);

    a->drawn_valid = false;
    refresh(a);
}

/* ---- drawing ----------------------------------------------------------- */

static void draw_text(lv_layer_t *layer, const lv_area_t *box, const char *text, const lv_font_t *font,
                      lv_color_t color, lv_opa_t opa)
{
    lv_draw_label_dsc_t dsc;
    lv_area_t a = *box;
    int32_t h = lv_font_get_line_height(font);

    lv_draw_label_dsc_init(&dsc);
    dsc.text = text;
    dsc.text_local = 1;
    dsc.font = font;
    dsc.color = color;
    dsc.opa = opa;
    dsc.align = LV_TEXT_ALIGN_CENTER;
    a.y1 = box->y1 + (lv_area_get_height(box) - h) / 2;
    a.y2 = a.y1 + h - 1;
    lv_draw_label(layer, &dsc, &a);
}

/* A circle in the middle of a cell, d across: filled, or a ring. */
static void draw_mark(lv_layer_t *layer, const lv_area_t *cell, int32_t d, bool filled, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a;

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    if (filled) {
        dsc.bg_color = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
        dsc.bg_opa = opa;
    } else {
        dsc.bg_opa = LV_OPA_TRANSP;
        dsc.border_color = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
        dsc.border_width = RING_W;
        dsc.border_opa = opa;
    }
    a.x1 = cell->x1 + (lv_area_get_width(cell) - d) / 2;
    a.y1 = cell->y1 + (lv_area_get_height(cell) - d) / 2;
    a.x2 = a.x1 + d - 1;
    a.y2 = a.y1 + d - 1;
    lv_draw_rect(layer, &dsc, &a);
}

/* Under the numerals: the week of each row in the gutter, today's disc and
 * the selection's ring. Everything here is read from what refresh() last
 * painted, so the marks and the numerals cannot disagree. */
static void on_month_draw(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_font_t *font = pos_type_font(pos_type_current(POS_TYPE_META));
    lv_opa_t opa = lv_obj_get_style_opa_recursive(a->month, LV_PART_MAIN);
    lv_area_t box;
    lv_area_t gutter;
    int i;

    if (!layer || !a->drawn_valid) {
        return;
    }
    lv_obj_get_coords(a->month, &box);
    gutter.x1 = box.x1;
    gutter.x2 = box.x1 + WEEK_GUTTER_W - 1;
    lv_obj_get_coords(a->headings, &box);
    gutter.y1 = box.y1;
    gutter.y2 = box.y2;
    draw_text(layer, &gutter, "W", font, pos_theme_color(POS_COLOR_TEXT_MUTED), opa);
    {
        /* The weekend: one quiet band behind Saturday and Sunday, from the
         * headings to the last week. */
        lv_draw_rect_dsc_t band;
        lv_area_t sat;
        lv_area_t sun;

        lv_obj_get_coords(a->heading[5], &sat);
        lv_obj_get_coords(a->cell[CAL_CELLS - 1], &sun);
        lv_draw_rect_dsc_init(&band);
        band.radius = POCKETUI_RADIUS * 2;
        band.bg_color = pos_theme_color(POS_COLOR_SURFACE);
        band.bg_opa = opa;
        sat.x2 = sun.x2;
        sat.y1 = gutter.y1;
        sat.y2 = sun.y2;
        lv_draw_rect(layer, &band, &sat);
    }
    for (i = 0; i < CAL_ROWS; i++) {
        char num[4];
        bool this_week = false;
        int c;

        for (c = 0; c < CAL_COLS; c++) {
            this_week = this_week || a->drawn[i * CAL_COLS + c].is_today;
        }
        lv_obj_get_coords(a->week[i], &box);
        gutter.y1 = box.y1;
        gutter.y2 = box.y2;
        snprintf(num, sizeof(num), "%d", cal_view_row_week(&a->view, i));
        draw_text(layer, &gutter, num, font,
                  pos_theme_color(this_week ? POS_COLOR_ACCENT_PRIMARY : POS_COLOR_TEXT_SECONDARY), opa);
    }
    for (i = 0; i < CAL_CELLS; i++) {
        const struct cal_day *c = &a->drawn[i];
        int32_t d;

        if (!c->is_today && !c->is_selected) {
            continue;
        }
        lv_obj_get_coords(a->cell[i], &box);
        d = LV_MIN(lv_area_get_width(&box), lv_area_get_height(&box)) - MARK_MARGIN;
        d = LV_MIN(d, MARK_MAX);
        if (c->is_today) {
            draw_mark(layer, &box, d - 2 * DISC_INSET, true, opa);
        }
        if (c->is_selected) {
            draw_mark(layer, &box, d, false, opa);
        }
    }
}

/* The year as a line, the part of it gone by filled: where the selected day
 * lies in its year, at a glance. */
static void on_meter_draw(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t dsc;
    lv_area_t box;
    int32_t w;
    int day;
    int days;

    if (!layer || !a->view.have_selection) {
        return;
    }
    lv_obj_get_coords(a->hero_meter, &box);
    w = lv_area_get_width(&box);
    day = cal_day_of_year(&a->view.selected);
    days = cal_is_leap(a->view.selected.year) ? 366 : 365;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = METER_H / 2;
    dsc.bg_color = pos_theme_color(POS_COLOR_SURFACE_RAISED);
    lv_draw_rect(layer, &dsc, &box);
    box.x2 = box.x1 + LV_MAX(METER_H, (int32_t)((int64_t)w * day / days)) - 1;
    dsc.bg_color = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
    lv_draw_rect(layer, &dsc, &box);
}

/* ---- motion ------------------------------------------------------------ */

static void slide_exec(void *obj, int32_t v)
{
    int32_t off = LV_ABS(v);

    lv_obj_set_style_translate_x(obj, v, 0);
    lv_obj_set_style_opa(obj, (lv_opa_t)(LV_OPA_COVER - off * (LV_OPA_COVER - LV_OPA_30) / SLIDE_PX), 0);
}

/* The page comes in from the side the new month lies on. The dates are
 * already the new ones; this only moves them into place. */
static void turn_page(struct cal_app *a, int dir)
{
    lv_anim_t anim;

    lv_anim_delete(a->month, slide_exec);
    slide_exec(a->month, 0);
    if (dir == 0 || pocketos_shell_reduced_motion()) {
        return;
    }
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, a->month);
    lv_anim_set_exec_cb(&anim, slide_exec);
    lv_anim_set_values(&anim, dir > 0 ? SLIDE_PX : -SLIDE_PX, 0);
    lv_anim_set_duration(&anim, SLIDE_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_start(&anim);
}

/* ---- events ------------------------------------------------------------ */

/* Which way the month on screen moved since before: -1, 0 or 1. */
static int moved_from(const struct cal_app *a, int year, int month)
{
    int now = a->view.view_year * 12 + a->view.view_month;
    int was = year * 12 + month;

    return now > was ? 1 : now < was ? -1 : 0;
}

static void step_month(struct cal_app *a, int delta)
{
    int year = a->view.view_year;
    int month = a->view.view_month;

    if (delta < 0) {
        cal_view_prev_month(&a->view);
    } else {
        cal_view_next_month(&a->view);
    }
    refresh(a);
    turn_page(a, moved_from(a, year, month));
}

static void on_prev(lv_event_t *e)
{
    step_month(lv_event_get_user_data(e), -1);
}

static void on_next(lv_event_t *e)
{
    step_month(lv_event_get_user_data(e), 1);
}

static void on_today(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);
    int year = a->view.view_year;
    int month = a->view.view_month;

    cal_view_today(&a->view);
    refresh(a);
    turn_page(a, moved_from(a, year, month));
}

static void on_cell(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    int year = a->view.view_year;
    int month = a->view.view_month;

    if (i < 0 || i >= CAL_CELLS || !a->drawn_valid) {
        return;
    }
    /* The date this cell is showing. A day of a neighbouring month takes its
     * month with it. */
    cal_view_select_date(&a->view, &a->drawn[i].date);
    refresh(a);
    turn_page(a, moved_from(a, year, month));
}

/* A finger drawn across the month turns the page, as the arrows do. The
 * press that began it must not also land on the day it began on. */
static void on_swipe(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_active();
    lv_dir_t dir;

    if (!indev) {
        return;
    }
    dir = lv_indev_get_gesture_dir(indev);
    if (dir != LV_DIR_LEFT && dir != LV_DIR_RIGHT) {
        return;
    }
    lv_indev_wait_release(indev);
    step_month(a, dir == LV_DIR_LEFT ? 1 : -1);
}

static void picker_show(struct cal_app *a, bool show)
{
    set_hidden(a->picker, !show);
    if (show) {
        a->picker_view_year = a->view.view_year;
        lv_obj_move_foreground(a->picker);
        paint_picker(a);
    }
}

static void on_title(lv_event_t *e)
{
    picker_show(lv_event_get_user_data(e), true);
}

static void on_picker_close(lv_event_t *e)
{
    picker_show(lv_event_get_user_data(e), false);
}

static void picker_step_year(struct cal_app *a, int delta)
{
    int year = a->picker_view_year + delta;

    if (year < CAL_YEAR_MIN || year > CAL_YEAR_MAX) {
        return;
    }
    a->picker_view_year = year;
    paint_picker(a);
}

static void on_picker_prev(lv_event_t *e)
{
    picker_step_year(lv_event_get_user_data(e), -1);
}

static void on_picker_next(lv_event_t *e)
{
    picker_step_year(lv_event_get_user_data(e), 1);
}

static void on_picker_month(lv_event_t *e)
{
    struct cal_app *a = lv_event_get_user_data(e);
    int m = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    int year = a->view.view_year;
    int month = a->view.view_month;

    cal_view_goto(&a->view, a->picker_view_year, m);
    picker_show(a, false);
    refresh(a);
    turn_page(a, moved_from(a, year, month));
}

/* ---- building ---------------------------------------------------------- */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);

    lv_obj_remove_style_all(obj);
    /* A box is not a target: only what is made a key takes a finger. */
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

/* A round key with a glyph in the accent: the arrows. */
static lv_obj_t *round_key(lv_obj_t *parent, const char *symbol, lv_event_cb_t cb, struct cal_app *a)
{
    lv_obj_t *key = lv_button_create(parent);
    lv_obj_t *glyph;

    lv_obj_remove_style_all(key);
    pos_style_add(key, POS_STYLE_BUTTON_SECONDARY, 0);
    pos_style_add(key, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(key, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_radius(key, LV_RADIUS_CIRCLE, LV_STATE_PRESSED);
    lv_obj_set_size(key, NAV_BUTTON, NAV_BUTTON);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key, cb, LV_EVENT_CLICKED, a);
    glyph = lv_label_create(key);
    lv_label_set_text(glyph, symbol);
    pos_style_add(glyph, POS_STYLE_SYMBOL, 0);
    pos_style_add(glyph, POS_STYLE_ACCENT_TEXT, 0);
    lv_obj_center(glyph);
    return key;
}

static const int32_t nav_cols[] = { LV_GRID_FR(1), NAV_BUTTON, NAV_BUTTON, LV_GRID_TEMPLATE_LAST };
static const int32_t nav_rows[] = { NAV_H, LV_GRID_TEMPLATE_LAST };

static void build_nav(struct cal_app *a, lv_obj_t *parent)
{
    lv_obj_t *row = plain(parent);

    lv_obj_set_size(row, LV_PCT(100), NAV_H);
    lv_obj_set_grid_dsc_array(row, nav_cols, nav_rows);
    lv_obj_set_style_pad_column(row, NAV_GAP, 0);
    a->nav = row;

    a->prev = round_key(row, LV_SYMBOL_LEFT, on_prev, a);
    lv_obj_set_grid_cell(a->prev, LV_GRID_ALIGN_CENTER, 1, 1, LV_GRID_ALIGN_CENTER, 0, 1);

    /* The month in display type and its year in the accent, as one key: a
     * tap opens the month and year picker. */
    a->title = lv_button_create(row);
    lv_obj_remove_style_all(a->title);
    pos_style_add(a->title, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_height(a->title, NAV_H);
    lv_obj_set_flex_flow(a->title, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->title, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(a->title, 12, 0);
    lv_obj_add_flag(a->title, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->title, on_title, LV_EVENT_CLICKED, a);
    lv_obj_set_grid_cell(a->title, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_CENTER, 0, 1);
    a->month_label = pocketui_label(a->title, "", POS_STYLE_HERO_40);
    a->year_label = pocketui_label(a->title, "", POS_STYLE_HERO_40);
    pos_style_add(a->year_label, POS_STYLE_ACCENT_TEXT, 0);

    a->next = round_key(row, LV_SYMBOL_RIGHT, on_next, a);
    lv_obj_set_grid_cell(a->next, LV_GRID_ALIGN_CENTER, 2, 1, LV_GRID_ALIGN_CENTER, 0, 1);
}

/* A row of seven columns on the grid's pitch, so the weekday headings sit
 * over the days they name. */
static lv_obj_t *seven_columns(lv_obj_t *parent, int height)
{
    lv_obj_t *row = plain(parent);

    lv_obj_set_size(row, LV_PCT(100), height);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, CELL_GAP, 0);
    return row;
}

static void build_grid(struct cal_app *a, lv_obj_t *parent)
{
    lv_obj_t *block = plain(parent);
    lv_obj_t *row;
    int i;

    lv_obj_set_width(block, LV_PCT(100));
    lv_obj_set_height(block, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(block, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(block, CELL_GAP, 0);
    /* The gutter the week numbers are drawn in. */
    lv_obj_set_style_pad_left(block, WEEK_GUTTER_W + CELL_GAP, 0);
    lv_obj_add_event_cb(block, on_month_draw, LV_EVENT_DRAW_MAIN, a);
    lv_obj_add_event_cb(block, on_swipe, LV_EVENT_GESTURE, a);
    lv_obj_clear_flag(block, LV_OBJ_FLAG_GESTURE_BUBBLE);
    /* Colours are read while drawing: a theme or display-mode change must
     * invalidate this object itself (pos_styles.h). on_theme repaints it as
     * well, so a full table is no loss. */
    pos_theme_watch(block);
    a->month = block;

    a->headings = seven_columns(block, WEEKDAY_ROW_H);
    for (i = 0; i < CAL_COLS; i++) {
        lv_obj_t *lb = pocketui_label(a->headings, cal_weekday_short(i), POS_STYLE_CAPTION);

        lv_obj_set_flex_grow(lb, 1);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(lb, 8, 0);
        a->heading[i] = lb;
    }

    row = NULL;
    for (i = 0; i < CAL_CELLS; i++) {
        lv_obj_t *cell;

        if (i % CAL_COLS == 0) {
            row = seven_columns(block, CELL_H);
            a->week[i / CAL_COLS] = row;
        }
        cell = lv_button_create(row);
        lv_obj_remove_style_all(cell);
        pos_style_add(cell, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_flex_grow(cell, 1);
        lv_obj_set_height(cell, LV_PCT(100));
        lv_obj_clear_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(cell, (void *)(intptr_t)i);
        lv_obj_add_event_cb(cell, on_cell, LV_EVENT_CLICKED, a);

        a->cell[i] = cell;
        a->cell_label[i] = pocketui_label(cell, "", POS_STYLE_ROW_TITLE);
        lv_obj_center(a->cell_label[i]);
    }
}

static void build_panel(struct cal_app *a, lv_obj_t *parent)
{
    lv_obj_t *panel = plain(parent);
    lv_obj_t *body;
    lv_obj_t *col;

    lv_obj_set_width(panel, LV_PCT(100));
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(panel, 16, 0);
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    /* A rule over the panel where it lies under the month. */
    pos_style_add(panel, POS_STYLE_DIVIDER, 0);
    a->panel = panel;

    /* The same shape PocketClock uses for a board that does not know the
     * time, said about the date (docs/apps/POCKETCLOCK.md): a warning title
     * and the reason, never a plausible-looking date the board does not have.
     *
     * It sits above the selected day rather than replacing it. A day picked
     * while the clock is unset is still a real date the user chose. */
    a->notice = plain(panel);
    lv_obj_set_width(a->notice, LV_PCT(100));
    lv_obj_set_height(a->notice, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->notice, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(a->notice, 8, 0);
    a->notice_title = pocketui_label(a->notice, "Date not set", POS_STYLE_TITLE);
    pos_style_add(a->notice_title, POS_STYLE_STATUS_WARN_TEXT, 0);
    body = pocketui_label(a->notice,
                          "No battery-backed clock: the date is lost at every "
                          "power-off. No day is marked as today until it is set. "
                          "Months can still be browsed.",
                          POS_STYLE_TEXT_SECONDARY);
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(body, LV_PCT(100));

    /* The selected day, large: its number in display numerals beside its
     * weekday, its month, its week and where it lies in the year. */
    a->hero = plain(panel);
    lv_obj_set_width(a->hero, LV_PCT(100));
    lv_obj_set_height(a->hero, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->hero, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(a->hero, 24, 0);
    a->hero_day = pocketui_label(a->hero, "", POS_STYLE_ENV_CLOCK_LARGE);

    col = plain(a->hero);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 6, 0);
    a->hero_weekday = pocketui_label(col, "", POS_STYLE_TITLE);
    a->hero_month = pocketui_label(col, "", POS_STYLE_ROW_TITLE);
    a->hero_week = pocketui_label(col, "", POS_STYLE_CAPTION);
    a->hero_meter = plain(col);
    lv_obj_set_size(a->hero_meter, LV_PCT(100), METER_H);
    lv_obj_add_event_cb(a->hero_meter, on_meter_draw, LV_EVENT_DRAW_MAIN, a);
    pos_theme_watch(a->hero_meter);
    a->hero_relative = pocketui_label(col, "", POS_STYLE_CAPTION);
    pos_style_add(a->hero_relative, POS_STYLE_ACCENT_TEXT, 0);

    a->today_button = pocketui_button(parent, "Today", on_today, a);
    lv_obj_set_height(a->today_button, POCKETUI_ROW_H);
    /* Painted by the first refresh, from whether there is a today at all. */
    lv_obj_remove_style(a->today_button, pos_style(POS_STYLE_BUTTON_PRIMARY), 0);
    a->today_look = -1;
}

/* Twelve months in three columns when tall and four when wide. */
static const int32_t pick_cols_tall[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
static const int32_t pick_rows_tall[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                          LV_GRID_TEMPLATE_LAST };
static const int32_t pick_cols_wide[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                                          LV_GRID_TEMPLATE_LAST };
static const int32_t pick_rows_wide[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };

/* The month and year picker: a year to step and twelve months to tap, over
 * the whole frame. Built once and hidden; choosing a month goes there and
 * closes it. */
static void build_picker(struct cal_app *a, lv_obj_t *parent)
{
    lv_obj_t *picker = plain(parent);
    lv_obj_t *row;
    lv_obj_t *close;
    lv_obj_t *label;
    int m;

    pos_style_add(picker, POS_STYLE_SCREEN, 0);
    lv_obj_add_flag(picker, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(picker, LV_OBJ_FLAG_CLICKABLE); /* nothing under it is reachable through it */
    lv_obj_set_size(picker, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(picker, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(picker, POCKETUI_PAD, 0);
    a->picker = picker;

    row = plain(picker);
    lv_obj_set_size(row, LV_PCT(100), NAV_H);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    round_key(row, LV_SYMBOL_LEFT, on_picker_prev, a);
    a->picker_year = pocketui_label(row, "", POS_STYLE_HERO_40);
    round_key(row, LV_SYMBOL_RIGHT, on_picker_next, a);

    a->picker_months = plain(picker);
    lv_obj_set_width(a->picker_months, LV_PCT(100));
    lv_obj_set_height(a->picker_months, 4 * PICK_ROW_H + 3 * NAV_GAP);
    lv_obj_set_grid_dsc_array(a->picker_months, pick_cols_tall, pick_rows_tall);
    lv_obj_set_style_pad_row(a->picker_months, NAV_GAP, 0);
    lv_obj_set_style_pad_column(a->picker_months, NAV_GAP, 0);
    for (m = 0; m < 12; m++) {
        lv_obj_t *button = lv_button_create(a->picker_months);

        lv_obj_remove_style_all(button);
        pos_style_add(button, POS_STYLE_SLAB, 0);
        pos_style_add(button, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(button, (void *)(intptr_t)(m + 1));
        lv_obj_add_event_cb(button, on_picker_month, LV_EVENT_CLICKED, a);
        label = pocketui_label(button, cal_month_name(m + 1), POS_STYLE_ROW_TITLE);
        lv_obj_center(label);
        a->picker_month[m] = button;
    }

    close = lv_button_create(picker);
    lv_obj_remove_style_all(close);
    pos_style_add(close, POS_STYLE_BUTTON_SECONDARY, 0);
    pos_style_add(close, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_size(close, LV_PCT(100), POCKETUI_ROW_H);
    lv_obj_add_flag(close, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(close, on_picker_close, LV_EVENT_CLICKED, a);
    label = pocketui_label(close, "Close", POS_STYLE_BUTTON_LABEL);
    lv_obj_center(label);

    set_hidden(picker, true);
}

/* ---- the layout -------------------------------------------------------- *
 *
 * Everything sits in one frame that is exactly the body's content box - the
 * whole of the room the shell gives the app - laid out as one grid, and is
 * shaped from the size of that box alone:
 *
 *   TALL (portrait: 528 x 1106 on the reference panel). One item under the
 *   other: the month's name with previous and next in a row of 64, the month
 *   in weeks of 92 px, the panel with the selected day in large, and Today at
 *   the foot. With room to spare the panel takes it, so Today stays at the
 *   foot of the screen; in a box too short for that the column is kept whole
 *   and the frame scrolls.
 *
 *   WIDE (landscape: 1192 x 442). Height is what landscape lacks and width is
 *   what it has, so the month goes beside the rest: a column of CAL_SIDE_W
 *   with the month's name and the arrows at its top, Today at its foot and
 *   the selected day in large between them, and the month in everything to
 *   its right, its six weeks sharing the full height so every day of every
 *   month is on screen at once. Chosen only when the month keeps seven 64 px
 *   columns and the weeks keep WIDE_CELL_MIN_H.
 *
 * The objects are built once and only shaped here - tracks, cells, sizes, and
 * which box scrolls - so the month on screen, the selection and today are
 * never touched by a change of shape.
 *
 * Whatever the shape, the content clears the panel's unsafe area (DS §21.1,
 * §22.2): the frame pads its foot by however far a corner square reaches into
 * the body (the shared layout guard's insets, the rule Calculator and Notes
 * use). On a panel with square corners the pad is 0. */

/* Tall: one column, and in it the navigation, the month, the panel and Today. */
static const int32_t tall_cols[] = { LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
static const int32_t tall_rows[] = { NAV_H, LV_GRID_CONTENT, LV_GRID_FR(1), POCKETUI_ROW_H, LV_GRID_TEMPLATE_LAST };
/* Tall in a box too short for it: the same column at its own height. */
static const int32_t short_rows[] = { NAV_H, LV_GRID_CONTENT, LV_GRID_CONTENT, POCKETUI_ROW_H,
                                      LV_GRID_TEMPLATE_LAST };
/* Wide: the side column and the month, which spans its three rows. */
static const int32_t wide_cols[] = { CAL_SIDE_W, LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
static const int32_t wide_rows[] = { NAV_H, LV_GRID_FR(1), POCKETUI_ROW_H, LV_GRID_TEMPLATE_LAST };

/* Tall: weeks of CELL_H under their headings. Wide: the weeks share the
 * height. The cells share the width either way. */
static void shape_month(struct cal_app *a)
{
    bool wide = a->wide;
    int i;

    lv_obj_set_height(a->headings, wide ? WIDE_WEEKDAY_ROW_H : WEEKDAY_ROW_H);
    for (i = 0; i < CAL_COLS; i++) {
        lv_obj_set_style_pad_top(a->heading[i], wide ? 2 : 8, 0);
    }
    for (i = 0; i < CAL_ROWS; i++) {
        lv_obj_set_flex_grow(a->week[i], wide ? 1 : 0);
        lv_obj_set_height(a->week[i], CELL_H);
    }
}

static void shape_tall(struct cal_app *a, bool roomy)
{
    lv_obj_set_grid_dsc_array(a->frame, tall_cols, roomy ? tall_rows : short_rows);
    lv_obj_set_grid_cell(a->nav, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_START, 0, 1);
    lv_obj_set_grid_cell(a->month, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_START, 1, 1);
    lv_obj_set_grid_cell(a->panel, LV_GRID_ALIGN_STRETCH, 0, 1, roomy ? LV_GRID_ALIGN_STRETCH : LV_GRID_ALIGN_START,
                         2, 1);
    lv_obj_set_grid_cell(a->today_button, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_START, 3, 1);
    lv_obj_clear_flag(a->panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_grid_dsc_array(a->picker_months, pick_cols_tall, pick_rows_tall);
    lv_obj_set_flex_grow(a->picker_months, 0);
    lv_obj_set_style_border_side(a->panel, LV_BORDER_SIDE_TOP, 0);
    /* The frame scrolls as the body did, which is only ever needed in a box
     * too small for the tall layout. */
    lv_obj_add_flag(a->frame, LV_OBJ_FLAG_SCROLLABLE);
}

static void shape_wide(struct cal_app *a)
{
    lv_obj_set_grid_dsc_array(a->frame, wide_cols, wide_rows);
    lv_obj_set_grid_cell(a->nav, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_START, 0, 1);
    lv_obj_set_grid_cell(a->panel, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 1, 1);
    lv_obj_set_grid_cell(a->today_button, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_START, 2, 1);
    lv_obj_set_grid_cell(a->month, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_STRETCH, 0, 3);
    lv_obj_add_flag(a->panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_grid_dsc_array(a->picker_months, pick_cols_wide, pick_rows_wide);
    lv_obj_set_flex_grow(a->picker_months, 1);
    lv_obj_set_style_border_side(a->panel, LV_BORDER_SIDE_NONE, 0);
    lv_obj_scroll_to_y(a->frame, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(a->frame, LV_OBJ_FLAG_SCROLLABLE);
}

static void layout(struct cal_app *a)
{
    struct pos_insets in;
    const lv_area_t *box;
    int32_t w;
    int32_t h;
    int m;

    /* Nothing to lay out in, or nothing the layout is chosen from has
     * changed: PocketUI owns that decision for every responsive app, and
     * hands back the corner clearance the platform rule gives this box. */
    if (!pocketui_layout_begin(&a->layout_guard, a->frame, &in)) {
        return;
    }
    box = &a->layout_guard.area;
    lv_obj_set_style_pad_left(a->frame, in.left, 0);
    lv_obj_set_style_pad_top(a->frame, in.top, 0);
    lv_obj_set_style_pad_right(a->frame, in.right, 0);
    lv_obj_set_style_pad_bottom(a->frame, in.bottom, 0);
    w = lv_area_get_width(box) - in.left - in.right;
    h = lv_area_get_height(box) - in.top - in.bottom;
    a->wide = w > h && w >= CAL_SIDE_W + POCKETUI_PAD + WIDE_MONTH_MIN_W && h >= WIDE_MONTH_MIN_H;
    shape_month(a);
    if (a->wide) {
        shape_wide(a);
    } else {
        shape_tall(a, h >= TALL_MIN_H);
    }
    for (m = 0; m < 12; m++) {
        int cols = a->wide ? 4 : 3;

        lv_obj_set_grid_cell(a->picker_month[m], LV_GRID_ALIGN_STRETCH, m % cols, 1, LV_GRID_ALIGN_STRETCH, m / cols,
                             1);
    }
}

/* The frame is the body's content box, so this is the body changing size:
 * the display turned, or this is the first layout pass after the app was
 * built. */
static void on_frame_size(lv_event_t *e)
{
    layout(lv_event_get_user_data(e));
}

static void build_frame(struct cal_app *a, lv_obj_t *root)
{
    lv_obj_t *frame = lv_obj_create(root);

    lv_obj_remove_style_all(frame);
    /* Exactly the body's content box, whatever is in it, so the shape is
     * always chosen from the room the shell gives and never from the size of
     * what the shape itself put there. */
    lv_obj_set_size(frame, LV_PCT(100), LV_PCT(100));
    /* The tracks before anything is placed on them: LVGL lays a grid with no
     * tracks out with a warning. */
    lv_obj_set_grid_dsc_array(frame, tall_cols, tall_rows);
    lv_obj_set_style_pad_row(frame, POCKETUI_PAD, 0);
    lv_obj_set_style_pad_column(frame, POCKETUI_PAD, 0);
    lv_obj_set_scroll_dir(frame, LV_DIR_VER);
    lv_obj_clear_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
    a->frame = frame;
}

/* ---- the app ----------------------------------------------------------- */

static void *calendar_create(lv_obj_t *root)
{
    struct cal_app *a = lv_malloc_zeroed(sizeof(*a));

    if (!a) {
        return NULL;
    }
    /* Whatever the shell's last tick saw. On this board that is usually "not
     * set" for the first seconds after boot and a real date afterwards, and
     * the tick below picks the change up either way. */
    cal_view_init(&a->view, pocketos_shell_system_day());

    build_frame(a, root);
    build_nav(a, a->frame);
    build_grid(a, a->frame);
    build_panel(a, a->frame);
    build_picker(a, a->frame);
    refresh(a);

    /* Only now: building lays objects out as it goes, and the layout step
     * shapes objects that must all exist. */
    lv_obj_add_event_cb(a->frame, on_frame_size, LV_EVENT_SIZE_CHANGED, a);
    a->screen = lv_obj_get_screen(root);
    lv_obj_add_event_cb(a->screen, on_theme, (lv_event_code_t)pos_event_theme_changed(), a);
    lv_obj_update_layout(a->frame);
    layout(a);
    return a;
}

/* Once a second, from the shell. It asks the shell what day it is rather
 * than reading a clock, and repaints only when the answer changed - which is
 * how the app recovers by itself when SNTP or an operator sets the date
 * while it is open. */
static void calendar_tick(void *priv)
{
    struct cal_app *a = priv;

    if (!a) {
        return;
    }
    if (cal_view_set_system_day(&a->view, pocketos_shell_system_day())) {
        refresh(a);
    }
}

static void calendar_destroy(void *priv)
{
    struct cal_app *a = priv;

    if (!a) {
        return;
    }
    /* The shell deletes the objects under root, there is no timer of our own
     * and nothing is stored: a calendar with no events has nothing to write
     * and no selection worth keeping. The frame and the screen outlive this
     * by a moment, in which nothing may call back into a freed app. */
    lv_anim_delete(a->month, slide_exec);
    lv_obj_remove_event_cb_with_user_data(a->frame, on_frame_size, a);
    lv_obj_remove_event_cb_with_user_data(a->month, on_month_draw, a);
    lv_obj_remove_event_cb_with_user_data(a->hero_meter, on_meter_draw, a);
    lv_obj_remove_event_cb_with_user_data(a->screen, on_theme, a);
    lv_free(a);
}

/* ---- for the tests ----------------------------------------------------- */

unsigned cal_app_cell_marks(const void *priv, int i)
{
    const struct cal_app *a = priv;
    const struct cal_day *c;
    unsigned marks = 0;

    if (!a || !a->drawn_valid || i < 0 || i >= CAL_CELLS) {
        return 0;
    }
    c = &a->drawn[i];
    marks |= c->is_today ? CAL_MARK_TODAY : 0;
    marks |= c->is_selected ? CAL_MARK_SELECTED : 0;
    marks |= c->outside ? CAL_MARK_OUTSIDE : 0;
    marks |= c->is_weekend ? CAL_MARK_WEEKEND : 0;
    return marks;
}

bool cal_app_wide(const void *priv)
{
    const struct cal_app *a = priv;

    return a && a->wide;
}

LV_IMAGE_DECLARE(pos_app_icon_calendar);

const struct pocketos_app app_calendar = {
    .id = "calendar",
    .name = "Calendar",
    /* The launcher draws the Doors icon (DS §20). The glyph stays as the
     * app's text icon: LVGL's symbol font has no calendar glyph, and rows of
     * bars are the nearest thing to a month grid in it. */
    .icon = LV_SYMBOL_BARS,
    .icon_mask = &pos_app_icon_calendar,
    .create = calendar_create,
    .tick = calendar_tick,
    .destroy = calendar_destroy,
};
