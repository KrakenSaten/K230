/*
 * PocketRadar sensor scope. See radar_scope.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "radar_scope.h"

#include "pocketui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RIM_INSET 2
#define RING_COUNT 4
#define TICK_LEN 6
#define TICK_LEN_CARDINAL 14
#define CARDINAL_INSET 30
#define HUB_RADIUS 5

/* Marker geometry, in pixels. Large enough to read at arm's length on a
 * 330 ppi panel without crowding the scope when several are up at once. */
#define MARK_RADIUS 12
#define MARK_STROKE 2
#define LOCK_RING_RADIUS 19
#define LOCK_RING_WIDTH 3
#define BRACKET_REACH 24
#define BRACKET_ARM 8

/* The beam's fan: ten wedges of six degrees behind the leading edge. */
#define SWEEP_WEDGES 10
#define SWEEP_WEDGE_DEG 6
/* A trail's two echoes: this many ticks back, and twice that. */
#define TRAIL_TICKS 4

/* Effects are drawn from a timestamp, never from an animation object, so a
 * run that ends in the middle of one has nothing to clean up. */
#define FLASH_MS 420
#define LOCK_MS 220
#define POPUP_MS 850
#define ANNOUNCE_MS 1500
#define FX_MAX 6

struct radar_fx {
    uint8_t kind;               /* enum radar_scope_flash */
    uint8_t streak;             /* the streak a hit made, for its second line */
    uint16_t bearing;
    uint16_t range;
    int32_t value;              /* what it was worth, shown rising; 0 for none */
    uint32_t start;
};

struct radar_scope {
    const struct radar_run *run;
    int radius;
    int centre;                 /* cx and cy are equal: the object is square */
    uint8_t motion;
    uint8_t detail;             /* 0 everything, 1 lighter, 2 lightest */
    uint8_t alarm;              /* the sector is on its last block */
    uint8_t standby;            /* nothing running: the name and the prompt */
    uint16_t idle_dd;           /* standby's own beam, decidegrees */
    uint32_t best;              /* the score to beat, shown in standby */
    void (*tap)(void *user, int bearing, int range);
    void *user;
    struct radar_fx fx[FX_MAX];
    uint32_t announce_start;
    uint32_t freeze;            /* development aid: every effect drawn at this age */
    char announce[20];
    char announce_sub[28];
};

static struct radar_scope *state_of(const lv_obj_t *scope)
{
    return scope ? lv_obj_get_user_data((lv_obj_t *)scope) : NULL;
}

/* Bearing 0 is the top of the scope; LVGL's 0 degrees is the 3 o'clock
 * position and both run clockwise, so the two differ by a quarter turn. */
static int screen_angle(int bearing_dd)
{
    return (radar_bearing_wrap(bearing_dd) / 10 + 270) % 360;
}

/* Polar to a pixel offset from the centre. The one place the conversion is
 * written, so the markers, the effects and the public accessor cannot
 * disagree about where a contact is. */
static void offset_for(const struct radar_scope *s, int bearing, int range,
                       int *dx, int *dy)
{
    int angle;
    int32_t reach;

    if (range < 0) {
        range = 0;
    }
    if (range > RADAR_RANGE_MAX) {
        range = RADAR_RANGE_MAX;
    }
    angle = screen_angle(bearing);
    reach = (int32_t)s->radius * range / RADAR_RANGE_MAX;
    *dx = (int)((lv_trigo_cos((int16_t)angle) * reach) >> LV_TRIGO_SHIFT);
    *dy = (int)((lv_trigo_sin((int16_t)angle) * reach) >> LV_TRIGO_SHIFT);
}

void radar_scope_point(const lv_obj_t *scope, int bearing, int range, int *dx, int *dy)
{
    const struct radar_scope *s = state_of(scope);

    if (!s || !dx || !dy) {
        return;
    }
    offset_for(s, bearing, range, dx, dy);
}

int radar_scope_polar(const lv_obj_t *scope, int dx, int dy, int *bearing, int *range)
{
    const struct radar_scope *s = state_of(scope);
    int32_t reach;
    int angle;

    if (!s || !bearing || !range || s->radius <= 0) {
        return -1;
    }
    reach = lv_sqrt32((uint32_t)(dx * dx + dy * dy));
    if (reach > s->radius) {
        return -1;
    }
    *range = (int)(reach * RADAR_RANGE_MAX / s->radius);
    if (dx == 0 && dy == 0) {
        *bearing = 0;
        return 0;
    }
    /* lv_atan2(x, y) is LVGL's own convention: 0 degrees for +y, 90 for
     * +x, so it must be handed (dy, dx) to measure clockwise from the
     * 3 o'clock position the way lv_trigo and offset_for() do. With that,
     * undoing the quarter turn is the whole of the inverse
     * (tests/radar_scope_test.c checks the round trip). */
    angle = (int)lv_atan2(dy, dx);
    *bearing = radar_bearing_wrap((angle + 90) * 10);
    return 0;
}

/* ---- drawing ----------------------------------------------------------- *
 *
 * Radar 2.0 (DS section 64): a phosphor tube. Everything the sensor paints is
 * one green; what the beam has just passed is hotter; what is armed is amber,
 * what must be left alone magenta, what is failing red. Every state still has
 * a shape of its own (DS section 2).
 *
 * The cost rule is the old one, kept: the scope is the only thing repainted
 * on a tick, so what is drawn here is the whole of a tick's frame cost.
 * Nothing below fills the disc - the ground is the panel's own black - and
 * the decoration comes off in two steps when the clock says frames are late
 * (radar_scope_set_detail): first the trails, halos and half the beam's fan,
 * then the fan itself. No state of the game is ever drawn from, or changed by,
 * any of it.
 */

