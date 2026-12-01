/*
 * MAP's card for the node the reader picked: who it is, how lately it was
 * heard, where its adverts say it is, and what can be done with it. It
 * floats over the map - along its bottom edge in portrait, at its lower
 * right in landscape - and is there only while a node is picked: with
 * nothing picked the map has the whole screen. See rift_mapview.h.
 *
 * A position is the node's claim, and the card says so every time it shows
 * one; this device has no position and none is ever shown for it.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_mapview_int.h"

#include "pos_styles.h"
#include "rift_form.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLOSE_W RIFT_TOUCH_H
/* Markers this near the picked one are at its place, for the card's count. */
#define NEAR_PX (RIFT_MAPLAY_MERGE_PX + 8)

struct rift_map_card {
    struct rift_map_ui *u;
    lv_obj_t *obj;
    lv_obj_t *head;
    lv_obj_t *name;
    lv_obj_t *close;
    lv_obj_t *meta;
    lv_obj_t *where;
    lv_obj_t *also;
    lv_obj_t *bar;
    lv_obj_t *message;
    lv_obj_t *detail;
    lv_obj_t *centre;
    int wide;
    int shown;
    int32_t h;
    int centre_on; /* as last painted; -1 not yet */
};

static void on_close(lv_event_t *e)
{
    struct rift_map_card *c = lv_event_get_user_data(e);
    struct rift_app *a = c->u->app;

    /* Put away, not unpicked: the selection is NODES' and NET's too. No
     * card and no ring until this node, or another, is picked again. */
    snprintf(c->u->closed, sizeof(c->u->closed), "%s", a->have_selected ? a->selected : "");
    lv_obj_invalidate(c->u->canvas);
    rift_app_refresh(a);
}

static void on_detail(lv_event_t *e)
{
    struct rift_map_card *c = lv_event_get_user_data(e);

    if (rift_app_selected(c->u->app)) {
        rift_app_show_section(c->u->app, RIFT_SEC_NODES);
        rift_app_open_detail(c->u->app, 1);
    }
}

static void on_message(lv_event_t *e)
{
    struct rift_map_card *c = lv_event_get_user_data(e);
    const struct rift_node *n = rift_app_selected(c->u->app);

    /* Opens COMMS on this peer, as NODES' MESSAGE does; refused for a node
     * that takes no messages (rift_app_open_conversation). Sends nothing. */
    if (n) {
        rift_app_open_conversation(c->u->app, n->key);
    }
}

static void on_centre(lv_event_t *e)
{
    struct rift_map_card *c = lv_event_get_user_data(e);
    const struct rift_node *n = rift_app_selected(c->u->app);

    if (n) {
        rift_map_ui_pick(c->u, n, 1);
    }
}

struct rift_map_card *rift_map_card_create(struct rift_map_ui *u, lv_obj_t *parent)
{
    struct rift_map_card *c = calloc(1, sizeof(*c));

    if (!c) {
        return NULL;
    }
    c->u = u;
    c->centre_on = -1;
    c->obj = rift_map_ui_float(parent, "NODE");
    c->head = rift_form_row(c->obj, RIFT_TOUCH_H);
    c->name = lv_label_create(c->head);
    lv_obj_remove_style_all(c->name);
    pos_style_add(c->name, POS_STYLE_ROW_TITLE, 0);
    lv_obj_set_flex_grow(c->name, 1);
    lv_obj_set_width(c->name, 1);
    lv_label_set_long_mode(c->name, LV_LABEL_LONG_DOT);
    lv_label_set_text(c->name, "");
    c->close = rift_action(c->head, "\xC3\x97", 0, 1, on_close, c);
    lv_obj_set_flex_grow(c->close, 0);
    lv_obj_set_width(c->close, CLOSE_W);
    c->meta = rift_form_text(c->obj, POS_STYLE_CAPTION);
    c->where = rift_form_text(c->obj, POS_STYLE_CAPTION);
    c->also = rift_form_text(c->obj, POS_STYLE_CAPTION);
    c->bar = rift_form_row(c->obj, RIFT_TOUCH_H);
    c->message = rift_action(c->bar, "MESSAGE", 0, 1, on_message, c);
    c->detail = rift_action(c->bar, "DETAIL \xE2\x80\xBA", 0, 1, on_detail, c);
    c->centre = rift_action(c->bar, "CENTRE", 0, 1, on_centre, c);
    lv_obj_add_flag(c->obj, LV_OBJ_FLAG_HIDDEN);
    return c;
}

