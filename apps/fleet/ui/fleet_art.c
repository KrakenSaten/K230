/*
 * Fleet's art. See fleet_art.h.
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fleet_art.h"

#include "pocketui.h"

#define INK(i) pos_fleet_ink(i)

/* ---- primitives ------------------------------------------------------------ */

static void fill(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t radius,
                 lv_color_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t dsc;
    lv_area_t a;

    if (x2 < x1 || y2 < y1 || opa == LV_OPA_TRANSP) {
        return;
    }
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = radius;
    dsc.bg_color = color;
    dsc.bg_opa = opa;
    a.x1 = x1;
    a.y1 = y1;
    a.x2 = x2;
    a.y2 = y2;
    lv_draw_rect(layer, &dsc, &a);
}

void fleet_art_disc(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, lv_color_t color,
                    lv_opa_t opa)
{
    if (r < 1) {
        r = 1;
    }
    fill(layer, cx - r, cy - r, cx + r, cy + r, LV_RADIUS_CIRCLE, color, opa);
}

void fleet_art_ring(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int32_t width,
                    lv_color_t color, lv_opa_t opa)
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

void fleet_art_line(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                    int32_t width, lv_color_t color, lv_opa_t opa)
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

static void tri(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3,
                int32_t y3, lv_color_t color, lv_opa_t opa)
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

/* ---- hulls ----------------------------------------------------------------- *
 *
 * A hull is drawn along u (stern at 0, bow at len) and across v (0 on the
 * centreline). The frame turns that into pixels either way up, so a ship is
 * described once.
 */

struct frame {
    lv_layer_t *layer;
    int32_t ox;         /* where u = 0, v = 0 is */
    int32_t oy;
    int vertical;
    lv_opa_t opa;
};

static void f_rect(const struct frame *f, int32_t u0, int32_t u1, int32_t v0, int32_t v1,
                   int32_t radius, lv_color_t color)
{
    if (f->vertical) {
        fill(f->layer, f->ox + v0, f->oy + u0, f->ox + v1, f->oy + u1, radius, color, f->opa);
    } else {
        fill(f->layer, f->ox + u0, f->oy + v0, f->ox + u1, f->oy + v1, radius, color, f->opa);
    }
}

static void f_tri(const struct frame *f, int32_t u0, int32_t v0, int32_t u1, int32_t v1, int32_t u2,
                  int32_t v2, lv_color_t color)
{
    if (f->vertical) {
        tri(f->layer, f->ox + v0, f->oy + u0, f->ox + v1, f->oy + u1, f->ox + v2, f->oy + u2, color,
            f->opa);
    } else {
        tri(f->layer, f->ox + u0, f->oy + v0, f->ox + u1, f->oy + v1, f->ox + u2, f->oy + v2, color,
            f->opa);
    }
}

static void f_line(const struct frame *f, int32_t u0, int32_t v0, int32_t u1, int32_t v1,
                   int32_t width, lv_color_t color)
{
    if (f->vertical) {
        fleet_art_line(f->layer, f->ox + v0, f->oy + u0, f->ox + v1, f->oy + u1, width, color,
                       f->opa);
    } else {
        fleet_art_line(f->layer, f->ox + u0, f->oy + v0, f->ox + u1, f->oy + v1, width, color,
                       f->opa);
    }
}

static void f_disc(const struct frame *f, int32_t u, int32_t v, int32_t r, lv_color_t color)
{
    if (f->vertical) {
        fleet_art_disc(f->layer, f->ox + v, f->oy + u, r, color, f->opa);
    } else {
        fleet_art_disc(f->layer, f->ox + u, f->oy + v, r, color, f->opa);
    }
}

/* The hull's outline as one filled shape, drawn `in` px inside itself: a
 * round stern, a straight run, and a bow that comes to a point - or, for the
 * boat that goes under, a plain capsule. Drawn twice, rim then deck, it is an
 * outlined hull with no border arithmetic. */
