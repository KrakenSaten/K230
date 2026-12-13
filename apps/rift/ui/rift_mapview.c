/*
 * MAP: the screen, its parts and their places. See rift_mapview.h, and
 * rift_mapview_int.h for which file does what.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_mapview_int.h"

#include "pocketlog/pocketlog.h"
#include "pos_styles.h"
#include "rift_form.h"
#include "rift_route_view.h"
#include "rift_scope_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A node brought into view by name is shown at least this close. */
#define SHOW_ZOOM_MIN 13
/* And lands at least this far inside the clear part of the map. */
#define SHOW_MARGIN 40

struct rift_map_ui *rift_map_ui_of(const struct rift_app *app)
{
    return app ? (struct rift_map_ui *)app->map : NULL;
}

static struct rift_map_ui *of(const struct rift_app *app)
{
    return rift_map_ui_of(app);
}

/* ---- what the other files ask of the screen ------------------------------------------ */

lv_obj_t *rift_map_ui_float(lv_obj_t *parent, const char *caption)
{
    lv_obj_t *p = rift_panel(parent, caption);

    /* Over a map, a panel needs a ground: the screen's own fill, the one
     * its caption already interrupts the rule with. */
    pos_style_add(p, POS_STYLE_SCREEN, 0);
    /* The screen role has no padding of its own; the panel's stays. */
    lv_obj_set_style_pad_all(p, RIFT_PAD, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE); /* a press on it is not a press on the map under it */
    return p;
}

const struct rift_node *rift_map_ui_shown(const struct rift_map_ui *u)
{
    const struct rift_node *n = rift_app_selected(u->app);

    return n && strcmp(n->key, u->closed) != 0 ? n : NULL;
}

void rift_map_ui_moved(struct rift_map_ui *u)
{
    u->moved = 1;
    lv_obj_invalidate(u->canvas);
}

/* An object on the overlay, as a box in the canvas's coordinates. */
static int box_of(const struct rift_map_ui *u, lv_obj_t *o, lv_area_t *b)
{
    lv_area_t c;

    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        return 0;
    }
    lv_obj_get_coords(u->canvas, &c);
    lv_obj_get_coords(o, b);
    lv_area_move(b, -c.x1, -c.y1);
    return 1;
}

void rift_map_ui_inset(const struct rift_map_ui *u, struct rift_map_inset *in, int with_card)
{
    lv_obj_t *cover = u->sheet == RIFT_MAP_SHEET_LAYERS ? rift_map_layers_obj(u->layers)
                      : u->sheet == RIFT_MAP_SHEET_FIND ? rift_map_finder_obj(u->finder)
                      : with_card ? rift_map_card_obj(u->card)
                                  : NULL;
    int32_t w = lv_obj_get_width(u->canvas);
    int32_t h = lv_obj_get_height(u->canvas);
    lv_area_t b;

    /* The bar along the top, the rail down the right, the scale and the
     * attribution along the bottom. */
    in->left = 0;
    in->top = RIFT_MAP_EDGE + RIFT_TOUCH_H + RIFT_MAP_GAP;
    in->right = RIFT_MAP_EDGE + RIFT_TOUCH_H + RIFT_MAP_GAP;
    in->bottom = RIFT_MAP_FOOT_H;
    if (!box_of(u, cover, &b)) {
        return;
    }
    if (lv_area_get_width(&b) * 10 >= w * 6) {
        /* Across the map: above it or below it. */
        if (b.y1 < h / 3) {
            in->top = LV_MAX(in->top, b.y2 + RIFT_MAP_GAP);
        } else {
            in->bottom = LV_MAX(in->bottom, h - b.y1 + RIFT_MAP_GAP);
        }
    } else if (lv_area_get_height(&b) * 10 >= h * 6) {
        /* Down one side of it. */
        if (b.x1 > w / 2) {
            in->right = LV_MAX(in->right, w - b.x1 + RIFT_MAP_GAP);
        } else {
            in->left = LV_MAX(in->left, b.x2 + RIFT_MAP_GAP);
        }
    } else {
        /* In a corner: the map beside it is clear, the strip above it too. */
        in->bottom = LV_MAX(in->bottom, h - b.y1 + RIFT_MAP_GAP);
    }
}

