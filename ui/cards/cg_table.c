/*
 * Card games: the Lamplight table. See cg_table.h.
 *
 * Copyright (c) 2026 Doors authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cg_table.h"

#include "cg_cloth.h"
#include "cg_deck.h"
#include "pos_styles.h"

#include <stdlib.h>
#if defined(CG_MOTION_TRACE) && CG_MOTION_TRACE
#include <stdio.h>
#include <time.h>
#endif
#include <string.h>

/* The table's inks are the theme engine's Lamplight palette (pos_styles.h):
 * no colour is written here. */
static enum pos_cards_ink ink_of(enum cg_table_ink ink)
{
    switch (ink) {
    case CG_INK_GOLD:
        return POS_CARDS_GOLD;
    case CG_INK_DIM:
        return POS_CARDS_DIM;
    case CG_INK_DARK:
        return POS_CARDS_DARK;
    case CG_INK_ROOM:
        return POS_CARDS_ROOM;
    case CG_INK_IVORY:
    default:
        return POS_CARDS_IVORY;
    }
}

lv_color_t cg_table_ink(enum cg_table_ink ink)
{
    return pos_cards_color(ink_of(ink));
}

/* ---- the cloth ------------------------------------------------------------------ */

/* A cloth's two inks: lit under the lamp (deep 0) and deep away from it. */
static enum pos_cards_ink cloth_ink(int kind, int deep)
{
    return (enum pos_cards_ink)(POS_CARDS_CLARET + 2 * kind + (deep ? 1 : 0));
}

#define CLOTHS 3

struct cloth {
    int kind, w, h;
    uint16_t *px;
    lv_image_dsc_t image;
    uint32_t last;
};

static struct cloth cloths[CLOTHS];
static uint32_t cloth_clock;

static struct cloth *cloth_for(enum cg_cloth_kind kind, int w, int h)
{
    struct cloth *slot = &cloths[0];
    struct cg_cloth lamp;
    int i;

    for (i = 0; i < CLOTHS; i++) {
        if (cloths[i].px && cloths[i].kind == (int)kind && cloths[i].w == w && cloths[i].h == h) {
            cloths[i].last = ++cloth_clock;
            return &cloths[i];
        }
        if (!cloths[i].px || (slot->px && cloths[i].last < slot->last)) {
            slot = &cloths[i];
        }
    }
    free(slot->px);
    memset(slot, 0, sizeof(*slot));
    slot->px = malloc((size_t)w * h * 2);
    if (!slot->px) {
        return NULL;
    }
    lamp.lit = pos_cards_rgb(cloth_ink(kind, 0));
    lamp.deep = pos_cards_rgb(cloth_ink(kind, 1));
    lamp.cx = w / 2;
    lamp.cy = h * 45 / 100;
    lamp.rx = w * 88 / 100;
    lamp.ry = h * 78 / 100;
    lamp.grain = 3;
#if defined(CG_MOTION_TRACE) && CG_MOTION_TRACE
    {
        struct timespec a, b;

        clock_gettime(CLOCK_MONOTONIC, &a);
        cg_cloth_render(slot->px, w, h, w, &lamp);
        clock_gettime(CLOCK_MONOTONIC, &b);
        printf("cards-cloth: %dx%d in %ld ms, %u kB\n", w, h,
               (long)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000), (unsigned)(w * h * 2 / 1024));
        fflush(stdout);
    }
#else
    cg_cloth_render(slot->px, w, h, w, &lamp);
#endif
    slot->kind = (int)kind;
    slot->w = w;
    slot->h = h;
    slot->last = ++cloth_clock;
    slot->image.header.magic = LV_IMAGE_HEADER_MAGIC;
    slot->image.header.cf = LV_COLOR_FORMAT_RGB565;
    slot->image.header.w = (uint32_t)w;
    slot->image.header.h = (uint32_t)h;
    slot->image.header.stride = (uint32_t)w * 2;
    slot->image.data = (const uint8_t *)slot->px;
    slot->image.data_size = (uint32_t)w * h * 2;
    return slot;
}

static lv_opa_t night_opa;

void cg_table_set_night(int night)
{
    night_opa = night ? LV_OPA_50 : 0;
    cg_deck_set_dim(night_opa);
}

int cg_table_cloth(lv_layer_t *layer, const lv_area_t *coords, enum cg_cloth_kind kind)
{
    int w = lv_area_get_width(coords);
    int h = lv_area_get_height(coords);
    lv_draw_image_dsc_t dsc;
    lv_draw_rect_dsc_t flat;
    struct cloth *c;

    if (!layer || kind < 0 || kind >= CG_CLOTH_KINDS || w <= 0 || h <= 0) {
        return 0;
    }
    c = cloth_for(kind, w, h);
    if (c) {
        lv_draw_image_dsc_init(&dsc);
        dsc.src = &c->image;
        lv_draw_image(layer, &dsc, coords);
    } else {
        /* No memory for the lamp: the cloth's own deep colour, flat. */
        lv_draw_rect_dsc_init(&flat);
        flat.bg_color = pos_cards_color(cloth_ink(kind, 1));
        flat.bg_opa = LV_OPA_COVER;
        lv_draw_rect(layer, &flat, coords);
    }
    if (night_opa) {
        lv_draw_rect_dsc_init(&flat);
        flat.bg_color = pos_cards_color(POS_CARDS_SHADE);
        flat.bg_opa = night_opa;
        lv_draw_rect(layer, &flat, coords);
    }
    return c != NULL;
}

void cg_table_purge(void)
{
    int i;

    for (i = 0; i < CLOTHS; i++) {
        free(cloths[i].px);
        memset(&cloths[i], 0, sizeof(cloths[i]));
    }
}

