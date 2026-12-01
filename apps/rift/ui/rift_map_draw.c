/*
 * What MAP's canvas draws. See rift_mapview.h for the screen and
 * rift_maplay.h for which markers and names there are; this file gives them
 * their shapes and puts the map's own words on it.
 *
 * One custom-drawn object holds the whole map, so a thousand nodes cost no
 * LVGL objects. From the bottom up: the surface, the graticule, the
 * basemap's tiles (rift_basemap.h), the markers, their
 * names, the route being built or the path observed, and then the scale,
 * whose map it is and what the map has to say for itself.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_mapview_int.h"

#include "pos_styles.h"
#include "rift_route_view.h"
#include "rift_scope_view.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Over a basemap: markers get a rim of the surface colour, and words a
 * backdrop of it, so they read on any tile. */
#define RIM_PX 2
#define BACKDROP_OPA LV_OPA_80
/* A node's marker, the ring round the one shown, and a cluster's disc. */
#define MARK_PX 13
#define RING_PX 27
#define CLUSTER_PX 28
/* The most graticule lines drawn either way, whatever the zoom. */
#define GRID_LINES_MAX 40
#define SCALE_PX 120

/* ---- primitives ------------------------------------------------------------------- */

static void rect_opa(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, lv_color_t color,
                     int32_t radius, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a = { x1, y1, x2, y2 };

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = radius;
    dsc.bg_opa = opa;
    dsc.bg_color = color;
    lv_draw_rect(layer, &dsc, &a);
}

static void rect(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, lv_color_t color,
                 int32_t radius)
{
    rect_opa(layer, x1, y1, x2, y2, color, radius, LV_OPA_COVER);
}

static void outline(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, lv_color_t color,
                    int32_t radius, int32_t width, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a = { x1, y1, x2, y2 };

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = radius;
    dsc.bg_opa = LV_OPA_TRANSP;
    dsc.border_width = width;
    dsc.border_color = color;
    dsc.border_opa = opa;
    lv_draw_rect(layer, &dsc, &a);
}

static void triangle(lv_layer_t *layer, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                     lv_color_t color)
{
    lv_draw_triangle_dsc_t dsc;

    lv_draw_triangle_dsc_init(&dsc);
    dsc.color = color;
    dsc.opa = LV_OPA_COVER;
    dsc.p[0].x = x0;
    dsc.p[0].y = y0;
    dsc.p[1].x = x1;
    dsc.p[1].y = y1;
    dsc.p[2].x = x2;
    dsc.p[2].y = y2;
    lv_draw_triangle(layer, &dsc);
}

static int32_t line_h(const struct rift_map_ui *u)
{
    const lv_font_t *font = lv_obj_get_style_text_font(u->canvas, LV_PART_MAIN);

    return font ? lv_font_get_line_height(font) : 16;
}

/* A line of the canvas's type with its top left at x, y; with a backdrop,
 * on the surface colour. The area it took goes to *took when asked. */
static void text_at(struct rift_map_ui *u, lv_layer_t *layer, int32_t x, int32_t y, const char *s, lv_color_t color,
                    int backdrop, lv_area_t *took)
{
    lv_draw_label_dsc_t dsc;
    lv_area_t a;

    lv_draw_label_dsc_init(&dsc);
    dsc.font = lv_obj_get_style_text_font(u->canvas, LV_PART_MAIN);
    dsc.color = color;
    dsc.text = s;
    dsc.letter_space = lv_obj_get_style_text_letter_space(u->canvas, LV_PART_MAIN);
    a.x1 = x;
    a.y1 = y;
    a.x2 = x + rift_cell_text_width(u->canvas, s) + 2;
    a.y2 = y + line_h(u);
    if (backdrop) {
        rect_opa(layer, a.x1 - 4, a.y1 - 1, a.x2 + 3, a.y2, pos_theme_color(POS_COLOR_SURFACE), 3, BACKDROP_OPA);
    }
    lv_draw_label(layer, &dsc, &a);
    if (took) {
        *took = a;
    }
}

/* ---- a node's marker ---------------------------------------------------------------- */

