/*
 * PocketClock's drawn instruments. See clock_draw.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "clock_draw.h"

#include "pocketui.h"

#include <stdio.h>
#include <string.h>

/* ---- ink ---------------------------------------------------------------- */

struct pen {
    lv_layer_t *layer;
    lv_opa_t opa;
};

static lv_color_t ink(enum pos_color_token token)
{
    return pos_theme_color(token);
}

static const lv_font_t *role_font(enum pos_style_role role)
{
    lv_style_value_t v;

    if (lv_style_get_prop(pos_style(role), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND) {
        return v.ptr;
    }
    return LV_FONT_DEFAULT;
}

static void line(const struct pen *p, int x1, int y1, int x2, int y2, int width, lv_color_t color)
{
    lv_draw_line_dsc_t dsc;

    lv_draw_line_dsc_init(&dsc);
    dsc.p1.x = x1;
    dsc.p1.y = y1;
    dsc.p2.x = x2;
    dsc.p2.y = y2;
    dsc.width = width;
    dsc.color = color;
    dsc.opa = p->opa;
    dsc.round_start = width > 2;
    dsc.round_end = width > 2;
    lv_draw_line(p->layer, &dsc);
}

/* From r1 to r2 along `angle` (tenths of a degree from twelve). */
static void spoke(const struct pen *p, int cx, int cy, int r1, int r2, int angle, int width, lv_color_t color)
{
    int x1, y1, x2, y2;

    clock_face_point(cx, cy, r1, angle, &x1, &y1);
    clock_face_point(cx, cy, r2, angle, &x2, &y2);
    line(p, x1, y1, x2, y2, width, color);
}

/* An arc from one angle to another, clockwise, both from twelve o'clock in
 * tenths of a degree. LVGL counts whole degrees from three o'clock. */
static void arc(const struct pen *p, int cx, int cy, int r, int width, int from, int to, lv_color_t color,
                bool rounded)
{
    lv_draw_arc_dsc_t dsc;

    if (to <= from || r <= 0) {
        return;
    }
    lv_draw_arc_dsc_init(&dsc);
    dsc.center.x = cx;
    dsc.center.y = cy;
    dsc.radius = (uint16_t)r;
    dsc.width = width;
    dsc.color = color;
    dsc.opa = p->opa;
    dsc.rounded = rounded;
    if (to - from >= 3600) {
        dsc.start_angle = 0;
        dsc.end_angle = 360;
    } else {
        /* Twelve o'clock is 270 on LVGL's circle, which runs 0 to 360 and
         * wraps when an arc's end is before its start. */
        dsc.start_angle = ((from / 10 + 270) % 360 + 360) % 360;
        dsc.end_angle = ((to / 10 + 270) % 360 + 360) % 360;
        if (dsc.start_angle == dsc.end_angle) {
            return; /* under a degree: nothing to draw, and not a whole turn */
        }
    }
    lv_draw_arc(p->layer, &dsc);
}

static void disc(const struct pen *p, int cx, int cy, int r, lv_color_t color)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r };

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = color;
    dsc.bg_opa = p->opa;
    lv_draw_rect(p->layer, &dsc, &a);
}

static void box(const struct pen *p, int x1, int y1, int x2, int y2, int radius, lv_color_t color)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a = { x1, y1, x2, y2 };

    if (x2 < x1 || y2 < y1) {
        return;
    }
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = radius;
    dsc.bg_color = color;
    dsc.bg_opa = p->opa;
    lv_draw_rect(p->layer, &dsc, &a);
}

