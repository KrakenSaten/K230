/*
 * MAP's FIND sheet: a node by its name or its hash, and the map taken to
 * it. See rift_mapview.h.
 *
 * It searches the nodes RIFT already holds (rift_node_matches, the rule
 * NODES' own field uses) and asks the service for nothing. A node that
 * never said where it is can be found and picked like any other - the card
 * then says it has no location - but the map does not move for it: nothing
 * is ever given a place it did not claim. With nothing typed the list is
 * the nodes most lately heard.
 *
 * In portrait the sheet is at the top of the map, where the touch keyboard
 * does not cover it; in landscape, beside the map.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_mapview_int.h"

#include "app.h"
#include "pos_styles.h"
#include "rift_form.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROWS 5
#define ROW_H 64

struct rift_map_finder {
    struct rift_map_ui *u;
    lv_obj_t *obj;
    lv_obj_t *field;
    lv_obj_t *note;
    lv_obj_t *list; /* the rows: scrolled in landscape, where five do not fit under the field */
    lv_obj_t *row[ROWS];
    lv_obj_t *row_text[ROWS];
    char row_key[ROWS][RIFT_KEY_HEX];
    lv_obj_t *done;
    char query[RIFT_QUERY_MAX];
    int was_open;
    uint32_t drawn_seq;
    char drawn_query[RIFT_QUERY_MAX];
    int drawn;
};

static void close_sheet(struct rift_map_finder *f)
{
    if (pocketos_shell_keyboard_visible()) {
        pocketos_shell_keyboard_hide();
    }
    rift_map_ui_sheet(f->u, RIFT_MAP_SHEET_NONE);
}

static void on_changed(lv_event_t *e)
{
    struct rift_map_finder *f = lv_event_get_user_data(e);

    rift_form_typed(f->field, f->query, sizeof(f->query));
    f->u->app->refresh_pending = 1;
}

static void on_row(lv_event_t *e)
{
    struct rift_map_finder *f = lv_event_get_user_data(e);
    lv_obj_t *target = lv_event_get_current_target(e);
    const struct rift_node *n = NULL;
    int i;

    for (i = 0; i < ROWS; i++) {
        if (f->row[i] == target && f->row_key[i][0]) {
            n = rift_model_find(&f->u->app->model, f->row_key[i]);
        }
    }
    if (!n) {
        return;
    }
    close_sheet(f);
    /* Picked, and - when it said where it is - brought into view. */
    rift_map_ui_pick(f->u, n, 1);
}

static void on_done(lv_event_t *e)
{
    close_sheet(lv_event_get_user_data(e));
}

struct rift_map_finder *rift_map_finder_create(struct rift_map_ui *u, lv_obj_t *parent)
{
    struct rift_map_finder *f = calloc(1, sizeof(*f));
    lv_obj_t *bar;
    int i;

