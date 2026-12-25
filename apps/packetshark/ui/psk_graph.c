/*
 * PacketShark's traffic graph. See psk_graph.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_graph.h"

#include "pos_styles.h"

#include <stdlib.h>
#include <string.h>

#define HELD_MARK_W 3
#define HELD_MARK_H 2
#define OUTLINE 2
#define HATCH 4        /* a hatched second: every other HATCH / 2 px */
#define GLOW 4         /* the newest second's glow, each side of it */
#define DIAMOND 3      /* the finding's diamond: its half height */
#define TOP_ROOM 12    /* wide: over the ladder's top, for the diamonds */

struct graph_state {
    struct psk_graph_window w;
    int have;
    int64_t selected; /* absolute second, -1 none */
    bool wide;
    bool live;        /* the newest second is still arriving */
};

void psk_graph_rect(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, lv_color_t color)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a;

    if (x2 < x1 || y2 < y1) {
        return;
    }
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = 0;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.bg_color = color;
    a.x1 = x1;
    a.y1 = y1;
    a.x2 = x2;
    a.y2 = y2;
    lv_draw_rect(layer, &dsc, &a);
}

lv_color_t psk_graph_class_color(unsigned cls)
{
    int hue = psk_class_hue(cls);

    return hue < 0 ? pos_theme_color(POS_COLOR_TEXT_SECONDARY) : pos_identity_hue((unsigned)hue);
}

/* A column's height shared between the classes in it, in proportion, every
 * class present getting at least one pixel taken from the largest
 * (rift_graph.c's split, DS §59.5). */
void psk_graph_split(const uint64_t count[PPC_CLASS_COUNT], int32_t h, int32_t px[PPC_CLASS_COUNT])
{
    uint64_t total = 0;
    int32_t given = 0;
    int biggest = 0;
    int c;

    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        total += count[c];
        if (count[c] > count[biggest]) {
            biggest = c;
        }
    }
    for (c = 0; c < PPC_CLASS_COUNT; c++) {
        px[c] = 0;
        if (total == 0 || count[c] == 0) {
            continue;
        }
        px[c] = (int32_t)(((uint64_t)h * count[c] + total / 2) / total);
        if (px[c] < 1) {
            px[c] = 1;
        }
        given += px[c];
    }
    px[biggest] += h - given;
    if (px[biggest] < 1 && count[biggest] > 0) {
        px[biggest] = 1;
    }
}

int32_t psk_graph_y_of(bool wide, uint64_t n)
{
    int32_t h = psk_graph_height_of(n);

    return wide ? (h * PSK_GRAPH_WIDE_BAND + PSK_GRAPH_BAND / 2) / PSK_GRAPH_BAND : h;
}

static int32_t col_w(const struct graph_state *s)
{
    return s->wide ? PSK_GRAPH_WIDE_COL_W : PSK_GRAPH_COL_W;
}

static int32_t col_gap(const struct graph_state *s)
{
    return s->wide ? PSK_GRAPH_WIDE_COL_GAP : PSK_GRAPH_COL_GAP;
}

/* Lines across a second: some of it, or all, is not in the capture. */
static void hatch(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, lv_color_t color)
{
    int32_t y;

    for (y = y2; y - HATCH / 2 + 1 >= y1; y -= HATCH) {
        psk_graph_rect(layer, x1, y - HATCH / 2 + 1, x2, y, color);
    }
}

static void diamond(lv_layer_t *layer, int32_t cx, int32_t cy, lv_color_t color)
{
    int32_t d;

    for (d = -DIAMOND; d <= DIAMOND; d++) {
        int32_t half = DIAMOND - (d < 0 ? -d : d);

        psk_graph_rect(layer, cx - half, cy + d, cx + half, cy + d, color);
    }
}

/* The newest second's glow: two soft boxes under it, stronger with the rate.
 * Redrawn with the graph, once a second: nothing is animated. */
static void glow(lv_layer_t *layer, int32_t x, int32_t base, int32_t h, int32_t w)
{
    int i;

    for (i = 1; i <= 2; i++) {
        lv_draw_rect_dsc_t dsc;
        lv_area_t a;
        int32_t out = GLOW * i / 2;

        lv_draw_rect_dsc_init(&dsc);
        dsc.radius = 0;
        dsc.bg_color = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
        dsc.bg_opa = (lv_opa_t)(LV_OPA_20 + (LV_OPA_40 - LV_OPA_20) * h / PSK_GRAPH_WIDE_BAND);
        a.x1 = x - out;
        a.x2 = x + w - 1 + out;
        a.y1 = base - h - out;
        a.y2 = base;
        lv_draw_rect(layer, &dsc, &a);
    }
}