static void hull(const struct frame *f, int32_t u0, int32_t u1, int32_t half, int32_t taper,
                 int capsule, int32_t in, lv_color_t color)
{
    int32_t h = half - in;
    int32_t r;
    int32_t ub;

    if (h < 1) {
        h = 1;
    }
    if (capsule) {
        f_rect(f, u0 + in, u1 - in, -h, h, h, color);
        return;
    }
    r = h * 2 / 3;
    ub = u1 - taper;
    if (ub < u0 + in + 2 * r) {
        ub = u0 + in + 2 * r;
    }
    f_rect(f, u0 + in, u0 + in + 2 * r + 1, -h, h, r, color);
    f_rect(f, u0 + in + r, ub, -h, h, 0, color);
    f_tri(f, ub - 1, -h, ub - 1, h, u1 - 2 * in, 0, color);
    /* The triangle's base row is drawn a pixel shy on some rasterisers. */
    f_tri(f, ub - 1, h, ub - 1, -h, u1 - 2 * in, 0, color);
}

struct inks {
    lv_color_t rim;
    lv_color_t deck;
    lv_color_t house;   /* superstructure */
    lv_color_t hi;      /* its top, a funnel, a line on the deck */
    lv_color_t gun;
};

static void inks_for(enum fleet_art_look look, struct inks *k)
{
    switch (look) {
    case FLEET_ART_GHOST:
        k->rim = INK(POS_FLEET_SONAR);
        k->deck = lv_color_mix(INK(POS_FLEET_SONAR_DIM), INK(POS_FLEET_ABYSS), 150);
        k->house = INK(POS_FLEET_SONAR_DIM);
        k->hi = INK(POS_FLEET_SONAR);
        k->gun = INK(POS_FLEET_SONAR);
        break;
    case FLEET_ART_BAD:
        k->rim = INK(POS_FLEET_FIRE);
        k->deck = INK(POS_FLEET_EMBER_DIM);
        k->house = lv_color_mix(INK(POS_FLEET_EMBER), INK(POS_FLEET_EMBER_DIM), 90);
        k->hi = INK(POS_FLEET_FIRE);
        k->gun = INK(POS_FLEET_FIRE);
        break;
    case FLEET_ART_WRECK:
        k->rim = INK(POS_FLEET_EMBER);
        k->deck = INK(POS_FLEET_EMBER_DIM);
        k->house = lv_color_mix(INK(POS_FLEET_EMBER), INK(POS_FLEET_EMBER_DIM), 80);
        k->hi = INK(POS_FLEET_EMBER);
        k->gun = INK(POS_FLEET_EMBER);
        break;
    case FLEET_ART_LOST:
        k->rim = INK(POS_FLEET_STEEL_LO);
        k->deck = INK(POS_FLEET_DEEP);
        k->house = INK(POS_FLEET_DECK);
        k->hi = INK(POS_FLEET_STEEL_LO);
        k->gun = INK(POS_FLEET_STEEL_LO);
        break;
    case FLEET_ART_PLATE:
        k->rim = INK(POS_FLEET_STEEL);
        k->deck = INK(POS_FLEET_STEEL_LO);
        k->house = INK(POS_FLEET_STEEL);
        k->hi = INK(POS_FLEET_STEEL_HI);
        k->gun = INK(POS_FLEET_STEEL_HI);
        break;
    case FLEET_ART_PLATE_OFF:
        k->rim = INK(POS_FLEET_EMBER);
        k->deck = INK(POS_FLEET_EMBER_DIM);
        k->house = INK(POS_FLEET_EMBER_DIM);
        k->hi = INK(POS_FLEET_EMBER);
        k->gun = INK(POS_FLEET_EMBER);
        break;
    case FLEET_ART_AFLOAT:
    default:
        k->rim = INK(POS_FLEET_STEEL);
        k->deck = INK(POS_FLEET_DECK);
        k->house = INK(POS_FLEET_STEEL_LO);
        k->hi = INK(POS_FLEET_STEEL_HI);
        k->gun = INK(POS_FLEET_STEEL);
        break;
    }
}

