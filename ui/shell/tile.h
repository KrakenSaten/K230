/*
 * The door tile (DS §69): the one widget every place on the launcher is -
 * an app, a folder, an empty favorite - and the one a future shell page that
 * shows apps should use.
 *
 * A tile is a picture with a name on its foot:
 *
 *   picture  ui/assets/doors/<art>.bin, RGB565, exactly the tile's size and
 *            square cornered (tools/design/gen_launcher_art.py draws them,
 *            gen_doors_ui.py converts them). Read when the tile is made and
 *            released by tile_release() once the object is gone; nothing is
 *            scaled or blended to draw it.
 *   corners  rounded here, by painting the launcher's ground over the four
 *            corner ears after the picture - so one file serves every theme
 *            and the ground can change live.
 *   name     live text, in the shell's own face, over the picture's dark
 *            foot: as large as the text size asks for and the tile's width
 *            allows, stepping down a size before it would be cut short.
 *   states   held or focused: a 3 px frame inside the tile, in the theme's
 *            focus colour, and the picture lifts while held. No animation.
 *
 * A tile whose picture is missing, damaged or not its size is still a whole
 * tile: the theme's surface, the app's own 32 px mask (or a symbol) where
 * the subject would be, and the same name. That is logged once per tile and
 * is never an error.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOORS_TILE_H
#define DOORS_TILE_H

#include "lvgl.h"
#include "pos_styles.h"

#include <stdbool.h>

#define TILE_W 168      /* a door */
#define TILE_H 220
#define TILE_HERO_W 258 /* a hero: the same height, half the wall wide */
#define TILE_GAP 12     /* between tiles on a wall */

struct tile_spec {
    int32_t x;
    int32_t y;
    int32_t w; /* TILE_W or TILE_HERO_W; any other size gets the drawn tile */
    int32_t h;
    const char *art;            /* the picture's art name ("tile-rift"), or NULL */
    const char *name;           /* the name on the foot, or NULL */
    const char *count;          /* a short figure at the foot's right ("9"), or NULL */
    const lv_image_dsc_t *mask; /* the drawn tile's subject: a 32 px A8 mask, */
    const char *symbol;         /* or an LV_SYMBOL_* when there is none */
    enum pos_env_hue hue;       /* the app's family: Neon's rim */
    bool dim;                   /* a place rather than an app (an empty favorite, Clear) */
    /* The tile stands on a picture, not on the launcher's ground colour: a
     * rounded tile's corners are then cut out of its own picture (slower
     * than painting the ground over them, so only where it is needed). */
    bool open_ground;
};

struct tile {
    lv_obj_t *obj;       /* the tile: the touch target, w x h */
    lv_obj_t *label;     /* its name, or NULL */
    lv_image_dsc_t *art; /* owned; NULL for a drawn tile */
};

/* Make a tile under parent. Always succeeds; out->art says whether its
 * picture was there. The caller adds its own events to out->obj. */
void tile_create(lv_obj_t *parent, const struct tile_spec *spec, struct tile *out);
/* Release the picture. After the object is deleted: nothing may still draw
 * an image that has been released. */
void tile_release(struct tile *t);

/* The art name of an app's or a folder's tile: "tile-<id>", or "hero-<id>"
 * for the wide one. -1 when it does not fit. */
int tile_art_name(const char *id, bool hero, char *out, size_t out_len);

#endif
