/*
 * RetroAmp's drawing. See mp3_draw.h.
 *
 * The measures and the constants of the look - the bezel, the glass, the
 * seven-segment digits, the LED bars, the meters - follow RetroAmp for
 * Android (ui/LcdDisplay.kt, ui/Controls.kt, ui/vis/Visualizer.kt), so the
 * players are one family.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "mp3_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265358979323846f
#define INK(g, i) pos_amp_ink((g)->skin, (i))

/* ---- primitives ------------------------------------------------------------ */

static lv_area_t box(int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_area_t a;

    a.x1 = x;
    a.y1 = y;
    a.x2 = x + w - 1;
    a.y2 = y + h - 1;
    return a;
}

/* What a and b share; false when nothing. */
static bool cut(lv_area_t *out, const lv_area_t *a, const lv_area_t *b)
{
    out->x1 = LV_MAX(a->x1, b->x1);
    out->y1 = LV_MAX(a->y1, b->y1);
    out->x2 = LV_MIN(a->x2, b->x2);
    out->y2 = LV_MIN(a->y2, b->y2);
    return out->x1 <= out->x2 && out->y1 <= out->y2;
}

static bool seen(const struct amp_gfx *g, const lv_area_t *a)
{
    lv_area_t t;

    return a->x2 >= a->x1 && a->y2 >= a->y1 && cut(&t, a, &g->layer->_clip_area);
}

static void fill(struct amp_gfx *g, const lv_area_t *a, lv_color_t c, int32_t radius, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;

    if (!seen(g, a)) {
        return;
    }
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.bg_opa = opa;
    d.radius = radius;
    lv_draw_rect(g->layer, &d, a);
}

static void grad(struct amp_gfx *g, const lv_area_t *a, lv_color_t top, lv_color_t bottom, int32_t radius)
{
    lv_draw_rect_dsc_t d;

    if (!seen(g, a)) {
        return;
    }
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    d.bg_color = top;
    d.radius = radius;
    d.bg_grad.dir = LV_GRAD_DIR_VER;
    d.bg_grad.stops_count = 2;
    d.bg_grad.stops[0].color = top;
    d.bg_grad.stops[0].opa = LV_OPA_COVER;
    d.bg_grad.stops[0].frac = 0;
    d.bg_grad.stops[1].color = bottom;
    d.bg_grad.stops[1].opa = LV_OPA_COVER;
    d.bg_grad.stops[1].frac = 255;
    lv_draw_rect(g->layer, &d, a);
}

static void stroke(struct amp_gfx *g, const lv_area_t *a, lv_color_t c, int32_t radius, int32_t width, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;

    if (!seen(g, a)) {
        return;
    }
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_TRANSP;
    d.border_color = c;
    d.border_width = width;
    d.border_opa = opa;
    d.radius = radius;
    lv_draw_rect(g->layer, &d, a);
}

static void tri(struct amp_gfx *g, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                lv_color_t c, lv_opa_t opa)
{
    lv_draw_triangle_dsc_t d;

    lv_draw_triangle_dsc_init(&d);
    d.p[0].x = x0;
    d.p[0].y = y0;
    d.p[1].x = x1;
    d.p[1].y = y1;
    d.p[2].x = x2;
    d.p[2].y = y2;
    d.color = c;
    d.opa = opa;
    lv_draw_triangle(g->layer, &d);
}

static void line(struct amp_gfx *g, float x0, float y0, float x1, float y1, lv_color_t c, int32_t width, lv_opa_t opa,
                 bool round)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.p1.x = (lv_value_precise_t)lrintf(x0);
    d.p1.y = (lv_value_precise_t)lrintf(y0);
    d.p2.x = (lv_value_precise_t)lrintf(x1);
    d.p2.y = (lv_value_precise_t)lrintf(y1);
    d.color = c;
    d.width = width;
    d.opa = opa;
    d.round_start = round;
    d.round_end = round;
    lv_draw_line(g->layer, &d);
}

/* Angles as LVGL has them: degrees, 0 at three o'clock, clockwise. */
static void arc(struct amp_gfx *g, int32_t cx, int32_t cy, int32_t r, int32_t from, int32_t to, int32_t width,
                lv_color_t c, lv_opa_t opa)
{
    lv_draw_arc_dsc_t d;

    if (r <= 0 || width <= 0) {
        return;
    }
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = (uint16_t)r;
    d.start_angle = from;
    d.end_angle = to;
    d.width = width > r ? r : width;
    d.color = c;
    d.opa = opa;
    lv_draw_arc(g->layer, &d);
}

static void disc(struct amp_gfx *g, int32_t cx, int32_t cy, int32_t r, lv_color_t c, lv_opa_t opa)
{
    lv_area_t a = box(cx - r, cy - r, 2 * r + 1, 2 * r + 1);

    fill(g, &a, c, LV_RADIUS_CIRCLE, opa);
}

static const lv_font_t *font(enum pos_type_face face, int px)
{
    struct pos_type_spec spec;

    spec.face = face;
    spec.px = px;
    return pos_type_font(spec);
}

