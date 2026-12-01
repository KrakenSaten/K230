/*
 * TRAFFIC's observed path, drawn over MAP. See rift_scope_view.h; what a
 * path can be said to be is rift_scope.h's, and this file only draws it:
 * a line between adjacent hops that each resolved to one located node, a
 * ring round each such hop, and - for a moment, for a path newly heard -
 * a dot that rides the lines once.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_scope_view.h"

#include "pos_styles.h"
#include "rift_scope.h"

#include <math.h>

#define LINE_W 4
#define HOP_RING_PX 25
#define PULSE_PX 12
/* A projected point further out than this is not handed to the rasteriser. */
#define FAR_PX 30000

static void line_w(lv_layer_t *layer, double x1, double y1, double x2, double y2, lv_color_t c, int32_t width)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = width;
    d.opa = LV_OPA_COVER;
    d.round_start = 1;
    d.round_end = 1;
    d.p1.x = (lv_value_precise_t)x1;
    d.p1.y = (lv_value_precise_t)y1;
    d.p2.x = (lv_value_precise_t)x2;
    d.p2.y = (lv_value_precise_t)y2;
    lv_draw_line(layer, &d);
}

static void line(lv_layer_t *layer, double x1, double y1, double x2, double y2, lv_color_t c)
{
    line_w(layer, x1, y1, x2, y2, c, LINE_W);
}

static void ring(lv_layer_t *layer, int32_t cx, int32_t cy, lv_color_t c)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { cx - HOP_RING_PX / 2, cy - HOP_RING_PX / 2, cx + HOP_RING_PX / 2,
                    cy + HOP_RING_PX / 2 };

    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_TRANSP;
    d.border_width = 3;
    d.border_color = c;
    d.border_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &d, &a);
}

/* The pulse: a dot `at` thousandths of the way along the lines drawn, of
 * n segments x1,y1 - x2,y2. It rides the lines and nothing else: where the
 * path has a gap, so has its way. */
static void pulse_dot(lv_layer_t *layer, const double *seg, int n, int at)
{
    lv_draw_rect_dsc_t d;
    double total = 0;
    double want;
    lv_area_t a;
    int i;

    for (i = 0; i < n; i++) {
        total += hypot(seg[4 * i + 2] - seg[4 * i], seg[4 * i + 3] - seg[4 * i + 1]);
    }
    if (n <= 0 || total < 1 || at < 0) {
        return;
    }
    want = total * (at > 1000 ? 1000 : at) / 1000.0;
    for (i = 0; i < n; i++) {
        double len = hypot(seg[4 * i + 2] - seg[4 * i], seg[4 * i + 3] - seg[4 * i + 1]);

        if (want <= len || i == n - 1) {
            double t = len > 0 ? (want > len ? 1.0 : want / len) : 0;
            int32_t x = (int32_t)(seg[4 * i] + (seg[4 * i + 2] - seg[4 * i]) * t);
            int32_t y = (int32_t)(seg[4 * i + 1] + (seg[4 * i + 3] - seg[4 * i + 1]) * t);

            lv_draw_rect_dsc_init(&d);
            d.radius = LV_RADIUS_CIRCLE;
            d.bg_opa = LV_OPA_COVER;
            d.bg_color = pos_theme_color(POS_COLOR_TEXT_PRIMARY);
            d.border_width = 2;
            d.border_color = pos_theme_color(POS_COLOR_RADIO_RX);
            d.border_opa = LV_OPA_COVER;
            a.x1 = x - PULSE_PX / 2;
            a.y1 = y - PULSE_PX / 2;
            a.x2 = x + PULSE_PX / 2;
            a.y2 = y + PULSE_PX / 2;
            lv_draw_rect(layer, &d, &a);
            return;
        }
        want -= len;
    }
}

void rift_scope_draw(const struct rift_app *app, const struct rift_rx_entry *p, lv_layer_t *layer,
                     const lv_area_t *ar, const struct rift_map_view *view, int pulse, int *segments, int *hops)
{
    double seg[4 * RIFT_RXLOG_PATH_MAX];
    const struct rift_model *m = &app->model;
    lv_color_t ink;
    int path[RIFT_RXLOG_PATH_MAX];
    int n;
    int i;

    *segments = 0;
    *hops = 0;
    n = rift_scope_path(m, p, path);
    ink = pos_theme_color(POS_COLOR_RADIO_RX);
    /* Adjacent hops, each resolved to one located node: never across an
     * unknown, ambiguous or unlocated hop, and never to this device or to
     * the sender, whose places the path does not give. */
    for (i = 1; i < n; i++) {
        const struct rift_node *a;
        const struct rift_node *b;
        double x1;
        double y1;
        double x2;
        double y2;

        if (path[i - 1] < 0 || path[i] < 0) {
            continue;
        }
        a = &m->nodes[path[i - 1]];
        b = &m->nodes[path[i]];
        if (!a->have_location || !b->have_location) {
            continue;
        }
        rift_map_project(view, a->lat, a->lon, &x1, &y1);
        rift_map_project(view, b->lat, b->lon, &x2, &y2);
        if (fabs(x1) > FAR_PX || fabs(y1) > FAR_PX || fabs(x2) > FAR_PX || fabs(y2) > FAR_PX) {
            continue;
        }
        /* A casing of the surface under the line, so it reads on any map. */
        line_w(layer, ar->x1 + x1, ar->y1 + y1, ar->x1 + x2, ar->y1 + y2, pos_theme_color(POS_COLOR_SURFACE),
               LINE_W + 4);
        line(layer, ar->x1 + x1, ar->y1 + y1, ar->x1 + x2, ar->y1 + y2, ink);
        seg[4 * *segments] = ar->x1 + x1;
        seg[4 * *segments + 1] = ar->y1 + y1;
        seg[4 * *segments + 2] = ar->x1 + x2;
        seg[4 * *segments + 3] = ar->y1 + y2;
        (*segments)++;
    }
    for (i = 0; i < n; i++) {
        const struct rift_node *a;
        double x;
        double y;

        if (path[i] < 0 || !m->nodes[path[i]].have_location) {
            continue;
        }
        a = &m->nodes[path[i]];
        rift_map_project(view, a->lat, a->lon, &x, &y);
        if (x < -HOP_RING_PX || y < -HOP_RING_PX || x > view->w + HOP_RING_PX ||
            y > view->h + HOP_RING_PX) {
            continue;
        }
        ring(layer, ar->x1 + (int32_t)x, ar->y1 + (int32_t)y, ink);
        (*hops)++;
    }
    pulse_dot(layer, seg, *segments, pulse);
}
