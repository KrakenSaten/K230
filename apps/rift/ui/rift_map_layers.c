/*
 * MAP's LAYERS sheet: which map is under the nodes, which of the nodes are
 * shown, what the markers mean, and what the map is and is not - all the
 * words the old panel carried, a tap away instead of always in the way.
 * See rift_mapview.h; the providers are rift_mapsrc.h's.
 *
 * BASEMAP is a choice of three, the reader's own and kept (prefs.v1
 * `map_source`): ATLAS, an offline map pack on the card, offered only while
 * one is there; ONLINE, OpenStreetMap over the network, which only this
 * press ever turns on (basemap=1); GRID, the graticule alone. The one lit
 * is the one in use - a chosen pack that has gone leaves GRID lit.
 *
 * SHOW and HEARD hide nodes; they never add one. A map that shows less than
 * the mesh says so on the map itself (rift_map_draw.c), not only here.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_mapview_int.h"

#include "pocketlog/pocketlog.h"
#include "pos_styles.h"
#include "rift_form.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A choice's button: at least this wide, and this much either side of its word. */
#define CHOICE_W_MIN 104
#define CHOICE_PAD 16

enum { SRC_ATLAS = 0, SRC_ONLINE, SRC_GRID, SRC_COUNT };
enum { SHOW_ALL = 0, SHOW_REPEATERS, SHOW_COMPANIONS, SHOW_ROOMS, SHOW_SENSORS, SHOW_FAVOURITES, SHOW_COUNT };
enum { HEARD_ANY = 0, HEARD_12H, HEARD_1H, HEARD_COUNT };

struct rift_map_layers {
    struct rift_map_ui *u;
    lv_obj_t *obj;
    lv_obj_t *body;
    lv_obj_t *src[SRC_COUNT];
    lv_obj_t *src_note;
    lv_obj_t *show[SHOW_COUNT];
    lv_obj_t *heard[HEARD_COUNT];
    lv_obj_t *about;
    lv_obj_t *done;
    int src_lit[SRC_COUNT];
    int show_lit[SHOW_COUNT];
    int heard_lit[HEARD_COUNT];
    int atlas_offered; /* as last painted; -1 not yet */
    int packs;         /* found when the sheet was opened */
    int was_open;
};

static const unsigned show_role[SHOW_COUNT] = { 0, 1u << RIFT_ROLE_REPEATER, 1u << RIFT_ROLE_COMPANION,
                                                1u << RIFT_ROLE_ROOM, 1u << RIFT_ROLE_SENSOR, 0 };

static int index_of(lv_obj_t *const *list, int n, lv_obj_t *o)
{
    int i;

    for (i = 0; i < n; i++) {
        if (list[i] == o) {
            return i;
        }
    }
    return -1;
}

static void on_source(lv_event_t *e)
{
    struct rift_map_layers *l = lv_event_get_user_data(e);
    struct rift_app *a = l->u->app;
    int which = index_of(l->src, SRC_COUNT, lv_event_get_current_target(e));

    if (which < 0) {
        return;
    }
    /* The reader's choice, kept like the sound settings. Only ONLINE allows
     * the network, and choosing anything else takes that back. The helper
     * starts from the timer, never from this event. */
    a->prefs.map_source = which == SRC_ATLAS ? RIFT_MAP_CHOICE_ATLAS
                          : which == SRC_ONLINE ? RIFT_MAP_CHOICE_OSM
                                                : RIFT_MAP_CHOICE_GRID;
    a->prefs.basemap = which == SRC_ONLINE;
    rift_basemap_apply(l->u->bm, &a->prefs);
    a->prefs_saved = rift_store_save(&a->prefs) == 0;
    if (!a->prefs_saved) {
        LOG_WARN("rift: the basemap setting could not be stored at %s", rift_store_path());
    }
    LOG_INFO("rift: basemap %s", rift_basemap_source(l->u->bm) == RIFT_MAP_ATLAS ? "atlas pack"
                                 : rift_basemap_source(l->u->bm) == RIFT_MAP_OSM ? "openstreetmap"
                                                                                  : "off");
    rift_map_ui_changed(l->u);
}

static void on_show(lv_event_t *e)
{
    struct rift_map_layers *l = lv_event_get_user_data(e);
    struct rift_map_filter *f = &l->u->filter;
    int which = index_of(l->show, SHOW_COUNT, lv_event_get_current_target(e));

    if (which == SHOW_ALL) {
        f->roles = 0;
        f->favourites_only = 0;
    } else if (which == SHOW_FAVOURITES) {
        f->favourites_only = !f->favourites_only;
    } else if (which > 0) {
        f->roles ^= show_role[which];
        /* Every kind chosen is no choice of kind. */
        if (f->roles == ((1u << RIFT_ROLE_COUNT) - 1)) {
            f->roles = 0;
        }
    }
    rift_map_ui_changed(l->u);
}

static void on_heard(lv_event_t *e)
{
    struct rift_map_layers *l = lv_event_get_user_data(e);
    int which = index_of(l->heard, HEARD_COUNT, lv_event_get_current_target(e));

    if (which >= 0) {
        l->u->filter.heard = which;
        rift_map_ui_changed(l->u);
    }
}