/* A turret: a round mount and a pair of barrels along the hull, towards the
 * bow (dir 1) or the stern (-1). */
static void turret(const struct frame *f, const struct inks *k, int32_t u, int32_t r, int dir)
{
    int32_t reach = r * 2 + 1;

    if (r >= 4) {
        f_line(f, u, -r / 2, u + dir * reach, -r / 2, 1, k->gun);
        f_line(f, u, r / 2, u + dir * reach, r / 2, 1, k->gun);
    } else {
        f_line(f, u, 0, u + dir * reach, 0, 1, k->gun);
    }
    f_disc(f, u, 0, r, k->gun);
    if (r >= 3) {
        f_disc(f, u, 0, r - 2, k->house);
    }
}

void fleet_art_ship(lv_layer_t *layer, const lv_area_t *box, enum fleet_ship ship, int vertical,
                    enum fleet_art_look look, lv_opa_t opa)
{
    /* Beam as a share of the square it crosses, and how long the bow takes
     * to come to its point, per ship: carrier, battleship, cruiser,
     * submarine, destroyer. */
    static const uint8_t beam_pct[FLEET_SHIP_COUNT] = { 76, 64, 54, 42, 46 };
    static const uint8_t taper_pct[FLEET_SHIP_COUNT] = { 55, 115, 105, 0, 100 };
    struct frame f;
    struct inks k;
    int32_t len;
    int32_t cross;
    int32_t half;
    int32_t margin;
    int32_t u0;
    int32_t u1;
    int32_t L;
    int32_t rim;
    int32_t taper;
    int detail;
    int capsule;

    if (!layer || !box || (unsigned)ship >= FLEET_SHIP_COUNT) {
        return;
    }
    len = vertical ? lv_area_get_height(box) : lv_area_get_width(box);
    cross = vertical ? lv_area_get_width(box) : lv_area_get_height(box);
    f.layer = layer;
    f.vertical = vertical;
    f.opa = opa;
    if (vertical) {
        f.ox = box->x1 + cross / 2;
        f.oy = box->y1;
    } else {
        f.ox = box->x1;
        f.oy = box->y1 + cross / 2;
    }
    inks_for(look, &k);
    half = cross * beam_pct[ship] / 200;
    if (half < 3) {
        half = 3;
    }
    margin = cross / 9;
    if (margin < 1) {
        margin = 1;
    }
    u0 = margin;
    u1 = len - 1 - margin;
    L = u1 - u0;
    rim = cross >= 30 ? 2 : 1;
    taper = cross * taper_pct[ship] / 100;
    if (taper > L / 2) {
        taper = L / 2;
    }
    capsule = ship == FLEET_SHIP_SUBMARINE;
    /* 2: every fitting. 1: the house alone. 0: the outline says it all. */
    detail = cross >= 30 ? 2 : (cross >= 16 ? 1 : 0);
    if (look == FLEET_ART_PLATE || look == FLEET_ART_PLATE_OFF) {
        detail = cross >= 16 ? 1 : 0;
    }