void rift_map_ui_fit(struct rift_map_ui *u)
{
    rift_map_touch_stop(u);
    u->moved = 0;
    u->have_view = 0; /* refitted on the refresh, against the settled size */
    u->app->refresh_pending = 1;
}

void rift_map_ui_sheet(struct rift_map_ui *u, enum rift_map_sheet_kind kind)
{
    if (u->sheet == kind) {
        return;
    }
    /* Built when first asked for. */
    if (kind == RIFT_MAP_SHEET_LAYERS && !u->layers) {
        u->layers = rift_map_layers_create(u, u->over);
        rift_map_layers_shape(u->layers, u->app->wide);
    }
    if (kind == RIFT_MAP_SHEET_FIND && !u->finder) {
        u->finder = rift_map_finder_create(u, u->over);
        rift_map_finder_shape(u->finder, u->app->wide);
    }
    u->sheet = kind;
    u->ui_stamp++;
    lv_obj_invalidate(u->canvas);
    rift_app_refresh(u->app);
}

void rift_map_ui_changed(struct rift_map_ui *u)
{
    u->lay_ok = 0;
    u->ui_stamp++;
    lv_obj_invalidate(u->canvas);
    rift_app_refresh(u->app);
}

/* Bring a location into the clear part of the map, moving it no further
 * than it must; with `centre`, to the middle of it. */
static void bring_into_view(struct rift_map_ui *u, const struct rift_node *n, int centre)
{
    struct rift_map_inset in;
    double x;
    double y;
    double x1;
    double y1;
    double x2;
    double y2;

    if (!u->have_view || !n->have_location) {
        return;
    }
    lv_obj_update_layout(u->stage);
    rift_map_ui_inset(u, &in, 1);
    x1 = in.left + SHOW_MARGIN;
    y1 = in.top + SHOW_MARGIN;
    x2 = u->view.w - in.right - SHOW_MARGIN;
    y2 = u->view.h - in.bottom - SHOW_MARGIN;
    if (x2 <= x1 || y2 <= y1) {
        return;
    }
    rift_map_project(&u->view, n->lat, n->lon, &x, &y);
    if (centre) {
        if (u->view.zoom < SHOW_ZOOM_MIN) {
            rift_map_zoom(&u->view, SHOW_ZOOM_MIN - u->view.zoom);
        }
        rift_map_place_at(&u->view, n->lat, n->lon, (x1 + x2) / 2, (y1 + y2) / 2);
    } else if (x < x1 || x > x2 || y < y1 || y > y2) {
        rift_map_place_at(&u->view, n->lat, n->lon, x < x1 ? x1 : x > x2 ? x2 : x, y < y1 ? y1 : y > y2 ? y2 : y);
    } else {
        return;
    }
    rift_map_touch_stop(u);
    rift_map_ui_moved(u);
}

void rift_map_ui_pick(struct rift_map_ui *u, const struct rift_node *n, int show_it)
{
    char key[RIFT_KEY_HEX];

    if (!n) {
        return;
    }
    snprintf(key, sizeof(key), "%s", n->key);
    u->closed[0] = '\0';
    /* The selection NODES and NET share: it asks the service about this
     * node, and sends nothing. */
    rift_app_select(u->app, key);
    n = rift_app_selected(u->app);
    if (n && show_it) {
        bring_into_view(u, n, 1);
    }
    lv_obj_invalidate(u->canvas);
    rift_app_refresh(u->app);
    /* The card is up now, and may have come up over the marker: out from under it. */
    n = rift_app_selected(u->app);
    if (n && !show_it && !rift_route_view_active(u->app) && !rift_scope_view_on(u->app)) {
        bring_into_view(u, n, 0);
    }
}

