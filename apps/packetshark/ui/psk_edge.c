/*
 * The wide top row's targets (DS §59.18): the row lies along the display's
 * top edge, and what is drawn is clear of its rounded corners, but a finger
 * is not that exact. So the row's strip is shared out between its controls
 * to the glass: Back has the left corner, the last button the right one,
 * two neighbours meet in the middle of their gap, and every target reaches
 * PSK_TOP_REACH below the row, over the pages' own top padding, where no
 * page has a control. The state between the tabs and the buttons is nobody's.
 *
 * The targets are drawn as nothing. One pressed presses its control, whose
 * own look answers at once, and lights a bar under the row, past the finger;
 * one tapped is a tap on its control. They lie in a box of the app's root,
 * over the pages: LVGL finds a tapped object inside its parent's area only,
 * and the frame keeps the body's side margins. While a sheet covers the app
 * they are not there to be hit.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "psk_app.h"

static bool shown(const lv_obj_t *o)
{
    return o && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* The controls from left to right, as the wide top row has them. */
static lv_obj_t *control(const struct psk_app *a, int i)
{
    static const enum psk_tab tabs[PSK_TAB_COUNT] = { PSK_TAB_LIVE,  PSK_TAB_PORT,    PSK_TAB_NETWORK,
                                                      PSK_TAB_FLOWS, PSK_TAB_PACKETS, PSK_TAB_INSPECT };

    if (i == 0) {
        return shown(a->back) ? a->back : NULL;
    }
    i -= 1;
    if (i < PSK_TAB_COUNT) {
        return shown(a->tab[tabs[i]]) ? a->tab[tabs[i]] : NULL;
    }
    i -= PSK_TAB_COUNT;
    if (i < 2) {
        lv_obj_t *o = i == 0 ? a->mark_btn : a->marks_btn;

        return shown(a->mark_strip) && shown(o) ? o : NULL;
    }
    i -= 2;
    return i < 3 && shown(a->bar) && shown(a->btn[i]) ? a->btn[i] : NULL;
}

static void press(struct psk_app *a, int i, bool on)
{
    lv_obj_t *o = a->edge.ctl[i];

    if (on && o && lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
        lv_obj_add_state(o, LV_STATE_PRESSED);
        psk_set_hidden(a->edge.bar[i], false);
    } else {
        if (o) {
            lv_obj_remove_state(o, LV_STATE_PRESSED);
        }
        psk_set_hidden(a->edge.bar[i], true);
    }
}

static void on_edge(lv_event_t *e)
{
    struct psk_app *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    lv_obj_t *o = a->edge.ctl[i];

    if (psk_covered(a)) { /* it came up under the finger, before the poll */
        press(a, i, false);
        return;
    }
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        press(a, i, true);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        press(a, i, false);
        break;
    case LV_EVENT_CLICKED:
        if (o && lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
            lv_obj_send_event(o, LV_EVENT_CLICKED, lv_event_get_param(e));
        }
        break;
    default:
        break;
    }
}

void psk_edge_build(struct psk_app *a)
{
    int i;

    a->edge.box = psk_box(lv_obj_get_parent(a->frame));
    lv_obj_add_flag(a->edge.box, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN);
    for (i = 0; i < PSK_EDGES; i++) {
        lv_obj_t *h = psk_box(a->edge.box);

        lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        /* No press lock: a finger that slides off the target lets it go. */
        lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_user_data(h, (void *)(intptr_t)i);
        lv_obj_add_event_cb(h, on_edge, LV_EVENT_ALL, a);
        a->edge.hit[i] = h;
        /* A fill role, as the tabs' rule: the accent. */
        a->edge.bar[i] = psk_box(h);
        pos_style_add(a->edge.bar[i], POS_STYLE_BUTTON_PRIMARY, 0);
        lv_obj_set_style_radius(a->edge.bar[i], 0, 0);
        lv_obj_set_style_border_width(a->edge.bar[i], 0, 0);
        lv_obj_set_size(a->edge.bar[i], LV_PCT(100), PSK_TOP_REACH);
        lv_obj_align(a->edge.bar[i], LV_ALIGN_BOTTOM_LEFT, 0, 0);
        lv_obj_add_flag(a->edge.bar[i], LV_OBJ_FLAG_HIDDEN);
    }
}

/* The targets where the row's controls are now. Called by the poll: the row
 * is laid out by then, and only what moved is set. */
void psk_edge_place(struct psk_app *a)
{
    lv_obj_t *root = lv_obj_get_parent(a->frame);
    lv_area_t rc;
    lv_area_t top;
    int32_t x1[PSK_EDGES];
    int32_t x2[PSK_EDGES];
    int prev = -1;
    int i;

    psk_set_hidden(a->edge.box, !a->wide || psk_covered(a));
    if (!a->wide || psk_covered(a)) {
        for (i = 0; i < PSK_EDGES; i++) {
            if (a->edge.ctl[i]) {
                press(a, i, false);
                a->edge.ctl[i] = NULL;
            }
        }
        return;
    }
    lv_obj_get_coords(root, &rc);
    lv_obj_get_coords(a->top, &top);
    lv_obj_set_pos(a->edge.box, -lv_obj_get_style_pad_left(root, LV_PART_MAIN),
                   top.y1 - rc.y1 - lv_obj_get_style_pad_top(root, LV_PART_MAIN));
    lv_obj_set_size(a->edge.box, lv_area_get_width(&rc), PSK_TOP_H_WIDE + PSK_TOP_REACH);
    for (i = 0; i < PSK_EDGES; i++) {
        lv_obj_t *o = control(a, i);
        lv_area_t c;

        if (a->edge.ctl[i] && a->edge.ctl[i] != o) {
            press(a, i, false); /* it went from under the finger */
        }
        a->edge.ctl[i] = o;
        if (!o) {
            continue;
        }
        lv_obj_get_coords(o, &c);
        x1[i] = c.x1;
        x2[i] = c.x2;
        if (prev < 0) {
            x1[i] = rc.x1;
        } else if (c.x1 - x2[prev] > 2 * PSK_GAP) {
            x1[i] -= PSK_GAP / 2; /* the state is between them */
            x2[prev] += PSK_GAP / 2;
        } else {
            x1[i] = (x2[prev] + c.x1 + 1) / 2;
            x2[prev] = x1[i] - 1;
        }
        prev = i;
    }
    if (prev > 0) {
        x2[prev] = rc.x2;
    }
    for (i = 0; i < PSK_EDGES; i++) {
        bool on = a->edge.ctl[i] && x2[i] > x1[i];

        psk_set_hidden(a->edge.hit[i], !on);
        if (on) {
            lv_obj_set_pos(a->edge.hit[i], x1[i] - rc.x1, 0);
            lv_obj_set_size(a->edge.hit[i], x2[i] - x1[i] + 1, PSK_TOP_H_WIDE + PSK_TOP_REACH);
        }
    }
}