    hull(&f, u0, u1, half, taper, capsule, 0, k.rim);
    hull(&f, u0, u1, half, taper, capsule, rim, k.deck);

#define U(pct) (u0 + L * (pct) / 100)
    switch (ship) {
    case FLEET_SHIP_CARRIER:
        if (detail >= 2) {
            int32_t d;

            /* The flight deck: a dashed centreline, the angled deck's edge,
             * two lifts, and the island out on the starboard side. */
            for (d = 10; d < 80; d += 12) {
                f_line(&f, U(d), 0, U(d + 6), 0, 1, k.hi);
            }
            f_line(&f, U(18), half - rim - 2, U(62), -half / 3, 1, k.house);
            f_rect(&f, U(30), U(30) + half / 2, -half + rim + 2, -half / 3, 1, k.house);
            f_rect(&f, U(70), U(70) + half / 2, -half + rim + 2, -half / 3, 1, k.house);
        }
        if (detail >= 1) {
            f_rect(&f, U(50), U(68), half / 3, half - rim - 1, 2, k.house);
            if (detail >= 2) {
                f_rect(&f, U(54), U(60), half / 3 + 2, half - rim - 3, 1, k.hi);
            }
        }
        break;
    case FLEET_SHIP_BATTLESHIP:
        if (detail >= 1) {
            f_rect(&f, U(36), U(60), -half / 2, half / 2, 2, k.house);
        }
        if (detail >= 2) {
            int32_t r = half / 3 + 1;

            f_rect(&f, U(42), U(54), -half / 4, half / 4, 1, k.hi);
            f_disc(&f, U(48), 0, half / 6 + 1, k.deck);
            turret(&f, &k, U(12), r, -1);
            turret(&f, &k, U(25), r, -1);
            turret(&f, &k, U(70), r, 1);
            turret(&f, &k, U(82), r - 1, 1);
        }
        break;
    case FLEET_SHIP_CRUISER:
        if (detail >= 1) {
            f_rect(&f, U(34), U(60), -half / 2, half / 2, 2, k.house);
        }
        if (detail >= 2) {
            int32_t r = half / 3 + 1;

            f_disc(&f, U(42), 0, half / 4 + 1, k.hi);
            f_disc(&f, U(53), 0, half / 4 + 1, k.hi);
            turret(&f, &k, U(18), r, -1);
            turret(&f, &k, U(74), r, 1);
        }
        break;
    case FLEET_SHIP_SUBMARINE:
        if (detail >= 1) {
            /* The sail, and the line of the pressure hull either side of it. */
            f_rect(&f, U(40), U(58), -half / 2, half / 2, half / 2, k.house);
        }
        if (detail >= 2) {
            f_line(&f, U(10), 0, U(36), 0, 1, k.house);
            f_line(&f, U(62), 0, U(90), 0, 1, k.house);
            f_rect(&f, U(45), U(52), -half / 5, half / 5, 2, k.hi);
            /* Stern planes, proud of the hull. */
            f_line(&f, U(8), -half - 2, U(8), half + 2, 2, k.rim);
        }
        break;
    case FLEET_SHIP_DESTROYER:
    default:
        if (detail >= 1) {
            f_rect(&f, U(28), U(56), -half / 2, half / 2, 2, k.house);
        }
        if (detail >= 2) {
            f_disc(&f, U(38), 0, half / 4 + 1, k.hi);
            turret(&f, &k, U(72), half / 3 + 1, 1);
            turret(&f, &k, U(14), half / 3, -1);
        }
        break;
    }
#undef U
}

/* ---- marks ----------------------------------------------------------------- */

void fleet_art_miss(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r)
{
    lv_color_t foam = INK(POS_FLEET_FOAM);

    /* A ring on the water where the shell went in, and the point it did. */
    fleet_art_ring(layer, cx, cy, r * 6 / 10, 1, foam, LV_OPA_40);
    if (r >= 12) {
        fleet_art_ring(layer, cx, cy, r * 3 / 10 + 1, 1, foam, LV_OPA_60);
    }
    fleet_art_disc(layer, cx, cy, r >= 12 ? 2 : 1, foam, LV_OPA_90);
}