#define INK(i) pos_radar_ink(i)

static void disc(lv_layer_t *layer, int cx, int cy, int r, lv_color_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a;

    if (r < 1 || opa == LV_OPA_TRANSP) {
        return;
    }
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = color;
    dsc.bg_opa = opa;
    a.x1 = cx - r;
    a.y1 = cy - r;
    a.x2 = cx + r;
    a.y2 = cy + r;
    lv_draw_rect(layer, &dsc, &a);
}

static void ring(lv_layer_t *layer, int cx, int cy, int r, lv_color_t color, int width,
                 lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a;

    if (r < 2 || opa == LV_OPA_TRANSP) {
        return;
    }
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_TRANSP;
    dsc.border_color = color;
    dsc.border_width = width;
    dsc.border_opa = opa;
    a.x1 = cx - r;
    a.y1 = cy - r;
    a.x2 = cx + r;
    a.y2 = cy + r;
    lv_draw_rect(layer, &dsc, &a);
}

static void line(lv_layer_t *layer, int x1, int y1, int x2, int y2, lv_color_t color, int width,
                 lv_opa_t opa)
{
    lv_draw_line_dsc_t dsc;

    if (opa == LV_OPA_TRANSP) {
        return;
    }
    lv_draw_line_dsc_init(&dsc);
    dsc.color = color;
    dsc.width = width;
    dsc.opa = opa;
    dsc.round_start = width > 2;
    dsc.round_end = width > 2;
    dsc.p1.x = x1;
    dsc.p1.y = y1;
    dsc.p2.x = x2;
    dsc.p2.y = y2;
    lv_draw_line(layer, &dsc);
}

static void radial(lv_layer_t *layer, lv_point_t centre, int angle, int from, int to,
                   lv_color_t color, int width, lv_opa_t opa)
{
    int32_t c = lv_trigo_cos((int16_t)angle);
    int32_t s = lv_trigo_sin((int16_t)angle);

    line(layer, centre.x + (int)((c * from) >> LV_TRIGO_SHIFT),
         centre.y + (int)((s * from) >> LV_TRIGO_SHIFT),
         centre.x + (int)((c * to) >> LV_TRIGO_SHIFT),
         centre.y + (int)((s * to) >> LV_TRIGO_SHIFT), color, width, opa);
}

static void tri(lv_layer_t *layer, int x1, int y1, int x2, int y2, int x3, int y3,
                lv_color_t color, lv_opa_t opa)
{
    lv_draw_triangle_dsc_t dsc;

    if (opa == LV_OPA_TRANSP) {
        return;
    }
    lv_draw_triangle_dsc_init(&dsc);
    dsc.color = color;
    dsc.opa = opa;
    dsc.p[0].x = x1;
    dsc.p[0].y = y1;
    dsc.p[1].x = x2;
    dsc.p[1].y = y2;
    dsc.p[2].x = x3;
    dsc.p[2].y = y3;
    lv_draw_triangle(layer, &dsc);
}

static void arc(lv_layer_t *layer, int cx, int cy, int r, int from, int to, lv_color_t color,
                int width, lv_opa_t opa)
{
    lv_draw_arc_dsc_t dsc;

    if (to <= from) {
        return;
    }
    lv_draw_arc_dsc_init(&dsc);
    dsc.color = color;
    dsc.width = width;
    dsc.radius = (uint16_t)r;
    dsc.center.x = cx;
    dsc.center.y = cy;
    dsc.start_angle = from;
    dsc.end_angle = to;
    dsc.opa = opa;
    dsc.rounded = 1;
    lv_draw_arc(layer, &dsc);
}

/* Words on the glass, centred on a point, in the font of one of the scope's
 * parts (the roles are on the object, so no font is named here). */
static void words(lv_layer_t *layer, lv_obj_t *obj, lv_part_t part, int cx, int cy,
                  const char *text, lv_color_t color, lv_opa_t opa)
{
    lv_draw_label_dsc_t dsc;
    lv_area_t a;
    int32_t h;

    lv_draw_label_dsc_init(&dsc);
    dsc.font = lv_obj_get_style_text_font(obj, part);
    if (!dsc.font || !text || !text[0] || opa == LV_OPA_TRANSP) {
        return;
    }
    dsc.color = color;
    dsc.opa = opa;
    dsc.align = LV_TEXT_ALIGN_CENTER;
    dsc.letter_space = lv_obj_get_style_text_letter_space(obj, part);
    dsc.text = text;
    dsc.text_local = 1;
    h = lv_font_get_line_height(dsc.font);
    a.x1 = cx - 240;
    a.x2 = cx + 240;
    a.y1 = cy - h / 2;
    a.y2 = a.y1 + h;
    lv_draw_label(layer, &dsc, &a);
}

/* How long ago the beam passed a bearing, in decidegrees of sweep: 0 just
 * now, 3599 about to come round again. */
static int behind_beam(int sweep_dd, int bearing_dd)
{
    return radar_bearing_wrap(sweep_dd - bearing_dd);
}

