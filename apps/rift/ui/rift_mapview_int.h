/*
 * MAP's own state, shared by the files that make the screen up
 * (rift_mapview.h says what the screen is):
 *
 *   rift_mapview.c     the screen: its parts, their places, the refresh
 *   rift_map_draw.c    what the canvas draws
 *   rift_map_touch.c   a finger on the map, the zoom buttons, the keys
 *   rift_map_card.c    the selected node's card
 *   rift_map_layers.c  the LAYERS sheet: which map, what is shown, the key
 *   rift_map_finder.c  the FIND sheet
 *
 * Nothing outside apps/rift/ui includes this.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_MAPVIEW_INT_H
#define RIFT_MAPVIEW_INT_H

#include "rift_basemap.h"
#include "rift_maplay.h"
#include "rift_mapview.h"

/* The controls floating over the map: their distance from its edge and
 * from each other, and the three in the bar. */
#define RIFT_MAP_EDGE 12
#define RIFT_MAP_GAP 8
#define RIFT_MAP_FIND_W 96
#define RIFT_MAP_TRAFFIC_W 132
#define RIFT_MAP_LAYERS_W 120
/* A sheet (LAYERS, FIND) and the node's card beside the map in landscape. */
#define RIFT_MAP_SHEET_W 420
/* A sheet's share of the map's height in portrait. */
#define RIFT_MAP_SHEET_H_PCT 62
/* The strip along the map's bottom edge the scale and the attribution take. */
#define RIFT_MAP_FOOT_H 34

enum rift_map_sheet_kind {
    RIFT_MAP_SHEET_NONE = 0,
    RIFT_MAP_SHEET_LAYERS,
    RIFT_MAP_SHEET_FIND
};

struct rift_map_card;
struct rift_map_layers;
struct rift_map_finder;

struct rift_map_ui {
    struct rift_app *app;
    lv_obj_t *root;   /* the stage, and beside or under it TRAFFIC's and the builder's panels */
    lv_obj_t *stage;  /* the map, and everything that floats on it */
    lv_obj_t *canvas;
    lv_obj_t *empty;
    lv_obj_t *bar;
    lv_obj_t *find_button;
    lv_obj_t *traffic_button;
    lv_obj_t *layers_button;
    lv_obj_t *rail;
    lv_obj_t *zoom_out;
    lv_obj_t *zoom_in;
    lv_obj_t *fit_button;
    int find_painted;
    int layers_painted;

    struct rift_map_view view;
    int have_view;
    int moved;   /* a reader zoomed or panned: no refit on its own */
    int located; /* as last fitted */

    /* A press on the map (rift_map_touch.c). */
    lv_point_t press_at;
    lv_point_t press_last;
    int dragging;
    uint32_t move_tick;
    double vx; /* the drag's speed, pixels a millisecond, smoothed */
    double vy;
    lv_timer_t *glide;
    uint32_t glide_tick;
    uint32_t tap_tick; /* the last tap that selected nothing, for a double tap */
    lv_point_t tap_at;
    int have_tap;
    unsigned glides; /* started, for the tests */

    /* What is shown, and how it is laid out (rift_maplay.h). The layout is
     * kept from one draw to the next and made again only when what it was
     * made from changed. */
    struct rift_map_filter filter;
    struct rift_map_layout *lay;
    int lay_ok;
    struct rift_map_view lay_view;
    uint32_t lay_seq;
    unsigned lay_stamp;
    unsigned layouts;
    unsigned ui_stamp; /* bumped when a control that names are kept clear of moved */

    /* The node whose card the reader closed: no card and no ring for it
     * until it, or another, is picked again. */
    char closed[RIFT_KEY_HEX];

    uint32_t drawn_seq;
    char drawn_sel[RIFT_KEY_HEX];
    int markers;  /* located nodes in view, as last drawn */
    int marks;    /* markers drawn for them */
    int clusters;
    int names;
    unsigned draws;
    uint32_t draw_ms; /* the last whole draw */

    struct rift_basemap *bm;
    int tiles_drawn;
    int attribution_drawn;
    lv_area_t attribution_at;
    char bm_line[64];
    char bm_detail[200];

    struct rift_route_view *route;
    unsigned drawn_route;
    struct rift_scope_view *scope;
    unsigned drawn_scope;
    /* TRAFFIC's pulse along a path newly heard (rift_map_touch.c). */
    lv_timer_t *pulse;
    uint32_t pulse_tick;
    uint32_t pulse_for;
    unsigned pulses;

