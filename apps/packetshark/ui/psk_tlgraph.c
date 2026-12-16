/*
 * PacketShark's timeline chart (RECORDER, docs/apps/packetshark/RECORDER.md
 * §6; DS §59.17): a recording's columns - ten seconds to twelve minutes each
 * - as LIVE's traffic graph draws its seconds: stacked by protocol in its
 * identity hue (DS §59.2), on a fixed logarithmic ladder that is never
 * rescaled, here of bits a second.
 *
 * Top to bottom: the marks and the events, the traffic with the busiest
 * second of each column as a tick over it, where frames were not stored or
 * not written, and what is kept. Each thing has a shape of its own, so it
 * reads without its colour: a mark points down and a warning up, an event is
 * a stroke; kept is a full band, partly kept half of one, summary only a
 * line, and where nothing was recorded nothing is drawn, the baseline
 * included. The legend under it says each in words, as the stretch a finger
 * chose does.
 *
 * One object and one LV_EVENT_DRAW_MAIN callback, the pattern of
 * ui/psk_graph.c: at most some 120 x 14 rectangles, redrawn only when the
 * columns or the chosen stretch change, and on a theme or display-mode
 * change. Its state lives in the object's user data and is freed with it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"
#include "psk_graph.h"

#include "pos_styles.h"

#include <stdlib.h>
#include <string.h>

#define MARK_H 9    /* a mark's triangle, and an event's under it */
#define EVT_H 9
#define GAP 4
#define LOSS_H 4
#define KEEP_H 12
#define KEEP_HALF 6
#define KEEP_LINE 2
#define OUTLINE 2
#define GRIP_H 6    /* the cursor's head, over the lanes */

struct tl_state {
    struct psk_hist h;
    bool have;
    int32_t col_w;
    int32_t band;
    uint32_t now;     /* where a running one is being counted; PSK_REC_NO_NOW ended */
    uint32_t from_ms; /* the stretch chosen; from == to none */
    uint32_t to_ms;
};

int32_t psk_tlgraph_height(int32_t band)
{
    return GRIP_H + MARK_H + EVT_H + GAP + band + 1 + GAP + LOSS_H + GAP + KEEP_H;
}

/* Where a rate's rule is, from the chart's top. */
int32_t psk_tlgraph_rule_y(int32_t band, uint64_t bps)
{
    return GRIP_H + MARK_H + EVT_H + GAP + band - psk_rec_height(bps, band);
}

static void triangle(lv_layer_t *layer, int32_t cx, int32_t y, int32_t half, int32_t h, bool down, lv_color_t color)
{
    lv_draw_triangle_dsc_t d;

    lv_draw_triangle_dsc_init(&d);
    d.p[0].x = cx - half;
    d.p[0].y = down ? y : y + h;
    d.p[1].x = cx + half;
    d.p[1].y = down ? y : y + h;
    d.p[2].x = cx;
    d.p[2].y = down ? y + h : y;
    d.color = color;
    d.opa = LV_OPA_COVER;
    lv_draw_triangle(layer, &d);
}

/* What is kept of a column: a full band, half of one, a line. */
static void keep(lv_layer_t *layer, int32_t x1, int32_t x2, int32_t y, unsigned state)
{
    switch (state) {
    case PPC_HS_KEPT:
        psk_graph_rect(layer, x1, y, x2, y + KEEP_H - 1, pos_theme_color(POS_COLOR_ACCENT_PRIMARY));
        break;
    case PPC_HS_PARTLY:
        psk_graph_rect(layer, x1, y + KEEP_H - KEEP_HALF, x2, y + KEEP_H - 1, pos_theme_color(POS_COLOR_ACCENT_PRIMARY));
        break;
    case PPC_HS_SUMMARY:
        psk_graph_rect(layer, x1, y + KEEP_H - KEEP_LINE, x2, y + KEEP_H - 1, pos_theme_color(POS_COLOR_TEXT_SECONDARY));
        break;
    default:
        break; /* nothing was recorded: nothing is drawn */
    }
}

/* Now: a dashed line where the recording is being counted, so ten seconds
 * that have no figures yet are not read as silence. */
static void now_line(lv_layer_t *layer, int32_t x, int32_t y1, int32_t y2)
{
    int32_t y;

    for (y = y2; y >= y1; y -= 6) {
        psk_graph_rect(layer, x, y - 2 < y1 ? y1 : y - 2, x + 1, y, pos_theme_color(POS_COLOR_TEXT_SECONDARY));
    }
}

