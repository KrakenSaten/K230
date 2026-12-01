/*
 * MAP: the nodes that said where they are, on a map that has the whole
 * screen (docs/apps/RIFT.md, "MAP"). rift_map.h is the geometry,
 * rift_maplay.h which markers and names there are, rift_basemap.h the map
 * under them; the files that make the screen up are listed in
 * rift_mapview_int.h.
 *
 * THE MAP COMES FIRST. With nothing picked there is the map and, floating
 * on it, three controls at its top left (FIND, TRAFFIC, LAYERS), three down
 * its right edge (+, -, FIT), the scale and whose map it is along its foot.
 * Everything else comes when asked for and goes again:
 *
 *   a node's card      when its marker is tapped (or it is found, or picked
 *                      in NODES): who it is, how lately heard, where its
 *                      adverts say it is, MESSAGE / DETAIL / CENTRE
 *   LAYERS             which basemap, which nodes are shown, what the
 *                      markers mean, what the map is and is not
 *   FIND               a node by name or hash, and the map taken to it
 *   TRAFFIC, the route builder
 *                      their panels beside the map (landscape) or under it
 *                      (portrait), for as long as they are open
 *
 * One custom-drawn object is the whole map: a thousand nodes cost no LVGL
 * objects, and it is drawn again only when something on it changed.
 *
 * WHAT IT NEVER SAYS. A position is what a node's adverts claim, and the
 * card and the sheet say so; this device has none and none is drawn for it.
 * A marker's shape and fill are the node's advertised type and how lately
 * this device heard it - not reachability. An observed path (TRAFFIC) is
 * what one packet's bytes said, not a link; a planned route (the builder)
 * is a plan, not connectivity; and the lengths the builder gives are
 * between claimed positions. A filter hides nodes and the map says that it
 * does; nothing is ever placed that did not say where it is.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef RIFT_MAPVIEW_H
#define RIFT_MAPVIEW_H

#include "rift_app.h"
#include "rift_map.h"

lv_obj_t *rift_map_view_create(struct rift_app *app, lv_obj_t *parent);
void rift_map_view_destroy(struct rift_app *app);
void rift_map_view_shape(struct rift_app *app);
void rift_map_view_refresh(struct rift_app *app);
/* Every pass of the app's timer: the basemap's helper and its words. */
void rift_map_view_pump(struct rift_app *app, int64_t now_ms);
/* Put the map where a reader's press asked (TRAFFIC's SHOW PATH): kept like a pan. */
void rift_map_view_place(struct rift_app *app, const struct rift_map_view *view);
/* The same for some nodes (m->nodes[which[i]]): fitted into what the
 * floating parts leave clear of the map. 0 when none of them has a location. */
int rift_map_view_fit_nodes(struct rift_app *app, const int *which, int count);
/* A key while MAP is shown: arrows pan, + and - zoom, F fits, / finds, Esc
 * steps back. 1 when it was MAP's. */
int rift_map_view_key(struct rift_app *app, uint32_t key);
/* One step back - a sheet, then the card. 0 when there was none to take. */
int rift_map_view_back(struct rift_app *app);

/* ---- for the tests ---- */

enum rift_map_part {
    RIFT_MAP_PART_STAGE = 0,
    RIFT_MAP_PART_BAR,
    RIFT_MAP_PART_RAIL,
    RIFT_MAP_PART_CARD,
    RIFT_MAP_PART_LAYERS,
    RIFT_MAP_PART_FIND
};

/* What the last draw put on the map, and what has moved by itself. */
struct rift_map_view_stats {
    int marks;      /* markers drawn */
    int clusters;   /* of them, standing for several nodes */
    int names;
    unsigned layouts; /* layouts made so far */
    unsigned glides;  /* glides started so far */
    int gliding;
    unsigned pulses;
    int pulsing;
    uint32_t draw_ms; /* the last draw */
};

struct rift_map_layout;
struct rift_map_filter;

lv_obj_t *rift_map_view_canvas(const struct rift_app *app);
lv_obj_t *rift_map_view_part(const struct rift_app *app, enum rift_map_part part);
const struct rift_map_view *rift_map_view_geometry(const struct rift_app *app);
/* Located nodes in view as last drawn (each in a marker of its own or in a cluster). */
int rift_map_view_markers(const struct rift_app *app);
unsigned rift_map_view_draws(const struct rift_app *app);
const struct rift_map_layout *rift_map_view_layout(const struct rift_app *app);
void rift_map_view_stats(const struct rift_app *app, struct rift_map_view_stats *s);
struct rift_map_filter *rift_map_view_filter(const struct rift_app *app);
struct rift_basemap *rift_map_view_basemap(const struct rift_app *app);
int rift_map_view_tiles_drawn(const struct rift_app *app);
int rift_map_view_attribution(const struct rift_app *app, lv_area_t *at);
const char *rift_map_view_basemap_line(const struct rift_app *app);

#endif