static void on_done(lv_event_t *e)
{
    struct rift_map_layers *l = lv_event_get_user_data(e);

    rift_map_ui_sheet(l->u, RIFT_MAP_SHEET_NONE);
}

/* A row of choices, each as wide as its word and no narrower than a
 * finger, wrapping to another line when the sheet is not wide enough: at
 * the larger text sizes three words do not fit across the landscape sheet
 * (Unit A, 2026-12-01: REPEATERS and COMPANIONS were cut). */
static void row_of(struct rift_map_layers *l, lv_obj_t **out, const char *const *words, int n, lv_event_cb_t cb)
{
    lv_obj_t *row = lv_obj_create(l->body);
    int i;

    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(row, RIFT_FORM_GAP, 0);
    lv_obj_set_style_pad_row(row, 8, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    for (i = 0; i < n; i++) {
        out[i] = rift_action(row, words[i], 0, 1, cb, l);
        lv_obj_set_flex_grow(out[i], 0);
        lv_obj_set_width(out[i], LV_SIZE_CONTENT);
        lv_obj_set_style_min_width(out[i], CHOICE_W_MIN, 0);
        lv_obj_set_style_pad_hor(out[i], CHOICE_PAD, 0);
    }
}

struct rift_map_layers *rift_map_layers_create(struct rift_map_ui *u, lv_obj_t *parent)
{
    static const char *const src[SRC_COUNT] = { "ATLAS", "ONLINE", "GRID" };
    static const char *const show_a[3] = { "ALL", "REPEATERS", "COMPANIONS" };
    static const char *const show_b[3] = { "ROOMS", "SENSORS", "FAVOURITES" };
    static const char *const heard[HEARD_COUNT] = { "ANY TIME", "12 H", "1 H" };
    struct rift_map_layers *l = calloc(1, sizeof(*l));
    lv_obj_t *bar;
    lv_obj_t *key;
    int i;

    if (!l) {
        return NULL;
    }
    l->u = u;
    l->atlas_offered = -1;
    for (i = 0; i < SRC_COUNT; i++) {
        l->src_lit[i] = -1;
    }
    for (i = 0; i < SHOW_COUNT; i++) {
        l->show_lit[i] = -1;
    }
    for (i = 0; i < HEARD_COUNT; i++) {
        l->heard_lit[i] = -1;
    }
    l->obj = rift_map_ui_float(parent, "LAYERS");
    /* What it says scrolls in its body; DONE stays under it, always in reach. */
    l->body = lv_obj_create(l->obj);
    lv_obj_remove_style_all(l->body);
    lv_obj_set_width(l->body, LV_PCT(100));
    lv_obj_set_flex_grow(l->body, 1);
    lv_obj_set_flex_flow(l->body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(l->body, 8, 0);
    lv_obj_set_scroll_dir(l->body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l->body, LV_SCROLLBAR_MODE_AUTO);

    rift_group_label(l->body, "BASEMAP");
    row_of(l, l->src, src, SRC_COUNT, on_source);
    l->src_note = rift_form_text(l->body, POS_STYLE_CAPTION);
    rift_group_label(l->body, "SHOW");
    row_of(l, &l->show[0], show_a, 3, on_show);
    row_of(l, &l->show[3], show_b, 3, on_show);
    rift_group_label(l->body, "HEARD");
    row_of(l, l->heard, heard, HEARD_COUNT, on_heard);
    rift_group_label(l->body, "KEY");
    key = rift_form_text(l->body, POS_STYLE_CAPTION);
    /* The shapes in words: the font is not asked for glyphs it may lack. */
    lv_label_set_text(key, "SQUARE REPEATER" RIFT_SEP "DOT COMPANION" RIFT_SEP "DIAMOND ROOM" RIFT_SEP
                           "TRIANGLE SENSOR" RIFT_SEP "IN COLOUR: HEARD WITHIN THE HOUR" RIFT_SEP
                           "GREY: WITHIN 12 H" RIFT_SEP "HOLLOW: NOT SINCE" RIFT_SEP
                           "A NUMBER IS THAT MANY NODES TOO CLOSE TO DRAW APART: TAP IT TO COME CLOSER");
    l->about = rift_form_text(l->body, POS_STYLE_CAPTION);
    bar = rift_form_row(l->obj, RIFT_TOUCH_H);
    l->done = rift_action(bar, "DONE", 1, 1, on_done, l);
    lv_obj_add_flag(l->obj, LV_OBJ_FLAG_HIDDEN);
    return l;
}

void rift_map_layers_destroy(struct rift_map_layers *l)
{
    free(l);
}

lv_obj_t *rift_map_layers_obj(const struct rift_map_layers *l)
{
    return l ? l->obj : NULL;
}

void rift_map_layers_shape(struct rift_map_layers *l, int wide)
{
    if (!l) {
        return;
    }
    if (wide) {
        lv_obj_set_size(l->obj, RIFT_MAP_SHEET_W, lv_pct(100));
        lv_obj_align(l->obj, LV_ALIGN_RIGHT_MID, 0, 0);
    } else {
        lv_obj_set_size(l->obj, lv_pct(100), lv_pct(RIFT_MAP_SHEET_H_PCT));
        lv_obj_align(l->obj, LV_ALIGN_BOTTOM_MID, 0, 0);
    }
}

static void lit(lv_obj_t *b, int on, int *was)
{
    if (on != *was) {
        *was = on;
        rift_form_chosen(b, on);
    }
}

/* What the map in use is, in full; and with no pack, that there is none. */
static void source_words(struct rift_map_layers *l, char *out, size_t len)
{
    const struct rift_map_ui *u = l->u;
    const struct rift_tiles *t = rift_basemap_tiles(u->bm);
    const struct rift_pack_info *k = rift_tiles_pack(t, 0);
    size_t o;

    o = (size_t)snprintf(out, len, "%s", u->bm_detail[0] ? u->bm_detail : "BASEMAP OFF: NOTHING IS FETCHED");
    if (rift_basemap_source(u->bm) == RIFT_MAP_ATLAS && k && k->said > 0 && k->have_bounds && o < len) {
        o += (size_t)snprintf(out + o, len - o,
                              RIFT_SEP "COVERS %.2f-%.2f\xC2\xB0 %c, %.2f-%.2f\xC2\xB0 %c" RIFT_SEP "%u TILES",
                              k->south < 0 ? -k->south : k->south, k->north < 0 ? -k->north : k->north,
                              k->north < 0 ? 'S' : 'N', k->west < 0 ? -k->west : k->west,
                              k->east < 0 ? -k->east : k->east, k->east < 0 ? 'W' : 'E', k->count);
    } else if (rift_basemap_source(u->bm) == RIFT_MAP_OSM && o < len) {
        o += (size_t)snprintf(out + o, len - o, RIFT_SEP "TILES ARE FETCHED WHILE THIS MAP IS SHOWN");
    }
    if (l->packs == 0 && o < len) {
        snprintf(out + o, len - o, RIFT_SEP "NO ATLAS MAP PACK ON THIS DEVICE");
    }
}

void rift_map_layers_refresh(struct rift_map_layers *l, int open)
{
    const struct rift_map_ui *u;
    const struct rift_map_layout *lay;
    const struct rift_map_filter *f;
    enum rift_map_source src;
    char text[640];
    int i;

    if (!l) {
        return;
    }
    rift_form_show(l->obj, open);
    if (!open) {
        l->was_open = 0;
        return;
    }
    u = l->u;
    f = &u->filter;
    if (!l->was_open) {
        struct rift_atlas packs;

        /* Looked for when the sheet opens: directory names, nothing more. */
        l->packs = rift_atlas_scan(&packs, NULL);
        l->was_open = 1;
        lv_obj_scroll_to_y(l->body, 0, LV_ANIM_OFF);
    }
    src = rift_basemap_source(u->bm);
    if (l->atlas_offered != (l->packs > 0)) {
        l->atlas_offered = l->packs > 0;
        rift_action_set_enabled(l->src[SRC_ATLAS], 0, l->atlas_offered);
        l->src_lit[SRC_ATLAS] = -1;
    }
    if (l->atlas_offered) {
        lit(l->src[SRC_ATLAS], src == RIFT_MAP_ATLAS, &l->src_lit[SRC_ATLAS]);
    }
    lit(l->src[SRC_ONLINE], src == RIFT_MAP_OSM, &l->src_lit[SRC_ONLINE]);
    lit(l->src[SRC_GRID], src == RIFT_MAP_GRID, &l->src_lit[SRC_GRID]);
    source_words(l, text, sizeof(text));
    rift_label_set(l->src_note, text);

    lit(l->show[SHOW_ALL], f->roles == 0 && !f->favourites_only, &l->show_lit[SHOW_ALL]);
    for (i = SHOW_REPEATERS; i <= SHOW_SENSORS; i++) {
        lit(l->show[i], (f->roles & show_role[i]) != 0, &l->show_lit[i]);
    }
    lit(l->show[SHOW_FAVOURITES], f->favourites_only, &l->show_lit[SHOW_FAVOURITES]);
    for (i = 0; i < HEARD_COUNT; i++) {
        lit(l->heard[i], f->heard == i, &l->heard_lit[i]);
    }

    lay = rift_map_draw_layout(l->u);
    snprintf(text, sizeof(text),
             "%d OF %d KNOWN NODES HAVE A LOCATION" RIFT_SEP "%d SHOWN" RIFT_SEP
             "A POSITION IS WHAT A NODE'S ADVERTS SAY, NOT A MEASUREMENT" RIFT_SEP
             "THIS DEVICE HAS NONE: ITS ADVERTS CARRY NO LOCATION",
             rift_map_located(&u->app->model), u->app->model.node_count,
             lay ? lay->passing : rift_map_located(&u->app->model));
    rift_label_set(l->about, text);
}