static int32_t x_of(const struct tl_state *s, uint32_t ms)
{
    uint32_t w = s->h.head.cols ? (s->h.head.to_ms - s->h.head.from_ms) / s->h.head.cols : 0;

    if (w == 0 || ms <= s->h.head.from_ms) {
        return 0;
    }
    if (ms >= s->h.head.to_ms) {
        return (int32_t)s->h.head.cols * s->col_w;
    }
    return (int32_t)(((uint64_t)(ms - s->h.head.from_ms) * (uint64_t)s->col_w + w / 2u) / w);
}

/* The columns a chosen stretch is drawn over: whole ones, also where it ends
 * with the recording inside the last of them. */
static int32_t x_end(const struct tl_state *s, uint32_t to_ms)
{
    uint32_t w = s->h.head.cols ? (s->h.head.to_ms - s->h.head.from_ms) / s->h.head.cols : 0;

    if (w && to_ms > s->h.head.from_ms && (to_ms - s->h.head.from_ms) % w) {
        to_ms += w - (to_ms - s->h.head.from_ms) % w;
    }
    return x_of(s, to_ms);
}

static void chart_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct tl_state *s = lv_obj_get_user_data(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    static const uint64_t rules[] = { 10000u, 1000000u, 100000000u };
    lv_area_t area;
    int32_t base;
    int32_t marks;
    int32_t evts;
    int32_t loss;
    int32_t kept;
    int32_t gap;
    int32_t right;
    int32_t sx1 = 0;
    int32_t sx2 = -1;
    uint32_t w;
    uint32_t i;
    size_t k;
    bool on = false; /* the column before this one had a warning */

    if (!s || !layer || s->col_w <= 0) {
        return;
    }
    lv_obj_get_coords(obj, &area);
    marks = area.y1 + GRIP_H;
    evts = marks + MARK_H;
    base = evts + EVT_H + GAP + s->band; /* the baseline, under the band */
    loss = base + 1 + GAP;
    kept = loss + LOSS_H + GAP;
    gap = s->col_w >= 8 ? 2 : s->col_w >= 3 ? 1 : 0;
    right = area.x1 + (s->have ? (int32_t)s->h.head.cols * s->col_w : lv_area_get_width(&area)) - 1;
    /* the chosen stretch first, as a lighter ground under what is drawn */
    if (s->have && s->to_ms > s->from_ms) {
        sx1 = area.x1 + x_of(s, s->from_ms);
        sx2 = area.x1 + x_end(s, s->to_ms) - 1 - gap;
        if (sx2 < sx1 + 2) {
            sx2 = sx1 + 2;
        }
        psk_graph_rect(layer, sx1 - OUTLINE, area.y1, sx2 + OUTLINE, area.y2, pos_theme_color(POS_COLOR_SURFACE_RAISED));
    }
    for (k = 0; k < sizeof(rules) / sizeof(rules[0]); k++) {
        int32_t y = area.y1 + psk_tlgraph_rule_y(s->band, rules[k]);

        psk_graph_rect(layer, area.x1, y, right, y, pos_theme_color(POS_COLOR_SURFACE_RAISED));
    }
    if (!s->have) {
        return;
    }
    w = s->h.head.cols ? (s->h.head.to_ms - s->h.head.from_ms) / s->h.head.cols : 0;
    for (i = 0; w && i < s->h.head.cols && i < PPC_HIST_COLS; i++) {
        const struct ppc_evt_hist_col *c = &s->h.col[i];
        int32_t x1 = area.x1 + (int32_t)i * s->col_w;
        int32_t x2 = x1 + s->col_w - 1 - gap;
        int32_t cx = x1 + (s->col_w - gap) / 2;
        int32_t px[PPC_CLASS_COUNT];
        int32_t h;
        int32_t top = base - 1;
        uint32_t at = s->h.head.from_ms + i * w;
        unsigned cls;

        if (at >= s->h.head.dur_ms) {
            break; /* past its end */
        }
        if (c->state != PPC_HS_NOT_RECORDED || c->frames) {
            psk_graph_rect(layer, x1, base, x2, base, pos_theme_color(POS_COLOR_LINE)); /* watched, quiet or not */
        }
        h = psk_rec_height(psk_rec_col_bps(&s->h, s->now, i), s->band);
        if (h > 0) {
            int32_t peak = psk_rec_height(c->peak_bps, s->band);
            uint64_t by[PPC_CLASS_COUNT];
            uint64_t sum = 0;

            for (cls = 0; cls < PPC_CLASS_COUNT; cls++) {
                by[cls] = c->cls_bytes[cls];
                sum += by[cls];
            }
            if (sum == 0) {
                by[PPC_CLASS_OTHER] = 1; /* bytes of no class it names */
            }
            psk_graph_split(by, h, px);
            for (cls = 0; cls < PPC_CLASS_COUNT; cls++) {
                if (px[cls] > 0) {
                    psk_graph_rect(layer, x1, top - px[cls] + 1, x2, top, psk_graph_class_color(cls));
                    top -= px[cls];
                }
            }
            if (peak > h + 1) {
                /* its busiest second, over its average */
                psk_graph_rect(layer, x1, base - peak, x2, base - peak, pos_theme_color(POS_COLOR_TEXT_SECONDARY));
            }
        }
        if (s->now != PSK_REC_NO_NOW && at + w > s->now) {
            /* over what was counted of it, never on it */
            now_line(layer, cx, base - s->band, h > 0 ? top - 4 : base - 1);
        }
        if (c->lost || c->unwritten) {
            psk_graph_rect(layer, x1, loss, x2, loss + LOSS_H - 1, pos_theme_color(POS_COLOR_STATUS_WARN));
        }
        keep(layer, x1, x2 + gap, kept, c->state); /* one band, not stripes */
        if (c->warns && on) {
            /* it goes on: a line from where it began, not a triangle a column,
             * which says nothing where something is told all night */
            psk_graph_rect(layer, x1 - gap, evts + EVT_H - 4, x2, evts + EVT_H - 3, pos_theme_color(POS_COLOR_STATUS_WARN));
        } else if (c->warns) {
            triangle(layer, LV_CLAMP(area.x1 + 4, cx, area.x2 - 4), evts, 4, EVT_H - 2, false, pos_theme_color(POS_COLOR_STATUS_WARN));
        } else if (c->events > c->marks) {
            psk_graph_rect(layer, cx, evts + 1, cx + 1, evts + EVT_H - 2, pos_theme_color(POS_COLOR_TEXT_SECONDARY));
        }
        on = c->warns > 0;
    }
    /* the marks over everything: the moments a person pointed at */
    for (i = 0; w && i < s->h.head.cols && i < PPC_HIST_COLS; i++) {
        int32_t cx = area.x1 + (int32_t)i * s->col_w + (s->col_w - gap) / 2;

        if (s->h.col[i].marks) {
            psk_graph_rect(layer, cx, marks + MARK_H - 1, cx, base - 1, pos_theme_color(POS_COLOR_ACCENT_PRIMARY));
            triangle(layer, LV_CLAMP(area.x1 + 5, cx, area.x2 - 5), marks, 5, MARK_H - 1, true, pos_theme_color(POS_COLOR_ACCENT_PRIMARY));
        }
    }
    /* the cursor: its outline, and a head a finger finds */
    if (sx2 >= sx1) {
        lv_draw_rect_dsc_t dsc;
        lv_area_t o;
        int32_t mid = (sx1 + sx2) / 2;

        lv_draw_rect_dsc_init(&dsc);
        dsc.bg_opa = LV_OPA_TRANSP;
        dsc.border_opa = LV_OPA_COVER;
        dsc.border_width = OUTLINE;
        dsc.border_color = pos_theme_color(POS_COLOR_FOCUS);
        dsc.radius = 0;
        o.x1 = sx1 - OUTLINE - 1;
        o.x2 = sx2 + OUTLINE + 1;
        o.y1 = area.y1 + GRIP_H - OUTLINE;
        o.y2 = area.y2;
        lv_draw_rect(layer, &dsc, &o);
        psk_graph_rect(layer, mid - 11, area.y1, mid + 11, area.y1 + GRIP_H - 1, pos_theme_color(POS_COLOR_FOCUS));
    }
}