/* The node's kind as a shape of half-width r about cx, cy, in one colour. */
static void shape(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, enum rift_map_role role, lv_color_t color)
{
    switch (role) {
    case RIFT_ROLE_REPEATER:
        rect(layer, cx - r, cy - r, cx + r, cy + r, color, 1);
        break;
    case RIFT_ROLE_ROOM:
        triangle(layer, cx - r - 1, cy, cx + r + 1, cy, cx, cy - r - 1, color);
        triangle(layer, cx - r - 1, cy, cx + r + 1, cy, cx, cy + r + 1, color);
        break;
    case RIFT_ROLE_SENSOR:
        triangle(layer, cx, cy - r - 1, cx - r - 1, cy + r, cx + r + 1, cy + r, color);
        break;
    case RIFT_ROLE_COMPANION:
    case RIFT_ROLE_COUNT:
        rect(layer, cx - r, cy - r, cx + r, cy + r, color, LV_RADIUS_CIRCLE);
        break;
    }
}

/* The shape says the kind and the fill says how lately it was heard: whole
 * in the kind's colour within the hour, whole in the secondary ink within
 * twelve, and hollow in the muted ink after that. The colour agrees with
 * both and never carries either alone. */
static void node_mark(lv_layer_t *layer, int32_t cx, int32_t cy, const struct rift_map_mark *k, int dimmed,
                      int on_tiles)
{
    enum rift_map_role role = (enum rift_map_role)k->role;
    lv_color_t surface = pos_theme_color(POS_COLOR_SURFACE);
    int32_t r = MARK_PX / 2;
    lv_color_t ink;

    if (dimmed || k->age == RIFT_AGE_STALE) {
        ink = pos_theme_color(POS_COLOR_TEXT_MUTED);
    } else if (k->age == RIFT_AGE_QUIET) {
        ink = pos_theme_color(POS_COLOR_TEXT_SECONDARY);
    } else {
        ink = pos_theme_color(role == RIFT_ROLE_REPEATER ? POS_COLOR_RADIO_RX : POS_COLOR_ACCENT_SECONDARY);
    }
    if (on_tiles) {
        shape(layer, cx, cy, r + RIM_PX, role, surface);
    }
    shape(layer, cx, cy, r, role, ink);
    if (k->age == RIFT_AGE_STALE) {
        shape(layer, cx, cy, r - 3, role, surface);
    }
}

static void cluster_mark(struct rift_map_ui *u, lv_layer_t *layer, int32_t cx, int32_t cy,
                         const struct rift_map_mark *k)
{
    lv_draw_label_dsc_t dsc;
    lv_color_t edge = pos_theme_color(k->age == RIFT_AGE_STALE ? POS_COLOR_TEXT_MUTED
                                      : (k->flags & RIFT_MARK_REPEATERS) ? POS_COLOR_RADIO_RX
                                                                          : POS_COLOR_ACCENT_SECONDARY);
    int32_t d = CLUSTER_PX + (k->count >= 10 ? 4 : 0) + (k->count >= 100 ? 6 : 0);
    char count[12];
    lv_area_t a;
    int32_t w;

    rect(layer, cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2, pos_theme_color(POS_COLOR_SURFACE_RAISED),
         LV_RADIUS_CIRCLE);
    outline(layer, cx - d / 2, cy - d / 2, cx + d / 2, cy + d / 2, edge, LV_RADIUS_CIRCLE, 2, LV_OPA_COVER);
    snprintf(count, sizeof(count), "%d", k->count);
    w = rift_cell_text_width(u->canvas, count);
    lv_draw_label_dsc_init(&dsc);
    dsc.font = lv_obj_get_style_text_font(u->canvas, LV_PART_MAIN);
    dsc.color = pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    dsc.text = count;
    dsc.letter_space = lv_obj_get_style_text_letter_space(u->canvas, LV_PART_MAIN);
    a.x1 = cx - w / 2;
    a.y1 = cy - line_h(u) / 2;
    a.x2 = a.x1 + w + 2;
    a.y2 = a.y1 + line_h(u);
    lv_draw_label(layer, &dsc, &a);
}

/* ---- the layout --------------------------------------------------------------------- */

static int32_t name_width(void *ctx, const struct rift_node *n)
{
    struct rift_map_ui *u = ctx;
    char label[RIFT_LABEL_MAX];

    rift_fmt_label(n, label, sizeof(label));
    return rift_cell_text_width(u->canvas, label) + 2;
}