static void draw_face(lv_layer_t *layer, lv_obj_t *obj, const struct radar_scope *s,
                      lv_point_t centre)
{
    static const char *const cardinal[4] = { "N", "E", "S", "W" };
    lv_color_t grid = INK(POS_RADAR_GRID);
    lv_color_t rim = INK(POS_RADAR_GRID_HI);
    int ticks = s->detail >= 2 ? 12 : 36;
    int i;

    for (i = 1; i < RING_COUNT; i++) {
        ring(layer, centre.x, centre.y, s->radius * i / RING_COUNT, grid, 1, LV_OPA_COVER);
    }
    /* Where a track leaks: the inner limit, marked so the eye knows how far
     * a contact still has to come. */
    ring(layer, centre.x, centre.y, s->radius * RADAR_RANGE_MIN / RADAR_RANGE_MAX,
         INK(s->alarm ? POS_RADAR_RED : POS_RADAR_RED_DIM), s->alarm ? 2 : 1, LV_OPA_COVER);
    radial(layer, centre, 0, HUB_RADIUS + 8, s->radius - TICK_LEN_CARDINAL, grid, 1, LV_OPA_70);
    radial(layer, centre, 90, HUB_RADIUS + 8, s->radius - TICK_LEN_CARDINAL, grid, 1, LV_OPA_70);
    radial(layer, centre, 180, HUB_RADIUS + 8, s->radius - TICK_LEN_CARDINAL, grid, 1, LV_OPA_70);
    radial(layer, centre, 270, HUB_RADIUS + 8, s->radius - TICK_LEN_CARDINAL, grid, 1, LV_OPA_70);

    /* The bezel: a bright rim, a faint one outside it, and a tick every ten
     * degrees with the thirties longer. */
    ring(layer, centre.x, centre.y, s->radius, rim, 2, LV_OPA_COVER);
    ring(layer, centre.x, centre.y, s->radius - 5, grid, 1, LV_OPA_COVER);
    for (i = 0; i < ticks; i++) {
        int angle = i * (360 / ticks);
        int major = (angle % 30) == 0;
        int cardinal_tick = (angle % 90) == 0;

        radial(layer, centre, angle,
               s->radius - (cardinal_tick ? TICK_LEN_CARDINAL : (major ? TICK_LEN + 3 : TICK_LEN)),
               s->radius - 1, rim, cardinal_tick ? 2 : 1, LV_OPA_COVER);
    }
    for (i = 0; i < 4; i++) {
        int angle = i * 90 - 90;
        int32_t reach = s->radius - CARDINAL_INSET;

        words(layer, obj, LV_PART_MAIN,
              centre.x + (int)((lv_trigo_cos((int16_t)angle) * reach) >> LV_TRIGO_SHIFT),
              centre.y + (int)((lv_trigo_sin((int16_t)angle) * reach) >> LV_TRIGO_SHIFT),
              cardinal[i], INK(POS_RADAR_TEXT_DIM), LV_OPA_COVER);
    }
}

/* The beam: one bright line, and behind it a fan that fades - ten thin
 * wedges, each a triangle from the hub to the rim. Triangles, because a
 * filled arc of this size is the dearest thing LVGL draws and three of them
 * were the old sweep. */
static void draw_sweep(lv_layer_t *layer, const struct radar_scope *s, lv_point_t centre,
                       int sweep_dd)
{
    lv_color_t phos = INK(POS_RADAR_PHOS);
    int head = screen_angle(sweep_dd);
    int reach = s->radius - 3;
    int wedges = s->detail == 0 ? SWEEP_WEDGES : (s->detail == 1 ? SWEEP_WEDGES / 2 : 0);
    int i;

    if (!s->motion) {
        /* Reduced motion keeps a bearing reference without animating it. */
        radial(layer, centre, screen_angle(0), 0, reach, phos, 2, LV_OPA_30);
        return;
    }
    for (i = wedges - 1; i >= 0; i--) {
        int a0 = head - i * SWEEP_WEDGE_DEG;
        int a1 = a0 - SWEEP_WEDGE_DEG;

        tri(layer, centre.x, centre.y,
            centre.x + (int)((lv_trigo_cos((int16_t)a0) * reach) >> LV_TRIGO_SHIFT),
            centre.y + (int)((lv_trigo_sin((int16_t)a0) * reach) >> LV_TRIGO_SHIFT),
            centre.x + (int)((lv_trigo_cos((int16_t)a1) * reach) >> LV_TRIGO_SHIFT),
            centre.y + (int)((lv_trigo_sin((int16_t)a1) * reach) >> LV_TRIGO_SHIFT), phos,
            (lv_opa_t)((wedges - i) * 96 / wedges));
    }
    radial(layer, centre, head, 0, reach, INK(POS_RADAR_PHOS_HOT), 2, LV_OPA_80);
}

/* The shape a contact is drawn with, and the ink it is drawn in. Shape is the
 * primary channel: a hollow circle for what is not yet known, and for the four
 * classes a filled circle, a triangle pointing at the hub, a crossed diamond
 * and a square in a ring - apart with no colour at all (DS section 2). */