    if (!f) {
        return NULL;
    }
    f->u = u;
    f->drawn = -1;
    f->obj = rift_map_ui_float(parent, "FIND");
    f->field = rift_form_field(u->app, f->obj, "NAME OR HASH", RIFT_QUERY_MAX - 1);
    if (f->field) {
        lv_obj_add_event_cb(f->field, on_changed, LV_EVENT_VALUE_CHANGED, f);
    }
    f->note = rift_form_text(f->obj, POS_STYLE_CAPTION);
    f->list = lv_obj_create(f->obj);
    lv_obj_remove_style_all(f->list);
    lv_obj_set_width(f->list, LV_PCT(100));
    lv_obj_set_flex_flow(f->list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(f->list, 8, 0);
    lv_obj_set_scroll_dir(f->list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(f->list, LV_SCROLLBAR_MODE_AUTO);
    for (i = 0; i < ROWS; i++) {
        lv_obj_t *b = lv_button_create(f->list);

        lv_obj_remove_style_all(b);
        pos_style_add(b, POS_STYLE_BUTTON_SECONDARY, 0);
        pos_style_add(b, POS_STYLE_SLAB_PRESSED, LV_STATE_PRESSED);
        lv_obj_set_width(b, LV_PCT(100));
        lv_obj_set_height(b, ROW_H);
        lv_obj_set_style_pad_hor(b, 12, 0);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, f);
        f->row_text[i] = lv_label_create(b);
        lv_obj_remove_style_all(f->row_text[i]);
        pos_style_add(f->row_text[i], POS_STYLE_CAPTION, 0);
        lv_obj_set_width(f->row_text[i], LV_PCT(100));
        lv_label_set_long_mode(f->row_text[i], LV_LABEL_LONG_CLIP);
        lv_obj_align(f->row_text[i], LV_ALIGN_LEFT_MID, 0, 0);
        f->row[i] = b;
    }
    bar = rift_form_row(f->obj, RIFT_TOUCH_H);
    f->done = rift_action(bar, "DONE", 0, 1, on_done, f);
    lv_obj_add_flag(f->obj, LV_OBJ_FLAG_HIDDEN);
    return f;
}

void rift_map_finder_destroy(struct rift_map_finder *f)
{
    free(f);
}

lv_obj_t *rift_map_finder_obj(const struct rift_map_finder *f)
{
    return f ? f->obj : NULL;
}

void rift_map_finder_shape(struct rift_map_finder *f, int wide)
{
    if (!f) {
        return;
    }
    if (wide) {
        /* As tall as the map, the rows scrolling between the field and DONE:
         * five rows are taller than a landscape map (found by the text-size
         * test after Unit A's LAYERS, 2026-12-01). */
        lv_obj_set_size(f->obj, RIFT_MAP_SHEET_W, lv_pct(100));
        lv_obj_align(f->obj, LV_ALIGN_TOP_RIGHT, 0, 0);
        lv_obj_set_height(f->list, 1);
        lv_obj_set_flex_grow(f->list, 1);
    } else {
        lv_obj_set_size(f->obj, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_align(f->obj, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_flex_grow(f->list, 0);
        lv_obj_set_height(f->list, LV_SIZE_CONTENT);
    }
}

/* The matches worth a row: those that said where they are first, and among
 * equals the most lately heard. */
static int better(const struct rift_node *a, const struct rift_node *b)
{
    int64_t ha = a->have_heard ? a->heard_mono_ms : INT64_MIN;
    int64_t hb = b->have_heard ? b->heard_mono_ms : INT64_MIN;

    if (a->have_location != b->have_location) {
        return a->have_location;
    }
    return ha > hb;
}

static void paint(struct rift_map_finder *f)
{
    struct rift_app *a = f->u->app;
    const struct rift_model *m = &a->model;
    const struct rift_node *best[ROWS];
    int64_t now = rift_app_now(a);
    char text[RIFT_LABEL_MAX + RIFT_AGE_MAX + 96];
    int matches = 0;
    int n = 0;
    int i;
    int j;

    for (i = 0; i < m->node_count; i++) {
        const struct rift_node *c = &m->nodes[i];

        if (!rift_node_matches(c, f->query)) {
            continue;
        }
        matches++;
        /* Where it goes among the best so far; the last falls off a full list. */
        for (j = 0; j < n && !better(c, best[j]); j++) {
        }
        if (j < ROWS) {
            int k;

            for (k = n < ROWS ? n : ROWS - 1; k > j; k--) {
                best[k] = best[k - 1];
            }
            best[j] = c;
            n += n < ROWS ? 1 : 0;
        }
    }
    for (i = 0; i < ROWS; i++) {
        rift_form_show(f->row[i], i < n);
        f->row_key[i][0] = '\0';
        if (i < n) {
            const char *tag = rift_type_tag(best[i]->type, best[i]->have_type);
            char label[RIFT_LABEL_MAX];
            char age[RIFT_AGE_MAX];

            snprintf(f->row_key[i], sizeof(f->row_key[i]), "%s", best[i]->key);
            rift_fmt_label(best[i], label, sizeof(label));
            rift_fmt_age(now - best[i]->heard_mono_ms, best[i]->have_heard, age, sizeof(age));
            snprintf(text, sizeof(text), "%s\n%s%s%s" RIFT_SEP "HEARD %s" RIFT_SEP "%s", label, tag ? tag : "",
                     tag ? RIFT_SEP : "", best[i]->hash, age, best[i]->have_location ? "ON THE MAP" : "NO LOCATION");
            rift_label_set(f->row_text[i], text);
        }
    }
    if (m->node_count == 0) {
        snprintf(text, sizeof(text), "NO NODE IS KNOWN YET");
    } else if (matches == 0) {
        snprintf(text, sizeof(text), "NO NODE BY THAT NAME OR HASH");
    } else if (!f->query[0]) {
        snprintf(text, sizeof(text), "MOST LATELY HEARD" RIFT_SEP "%d KNOWN", m->node_count);
    } else {
        snprintf(text, sizeof(text), "%d MATCH%s%s", matches, matches == 1 ? "" : "ES",
                 matches > n ? RIFT_SEP "THE FIRST SHOWN" : "");
    }
    rift_label_set(f->note, text);
}

void rift_map_finder_refresh(struct rift_map_finder *f, int open)
{
    struct rift_app *a;

    if (!f) {
        return;
    }
    a = f->u->app;
    rift_form_show(f->obj, open);
    if (f->field) {
        rift_form_field_live(f->field, open);
    }
    if (!open) {
        if (f->was_open && f->field) {
            /* Closed: the next search starts empty. */
            lv_textarea_set_text(f->field, "");
            f->query[0] = '\0';
        }
        f->was_open = 0;
        return;
    }
    if (!f->was_open) {
        f->was_open = 1;
        f->drawn = -1;
    }
    /* Only when what it lists changed: a refresh every second repaints nothing. */
    if (f->drawn < 0 || f->drawn_seq != a->model.seq || strcmp(f->drawn_query, f->query) != 0) {
        f->drawn = 1;
        f->drawn_seq = a->model.seq;
        snprintf(f->drawn_query, sizeof(f->drawn_query), "%s", f->query);
        paint(f);
    }
}

int rift_map_finder_key(struct rift_map_finder *f, uint32_t key)
{
    if (f && f->was_open && key == LV_KEY_ESC) {
        close_sheet(f);
        return 1;
    }
    return 0;
}