static void chart_delete(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);

    free(lv_obj_get_user_data(obj));
    lv_obj_set_user_data(obj, NULL);
}

/* The cursor at an edge reaches past the columns. */
static void chart_ext(lv_event_t *e)
{
    lv_event_set_ext_draw_size(e, 12);
}

lv_obj_t *psk_tlgraph_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    struct tl_state *s = calloc(1, sizeof(*s));

    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(obj, s);
    lv_obj_add_event_cb(obj, chart_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, chart_delete, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(obj, chart_ext, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(obj);
    pos_theme_watch(obj); /* its colours are read while drawing */
    return obj;
}

void psk_tlgraph_size(lv_obj_t *chart, int32_t col_w, int32_t band)
{
    struct tl_state *s = chart ? lv_obj_get_user_data(chart) : NULL;

    if (s && (s->col_w != col_w || s->band != band)) {
        s->col_w = col_w;
        s->band = band;
        lv_obj_invalidate(chart);
    }
}

void psk_tlgraph_set(lv_obj_t *chart, const struct psk_hist *h, uint32_t now)
{
    struct tl_state *s = chart ? lv_obj_get_user_data(chart) : NULL;

    if (!s || (!h && !s->have) || (h && s->have && s->now == now && memcmp(&s->h, h, sizeof(*h)) == 0)) {
        return;
    }
    s->have = h != NULL;
    s->now = now;
    if (h) {
        s->h = *h;
    }
    lv_obj_invalidate(chart);
}

void psk_tlgraph_select(lv_obj_t *chart, uint32_t from_ms, uint32_t to_ms)
{
    struct tl_state *s = chart ? lv_obj_get_user_data(chart) : NULL;

    if (s && (s->from_ms != from_ms || s->to_ms != to_ms)) {
        s->from_ms = from_ms;
        s->to_ms = to_ms;
        lv_obj_invalidate(chart);
    }
}

uint32_t psk_tlgraph_at(lv_obj_t *chart, int32_t x)
{
    const struct tl_state *s = chart ? lv_obj_get_user_data(chart) : NULL;
    lv_area_t area;
    uint32_t w;
    int32_t col;

    if (!s || !s->have || s->col_w <= 0 || s->h.head.cols == 0) {
        return 0;
    }
    lv_obj_get_coords(chart, &area);
    col = (x - area.x1) / s->col_w;
    col = col < 0 ? 0 : col >= (int32_t)s->h.head.cols ? (int32_t)s->h.head.cols - 1 : col;
    w = (s->h.head.to_ms - s->h.head.from_ms) / s->h.head.cols;
    return s->h.head.from_ms + (uint32_t)col * w + w / 2u;
}

/* ---- the legend's marks ---------------------------------------------------------------------------- */

static void mark_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    unsigned l = (unsigned)(uintptr_t)lv_obj_get_user_data(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    int32_t cx;

    if (!layer) {
        return;
    }
    lv_obj_get_coords(obj, &a);
    cx = (a.x1 + a.x2) / 2;
    switch (l) {
    case PSK_RL_KEPT:
        keep(layer, a.x1, a.x2, a.y1, PPC_HS_KEPT);
        break;
    case PSK_RL_PARTLY:
        keep(layer, a.x1, a.x2, a.y1, PPC_HS_PARTLY);
        break;
    case PSK_RL_SUMMARY:
        keep(layer, a.x1, a.x2, a.y1, PPC_HS_SUMMARY);
        break;
    case PSK_RL_NOT: {
        /* nothing is drawn there: its place, between two ends */
        psk_graph_rect(layer, a.x1, a.y1 + 2, a.x1, a.y2, pos_theme_color(POS_COLOR_LINE));
        psk_graph_rect(layer, a.x2, a.y1 + 2, a.x2, a.y2, pos_theme_color(POS_COLOR_LINE));
        break;
    }
    case PSK_RL_NOW:
        now_line(layer, cx, a.y1 + 1, a.y2);
        break;
    case PSK_RL_PEAK:
        psk_graph_rect(layer, a.x1, a.y1 + 3, a.x2, a.y1 + 3, pos_theme_color(POS_COLOR_TEXT_SECONDARY));
        break;
    case PSK_RL_MARK:
        triangle(layer, cx, a.y1 + 2, 5, MARK_H - 1, true, pos_theme_color(POS_COLOR_ACCENT_PRIMARY));
        break;
    case PSK_RL_WARN:
        /* where one begins, and that it goes on */
        triangle(layer, a.x1 + 4, a.y1 + 2, 4, EVT_H - 2, false, pos_theme_color(POS_COLOR_STATUS_WARN));
        psk_graph_rect(layer, a.x1 + 8, a.y1 + EVT_H - 2, a.x2, a.y1 + EVT_H - 1, pos_theme_color(POS_COLOR_STATUS_WARN));
        break;
    case PSK_RL_EVENT:
        psk_graph_rect(layer, cx, a.y1 + 2, cx + 1, a.y1 + 2 + EVT_H - 3, pos_theme_color(POS_COLOR_TEXT_SECONDARY));
        break;
    default:
        psk_graph_rect(layer, a.x1, a.y1 + 4, a.x2, a.y1 + 4 + LOSS_H - 1, pos_theme_color(POS_COLOR_STATUS_WARN));
        break;
    }
}

lv_obj_t *psk_tlgraph_mark(lv_obj_t *parent, unsigned legend)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, 16, KEEP_H);
    lv_obj_set_user_data(o, (void *)(uintptr_t)legend);
    lv_obj_add_event_cb(o, mark_draw, LV_EVENT_DRAW_MAIN, NULL);
    pos_theme_watch(o);
    return o;
}