static void draw_marker(lv_layer_t *layer, const struct radar_contact *c, int cx, int cy,
                        int fresh)
{
    lv_color_t color;
    int r = MARK_RADIUS;

    if (!c->classified) {
        /* An unidentified return: hollow, with the point the echo came from.
         * It looks the same whatever it is - that is the whole of the decoy. */
        color = INK(fresh ? POS_RADAR_PHOS_HOT : POS_RADAR_PHOS);
        ring(layer, cx, cy, r, color, MARK_STROKE, LV_OPA_COVER);
        disc(layer, cx, cy, 2, color, LV_OPA_COVER);
        return;
    }
    switch ((enum radar_class)c->cls) {
    case RADAR_CLASS_FAST:
        /* A triangle pointing down the page: the one closing fastest. */
        color = INK(POS_RADAR_PHOS_HOT);
        tri(layer, cx, cy + r, cx - r, cy - r + 2, cx + r, cy - r + 2, INK(POS_RADAR_PHOS),
            LV_OPA_COVER);
        line(layer, cx, cy + r, cx - r, cy - r + 2, color, MARK_STROKE, LV_OPA_COVER);
        line(layer, cx, cy + r, cx + r, cy - r + 2, color, MARK_STROKE, LV_OPA_COVER);
        line(layer, cx - r, cy - r + 2, cx + r, cy - r + 2, color, MARK_STROKE, LV_OPA_COVER);
        break;
    case RADAR_CLASS_DECOY:
        /* A crossed diamond. The cross is the part that says "leave it". */
        color = INK(POS_RADAR_MAGENTA);
        line(layer, cx, cy - r, cx + r, cy, color, MARK_STROKE, LV_OPA_COVER);
        line(layer, cx + r, cy, cx, cy + r, color, MARK_STROKE, LV_OPA_COVER);
        line(layer, cx, cy + r, cx - r, cy, color, MARK_STROKE, LV_OPA_COVER);
        line(layer, cx - r, cy, cx, cy - r, color, MARK_STROKE, LV_OPA_COVER);
        line(layer, cx - r * 2 / 3, cy - r * 2 / 3, cx + r * 2 / 3, cy + r * 2 / 3, color,
             MARK_STROKE, LV_OPA_COVER);
        line(layer, cx + r * 2 / 3, cy - r * 2 / 3, cx - r * 2 / 3, cy + r * 2 / 3, color,
             MARK_STROKE, LV_OPA_COVER);
        break;
    case RADAR_CLASS_HIGH_VALUE: {
        /* A square inside a ring: the only marker with two enclosures. */
        lv_draw_rect_dsc_t dsc;
        lv_area_t a;

        color = INK(POS_RADAR_AMBER);
        lv_draw_rect_dsc_init(&dsc);
        dsc.radius = 2;
        dsc.bg_color = color;
        dsc.bg_opa = LV_OPA_COVER;
        a.x1 = cx - (r - 5);
        a.y1 = cy - (r - 5);
        a.x2 = cx + (r - 5);
        a.y2 = cy + (r - 5);
        lv_draw_rect(layer, &dsc, &a);
        ring(layer, cx, cy, r + 2, color, MARK_STROKE, LV_OPA_COVER);
        break;
    }
    case RADAR_CLASS_NORMAL:
    default:
        disc(layer, cx, cy, r - 3, INK(POS_RADAR_PHOS), LV_OPA_COVER);
        ring(layer, cx, cy, r - 3, INK(POS_RADAR_PHOS_HOT), 1, LV_OPA_COVER);
        break;
    }
}

/* Four corner brackets around a marker: the selection cue that needs no
 * colour of its own. */
static void draw_brackets(lv_layer_t *layer, int cx, int cy, int r, lv_color_t color)
{
    int a = BRACKET_ARM;

    line(layer, cx - r, cy - r, cx - r + a, cy - r, color, 2, LV_OPA_COVER);
    line(layer, cx - r, cy - r, cx - r, cy - r + a, color, 2, LV_OPA_COVER);
    line(layer, cx + r, cy - r, cx + r - a, cy - r, color, 2, LV_OPA_COVER);
    line(layer, cx + r, cy - r, cx + r, cy - r + a, color, 2, LV_OPA_COVER);
    line(layer, cx - r, cy + r, cx - r + a, cy + r, color, 2, LV_OPA_COVER);
    line(layer, cx - r, cy + r, cx - r, cy + r - a, color, 2, LV_OPA_COVER);
    line(layer, cx + r, cy + r, cx + r - a, cy + r, color, 2, LV_OPA_COVER);
    line(layer, cx + r, cy + r, cx + r, cy + r - a, color, 2, LV_OPA_COVER);
}