/* Text centred on (cx, cy). */
static void text(const struct pen *p, int cx, int cy, const char *s, const lv_font_t *font, lv_color_t color)
{
    lv_draw_label_dsc_t dsc;
    lv_point_t size;
    lv_area_t a;

    if (!s || !s[0]) {
        return;
    }
    lv_text_get_size(&size, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_draw_label_dsc_init(&dsc);
    dsc.text = s;
    dsc.text_local = 1;
    dsc.font = font;
    dsc.color = color;
    dsc.opa = p->opa;
    dsc.align = LV_TEXT_ALIGN_CENTER;
    a.x1 = cx - size.x / 2 - 2;
    a.x2 = cx + size.x / 2 + 2;
    a.y1 = cy - size.y / 2;
    a.y2 = a.y1 + size.y - 1;
    lv_draw_label(p->layer, &dsc, &a);
}

static int text_width(const char *s, const lv_font_t *font)
{
    lv_point_t size;

    lv_text_get_size(&size, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

/* ---- seven segments ------------------------------------------------------ */

/* One digit in the box (x, y, w, h), segments t thick. Lit segments in `on`;
 * the rest in `off` when ghost is set - the unlit segments of a real display
 * - and not at all otherwise. digit < 0 draws the middle bar alone: a dash. */
static void seven(const struct pen *p, int x, int y, int w, int h, int t, int digit, lv_color_t on,
                  lv_color_t off, bool ghost)
{
    uint8_t lit = digit < 0 ? 0x40 : clock_face_segments(digit);
    int half = h / 2;
    int gap = LV_MAX(1, t / 5);
    /* Round ends on a thin segment, squared-off ones on a heavy one: at
     * bedside sizes a fully round bar reads as a row of pills. */
    int r = t <= 16 ? t / 2 : t / 4;
    int s;

    for (s = 0; s < 7; s++) {
        int x1, y1, x2, y2;

        if (!(lit & (1u << s)) && !ghost) {
            continue;
        }
        switch (s) {
        case 0: /* a: top */
            x1 = x + t / 2 + gap; x2 = x + w - 1 - t / 2 - gap; y1 = y; y2 = y + t - 1;
            break;
        case 1: /* b: upper right */
            x1 = x + w - t; x2 = x + w - 1; y1 = y + t / 2 + gap; y2 = y + half - gap;
            break;
        case 2: /* c: lower right */
            x1 = x + w - t; x2 = x + w - 1; y1 = y + half + gap; y2 = y + h - 1 - t / 2 - gap;
            break;
        case 3: /* d: bottom */
            x1 = x + t / 2 + gap; x2 = x + w - 1 - t / 2 - gap; y1 = y + h - t; y2 = y + h - 1;
            break;
        case 4: /* e: lower left */
            x1 = x; x2 = x + t - 1; y1 = y + half + gap; y2 = y + h - 1 - t / 2 - gap;
            break;
        case 5: /* f: upper left */
            x1 = x; x2 = x + t - 1; y1 = y + t / 2 + gap; y2 = y + half - gap;
            break;
        default: /* g: middle */
            x1 = x + t / 2 + gap; x2 = x + w - 1 - t / 2 - gap; y1 = y + half - t / 2; y2 = y1 + t - 1;
            break;
        }
        box(p, x1, y1, x2, y2, r, (lit & (1u << s)) ? on : off);
    }
}

/* "HH:MM" (or "--:--") across a row: four digits of dw x dh and a colon.
 * Returns the row's width. Draws nothing when p is NULL. */
static int seven_time(const struct pen *p, int x, int y, int dw, int dh, int t, int hour, int minute,
                      bool valid, lv_color_t on, lv_color_t off, bool ghost)
{
    int gap = dw / 5;
    int colon = t * 2;
    int digits[4] = { hour / 10, hour % 10, minute / 10, minute % 10 };
    int i;
    int x0 = x;

    for (i = 0; i < 4; i++) {
        if (i == 2) {
            if (p) {
                disc(p, x + colon / 2, y + dh / 3, t * 6 / 10, on);
                disc(p, x + colon / 2, y + dh * 2 / 3, t * 6 / 10, on);
            }
            x += colon + gap;
        }
        if (p) {
            seven(p, x, y, dw, dh, t, valid ? digits[i] : -1, on, off, ghost);
        }
        x += dw + (i < 3 ? gap : 0);
    }
    return x - x0;
}

/* ---- the faces ----------------------------------------------------------- */

struct face_state {
    unsigned kind;
    struct clock_wall wall;
    char date[40];
    char note[CLOCK_NEXT_TEXT_MAX];
};

/* A dial's marks: sixty, the fives longer and heavier. */
static void dial_marks(const struct pen *p, int cx, int cy, int r, bool numerals)
{
    int i;

    for (i = 0; i < 60; i++) {
        bool five = i % 5 == 0;
        bool quarter = i % 15 == 0;

        spoke(p, cx, cy, r - (quarter ? r / 7 : five ? r / 9 : r / 22), r, i * 60, quarter ? 4 : five ? 3 : 1,
              ink(five ? POS_COLOR_TEXT_PRIMARY : POS_COLOR_TEXT_MUTED));
    }
    if (numerals) {
        static const char *const n[4] = { "12", "3", "6", "9" };
        const lv_font_t *font = role_font(POS_STYLE_TITLE);

        for (i = 0; i < 4; i++) {
            int x, y;

            clock_face_point(cx, cy, r - r / 7 - lv_font_get_line_height(font) * 3 / 4, i * 900, &x, &y);
            text(p, x, y, n[i], font, ink(POS_COLOR_TEXT_PRIMARY));
        }
    }
}

static void hands(const struct pen *p, int cx, int cy, int r, const struct clock_wall *w, bool seconds)
{
    int hour = clock_face_hour_angle(w->hour, w->minute);
    int minute = clock_face_minute_angle(w->minute, w->second);

    spoke(p, cx, cy, -r / 12, r * 52 / 100, hour, LV_MAX(5, r / 26), ink(POS_COLOR_TEXT_PRIMARY));
    spoke(p, cx, cy, -r / 12, r * 80 / 100, minute, LV_MAX(3, r / 40), ink(POS_COLOR_TEXT_PRIMARY));
    if (seconds) {
        int second = clock_face_second_angle(w->second);

        spoke(p, cx, cy, -r / 5, r * 88 / 100, second, 2, ink(POS_COLOR_ACCENT_PRIMARY));
        disc(p, cx, cy, LV_MAX(5, r / 28), ink(POS_COLOR_ACCENT_PRIMARY));
    } else {
        disc(p, cx, cy, LV_MAX(5, r / 28), ink(POS_COLOR_TEXT_PRIMARY));
    }
    disc(p, cx, cy, 2, ink(POS_COLOR_BG));
}

/* What every face draws when the board does not know the time: dashes, a
 * dial with no hands. The same on all six, so a face is never mistaken for
 * the reason. */
static void face_unset(const struct pen *p, const lv_area_t *a)
{
    const lv_font_t *font = role_font(POS_STYLE_ENV_CLOCK);

    text(p, (a->x1 + a->x2) / 2, (a->y1 + a->y2) / 2, "--:--", font, ink(POS_COLOR_TEXT_MUTED));
}

static void face_minimal(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    const lv_font_t *big = role_font(POS_STYLE_ENV_CLOCK_LARGE);
    const lv_font_t *small = role_font(POS_STYLE_ROW_TITLE);
    char hm[8];
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    int w;
    int bar_y;

    snprintf(hm, sizeof(hm), "%02d:%02d", s->wall.hour, s->wall.minute);
    w = text_width(hm, big);
    text(p, cx, cy - 26, hm, big, ink(POS_COLOR_TEXT_PRIMARY));
    /* The minute as a hairline: how far through it the seconds are. */
    bar_y = cy - 26 + lv_font_get_line_height(big) / 2 + 2;
    box(p, cx - w / 2, bar_y, cx + w / 2, bar_y + 2, 1, ink(POS_COLOR_SURFACE_RAISED));
    box(p, cx - w / 2, bar_y, cx - w / 2 + LV_MAX(3, w * s->wall.second / 59), bar_y + 2, 1,
        ink(POS_COLOR_ACCENT_PRIMARY));
    text(p, cx, bar_y + 14 + lv_font_get_line_height(small) / 2, s->date, small, ink(POS_COLOR_TEXT_SECONDARY));
}

static void face_precision(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    int r = LV_MIN(lv_area_get_width(a), lv_area_get_height(a)) / 2 - 4;
    const lv_font_t *small = role_font(POS_STYLE_CAPTION);
    char day[8];

    arc(p, cx, cy, r, 1, 0, 3600, ink(POS_COLOR_LINE), false);
    dial_marks(p, cx, cy, r - 6, true);
    text(p, cx, cy - r * 36 / 100, "DOORS", small, ink(POS_COLOR_TEXT_MUTED));
    /* The date, where a watch has its window. */
    snprintf(day, sizeof(day), "%d", (int)(s->wall.day % 100));
    box(p, cx - 22, cy + r * 36 / 100 - 15, cx + 22, cy + r * 36 / 100 + 15, 4, ink(POS_COLOR_SURFACE));
    text(p, cx, cy + r * 36 / 100, day, role_font(POS_STYLE_VALUE), ink(POS_COLOR_TEXT_PRIMARY));
    hands(p, cx, cy, r - 6, &s->wall, true);
}

/* A small dial inside a large one. */
static void sub_dial(const struct pen *p, int cx, int cy, int r, int marks, int angle, const char *caption)
{
    int i;

    disc(p, cx, cy, r, ink(POS_COLOR_SURFACE));
    arc(p, cx, cy, r, 1, 0, 3600, ink(POS_COLOR_LINE), false);
    for (i = 0; i < marks; i++) {
        spoke(p, cx, cy, r - (i % (marks / 4) == 0 ? r / 4 : r / 7), r - 2, i * 3600 / marks, 1,
              ink(POS_COLOR_TEXT_SECONDARY));
    }
    text(p, cx, cy + r * 45 / 100, caption, role_font(POS_STYLE_CAPTION), ink(POS_COLOR_TEXT_MUTED));
    spoke(p, cx, cy, -r / 6, r * 78 / 100, angle, 2, ink(POS_COLOR_ACCENT_PRIMARY));
    disc(p, cx, cy, 3, ink(POS_COLOR_ACCENT_PRIMARY));
}

static void face_chrono(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    int r = LV_MIN(lv_area_get_width(a), lv_area_get_height(a)) / 2 - 4;
    const lv_font_t *small = role_font(POS_STYLE_CAPTION);
    int track = r - lv_font_get_line_height(small) - 6;
    char num[4];
    int i;

    /* The bezel: a minute track with its fives numbered, as a chronograph's
     * is, outside the dial proper. */
    arc(p, cx, cy, r, 2, 0, 3600, ink(POS_COLOR_TEXT_SECONDARY), false);
    for (i = 5; i <= 60; i += 5) {
        int x, y;

        snprintf(num, sizeof(num), "%02d", i);
        clock_face_point(cx, cy, r - lv_font_get_line_height(small) / 2 - 4, i * 60, &x, &y);
        text(p, x, y, num, small, ink(i == 60 ? POS_COLOR_ACCENT_PRIMARY : POS_COLOR_TEXT_SECONDARY));
    }
    arc(p, cx, cy, track, 1, 0, 3600, ink(POS_COLOR_LINE), false);
    for (i = 0; i < 60; i++) {
        bool five = i % 5 == 0;

        spoke(p, cx, cy, track - (five ? track / 8 : track / 20), track - 2, i * 60, five ? 4 : 1,
              ink(five ? POS_COLOR_TEXT_PRIMARY : POS_COLOR_TEXT_MUTED));
    }
    /* Running seconds at nine, the hour of the day at three. */
    sub_dial(p, cx - track * 46 / 100, cy, track * 27 / 100, 12, clock_face_second_angle(s->wall.second), "SEC");
    sub_dial(p, cx + track * 46 / 100, cy, track * 27 / 100, 24, s->wall.hour * 150 + s->wall.minute * 5 / 2,
             "24H");
    snprintf(num, sizeof(num), "%d", (int)(s->wall.day % 100));
    box(p, cx - 20, cy + track * 52 / 100 - 14, cx + 20, cy + track * 52 / 100 + 14, 4, ink(POS_COLOR_SURFACE));
    text(p, cx, cy + track * 52 / 100, num, role_font(POS_STYLE_VALUE), ink(POS_COLOR_TEXT_PRIMARY));
    hands(p, cx, cy, track, &s->wall, false);
}

static void face_retro(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    static const char *const days[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    const lv_font_t *small = role_font(POS_STYLE_CAPTION);
    int w = lv_area_get_width(a);
    int h = lv_area_get_height(a);
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    /* Sized from the width, held by the height: four digits, a colon and a
     * pair of small seconds. */
    int dh = LV_MIN(h * 56 / 100, w * 26 / 100);
    int dw = dh * 55 / 100;
    int t = LV_MAX(4, dh / 9);
    int sh = dh * 55 / 100;
    int sw = sh * 55 / 100;
    int st = LV_MAX(3, sh / 9);
    int row = seven_time(NULL, 0, 0, dw, dh, t, 0, 0, true, ink(POS_COLOR_BG), ink(POS_COLOR_BG), false);
    int total = row + dw / 3 + 2 * sw + sw / 5;
    int x = cx - total / 2;
    int y = cy - dh / 2 + 6;
    int i;
    int span = LV_MIN(w - 16, total);

    /* The week along the top, today lit. */
    for (i = 0; i < 7; i++) {
        int day = (i + 1) % 7; /* Monday first */

        text(p, cx - span / 2 + span * (2 * i + 1) / 14, y - 26, days[day], small,
             ink(day == s->wall.wday ? POS_COLOR_ACCENT_PRIMARY : POS_COLOR_TEXT_MUTED));
    }
    seven_time(p, x, y, dw, dh, t, s->wall.hour, s->wall.minute, true, ink(POS_COLOR_ACCENT_PRIMARY),
               ink(POS_COLOR_SURFACE), true);
    x += row + dw / 3;
    seven(p, x, y + dh - sh, sw, sh, st, s->wall.second / 10, ink(POS_COLOR_ACCENT_PRIMARY),
          ink(POS_COLOR_SURFACE), true);
    seven(p, x + sw + sw / 5, y + dh - sh, sw, sh, st, s->wall.second % 10, ink(POS_COLOR_ACCENT_PRIMARY),
          ink(POS_COLOR_SURFACE), true);
    text(p, cx, y + dh + 24, s->date, small, ink(POS_COLOR_TEXT_SECONDARY));
}

static void face_instrument(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    int r = LV_MIN(lv_area_get_width(a), lv_area_get_height(a)) / 2 - 6;
    int band = LV_MAX(8, r / 11);
    int step = band + LV_MAX(6, r / 16);
    char hm[8];
    char sec[4];
    int i;

    /* Three gauges, outermost the fastest: seconds, minutes, hours. Each a
     * track with the part gone by drawn over it, from twelve. */
    for (i = 0; i < 3; i++) {
        static const enum pos_color_token colour[3] = { POS_COLOR_ACCENT_PRIMARY, POS_COLOR_TEXT_PRIMARY,
                                                        POS_COLOR_TEXT_SECONDARY };
        int ri = r - i * step;
        int sweep = i == 0   ? clock_face_sweep(s->wall.second, 60)
                    : i == 1 ? clock_face_sweep(s->wall.minute * 60 + s->wall.second, 3600)
                             : clock_face_sweep((s->wall.hour % 12) * 60 + s->wall.minute, 720);

        arc(p, cx, cy, ri, band, 0, 3600, ink(POS_COLOR_SURFACE), false);
        arc(p, cx, cy, ri, band, 0, sweep, ink(colour[i]), true);
    }
    /* Graduations inside the hours' gauge. */
    for (i = 0; i < 12; i++) {
        int ri = r - 3 * step + step / 3;

        spoke(p, cx, cy, ri - (i % 3 == 0 ? 10 : 5), ri, i * 300, 1, ink(POS_COLOR_TEXT_MUTED));
    }
    snprintf(hm, sizeof(hm), "%02d:%02d", s->wall.hour, s->wall.minute);
    snprintf(sec, sizeof(sec), "%02d", s->wall.second);
    text(p, cx, cy - 6, hm, role_font(POS_STYLE_HERO_40), ink(POS_COLOR_TEXT_PRIMARY));
    text(p, cx, cy + 30, sec, role_font(POS_STYLE_VALUE), ink(POS_COLOR_ACCENT_PRIMARY));
}

static void face_bedside(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    const lv_font_t *small = role_font(POS_STYLE_ROW_TITLE);
    int w = lv_area_get_width(a);
    int h = lv_area_get_height(a);
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    /* As large as the room allows: the width is shared by four digits, three
     * gaps and the colon. */
    int dw = LV_MIN((w - 24) * 10 / 52, (h - 70) * 55 / 100);
    int dh = dw * 100 / 55;
    int t = LV_MAX(6, dh / 9);
    int row = seven_time(NULL, 0, 0, dw, dh, t, 0, 0, true, ink(POS_COLOR_BG), ink(POS_COLOR_BG), false);
    int y = cy - dh / 2 - 14;

    /* Read from across a room, and at night: the secondary ink, no seconds,
     * nothing lit that does not have to be. */
    seven_time(p, cx - row / 2, y, dw, dh, t, s->wall.hour, s->wall.minute, true, ink(POS_COLOR_TEXT_SECONDARY),
               ink(POS_COLOR_BG), false);
    text(p, cx, y + dh + 12 + lv_font_get_line_height(small) / 2, s->note[0] ? s->note : s->date, small,
         ink(s->note[0] ? POS_COLOR_ACCENT_PRIMARY : POS_COLOR_TEXT_MUTED));
}

/* Beside a dial, where the room is wide: the time in numerals, the date and
 * the next alarm. A dial alone in the middle of a landscape panel would
 * leave most of it empty. */
static void readout(const struct pen *p, const lv_area_t *a, const struct face_state *s)
{
    const lv_font_t *big = role_font(POS_STYLE_ENV_CLOCK_LARGE);
    const lv_font_t *mid = role_font(POS_STYLE_ROW_TITLE);
    const lv_font_t *small = role_font(POS_STYLE_CAPTION);
    char hm[8];
    int cx = (a->x1 + a->x2) / 2;
    int cy = (a->y1 + a->y2) / 2;
    int y;

    snprintf(hm, sizeof(hm), "%02d:%02d", s->wall.hour, s->wall.minute);
    text(p, cx, cy - 34, hm, big, ink(POS_COLOR_TEXT_PRIMARY));
    y = cy - 34 + lv_font_get_line_height(big) / 2 + lv_font_get_line_height(mid) / 2 + 14;
    text(p, cx, y, s->date, mid, ink(POS_COLOR_TEXT_SECONDARY));
    text(p, cx, y + lv_font_get_line_height(mid) / 2 + 6 + lv_font_get_line_height(small) / 2, s->note, small,
         ink(POS_COLOR_ACCENT_PRIMARY));
}

static void on_face_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct face_state *s = lv_obj_get_user_data(obj);
    struct pen p = { lv_event_get_layer(e), lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN) };
    lv_area_t a;
    lv_area_t side;
    bool split;

    if (!s || !p.layer) {
        return;
    }
    lv_obj_get_content_coords(obj, &a);
    if (lv_area_get_width(&a) < 40 || lv_area_get_height(&a) < 40) {
        return;
    }
    if (!s->wall.valid) {
        face_unset(&p, &a);
        return;
    }
    /* A dial is as large as the shorter side lets it be. Where the room is
     * more than twice as wide as tall, it moves to the left and what it
     * says is written out beside it. */
    split = (s->kind == CLOCK_FACE_PRECISION || s->kind == CLOCK_FACE_CHRONO || s->kind == CLOCK_FACE_INSTRUMENT) &&
            lv_area_get_width(&a) >= 2 * lv_area_get_height(&a) && lv_area_get_width(&a) >= 700;
    if (split) {
        side = a;
        side.x1 = a.x1 + lv_area_get_width(&a) * 46 / 100;
        a.x2 = side.x1 - 1;
        readout(&p, &side, s);
    }
    switch (s->kind) {
    case CLOCK_FACE_PRECISION:
        face_precision(&p, &a, s);
        break;
    case CLOCK_FACE_CHRONO:
        face_chrono(&p, &a, s);
        break;
    case CLOCK_FACE_RETRO:
        face_retro(&p, &a, s);
        break;
    case CLOCK_FACE_INSTRUMENT:
        face_instrument(&p, &a, s);
        break;
    case CLOCK_FACE_BEDSIDE:
        face_bedside(&p, &a, s);
        break;
    default:
        face_minimal(&p, &a, s);
        break;
    }
}

static void on_state_delete(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);

    lv_free(lv_obj_get_user_data(obj));
    lv_obj_set_user_data(obj, NULL);
}

static lv_obj_t *instrument(lv_obj_t *parent, size_t state_size, lv_event_cb_t draw)
{
    lv_obj_t *obj = lv_obj_create(parent);
    void *state = lv_malloc_zeroed(state_size);

    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(obj, state);
    lv_obj_add_event_cb(obj, draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, on_state_delete, LV_EVENT_DELETE, NULL);
    /* Colours are read while drawing: a theme or display-mode change must
     * invalidate the object itself (pos_styles.h). */
    pos_theme_watch(obj);
    return obj;
}

lv_obj_t *clock_draw_face_create(lv_obj_t *parent)
{
    return instrument(parent, sizeof(struct face_state), on_face_draw);
}

void clock_draw_face_set(lv_obj_t *obj, unsigned face, const struct clock_wall *wall, const char *date,
                         const char *note)
{
    struct face_state *s = obj ? lv_obj_get_user_data(obj) : NULL;
    struct face_state next;

    if (!s || !wall) {
        return;
    }
    memset(&next, 0, sizeof(next));
    next.kind = face < CLOCK_FACE_COUNT ? face : CLOCK_FACE_DEFAULT;
    /* Only what a face draws: the reading's epoch moves every second
     * whatever the face shows, and is not a reason to draw. */
    next.wall.valid = wall->valid;
    if (wall->valid) {
        next.wall.day = wall->day;
        next.wall.hour = wall->hour;
        next.wall.minute = wall->minute;
        next.wall.second = wall->second;
        next.wall.wday = wall->wday;
        snprintf(next.date, sizeof(next.date), "%s", date ? date : "");
        snprintf(next.note, sizeof(next.note), "%s", note ? note : "");
        if (next.kind == CLOCK_FACE_BEDSIDE) {
            next.wall.second = 0; /* it shows no seconds: once a minute is enough */
        }
    }
    if (memcmp(&next, s, sizeof(next)) != 0) {
        memcpy(s, &next, sizeof(next));
        lv_obj_invalidate(obj);
    }
}

unsigned clock_draw_face_kind(const lv_obj_t *obj)
{
    const struct face_state *s = obj ? lv_obj_get_user_data((lv_obj_t *)obj) : NULL;

    return s ? s->kind : CLOCK_FACE_DEFAULT;
}

bool clock_draw_face_shows_time(const lv_obj_t *obj)
{
    const struct face_state *s = obj ? lv_obj_get_user_data((lv_obj_t *)obj) : NULL;

    return s && s->wall.valid;
}

/* ---- the stopwatch's dial ------------------------------------------------- */

struct dial_state {
    int angle;      /* the sweep hand, tenths of a degree */
    int minutes;    /* whole minutes gone by, for the inner counter */
    int lap_count;
    int lap_angle[CLOCK_MAX_LAPS];
};

static void on_dial_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct dial_state *s = lv_obj_get_user_data(obj);
    struct pen p = { lv_event_get_layer(e), lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN) };
    const lv_font_t *small = role_font(POS_STYLE_CAPTION);
    lv_area_t a;
    char num[4];
    int cx, cy, r, i;

    if (!s || !p.layer) {
        return;
    }
    lv_obj_get_content_coords(obj, &a);
    cx = (a.x1 + a.x2) / 2;
    cy = (a.y1 + a.y2) / 2;
    r = LV_MIN(lv_area_get_width(&a), lv_area_get_height(&a)) / 2 - 3;
    if (r < 40) {
        return;
    }
    arc(&p, cx, cy, r, 2, 0, 3600, ink(POS_COLOR_LINE), false);
    for (i = 0; i < 60; i++) {
        bool five = i % 5 == 0;

        spoke(&p, cx, cy, r - (five ? r / 8 : r / 18) - 4, r - 5, i * 60, five ? 3 : 1,
              ink(five ? POS_COLOR_TEXT_PRIMARY : POS_COLOR_TEXT_MUTED));
    }
    for (i = 10; i <= 60; i += 10) {
        int x, y;

        snprintf(num, sizeof(num), "%d", i);
        clock_face_point(cx, cy, r - r / 8 - 6 - lv_font_get_line_height(small) * 3 / 4, i * 60, &x, &y);
        text(&p, x, y, num, small, ink(POS_COLOR_TEXT_SECONDARY));
    }
    /* The minutes: a short gauge round the centre, a turn every thirty. */
    arc(&p, cx, cy, r * 30 / 100, 4, 0, 3600, ink(POS_COLOR_SURFACE_RAISED), false);
    arc(&p, cx, cy, r * 30 / 100, 4, 0, clock_face_sweep(s->minutes % 30, 30), ink(POS_COLOR_TEXT_SECONDARY), true);
    /* The laps, where the hand was. */
    for (i = 0; i < s->lap_count && i < CLOCK_MAX_LAPS; i++) {
        int x, y;

        clock_face_point(cx, cy, r - 1, s->lap_angle[i], &x, &y);
        disc(&p, x, y, 4, ink(POS_COLOR_ACCENT_SECONDARY));
    }
    spoke(&p, cx, cy, -r / 6, r - 8, s->angle, 3, ink(POS_COLOR_ACCENT_PRIMARY));
    disc(&p, cx, cy, LV_MAX(5, r / 22), ink(POS_COLOR_ACCENT_PRIMARY));
    disc(&p, cx, cy, 2, ink(POS_COLOR_BG));
}