/* ---- the controls -------------------------------------------------------------------- */

static void on_zoom_in(lv_event_t *e)
{
    rift_map_touch_stop(lv_event_get_user_data(e));
    rift_map_touch_zoom(lv_event_get_user_data(e), 1);
}

static void on_zoom_out(lv_event_t *e)
{
    rift_map_touch_stop(lv_event_get_user_data(e));
    rift_map_touch_zoom(lv_event_get_user_data(e), -1);
}

static void on_fit(lv_event_t *e)
{
    rift_map_ui_fit(lv_event_get_user_data(e));
}

static void on_find(lv_event_t *e)
{
    struct rift_map_ui *u = lv_event_get_user_data(e);

    rift_map_ui_sheet(u, u->sheet == RIFT_MAP_SHEET_FIND ? RIFT_MAP_SHEET_NONE : RIFT_MAP_SHEET_FIND);
}

static void on_layers(lv_event_t *e)
{
    struct rift_map_ui *u = lv_event_get_user_data(e);

    rift_map_ui_sheet(u, u->sheet == RIFT_MAP_SHEET_LAYERS ? RIFT_MAP_SHEET_NONE : RIFT_MAP_SHEET_LAYERS);
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);

    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *control(lv_obj_t *parent, const char *text, int32_t w, lv_event_cb_t cb, struct rift_map_ui *u)
{
    lv_obj_t *b = rift_action(parent, text, 0, 1, cb, u);

    lv_obj_set_flex_grow(b, 0);
    lv_obj_set_width(b, w);
    return b;
}

/* ---- building ------------------------------------------------------------------------ */