static void draw_contact(lv_layer_t *layer, const struct radar_scope *s, lv_point_t centre,
                         const struct radar_contact *c)
{
    int behind = behind_beam(s->run->sweep, c->bearing);
    int fresh = s->motion && behind < 450;
    int target = c->classified && radar_class_is_target((enum radar_class)c->cls);
    int decoy = c->classified && !target;
    int dx;
    int dy;
    int cx;
    int cy;

    offset_for(s, c->bearing, c->range, &dx, &dy);
    cx = centre.x + dx;
    cy = centre.y + dy;

    if (s->detail == 0 && s->motion) {
        /* Afterglow: where the track was four and eight ticks ago, worked out
         * from the track itself - its drift is constant and its range is a
         * function of its age - so the trail is drawn from nothing stored and
         * says which way a contact is going before the eye has followed it. */
        int k;

        for (k = 2; k >= 1; k--) {
            int back = k * TRAIL_TICKS;
            int tx;
            int ty;
            int32_t range;

            if (c->age < back || c->ttl_max == 0) {
                continue;
            }
            range = RADAR_RANGE_MIN + (int32_t)(c->spawn_range - RADAR_RANGE_MIN) *
                                          (c->ttl + back) / c->ttl_max;
            offset_for(s, (int)c->bearing - c->drift * back, (int)range, &tx, &ty);
            disc(layer, centre.x + tx, centre.y + ty, k == 1 ? 4 : 3, INK(POS_RADAR_PHOS_DIM),
                 k == 1 ? LV_OPA_70 : LV_OPA_40);
        }
        /* The bloom of a return the beam has just painted. */
        if (fresh && c->state == RADAR_CONTACT_NEW) {
            disc(layer, cx, cy, MARK_RADIUS + 7, INK(POS_RADAR_PHOS),
                 (lv_opa_t)(70 - behind * 70 / 450));
        }
    }
    /* Nearly through: a red ring, blinking by the track's own age so it needs
     * no clock of its own. It marks urgency, never class. */
    if (radar_contact_ttl_permille(c) < 280 && (!s->motion || ((c->age / 3) & 1))) {
        ring(layer, cx, cy, MARK_RADIUS + 5, INK(POS_RADAR_RED), 1, LV_OPA_COVER);
    }

    draw_marker(layer, c, cx, cy, fresh);

    if (c->state == RADAR_CONTACT_NEW) {
        return;
    }
    if (c->state == RADAR_CONTACT_ACQUIRED) {
        lv_color_t lock = INK(decoy ? POS_RADAR_MAGENTA : POS_RADAR_AMBER);
        int pulse = s->motion ? (int)((c->age / 2) % 4) : 0;

        /* Locked. A whole ring in the colour of what the lock found: amber
         * with a line from the hub - a firing solution - for a target, and
         * magenta with no line at all for a decoy. */
        draw_brackets(layer, cx, cy, BRACKET_REACH, lock);
        ring(layer, cx, cy, LOCK_RING_RADIUS, lock, LOCK_RING_WIDTH, LV_OPA_COVER);
        if (!decoy) {
            ring(layer, cx, cy, LOCK_RING_RADIUS + 4 + pulse, lock, 1,
                 (lv_opa_t)(200 - pulse * 45));
            line(layer, centre.x, centre.y, cx, cy, lock, 1, LV_OPA_60);
        }
        return;
    }
    /* Acquisition in progress: brackets, and a ring filling clockwise from
     * the top, so how far round it has gone is how close the lock is. */
    draw_brackets(layer, cx, cy, BRACKET_REACH, INK(POS_RADAR_PHOS_HOT));
    ring(layer, cx, cy, LOCK_RING_RADIUS, INK(POS_RADAR_GRID_HI), 1, LV_OPA_COVER);
    arc(layer, cx, cy, LOCK_RING_RADIUS, 270,
        270 + radar_contact_lock_permille(c) * 360 / 1000, INK(POS_RADAR_PHOS_HOT),
        LOCK_RING_WIDTH, LV_OPA_COVER);
}

/* A number that rises off the place it was earned and fades. */
static void draw_popup(lv_layer_t *layer, lv_obj_t *obj, const struct radar_scope *s, int cx,
                       int cy, const struct radar_fx *fx, uint32_t age, lv_color_t color)
{
    char text[24];
    int rise = s->motion ? (int)(age * 34 / POPUP_MS) : 12;
    lv_opa_t opa = age < POPUP_MS * 2 / 3 ? LV_OPA_COVER
                       : (lv_opa_t)(255 - (age - POPUP_MS * 2 / 3) * 255 / (POPUP_MS / 3));

    if (age >= POPUP_MS || fx->value == 0) {
        return;
    }
    snprintf(text, sizeof(text), "%s%d", fx->value > 0 ? "+" : "", (int)fx->value);
    /* Kept on the glass: a number earned at the rim must not rise off it. */
    cy -= MARK_RADIUS + 18 + rise;
    if (cy < 16) {
        cy = 16;
    }
    words(layer, obj, LV_PART_INDICATOR, cx, cy, text, color, opa);
    if (fx->streak >= 2 && fx->value > 0 && cy > 40) {
        int steps = fx->streak - 1 > RADAR_SCORE_STREAK_CAP ? RADAR_SCORE_STREAK_CAP : fx->streak - 1;
        int tenths = 10 + RADAR_SCORE_STREAK_STEP * steps;

        /* Over the number, clear of the contact it came from. */
        snprintf(text, sizeof(text), "STREAK x%d.%d", tenths / 10, tenths % 10);
        words(layer, obj, LV_PART_MAIN, cx, cy - 24, text, INK(POS_RADAR_PHOS_HOT), opa);
    }
}