lv_obj_t *clock_draw_dial_create(lv_obj_t *parent)
{
    return instrument(parent, sizeof(struct dial_state), on_dial_draw);
}

void clock_draw_dial_set(lv_obj_t *obj, int64_t elapsed_ms, const int64_t *laps, int lap_count)
{
    struct dial_state *s = obj ? lv_obj_get_user_data(obj) : NULL;
    struct dial_state next;
    int i;

    if (!s) {
        return;
    }
    memset(&next, 0, sizeof(next));
    next.angle = clock_face_stopwatch_angle(elapsed_ms);
    next.minutes = (int)((elapsed_ms < 0 ? 0 : elapsed_ms) / 60000);
    next.lap_count = lap_count < 0 ? 0 : lap_count > CLOCK_MAX_LAPS ? CLOCK_MAX_LAPS : lap_count;
    for (i = 0; laps && i < next.lap_count; i++) {
        next.lap_angle[i] = clock_face_stopwatch_angle(laps[i]);
    }
    if (memcmp(&next, s, sizeof(next)) != 0) {
        memcpy(s, &next, sizeof(next));
        lv_obj_invalidate(obj);
    }
}

int clock_draw_dial_angle(const lv_obj_t *obj)
{
    const struct dial_state *s = obj ? lv_obj_get_user_data((lv_obj_t *)obj) : NULL;

    return s ? s->angle : 0;
}

