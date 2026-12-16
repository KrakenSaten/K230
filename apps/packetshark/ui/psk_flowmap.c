/*
 * PacketShark FLOWS' drawings (protocol 12, DS §59.15): the TRAFFIC MAP and
 * a flow's last minute each way. Custom-draw objects, as the traffic graph
 * (psk_graph.c): they draw marks only - lines, circles and columns in the
 * protocols' identity hues (DS §59.2: graph marks) and the theme's own
 * colours - and never text: the map's addresses are the view's labels, laid
 * over it with its targets (ui/psk_flowview.c), so the text sizes, the
 * audit and the themes see them as every other label.
 *
 * The map: node 0, this device (or the busiest address), at the centre;
 * the others on an ellipse, the busiest at the top and on clockwise. A
 * circle's radius and a line's width follow their bytes on a log scale
 * (psk_flow_map_scale); a line is coloured by its busiest flow's protocol
 * and dashed to a broadcast or multicast address, whose circle is hollow:
 * many may hear it. The node the list is filtered to has the focus ring.
 * Slots are at least POCKETUI_TOUCH_MIN apart each way, so the node
 * targets laid over them never overlap. On the full screen the slots are
 * two columns (tall) or two rows (wide), each with room for a whole address.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NODE_R_MIN 12
#define NODE_R_MAX 28
#define EDGE_W_MIN 2
#define EDGE_W_MAX 12
/* On the full screen. */
#define FULL_R0 44
#define FULL_R_MIN 16
#define FULL_R_MAX 36
#define FULL_EDGE_MAX 18
#define SLOT_GAP (POCKETUI_TOUCH_MIN + 2) /* least distance between two slots, each way */

struct map_state {
    struct psk_flow_map mp;
    int selected;          /* the node the list is filtered to, -1 none */
    bool have;
    bool full;             /* on the full screen: its own slots, larger marks */
    int32_t label_h;       /* there: the height of the tallest label */
    int32_t w;             /* the size the slots were placed for */
    int32_t h;
    int32_t x[PSK_MAP_NODES];
    int32_t y[PSK_MAP_NODES];
    int32_t r[PSK_MAP_NODES];
};

static lv_color_t class_color(unsigned cls)
{
    int hue = psk_class_hue(cls);

    return hue < 0 ? pos_theme_color(POS_COLOR_TEXT_SECONDARY) : pos_identity_hue((unsigned)hue);
}

/* The slots: the centre, and eight on an ellipse from the top, clockwise.
 * The ellipse keeps a label's half width (80 px) from the sides and room
 * for a label over the highest circle and under the lowest (each node's
 * label is on its outer side, clear of its lines: ui/psk_flowview.c); its
 * vertical radius keeps the diagonal slots a finger's target from the side
 * ones (0.7 of it). */
static void place_full(struct map_state *s, int32_t w, int32_t h)
{
    /* Clockwise from the top, none beside or straight over or under the
     * centre, whose own address has that room. Four rows of two, or two
     * arcs of four: two neighbours' labels never meet (half the width each
     * in the tall shape, ui/psk_flowview.c). */
    static const int8_t tall[PSK_MAP_RING][2] = { { 5, -10 }, { 7, -4 }, { 7, 4 }, { 5, 10 },
                                                  { -5, 10 }, { -7, 4 }, { -7, -4 }, { -5, -10 } };
    static const int8_t wide[PSK_MAP_RING][2] = { { 3, -10 }, { 8, -6 }, { 8, 6 }, { 3, 10 },
                                                  { -3, 10 }, { -8, 6 }, { -8, -6 }, { -3, -10 } };
    const int8_t(*slot)[2] = w > h ? wide : tall;
    int32_t ry = h / 2 - FULL_R_MAX - 4 - s->label_h;
    uint64_t ring = 0;
    unsigned i;

    s->w = w;
    s->h = h;
    s->x[0] = w / 2;
    s->y[0] = h / 2;
    for (i = 0; i < PSK_MAP_RING; i++) {
        s->x[i + 1] = w / 2 + w / 2 * slot[i][0] / 10;
        s->y[i + 1] = h / 2 + ry * slot[i][1] / 10;
    }
    for (i = 1; i < s->mp.nn; i++) {
        ring = s->mp.node[i].bytes > ring ? s->mp.node[i].bytes : ring;
    }
    s->r[0] = w > h ? FULL_R_MAX : FULL_R0;
    for (i = 1; i < PSK_MAP_NODES; i++) {
        s->r[i] = i < s->mp.nn ? psk_flow_map_scale(s->mp.node[i].bytes, ring, FULL_R_MIN, FULL_R_MAX - 4) : FULL_R_MIN;
    }
}