static void draw_fx(lv_layer_t *layer, lv_obj_t *obj, const struct radar_scope *s,
                    lv_point_t centre)
{
    int n;

    for (n = 0; n < FX_MAX; n++) {
        const struct radar_fx *fx = &s->fx[n];
        uint32_t age;
        lv_opa_t fade;
        int dx;
        int dy;
        int cx;
        int cy;
        int i;

        if (fx->kind == RADAR_FLASH_NONE) {
            continue;
        }
        age = s->freeze ? s->freeze : lv_tick_elaps(fx->start);
        offset_for(s, fx->bearing, fx->range, &dx, &dy);
        cx = centre.x + dx;
        cy = centre.y + dy;
        fade = age < FLASH_MS ? (lv_opa_t)(255 - age * 255 / FLASH_MS) : LV_OPA_TRANSP;

        switch ((enum radar_scope_flash)fx->kind) {
        case RADAR_FLASH_HIT:
            if (s->motion && age < FLASH_MS) {
                int grow = (int)(age * 30 / FLASH_MS);

                /* The shot: a line from the hub that is gone in a blink, then
                 * the return breaking up - two rings going out and eight
                 * splinters with them. */
                if (age < 140) {
                    line(layer, centre.x, centre.y, cx, cy, INK(POS_RADAR_PHOS_HOT), 3,
                         (lv_opa_t)(255 - age * 255 / 140));
                }
                disc(layer, cx, cy, MARK_RADIUS - (int)(age * MARK_RADIUS / FLASH_MS),
                     INK(POS_RADAR_PHOS_HOT), fade);
                ring(layer, cx, cy, MARK_RADIUS + 2 + grow, INK(POS_RADAR_AMBER), 3, fade);
                ring(layer, cx, cy, MARK_RADIUS / 2 + grow / 2, INK(POS_RADAR_PHOS_HOT), 1, fade);
                for (i = 0; i < 8; i++) {
                    int a = i * 45 + 22;
                    int32_t c = lv_trigo_cos((int16_t)a);
                    int32_t sn = lv_trigo_sin((int16_t)a);
                    int d0 = MARK_RADIUS + grow;
                    int d1 = d0 + 9;

                    line(layer, cx + (int)((c * d0) >> LV_TRIGO_SHIFT),
                         cy + (int)((sn * d0) >> LV_TRIGO_SHIFT),
                         cx + (int)((c * d1) >> LV_TRIGO_SHIFT),
                         cy + (int)((sn * d1) >> LV_TRIGO_SHIFT),
                         INK(i & 1 ? POS_RADAR_AMBER : POS_RADAR_PHOS_HOT), 2, fade);
                }
            }
            draw_popup(layer, obj, s, cx, cy, fx, age, INK(POS_RADAR_AMBER));
            break;
        case RADAR_FLASH_FOUL:
            if (s->motion && age < FLASH_MS) {
                int grow = (int)(age * 22 / FLASH_MS);
                int d = MARK_RADIUS + grow;

                /* A cross that grows where the decoy was: the wrong thing was
                 * shot, said in the decoy's own colour and its own cross. */
                line(layer, cx - d, cy - d, cx + d, cy + d, INK(POS_RADAR_MAGENTA), 3, fade);
                line(layer, cx + d, cy - d, cx - d, cy + d, INK(POS_RADAR_MAGENTA), 3, fade);
                ring(layer, cx, cy, d + 6, INK(POS_RADAR_MAGENTA), 2, fade);
                ring(layer, centre.x, centre.y, s->radius - 2, INK(POS_RADAR_MAGENTA), 3, fade);
            }
            draw_popup(layer, obj, s, cx, cy, fx, age, INK(POS_RADAR_MAGENTA));
            break;
        case RADAR_FLASH_FADED:
            if (s->motion && age < FLASH_MS) {
                int close = (int)(22 - age * 22 / FLASH_MS);

                /* A track through: its ring closes inwards, and the hub - the
                 * sector - takes the blow, a red ring going out from it. */
                ring(layer, cx, cy, MARK_RADIUS + 2 + close, INK(POS_RADAR_RED), 2, fade);
                ring(layer, centre.x, centre.y,
                     HUB_RADIUS + (int)(age * (s->radius / 3) / FLASH_MS), INK(POS_RADAR_RED), 3,
                     fade);
            }
            draw_popup(layer, obj, s, cx, cy, fx, age, INK(POS_RADAR_RED));
            break;
        case RADAR_FLASH_LOCK:
            if (s->motion && age < LOCK_MS) {
                /* The lock closing: a ring that snaps in onto the contact. */
                ring(layer, cx, cy, LOCK_RING_RADIUS + (int)(26 - age * 26 / LOCK_MS),
                     INK(POS_RADAR_PHOS_HOT), 2, (lv_opa_t)(80 + age * 175 / LOCK_MS));
            }
            break;
        default:
            break;
        }
    }
}

/* What is said across the middle of the glass: a level reached, and in
 * standby the game's name and the one thing to do. */