/* ---- the timer's ring ----------------------------------------------------- */

struct ring_state {
    int sweep; /* what is left, tenths of a degree */
    bool done;
    bool set;  /* there is a duration at all */
};

static void on_ring_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct ring_state *s = lv_obj_get_user_data(obj);
    struct pen p = { lv_event_get_layer(e), lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN) };
    lv_area_t a;
    int cx, cy, r, band, i;

    if (!s || !p.layer) {
        return;
    }
    lv_obj_get_content_coords(obj, &a);
    cx = (a.x1 + a.x2) / 2;
    cy = (a.y1 + a.y2) / 2;
    r = LV_MIN(lv_area_get_width(&a), lv_area_get_height(&a)) / 2 - 3;
    if (r < 40) {
        return;
    }
    band = LV_MAX(8, r / 12);
    arc(&p, cx, cy, r, band, 0, 3600, ink(POS_COLOR_SURFACE), false);
    /* Twelve fine marks inside the ring: an instrument, not a spinner. */
    for (i = 0; i < 12; i++) {
        spoke(&p, cx, cy, r - band - 10, r - band - 4, i * 300, 1, ink(POS_COLOR_TEXT_MUTED));
    }
    if (s->done) {
        arc(&p, cx, cy, r, band, 0, 3600, ink(POS_COLOR_STATUS_OK), false);
    } else if (s->set && s->sweep > 0) {
        int x, y;

        /* What is left, running down towards twelve. */
        arc(&p, cx, cy, r, band, 0, s->sweep, ink(POS_COLOR_ACCENT_PRIMARY), true);
        clock_face_point(cx, cy, r - band / 2, s->sweep, &x, &y);
        disc(&p, x, y, band / 2 + 3, ink(POS_COLOR_ACCENT_PRIMARY));
        disc(&p, x, y, LV_MAX(2, band / 4), ink(POS_COLOR_BG));
    }
}