static int is_favourite(void *ctx, const struct rift_node *n)
{
    struct rift_map_ui *u = ctx;

    return rift_prefs_favorite(&u->app->prefs, n->key);
}

/* An object floating on the stage, as a box in the canvas's coordinates. */
static int box_of(const struct rift_map_ui *u, lv_obj_t *o, struct rift_map_box *b, int32_t grow)
{
    lv_area_t c;
    lv_area_t a;

    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    lv_obj_get_coords(u->canvas, &c);
    lv_obj_get_coords(o, &a);
    b->x1 = a.x1 - c.x1 - grow;
    b->y1 = a.y1 - c.y1 - grow;
    b->x2 = a.x2 - c.x1 + grow;
    b->y2 = a.y2 - c.y1 + grow;
    return 1;
}

/* What covers the map's lower part - the card or the sheet - if anything. */
static int cover_of(const struct rift_map_ui *u, struct rift_map_box *b)
{
    lv_obj_t *o = u->sheet == RIFT_MAP_SHEET_LAYERS ? rift_map_layers_obj(u->layers)
                  : u->sheet == RIFT_MAP_SHEET_FIND ? rift_map_finder_obj(u->finder)
                                                    : rift_map_card_obj(u->card);

    return box_of(u, o, b, 0);
}

static unsigned mix(unsigned h, unsigned v)
{
    return (h ^ v) * 16777619u;
}

const struct rift_map_layout *rift_map_draw_layout(struct rift_map_ui *u)
{
    static uint8_t pinned[RIFT_MAX_NODES];
    const struct rift_model *m = &u->app->model;
    const struct rift_node *shown = rift_map_ui_shown(u);
    struct rift_map_layout_in in;
    int64_t now = rift_app_now(u->app);
    unsigned stamp = 2166136261u;
    const char *k;
    int any = 0;
    int i;

    if (!u->lay || !u->have_view) {
        return NULL;
    }
    stamp = mix(stamp, u->filter.roles);
    stamp = mix(stamp, (unsigned)u->filter.heard * 4u + (unsigned)u->filter.favourites_only);
    stamp = mix(stamp, u->drawn_route);
    stamp = mix(stamp, u->drawn_scope);
    stamp = mix(stamp, u->ui_stamp);
    stamp = mix(stamp, (unsigned)(now / 60000)); /* an age may have changed: once a minute */
    stamp = mix(stamp, (unsigned)u->app->prefs.fav_count);
    for (k = shown ? shown->key : ""; *k; k++) {
        stamp = mix(stamp, (unsigned char)*k);
    }
    if (u->lay_ok && u->lay_seq == m->seq && u->lay_stamp == stamp &&
        memcmp(&u->lay_view, &u->view, sizeof(u->view)) == 0) {
        return u->lay;
    }
    memset(&in, 0, sizeof(in));
    in.model = m;
    in.view = &u->view;
    in.filter = u->filter;
    in.now_ms = now;
    in.selected = rift_route_view_active(u->app) ? NULL : shown;
    in.fav = is_favourite;
    in.name_w = name_width;
    in.ctx = u;
    in.line_h = line_h(u);
    in.labels_max = u->app->wide ? RIFT_MAPLAY_LABELS_MAX : 28;
    /* What a route or an observed path is drawn through stays its own marker. */
    memset(pinned, 0, sizeof(pinned));
    if (rift_route_view_active(u->app)) {
        const struct rift_route_draft *d = &m->route.draft;
        const struct rift_node *n = rift_model_find(m, d->to);

        if (n) {
            pinned[n - m->nodes] = 1;
            any = 1;
        }
        for (i = 0; i < d->count; i++) {
            n = rift_model_find(m, d->via[i]);
            if (n) {
                pinned[n - m->nodes] = 1;
                any = 1;
            }
        }
    }
    if (rift_scope_view_on(u->app)) {
        int path[RIFT_RXLOG_PATH_MAX];
        int n = rift_scope_view_path(u->scope, path);

        for (i = 0; i < n; i++) {
            if (path[i] >= 0 && path[i] < RIFT_MAX_NODES) {
                pinned[path[i]] = 1;
                any = 1;
            }
        }
    }
    in.pinned = any ? pinned : NULL;
    /* Names keep clear of what floats on the map. */
    in.nreserved += box_of(u, u->bar, &in.reserved[in.nreserved], 6);
    in.nreserved += box_of(u, u->rail, &in.reserved[in.nreserved], 6);
    in.nreserved += cover_of(u, &in.reserved[in.nreserved]);
    in.reserved[in.nreserved].x1 = 0;
    in.reserved[in.nreserved].x2 = u->view.w;
    in.reserved[in.nreserved].y1 = u->view.h - RIFT_MAP_FOOT_H;
    in.reserved[in.nreserved].y2 = u->view.h;
    in.nreserved++;
    /* And of the map's own words under the bar: its state, a filter, the
     * builder's two or three lines. */
    {
        int lines = (u->bm_line[0] || rift_basemap_on(u->bm) ? 1 : 0) + (rift_map_filter_active(&u->filter) ? 1 : 0) +
                    (rift_route_view_active(u->app) ? 3 : 0);

        if (lines) {
            in.reserved[in.nreserved].x1 = 0;
            in.reserved[in.nreserved].x2 = u->view.w * 3 / 5;
            in.reserved[in.nreserved].y1 = RIFT_MAP_EDGE + RIFT_TOUCH_H;
            in.reserved[in.nreserved].y2 = RIFT_MAP_EDGE + RIFT_TOUCH_H + RIFT_MAP_GAP + lines * (line_h(u) + 6);
            in.nreserved++;
        }
    }
    rift_maplay_build(u->lay, &in);
    u->lay_ok = 1;
    u->lay_view = u->view;
    u->lay_seq = m->seq;
    u->lay_stamp = stamp;
    u->layouts++;
    return u->lay;
}