static void place(struct map_state *s, int32_t w, int32_t h)
{
    /* Eight around (an octagon), or six (a hexagon, top and bottom on its
     * axis) in the wide shape's shorter map, where a side slot's label
     * would meet its diagonal neighbours. */
    static const int8_t oct[PSK_MAP_RING][2] = { { 0, -10 }, { 7, -7 }, { 10, 0 }, { 7, 7 },
                                                 { 0, 10 },  { -7, 7 }, { -10, 0 }, { -7, -7 } };
    static const int8_t hex[PSK_MAP_RING_WIDE][2] = { { 0, -10 }, { 9, -5 }, { 9, 5 }, { 0, 10 }, { -9, 5 }, { -9, -5 } };
    bool six = s->mp.ring <= PSK_MAP_RING_WIDE;
    int32_t cx = w / 2;
    int32_t cy = h / 2;
    int32_t rx = w / 2 - 80;
    int32_t ry = h / 2 - (six ? 60 : 56);
    unsigned i;

    if (s->full) {
        place_full(s, w, h);
        return;
    }
    if (!six && ry * 7 / 10 < SLOT_GAP) {
        ry = SLOT_GAP * 10 / 7 + 1;
    }
    s->w = w;
    s->h = h;
    s->x[0] = cx;
    s->y[0] = cy;
    for (i = 0; i < PSK_MAP_RING; i++) {
        const int8_t *d = six ? hex[i % PSK_MAP_RING_WIDE] : oct[i];

        s->x[i + 1] = cx + rx * d[0] / 10;
        s->y[i + 1] = cy + ry * d[1] / 10;
    }
    /* The centre is in most of the flows drawn, so it is the largest: the
     * others are sized against the busiest of them. */
    {
        uint64_t ring = 0;

        for (i = 1; i < s->mp.nn; i++) {
            ring = s->mp.node[i].bytes > ring ? s->mp.node[i].bytes : ring;
        }
        s->r[0] = NODE_R_MAX;
        for (i = 1; i < PSK_MAP_NODES; i++) {
            s->r[i] = i < s->mp.nn ? psk_flow_map_scale(s->mp.node[i].bytes, ring, NODE_R_MIN, NODE_R_MAX - 4)
                                   : NODE_R_MIN;
        }
    }
}

static void circle(lv_layer_t *layer, int32_t x, int32_t y, int32_t r, lv_color_t fill, lv_opa_t fill_opa,
                   lv_color_t border, int32_t bw)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a;

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = fill;
    dsc.bg_opa = fill_opa;
    dsc.border_color = border;
    dsc.border_width = bw;
    dsc.border_opa = bw ? LV_OPA_COVER : LV_OPA_TRANSP;
    a.x1 = x - r;
    a.y1 = y - r;
    a.x2 = x + r;
    a.y2 = y + r;
    lv_draw_rect(layer, &dsc, &a);
}