static int64_t column_second(const struct graph_state *s, int i)
{
    return s->w.newest - (PSK_GRAPH_SECONDS - 1) + i;
}

static void graph_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct graph_state *s = lv_obj_get_user_data(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    int32_t base;
    int32_t x;
    int32_t sel_x = -1;
    int32_t sel_h = 0;
    int k;
    int i;

    if (!s || !layer) {
        return;
    }
    lv_obj_get_coords(obj, &area);
    base = area.y2;
    /* The ladder's rules at 10, 100, 1k and 10k, under the columns. */
    for (k = 1; k <= 4; k++) {
        static const uint64_t decade[] = { 1, 10, 100, 1000, 10000 };
        int32_t y = base - psk_graph_y_of(s->wide, decade[k]);

        psk_graph_rect(layer, area.x1, y, area.x1 + (s->wide ? PSK_GRAPH_WIDE_W : PSK_GRAPH_W) - 1, y, pos_theme_color(POS_COLOR_SURFACE_RAISED));
    }
    if (!s->have) {
        return;
    }
    x = area.x1;
    for (i = 0; i < PSK_GRAPH_SECONDS; i++, x += col_w(s) + col_gap(s)) {
        uint64_t cls[PPC_CLASS_COUNT];
        int32_t px[PPC_CLASS_COUNT];
        uint64_t total = 0;
        int32_t top = base - 1;
        int32_t h;
        int c;

        if (!s->w.watched[i]) {
            continue;
        }
        /* A baseline tick under every watched second: a quiet second was
         * watched, not missed (DS §59.5). */
        psk_graph_rect(layer, x, base, x + col_w(s) - 1, base, pos_theme_color(POS_COLOR_LINE));
        for (c = 0; c < PPC_CLASS_COUNT; c++) {
            cls[c] = s->w.cls[i][c];
            total += cls[c];
        }
        h = psk_graph_y_of(s->wide, total);
        if (s->wide && s->live && i == PSK_GRAPH_SECONDS - 1 && h > 0) {
            glow(layer, x, base, h, col_w(s));
        }
        if (h > 0) {
            psk_graph_split(cls, h, px);
            for (c = 0; c < PPC_CLASS_COUNT; c++) {
                if (px[c] <= 0) {
                    continue;
                }
                psk_graph_rect(layer, x, top - px[c] + 1, x + col_w(s) - 1, top, psk_graph_class_color((unsigned)c));
                top -= px[c];
            }
        } else if (s->w.held[i] > 0) {
            /* Held (HOLD, SAVING): counted, not stored. */
            psk_graph_rect(layer, x + 1, base - 1 - HELD_MARK_H, x + HELD_MARK_W, base - 2,
                 pos_theme_color(POS_COLOR_TEXT_MUTED));
        }
        if (s->wide) {
            if (s->w.held[i] > 0) {
                /* what passed on HOLD, as high as it would have stood */
                int32_t hh = psk_graph_y_of(true, total + s->w.held[i]);

                hatch(layer, x, base - hh, x + col_w(s) - 1, base - 1 - h, pos_theme_color(POS_COLOR_TEXT_MUTED));
                h = hh > h ? hh : h;
            }
            if (s->w.lost[i] > 0) {
                hatch(layer, x, base - (h > 12 ? h : 12), x + col_w(s) - 1, base - 1, pos_theme_color(POS_COLOR_STATUS_WARN));
            }
            if (s->w.found[i] > 0) {
                int32_t cy = base - h - 3 - DIAMOND;

                diamond(layer, x + col_w(s) / 2, cy < area.y1 + DIAMOND ? area.y1 + DIAMOND : cy,
                        pos_theme_color(POS_COLOR_STATUS_WARN));
            }
        }
        if (column_second(s, i) == s->selected) {
            sel_x = x;
            sel_h = h > 4 ? h : 4;
        }
    }
    /* The selection last, over its neighbours: a 2 px focus outline. */
    if (sel_x >= 0) {
        lv_draw_rect_dsc_t dsc;
        lv_area_t a;

        lv_draw_rect_dsc_init(&dsc);
        dsc.bg_opa = LV_OPA_TRANSP;
        dsc.border_opa = LV_OPA_COVER;
        dsc.border_width = OUTLINE;
        dsc.border_color = pos_theme_color(POS_COLOR_FOCUS);
        dsc.radius = 0;
        a.x1 = sel_x - OUTLINE - 1;
        a.x2 = sel_x + col_w(s) + OUTLINE;
        a.y1 = base - sel_h - OUTLINE - 2;
        a.y2 = base;
        if (a.y1 < area.y1) {
            a.y1 = area.y1;
        }
        lv_draw_rect(layer, &dsc, &a);
    }
}

