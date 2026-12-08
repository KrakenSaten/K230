/*
 * The door tile. See tile.h.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "tile.h"

#include "art.h"
#include "pocketlog/pocketlog.h"
#include "pos_theme.h"

#include <stdio.h>

#define NAME_PAD_X 12
#define NAME_PAD_BOTTOM 10
#define HERO_PAD_X 14
#define HERO_PAD_BOTTOM 12
#define COUNT_GAP 8
/* The corner ears: a ring this wide, drawn round the tile with its inner
 * edge on the tile's rounded outline. Only what falls inside the tile is
 * drawn (the layer clips to it), which is exactly the four ears. Wide
 * enough to reach the square corner: radius * (sqrt 2 - 1) < 6. */
#define EAR_W 7

int tile_art_name(const char *id, bool hero, char *out, size_t out_len)
{
    int n = snprintf(out, out_len, "%s-%s", hero ? "hero" : "tile", id ? id : "");

    return (id && id[0] && n > 0 && (size_t)n < out_len) ? 0 : -1;
}

/* After the tile and everything in it: the ground over the corner ears. */
static void on_draw_post(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t d;
    lv_area_t a;

    lv_obj_get_coords(obj, &a);
    lv_area_increase(&a, EAR_W, EAR_W);
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_TRANSP;
    d.border_color = pos_launch_ground();
    d.border_opa = LV_OPA_COVER;
    d.border_width = EAR_W;
    d.border_side = LV_BORDER_SIDE_FULL;
    d.radius = pos_tile_radius() + EAR_W;
    lv_draw_rect(layer, &d, &a);
}

