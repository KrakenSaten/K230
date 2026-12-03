/*
 * Fleet's art: everything on a board or a title that is a picture rather
 * than a widget - the five hulls seen from above, a shot's flight and what it
 * does to the water or the steel, the reticle, and the sonar disc.
 *
 * All of it is drawn, not stored: a few rectangles, triangles and lines a
 * hull, sized from the box it is given, so the same ship is right on the
 * 48 px board, the 51 x 40 one and the 20 px one beside it, and costs the
 * image no bytes. Colours are Fleet's inks and nothing else (pos_fleet_ink,
 * DS §63), so tests/style_lint.sh holds here as everywhere.
 *
 * Nothing here knows a board, a match or whose turn it is. A caller says
 * what to draw and where; what may be shown of an opponent's waters is the
 * grid's business (fleet_grid.c), which only ever asks for a hull it has
 * been told is sunk.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef POCKETFLEET_ART_H
#define POCKETFLEET_ART_H

#include "../engine/fleet_types.h"

#include "lvgl.h"

enum fleet_art_look {
    FLEET_ART_AFLOAT = 0,   /* yours, whole: steel on a dark deck */
    FLEET_ART_GHOST,        /* chosen while deploying: drawn in the sweep's teal */
    FLEET_ART_BAD,          /* a position that cannot be taken */
    FLEET_ART_WRECK,        /* theirs, sunk: all that is ever shown of it */
    FLEET_ART_LOST,         /* yours, sunk */
    FLEET_ART_PLATE,        /* a roster mark: flat, for a row of five */
    FLEET_ART_PLATE_OFF     /* the same, struck off */
};

/* One hull, bow towards increasing column (or row, when vertical), filling
 * the box of its cells. */
void fleet_art_ship(lv_layer_t *layer, const lv_area_t *box, enum fleet_ship ship, int vertical,
                    enum fleet_art_look look, lv_opa_t opa);

/* Marks that stay on a square. r is half the square's shorter side. */
void fleet_art_miss(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r);
/* A hit, burning: phase 0-255 turns the flame over, or -1 for a still one. */
void fleet_art_fire(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int phase);

/* One-shot effects, t running 0-1000 over the effect's life. */
void fleet_art_inbound(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int t, int theirs);
void fleet_art_splash(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int t);
void fleet_art_blast(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int t);

/* The reticle on the aimed square: four brackets, breathing by pulse 0-255. */
void fleet_art_reticle(lv_layer_t *layer, const lv_area_t *cell, int pulse, int armed);
/* Corner brackets round a box, for the hull being placed. */
void fleet_art_brackets(lv_layer_t *layer, const lv_area_t *box, lv_color_t color, int32_t arm,
                        int32_t width);

/* A sonar disc: range rings, bearing ticks, the sweep at sweep_deg with its
 * afterglow, and a few contacts that light as it passes. sweep_deg < 0 draws
 * it still. */
void fleet_art_sonar(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int sweep_deg,
                     lv_opa_t opa);
/* A filled or ringed circle. */
void fleet_art_disc(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, lv_color_t color,
                    lv_opa_t opa);
void fleet_art_ring(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int32_t width,
                    lv_color_t color, lv_opa_t opa);
void fleet_art_line(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                    int32_t width, lv_color_t color, lv_opa_t opa);

#endif
