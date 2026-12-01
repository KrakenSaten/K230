/*
 * A finger on MAP, its zoom buttons and its keys; and the two things on it
 * that move by themselves, for a moment each: the map gliding on after a
 * flick, and TRAFFIC's pulse along a path just heard. See rift_mapview.h.
 *
 * Nothing here sends anything: a tap selects (the selection NODES and NET
 * share, which asks the service about that one node), adds a relay to a
 * draft in the builder, or opens a cluster.
 *
 * BOTH MOTIONS ARE BOUNDED. Each is a timer that exists only while it runs,
 * redraws the canvas and nothing else, ends by itself (GLIDE_MAX_MS,
 * PULSE_MS) and gives up at once when a draw took longer than SLOW_DRAW_MS:
 * on a slow panel the map stops where the finger left it and the path is
 * simply drawn. The panel reads one finger (the shell's input is LVGL's
 * evdev pointer), so there is no pinch: a double tap and the buttons zoom.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rift_mapview_int.h"

#include "rift_route_view.h"
#include "rift_scope_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A press that moves further than this is a drag, not a tap. */
#define DRAG_PX 10
/* Two taps on the bare map this close in time and place are a double tap. */
#define DOUBLE_TAP_MS 350
#define DOUBLE_TAP_PX 32
/* The glide: started by a release faster than GLIDE_MIN (pixels a
 * millisecond) no later than GLIDE_FRESH_MS after the finger last moved;
 * the speed falls to 1/e every GLIDE_TAU_MS. */
#define GLIDE_PERIOD_MS 16
#define GLIDE_MIN 0.25
#define GLIDE_END 0.03
#define GLIDE_FRESH_MS 70
#define GLIDE_TAU_MS 220.0
#define GLIDE_MAX_MS 900
#define GLIDE_SPEED_MAX 3.0
/* The pulse. */
#define PULSE_PERIOD_MS 50
#define PULSE_MS 1400
#define PULSE_REST_MS 3000
#define SLOW_DRAW_MS 45
/* An arrow key's step. */
#define KEY_PAN_PX 96
#define CLUSTER_MEMBERS_MAX 64

/* ---- the glide -------------------------------------------------------------------- */

void rift_map_touch_stop(struct rift_map_ui *u)
{
    if (u && u->glide) {
        lv_timer_delete(u->glide);
        u->glide = NULL;
    }
}

static void on_glide(lv_timer_t *t)
{
    struct rift_map_ui *u = lv_timer_get_user_data(t);
    uint32_t dt = lv_tick_elaps(u->move_tick);
    double k;

    u->move_tick = lv_tick_get();
    dt = dt > 100 ? 100 : dt;
    if (!u->have_view || lv_tick_elaps(u->glide_tick) > GLIDE_MAX_MS || u->draw_ms > SLOW_DRAW_MS ||
        u->app->section != RIFT_SEC_MAP) {
        rift_map_touch_stop(u);
        return;
    }
    rift_map_pan(&u->view, u->vx * dt, u->vy * dt);
    k = exp(-(double)dt / GLIDE_TAU_MS);
    u->vx *= k;
    u->vy *= k;
    lv_obj_invalidate(u->canvas);
    if (fabs(u->vx) + fabs(u->vy) < GLIDE_END) {
        rift_map_touch_stop(u);
    }
}

static void glide_start(struct rift_map_ui *u)
{
    double speed = sqrt(u->vx * u->vx + u->vy * u->vy);

    if (speed < GLIDE_MIN || lv_tick_elaps(u->move_tick) > GLIDE_FRESH_MS || u->draw_ms > SLOW_DRAW_MS) {
        return;
    }
    if (speed > GLIDE_SPEED_MAX) {
        u->vx *= GLIDE_SPEED_MAX / speed;
        u->vy *= GLIDE_SPEED_MAX / speed;
    }
    rift_map_touch_stop(u);
    u->glide = lv_timer_create(on_glide, GLIDE_PERIOD_MS, u);
    u->glide_tick = lv_tick_get();
    u->move_tick = u->glide_tick;
    u->glides++;
}

/* ---- zoom --------------------------------------------------------------------------- */