static const lv_font_t *font_of(enum pos_style_role role)
{
    lv_style_value_t v;

    return lv_style_get_prop(pos_style(role), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND ? v.ptr : NULL;
}

/* The name's style: the size the text size asks for, or the next one down
 * that holds the whole name in `room` pixels; the smallest when none does
 * (the label then ends in "..."). */
static enum pos_style_role name_role(const char *name, bool hero, int32_t room)
{
    static const enum pos_style_role steps[] = { POS_STYLE_TILE_NAME_28, POS_STYLE_TILE_NAME_24,
                                                 POS_STYLE_TILE_NAME_20 };
    /* Small, Medium, Large: a door's name 20, 24, 24; a hero's 24, 28, 28. */
    static const int first[2][POS_TEXT_SIZE_COUNT] = { { 2, 1, 1 }, { 1, 0, 0 } };
    enum pos_text_size size = pos_theme_current_text_size();
    int k = first[hero ? 1 : 0][(size >= 0 && size < POS_TEXT_SIZE_COUNT) ? size : 0];

    for (; k < 2; k++) {
        const lv_font_t *f = font_of(steps[k]);
        lv_point_t sz;

        if (!f) {
            continue;
        }
        lv_text_get_size(&sz, name, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= room) {
            break;
        }
    }
    return steps[k];
}

void tile_create(lv_obj_t *parent, const struct tile_spec *spec, struct tile *out)
{
    bool hero = spec->w >= TILE_HERO_W;
    int32_t pad_x = hero ? HERO_PAD_X : NAME_PAD_X;
    int32_t pad_b = hero ? HERO_PAD_BOTTOM : NAME_PAD_BOTTOM;
    int32_t room = spec->w - 2 * pad_x;
    lv_obj_t *o;

    out->label = NULL;
    out->art = spec->art ? art_load(spec->art) : NULL;
    if (out->art && ((int32_t)out->art->header.w != spec->w || (int32_t)out->art->header.h != spec->h ||
                     out->art->header.cf != LV_COLOR_FORMAT_RGB565)) {
        LOG_WARN("tile: %s is %ux%u, format %u; its tile is %dx%d RGB565; drawing the tile instead", spec->art,
                 (unsigned)out->art->header.w, (unsigned)out->art->header.h, (unsigned)out->art->header.cf,
                 (int)spec->w, (int)spec->h);
        art_free(out->art);
        out->art = NULL;
    }

    out->obj = lv_obj_create(parent);
    lv_obj_remove_style_all(out->obj);
    /* Not click-focusable: LVGL would leave a tapped object in the focused
     * state, and the frame of a tile that was tapped would still be drawn
     * when its app closes. The frame is the keys' (the launcher sets the
     * state) and a held finger's, and nothing else's. */
    lv_obj_remove_flag(out->obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_flag(out->obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_STATE_TRICKLE);
    lv_obj_set_pos(out->obj, spec->x, spec->y);
    lv_obj_set_size(out->obj, spec->w, spec->h);
    lv_obj_set_ext_click_area(out->obj, 0);
    pos_style_add(out->obj, POS_STYLE_TILE, 0);
    lv_obj_add_style(out->obj, pos_style_tile_family(spec->hue), 0);
    /* The same frame for the keys' focus and a held finger. */
    pos_style_add(out->obj, POS_STYLE_TILE_FRAME, LV_STATE_FOCUSED);
    pos_style_add(out->obj, POS_STYLE_TILE_FRAME, LV_STATE_PRESSED);
    if (pos_tile_radius() > 0 && !spec->open_ground) {
        lv_obj_add_event_cb(out->obj, on_draw_post, LV_EVENT_DRAW_POST, NULL);
    }

    if (out->art) {
        o = lv_image_create(out->obj);
        lv_obj_remove_style_all(o);
        if (spec->open_ground) {
            lv_obj_set_style_radius(o, pos_tile_radius(), 0);
        }
        pos_style_add(o, POS_STYLE_TILE_ART, 0);
        pos_style_add(o, POS_STYLE_TILE_ART_PRESSED, LV_STATE_PRESSED);
        lv_image_set_src(o, out->art);
        lv_obj_set_pos(o, 0, 0);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    } else if (spec->mask) {
        /* The app's own 32 px mask at twice its size, where the subject of
         * a picture stands. */
        o = lv_image_create(out->obj);
        lv_obj_remove_style_all(o);
        pos_style_add(o, POS_STYLE_TILE_SYMBOL, 0);
        lv_image_set_src(o, spec->mask);
        lv_image_set_scale(o, 512);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(o, LV_ALIGN_CENTER, 0, -spec->h * 7 / 100);
    } else if (spec->symbol) {
        o = lv_label_create(out->obj);
        lv_label_set_text(o, spec->symbol);
        pos_style_add(o, POS_STYLE_SYMBOL_LARGE, 0);
        pos_style_add(o, POS_STYLE_TILE_SYMBOL, 0);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(o, LV_ALIGN_CENTER, 0, -spec->h * 7 / 100);
    } else {
        o = NULL;
    }
    if (o && spec->dim) {
        lv_obj_set_style_opa(o, LV_OPA_70, 0);
    }

    if (spec->count && spec->count[0]) {
        lv_point_t sz;

        o = lv_label_create(out->obj);
        pos_style_add(o, POS_STYLE_TILE_COUNT, 0);
        lv_label_set_text(o, spec->count);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(o, LV_ALIGN_BOTTOM_RIGHT, -pad_x, -pad_b - 3);
        lv_text_get_size(&sz, spec->count, lv_obj_get_style_text_font(o, LV_PART_MAIN), 0, 0, LV_COORD_MAX,
                         LV_TEXT_FLAG_NONE);
        room -= sz.x + COUNT_GAP;
    }
    if (spec->name && spec->name[0]) {
        o = lv_label_create(out->obj);
        out->label = o;
        pos_style_add(o, name_role(spec->name, hero, room), 0);
        lv_label_set_text(o, spec->name);
        /* One line: a name wider than its tile ends in "..." on that line. */
        lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(o, room);
        lv_obj_set_height(o, lv_font_get_line_height(lv_obj_get_style_text_font(o, LV_PART_MAIN)));
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(o, LV_ALIGN_BOTTOM_LEFT, pad_x, -pad_b);
        if (spec->dim) {
            lv_obj_set_style_opa(o, LV_OPA_70, 0);
        }
    }
}

void tile_release(struct tile *t)
{
    art_free(t->art);
    t->art = NULL;
}