static void graph_delete(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);

    free(lv_obj_get_user_data(obj));
    lv_obj_set_user_data(obj, NULL);
}

lv_obj_t *psk_graph_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    struct graph_state *s = calloc(1, sizeof(*s));

    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, PSK_GRAPH_W, PSK_GRAPH_H);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    if (s) {
        s->selected = -1;
        s->w.newest = -1;
    }
    lv_obj_set_user_data(obj, s);
    lv_obj_add_event_cb(obj, graph_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, graph_delete, LV_EVENT_DELETE, NULL);
    /* Colours are read while drawing: a theme or display-mode change must
     * invalidate this object itself (pos_styles.h). */
    pos_theme_watch(obj);
    return obj;
}

void psk_graph_wide(lv_obj_t *graph, bool wide)
{
    struct graph_state *s = graph ? lv_obj_get_user_data(graph) : NULL;

    if (s) {
        s->wide = wide;
        lv_obj_set_size(graph, wide ? PSK_GRAPH_WIDE_W : PSK_GRAPH_W,
                        wide ? PSK_GRAPH_WIDE_BAND + 1 + TOP_ROOM : PSK_GRAPH_H);
        lv_obj_invalidate(graph);
    }
}

void psk_graph_live(lv_obj_t *graph, bool live)
{
    struct graph_state *s = graph ? lv_obj_get_user_data(graph) : NULL;

    if (s && s->live != live) {
        s->live = live;
        lv_obj_invalidate(graph);
    }
}

static void drop_stale(struct graph_state *s)
{
    if (s->selected >= 0 && (s->selected > s->w.newest || s->w.newest - s->selected >= PSK_GRAPH_SECONDS)) {
        s->selected = -1;
    }
}

void psk_graph_set(lv_obj_t *graph, const struct psk_graph_window *w)
{
    struct graph_state *s = graph ? lv_obj_get_user_data(graph) : NULL;

    if (!s || (s->have && memcmp(&s->w, w, sizeof(*w)) == 0)) {
        return;
    }
    s->w = *w;
    s->have = 1;
    drop_stale(s);
    lv_obj_invalidate(graph);
}

int64_t psk_graph_tap(lv_obj_t *graph, int32_t x)
{
    struct graph_state *s = graph ? lv_obj_get_user_data(graph) : NULL;
    lv_area_t area;
    int32_t col;
    int64_t sec;

    if (!s || s->w.newest < 0) {
        return -1;
    }
    lv_obj_get_coords(graph, &area);
    /* The nearest column: the whole band is the target (DS §59.5). */
    col = (x - area.x1 + col_gap(s) / 2) / (col_w(s) + col_gap(s));
    if (col < 0) {
        col = 0;
    }
    if (col >= PSK_GRAPH_SECONDS) {
        col = PSK_GRAPH_SECONDS - 1;
    }
    sec = column_second(s, col);
    if (sec < 0 || !s->w.watched[col]) {
        return s->selected;
    }
    s->selected = sec == s->selected ? -1 : sec;
    lv_obj_invalidate(graph);
    return s->selected;
}

int64_t psk_graph_selected(lv_obj_t *graph)
{
    struct graph_state *s = graph ? lv_obj_get_user_data(graph) : NULL;

    return s ? s->selected : -1;
}

void psk_graph_clear(lv_obj_t *graph)
{
    struct graph_state *s = graph ? lv_obj_get_user_data(graph) : NULL;

    if (s && s->selected >= 0) {
        s->selected = -1;
        lv_obj_invalidate(graph);
    }
}