void rift_map_filter_words(const struct rift_map_filter *f, char *out, size_t len)
{
    static const char *const role[RIFT_ROLE_COUNT] = { "COMPANIONS", "REPEATERS", "ROOMS", "SENSORS" };
    size_t o = 0;
    int i;

    out[0] = '\0';
    for (i = 0; i < RIFT_ROLE_COUNT && f->roles; i++) {
        if ((f->roles & (1u << i)) && o < len) {
            o += (size_t)snprintf(out + o, len - o, "%s%s", o ? " + " : "", role[i]);
        }
    }
    if (f->heard && o < len) {
        o += (size_t)snprintf(out + o, len - o, "%sHEARD %s", o ? RIFT_SEP : "", f->heard >= 2 ? "1 H" : "12 H");
    }
    if (f->favourites_only && o < len) {
        snprintf(out + o, len - o, "%sFAVOURITES", o ? RIFT_SEP : "");
    }
}

/* ---- the map's own furniture -------------------------------------------------------- */

static void draw_grid(struct rift_map_ui *u, lv_layer_t *layer, const lv_area_t *ar)
{
    const struct rift_map_view *v = &u->view;
    lv_color_t line = pos_theme_color(POS_COLOR_LINE);
    double step = rift_map_grid_step(v);
    double lat_top;
    double lat_bot;
    double lon_l;
    double lon_r;
    double c_lat;
    double c_lon;
    double g;
    int n;

    rift_map_centre(v, &c_lat, &c_lon);
    rift_map_unproject(v, 0, 0, &lat_top, &lon_l);
    rift_map_unproject(v, (double)v->w, (double)v->h, &lat_bot, &lon_r);
    for (g = ceil(lat_bot / step) * step, n = 0; g <= lat_top && n < GRID_LINES_MAX; g += step, n++) {
        double x;
        double y;

        rift_map_project(v, g, c_lon, &x, &y);
        rect(layer, ar->x1, ar->y1 + (int32_t)y, ar->x2, ar->y1 + (int32_t)y, line, 0);
    }
    for (g = ceil(lon_l / step) * step, n = 0; g <= lon_r && n < GRID_LINES_MAX; g += step, n++) {
        double x;
        double y;

        rift_map_project(v, c_lat, g, &x, &y);
        rect(layer, ar->x1 + (int32_t)x, ar->y1, ar->x1 + (int32_t)x, ar->y2, line, 0);
    }
}