static void map_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    struct map_state *s = lv_obj_get_user_data(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    unsigned order[PSK_MAP_EDGES];
    unsigned i;
    unsigned k;

    if (!s || !layer || !s->have || s->mp.nn == 0) {
        return;
    }
    lv_obj_get_coords(obj, &area);
    if (s->w != lv_area_get_width(&area) || s->h != lv_area_get_height(&area)) {
        place(s, lv_area_get_width(&area), lv_area_get_height(&area));
    }
    /* The lines, the lightest first: the heavy ones lie on top. */
    for (i = 0; i < s->mp.ne; i++) {
        order[i] = i;
    }
    for (i = 1; i < s->mp.ne; i++) {
        for (k = i; k > 0 && s->mp.edge[order[k - 1]].bytes > s->mp.edge[order[k]].bytes; k--) {
            unsigned t = order[k];

            order[k] = order[k - 1];
            order[k - 1] = t;
        }
    }
    for (i = 0; i < s->mp.ne; i++) {
        const struct psk_map_edge *ed = &s->mp.edge[order[i]];
        lv_draw_line_dsc_t d;
        bool group = s->mp.node[ed->a].group || s->mp.node[ed->b].group;

        lv_draw_line_dsc_init(&d);
        d.color = class_color(ed->cls);
        d.width = psk_flow_map_scale(ed->bytes, s->mp.edge_max, EDGE_W_MIN, s->full ? FULL_EDGE_MAX : EDGE_W_MAX);
        d.opa = LV_OPA_COVER;
        d.round_start = 1;
        d.round_end = 1;
        if (group) {
            d.dash_width = 8;
            d.dash_gap = 6;
        }
        d.p1.x = area.x1 + s->x[ed->a];
        d.p1.y = area.y1 + s->y[ed->a];
        d.p2.x = area.x1 + s->x[ed->b];
        d.p2.y = area.y1 + s->y[ed->b];
        lv_draw_line(layer, &d);
    }
    /* The circles over the lines' ends: raised and ringed; this device's
     * in the primary text, a group's hollow, the chosen one in focus. */
    for (i = 0; i < s->mp.nn; i++) {
        const struct psk_map_node *n = &s->mp.node[i];
        int32_t x = area.x1 + s->x[i];
        int32_t y = area.y1 + s->y[i];
        lv_color_t ring = n->own ? pos_theme_color(POS_COLOR_TEXT_PRIMARY) : pos_theme_color(POS_COLOR_TEXT_SECONDARY);

        circle(layer, x, y, s->r[i], pos_theme_color(n->group ? POS_COLOR_BG : POS_COLOR_SURFACE_RAISED), LV_OPA_COVER,
               ring, n->own || i == 0 ? 3 : 2);
        if ((int)i == s->selected) {
            circle(layer, x, y, s->r[i] + 5, pos_theme_color(POS_COLOR_BG), LV_OPA_TRANSP,
                   pos_theme_color(POS_COLOR_FOCUS), 2);
        }
    }
}

static void map_delete(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);

    free(lv_obj_get_user_data(obj));
    lv_obj_set_user_data(obj, NULL);
}

lv_obj_t *psk_flowmap_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    struct map_state *s = calloc(1, sizeof(*s));

    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    if (s) {
        s->selected = -1;
    }
    lv_obj_set_user_data(obj, s);
    lv_obj_add_event_cb(obj, map_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, map_delete, LV_EVENT_DELETE, NULL);
    /* Colours are read while drawing: a theme or display-mode change must
     * invalidate this object itself (pos_styles.h). */
    pos_theme_watch(obj);
    return obj;
}

bool psk_flowmap_set(lv_obj_t *map, const struct psk_flow_map *mp, int selected)
{
    struct map_state *s = map ? lv_obj_get_user_data(map) : NULL;
    lv_area_t area;

    if (!s || (s->have && s->selected == selected && memcmp(&s->mp, mp, sizeof(*mp)) == 0)) {
        return false;
    }
    s->mp = *mp;
    s->have = true;
    s->selected = selected;
    lv_obj_get_coords(map, &area);
    place(s, lv_area_get_width(&area), lv_area_get_height(&area));
    lv_obj_invalidate(map);
    return true;
}