void fleet_art_fire(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int phase)
{
    lv_color_t fire = INK(POS_FLEET_FIRE);
    lv_color_t flame = INK(POS_FLEET_FLAME);
    int32_t wob = 0;
    int32_t R;
    int32_t w;

    if (phase >= 0) {
        /* A slow breath, two pixels deep at most: a fire, not a strobe. */
        wob = (lv_trigo_sin((int16_t)(phase * 360 / 256)) * (r >= 14 ? 2 : 1)) >> LV_TRIGO_SHIFT;
    }
    R = r * 8 / 10 + wob;
    w = r / 4 + 1;
    fleet_art_disc(layer, cx, cy, r * 7 / 10, fire, LV_OPA_30);
    /* A four-pointed burst: the shape says "hit" with no colour at all. */
    tri(layer, cx - w, cy, cx + w, cy, cx, cy - R, fire, LV_OPA_COVER);
    tri(layer, cx - w, cy, cx + w, cy, cx, cy + R, fire, LV_OPA_COVER);
    tri(layer, cx, cy - w, cx, cy + w, cx - R, cy, fire, LV_OPA_COVER);
    tri(layer, cx, cy - w, cx, cy + w, cx + R, cy, fire, LV_OPA_COVER);
    fleet_art_disc(layer, cx, cy, r * 4 / 10, fire, LV_OPA_COVER);
    fleet_art_disc(layer, cx, cy, r * 2 / 10 + 1, flame, LV_OPA_COVER);
    if (phase >= 0 && r >= 12) {
        /* Smoke, going up and thinning. */
        int32_t rise = (phase % 128) * r / 128;
        lv_opa_t opa = (lv_opa_t)(110 - (phase % 128) * 110 / 128);

        fleet_art_disc(layer, cx + r / 3, cy - r / 3 - rise / 2, r / 5 + rise / 8,
                       INK(POS_FLEET_SMOKE), opa);
    }
}

void fleet_art_inbound(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int t, int theirs)
{
    lv_color_t c = INK(theirs ? POS_FLEET_FIRE : POS_FLEET_SONAR);
    int32_t R = r * 2 - r * 14 * t / 10000;

    /* A ring closing on the square: the shell on its way down. */
    fleet_art_ring(layer, cx, cy, R, 2, c, (lv_opa_t)(90 + 150 * t / 1000));
    fleet_art_disc(layer, cx, cy, 2, c, LV_OPA_COVER);
}

void fleet_art_splash(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int t)
{
    lv_color_t foam = INK(POS_FLEET_FOAM);
    lv_opa_t fade = (lv_opa_t)(255 - 255 * t / 1000);
    int i;

    /* A column of water, then the rings going out and the drops falling. */
    if (t < 350) {
        fleet_art_disc(layer, cx, cy, r * (350 - t) / 500 + 2, foam, (lv_opa_t)(220 - t / 2));
    }
    fleet_art_ring(layer, cx, cy, r * 3 / 10 + r * t * 11 / 10000, 2, foam, fade);
    if (t > 200) {
        fleet_art_ring(layer, cx, cy, r * 2 / 10 + r * (t - 200) * 8 / 10000, 1, foam,
                       (lv_opa_t)(fade * 2 / 3));
    }
    for (i = 0; i < 6; i++) {
        int16_t angle = (int16_t)(i * 60 + 20);
        int32_t d = r * 4 / 10 + r * t * 9 / 10000;
        int32_t x = cx + ((lv_trigo_cos(angle) * d) >> LV_TRIGO_SHIFT);
        int32_t y = cy + ((lv_trigo_sin(angle) * d) >> LV_TRIGO_SHIFT);

        fleet_art_disc(layer, x, y, r >= 14 ? 2 : 1, foam, fade);
    }
}