static void draw_marks(struct rift_map_ui *u, lv_layer_t *layer, const lv_area_t *ar, const struct rift_map_layout *l)
{
    const struct rift_model *m = &u->app->model;
    lv_color_t accent = pos_theme_color(POS_COLOR_ACCENT_PRIMARY);
    int on_tiles = u->tiles_drawn > 0;
    int pass;
    int i;

    /* Clusters, then nodes, then the node shown on top of them all. */
    for (pass = 0; pass < 3; pass++) {
        for (i = 0; i < l->marks; i++) {
            const struct rift_map_mark *k = &l->mark[i];
            int32_t cx = ar->x1 + k->x;
            int32_t cy = ar->y1 + k->y;
            int sel = (k->flags & RIFT_MARK_SELECTED) != 0;

            if ((pass == 0) != (k->count > 1) || (k->count == 1 && (pass == 2) != sel)) {
                continue;
            }
            if (k->x < -RING_PX || k->y < -RING_PX || k->x > u->view.w + RING_PX || k->y > u->view.h + RING_PX) {
                continue;
            }
            if (k->count > 1) {
                cluster_mark(u, layer, cx, cy, k);
                u->clusters++;
            } else {
                node_mark(layer, cx, cy, k, rift_route_view_dimmed(u->app, &m->nodes[k->node]), on_tiles);
                if (sel) {
                    outline(layer, cx - RING_PX / 2, cy - RING_PX / 2, cx + RING_PX / 2, cy + RING_PX / 2, accent,
                            LV_RADIUS_CIRCLE, 2, LV_OPA_COVER);
                }
            }
            u->marks++;
        }
    }
    for (i = 0; i < l->labels; i++) {
        const struct rift_map_label *b = &l->label[i];
        const struct rift_map_mark *k = &l->mark[b->mark];
        char label[RIFT_LABEL_MAX];

        rift_fmt_label(&m->nodes[k->node], label, sizeof(label));
        text_at(u, layer, ar->x1 + b->x1, ar->y1 + b->y1, label,
                pos_theme_color((k->flags & RIFT_MARK_SELECTED) || on_tiles ? POS_COLOR_TEXT_PRIMARY
                                                                           : POS_COLOR_TEXT_SECONDARY),
                on_tiles, NULL);
        u->names++;
    }
}

/* The scale at the bottom left and whose map it is at the bottom right,
 * both clear of whatever covers the map's lower part. */
static void draw_foot(struct rift_map_ui *u, lv_layer_t *layer, const lv_area_t *ar)
{
    int on_tiles = u->tiles_drawn > 0;
    lv_color_t ink = pos_theme_color(on_tiles ? POS_COLOR_TEXT_PRIMARY : POS_COLOR_TEXT_SECONDARY);
    const char *whose = rift_basemap_attribution(u->bm);
    struct rift_map_box cover;
    int32_t bottom = ar->y2;
    int32_t left = ar->x1 + RIFT_MAP_EDGE;
    int32_t right = ar->x2 - RIFT_MAP_GAP;
    int32_t lh = line_h(u);
    int32_t px = 0;
    double metres = rift_map_scale(&u->view, SCALE_PX, &px);
    char words[40];
    int32_t y;
    int32_t w;

    if (cover_of(u, &cover) && cover.y2 > u->view.h - RIFT_MAP_FOOT_H) {
        if (cover.x1 <= RIFT_MAP_EDGE + SCALE_PX && cover.x2 >= u->view.w - RIFT_MAP_EDGE - SCALE_PX) {
            bottom = ar->y1 + cover.y1 - RIFT_MAP_GAP; /* across the whole map: above it */
        } else if (cover.x1 > u->view.w / 2) {
            right = ar->x1 + cover.x1 - RIFT_MAP_GAP;  /* at the right: beside it */
        } else {
            left = ar->x1 + cover.x2 + RIFT_MAP_GAP;
        }
    }
    y = bottom - 12;
    if (metres >= 1000) {
        snprintf(words, sizeof(words), "%g km" RIFT_SEP "Z%d", metres / 1000.0, u->view.zoom);
    } else {
        snprintf(words, sizeof(words), "%g m" RIFT_SEP "Z%d", metres, u->view.zoom);
    }
    if (on_tiles) {
        rect_opa(layer, left - 4, y - 7, left + px + 4, y + 4, pos_theme_color(POS_COLOR_SURFACE), 2, BACKDROP_OPA);
    }
    rect(layer, left, y, left + px, y + 1, ink, 0);
    rect(layer, left, y - 5, left + 1, y + 1, ink, 0);
    rect(layer, left + px - 1, y - 5, left + px, y + 1, ink, 0);
    text_at(u, layer, left, y - 6 - lh, words, ink, on_tiles, NULL);

    u->attribution_drawn = 0;
    if (!whose[0]) {
        return;
    }
    /* Whenever a map is the basemap - tiles drawn yet or not - over everything else. */
    w = rift_cell_text_width(u->canvas, whose) + 2;
    if (right - w < left + px + 2 * RIFT_MAP_GAP) {
        y -= lh + 12; /* no room beside the scale: above it */
    }
    text_at(u, layer, right - w, y + 6 - lh, whose, pos_theme_color(POS_COLOR_TEXT_PRIMARY), 1, &u->attribution_at);
    u->attribution_drawn = 1;
}