static int32_t text_w(const lv_font_t *f, const char *s, int32_t space)
{
    lv_point_t size;

    lv_text_get_size(&size, s, f, space, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

/* One line in a, vertically centred. */
static void text(struct amp_gfx *g, const lv_font_t *f, lv_color_t c, lv_opa_t opa, const char *s,
                 const lv_area_t *a, lv_text_align_t align, int32_t space)
{
    lv_draw_label_dsc_t d;
    lv_area_t r = *a;
    int32_t lh = lv_font_get_line_height(f);

    if (!s[0] || !seen(g, a)) {
        return;
    }
    r.y1 = a->y1 + (lv_area_get_height(a) - lh) / 2;
    r.y2 = r.y1 + lh - 1;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = c;
    d.opa = opa;
    d.text = s;
    d.text_local = 1;
    d.align = align;
    d.letter_space = space;
    lv_draw_label(g->layer, &d, &r);
}

/* s cut to fit w, with dots, never inside a UTF-8 character. */
static void fit(const lv_font_t *f, const char *s, int32_t w, char *out, size_t n)
{
    size_t len;

    snprintf(out, n, "%s", s);
    if (text_w(f, out, 0) <= w) {
        return;
    }
    len = strlen(out);
    while (len > 0) {
        len--;
        while (len > 0 && ((unsigned char)out[len] & 0xc0) == 0x80) {
            len--;
        }
        if (len + 4 > n) {
            continue;
        }
        memcpy(out + len, "...", 4);
        if (text_w(f, out, 0) <= w) {
            return;
        }
    }
    out[0] = '\0';
}

static lv_area_t clip_to(struct amp_gfx *g, const lv_area_t *a)
{
    lv_area_t saved = g->layer->_clip_area;
    lv_area_t t;

    if (cut(&t, &saved, a)) {
        g->layer->_clip_area = t;
    } else {
        /* Nothing of a is in view: an empty window. */
        g->layer->_clip_area.x2 = g->layer->_clip_area.x1 - 1;
    }
    return saved;
}

/* ---- names ----------------------------------------------------------------- */

static const struct {
    const char *id;
    const char *name;
} vis_modes[AMP_VIS_COUNT] = {
    { "spectrum", "SPECTRUM" }, { "scope", "SCOPE" },   { "iris", "IRIS" },      { "meters", "METERS" },
    { "nebula", "NEBULA" },     { "tunnel", "TUNNEL" }, { "kaleido", "KALEIDO" },
};

const char *amp_vis_id(enum amp_vis_mode mode)
{
    return vis_modes[mode >= 0 && mode < AMP_VIS_COUNT ? mode : 0].id;
}

const char *amp_vis_name(enum amp_vis_mode mode)
{
    return vis_modes[mode >= 0 && mode < AMP_VIS_COUNT ? mode : 0].name;
}

/* ---- the chassis ----------------------------------------------------------- */

void amp_draw_chassis(struct amp_gfx *g, const lv_area_t *a)
{
    lv_area_t r;
    int32_t y;

    grad(g, a, INK(g, POS_AMP_FRAME_HI), INK(g, POS_AMP_FRAME_LO), 14);
    /* Brushed metal: a hairline every fourth row, barely there. */
    for (y = a->y1 + 6; y < a->y2 - 6; y += 4) {
        r = box(a->x1 + 4, y, lv_area_get_width(a) - 8, 1);
        fill(g, &r, INK(g, POS_AMP_WHITE), 0, 5);
    }
    stroke(g, a, INK(g, POS_AMP_EDGE), 14, 1, LV_OPA_50);
}

void amp_draw_title_strip(struct amp_gfx *g, const lv_area_t *a, bool powered)
{
    const lv_font_t *f = font(POS_FACE_MONO_MEDIUM, 16);
    static const char word[] = "R E T R O A M P";
    int32_t cy = a->y1 + lv_area_get_height(a) / 2;
    int32_t tw = text_w(f, word, 1);
    int32_t tx0 = a->x1 + (lv_area_get_width(a) - tw) / 2;
    int32_t led = a->x1 + 10;
    lv_area_t r;
    int k;

    for (k = -1; k <= 1; k++) {
        int32_t y = cy + k * 5;

        r = box(led + 14, y, tx0 - 14 - (led + 14), 1);
        fill(g, &r, INK(g, POS_AMP_HEADER_LINE), 0, LV_OPA_COVER);
        r.y1++;
        r.y2++;
        fill(g, &r, INK(g, POS_AMP_BLACK), 0, LV_OPA_70);
        r = box(tx0 + tw + 14, y, a->x2 - 4 - (tx0 + tw + 14), 1);
        fill(g, &r, INK(g, POS_AMP_HEADER_LINE), 0, LV_OPA_COVER);
        r.y1++;
        r.y2++;
        fill(g, &r, INK(g, POS_AMP_BLACK), 0, LV_OPA_70);
    }
    r = box(tx0, a->y1 + 1, tw + 2, lv_area_get_height(a));
    text(g, f, INK(g, POS_AMP_BLACK), LV_OPA_80, word, &r, LV_TEXT_ALIGN_LEFT, 1);
    r = box(tx0, a->y1, tw + 2, lv_area_get_height(a));
    text(g, f, INK(g, POS_AMP_HEADER_TEXT), LV_OPA_COVER, word, &r, LV_TEXT_ALIGN_LEFT, 1);
    if (powered) {
        disc(g, led, cy, 9, INK(g, POS_AMP_LCD), 60);
    }
    disc(g, led, cy, 5, INK(g, POS_AMP_BLACK), LV_OPA_COVER);
    disc(g, led, cy, 4, INK(g, powered ? POS_AMP_LCD : POS_AMP_LCD_DIM), LV_OPA_COVER);
}

void amp_draw_panel(struct amp_gfx *g, const lv_area_t *a, bool scanlines, lv_area_t *inner)
{
    lv_area_t r = *a;
    lv_area_t glass;
    int32_t y;

    /* The sunken frame: dark above, a lit edge below. */
    grad(g, &r, INK(g, POS_AMP_BLACK), INK(g, POS_AMP_EDGE), 11);
    r = box(a->x1 + 2, a->y1 + 2, lv_area_get_width(a) - 4, lv_area_get_height(a) - 4);
    fill(g, &r, INK(g, POS_AMP_BLACK), 9, LV_OPA_COVER);
    glass = box(a->x1 + 5, a->y1 + 5, lv_area_get_width(a) - 10, lv_area_get_height(a) - 10);
    grad(g, &glass, INK(g, POS_AMP_GLASS_TOP), INK(g, POS_AMP_GLASS_BOTTOM), 6);
    if (scanlines) {
        for (y = glass.y1 + 2; y < glass.y2; y += 4) {
            r = box(glass.x1, y, lv_area_get_width(&glass), 1);
            fill(g, &r, INK(g, POS_AMP_BLACK), 0, 40);
        }
    }
    stroke(g, &glass, INK(g, POS_AMP_LCD), 6, 1, 18);
    if (inner) {
        *inner = glass;
    }
}

/* ---- seven segments -------------------------------------------------------- */

#define SEG_SLANT 0.09f

static void seg_h(struct amp_gfx *g, float cx, float cy, float len, float t, float base, lv_color_t c)
{
    int32_t sx = (int32_t)lrintf(cx + (base - cy) * SEG_SLANT);
    int32_t y = (int32_t)lrintf(cy);
    int32_t half = (int32_t)lrintf(len / 2.0f);
    int32_t ht = (int32_t)lrintf(t / 2.0f);
    lv_area_t r = box(sx - half + ht, y - ht, 2 * (half - ht) + 1, 2 * ht + 1);

    fill(g, &r, c, 0, LV_OPA_COVER);
    tri(g, sx - half, y, sx - half + ht, y - ht, sx - half + ht, y + ht, c, LV_OPA_COVER);
    tri(g, sx + half, y, sx + half - ht, y - ht, sx + half - ht, y + ht, c, LV_OPA_COVER);
}

static void seg_v(struct amp_gfx *g, float cx, float cy, float len, float t, float base, lv_color_t c)
{
    int32_t sx = (int32_t)lrintf(cx + (base - cy) * SEG_SLANT);
    int32_t y = (int32_t)lrintf(cy);
    int32_t half = (int32_t)lrintf(len / 2.0f);
    int32_t ht = (int32_t)lrintf(t / 2.0f);
    lv_area_t r = box(sx - ht, y - half + ht, 2 * ht + 1, 2 * (half - ht) + 1);

    fill(g, &r, c, 0, LV_OPA_COVER);
    tri(g, sx, y - half, sx - ht, y - half + ht, sx + ht, y - half + ht, c, LV_OPA_COVER);
    tri(g, sx, y + half, sx - ht, y + half - ht, sx + ht, y + half - ht, c, LV_OPA_COVER);
}

static float seg_cell(char ch, float h)
{
    if (ch == ':') {
        return 0.30f * h;
    }
    if (ch == '-' || ch == ' ') {
        return 0.42f * h;
    }
    return 0.52f * h + 0.17f * h;
}

static float seg_width(const char *s, float h)
{
    float w = 0.0f;

    for (; *s; s++) {
        w += seg_cell(*s, h);
    }
    return w;
}

/* Digits, ':' and a leading '-' or ' ', h tall, from (x, y). Every segment
 * is always there, unlit: the ghost of a real display. */
static void segments(struct amp_gfx *g, const char *s, float x, float y, float h, bool lit)
{
    static const uint8_t masks[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    lv_color_t on = INK(g, POS_AMP_LCD);
    lv_color_t off = INK(g, POS_AMP_LCD_DIM);
    float t = 0.115f * h;
    float w = 0.52f * h;
    float base = y + h;
    float gap = 0.18f * t + 1.0f;

    for (; *s; s++) {
        char ch = *s;

        if (ch == ':') {
            float q = 1.1f * t;
            float cx = x + 0.11f * h;
            lv_area_t r;

            r = box((int32_t)lrintf(cx + (base - (y + 0.32f * h)) * SEG_SLANT - q / 2), (int32_t)lrintf(y + 0.32f * h - q / 2),
                    (int32_t)lrintf(q), (int32_t)lrintf(q));
            fill(g, &r, lit ? on : off, 1, LV_OPA_COVER);
            r = box((int32_t)lrintf(cx + (base - (y + 0.68f * h)) * SEG_SLANT - q / 2), (int32_t)lrintf(y + 0.68f * h - q / 2),
                    (int32_t)lrintf(q), (int32_t)lrintf(q));
            fill(g, &r, lit ? on : off, 1, LV_OPA_COVER);
        } else if (ch == '-' || ch == ' ') {
            seg_h(g, x + 0.15f * h, y + h / 2, 0.26f * h, t, base, lit && ch == '-' ? on : off);
        } else if (ch >= '0' && ch <= '9') {
            uint8_t m = lit ? masks[ch - '0'] : 0;
            float hl = w - t - gap;
            float vl = h / 2 - t / 2 - gap;

            seg_h(g, x + w / 2, y + t / 2, hl, t, base, m & 0x01 ? on : off);
            seg_v(g, x + w - t / 2, y + h / 4 + t / 4, vl, t, base, m & 0x02 ? on : off);
            seg_v(g, x + w - t / 2, y + 3 * h / 4 - t / 4, vl, t, base, m & 0x04 ? on : off);
            seg_h(g, x + w / 2, y + h - t / 2, hl, t, base, m & 0x08 ? on : off);
            seg_v(g, x + t / 2, y + 3 * h / 4 - t / 4, vl, t, base, m & 0x10 ? on : off);
            seg_v(g, x + t / 2, y + h / 4 + t / 4, vl, t, base, m & 0x20 ? on : off);
            seg_h(g, x + w / 2, y + h / 2, hl, t, base, m & 0x40 ? on : off);
        }
        x += seg_cell(ch, h);
    }
}

/* ---- icons ----------------------------------------------------------------- */

static void icon(struct amp_gfx *g, enum amp_icon ic, int32_t cx, int32_t cy, int32_t s, lv_color_t c, lv_opa_t opa)
{
    int32_t h = s / 2;
    lv_area_t r;

    switch (ic) {
    case AMP_ICON_PLAY:
        tri(g, cx - h * 3 / 4, cy - h, cx - h * 3 / 4, cy + h, cx + h, cy, c, opa);
        break;
    case AMP_ICON_PAUSE:
        r = box(cx - h * 3 / 4, cy - h, s / 4 + 1, s);
        fill(g, &r, c, 1, opa);
        r = box(cx + h * 3 / 4 - s / 4, cy - h, s / 4 + 1, s);
        fill(g, &r, c, 1, opa);
        break;
    case AMP_ICON_STOP:
        r = box(cx - h * 4 / 5, cy - h * 4 / 5, s * 4 / 5, s * 4 / 5);
        fill(g, &r, c, 1, opa);
        break;
    case AMP_ICON_PREV:
        r = box(cx - h - 2, cy - h, s / 7 + 1, s);
        fill(g, &r, c, 0, opa);
        tri(g, cx - h + s / 7, cy, cx + 1, cy - h, cx + 1, cy + h, c, opa);
        tri(g, cx, cy, cx + h + 2, cy - h, cx + h + 2, cy + h, c, opa);
        break;
    case AMP_ICON_NEXT:
        r = box(cx + h + 2 - s / 7, cy - h, s / 7 + 1, s);
        fill(g, &r, c, 0, opa);
        tri(g, cx + h - s / 7, cy, cx - 1, cy - h, cx - 1, cy + h, c, opa);
        tri(g, cx, cy, cx - h - 2, cy - h, cx - h - 2, cy + h, c, opa);
        break;
    case AMP_ICON_LEFT:
        line(g, (float)(cx + h / 2), (float)(cy - h), (float)(cx - h / 2), (float)cy, c, 3, opa, true);
        line(g, (float)(cx - h / 2), (float)cy, (float)(cx + h / 2), (float)(cy + h), c, 3, opa, true);
        break;
    case AMP_ICON_RIGHT:
        line(g, (float)(cx - h / 2), (float)(cy - h), (float)(cx + h / 2), (float)cy, c, 3, opa, true);
        line(g, (float)(cx + h / 2), (float)cy, (float)(cx - h / 2), (float)(cy + h), c, 3, opa, true);
        break;
    case AMP_ICON_CLOSE:
        line(g, (float)(cx - h), (float)(cy - h), (float)(cx + h), (float)(cy + h), c, 3, opa, true);
        line(g, (float)(cx + h), (float)(cy - h), (float)(cx - h), (float)(cy + h), c, 3, opa, true);
        break;
    case AMP_ICON_UP:
        tri(g, cx, cy - h, cx - h, cy + h / 3, cx + h, cy + h / 3, c, opa);
        r = box(cx - h, cy + h * 2 / 3, s + 1, s / 6 + 1);
        fill(g, &r, c, 0, opa);
        break;
    case AMP_ICON_FOLDER:
        r = box(cx - h, cy - h * 3 / 4, s * 2 / 5, s / 4);
        fill(g, &r, c, 2, opa);
        r = box(cx - h, cy - h / 2, s, s * 3 / 4);
        fill(g, &r, c, 2, opa);
        break;
    case AMP_ICON_SPEAKER:
        r = box(cx - h, cy - h / 3, s / 3, s / 3 + 1);
        fill(g, &r, c, 0, opa);
        tri(g, cx - h + s / 4, cy, cx + 1, cy - h, cx + 1, cy + h, c, opa);
        r = box(cx + h / 2, cy - h / 2, 2, h + 1);
        fill(g, &r, c, 0, opa);
        r = box(cx + h, cy - h * 3 / 4, 2, h * 3 / 2 + 1);
        fill(g, &r, c, 0, opa);
        break;
    }
}

/* ---- the display ----------------------------------------------------------- */

void amp_lcd_layout(const lv_area_t *a, struct amp_lcd_layout *l)
{
    int32_t gh;
    int32_t side;
    int32_t x0;

    l->glass = box(a->x1 + 5, a->y1 + 5, lv_area_get_width(a) - 10, lv_area_get_height(a) - 10);
    gh = lv_area_get_height(&l->glass);
    side = gh - 20;
    if (side > 132) {
        side = 132;
    }
    l->vinyl = box(l->glass.x1 + 10, l->glass.y1 + (gh - side) / 2, side, side);
    x0 = l->vinyl.x2 + 14;
    l->marquee = box(x0, l->glass.y2 - 8 - 38 + 1, l->glass.x2 - 10 - x0 + 1, 38);
    /* The clock's own target: from the record to the format column, at
     * least a finger tall. */
    l->clock = box(x0, l->glass.y1 + 4, lv_area_get_width(&l->glass) - (x0 - l->glass.x1) - 122, 72);
}

void amp_draw_vinyl(struct amp_gfx *g, const lv_area_t *a, int32_t deg)
{
    int32_t r = lv_area_get_width(a) / 2 - 5;
    int32_t cx = a->x1 + lv_area_get_width(a) / 2;
    int32_t cy = a->y1 + lv_area_get_height(a) / 2;
    lv_area_t well = *a;
    int32_t k;

    /* The art well: a record, as the family shows where a track has no
     * cover. */
    fill(g, &well, INK(g, POS_AMP_GLASS_BOTTOM), 6, LV_OPA_COVER);
    stroke(g, &well, INK(g, POS_AMP_LCD), 6, 1, 26);
    disc(g, cx, cy, r, INK(g, POS_AMP_BLACK), LV_OPA_COVER);
    disc(g, cx, cy, r, INK(g, POS_AMP_TEXT_DIM), 14);
    for (k = r - 3; k > r * 2 / 5; k -= 5) {
        arc(g, cx, cy, k, 0, 360, 1, INK(g, POS_AMP_BLACK), 150);
    }
    /* The light on it: two opposite sweeps that turn with the record. */
    arc(g, cx, cy, r - 2, deg, deg + 26, r * 3 / 5 - 2, INK(g, POS_AMP_WHITE), 20);
    arc(g, cx, cy, r - 2, deg + 8, deg + 18, r * 3 / 5 - 2, INK(g, POS_AMP_WHITE), 16);
    arc(g, cx, cy, r - 2, deg + 180, deg + 206, r * 3 / 5 - 2, INK(g, POS_AMP_WHITE), 20);
    arc(g, cx, cy, r - 2, deg + 188, deg + 198, r * 3 / 5 - 2, INK(g, POS_AMP_WHITE), 16);
    disc(g, cx, cy, r * 2 / 5, INK(g, POS_AMP_LCD_HINT), LV_OPA_COVER);
    arc(g, cx, cy, r * 2 / 5, 0, 360, 2, INK(g, POS_AMP_BLACK), 90);
    disc(g, cx + (int32_t)lrintf(cosf((float)deg * PI_F / 180.0f) * (float)r * 0.25f),
         cy + (int32_t)lrintf(sinf((float)deg * PI_F / 180.0f) * (float)r * 0.25f), 2, INK(g, POS_AMP_GLASS_TOP),
         LV_OPA_COVER);
    disc(g, cx, cy, 4, INK(g, POS_AMP_BLACK), LV_OPA_COVER);
}

void amp_draw_lcd(struct amp_gfx *g, const lv_area_t *a, const struct amp_lcd_state *s)
{
    const struct mp3_view *v = s->view;
    const lv_font_t *small = font(POS_FACE_MONO_MEDIUM, 16);
    struct amp_lcd_layout l;
    lv_area_t r;
    int32_t x0;
    int32_t col_x;
    int32_t top;
    int32_t room;
    float h;
    float cw;
    bool tall;
    bool running = v->show == MP3_SHOW_PLAYING || v->show == MP3_SHOW_PAUSED || v->show == MP3_SHOW_OPENING;
    lv_color_t mark;
    char info[64];

    amp_draw_panel(g, a, true, NULL);
    amp_lcd_layout(a, &l);
    amp_draw_vinyl(g, &l.vinyl, s->vinyl_deg);

    x0 = l.vinyl.x2 + 14;
    /* A tall display (the landscape deck's) gives the clock the whole
     * width and puts what the file is on a line of its own under it. */
    tall = lv_area_get_height(&l.glass) >= 170;
    col_x = tall ? l.glass.x2 - 2 : l.glass.x2 - 10 - 112;
    top = l.glass.y1 + 12;
    /* The space between the clock's top and the marquee, shared with the
     * info line. */
    room = l.marquee.y1 - top - 8 - 20 - (tall ? 24 : 0);
    h = (float)(room > 84 ? 84 : room < 28 ? 28 : room);
    cw = seg_width(v->clock[0] == '-' ? v->clock : " 00:00", h);
    if (v->clock[0] != '-' && strlen(v->clock) > 5) {
        cw = seg_width(v->clock, h) + seg_cell(' ', h);
    }
    /* An hour or more: the digits give way until they fit. */
    while (h > 24.0f && x0 + 30 + (int32_t)cw > col_x - 6) {
        h -= 2.0f;
        cw = cw * (h / (h + 2.0f));
    }

    /* The status mark. */
    mark = INK(g, v->show == MP3_SHOW_PLAYING ? POS_AMP_LCD : v->show == MP3_SHOW_PAUSED ? POS_AMP_ACCENT
                                                                                           : POS_AMP_LCD_HINT);
    icon(g, v->show == MP3_SHOW_PAUSED ? AMP_ICON_PAUSE : running ? AMP_ICON_PLAY : AMP_ICON_STOP, x0 + 11,
         top + (int32_t)(h / 2), 20, mark, LV_OPA_COVER);
    {
        char shown[14];

        snprintf(shown, sizeof(shown), "%s%s", v->clock[0] == '-' ? "" : " ", v->clock);
        segments(g, shown, (float)(x0 + 30), (float)top, h, v->clock_lit && !s->blink_off);
    }

    if (tall) {
        /* What the file is, on one line. */
        int32_t x = x0;

        r = box(x, l.marquee.y1 - 6 - 20 - 24, text_w(small, v->codec, 0) + 2, 20);
        text(g, small, INK(g, v->format_lit ? POS_AMP_LCD : POS_AMP_LCD_DIM), LV_OPA_COVER, v->codec, &r,
             LV_TEXT_ALIGN_LEFT, 0);
        x = r.x2 + 16;
        r = box(x, r.y1, text_w(small, v->rate, 0) + 2, 20);
        text(g, small, INK(g, v->format_lit ? POS_AMP_LCD : POS_AMP_LCD_DIM), LV_OPA_COVER, v->rate, &r,
             LV_TEXT_ALIGN_LEFT, 0);
        x = r.x2 + 16;
        r = box(x, r.y1, 90, 20);
        text(g, small, INK(g, v->format_lit ? POS_AMP_ACCENT : POS_AMP_LCD_DIM), LV_OPA_COVER, v->channels, &r,
             LV_TEXT_ALIGN_LEFT, 0);
    } else {
        /* The format column, right-aligned. */
        r = box(col_x, l.glass.y1 + 8, 112, 20);
        text(g, small, INK(g, v->format_lit ? POS_AMP_LCD : POS_AMP_LCD_DIM), LV_OPA_COVER, v->codec, &r,
             LV_TEXT_ALIGN_RIGHT, 0);
        r.y1 += 20;
        r.y2 += 20;
        text(g, small, INK(g, v->format_lit ? POS_AMP_LCD : POS_AMP_LCD_DIM), LV_OPA_COVER, v->rate, &r,
             LV_TEXT_ALIGN_RIGHT, 0);
        r.y1 += 20;
        r.y2 += 20;
        text(g, small, INK(g, v->format_lit ? POS_AMP_ACCENT : POS_AMP_LCD_DIM), LV_OPA_COVER, v->channels, &r,
             LV_TEXT_ALIGN_RIGHT, 0);
    }

    /* The info line, and the two badges at its right end. */
    /* As much of the info as fits before the badges: the full words, then
     * closer, then the track's number without its word. Never a wrapped
     * line, which would lose the volume (seen on Unit A at 100 %). */
    r = box(x0, l.marquee.y1 - 6 - 20, l.glass.x2 - 10 - 100 - x0, 20);
    snprintf(info, sizeof(info), "%s  %s", v->track, v->volume);
    if (text_w(small, info, 0) > lv_area_get_width(&r)) {
        snprintf(info, sizeof(info), "%s %s", v->track, v->volume);
    }
    if (text_w(small, info, 0) > lv_area_get_width(&r)) {
        snprintf(info, sizeof(info), "%s %s", strncmp(v->track, "TRACK ", 6) == 0 ? v->track + 6 : v->track,
                 v->volume);
    }
    text(g, small, INK(g, POS_AMP_LCD_HINT), LV_OPA_COVER, info, &r, LV_TEXT_ALIGN_LEFT, 0);
    r = box(l.glass.x2 - 10 - 46, l.marquee.y1 - 6 - 20, 46, 20);
    text(g, small, INK(g, v->repeat != MP3_REPEAT_OFF ? POS_AMP_ACCENT : POS_AMP_LCD_DIM), LV_OPA_COVER,
         v->repeat == MP3_REPEAT_ONE ? "REP1" : "REP", &r, LV_TEXT_ALIGN_RIGHT, 0);
    r = box(l.glass.x2 - 10 - 46 - 50, l.marquee.y1 - 6 - 20, 46, 20);
    text(g, small, INK(g, v->shuffle ? POS_AMP_ACCENT : POS_AMP_LCD_DIM), LV_OPA_COVER, "SHUF", &r,
         LV_TEXT_ALIGN_RIGHT, 0);

    /* The marquee's well; its words are the marquee object's. */
    fill(g, &l.marquee, INK(g, POS_AMP_MARQUEE_BG), 5, LV_OPA_COVER);
    stroke(g, &l.marquee, INK(g, POS_AMP_LCD), 5, 1, 28);
}

int32_t amp_draw_marquee(struct amp_gfx *g, const lv_area_t *a, const struct mp3_view *v, int32_t offset)
{
    const lv_font_t *f = font(POS_FACE_MONO_MEDIUM, 22);
    lv_color_t c = INK(g, v->marquee_notice && v->marquee_tone == MP3_TONE_ERROR  ? POS_AMP_SPEC_TOP
                          : v->marquee_notice && v->marquee_tone == MP3_TONE_WARN ? POS_AMP_ACCENT
                                                                                  : POS_AMP_LCD);
    lv_area_t win = box(a->x1 + 10, a->y1, lv_area_get_width(a) - 20, lv_area_get_height(a));
    int32_t w = text_w(f, v->marquee, 0);
    lv_area_t saved;
    lv_area_t r;

    if (w <= lv_area_get_width(&win)) {
        text(g, f, c, LV_OPA_COVER, v->marquee, &win, LV_TEXT_ALIGN_LEFT, 0);
        return 0;
    }
    /* A loop: the text, a dot, the text again. */
    {
        static const char sep[] = "   *   ";
        int32_t loop = w + text_w(f, sep, 0);
        int32_t x = win.x1 - (offset % loop);

        saved = clip_to(g, &win);
        r = box(x, win.y1, w + 4, lv_area_get_height(&win));
        text(g, f, c, LV_OPA_COVER, v->marquee, &r, LV_TEXT_ALIGN_LEFT, 0);
        r = box(x + w, win.y1, loop - w + 4, lv_area_get_height(&win));
        text(g, f, INK(g, POS_AMP_LCD_HINT), LV_OPA_COVER, sep, &r, LV_TEXT_ALIGN_LEFT, 0);
        r = box(x + loop, win.y1, w + 4, lv_area_get_height(&win));
        text(g, f, c, LV_OPA_COVER, v->marquee, &r, LV_TEXT_ALIGN_LEFT, 0);
        g->layer->_clip_area = saved;
        return loop;
    }
}

/* ---- the controls ---------------------------------------------------------- */

void amp_draw_button(struct amp_gfx *g, const lv_area_t *a, bool pressed, lv_area_t *cap)
{
    /* The well is the target; the cap sits a little inside it. */
    lv_area_t well = box(a->x1 + 2, a->y1 + 3, lv_area_get_width(a) - 4, lv_area_get_height(a) - 6);
    lv_area_t c = box(well.x1 + 2, well.y1 + 2, lv_area_get_width(&well) - 4, lv_area_get_height(&well) - 4);
    lv_area_t r;

    fill(g, &well, INK(g, POS_AMP_GROOVE), 9, LV_OPA_COVER);
    if (pressed) {
        grad(g, &c, INK(g, POS_AMP_BUTTON_TOP_PRESSED), INK(g, POS_AMP_BUTTON_BOTTOM_PRESSED), 7);
    } else {
        grad(g, &c, INK(g, POS_AMP_BUTTON_TOP), INK(g, POS_AMP_BUTTON_BOTTOM), 7);
        r = box(c.x1 + 6, c.y1 + 1, lv_area_get_width(&c) - 12, 1);
        fill(g, &r, INK(g, POS_AMP_BUTTON_HIGHLIGHT), 0, 150);
    }
    stroke(g, &c, INK(g, POS_AMP_WHITE), 7, 1, 16);
    if (cap) {
        *cap = c;
    }
}

void amp_draw_icon_button(struct amp_gfx *g, const lv_area_t *a, enum amp_icon ic, bool pressed, bool enabled,
                          enum pos_amp_ink ink, bool glow)
{
    lv_area_t cap;
    int32_t cx;
    int32_t cy;
    int32_t s;

    amp_draw_button(g, a, pressed, &cap);
    cx = cap.x1 + lv_area_get_width(&cap) / 2;
    cy = cap.y1 + lv_area_get_height(&cap) / 2 + (pressed ? 2 : 0);
    s = lv_area_get_height(&cap) * 2 / 5;
    if (s > 30) {
        s = 30;
    }
    if (glow && enabled) {
        disc(g, cx, cy, s, INK(g, ink), 26);
        disc(g, cx, cy, s * 3 / 4, INK(g, ink), 26);
    }
    icon(g, ic, cx, cy + 1, s, INK(g, POS_AMP_BLACK), 140);
    icon(g, ic, cx, cy, s, INK(g, enabled ? ink : POS_AMP_TOGGLE_OFF), enabled ? LV_OPA_COVER : 90);
}

void amp_draw_toggle(struct amp_gfx *g, const lv_area_t *a, const char *label, int led, const char *value,
                     bool pressed)
{
    const lv_font_t *f = font(POS_FACE_SANS_SEMIBOLD, 20);
    const lv_font_t *fv = font(POS_FACE_MONO, 14);
    lv_area_t cap;
    lv_area_t r;
    int32_t dy = pressed ? 2 : 0;
    bool on = led > 0;

    amp_draw_button(g, a, pressed, &cap);
    if (on) {
        fill(g, &cap, INK(g, POS_AMP_ACCENT), 7, 18);
        stroke(g, &cap, INK(g, POS_AMP_ACCENT), 7, 1, 90);
    }
    if (led >= 0) {
        int32_t cx = cap.x1 + lv_area_get_width(&cap) / 2;

        if (on) {
            r = box(cx - 16, cap.y1 + 4 + dy, 32, 10);
            fill(g, &r, INK(g, POS_AMP_ACCENT), 5, 56);
        }
        r = box(cx - 12, cap.y1 + 7 + dy, 24, 5);
        fill(g, &r, INK(g, on ? POS_AMP_ACCENT : POS_AMP_LED_OFF), 2, LV_OPA_COVER);
        r = box(cap.x1, cap.y1 + 14 + dy, lv_area_get_width(&cap), lv_area_get_height(&cap) - 16);
        text(g, f, INK(g, on ? POS_AMP_ACCENT : POS_AMP_TOGGLE_OFF), LV_OPA_COVER, label, &r, LV_TEXT_ALIGN_CENTER, 0);
    } else {
        char cut[24];

        r = box(cap.x1, cap.y1 + 3 + dy, lv_area_get_width(&cap), lv_area_get_height(&cap) / 2 + 2);
        text(g, f, INK(g, POS_AMP_TEXT), LV_OPA_COVER, label, &r, LV_TEXT_ALIGN_CENTER, 0);
        fit(fv, value ? value : "", lv_area_get_width(&cap), cut, sizeof(cut));
        r = box(cap.x1, cap.y1 + lv_area_get_height(&cap) / 2 + 2 + dy, lv_area_get_width(&cap),
                lv_area_get_height(&cap) / 2 - 4);
        text(g, fv, INK(g, POS_AMP_LCD), LV_OPA_COVER, cut, &r, LV_TEXT_ALIGN_CENTER, 0);
    }
}

#define THUMB_W 40
#define THUMB_H 30
#define GROOVE_H 16

void amp_slider_span(const lv_area_t *a, int32_t *x0, int32_t *x1)
{
    *x0 = a->x1 + THUMB_W / 2 + 2;
    *x1 = a->x2 - THUMB_W / 2 - 2;
}

static void slider(struct amp_gfx *g, const lv_area_t *a, int permille, enum pos_amp_ink ink, bool enabled,
                   bool dragging)
{
    int32_t cy = a->y1 + lv_area_get_height(a) / 2;
    lv_area_t groove = box(a->x1, cy - GROOVE_H / 2, lv_area_get_width(a), GROOVE_H);
    lv_area_t r;
    int32_t x0;
    int32_t x1;
    int32_t tx;
    int32_t x;

    amp_slider_span(a, &x0, &x1);
    permille = permille < 0 ? 0 : permille > 1000 ? 1000 : permille;
    tx = x0 + (x1 - x0) * permille / 1000;
    grad(g, &groove, INK(g, POS_AMP_BLACK), INK(g, POS_AMP_FRAME_LO), GROOVE_H / 2);
    stroke(g, &groove, INK(g, POS_AMP_EDGE), GROOVE_H / 2, 1, 70);
    if (permille > 0 && enabled) {
        lv_color_t c = INK(g, ink);

        r = box(groove.x1 + 3, groove.y1 + 3, tx - groove.x1 - 3, GROOVE_H - 6);
        grad(g, &r, lv_color_mix(INK(g, POS_AMP_WHITE), c, 64), lv_color_mix(INK(g, POS_AMP_BLACK), c, 90), 4);
        /* LED ticks across the fill. */
        for (x = r.x1 + 4; x < r.x2; x += 5) {
            lv_area_t tick = box(x, r.y1, 1, GROOVE_H - 6);

            fill(g, &tick, INK(g, POS_AMP_BLACK), 0, 80);
        }
    }
    if (!enabled) {
        return;
    }
    /* The thumb: milled metal with a notch and two grips. */
    r = box(tx - THUMB_W / 2 - 1, cy - THUMB_H / 2 - 1, THUMB_W + 2, THUMB_H + 2);
    fill(g, &r, INK(g, POS_AMP_BLACK), 7, LV_OPA_COVER);
    r = box(tx - THUMB_W / 2, cy - THUMB_H / 2, THUMB_W, THUMB_H / 2);
    grad(g, &r, INK(g, POS_AMP_THUMB_TOP), lv_color_mix(INK(g, POS_AMP_THUMB_TOP), INK(g, POS_AMP_THUMB_BOTTOM), 128), 6);
    r = box(tx - THUMB_W / 2, cy, THUMB_W, THUMB_H / 2);
    grad(g, &r, INK(g, POS_AMP_THUMB_BOTTOM), lv_color_mix(INK(g, POS_AMP_THUMB_BOTTOM), INK(g, POS_AMP_BLACK), 150), 6);
    r = box(tx - 1, cy - THUMB_H / 2 + 6, 3, THUMB_H - 12);
    fill(g, &r, INK(g, dragging ? ink : POS_AMP_GROOVE), 0, LV_OPA_COVER);
    r = box(tx - 11, cy - THUMB_H / 2 + 9, 2, THUMB_H - 18);
    fill(g, &r, INK(g, POS_AMP_GROOVE), 0, 150);
    r = box(tx + 10, cy - THUMB_H / 2 + 9, 2, THUMB_H - 18);
    fill(g, &r, INK(g, POS_AMP_GROOVE), 0, 150);
}

void amp_draw_slider(struct amp_gfx *g, const lv_area_t *a, int permille, enum pos_amp_ink ink, bool enabled,
                     bool dragging)
{
    slider(g, a, permille, ink, enabled, dragging);
}

#define VOL_ICON_W 40

void amp_volume_span(const lv_area_t *a, int32_t *x0, int32_t *x1)
{
    lv_area_t s = box(a->x1 + VOL_ICON_W, a->y1, lv_area_get_width(a) - VOL_ICON_W - 2, lv_area_get_height(a));

    amp_slider_span(&s, x0, x1);
}

void amp_draw_volume(struct amp_gfx *g, const lv_area_t *a, int percent, bool enabled, bool dragging)
{
    lv_area_t s = box(a->x1 + VOL_ICON_W, a->y1, lv_area_get_width(a) - VOL_ICON_W - 2, lv_area_get_height(a));

    icon(g, AMP_ICON_SPEAKER, a->x1 + 16, a->y1 + lv_area_get_height(a) / 2, 22,
         INK(g, percent > 0 ? POS_AMP_TEXT_DIM : POS_AMP_TOGGLE_OFF), percent > 0 ? LV_OPA_COVER : 120);
    slider(g, &s, percent * 10, POS_AMP_LCD, enabled, dragging);
}

/* ---- the list -------------------------------------------------------------- */

void amp_draw_list_head(struct amp_gfx *g, const lv_area_t *a, const struct mp3_view *v, bool pressed)
{
    const lv_font_t *cap = font(POS_FACE_MONO_MEDIUM, 16);
    const lv_font_t *path = font(POS_FACE_MONO_MEDIUM, 19);
    lv_area_t r = *a;
    lv_area_t btn = box(a->x1 + 6, a->y1 + 6, 76, lv_area_get_height(a) - 12);
    int32_t tx = btn.x2 + 12;
    char cut[160];

    grad(g, &r, lv_color_mix(INK(g, POS_AMP_LCD), INK(g, POS_AMP_GLASS_TOP), 22), INK(g, POS_AMP_GLASS_TOP), 0);
    r = box(a->x1, a->y2, lv_area_get_width(a), 1);
    fill(g, &r, INK(g, POS_AMP_LCD), 0, 46);
    /* UP: the whole head is its target, the cap is what shows it. */
    {
        lv_area_t c;

        amp_draw_button(g, &btn, pressed && v->up_enabled, &c);
        icon(g, AMP_ICON_UP, c.x1 + lv_area_get_width(&c) / 2, c.y1 + lv_area_get_height(&c) / 2 + (pressed ? 1 : 0),
             18, INK(g, v->up_enabled ? POS_AMP_TEXT : POS_AMP_TOGGLE_OFF), v->up_enabled ? LV_OPA_COVER : 90);
    }
    r = box(tx, a->y1 + 8, a->x2 - 12 - tx, 22);
    text(g, cap, INK(g, POS_AMP_LCD_HINT), LV_OPA_COVER, "PLAYLIST", &r, LV_TEXT_ALIGN_LEFT, 1);
    text(g, cap, INK(g, POS_AMP_LCD), LV_OPA_COVER, v->count, &r, LV_TEXT_ALIGN_RIGHT, 0);
    r = box(tx, a->y1 + 32, a->x2 - 12 - tx, 24);
    fit(path, v->caption, lv_area_get_width(&r), cut, sizeof(cut));
    text(g, path, INK(g, POS_AMP_LCD), LV_OPA_COVER, cut, &r, LV_TEXT_ALIGN_LEFT, 0);
}

void amp_draw_row(struct amp_gfx *g, const lv_area_t *a, const struct mp3_view_row *row, int index, bool pressed)
{
    const lv_font_t *mono = font(POS_FACE_MONO, 19);
    const lv_font_t *title = font(row->current ? POS_FACE_SANS_SEMIBOLD : POS_FACE_SANS, row->current ? 24 : 22);
    int32_t h = lv_area_get_height(a);
    int32_t num_w = 50;
    int32_t dw = text_w(mono, row->detail, 0);
    lv_area_t r;
    char cut[MP3_NAME_MAX];

    if (pressed) {
        fill(g, a, INK(g, POS_AMP_LCD), 0, 40);
    } else if (index % 2) {
        fill(g, a, INK(g, POS_AMP_ROW_ALT), 0, LV_OPA_COVER);
    }
    if (row->current) {
        r = box(a->x1, a->y1, 4, h);
        fill(g, &r, INK(g, POS_AMP_ACCENT), 0, LV_OPA_COVER);
        icon(g, AMP_ICON_PLAY, a->x1 + 8 + num_w - 16, a->y1 + h / 2, 16, INK(g, POS_AMP_ACCENT), LV_OPA_COVER);
    } else if (row->kind == MP3_ENTRY_TRACK) {
        r = box(a->x1 + 8, a->y1, num_w - 8, h);
        text(g, mono, INK(g, POS_AMP_LCD_HINT), LV_OPA_COVER, row->number, &r, LV_TEXT_ALIGN_RIGHT, 0);
    } else {
        icon(g, AMP_ICON_FOLDER, a->x1 + 8 + num_w - 18, a->y1 + h / 2, 20,
             INK(g, row->kind == MP3_ENTRY_PLACE ? POS_AMP_ACCENT : POS_AMP_LCD_HINT), LV_OPA_COVER);
    }
    if (row->kind == MP3_ENTRY_PLACE) {
        /* A place: its name over where it is. */
        const lv_font_t *small = font(POS_FACE_MONO, 14);

        r = box(a->x1 + 8 + num_w + 10, a->y1 + 8, a->x2 - 12 - (a->x1 + 8 + num_w + 10), 28);
        fit(title, row->title, lv_area_get_width(&r), cut, sizeof(cut));
        text(g, title, INK(g, POS_AMP_LIST_TEXT), LV_OPA_COVER, cut, &r, LV_TEXT_ALIGN_LEFT, 0);
        r = box(r.x1, a->y1 + 38, lv_area_get_width(&r), 18);
        fit(small, row->detail, lv_area_get_width(&r), cut, sizeof(cut));
        text(g, small, INK(g, POS_AMP_LCD_HINT), LV_OPA_COVER, cut, &r, LV_TEXT_ALIGN_LEFT, 0);
        return;
    }
    r = box(a->x2 - 12 - dw, a->y1, dw + 2, h);
    text(g, mono, INK(g, row->current ? POS_AMP_WHITE : POS_AMP_LCD_HINT), LV_OPA_COVER, row->detail, &r,
         LV_TEXT_ALIGN_LEFT, 0);
    r = box(a->x1 + 8 + num_w + 10, a->y1, a->x2 - 12 - dw - 12 - (a->x1 + 8 + num_w + 10), h);
    fit(title, row->title, lv_area_get_width(&r), cut, sizeof(cut));
    text(g, title, INK(g, row->current ? POS_AMP_WHITE : POS_AMP_LIST_TEXT), LV_OPA_COVER, cut, &r,
         LV_TEXT_ALIGN_LEFT, 0);
}

void amp_draw_note(struct amp_gfx *g, const lv_area_t *a, const char *s)
{
    lv_draw_label_dsc_t d;
    lv_area_t r = box(a->x1 + 16, a->y1 + 12, lv_area_get_width(a) - 32, lv_area_get_height(a) - 16);

    if (!s[0]) {
        return;
    }
    lv_draw_label_dsc_init(&d);
    d.font = font(POS_FACE_SANS, 20);
    d.color = INK(g, POS_AMP_LCD_HINT);
    d.text = s;
    d.text_local = 1;
    lv_draw_label(g->layer, &d, &r);
}

void amp_draw_name_field(struct amp_gfx *g, const lv_area_t *a, const char *s)
{
    lv_area_t well = box(a->x1 + 2, a->y1 + 6, lv_area_get_width(a) - 4, lv_area_get_height(a) - 12);
    lv_area_t r;

    fill(g, &well, INK(g, POS_AMP_BLACK), 8, LV_OPA_COVER);
    r = box(well.x1 + 2, well.y1 + 2, lv_area_get_width(&well) - 4, lv_area_get_height(&well) - 4);
    grad(g, &r, INK(g, POS_AMP_GLASS_TOP), INK(g, POS_AMP_GLASS_BOTTOM), 6);
    stroke(g, &r, INK(g, POS_AMP_LCD), 6, 1, 28);
    r.x1 += 12;
    text(g, font(POS_FACE_MONO_MEDIUM, 22), INK(g, POS_AMP_LCD), LV_OPA_COVER, s, &r, LV_TEXT_ALIGN_LEFT, 1);
}

/* ---- the visualisations ---------------------------------------------------- */

static void vis_label(struct amp_gfx *g, const lv_area_t *a, const char *s)
{
    lv_area_t r = box(a->x1 + 8, a->y1 + 4, lv_area_get_width(a) - 16, 18);

    text(g, font(POS_FACE_MONO, 14), INK(g, POS_AMP_LCD_HINT), 220, s, &r, LV_TEXT_ALIGN_LEFT, 2);
}

/* A: LED bars with peak hold. */
static void vis_spectrum(struct amp_gfx *g, const lv_area_t *a, const struct mp3_viz *z)
{
    static const enum pos_amp_ink zone_ink[5] = { POS_AMP_SPEC_BASE, POS_AMP_SPEC_LOW, POS_AMP_SPEC_MID,
                                                  POS_AMP_SPEC_HOT, POS_AMP_SPEC_TOP };
    /* Where each colour starts, as a share of the height. */
    static const float zone_from[6] = { 0.0f, 0.22f, 0.58f, 0.76f, 0.90f, 1.0f };
    int32_t w = lv_area_get_width(a) - 16;
    int32_t top = a->y1 + 26;
    int32_t bottom = a->y2 - 7;
    int32_t gap = 3;
    int32_t count = (w + gap) / (11 + gap);
    int32_t step = bottom - top > 200 ? 6 : 5; /* a segment and its gap */
    int32_t rows;
    int32_t bar_w;
    int32_t x0;
    int32_t i;
    int32_t k;
    lv_area_t r;

    if (count > MP3_VIS_BANDS) {
        count = MP3_VIS_BANDS;
    }
    if (count < 8 || bottom - top < 3 * step) {
        return;
    }
    rows = (bottom - top) / step;
    top = bottom - rows * step;
    bar_w = (w - (count - 1) * gap) / count;
    x0 = a->x1 + 8 + (w - (count * bar_w + (count - 1) * gap)) / 2;
    for (i = 0; i < count; i++) {
        int32_t b0 = i * MP3_VIS_BANDS / count;
        int32_t b1 = (i + 1) * MP3_VIS_BANDS / count;
        int32_t x = x0 + i * (bar_w + gap);
        float v = 0.0f;
        float p = 0.0f;
        int32_t lit;
        int32_t pr;

        for (k = b0; k < (b1 > b0 ? b1 : b0 + 1); k++) {
            v = z->bands[k] > v ? z->bands[k] : v;
            p = z->peaks[k] > p ? z->peaks[k] : p;
        }
        lit = (int32_t)lrintf(v * (float)rows);
        pr = (int32_t)lrintf(p * (float)rows);
        /* The unlit LEDs, just visible. */
        r = box(x, top, bar_w, rows * step);
        fill(g, &r, INK(g, POS_AMP_SPEC_LOW), 0, 20);
        for (k = 0; k < 5 && lit > 0; k++) {
            int32_t from = (int32_t)lrintf(zone_from[k] * (float)rows);
            int32_t to = (int32_t)lrintf(zone_from[k + 1] * (float)rows);

            if (lit <= from) {
                break;
            }
            if (to > lit) {
                to = lit;
            }
            r = box(x, bottom - to * step, bar_w, (to - from) * step);
            fill(g, &r, INK(g, zone_ink[k]), 0, LV_OPA_COVER);
        }
        if (pr > 0 && pr >= lit) {
            r = box(x, bottom - pr * step, bar_w, step - 1);
            fill(g, &r, INK(g, POS_AMP_PEAK), 0, pr > lit ? 242 : 153);
        }
    }
    /* The gaps between the LEDs, over everything. */
    for (k = 0; k <= rows; k++) {
        r = box(a->x1 + 8, bottom - k * step - 1, w, step > 5 ? 2 : 1);
        fill(g, &r, INK(g, POS_AMP_GLASS), 0, LV_OPA_COVER);
    }
}

/* B: the oscilloscope, with its afterglow. */
static void vis_scope(struct amp_gfx *g, const lv_area_t *a, const struct mp3_viz *z)
{
    int32_t w = lv_area_get_width(a);
    int32_t h = lv_area_get_height(a);
    float cy = (float)a->y1 + (float)h / 2.0f;
    float amp = (float)h * 0.45f;
    float dx = (float)(w - 1) / (float)(MP3_VIS_SCOPE - 1);
    lv_color_t lcd = INK(g, POS_AMP_LCD);
    lv_color_t trace = INK(g, POS_AMP_TRACE);
    lv_color_t core = lv_color_mix(INK(g, POS_AMP_WHITE), trace, 90);
    float energy = 0.55f + z->level * 0.9f;
    lv_area_t r;
    int k;
    int i;

    for (k = 1; k <= 9; k++) {
        r = box(a->x1 + w * k / 10, a->y1, 1, h);
        fill(g, &r, lcd, 0, 18);
    }
    for (k = 1; k <= 3; k++) {
        r = box(a->x1, a->y1 + h * k / 4, w, 1);
        fill(g, &r, lcd, 0, k == 2 ? 41 : 18);
    }
    for (k = 0; k <= 50; k++) {
        r = box(a->x1 + (w - 1) * k / 50, (int32_t)cy - 3, 1, 7);
        fill(g, &r, lcd, 0, 41);
    }
    for (k = MP3_VIZ_TRAILS - 1; k >= 0; k -= 2) {
        const float *tr = z->trail[k];

        for (i = 2; i < MP3_VIS_SCOPE; i += 2) {
            line(g, (float)a->x1 + (float)(i - 2) * dx, cy - tr[i - 2] * amp, (float)a->x1 + (float)i * dx,
                 cy - tr[i] * amp, trace, 1, (lv_opa_t)(56 - k * 14), false);
        }
    }
    if (energy > 1.0f) {
        energy = 1.0f;
    }
    for (i = 1; i < MP3_VIS_SCOPE; i++) {
        float x0 = (float)a->x1 + (float)(i - 1) * dx;
        float x1 = (float)a->x1 + (float)i * dx;
        float y0 = cy - z->wave[i - 1] * amp;
        float y1 = cy - z->wave[i] * amp;

        line(g, x0, y0, x1, y1, trace, 9, (lv_opa_t)(51.0f * energy), true);
        line(g, x0, y0, x1, y1, core, 3, LV_OPA_COVER, true);
    }
}

/* An analogue meter: a warm dial, a red zone, a needle with weight. */
static void gauge(struct amp_gfx *g, const lv_area_t *a, float value, const char *name)
{
    const lv_font_t *f = font(POS_FACE_SANS_SEMIBOLD, 20);
    int32_t w = lv_area_get_width(a);
    int32_t h = lv_area_get_height(a);
    int32_t px = a->x1 + w / 2;
    int32_t py = a->y1 + h + h / 50;
    int32_t rs = h * 74 / 100;
    lv_color_t ink = INK(g, POS_AMP_GAUGE_INK);
    lv_color_t red = INK(g, POS_AMP_GAUGE_RED);
    lv_area_t out = box(a->x1 - 3, a->y1 - 3, w + 6, h + 6);
    lv_area_t saved;
    lv_area_t r;
    float ang;
    bool hot = value > 0.86f;
    int k;

    if (w < 60 || h < 40) {
        return;
    }
    value = value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value;
    fill(g, &out, INK(g, POS_AMP_BLACK), 9, LV_OPA_COVER);
    grad(g, a, INK(g, POS_AMP_GAUGE_TOP), INK(g, POS_AMP_GAUGE_BOTTOM), 6);
    saved = clip_to(g, a);
    /* 94 degrees about straight up (270): 223..317, the last 28 % red. */
    arc(g, px, py, rs, 223, 291, 2, ink, LV_OPA_COVER);
    arc(g, px, py, rs + 2, 291, 317, 6, red, LV_OPA_COVER);
    for (k = 0; k <= 10; k++) {
        float t = (223.0f + 94.0f * (float)k / 10.0f) * PI_F / 180.0f;
        float in = (float)rs - (k % 2 == 0 ? 12.0f : 7.0f);

        line(g, (float)px + cosf(t) * in, (float)py + sinf(t) * in, (float)px + cosf(t) * (float)rs,
             (float)py + sinf(t) * (float)rs, k >= 8 ? red : ink, k % 2 == 0 ? 2 : 1, LV_OPA_COVER, false);
    }
    r = box(a->x1, a->y1 + h / 2, w, 26);
    text(g, f, ink, 190, name, &r, LV_TEXT_ALIGN_CENTER, 0);
    ang = (223.0f + 94.0f * value * 1.03f) * PI_F / 180.0f;
    line(g, (float)px + 3, (float)py + 3, (float)px + cosf(ang) * (float)rs * 1.06f + 3,
         (float)py + sinf(ang) * (float)rs * 1.06f + 3, INK(g, POS_AMP_BLACK), 3, 64, false);
    line(g, (float)px, (float)py, (float)px + cosf(ang) * (float)rs * 1.06f, (float)py + sinf(ang) * (float)rs * 1.06f,
         ink, 3, LV_OPA_COVER, true);
    disc(g, px, a->y2, h / 9, ink, LV_OPA_COVER);
    if (hot) {
        disc(g, a->x2 - 14, a->y1 + 14, 10, INK(g, POS_AMP_GAUGE_LAMP), 76);
    }
    disc(g, a->x2 - 14, a->y1 + 14, 5, INK(g, hot ? POS_AMP_GAUGE_LAMP : POS_AMP_GAUGE_LAMP_OFF), LV_OPA_COVER);
    /* The glass over the dial. */
    r = box(a->x1, a->y1, w, h * 2 / 5);
    fill(g, &r, INK(g, POS_AMP_WHITE), 6, 30);
    g->layer->_clip_area = saved;
    stroke(g, a, INK(g, POS_AMP_BLACK), 6, 1, 150);
}

/* C: Iris - the family's own. A magic eye in a ring of spectrum, the
 * waveform bent round it, and a meter on either side. The players of the
 * family show a left and a right meter; this device plays one channel, so
 * the two are its level and its peak. */
static void vis_iris(struct amp_gfx *g, const lv_area_t *a, const struct mp3_viz *z, uint32_t t_ms)
{
    int32_t w = lv_area_get_width(a);
    int32_t h = lv_area_get_height(a);
    bool wide = w >= h;
    int32_t cx = a->x1 + w / 2;
    int32_t cy = a->y1 + h / 2;
    int32_t radius = (wide ? (h / 2 < w / 4 ? h / 2 : w / 4) : (w / 2 < h / 4 ? w / 2 : h / 4)) - 6;
    int32_t r0 = radius * 6 / 10;
    int32_t ring = radius - r0;
    int32_t seg = ring / 8 > 3 ? ring / 8 : 3;
    lv_color_t lcd = INK(g, POS_AMP_LCD);
    lv_color_t trace = INK(g, POS_AMP_TRACE);
    lv_color_t shadow = lv_color_mix(lcd, INK(g, POS_AMP_BLACK), 16);
    float glow = 0.5f + z->level * 0.7f + z->beat * 0.2f;
    int32_t re;
    int32_t cap;
    int32_t sweep;
    float px = 0.0f;
    float py = 0.0f;
    int i;
    int k;

    if (radius < 30) {
        return;
    }
    if (glow > 1.0f) {
        glow = 1.0f;
    }
    /* A beat sends out a faint ring. */
    {
        float age = z->since_beat / 0.8f;

        if (age < 1.0f && z->beat_count > 0) {
            int32_t far = (w > h ? w : h) * 62 / 100;

            arc(g, cx, cy, r0 + (int32_t)((float)(far - r0) * age), 0, 360, 2, lcd,
                (lv_opa_t)(41.0f * (1.0f - age) * (1.0f - age)));
        }
    }
    (void)t_ms;
    if (wide) {
        int32_t side = (w - 2 * radius) / 2 - 16;

        if (side >= 110) {
            int32_t gw = side < h * 13 / 10 ? side : h * 13 / 10;
            int32_t gh = gw * 74 / 100 < h * 86 / 100 ? gw * 74 / 100 : h * 86 / 100;
            lv_area_t ga = box(a->x1 + 8 + (side - gw) / 2, a->y1 + (h - gh) / 2 + 6, gw, gh);

            gauge(g, &ga, z->vu, "VU");
            ga = box(a->x2 - 8 - side + (side - gw) / 2, a->y1 + (h - gh) / 2 + 6, gw, gh);
            gauge(g, &ga, z->vu_peak, "PEAK");
        }
    } else {
        int32_t side = (h - 2 * radius) / 2 - 22;

        if (side >= 90) {
            int32_t gh = side;
            int32_t gw = gh * 135 / 100 < w - 24 ? gh * 135 / 100 : w - 24;
            lv_area_t ga = box(a->x1 + (w - gw) / 2, a->y1 + 26, gw, gh);

            gauge(g, &ga, z->vu, "VU");
            ga = box(a->x1 + (w - gw) / 2, a->y2 - 10 - gh, gw, gh);
            gauge(g, &ga, z->vu_peak, "PEAK");
        }
    }
    /* The spectrum as spokes of LEDs, bass at the top, mirrored. */
    arc(g, cx, cy, radius, 0, 360, ring, lcd, 11);
    arc(g, cx, cy, radius, 0, 360, 1, lcd, 30);
    for (i = 0; i < MP3_VIS_BANDS; i++) {
        float v = z->bands[i];
        float ang = -PI_F / 2.0f + ((float)i + 0.5f) / (float)MP3_VIS_BANDS * PI_F;
        int32_t len = (int32_t)lrintf(v * (float)ring / (float)seg) * seg;
        int32_t sw = (int32_t)(PI_F * (float)(r0 + ring / 2) / (float)MP3_VIS_BANDS * 0.7f);
        int sgn;

        if (sw < 2) {
            sw = 2;
        }
        for (sgn = -1; sgn <= 1; sgn += 2) {
            float ux = cosf(ang) * (float)sgn;
            float uy = sinf(ang);
            int32_t a0 = 0;
            static const enum pos_amp_ink ink[3] = { POS_AMP_SPEC_LOW, POS_AMP_SPEC_MID, POS_AMP_SPEC_TOP };
            int32_t cut[4];

            cut[0] = 0;
            cut[1] = ring / 2;
            cut[2] = ring * 3 / 4;
            cut[3] = ring;
            for (k = 0; k < 3 && len > cut[k]; k++) {
                int32_t a1 = len < cut[k + 1] ? len : cut[k + 1];

                a0 = cut[k];
                line(g, (float)cx + ux * (float)(r0 + a0), (float)cy + uy * (float)(r0 + a0),
                     (float)cx + ux * (float)(r0 + a1), (float)cy + uy * (float)(r0 + a1), INK(g, ink[k]), sw,
                     LV_OPA_COVER, false);
            }
            if (z->peaks[i] > 0.03f) {
                float pk = (float)r0 + z->peaks[i] * (float)ring;

                line(g, (float)cx + ux * (pk - 1.5f), (float)cy + uy * (pk - 1.5f), (float)cx + ux * (pk + 1.5f),
                     (float)cy + uy * (pk + 1.5f), INK(g, POS_AMP_PEAK), sw, 204, false);
            }
        }
    }
    for (k = r0 + seg; k < radius - 1; k += seg) {
        arc(g, cx, cy, k, 0, 360, 1, INK(g, POS_AMP_GLASS), LV_OPA_COVER);
    }
    /* The waveform, bent into a ring round the eye. */
    for (i = 0; i <= MP3_VIS_SCOPE / 2; i++) {
        int n = MP3_VIS_SCOPE / 2;
        int idx = (i % n) * 2;
        float taper = sinf(PI_F * (float)(i % n) / (float)n) * 3.0f;
        float rr = (float)r0 * 0.86f + z->wave[idx] * (float)r0 * 0.11f * (taper > 1.0f ? 1.0f : taper);
        float ang = 2.0f * PI_F * (float)i / (float)n - PI_F / 2.0f;
        float x = (float)cx + cosf(ang) * rr;
        float y = (float)cy + sinf(ang) * rr;

        if (i > 0) {
            line(g, px, py, x, y, trace, 6, 51, true);
            line(g, px, py, x, y, trace, 2, 242, true);
        }
        px = x;
        py = y;
    }
    /* The magic eye: a phosphor disc whose two shadows close as it gets
     * louder. */
    re = (int32_t)((float)r0 * 0.7f * (1.0f + z->beat * 0.035f));
    disc(g, cx, cy, re * 112 / 100, lcd, (lv_opa_t)(26.0f * glow));
    disc(g, cx, cy, re, lv_color_mix(lcd, INK(g, POS_AMP_BLACK), (lv_opa_t)(60.0f + 150.0f * glow)), LV_OPA_COVER);
    disc(g, cx, cy, re * 55 / 100, lv_color_mix(lcd, INK(g, POS_AMP_BLACK), (lv_opa_t)(40.0f + 90.0f * glow)), 150);
    sweep = 6 + (int32_t)((1.0f - z->vu) * 96.0f);
    arc(g, cx, cy, re, 180 - sweep / 2, 180 + sweep / 2, re, shadow, 235);
    sweep = 6 + (int32_t)((1.0f - z->vu_peak) * 96.0f);
    arc(g, cx, cy, re, 360 - sweep / 2, 360 + sweep / 2, re, shadow, 235);
    arc(g, cx, cy, re, 0, 360, 2, INK(g, POS_AMP_BLACK), 180);
    cap = re * 3 / 10;
    disc(g, cx, cy, cap, INK(g, POS_AMP_FRAME_LO), LV_OPA_COVER);
    disc(g, cx - cap / 3, cy - cap / 3, cap / 5 > 1 ? cap / 5 : 1, INK(g, POS_AMP_WHITE), 90);
    arc(g, cx, cy, cap, 0, 360, 1, lcd, (lv_opa_t)(76.0f * glow));
    arc(g, cx, cy, re * 82 / 100, 200, 270, 3, INK(g, POS_AMP_WHITE), 26);
}

/* D: two meters, and the level as a row of LEDs under them. */
static void vis_meters(struct amp_gfx *g, const lv_area_t *a, const struct mp3_viz *z)
{
    int32_t w = lv_area_get_width(a);
    int32_t h = lv_area_get_height(a);
    lv_area_t r;
    int32_t n = 24;
    int32_t i;

    if (w >= h) {
        int32_t gh = h - 26 - 44;
        int32_t gw = (w - 60) / 2;
        int32_t bar_w;
        int32_t lit;
        int32_t pk;

        if (gw > gh * 150 / 100) {
            gw = gh * 150 / 100;
        }
        if (gh > gw * 74 / 100) {
            gh = gw * 74 / 100;
        }
        r = box(a->x1 + w / 2 - gw - 12, a->y1 + 28 + (h - 26 - 44 - gh) / 2, gw, gh);
        gauge(g, &r, z->vu, "VU");
        r = box(a->x1 + w / 2 + 12, r.y1, gw, gh);
        gauge(g, &r, z->vu_peak, "PEAK");
        bar_w = (2 * gw + 24 - (n - 1) * 3) / n;
        lit = (int32_t)lrintf(z->vu * (float)n);
        pk = (int32_t)lrintf(z->vu_peak * (float)n);
        for (i = 0; i < n; i++) {
            enum pos_amp_ink ink = i >= n * 9 / 10 ? POS_AMP_SPEC_TOP : i >= n * 3 / 4 ? POS_AMP_SPEC_HOT
                                                                                       : POS_AMP_SPEC_LOW;

            r = box(a->x1 + w / 2 - gw - 12 + i * (bar_w + 3), a->y2 - 30, bar_w, 16);
            fill(g, &r, INK(g, i == pk - 1 && pk > lit ? POS_AMP_PEAK : ink), 1,
                 i < lit || (i == pk - 1 && pk > lit) ? LV_OPA_COVER : 26);
        }
    } else {
        int32_t gw = w - 40;
        int32_t gh = (h - 26 - 40) / 2;

        if (gh > gw * 74 / 100) {
            gh = gw * 74 / 100;
        }
        r = box(a->x1 + 20, a->y1 + 30 + ((h - 26 - 40) / 2 - gh) / 2, gw, gh);
        gauge(g, &r, z->vu, "VU");
        r = box(a->x1 + 20, a->y1 + 30 + (h - 26 - 40) / 2 + 20 + ((h - 26 - 40) / 2 - gh) / 2, gw, gh);
        gauge(g, &r, z->vu_peak, "PEAK");
    }
}

/* ---- the field ------------------------------------------------------------- */

static void field_palette(struct amp_field_view *fv)
{
    /* Five anchors from black to white through the skin's own colours. */
    enum pos_amp_ink a1 = POS_AMP_SPEC_BASE;
    enum pos_amp_ink a2 = POS_AMP_LCD;
    enum pos_amp_ink a3 = POS_AMP_TRACE;
    lv_color_t stops[5];
    int i;

    if (fv->mode == AMP_VIS_TUNNEL) {
        a1 = POS_AMP_GAUGE_RED;
        a2 = POS_AMP_ACCENT;
        a3 = POS_AMP_GAUGE_TOP;
    } else if (fv->mode == AMP_VIS_KALEIDO) {
        a1 = POS_AMP_SPEC_LOW;
        a2 = POS_AMP_SPEC_MID;
        a3 = POS_AMP_SPEC_TOP;
    }
    stops[0] = pos_amp_ink(fv->skin, POS_AMP_BLACK);
    stops[1] = lv_color_mix(pos_amp_ink(fv->skin, a1), stops[0], 150);
    stops[2] = pos_amp_ink(fv->skin, a2);
    stops[3] = pos_amp_ink(fv->skin, a3);
    stops[4] = pos_amp_ink(fv->skin, POS_AMP_WHITE);
    for (i = 0; i < 256; i++) {
        int k = i / 64 > 3 ? 3 : i / 64;
        int t = (i - k * 64) * 4;

        fv->lut[i] = lv_color_to_u16(lv_color_mix(stops[k + 1], stops[k], (lv_opa_t)(t > 255 ? 255 : t)));
    }
}

void amp_field_free(struct amp_field_view *fv)
{
    mp3_field_free(&fv->field);
    free(fv->px);
    memset(fv, 0, sizeof(*fv));
}

void amp_field_step(struct amp_field_view *fv, const lv_area_t *a, enum amp_vis_mode mode, enum pos_amp_skin skin,
                    const struct mp3_viz *z, float dt, int scale)
{
    int w;
    int h;
    int x;
    int y;
    const uint8_t *src;

    if (mode < AMP_VIS_NEBULA) {
        if (fv->ready) {
            amp_field_free(fv);
        }
        return;
    }
    w = (lv_area_get_width(a) + scale - 1) / scale;
    h = (lv_area_get_height(a) + scale - 1) / scale;
    if (!fv->ready || fv->field.w != w || fv->field.h != h || fv->mode != mode) {
        amp_field_free(fv);
        if (mp3_field_init(&fv->field, w, h, (enum mp3_field_kind)(mode - AMP_VIS_NEBULA)) != 0) {
            return;
        }
        fv->px = malloc((size_t)w * (size_t)h * 2);
        if (!fv->px) {
            amp_field_free(fv);
            return;
        }
        fv->img.header.magic = LV_IMAGE_HEADER_MAGIC;
        fv->img.header.cf = LV_COLOR_FORMAT_RGB565;
        fv->img.header.w = (uint32_t)w;
        fv->img.header.h = (uint32_t)h;
        fv->img.header.stride = (uint32_t)w * 2;
        fv->img.data = (const uint8_t *)fv->px;
        fv->img.data_size = (uint32_t)w * (uint32_t)h * 2;
        fv->scale = scale;
        fv->mode = mode;
        fv->skin = skin;
        fv->display_mode = pos_theme_current_mode();
        fv->ready = 1;
        field_palette(fv);
    }
    if (fv->skin != skin || fv->display_mode != pos_theme_current_mode()) {
        fv->skin = skin;
        fv->display_mode = pos_theme_current_mode();
        field_palette(fv);
    }
    mp3_field_step(&fv->field, z, dt);
    src = fv->field.cur;
    if (mode == AMP_VIS_KALEIDO) {
        /* One quarter, mirrored four ways. */
        for (y = 0; y < h; y++) {
            int sy = y < h / 2 ? y : h - 1 - y;

            for (x = 0; x < w; x++) {
                int sx = x < w / 2 ? x : w - 1 - x;

                fv->px[y * w + x] = fv->lut[src[sy * w + sx]];
            }
        }
    } else {
        int n = w * h;

        for (x = 0; x < n; x++) {
            fv->px[x] = fv->lut[src[x]];
        }
    }
}

static void vis_field(struct amp_gfx *g, const lv_area_t *a, struct amp_field_view *fv)
{
    lv_draw_image_dsc_t d;
    lv_area_t r;
    lv_area_t saved;

    if (!fv || !fv->ready) {
        return;
    }
    lv_draw_image_dsc_init(&d);
    d.src = &fv->img;
    d.scale_x = 256 * fv->scale;
    d.scale_y = 256 * fv->scale;
    d.pivot.x = 0;
    d.pivot.y = 0;
    d.antialias = 0;
    r = box(a->x1, a->y1, fv->field.w, fv->field.h);
    saved = clip_to(g, a);
    lv_draw_image(g->layer, &d, &r);
    g->layer->_clip_area = saved;
}

void amp_draw_vis(struct amp_gfx *g, const lv_area_t *a, enum amp_vis_mode mode, const struct mp3_viz *z,
                  struct amp_field_view *fv, uint32_t t_ms, bool label)
{
    switch (mode) {
    case AMP_VIS_SCOPE:
        vis_scope(g, a, z);
        break;
    case AMP_VIS_IRIS:
        vis_iris(g, a, z, t_ms);
        break;
    case AMP_VIS_METERS:
        vis_meters(g, a, z);
        break;
    case AMP_VIS_NEBULA:
    case AMP_VIS_TUNNEL:
    case AMP_VIS_KALEIDO:
        vis_field(g, a, fv);
        break;
    default:
        vis_spectrum(g, a, z);
        break;
    }
    if (label) {
        vis_label(g, a, amp_vis_name(mode));
    }
}