    enum rift_map_sheet_kind sheet;
    lv_obj_t *over;   /* what floats on the map is laid out in this */
    int was_shown;    /* MAP was the section shown at the last pump */
    int shared;       /* a panel has its share of MAP: the gutter is on; -1 not yet */
    struct rift_map_card *card;
    /* The sheets are built when first opened: a MAP nobody opened one on
     * carries neither. */
    struct rift_map_layers *layers;
    struct rift_map_finder *finder;
};

struct rift_map_ui *rift_map_ui_of(const struct rift_app *app);

/* ---- rift_mapview.c ---------------------------------------------------------------- */

/* Open a sheet, or close the one that is (RIFT_MAP_SHEET_NONE). */
void rift_map_ui_sheet(struct rift_map_ui *u, enum rift_map_sheet_kind kind);
/* The node the card and the ring are for: the selection, unless its card was closed. */
const struct rift_node *rift_map_ui_shown(const struct rift_map_ui *u);
/* What the floating parts cover of the stage, for fitting nodes into the
 * rest: the controls, the foot and an open sheet - and, with_card, the
 * node's card too (for bringing a marker out from under it; a fit of the
 * whole mesh does not shrink because a card is up). */
void rift_map_ui_inset(const struct rift_map_ui *u, struct rift_map_inset *in, int with_card);
/* Every located node back in view (FIT). */
void rift_map_ui_fit(struct rift_map_ui *u);
/* Select a node from the map or a sheet, and bring it into view when
 * `show` is set (a node found by name; a tapped marker is in view already). */
void rift_map_ui_pick(struct rift_map_ui *u, const struct rift_node *n, int show);
/* The reader moved the map: drawn again, and not refitted by itself. */
void rift_map_ui_moved(struct rift_map_ui *u);
/* A floating part of the given role: the screen's fill under a panel's rule. */
lv_obj_t *rift_map_ui_float(lv_obj_t *parent, const char *caption);
/* The map source and the filter changed by a sheet. */
void rift_map_ui_changed(struct rift_map_ui *u);

/* ---- rift_map_draw.c --------------------------------------------------------------- */

void rift_map_draw_event(lv_event_t *e);
/* The layout for the view as it is now (made again if it must be). */
const struct rift_map_layout *rift_map_draw_layout(struct rift_map_ui *u);
/* The filter in words, "" when it hides nothing: "REPEATERS · HEARD 1 H". */
void rift_map_filter_words(const struct rift_map_filter *f, char *out, size_t len);

/* ---- rift_map_touch.c -------------------------------------------------------------- */

void rift_map_touch_event(lv_event_t *e);
void rift_map_touch_zoom(struct rift_map_ui *u, int levels);
void rift_map_touch_stop(struct rift_map_ui *u);
int rift_map_touch_key(struct rift_map_ui *u, uint32_t key);
/* Start TRAFFIC's pulse when the path drawn is a newly heard packet's. */
void rift_map_pulse_check(struct rift_map_ui *u);
/* How far along the path the pulse is, 0..1000, or -1 when there is none. */
int rift_map_pulse_at(const struct rift_map_ui *u);

/* ---- rift_map_card.c --------------------------------------------------------------- */

struct rift_map_card *rift_map_card_create(struct rift_map_ui *u, lv_obj_t *parent);
void rift_map_card_destroy(struct rift_map_card *c);
void rift_map_card_shape(struct rift_map_card *c, int wide);
/* Shows the card for the node (NULL hides it). Returns 1 when its place or size changed. */
int rift_map_card_refresh(struct rift_map_card *c, const struct rift_node *n);
lv_obj_t *rift_map_card_obj(const struct rift_map_card *c);

/* ---- rift_map_layers.c ------------------------------------------------------------- */

struct rift_map_layers *rift_map_layers_create(struct rift_map_ui *u, lv_obj_t *parent);
void rift_map_layers_destroy(struct rift_map_layers *l);
void rift_map_layers_shape(struct rift_map_layers *l, int wide);
void rift_map_layers_refresh(struct rift_map_layers *l, int open);
lv_obj_t *rift_map_layers_obj(const struct rift_map_layers *l);

/* ---- rift_map_finder.c ------------------------------------------------------------- */

struct rift_map_finder *rift_map_finder_create(struct rift_map_ui *u, lv_obj_t *parent);
void rift_map_finder_destroy(struct rift_map_finder *f);
void rift_map_finder_shape(struct rift_map_finder *f, int wide);
void rift_map_finder_refresh(struct rift_map_finder *f, int open);
lv_obj_t *rift_map_finder_obj(const struct rift_map_finder *f);
int rift_map_finder_key(struct rift_map_finder *f, uint32_t key);

#endif