lv_obj_t *clock_draw_ring_create(lv_obj_t *parent)
{
    return instrument(parent, sizeof(struct ring_state), on_ring_draw);
}

void clock_draw_ring_set(lv_obj_t *obj, int64_t remaining_ms, int64_t duration_ms, bool done)
{
    struct ring_state *s = obj ? lv_obj_get_user_data(obj) : NULL;
    struct ring_state next;

    if (!s) {
        return;
    }
    memset(&next, 0, sizeof(next));
    next.done = done;
    next.set = duration_ms > 0;
    /* To the degree: a tenth would redraw the ring ten times a second for a
     * change nobody can see. */
    next.sweep = clock_face_sweep(remaining_ms, duration_ms) / 10 * 10;
    if (memcmp(&next, s, sizeof(next)) != 0) {
        memcpy(s, &next, sizeof(next));
        lv_obj_invalidate(obj);
    }
}

int clock_draw_ring_sweep(const lv_obj_t *obj)
{
    const struct ring_state *s = obj ? lv_obj_get_user_data((lv_obj_t *)obj) : NULL;

    return s ? s->sweep : 0;
}

/* ---- the alert's pulse ---------------------------------------------------- */

struct pulse_state {
    int phase;
};

static void on_pulse_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct pulse_state *s = lv_obj_get_user_data(obj);
    struct pen p = { lv_event_get_layer(e), LV_OPA_COVER };
    lv_opa_t base = lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN);
    lv_area_t a;
    int cx, cy, r, i;

    if (!s || !p.layer) {
        return;
    }
    lv_obj_get_content_coords(obj, &a);
    cx = (a.x1 + a.x2) / 2;
    cy = (a.y1 + a.y2) / 2;
    r = LV_MIN(lv_area_get_width(&a), lv_area_get_height(&a)) / 2 - 2;
    if (r < 30) {
        return;
    }
    /* Three rings a third of a turn apart, each growing from the bell
     * outwards and fading as it goes. */
    for (i = 0; i < 3; i++) {
        int at = (s->phase + i * 333) % 1000;
        int ri = r * 38 / 100 + (r - r * 38 / 100) * at / 1000;

        p.opa = (lv_opa_t)((int)base * (1000 - at) / 1000 * 70 / 100);
        arc(&p, cx, cy, ri, 3, 0, 3600, ink(POS_COLOR_ACCENT_PRIMARY), false);
    }
    p.opa = base;
    disc(&p, cx, cy, r * 34 / 100, ink(POS_COLOR_ACCENT_PRIMARY));
}

lv_obj_t *clock_draw_pulse_create(lv_obj_t *parent)
{
    return instrument(parent, sizeof(struct pulse_state), on_pulse_draw);
}

void clock_draw_pulse_set(lv_obj_t *obj, int phase)
{
    struct pulse_state *s = obj ? lv_obj_get_user_data(obj) : NULL;

    if (!s) {
        return;
    }
    phase = ((phase % 1000) + 1000) % 1000;
    if (s->phase != phase) {
        s->phase = phase;
        lv_obj_invalidate(obj);
    }
}