void fleet_art_blast(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int t)
{
    lv_color_t fire = INK(POS_FLEET_FIRE);
    lv_color_t flame = INK(POS_FLEET_FLAME);
    lv_opa_t fade = (lv_opa_t)(255 - 255 * t / 1000);
    int i;

    /* White heat, the ball behind it, a ring thrown outwards, and sparks. */
    fleet_art_disc(layer, cx, cy, r * 5 / 10 + r * t * 7 / 10000, fire, (lv_opa_t)(fade * 2 / 3));
    if (t < 450) {
        fleet_art_disc(layer, cx, cy, r * 3 / 10 + r * t * 6 / 4500, flame,
                       (lv_opa_t)(255 - 255 * t / 450));
    }
    fleet_art_ring(layer, cx, cy, r * 5 / 10 + r * t * 13 / 10000, 2, flame, fade);
    for (i = 0; i < 8; i++) {
        int16_t angle = (int16_t)(i * 45 + 10);
        int32_t d0 = r * 5 / 10 + r * t * 8 / 10000;
        int32_t d1 = d0 + r * 3 / 10;
        int32_t c = lv_trigo_cos(angle);
        int32_t s = lv_trigo_sin(angle);

        fleet_art_line(layer, cx + ((c * d0) >> LV_TRIGO_SHIFT), cy + ((s * d0) >> LV_TRIGO_SHIFT),
                       cx + ((c * d1) >> LV_TRIGO_SHIFT), cy + ((s * d1) >> LV_TRIGO_SHIFT), 2,
                       i & 1 ? flame : fire, fade);
    }
}

void fleet_art_brackets(lv_layer_t *layer, const lv_area_t *box, lv_color_t color, int32_t arm,
                        int32_t width)
{
    int32_t x1 = box->x1;
    int32_t y1 = box->y1;
    int32_t x2 = box->x2;
    int32_t y2 = box->y2;

    fill(layer, x1, y1, x1 + arm, y1 + width - 1, 0, color, LV_OPA_COVER);
    fill(layer, x1, y1, x1 + width - 1, y1 + arm, 0, color, LV_OPA_COVER);
    fill(layer, x2 - arm, y1, x2, y1 + width - 1, 0, color, LV_OPA_COVER);
    fill(layer, x2 - width + 1, y1, x2, y1 + arm, 0, color, LV_OPA_COVER);
    fill(layer, x1, y2 - width + 1, x1 + arm, y2, 0, color, LV_OPA_COVER);
    fill(layer, x1, y2 - arm, x1 + width - 1, y2, 0, color, LV_OPA_COVER);
    fill(layer, x2 - arm, y2 - width + 1, x2, y2, 0, color, LV_OPA_COVER);
    fill(layer, x2 - width + 1, y2 - arm, x2, y2, 0, color, LV_OPA_COVER);
}

void fleet_art_reticle(lv_layer_t *layer, const lv_area_t *cell, int pulse, int armed)
{
    lv_color_t c = INK(armed ? POS_FLEET_SONAR : POS_FLEET_STEEL);
    lv_area_t a = *cell;
    int32_t side = LV_MIN(lv_area_get_width(cell), lv_area_get_height(cell));
    int32_t grow = pulse >= 0 ? ((lv_trigo_sin((int16_t)(pulse * 360 / 256)) + 32768) * 2) >> 16 : 0;
    int32_t cx = (cell->x1 + cell->x2) / 2;
    int32_t cy = (cell->y1 + cell->y2) / 2;

    /* The square is tinted, bracketed, and pinned at its centre: three signs
     * that it is the one, and none of them only a colour. */
    fill(layer, cell->x1, cell->y1, cell->x2, cell->y2, 2, c, LV_OPA_20);
    a.x1 -= grow;
    a.y1 -= grow;
    a.x2 += grow;
    a.y2 += grow;
    fleet_art_brackets(layer, &a, c, side / 3, side >= 30 ? 3 : 2);
    if (side >= 16) {
        int32_t t = side / 6;

        fleet_art_line(layer, cx - t, cy, cx + t, cy, 1, c, LV_OPA_COVER);
        fleet_art_line(layer, cx, cy - t, cx, cy + t, 1, c, LV_OPA_COVER);
    }
}