void rift_map_touch_zoom(struct rift_map_ui *u, int levels)
{
    struct rift_map_inset in;

    if (!u || !u->have_view) {
        return;
    }
    /* About the middle of what can be seen of the map, not of what a card
     * or a sheet covers. */
    rift_map_ui_inset(u, &in, 0);
    rift_map_zoom_at(&u->view, levels, in.left + (u->view.w - in.left - in.right) / 2.0,
                     in.top + (u->view.h - in.top - in.bottom) / 2.0);
    rift_map_ui_moved(u);
}

/* ---- a tap -------------------------------------------------------------------------- */

/* A cluster tapped: closer, until its nodes come apart; at the closest zoom
 * there is, where they never will, the next of them in turn. */
static void open_cluster(struct rift_map_ui *u, const struct rift_map_layout *l, int mark, double x, double y)
{
    const struct rift_model *m = &u->app->model;
    int members[CLUSTER_MEMBERS_MAX];
    int n = rift_maplay_members(l, m, mark, members, CLUSTER_MEMBERS_MAX);
    struct rift_map_view fitted;
    struct rift_map_inset in;
    int i;

    if (n <= 0) {
        return;
    }
    if (u->view.zoom < RIFT_MAP_ZOOM_MAX) {
        rift_map_ui_inset(u, &in, 0);
        if (n < l->mark[mark].count ||
            rift_map_fit_nodes_in(&fitted, m, members, n, u->view.w, u->view.h, &in) <= 0 ||
            fitted.zoom <= u->view.zoom) {
            /* More of them than the list holds, or a fit that would not come
             * closer: one level in, on the cluster. */
            rift_map_zoom_at(&u->view, 1, x, y);
        } else {
            u->view = fitted;
        }
        rift_map_ui_moved(u);
        return;
    }
    for (i = 0; i < n; i++) {
        if (u->app->have_selected && strcmp(m->nodes[members[i]].key, u->app->selected) == 0) {
            break;
        }
    }
    rift_map_ui_pick(u, &m->nodes[members[i < n ? (i + 1) % n : 0]], 0);
}

static void tap(struct rift_map_ui *u, const lv_point_t *p)
{
    const struct rift_map_layout *l = rift_map_draw_layout(u);
    const struct rift_model *m = &u->app->model;
    lv_area_t ar;
    double x;
    double y;
    int at;

    lv_obj_get_coords(u->canvas, &ar);
    x = (double)(p->x - ar.x1);
    y = (double)(p->y - ar.y1);
    at = l ? rift_maplay_hit(l, x, y, RIFT_MAP_HIT_PX) : -1;
    if (at >= 0 && l->mark[at].count > 1) {
        u->have_tap = 0;
        open_cluster(u, l, at, l->mark[at].x, l->mark[at].y);
        return;
    }
    if (rift_route_view_active(u->app)) {
        /* The builder's: a repeater joins the route. Sends nothing. */
        rift_route_view_tap(u->route, at >= 0 ? l->mark[at].node : -1);
        lv_obj_invalidate(u->canvas);
        return;
    }
    if (at >= 0) {
        u->have_tap = 0;
        rift_map_ui_pick(u, &m->nodes[l->mark[at].node], 0);
        return;
    }
    /* The bare map: the second of two taps zooms in on the place tapped;
     * the first puts a card away. */
    if (u->have_tap && lv_tick_elaps(u->tap_tick) <= DOUBLE_TAP_MS &&
        LV_ABS(p->x - u->tap_at.x) + LV_ABS(p->y - u->tap_at.y) <= DOUBLE_TAP_PX) {
        u->have_tap = 0;
        rift_map_zoom_at(&u->view, 1, x, y);
        rift_map_ui_moved(u);
        return;
    }
    u->have_tap = 1;
    u->tap_tick = lv_tick_get();
    u->tap_at = *p;
    if (!rift_scope_view_on(u->app) && rift_map_ui_shown(u)) {
        snprintf(u->closed, sizeof(u->closed), "%s", u->app->selected);
        u->app->refresh_pending = 1;
        lv_obj_invalidate(u->canvas);
    }
}