static void draw_words(lv_layer_t *layer, lv_obj_t *obj, const struct radar_scope *s,
                       lv_point_t centre)
{
    if (s->standby) {
        char text[40];
        /* The prompt breathes; under reduced motion it simply stands. */
        lv_opa_t breathe = s->motion ? (lv_opa_t)(150 + ((lv_trigo_sin((int16_t)(s->idle_dd / 10 * 4 % 360)) *
                                                          100) >> LV_TRIGO_SHIFT))
                                     : LV_OPA_COVER;

        words(layer, obj, LV_PART_KNOB, centre.x, centre.y - s->radius * 36 / 100, "RADAR",
              INK(POS_RADAR_PHOS_HOT), LV_OPA_COVER);
        words(layer, obj, LV_PART_MAIN, centre.x, centre.y - s->radius * 36 / 100 + 34,
              "SECTOR DEFENCE", INK(POS_RADAR_TEXT_DIM), LV_OPA_COVER);
        words(layer, obj, LV_PART_INDICATOR, centre.x, centre.y + s->radius * 30 / 100,
              "TAP TO SCAN", INK(POS_RADAR_PHOS), breathe);
        if (s->best > 0) {
            char num[16];
            int len;
            int i;
            int j = 0;

            /* 30,917 rather than 30917: the grouping the HUD uses. */
            snprintf(num, sizeof(num), "%u", (unsigned)s->best);
            len = (int)strlen(num);
            j = snprintf(text, sizeof(text), "BEST ");
            for (i = 0; i < len && j + 2 < (int)sizeof(text); i++) {
                if (i > 0 && (len - i) % 3 == 0) {
                    text[j++] = ',';
                }
                text[j++] = num[i];
            }
            text[j] = '\0';
            words(layer, obj, LV_PART_INDICATOR, centre.x, centre.y + s->radius * 52 / 100, text,
                  INK(POS_RADAR_AMBER), LV_OPA_COVER);
        }
        return;
    }
    if (s->announce[0]) {
        uint32_t age = s->freeze ? s->freeze : lv_tick_elaps(s->announce_start);

        if (age < ANNOUNCE_MS) {
            lv_opa_t opa = age < ANNOUNCE_MS * 3 / 4 ? LV_OPA_COVER
                               : (lv_opa_t)(255 - (age - ANNOUNCE_MS * 3 / 4) * 255 /
                                                      (ANNOUNCE_MS / 4));

            if (s->motion) {
                /* A ring thrown out from the hub to the rim as it is said. */
                ring(layer, centre.x, centre.y,
                     HUB_RADIUS + (int)(age * (uint32_t)(s->radius - HUB_RADIUS) / ANNOUNCE_MS),
                     INK(POS_RADAR_PHOS_HOT), 2, (lv_opa_t)(opa / 2));
            }
            words(layer, obj, LV_PART_KNOB, centre.x, centre.y - s->radius * 42 / 100,
                  s->announce, INK(POS_RADAR_PHOS_HOT), opa);
            words(layer, obj, LV_PART_MAIN, centre.x, centre.y - s->radius * 42 / 100 + 34,
                  s->announce_sub, INK(POS_RADAR_AMBER), opa);
        }
    }
}

static void scope_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    struct radar_scope *s = state_of(obj);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_point_t centre;
    int active;
    int i;

    if (!s || !layer) {
        return;
    }
    lv_obj_get_coords(obj, &coords);
    centre.x = coords.x1 + s->centre;
    centre.y = coords.y1 + s->centre;
    active = s->run && s->run->state == RADAR_RUN_ACTIVE;

    /* The beam goes down first, under the face and the contacts, so it never
     * hides one: during a run it is the engine's own sweep, and in standby a
     * slow one of the scope's own, which no rule of the game ever reads. */
    if (active) {
        draw_sweep(layer, s, centre, s->run->sweep);
    } else if (s->standby) {
        draw_sweep(layer, s, centre, s->idle_dd);
    }
    draw_face(layer, obj, s, centre);
    if (active) {
        for (i = 0; i < RADAR_CONTACTS_MAX; i++) {
            const struct radar_contact *c = radar_run_slot(s->run, i);

            if (c && c->active) {
                draw_contact(layer, s, centre, c);
            }
        }
        draw_fx(layer, obj, s, centre);
    }
    /* The hub is where the operator is: the one fixed point on the glass. */
    disc(layer, centre.x, centre.y, HUB_RADIUS, INK(s->alarm ? POS_RADAR_RED : POS_RADAR_PHOS_HOT),
         LV_OPA_COVER);
    ring(layer, centre.x, centre.y, HUB_RADIUS + 5,
         INK(s->alarm ? POS_RADAR_RED : POS_RADAR_PHOS), 1, LV_OPA_COVER);
    if (s->alarm && active) {
        /* One block of integrity left: the rim itself says so, steadily where
         * motion is reduced and beating where it is not. */
        int beat = s->motion ? (int)((s->run->ticks / 4) & 1) : 1;

        ring(layer, centre.x, centre.y, s->radius - 2, INK(POS_RADAR_RED), beat ? 4 : 2,
             beat ? LV_OPA_COVER : LV_OPA_50);
    }
    draw_words(layer, obj, s, centre);
}

static void scope_click(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    struct radar_scope *s = state_of(obj);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t point;
    lv_area_t coords;
    int bearing;
    int range;

    if (!s || !s->tap || !indev) {
        return;
    }
    lv_indev_get_point(indev, &point);
    lv_obj_get_coords(obj, &coords);
    if (radar_scope_polar(obj, point.x - coords.x1 - s->centre,
                          point.y - coords.y1 - s->centre, &bearing, &range) != 0) {
        return;
    }
    s->tap(s->user, bearing, range);
}

static void scope_delete(lv_event_t *e)
{
    free(state_of(lv_event_get_target_obj(e)));
}

/* Fallback for when the theme engine's watch table is full. */
static void scope_theme_changed(lv_event_t *e)
{
    lv_obj_invalidate(lv_event_get_target_obj(e));
}