void fleet_art_sonar(lv_layer_t *layer, int32_t cx, int32_t cy, int32_t r, int sweep_deg,
                     lv_opa_t opa)
{
    /* Contacts: a bearing in degrees and a range in percent of the disc. */
    static const struct {
        uint16_t bearing;
        uint8_t range;
    } contact[] = { { 28, 62 }, { 95, 38 }, { 151, 78 }, { 214, 52 }, { 287, 70 }, { 330, 30 } };
    lv_color_t line = INK(POS_FLEET_SEA_LINE);
    lv_color_t sonar = INK(POS_FLEET_SONAR);
    unsigned i;
    int tail;

    if (r < 12) {
        return;
    }
    fleet_art_disc(layer, cx, cy, r, INK(POS_FLEET_DEEP), opa);
    for (i = 1; i <= 4; i++) {
        fleet_art_ring(layer, cx, cy, r * (int32_t)i / 4, 1, line, (lv_opa_t)(opa * (i == 4 ? 4 : 2) / 4));
    }
    fleet_art_line(layer, cx - r, cy, cx + r, cy, 1, line, (lv_opa_t)(opa / 2));
    fleet_art_line(layer, cx, cy - r, cx, cy + r, 1, line, (lv_opa_t)(opa / 2));
    for (i = 0; i < 36; i++) {
        int16_t a = (int16_t)(i * 10);
        int32_t c = lv_trigo_cos(a);
        int32_t s = lv_trigo_sin(a);
        int32_t in = r - (i % 3 == 0 ? r / 12 : r / 24) - 1;

        fleet_art_line(layer, cx + ((c * in) >> LV_TRIGO_SHIFT), cy + ((s * in) >> LV_TRIGO_SHIFT),
                       cx + ((c * r) >> LV_TRIGO_SHIFT), cy + ((s * r) >> LV_TRIGO_SHIFT), 1, line,
                       opa);
    }
    if (sweep_deg >= 0) {
        /* The afterglow as a fan of thin wedges, each fainter than the one
         * ahead of it, and the beam itself as one bright line. */
        for (tail = 13; tail >= 0; tail--) {
            int16_t a0 = (int16_t)((sweep_deg + 720 - tail * 4) % 360);
            int16_t a1 = (int16_t)((sweep_deg + 720 - (tail + 1) * 4) % 360);
            int32_t rr = r - 2;

            tri(layer, cx, cy, cx + ((lv_trigo_cos(a0) * rr) >> LV_TRIGO_SHIFT),
                cy + ((lv_trigo_sin(a0) * rr) >> LV_TRIGO_SHIFT),
                cx + ((lv_trigo_cos(a1) * rr) >> LV_TRIGO_SHIFT),
                cy + ((lv_trigo_sin(a1) * rr) >> LV_TRIGO_SHIFT), sonar,
                (lv_opa_t)((int)opa * (14 - tail) * 6 / 255));
        }
        fleet_art_line(layer, cx, cy,
                       cx + ((lv_trigo_cos((int16_t)sweep_deg) * (r - 2)) >> LV_TRIGO_SHIFT),
                       cy + ((lv_trigo_sin((int16_t)sweep_deg) * (r - 2)) >> LV_TRIGO_SHIFT), 2, sonar,
                       (lv_opa_t)((int)opa * 230 / 255));
    }
    for (i = 0; i < sizeof(contact) / sizeof(contact[0]); i++) {
        int16_t a = (int16_t)contact[i].bearing;
        int32_t d = r * contact[i].range / 100;
        int32_t x = cx + ((lv_trigo_cos(a) * d) >> LV_TRIGO_SHIFT);
        int32_t y = cy + ((lv_trigo_sin(a) * d) >> LV_TRIGO_SHIFT);
        /* Bright as the sweep passes, then fading until it comes round. */
        int behind = sweep_deg >= 0 ? (sweep_deg - contact[i].bearing + 360) % 360 : 90;
        lv_opa_t o = (lv_opa_t)((int)opa * (255 - behind * 200 / 360) / 255);

        fleet_art_disc(layer, x, y, r / 40 + 2, sonar, o);
        if (behind < 60) {
            fleet_art_ring(layer, x, y, r / 40 + 3 + behind / 6, 1, sonar,
                           (lv_opa_t)((int)opa * (60 - behind) / 60));
        }
    }
    fleet_art_disc(layer, cx, cy, 3, sonar, opa);
}