lv_obj_t *rift_map_view_create(struct rift_app *app, lv_obj_t *parent)
{
    struct rift_map_ui *u = calloc(1, sizeof(*u));
    lv_obj_t *over;

    if (!u) {
        return NULL;
    }
    app->map = u;
    u->app = app;
    u->find_painted = -1;
    u->layers_painted = -1;
    u->shared = -1;
    u->lay = malloc(sizeof(*u->lay));
    rift_maplay_reset(u->lay);

    /* The map has the whole of MAP. TRAFFIC's panel and the builder's take
     * their share beside it (landscape) or under it (portrait) while they
     * are open, and give it back. */
    u->root = plain(parent);
    lv_obj_set_size(u->root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(u->root, LV_FLEX_FLOW_COLUMN);

    u->stage = plain(u->root);
    lv_obj_set_flex_grow(u->stage, 1);

    u->canvas = lv_obj_create(u->stage);
    lv_obj_remove_style_all(u->canvas);
    /* The caption's type for the names and the scale, drawn by hand. */
    pos_style_add(u->canvas, POS_STYLE_CAPTION, 0);
    lv_obj_set_size(u->canvas, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(u->canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(u->canvas, LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_flag(u->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u->canvas, rift_map_draw_event, LV_EVENT_DRAW_MAIN, u);
    lv_obj_add_event_cb(u->canvas, rift_map_touch_event, LV_EVENT_PRESSED, u);
    lv_obj_add_event_cb(u->canvas, rift_map_touch_event, LV_EVENT_PRESSING, u);
    lv_obj_add_event_cb(u->canvas, rift_map_touch_event, LV_EVENT_RELEASED, u);
    /* Over the map when nothing can be placed on it. */
    u->empty = rift_form_text(u->canvas, POS_STYLE_TEXT_MUTED);
    lv_obj_set_width(u->empty, LV_PCT(80));
    lv_obj_align(u->empty, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(u->empty, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(u->empty, "No node has said where it is. A MeshCore node puts a location "
                                "in its adverts only when its owner has set one.");

    /* Everything that floats on the map, a finger's width in from its
     * edge. The overlay itself takes no press: one that misses a control
     * goes to the map under it. */
    over = plain(u->stage);
    lv_obj_set_size(over, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_all(over, RIFT_MAP_EDGE, 0);
    u->over = over;

    u->bar = plain(over);
    lv_obj_set_size(u->bar, LV_SIZE_CONTENT, RIFT_TOUCH_H);
    lv_obj_set_flex_flow(u->bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(u->bar, RIFT_MAP_GAP, 0);
    lv_obj_align(u->bar, LV_ALIGN_TOP_LEFT, 0, 0);
    u->find_button = control(u->bar, "FIND", RIFT_MAP_FIND_W, on_find, u);
    u->traffic_button = rift_scope_view_button(app, u->bar); /* TRAFFIC, painted by its panel */
    lv_obj_set_width(u->traffic_button, RIFT_MAP_TRAFFIC_W);
    u->layers_button = control(u->bar, "LAYERS", RIFT_MAP_LAYERS_W, on_layers, u);

    u->rail = plain(over);
    lv_obj_set_size(u->rail, RIFT_TOUCH_H, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(u->rail, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(u->rail, RIFT_MAP_GAP, 0);
    lv_obj_align(u->rail, LV_ALIGN_TOP_RIGHT, 0, 0);
    u->zoom_in = control(u->rail, "+", RIFT_TOUCH_H, on_zoom_in, u);
    u->zoom_out = control(u->rail, "\xE2\x88\x92", RIFT_TOUCH_H, on_zoom_out, u);
    u->fit_button = control(u->rail, "FIT", RIFT_TOUCH_H, on_fit, u);

    u->bm = rift_basemap_new();
    rift_basemap_apply(u->bm, &app->prefs);

    u->card = rift_map_card_create(u, over);
    u->route = rift_route_view_create(app, u->root);
    u->scope = rift_scope_view_create(app, u->root, u->traffic_button);
    return u->root;
}

void rift_map_view_destroy(struct rift_app *app)
{
    struct rift_map_ui *u = of(app);

    if (u) {
        rift_map_touch_stop(u);
        if (u->pulse) {
            lv_timer_delete(u->pulse);
        }
        /* Leaving RIFT, or CLOSE RIFT: the tile helper goes with the screen,
         * and the tiles it held with it. */
        rift_basemap_free(u->bm);
        u->bm = NULL;
        rift_route_view_destroy(u->route);
        rift_scope_view_destroy(u->scope);
        rift_map_card_destroy(u->card);
        rift_map_layers_destroy(u->layers);
        rift_map_finder_destroy(u->finder);
        free(u->lay);
        free(app->map);
        app->map = NULL;
    }
}

void rift_map_view_pump(struct rift_app *app, int64_t now_ms)
{
    struct rift_map_ui *u = of(app);
    char line[sizeof(u->bm_line)];
    char detail[sizeof(u->bm_detail)];
    int shown;

    if (!u) {
        return;
    }
    shown = app->section == RIFT_SEC_MAP && u->have_view;
    if (!shown) {
        rift_map_touch_stop(u);
    } else if (!u->was_shown) {
        /* Back on MAP: the packs on the device are looked for again
         * (directory names only), so a pack taken away or a drive put in
         * while another tab was up is what MAP now shows - the graticule
         * for a pack that has gone, not a helper sent to open nothing
         * (Unit A, 2026-12-01). */
        rift_basemap_apply(u->bm, &app->prefs);
        u->lay_ok = 0;
    }
    u->was_shown = shown;
    if (rift_basemap_pump(u->bm, shown ? &u->view : NULL, shown, now_ms)) {
        lv_obj_invalidate(u->canvas);
    }
    rift_basemap_words(u->bm, line, sizeof(line), detail, sizeof(detail));
    if (strcmp(line, u->bm_line) != 0 || strcmp(detail, u->bm_detail) != 0) {
        snprintf(u->bm_line, sizeof(u->bm_line), "%s", line);
        snprintf(u->bm_detail, sizeof(u->bm_detail), "%s", detail);
        lv_obj_invalidate(u->canvas);
        if (shown && u->sheet == RIFT_MAP_SHEET_LAYERS) {
            /* The sheet's words, now: this is the timer, not an event. */
            rift_map_layers_refresh(u->layers, 1);
        }
    }
}

void rift_map_view_shape(struct rift_app *app)
{
    struct rift_map_ui *u = of(app);

    if (!u) {
        return;
    }
    /* Landscape: the map, and a panel beside it. Portrait: under it. The
     * map takes whatever a panel leaves, and all of it when there is none. */
    lv_obj_set_flex_flow(u->root, app->wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    if (app->wide) {
        lv_obj_set_size(u->stage, 1, LV_PCT(100));
    } else {
        lv_obj_set_size(u->stage, LV_PCT(100), 1);
    }
    lv_obj_set_flex_grow(u->stage, 1);
    rift_route_view_shape(u->route, app->wide);
    rift_scope_view_shape(u->scope, app->wide);
    rift_map_card_shape(u->card, app->wide);
    rift_map_layers_shape(u->layers, app->wide);
    rift_map_finder_shape(u->finder, app->wide);
    u->ui_stamp++;
    /* Fitted again against the new shape (from the refresh, outside the
     * layout pass), unless the reader has moved it - then the centre and
     * scale are kept for the new size. */
    if (!u->moved) {
        u->have_view = 0;
    }
}

/* ---- refresh ------------------------------------------------------------------------- */

static void lit(lv_obj_t *b, int on, int *was)
{
    if (on != *was) {
        *was = on;
        rift_form_chosen(b, on);
    }
}

void rift_map_view_refresh(struct rift_app *app)
{
    struct rift_map_ui *u = of(app);
    const struct rift_model *m;
    const struct rift_node *shown;
    int32_t w;
    int32_t h;
    int located;
    int mode;

    if (!u) {
        return;
    }
    m = &app->model;
    located = rift_map_located(m);
    /* TRAFFIC reads MeshCore's receive log: not on UMSHNO, where it is
     * turned off and its button not shown. */
    if (rift_model_is_umsh(m)) {
        if (rift_scope_view_on(app)) {
            rift_scope_view_set(app, 0);
        }
        lv_obj_add_flag(u->traffic_button, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(u->traffic_button, LV_OBJ_FLAG_HIDDEN);
    }
    /* TRAFFIC's panel in place of the card while it is on (a route draft
     * kept under it is neither refreshed nor shown); else the builder's.
     * First, since either takes its share of MAP from the map. */
    {
        unsigned scope = rift_scope_view_refresh(u->scope);
        unsigned drawn = rift_scope_view_on(app) ? u->drawn_route : rift_route_view_refresh(u->route);

        if (drawn != u->drawn_route || scope != u->drawn_scope) {
            u->drawn_route = drawn;
            u->drawn_scope = scope;
            lv_obj_invalidate(u->canvas);
        }
    }
    mode = rift_route_view_active(app) || rift_scope_view_on(app);
    /* A gutter round the map and the panel while they share MAP; none when
     * the map has it all. Set on a change only: a refresh every second
     * restyles nothing. */
    if (mode != u->shared) {
        u->shared = mode;
        lv_obj_set_style_pad_all(u->root, mode ? RIFT_MAP_EDGE : 0, 0);
        lv_obj_set_style_pad_gap(u->root, mode ? RIFT_MAP_EDGE : 0, 0);
    }

    shown = mode || u->sheet != RIFT_MAP_SHEET_NONE ? NULL : rift_map_ui_shown(u);
    rift_map_layers_refresh(u->layers, u->sheet == RIFT_MAP_SHEET_LAYERS);
    rift_map_finder_refresh(u->finder, u->sheet == RIFT_MAP_SHEET_FIND);
    if (rift_map_card_refresh(u->card, shown)) {
        u->ui_stamp++;
        lv_obj_invalidate(u->canvas);
    }
    lit(u->find_button, u->sheet == RIFT_MAP_SHEET_FIND, &u->find_painted);
    /* LAYERS is lit while its sheet is open, and while a filter it set is hiding nodes. */
    lit(u->layers_button, u->sheet == RIFT_MAP_SHEET_LAYERS || rift_map_filter_active(&u->filter),
        &u->layers_painted);

    lv_obj_update_layout(u->root);
    w = lv_obj_get_content_width(u->canvas);
    h = lv_obj_get_content_height(u->canvas);
    if (w > 1 && h > 1) {
        if (!u->have_view || (!u->moved && located != u->located)) {
            struct rift_map_inset in;

            rift_map_ui_inset(u, &in, 0);
            rift_map_fit_nodes_in(&u->view, m, NULL, 0, w, h, &in);
            u->have_view = 1;
            u->located = located;
            lv_obj_invalidate(u->canvas);
        } else if (w != u->view.w || h != u->view.h) {
            rift_map_resize(&u->view, w, h);
            lv_obj_invalidate(u->canvas);
        }
    }
    /* A repaint only when something drawn changed: a node, or the selection. */
    if (m->seq != u->drawn_seq || strcmp(u->drawn_sel, app->have_selected ? app->selected : "") != 0) {
        u->drawn_seq = m->seq;
        snprintf(u->drawn_sel, sizeof(u->drawn_sel), "%s", app->have_selected ? app->selected : "");
        /* Another node picked elsewhere (NODES, NET): its card is not the closed one's. */
        if (app->have_selected && strcmp(app->selected, u->closed) != 0) {
            u->closed[0] = '\0';
        }
        lv_obj_invalidate(u->canvas);
    }
    rift_form_show(u->empty, located == 0);
    rift_map_pulse_check(u);
}

/* ---- for the rest of RIFT ------------------------------------------------------------- */

void rift_map_view_place(struct rift_app *app, const struct rift_map_view *view)
{
    struct rift_map_ui *u = of(app);

    if (u && view) {
        rift_map_touch_stop(u);
        u->view = *view;
        u->have_view = 1;
        u->moved = 1; /* placed by a reader's press: kept like a pan */
        lv_obj_invalidate(u->canvas);
    }
}

int rift_map_view_fit_nodes(struct rift_app *app, const int *which, int count)
{
    struct rift_map_ui *u = of(app);
    struct rift_map_view fitted;
    struct rift_map_inset in;

    if (!u || !u->have_view) {
        return 0;
    }
    rift_map_ui_inset(u, &in, 0);
    if (rift_map_fit_nodes_in(&fitted, &app->model, which, count, u->view.w, u->view.h, &in) <= 0) {
        return 0;
    }
    rift_map_view_place(app, &fitted);
    return 1;
}

int rift_map_view_key(struct rift_app *app, uint32_t key)
{
    struct rift_map_ui *u = of(app);

    if (!u || app->section != RIFT_SEC_MAP) {
        return 0;
    }
    if (u->sheet == RIFT_MAP_SHEET_FIND) {
        return rift_map_finder_key(u->finder, key);
    }
    if (key == LV_KEY_ESC) {
        return rift_map_view_back(app);
    }
    if (u->sheet != RIFT_MAP_SHEET_NONE) {
        return 0;
    }
    if (key == '/') {
        rift_map_ui_sheet(u, RIFT_MAP_SHEET_FIND);
        return 1;
    }
    return rift_map_touch_key(u, key);
}

int rift_map_view_back(struct rift_app *app)
{
    struct rift_map_ui *u = of(app);

    if (!u || app->section != RIFT_SEC_MAP) {
        return 0;
    }
    /* One step at a time: a sheet, then the card. */
    if (u->sheet != RIFT_MAP_SHEET_NONE) {
        if (u->sheet == RIFT_MAP_SHEET_FIND) {
            return rift_map_finder_key(u->finder, LV_KEY_ESC);
        }
        rift_map_ui_sheet(u, RIFT_MAP_SHEET_NONE);
        return 1;
    }
    if (!rift_route_view_active(app) && !rift_scope_view_on(app) && rift_map_ui_shown(u)) {
        snprintf(u->closed, sizeof(u->closed), "%s", app->selected);
        lv_obj_invalidate(u->canvas);
        rift_app_refresh(app);
        return 1;
    }
    return 0;
}

/* ---- for the tests -------------------------------------------------------------------- */

struct rift_scope_view *rift_map_view_scope(const struct rift_app *app)
{
    return of(app) ? of(app)->scope : NULL;
}

struct rift_route_view *rift_map_view_route(const struct rift_app *app)
{
    return of(app) ? of(app)->route : NULL;
}

struct rift_basemap *rift_map_view_basemap(const struct rift_app *app)
{
    return of(app) ? of(app)->bm : NULL;
}

int rift_map_view_tiles_drawn(const struct rift_app *app)
{
    return of(app) ? of(app)->tiles_drawn : 0;
}

int rift_map_view_attribution(const struct rift_app *app, lv_area_t *at)
{
    if (!of(app) || !of(app)->attribution_drawn) {
        return 0;
    }
    if (at) {
        *at = of(app)->attribution_at;
    }
    return 1;
}

const char *rift_map_view_basemap_line(const struct rift_app *app)
{
    return of(app) ? of(app)->bm_line : "";
}

lv_obj_t *rift_map_view_canvas(const struct rift_app *app)
{
    return of(app) ? of(app)->canvas : NULL;
}

const struct rift_map_view *rift_map_view_geometry(const struct rift_app *app)
{
    return (of(app) && of(app)->have_view) ? &of(app)->view : NULL;
}

int rift_map_view_markers(const struct rift_app *app)
{
    return of(app) ? of(app)->markers : 0;
}

unsigned rift_map_view_draws(const struct rift_app *app)
{
    return of(app) ? of(app)->draws : 0;
}

const struct rift_map_layout *rift_map_view_layout(const struct rift_app *app)
{
    return of(app) ? rift_map_draw_layout(of(app)) : NULL;
}

void rift_map_view_stats(const struct rift_app *app, struct rift_map_view_stats *s)
{
    const struct rift_map_ui *u = of(app);

    memset(s, 0, sizeof(*s));
    if (u) {
        s->marks = u->marks;
        s->clusters = u->clusters;
        s->names = u->names;
        s->layouts = u->layouts;
        s->glides = u->glides;
        s->gliding = u->glide != NULL;
        s->pulses = u->pulses;
        s->pulsing = u->pulse != NULL;
        s->draw_ms = u->draw_ms;
    }
}

struct rift_map_filter *rift_map_view_filter(const struct rift_app *app)
{
    return of(app) ? &of(app)->filter : NULL;
}

lv_obj_t *rift_map_view_part(const struct rift_app *app, enum rift_map_part part)
{
    const struct rift_map_ui *u = of(app);

    if (!u) {
        return NULL;
    }
    switch (part) {
    case RIFT_MAP_PART_STAGE:
        return u->stage;
    case RIFT_MAP_PART_BAR:
        return u->bar;
    case RIFT_MAP_PART_RAIL:
        return u->rail;
    case RIFT_MAP_PART_CARD:
        return rift_map_card_obj(u->card);
    case RIFT_MAP_PART_LAYERS:
        return rift_map_layers_obj(u->layers);
    case RIFT_MAP_PART_FIND:
        return rift_map_finder_obj(u->finder);
    }
    return NULL;
}