lv_obj_t *radar_scope_create(lv_obj_t *parent, int size)
{
    lv_obj_t *obj = lv_obj_create(parent);
    struct radar_scope *s = calloc(1, sizeof(*s));

    if (!s) {
        lv_obj_delete(obj);
        return NULL;
    }
    s->centre = size / 2;
    s->radius = size / 2 - RIM_INSET;
    s->motion = 1;

    lv_obj_remove_style_all(obj);
    /* Three type roles, on three parts of the one object, so the draw
     * callback can ask for a caption, a figure and a headline without naming
     * a font (tests/style_lint.sh): the cardinals and small words, the
     * numbers that rise off a hit, and what is said across the glass. */
    pos_style_add(obj, POS_STYLE_CAPTION, 0);
    pos_style_add(obj, POS_STYLE_VALUE, LV_PART_INDICATOR);
    pos_style_add(obj, POS_STYLE_HERO_40, LV_PART_KNOB);
    lv_obj_set_user_data(obj, s);
    lv_obj_set_size(obj, size, size);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(obj, scope_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, scope_click, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(obj, scope_delete, LV_EVENT_DELETE, NULL);
    if (pos_theme_watch(obj) != 0) {
        lv_obj_add_event_cb(obj, scope_theme_changed,
                            (lv_event_code_t)pos_event_theme_changed(), NULL);
    }
    return obj;
}

int radar_scope_size(lv_obj_t *scope)
{
    const struct radar_scope *s = state_of(scope);

    return s ? s->centre * 2 : 0;
}

void radar_scope_set_size(lv_obj_t *scope, int size)
{
    struct radar_scope *s = state_of(scope);

    if (!s || size <= 0 || size == s->centre * 2) {
        return;
    }
    /* One stored geometry for the picture and for the tap: draw_face(),
     * draw_contact(), radar_scope_point() and radar_scope_polar() all read
     * s->centre and s->radius, so a scope cannot be drawn at one size and
     * touched at another. */
    s->centre = size / 2;
    s->radius = size / 2 - RIM_INSET;
    lv_obj_set_size(scope, size, size);
    lv_obj_invalidate(scope);
}

void radar_scope_bind(lv_obj_t *scope, const struct radar_run *run)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        s->run = run;
        lv_obj_invalidate(scope);
    }
}

void radar_scope_set_motion(lv_obj_t *scope, int enabled)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        s->motion = (uint8_t)(enabled != 0);
        lv_obj_invalidate(scope);
    }
}

void radar_scope_set_tap(lv_obj_t *scope, void (*cb)(void *user, int bearing, int range),
                         void *user)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        s->tap = cb;
        s->user = user;
    }
}

void radar_scope_burst(lv_obj_t *scope, enum radar_scope_flash kind, int bearing, int range,
                       int32_t value, int streak)
{
    struct radar_scope *s = state_of(scope);
    uint32_t oldest = 0;
    int slot = 0;
    int i;

    if (!s || kind == RADAR_FLASH_NONE) {
        return;
    }
    /* A free slot, or the one that has run longest: six effects at once is
     * more than a scope of nine contacts can earn in half a second. */
    for (i = 0; i < FX_MAX; i++) {
        uint32_t age = lv_tick_elaps(s->fx[i].start);

        if (s->fx[i].kind == RADAR_FLASH_NONE || age >= POPUP_MS) {
            slot = i;
            break;
        }
        if (age >= oldest) {
            oldest = age;
            slot = i;
        }
    }
    s->fx[slot].kind = (uint8_t)kind;
    s->fx[slot].streak = (uint8_t)(streak > 255 ? 255 : (streak < 0 ? 0 : streak));
    s->fx[slot].bearing = (uint16_t)radar_bearing_wrap(bearing);
    s->fx[slot].range = (uint16_t)range;
    s->fx[slot].value = value;
    s->fx[slot].start = lv_tick_get();
}

void radar_scope_flash(lv_obj_t *scope, enum radar_scope_flash kind, int bearing,
                       int range)
{
    radar_scope_burst(scope, kind, bearing, range, 0, 0);
}

void radar_scope_announce(lv_obj_t *scope, const char *text, const char *sub)
{
    struct radar_scope *s = state_of(scope);

    if (!s) {
        return;
    }
    snprintf(s->announce, sizeof(s->announce), "%s", text ? text : "");
    snprintf(s->announce_sub, sizeof(s->announce_sub), "%s", sub ? sub : "");
    s->announce_start = lv_tick_get();
}

void radar_scope_clear_effects(lv_obj_t *scope)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        memset(s->fx, 0, sizeof(s->fx));
        s->announce[0] = '\0';
        s->announce_sub[0] = '\0';
    }
}

void radar_scope_set_alarm(lv_obj_t *scope, int on)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        s->alarm = (uint8_t)(on != 0);
    }
}

void radar_scope_set_detail(lv_obj_t *scope, int detail)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        s->detail = (uint8_t)(detail < 0 ? 0 : (detail > 2 ? 2 : detail));
    }
}

int radar_scope_detail(lv_obj_t *scope)
{
    const struct radar_scope *s = state_of(scope);

    return s ? s->detail : 0;
}

void radar_scope_set_standby(lv_obj_t *scope, int on, uint32_t best)
{
    struct radar_scope *s = state_of(scope);

    if (s && (s->standby != (uint8_t)(on != 0) || s->best != best)) {
        s->standby = (uint8_t)(on != 0);
        s->best = best;
        lv_obj_invalidate(scope);
    }
}

void radar_scope_idle_step(lv_obj_t *scope)
{
    struct radar_scope *s = state_of(scope);

    /* Standby's beam: a slow turn of the scope's own, eight seconds round at
     * the 66 ms it is stepped at. Nothing reads it but the picture. */
    if (s && s->standby && s->motion) {
        s->idle_dd = (uint16_t)((s->idle_dd + 30) % RADAR_BEARING_MAX);
        lv_obj_invalidate(scope);
    }
}

void radar_scope_debug_freeze(lv_obj_t *scope, uint32_t age_ms)
{
    struct radar_scope *s = state_of(scope);

    if (s) {
        s->freeze = age_ms;
        lv_obj_invalidate(scope);
    }
}