void rift_map_card_destroy(struct rift_map_card *c)
{
    free(c);
}

lv_obj_t *rift_map_card_obj(const struct rift_map_card *c)
{
    return c ? c->obj : NULL;
}

void rift_map_card_shape(struct rift_map_card *c, int wide)
{
    if (!c) {
        return;
    }
    c->wide = wide;
    if (wide) {
        lv_obj_set_width(c->obj, RIFT_MAP_SHEET_W);
        lv_obj_align(c->obj, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    } else {
        lv_obj_set_width(c->obj, lv_pct(100));
        lv_obj_align(c->obj, LV_ALIGN_BOTTOM_MID, 0, 0);
    }
}

static void fmt_coord(double v, char pos, char neg, char *out, size_t len)
{
    snprintf(out, len, "%.5f\xC2\xB0 %c", v < 0 ? -v : v, v < 0 ? neg : pos);
}

/* How many other nodes are drawn at the picked node's place. */
static int others_here(struct rift_map_card *c, const struct rift_node *n)
{
    const struct rift_map_layout *l = rift_map_draw_layout(c->u);
    int at = l && n->have_location ? l->mark_of[n - c->u->app->model.nodes] : -1;
    int others = 0;
    int i;

    for (i = 0; at >= 0 && i < l->marks; i++) {
        int32_t dx = l->mark[i].x - l->mark[at].x;
        int32_t dy = l->mark[i].y - l->mark[at].y;

        if (i != at && dx * dx + dy * dy <= NEAR_PX * NEAR_PX) {
            others += l->mark[i].count;
        }
    }
    return others;
}

int rift_map_card_refresh(struct rift_map_card *c, const struct rift_node *n)
{
    struct rift_app *a;
    char text[RIFT_STATE_MAX + 160];
    char label[RIFT_LABEL_MAX];
    char state[RIFT_STATE_MAX];
    char age[RIFT_AGE_MAX];
    const char *tag;
    int was;
    int32_t h;
    int others;

    if (!c) {
        return 0;
    }
    a = c->u->app;
    was = c->shown;
    c->shown = n != NULL;
    rift_form_show(c->obj, c->shown);
    if (!n) {
        return was != 0;
    }
    rift_fmt_label(n, label, sizeof(label));
    rift_label_set(c->name, label);
    tag = rift_type_tag(n->type, n->have_type);
    rift_fmt_state(n, state, sizeof(state));
    rift_fmt_age(rift_app_now(a) - n->heard_mono_ms, n->have_heard, age, sizeof(age));
    snprintf(text, sizeof(text), "%s%s%s" RIFT_SEP "%s" RIFT_SEP "HEARD %s", tag ? tag : "", tag ? RIFT_SEP : "",
             n->hash, state, age);
    rift_label_set(c->meta, text);
    if (n->have_location) {
        char lat[32];
        char lon[32];

        fmt_coord(n->lat, 'N', 'S', lat, sizeof(lat));
        fmt_coord(n->lon, 'E', 'W', lon, sizeof(lon));
        snprintf(text, sizeof(text), "%s  %s" RIFT_SEP "AS ITS ADVERTS SAY", lat, lon);
    } else {
        snprintf(text, sizeof(text), "NO LOCATION: ITS ADVERTS CARRY NONE");
    }
    rift_label_set(c->where, text);
    others = others_here(c, n);
    if (others > 0) {
        snprintf(text, sizeof(text), "%d MORE AT THIS PLACE" RIFT_SEP "%s", others,
                 c->u->view.zoom < RIFT_MAP_ZOOM_MAX ? "ZOOM IN TO PART THEM" : "TAP THE MARKER BESIDE IT FOR THE NEXT");
        rift_label_set(c->also, text);
    }
    rift_form_show(c->also, others > 0);
    rift_form_show(c->message, rift_node_can_message(n));
    if (c->centre_on != n->have_location) {
        c->centre_on = n->have_location;
        rift_action_set_enabled(c->centre, 0, n->have_location);
    }
    lv_obj_update_layout(c->obj);
    h = lv_obj_get_height(c->obj);
    if (h != c->h || !was) {
        c->h = h;
        return 1;
    }
    return 0;
}