size_t cg_table_bytes(void)
{
    size_t sum = 0;
    int i;

    for (i = 0; i < CLOTHS; i++) {
        if (cloths[i].px) {
            sum += (size_t)cloths[i].w * cloths[i].h * 2;
        }
    }
    return sum;
}

/* ---- chips ---------------------------------------------------------------------- */

static void ring(lv_layer_t *layer, int cx, int cy, int r, lv_color_t fill, lv_color_t line, int line_w, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r };

    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = fill;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_color = line;
    dsc.border_width = line_w;
    dsc.border_opa = opa;
    lv_draw_rect(layer, &dsc, &a);
}

static void chip(lv_layer_t *layer, int cx, int cy, int d, enum pos_cards_ink body, enum pos_cards_ink rim)
{
    int r = d / 2;
    lv_color_t shade = pos_cards_color(POS_CARDS_SHADE);
    lv_color_t b = lv_color_mix(shade, pos_cards_color(body), night_opa);
    lv_color_t e = lv_color_mix(shade, pos_cards_color(rim), night_opa);

    /* Its shadow on the chip or cloth below, then the chip. */
    ring(layer, cx, cy + 2, r, shade, shade, 0, LV_OPA_TRANSP);
    ring(layer, cx, cy, r, b, e, d >= 28 ? 3 : 2, LV_OPA_COVER);
    ring(layer, cx, cy, r * 58 / 100, b, e, 1, LV_OPA_70);
}

int cg_table_chips(lv_layer_t *layer, int cx, int base_y, uint32_t amount, int d)
{
    static const struct {
        uint32_t value;
        enum pos_cards_ink body, rim;
    } kinds[] = { { 500, POS_CARDS_CHIP_500, POS_CARDS_CHIP_500_RIM },
                  { 100, POS_CARDS_CHIP_100, POS_CARDS_CHIP_100_RIM },
                  { 50, POS_CARDS_CHIP_50, POS_CARDS_CHIP_50_RIM },
                  { 10, POS_CARDS_CHIP_10, POS_CARDS_CHIP_10_RIM } };
    int count[4];
    int stacks = 0;
    int lift = d / 6 < 3 ? 3 : d / 6;
    int gap = d / 8;
    int width, x, i, k;

    if (!layer || d < 12 || amount == 0) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        count[i] = (int)(amount / kinds[i].value);
        amount -= (uint32_t)count[i] * kinds[i].value;
        /* A tall stack reads as "many": eight is enough to say it. */
        if (count[i] > 8) {
            count[i] = 8;
        }
        stacks += count[i] > 0;
    }
    if (stacks == 0) {
        return 0;
    }
    width = stacks * d + (stacks - 1) * gap;
    x = cx - width / 2 + d / 2;
    for (i = 0; i < 4; i++) {
        if (count[i] == 0) {
            continue;
        }
        for (k = 0; k < count[i]; k++) {
            chip(layer, x, base_y - d / 2 - k * lift, d, kinds[i].body, kinds[i].rim);
        }
        x += d + gap;
    }
    return width;
}

void cg_table_chips_reach(int d, int *half_w, int *height)
{
    int lift = d / 6 < 3 ? 3 : d / 6;

    if (half_w) {
        *half_w = (4 * d + 3 * (d / 8)) / 2 + 2;
    }
    if (height) {
        *height = d + 7 * lift + 4;
    }
}

/* ---- the controls --------------------------------------------------------------- */

void cg_table_style_room(lv_obj_t *obj)
{
    if (obj) {
        pos_cards_obj_paint(obj, POS_PAINT_BG, POS_CARDS_ROOM, 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
}

void cg_table_style_text(lv_obj_t *label, enum cg_table_ink ink)
{
    if (label) {
        pos_cards_obj_paint(label, POS_PAINT_TEXT, ink_of(ink), 0);
    }
}

void cg_table_style_hud(lv_obj_t *panel, lv_obj_t *label, lv_obj_t *value)
{
    if (panel) {
        lv_obj_set_style_bg_opa(panel, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_opa(panel, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_opa(panel, LV_OPA_TRANSP, 0);
    }
    cg_table_style_text(label, CG_INK_DIM);
    cg_table_style_text(value, CG_INK_IVORY);
}

void cg_table_style_button(lv_obj_t *button, int primary, int enabled)
{
    lv_obj_t *label;

    if (!button) {
        return;
    }
    label = lv_obj_get_child(button, 0);
    /* Over the DS roles in both states they style. */
    {
        static const lv_style_selector_t states[] = { 0, LV_STATE_DISABLED };
        size_t i;

        for (i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
            lv_style_selector_t sel = states[i];

            lv_obj_set_style_radius(button, 16, sel);
            lv_obj_set_style_shadow_opa(button, LV_OPA_TRANSP, sel);
            pos_cards_obj_paint(button, POS_PAINT_BG, primary ? POS_CARDS_IVORY : POS_CARDS_ROOM, sel);
            lv_obj_set_style_bg_opa(button, primary ? LV_OPA_COVER : LV_OPA_TRANSP, sel);
            pos_cards_obj_paint(button, POS_PAINT_BORDER, POS_CARDS_IVORY, sel);
            lv_obj_set_style_border_width(button, 2, sel);
            lv_obj_set_style_border_opa(button, primary ? LV_OPA_TRANSP : LV_OPA_70, sel);
            lv_obj_set_style_opa(button, enabled ? LV_OPA_COVER : LV_OPA_40, sel);
        }
    }
    cg_table_style_text(label, primary ? CG_INK_DARK : CG_INK_IVORY);
}