bool psk_flowmap_full(lv_obj_t *map, bool full, int32_t label_h)
{
    struct map_state *s = map ? lv_obj_get_user_data(map) : NULL;

    if (!s || (s->full == full && (!full || s->label_h == label_h))) {
        return false;
    }
    s->full = full;
    s->label_h = label_h;
    s->w = -1; /* placed again */
    lv_obj_invalidate(map);
    return true;
}

void psk_flowmap_node_at(lv_obj_t *map, unsigned i, int32_t *x, int32_t *y, int32_t *r)
{
    struct map_state *s = map ? lv_obj_get_user_data(map) : NULL;
    int32_t w = lv_obj_get_width(map);
    int32_t h = lv_obj_get_height(map);

    if (!s || i >= PSK_MAP_NODES) {
        *x = *y = *r = 0;
        return;
    }
    if (s->w != w || s->h != h) {
        place(s, w, h);
    }
    *x = s->x[i];
    *y = s->y[i];
    *r = s->r[i];
}

/* ---- a direction's last minute ------------------------------------------------------------ */

struct spark_state {
    uint32_t v[PPC_FLOW_SERIES_N];
    uint8_t n;
    uint32_t max;
    uint8_t cls;
};

static void spark_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const struct spark_state *s = lv_obj_get_user_data(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t dsc;
    lv_area_t area;
    lv_area_t c;
    int32_t col;
    unsigned i;

    if (!s || !layer) {
        return;
    }
    lv_obj_get_coords(obj, &area);
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = 0;
    dsc.bg_opa = LV_OPA_COVER;
    /* The baseline: a second with nothing was watched, not missed. */
    dsc.bg_color = pos_theme_color(POS_COLOR_LINE);
    c = area;
    c.y1 = c.y2;
    lv_draw_rect(layer, &dsc, &c);
    if (s->n == 0 || s->max == 0) {
        return;
    }
    col = lv_area_get_width(&area) / (int32_t)PPC_FLOW_SERIES_N;
    if (col < 2) {
        col = 2;
    }
    dsc.bg_color = class_color(s->cls);
    /* The newest second at the right end, as the traffic graph. */
    for (i = 0; i < s->n; i++) {
        int32_t hgt = (int32_t)((uint64_t)s->v[i] * (uint64_t)(lv_area_get_height(&area) - 2) / s->max);

        if (s->v[i] && hgt < 1) {
            hgt = 1;
        }
        if (hgt <= 0) {
            continue;
        }
        c.x2 = area.x2 - (int32_t)(s->n - 1u - i) * col;
        c.x1 = c.x2 - col + 2;
        c.y2 = area.y2 - 1;
        c.y1 = c.y2 - hgt + 1;
        if (c.x1 < area.x1) {
            continue;
        }
        lv_draw_rect(layer, &dsc, &c);
    }
}

lv_obj_t *psk_spark_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    struct spark_state *s = calloc(1, sizeof(*s));

    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(obj, LV_PCT(100), PSK_FL_SPARK_H);
    lv_obj_set_user_data(obj, s);
    lv_obj_add_event_cb(obj, spark_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, map_delete, LV_EVENT_DELETE, NULL);
    pos_theme_watch(obj);
    return obj;
}

void psk_spark_set(lv_obj_t *spark, const struct ppc_evt_flow_series *x, uint32_t max, unsigned cls)
{
    struct spark_state *s = spark ? lv_obj_get_user_data(spark) : NULL;
    struct spark_state want;

    if (!s) {
        return;
    }
    memset(&want, 0, sizeof(want));
    if (x) {
        want.n = x->n <= PPC_FLOW_SERIES_N ? x->n : PPC_FLOW_SERIES_N;
        memcpy(want.v, x->bytes, want.n * sizeof(want.v[0]));
    }
    want.max = max;
    want.cls = (uint8_t)cls;
    if (memcmp(s, &want, sizeof(want)) != 0) {
        *s = want;
        lv_obj_invalidate(spark);
    }
}