/* What the map has to say for itself, under the bar: the basemap's state,
 * what a filter hides, and how many markers stand for several nodes. A map
 * that shows less than the mesh always says so. */
static void draw_words(struct rift_map_ui *u, lv_layer_t *layer, const lv_area_t *ar, const struct rift_map_layout *l)
{
    lv_color_t loud = pos_theme_color(POS_COLOR_TEXT_PRIMARY);
    lv_color_t calm = pos_theme_color(POS_COLOR_TEXT_SECONDARY);
    int32_t x = ar->x1 + RIFT_MAP_EDGE;
    int32_t y = ar->y1 + RIFT_MAP_EDGE + RIFT_TOUCH_H + RIFT_MAP_GAP;
    int32_t lh = line_h(u) + 6;
    char text[160];
    char what[96];
    int lo;
    int hi;

    if (u->bm_line[0]) {
        text_at(u, layer, x, y, u->bm_line, loud, 1, NULL);
        y += lh;
    } else if (rift_basemap_source(u->bm) == RIFT_MAP_ATLAS) {
        if (rift_basemap_zooms(u->bm, &lo, &hi) && u->view.zoom > hi) {
            snprintf(text, sizeof(text), "OFFLINE MAP" RIFT_SEP "ENLARGED FROM Z%d", hi);
        } else {
            snprintf(text, sizeof(text), "OFFLINE MAP");
        }
        text_at(u, layer, x, y, text, calm, 1, NULL);
        y += lh;
    } else if (rift_basemap_source(u->bm) == RIFT_MAP_OSM) {
        text_at(u, layer, x, y, "ONLINE MAP", calm, 1, NULL);
        y += lh;
    }
    rift_map_filter_words(&u->filter, what, sizeof(what));
    if (what[0] && l) {
        snprintf(text, sizeof(text), "SHOWING %s" RIFT_SEP "%d OF %d PLACED", what, l->passing, l->located);
        text_at(u, layer, x, y, text, loud, 1, NULL);
        y += lh;
    }
    /* The builder's own words go under these (rift_route_draw.c). */
    rift_route_view_draw(u->route, layer, ar, &u->view, u->canvas, y - ar->y1);
}

void rift_map_draw_event(lv_event_t *e)
{
    struct rift_map_ui *u = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const struct rift_map_layout *l;
    uint32_t t0 = lv_tick_get();
    lv_area_t ar;

    if (!u || !layer || !u->have_view) {
        return;
    }
    lv_obj_get_coords(u->canvas, &ar);
    u->draws++;
    u->marks = 0;
    u->clusters = 0;
    u->names = 0;
    rect(layer, ar.x1, ar.y1, ar.x2, ar.y2, pos_theme_color(POS_COLOR_SURFACE), 0);
    /* The graticule first: a tile not (yet) had leaves it showing. */
    draw_grid(u, layer, &ar);
    u->tiles_drawn = rift_basemap_draw(u->bm, layer, &ar, &u->view);
    l = rift_map_draw_layout(u);
    if (l) {
        u->markers = l->in_view;
        draw_marks(u, layer, &ar, l);
    }
    rift_scope_view_draw(u->scope, layer, &ar, &u->view, rift_map_pulse_at(u));
    draw_foot(u, layer, &ar);
    draw_words(u, layer, &ar, l);
    u->draw_ms = lv_tick_elaps(t0);
}