void rift_map_touch_event(lv_event_t *e)
{
    struct rift_map_ui *u = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t p;

    if (!u || !indev) {
        return;
    }
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        rift_map_touch_stop(u); /* a finger down holds the map where it is */
        u->press_at = p;
        u->press_last = p;
        u->dragging = 0;
        u->vx = 0;
        u->vy = 0;
        u->move_tick = lv_tick_get();
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!u->dragging && LV_ABS(p.x - u->press_at.x) + LV_ABS(p.y - u->press_at.y) > DRAG_PX) {
            u->dragging = 1;
        }
        if (u->dragging && u->have_view && (p.x != u->press_last.x || p.y != u->press_last.y)) {
            uint32_t dt = lv_tick_elaps(u->move_tick);
            double dx = (double)(p.x - u->press_last.x);
            double dy = (double)(p.y - u->press_last.y);

            rift_map_pan(&u->view, dx, dy);
            /* The speed, smoothed over the last few moves. */
            dt = dt < 1 ? 1 : dt;
            u->vx = 0.6 * u->vx + 0.4 * dx / dt;
            u->vy = 0.6 * u->vy + 0.4 * dy / dt;
            u->move_tick = lv_tick_get();
            u->moved = 1;
            lv_obj_invalidate(u->canvas);
        }
        u->press_last = p;
        return;
    }
    if (code == LV_EVENT_RELEASED && u->have_view) {
        if (u->dragging) {
            glide_start(u);
        } else {
            tap(u, &p);
        }
    }
    u->dragging = 0;
}

/* ---- keys --------------------------------------------------------------------------- */

int rift_map_touch_key(struct rift_map_ui *u, uint32_t key)
{
    if (!u || !u->have_view) {
        return 0;
    }
    switch (key) {
    case LV_KEY_LEFT:
        rift_map_pan(&u->view, KEY_PAN_PX, 0);
        break;
    case LV_KEY_RIGHT:
        rift_map_pan(&u->view, -KEY_PAN_PX, 0);
        break;
    case LV_KEY_UP:
        rift_map_pan(&u->view, 0, KEY_PAN_PX);
        break;
    case LV_KEY_DOWN:
        rift_map_pan(&u->view, 0, -KEY_PAN_PX);
        break;
    case '+':
    case '=':
        rift_map_touch_zoom(u, 1);
        return 1;
    case '-':
        rift_map_touch_zoom(u, -1);
        return 1;
    case 'f':
    case 'F':
        rift_map_ui_fit(u);
        return 1;
    default:
        return 0;
    }
    rift_map_touch_stop(u);
    rift_map_ui_moved(u);
    return 1;
}

/* ---- TRAFFIC's pulse ---------------------------------------------------------------- */

static void pulse_stop(struct rift_map_ui *u)
{
    if (u->pulse) {
        lv_timer_delete(u->pulse);
        u->pulse = NULL;
        lv_obj_invalidate(u->canvas);
    }
}

static void on_pulse(lv_timer_t *t)
{
    struct rift_map_ui *u = lv_timer_get_user_data(t);

    if (lv_tick_elaps(u->pulse_tick) >= PULSE_MS || u->draw_ms > SLOW_DRAW_MS || !rift_scope_view_on(u->app)) {
        pulse_stop(u);
        return;
    }
    lv_obj_invalidate(u->canvas);
}

void rift_map_pulse_check(struct rift_map_ui *u)
{
    uint32_t uid = rift_scope_view_on(u->app) ? rift_scope_view_live_uid(u->scope) : 0;

    if (!uid) {
        /* TRAFFIC off, or a packet the reader picked: its path is just drawn. */
        pulse_stop(u);
        return;
    }
    if (uid == u->pulse_for) {
        return;
    }
    u->pulse_for = uid;
    /* One pulse for a path newly heard, and not another while that one runs
     * or for a moment after: a busy mesh does not turn the map into a film. */
    if (u->pulse || (u->pulses && lv_tick_elaps(u->pulse_tick) < PULSE_MS + PULSE_REST_MS) ||
        u->draw_ms > SLOW_DRAW_MS) {
        return;
    }
    u->pulse = lv_timer_create(on_pulse, PULSE_PERIOD_MS, u);
    u->pulse_tick = lv_tick_get();
    u->pulses++;
}

int rift_map_pulse_at(const struct rift_map_ui *u)
{
    uint32_t spent;

    if (!u || !u->pulse) {
        return -1;
    }
    spent = lv_tick_elaps(u->pulse_tick);
    return spent >= PULSE_MS ? 1000 : (int)(spent * 1000u / PULSE_MS);
}
